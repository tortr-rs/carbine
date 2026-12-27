/* swc: libswc/xdg_shell.c
 *
 * Copyright (c) 2014, 2018 Michael Forney
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "xdg_shell.h"
#include "compositor.h"
#include "internal.h"
#include "screen.h"
#include "seat.h"
#include "surface.h"
#include "util.h"
#include "window.h"

#include "xdg-shell-server-protocol.h"
#include <assert.h>
#include <stdlib.h>
#include <wayland-server.h>

struct xdg_surface {
	struct wl_resource *resource, *role;
	struct surface *surface;
	struct wl_listener surface_destroy_listener, role_destroy_listener;
	uint32_t configure_serial;
};

struct xdg_positioner {
	int32_t width, height;
	int32_t anchor_x, anchor_y;
	int32_t anchor_width, anchor_height;
	enum xdg_positioner_anchor anchor;
	enum xdg_positioner_gravity gravity;
	enum xdg_positioner_constraint_adjustment constraint;
	int32_t offset_x, offset_y;
};

struct xdg_toplevel {
	struct window window;
	struct wl_resource *resource;
	struct xdg_surface *xdg_surface;
	struct wl_listener surface_commit_listener;
	bool configured;
	uint32_t wanted; /* states asked for before there was a window */
};

struct xdg_popup {
	struct wl_resource *resource;
	struct xdg_surface *xdg_surface;
	struct xdg_positioner positioner;
	struct compositor_view *view;
	struct wl_listener surface_commit_listener;
	bool configured;
	struct wl_list grab_link; /* empty without a grab */
};

/* those with a grab, topmost first */
static struct wl_list grabs = {&grabs, &grabs};

/* xdg_positioner */
static void
destroy_positioner(struct wl_resource *resource)
{
	struct xdg_positioner *positioner = wl_resource_get_user_data(resource);

	free(positioner);
}

static void
set_size(struct wl_client *client, struct wl_resource *resource, int32_t width,
         int32_t height)
{
	struct xdg_positioner *positioner = wl_resource_get_user_data(resource);

	if (width <= 0 || height <= 0) {
		wl_resource_post_error(resource, XDG_POSITIONER_ERROR_INVALID_INPUT,
		                       "invalid size");
		return;
	}
	positioner->width = width;
	positioner->height = height;
}

static void
set_anchor_rect(struct wl_client *client, struct wl_resource *resource,
                int32_t x, int32_t y, int32_t width, int32_t height)
{
	struct xdg_positioner *positioner = wl_resource_get_user_data(resource);

	if (width <= 0 || height <= 0) {
		wl_resource_post_error(resource, XDG_POSITIONER_ERROR_INVALID_INPUT,
		                       "invalid anchor size");
		return;
	}
	positioner->anchor_x = x;
	positioner->anchor_y = y;
	positioner->anchor_width = width;
	positioner->anchor_height = height;
}

static void
set_anchor(struct wl_client *client, struct wl_resource *resource,
           uint32_t anchor)
{
	struct xdg_positioner *positioner = wl_resource_get_user_data(resource);

	positioner->anchor = anchor;
}

static void
set_gravity(struct wl_client *client, struct wl_resource *resource,
            uint32_t gravity)
{
	struct xdg_positioner *positioner = wl_resource_get_user_data(resource);

	positioner->gravity = gravity;
}

static void
set_constraint_adjustment(struct wl_client *client,
                          struct wl_resource *resource, uint32_t constraint)
{
	struct xdg_positioner *positioner = wl_resource_get_user_data(resource);

	positioner->constraint = constraint;
}

static void
set_offset(struct wl_client *client, struct wl_resource *resource, int32_t x,
           int32_t y)
{
	struct xdg_positioner *positioner = wl_resource_get_user_data(resource);

	positioner->offset_x = x;
	positioner->offset_y = y;
}

/* Popups are placed once, from where the parent is. */
static void
set_reactive(struct wl_client *client, struct wl_resource *resource)
{
}

static void
set_parent_size(struct wl_client *client, struct wl_resource *resource,
                int32_t width, int32_t height)
{
}

static void
set_parent_configure(struct wl_client *client, struct wl_resource *resource,
                     uint32_t serial)
{
}

