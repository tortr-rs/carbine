/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* What the compositor draws itself: title bars, shadows, background, labels, the
 * app switcher. Everything about the look is in this file. */
#include <pango/pangocairo.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "carbine.h"
#include "kit.h"

const int TITLE = 28;			/* height of a title bar */
#define RADIUS 9			/* of its corners, 12 at most */
#define FONT "Sans Medium 10"

#define BALL 6				/* radius of a button */
#define FIRST 16			/* centre of the first */
#define STEP 20				/* from one to the next */
static const uint32_t balls[] = { 0xff3333, 0x3b5bff, 0x00bf63 };
				/* close, minimise, zoom */
#define BALL_OFF 0xd0d2d8
#define SYMBOL 0xffffff

/* the other windows, and the one in front */
static const uint32_t face[] = { 0xf7f7f8, 0xf2f2f4 };
static const uint32_t ink[] = { 0x7b7e88, 0x22242a };
static const int dark[] = { 60, 120 };	/* the shadow, 0 to 255 */

#define SHADOW 28			/* how far it reaches, 64 at most */
#define SHADOW_DOWN 9

#define BACK_TOP 0x737d8c
#define BACK_BOTTOM 0xb8bfc9

#define PANEL 0x22242a			/* labels and the switcher */
#define PANEL_FONT "Sans Medium 11"
#define PANEL_INK 0xffffff

static cairo_surface_t *over;
static struct swc_picture overpic;

static void
colour(cairo_t *cr, uint32_t c, double a)
{
	cairo_set_source_rgba(cr, (c >> 16 & 255) / 255., (c >> 8 & 255) / 255.,
	    (c & 255) / 255., a);
}

static void
stop(cairo_pattern_t *g, double at, uint32_t c)
{
	cairo_pattern_add_color_stop_rgb(g, at, (c >> 16 & 255) / 255.,
	    (c >> 8 & 255) / 255., (c & 255) / 255.);
}

/* Shadows and background: $CARBINE_BACKGROUND, a PNG, to cover the screen; or a soft grey. */
void
look_init(void)
{
	static struct swc_picture p;
	const char *file = getenv("CARBINE_BACKGROUND");
	int w = screen->geometry.width, h = screen->geometry.height;
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h), *im;
	cairo_t *cr = cairo_create(s);
	cairo_pattern_t *g;
	double iw, ih, k;

	g = cairo_pattern_create_linear(0, 0, 0, h);
	stop(g, 0, BACK_TOP);
	stop(g, 1, BACK_BOTTOM);
	cairo_set_source(cr, g);
	cairo_paint(cr);
	cairo_pattern_destroy(g);
	if (file) {
		im = cairo_image_surface_create_from_png(file);
		if (cairo_surface_status(im) == CAIRO_STATUS_SUCCESS) {
			iw = cairo_image_surface_get_width(im);
			ih = cairo_image_surface_get_height(im);
			k = MAX(w / iw, h / ih);
			cairo_translate(cr, (w - iw * k) / 2, (h - ih * k) / 2);
			cairo_scale(cr, k, k);
			cairo_set_source_surface(cr, im, 0, 0);
			cairo_paint(cr);
		} else
			fprintf(stderr, "carbine: %s: not a PNG\n", file);
		cairo_surface_destroy(im);
	}
	cairo_destroy(cr);
	cairo_surface_flush(s);
	p = (struct swc_picture){ w, h, cairo_image_surface_get_stride(s),
	    (uint32_t *)cairo_image_surface_get_data(s) };
	swc_set_background(&p);
	swc_set_shadow(SHADOW, SHADOW_DOWN);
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
	colour(cr, face[active], 1);
	cairo_fill(cr);

	for (b = 0; b < B_LAST; b++) {
		x = FIRST + b * STEP;
		cairo_arc(cr, x, y, BALL, 0, 2 * M_PI);
		colour(cr, active || hot == w ? balls[b] : BALL_OFF, 1);
		cairo_fill(cr);
		if (hot != w)
			continue;
		if (pressed == b) {
			cairo_arc(cr, x, y, BALL, 0, 2 * M_PI);
			colour(cr, 0, .25);
			cairo_fill(cr);
		}
		colour(cr, SYMBOL, 1);
		symbol(cr, b, x, y);
	}

	b = FIRST + B_LAST * STEP;
	if ((int)g.width > 2 * b + 20) {
		l = text(cr, FONT, win_title(w), g.width - 2 * b);
		pango_layout_get_pixel_size(l, NULL, &th);
		colour(cr, ink[active], 1);
		cairo_move_to(cr, b, (TITLE - th) / 2);
		pango_cairo_show_layout(cr, l);
		g_object_unref(l);
	}
	cairo_destroy(cr);
	picture(w->bar, &p);
	swc_window_set_frame(w->swc, &p, dark[active]);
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
	PangoLayout *l = text(cr, PANEL_FONT, s, 296);
	int tw, th;

	pango_layout_get_pixel_size(l, &tw, &th);
	rounded(cr, (296 - tw) / 2, 0, tw + 24, 32, 10);
	colour(cr, PANEL, .85);
	cairo_fill(cr);
	colour(cr, PANEL_INK, 1);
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
	colour(cr, PANEL, .8);
	cairo_fill(cr);
	i = -skip;
	wl_list_for_each(a, &apps, link) {
		int x = PAD + i * CELL;

		if (i++ < 0 || i > n)
			continue;
		if (a == chosen) {
			rounded(cr, x, PAD, CELL, CELL, 14);
			colour(cr, PANEL_INK, .22);
			cairo_fill(cr);
			l = text(cr, PANEL_FONT, a->name, CELL);
			colour(cr, PANEL_INK, 1);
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
