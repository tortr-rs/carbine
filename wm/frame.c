/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* What the compositor draws itself: title bars, shadows, background, labels, the
 * app switcher. Everything about the look is in this file. */
#include <pango/pangocairo.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "carbine.h"
#include "kit.h"

const int TITLE = 22;			/* height of a title bar */
#define RADIUS 4.5			/* of its corners */
#define FONT "Go,Geist,sans-serif 13px"
#define BASE 15				/* where its text stands */

/* the other windows, and the one in front */
static const uint32_t edge[] = { 0xf4f4f4, 0xe2e2e2 };	/* top row */
static const uint32_t metal[][2] = { { 0xededed, 0xd8d8d8 }, { 0xcfcfcf, 0xa7a7a7 } };
static const uint32_t line[] = { 0x999999, 0x515151 };	/* bottom row */
static const uint32_t ink[] = { 0x808080, 0x000000 };
static const int shadows[][4] = {	/* reach, down, alpha, line around: see swc.h */
	{ 16, 9, 90, 37 }, { 36, 15, 118, 46 }
};

#define BALL 7				/* radius of a button */
#define FIRST 15			/* centre of the first */
#define STEP 21				/* from one to the next */
#define BALL_Y 11
#define SYMBOL .7			/* alpha */
static const struct ball {
	uint32_t rim[3], body[3];	/* top, middle, foot */
	double	 cap, glow;		/* light at the top and at the foot */
	uint32_t symbol;
} balls[] = {				/* close, minimise, zoom */
	{ { 0x6e3036, 0xa83d40, 0xc99494 }, { 0x8c2c2e, 0xf83c3b, 0xff9896 }, .85, .4, 0x4d0000 },
	{ { 0x98382f, 0xc2703a, 0xcca468 }, { 0xb0482a, 0xf8c064, 0xffe886 }, .85, .15, 0x7a3a00 },
	{ { 0x426a30, 0x648a50, 0x90ae6a }, { 0x42732c, 0x92d068, 0xc0e68a }, .8, .25, 0x1f4d00 },
}, off =
	{ { 0x929292, 0xb1b1b1, 0xc8c8c8 }, { 0xb4b4b4, 0xd4d4d4, 0xe4e4e4 }, .7, .3, 0 };

static const char *const wallpapers[] = {	/* installed, or in the source tree */
	"../share/carbine/wallpapers/crete-coast.jpg", "../art/wallpaper/crete-coast.jpg"
};
#define BACK_TOP 0x3c5a8c		/* with no picture */
#define BACK_BOTTOM 0x8fa9cc

const int DIM = 120;			/* of what is behind the spread, 0 to 255 */
#define PILL 0x191724			/* names in the spread */
#define PILL_EDGE 0x2f2840
#define PILL_FONT "Go,Geist,sans-serif Bold 13px"
#define PILL_H 22
#define GLOW 0x5fa8ff			/* around the window under the pointer */

#define CELL 133			/* the switcher: from one icon to the next */
#define PAD 20
#define PANEL .37			/* alpha of its black */
#define PANEL_FONT "Go,Geist,sans-serif Bold 14px"
#define DESK_FONT "Go,Geist,sans-serif Bold 110px"

static struct swc_shadow *shadow[2];
static int osd;				/* the overlay is the level */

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

static void
picture(cairo_surface_t *s, struct swc_picture *p)
{
	cairo_surface_flush(s);
	*p = (struct swc_picture){ cairo_image_surface_get_width(s),
	    cairo_image_surface_get_height(s), cairo_image_surface_get_stride(s),
	    (uint32_t *)cairo_image_surface_get_data(s) };
}