static const struct xdg_positioner_interface positioner_impl = {
    .destroy = destroy_resource,
    .set_size = set_size,
    .set_anchor_rect = set_anchor_rect,
    .set_anchor = set_anchor,
    .set_gravity = set_gravity,
    .set_constraint_adjustment = set_constraint_adjustment,
    .set_offset = set_offset,
    .set_reactive = set_reactive,
    .set_parent_size = set_parent_size,
    .set_parent_configure = set_parent_configure,
};

static struct swc_rectangle
unconstrained_position(const struct xdg_positioner *positioner)
{
	struct swc_rectangle r = {
	    .x = positioner->offset_x,
	    .y = positioner->offset_y,
	    .width = positioner->width,
	    .height = positioner->height,
	};

	switch (positioner->anchor) {
	case XDG_POSITIONER_ANCHOR_TOP:
	case XDG_POSITIONER_ANCHOR_TOP_LEFT:
	case XDG_POSITIONER_ANCHOR_TOP_RIGHT:
		r.y += positioner->anchor_y;
		break;
	case XDG_POSITIONER_ANCHOR_BOTTOM:
	case XDG_POSITIONER_ANCHOR_BOTTOM_LEFT:
	case XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT:
		r.y += positioner->anchor_y + positioner->anchor_height;
		break;
	default:
		r.y += positioner->anchor_y + positioner->anchor_height / 2;
	}
	switch (positioner->anchor) {
	case XDG_POSITIONER_ANCHOR_LEFT:
	case XDG_POSITIONER_ANCHOR_TOP_LEFT:
	case XDG_POSITIONER_ANCHOR_BOTTOM_LEFT:
		r.x += positioner->anchor_x;
		break;
	case XDG_POSITIONER_ANCHOR_RIGHT:
	case XDG_POSITIONER_ANCHOR_TOP_RIGHT:
	case XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT:
		r.x += positioner->anchor_x + positioner->anchor_width;
		break;
	default:
		r.x += positioner->anchor_x + positioner->anchor_width / 2;
	}

	switch (positioner->gravity) {
	case XDG_POSITIONER_GRAVITY_TOP:
	case XDG_POSITIONER_GRAVITY_TOP_LEFT:
	case XDG_POSITIONER_GRAVITY_TOP_RIGHT:
		r.y -= r.height;
		break;
	case XDG_POSITIONER_GRAVITY_BOTTOM:
	case XDG_POSITIONER_GRAVITY_BOTTOM_LEFT:
	case XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT:
		break;
	default:
		r.y -= r.height / 2;
	}
	switch (positioner->gravity) {
	case XDG_POSITIONER_GRAVITY_LEFT:
	case XDG_POSITIONER_GRAVITY_TOP_LEFT:
	case XDG_POSITIONER_GRAVITY_BOTTOM_LEFT:
		r.x -= r.width;
		break;
	case XDG_POSITIONER_GRAVITY_RIGHT:
	case XDG_POSITIONER_GRAVITY_TOP_RIGHT:
	case XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT:
		break;
	default:
		r.x -= r.width / 2;
	}

	return r;
}

/* anchors and gravities by their sides: top 1, bottom 2, left 4, right 8 */
static const uint8_t sides[] = {0, 1, 2, 4, 8, 5, 6, 9, 10};

static uint32_t
mirror(uint32_t direction, uint8_t axis)
{
	uint8_t want;
	uint32_t i;

	if (direction >= ARRAY_LENGTH(sides)) {
		return direction;
	}
	want = sides[direction];
	if (want & axis) {
		want ^= axis;
	}
	for (i = 0; i < ARRAY_LENGTH(sides); ++i) {
		if (sides[i] == want) {
			return i;
		}
	}
	return direction;
}

/* how far a span is outside of another */
static int32_t
overflow(int32_t start, int32_t length, int32_t low, int32_t high)
{
	return MAX(low - start, 0) + MAX(start + length - high, 0);
}

