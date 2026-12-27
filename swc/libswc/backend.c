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

struct screen *
backend_create_screen(const struct mode *modes, size_t n, uint32_t mm_width,
                      uint32_t mm_height, const char *name)
{
	struct output *output;
	struct screen *screen;

	if (!(output = output_new_fb(modes, n, mm_width, mm_height, name)))
		return NULL;
	if (!(screen = screen_new(0, output, NULL)))
		output_destroy(output);
	return screen;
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
