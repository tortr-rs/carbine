/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "impl.h"
#include "look.h"

struct boxw { struct kw w; int gap, pad, col, line; };
struct splitw { struct kw w; int left; struct kw *grip; };
struct scrollw { struct kw w; double ox, oy; int vw, vh, always; };
struct barw { struct kw w; int vert, press, wait; double off, pos; struct ktimer *t; };
struct labelw { struct kw w; char *text; int style; };
struct buttonw { struct kw w; char *text, *symbol; void (*f)(struct kw *); int on, key, down; struct ktimer *t; };
struct progw { struct kw w; int percent; struct ktimer *t; };

static void box_layout(struct kw *);
static void bar_draw(struct kw *, cairo_t *);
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
	clip_forget(w);
	if (w->win && w->win->focus == w)
		w->win->focus = NULL;
	if (w->win && w->win->was == w)
		w->win->was = NULL;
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
	struct scrollw *s;
	struct kw *k;

	for (k = w->up; k; k = k->up) {
		s = k->layout == scroll_layout ? (struct scrollw *)k : NULL;
		x0 = MAX(x0, k->x);
		y0 = MAX(y0, k->y);
		x1 = MIN(x1, k->x + (s ? s->vw : k->w));
		y1 = MIN(y1, k->y + (s ? s->vh : k->h));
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
	w->minh = b->col ? along : b->line ? b->line : across;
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
			place(k, w->x + at, w->y + (w->draw == bar_draw ? look.toolbarmid : w->h / 2) - h / 2, sz, h);
		}
		at += sz + b->gap;
	}
}

static int lit(struct kw *w) { return w->win->active ? LACTIVE : 0; }

static void bar_draw(struct kw *w, cairo_t *cr) { look_toolbar(cr, w->w, w->h, lit(w)); }
static void foot_draw(struct kw *w, cairo_t *cr) { look_foot(cr, w->w, w->h, lit(w)); }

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
	struct kw *w = box(0, 8, 8);

	((struct boxw *)w)->line = look.toolbar;
	w->draw = bar_draw;
	return w;
}