static void
constrain(int32_t *start, uint32_t *length, int32_t low, int32_t high,
          int32_t flipped, bool flip, bool slide, bool resize)
{
	if (!overflow(*start, *length, low, high)) {
		return;
	}
	if (flip && !overflow(flipped, *length, low, high)) {
		*start = flipped;
		return;
	}
	if (slide) {
		*start = MAX(MIN(*start, high - (int32_t)*length), low);
	}
	if (resize && overflow(*start, *length, low, high)) {
		int32_t end = MIN(*start + (int32_t)*length, high);

		*start = MAX(*start, low);
		*length = MAX(end - *start, 1);
	}
}

/* Relative to the parent, and inside the parent's screen. */
static struct swc_rectangle
calculate_position(const struct xdg_positioner *positioner,
                   const struct swc_rectangle *parent)
{
	struct swc_rectangle r = unconstrained_position(positioner), fx, fy;
	struct xdg_positioner flipped = *positioner;
	struct screen *screen, *s;
	const struct swc_rectangle *g;
	uint32_t c = positioner->constraint;

	screen = wl_container_of(swc.screens.next, screen, link);
	wl_list_for_each(s, &swc.screens, link)
	{
		if (rectangle_contains_point(&s->base.geometry, parent->x + r.x,
		                             parent->y + r.y)) {
			screen = s;
		}
	}
	g = &screen->base.geometry;

	flipped.anchor = mirror(positioner->anchor, 4 | 8);
	flipped.gravity = mirror(positioner->gravity, 4 | 8);
	flipped.offset_x = -positioner->offset_x;
	fx = unconstrained_position(&flipped);
	flipped = *positioner;
	flipped.anchor = mirror(positioner->anchor, 1 | 2);
	flipped.gravity = mirror(positioner->gravity, 1 | 2);
	flipped.offset_y = -positioner->offset_y;
	fy = unconstrained_position(&flipped);

	constrain(&r.x, &r.width, g->x - parent->x,
	          g->x + (int32_t)g->width - parent->x, fx.x,
	          c & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_X,
	          c & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X,
	          c & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_X);
	constrain(&r.y, &r.height, g->y - parent->y,
	          g->y + (int32_t)g->height - parent->y, fy.y,
	          c & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y,
	          c & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y,
	          c & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_Y);
	return r;
}

/* xdg_toplevel */
static void
destroy_toplevel(struct wl_resource *resource)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);

	wl_list_remove(&toplevel->surface_commit_listener.link);
	window_finalize(&toplevel->window);
	free(toplevel);
}

static uint32_t
send_configure(struct xdg_toplevel *toplevel, uint32_t width, uint32_t height)
{
	uint32_t serial = wl_display_next_serial(swc.display), list[4], n = 0;
	struct wl_array states = {.data = list};

	if (toplevel->window.focused) {
		list[n++] = XDG_TOPLEVEL_STATE_ACTIVATED;
	}
	if (toplevel->window.state & SWC_WINDOW_MAXIMIZED) {
		list[n++] = XDG_TOPLEVEL_STATE_MAXIMIZED;
	}
	if (toplevel->window.state & SWC_WINDOW_FULLSCREEN) {
		list[n++] = XDG_TOPLEVEL_STATE_FULLSCREEN;
	}
	if (toplevel->window.state & SWC_WINDOW_RESIZING) {
		list[n++] = XDG_TOPLEVEL_STATE_RESIZING;
	}
	states.size = n * sizeof(list[0]);
	xdg_toplevel_send_configure(toplevel->resource, width, height, &states);
	xdg_surface_send_configure(toplevel->xdg_surface->resource, serial);

	return serial;
}

static void
configure(struct window *window, uint32_t width, uint32_t height)
{
	struct xdg_toplevel *toplevel = wl_container_of(window, toplevel, window);

	window->configure.acknowledged = false;
	window->configure.width = width;
	window->configure.height = height;
	toplevel->xdg_surface->configure_serial =
	    send_configure(toplevel, width, height);
}

static void
set_state(struct window *window)
{
	struct xdg_toplevel *toplevel = wl_container_of(window, toplevel, window);
	struct swc_rectangle *g = &window->view->base.geometry;

	if (!toplevel->configured) {
		return;
	}
	if (window->configure.pending) {
		send_configure(toplevel, window->configure.width,
		               window->configure.height);
	} else {
		send_configure(toplevel, g->width, g->height);
	}
}

