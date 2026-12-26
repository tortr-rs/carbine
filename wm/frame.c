/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* What the compositor draws itself: title bars, labels, the app switcher. */
#include <pango/pangocairo.h>
#include <math.h>
#include <string.h>

#include "carbine.h"
#include "kit.h"

#define RADIUS 9
#define BALL 6				/* radius of a button */
#define FIRST 16			/* centre of the first */
#define STEP 20

static cairo_surface_t *over;
static struct swc_picture overpic;

static void
colour(cairo_t *cr, uint32_t c, double a)
{
	cairo_set_source_rgba(cr, (c >> 16 & 255) / 255., (c >> 8 & 255) / 255.,
	    (c & 255) / 255., a);
}

static PangoLayout *
text(cairo_t *cr, const char *font, const char *s, int width)
{
	PangoLayout *l = pango_cairo_create_layout(cr);
	PangoFontDescription *d = pango_font_description_from_string(font);

	pango_layout_set_font_description(l, d);
	pango_font_description_free(d);
	pango_layout_set_text(l, s, -1);
	pango_layout_set_single_paragraph_mode(l, TRUE);
	pango_layout_set_ellipsize(l, PANGO_ELLIPSIZE_END);
	pango_layout_set_width(l, width * PANGO_SCALE);
	pango_layout_set_alignment(l, PANGO_ALIGN_CENTER);
	return l;
}

static void
picture(cairo_surface_t *s, struct swc_picture *p)
{
	cairo_surface_flush(s);
	*p = (struct swc_picture){ cairo_image_surface_get_width(s),
	    cairo_image_surface_get_height(s), cairo_image_surface_get_stride(s),
	    (uint32_t *)cairo_image_surface_get_data(s) };
}

static void
symbol(cairo_t *cr, int b, double x, double y)
{
	double r = 2.6;

	cairo_set_line_width(cr, 1.3);
	cairo_move_to(cr, x - r, y);
	switch (b) {
	case B_CLOSE:
		cairo_move_to(cr, x - r, y - r);
		cairo_line_to(cr, x + r, y + r);
		cairo_move_to(cr, x + r, y - r);
		cairo_line_to(cr, x - r, y + r);
		break;
	case B_ZOOM:
		cairo_line_to(cr, x + r, y);
		cairo_move_to(cr, x, y - r);
		cairo_line_to(cr, x, y + r);
		break;
	default:
		cairo_line_to(cr, x + r, y);
	}
	cairo_stroke(cr);
}

void
frame_free(struct win *w)
{
	if (w->bar) {
		swc_window_set_frame(w->swc, NULL, 0);
		cairo_surface_destroy(w->bar);
		w->bar = NULL;
	}
}

/* Also decides whether the window has a title bar. */
void
frame_draw(struct win *w)
{
	static const uint32_t balls[] = { 0xff3333, 0x3b5bff, 0x00bf63 };
	struct swc_rectangle g;
	struct swc_picture p;
	PangoLayout *l;
	cairo_t *cr;
	int b, th, active = w == focused;
	double x, y = TITLE / 2.;

	if (w->swc->client_decorated || w->full) {
		frame_free(w);
		return;
	}
	swc_window_get_geometry(w->swc, &g);
	if (!g.width)
		return;
	if (!w->bar || cairo_image_surface_get_width(w->bar) != (int)g.width) {
		if (w->bar)
			cairo_surface_destroy(w->bar);
		w->bar = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, g.width, TITLE);
	}
	cr = cairo_create(w->bar);
	cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
	cairo_paint(cr);
	cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
	cairo_arc(cr, RADIUS, RADIUS, RADIUS, M_PI, 1.5 * M_PI);
	cairo_arc(cr, g.width - RADIUS, RADIUS, RADIUS, 1.5 * M_PI, 2 * M_PI);
	cairo_line_to(cr, g.width, TITLE);
	cairo_line_to(cr, 0, TITLE);
	cairo_close_path(cr);
	colour(cr, active ? 0xf2f2f4 : 0xf7f7f8, 1);
	cairo_fill(cr);

	for (b = 0; b < B_LAST; b++) {
		x = FIRST + b * STEP;
		cairo_arc(cr, x, y, BALL, 0, 2 * M_PI);
		colour(cr, active || hot == w ? balls[b] : 0xd0d2d8, 1);
		cairo_fill(cr);
		if (hot != w)
			continue;
		if (pressed == b) {
			cairo_arc(cr, x, y, BALL, 0, 2 * M_PI);
			colour(cr, 0, .25);
			cairo_fill(cr);
		}
		colour(cr, 0xffffff, 1);
		symbol(cr, b, x, y);
	}

	b = FIRST + B_LAST * STEP;
	if (w->swc->title && (int)g.width > 2 * b + 20) {
		l = text(cr, "Sans Medium 10", w->swc->title, g.width - 2 * b);
		pango_layout_get_pixel_size(l, NULL, &th);
		colour(cr, active ? 0x22242a : 0x7b7e88, 1);
		cairo_move_to(cr, b, (TITLE - th) / 2);
		pango_cairo_show_layout(cr, l);
		g_object_unref(l);
	}
	cairo_destroy(cr);
	picture(w->bar, &p);
	swc_window_set_frame(w->swc, &p, active ? 120 : 60);
}

