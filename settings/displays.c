/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * Displays: written here, by the names of the screens, and carried out by
 * wm/screens.c.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "settings.h"

enum { MAXSCR = 16, MAXMODE = 64, PICH = 120, TRIAL = 15000 };

static struct kscreen *scr[MAXSCR];	/* left to right */
static int nscr, mainscr, cur;
static char chosen[32];
static struct { int w, h; } sizes[MAXMODE];
static int rates[MAXMODE], nsizes, nrates;
static int changed, bright;
static struct kw *brightness;		/* or NULL */
static char asking[32];			/* the screen with a mode on trial */
static struct ktimer *trial;

static void
conf(char *key, size_t n, const char *name, const char *what)
{
	snprintf(key, n, "screen.%s.%s", name, what);
}

static void screens_changed(void) { changed = 1; }

static void
look(void)
{
	int now;

	if (changed)
		reshow();
	else if (brightness && (now = k_brightness()) >= 0 && now != bright)
		k_slider_set(brightness, bright = now);	/* the keys, or the bar */
}

static void
read_screens(void)
{
	const char *names[MAXSCR];
	struct kscreen *all[MAXSCR], *s;
	int order[MAXSCR], i, m;

	nscr = cur = 0;
	for (s = k_screens; s && nscr < MAXSCR; s = s->next)
		if (*s->name) {
			names[nscr] = s->name;
			all[nscr++] = s;
		}
	if (!nscr)
		return;
	m = k_screenorder(names, nscr, order);
	if (!*chosen)
		snprintf(chosen, sizeof chosen, "%s", *k_output(win) ? k_output(win) : names[m]);
	for (i = 0; i < nscr; i++) {
		scr[i] = all[order[i]];
		if (order[i] == m)
			mainscr = i;
		if (strcmp(scr[i]->name, chosen) == 0)
			cur = i;
	}
}

static struct kmode *
mode_now(struct kscreen *s)
{
	int i;

	for (i = 0; i < s->nmodes; i++)
		if (s->modes[i].now)
			return &s->modes[i];
	return NULL;
}

static const char *
called(struct kscreen *s)
{
	return k_screenbuiltin(s->name) ? "Built-in display" : s->name;
}

/* a mode on trial */

static void
answer(int n, void *u)
{
	char key[64], try[64], mode[64];
	const char *v;

	k_untimer(trial);
	trial = NULL;
	conf(try, sizeof try, asking, "try");
	conf(key, sizeof key, asking, "mode");
	asking[0] = 0;
	if (n == 0 && (v = k_conf(try))) {
		snprintf(mode, sizeof mode, "%s", v);
		if (k_confset(key, mode) < 0)
			tell("The resolution could not be saved", "It goes back to what it was.");
	}
	set(try, NULL);
	changed = 1;
}

static int
time_up(void *u)
{
	trial = NULL;
	if (win)
		k_unsheet(win);
	answer(1, NULL);
	return 0;
}

static void
try_mode(int w, int h, int hz)
{
	static const char *const b[] = { "Keep", "Go Back", NULL };
	char key[64], v[48];

	snprintf(v, sizeof v, "%dx%d@%d", w, h, hz);
	snprintf(asking, sizeof asking, "%s", chosen);
	conf(key, sizeof key, asking, "try");
	set(key, v);
	k_alert(win, "Keep this resolution?",
	    "Without an answer the display goes back to what it was in 15 seconds.", b, answer, NULL);
	trial = k_timer(TRIAL, time_up, NULL);
}

/* of a size the rate it has now, or the best */
static void
size_set(struct kw *w)
{
	struct kmode *now = mode_now(scr[cur]), *m;
	int i, x = sizes[k_chosen(w)].w, y = sizes[k_chosen(w)].h, hz = 0;

	for (i = 0; i < scr[cur]->nmodes; i++) {
		m = &scr[cur]->modes[i];
		if (m->w != x || m->h != y)
			continue;
		if (now && m->hz / 1000 == now->hz / 1000) {
			hz = m->hz / 1000;
			break;
		}
		if (m->hz / 1000 > hz)
			hz = m->hz / 1000;
	}
	if (!now || now->w != x || now->h != y)
		try_mode(x, y, hz);
}

static void
rate_set(struct kw *w)
{
	struct kmode *now = mode_now(scr[cur]);

	if (rates[k_chosen(w)] != now->hz / 1000)
		try_mode(now->w, now->h, rates[k_chosen(w)]);
}