static void
close_(struct window *window)
{
	struct xdg_toplevel *toplevel = wl_container_of(window, toplevel, window);

	xdg_toplevel_send_close(toplevel->resource);
}

static const struct window_impl toplevel_window_impl = {
    .configure = configure,
    .focus = set_state,
    .unfocus = set_state,
    .close = close_,
    .set_state = set_state,
};

static void
set_parent(struct wl_client *client, struct wl_resource *resource,
           struct wl_resource *parent_resource)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource),
	                    *parent = NULL;

	if (parent_resource) {
		parent = wl_resource_get_user_data(parent_resource);
	}
	window_set_parent(&toplevel->window, parent ? &parent->window : NULL);
}

static void
set_title(struct wl_client *client, struct wl_resource *resource,
          const char *title)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);
	window_set_title(&toplevel->window, title, -1);
}

static void
set_app_id(struct wl_client *client, struct wl_resource *resource,
           const char *app_id)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);
	window_set_app_id(&toplevel->window, app_id);
}

static void
show_window_menu(struct wl_client *client, struct wl_resource *resource,
                 struct wl_resource *seat, uint32_t serial, int32_t x,
                 int32_t y)
{
}

static void
move(struct wl_client *client, struct wl_resource *resource,
     struct wl_resource *seat, uint32_t serial)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);
	struct button *button;

	button = pointer_get_button(swc.seat->pointer, serial);
	if (button) {
		window_begin_move(&toplevel->window, button);
	}
}

static void
resize(struct wl_client *client, struct wl_resource *resource,
       struct wl_resource *seat, uint32_t serial, uint32_t edges)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);
	struct button *button;

	button = pointer_get_button(swc.seat->pointer, serial);
	if (button) {
		window_begin_resize(&toplevel->window, edges, button);
	}
}

static void
set_max_size(struct wl_client *client, struct wl_resource *resource,
             int32_t width, int32_t height)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);

	toplevel->window.base.max_width = MAX(width, 0);
	toplevel->window.base.max_height = MAX(height, 0);
}

static void
set_min_size(struct wl_client *client, struct wl_resource *resource,
             int32_t width, int32_t height)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);

	toplevel->window.base.min_width = MAX(width, 0);
	toplevel->window.base.min_height = MAX(height, 0);
}

static void
want_state(struct wl_resource *resource, uint32_t state, bool on)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);
	struct window *window = &toplevel->window;

	if (!window->managed) {
		toplevel->wanted = on ? toplevel->wanted | state
		                      : toplevel->wanted & ~state;
	} else if (state == SWC_WINDOW_MAXIMIZED && window->handler->maximize) {
		window->handler->maximize(window->handler_data, on);
	} else if (state == SWC_WINDOW_FULLSCREEN && window->handler->fullscreen) {
		window->handler->fullscreen(window->handler_data, on);
	}
}

static void
set_maximized(struct wl_client *client, struct wl_resource *resource)
{
	want_state(resource, SWC_WINDOW_MAXIMIZED, true);
}

static void
unset_maximized(struct wl_client *client, struct wl_resource *resource)
{
	want_state(resource, SWC_WINDOW_MAXIMIZED, false);
}

static void
set_fullscreen(struct wl_client *client, struct wl_resource *resource,
               struct wl_resource *output)
{
	want_state(resource, SWC_WINDOW_FULLSCREEN, true);
}

static void
unset_fullscreen(struct wl_client *client, struct wl_resource *resource)
{
	want_state(resource, SWC_WINDOW_FULLSCREEN, false);
}

static void
set_minimized(struct wl_client *client, struct wl_resource *resource)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);
	struct window *window = &toplevel->window;

	if (window->handler->minimize) {
		window->handler->minimize(window->handler_data);
	}
}

static const struct xdg_toplevel_interface toplevel_impl = {
    .destroy = destroy_resource,
    .set_parent = set_parent,
    .set_title = set_title,
    .set_app_id = set_app_id,
    .show_window_menu = show_window_menu,
    .move = move,
    .resize = resize,
    .set_max_size = set_max_size,
    .set_min_size = set_min_size,
    .set_maximized = set_maximized,
    .unset_maximized = unset_maximized,
    .set_fullscreen = set_fullscreen,
    .unset_fullscreen = unset_fullscreen,
    .set_minimized = set_minimized,
};

