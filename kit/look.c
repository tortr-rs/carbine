/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <math.h>
#include <string.h>

#include "look.h"

#define N(a)	(int)(sizeof(a) / sizeof((a)[0]))

const struct look look = {
	.font = "Go,Geist,Noto Sans,sans-serif",
	.mono = "Go Mono,Noto Sans Mono,DejaVu Sans Mono,monospace",
	.body = 13, .small = 11, .large = 18,
	.toolbar = 32, .toolbarmid = 13, .foot = 24,
	.buttonh = 24, .buttonpad = 18, .buttonmin = 72,
	.toolw = 27, .toolh = 24,
	.fieldh = 28, .fieldin = 7, .searchin = 24, .searchend = 24,
	.scroll = 15, .arrow = 16, .thumbmin = 26,
	.row = 18, .siderow = 20, .head = 17, .sidehead = 26, .gridtext = 48, .sidein = 24,
	.rowtext = KPX(12), .sidetext = KPX(11), .gridstyle = KPX(12), .menutext = KPX(14),
	.menurow = 19, .menuline = 12, .menuslider = 28, .menupad = 4, .menuin = 21, .menuend = 13,
	.menushadow = 24,
	.progress = 16, .checkh = 20, .checktext = 23,
	.sheet = 40, .paneltitle = 22,
	.menubar = 22, .menubarstyle = KPX(14), .menubarshade = 8,
	.dockicon = 54, .dockbig = 108, .dockpad = 14, .dockgap = 8, .dockline = 30, .dockfoot = 20, .dockrise = 27
};

static const uint32_t palette[] = {
	[KC_BG] = 0xededed, [KC_BASE] = 0xffffff, [KC_SIDE] = 0xdee4ea, [KC_LINE] = 0xb4b4b4,
	[KC_TEXT] = 0x000000, [KC_DIM] = 0x7f7f7f, [KC_ACCENT] = 0x3875d7,
	[KC_SEL] = 0x3875d7, [KC_SELOFF] = 0xd4d4d4, [KC_SELTEXT] = 0xffffff
};

/* one colour for each pixel down, or across for the scroll bar */
static const uint32_t title[] = { 0xcfcfcf, 0xa8a8a8 };
static const uint32_t metal[] = { 0xcfcfcf, 0xa7a7a7 };
static const uint32_t metaloff[] = { 0xededed, 0xd8d8d8 };
static const uint32_t foot[] = { 0xcbcbcb, 0xa7a7a7 };
static const uint32_t white[] = {
	0xfcfcfc, 0xffffff, 0xfbfbfb, 0xf8f8f8, 0xf5f5f5, 0xf4f4f4, 0xf0f0f0, 0xe6e6e6, 0xe7e7e7,
	0xe9e9e9, 0xececec, 0xefefef, 0xf1f1f1, 0xf5f5f5, 0xf9f9f9, 0xffffff, 0xffffff, 0xffffff, 0xffffff
};
static const uint32_t blue[] = {
	0xc5d9ef, 0xc2dbf3, 0xb8d7f2, 0xb0d2f1, 0xabd0ef, 0xa6cdee, 0x94c4ec, 0x75b4e6, 0x79b7e8,
	0x7fbbeb, 0x87bfed, 0x8cc3ef, 0x94c8f1, 0x9bcef5, 0xa2d2f8, 0xabdafe, 0xb6e5ff, 0xc0eeff, 0xc8f4ff
};
static const uint32_t bluelight[] = {
	0xd4e5fa, 0xd2eafe, 0xc9e5fd, 0xc2e1fc, 0xbfdffc, 0xbaddfa, 0xb0d7f9, 0x8ac5f6, 0x8dc8f8,
	0x95ccf9, 0x9acffc, 0xa0d4fd, 0xa7d7fe, 0xafddff, 0xb5e2ff, 0xbde9ff, 0xc8f3ff, 0xd1fbff, 0xd7ffff
};
static const uint32_t tool[] = { 0xfefefe, 0xefefef, 0xd5d5d5, 0xc0c0c0, 0xb8b8b8 };
static const uint32_t toolon[] = {
	0x313131, 0x3f3f3f, 0x4e4e4e, 0x5a5a5a, 0x626262, 0x666666, 0x686868, 0x696969, 0x6a6a6a, 0x6c6c6c,
	0x6d6d6d, 0x6e6e6e, 0x6f6f6f, 0x707070, 0x727272, 0x727272, 0x737373, 0x737373, 0x707070, 0x696969
};
static const uint32_t header[] = {
	0xffffff, 0xfefefe, 0xf9f9f9, 0xf6f6f6, 0xf3f3f3, 0xf0f0f0, 0xededed, 0xe8e8e8,
	0xe9e9e9, 0xededed, 0xf0f0f0, 0xf4f4f4, 0xf8f8f8, 0xfdfdfd, 0xffffff, 0xffffff
};
static const uint32_t headeron[] = {
	0xcde2f4, 0xbcd8f1, 0xacd0ef, 0xa1cbee, 0x97c6ed, 0x90c2ec, 0x7fb9e8, 0x74aedc,
	0x82bdec, 0x8bc2ee, 0x94c8f1, 0x9ecef7, 0xa9d6fd, 0xb4e1fe, 0xc1edfe, 0xc1edfe
};
static const uint32_t side[] = { 0x5294d0, 0x6aa4db, 0x5191cf, 0x317ac0, 0x1469b7 };
static const uint32_t sideoff[] = { 0xa8a8a8, 0xc2c2c2, 0xb5b5b5, 0xa8a8a8, 0x9b9b9b };
static const uint32_t trough[] = { 0xededed, 0xe4e4e4, 0xe2e2e2, 0xeaeaea, 0xf2f2f2, 0xf7f7f7, 0xfbfbfb, 0xe4e4e4 };
static const uint32_t water[] = {
	0x416fc5, 0x8db4e0, 0x9cc4e9, 0x87bae5, 0x58a2e3, 0x469de9, 0x57adf7, 0x6ebffd, 0x7cccfd, 0x7ecafd
};
static const uint32_t track[] = {
	0xc5c5c5, 0xcbcbcb, 0xd2d2d2, 0xdbdbdb, 0xe2e2e2, 0xe9e9e9, 0xefefef, 0xf4f4f4, 0xf8f8f8,
	0xfbfbfb, 0xfcfcfc, 0xfdfdfd, 0xfafafa, 0xf6f6f6, 0xf2f2f2
};
static const uint32_t thumb[] = {
	0x004ebd, 0x87aee1, 0x9bc5e9, 0x98c3e9, 0x8fbfea, 0x4b9de4, 0x60abed, 0x74bbfa, 0x85c9fd,
	0x91d7fd, 0x9de2fe, 0x95d9fd, 0x5e5e5e
};
static const uint32_t thumboff[] = {
	0x8f8f8f, 0xd4d4d4, 0xececec, 0xeaeaea, 0xe6e6e6, 0xc2c2c2, 0xcecece, 0xdadada, 0xe4e4e4,
	0xededed, 0xf4f4f4, 0xe8e8e8, 0x868686
};
static const uint32_t chosen[] = { 0x587eeb, 0x6286f5, 0x567ef4, 0x4371f4, 0x3065f3, 0x1d5bf2, 0x084fe8 };
static const uint32_t red[] = {
	0x743938, 0x9e6868, 0xf5dddd, 0xf2a9a9, 0xf56565, 0xfd4443, 0xff5250, 0xff7271, 0xff9090,
	0xffa7a7, 0xffb4b4, 0xffbcbc, 0xf1b7b7, 0xcc9999
};

