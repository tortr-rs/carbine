/* swc: data_device.c
 *
 * Copyright (c) 2013-2020 Michael Forney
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

#include "data_device.h"
#include "compositor.h"
#include "data.h"
#include "event.h"
#include "internal.h"
#include "keyboard.h"
#include "pointer.h"
#include "seat.h"
#include "surface.h"
#include "util.h"
#include "xdnd.h"
#include "xserver.h"

#include "primary-selection-unstable-v1-server-protocol.h"

/* Drag and drop {{{ */

/* There is one pointer, and so at most one drag. */
static struct {
	struct data_device *data_device; /* NULL: none */
	struct wl_client *client;
	struct data *source; /* NULL: only within the client */
	struct wl_listener source_listener;
	struct compositor_view *icon;
	struct wl_listener icon_listener;
	struct compositor_view *over;
	struct wl_listener over_listener;
	struct pointer_handler handler;
	bool x11;	/* the source is an X11 program's */
} drag;

static bool
over_x11(void)
{
	return drag.over && drag.source && swc.xserver->client &&
	       wl_resource_get_client(drag.over->surface->resource) ==
	           swc.xserver->client;
}

static struct wl_resource *
over_device(void)
{
	return drag.over ? wl_resource_find_for_client(
	                       &drag.data_device->resources[CLIPBOARD],
	                       wl_resource_get_client(drag.over->surface->resource))
	                 : NULL;
}

static void
drag_leave(void)
{
	struct wl_resource *device = over_device();

	if (device) {
		wl_data_device_send_leave(device);
	} else if (over_x11()) {
		xdnd_leave();
	}
	if (drag.over) {
		wl_list_remove(&drag.over_listener.link);
		drag.over = NULL;
	}
}

static void
handle_over_destroy(struct wl_listener *listener, void *data)
{
	drag_leave();
}

static void
drag_enter(struct compositor_view *view, wl_fixed_t x, wl_fixed_t y)
{
	struct wl_client *client = wl_resource_get_client(view->surface->resource);
	struct wl_resource *device, *offer = NULL;

	if (!drag.source && client != drag.client) {
		return;
	}
	drag.over = view;
	drag.over_listener.notify = &handle_over_destroy;
	wl_signal_add(&view->destroy_signal, &drag.over_listener);
	if (over_x11()) {
		xdnd_enter(view, drag.source);
		xdnd_motion(wl_fixed_to_int(swc.seat->pointer->x),
		            wl_fixed_to_int(swc.seat->pointer->y));
		return;
	}
	if (!(device = over_device())) {
		return;
	}
	if (drag.source && (offer = data_offer_new(device, drag.source))) {
		data_enter(drag.source, offer);
	}
	wl_data_device_send_enter(device, wl_display_next_serial(swc.display),
	                          view->surface->resource, x, y, offer);
}

static bool
drag_motion(struct pointer_handler *handler, uint32_t time, wl_fixed_t fx,
            wl_fixed_t fy)
{
	int32_t x = wl_fixed_to_int(fx), y = wl_fixed_to_int(fy);
	struct compositor_view *view = compositor_view_at(x, y);
	struct wl_resource *device;
	wl_fixed_t sx, sy;

	/* X11 programs settle that between themselves */
	if (view && drag.x11 && wl_resource_get_client(view->surface->resource) ==
	                            swc.xserver->client) {
		view = NULL;
	}

	if (drag.icon) {
		view_move(&drag.icon->base, x + drag.icon->surface->dx,
		          y + drag.icon->surface->dy);
	}
	if (view) {
		sx = fx - wl_fixed_from_int(view->base.geometry.x -
		                            view->buffer_offset_x);
		sy = fy - wl_fixed_from_int(view->base.geometry.y -
		                            view->buffer_offset_y);
	}
	if (view != drag.over) {
		drag_leave();
		if (view) {
			drag_enter(view, sx, sy);
		}
	} else if ((device = over_device())) {
		wl_data_device_send_motion(device, time, sx, sy);
	} else if (over_x11()) {
		xdnd_motion(x, y);
	}
	return !drag.x11;
}

static bool
drag_button(struct pointer_handler *handler, uint32_t time,
            struct button *button, uint32_t state);

