/* swc: libswc/screen.c
 *
 * Copyright (c) 2013, 2014 Michael Forney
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

#include "screen.h"
#include "backend.h"
#include "compositor.h"
#include "drm.h"
#include "event.h"
#include "internal.h"
#include "layer_shell.h"
#include "mode.h"
#include "output.h"
#include "plane.h"
#include "pointer.h"
#include "seat.h"
#include "util.h"

#include <stdlib.h>

#define INTERNAL(s) ((struct screen *)(s))

static struct screen *active_screen;
static bool mirrored; /* some screen is */
static bool dirty;    /* one came or went */
static const struct swc_screen_handler null_handler;

static bool
handle_motion(struct pointer_handler *handler,
              uint32_t time,
              wl_fixed_t x,
              wl_fixed_t y);

struct pointer_handler screens_pointer_handler = {
    .motion = handle_motion,
};

EXPORT void
swc_screen_set_handler(struct swc_screen *base,
                       const struct swc_screen_handler *handler,
                       void *data)
{
	struct screen *screen = INTERNAL(base);

	screen->handler = handler;
	screen->handler_data = data;
}

bool
screens_initialize(void)
{
	wl_list_init(&swc.screens);

	if (!swc.backend->create_screens()) {
		return false;
	}

	if (wl_list_empty(&swc.screens)) {
		return false;
	}

	return true;
}

static void
screen_destroy(struct screen *screen);

void
screens_finalize(void)
{
	struct screen *screen, *tmp;

	wl_list_for_each_safe(screen, tmp, &swc.screens, link)
	{
		screen->handler = &null_handler;
		screen_destroy(screen);
	}
}

struct screen *
screen_new(uint32_t crtc, struct output *output, struct plane *cursor_plane)
{
	struct screen *screen;
	uint32_t ids = 0;
	int32_t x = 0;

	/* until the window manager places it */
	wl_list_for_each(screen, &swc.screens, link)
	{
		x = MAX(x, screen->base.geometry.x +
		               (int32_t)screen->base.geometry.width);
		ids |= screen_mask(screen);
	}

	if (!(screen = calloc(1, sizeof(*screen)))) {
		goto error0;
	}
	while (ids & screen_mask(screen)) {
		++screen->id;
	}

	screen->crtc = crtc;
	if (!primary_plane_initialize(&screen->planes.primary,
	                              crtc,
	                              output->preferred_mode,
	                              &output->connector,
	                              1)) {
		ERROR("Failed to initialize primary plane\n");
		goto error1;
	}

	screen->handler = &null_handler;
	wl_signal_init(&screen->destroy_signal);
	wl_list_init(&screen->outputs);
	wl_list_init(&screen->modifiers);

	view_move(&screen->planes.primary.view, x, 0);
	screen->base.geometry = screen->planes.primary.view.geometry;
	screen->base.usable_geometry = screen->base.geometry;
	screen->base.name = output->name;
	screen->base.width_mm = output->physical_width;
	screen->base.height_mm = output->physical_height;
	screen->base.scale = 1;
	if (!compositor_add_screen(screen)) {
		goto error2;
	}

	if (cursor_plane) {
		cursor_plane->screen = screen;
	}
	screen->planes.cursor = cursor_plane;
	wl_list_insert(&screen->outputs, &output->link);
	output->screen = screen;
	wl_list_insert(swc.screens.prev, &screen->link);
	dirty = true;

	swc.manager->new_screen(&screen->base);

	return screen;

error2:
	primary_plane_finalize(&screen->planes.primary);
error1:
	free(screen);
error0:
	return NULL;
}

static void
screen_destroy(struct screen *screen)
{
	struct output *output, *next;

	if (active_screen == screen) {
		active_screen = NULL;
	}
	if (screen->handler->destroy) {
		screen->handler->destroy(screen->handler_data);
	}
	wl_signal_emit_mutable(&screen->destroy_signal, NULL);
	wl_list_for_each_safe(output, next, &screen->outputs, link)
	    output_destroy(output);
	primary_plane_finalize(&screen->planes.primary);
	if (screen->planes.cursor) {
		plane_destroy(screen->planes.cursor);
	}
	free(screen);
}

void
screen_remove(struct screen *screen)
{
	struct plane *cursor = screen->planes.cursor;

	if (cursor) {
		view_attach(&cursor->view, NULL);
		view_update(&cursor->view);
		cursor->screen = NULL;
		screen->planes.cursor = NULL;
	}
	compositor_leave_screen(screen);
	layer_shell_leave_screen(screen);
	wl_list_remove(&screen->link);
	dirty = true;
	screen_destroy(screen);
}

struct plane *
screen_cursor_plane(struct screen *screen)
{
	return mirrored ? NULL : screen->planes.cursor;
}

struct output *
screen_output(struct screen *screen)
{
	struct output *output;

	return wl_container_of(screen->outputs.next, output, link);
}

EXPORT size_t
swc_screen_get_modes(struct swc_screen *base, struct swc_mode *v, size_t n)
{
	struct screen *screen = INTERNAL(base);
	struct mode *mode;
	size_t i = 0;

	wl_array_for_each(mode, &screen_output(screen)->modes)
	{
		if (i < n) {
			v[i] = (struct swc_mode){
			    mode->width, mode->height, mode->refresh, mode->preferred,
			    mode_equal(mode, &screen->planes.primary.mode)};
		}
		++i;
	}
	return i;
}