static void
modes(struct kw *col)
{
	static char text[MAXMODE][32];
	const char *items[MAXMODE + 1];
	struct kscreen *s = scr[cur];
	struct kmode *now = mode_now(s), *m;
	int i, j, at = 0;

	nsizes = nrates = 0;
	for (i = 0; i < s->nmodes; i++) {
		m = &s->modes[i];
		for (j = 0; j < nsizes && (sizes[j].w != m->w || sizes[j].h != m->h); j++)
			;
		if (j == nsizes && nsizes < MAXMODE) {
			sizes[j].w = m->w;
			sizes[j].h = m->h;
			if (m == now || (now && now->w == m->w && now->h == m->h))
				at = j;
			snprintf(text[j], sizeof *text, "%d × %d", m->w, m->h);
			items[nsizes++] = text[j];
		}
	}
	if (!now)
		return;
	items[nsizes] = NULL;
	k_add(col, labelled("Resolution:", k_popupbutton(items, at, size_set, NULL)), 0);
	for (i = 0; i < s->nmodes; i++) {
		m = &s->modes[i];
		if (m->w != now->w || m->h != now->h)
			continue;
		for (j = 0; j < nrates && rates[j] != m->hz / 1000; j++)
			;
		if (j == nrates && nrates < MAXMODE) {
			if (m->hz / 1000 == now->hz / 1000)
				at = j;
			rates[j] = m->hz / 1000;
			snprintf(text[j], sizeof *text, "%.4g Hz", m->hz / 1000.);
			items[nrates++] = text[j];
		}
	}
	items[nrates] = NULL;
	if (nrates > 1)
		k_add(col, labelled("Refresh rate:", k_popupbutton(items, at, rate_set, NULL)), 0);
}

/* where they stand: click one to choose it, drag it to its place */

struct place { double x, y, w, h; };
static int dragged;			/* px */

static void
place(struct kw *w, int i, struct place *b)
{
	struct kmode *m;
	int j, sum = 0, high = 1, x = 0, sw, sh;
	double k;

	for (j = 0; j < nscr; j++)
		if ((m = mode_now(scr[j]))) {
			if (j == i)
				x = sum;
			sum += m->w / scr[j]->scale;
			high = MAX(high, m->h / scr[j]->scale);
		}
	k = fmin((w->w - 40.) / MAX(sum, 1), (PICH - 20.) / high);
	m = mode_now(scr[i]);
	sw = m ? m->w / scr[i]->scale : 0;
	sh = m ? m->h / scr[i]->scale : 0;
	b->x = (w->w - sum * k) / 2 + x * k + (i == cur ? dragged : 0);
	b->y = (PICH - high * k) / 2;
	b->w = sw * k - 2;
	b->h = sh * k;
}

static void
places_draw(struct kw *w, cairo_t *cr)
{
	struct place b;
	int i, n;

	cairo_set_source_rgba(cr, 0, 0, 0, .06);
	k_rrect(cr, .5, .5, w->w - 1, w->h - 1, 5);
	cairo_fill(cr);
	for (n = 0; n <= nscr; n++) {		/* the chosen one last */
		i = n == nscr ? cur : n;
		if (n == cur)
			continue;
		place(w, i, &b);
		cairo_set_source_rgb(cr, .42, .56, .78);
		cairo_rectangle(cr, b.x, b.y, b.w, b.h);
		cairo_fill(cr);
		if (i == mainscr) {
			cairo_set_source_rgb(cr, 1, 1, 1);
			cairo_rectangle(cr, b.x, b.y, b.w, 6);
			cairo_fill(cr);
		}
		if (i == cur)
			k_color(cr, w->focus ? KC_ACCENT : KC_TEXT);
		else
			cairo_set_source_rgba(cr, 0, 0, 0, .4);
		cairo_set_line_width(cr, i == cur ? 2 : 1);
		cairo_rectangle(cr, b.x + .5, b.y + .5, b.w - 1, b.h - 1);
		cairo_stroke(cr);
		cairo_set_source_rgb(cr, 1, 1, 1);
		k_text(cr, called(scr[i]), b.x + 4, b.y + b.h / 2 - 8, b.w - 8, KSMALL | KCENTER);
	}
}

/* those that are not there now keep their place at the end */
static void
order_set(void)
{
	char v[1024] = "";
	const char *p = k_conf("screens.order");
	int i, n;
	size_t len = 0;

	for (i = 0; i < nscr; i++)
		len += snprintf(v + len, sizeof v - len, "%s%s", i ? " " : "", scr[i]->name);
	for (; p && *p; p += n, p += strspn(p, " ")) {
		n = strcspn(p, " ");
		for (i = 0; i < nscr; i++)
			if ((int)strlen(scr[i]->name) == n && strncmp(scr[i]->name, p, n) == 0)
				break;
		if (i == nscr && n && len + n + 2 < sizeof v)
			len += snprintf(v + len, sizeof v - len, " %.*s", n, p);
	}
	set("screens.order", v);
}

