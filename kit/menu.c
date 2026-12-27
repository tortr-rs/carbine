/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "impl.h"
#include "look.h"


struct menu {
	struct ksurf *s;
	struct kitem *items;
	int	n, sel, w, h, keyw;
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
static int high(struct kitem *i) { return isline(i) ? look.menuline : i->flags & KSLIDER ? look.menuslider : look.menurow; }

/* keys stand in one column that starts at x, what is held down before it; tells both widths */
static void
keytext(cairo_t *cr, const char *k, int x, int y, int *pre, int *key)
{
	static const struct { const char *pre, *s; } mods[] = {
		{ "Shift+", "⇧" }, { "Alt+", "Alt " }, { "Ctrl+", "Ctrl " }
	};
	static const struct { xkb_keysym_t sym; const char *s; } names[] = {
		{ XKB_KEY_BackSpace, "⌫" }, { XKB_KEY_Return, "↩" }, { XKB_KEY_Left, "←" },
		{ XKB_KEY_Right, "→" }, { XKB_KEY_Up, "↑" }, { XKB_KEY_Down, "↓" }, { XKB_KEY_space, "Space" }
	};
	char m[64] = "", u[8];
	const char *s = u;
	xkb_keysym_t sym;
	size_t i;

	for (i = 0; i < nitems(mods); i++)
		if (strncmp(k, mods[i].pre, strlen(mods[i].pre)) == 0) {
			strlcat(m, mods[i].s, sizeof m);
			k += strlen(mods[i].pre);
		}
	sym = xkb_keysym_from_name(k, XKB_KEYSYM_CASE_INSENSITIVE);
	for (i = 0; i < nitems(names) && names[i].sym != sym; i++)
		;
	if (i < nitems(names))
		s = names[i].s;
	else if (xkb_keysym_to_utf8(xkb_keysym_to_upper(sym), u, sizeof u) <= 1 || (unsigned char)u[0] <= ' ')
		s = k;
	k_textsize(s, look.menutext, 0, key, NULL);
	k_textsize(m, look.menutext, 0, pre, NULL);
	*pre += 16;
	if (cr) {
		k_text(cr, m, x - *pre, y, 0, look.menutext);
		k_symbol(cr, "super", x - 15, y + 2, 13);
		k_text(cr, s, x, y, 0, look.menutext);
	}
}

static int
rowy(struct menu *m, int n)
{
	int i, y = look.menupad;

	for (i = 0; i < n; i++)
		y += high(&m->items[i]);
	return y;
}


static void
menu_draw(struct ksurf *s, cairo_t *cr)
{
	struct menu *m = s->u;
	struct ksurf *from = root ? root->s->parent : s->parent;
	struct kitem *it;
	int i, y, ty, h, on, st, dark = from->bottom ? LDARK : 0;

	cairo_translate(cr, look.menushadow, look.menushadow);
	look_menu(cr, m->w, m->h, s->parent == from && from->layer && !dark, dark);
	k_textsize("X", look.menutext, 0, NULL, &h);
	for (i = 0, y = look.menupad; i < m->n; y += high(&m->items[i]), i++) {
		it = &m->items[i];
		if (isline(it)) {
			look_menuline(cr, y, m->w, dark);
			continue;
		}
		if (it->flags & KSLIDER) {
			look_slider(cr, it->title, y, m->w, CLAMP(*(int *)it->u, 0, 100));
			continue;
		}
		on = i == m->sel && usable(it);
		st = dark | (on ? LON : 0) | (usable(it) ? 0 : LOFF);
		if (on)
			look_menurow(cr, y, m->w);
		look_menuink(cr, it->f == NULL && it->sub == NULL, st);
		ty = y + (look.menurow - h) / 2;
		if (it->flags & KTICK)
			k_symbol(cr, "tick", 5, y + 4, 12);
		k_text(cr, it->title, look.menuin, ty, 0, look.menutext);
		if (it->sub)
			look_menuarrow(cr, m->w, y, st);
		else if (it->key && it->key[0])
			keytext(cr, it->key, m->w - look.menuend - m->keyw, ty, &(int){0}, &(int){0});
		for (int n = 0; n < 2; n++)
			if (it->mark[n])
				k_symbol(cr, it->mark[n], m->w - look.menuend - 34 + 18 * n, y + 2, 16);
	}
}

static void
item_dirty(struct menu *m, int i)
{
	if (i >= 0)
		surf_dirty(m->s, look.menushadow, look.menushadow + rowy(m, i), m->w, high(&m->items[i]));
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

int k_popup_sliding(void) { return slide != NULL; }

void
k_popup_dirty(void)
{
	struct menu *m;

	for (m = root; m; m = m->sub)
		surf_dirty(m->s, look.menushadow, look.menushadow, m->w, m->h);
}

static void menu_gone(struct ksurf *s) { k_unpopup(); }

static struct menu *
menu_new(struct ksurf *up, struct kitem *items, int x, int y, int aw, uint32_t gravity)
{
	struct menu *m = xmalloc(sizeof *m);
	struct kitem *i;
	int w, pre, key, before = 0;

	m->items = items;
	m->sel = -1;
	for (i = items; i->title; i++) {
		m->n++;
		if (i->flags & KSLIDER)
			m->w = MAX(m->w, 180);
		if (isline(i))
			continue;
		k_textsize(i->title, look.menutext, 0, &w, NULL);
		m->w = MAX(m->w, w);
		pre = key = 0;
		if (i->key && i->key[0])
			keytext(NULL, i->key, 0, 0, &pre, &key);
		else if (i->sub)
			key = 12;
		if (i->mark[0] || i->mark[1])
			key = 34;
		m->keyw = MAX(m->keyw, key);
		before = MAX(before, pre);
	}
	m->w += look.menuin + (m->keyw ? 20 + before + m->keyw : 0) + look.menuend;
	m->w = MAX(m->w, 120);
	m->h = rowy(m, m->n) + look.menupad;
	m->s = surf_popup(up, x, y, m->w, m->h, look.menushadow, aw, 1, gravity, menu_draw);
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
		m->sub = menu_new(m->s, i->sub, 0, rowy(m, m->sel) - look.menupad, m->w,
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
	int v = lround(look_slidervalue(mx, m->w));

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
