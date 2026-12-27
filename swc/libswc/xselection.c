/* Copy and paste between X11 and Wayland programs, and what is dropped from the
 * one on the other. Nothing here waits: requests are answered by
 * xselection_event and xselection_replies, pipes by the event loop, and a
 * program that takes too long is given up. */

#include "xselection.h"
#include "compositor.h"
#include "event.h"
#include "internal.h"
#include "seat.h"
#include "util.h"

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <xcb/xcbext.h>

#define CHUNK 65536
#define PATIENCE_MS 10000

#define UTF8_MIME "text/plain;charset=utf-8"
#define TEXT_MIME "text/plain"

static const char *const atom_names[XATOMS] = {
    [ATOM_CLIPBOARD] = "CLIPBOARD",
    [ATOM_INCR] = "INCR",
    [ATOM_TARGETS] = "TARGETS",
    [ATOM_TEXT] = "TEXT",
    [ATOM_TIMESTAMP] = "TIMESTAMP",
    [ATOM_UTF8_STRING] = "UTF8_STRING",
    [ATOM_DATA] = "_CARBINE_DATA",
    [ATOM_XDND_SELECTION] = "XdndSelection",
    [ATOM_XDND_AWARE] = "XdndAware",
    [ATOM_XDND_TYPE_LIST] = "XdndTypeList",
    [ATOM_XDND_ENTER] = "XdndEnter",
    [ATOM_XDND_POSITION] = "XdndPosition",
    [ATOM_XDND_STATUS] = "XdndStatus",
    [ATOM_XDND_LEAVE] = "XdndLeave",
    [ATOM_XDND_DROP] = "XdndDrop",
    [ATOM_XDND_FINISHED] = "XdndFinished",
    [ATOM_XDND_COPY] = "XdndActionCopy",
    [ATOM_XDND_MOVE] = "XdndActionMove",
    [ATOM_XDND_ASK] = "XdndActionAsk",
};

struct transfer {
	struct wl_list link;
	bool incoming; /* from X11 to a pipe, else the other way */
	int fd;
	struct wl_event_source *source, *timer;
	xcb_window_t window; /* ours if incoming, else the requestor */
	xcb_atom_t selection, property, type;
	xcb_selection_notify_event_t answer;
	enum { ASKED, READING, WRITING, WAITING } state; /* if incoming */
	bool incr;
	bool ready; /* the X11 side has done its part of the next step */
	bool more;  /* the property has */
	bool ended; /* nothing more comes from the pipe */
	bool latin1;
	bool skip; /* the rest of a character that Latin-1 lacks */
	uint32_t offset;
	size_t start, length;
	uint8_t lead;
	uint8_t buffer[2 * CHUNK]; /* Latin-1 can double */
};

/* a reply that is to come */
struct reply {
	struct wl_list link;
	unsigned sequence;
	void *owner;
	void (*handle)(void *owner, unsigned index, void *reply);
	unsigned index;
};

struct xselection_state xsel;

static const struct data_impl xdata_impl;

/* Replies {{{ */

bool
xselection_expect(unsigned sequence, void (*handle)(void *, unsigned, void *),
       void *owner, unsigned index)
{
	struct reply *reply = malloc(sizeof(*reply));

	if (!reply) {
		xcb_discard_reply(xsel.connection, sequence);
		return false;
	}
	*reply = (struct reply){
	    .sequence = sequence,
	    .owner = owner,
	    .handle = handle,
	    .index = index,
	};
	wl_list_insert(xsel.replies.prev, &reply->link);
	return true;
}

void
xselection_forget(void *owner)
{
	struct reply *reply, *tmp;

	wl_list_for_each_safe(reply, tmp, &xsel.replies, link)
	{
		if (reply->owner == owner) {
			xcb_discard_reply(xsel.connection, reply->sequence);
			wl_list_remove(&reply->link);
			free(reply);
		}
	}
}

