#include "backend.h"
#include "internal.h"
#include "output.h"
#include "screen.h"
#include "util.h"

#include <stdlib.h>
#include <wld/pixman.h>
#include <wld/wld.h>

bool
backend_initialize(void)
{
	if (getenv("SWC_HEADLESS"))
		return mem_initialize();
	return (!getenv("SWC_VT") && drm_initialize()) || vt_initialize();
}

bool
backend_create_screen(struct wl_list *screens, uint32_t width, uint32_t height,
                      const char *name)
{
	struct output *output;
	struct screen *screen;

	if (!(output = output_new_fb(width, height, name)))
		return false;
	if (!(screen = screen_new(0, output, NULL))) {
		output_destroy(output);
		return false;
	}
	screen->id = 0;
	output->screen = screen;
	wl_list_insert(screens, &screen->link);
	return true;
}

static int
frame_timer(void *data)
{
	struct primary_plane *plane = data;

	plane->waits = false;
	plane->last_frame = get_time();
	view_frame(&plane->view, plane->last_frame);
	return 0;
}

void
backend_frame_later(struct primary_plane *plane)
{
	uint32_t since = get_time() - plane->last_frame;

	if (!plane->timer)
		plane->timer = wl_event_loop_add_timer(swc.event_loop, frame_timer,
		                                       plane);
	plane->waits = true;
	wl_event_source_timer_update(plane->timer, since < 16 ? 16 - since : 1);
}