static void
drag_end(bool drop)
{
	struct wl_resource *device = over_device();
	struct data *source = drag.source;
	bool x11 = over_x11();

	if (!drag.data_device) {
		return;
	}
	if (source) {
		wl_list_remove(&drag.source_listener.link);
		drop = drop && (device || x11) && data_drop(source);
	}
	if (drop && (device || x11)) {
		if (x11) {
			xdnd_drop();
		} else {
			wl_data_device_send_drop(device);
		}
		/* no leave after a drop */
		wl_list_remove(&drag.over_listener.link);
		drag.over = NULL;
	} else {
		drag_leave();
		if (source) {
			source->impl->cancelled(source);
		}
	}
	xdnd_cancel();
	if (drag.icon) {
		wl_list_remove(&drag.icon_listener.link);
		compositor_view_destroy(drag.icon);
	}
	wl_list_remove(&drag.handler.link);
	memset(&drag, 0, sizeof(drag));
	/* the button that is still down lets go here: the program may be gone first */
	drag.handler.button = &drag_button;
}

static bool
drag_button(struct pointer_handler *handler, uint32_t time,
            struct button *button, uint32_t state)
{
	if (state == WL_POINTER_BUTTON_STATE_RELEASED) {
		drag_end(true);
	}
	return true;
}

void
data_device_cancel_drag(void)
{
	drag_end(false);
}

static void
handle_source_destroy(struct wl_listener *listener, void *data)
{
	wl_list_remove(&drag.source_listener.link);
	drag.source = NULL;
	drag_end(false);
}

static void
handle_icon_destroy(struct wl_listener *listener, void *data)
{
	wl_list_remove(&drag.icon_listener.link);
	compositor_view_destroy(drag.icon);
	drag.icon = NULL;
}

static void
start_drag(struct wl_client *client, struct wl_resource *resource,
           struct wl_resource *source_resource,
           struct wl_resource *origin_resource,
           struct wl_resource *icon_resource, uint32_t serial)
{
	struct pointer *pointer = swc.seat->pointer;
	struct button *button = pointer_get_button(pointer, serial);
	struct surface *icon;

	if (drag.data_device || !button || pointer->focus.client != client ||
	    compositor_locked()) {
		if (source_resource) {
			wl_data_source_send_cancelled(source_resource);
		}
		return;
	}
	drag.data_device = wl_resource_get_user_data(resource);
	drag.client = client;
	if (source_resource) {
		drag.source = wl_resource_get_user_data(source_resource);
		drag.source_listener.notify = &handle_source_destroy;
		wl_signal_add(&drag.source->destroy_signal, &drag.source_listener);
	}
	if (icon_resource) {
		icon = wl_resource_get_user_data(icon_resource);
		if (!icon->view && (drag.icon = compositor_create_view(icon))) {
			drag.icon->ghost = true;
			compositor_view_set_stack_layer(drag.icon, STACK_LAYER_OVERLAY);
			view_move(&drag.icon->base, wl_fixed_to_int(pointer->x) + icon->dx,
			          wl_fixed_to_int(pointer->y) + icon->dy);
			compositor_view_show(drag.icon);
			drag.icon_listener.notify = &handle_icon_destroy;
			wl_resource_add_destroy_listener(icon_resource,
			                                 &drag.icon_listener);
		}
	}
	/* the pointer is the drag's now: the origin sees it leave */
	drag.handler.motion = &drag_motion;
	drag.handler.button = &drag_button;
	wl_list_insert(&pointer->handlers, &drag.handler.link);
	button->handler = &drag.handler;
	pointer_set_focus(pointer, NULL);
	drag_motion(&drag.handler, get_time(), pointer->x, pointer->y);
}

bool
data_device_start_x11_drag(struct data *data)
{
	struct pointer *pointer = swc.seat->pointer;

	if (drag.data_device || compositor_locked()) {
		return false;
	}
	drag.data_device = swc.seat->data_device;
	drag.x11 = true;
	drag.source = data;
	drag.source_listener.notify = &handle_source_destroy;
	wl_signal_add(&data->destroy_signal, &drag.source_listener);
	drag.handler.motion = &drag_motion;
	drag.handler.button = NULL; /* the X11 program says when it drops */
	wl_list_insert(&pointer->handlers, &drag.handler.link);
	drag_motion(&drag.handler, get_time(), pointer->x, pointer->y);
	return true;
}

void
data_device_end_x11_drag(void)
{
	drag_end(true);
}

/* }}} */

/* Selections {{{ */

void
data_device_set_selection(struct data_device *data_device,
                          enum selection_kind kind, struct data *data)
{
	struct selection *selection = &data_device->selections[kind];
	struct data *old = selection->data;

