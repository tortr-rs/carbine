/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * Screenshots, from the picture the compositor has: each screen, or a region
 * or window chosen with the pointer.
 */

#include <sys/stat.h>
#include <cairo.h>
#include <dev/evdev/input-event-codes.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "carbine.h"

int shooting;			/* choosing what to take */
static int bywindow, dragging;
static int px, py, ax, ay;	/* the pointer, and where the drag began */

/* Cut r out of the screen that shows most of it, into ~/Pictures. */
static void
save(struct swc_rectangle r)
{
	struct swc_screen *on = screen_at(r);
	const struct swc_rectangle *g = &on->geometry;
	struct swc_picture p;
	cairo_surface_t *all, *s;
	cairo_t *cr;
	char dir[PATH_MAX], path[PATH_MAX + 64], name[64];
	const char *home = getenv("HOME");
	time_t t = time(NULL);
	int x0, y0, x1, y1, i, fd;

	x0 = MAX(r.x - g->x, 0);
	y0 = MAX(r.y - g->y, 0);
	x1 = MIN(r.x - g->x + (int)r.width, (int)g->width);
	y1 = MIN(r.y - g->y + (int)r.height, (int)g->height);
	if (!home || x1 <= x0 || y1 <= y0 || !swc_screen_picture(on, &p))
		return;
	all = cairo_image_surface_create_for_data((unsigned char *)p.data,
	    CAIRO_FORMAT_RGB24, p.width, p.height, p.stride);
	s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, (x1 - x0) * on->scale,
	    (y1 - y0) * on->scale);
	cr = cairo_create(s);
	cairo_set_source_surface(cr, all, -x0 * on->scale, -y0 * on->scale);
	cairo_paint(cr);
	cairo_destroy(cr);
	cairo_surface_destroy(all);

	/* writing a PNG takes long: a copy of us does it */
	if (fork() == 0) {
		snprintf(dir, sizeof(dir), "%s/Pictures", home);
		mkdir(dir, 0755);
		strftime(name, sizeof(name), "Screenshot %Y-%m-%d at %H.%M.%S",
		    localtime(&t));
		snprintf(path, sizeof(path), "%s/%s.png", dir, name);
		/* the other screens' are written at the same time */
		for (i = 2; (fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644)) < 0 &&
		    errno == EEXIST && i < 100; i++)
			snprintf(path, sizeof(path), "%s/%s (%d).png", dir, name, i);
		if (fd < 0 || cairo_surface_write_to_png(s, path) != CAIRO_STATUS_SUCCESS)
			fprintf(stderr, "carbine: %s: not written\n", path);
		_exit(0);
	}
	cairo_surface_destroy(s);
}

static struct swc_rectangle
dragged(void)
{
	return (struct swc_rectangle){ MIN(ax, px), MIN(ay, py),
	    abs(px - ax), abs(py - ay) };
}

static struct win *
pointed(void)
{
	enum swc_part part;
	struct swc_window *s = swc_window_at(px, py, &part);
	struct win *w;

	wl_list_for_each(w, &wins, link)
		if (w->swc == s)
			return w;
	return NULL;
}

static void
draw(void)
{
	struct swc_rectangle r;
	struct win *w = NULL;

	if (bywindow ? !(w = pointed()) : !dragging) {
		overlay_clear();
		return;
	}
	r = bywindow ? win_outer(w) : dragged();
	shot_draw(&r, bywindow);
}

static void
end(void)
{
	shooting = dragging = 0;
	overlay_clear();
	cursor(NULL);
}

void
shot_cancel(void)
{
	if (shooting)
		end();
}

void
shot_screen(void)
{
	struct scr *s;

	wl_list_for_each(s, &screens, link)
		if (!s->mirror)
			save(s->swc->geometry);
}

void
shot_choose(void)
{
	int32_t x = 0, y = 0;

	spread(0);
	shooting = 1;
	bywindow = dragging = 0;
	if (swc_cursor_position(&x, &y))
		px = wl_fixed_to_int(x), py = wl_fixed_to_int(y);
	overlay_clear();
	swc_cursor_set_position(x, y);	/* from now on the pointer is ours */
	cursor("crosshair");
}

void
shot_key(uint32_t sym)
{
	if (sym == XKB_KEY_Escape)
		end();
	else if (sym == XKB_KEY_space && !dragging) {
		bywindow = !bywindow;
		draw();
	}
}

void
shot_motion(int x, int y)
{
	if (x == px && y == py)	/* we are told after our own drawing, too */
		return;
	px = x;
	py = y;
	draw();
}

void
shot_button(uint32_t which, uint32_t state)
{
	struct swc_rectangle r;
	struct win *w;

	if (which != BTN_LEFT)
		return;
	if (bywindow) {
		if (state && (w = pointed())) {
			end();
			win_focus(w);	/* to the top, so that all of it is seen */
			save(win_outer(w));
		}
	} else if (state) {
		dragging = 1;
		ax = px;
		ay = py;
	} else if (dragging) {
		r = dragged();
		end();
		save(r);
	}
}
