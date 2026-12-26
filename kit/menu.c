/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "impl.h"

#define MARGIN	30		/* the shadow */
#define PAD	5
#define ROW	24
#define LINE	11
#define SLIDER	34
#define RAD	9

struct menu {
	struct ksurf *s;
	struct kitem *items;
	int	n, sel, w, h, tick;
	struct menu *up, *sub;
};

static struct menu *root;
static struct kwin *owner;
static void (*closed)(void *);
static void *closedarg;
static int entered;		/* the button that opened it went over it */
static struct ktimer *subtimer;
static double mx;		/* pointer in the menu menu_at() found */
static struct menu *slide;	/* whose slider is held */

int menu_open(void) { return root != NULL; }

static int isline(struct kitem *i) { return strcmp(i->title, "-") == 0; }
static int usable(struct kitem *i) { return !isline(i) && !(i->flags & (KOFF | KSLIDER)); }
static int high(struct kitem *i) { return isline(i) ? LINE : i->flags & KSLIDER ? SLIDER : ROW; }

static int
keytext(cairo_t *cr, const char *k, int x, int y)
{
	static const struct { const char *pre, *s; } mods[] = {
		{ "Shift+", "⇧" }, { "Alt+", "Alt " }, { "Ctrl+", "Ctrl " }
	};
	static const struct { xkb_keysym_t sym; const char *s; } names[] = {
		{ XKB_KEY_BackSpace, "⌫" }, { XKB_KEY_Return, "↩" }, { XKB_KEY_Left, "←" },
		{ XKB_KEY_Right, "→" }, { XKB_KEY_Up, "↑" }, { XKB_KEY_Down, "↓" }, { XKB_KEY_space, "Space" }
	};
	char s[64] = "", u[8];
	xkb_keysym_t sym;
	size_t i;
	int w;

	for (i = 0; i < nitems(mods); i++)
		if (strncmp(k, mods[i].pre, strlen(mods[i].pre)) == 0) {
			strlcat(s, mods[i].s, sizeof s);
			k += strlen(mods[i].pre);
		}
	sym = xkb_keysym_from_name(k, XKB_KEYSYM_CASE_INSENSITIVE);
	for (i = 0; i < nitems(names) && names[i].sym != sym; i++)
		;
	if (i < nitems(names))
		strlcat(s, names[i].s, sizeof s);
	else if (xkb_keysym_to_utf8(xkb_keysym_to_upper(sym), u, sizeof u) > 1 && (unsigned char)u[0] > ' ')
		strlcat(s, u, sizeof s);
	else
		strlcat(s, k, sizeof s);
	k_textsize(s, 0, 0, &w, NULL);
	if (cr) {
		k_symbol(cr, "super", x - w - 16, y + 2, 13);
		k_text(cr, s, x - w, y, 0, 0);
	}
	return w + 16;
}

static int
rowy(struct menu *m, int n)
{
	int i, y = PAD;

	for (i = 0; i < n; i++)
		y += high(&m->items[i]);
	return y;
}

static void
draw_slider(cairo_t *cr, struct kitem *it, int y, int w)
{
	double x = 34, len = w - 34 - 20, at = x + len * CLAMP(*(int *)it->u, 0, 100) / 100;

	k_color(cr, KC_DIM);
	k_symbol(cr, it->title, 11, y + 9, 16);
	cairo_set_source_rgba(cr, 0, 0, 0.05, 0.14);
	k_rrect(cr, x, y + 15, len, 4, 2);
	cairo_fill(cr);
	k_color(cr, KC_ACCENT);
	k_rrect(cr, x, y + 15, at - x, 4, 2);
	cairo_fill(cr);
	k_shadow(cr, at - 8, y + 9, 16, 16, 8, 4, 0.3);
	k_color(cr, KC_BASE);
	cairo_arc(cr, at, y + 17, 8, 0, 7);
	cairo_fill(cr);
}

