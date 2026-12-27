/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * What x.c is in st: draws a terminal, and gives it keys, mouse and paste.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wctype.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "barrel.h"

#define BAR	15		/* kit's scroll bar */
#define PADX	5
#define PADY	3
#define BLINK	530
#define BOTTOM	(1 << 28)
#define RGB(cr, c)	cairo_set_source_rgb(cr, ((c) >> 16 & 255) / 255., ((c) >> 8 & 255) / 255., ((c) & 255) / 255.)

struct glyph {
	uint32_t key;			/* rune << 2 | bold | italic << 1, + 1 */
	uint32_t index;
	short	face, dx;
};
struct font {
	int	px, look;
	int	cw, ch, base;
	PangoLayout *type[4];
	cairo_scaled_font_t **face;
	int	nface;
	struct glyph *tab;		/* open addressing, siz a power of 2 */
	uint32_t siz, n;
	struct font *next;
};

void (*view_changed)(struct view *);
void (*view_ended)(struct view *);
int view_look;
const char *const view_looks[NLOOK] = { "Black on White", "White on Black", "Gruvbox" };

/* 16 colours, cursor, text on it, text, ground, selection */
static const uint32_t colors[NLOOK][21] = {
	{ 0x000000, 0x990000, 0x00a600, 0x999900, 0x0000b2, 0xb200b2, 0x00a6b2, 0xbfbfbf,
	  0x666666, 0xe50000, 0x00d900, 0xe5e500, 0x0000ff, 0xe500e5, 0x00e5e5, 0xe5e5e5,
	  0x7f7f7f, 0xffffff, 0x000000, 0xffffff, 0xb5d5ff },
	{ 0x000000, 0xc93434, 0x38a838, 0xb5a03c, 0x4f73d6, 0xb552b5, 0x3fa9b5, 0xbfbfbf,
	  0x737373, 0xf05a5a, 0x5fd75f, 0xe8d25f, 0x7f9cf5, 0xe07fe0, 0x6fdbe5, 0xffffff,
	  0x9f9f9f, 0x000000, 0xffffff, 0x000000, 0x4a4a4a },
	/* st's config.h */
	{ 0x282828, 0xcc241d, 0x98971a, 0xd79921, 0x458588, 0xb16286, 0x689d6a, 0xa89984,
	  0x928374, 0xfb4934, 0xb8bb26, 0xfabd2f, 0x83a598, 0xd3869b, 0x8ec07c, 0xebdbb2,
	  0xd79921, 0x282828, 0xebdbb2, 0x282828, 0x504945 },
};
static const char *const family[NLOOK] = { NULL, NULL, "ComicShannsMono Nerd Font Mono" };
static uint32_t palette[NCOLOR];
static struct font *fonts;

static void
load_palette(void)
{
	static int loaded = -1;
	int i, r, g, b;

	if (loaded == view_look)
		return;
	loaded = view_look;
	memcpy(palette, colors[view_look], 16 * sizeof *palette);
	memcpy(palette + 256, colors[view_look] + 16, 4 * sizeof *palette);
	for (i = 0; i < 216; i++) {
		r = i / 36;
		g = i / 6 % 6;
		b = i % 6;
		palette[16 + i] = (r ? 55 + 40 * r : 0) << 16 | (g ? 55 + 40 * g : 0) << 8 | (b ? 55 + 40 * b : 0);
	}
	for (i = 0; i < 24; i++)
		palette[232 + i] = (8 + 10 * i) * 0x10101;
}

/* fonts: pango finds the font for a character once, then the glyph is known */

