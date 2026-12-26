/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "impl.h"

struct boxw { struct kw w; int gap, pad, col, line; };
struct splitw { struct kw w; int left; struct kw *grip; };
struct scrollw { struct kw w; double ox, oy; struct kw *bar; };
struct barw { struct kw w; int vert, grab; double off, alpha; uint32_t used; };
struct labelw { struct kw w; char *text; int style; };
struct buttonw { struct kw w; char *text, *symbol; void (*f)(struct kw *); int on, key, down; };

static void box_layout(struct kw *);
static void scroll_layout(struct kw *);
static void label_draw(struct kw *, cairo_t *);
static void button_draw(struct kw *, cairo_t *);
static int button_event(struct kw *, struct kev *);

/* the tree */

void *k_new(size_t n) { return xmalloc(n); }

static void
adopt(struct kw *w, struct kwin *win)
{
	struct kw *k;

	w->win = win;
	for (k = w->kids; k; k = k->next)
		adopt(k, win);
}

struct kw *
k_add(struct kw *up, struct kw *w, int flex)
{
	struct kw **p;

	for (p = &up->kids; *p; p = &(*p)->next)
		;
	*p = w;
	w->up = up;
	w->flex = flex;
	adopt(w, up->win);
	k_relayout(w);
	return w;
}

static void
reap_kids(struct kw *w)
{
	struct kw *k;

	while ((k = w->kids)) {
		w->kids = k->next;
		reap_kids(k);
	}
	if (seat.hover == w)
		seat.hover = NULL;
	if (seat.down == w)
		seat.down = NULL;
	if (seat.over == w)
		seat.over = NULL;
	if (w->win && w->win->focus == w)
		w->win->focus = NULL;
	if (w->free)
		w->free(w);
	free(w);
}

void
k_remove(struct kw *w)
{
	struct kw **p, *up = w->up;

	if (up) {
		k_dirty(w);
		for (p = &up->kids; *p != w; p = &(*p)->next)
			;
		*p = w->next;
	}
	reap_kids(w);
	if (up)
		k_relayout(up);
}

void k_dirty(struct kw *w) { k_dirtyrect(w, 0, 0, w->w, w->h); }

void
k_dirtyrect(struct kw *w, int x, int y, int ww, int h)
{
	int x0 = w->x + x, y0 = w->y + y, x1 = x0 + ww, y1 = y0 + h;
	struct kw *k;

	if (w->win == NULL)
		return;
	for (k = w; k; k = k->up) {
		if (k->hidden)
			return;
		x0 = MAX(x0, k->x);
		y0 = MAX(y0, k->y);
		x1 = MIN(x1, k->x + k->w);
		y1 = MIN(y1, k->y + k->h);
	}
	surf_dirty(w->win->s, x0, y0, x1 - x0, y1 - y0);
}

void
place(struct kw *w, int x, int y, int ww, int h)
{
	w->x = x;
	w->y = y;
	w->w = MAX(ww, 0);
	w->h = MAX(h, 0);
	if (w->layout)
		w->layout(w);
}

void
k_relayout(struct kw *w)
{
	struct kw *k;

	if (w->win == NULL)
		return;
	for (k = w->up; k; k = k->up)
		if (k->layout == scroll_layout) {
			scroll_layout(k);
			k_dirty(k);
			return;
		}
	win_layout(w->win);
}

void
k_hide(struct kw *w, int on)
{
	if (w->hidden == !!on)
		return;
	if (on)
		k_dirty(w);
	w->hidden = !!on;
	k_relayout(w);
}

void
k_off(struct kw *w, int on)
{
	if (w->off == !!on)
		return;
	w->off = !!on;
	k_dirty(w);
}

int
send_ev(struct kw *w, struct kev *e)
{
	struct kev c = *e;

	if (w->event == NULL || w->off)
		return 0;
	c.x -= w->x;
	c.y -= w->y;
	return w->event(w, &c);
}

static struct kw *
bubble(struct kw *w, struct kev *e)
{
	struct kw *up;

	for (; w; w = up) {
		up = w->up;
		if (send_ev(w, e))
			return w;
	}
	return NULL;
}