static void
handle_toplevel_commit(struct wl_listener *listener, void *data)
{
	struct xdg_toplevel *toplevel =
	    wl_container_of(listener, toplevel, surface_commit_listener);
	struct window *window = &toplevel->window;

	window_answered(window);
	if (window->view->base.buffer) {
		if (!window->managed) {
			window_manage(window);
			if (toplevel->wanted) {
				want_state(toplevel->resource, toplevel->wanted, true);
				toplevel->wanted = 0;
			}
		}
	} else if (window->managed) {
		window_unmanage(window);
		toplevel->configured = false;
	} else if (!toplevel->configured) {
		toplevel->configured = true;
		send_configure(toplevel, 0, 0);
	}
}

static struct xdg_toplevel *
xdg_toplevel_new(struct wl_client *client, uint32_t version, uint32_t id,
                 struct xdg_surface *xdg_surface)
{
	struct xdg_toplevel *toplevel;

	toplevel = calloc(1, sizeof(*toplevel));
	if (!toplevel) {
		return NULL;
	}
	toplevel->xdg_surface = xdg_surface;
	if (!window_initialize(&toplevel->window, &toplevel_window_impl,
	                       xdg_surface->surface)) {
		goto error0;
	}
	/* until it asks for ours, by one of the decoration protocols */
	toplevel->window.base.client_decorated =
	    !xdg_surface->surface->server_decorated;
	toplevel->resource =
	    wl_resource_create(client, &xdg_toplevel_interface, version, id);
	if (!toplevel->resource) {
		goto error1;
	}
	surface_set_role(xdg_surface->surface, toplevel->resource);
	toplevel->surface_commit_listener.notify = &handle_toplevel_commit;
	wl_signal_add(&xdg_surface->surface->signal.commit,
	              &toplevel->surface_commit_listener);
	wl_resource_set_implementation(toplevel->resource, &toplevel_impl, toplevel,
	                               &destroy_toplevel);

	return toplevel;

error1:
	window_finalize(&toplevel->window);
error0:
	free(toplevel);
	return NULL;
}

struct window *
xdg_toplevel_window(struct wl_resource *resource)
{
	if (!wl_resource_instance_of(resource, &xdg_toplevel_interface,
	                             &toplevel_impl)) {
		return NULL;
	}
	return &((struct xdg_toplevel *)wl_resource_get_user_data(resource))->window;
}

/* xdg_popup */
static bool
grab_button(struct pointer_handler *handler, uint32_t time,
            struct button *button, uint32_t state)
{
	struct xdg_popup *popup, *tmp;
	struct compositor_view *view;

	if (compositor_locked()) {
		return false;
	}
	if (state != WL_POINTER_BUTTON_STATE_PRESSED) {
		return true; /* of a press that dismissed the popups */
	}
	popup = wl_container_of(grabs.next, popup, grab_link);
	view = compositor_view_at(wl_fixed_to_int(swc.seat->pointer->x),
	                          wl_fixed_to_int(swc.seat->pointer->y));
	if (view && wl_resource_get_client(view->surface->resource) ==
	                wl_resource_get_client(popup->resource)) {
		return false;
	}
	wl_list_for_each_safe(popup, tmp, &grabs, grab_link)
	    xdg_popup_send_popup_done(popup->resource);
	return true;
}

/* A menu can be used with one press: the pointer goes from one of the client's
 * surfaces to another while the button is down. */
static bool
grab_motion(struct pointer_handler *handler, uint32_t time, wl_fixed_t x,
            wl_fixed_t y)
{
	struct pointer *pointer = swc.seat->pointer;
	struct compositor_view *view;

	if (pointer->buttons.size > 0 && pointer->focus.view) {
		view = compositor_view_at(wl_fixed_to_int(x), wl_fixed_to_int(y));
		if (view && wl_resource_get_client(view->surface->resource) ==
		                pointer->focus.client) {
			pointer_set_focus(pointer, view);
		}
	}
	return false;
}

static struct pointer_handler grab_handler = {
    .motion = grab_motion,
    .button = grab_button,
};

