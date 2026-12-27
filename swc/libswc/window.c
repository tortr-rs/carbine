/* swc: libswc/window.c
 *
 * Copyright (c) 2013 Michael Forney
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

#include "window.h"
#include "compositor.h"
#include "event.h"
#include "internal.h"
#include "keyboard.h"
#include "seat.h"
#include "surface.h"
#include "swc.h"
#include "util.h"
#include "view.h"

#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#define INTERNAL(w) ((struct window *)(w))
/* a client that has not answered by then gets the next size anyway */
#define PATIENCE_MS 150

static const struct swc_window_handler null_handler;
static struct window *focused;
static struct wl_list windows = {&windows, &windows};
static struct {
	struct compositor_view *view;
	struct wl_listener destroy_listener;
} override[WINDOW_FOCUS_LAST];

static uint32_t
clamp_dimension(int32_t value, uint32_t min, uint32_t max)
{
	if (max && value > (int32_t)max) {
		value = max;
	}
	return MAX(value, MAX((int32_t)min, 1));
}

/* Focus {{{ */

static void
update_keyboard_focus(void)
{
	struct compositor_view *view = focused ? focused->view : NULL;
	unsigned i;

	for (i = 0; i < WINDOW_FOCUS_LAST; ++i) {
		if (override[i].view) {
			view = override[i].view;
		}
	}
	if (compositor_locked()) {
		view = compositor_lock_view();
	}
	keyboard_set_focus(swc.seat->keyboard, view);
}

void
window_update_focus(void)
{
	update_keyboard_focus();
}

static void
handle_override_destroy(struct wl_listener *listener, void *data)
{
	unsigned kind = listener == &override[WINDOW_FOCUS_POPUP].destroy_listener
	                    ? WINDOW_FOCUS_POPUP
	                    : WINDOW_FOCUS_LAYER;

	window_override_focus(kind, NULL);
}

void
window_override_focus(unsigned kind, struct compositor_view *view)
{
	if (override[kind].view == view) {
		return;
	}
	if (override[kind].view) {
		wl_list_remove(&override[kind].destroy_listener.link);
	}
	override[kind].view = view;
	if (view) {
		override[kind].destroy_listener.notify = &handle_override_destroy;
		wl_signal_add(&view->destroy_signal, &override[kind].destroy_listener);
	}
	update_keyboard_focus();
}

/* A fullscreen window is above the panels until another one on its screen, or
 * none at all, has the focus. */
static void
update_layers(void)
{
	struct window *window;

	wl_list_for_each(window, &windows, link)
	{
		if (window == focused && window->state & SWC_WINDOW_FULLSCREEN) {
			compositor_view_set_stack_layer(window->view,
			                                STACK_LAYER_OVERLAY);
		} else if (!(window->state & SWC_WINDOW_FULLSCREEN) || !focused ||
		           focused->view->base.screens & window->view->base.screens) {
			compositor_view_set_stack_layer(window->view, STACK_LAYER_NORMAL);
		}
	}
}

EXPORT void
swc_window_focus(struct swc_window *base)
{
	struct window *window = INTERNAL(base), *old = focused;

	if (window == old) {
		return;
	}
	focused = window;
	update_layers();
	/* The new one first: if both are X11 windows, the X focus must not go
	 * through none. */
	if (window) {
		window->focused = true;
		if (window->impl->focus) {
			window->impl->focus(window);
		}
	}
	if (old) {
		old->focused = false;
		if (old->impl->unfocus) {
			old->impl->unfocus(old);
		}
	}
	update_keyboard_focus();
}

static void
handle_window_enter(struct wl_listener *listener, void *data)
{
	struct event *event = data;
	struct input_focus_event_data *event_data = event->data;
	struct window *window;

	if (event->type != INPUT_FOCUS_EVENT_CHANGED || !event_data->new ||
	    !(window = event_data->new->window)) {
		return;
	}
	if (window->handler->entered) {
		window->handler->entered(window->handler_data);
	}
}

struct wl_listener window_enter_listener = {
    .notify = handle_window_enter,
};

/* }}} */

/* Size and place {{{ */

static void
flush_move(struct window *window)
{
	if (window->move.pending) {
		window->move.pending = false;
		view_move(&window->view->base, window->move.x, window->move.y);
	}
}

static void
configure(struct window *window, uint32_t width, uint32_t height)
{
	window->configure.time = get_time();
	if (!window->configure.pending) {
		window->configure.since = window->configure.time;
	}
	window->configure.pending = true;
	window->impl->configure(window, width, height);
}

