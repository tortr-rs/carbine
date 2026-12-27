/* Drag and drop between X11 and Wayland programs: XDND, version 5. */

#include "compositor.h"
#include "internal.h"
#include "pointer.h"
#include "seat.h"
#include "surface.h"
#include "util.h"
#include "xdnd.h"
#include "xselection.h"
#include "xserver.h"
#include "xwm.h"

#define VERSION 5
#define PATIENCE_MS 10000

#define COPY WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY
#define MOVE WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE
#define ASK WL_DATA_DEVICE_MANAGER_DND_ACTION_ASK

/* A Wayland program's drag, over an X11 window. */
static struct {
	struct data *data; /* until the target is done with it */
	struct wl_listener destroy_listener;
	xcb_window_t target;
	uint32_t version; /* 0: not known yet, or it takes no drops */
	int32_t x, y;
	bool moved;   /* since it was last told */
	bool waiting; /* for it to answer that */
	bool dropped;
	struct wl_event_source *timer;
} out;

/* An X11 program's drag. It talks to a window of ours, which is there for as
 * long as the pointer is over a Wayland one. */
static struct {
	struct pointer_handler handler;
	bool active;
	xcb_window_t window, source;
	bool mapped;
	struct xdata *data;
	bool ready;   /* its types are known */
	bool started; /* the drag on the Wayland side */
	bool dropped;
	uint32_t actions;
} in;

static void
send_message(xcb_window_t to, enum xatom type, const uint32_t *data)
{
	xcb_client_message_event_t event = {
	    .response_type = XCB_CLIENT_MESSAGE,
	    .format = 32,
	    .window = to,
	    .type = xsel.atoms[type],
	};

	memcpy(event.data.data32, data, sizeof(event.data.data32));
	xcb_send_event(xsel.connection, false, to, 0, (char *)&event);
	xcb_flush(xsel.connection);
}

static uint32_t
to_actions(xcb_atom_t atom)
{
	return atom == xsel.atoms[ATOM_XDND_MOVE]  ? MOVE
	       : atom == xsel.atoms[ATOM_XDND_ASK] ? ASK
	                                           : COPY;
}

static xcb_atom_t
to_atom(uint32_t action)
{
	return action == COPY   ? xsel.atoms[ATOM_XDND_COPY]
	       : action == MOVE ? xsel.atoms[ATOM_XDND_MOVE]
	       : action == ASK  ? xsel.atoms[ATOM_XDND_ASK]
	                        : XCB_ATOM_NONE;
}

/* To X11 {{{ */

/* ok: 1 or 0, or -1 if the data is gone */
static void
out_end(int ok)
{
	struct data *data = out.data;

	if (!data) {
		return;
	}
	wl_list_remove(&out.destroy_listener.link);
	xselection_forget(&out);
	wl_event_source_timer_update(out.timer, 0);
	out.data = NULL;
	out.target = XCB_NONE;
	xsel.selections[DND].dragged = NULL;
	xselection_claim(&xsel.selections[DND]);
	if (ok >= 0) {
		data_finish(data, ok);
	}
}

static int
out_timeout(void *unused)
{
	if (xselection_busy(&xsel.selections[DND])) {
		wl_event_source_timer_update(out.timer, PATIENCE_MS);
	} else {
		out_end(0);
	}
	return 0;
}

static void
handle_out_destroy(struct wl_listener *listener, void *data)
{
	if (out.target && !out.dropped) {
		xdnd_leave();
	}
	out_end(-1);
}

static void
send_position(void)
{
	uint32_t actions = out.data->actions;

	out.moved = false;
	out.waiting = true;
	send_message(out.target, ATOM_XDND_POSITION,
	             (uint32_t[5]){xsel.window, 0, out.x << 16 | (out.y & 0xffff),
	                           XCB_CURRENT_TIME,
	                           to_atom(actions & COPY || !actions ? COPY
	                                                              : actions & -actions)});
}

static void
handle_aware(void *owner, unsigned index, void *r)
{
	xcb_get_property_reply_t *reply = r;
	struct wl_array *targets = &xsel.selections[DND].targets;
	xcb_atom_t *target = targets->data;
	unsigned i, n = targets->size / sizeof(*target);
	uint32_t data[5] = {xsel.window};

	if (!reply || reply->format != 32 ||
	    xcb_get_property_value_length(reply) < 4) {
		return;
	}
	out.version = MIN(*(uint32_t *)xcb_get_property_value(reply), VERSION);
	if (out.version < 3) { /* nobody does that any more */
		out.version = 0;
		return;
	}
	data[1] = out.version << 24 | (n > 3);
	for (i = 0; i < MIN(n, 3); ++i) {
		data[2 + i] = target[i];
	}
	xcb_change_property(xsel.connection, XCB_PROP_MODE_REPLACE, xsel.window,
	                    xsel.atoms[ATOM_XDND_TYPE_LIST], XCB_ATOM_ATOM, 32, n,
	                    target);
	send_message(out.target, ATOM_XDND_ENTER, data);
	send_position();
}