static void
rgb(cairo_t *cr, uint32_t c, double a)
{
	cairo_set_source_rgba(cr, (c >> 16 & 255) / 255.0, (c >> 8 & 255) / 255.0, (c & 255) / 255.0, a);
}

void k_color(cairo_t *cr, enum kcolor c) { rgb(cr, palette[c], 1); }

/* Go is a little narrower than what this look was made for */
void
look_type(PangoLayout *l, int style)
{
	int px = style >> 12 ? style >> 12 : style & KSMALL ? look.small : style & KLARGE ? look.large : look.body;
	PangoFontDescription *d = pango_font_description_from_string(style & KMONO ? look.mono : look.font);
	PangoAttrList *a;

	pango_font_description_set_absolute_size(d, px * PANGO_SCALE);
	pango_font_description_set_weight(d, style & KBOLD ? PANGO_WEIGHT_BOLD :
	    style & KMEDIUM ? PANGO_WEIGHT_MEDIUM : PANGO_WEIGHT_NORMAL);
	pango_layout_set_font_description(l, d);
	pango_font_description_free(d);
	if (style & KMONO || px > 14)
		return;
	a = pango_attr_list_new();
	pango_attr_list_insert(a, pango_attr_letter_spacing_new((style & KBOLD ? 0.3 : 0.85 - 0.05 * px) * PANGO_SCALE));
	pango_layout_set_attributes(l, a);
	pango_attr_list_unref(a);
}

static void ink(cairo_t *cr, double a) { rgb(cr, 0, a); }

/* v from p to p + len, and between v and w as far as t */
static void
mix(cairo_t *cr, int across, double p, double len, const uint32_t *v, const uint32_t *w, double t, int n)
{
	cairo_pattern_t *g = across ? cairo_pattern_create_linear(p, 0, p + len, 0) :
	    cairo_pattern_create_linear(0, p, 0, p + len);
	double c[3];
	int i, j;

	for (i = 0; i < n; i++) {
		for (j = 0; j < 3; j++)
			c[j] = ((v[i] >> (16 - 8 * j) & 255) * (1 - t) + (w[i] >> (16 - 8 * j) & 255) * t) / 255;
		cairo_pattern_add_color_stop_rgb(g, n > 5 ? (i + 0.5) / n : (double)i / (n - 1), c[0], c[1], c[2]);
	}
	cairo_set_source(cr, g);
	cairo_pattern_destroy(g);
}

#define DOWN(cr, y, h, v)	mix(cr, 0, y, h, v, v, 0, N(v))
#define ACROSS(cr, x, w, v)	mix(cr, 1, x, w, v, v, 0, N(v))

static void
fill(cairo_t *cr, double x, double y, double w, double h, double r)
{
	if (r > 0)
		k_rrect(cr, x, y, w, h, r);
	else
		cairo_rectangle(cr, x, y, w, h);
	cairo_fill(cr);
}

static void
edge(cairo_t *cr, double x, double y, double w, double h, double r, double line)
{
	cairo_set_line_width(cr, line);
	if (r > 0)
		k_rrect(cr, x + line / 2, y + line / 2, w - line, h - line, r - line / 2);
	else
		cairo_rectangle(cr, x + line / 2, y + line / 2, w - line, h - line);
	cairo_stroke(cr);
}

static void
circle(cairo_t *cr, double x, double y, double r)
{
	cairo_new_sub_path(cr);
	cairo_arc(cr, x, y, r, 0, 2 * M_PI);
	cairo_fill(cr);
}

static void
triangle(cairo_t *cr, double x, double y, double w, double h, int dir)
{
	switch (dir) {
	case 0:	/* up */
		cairo_move_to(cr, x, y + h);
		cairo_line_to(cr, x + w, y + h);
		cairo_line_to(cr, x + w / 2, y);
		break;
	case 1:	/* down */
		cairo_move_to(cr, x, y);
		cairo_line_to(cr, x + w, y);
		cairo_line_to(cr, x + w / 2, y + h);
		break;
	case 2:	/* left */
		cairo_move_to(cr, x + w, y);
		cairo_line_to(cr, x + w, y + h);
		cairo_line_to(cr, x, y + h / 2);
		break;
	case 3:	/* right */
		cairo_move_to(cr, x, y);
		cairo_line_to(cr, x, y + h);
		cairo_line_to(cr, x + w, y + h / 2);
		break;
	}
	cairo_close_path(cr);
	cairo_fill(cr);
}

/* letters pressed into the metal: a light edge under them */
static void
pressed(cairo_t *cr, const char *s, int x, int y, int w, int style, uint32_t c, double light)
{
	rgb(cr, 0xffffff, light);
	k_text(cr, s, x, y + 1, w, style);
	rgb(cr, c, 1);
	k_text(cr, s, x, y, w, style);
}

/* windows */

void
look_window(cairo_t *cr)
{
	k_color(cr, KC_BG);
	cairo_paint(cr);
}