static cairo_surface_t *
painted(const char *file, int w, int h)
{
	const char *env = getenv("CARBINE_BACKGROUND");
	cairo_surface_t *s, *im = NULL;
	cairo_t *cr;
	cairo_pattern_t *g;
	double iw, ih, k;
	char path[PATH_MAX + 64];
	int i;

	if (file && !(im = k_picture_at(file, w, h)))
		fprintf(stderr, "carbine: %s: not a PNG or JPEG\n", file);
	for (i = 0; !env && !im && i < (int)nitems(wallpapers); i++) {
		snprintf(path, sizeof(path), "%s/%s", here, wallpapers[i]);
		im = k_picture_at(path, w, h);
	}
	s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
	cr = cairo_create(s);
	g = cairo_pattern_create_linear(0, 0, 0, h);
	stop(g, 0, BACK_TOP);
	stop(g, 1, BACK_BOTTOM);
	cairo_set_source(cr, g);
	cairo_paint(cr);
	cairo_pattern_destroy(g);
	if (im) {
		iw = cairo_image_surface_get_width(im);
		ih = cairo_image_surface_get_height(im);
		k = MAX(w / iw, h / ih);
		cairo_translate(cr, (w - iw * k) / 2, (h - ih * k) / 2);
		cairo_scale(cr, k, k);
		cairo_set_source_surface(cr, im, 0, 0);
		cairo_paint(cr);
		cairo_surface_destroy(im);
	}
	cairo_destroy(cr);
	return s;
}

/* $CARBINE_BACKGROUND, a PNG or JPEG, the settings' picture, or ours */
void
wallpaper(void)
{
	const char *file = getenv("CARBINE_BACKGROUND");
	struct swc_picture p;
	cairo_surface_t *old;
	struct scr *s;
	int w, h;

	if (!file && (file = k_conf("wallpaper")) && access(file, R_OK) != 0)
		file = NULL;
	wl_list_for_each(s, &screens, link) {
		w = s->swc->geometry.width * s->swc->scale;
		h = s->swc->geometry.height * s->swc->scale;
		if (s->mirror || (s->wall && strcmp(s->wallfile, file ? file : "") == 0 &&
		    cairo_image_surface_get_width(s->wall) == w &&
		    cairo_image_surface_get_height(s->wall) == h))
			continue;
		old = s->wall;
		s->wall = painted(file, w, h);
		picture(s->wall, &p);
		swc_screen_set_background(s->swc, &p);
		cairo_surface_destroy(old);
		free(s->wallfile);
		s->wallfile = strdup(file ? file : "");
	}
}

/* The screen has gone, and shows nothing any more. */
void
wallpaper_free(struct scr *s)
{
	cairo_surface_destroy(s->over);
	cairo_surface_destroy(s->wall);
	free(s->wallfile);
}