static void
update_grab(void)
{
	static bool active;
	struct xdg_popup *popup;
	struct compositor_view *top = NULL;

	wl_list_for_each_reverse(popup, &grabs, grab_link)
	{
		if (popup->view->shown) {
			top = popup->view;
		}
	}
	if (active == wl_list_empty(&grabs)) {
		active = !active;
		if (active) {
			wl_list_insert(&swc.seat->pointer->handlers, &grab_handler.link);
		} else {
			wl_list_remove(&grab_handler.link);
		}
	}
	window_override_focus(WINDOW_FOCUS_POPUP, top);
}

static void
destroy_popup(struct wl_resource *resource)
{
	struct xdg_popup *popup = wl_resource_get_user_data(resource);

	wl_list_remove(&popup->grab_link);
	update_grab();
	wl_list_remove(&popup->surface_commit_listener.link);
	compositor_view_destroy(popup->view);
	free(popup);
}

static void
grab(struct wl_client *client, struct wl_resource *resource,
     struct wl_resource *seat, uint32_t serial)
{
	struct xdg_popup *popup = wl_resource_get_user_data(resource);
	struct xdg_popup *top;

	if (!wl_list_empty(&popup->grab_link)) {
		return;
	}
	if (!wl_list_empty(&grabs)) {
		top = wl_container_of(grabs.next, top, grab_link);
		if (wl_resource_get_client(top->resource) != client) {
			xdg_popup_send_popup_done(resource);
			return;
		}
	}
	wl_list_insert(&grabs, &popup->grab_link);
	update_grab();
}

static void
place_popup(struct xdg_popup *popup)
{
	struct swc_rectangle *parent = &popup->view->parent->base.geometry, rect;

	rect = calculate_position(&popup->positioner, parent);
	view_move(&popup->view->base, parent->x + rect.x, parent->y + rect.y);
	xdg_popup_send_configure(popup->resource, rect.x, rect.y, rect.width,
	                         rect.height);
	xdg_surface_send_configure(popup->xdg_surface->resource,
	                           wl_display_next_serial(swc.display));
}

static void
reposition(struct wl_client *client, struct wl_resource *resource,
           struct wl_resource *positioner, uint32_t token)
{
	struct xdg_popup *popup = wl_resource_get_user_data(resource);

	popup->positioner =
	    *(struct xdg_positioner *)wl_resource_get_user_data(positioner);
	if (popup->view->parent) {
		xdg_popup_send_repositioned(resource, token);
		place_popup(popup);
	}
}

static const struct xdg_popup_interface popup_impl = {
    .destroy = destroy_resource,
    .grab = grab,
    .reposition = reposition,
};

static void
handle_popup_commit(struct wl_listener *listener, void *data)
{
	struct xdg_popup *popup =
	    wl_container_of(listener, popup, surface_commit_listener);

	if (!popup->view->parent) {
		xdg_popup_send_popup_done(popup->resource);
		return;
	}
	if (!popup->configured) {
		popup->configured = true;
		place_popup(popup);
	}
	if (popup->view->shown != (popup->view->base.buffer != NULL)) {
		if (popup->view->shown) {
			compositor_view_hide(popup->view);
		} else {
			compositor_view_show(popup->view);
		}
		update_grab();
	}
}

bool
xdg_popup_set_parent(struct wl_resource *resource,
                     struct compositor_view *parent)
{
	struct xdg_popup *popup;

	if (!wl_resource_instance_of(resource, &xdg_popup_interface, &popup_impl)) {
		return false;
	}
	popup = wl_resource_get_user_data(resource);
	compositor_view_set_parent(popup->view, parent);
	return true;
}

static struct xdg_popup *
xdg_popup_new(struct wl_client *client, uint32_t version, uint32_t id,
              struct xdg_surface *xdg_surface, struct xdg_surface *parent,
              struct xdg_positioner *positioner)
{
	struct xdg_popup *popup;