/* the lower part of one gradient: the title bar above it has the upper one */
void
look_toolbar(cairo_t *cr, int w, int h, int state)
{
	if (state & LACTIVE)
		DOWN(cr, 1 - look.paneltitle, h + look.paneltitle - 2, metal);
	else
		DOWN(cr, 1 - look.paneltitle, h + look.paneltitle - 2, metaloff);
	fill(cr, 0, 0, w, h - 1, 0);
	rgb(cr, state & LACTIVE ? 0x515151 : 0x999999, 1);
	fill(cr, 0, h - 1, w, 1, 0);
}

void
look_foot(cairo_t *cr, int w, int h, int state)
{
	if (state & LACTIVE)
		DOWN(cr, 1, h - 1, foot);
	else
		DOWN(cr, 1, h - 1, metaloff);
	fill(cr, 0, 1, w, h - 1, 0);
	rgb(cr, state & LACTIVE ? 0x515151 : 0x9b9b9b, 1);
	fill(cr, 0, 0, w, 1, 0);
}

void
look_divider(cairo_t *cr, int x, int h)
{
	k_color(cr, KC_LINE);
	fill(cr, x, 0, 1, h, 0);
}

/* it comes out of the title bar: no top edge, no round corners */
void
look_sheet(cairo_t *cr, double x, double y, double w, double h)
{
	cairo_save(cr);
	cairo_rectangle(cr, x - 60, y, w + 120, h + 90);
	cairo_clip(cr);
	k_shadow(cr, x, y - 30, w, h + 30, 0.01, 26, 0.55);
	cairo_restore(cr);
	k_color(cr, KC_BG);
	fill(cr, x, y, w, h, 0);
	ink(cr, 0.35);
	fill(cr, x, y, w, 1, 0);
	ink(cr, 0.12);
	fill(cr, x, y + 1, w, 2, 0);
}

static void
ball(cairo_t *cr, double x, double y)
{
	rgb(cr, 0xffffff, 0.45);
	circle(cr, x, y + 1, 7);
	DOWN(cr, y - 7, 14, red);
	circle(cr, x, y, 7);
	rgb(cr, 0x8a2a2c, 0.55);
	cairo_set_line_width(cr, 1);
	cairo_arc(cr, x, y, 6.5, 0, 2 * M_PI);
	cairo_stroke(cr);
}

void
look_panel(cairo_t *cr, const char *s, double x, double y, double w, double h, int closes)
{
	k_shadow(cr, x, y, w, h, 5, 34, 0.62);
	k_color(cr, KC_BG);
	fill(cr, x, y, w, h, 5);
	cairo_save(cr);
	cairo_rectangle(cr, x, y + look.paneltitle, w, h - look.paneltitle);
	cairo_clip(cr);
	fill(cr, x, y + 8, w, h - 8, 0);
	cairo_restore(cr);
	cairo_save(cr);
	k_rrect(cr, x, y, w, h, 5);
	cairo_clip(cr);
	DOWN(cr, y + 1, look.paneltitle - 2, title);
	fill(cr, x, y, w, look.paneltitle - 1, 0);
	rgb(cr, 0xe2e2e2, 1);
	fill(cr, x, y, w, 1, 0);
	rgb(cr, 0x515151, 1);
	fill(cr, x, y + look.paneltitle - 1, w, 1, 0);
	cairo_restore(cr);
	if (s)
		pressed(cr, s, x + 30, y + 3, w - 60, KCENTER, 0x000000, 0.5);
	if (closes)
		ball(cr, x + 15, y + 11);
}

int look_closehit(double x, double y) { return fabs(x - 15) < 9 && fabs(y - 11) < 9; }

/* widgets */

static void
halo(cairo_t *cr, double x, double y, double w, double h, double r)
{
	rgb(cr, 0x4f97d6, 0.30);
	edge(cr, x - 3, y - 3, w + 6, h + 6, r ? r + 3 : 1.5, 1.5);
	rgb(cr, 0x4f97d6, 0.75);
	edge(cr, x - 2, y - 2, w + 4, h + 4, r ? r + 2 : 1, 2);
}

void
look_button(cairo_t *cr, int w, int h, const char *text, int state, double pulse)
{
	int lit = state & LMAIN && state & LACTIVE && !(state & LOFF), th, b = h - 3;

	cairo_translate(cr, 0, 1);
	ink(cr, 0.10);
	fill(cr, 1, 2, w - 2, b + 1, 11.5);
	ink(cr, 0.20);
	fill(cr, 1, 1, w - 2, b + 1, 11);
	if (state & LFOCUS)
		halo(cr, 1, 0, w - 2, b, 10.5);
	rgb(cr, state & LOFF ? 0xa8a8a8 : 0x5c5c5c, 1);
	fill(cr, 1, 0, w - 2, b, b / 2.0);
	if (lit || state & (LDOWN | LON)) {
		cairo_save(cr);
		cairo_rectangle(cr, 0, 0, w, b / 2.0);
		cairo_clip(cr);
		rgb(cr, 0x101d90, 0.8);
		fill(cr, 1, 0, w - 2, b, b / 2.0);
		cairo_restore(cr);
	}
	if (state & LDOWN)
		mix(cr, 0, 1, b - 2, blue, blue, 0, N(blue));
	else if (lit || state & LON)
		mix(cr, 0, 1, b - 2, blue, bluelight, pulse, N(blue));
	else
		DOWN(cr, 1, b - 2, white);
	fill(cr, 2, 1, w - 4, b - 2, b / 2.0 - 1);
	if (state & LDOWN) {
		rgb(cr, 0x1d4fa0, 0.25);
		fill(cr, 2, 1, w - 4, b - 2, b / 2.0 - 1);
	}
	k_textsize(text, 0, 0, NULL, &th);
	rgb(cr, state & LOFF ? 0x9a9a9a : 0, 1);
	k_text(cr, text, 6, (b - th) / 2, w - 12, KCENTER);
}