void
k_focus(struct kw *w)
{
	struct kwin *win = w->win;
	struct kw *old = win->focus;

	if (old == w)
		return;
	win->focus = w;
	if (old) {
		old->focus = 0;
		send_ev(old, &(struct kev){ .type = KBLUR });
	}
	if (win->focus != w)
		return;
	w->focus = win->active;
	if (w->focus)
		send_ev(w, &(struct kev){ .type = KFOCUS });
}

void
k_animate(struct kw *w)
{
	w->anim = 1;
	if (w->win)
		w->win->s->anim = 1;
}

/* where the scroll views around it let it be seen */
void
k_visible(struct kw *w, int *x, int *y, int *ww, int *h)
{
	int x0 = w->x, y0 = w->y, x1 = x0 + w->w, y1 = y0 + w->h;
	struct kw *k;

	for (k = w->up; k; k = k->up) {
		x0 = MAX(x0, k->x);
		y0 = MAX(y0, k->y);
		x1 = MIN(x1, k->x + k->w);
		y1 = MIN(y1, k->y + k->h);
	}
	*x = x0 - w->x;
	*y = y0 - w->y;
	*ww = MAX(x1 - x0, 0);
	*h = MAX(y1 - y0, 0);
}

/* sizes: kids tell theirs, boxes add them up */

static int
stretches(struct kw *w)
{
	struct kw *k;

	if (w->minh == 0)
		return 1;
	if (w->layout != box_layout)
		return 0;
	for (k = w->kids; k; k = k->next)
		if (k->flex && !k->hidden && (((struct boxw *)w)->col || stretches(k)))
			return 1;
	return 0;
}

static int
high(struct kw *w, int width)
{
	struct labelw *l = (struct labelw *)w;

	if (w->draw == label_draw && l->style & KWRAP)
		k_textsize(l->text, l->style, width, NULL, &w->minh);
	return w->minh;
}

static void
box_measure(struct kw *w)
{
	struct boxw *b = (struct boxw *)w;
	struct kw *k;
	int along = 0, across = 0, n = 0;

	for (k = w->kids; k; k = k->next) {
		if (k->hidden)
			continue;
		if (k->layout == w->layout)
			box_measure(k);
		along += b->col ? k->minh : k->minw;
		across = MAX(across, b->col ? k->minw : k->minh);
		n++;
	}
	along += MAX(n - 1, 0) * b->gap + 2 * b->pad;
	across += 2 * b->pad;
	w->minw = b->col ? across : along;
	w->minh = b->col ? along : MAX(across, b->line ? 44 : 0);
}

static void
box_layout(struct kw *w)
{
	struct boxw *b = (struct boxw *)w;
	struct kw *k;
	int left, share = 0, n = 0, at, sz, h;

	box_measure(w);
	left = (b->col ? w->h : w->w) - 2 * b->pad;
	for (k = w->kids; k; k = k->next) {
		if (k->hidden)
			continue;
		left -= b->col ? high(k, w->w - 2 * b->pad) : k->minw;
		share += k->flex;
		n++;
	}
	left = MAX(left - MAX(n - 1, 0) * b->gap, 0);
	at = b->pad;
	for (k = w->kids; k; k = k->next) {
		if (k->hidden)
			continue;
		sz = b->col ? k->minh : k->minw;
		if (k->flex) {
			sz += left * k->flex / share;
			left -= left * k->flex / share;
			share -= k->flex;
		}
		if (b->col)
			place(k, w->x + b->pad, w->y + at, w->w - 2 * b->pad, sz);
		else {
			h = stretches(k) ? w->h - 2 * b->pad : k->minh;
			place(k, w->x + at, w->y + (w->h - h) / 2, sz, h);
		}
		at += sz + b->gap;
	}
}

static void
bar_draw(struct kw *w, cairo_t *cr)
{
	k_color(cr, KC_BG);
	cairo_paint(cr);
	k_color(cr, KC_LINE);
	cairo_rectangle(cr, 0, w->h - 1, w->w, 1);
	cairo_fill(cr);
}

static struct kw *
box(int col, int gap, int pad)
{
	struct boxw *b = k_new(sizeof *b);

	b->w.layout = box_layout;
	b->col = col;
	b->gap = gap;
	b->pad = pad;
	return &b->w;
}

struct kw *k_row(int gap, int pad) { return box(0, gap, pad); }
struct kw *k_col(int gap, int pad) { return box(1, gap, pad); }

