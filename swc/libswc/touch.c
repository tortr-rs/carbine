#include "touch.h"
#include "compositor.h"
#include "data_device.h"
#include "internal.h"
#include "pointer.h"
#include "seat.h"
#include "surface.h"
#include "util.h"

#include <dev/evdev/input.h>

struct point {
	struct wl_list link;
	int32_t id;
	uint32_t serial;
	wl_fixed_t x, y;
	struct compositor_view *view; /* NULL: nobody is told, or it is gone */
	struct wl_listener destroy_listener;
	bool pointer;
	bool pending; /* a frame event is due */
};

static struct wl_list resources = {&resources, &resources};
static struct wl_list points = {&points, &points};

static struct point *
find_point(int32_t id)
{
	struct point *point;

	wl_list_for_each(point, &points, link)
	{
		if (point->id == id) {
			return point;
		}
	}
	return NULL;
}

static struct wl_client *
client_of(struct compositor_view *view)
{
	return wl_resource_get_client(view->surface->resource);
}

static void
set_view(struct point *point, struct compositor_view *view)
{
	if (point->view) {
		wl_list_remove(&point->destroy_listener.link);
	}
	point->view = view;
	if (view) {
		wl_signal_add(&view->destroy_signal, &point->destroy_listener);
	}
}

static void
handle_view_destroy(struct wl_listener *listener, void *data)
{
	struct point *point = wl_container_of(listener, point, destroy_listener);

	set_view(point, NULL);
}

static void
locate(struct point *point, wl_fixed_t *x, wl_fixed_t *y)
{
	struct compositor_view *view = point->view;

	*x = point->x -
	     wl_fixed_from_int(view->base.geometry.x - view->buffer_offset_x);
	*y = point->y -
	     wl_fixed_from_int(view->base.geometry.y - view->buffer_offset_y);
}

static void
free_point(struct point *point)
{
	set_view(point, NULL);
	wl_list_remove(&point->link);
	free(point);
}

bool
touch_wanted(struct compositor_view *view)
{
	return wl_resource_find_for_client(&resources, client_of(view)) != NULL;
}

/* False if nothing but the program under it is concerned. */
static bool
press_pointer(uint32_t time, wl_fixed_t x, wl_fixed_t y)
{
	struct pointer *pointer = swc.seat->pointer;
	struct button *button;

	if (pointer->buttons.size > 0) {
		return false;
	}
	pointer_set_touched(pointer, true);
	pointer_handle_absolute_motion(pointer, time, x, y);
	pointer_handle_button(pointer, time, BTN_LEFT,
	                      WL_POINTER_BUTTON_STATE_PRESSED);
	pointer_handle_frame(pointer);
	wl_array_for_each(button, &pointer->buttons)
	{
		if (button->press.value == BTN_LEFT && button->handler) {
			return true;
		}
	}
	pointer->buttons.size = 0;
	return false;
}

static void
release_pointer(uint32_t time)
{
	struct pointer *pointer = swc.seat->pointer;

	pointer_handle_button(pointer, time, BTN_LEFT,
	                      WL_POINTER_BUTTON_STATE_RELEASED);
	pointer_handle_frame(pointer);
	/* it is nowhere now */
	pointer_set_focus(pointer, NULL);
	if (!compositor_locked() && swc.manager->motion) {
		swc.manager->motion(time, -1, -1);
	}
}

void
touch_down(uint32_t time, int32_t id, wl_fixed_t x, wl_fixed_t y)
{
	struct point *point;
	struct compositor_view *view;
	struct wl_resource *resource;
	wl_fixed_t sx, sy;

	if (find_point(id) || !(point = calloc(1, sizeof(*point)))) {
		return;
	}
	point->id = id;
	point->x = x;
	point->y = y;
	point->destroy_listener.notify = &handle_view_destroy;
	wl_list_insert(&points, &point->link);
	if (points.next == points.prev) {
		point->pointer = press_pointer(time, x, y);
	} else {
		wl_list_for_each(point, &points, link)
		{
			if (point->pointer) {
				return;
			}
		}
		point = wl_container_of(points.next, point, link);
	}
	if (point->pointer ||
	    !(view = compositor_view_at(wl_fixed_to_int(x), wl_fixed_to_int(y)))) {
		return;
	}
	set_view(point, view);
	locate(point, &sx, &sy);
	point->serial = wl_display_next_serial(swc.display);
	point->pending = true;
	wl_resource_for_each(resource, &resources)
	{
		if (wl_resource_get_client(resource) == client_of(view)) {
			wl_touch_send_down(resource, point->serial, time,
			                   view->surface->resource, id, sx, sy);
		}
	}
}