void
look_tool(cairo_t *cr, int w, int h, const char *symbol, int state)
{
	double x0 = state & LLEFT ? -8 : 0, x1 = state & LRIGHT ? w + 8 : w, b = h - 2;

	cairo_translate(cr, 0, 1);
	cairo_save(cr);
	cairo_rectangle(cr, 0, 0, w + (state & LRIGHT ? 1 : 0), h);
	cairo_clip(cr);
	rgb(cr, 0xffffff, 0.35);
	fill(cr, x0, 1, x1 - x0, b, 4.5);
	rgb(cr, state & LACTIVE ? 0x505050 : 0x8e8e8e, 1);
	fill(cr, x0, 0, x1 - x0, b, 4);
	if (state & (LON | LDOWN))
		DOWN(cr, 1, b - 2, toolon);
	else
		DOWN(cr, 1, b - 2, tool);
	fill(cr, x0 + 1, 1, x1 - x0 - 2 + (state & LRIGHT ? 1 : 0), b - 2, 3);
	if (state & LRIGHT) {
		rgb(cr, state & LACTIVE ? 0x505050 : 0x8e8e8e, 1);
		fill(cr, w - 1, 0, 1, b, 0);
	}
	if (state & (LON | LDOWN)) {
		rgb(cr, 0xffffff, 1);
		k_symbol(cr, symbol, (w - 16) / 2, (b - 16) / 2, 16);
	} else {
		rgb(cr, 0xffffff, 0.6);
		k_symbol(cr, symbol, (w - 16) / 2, (b - 16) / 2 + 1, 16);
		rgb(cr, state & LOFF ? 0x9d9d9d : state & LACTIVE ? 0x2a2a2a : 0x6e6e6e, 1);
		k_symbol(cr, symbol, (w - 16) / 2, (b - 16) / 2, 16);
	}
	cairo_restore(cr);
}

/* a box or a round one, glass: white, blue when on */
void
look_check(cairo_t *cr, int h, const char *text, int radio, int on, int state)
{
	double x = 3, y = (h - 14) / 2, r = radio ? 7 : 3;
	int th;

	if (state & LFOCUS)
		halo(cr, x, y, 14, 14, r);
	ink(cr, 0.16);
	fill(cr, x, y + 1, 14, 14, r);
	rgb(cr, state & LOFF ? 0xb8b8b8 : on && state & LACTIVE ? 0x3a5f9e : 0x6c6c6c, 1);
	fill(cr, x, y, 14, 14, r);
	if (state & LDOWN || (on && state & LACTIVE && !(state & LOFF)))
		DOWN(cr, y + 1, 12, blue);
	else
		DOWN(cr, y + 1, 12, white);
	fill(cr, x + 1, y + 1, 12, 12, r - 1);
	if (on) {
		rgb(cr, state & LOFF ? 0x8a8a8a : 0x111111, 1);
		if (radio)
			circle(cr, x + 7, y + 7, 2.6);
		else {
			cairo_set_line_width(cr, 2.2);
			cairo_move_to(cr, x + 3.5, y + 6.5);
			cairo_line_to(cr, x + 6, y + 10);
			cairo_line_to(cr, x + 11.5, y + 1);
			cairo_stroke(cr);
		}
	}
	k_textsize(text, 0, 0, NULL, &th);
	rgb(cr, state & LOFF ? 0x9a9a9a : 0, 1);
	k_text(cr, text, look.checktext, (h - th) / 2, 0, 0);
}

void
look_hslider(cairo_t *cr, int w, int h, double at, int state)
{
	double mid = h / 2, x = 10 + (w - 20) * at;

	rgb(cr, 0x8a8a8a, state & LOFF ? 0.5 : 1);
	fill(cr, 3, mid - 2.5, w - 6, 5, 2.5);
	rgb(cr, 0xd0d0d0, 1);
	fill(cr, 4, mid - 1.5, w - 8, 4, 2);
	if (state & LFOCUS)
		halo(cr, x - 8, mid - 8, 16, 16, 8);
	ink(cr, 0.25);
	circle(cr, x, mid + 1, 8);
	rgb(cr, state & LOFF ? 0xa8a8a8 : 0x6c6c6c, 1);
	circle(cr, x, mid, 8);
	if (state & LDOWN)
		DOWN(cr, mid - 7, 14, blue);
	else
		DOWN(cr, mid - 7, 14, white);
	circle(cr, x, mid, 7);
}

double look_hslidervalue(double x, int w) { return CLAMP((x - 10) / MAX(w - 20, 1), 0, 1); }

void
look_popup(cairo_t *cr, int w, int h, const char *text, int state)
{
	int b = h - 3, th, cap = 19;

	cairo_translate(cr, 0, 1);
	ink(cr, 0.16);
	fill(cr, 3, 1, w - 6, b, 5);
	if (state & LFOCUS)
		halo(cr, 3, 0, w - 6, b, 5);
	rgb(cr, state & LOFF ? 0xa8a8a8 : 0x6c6c6c, 1);
	fill(cr, 3, 0, w - 6, b, 5);
	cairo_save(cr);
	k_rrect(cr, 4, 1, w - 8, b - 2, 4);
	cairo_clip(cr);
	if (state & LDOWN)
		DOWN(cr, 1, b - 2, blue);
	else
		DOWN(cr, 1, b - 2, white);
	fill(cr, 4, 1, w - 8, b - 2, 0);
	DOWN(cr, 1, b - 2, blue);
	fill(cr, w - 4 - cap, 1, cap, b - 2, 0);
	cairo_restore(cr);
	ink(cr, 0.8);
	triangle(cr, w - cap / 2.0 - 7, b / 2.0 - 6, 6, 4.5, 0);
	triangle(cr, w - cap / 2.0 - 7, b / 2.0 + 1.5, 6, 4.5, 1);
	k_textsize(text, 0, 0, NULL, &th);
	rgb(cr, state & LOFF ? 0x9a9a9a : 0, 1);
	k_text(cr, text, 13, (b - th) / 2, w - cap - 20, 0);
}

static void
well(cairo_t *cr, double x, double y, double w, double h, double r, int state)
{
	if (state & LFOCUS)
		halo(cr, x, y, w, h, r);
	k_color(cr, KC_BASE);
	fill(cr, x, y, w, h, r);
	rgb(cr, state & LFOCUS ? 0x6d91b0 : 0xb0b0b0, 1);
	edge(cr, x, y, w, h, r, 1);
	cairo_save(cr);
	cairo_rectangle(cr, x, y, w, r ? r * 0.7 : 1);
	cairo_clip(cr);
	rgb(cr, state & LFOCUS ? 0x6d91b0 : 0x848484, 1);
	edge(cr, x, y, w, h, r, 1);
	cairo_restore(cr);
	cairo_save(cr);
	k_rrect(cr, x + 1, y + 1, w - 2, h - 2, r ? r - 1 : 0.01);
	cairo_clip(cr);
	ink(cr, 0.14);
	fill(cr, x, y + 1, w, 1, 0);
	ink(cr, 0.03);
	fill(cr, x, y + 2, w, 1, 0);
	cairo_restore(cr);
}