struct kw *
k_bar(void)
{
	struct kw *w = box(0, 6, 8);

	((struct boxw *)w)->line = 1;
	w->draw = bar_draw;
	return w;
}

struct kw *
k_space(int size)
{
	struct kw *w = k_new(sizeof *w);

	w->minw = w->minh = size;
	w->flex = !size;
	return w;
}

/* split */

static void
split_layout(struct kw *w)
{
	struct splitw *s = (struct splitw *)w;
	struct kw *l = w->kids, *r = l->next;
	int left = l->hidden ? 0 : CLAMP(s->left, 100, MAX(w->w - 160, 100));

	place(l, w->x, w->y, left, w->h);
	place(r, w->x + left + !!left, w->y, w->w - left - !!left, w->h);
	place(s->grip, w->x + left - 3, w->y, left ? 7 : 0, w->h);
}

static void
split_draw(struct kw *w, cairo_t *cr)
{
	struct kw *l = w->kids;

	k_color(cr, KC_LINE);
	cairo_rectangle(cr, l->w, 0, !l->hidden, w->h);
	cairo_fill(cr);
}

static int
grip_event(struct kw *w, struct kev *e)
{
	struct splitw *s = (struct splitw *)w->up;

	if (e->type == KDOWN)
		return 1;
	if (e->type != KMOVE || seat.down != w)
		return 0;
	s->left = w->x + e->x - w->up->x;
	split_layout(w->up);
	k_dirty(w->up);
	return 1;
}

struct kw *
k_split(struct kw *left, struct kw *right, int width)
{
	struct splitw *s = k_new(sizeof *s);

	s->left = width;
	s->w.draw = split_draw;
	k_add(&s->w, left, 0);
	k_add(&s->w, right, 1);
	s->grip = k_new(sizeof *s->grip);
	s->grip->cursor = KRESIZEH;
	s->grip->event = grip_event;
	k_add(&s->w, s->grip, 0);
	s->w.layout = split_layout;
	return &s->w;
}

/* scroll view: the child, and two bars over it that fade */

#define BARW 12

static struct kw *vbar(struct kw *w) { return w->kids->next; }
static struct kw *hbar(struct kw *w) { return w->kids->next->next; }

static void
scroll_layout(struct kw *w)
{
	struct scrollw *s = (struct scrollw *)w;
	struct kw *c = w->kids;
	int i, cw, ch;

	if (c == NULL || c->next == NULL)
		return;
	/* a child may change its height once it knows its width */
	for (i = 0; i < 2; i++) {
		cw = MAX(c->minw, w->w);
		ch = MAX(c->minh, w->h);
		s->ox = CLAMP(s->ox, 0, cw - w->w);
		s->oy = CLAMP(s->oy, 0, ch - w->h);
		place(c, w->x - lround(s->ox), w->y - lround(s->oy), cw, ch);
		if (ch == MAX(c->minh, w->h))
			break;
	}
	place(vbar(w), w->x + w->w - BARW, w->y, BARW, w->h);
	place(hbar(w), w->x, w->y + w->h - BARW, w->w, BARW);
}

static void
bar_wake(struct kw *w)
{
	struct barw *b = (struct barw *)w;
	struct kw *c = w->up->kids;

	if (b->vert ? c->h <= w->up->h : c->w <= w->up->w)
		return;
	b->alpha = 1;
	b->used = k_now();
	w->hidden = 0;
	k_dirty(w);
	k_animate(w);
}

static int
scroll_to(struct kw *w, double x, double y)
{
	struct scrollw *s = (struct scrollw *)w;
	double ox = s->ox, oy = s->oy;

	s->ox = x;
	s->oy = y;
	scroll_layout(w);
	if (s->ox == ox && s->oy == oy)
		return 0;
	if (s->ox != ox)
		bar_wake(hbar(w));
	if (s->oy != oy)
		bar_wake(vbar(w));
	k_dirty(w);
	return 1;
}

void k_scrollto(struct kw *w, int x, int y) { scroll_to(w, x, y); }

static int
scroll_event(struct kw *w, struct kev *e)
{
	struct scrollw *s = (struct scrollw *)w;

	if (e->type != KSCROLL)
		return 0;
	if (e->mods & KSHIFT && e->dx == 0)
		return scroll_to(w, s->ox + e->dy, s->oy);
	return scroll_to(w, s->ox + e->dx, s->oy + e->dy);
}