void
look_init(void)
{
	int i;

	for (i = 0; i < 2; i++)
		shadow[i] = swc_shadow_new(shadows[i][0], shadows[i][1], shadows[i][2],
		    shadows[i][3]);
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
symbol(cairo_t *cr, int b, double x, double y)
{
	double r = 3;

	cairo_set_line_width(cr, 1.6);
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

static void
shade(cairo_t *cr, double y, double h, const uint32_t c[3])
{
	cairo_pattern_t *g = cairo_pattern_create_linear(0, y, 0, y + h);
	int i;

	for (i = 0; i < 3; i++)
		stop(g, i * (i + 3) / 10., c[i]);
	cairo_set_source(cr, g);
	cairo_fill(cr);
	cairo_pattern_destroy(g);
}

/* A glass button: rim, body, a spark at the top, a glow at the foot. */
static void
ball(cairo_t *cr, const struct ball *b, double x, double y)
{
	cairo_pattern_t *g;

	cairo_arc(cr, x, y + 1, BALL, 0, 2 * M_PI);
	colour(cr, 0xffffff, .5);
	cairo_fill(cr);
	cairo_arc(cr, x, y, BALL, 0, 2 * M_PI);
	shade(cr, y - BALL, 2 * BALL, b->rim);
	cairo_arc(cr, x, y, BALL - 1, 0, 2 * M_PI);
	shade(cr, y - BALL + 1, 2 * BALL - 2, b->body);

	cairo_save(cr);
	cairo_arc(cr, x, y, BALL - 1, 0, 2 * M_PI);
	cairo_clip(cr);
	g = cairo_pattern_create_radial(x, y + BALL - 2, 0, x, y + BALL - 2, BALL);
	cairo_pattern_add_color_stop_rgba(g, 0, 1, 1, 1, b->glow);
	cairo_pattern_add_color_stop_rgba(g, 1, 1, 1, 1, 0);
	cairo_set_source(cr, g);
	cairo_paint(cr);
	cairo_pattern_destroy(g);
	cairo_translate(cr, x, y - 4.2);
	cairo_scale(cr, 1.3, 1);
	g = cairo_pattern_create_radial(0, 0, 0, 0, 0, 2.4);
	cairo_pattern_add_color_stop_rgba(g, .15, 1, 1, 1, b->cap);
	cairo_pattern_add_color_stop_rgba(g, 1, 1, 1, 1, 0);
	cairo_set_source(cr, g);
	cairo_paint(cr);
	cairo_restore(cr);
	cairo_pattern_destroy(g);
}

void
frame_free(struct win *w)
{
	if (w->bar) {
		swc_window_set_frame(w->swc, NULL, NULL);
		cairo_surface_destroy(w->bar);
		w->bar = NULL;
	}
}

static void draw_at(struct win *, int);

/* With round corners; out is how much bigger. */
static void
bar_path(cairo_t *cr, double w, double out)
{
	double r = RADIUS + out;

	cairo_new_path(cr);
	cairo_arc(cr, RADIUS, RADIUS, r, M_PI, 1.5 * M_PI);
	cairo_arc(cr, w - RADIUS, RADIUS, r, 1.5 * M_PI, 2 * M_PI);
	cairo_line_to(cr, w + out, TITLE);
	cairo_line_to(cr, -out, TITLE);
	cairo_close_path(cr);
}

/* Also decides whether the window has a title bar. */
void
frame_draw(struct win *w)
{
	draw_at(w, win_screen(w)->scale);
}

/* It has come to a screen of this scale. */
void
frame_scale(struct win *w, int scale)
{
	if (w->bar && w->scale != scale)
		draw_at(w, scale);
}

static void
draw_at(struct win *w, int k)
{
	struct swc_rectangle g;
	struct swc_picture p;
	PangoLayout *l;
	cairo_pattern_t *m;
	cairo_t *cr;
	int b, active = w == focused;
	double x;

	if (w->swc->client_decorated || w->full) {
		frame_free(w);
		return;
	}
	swc_window_get_geometry(w->swc, &g);
	if (!g.width)
		return;
	if (!w->bar || w->scale != k ||
	    cairo_image_surface_get_width(w->bar) != (int)g.width * k) {
		if (w->bar)
			cairo_surface_destroy(w->bar);
		w->bar = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, g.width * k,
		    TITLE * k);
		cairo_surface_set_device_scale(w->bar, k, k);
		w->scale = k;
	}
	cr = cairo_create(w->bar);
	cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
	cairo_paint(cr);
	cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
	bar_path(cr, g.width, 1);
	colour(cr, 0, shadows[active][3] / 255.);
	cairo_fill(cr);
	bar_path(cr, g.width, 0);
	cairo_clip(cr);
	m = cairo_pattern_create_linear(0, 1, 0, TITLE - 1 + w->toolbar);
	stop(m, 0, metal[active][0]);
	stop(m, 1, metal[active][1]);
	cairo_set_source(cr, m);
	cairo_paint(cr);
	cairo_pattern_destroy(m);
	colour(cr, edge[active], 1);
	cairo_rectangle(cr, 0, 0, g.width, 1);
	cairo_fill(cr);
	if (!w->toolbar) {
		colour(cr, line[active], 1);
		cairo_rectangle(cr, 0, TITLE - 1, g.width, 1);
		cairo_fill(cr);
	}

	for (b = 0; b < B_LAST; b++) {
		x = FIRST + b * STEP;
		ball(cr, (active || hot == w) && (!alone || b == B_CLOSE) ? &balls[b] : &off, x, BALL_Y);
		if (hot != w || (alone && b != B_CLOSE))
			continue;
		if (pressed == b) {
			cairo_arc(cr, x, BALL_Y, BALL, 0, 2 * M_PI);
			colour(cr, 0, .3);
			cairo_fill(cr);
		}
		colour(cr, balls[b].symbol, SYMBOL);
		symbol(cr, b, x, BALL_Y);
	}

	b = FIRST + B_LAST * STEP;
	if ((int)g.width > 2 * b + 20) {
		l = text(cr, FONT, win_title(w), g.width - 2 * b);
		x = b;
		b = BASE - pango_layout_get_baseline(l) / PANGO_SCALE;
		colour(cr, 0xffffff, .5);
		cairo_move_to(cr, x, b + 1);
		pango_cairo_show_layout(cr, l);
		colour(cr, ink[active], 1);
		cairo_move_to(cr, x, b);
		pango_cairo_show_layout(cr, l);
		g_object_unref(l);
	}
	cairo_destroy(cr);
	picture(w->bar, &p);
	p.scale = k;
	swc_window_set_frame(w->swc, &p, shadow[active]);
}

/* The button at x, y on the screen. */
int
frame_hit(struct win *w, int x, int y)
{
	struct swc_rectangle o = win_outer(w);
	int b;

	x -= o.x;
	y -= o.y;
	if (!w->bar || abs(y - BALL_Y) > BALL + 1)
		return B_NONE;
	for (b = 0; b < (alone ? B_CLOSE + 1 : B_LAST); b++)
		if (abs(x - (FIRST + b * STEP)) <= BALL + 1)
			return b;
	return B_NONE;
}

/* The picture over a screen: draw it, then show it. */
static cairo_t *
overlay(struct scr *s, int width, int height)
{
	int k = s->swc->scale;

	if (s->over) {
		swc_screen_set_overlay(s->swc, NULL, 0, 0);
		cairo_surface_destroy(s->over);
	}
	s->over = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width * k, height * k);
	cairo_surface_set_device_scale(s->over, k, k);
	return cairo_create(s->over);
}