void
xdnd_enter(struct compositor_view *view, struct data *data)
{
	xcb_window_t target = xwm_window_of(view);

	if (!xsel.selection_listener.notify || !target) {
		return;
	}
	if (out.data && (out.data != data || out.dropped)) {
		out_end(0);
	}
	if (!out.data) {
		out.data = data;
		out.dropped = false;
		out.destroy_listener.notify = &handle_out_destroy;
		wl_signal_add(&data->destroy_signal, &out.destroy_listener);
		xsel.selections[DND].dragged = data;
		xselection_claim(&xsel.selections[DND]);
	}
	data_enter(data, NULL);
	out.target = target;
	out.version = 0;
	out.waiting = out.moved = false;
	xselection_expect(xcb_get_property(xsel.connection, false, target,
	                                   xsel.atoms[ATOM_XDND_AWARE],
	                                   XCB_ATOM_ATOM, 0, 1)
	                      .sequence,
	                  &handle_aware, &out, 0);
	xcb_flush(xsel.connection);
}

void
xdnd_motion(int32_t x, int32_t y)
{
	out.x = x;
	out.y = y;
	out.moved = true;
	if (out.target && out.version && !out.waiting) {
		send_position();
	}
}

void
xdnd_leave(void)
{
	xselection_forget(&out);
	if (out.target && out.version) {
		send_message(out.target, ATOM_XDND_LEAVE,
		             (uint32_t[5]){xsel.window});
	}
	out.target = XCB_NONE;
}

void
xdnd_drop(void)
{
	out.dropped = true;
	wl_event_source_timer_update(out.timer, PATIENCE_MS);
	send_message(out.target, ATOM_XDND_DROP,
	             (uint32_t[5]){xsel.window, 0, XCB_CURRENT_TIME});
}

void
xdnd_cancel(void)
{
	if (!out.dropped) {
		out_end(-1);
	}
}

static void
out_status(const uint32_t *l)
{
	bool accepted = l[1] & 1;
	uint32_t action = accepted ? to_actions(l[4]) : 0;
	char **type;

	if (!out.data || out.dropped || l[0] != out.target) {
		return;
	}
	out.waiting = false;
	if (out.data->accepted != accepted) {
		type = out.data->mime_types.data;
		out.data->accepted = accepted;
		out.data->impl->target(out.data, accepted && out.data->mime_types.size
		                                     ? *type
		                                     : NULL);
	}
	data_set_actions(out.data, NULL, action, action);
	if (out.moved) {
		send_position();
	}
}

/* }}} */

/* From X11 {{{ */

static void
in_status(void)
{
	struct data *data = &in.data->data;
	bool ok = data->accepted && data->action;

	send_message(in.source, ATOM_XDND_STATUS,
	             (uint32_t[5]){in.window, ok | 2, 0, 0,
	                           to_atom(ok ? data->action : 0)});
}

static void
in_target(struct data *data, const char *mime_type)
{
	if (in.data && data == &in.data->data && !in.dropped) {
		in_status();
	}
}

static void
in_action(struct data *data, uint32_t action)
{
	in_target(data, NULL);
}

static void
in_nothing(struct data *data)
{
}

/* The drag on the Wayland side ends with its data. */
static void
in_free(void)
{
	struct xdata *data = in.data;

	in.data = NULL;
	in.ready = in.started = in.dropped = false;
	if (data) {
		xdata_free(data);
	}
}

static void
in_finish(struct data *data, bool ok)
{
	struct xdata *xdata = wl_container_of(data, xdata, data);

	if (xdata != in.data) {
		return;
	}
	if (in.dropped) {
		send_message(in.source, ATOM_XDND_FINISHED,
		             (uint32_t[5]){in.window, ok,
		                           to_atom(ok ? data->action : 0)});
	}
	in_free();
}

static void
in_finished(struct data *data)
{
	in_finish(data, true);
}

static void
in_cancelled(struct data *data)
{
	in_finish(data, false);
}

static const struct data_impl in_impl = {
    .send = xdata_send,
    .cancelled = in_cancelled,
    .target = in_target,
    .action = in_action,
    .dropped = in_nothing,
    .finished = in_finished,
};

static void
in_start(void)
{
	if (in.ready && in.actions && !in.started) {
		in.data->data.actions = in.actions;
		in.started = data_device_start_x11_drag(&in.data->data);
	}
}

static void
in_ready(struct xdata *data)
{
	in.ready = true;
	in_start();
}

static void
handle_type_list(void *owner, unsigned index, void *r)
{
	xcb_get_property_reply_t *reply = r;

	if (reply && reply->type == XCB_ATOM_ATOM && reply->format == 32) {
		xdata_name_targets(owner, xcb_get_property_value(reply),
		                   xcb_get_property_value_length(reply) / 4);
	}
}

static void
in_enter(const uint32_t *l)
{
	in_free();
	in.source = l[0];
	in.actions = 0;
	if (!in.active || !(in.data = xdata_new(&xsel.selections[DND], &in_impl,
	                                        &in_ready))) {
		return;
	}
	if (l[1] & 1) {
		xselection_expect(xcb_get_property(xsel.connection, false, in.source,
		                                   xsel.atoms[ATOM_XDND_TYPE_LIST],
		                                   XCB_ATOM_ATOM, 0, 1024)
		                      .sequence,
		                  &handle_type_list, in.data, 0);
		xcb_flush(xsel.connection);
	} else {
		xdata_name_targets(in.data, l + 2, 3);
	}
}