void
k_reveal(struct kw *w, int x, int y, int ww, int h)
{
	struct kw *k;
	struct scrollw *s;
	double ox, oy;

	for (k = w->up; k && k->layout != scroll_layout; k = k->up)
		;
	if (k == NULL)
		return;
	s = (struct scrollw *)k;
	ox = s->ox;
	oy = s->oy;
	x += w->x - k->x + lround(ox);
	y += w->y - k->y + lround(oy);
	if (x + ww > ox + k->w)
		ox = x + ww - k->w;
	if (x < ox)
		ox = x;
	if (y + h > oy + k->h)
		oy = y + h - k->h;
	if (y < oy)
		oy = y;
	scroll_to(k, ox, oy);
}

static void
thumb(struct kw *w, double *at, double *len)
{
	struct barw *b = (struct barw *)w;
	struct scrollw *s = (struct scrollw *)w->up;
	struct kw *c = w->up->kids;
	double view = b->vert ? w->up->h : w->up->w, all = b->vert ? c->h : c->w;

	*len = MAX(view * view / all, 24);
	*at = all > view ? (b->vert ? s->oy : s->ox) / (all - view) * (view - *len) : 0;
}

static void
sbar_draw(struct kw *w, cairo_t *cr)
{
	struct barw *b = (struct barw *)w;
	int wide = w->hover || seat.down == w;
	double at, len, t = wide ? 8 : 6;

	thumb(w, &at, &len);
	cairo_set_source_rgba(cr, 0.1, 0.1, 0.13, (wide ? 0.55 : 0.4) * b->alpha);
	if (b->vert)
		k_rrect(cr, BARW - t - 2, at + 2, t, len - 4, t / 2);
	else
		k_rrect(cr, at + 2, BARW - t - 2, len - 4, t, t / 2);
	cairo_fill(cr);
}

static int
sbar_event(struct kw *w, struct kev *e)
{
	struct barw *b = (struct barw *)w;
	struct scrollw *s = (struct scrollw *)w->up;
	struct kw *c = w->up->kids;
	double at, len, p = b->vert ? e->y : e->x, room, v;
	uint32_t idle;

	switch (e->type) {
	case KFRAME:
		idle = e->time - b->used;
		if (!w->hover && seat.down != w && idle > 700)
			b->alpha = 1 - (idle - 700) / 250.0;
		if (b->alpha <= 0) {
			k_dirty(w);
			w->hidden = 1;
			return 1;
		}
		if (idle > 700)
			k_dirty(w);
		k_animate(w);
		return 1;
	case KENTER:
	case KLEAVE:
		bar_wake(w);
		return 1;
	case KDOWN:
		thumb(w, &at, &len);
		b->off = p >= at && p < at + len ? p - at : len / 2;
		/* FALLTHROUGH */
	case KMOVE:
		if (e->type == KMOVE && seat.down != w)
			return 1;
		thumb(w, &at, &len);
		room = (b->vert ? w->h : w->w) - len;
		v = room > 0 ? (p - b->off) / room * (b->vert ? c->h - w->up->h : c->w - w->up->w) : 0;
		scroll_to(w->up, b->vert ? s->ox : v, b->vert ? v : s->oy);
		return 1;
	case KUP:
		bar_wake(w);
		return 1;
	}
	return 0;
}

struct kw *
k_scroll(struct kw *c)
{
	struct scrollw *s = k_new(sizeof *s);
	struct barw *b;
	int i;

	s->w.event = scroll_event;
	k_add(&s->w, c, 0);
	for (i = 1; i >= 0; i--) {
		b = k_new(sizeof *b);
		b->vert = i;
		b->w.hidden = 1;
		b->w.draw = sbar_draw;
		b->w.event = sbar_event;
		k_add(&s->w, &b->w, 0);
	}
	s->w.layout = scroll_layout;
	return &s->w;
}

/* label */

static void
label_draw(struct kw *w, cairo_t *cr)
{
	struct labelw *l = (struct labelw *)w;

	k_color(cr, w->off ? KC_DIM : KC_TEXT);
	k_text(cr, l->text, 0, l->style & KWRAP ? 0 : (w->h - w->minh) / 2, w->w, l->style);
}