void
look_field(cairo_t *cr, int w, int h, int state)
{
	well(cr, 3, 3, w - 6, h - 6, 0, state);
}

void
look_search(cairo_t *cr, int w, int h, int state, int clear)
{
	well(cr, 3, 3, w - 6, h - 6, (h - 6) / 2.0, state);
	rgb(cr, 0x4a4a4a, 1);
	k_symbol(cr, "search", 8, (h - 13) / 2, 13);
	if (clear) {
		rgb(cr, 0xa2a2a2, 1);
		k_symbol(cr, "clear", w - 21, (h - 14) / 2, 14);
	}
}

void
look_rename(cairo_t *cr, int w, int h)
{
	k_color(cr, KC_BASE);
	fill(cr, 0, 0, w, h, 0);
	rgb(cr, 0x4f97d6, 1);
	edge(cr, 0, 0, w, h, 0, 2);
}

void
look_marked(cairo_t *cr, double x, double y, double w, double h, int state)
{
	rgb(cr, state & LFOCUS ? 0xb5d5ff : palette[KC_SELOFF], 1);
	fill(cr, x, y, w, h, 0);
}

void
look_caret(cairo_t *cr, double x, double y, double h)
{
	ink(cr, 1);
	fill(cr, floor(x), y, 1, h, 0);
}

/*
 * A channel, a glass pill in it, and both arrows at the end.  Drawn upright;
 * the flat one is the same thing on its side.
 */
void
look_scroll(cairo_t *cr, int vert, int len, double at, double size, int press, int state)
{
	const double w = look.scroll, end = len - 2 * look.arrow - 1;
	cairo_pattern_t *g;
	int i;

	cairo_save(cr);
	if (!vert)
		cairo_transform(cr, &(cairo_matrix_t){ 0, 1, 1, 0, 0, 0 });
	ACROSS(cr, 0, w, track);
	fill(cr, 0, 0, w, len, 0);
	g = cairo_pattern_create_linear(0, 0, 0, 5);
	cairo_pattern_add_color_stop_rgba(g, 0, 0, 0, 0, 0.18);
	cairo_pattern_add_color_stop_rgba(g, 1, 0, 0, 0, 0);
	cairo_set_source(cr, g);
	cairo_pattern_destroy(g);
	fill(cr, 0, 0, w, 5, 0);

	if (size > 0) {
		ink(cr, 0.16);
		fill(cr, 1, at - 1, 13, size + 2, 6.5);
		if (state & LACTIVE)
			ACROSS(cr, 1, 13, thumb);
		else
			ACROSS(cr, 1, 13, thumboff);
		fill(cr, 1, at, 13, size, 6.5);
		cairo_save(cr);
		k_rrect(cr, 1, at, 13, size, 6.5);
		cairo_clip(cr);
		for (i = 0; i < 2; i++) {
			g = i ? cairo_pattern_create_linear(0, at + size, 0, at + size - 8) :
			    cairo_pattern_create_linear(0, at, 0, at + 8);
			if (state & LACTIVE) {
				cairo_pattern_add_color_stop_rgba(g, 0, 0, 0.38, 0.74, 0.95);
				cairo_pattern_add_color_stop_rgba(g, 0.5, 0.14, 0.51, 0.83, 0.55);
				cairo_pattern_add_color_stop_rgba(g, 1, 0.4, 0.68, 0.93, 0);
			} else {
				cairo_pattern_add_color_stop_rgba(g, 0, 0.45, 0.45, 0.45, 0.8);
				cairo_pattern_add_color_stop_rgba(g, 1, 0.8, 0.8, 0.8, 0);
			}
			cairo_set_source(cr, g);
			cairo_pattern_destroy(g);
			fill(cr, 1, i ? at + size - 8 : at, 13, 8, 0);
		}
		cairo_restore(cr);
	}

	/* the channel ends in a half circle before the arrows */
	cairo_save(cr);
	cairo_rectangle(cr, 0, end - 8, w, len - end + 8);
	cairo_new_sub_path(cr);
	cairo_arc_negative(cr, 7.5, end - 8, 7.5, M_PI, 0);
	cairo_close_path(cr);
	cairo_clip(cr);
	rgb(cr, 0xf2f2f2, 1);
	fill(cr, 0, end - 8, w, len - end + 8, 0);
	cairo_restore(cr);
	ink(cr, 0.35);
	cairo_set_line_width(cr, 1);
	cairo_new_path(cr);
	cairo_arc(cr, 7.5, end - 8, 7, 0, M_PI);
	cairo_stroke(cr);
	for (i = 0; i < 2; i++) {
		if (press == i + 1) {
			rgb(cr, 0x74bbfa, 0.7);
			fill(cr, 1, end + 1 + i * look.arrow, w - 1, look.arrow - 1, 0);
		}
		rgb(cr, size > 0 ? 0x555555 : 0xb0b0b0, 1);
		triangle(cr, 4, end + 5 + i * look.arrow, 7, 6, i);
	}
	rgb(cr, 0xb9b9b9, 1);
	fill(cr, 0, end + look.arrow, w, 1, 0);
	fill(cr, 0, 0, 1, len, 0);
	cairo_restore(cr);
}

void
look_progress(cairo_t *cr, int w, int h, int percent, double phase)
{
	double x, b = 12, y = floor((h - b) / 2), done = percent < 0 ? w : round((w - 2) * percent / 100.0) + 1;

	rgb(cr, 0xffffff, 0.5);
	fill(cr, 0, y + 1, w, b, 0);
	DOWN(cr, y, b, trough);
	fill(cr, 0, y, w, b, 0);
	rgb(cr, 0xb4b4b4, 1);
	edge(cr, 0, y, w, b, 0, 1);
	if (percent == 0)
		return;
	cairo_save(cr);
	cairo_rectangle(cr, 0, y, done, b);
	cairo_clip(cr);
	DOWN(cr, y, b, water);
	cairo_paint(cr);
	/* stripes that run to the right, strong ones while the end is not known */
	rgb(cr, 0xffffff, percent < 0 ? 0.5 : 0.16);
	for (x = phase * 20 - 40; x < done; x += 20) {
		cairo_move_to(cr, x, y + b);
		cairo_line_to(cr, x + 10, y);
		cairo_line_to(cr, x + 20, y);
		cairo_line_to(cr, x + 10, y + b);
		cairo_close_path(cr);
		cairo_fill(cr);
	}
	cairo_restore(cr);
	rgb(cr, 0x3a64b4, 0.45);
	edge(cr, 0, y, done, b, 0, 1);
}