EXPORT void
swc_window_set_position(struct swc_window *base, int32_t x, int32_t y)
{
	struct window *window = INTERNAL(base);

	window->move.pending = false;
	view_move(&window->view->base, x, y);
}

EXPORT void
swc_window_set_size(struct swc_window *base, uint32_t width, uint32_t height)
{
	struct window *window = INTERNAL(base);
	struct swc_rectangle *geom = &window->view->base.geometry;

	width = clamp_dimension(width, base->min_width, base->max_width);
	height = clamp_dimension(height, base->min_height, base->max_height);
	if (width != geom->width || height != geom->height ||
	    window->configure.pending) {
		configure(window, width, height);
	}
}

EXPORT void
swc_window_set_geometry(struct swc_window *base,
                        const struct swc_rectangle *geometry)
{
	struct window *window = INTERNAL(base);
	struct swc_rectangle *geom = &window->view->base.geometry;

	if (geometry->width == geom->width && geometry->height == geom->height) {
		swc_window_set_position(base, geometry->x, geometry->y);
		return;
	}
	window->move.pending = true;
	window->move.x = geometry->x;
	window->move.y = geometry->y;
	swc_window_set_size(base, geometry->width, geometry->height);
	if (base->x11) {
		flush_move(window);
	}
}

EXPORT bool
swc_window_get_geometry(const struct swc_window *base,
                        struct swc_rectangle *geometry)
{
	*geometry = INTERNAL(base)->view->base.geometry;
	return true;
}

/* A commit after the ack answers, also one with nothing new to show: the size
 * may be what the client had, as with a terminal that keeps to whole cells. */
void
window_answered(struct window *window)
{
	const struct swc_rectangle *g = &window->view->base.geometry;

	if (window->configure.pending && window->configure.acknowledged) {
		window->configure.pending = false;
		compositor_count_size(get_time() - window->configure.since);
		flush_move(window);
		if (window->resize.wanted) {
			window->resize.wanted = false;
			if (window->resize.width != g->width ||
			    window->resize.height != g->height) {
				configure(window, window->resize.width,
				          window->resize.height);
			}
		}
	}
}

static void
handle_attach(struct view_handler *handler)
{
	struct window *window = wl_container_of(handler, window, view_handler);

	window_answered(window);
}

static void
handle_resize(struct view_handler *handler, uint32_t old_width,
              uint32_t old_height)
{
	struct window *window = wl_container_of(handler, window, view_handler);
	const struct swc_rectangle *geometry = &window->view->base.geometry;
	int32_t x = geometry->x, y = geometry->y;

	if (window->resize.edges & SWC_WINDOW_EDGE_LEFT) {
		x += old_width - geometry->width;
	}
	if (window->resize.edges & SWC_WINDOW_EDGE_TOP) {
		y += old_height - geometry->height;
	}
	view_move(&window->view->base, x, y);
	if (window->handler->resized) {
		window->handler->resized(window->handler_data);
	}
}

static void
handle_move(struct view_handler *handler)
{
	struct window *window = wl_container_of(handler, window, view_handler);

	if (window->impl->move) {
		window->impl->move(window, window->view->base.geometry.x,
		                   window->view->base.geometry.y);
	}
}

static const struct view_handler_impl view_handler_impl = {
    .attach = handle_attach,
    .move = handle_move,
    .resize = handle_resize,
};

/* }}} */

/* Interactive move and resize {{{ */

static void
begin_interaction(struct window_pointer_interaction *interaction,
                  struct button *button)
{
	if (button) {
		interaction->serial = button->press.serial;
		interaction->original_handler = button->handler;
		button->handler = &interaction->handler;
	} else {
		interaction->original_handler = NULL;
	}
	interaction->active = true;
	wl_list_insert(&swc.seat->pointer->handlers, &interaction->handler.link);
}

static void
end_interaction(struct window_pointer_interaction *interaction,
                struct button *button)
{
	if (!interaction->active) {
		return;
	}
	interaction->active = false;
	wl_list_remove(&interaction->handler.link);
	if (!interaction->original_handler) {
		return;
	}
	if (!button) {
		button = pointer_get_button(swc.seat->pointer, interaction->serial);
	}
	if (button) {
		button->handler = interaction->original_handler;
		if (button->press.serial != interaction->serial) {
			/* it is being released */
			button->handler->button(button->handler, get_time(), button,
			                        WL_POINTER_BUTTON_STATE_RELEASED);
		}
	}
}