void
xselection_replies(void)
{
	struct reply *reply;
	xcb_generic_error_t *error;
	void *r;

	while (!wl_list_empty(&xsel.replies)) {
		reply = wl_container_of(xsel.replies.next, reply, link);
		r = NULL;
		error = NULL;
		if (!xcb_poll_for_reply(xsel.connection, reply->sequence, &r, &error)) {
			break;
		}
		wl_list_remove(&reply->link);
		reply->handle(reply->owner, reply->index, r);
		free(r);
		free(error);
		free(reply);
	}
}

/* }}} */

/* Transfers {{{ */

static void
transfer_end(struct transfer *t)
{
	xselection_forget(t);
	if (t->incoming) {
		xcb_destroy_window(xsel.connection, t->window);
	}
	if (t->source) {
		wl_event_source_remove(t->source);
	}
	wl_event_source_remove(t->timer);
	close(t->fd);
	wl_list_remove(&t->link);
	free(t);
	xcb_flush(xsel.connection);
}

bool
xselection_busy(struct xselection *selection)
{
	struct transfer *t;

	wl_list_for_each(t, &xsel.transfers, link)
	{
		if (!t->incoming && t->selection == selection->atom) {
			return true;
		}
	}
	return false;
}

static void
send_answer(const xcb_selection_notify_event_t *answer, bool ok)
{
	union {
		xcb_selection_notify_event_t notify;
		char event[32]; /* that much is sent */
	} u = {.event = {0}};

	u.notify = *answer;
	if (!ok) {
		u.notify.property = XCB_ATOM_NONE;
	}
	xcb_send_event(xsel.connection, false, answer->requestor, 0, u.event);
}

static int
handle_timer(void *data)
{
	struct transfer *t = data;

	if (!t->incoming && !t->incr) {
		send_answer(&t->answer, false);
	} else if (!t->incoming && t->ready) { /* cut short */
		xcb_change_property(xsel.connection, XCB_PROP_MODE_REPLACE, t->window,
		                    t->property, t->type, 8, 0, NULL);
	}
	transfer_end(t);
	return 0;
}

/* fd is closed at the end, or now if this fails */
static struct transfer *
transfer_new(bool incoming, int fd)
{
	struct transfer *t = calloc(1, sizeof(*t));

	if (!t ||
	    !(t->timer = wl_event_loop_add_timer(swc.event_loop, &handle_timer, t))) {
		free(t);
		close(fd);
		return NULL;
	}
	t->incoming = incoming;
	t->fd = fd;
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	wl_event_source_timer_update(t->timer, PATIENCE_MS);
	wl_list_insert(&xsel.transfers, &t->link);
	return t;
}

/* Waits for the pipe, or, with a mask of 0, no longer. */
static bool
watch(struct transfer *t, uint32_t mask, wl_event_loop_fd_func_t handle)
{
	if (!mask) {
		if (t->source) {
			wl_event_source_remove(t->source);
			t->source = NULL;
		}
		return true;
	}
	if (!t->source) {
		t->source =
		    wl_event_loop_add_fd(swc.event_loop, t->fd, mask, handle, t);
	}
	return t->source != NULL;
}

/* From X11: the property is got a piece at a time, each when the last one has
 * gone into the pipe. */

static void
get_piece(struct transfer *t);

static int
write_piece(int fd, uint32_t mask, void *data)
{
	struct transfer *t = data;
	ssize_t n;

	while (t->length > 0) {
		n = write(t->fd, t->buffer + t->start, t->length);
		if (n < 0 && errno == EINTR) {
			continue;
		}
		if (n < 0 && errno == EAGAIN && !(mask & WL_EVENT_ERROR)) {
			/* a reader may take its time; one that is gone is an error */
			wl_event_source_timer_update(t->timer, 0);
			if (!watch(t, WL_EVENT_WRITABLE, &write_piece)) {
				transfer_end(t);
			}
			return 0;
		}
		if (n < 0) {
			transfer_end(t);
			return 0;
		}
		t->start += n;
		t->length -= n;
	}
	watch(t, 0, NULL);
	wl_event_source_timer_update(t->timer, PATIENCE_MS);
	if (t->more || (t->incr && t->ready)) {
		t->ready = t->ready && t->more;
		get_piece(t);
	} else if (t->incr) {
		t->state = WAITING;
	} else {
		transfer_end(t);
	}
	return 0;
}