struct kw *
k_foot(void)
{
	struct kw *w = box(0, 8, 8);

	((struct boxw *)w)->line = look.foot;
	w->draw = foot_draw;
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
	if (!w->kids->hidden)
		look_divider(cr, w->kids->w, w->h);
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

/*
 * scroll view: the child, a bar at the right and one at the foot, each there
 * only when the child is bigger than what is left of the view
 */

static struct kw *vbar(struct kw *w) { return w->kids->next; }
static struct kw *hbar(struct kw *w) { return w->kids->next->next; }

static void
scroll_layout(struct kw *w)
{
	struct scrollw *s = (struct scrollw *)w;
	struct kw *c = w->kids;
	int i, cw, ch, v = s->always, h = 0;

	if (c == NULL || c->next == NULL)
		return;
	/* a child may change its height once it knows its width, and a bar takes room */
	for (i = 0; i < 4; i++) {
		s->vw = MAX(w->w - v * look.scroll, 0);
		s->vh = MAX(w->h - h * look.scroll, 0);
		cw = MAX(c->minw, s->vw);
		ch = MAX(c->minh, s->vh);
		s->ox = CLAMP(s->ox, 0, cw - s->vw);
		s->oy = CLAMP(s->oy, 0, ch - s->vh);
		place(c, w->x - lround(s->ox), w->y - lround(s->oy), cw, ch);
		if (ch == MAX(c->minh, s->vh) && v >= (ch > s->vh) && h >= (cw > s->vw))
			break;
		v |= c->minh > s->vh;
		h |= c->minw > s->vw;
	}
	vbar(w)->hidden = !v;
	hbar(w)->hidden = !h;
	place(vbar(w), w->x + s->vw, w->y, look.scroll, s->vh);
	place(hbar(w), w->x, w->y + s->vh, s->vw, look.scroll);
}

static void
scroll_draw(struct kw *w, cairo_t *cr)
{
	if (!vbar(w)->hidden && !hbar(w)->hidden)
		look_window(cr);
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
	if (x + ww > ox + s->vw)
		ox = x + ww - s->vw;
	if (x < ox)
		ox = x;
	if (y + h > oy + s->vh)
		oy = y + h - s->vh;
	if (y < oy)
		oy = y;
	scroll_to(k, ox, oy);
}

/* sizes of a bar: its view, all there is, its channel, the thumb in it */
static double
thumb(struct kw *w, double *view, double *all, double *at, double *len)
{
	struct barw *b = (struct barw *)w;
	struct scrollw *s = (struct scrollw *)w->up;
	double room = (b->vert ? w->h : w->w) - 2 * look.arrow - 1;

	*view = b->vert ? s->vh : s->vw;
	*all = b->vert ? w->up->kids->h : w->up->kids->w;
	*len = *all > *view && room > look.thumbmin ? MAX(room * *view / *all, look.thumbmin) : 0;
	*at = *len ? (b->vert ? s->oy : s->ox) / (*all - *view) * (room - *len) : 0;
	return room;
}

static void
sbar_draw(struct kw *w, cairo_t *cr)
{
	struct barw *b = (struct barw *)w;
	double view, all, at, len;

	thumb(w, &view, &all, &at, &len);
	look_scroll(cr, b->vert, b->vert ? w->h : w->w, at, len, b->press < 3 ? b->press : 0, lit(w));
}

/* press: an arrow, or the channel before or after the thumb until it is there */
static int
sbar_step(void *u)
{
	struct barw *b = u;
	struct scrollw *s = (struct scrollw *)b->w.up;
	double view, all, at, len, d;

	if (b->wait > 0 && b->wait--)
		return 1;
	thumb(&b->w, &view, &all, &at, &len);
	if (b->press == 3 ? b->pos >= at : b->press == 4 && b->pos < at + len)
		return 1;
	d = (b->press & 1 ? -1 : 1) * (b->press < 3 ? 20 : MAX(view - 20, 20));
	scroll_to(&s->w, s->ox + (b->vert ? 0 : d), s->oy + (b->vert ? d : 0));
	return 1;
}

static void
sbar_free(struct kw *w)
{
	struct barw *b = (struct barw *)w;

	k_untimer(b->t);
	b->t = NULL;
	b->press = 0;
}

static int
sbar_event(struct kw *w, struct kev *e)
{
	struct barw *b = (struct barw *)w;
	struct scrollw *s = (struct scrollw *)w->up;
	double view, all, at, len, room = thumb(w, &view, &all, &at, &len), v, p = b->vert ? e->y : e->x;

	switch (e->type) {
	case KDOWN:
		if (e->button != 1 || len == 0)
			return 1;
		b->off = p - at;
		b->pos = p;
		b->press = p >= room + look.arrow ? 2 : p >= room ? 1 : p < at ? 3 : p >= at + len ? 4 : 0;
		if (b->press) {
			b->wait = 0;
			sbar_step(b);
			b->wait = 5;
			b->t = k_timer(50, sbar_step, b);
		}
		k_dirty(w);
		return 1;
	case KMOVE:
		if (seat.down != w || len == 0)
			return 1;
		b->pos = p;
		if (b->press == 0) {
			v = room > len ? (p - b->off) / (room - len) * (all - view) : 0;
			scroll_to(w->up, b->vert ? s->ox : v, b->vert ? v : s->oy);
		}
		return 1;
	case KUP:
		sbar_free(w);
		k_dirty(w);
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

	s->w.draw = scroll_draw;
	s->w.event = scroll_event;
	k_add(&s->w, c, 0);
	for (i = 1; i >= 0; i--) {
		b = k_new(sizeof *b);
		b->vert = i;
		b->w.hidden = 1;
		b->w.draw = sbar_draw;
		b->w.event = sbar_event;
		b->w.free = sbar_free;
		k_add(&s->w, &b->w, 0);
	}
	s->w.layout = scroll_layout;
	return &s->w;
}

void
k_scroll_always(struct kw *w)
{
	((struct scrollw *)w)->always = 1;
	if (w->win)
		win_layout(w->win);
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

/* icon buttons side by side in a row without gaps are one piece */
static int
joins(struct kw *w)
{
	struct boxw *b = (struct boxw *)w->up;
	struct kw *k, *before = NULL, *after = NULL;
	int past = 0;

	if (w->up->layout != box_layout || b->col || b->gap)
		return 0;
	for (k = w->up->kids; k; k = k->next) {
		if (k == w)
			past = 1;
		else if (!k->hidden && !past)
			before = k;
		else if (!k->hidden && after == NULL)
			after = k;
	}
	return (before && before->draw == button_draw ? LLEFT : 0) | (after && after->draw == button_draw ? LRIGHT : 0);
}

static void
button_draw(struct kw *w, cairo_t *cr)
{
	struct buttonw *b = (struct buttonw *)w;
	int st = lit(w) | (b->down && w->hover ? LDOWN : 0) | (b->on ? LON : 0) | (w->off ? LOFF : 0) |
	    (w->focus ? LFOCUS : 0) | (b->key == 1 ? LMAIN : 0);

	if (b->symbol)
		look_tool(cr, w->w, w->h, b->symbol, st | joins(w));
	else
		look_button(cr, w->w, w->h, b->text, st, (1 - cos(k_now() % 1200 * M_PI / 600)) / 2);
}

static int
breathe(void *u)
{
	struct kw *w = u;

	if (w->win && w->win->active && !w->off)
		k_dirty(w);
	return 1;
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
	k_untimer(((struct buttonw *)w)->t);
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
	k_textsize(text, 0, 0, &b->w.minw, NULL);
	b->w.minw = MAX(b->w.minw + 2 * look.buttonpad, look.buttonmin);
	b->w.minh = look.buttonh;
	return &b->w;
}

struct kw *
k_iconbutton(const char *symbol, void (*f)(struct kw *), void *u)
{
	struct buttonw *b = button(f, u);

	b->symbol = xstrdup(symbol);
	b->w.minw = look.toolw;
	b->w.minh = look.toolh;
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
	struct buttonw *b = (struct buttonw *)w;

	b->key = key;
	k_untimer(b->t);
	b->t = key == 1 && b->text ? k_timer(60, breathe, w) : NULL;
	k_dirty(w);
}

/* progress */

static void
prog_draw(struct kw *w, cairo_t *cr)
{
	look_progress(cr, w->w, w->h, ((struct progw *)w)->percent, k_now() % 1000 / 1000.0);
}

static void prog_free(struct kw *w) { k_untimer(((struct progw *)w)->t); }

struct kw *
k_progress(void)
{
	struct progw *p = k_new(sizeof *p);

	p->w.minw = 160;
	p->w.minh = look.progress;
	p->w.draw = prog_draw;
	p->w.free = prog_free;
	p->t = k_timer(50, breathe, p);
	return &p->w;
}

void
k_progress_set(struct kw *w, int percent)
{
	((struct progw *)w)->percent = percent;
	k_dirty(w);
}

/* check box and radio button */

struct checkw { struct kw w; char *text; void (*f)(struct kw *); int on, radio, down; };

static void
check_draw(struct kw *w, cairo_t *cr)
{
	struct checkw *c = (struct checkw *)w;

	look_check(cr, w->h, c->text, c->radio, c->on, lit(w) | (c->down ? LDOWN : 0) |
	    (w->off ? LOFF : 0) | (w->focus ? LFOCUS : 0));
}

static void
check_pick(struct checkw *c)
{
	struct kw *k;

	if (c->radio) {
		if (c->on)
			return;
		for (k = c->w.up->kids; k; k = k->next)
			if (k->draw == check_draw && ((struct checkw *)k)->radio)
				k_check_set(k, 0);
	}
	k_check_set(&c->w, !c->on);
	if (c->f)
		c->f(&c->w);
}

static int
check_event(struct kw *w, struct kev *e)
{
	struct checkw *c = (struct checkw *)w;
	int in = e->x >= 0 && e->y >= 0 && e->x < w->minw && e->y < w->h;

	switch (e->type) {
	case KFOCUS:
	case KBLUR:
		k_dirty(w);
		return 0;
	case KDOWN:
		if (e->button != 1 || !in)
			return 0;
		c->down = 1;
		k_dirty(w);
		return 1;
	case KMOVE:
		return c->down;
	case KUP:
		if (!c->down)
			return 0;
		c->down = 0;
		k_dirty(w);
		if (in)
			check_pick(c);
		return 1;
	case KKEY:
		if (e->sym != XKB_KEY_space || e->mods)
			return 0;
		check_pick(c);
		return 1;
	}
	return 0;
}

static void check_free(struct kw *w) { free(((struct checkw *)w)->text); }

static struct kw *
check(int radio, const char *text, int on, void (*f)(struct kw *), void *u)
{
	struct checkw *c = k_new(sizeof *c);

	c->text = xstrdup(text);
	c->radio = radio;
	c->on = !!on;
	c->f = f;
	c->w.u = u;
	c->w.canfocus = 1;
	c->w.draw = check_draw;
	c->w.event = check_event;
	c->w.free = check_free;
	k_textsize(text, 0, 0, &c->w.minw, NULL);
	c->w.minw += look.checktext + 4;
	c->w.minh = look.checkh;
	return &c->w;
}

struct kw *k_check(const char *t, int on, void (*f)(struct kw *), void *u) { return check(0, t, on, f, u); }
struct kw *k_radio(const char *t, int on, void (*f)(struct kw *), void *u) { return check(1, t, on, f, u); }
int k_checked(struct kw *w) { return ((struct checkw *)w)->on; }

void
k_check_set(struct kw *w, int on)
{
	if (((struct checkw *)w)->on == !!on)
		return;
	((struct checkw *)w)->on = !!on;
	k_dirty(w);
}

/* slider */

struct slidew { struct kw w; int min, max, value; void (*f)(struct kw *); };

static void
slide_draw(struct kw *w, cairo_t *cr)
{
	struct slidew *s = (struct slidew *)w;

	look_hslider(cr, w->w, w->h, (double)(s->value - s->min) / MAX(s->max - s->min, 1),
	    lit(w) | (w->off ? LOFF : 0) | (w->focus ? LFOCUS : 0) | (seat.down == w ? LDOWN : 0));
}

int k_value(struct kw *w) { return ((struct slidew *)w)->value; }

void
k_slider_set(struct kw *w, int v)
{
	struct slidew *s = (struct slidew *)w;

	v = CLAMP(v, s->min, s->max);
	if (v == s->value)
		return;
	s->value = v;
	k_dirty(w);
}

static void
slide_to(struct slidew *s, int v)
{
	int was = s->value;

	k_slider_set(&s->w, v);
	if (s->value != was && s->f)
		s->f(&s->w);
}

static int
slide_event(struct kw *w, struct kev *e)
{
	struct slidew *s = (struct slidew *)w;
	int step = MAX((s->max - s->min) / 20, 1);

	switch (e->type) {
	case KFOCUS:
	case KBLUR:
		k_dirty(w);
		return 0;
	case KDOWN:
		if (e->button != 1)
			return 0;
		/* fall through */
	case KMOVE:
		if (seat.down != w)
			return 0;
		slide_to(s, s->min + lround(look_hslidervalue(e->x, w->w) * (s->max - s->min)));
		k_dirty(w);
		return 1;
	case KUP:
		k_dirty(w);
		return 1;
	case KKEY:
		if (e->sym == XKB_KEY_Left || e->sym == XKB_KEY_Down)
			slide_to(s, s->value - step);
		else if (e->sym == XKB_KEY_Right || e->sym == XKB_KEY_Up)
			slide_to(s, s->value + step);
		else if (e->sym == XKB_KEY_Home || e->sym == XKB_KEY_End)
			slide_to(s, e->sym == XKB_KEY_Home ? s->min : s->max);
		else
			return 0;
		return 1;
	}
	return 0;
}

struct kw *
k_slider(int min, int max, int value, void (*f)(struct kw *), void *u)
{
	struct slidew *s = k_new(sizeof *s);

	s->min = min;
	s->max = max;
	s->value = CLAMP(value, min, max);
	s->f = f;
	s->w.u = u;
	s->w.canfocus = 1;
	s->w.minw = 180;
	s->w.minh = look.buttonh;
	s->w.draw = slide_draw;
	s->w.event = slide_event;
	return &s->w;
}

/* popup button: a menu of which one is chosen */

struct popw { struct kw w; struct kitem *items; int chosen, open; void (*f)(struct kw *); };

static void
pop_draw(struct kw *w, cairo_t *cr)
{
	struct popw *p = (struct popw *)w;

	look_popup(cr, w->w, w->h, p->items[p->chosen].title ? p->items[p->chosen].title : "",
	    lit(w) | (p->open ? LDOWN : 0) | (w->off ? LOFF : 0) | (w->focus ? LFOCUS : 0));
}

static void
pop_picked(struct kitem *i)
{
	struct popw *p = i->u;

	k_choose(&p->w, i - p->items);
	if (p->f)
		p->f(&p->w);
}

static void
pop_closed(void *u)
{
	((struct popw *)u)->open = 0;
	k_dirty(u);
}

static int
pop_event(struct kw *w, struct kev *e)
{
	struct popw *p = (struct popw *)w;

	if (e->type == KFOCUS || e->type == KBLUR) {
		k_dirty(w);
		return 0;
	}
	if (!(e->type == KDOWN && e->button == 1) &&
	    !(e->type == KKEY && !e->mods && (e->sym == XKB_KEY_space || e->sym == XKB_KEY_Down)))
		return 0;
	k_popup(w, 4, w->h - 2, p->items, pop_closed, p);
	p->open = 1;
	k_dirty(w);
	return 1;
}

static void
pop_free(struct kw *w)
{
	struct popw *p = (struct popw *)w;
	int i;

	if (p->open)
		k_unpopup();
	for (i = 0; p->items[i].title; i++)
		free((char *)p->items[i].title);
	free(p->items);
}

int k_chosen(struct kw *w) { return ((struct popw *)w)->chosen; }

void
k_choose(struct kw *w, int n)
{
	struct popw *p = (struct popw *)w;
	int i;

	for (i = 0; p->items[i].title; i++)
		p->items[i].flags = i == n ? KTICK : 0;
	if (n < 0 || n >= i)
		return;
	p->chosen = n;
	k_dirty(w);
}

struct kw *
k_popupbutton(const char *const *items, int chosen, void (*f)(struct kw *), void *u)
{
	struct popw *p = k_new(sizeof *p);
	int i, n, tw;

	for (n = 0; items[n]; n++)
		;
	p->items = xmalloc((n + 1) * sizeof *p->items);
	p->w.minw = look.buttonmin;
	for (i = 0; i < n; i++) {
		p->items[i] = (struct kitem){ xstrdup(items[i]), NULL, pop_picked, p };
		k_textsize(items[i], 0, 0, &tw, NULL);
		p->w.minw = MAX(p->w.minw, tw + 48);
	}
	p->w.minw = MIN(p->w.minw, 340);
	p->w.minh = look.buttonh;
	p->w.canfocus = 1;
	p->w.u = u;
	p->f = f;
	p->w.draw = pop_draw;
	p->w.event = pop_event;
	p->w.free = pop_free;
	k_choose(&p->w, chosen);
	return &p->w;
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

void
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
	if (s->opaque)
		look_window(cr);
	if (s->win->root)
		paint(s->win->root, cr);
}

/* the toolbar at the top, which the title bar is one piece with */
int
win_toolbar(struct kwin *win)
{
	struct kw *w = win->root;

	while (w && w->draw != bar_draw)
		for (w = w->kids; w && w->hidden; w = w->next)
			;
	return w && w->y == 0 ? w->h : 0;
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

/* whether a finger on x, y that moves up or down, or else sideways, scrolls */
int
win_scrolls(struct kwin *win, double x, double y, int vert)
{
	struct kw *w;
	struct scrollw *s;

	for (w = widget_at(win->root, x, y); w; w = w->up) {
		if (w->event == slide_event || w->event == sbar_event || w->event == grip_event)
			return 0;
		if (w->layout == scroll_layout) {
			s = (struct scrollw *)w;
			return vert ? s->always || w->kids->h > s->vh : w->kids->w > s->vw;
		}
	}
	return 0;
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