static bool
resize_motion(struct pointer_handler *handler, uint32_t time, wl_fixed_t fx,
              wl_fixed_t fy);

static bool
handle_button(struct pointer_handler *handler, uint32_t time,
              struct button *button, uint32_t state)
{
	struct window_pointer_interaction *interaction =
	    wl_container_of(handler, interaction, handler);

	if (state != WL_POINTER_BUTTON_STATE_RELEASED ||
	    !interaction->original_handler) {
		return false;
	}
	end_interaction(interaction, button);
	if (handler->motion == resize_motion) {
		struct window *window =
		    wl_container_of(interaction, window, resize.interaction);

		swc_window_set_state(&window->base,
		                     window->state & ~SWC_WINDOW_RESIZING);
	}
	return true;
}

static bool
move_motion(struct pointer_handler *handler, uint32_t time, wl_fixed_t fx,
            wl_fixed_t fy)
{
	struct window *window =
	    wl_container_of(handler, window, move.interaction.handler);
	int32_t x = wl_fixed_to_int(fx) + window->move.dx,
	        y = wl_fixed_to_int(fy) + window->move.dy;

	if (window->handler->moving) {
		window->handler->moving(window->handler_data, &x, &y);
	}
	view_move(&window->view->base, x, y);
	return true;
}

static bool
resize_motion(struct pointer_handler *handler, uint32_t time, wl_fixed_t fx,
              wl_fixed_t fy)
{
	struct window *window =
	    wl_container_of(handler, window, resize.interaction.handler);
	const struct swc_rectangle *g = &window->view->base.geometry;
	int32_t width = g->width, height = g->height,
	        x = wl_fixed_to_int(fx) + window->resize.dx - g->x,
	        y = wl_fixed_to_int(fy) + window->resize.dy - g->y;

	if (window->resize.edges & SWC_WINDOW_EDGE_LEFT) {
		width -= x;
	} else if (window->resize.edges & SWC_WINDOW_EDGE_RIGHT) {
		width = x;
	}
	if (window->resize.edges & SWC_WINDOW_EDGE_TOP) {
		height -= y;
	} else if (window->resize.edges & SWC_WINDOW_EDGE_BOTTOM) {
		height = y;
	}
	width = clamp_dimension(width, window->base.min_width,
	                        window->base.max_width);
	height = clamp_dimension(height, window->base.min_height,
	                         window->base.max_height);

	/* one size at a time, so that slow clients follow the pointer */
	if (window->configure.pending &&
	    get_time() - window->configure.time < PATIENCE_MS) {
		window->resize.wanted = true;
		window->resize.width = width;
		window->resize.height = height;
	} else if (width != (int32_t)g->width || height != (int32_t)g->height) {
		window->resize.wanted = false;
		configure(window, width, height);
	}

	return true;
}

void
window_begin_move(struct window *window, struct button *button)
{
	struct swc_rectangle *geometry = &window->view->base.geometry;

	if (window->move.interaction.active || window->resize.interaction.active ||
	    window->state & SWC_WINDOW_FULLSCREEN) {
		return;
	}
	window->move.pending = false;
	window->move.dx = geometry->x - wl_fixed_to_int(swc.seat->pointer->x);
	window->move.dy = geometry->y - wl_fixed_to_int(swc.seat->pointer->y);
	begin_interaction(&window->move.interaction, button);
}

void
window_begin_resize(struct window *window, uint32_t edges,
                    struct button *button)
{
	struct swc_rectangle *geometry = &window->view->base.geometry;

	if (window->move.interaction.active || window->resize.interaction.active ||
	    window->state & SWC_WINDOW_FULLSCREEN) {
		return;
	}
	window->resize.dx =
	    geometry->x - wl_fixed_to_int(swc.seat->pointer->x) +
	    ((edges & SWC_WINDOW_EDGE_RIGHT) ? (int)geometry->width : 0);
	window->resize.dy =
	    geometry->y - wl_fixed_to_int(swc.seat->pointer->y) +
	    ((edges & SWC_WINDOW_EDGE_BOTTOM) ? (int)geometry->height : 0);
	window->resize.edges = edges;
	begin_interaction(&window->resize.interaction, button);
	swc_window_set_state(&window->base, window->state | SWC_WINDOW_RESIZING);
}

EXPORT void
swc_window_begin_move(struct swc_window *window)
{
	window_begin_move(INTERNAL(window), NULL);
}