static void
handle_piece(void *owner, unsigned index, void *data)
{
	struct transfer *t = owner;
	xcb_get_property_reply_t *reply = data;
	const uint8_t *from;
	size_t length, i;

	if (!reply) {
		transfer_end(t);
		return;
	}
	if (!t->incr && reply->type == xsel.atoms[ATOM_INCR]) {
		/* that it is deleted has asked for the first piece */
		t->incr = true;
		t->state = WAITING;
		if (t->ready) {
			t->ready = false;
			get_piece(t);
		}
		return;
	}
	from = xcb_get_property_value(reply);
	length = xcb_get_property_value_length(reply);
	if (length == 0) {
		transfer_end(t);
		return;
	}
	t->start = t->length = 0;
	for (i = 0; i < length; ++i) {
		if (t->latin1 && from[i] >= 0x80) {
			t->buffer[t->length++] = 0xc0 | from[i] >> 6;
			t->buffer[t->length++] = 0x80 | (from[i] & 0x3f);
		} else {
			t->buffer[t->length++] = from[i];
		}
	}
	t->more = reply->bytes_after > 0;
	t->offset = t->more ? t->offset + length / 4 : 0;
	t->state = WRITING;
	write_piece(t->fd, 0, t);
}

static void
get_piece(struct transfer *t)
{
	t->state = READING;
	if (!xselection_expect(xcb_get_property(xsel.connection, true, t->window, t->property,
	                             XCB_ATOM_ANY, t->offset, CHUNK / 4)
	                .sequence,
	            &handle_piece, t, 0)) {
		transfer_end(t);
		return;
	}
	xcb_flush(xsel.connection);
}

void
xdata_send(struct data *base, const char *mime_type, int fd)
{
	struct xdata *data = wl_container_of(base, data, data);
	char **names = base->mime_types.data;
	xcb_atom_t *targets = data->targets.data;
	unsigned i, n = data->targets.size / sizeof(*targets);
	struct transfer *t;
	uint32_t mask = XCB_EVENT_MASK_PROPERTY_CHANGE;

	for (i = 0; i < n && strcmp(names[i], mime_type) != 0; ++i)
		;
	if (i == n || (fd = fcntl(fd, F_DUPFD_CLOEXEC, 0)) < 0 ||
	    !(t = transfer_new(true, fd))) {
		return;
	}
	t->latin1 = targets[i] == XCB_ATOM_STRING;
	t->selection = data->selection->atom;
	t->property = xsel.atoms[ATOM_DATA];
	t->window = xcb_generate_id(xsel.connection);
	xcb_create_window(xsel.connection, 0, t->window, xsel.root, 0, 0, 1, 1, 0,
	                  XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT,
	                  XCB_CW_EVENT_MASK, &mask);
	xcb_convert_selection(xsel.connection, t->window, data->selection->atom,
	                      targets[i], t->property, data->selection->time);
	xcb_flush(xsel.connection);
}

/* To X11: the pipe is read a chunk at a time, each when the last one has been
 * taken. */

static int
read_pipe(int fd, uint32_t mask, void *data);

/* The buffer is full, or has the end, and there is room for it. */
static void
put_piece(struct transfer *t)
{
	uint32_t value;

	if (!t->incr && !t->ended) {
		/* there will be room when this is deleted */
		t->incr = true;
		value = XCB_EVENT_MASK_PROPERTY_CHANGE |
		        XCB_EVENT_MASK_STRUCTURE_NOTIFY;
		xcb_change_window_attributes(xsel.connection, t->window,
		                             XCB_CW_EVENT_MASK, &value);
		value = t->length;
		xcb_change_property(xsel.connection, XCB_PROP_MODE_REPLACE, t->window,
		                    t->property, xsel.atoms[ATOM_INCR], 32, 1, &value);
		send_answer(&t->answer, true);
		xcb_flush(xsel.connection);
		return;
	}
	xcb_change_property(xsel.connection, XCB_PROP_MODE_REPLACE, t->window,
	                    t->property, t->type, 8, t->length, t->buffer);
	if (!t->incr) {
		send_answer(&t->answer, true);
	}
	if (!t->incr || t->length == 0) {
		transfer_end(t);
		return;
	}
	t->length = 0;
	t->ready = false;
	if (!t->ended && !watch(t, WL_EVENT_READABLE, &read_pipe)) {
		t->ended = true;
	}
	xcb_flush(xsel.connection);
}

