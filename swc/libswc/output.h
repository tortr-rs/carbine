#ifndef SWC_OUTPUT_H
#define SWC_OUTPUT_H

#include <pixman.h>
#include <stdint.h>
#include <wayland-util.h>
#include <xf86drmMode.h>

struct wl_display;

struct output {
	struct wl_resource *resource;
	struct screen *screen;

	char name[24];
	/* The physical dimensions (in mm) of this output */
	uint32_t physical_width, physical_height;

	struct wl_array modes;
	struct mode *preferred_mode;

	/* The DRM connector corresponding to this output */
	uint32_t connector;

	bool lost; /* unplugged, but the only one */

	struct wl_global *global;
	struct wl_list resources, xdg_resources;
	struct wl_event_source *grave; /* until the global goes too */
	struct wl_list link;
};

struct output *
output_new(drmModeConnector *connector);
struct output *
output_new_fb(const struct mode *modes, size_t n, uint32_t mm_width,
              uint32_t mm_height, const char *name);
void
output_changed(struct output *output);
void
output_destroy(struct output *output);

#endif