static void
in_position(const uint32_t *l)
{
	in.actions = to_actions(l[4]);
	in_start();
	if (in.started && in.data->data.actions != in.actions) {
		data_change_actions(&in.data->data, in.actions);
	}
	/* that may have ended it */
	if (in.data) {
		in_status();
	}
}

static void
in_drop(const uint32_t *l)
{
	in.dropped = true;
	xsel.selections[DND].time = l[2];
	if (in.started) {
		in.started = false;
		data_device_end_x11_drag();
	} else {
		in_finish(&in.data->data, false);
	}
}

static void
show_window(bool show)
{
	uint32_t values[] = {0, 0, 1, 1, XCB_STACK_MODE_ABOVE};
	pixman_box32_t *box =
	    pixman_region32_extents(&swc.seat->pointer->region);

	if (in.mapped == show) {
		return;
	}
	in.mapped = show;
	if (show) {
		values[2] = box->x2;
		values[3] = box->y2;
		xcb_configure_window(xsel.connection, in.window,
		                     XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y |
		                         XCB_CONFIG_WINDOW_WIDTH |
		                         XCB_CONFIG_WINDOW_HEIGHT |
		                         XCB_CONFIG_WINDOW_STACK_MODE,
		                     values);
		xcb_map_window(xsel.connection, in.window);
	} else {
		xcb_unmap_window(xsel.connection, in.window);
	}
	xcb_flush(xsel.connection);
}

static bool
handle_motion(struct pointer_handler *handler, uint32_t time, wl_fixed_t x,
              wl_fixed_t y)
{
	struct compositor_view *view;

	if (!in.active) {
		return false;
	}
	if (swc.seat->pointer->buttons.size == 0) {
		in.active = false;
		show_window(false);
		return false;
	}
	view = compositor_view_at(wl_fixed_to_int(x), wl_fixed_to_int(y));
	show_window(view && wl_resource_get_client(view->surface->resource) !=
	                        swc.xserver->client);
	/* the X server goes on getting it: the dragging program needs that */
	return false;
}

void
xdnd_owner(xcb_xfixes_selection_notify_event_t *event)
{
	struct pointer *pointer = swc.seat->pointer;

	if (event->owner == xsel.window) {
		return;
	}
	in.active = event->owner && pointer->buttons.size > 0 &&
	            pointer->focus.client &&
	            pointer->focus.client == swc.xserver->client;
	if (in.active) {
		handle_motion(&in.handler, get_time(), pointer->x, pointer->y);
	} else {
		show_window(false);
		in_free();
	}
}

/* }}} */

void
xdnd_message(xcb_client_message_event_t *event)
{
	const uint32_t *l = event->data.data32;
	xcb_atom_t type = event->type;

	if (event->format != 32) {
		return;
	}
	if (event->window == xsel.window) {
		if (type == xsel.atoms[ATOM_XDND_STATUS]) {
			out_status(l);
		} else if (type == xsel.atoms[ATOM_XDND_FINISHED] && out.dropped &&
		           l[0] == out.target) {
			out_end(out.version < 5 || l[1] & 1);
		}
	} else if (event->window == in.window) {
		if (type == xsel.atoms[ATOM_XDND_ENTER]) {
			in_enter(l);
		} else if (!in.data || in.dropped || l[0] != in.source) {
			return;
		} else if (type == xsel.atoms[ATOM_XDND_POSITION]) {
			in_position(l);
		} else if (type == xsel.atoms[ATOM_XDND_LEAVE]) {
			in_free();
		} else if (type == xsel.atoms[ATOM_XDND_DROP]) {
			in_drop(l);
		}
	}
}

void
xdnd_destroyed(xcb_window_t window)
{
	if (out.data && out.target == window) {
		if (out.dropped) {
			out_end(0);
		} else {
			out.target = XCB_NONE;
		}
	}
}

void
xdnd_initialize(void)
{
	uint32_t on = true, version = VERSION;

	out.timer = wl_event_loop_add_timer(swc.event_loop, &out_timeout, NULL);
	in.window = xcb_generate_id(xsel.connection);
	xcb_create_window(xsel.connection, 0, in.window, xsel.root, 0, 0, 1, 1, 0,
	                  XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT,
	                  XCB_CW_OVERRIDE_REDIRECT, &on);
	xcb_change_property(xsel.connection, XCB_PROP_MODE_REPLACE, in.window,
	                    xsel.atoms[ATOM_XDND_AWARE], XCB_ATOM_ATOM, 32, 1,
	                    &version);
	in.handler.motion = &handle_motion;
	wl_list_insert(&swc.seat->pointer->handlers, &in.handler.link);
}

void
xdnd_finalize(void)
{
	in.active = false;
	in_free();
	out_end(0);
	wl_list_remove(&in.handler.link);
	wl_event_source_remove(out.timer);
}