/* The button at x, y on the screen. */
int
frame_hit(struct win *w, int x, int y)
{
	struct swc_rectangle o = win_outer(w);
	int b;

	x -= o.x;
	y -= o.y;
	if (!w->bar || y < TITLE / 2 - 9 || y > TITLE / 2 + 9)
		return B_NONE;
	for (b = 0; b < B_LAST; b++)
		if (abs(x - (FIRST + b * STEP)) <= STEP / 2 - 1)
			return b;
	return B_NONE;
}

static cairo_t *
overlay(int width, int height)
{
	cairo_t *cr;

	overlay_clear();
	over = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
	cr = cairo_create(over);
	return cr;
}

static void
rounded(cairo_t *cr, double x, double y, double w, double h, double r)
{
	cairo_new_sub_path(cr);
	cairo_arc(cr, x + r, y + r, r, M_PI, 1.5 * M_PI);
	cairo_arc(cr, x + w - r, y + r, r, 1.5 * M_PI, 2 * M_PI);
	cairo_arc(cr, x + w - r, y + h - r, r, 0, .5 * M_PI);
	cairo_arc(cr, x + r, y + h - r, r, .5 * M_PI, M_PI);
	cairo_close_path(cr);
}

void
overlay_clear(void)
{
	if (over) {
		swc_set_overlay(NULL, 0, 0);
		cairo_surface_destroy(over);
		over = NULL;
	}
}

/* A name in the middle of a box. */
void
label(const char *s, const struct swc_rectangle *r)
{
	cairo_t *cr = overlay(320, 32);
	PangoLayout *l = text(cr, "Sans Medium 11", s, 296);
	int tw, th;

	pango_layout_get_pixel_size(l, &tw, &th);
	rounded(cr, (296 - tw) / 2, 0, tw + 24, 32, 10);
	colour(cr, 0x22242a, .85);
	cairo_fill(cr);
	colour(cr, 0xffffff, 1);
	cairo_move_to(cr, 12, (32 - th) / 2);
	pango_cairo_show_layout(cr, l);
	g_object_unref(l);
	cairo_destroy(cr);
	picture(over, &overpic);
	swc_set_overlay(&overpic, r->x + (int)r->width / 2 - 160,
	    r->y + (int)r->height / 2 - 16);
}

/* The running apps, last used first, one of them chosen. */
void
switcher(struct app *chosen)
{
	enum { CELL = 104, ICON = 72, PAD = 16 };
	struct swc_rectangle *g = &screen->geometry;
	int n = wl_list_length(&apps), i = 0, skip = 0, max, w, h = CELL + 24 + 2 * PAD;
	struct app *a;
	PangoLayout *l;
	cairo_t *cr;

	max = MAX(((int)g->width - 2 * PAD) / CELL, 1);
	wl_list_for_each(a, &apps, link) {
		if (a == chosen && i >= max)
			skip = i - max + 1;
		i++;
	}
	n = MIN(n, max);
	w = n * CELL + 2 * PAD;
	cr = overlay(w, h);
	rounded(cr, 0, 0, w, h, 18);
	colour(cr, 0x22242a, .8);
	cairo_fill(cr);
	i = -skip;
	wl_list_for_each(a, &apps, link) {
		int x = PAD + i * CELL;

		if (i++ < 0 || i > n)
			continue;
		if (a == chosen) {
			rounded(cr, x, PAD, CELL, CELL, 14);
			colour(cr, 0xffffff, .22);
			cairo_fill(cr);
			l = text(cr, "Sans Medium 11", a->name, CELL);
			colour(cr, 0xffffff, 1);
			cairo_move_to(cr, x, PAD + CELL + 6);
			pango_cairo_show_layout(cr, l);
			g_object_unref(l);
		}
		k_icon(cr, a->icon, x + (CELL - ICON) / 2, PAD + (CELL - ICON) / 2, ICON);
	}
	cairo_destroy(cr);
	picture(over, &overpic);
	swc_set_overlay(&overpic, g->x + ((int)g->width - w) / 2,
	    g->y + ((int)g->height - h) / 2);
}