void
touch_motion(uint32_t time, int32_t id, wl_fixed_t x, wl_fixed_t y)
{
	struct point *point = find_point(id);
	struct wl_resource *resource;
	wl_fixed_t sx, sy;

	if (!point) {
		return;
	}
	point->x = x;
	point->y = y;
	if (point->pointer) {
		pointer_handle_absolute_motion(swc.seat->pointer, time, x, y);
		pointer_handle_frame(swc.seat->pointer);
	} else if (point->view) {
		locate(point, &sx, &sy);
		point->pending = true;
		wl_resource_for_each(resource, &resources)
		{
			if (wl_resource_get_client(resource) == client_of(point->view)) {
				wl_touch_send_motion(resource, time, id, sx, sy);
			}
		}
	}
}

static void
send_frame(struct wl_client *client)
{
	struct wl_resource *resource;

	wl_resource_for_each(resource, &resources)
	{
		if (wl_resource_get_client(resource) == client) {
			wl_touch_send_frame(resource);
		}
	}
}

void
touch_up(uint32_t time, int32_t id)
{
	struct point *point = find_point(id);
	struct wl_client *client;
	struct wl_resource *resource;
	uint32_t serial;
	bool pointer;

	if (!point) {
		return;
	}
	pointer = point->pointer;
	client = point->view && !pointer ? client_of(point->view) : NULL;
	free_point(point);
	if (pointer) {
		release_pointer(time);
	} else if (client) {
		serial = wl_display_next_serial(swc.display);
		wl_resource_for_each(resource, &resources)
		{
			if (wl_resource_get_client(resource) == client) {
				wl_touch_send_up(resource, serial, time, id);
			}
		}
		send_frame(client);
	}
}

void
touch_frame(void)
{
	struct point *point, *other;

	wl_list_for_each(point, &points, link)
	{
		if (!point->pending) {
			continue;
		}
		point->pending = false;
		if (!point->view) {
			continue;
		}
		wl_list_for_each(other, &points, link)
		{
			if (other->view && client_of(other->view) == client_of(point->view)) {
				other->pending = false;
			}
		}
		send_frame(client_of(point->view));
	}
}

/* The client's fingers are taken from it. */
static void
cancel_client(struct wl_client *client)
{
	struct point *point;
	struct wl_resource *resource;

	wl_list_for_each(point, &points, link)
	{
		if (point->view && client_of(point->view) == client) {
			set_view(point, NULL);
		}
	}
	wl_resource_for_each(resource, &resources)
	{
		if (wl_resource_get_client(resource) == client) {
			wl_touch_send_cancel(resource);
		}
	}
}

void
touch_cancel(void)
{
	struct point *point, *tmp;

	wl_list_for_each_safe(point, tmp, &points, link)
	{
		if (point->pointer) {
			data_device_cancel_drag();
			release_pointer(get_time());
		} else if (point->view) {
			cancel_client(client_of(point->view));
		}
		free_point(point);
	}
}

struct button *
touch_take(uint32_t serial)
{
	struct pointer *pointer = swc.seat->pointer;
	struct point *point;
	struct compositor_view *view;
	struct button *button;

	if (pointer->buttons.size > 0) {
		return NULL;
	}
	wl_list_for_each(point, &points, link)
	{
		if (!point->view || point->pointer || point->serial != serial) {
			continue;
		}
		view = point->view;
		if (!(button = wl_array_add(&pointer->buttons, sizeof(*button)))) {
			return NULL;
		}
		*button = (struct button){
		    .press = {.value = BTN_LEFT, .serial = serial},
		    .handler = &pointer->client_handler,
		};
		cancel_client(client_of(view));
		point->pointer = true;
		pointer->x = point->x;
		pointer->y = point->y;
		pointer_set_focus(pointer, view);
		return button;
	}
	return NULL;
}

static const struct wl_touch_interface touch_impl = {
    .release = destroy_resource,
};

struct wl_resource *
touch_bind(struct wl_client *client, uint32_t version, uint32_t id)
{
	struct wl_resource *resource;

	resource = wl_resource_create(client, &wl_touch_interface, version, id);
	if (!resource) {
		return NULL;
	}
	wl_resource_set_implementation(resource, &touch_impl, NULL,
	                               &remove_resource);
	wl_list_insert(&resources, wl_resource_get_link(resource));

	return resource;
}
