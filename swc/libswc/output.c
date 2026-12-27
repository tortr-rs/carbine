#include "output.h"
#include "drm.h"
#include "internal.h"
#include "mode.h"
#include "screen.h"
#include "util.h"
#include "xdg_output.h"

#include <drm.h>
#include <xf86drm.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct wl_output_interface output_impl = {
    .release = destroy_resource,
};

/* all: every mode, not just the current one */
static void
send_state(struct output *output, struct wl_resource *resource, bool all)
{
	struct screen *screen = output->screen;
	struct mode *mode;
	uint32_t version = wl_resource_get_version(resource), flags;

	wl_output_send_geometry(resource, screen->base.geometry.x,
	                        screen->base.geometry.y, output->physical_width,
	                        output->physical_height, 0, "unknown", "unknown",
	                        WL_OUTPUT_TRANSFORM_NORMAL);

	wl_array_for_each(mode, &output->modes)
	{
		flags = mode->preferred ? WL_OUTPUT_MODE_PREFERRED : 0;
		if (mode_equal(&screen->planes.primary.mode, mode)) {
			flags |= WL_OUTPUT_MODE_CURRENT;
		} else if (!all) {
			continue;
		}
		wl_output_send_mode(resource, flags, mode->width, mode->height,
		                    mode->refresh);
	}

	if (all && version >= 4) {
		wl_output_send_name(resource, output->name);
		wl_output_send_description(resource, output->name);
	}

	if (version >= 2) {
		wl_output_send_scale(resource, screen->base.scale);
		wl_output_send_done(resource);
	}
}

/* Its screen has another mode, scale or place. */
void
output_changed(struct output *output)
{
	struct wl_resource *resource;

	xdg_output_changed(output);
	wl_resource_for_each(resource, &output->resources)
	    send_state(output, resource, false);
}

static void
bind_output(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct output *output = data;
	struct wl_resource *resource;

	resource = wl_resource_create(client, &wl_output_interface, version, id);

	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}

	wl_resource_set_implementation(resource, &output_impl, output,
	                               &remove_resource);
	if (!output->screen) { /* it was unplugged a moment ago */
		wl_resource_set_user_data(resource, NULL);
		wl_list_init(wl_resource_get_link(resource));
		return;
	}
	wl_list_insert(&output->resources, wl_resource_get_link(resource));
	send_state(output, resource, true);
}

/* What both kinds of output start with. */
static struct output *
output_create(void)
{
	struct output *output = calloc(1, sizeof(*output));

	if (!output) {
		return NULL;
	}
	output->global = wl_global_create(swc.display, &wl_output_interface, 4,
	                                  output, &bind_output);
	if (!output->global) {
		free(output);
		return NULL;
	}
	wl_list_init(&output->resources);
	wl_list_init(&output->xdg_resources);
	wl_array_init(&output->modes);
	return output;
}

struct output *
output_new(drmModeConnectorPtr connector)
{
	struct output *output;
	struct mode *modes;
	const char *name;
	uint32_t i, n;

	if (!(output = output_create())) {
		ERROR("Failed to create output\n");
		return NULL;
	}
	output->physical_width = connector->mmWidth;
	output->physical_height = connector->mmHeight;
	output->connector = connector->connector_id;

	if (connector->count_modes == 0 ||
	    !(modes = wl_array_add(&output->modes,
	                           connector->count_modes * sizeof(*modes)))) {
		output_destroy(output);
		return NULL;
	}

	for (i = n = 0; i < connector->count_modes; ++i) {
		if (n > 0 && connector->modes[i].flags & DRM_MODE_FLAG_INTERLACE) {
			continue;
		}
		mode_initialize(&modes[n], &connector->modes[i]);

		if (modes[n].preferred) {
			output->preferred_mode = &modes[n];
		}
		++n;
	}
	output->modes.size = n * sizeof(*modes);

	if (!output->preferred_mode) {
		output->preferred_mode = &modes[0];
	}

	if (!(name = drmModeGetConnectorTypeName(connector->connector_type)))
		name = "UNKNOWN";
	snprintf(output->name, sizeof(output->name), "%s-%d", name, connector->connector_type_id);

	return output;
}

struct output *
output_new_fb(const struct mode *modes, size_t n, uint32_t mm_width,
              uint32_t mm_height, const char *name)
{
	struct output *output = output_create();
	struct mode *v;

	if (!output) {
		return NULL;
	}
	if (!(v = wl_array_add(&output->modes, n * sizeof(*v)))) {
		output_destroy(output);
		return NULL;
	}
	memcpy(v, modes, n * sizeof(*v));
	v[0].preferred = true;
	output->preferred_mode = v;
	output->physical_width = mm_width;
	output->physical_height = mm_height;
	snprintf(output->name, sizeof(output->name), "%s", name);
	return output;
}

static void
forget_resources(struct wl_list *resources)
{
	struct wl_resource *resource, *tmp;

	wl_resource_for_each_safe(resource, tmp, resources)
	{
		wl_resource_set_user_data(resource, NULL);
		wl_list_remove(wl_resource_get_link(resource));
		wl_list_init(wl_resource_get_link(resource));
	}
}

static void
output_free(struct output *output)
{
	if (output->grave) {
		wl_event_source_remove(output->grave);
	}
	wl_global_destroy(output->global);
	wl_array_release(&output->modes);
	free(output);
}

static int
bury(void *data)
{
	output_free(data);
	return 0;
}

/* Clients learn of it later than we do, and must not be punished for what they
 * still ask of it: their resources do nothing any more, and the global can be
 * bound for a while. */
void
output_destroy(struct output *output)
{
	forget_resources(&output->resources);
	forget_resources(&output->xdg_resources);
	output->screen = NULL;
	wl_global_remove(output->global);
	output->grave =
	    wl_event_loop_add_timer(swc.event_loop, &bury, output);
	if (!output->grave ||
	    wl_event_source_timer_update(output->grave, 5000) < 0) {
		output_free(output);
	}
}