void
look_frame(cairo_t *cr, int w, int h)
{
	rgb(cr, 0xb4b4b4, 1);
	edge(cr, 0, 0, w, h, 0, 1);
	rgb(cr, 0x8e8e8e, 1);
	fill(cr, 0, 0, w, 1, 0);
}

/* lists */

void
look_list(cairo_t *cr, int view, int state)
{
	k_color(cr, view != KSIDEBAR ? KC_BASE : state & LACTIVE ? KC_SIDE : KC_BG);
	cairo_paint(cr);
}

void
look_row(cairo_t *cr, int view, int y, int w, int h, int state)
{
	if (state & LON && view == KSIDEBAR) {
		if (state & LACTIVE)
			DOWN(cr, y, h, side);
		else
			DOWN(cr, y, h, sideoff);
	} else if (state & LON)
		k_color(cr, state & LFOCUS ? KC_SEL : KC_SELOFF);
	else if (state & LODD && view == KLIST)
		rgb(cr, 0xedf3fe, 1);
	else
		goto drop;
	fill(cr, 0, y, w, h, 0);
drop:
	if (state & LDROP) {
		rgb(cr, 0x3875d7, 0.18);
		fill(cr, 1, y, w - 2, h, 4);
		rgb(cr, 0x3875d7, 1);
		edge(cr, 1, y, w - 2, h, 4, 2);
	}
}

void
look_rowtext(cairo_t *cr, const char *s, int view, int x, int y, int w, int h, int style, int state)
{
	int th, dim = style & KDIM;

	style = (style & ~KDIM) | (view == KSIDEBAR ? look.sidetext : look.rowtext);
	if (view == KSIDEBAR && state & LON)
		style |= KBOLD;
	k_textsize(s, style, 0, NULL, &th);
	y += (h - th) / 2;
	if (view == KSIDEBAR && state & LON) {
		ink(cr, 0.35);
		k_text(cr, s, x, y + 1, w, style);
		rgb(cr, 0xffffff, 1);
	} else if (view != KSIDEBAR && (state & (LON | LFOCUS)) == (LON | LFOCUS))
		rgb(cr, 0xffffff, 1);
	else
		k_color(cr, dim ? KC_DIM : KC_TEXT);
	k_text(cr, s, x, y, w, style);
}

void
look_section(cairo_t *cr, const char *s, int y, int w, int h)
{
	char up[128];
	size_t i;

	for (i = 0; s[i] && i < sizeof up - 1; i++)
		up[i] = s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i];
	up[i] = 0;
	pressed(cr, up, 10, y + h - 18, w - 16, look.sidetext | KBOLD, 0x6e7c8c, 0.7);
}

void
look_symbol(cairo_t *cr, const char *symbol, int x, int y, int state)
{
	rgb(cr, state & LON ? 0xffffff : 0x52647c, 1);
	k_symbol(cr, symbol, x, y, 16);
}

void
look_picked(cairo_t *cr, int x, int y, int w, int h, int state)
{
	ink(cr, state & LDROP ? 0.30 : 0.18);
	fill(cr, x, y, w, h, 6);
}

void
look_name(cairo_t *cr, double x, double y, double w, double h, int state)
{
	k_color(cr, state & LFOCUS ? KC_SEL : KC_SELOFF);
	fill(cr, x, y, w, h, 8);
}

void look_nameink(cairo_t *cr, int state) { k_color(cr, (state & (LON | LFOCUS)) == (LON | LFOCUS) ? KC_SELTEXT : KC_TEXT); }

void
look_head(cairo_t *cr, int y, int w)
{
	DOWN(cr, y, look.head - 1, header);
	fill(cr, 0, y, w, look.head - 1, 0);
	rgb(cr, 0xc0c0c0, 1);
	fill(cr, 0, y + look.head - 1, w, 1, 0);
}

void
look_headcell(cairo_t *cr, const char *s, int x, int y, int w, int style, int sorted)
{
	if (sorted) {
		DOWN(cr, y, look.head - 1, headeron);
		fill(cr, x, y, w, look.head - 1, 0);
		rgb(cr, 0x93badc, 1);
		fill(cr, x, y + look.head - 1, w, 1, 0);
		rgb(cr, 0x3f5f80, 1);
		triangle(cr, x + w - 13, y + 6, 7, 5, sorted < 0);
	}
	rgb(cr, sorted ? 0x7fa4c4 : 0xc0c0c0, 1);
	fill(cr, x + w - 1, y, 1, look.head - 1, 0);
	ink(cr, 1);
	k_text(cr, s, x + 5, y + 1, w - (sorted ? 22 : 10), KSMALL | (style & KRIGHT));
}

void
look_band(cairo_t *cr, double x, double y, double w, double h)
{
	rgb(cr, 0x808080, 0.2);
	fill(cr, x, y, w, h, 0);
	rgb(cr, 0x606060, 0.5);
	edge(cr, x, y, w, h, 0, 1);
}

void
look_drop(cairo_t *cr, int x, int y, int w, int h)
{
	rgb(cr, 0x3875d7, 1);
	edge(cr, x, y, w, h, 0, 3);
}

/* menus */

void
look_menu(cairo_t *cr, int w, int h, int hangs, int state)
{
	k_shadow(cr, 0, 0, w, h, 5, 20, 0.5);
	if (state & LDARK)
		rgb(cr, 0x1c1c1c, 0.86);
	else
		rgb(cr, 0xf2f2f2, 0.98);
	fill(cr, 0, 0, w, h, 5);
	if (hangs) {	/* square on top */
		cairo_save(cr);
		cairo_rectangle(cr, 0, 0, w, 6);
		k_rrect(cr, 0, 0, w, h, 5);
		cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
		cairo_clip(cr);
		cairo_rectangle(cr, 0, 0, w, 6);
		cairo_fill(cr);
		cairo_restore(cr);
	}
	if (state & LDARK) {
		rgb(cr, 0xffffff, 0.35);
		edge(cr, 0, 0, w, h, 5, 1);
	}
}

void
look_menurow(cairo_t *cr, int y, int w)
{
	DOWN(cr, y, look.menurow, chosen);
	fill(cr, 0, y, w, look.menurow, 0);
}