static void
overlay_show(struct scr *s, cairo_t *cr, int x, int y)
{
	struct swc_picture p;

	cairo_destroy(cr);
	picture(s->over, &p);
	swc_screen_set_overlay(s->swc, &p, x * s->swc->scale, y * s->swc->scale);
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
	struct scr *s;

	osd = 0;
	wl_list_for_each(s, &screens, link)
		if (s->over) {
			swc_screen_set_overlay(s->swc, NULL, 0, 0);
			cairo_surface_destroy(s->over);
			s->over = NULL;
		}
}

/* A name in white, in the middle of x. */
static void
pill(cairo_t *cr, PangoLayout *l, double x, double y, double h, double in, uint32_t c,
    double a, uint32_t rim)
{
	int tw, th;

	pango_layout_get_pixel_size(l, &tw, &th);
	x = floor(x - tw / 2. - in);
	rounded(cr, x + .5, y + .5, tw + 2 * in - 1, h - 1, h / 2 - .5);
	colour(cr, c, a);
	cairo_fill_preserve(cr);
	if (rim) {
		colour(cr, rim, 1);
		cairo_set_line_width(cr, 1);
		cairo_stroke(cr);
	}
	cairo_new_path(cr);
	x += in;
	y += floor((h - th) / 2);
	pango_layout_set_width(l, tw * PANGO_SCALE);
	colour(cr, 0, .6);
	cairo_move_to(cr, x + .5, y + 1);
	pango_cairo_show_layout(cr, l);
	colour(cr, 0xffffff, 1);
	cairo_move_to(cr, x, y);
	pango_cairo_show_layout(cr, l);
}

static void
names_on(struct scr *s, struct win *lit)
{
	struct swc_rectangle *g = &s->swc->geometry, r;
	cairo_t *cr = overlay(s, g->width, g->height);
	PangoLayout *l;
	struct win *w;
	int i;

	cairo_translate(cr, -g->x, -g->y);
	wl_list_for_each(w, &wins, link) {
		if (!win_shown(w) || win_screen(w) != s->swc)
			continue;
		r = w->slot;
		if (w == lit) {
			for (i = 0; i < 4; i++) {
				rounded(cr, r.x - 2, r.y - 2, r.width + 4, r.height + 4, 5);
				colour(cr, GLOW, i ? .15 : .85);
				cairo_set_line_width(cr, 4 + 4 * i);
				cairo_stroke(cr);
			}
			cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
			rounded(cr, r.x, r.y, r.width, r.height, 3);
			cairo_fill(cr);
			cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
		}
		l = text(cr, PILL_FONT, win_title(w), MAX((int)r.width - 18, 60));
		pill(cr, l, r.x + r.width / 2., r.y + r.height + 5, PILL_H, 9, PILL, .85,
		    PILL_EDGE);
		g_object_unref(l);
	}
	overlay_show(s, cr, 0, 0);
}