/* Whether that changed anything. */
static bool
set_mode(struct screen *screen, const struct swc_mode *want)
{
	struct primary_plane *plane = &screen->planes.primary;
	struct mode *mode;

	wl_array_for_each(mode, &screen_output(screen)->modes)
	{
		if (mode->width != want->width || mode->height != want->height ||
		    mode->refresh != want->refresh) {
			continue;
		}
		return !mode_equal(mode, &plane->mode) &&
		       primary_plane_set_mode(plane, mode);
	}
	return false;
}

EXPORT void
swc_place_screens(const struct swc_placement *v, size_t n)
{
	struct screen *screen, *main = NULL;
	struct wl_list *at = &swc.screens;
	struct swc_rectangle g;
	const struct mode *mode;
	struct pointer *pointer = swc.seat->pointer;
	static bool placed;
	struct screen *on = placed ? pointer_get_screen(pointer) : NULL;
	struct swc_rectangle old = on ? on->base.geometry : (struct swc_rectangle){0};
	uint32_t changed = 0;
	bool mirror, was = mirrored;
	size_t i;

	mirrored = false;
	for (i = 0; i < n; ++i) {
		screen = INTERNAL(v[i].screen);
		if (at->next != &screen->link) {
			wl_list_remove(&screen->link);
			wl_list_insert(at, &screen->link);
			dirty = true;
		}
		at = &screen->link;
		if (!main) {
			main = screen;
		}
		mirror = v[i].mirror && screen != main;
		mirrored |= mirror;
		if (set_mode(screen, &v[i].mode)) {
			changed |= screen_mask(screen);
		}
		mode = &screen->planes.primary.mode;
		g = mirror ? main->base.geometry
		           : (struct swc_rectangle){v[i].x, v[i].y,
		                                    mode->width / v[i].scale,
		                                    mode->height / v[i].scale};
		if (memcmp(&g, &screen->base.geometry, sizeof(g)) != 0 ||
		    screen->base.scale != v[i].scale || screen->mirror != mirror) {
			changed |= screen_mask(screen);
			screen->base.geometry = screen->planes.primary.view.geometry = g;
			screen->base.scale = v[i].scale;
			screen->mirror = mirror;
		}
	}
	if (!changed && !dirty && was == mirrored) {
		return;
	}
	dirty = false;
	wl_list_for_each(screen, &swc.screens, link)
	{
		if (changed & screen_mask(screen)) {
			output_changed(screen_output(screen));
		}
	}
	if (on) { /* it stays where it is on its screen */
		g = on->base.geometry;
		pointer->x = wl_fixed_from_double(
		    g.x + (wl_fixed_to_double(pointer->x) - old.x) * g.width / old.width);
		pointer->y = wl_fixed_from_double(
		    g.y + (wl_fixed_to_double(pointer->y) - old.y) * g.height / old.height);
	} else if (!placed && main) {
		g = main->base.geometry;
		pointer->x = wl_fixed_from_int(g.x + (int32_t)g.width / 2);
		pointer->y = wl_fixed_from_int(g.y + (int32_t)g.height / 2);
	}
	placed = true;
	compositor_place_screens();
	layer_shell_place_screens();
	wl_list_for_each(screen, &swc.screens, link)
	{
		screen_update_usable_geometry(screen);
		if (changed & screen_mask(screen) &&
		    screen->handler->geometry_changed) {
			screen->handler->geometry_changed(screen->handler_data);
		}
	}
	pointer_place_screens(swc.seat->pointer);
}

void
screen_update_usable_geometry(struct screen *screen)
{
	pixman_region32_t total_usable, usable;
	pixman_box32_t *extents;
	struct screen_modifier *modifier;
	struct swc_rectangle *geom = &screen->base.geometry;

	DEBUG("Updating usable geometry\n");

	pixman_region32_init_rect(
	    &total_usable, geom->x, geom->y, geom->width, geom->height);
	pixman_region32_init(&usable);

	wl_list_for_each(modifier, &screen->modifiers, link)
	{
		modifier->modify(modifier, geom, &usable);
		pixman_region32_intersect(&total_usable, &total_usable, &usable);
	}

	extents = pixman_region32_extents(&total_usable);

	if (extents->x1 != screen->base.usable_geometry.x ||
	    extents->y1 != screen->base.usable_geometry.y ||
	    (extents->x2 - extents->x1) != screen->base.usable_geometry.width ||
	    (extents->y2 - extents->y1) != screen->base.usable_geometry.height) {
		screen->base.usable_geometry.x = extents->x1;
		screen->base.usable_geometry.y = extents->y1;
		screen->base.usable_geometry.width = extents->x2 - extents->x1;
		screen->base.usable_geometry.height = extents->y2 - extents->y1;

		if (screen->handler->usable_geometry_changed) {
			screen->handler->usable_geometry_changed(screen->handler_data);
		}
	}
}

bool
handle_motion(struct pointer_handler *handler,
              uint32_t time,
              wl_fixed_t fx,
              wl_fixed_t fy)
{
	struct screen *screen;
	int32_t x = wl_fixed_to_int(fx), y = wl_fixed_to_int(fy);

	wl_list_for_each(screen, &swc.screens, link)
	{
		if (rectangle_contains_point(&screen->base.geometry, x, y)) {
			if (screen != active_screen) {
				active_screen = screen;

				if (screen->handler->entered) {
					screen->handler->entered(screen->handler_data);
				}
			}
			break;
		}
	}

	return false;
}
