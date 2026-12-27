/* wp_viewporter: a client shows a part of its buffer, at another size. */
#include "viewporter.h"
#include "surface.h"
#include "util.h"

#include "viewporter-server-protocol.h"

static struct surface *
surface_of(struct wl_resource *resource)
{
	struct surface *surface = wl_resource_get_user_data(resource);

	if (!surface) {
		wl_resource_post_error(resource, WP_VIEWPORT_ERROR_NO_SURFACE,
		                       "the surface is gone");
	}
	return surface;
}

static void
set_source(struct wl_client *client, struct wl_resource *resource, wl_fixed_t x,
           wl_fixed_t y, wl_fixed_t w, wl_fixed_t h)
{
	struct surface *surface = surface_of(resource);
	const wl_fixed_t none = wl_fixed_from_int(-1);
	struct viewport *v;

	if (!surface) {
		return;
	}
	if ((x != none || y != none || w != none || h != none) &&
	    (x < 0 || y < 0 || w <= 0 || h <= 0)) {
		wl_resource_post_error(resource, WP_VIEWPORT_ERROR_BAD_VALUE,
		                       "bad source");
		return;
	}
	v = &surface->pending.state.viewport;
	v->x = wl_fixed_to_double(x);
	v->y = wl_fixed_to_double(y);
	v->w = wl_fixed_to_double(w);
	v->h = wl_fixed_to_double(h);
	surface->pending.commit |= SURFACE_COMMIT_VIEWPORT;
}

static void
set_destination(struct wl_client *client, struct wl_resource *resource,
                int32_t width, int32_t height)
{
	struct surface *surface = surface_of(resource);

	if (!surface) {
		return;
	}
	if ((width != -1 || height != -1) && (width <= 0 || height <= 0)) {
		wl_resource_post_error(resource, WP_VIEWPORT_ERROR_BAD_VALUE,
		                       "bad size");
		return;
	}
	surface->pending.state.viewport.width = width;
	surface->pending.state.viewport.height = height;
	surface->pending.commit |= SURFACE_COMMIT_VIEWPORT;
}

static const struct wp_viewport_interface viewport_impl = {
    .destroy = destroy_resource,
    .set_source = set_source,
    .set_destination = set_destination,
};

static void
viewport_destroy(struct wl_resource *resource)
{
	struct surface *surface = wl_resource_get_user_data(resource);

	if (surface) {
		surface->viewport = NULL;
		surface->pending.state.viewport =
		    (struct viewport){-1, -1, -1, -1, -1, -1};
		surface->pending.commit |= SURFACE_COMMIT_VIEWPORT;
	}
}

static void
get_viewport(struct wl_client *client, struct wl_resource *resource, uint32_t id,
             struct wl_resource *surface_resource)
{
	struct surface *surface = wl_resource_get_user_data(surface_resource);
	struct wl_resource *viewport;

	if (surface->viewport) {
		wl_resource_post_error(resource, WP_VIEWPORTER_ERROR_VIEWPORT_EXISTS,
		                       "the surface has a viewport");
		return;
	}
	viewport = wl_resource_create(client, &wp_viewport_interface,
	                              wl_resource_get_version(resource), id);
	if (!viewport) {
		wl_client_post_no_memory(client);
		return;
	}
	surface->viewport = viewport;
	wl_resource_set_implementation(viewport, &viewport_impl, surface,
	                               &viewport_destroy);
}

static const struct wp_viewporter_interface viewporter_impl = {
    .destroy = destroy_resource,
    .get_viewport = get_viewport,
};

static void
bind_viewporter(struct wl_client *client, void *data, uint32_t version,
                uint32_t id)
{
	struct wl_resource *resource;

	resource = wl_resource_create(client, &wp_viewporter_interface, version, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &viewporter_impl, NULL, NULL);
}

struct wl_global *
viewporter_create(struct wl_display *display)
{
	return wl_global_create(display, &wp_viewporter_interface, 1, NULL,
	                        &bind_viewporter);
}