	popup = calloc(1, sizeof(*popup));
	if (!popup) {
		return NULL;
	}
	popup->xdg_surface = xdg_surface;
	popup->positioner = *positioner;
	popup->view = compositor_create_view(xdg_surface->surface);
	if (!popup->view) {
		goto error0;
	}
	popup->view->popup = true;
	popup->resource =
	    wl_resource_create(client, &xdg_popup_interface, version, id);
	if (!popup->resource) {
		goto error1;
	}
	surface_set_role(xdg_surface->surface, popup->resource);
	wl_list_init(&popup->grab_link);
	popup->surface_commit_listener.notify = &handle_popup_commit;
	wl_signal_add(&xdg_surface->surface->signal.commit,
	              &popup->surface_commit_listener);
	wl_resource_set_implementation(popup->resource, &popup_impl, popup,
	                               &destroy_popup);
	/* that of a layer surface comes with its get_popup */
	if (parent) {
		compositor_view_set_parent(popup->view,
		                           compositor_view(parent->surface->view));
	}

	return popup;

error1:
	compositor_view_destroy(popup->view);
error0:
	free(popup);
	return NULL;
}

/* xdg_surface */
static void
get_toplevel(struct wl_client *client, struct wl_resource *resource,
             uint32_t id)
{
	struct xdg_surface *xdg_surface = wl_resource_get_user_data(resource);
	struct xdg_toplevel *toplevel;

	if (xdg_surface->role) {
		wl_resource_post_error(resource, XDG_WM_BASE_ERROR_ROLE,
		                       "surface already has a role");
		return;
	}
	if (xdg_surface->surface->role) {
		wl_resource_post_error(resource, XDG_WM_BASE_ERROR_ROLE,
		                       "surface already has a role");
		return;
	}
	toplevel = xdg_toplevel_new(client, wl_resource_get_version(resource), id,
	                            xdg_surface);
	if (!toplevel) {
		wl_client_post_no_memory(client);
		return;
	}
	xdg_surface->role = toplevel->resource;
	wl_resource_add_destroy_listener(xdg_surface->role,
	                                 &xdg_surface->role_destroy_listener);
}

static void
get_popup(struct wl_client *client, struct wl_resource *resource, uint32_t id,
          struct wl_resource *parent_resource,
          struct wl_resource *positioner_resource)
{
	struct xdg_surface *xdg_surface = wl_resource_get_user_data(resource);
	struct xdg_surface *parent =
	    parent_resource ? wl_resource_get_user_data(parent_resource) : NULL;
	struct xdg_positioner *positioner =
	    wl_resource_get_user_data(positioner_resource);
	struct xdg_popup *popup;

	if (xdg_surface->role) {
		wl_resource_post_error(resource, XDG_WM_BASE_ERROR_ROLE,
		                       "surface already has a role");
		return;
	}
	if (xdg_surface->surface->role) {
		wl_resource_post_error(resource, XDG_WM_BASE_ERROR_ROLE,
		                       "surface already has a role");
		return;
	}
	popup = xdg_popup_new(client, wl_resource_get_version(resource), id,
	                      xdg_surface, parent, positioner);
	if (!popup) {
		wl_client_post_no_memory(client);
		return;
	}
	xdg_surface->role = popup->resource;
	wl_resource_add_destroy_listener(xdg_surface->role,
	                                 &xdg_surface->role_destroy_listener);
}

static void
ack_configure(struct wl_client *client, struct wl_resource *resource,
              uint32_t serial)
{
	struct xdg_surface *xdg_surface = wl_resource_get_user_data(resource);
	struct window *window;

	if (xdg_surface->role &&
	    (window = xdg_toplevel_window(xdg_surface->role)) &&
	    (int32_t)(serial - xdg_surface->configure_serial) >= 0) {
		window->configure.acknowledged = true;
	}
}

static void
set_window_geometry(struct wl_client *client, struct wl_resource *resource,
                    int32_t x, int32_t y, int32_t width, int32_t height)
{
	(void)client;
	struct xdg_surface *xdg_surface = wl_resource_get_user_data(resource);
	struct surface *surface = xdg_surface->surface;

	if (width <= 0 || height <= 0) {
		wl_resource_post_error(resource, XDG_SURFACE_ERROR_INVALID_SIZE,
		                       "invalid window geometry");
		return;
	}
	surface->pending.commit |= SURFACE_COMMIT_GEOMETRY;
	surface->pending.window_x = x;
	surface->pending.window_y = y;
	surface->pending.window_width = width;
	surface->pending.window_height = height;
}