static void
menu_draw(struct ksurf *s, cairo_t *cr)
{
	struct menu *m = s->u;
	struct kitem *it;
	int i, y, on;

	cairo_translate(cr, MARGIN, MARGIN);
	k_shadow(cr, 0, 0, m->w, m->h, RAD, 24, 0.30);
	cairo_set_source_rgba(cr, 0.975, 0.975, 0.98, 0.97);
	k_rrect(cr, 0, 0, m->w, m->h, RAD);
	cairo_fill(cr);
	cairo_set_source_rgba(cr, 0, 0, 0.05, 0.16);
	cairo_set_line_width(cr, 1);
	k_rrect(cr, 0.5, 0.5, m->w - 1, m->h - 1, RAD - 0.5);
	cairo_stroke(cr);
	for (i = 0, y = PAD; i < m->n; y += high(&m->items[i]), i++) {
		it = &m->items[i];
		if (isline(it)) {
			cairo_set_source_rgba(cr, 0, 0, 0.05, 0.11);
			cairo_rectangle(cr, 13, y + LINE / 2, m->w - 26, 1);
			cairo_fill(cr);
			continue;
		}
		if (it->flags & KSLIDER) {
			draw_slider(cr, it, y, m->w);
			continue;
		}
		on = i == m->sel && usable(it);
		if (on) {
			k_color(cr, KC_SEL);
			k_rrect(cr, PAD, y, m->w - 2 * PAD, ROW, 5);
			cairo_fill(cr);
		}
		k_color(cr, on ? KC_SELTEXT : KC_TEXT);
		if (!usable(it))
			cairo_set_source_rgba(cr, 0.13, 0.14, 0.16, it->f || it->sub ? 0.32 : 0.7);
		if (it->flags & KTICK)
			k_symbol(cr, "tick", 11, y + 6, 12);
		k_text(cr, it->title, m->tick ? 28 : 15, y + 3, 0, 0);
		if (it->sub)
			k_symbol(cr, "right", m->w - 22, y + 6, 12);
		else if (it->key && it->key[0]) {
			if (!on && usable(it))
				cairo_set_source_rgba(cr, 0.13, 0.14, 0.16, 0.55);
			keytext(cr, it->key, m->w - 14, y + 3);
		}
	}
}

static void
item_dirty(struct menu *m, int i)
{
	if (i >= 0)
		surf_dirty(m->s, MARGIN, MARGIN + rowy(m, i), m->w, high(&m->items[i]));
}

static void
drop(struct menu *m)
{
	if (m == NULL)
		return;
	drop(m->sub);
	if (m->up)
		m->up->sub = NULL;
	surf_free(m->s);
	free(m);
}

void
k_unpopup(void)
{
	struct menu *m = root;
	void (*f)(void *) = closed;

	if (m == NULL)
		return;
	k_untimer(subtimer);
	subtimer = NULL;
	root = NULL;
	slide = NULL;
	closed = NULL;
	drop(m);
	if (f)
		f(closedarg);
}

static void menu_gone(struct ksurf *s) { k_unpopup(); }

static struct menu *
menu_new(struct ksurf *up, struct kitem *items, int x, int y, int aw, uint32_t gravity)
{
	struct menu *m = xmalloc(sizeof *m);
	struct kitem *i;
	int w, kw = 0;

	m->items = items;
	m->sel = -1;
	for (i = items; i->title; i++) {
		m->n++;
		if (i->flags & KTICK)
			m->tick = 1;
		if (i->flags & KSLIDER)
			m->w = MAX(m->w, 180);
		if (isline(i))
			continue;
		k_textsize(i->title, 0, 0, &w, NULL);
		m->w = MAX(m->w, w);
		if (i->key && i->key[0])
			kw = MAX(kw, keytext(NULL, i->key, 0, 0) + 24);
		if (i->sub)
			kw = MAX(kw, 14);
	}
	m->w += (m->tick ? 28 : 15) + kw + 24;
	m->w = MAX(m->w, 120);
	m->h = rowy(m, m->n) + PAD;
	m->s = surf_popup(up, x, y, m->w, m->h, MARGIN, aw, 1, gravity, menu_draw);
	m->s->u = m;
	m->s->gone = menu_gone;
	return m;
}