/* UTF-8 to Latin-1, in place */
static size_t
to_latin1(struct transfer *t, uint8_t *s, size_t length)
{
	size_t i, n = 0;

	for (i = 0; i < length; ++i) {
		if (s[i] >= 0xc0) {
			t->skip = s[i] > 0xc3;
			t->lead = s[i];
			if (t->skip) {
				s[n++] = '?';
			}
		} else if (s[i] < 0x80) {
			s[n++] = s[i];
		} else if (!t->skip) {
			s[n++] = t->lead << 6 | (s[i] & 0x3f);
		}
	}
	return n;
}

static int
read_pipe(int fd, uint32_t mask, void *data)
{
	struct transfer *t = data;
	ssize_t n;

	n = read(t->fd, t->buffer + t->length, CHUNK - t->length);
	if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
		return 0;
	}
	wl_event_source_timer_update(t->timer, PATIENCE_MS);
	if (n > 0) {
		t->length += t->latin1 ? to_latin1(t, t->buffer + t->length, n)
		                       : (size_t)n;
		if (t->length < CHUNK) {
			return 0;
		}
	} else {
		t->ended = true;
	}
	watch(t, 0, NULL);
	if (!t->incr || t->ready) {
		put_piece(t);
	}
	return 0;
}

static void
handle_property(xcb_property_notify_event_t *event)
{
	struct transfer *t, *tmp;

	wl_list_for_each_safe(t, tmp, &xsel.transfers, link)
	{
		if (t->window != event->window || t->property != event->atom ||
		    t->incoming != (event->state == XCB_PROPERTY_NEW_VALUE)) {
			continue;
		}
		if (t->incoming) {
			if (t->state == WAITING) {
				get_piece(t);
			} else if (t->state != ASKED) {
				t->ready = true;
			}
		} else if (t->incr) {
			wl_event_source_timer_update(t->timer, PATIENCE_MS);
			t->ready = true;
			if (!t->source) {
				put_piece(t);
			}
		}
	}
}

static void
handle_destroy(xcb_window_t window)
{
	struct transfer *t, *tmp;

	wl_list_for_each_safe(t, tmp, &xsel.transfers, link)
	{
		if (!t->incoming && t->window == window) {
			transfer_end(t);
		}
	}
}

/* }}} */

/* From X11 {{{ */

void
xdata_free(struct xdata *data)
{
	if (data->selection->coming == data) {
		data->selection->coming = NULL;
	}
	xselection_forget(data);
	data_finalize(&data->data);
	wl_array_release(&data->targets);
	free(data);
}

static void
xdata_cancelled(struct data *base)
{
	struct xdata *data = wl_container_of(base, data, data);

	xdata_free(data);
}

static void
ignore_target(struct data *data, const char *mime_type)
{
}

static void
ignore_action(struct data *data, uint32_t action)
{
}

static void
ignore(struct data *data)
{
}

static const struct data_impl xdata_impl = {
    .send = xdata_send,
    .cancelled = xdata_cancelled,
    .target = ignore_target,
    .action = ignore_action,
    .dropped = ignore,
    .finished = ignore,
};

struct xdata *
xdata_new(struct xselection *selection, const struct data_impl *impl,
          void (*ready)(struct xdata *))
{
	struct xdata *data = calloc(1, sizeof(*data));

	if (data) {
		data_initialize(&data->data, impl);
		wl_array_init(&data->targets);
		data->selection = selection;
		data->ready = ready;
	}
	return data;
}