static const struct xdg_surface_interface xdg_surface_impl = {
    .destroy = destroy_resource,
    .get_toplevel = get_toplevel,
    .get_popup = get_popup,
    .ack_configure = ack_configure,
    .set_window_geometry = set_window_geometry,
};

static void
handle_surface_destroy(struct wl_listener *listener, void *data)
{
	struct xdg_surface *xdg_surface =
	    wl_container_of(listener, xdg_surface, surface_destroy_listener);

	wl_resource_destroy(xdg_surface->resource);
}

static void
handle_role_destroy(struct wl_listener *listener, void *data)
{
	struct xdg_surface *xdg_surface =
	    wl_container_of(listener, xdg_surface, role_destroy_listener);

	xdg_surface->role = NULL;
}

static void
destroy_xdg_surface(struct wl_resource *resource)
{
	struct xdg_surface *xdg_surface = wl_resource_get_user_data(resource);

	wl_list_remove(&xdg_surface->surface_destroy_listener.link);
	if (xdg_surface->role) {
		wl_resource_destroy(xdg_surface->role);
	}
	free(xdg_surface);
}

static struct xdg_surface *
xdg_surface_new(struct wl_client *client, uint32_t version, uint32_t id,
                struct surface *surface)
{
	struct xdg_surface *xdg_surface;

	xdg_surface = calloc(1, sizeof(*xdg_surface));
	if (!xdg_surface) {
		goto error0;
	}
	xdg_surface->resource =
	    wl_resource_create(client, &xdg_surface_interface, version, id);
	if (!xdg_surface->resource) {
		goto error1;
	}
	xdg_surface->surface = surface;
	xdg_surface->surface_destroy_listener.notify = &handle_surface_destroy;
	xdg_surface->role = NULL;
	xdg_surface->role_destroy_listener.notify = &handle_role_destroy;
	wl_resource_add_destroy_listener(surface->resource,
	                                 &xdg_surface->surface_destroy_listener);
	wl_resource_set_implementation(xdg_surface->resource, &xdg_surface_impl,
	                               xdg_surface, destroy_xdg_surface);

	return xdg_surface;

error1:
	free(xdg_surface);
error0:
	return NULL;
}

/* xdg_shell */
static void
create_positioner(struct wl_client *client, struct wl_resource *resource,
                  uint32_t id)
{
	struct xdg_positioner *positioner;
	struct wl_resource *positioner_resource;
	uint32_t version;

	positioner = calloc(1, sizeof(*positioner));
	if (!positioner) {
		goto error0;
	}

	version = wl_resource_get_version(resource);
	positioner_resource =
	    wl_resource_create(client, &xdg_positioner_interface, version, id);
	if (!positioner_resource) {
		goto error1;
	}
	wl_resource_set_implementation(positioner_resource, &positioner_impl,
	                               positioner, &destroy_positioner);
	return;

error1:
	free(positioner);
error0:
	wl_resource_post_no_memory(resource);
}

static void
get_xdg_surface(struct wl_client *client, struct wl_resource *resource,
                uint32_t id, struct wl_resource *surface_resource)
{
	struct xdg_surface *xdg_surface;
	struct surface *surface = wl_resource_get_user_data(surface_resource);

	xdg_surface =
	    xdg_surface_new(client, wl_resource_get_version(resource), id, surface);
	if (!xdg_surface) {
		wl_client_post_no_memory(client);
	}
}

static void
pong(struct wl_client *client, struct wl_resource *resource, uint32_t serial)
{
}

static const struct xdg_wm_base_interface wm_base_impl = {
    .destroy = destroy_resource,
    .create_positioner = create_positioner,
    .get_xdg_surface = get_xdg_surface,
    .pong = pong,
};

static void
bind_wm_base(struct wl_client *client, void *data, uint32_t version,
             uint32_t id)
{
	struct wl_resource *resource;

	resource = wl_resource_create(client, &xdg_wm_base_interface, version, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &wm_base_impl, NULL, NULL);
}

struct wl_global *
xdg_shell_create(struct wl_display *display)
{
	return wl_global_create(display, &xdg_wm_base_interface, 3, NULL,
	                        &bind_wm_base);
}