/* All windows' names below them in the spread, and light around one. */
void
names(struct win *lit)
{
	struct scr *s;

	wl_list_for_each(s, &screens, link)
		if (!s->mirror)
			names_on(s, lit);
}

/* The running apps, last used first, one of them chosen. */
void
switcher(struct app *chosen)
{
	struct scr *s = screen_main();
	struct swc_rectangle *g = &screen->geometry;
	int n = MAX(wl_list_length(&apps), 1), i = 0;
	int cell = MIN(CELL, ((int)g->width - 4 * PAD) / n);
	int w = n * cell + 2 * PAD, h = cell + 53, x, y = 25;
	struct app *a;
	PangoLayout *l;
	cairo_t *cr = overlay(s, w, h);

	rounded(cr, 0, 0, w, h, 22);
	colour(cr, 0, PANEL);
	cairo_fill(cr);
	wl_list_for_each(a, &apps, link) {
		x = PAD + i++ * cell;
		if (a == chosen) {
			rounded(cr, x, y, cell, cell, 7);
			colour(cr, 0, .45);
			cairo_fill_preserve(cr);
			colour(cr, 0xfbfbfb, 1);
			cairo_set_line_width(cr, 3);
			cairo_stroke(cr);
			l = text(cr, PANEL_FONT, a->name, MAX(cell, 120));
			pill(cr, l, x + cell / 2., y + cell + 5, 18, 12, 0, .45, 0);
			g_object_unref(l);
		}
		k_icon(cr, a->icon, x + 3, y + 3, cell - 6);
	}
	overlay_show(s, cr, ((int)g->width - w) / 2, ((int)g->height - h) / 2);
}

/* The level after a key for sound or light; NULL to take it away. */
void
osd_draw(const char *name, int steps, double a)
{
	enum { SIDE = 200, UP = 140, ICON = 104 };
	struct scr *s = screen_main();
	struct swc_rectangle *g = &screen->geometry;
	PangoLayout *l;
	cairo_t *cr;
	int i, w, h;

	if (s->over && !osd)		/* the switcher or the spread has it */
		return;
	if (!name) {
		overlay_clear();
		return;
	}
	cr = overlay(s, SIDE, SIDE);
	osd = 1;
	cairo_push_group(cr);
	rounded(cr, 0, 0, SIDE, SIDE, 22);
	colour(cr, 0, .55);
	cairo_fill(cr);
	colour(cr, 0xffffff, .92);
	if (*name >= '1' && *name <= '9') {
		l = text(cr, DESK_FONT, name, SIDE);
		pango_layout_get_pixel_size(l, &w, &h);
		cairo_move_to(cr, (SIDE - w) / 2, (SIDE - h) / 2);
		pango_cairo_show_layout(cr, l);
		g_object_unref(l);
		steps = -1;
	} else
		k_symbol(cr, name, (SIDE - ICON) / 2, 36, ICON);
	for (i = 0; i < 16 && steps >= 0; i++) {
		colour(cr, i < steps ? 0xffffff : 0, i < steps ? .92 : .5);
		cairo_rectangle(cr, 13 + i * 11, SIDE - 30, 9, 9);
		cairo_fill(cr);
	}
	cairo_pop_group_to_source(cr);
	cairo_paint_with_alpha(cr, a);
	overlay_show(s, cr, ((int)g->width - SIDE) / 2, (int)g->height - SIDE - UP);
}

/* What a screenshot will take: the dragged region, or a window. */
void
shot_draw(const struct swc_rectangle *r, int window)
{
	struct swc_screen *on = screen_at(*r);
	struct scr *s;
	cairo_t *cr;

	overlay_clear();
	wl_list_for_each(s, &screens, link)
		if (s->swc == on)
			break;
	cr = overlay(s, r->width + 2, r->height + 2);
	rounded(cr, .5, .5, r->width + 1, r->height + 1, window ? RADIUS : 0);
	colour(cr, window ? GLOW : 0x808080, window ? .35 : .25);
	cairo_fill_preserve(cr);
	colour(cr, 0xffffff, .9);
	cairo_set_line_width(cr, 1);
	cairo_stroke(cr);
	overlay_show(s, cr, r->x - 1 - on->geometry.x, r->y - 1 - on->geometry.y);
}