static void
add_target(struct xdata *data, const char *mime_type, xcb_atom_t target)
{
	char **name;
	xcb_atom_t *to;

	wl_array_for_each(name, &data->data.mime_types)
	{
		if (strcmp(*name, mime_type) == 0) {
			return;
		}
	}
	if ((to = wl_array_add(&data->targets, sizeof(*to)))) {
		*to = target;
		if (!data_add_mime_type(&data->data, mime_type)) {
			data->targets.size -= sizeof(*to);
		}
	}
}

static void
handle_name(void *owner, unsigned target, void *r)
{
	struct xdata *data = owner;
	xcb_get_atom_name_reply_t *reply = r;
	char name[256];

	if (reply) {
		snprintf(name, sizeof(name), "%.*s", xcb_get_atom_name_name_length(reply),
		         xcb_get_atom_name_name(reply));
		if (strchr(name, '/')) {
			add_target(data, name, target);
		}
	}
	if (--data->unnamed > 0) {
		return;
	}
	if (data->text) {
		add_target(data, UTF8_MIME, data->text);
		add_target(data, TEXT_MIME, data->text);
	}
	data->ready(data);
}

static void
set_selection(struct xdata *data)
{
	data->selection->coming = NULL;
	data_device_set_selection(swc.seat->data_device,
	                          data->selection - xsel.selections, &data->data);
}

/* Leads to data->ready, unless there are none. */
void
xdata_name_targets(struct xdata *data, const xcb_atom_t *targets, unsigned n)
{
	unsigned i;

	for (i = 0; i < n; ++i) {
		if (targets[i] == XCB_ATOM_NONE) {
			continue;
		}
		if (targets[i] == xsel.atoms[ATOM_UTF8_STRING] ||
		    (targets[i] == XCB_ATOM_STRING && !data->text)) {
			data->text = targets[i];
		}
		if (xselection_expect(
		        xcb_get_atom_name(xsel.connection, targets[i]).sequence,
		        &handle_name, data, targets[i])) {
			++data->unnamed;
		}
	}
	xcb_flush(xsel.connection);
}

static void
handle_targets(void *owner, unsigned index, void *r)
{
	struct xdata *data = owner;
	xcb_get_property_reply_t *reply = r;

	if (reply && reply->type == XCB_ATOM_ATOM && reply->format == 32) {
		xdata_name_targets(data, xcb_get_property_value(reply),
		                   xcb_get_property_value_length(reply) / 4);
	}
	if (!data->unnamed) {
		data_device_set_selection(swc.seat->data_device,
		                          data->selection - xsel.selections, NULL);
		xdata_free(data);
	}
}

/* What it was sending ends with what we have. */
static void
owner_died(struct xselection *selection)
{
	struct transfer *t, *tmp;

	wl_list_for_each_safe(t, tmp, &xsel.transfers, link)
	{
		if (t->incoming && t->selection == selection->atom) {
			if (t->state == ASKED || t->state == WAITING) {
				transfer_end(t);
			} else {
				t->incr = false;
			}
		}
	}
}

static void
handle_owner(xcb_xfixes_selection_notify_event_t *event)
{
	struct xselection *selection = xsel.selections;
	struct xdata *data;

	while (selection->atom != event->selection) {
		if (++selection == xsel.selections + XSELECTIONS) {
			return;
		}
	}
	selection->time = event->selection_timestamp;
	if (event->owner == XCB_NONE &&
	    event->subtype != XCB_XFIXES_SELECTION_EVENT_SET_SELECTION_OWNER) {
		owner_died(selection);
	}
	if (selection == &xsel.selections[DND]) {
		xdnd_owner(event);
		return;
	}
	if (selection->coming) {
		xdata_free(selection->coming);
	}
	if (event->owner == xsel.window) {
		return;
	}
	if (event->owner == XCB_NONE) {
		struct data *now =
		    swc.seat->data_device->selections[selection - xsel.selections].data;

		if (now && now->impl == &xdata_impl) {
			data_device_set_selection(swc.seat->data_device,
			                          selection - xsel.selections, NULL);
		}
		return;
	}
	if (!(data = xdata_new(selection, &xdata_impl, &set_selection))) {
		return;
	}
	selection->coming = data;
	xcb_convert_selection(xsel.connection, xsel.window, selection->atom,
	                      xsel.atoms[ATOM_TARGETS], selection->atom,
	                      selection->time);
}