	/* Check if this data source is already the current selection. */
	if (data == old) {
		return;
	}

	if (old) {
		wl_list_remove(&selection->destroy_listener.link);
	}
	selection->data = data;
	if (data) {
		wl_signal_add(&data->destroy_signal, &selection->destroy_listener);
	}
	if (old) {
		old->impl->cancelled(old);
	}

	send_event(&data_device->event_signal, DATA_DEVICE_EVENT_SELECTION_CHANGED,
	           &kind);
}

static void
set_selection(struct wl_client *client, struct wl_resource *resource,
              struct wl_resource *source, uint32_t serial)
{
	data_device_set_selection(wl_resource_get_user_data(resource), CLIPBOARD,
	                          source ? wl_resource_get_user_data(source)
	                                 : NULL);
}

static void
set_primary_selection(struct wl_client *client, struct wl_resource *resource,
                      struct wl_resource *source, uint32_t serial)
{
	data_device_set_selection(wl_resource_get_user_data(resource), PRIMARY,
	                          source ? wl_resource_get_user_data(source)
	                                 : NULL);
}

static const struct wl_data_device_interface data_device_impl = {
    .start_drag = start_drag,
    .set_selection = set_selection,
    .release = destroy_resource,
};

static const struct zwp_primary_selection_device_v1_interface
    primary_device_impl = {
        .set_selection = set_primary_selection,
        .destroy = destroy_resource,
};

static void
handle_selection_destroy(struct wl_listener *listener, void *data)
{
	struct selection *selection =
	    wl_container_of(listener, selection, destroy_listener);
	struct data_device *data_device = selection->data_device;
	enum selection_kind kind = selection - data_device->selections;

	wl_list_remove(&listener->link);
	selection->data = NULL;
	send_event(&data_device->event_signal, DATA_DEVICE_EVENT_SELECTION_CHANGED,
	           &kind);
}

/* }}} */

struct data_device *
data_device_create(void)
{
	struct data_device *data_device;
	unsigned i;

	data_device = calloc(1, sizeof(*data_device));
	if (!data_device) {
		return NULL;
	}
	wl_signal_init(&data_device->event_signal);
	for (i = 0; i < SELECTIONS; ++i) {
		data_device->selections[i].data_device = data_device;
		data_device->selections[i].destroy_listener.notify =
		    &handle_selection_destroy;
		wl_list_init(&data_device->resources[i]);
	}

	return data_device;
}

void
data_device_destroy(struct data_device *data_device)
{
	struct wl_resource *resource, *tmp;
	unsigned i;

	for (i = 0; i < SELECTIONS; ++i) {
		wl_list_for_each_safe(resource, tmp, &data_device->resources[i], link)
		    wl_resource_destroy(resource);
	}
	free(data_device);
}

static void
send_selection(struct data_device *data_device, enum selection_kind kind,
               struct wl_resource *resource)
{
	/* nothing is pasted into the lock */
	struct data *data =
	    compositor_locked() ? NULL : data_device->selections[kind].data;

	if (kind == PRIMARY) {
		zwp_primary_selection_device_v1_send_selection(
		    resource, primary_offer_new(resource, data));
	} else {
		wl_data_device_send_selection(resource, data_offer_new(resource, data));
	}
}

struct wl_resource *
data_device_bind(struct data_device *data_device, enum selection_kind kind,
                 struct wl_client *client, uint32_t version, uint32_t id)
{
	struct wl_resource *resource;

	resource = wl_resource_create(
	    client,
	    kind == PRIMARY ? &zwp_primary_selection_device_v1_interface
	                    : &wl_data_device_interface,
	    version, id);
	if (!resource) {
		return NULL;
	}
	wl_resource_set_implementation(resource,
	                               kind == PRIMARY
	                                   ? (const void *)&primary_device_impl
	                                   : &data_device_impl,
	                               data_device, &remove_resource);
	wl_list_insert(&data_device->resources[kind], &resource->link);
	if (swc.seat->keyboard->focus.client == client) {
		send_selection(data_device, kind, resource);
	}

	return resource;
}

void
data_device_offer_selection(struct data_device *data_device,
                            enum selection_kind kind, struct wl_client *client)
{
	struct wl_resource *resource;

	wl_resource_for_each(resource, &data_device->resources[kind])
	{
		if (wl_resource_get_client(resource) == client) {
			send_selection(data_device, kind, resource);
		}
	}
}