static void label_free(struct kw *w) { free(((struct labelw *)w)->text); }

static void
label_size(struct labelw *l)
{
	k_textsize(l->text, l->style, 0, &l->w.minw, &l->w.minh);
	l->w.minw = l->style & KWRAP ? MIN(l->w.minw, 200) : l->w.minw + 1;
}

struct kw *
k_label(const char *text, int style)
{
	struct labelw *l = k_new(sizeof *l);

	l->text = xstrdup(text);
	l->style = style;
	l->w.draw = label_draw;
	l->w.free = label_free;
	label_size(l);
	return &l->w;
}

void
k_label_set(struct kw *w, const char *text)
{
	struct labelw *l = (struct labelw *)w;

	if (strcmp(l->text, text) == 0)
		return;
	free(l->text);
	l->text = xstrdup(text);
	k_dirty(w);
	label_size(l);
	k_relayout(w);
}

/* button */

static void
button_draw(struct kw *w, cairo_t *cr)
{
	struct buttonw *b = (struct buttonw *)w;
	int press = b->down && w->hover, y;

	if (b->symbol) {
		if (press || b->on || (w->hover && !w->off)) {
			cairo_set_source_rgba(cr, 0, 0, 0.05, press ? 0.16 : b->on ? 0.11 : 0.06);
			k_rrect(cr, 0, 0, w->w, w->h, 6);
			cairo_fill(cr);
		}
		k_color(cr, w->off ? KC_LINE : KC_TEXT);
		k_symbol(cr, b->symbol, (w->w - 16) / 2, (w->h - 16) / 2, 16);
		return;
	}
	cairo_set_source_rgba(cr, 0, 0, 0.05, w->off ? 0.03 : 0.10);
	k_rrect(cr, 1, 2, w->w - 2, w->h - 3, 6.5);
	cairo_fill(cr);
	if (b->key == 1 && w->win->active && !w->off)
		k_color(cr, KC_ACCENT);
	else
		k_color(cr, KC_BASE);
	k_rrect(cr, 1, 1, w->w - 2, w->h - 3, 6);
	cairo_fill_preserve(cr);
	if (press || b->on) {
		cairo_set_source_rgba(cr, 0, 0, 0.05, 0.12);
		cairo_fill_preserve(cr);
	}
	cairo_new_path(cr);
	k_rrect(cr, 1.5, 1.5, w->w - 3, w->h - 4, 5.5);
	cairo_set_source_rgba(cr, 0, 0, 0.05, 0.13);
	cairo_set_line_width(cr, 1);
	cairo_stroke(cr);
	if (w->focus) {
		cairo_set_source_rgba(cr, 0.23, 0.36, 1, 0.5);
		cairo_set_line_width(cr, 2);
		k_rrect(cr, 1, 1, w->w - 2, w->h - 3, 6);
		cairo_stroke(cr);
	}
	k_color(cr, w->off ? KC_DIM : b->key == 1 && w->win->active ? KC_SELTEXT : KC_TEXT);
	k_textsize(b->text, KMEDIUM, 0, NULL, &y);
	k_text(cr, b->text, 8, (w->h - 1 - y) / 2, w->w - 16, KCENTER | KMEDIUM);
}

static int
button_event(struct kw *w, struct kev *e)
{
	struct buttonw *b = (struct buttonw *)w;
	int in = e->x >= 0 && e->y >= 0 && e->x < w->w && e->y < w->h, was = b->down;

	switch (e->type) {
	case KENTER:
	case KLEAVE:
	case KFOCUS:
	case KBLUR:
		k_dirty(w);
		return 0;
	case KDOWN:
		if (e->button != 1)
			return 0;
		b->down = 1;
		k_dirty(w);
		return 1;
	case KMOVE:
		if (b->down && w->hover != in) {
			w->hover = in;
			k_dirty(w);
		}
		return 1;
	case KUP:
		b->down = 0;
		k_dirty(w);
		if (was && in && e->button == 1 && b->f)
			b->f(w);
		return 1;
	case KKEY:
		if (e->sym != XKB_KEY_space || e->mods)
			return 0;
		if (b->f)
			b->f(w);
		return 1;
	}
	return 0;
}

static void
button_free(struct kw *w)
{
	free(((struct buttonw *)w)->text);
	free(((struct buttonw *)w)->symbol);
}