static void
handle_answer(xcb_selection_notify_event_t *event)
{
	struct xselection *selection;
	struct transfer *t;

	wl_list_for_each(t, &xsel.transfers, link)
	{
		if (t->incoming && t->window == event->requestor) {
			if (event->property == XCB_ATOM_NONE || t->state != ASKED) {
				transfer_end(t);
			} else {
				get_piece(t);
			}
			return;
		}
	}
	if (event->requestor != xsel.window) {
		return;
	}
	for (selection = xsel.selections; selection < xsel.selections + SELECTIONS;
	     ++selection) {
		/* not of an owner before this one */
		if (selection->atom == event->selection && selection->coming &&
		    (event->time == selection->time || !event->time)) {
			if (event->property == XCB_ATOM_NONE) {
				handle_targets(selection->coming, 0, NULL);
			} else {
				xselection_expect(xcb_get_property(xsel.connection, true, xsel.window,
				                        event->property, XCB_ATOM_ATOM, 0, 1024)
				           .sequence,
				       &handle_targets, selection->coming, 0);
			}
		}
	}
}

/* }}} */

/* To X11 {{{ */

static struct data *
wayland_data(struct xselection *selection)
{
	struct data *data;

	if (selection == &xsel.selections[DND]) {
		return selection->dragged;
	}
	data = swc.seat->data_device->selections[selection - xsel.selections].data;
	return data && data->impl != &xdata_impl ? data : NULL;
}

static void
handle_target(void *owner, unsigned index, void *data)
{
	struct xselection *selection = owner;
	xcb_intern_atom_reply_t *reply = data;

	((xcb_atom_t *)selection->targets.data)[index] =
	    reply ? reply->atom : XCB_ATOM_NONE;
}

void
xselection_claim(struct xselection *selection)
{
	struct data *data = wayland_data(selection);
	char **name;
	xcb_atom_t *target;
	unsigned n = 0;

	xselection_forget(selection);
	selection->targets.size = 0;
	if (data) {
		if (selection->coming) {
			xdata_free(selection->coming);
		}
		wl_array_for_each(name, &data->mime_types)
		{
			if (!(target =
			          wl_array_add(&selection->targets, sizeof(*target)))) {
				break;
			}
			*target = XCB_ATOM_NONE;
			xselection_expect(xcb_intern_atom(xsel.connection, false, strlen(*name), *name)
			           .sequence,
			       &handle_target, selection, n++);
		}
		xcb_set_selection_owner(xsel.connection, xsel.window, selection->atom,
		                        XCB_CURRENT_TIME);
	} else if (selection == &xsel.selections[DND] ||
	           (!selection->coming &&
	            !swc.seat->data_device->selections[selection - xsel.selections]
	                 .data)) {
		/* with the time, not to take it from an owner newer than that */
		xcb_set_selection_owner(xsel.connection, XCB_NONE, selection->atom,
		                        selection->time);
	}
	xcb_flush(xsel.connection);
}

static void
handle_selection_changed(struct wl_listener *listener, void *data)
{
	struct event *event = data;

	xselection_claim(&xsel.selections[*(enum selection_kind *)event->data]);
}

/* The type that is asked for with target, or NULL. */
static const char *
type_for(struct xselection *selection, struct data *data, xcb_atom_t target)
{
	static const char *const texts[] = {UTF8_MIME, "UTF8_STRING", TEXT_MIME};
	xcb_atom_t *targets = selection->targets.data;
	unsigned i, n = selection->targets.size / sizeof(*targets);
	char **name;

	if (target == XCB_ATOM_NONE) {
		return NULL;
	}
	if (target == xsel.atoms[ATOM_UTF8_STRING] || target == xsel.atoms[ATOM_TEXT] ||
	    target == XCB_ATOM_STRING) {
		for (i = 0; i < ARRAY_LENGTH(texts); ++i) {
			wl_array_for_each(name, &data->mime_types)
			{
				if (strcmp(*name, texts[i]) == 0) {
					return texts[i];
				}
			}
		}
	}
	for (i = 0; i < n; ++i) {
		if (targets[i] == target) {
			return ((char **)data->mime_types.data)[i];
		}
	}
	return NULL;
}