EXPORT void
swc_window_end_move(struct swc_window *window)
{
	end_interaction(&INTERNAL(window)->move.interaction, NULL);
}

EXPORT void
swc_window_begin_resize(struct swc_window *window, uint32_t edges)
{
	window_begin_resize(INTERNAL(window), edges, NULL);
}

EXPORT void
swc_window_end_resize(struct swc_window *window)
{
	end_interaction(&INTERNAL(window)->resize.interaction, NULL);
	swc_window_set_state(window,
	                     INTERNAL(window)->state & ~SWC_WINDOW_RESIZING);
}

/* }}} */

EXPORT void
swc_window_set_handler(struct swc_window *base,
                       const struct swc_window_handler *handler, void *data)
{
	INTERNAL(base)->handler = handler;
	INTERNAL(base)->handler_data = data;
}

EXPORT void
swc_window_close(struct swc_window *base)
{
	INTERNAL(base)->impl->close(INTERNAL(base));
}

EXPORT void
swc_window_show(struct swc_window *window)
{
	compositor_view_show(INTERNAL(window)->view);
}

EXPORT void
swc_window_hide(struct swc_window *window)
{
	compositor_view_hide(INTERNAL(window)->view);
}

EXPORT void
swc_window_set_state(struct swc_window *base, uint32_t state)
{
	struct window *window = INTERNAL(base);

	if (window->state != state) {
		window->state = state;
		update_layers();
		if (window->impl->set_state) {
			window->impl->set_state(window);
		}
	}
}

EXPORT pid_t
swc_window_get_pid(struct swc_window *base)
{
	pid_t pid;

	wl_client_get_credentials(base->client, &pid, NULL, NULL);
	return pid;
}

bool
window_initialize(struct window *window, const struct window_impl *impl,
                  struct surface *surface)
{
	memset(window, 0, sizeof(*window));
	window->view = surface->view ? compositor_view(surface->view)
	                             : compositor_create_view(surface);
	if (!window->view || window->view->window) {
		return false;
	}
	window->base.client = wl_resource_get_client(surface->resource);
	window->impl = impl;
	window->handler = &null_handler;
	window->view_handler.impl = &view_handler_impl;
	window->view->window = window;
	window->move.interaction.handler = (struct pointer_handler){
	    .motion = move_motion,
	    .button = handle_button,
	};
	window->resize.interaction.handler = (struct pointer_handler){
	    .motion = resize_motion,
	    .button = handle_button,
	};
	wl_list_insert(&window->view->base.handlers, &window->view_handler.link);
	wl_list_insert(&windows, &window->link);

	return true;
}

void
window_finalize(struct window *window)
{
	window_unmanage(window);
	end_interaction(&window->move.interaction, NULL);
	end_interaction(&window->resize.interaction, NULL);
	wl_list_remove(&window->view_handler.link);
	wl_list_remove(&window->link);
	window->view->window = NULL;
	compositor_view_destroy(window->view);
	free(window->base.title);
	free(window->base.app_id);
}

void
window_manage(struct window *window)
{
	if (!window->managed) {
		window->managed = true;
		swc.manager->new_window(&window->base);
	}
}

void
window_unmanage(struct window *window)
{
	if (!window->managed) {
		return;
	}
	window->managed = false;
	compositor_view_hide(window->view);
	if (focused == window) {
		swc_window_focus(NULL);
	}
	if (window->handler->destroy) {
		window->handler->destroy(window->handler_data);
	}
	window->handler = &null_handler;
}

void
window_set_title(struct window *window, const char *title, size_t length)
{
	free(window->base.title);
	window->base.title = title ? strndup(title, length) : NULL;
	if (window->handler->title_changed) {
		window->handler->title_changed(window->handler_data);
	}
}

void
window_set_app_id(struct window *window, const char *app_id)
{
	free(window->base.app_id);
	window->base.app_id = app_id ? strdup(app_id) : NULL;
	if (window->handler->app_id_changed) {
		window->handler->app_id_changed(window->handler_data);
	}
}

void
window_set_parent(struct window *window, struct window *parent)
{
	window->base.parent = parent ? &parent->base : NULL;
	if (window->handler->parent_changed) {
		window->handler->parent_changed(window->handler_data);
	}
}

void
window_set_client_decorated(struct window *window, bool on)
{
	if (window->base.client_decorated != on) {
		window->base.client_decorated = on;
		if (window->handler->decoration) {
			window->handler->decoration(window->handler_data);
		}
	}
}