void
look_menuline(cairo_t *cr, int y, int w, int state)
{
	if (state & LDARK)
		rgb(cr, 0xffffff, 0.2);
	else
		ink(cr, 0.11);
	fill(cr, 1, y + look.menuline / 2 - 1, w - 2, 1, 0);
}

/* info: a line that only tells something */
void
look_menuink(cairo_t *cr, int info, int state)
{
	if (state & LON)
		rgb(cr, 0xffffff, 1);
	else if (state & LDARK)
		rgb(cr, 0xffffff, state & LOFF ? 0.4 : 1);
	else
		ink(cr, !(state & LOFF) ? 1 : info ? 0.55 : 0.36);
}


void
look_menuarrow(cairo_t *cr, int right, int y, int state)
{
	if (!(state & (LON | LDARK)))
		rgb(cr, 0x6f6f6f, 1);
	triangle(cr, right - 19, y + 5, 9, 9, 3);
}

void
look_slider(cairo_t *cr, const char *symbol, int y, int w, int value)
{
	double x = 36, len = w - 54, at = x + len * value / 100, mid = y + look.menuslider / 2;

	ink(cr, 0.8);
	k_symbol(cr, symbol, 9, mid - 8, 16);
	rgb(cr, 0x8a8a8a, 1);
	fill(cr, x - 2, mid - 2.5, len + 4, 5, 2.5);
	rgb(cr, 0xc9c9c9, 1);
	fill(cr, x - 1, mid - 1.5, len + 2, 4, 2);
	ink(cr, 0.3);
	circle(cr, at, mid + 1, 7.5);
	rgb(cr, 0x5a6b80, 1);
	circle(cr, at, mid, 7.5);
	DOWN(cr, mid - 6.5, 13, blue);
	circle(cr, at, mid, 6.5);
}

double look_slidervalue(double x, int w) { return (x - 36) * 100 / (w - 54); }

/* the bar */

/*
 * It adds light to what is behind it, more than white paint of that strength
 * could, so its pixels are brighter than their alpha: cairo cannot mix that,
 * but copies it, and the compositor clips the sum.
 */
void
look_menubar(cairo_t *cr, int w)
{
	static const uint8_t shade[] = { 95, 40, 29, 21, 15, 10, 6, 3, 1 };
	const int h = look.menubar + look.menubarshade;
	static cairo_surface_t *s;
	uint32_t *p;
	int y, c, a;

	if (s == NULL) {
		s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, h);
		p = (uint32_t *)cairo_image_surface_get_data(s);
		for (y = 0; y < h; y++) {
			c = y == 0 ? 0xe0 : y == 1 ? 0xbf : 0xbc - (y - 2) * 47 / 18;
			a = 128;
			if (y >= look.menubar - 1) {
				c = 0;
				a = shade[y - look.menubar + 1];
			}
			p[y * cairo_image_surface_get_stride(s) / 4] = (uint32_t)a << 24 | c << 16 | c << 8 | c;
		}
		cairo_surface_mark_dirty(s);
	}
	cairo_save(cr);
	cairo_scale(cr, w, 1);
	cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
	cairo_set_source_surface(cr, s, 0, 0);
	cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
	cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
	cairo_rectangle(cr, 0, 0, 1, h);
	cairo_fill(cr);
	cairo_restore(cr);
}

void
look_menubaropen(cairo_t *cr, int x, int w)
{
	DOWN(cr, 0, look.menubar, chosen);
	fill(cr, x, 0, w, look.menubar, 0);
}

void
look_logo(cairo_t *cr, int x, int y, int open)
{
	cairo_pattern_t *p;

	if (!open) {
		k_icon(cr, "chamesle", x, y, 16);
		return;
	}
	cairo_push_group(cr);
	k_icon(cr, "chamesle", x, y, 16);
	p = cairo_pop_group(cr);
	rgb(cr, 0xffffff, 1);
	cairo_mask(cr, p);
	cairo_pattern_destroy(p);
}

void look_menubarink(cairo_t *cr, int open) { rgb(cr, open ? 0xffffff : 0, 1); }

void
look_battery(cairo_t *cr, double x, double y, int percent, int plugged, int open)
{
	look_menubarink(cr, open);
	edge(cr, x, y + 3, 21, 10, 1.5, 1);
	fill(cr, x + 21, y + 6, 2, 4, 0);
	if (percent <= 10 && !plugged)
		rgb(cr, 0xd01010, 1);
	fill(cr, x + 2, y + 5, fmax(17 * percent / 100.0, 1), 6, 0);
	if (!plugged)
		return;
	rgb(cr, open ? 0x2861f2 : 0xffffff, 1);
	cairo_move_to(cr, x + 12, y + 3.5);
	cairo_line_to(cr, x + 6, y + 8.5);
	cairo_line_to(cr, x + 10, y + 8.5);
	cairo_line_to(cr, x + 9, y + 12.5);
	cairo_line_to(cr, x + 15, y + 7.5);
	cairo_line_to(cr, x + 11, y + 7.5);
	cairo_close_path(cr);
	cairo_fill(cr);
}

/* the dock: a glass shelf seen from a little above */

#define WAVE(f)	(top + t * (0.58 + ((f) - 0.58) * steep))

static double tall(double icon) { return look.dockfoot + look.dockrise * icon / look.dockicon; }
double look_shelfside(double icon) { return look.dockpad + tall(icon) * 0.54; }

static void
glass(cairo_t *cr, double x, double w, double bottom, double icon)
{
	double t = tall(icon), out = look_shelfside(icon);

	cairo_new_path(cr);
	cairo_move_to(cr, x - look.dockpad, bottom - t);
	cairo_line_to(cr, x + w + look.dockpad, bottom - t);
	cairo_line_to(cr, x + w + out, bottom);
	cairo_line_to(cr, x - out, bottom);
	cairo_close_path(cr);
}