static bool
answer_targets(struct xselection *selection, struct data *data,
               xcb_window_t requestor, xcb_atom_t property)
{
	const xcb_atom_t texts[] = {xsel.atoms[ATOM_UTF8_STRING], xsel.atoms[ATOM_TEXT],
	                            XCB_ATOM_STRING};
	struct wl_array all;
	xcb_atom_t *to;
	bool text = type_for(selection, data, XCB_ATOM_STRING);
	size_t size = selection->targets.size;

	wl_array_init(&all);
	if (!(to = wl_array_add(&all, (text ? 5 : 2) * sizeof(*to) + size))) {
		return false;
	}
	*to++ = xsel.atoms[ATOM_TARGETS];
	*to++ = xsel.atoms[ATOM_TIMESTAMP];
	if (text) {
		memcpy(to, texts, sizeof(texts));
		to += ARRAY_LENGTH(texts);
	}
	if (size) {
		memcpy(to, selection->targets.data, size);
	}
	xcb_change_property(xsel.connection, XCB_PROP_MODE_REPLACE, requestor, property,
	                    XCB_ATOM_ATOM, 32, all.size / sizeof(*to), all.data);
	wl_array_release(&all);
	return true;
}

static void
handle_request(xcb_selection_request_event_t *event)
{
	struct xselection *selection = xsel.selections;
	struct data *data;
	struct transfer *t;
	const char *type;
	int fds[2];
	xcb_selection_notify_event_t answer = {
	    .response_type = XCB_SELECTION_NOTIFY,
	    .time = event->time,
	    .requestor = event->requestor,
	    .selection = event->selection,
	    .target = event->target,
	    .property = event->property ? event->property : event->target,
	};

	/* the atoms were asked for before we got the selection */
	xselection_replies();
	while (selection->atom != event->selection) {
		if (++selection == xsel.selections + XSELECTIONS) {
			goto refuse;
		}
	}
	if (!(data = wayland_data(selection)) || compositor_locked()) {
		goto refuse;
	}
	if (event->target == xsel.atoms[ATOM_TARGETS]) {
		if (!answer_targets(selection, data, answer.requestor,
		                    answer.property)) {
			goto refuse;
		}
	} else if (event->target == xsel.atoms[ATOM_TIMESTAMP]) {
		xcb_change_property(xsel.connection, XCB_PROP_MODE_REPLACE,
		                    answer.requestor, answer.property, XCB_ATOM_INTEGER,
		                    32, 1, &selection->time);
	} else {
		if (!(type = type_for(selection, data, event->target)) ||
		    pipe2(fds, O_CLOEXEC) != 0) {
			goto refuse;
		}
		if (!(t = transfer_new(false, fds[0]))) {
			close(fds[1]);
			goto refuse;
		}
		t->window = answer.requestor;
		t->selection = selection->atom;
		t->property = answer.property;
		t->type = event->target == xsel.atoms[ATOM_TEXT]
		              ? xsel.atoms[ATOM_UTF8_STRING]
		              : event->target;
		t->latin1 = event->target == XCB_ATOM_STRING;
		t->answer = answer;
		if (!watch(t, WL_EVENT_READABLE, &read_pipe)) {
			transfer_end(t);
			close(fds[1]);
			goto refuse;
		}
		data->impl->send(data, type, fds[1]);
		close(fds[1]);
		return;
	}
	send_answer(&answer, true);
	return;

refuse:
	send_answer(&answer, false);
}

/* }}} */

