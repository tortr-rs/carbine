/* wp_cursor_shape_v1: clients name a cursor, the window manager draws it. */
#include "cursor_shape.h"
#include "internal.h"
#include "pointer.h"
#include "seat.h"
#include "util.h"

#include "cursor-shape-v1-server-protocol.h"

/* in the order of the protocol, from 1; CSS names, as in cursor themes */
static const char *const names[] = {
    NULL,          "default",     "context-menu", "help",        "pointer",
    "progress",    "wait",        "cell",         "crosshair",   "text",
    "vertical-text", "alias",     "copy",         "move",        "no-drop",
    "not-allowed", "grab",        "grabbing",     "e-resize",    "n-resize",
    "ne-resize",   "nw-resize",   "s-resize",     "se-resize",   "sw-resize",
    "w-resize",    "ew-resize",   "ns-resize",    "nesw-resize", "nwse-resize",
    "col-resize",  "row-resize",  "all-scroll",   "zoom-in",     "zoom-out",
};

static void
set_shape(struct wl_client *client, struct wl_resource *resource,
          uint32_t serial, uint32_t shape)
{
	if (shape == 0 || shape >= ARRAY_LENGTH(names)) {
		wl_resource_post_error(resource,
		                       WP_CURSOR_SHAPE_DEVICE_V1_ERROR_INVALID_SHAPE,
		                       "no shape %u", shape);
		return;
	}
	if (client == swc.seat->pointer->focus.client && swc.manager->cursor) {
		swc.manager->cursor(names[shape]);
	}
}

static const struct wp_cursor_shape_device_v1_interface device_impl = {
    .destroy = destroy_resource,
    .set_shape = set_shape,
};

static void
get_pointer(struct wl_client *client, struct wl_resource *resource, uint32_t id,
            struct wl_resource *pointer)
{
	struct wl_resource *device;

	device = wl_resource_create(client, &wp_cursor_shape_device_v1_interface,
	                            wl_resource_get_version(resource), id);
	if (!device) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(device, &device_impl, NULL, NULL);
}

static const struct wp_cursor_shape_manager_v1_interface manager_impl = {
    .destroy = destroy_resource,
    .get_pointer = get_pointer,
    .get_tablet_tool_v2 = get_pointer, /* there are none */
};

static void
bind_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource;

	resource = wl_resource_create(client, &wp_cursor_shape_manager_v1_interface,
	                              version, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &manager_impl, NULL, NULL);
}

struct wl_global *
cursor_shape_manager_create(struct wl_display *display)
{
	return wl_global_create(display, &wp_cursor_shape_manager_v1_interface, 1,
	                        NULL, &bind_manager);
}