static void
choose(int i)
{
	snprintf(chosen, sizeof chosen, "%s", scr[i]->name);
	changed = 1;
}

/* the chosen one goes where its middle is */
static void
drop(struct kw *w)
{
	struct kscreen *s = scr[cur];
	struct place me, b;
	int i, to = 0;

	place(w, cur, &me);
	for (i = 0; i < nscr; i++) {
		if (i == cur)
			continue;
		place(w, i, &b);
		to += b.x + b.w / 2 < me.x + me.w / 2;
	}
	dragged = 0;
	if (to == cur)
		return;
	memmove(scr + cur, scr + cur + 1, (nscr - cur - 1) * sizeof *scr);
	memmove(scr + to + 1, scr + to, (nscr - to - 1) * sizeof *scr);
	scr[to] = s;
	order_set();
	changed = 1;
}

static int
places_event(struct kw *w, struct kev *e)
{
	static int from, held;
	struct place b;
	int i;

	switch (e->type) {
	case KFOCUS:
	case KBLUR:
		k_dirty(w);
		return 0;
	case KDOWN:
		for (i = 0; i < nscr; i++) {
			place(w, i, &b);
			if (e->button == 1 && e->x >= b.x && e->x < b.x + b.w &&
			    e->y >= b.y && e->y < b.y + b.h) {
				if (i != cur)
					choose(cur = i);
				from = e->x;
				held = 1;
				k_focus(w);
				k_dirty(w);
				changed = 0;	/* it is made again when let go */
				return 1;
			}
		}
		return 0;
	case KMOVE:
		if (held) {
			dragged = e->x - from;
			k_dirty(w);
		}
		return held;
	case KUP:
		held = 0;
		drop(w);
		changed = 1;
		k_dirty(w);
		return 1;
	case KKEY:
		if (e->mods || (e->sym != XKB_KEY_Left && e->sym != XKB_KEY_Right))
			return 0;
		i = cur + (e->sym == XKB_KEY_Left ? -1 : 1);
		if (i >= 0 && i < nscr)
			choose(i);
		return 1;
	}
	return 0;
}

/* the rest */

static void
scale_set(struct kw *w)
{
	char key[64];

	conf(key, sizeof key, chosen, "scale");
	setnum(key, k_chosen(w) + 1);
}

static void
main_set(struct kw *w)
{
	k_off(w, 1);			/* another one is made it there */
	set("screens.main", chosen);
	changed = 1;
}

static void
mirror_set(struct kw *w)
{
	setnum("screens.mirror", k_checked(w));
	changed = 1;
}

static void bright_set(struct kw *w) { k_brightness_set(bright = k_value(w)); }

struct kw *
displays_pane(void)
{
	static const char *const scales[] = { "Normal", "Double, for a sharp panel", NULL };
	struct kw *col = k_col(10, 20), *w;
	int i, mirror = k_confnum("screens.mirror", 0, 0, 1);
	char s[64];

	read_screens();
	changed = 0;
	k_screenschanged = screens_changed;
	refresh(100, look);
	if (nscr) {
		snprintf(chosen, sizeof chosen, "%s", scr[cur]->name);
		for (i = 0; i < nscr && !*asking; i++) {	/* left by one of us that died */
			conf(s, sizeof s, scr[i]->name, "try");
			if (k_conf(s))
				set(s, NULL);
		}
		if (nscr > 1) {
			w = k_new(sizeof *w);
			w->minh = PICH;
			w->canfocus = 1;
			w->draw = places_draw;
			w->event = places_event;
			k_add(col, w, 0);
		}
		k_add(col, labelled("Display:", k_label(called(scr[cur]), KBOLD)), 0);
		modes(col);
		k_add(col, labelled("Size of everything:", k_popupbutton(scales, scr[cur]->scale > 1,
		    scale_set, NULL)), 0);
		if (nscr > 1) {
			w = k_check("Menu bar and dock on this display", cur == mainscr, main_set, NULL);
			k_off(w, cur == mainscr);
			k_add(col, labelled("", w), 0);
			k_add(col, labelled("", k_check("The same picture on all displays", mirror,
			    mirror_set, NULL)), 0);
		}
	}
	brightness = NULL;
	if ((bright = k_brightness()) >= 0) {
		brightness = k_slider(5, 100, bright, bright_set, NULL);
		k_add(col, labelled("Brightness:", brightness), 0);
	}
	return col;
}