void
xselection_event(xcb_generic_event_t *event)
{
	uint8_t type = event->response_type & ~0x80;

	if (type == XCB_PROPERTY_NOTIFY) {
		handle_property((xcb_property_notify_event_t *)event);
	} else if (type == XCB_DESTROY_NOTIFY) {
		handle_destroy(((xcb_destroy_notify_event_t *)event)->window);
		xdnd_destroyed(((xcb_destroy_notify_event_t *)event)->window);
	} else if (type == XCB_CLIENT_MESSAGE) {
		xdnd_message((xcb_client_message_event_t *)event);
	} else if (type == XCB_SELECTION_NOTIFY) {
		handle_answer((xcb_selection_notify_event_t *)event);
	} else if (type == XCB_SELECTION_REQUEST) {
		handle_request((xcb_selection_request_event_t *)event);
	} else if (type == xsel.xfixes + XCB_XFIXES_SELECTION_NOTIFY) {
		handle_owner((xcb_xfixes_selection_notify_event_t *)event);
	}
}

bool
xselection_initialize(xcb_connection_t *connection, xcb_window_t root,
                      xcb_window_t window)
{
	const xcb_query_extension_reply_t *extension;
	xcb_xfixes_query_version_reply_t *version;
	xcb_intern_atom_cookie_t cookies[XATOMS];
	xcb_intern_atom_reply_t *reply;
	unsigned i;

	xsel.connection = connection;
	xsel.root = root;
	xsel.window = window;
	wl_list_init(&xsel.replies);
	wl_list_init(&xsel.transfers);

	extension = xcb_get_extension_data(connection, &xcb_xfixes_id);
	if (!extension || !extension->present) {
		return false;
	}
	xsel.xfixes = extension->first_event;
	version = xcb_xfixes_query_version_reply(
	    connection, xcb_xfixes_query_version(connection, 1, 0), NULL);
	if (!version) {
		return false;
	}
	free(version);

	for (i = 0; i < XATOMS; ++i) {
		cookies[i] = xcb_intern_atom(connection, false, strlen(atom_names[i]),
		                             atom_names[i]);
	}
	for (i = 0; i < XATOMS; ++i) {
		reply = xcb_intern_atom_reply(connection, cookies[i], NULL);
		xsel.atoms[i] = reply ? reply->atom : XCB_ATOM_NONE;
		free(reply);
	}

	xsel.selections[CLIPBOARD].atom = xsel.atoms[ATOM_CLIPBOARD];
	xsel.selections[DND].atom = xsel.atoms[ATOM_XDND_SELECTION];
	xsel.selections[PRIMARY].atom = XCB_ATOM_PRIMARY;
	for (i = 0; i < XSELECTIONS; ++i) {
		xcb_xfixes_select_selection_input(
		    connection, window, xsel.selections[i].atom,
		    XCB_XFIXES_SELECTION_EVENT_MASK_SET_SELECTION_OWNER |
		        XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_WINDOW_DESTROY |
		        XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_CLIENT_CLOSE);
		if (wayland_data(&xsel.selections[i])) {
			xselection_claim(&xsel.selections[i]);
		}
	}
	xdnd_initialize();
	xsel.selection_listener.notify = &handle_selection_changed;
	wl_signal_add(&swc.seat->data_device->event_signal, &xsel.selection_listener);

	return true;
}

void
xselection_finalize(void)
{
	struct transfer *t, *tmp;
	struct data *data;
	unsigned i;

	if (!xsel.selection_listener.notify) {
		return;
	}
	wl_list_remove(&xsel.selection_listener.link);
	xsel.selection_listener.notify = NULL;
	xdnd_finalize();
	wl_list_for_each_safe(t, tmp, &xsel.transfers, link) transfer_end(t);
	for (i = 0; i < SELECTIONS; ++i) {
		data = swc.seat->data_device->selections[i].data;
		if (data && data->impl == &xdata_impl) {
			data_device_set_selection(swc.seat->data_device, i, NULL);
		}
		if (xsel.selections[i].coming) {
			xdata_free(xsel.selections[i].coming);
		}
		xselection_forget(&xsel.selections[i]);
		wl_array_release(&xsel.selections[i].targets);
		wl_array_init(&xsel.selections[i].targets);
	}
}