static struct buttonw *
button(void (*f)(struct kw *), void *u)
{
	struct buttonw *b = k_new(sizeof *b);

	b->f = f;
	b->w.u = u;
	b->w.draw = button_draw;
	b->w.event = button_event;
	b->w.free = button_free;
	return b;
}

struct kw *
k_button(const char *text, void (*f)(struct kw *), void *u)
{
	struct buttonw *b = button(f, u);

	b->text = xstrdup(text);
	k_textsize(text, KMEDIUM, 0, &b->w.minw, NULL);
	b->w.minw = MAX(b->w.minw + 30, 76);
	b->w.minh = 27;
	return &b->w;
}

struct kw *
k_iconbutton(const char *symbol, void (*f)(struct kw *), void *u)
{
	struct buttonw *b = button(f, u);

	b->symbol = xstrdup(symbol);
	b->w.minw = 32;
	b->w.minh = 28;
	return &b->w;
}

void
k_button_on(struct kw *w, int on)
{
	((struct buttonw *)w)->on = on;
	k_dirty(w);
}

void
k_button_key(struct kw *w, int key)
{
	((struct buttonw *)w)->key = key;
	k_dirty(w);
}

/* windows: root holds the content and, over it, a sheet */

static void
root_layout(struct kw *w)
{
	struct kw *k;

	for (k = w->kids; k; k = k->next)
		place(k, w->x, w->y, w->w, w->h);
}

void
win_layout(struct kwin *win)
{
	if (win->root == NULL)
		return;
	place(win->root, 0, 0, win->w, win->h);
	surf_dirty(win->s, 0, 0, win->w, win->h);
}

void
k_content(struct kwin *win, struct kw *w)
{
	if (win->root == NULL) {
		win->root = k_new(sizeof *win->root);
		win->root->win = win;
		win->root->layout = root_layout;
	}
	if (win->root->kids)
		k_remove(win->root->kids);
	w->next = win->root->kids;
	win->root->kids = w;
	w->up = win->root;
	adopt(w, win);
	win_layout(win);
}

void
win_gone(struct kwin *win)
{
	if (win->root)
		k_remove(win->root);
	free(win);
}

static void
paint(struct kw *w, cairo_t *cr)
{
	struct kw *k;
	double x0, y0, x1, y1;

	if (w->hidden || w->w == 0 || w->h == 0)
		return;
	cairo_save(cr);
	cairo_rectangle(cr, w->x, w->y, w->w, w->h);
	cairo_clip(cr);
	cairo_clip_extents(cr, &x0, &y0, &x1, &y1);
	if (x1 > x0 && y1 > y0) {
		if (w->draw) {
			cairo_save(cr);
			cairo_translate(cr, w->x, w->y);
			w->draw(w, cr);
			cairo_restore(cr);
		}
		for (k = w->kids; k; k = k->next)
			paint(k, cr);
	}
	cairo_restore(cr);
}

void
win_draw(struct ksurf *s, cairo_t *cr)
{
	if (s->opaque) {
		k_color(cr, KC_BG);
		cairo_paint(cr);
	}
	if (s->win->root)
		paint(s->win->root, cr);
}

static struct kw *
widget_at(struct kw *w, double x, double y)
{
	struct kw *k, *hit = NULL, *in;

	if (w == NULL || w->hidden || x < w->x || y < w->y || x >= w->x + w->w || y >= w->y + w->h)
		return NULL;
	for (k = w->kids; k; k = k->next)
		if ((in = widget_at(k, x, y)))
			hit = in;
	return hit ? hit : w;
}

static void
hover(struct kw *w)
{
	struct kw *old = seat.hover;

	if (w)
		set_cursor(w->cursor);
	if (old == w)
		return;
	seat.hover = w;
	if (old) {
		old->hover = 0;
		send_ev(old, &(struct kev){ .type = KLEAVE });
	}
	if (w && seat.hover == w) {
		w->hover = 1;
		send_ev(w, &(struct kev){ .type = KENTER });
	}
}