static struct font *
font_get(int px)
{
	struct font *f;
	PangoFontDescription *d;
	PangoFontMetrics *m;
	char name[256];
	int i;

	for (f = fonts; f; f = f->next)
		if (f->px == px && f->look == view_look)
			return f;
	f = k_new(sizeof *f);
	f->px = px;
	f->look = view_look;
	for (i = 0; i < 4; i++) {
		f->type[i] = k_layout(KMONO);
		d = pango_font_description_copy(pango_layout_get_font_description(f->type[i]));
		if (family[view_look]) {
			snprintf(name, sizeof name, "%s,%s", family[view_look], pango_font_description_get_family(d));
			pango_font_description_set_family(d, name);
		}
		pango_font_description_set_absolute_size(d, px * PANGO_SCALE);
		pango_font_description_set_weight(d, i & 1 ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
		pango_font_description_set_style(d, i & 2 ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);
		pango_layout_set_font_description(f->type[i], d);
		if (i == 0) {
			m = pango_context_get_metrics(pango_layout_get_context(f->type[i]), d, NULL);
			f->base = lround(pango_font_metrics_get_ascent(m) / (double)PANGO_SCALE);
			f->ch = MAX(f->base + lround(pango_font_metrics_get_descent(m) / (double)PANGO_SCALE), 1);
			f->cw = MAX(lround(pango_font_metrics_get_approximate_digit_width(m) / (double)PANGO_SCALE), 1);
			pango_font_metrics_unref(m);
		}
		pango_font_description_free(d);
	}
	f->siz = 1024;
	f->tab = k_new(f->siz * sizeof *f->tab);
	f->next = fonts;
	return fonts = f;
}

static struct glyph *
slot(struct font *f, uint32_t key)
{
	uint32_t i;

	for (i = key * 2654435761u; ; i++) {
		i &= f->siz - 1;
		if (f->tab[i].key == key || f->tab[i].key == 0)
			return &f->tab[i];
	}
}

static struct glyph *
glyph_get(struct font *f, Rune u, int style, int cells)
{
	uint32_t key = (u << 2 | style) + 1, i;
	struct glyph *g = slot(f, key), *old, new = { .key = key };
	PangoLayout *l = f->type[style];
	PangoLayoutLine *line;
	PangoGlyphItem *run;
	cairo_scaled_font_t *sf;
	char s[UTF_SIZ];

	if (g->key)
		return g;
	if (f->n * 2 > f->siz) {
		old = f->tab;
		f->siz *= 2;
		f->tab = k_new(f->siz * sizeof *f->tab);
		for (i = 0; i < f->siz / 2; i++)
			if (old[i].key)
				*slot(f, old[i].key) = old[i];
		free(old);
		g = slot(f, key);
	}
	new.face = -1;
	pango_layout_set_text(l, s, utf8encode(u, s));
	line = pango_layout_get_line_readonly(l, 0);
	if (line && line->runs) {
		run = line->runs->data;
		sf = pango_cairo_font_get_scaled_font(PANGO_CAIRO_FONT(run->item->analysis.font));
		new.index = run->glyphs->glyphs[0].glyph;
		if (sf && run->glyphs->num_glyphs > 0 && new.index != PANGO_GLYPH_EMPTY) {
			if (new.index & PANGO_GLYPH_UNKNOWN_FLAG)
				new.index = 0;
			new.dx = lround((cells * f->cw - run->glyphs->glyphs[0].geometry.width / (double)PANGO_SCALE) / 2);
			new.dx = MAX(new.dx, 0);
			for (i = 0; (int)i < f->nface && f->face[i] != sf; i++)
				;
			if ((int)i == f->nface) {
				f->face = realloc(f->face, ++f->nface * sizeof *f->face);
				if (f->face == NULL)
					abort();
				f->face[i] = cairo_scaled_font_reference(sf);
			}
			new.face = i;
		}
	}
	f->n++;
	*g = new;
	return g;
}

/* drawing */

static uint32_t
mid(uint32_t a, uint32_t b)
{
	return ((a ^ b) & 0xfefefe) / 2 + (a & b);
}

static void
ink(struct view *v, const Glyph *g, int picked, uint32_t *fg, uint32_t *bg)
{
	uint32_t f = g->fg, t;

	if ((g->mode & ATTR_BOLD_FAINT) == ATTR_BOLD && f < 8)
		f += 8;
	*fg = tcolor(v->t, f);
	*bg = tcolor(v->t, g->bg);
	if (!!(g->mode & ATTR_REVERSE) ^ !!(v->t->win & MODE_REVERSE) ^ !!v->flash) {
		t = *fg;
		*fg = *bg;
		*bg = t;
	}
	if ((g->mode & ATTR_BOLD_FAINT) == ATTR_FAINT)
		*fg = mid(*fg, *bg);
	if (picked)
		*bg = colors[view_look][20];
	if (g->mode & ATTR_INVISIBLE || (g->mode & ATTR_BLINK && v->off))
		*fg = *bg;
}

static struct {
	cairo_glyph_t *v;
	int	n, max, face;
	uint32_t color;
} run;

static void
flush(struct view *v, cairo_t *cr)
{
	if (run.n) {
		RGB(cr, run.color);
		cairo_set_scaled_font(cr, v->font->face[run.face]);
		cairo_show_glyphs(cr, run.v, run.n);
	}
	run.n = 0;
}

static void
put(struct view *v, cairo_t *cr, const Glyph *g, uint32_t fg, int x, int y)
{
	struct font *f = v->font;
	int cells = g->mode & ATTR_WIDE ? 2 : 1;
	struct glyph *k;

	if (g->u > ' ' && g->u >= 0x2500 && g->u < 0x25a0) {
		RGB(cr, fg);
		box(cr, g->u, x, y, f->cw, f->ch);
	} else if (g->u > ' ') {
		k = glyph_get(f, g->u, (g->mode & ATTR_BOLD ? 1 : 0) | (g->mode & ATTR_ITALIC ? 2 : 0), cells);
		if (k->face >= 0) {
			if (run.n && (run.color != fg || run.face != k->face))
				flush(v, cr);
			if (run.n == run.max) {
				run.max = run.max ? run.max * 2 : 256;
				if ((run.v = realloc(run.v, run.max * sizeof *run.v)) == NULL)
					abort();
			}
			run.color = fg;
			run.face = k->face;
			run.v[run.n++] = (cairo_glyph_t){ k->index, x + k->dx, y + f->base };
		}
	}
	if (g->mode & (ATTR_UNDERLINE | ATTR_STRUCK)) {
		RGB(cr, fg);
		if (g->mode & ATTR_UNDERLINE)
			cairo_rectangle(cr, x, MIN(y + f->base + 1, y + f->ch - 1), cells * f->cw, MAX(f->px / 14, 1));
		if (g->mode & ATTR_STRUCK)
			cairo_rectangle(cr, x, y + f->base - f->px * 3 / 10, cells * f->cw, MAX(f->px / 14, 1));
		cairo_fill(cr);
	}
}

/* y of the terminal, at top */
static void
draw_line(struct view *v, cairo_t *cr, int y, int top)
{
	const Glyph *l = TLINEOF(v->t, y);
	struct font *f = v->font;
	uint32_t fg, bg, last = 0, ground;
	int x, from = 0, col = v->t->col, n = MIN((int)USED(l), col);

	ground = tcolor(v->t, !v->flash != !(v->t->win & MODE_REVERSE) ? defaultfg : defaultbg);
	for (x = 0; x <= col; x++) {
		if (x < col) {
			ink(v, TCELL(l, x), selected(v->t, x, y), &fg, &bg);
			if (x > 0 && TCELL(l, x)->mode & ATTR_WDUMMY)
				bg = last;
		}
		if (x == 0)
			last = bg;
		if (x == col || bg != last) {
			if (last != ground) {
				RGB(cr, last);
				cairo_rectangle(cr, PADX + from * f->cw, top, (x - from) * f->cw, f->ch);
				cairo_fill(cr);
			}
			from = x;
			last = bg;
		}
	}
	for (x = 0; x < n; x++) {
		if ((l[x].u <= ' ' && !(l[x].mode & (ATTR_UNDERLINE | ATTR_STRUCK))) || l[x].mode & ATTR_WDUMMY)
			continue;
		ink(v, &l[x], selected(v->t, x, y), &fg, &bg);
		put(v, cr, &l[x], fg, PADX + x * f->cw, top);
	}
	flush(v, cr);
}

static void
draw_cursor(struct view *v, cairo_t *cr, int top)
{
	Term *t = v->t;
	struct font *f = v->font;
	int cx = t->c.x, x, w, thick = MAX(f->px / 8, 1);
	Glyph g;

	if (cx > 0 && t->line[t->c.y][cx].mode & ATTR_WDUMMY)
		cx--;
	g = t->line[t->c.y][cx];
	x = PADX + cx * f->cw;
	w = g.mode & ATTR_WIDE && cx + 1 < t->col ? 2 * f->cw : f->cw;
	RGB(cr, tcolor(t, defaultcs));
	if (!v->w.focus) {
		cairo_set_line_width(cr, 1);
		cairo_rectangle(cr, x + .5, top + .5, w - 1, f->ch - 1);
		cairo_stroke(cr);
	} else if (v->off)
		return;
	else if (t->cursor >= 5) {
		cairo_rectangle(cr, x, top, thick, f->ch);
		cairo_fill(cr);
	} else if (t->cursor >= 3) {
		cairo_rectangle(cr, x, top + f->ch - thick, w, thick);
		cairo_fill(cr);
	} else {
		cairo_rectangle(cr, x, top, w, f->ch);
		cairo_fill(cr);
		g.mode &= ~(ATTR_UNDERLINE | ATTR_STRUCK);
		if (!(g.mode & ATTR_INVISIBLE))
			put(v, cr, &g, tcolor(t, defaultrcs), x, top);
		flush(v, cr);
	}
}

static void
draw(struct kw *w, cairo_t *cr)
{
	struct view *v = (struct view *)w;
	struct font *f = v->font;
	Term *t = v->t;
	int vx, vy, vw, vh, r, last, top;
	double x0, y0, x1, y1;

	cairo_clip_extents(cr, &x0, &y0, &x1, &y1);
	k_visible(w, &vx, &vy, &vw, &vh);
	RGB(cr, tcolor(t, !v->flash != !(t->win & MODE_REVERSE) ? defaultfg : defaultbg));
	cairo_paint(cr);
	y0 = MAX(y0, vy + PADY);	/* what is above stops short of the edge too */
	r = MAX((int)floor((y0 - PADY) / f->ch), 0);
	last = MIN((int)ceil((y1 - PADY) / f->ch), v->base + t->row) - 1;
	cairo_set_antialias(cr, CAIRO_ANTIALIAS_DEFAULT);
	for (; r <= last; r++) {
		if (r - v->base < -t->histn)
			continue;
		top = PADY + r * f->ch;
		cairo_save(cr);
		cairo_rectangle(cr, vx, MAX(top, vy + PADY), vw, top + f->ch - MAX(top, vy + PADY));
		cairo_clip(cr);
		draw_line(v, cr, r - v->base, top);
		if (r - v->base == t->c.y && !(t->win & MODE_HIDE))
			draw_cursor(v, cr, top);
		cairo_restore(cr);
	}
}

/* keeping up with it */

static void
dirty_row(struct view *v, int y)
{
	k_dirtyrect(&v->w, 0, PADY + (v->base + y) * v->font->ch, v->w.w, v->font->ch);
}

static int
blink(void *u)
{
	struct view *v = u;
	int y, x;

	if (!v->w.focus || v->w.hidden || (!(v->t->cursor & 1) && !tattrset(v->t, ATTR_BLINK))) {
		v->off = 0;
		v->blink = NULL;
		k_dirty(&v->w);
		return 0;
	}
	v->off = !v->off;
	dirty_row(v, v->t->c.y);
	for (y = 0; y < v->t->row; y++)
		for (x = 0; x < v->t->col; x++)
			if (v->t->line[y][x].mode & ATTR_BLINK) {
				dirty_row(v, y);
				break;
			}
	return 1;
}

static int
flashed(void *u)
{
	struct view *v = u;

	v->flash = NULL;
	k_dirty(&v->w);
	return 0;
}

static int
more_out(void *u)
{
	struct view *v = u;

	ttyflush(v->t);
	if (v->t->outn)
		return 1;
	v->out = NULL;
	return 0;
}

static void
flush_out(struct view *v)
{
	if (v->t->outn && v->out == NULL)
		v->out = k_timer(10, more_out, v);
}

static void
readable(int fd, void *u)
{
	struct view *v = u;
	uint32_t t = k_now();
	int r;

	while ((r = ttyread(v->t)) > 0 && k_now() - t < 8)
		;
	flush_out(v);
	if (r < 0) {
		k_unwatch(fd);
		view_ended(v);
		return;
	}
	if (!v->w.hidden)
		k_animate(&v->w);
	view_changed(v);
}

static void
start(struct view *v)
{
	v->started = 1;
	if (ttynew(v->t, v->dir, v->args) < 0) {
			static const char no[] = "There is no terminal left for this one.\r\n";
		twrite(v->t, no, sizeof no - 1, 0);
		return;
	}
	k_watch(v->t->cmdfd, readable, v);
}

static void
scroll(struct view *v, int y)
{
	v->frozen = 1;
	k_scrollto(v->w.up, 0, y);
	v->frozen = 0;
}

/* before each picture */
static void
sync(struct view *v)
{
	Term *t = v->t;
	struct font *f = v->font;
	struct kw *up = v->w.up;
	int cols, rows, base, i, x, y, w, h, gone;

	cols = MAX((v->pw - BAR - 2 * PADX) / f->cw, 4);
	rows = MAX((v->ph - 2 * PADY) / f->ch, 1);
	if (cols != t->col || rows != t->row) {
		tresize(t, cols, rows);
		ttyresize(t, cols * f->cw, rows * f->ch);
		view_changed(v);
	}
	if (!v->started)
		start(v);
	base = t->mode & MODE_ALTSCREEN ? 0 : t->histn;
	if (t->bell && v->flash == NULL)
		v->flash = k_timer(100, flashed, v);
	if (t->bell)
		k_dirty(&v->w);
	t->bell = 0;
	h = base * f->ch + v->ph;
	if (h != v->w.minh || t->pushed != v->pushed || base != v->base) {
		gone = t->pushed - v->pushed - (base - v->base);
		k_visible(&v->w, &x, &y, &w, &i);
		v->pushed = t->pushed;
		v->base = base;
		v->w.minh = h;
		v->frozen = 1;
		k_relayout(&v->w);
		v->frozen = 0;
		if (v->follow)
			scroll(v, BOTTOM);
		else if (gone > 0 && t->histn == HISTSIZE)
			scroll(v, y - MIN(gone, HISTSIZE) * f->ch);
	} else {
		for (i = 0; i < t->row; i++)
			if (t->dirty[i])
				dirty_row(v, i);
		if (!v->follow)		/* the scrollback has no dirty flags */
			k_dirty(&v->w);
		if (v->cy < t->row)
			dirty_row(v, v->cy);
		dirty_row(v, t->c.y);
	}
	v->cy = t->c.y;
	memset(t->dirty, 0, t->row * sizeof *t->dirty);
	v->w.cursor = t->win & MODE_MOUSE ? KARROW : KIBEAM;
	if (v->blink == NULL && v->w.focus && (t->cursor & 1 || tattrset(t, ATTR_BLINK)))
		v->blink = k_timer(BLINK, blink, v);
	if (up->w != v->pw || up->h != v->ph)
		k_animate(&v->w);
}

static void
layout(struct kw *w)
{
	struct view *v = (struct view *)w;
	struct kw *up = w->up;

	if (up->w != v->pw || up->h != v->ph) {
		v->pw = up->w;
		v->ph = up->h;
		k_animate(w);
	} else if (!v->frozen)
		v->follow = w->y + w->h <= up->y + up->h + 1;
}

static void
bottom(struct view *v)
{
	if (v->follow)
		return;
	v->follow = 1;
	scroll(v, BOTTOM);
}

static void
type(struct view *v, const char *s, size_t n)
{
	bottom(v);
	v->off = 0;
	ttywrite(v->t, s, n, 1);
	flush_out(v);
	k_animate(&v->w);
}

/* keys */

/* CSI n ~ and CSI 1 ; mods L, or SS3 L */
static int
special(struct view *v, struct kev *e, char *s, size_t size)
{
	static const struct { uint32_t sym, pad; char last; int n; } keys[] = {
		{ XKB_KEY_Up, XKB_KEY_KP_Up, 'A' }, { XKB_KEY_Down, XKB_KEY_KP_Down, 'B' },
		{ XKB_KEY_Right, XKB_KEY_KP_Right, 'C' }, { XKB_KEY_Left, XKB_KEY_KP_Left, 'D' },
		{ XKB_KEY_Home, XKB_KEY_KP_Home, 'H', 1 }, { XKB_KEY_End, XKB_KEY_KP_End, 'F', 4 },
		{ XKB_KEY_Insert, XKB_KEY_KP_Insert, '~', 2 }, { XKB_KEY_Delete, XKB_KEY_KP_Delete, '~', 3 },
		{ XKB_KEY_Prior, XKB_KEY_KP_Prior, '~', 5 }, { XKB_KEY_Next, XKB_KEY_KP_Next, '~', 6 },
		{ XKB_KEY_F1, 0, 'P' }, { XKB_KEY_F2, 0, 'Q' }, { XKB_KEY_F3, 0, 'R' }, { XKB_KEY_F4, 0, 'S' },
		{ XKB_KEY_F5, 0, '~', 15 }, { XKB_KEY_F6, 0, '~', 17 }, { XKB_KEY_F7, 0, '~', 18 },
		{ XKB_KEY_F8, 0, '~', 19 }, { XKB_KEY_F9, 0, '~', 20 }, { XKB_KEY_F10, 0, '~', 21 },
		{ XKB_KEY_F11, 0, '~', 23 }, { XKB_KEY_F12, 0, '~', 24 }, {0}
	};
	int i, mods = 1 + (e->mods & KSHIFT ? 1 : 0) + (e->mods & KALT ? 2 : 0) + (e->mods & KCTRL ? 4 : 0);
	int app = v->t->win & MODE_APPCURSOR;

	for (i = 0; keys[i].sym; i++)
		if (e->sym == keys[i].sym || (keys[i].pad && e->sym == keys[i].pad))
			break;
	if (keys[i].sym == 0)
		return 0;
	if (keys[i].last == '~')
		return mods > 1 ? snprintf(s, size, "\033[%d;%d~", keys[i].n, mods) : snprintf(s, size, "\033[%d~", keys[i].n);
	if (mods > 1)
		return snprintf(s, size, "\033[1;%d%c", mods, keys[i].last);
	if (keys[i].n)		/* Home and End, as st's terminfo has them */
		return !app && keys[i].last == 'H' ? snprintf(s, size, "\033[H") : snprintf(s, size, "\033[%d~", keys[i].n);
	return snprintf(s, size, app || keys[i].last >= 'P' ? "\033O%c" : "\033[%c", keys[i].last);
}

static int
control(uint32_t sym)
{
	if (sym >= '@' && sym <= '~')
		return sym & 0x1f;
	if (sym >= '3' && sym <= '7')
		return sym - '3' + 033;
	return sym == ' ' || sym == '2' ? 0 : sym == '8' ? 0x7f : sym == '/' || sym == '-' ? 0x1f : -1;
}

static int
key(struct view *v, struct kev *e)
{
	char s[40];
	int n = 0, c, x, y, w, h;

	if (e->mods & KSUPER || v->t->win & MODE_KBDLOCK)
		return 0;
	if (e->mods == KSHIFT && (e->sym == XKB_KEY_Prior || e->sym == XKB_KEY_Next) &&
	    !(v->t->mode & MODE_ALTSCREEN)) {
		k_visible(&v->w, &x, &y, &w, &h);
		k_scrollto(v->w.up, 0, y + (e->sym == XKB_KEY_Prior ? -1 : 1) * MAX(v->t->row - 1, 1) * v->font->ch);
		return 1;
	}
	if (e->mods & KALT)
		s[n++] = '\033';
	switch (e->sym) {
	case XKB_KEY_Return:
	case XKB_KEY_KP_Enter:
		s[n++] = '\r';
		break;
	case XKB_KEY_Escape:
		s[n++] = '\033';
		break;
	case XKB_KEY_BackSpace:
		s[n++] = e->mods & KCTRL ? '\b' : 0x7f;
		break;
	case XKB_KEY_Tab:
	case XKB_KEY_ISO_Left_Tab:
		if (e->mods & KSHIFT) {
			memcpy(s + n, "\033[Z", 3);
			n += 3;
		} else
			s[n++] = '\t';
		break;
	default:
		if ((c = special(v, e, s, sizeof s)))
			n = c;
		else if (e->mods & KCTRL) {
			if ((c = control(e->sym)) < 0)
				return 1;
			s[n++] = c;
		} else if (e->text[0]) {
			c = strlen(e->text);
			memcpy(s + n, e->text, c);
			n += c;
		} else
			return e->sym != XKB_KEY_NoSymbol;
	}
	type(v, s, n);
	return 1;
}

/* mouse */

static void
cell(struct view *v, struct kev *e, int *x, int *y)
{
	*x = CLAMP((int)floor((e->x - PADX) / v->font->cw), 0, v->t->col - 1);
	*y = CLAMP((int)floor((e->y - PADY) / v->font->ch), 0, v->base + v->t->row - 1) - v->base;
}

/* button: 0 left 1 middle 2 right, 3 none, 64 65 the wheel */
static void
report(struct view *v, struct kev *e, int button, int motion, int up)
{
	int x, y, n, code = button + (motion ? 32 : 0), mode = v->t->win;
	char s[40];

	cell(v, e, &x, &y);
	y = MAX(y, 0);
	v->mx = x;
	v->my = y;
	if (!(mode & MODE_MOUSEX10))
		code += (e->mods & KSHIFT ? 4 : 0) + (e->mods & KALT ? 8 : 0) + (e->mods & KCTRL ? 16 : 0);
	else if (up || motion)
		return;
	if (mode & MODE_MOUSESGR)
		n = snprintf(s, sizeof s, "\033[<%d;%d;%d%c", code, x + 1, y + 1, up ? 'm' : 'M');
	else if (x < 223 && y < 223)
		n = snprintf(s, sizeof s, "\033[M%c%c%c", 32 + (up ? code | 3 : code), 33 + x, 33 + y);
	else
		return;
	ttywrite(v->t, s, n, 0);
	flush_out(v);
}

static void
extend(struct view *v)
{
	struct kev e = { .x = v->px, .y = v->py };
	int x, y;

	cell(v, &e, &x, &y);
	selextend(v->t, x, y, v->seltype, 0);
	k_animate(&v->w);
}

/* the pointer is held above or below what is seen */
static int
drag_on(void *u)
{
	struct view *v = u;
	int x, y, w, h, d;

	k_visible(&v->w, &x, &y, &w, &h);
	d = v->py < y ? v->py - y : v->py > y + h ? v->py - y - h : 0;
	if (d == 0)
		return 1;
	d = CLAMP(d, -4 * v->font->ch, 4 * v->font->ch);
	k_scrollto(v->w.up, 0, MAX(y + d, 0));
	k_visible(&v->w, &x, &h, &w, &w);
	v->py += h - y;		/* it stays where it is on the screen */
	extend(v);
	return 1;
}

static void
open_url(const char *url)
{
	const char *const try[] = { getenv("BROWSER"), "xdg-open", "icecat", "firefox", "chromium", "chrome", "falkon" };
	size_t i;

	for (i = 0; i < LEN(try); i++)
		if (try[i] && *try[i] && k_spawn((char *[]){ (char *)try[i], (char *)url, NULL }) == 0)
			return;
}

/* what is pasted is data: no control characters, and so no end of the brackets */
static void
pasted(const char *s, void *u)
{
	struct view *v = u;
	char *b, *p;

	if (s == NULL)
		return;
	if ((b = malloc(strlen(s) + 13)) == NULL)
		return;
	p = b;
	if (v->t->win & MODE_BRCKTPASTE)
		p = stpcpy(p, "\033[200~");
	for (; *s; s++)
		if (*s == '\n')
			*p++ = '\r';
		else if (*s == '\r' && s[1] == '\n')
			;
		else if ((unsigned char)*s == 0xc2 && (unsigned char)s[1] >= 0x80 && (unsigned char)s[1] < 0xa0)
			s++;
		else if ((unsigned char)*s >= ' ' || *s == '\t' || *s == '\r')
			if (*s != 0x7f)
				*p++ = *s;
	if (v->t->win & MODE_BRCKTPASTE)
		p = stpcpy(p, "\033[201~");
	type(v, b, p - b);
	free(b);
}

/* for the middle button, here or elsewhere */
static void
picked(struct view *v)
{
	char *s = getsel(v->t);

	if (s && *s)
		k_select(s);
	free(s);
}

static int
pointer(struct view *v, struct kev *e)
{
	Term *t = v->t;
	int x, y, theirs = t->win & MODE_MOUSE && !(e->mods & (KSHIFT | KALT | KSUPER));
	char url[4096];

	cell(v, e, &x, &y);
	switch (e->type) {
	case KDOWN:
		if (e->button < 1 || e->button > 3)
			return 1;
		if (theirs) {
			v->button = e->button;
			report(v, e, e->button - 1, 0, 0);
			return 1;
		}
		if (e->button == 2)
			k_pasteselected(pasted, v);
		if (e->button != 1)
			return 1;
		if (e->mods & KSUPER) {
			if (e->clicks == 2 && turl(t, x, y, url, sizeof url))
				open_url(url);
			return 1;
		}
		v->seltype = e->mods & KALT ? SEL_RECTANGULAR : SEL_REGULAR;
		if (!(e->mods & KSHIFT && t->sel.ob.x != -1 && e->clicks == 1))
			selstart(t, x, y, e->clicks == 1 ? 0 : e->clicks == 2 ? SNAP_WORD : SNAP_LINE);
		else
			t->sel.mode = SEL_READY;
		v->selecting = 1;
		v->px = e->x;
		v->py = e->y;
		v->mx = x;
		v->my = y;
		if (e->clicks > 1 || e->mods & KSHIFT)
			extend(v);
		if (v->drag == NULL)
			v->drag = k_timer(30, drag_on, v);
		k_animate(&v->w);
		return 1;
	case KMOVE:
		if (v->selecting) {
			v->px = e->x;
			v->py = e->y;
			if (x != v->mx || y != v->my || t->sel.mode == SEL_READY) {
				v->mx = x;
				v->my = y;
				extend(v);
			}
		} else if ((x != v->mx || MAX(y, 0) != v->my) && (v->button ? t->win & (MODE_MOUSEMOTION | MODE_MOUSEMANY) :
		    theirs && t->win & MODE_MOUSEMANY))
			report(v, e, v->button ? v->button - 1 : 3, 1, 0);
		return 1;
	case KUP:
		k_untimer(v->drag);
		v->drag = NULL;
		if (v->selecting) {
			v->selecting = 0;
			if (t->sel.mode == SEL_EMPTY)
				selclear(t);
			else {
				t->sel.mode = SEL_IDLE;
				picked(v);
			}
			k_animate(&v->w);
		} else if (v->button && t->win & MODE_MOUSE && e->x >= 0)
			report(v, e, v->button - 1, 0, 1);
		v->button = 0;
		return 1;
	case KSCROLL:
		if (!theirs && !(t->mode & MODE_ALTSCREEN))
			return 0;
		v->wheel += e->dy;
		for (; fabs(v->wheel) >= v->font->ch; v->wheel -= copysign(v->font->ch, v->wheel))
			if (theirs)
				report(v, e, v->wheel < 0 ? 64 : 65, 0, 0);
			else
				ttywrite(t, v->wheel < 0 ? t->win & MODE_APPCURSOR ? "\033OA" : "\033[A" :
				    t->win & MODE_APPCURSOR ? "\033OB" : "\033[B", 3, 0);
		flush_out(v);
		return 1;
	}
	return 0;
}

static int
event(struct kw *w, struct kev *e)
{
	struct view *v = (struct view *)w;

	switch (e->type) {
	case KDOWN: case KUP: case KMOVE: case KSCROLL:
		return pointer(v, e);
	case KKEY:
		return key(v, e);
	case KCMD:
		if (e->cmd == KCOPY)
			view_copy(v);
		else if (e->cmd == KPASTE)
			view_paste(v);
		else if (e->cmd == KSELALL)
			view_all(v);
		return 1;
	case KFRAME:
		if (!w->hidden)
			sync(v);
		return 1;
	case KFOCUS:
	case KBLUR:
		v->off = 0;
		if (v->t->win & MODE_FOCUS)
			ttywrite(v->t, e->type == KFOCUS ? "\033[I" : "\033[O", 3, 0);
		k_dirty(w);
		k_animate(w);
		return 1;
	}
	return 0;
}

/* for the menus */

void
view_copy(struct view *v)
{
	char *s = getsel(v->t);

	if (s && *s)
		k_copy(s, NULL);
	free(s);
}

void
view_paste(struct view *v)
{
	k_paste(pasted, v);
}

void
view_all(struct view *v)
{
	Term *t = v->t;

	selstart(t, 0, t->mode & MODE_ALTSCREEN ? 0 : -t->histn, 0);
	selextend(t, t->col - 1, t->row - 1, SEL_REGULAR, 0);
	t->sel.mode = SEL_IDLE;
	picked(v);
	k_dirty(&v->w);
}

void
view_clear(struct view *v)
{
	tclear(v->t);
	v->follow = 1;
	k_animate(&v->w);
}

int
view_find(struct view *v, const char *text, int up)
{
	Rune s[256];
	int n = 0, x, y, w, h, top;
	size_t k, len = strlen(text);

	for (; n < (int)LEN(s) && len > 0 && (k = utf8decode(text, &s[n], len)); text += k, len -= k, n++)
		s[n] = towlower(s[n]);
	k_dirty(&v->w);
	if (!tfind(v->t, s, n, up)) {
		selclear(v->t);
		return 0;
	}
	k_visible(&v->w, &x, &y, &w, &h);
	top = (v->base + v->t->sel.nb.y) * v->font->ch;
	if (top < y || top + 2 * v->font->ch > y + h)
		k_scrollto(v->w.up, 0, MAX(top - h / 2, 0));
	return 1;
}

void
view_font(struct view *v, int px)
{
	v->font = font_get(px);
	v->w.minh = 0;		/* so that all is measured again */
	k_dirty(&v->w);
	k_animate(&v->w);
}

int view_px(struct view *v) { return v->font->px; }

void
view_redo(struct view *v)
{
	load_palette();
	view_font(v, v->font->px);
}

void
view_size(int px, int cols, int rows, int *w, int *h)
{
	struct font *f = font_get(px);

	*w = cols * f->cw + 2 * PADX + BAR;
	*h = rows * f->ch + 2 * PADY;
}

void
view_round(int px, int *w, int *h)
{
	struct font *f = font_get(px);

	view_size(px, MAX((*w - 2 * PADX - BAR) / f->cw, 4), MAX((*h - 2 * PADY) / f->ch, 1), w, h);
}

static void
view_free(struct kw *w)
{
	struct view *v = (struct view *)w;
	int i;

	if (v->t->cmdfd != -1)
		k_unwatch(v->t->cmdfd);
	k_untimer(v->blink);
	k_untimer(v->flash);
	k_untimer(v->drag);
	k_untimer(v->out);
	tfree(v->t);
	for (i = 0; v->args && v->args[i]; i++)
		free(v->args[i]);
	free(v->args);
	free(v->dir);
}

/* args are its own from now on */
struct view *
view_new(const char *dir, char **args, int px)
{
	struct view *v = k_new(sizeof *v);

	load_palette();
	v->t = tnew(80, 24, palette);
	v->font = font_get(px);
	v->dir = dir ? strdup(dir) : NULL;
	v->args = args;
	v->asks = args != NULL;
	v->follow = 1;
	v->w.canfocus = 1;
	v->w.cursor = KIBEAM;
	v->w.draw = draw;
	v->w.event = event;
	v->w.layout = layout;
	v->w.free = view_free;
	return v;
}