void
k_popup(struct kw *w, int x, int y, struct kitem *items, void (*done)(void *), void *u)
{
	struct ksurf *s = w->win->s;

	k_unpopup();
	if (items == NULL || items[0].title == NULL)
		return;
	owner = w->win;
	root = menu_new(s, items, w->x + x, w->y + y, 0, s->bottom ?
	    XDG_POSITIONER_GRAVITY_TOP_RIGHT : XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
	closed = done;
	closedarg = u;
	entered = 0;
}

static struct menu *
last(void)
{
	struct menu *m = root;

	while (m && m->sub)
		m = m->sub;
	return m;
}

static void
open_sub(struct menu *m)
{
	struct kitem *i = m->sel >= 0 ? &m->items[m->sel] : NULL;

	drop(m->sub);
	if (i && i->sub && i->sub[0].title && usable(i)) {
		m->sub = menu_new(m->s, i->sub, 0, rowy(m, m->sel) - PAD, m->w - 3,
		    XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
		m->sub->up = m;
	}
}

static int
sub_later(void *u)
{
	subtimer = NULL;
	open_sub(u);
	return 0;
}

static void
choose(struct kitem *i)
{
	k_unpopup();
	if (i->f)
		i->f(i);
}

static void
point(struct menu *m, int sel)
{
	if (m->sel == sel)
		return;
	item_dirty(m, m->sel);
	item_dirty(m, sel);
	m->sel = sel;
	k_untimer(subtimer);
	subtimer = m->sub || (sel >= 0 && m->items[sel].sub) ? k_timer(m->sub ? 180 : 90, sub_later, m) : NULL;
}

/* where the pointer is no matter which surface it is told on: a held button keeps it on the first */
static struct menu *
menu_at(struct ksurf *s, double x, double y, int *row)
{
	struct menu *m;
	struct ksurf *p;
	int gx, gy, i, ry;

	for (p = s; p->parent; p = p->parent) {
		x += p->x;
		y += p->y;
	}
	x -= s->margin;
	y -= s->margin;
	for (m = last(); m; m = m->up) {
		gx = gy = 0;
		for (p = m->s; p->parent; p = p->parent) {
			gx += p->x;
			gy += p->y;
		}
		if (x < gx || y < gy || x >= gx + m->w || y >= gy + m->h)
			continue;
		*row = -1;
		mx = x - gx;
		for (i = 0; i < m->n; i++) {
			ry = gy + rowy(m, i);
			if (y >= ry && y < ry + high(&m->items[i]) &&
			    (usable(&m->items[i]) || m->items[i].flags & KSLIDER))
				*row = i;
		}
		return m;
	}
	return NULL;
}

static void
set_slider(struct menu *m, int row)
{
	struct kitem *it = &m->items[row];
	int v = lround((mx - 34) * 100 / (m->w - 54));

	v = CLAMP(v, 0, 100);
	if (v == *(int *)it->u)
		return;
	*(int *)it->u = v;
	item_dirty(m, row);
	if (it->f)
		it->f(it);
}

void
menu_pointer(struct ksurf *s, struct kev *e)
{
	struct menu *m, *was;
	int row = -1;

	if (e->type == KLEAVE) {
		m = last();
		if (s == m->s)
			point(m, -1);
		return;
	}
	m = menu_at(s, e->x, e->y, &row);
	if (slide && e->type != KDOWN) {
		if (e->type == KUP)
			slide = NULL;
		else if (m == slide && row >= 0 && m->items[row].flags & KSLIDER)
			set_slider(m, row);
		return;
	}
	switch (e->type) {
	case KMOVE:
		if (m) {
			entered = 1;
			point(m, row);
			for (; m->up; m = m->up)
				if (m->up->sel < 0 || m->up->items[m->up->sel].sub != m->items) {
					k_untimer(subtimer);
					subtimer = NULL;
					for (row = 0; m->up->items[row].sub != m->items; row++)
						;
					item_dirty(m->up, m->up->sel);
					item_dirty(m->up, m->up->sel = row);
				}
			return;
		}
		if ((m = last())->up == NULL || entered)
			point(m, -1);
		if (s->win && s->layer)
			win_pointer(s->win, e);
		return;
	case KDOWN:
		if (m && row >= 0 && m->items[row].flags & KSLIDER) {
			slide = m;
			set_slider(m, row);
		}
		if (m)
			return;
		was = root;
		if (s->win && s->layer)
			win_pointer(s->win, e);
		if (root == was)
			k_unpopup();
		return;
	case KUP:
		seat.down = NULL;
		if (m && row >= 0) {
			if (m->items[row].sub)
				open_sub(m);
			else if (usable(&m->items[row]))
				choose(&m->items[row]);
		} else if (m == NULL && entered)
			k_unpopup();
		return;
	}
}

static void
step(struct menu *m, int dir)
{
	int i = m->sel, n;

	for (n = 0; n < m->n; n++) {
		i = i < 0 ? (dir > 0 ? 0 : m->n - 1) : (i + dir + m->n) % m->n;
		if (usable(&m->items[i]))
			break;
	}
	item_dirty(m, m->sel);
	item_dirty(m, m->sel = i);
}

void
menu_key(struct kev *e)
{
	struct menu *m = last();
	struct kitem *it = m->sel >= 0 ? &m->items[m->sel] : NULL;
	int i, n;

	switch (e->sym) {
	case XKB_KEY_Down:
		step(m, 1);
		return;
	case XKB_KEY_Up:
		step(m, -1);
		return;
	case XKB_KEY_Escape:
		k_unpopup();
		return;
	case XKB_KEY_Left:
		if (m->up) {
			drop(m);
			return;
		}
		break;
	case XKB_KEY_Right:
	case XKB_KEY_Return:
	case XKB_KEY_KP_Enter:
	case XKB_KEY_space:
		if (it && it->sub && usable(it)) {
			open_sub(m);
			if (m->sub)
				step(m->sub, 1);
			return;
		}
		if (e->sym == XKB_KEY_Right)
			break;
		if (it && usable(it))
			choose(it);
		return;
	default:
		for (n = 1; e->text[0] && n <= m->n; n++) {
			i = (MAX(m->sel, -1) + n) % m->n;
			if (usable(&m->items[i]) &&
			    strncasecmp(m->items[i].title, e->text, strlen(e->text)) == 0) {
				item_dirty(m, m->sel);
				item_dirty(m, m->sel = i);
				break;
			}
		}
		return;
	}
	if (owner->key)
		owner->key(owner, e);
}