void
win_pointer(struct kwin *win, struct kev *e)
{
	struct kw *w;

	if (seat.down && (e->type == KMOVE || e->type == KUP)) {
		w = seat.down;
		if (e->type == KUP)
			seat.down = NULL;
		send_ev(w, e);
		if (e->type == KUP && seat.s == win->s)
			hover(widget_at(win->root, e->x, e->y));
		return;
	}
	w = widget_at(win->root, e->x, e->y);
	hover(w);
	if (e->type == KUP)
		return;
	if (e->type != KDOWN) {
		bubble(w, e);
		return;
	}
	for (; w; w = w->up) {
		if (w->off)
			return;
		seat.down = w;
		if (w->canfocus && e->button == 1)
			k_focus(w);
		if (send_ev(w, e) || seat.down != w)
			return;
	}
	seat.down = NULL;
}

void
win_leave(struct kwin *win)
{
	struct kw *w = seat.down;

	seat.down = NULL;
	if (w)
		send_ev(w, &(struct kev){ .type = KUP, .x = -1, .y = -1 });
	hover(NULL);
}

static struct kw *
modal(struct kwin *win)
{
	struct kw *w = win->root ? win->root->kids : NULL;

	while (w && w->next)
		w = w->next;
	return w;
}

static struct kw *
keybutton(struct kw *w, int key)
{
	struct kw *k, *b;

	if (w == NULL || w->hidden || w->off)
		return NULL;
	if (w->draw == button_draw && ((struct buttonw *)w)->key == key)
		return w;
	for (k = w->kids; k; k = k->next)
		if ((b = keybutton(k, key)))
			return b;
	return NULL;
}

static int
focusables(struct kw *w, struct kw **v, int n)
{
	struct kw *k;

	if (w == NULL || w->hidden || w->off)
		return n;
	if (w->canfocus && n < 64)
		v[n++] = w;
	for (k = w->kids; k; k = k->next)
		n = focusables(k, v, n);
	return n;
}

void
win_key(struct kwin *win, struct kev *e)
{
	struct kw *v[64], *w;
	int i, n;

	if (win->focus && bubble(win->focus, e))
		return;
	if (win->key && win->key(win, e))
		return;
	if (e->sym == XKB_KEY_Tab || e->sym == XKB_KEY_ISO_Left_Tab) {
		if ((n = focusables(modal(win), v, 0)) == 0)
			return;
		for (i = 0; i < n && v[i] != win->focus; i++)
			;
		if (i == n)
			k_focus(v[0]);
		else
			k_focus(v[(i + (e->mods & KSHIFT ? n - 1 : 1)) % n]);
		return;
	}
	i = e->sym == XKB_KEY_Return || e->sym == XKB_KEY_KP_Enter ? 1 : e->sym == XKB_KEY_Escape ? 2 : 0;
	if (i && (w = keybutton(modal(win), i)))
		((struct buttonw *)w)->f(w);
}

void
win_active(struct kwin *win, int on)
{
	struct kw *w = win->focus;

	win->active = on;
	surf_dirty(win->s, 0, 0, win->w, win->h);
	if (on && win->s->top)
		app_front(win, 0);
	if (w && w->focus != !!on) {
		w->focus = !!on;
		send_ev(w, &(struct kev){ .type = on ? KFOCUS : KBLUR });
	}
}

static void
frames(struct kw *w, struct kev *e)
{
	struct kw *k, *next;

	for (k = w->kids; k; k = next) {
		next = k->next;
		frames(k, e);
	}
	if (w->anim) {
		w->anim = 0;
		if (w->event)
			w->event(w, e);
	}
}

void
win_frames(struct kwin *win, uint32_t t)
{
	if (win->root)
		frames(win->root, &(struct kev){ .type = KFRAME, .time = t });
}

int
win_drag(struct kwin *win, struct kev *e)
{
	struct kw *w = NULL;

	if (e->type != KDRAGLEAVE)
		for (w = widget_at(win->root, e->x, e->y); w; w = w->up)
			if (send_ev(w, e))
				break;
	if (seat.over && seat.over != w)
		send_ev(seat.over, &(struct kev){ .type = KDRAGLEAVE });
	seat.over = e->type == KDRAGOVER ? w : NULL;
	return w != NULL;
}

/* the close button of an alert with a window of its own */
void
win_cancel(struct kwin *win)
{
	struct kw *w = keybutton(modal(win), 2);

	if (w || (w = keybutton(modal(win), 1)))
		((struct buttonw *)w)->f(w);
}