void
look_shelf(cairo_t *cr, double x, double w, double bottom, double icon)
{
	double t = tall(icon), top = bottom - t, x0 = x - look_shelfside(icon), wide = w + 2 * look_shelfside(icon);
	double steep = fmin(wide / 1100, 1);
	cairo_pattern_t *g;

	cairo_save(cr);
	glass(cr, x, w, bottom, icon);
	cairo_clip(cr);
	rgb(cr, 0xc6c4c8, 0.54);
	cairo_paint(cr);
	/* the light half ends in a long wave, flatter on a short shelf */
	cairo_move_to(cr, x0, top);
	cairo_line_to(cr, x0, WAVE(0.36));
	cairo_curve_to(cr, x0 + 0.1 * wide, WAVE(0.46), x0 + 0.17 * wide, WAVE(0.84), x0 + 0.3 * wide, WAVE(0.82));
	cairo_curve_to(cr, x0 + 0.5 * wide, WAVE(0.79), x0 + 0.62 * wide, WAVE(0.3), x0 + 0.78 * wide, WAVE(0.36));
	cairo_curve_to(cr, x0 + 0.88 * wide, WAVE(0.4), x0 + 0.94 * wide, WAVE(0.62), x0 + wide, WAVE(0.7));
	cairo_line_to(cr, x0 + wide, top);
	cairo_close_path(cr);
	g = cairo_pattern_create_linear(0, top, 0, bottom);
	cairo_pattern_add_color_stop_rgba(g, 0, 1, 1, 1, 0);
	cairo_pattern_add_color_stop_rgba(g, 0.6, 1, 1, 1, 0.24);
	cairo_pattern_add_color_stop_rgba(g, 1, 1, 1, 1, 0.3);
	cairo_set_source(cr, g);
	cairo_pattern_destroy(g);
	cairo_fill(cr);
	rgb(cr, 0xffffff, 0.12);
	fill(cr, x0, top, wide, 1, 0);
	ink(cr, 0.32);
	fill(cr, x0, bottom - 3, wide, 1, 0);
	rgb(cr, 0xffffff, 0.8);
	fill(cr, x0, bottom - 2, wide, 2, 0);
	cairo_restore(cr);
}

void
look_mirror(cairo_t *cr, double bottom, double icon)
{
	double edge = bottom - look.dockfoot;

	cairo_save(cr);
	cairo_rectangle(cr, -1e4, edge, 2e4, look.dockfoot - 3);
	cairo_clip(cr);
	cairo_push_group(cr);
	cairo_translate(cr, 0, 2 * edge);
	cairo_scale(cr, 1, -1);
}

void
look_mirrored(cairo_t *cr, double bottom)
{
	cairo_pattern_t *g = cairo_pattern_create_linear(0, bottom - look.dockfoot, 0, bottom);

	cairo_pattern_add_color_stop_rgba(g, 0, 0, 0, 0, 0.42);
	cairo_pattern_add_color_stop_rgba(g, 1, 0, 0, 0, 0.2);
	cairo_pop_group_to_source(cr);
	cairo_mask(cr, g);
	cairo_pattern_destroy(g);
	cairo_restore(cr);
}

/* the stripes of a road that goes away from us */
void
look_shelfline(cairo_t *cr, double x, double bottom, double icon)
{
	static const double at[] = { 2, 7, 12.5, 19, 27.5, 38 }, h[] = { 2, 2.5, 3, 3.5, 4, 6 },
	    w[] = { 10, 12, 14, 16.5, 19.5, 23 };
	double k = tall(icon) / 49, top = bottom - tall(icon);
	int i;

	rgb(cr, 0xffffff, 0.5);
	for (i = 0; i < N(at); i++)
		fill(cr, x - w[i] / 2, top + at[i] * k, w[i], h[i] * k, 0);
}

static void
glow(cairo_t *cr, double x, double y, double r, double flat, double core)
{
	cairo_pattern_t *g = cairo_pattern_create_radial(0, 0, 0, 0, 0, r);

	cairo_pattern_add_color_stop_rgba(g, 0, 0.99, 1, 1, 1);
	cairo_pattern_add_color_stop_rgba(g, core, 0.97, 1, 1, 1);
	cairo_pattern_add_color_stop_rgba(g, core + 0.12, 0.7, 0.88, 1, 0.75);
	cairo_pattern_add_color_stop_rgba(g, 1, 0.45, 0.7, 0.95, 0);
	cairo_save(cr);
	cairo_translate(cr, x, y);
	cairo_scale(cr, 1, flat);
	cairo_set_source(cr, g);
	cairo_pattern_destroy(g);
	circle(cr, 0, 0, r);
	cairo_restore(cr);
}

/* it also shines on the front edge */
void
look_light(cairo_t *cr, double x, double bottom)
{
	glow(cr, x, bottom - 8, 8.5, 0.55, 0.45);
	glow(cr, x, bottom, 9, 0.3, 0.6);
}

void
look_target(cairo_t *cr, double x, double y, double size)
{
	ink(cr, 0.35);
	fill(cr, x - 2, y - 2, size + 4, size + 4, 8);
}

void
look_mini(cairo_t *cr, double x, double y, double s)
{
	static const uint32_t c[] = { 0xe5615a, 0xf0b94a, 0x7cc35a };
	double w = s * 0.94, h = s * 0.72, bar = h * 0.17;
	int n;

	x += (s - w) / 2;
	y += s - h - s * 0.06;
	k_shadow(cr, x, y, w, h, 2, 5, 0.6);
	rgb(cr, 0xffffff, 1);
	fill(cr, x, y, w, h, 2);
	cairo_save(cr);
	k_rrect(cr, x, y, w, h, 2);
	cairo_clip(cr);
	DOWN(cr, y, bar, title);
	fill(cr, x, y, w, bar, 0);
	rgb(cr, 0x515151, 1);
	fill(cr, x, y + bar, w, s / 80, 0);
	cairo_restore(cr);
	for (n = 0; n < 3; n++) {
		rgb(cr, c[n], 1);
		circle(cr, x + s * (0.06 + 0.075 * n), y + bar / 2, s * 0.027);
	}
}

void
look_bubble(cairo_t *cr, const char *s, double px, double py, int screen)
{
	int style = KPX(13) | KBOLD, w, h;
	double x, y;

	k_textsize(s, style, 0, &w, &h);
	w = w > 320 ? 320 : w;
	h += 8;
	x = fmin(fmax(round(px - w / 2.0 - 11), 4), screen - w - 26);
	y = round(py - h - 7);
	rgb(cr, 0x101014, 0.62);
	k_rrect(cr, x, y, w + 22, h, h / 2.0);
	cairo_fill(cr);
	triangle(cr, round(px) - 6, y + h, 12, 6, 1);
	ink(cr, 0.7);
	k_text(cr, s, x + 11, y + 5, w + 1, style);
	rgb(cr, 0xffffff, 1);
	k_text(cr, s, x + 11, y + 4, w + 1, style);
}
