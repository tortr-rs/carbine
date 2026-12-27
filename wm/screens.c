/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* Which screen is where, from the settings: screens.main NAME, screens.order
 * NAME NAME..., left to right, screens.mirror 1, screen.NAME.mode 1920x1080@60,
 * screen.NAME.scale 1 or 2.  screen.NAME.try is a mode to be shown for a while. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "carbine.h"
#include "kit.h"

#define TRIAL	15000		/* ms; Settings asks for as long */
#define MAXSCR	16
#define MAXMODE	256

struct wl_list screens = { &screens, &screens };
struct swc_screen *screen;

static int running;		/* the first ones are placed together */
static struct wl_event_source *trial;
static char tried[128];		/* the one on trial, or that was: "NAME MODE" */
static int trying;

static const char *
conf(struct scr *s, const char *what)
{
	char key[64];

	snprintf(key, sizeof(key), "screen.%s.%s", s->swc->name, what);
	return k_conf(key);
}

struct scr *
screen_main(void)
{
	struct scr *s;

	wl_list_for_each(s, &screens, link)
		if (s->swc == screen)
			break;
	return s;
}

static void
overlap(const struct swc_rectangle *a, const struct swc_rectangle *b, int *w, int *h)
{
	*w = MIN(a->x + (int)a->width, b->x + (int)b->width) - MAX(a->x, b->x);
	*h = MIN(a->y + (int)a->height, b->y + (int)b->height) - MAX(a->y, b->y);
}

/* The one that shows most of it. */
struct swc_screen *
screen_at(struct swc_rectangle r)
{
	struct swc_screen *best = screen;
	struct scr *s;
	int w, h, most = 0;

	wl_list_for_each(s, &screens, link) {
		overlap(&r, &s->swc->geometry, &w, &h);
		if (!s->mirror && w > 0 && h > 0 && w * h > most) {
			most = w * h;
			best = s->swc;
		}
	}
	return best;
}

struct swc_screen *
pointer_screen(void)
{
	int32_t x, y;

	swc_cursor_position(&x, &y);
	return screen_at((struct swc_rectangle){ wl_fixed_to_int(x), wl_fixed_to_int(y), 1, 1 });
}

struct swc_screen *
win_screen(struct win *w)
{
	return w->zoomed || w->full ? w->on : screen_at(win_outer(w));
}

/* Left to right, with the menu bar anywhere. */
void
screens_box(int *x1, int *x2)
{
	struct scr *s;

	*x1 = *x2 = 0;
	wl_list_for_each(s, &screens, link)
		*x2 = MAX(*x2, s->swc->geometry.x + (int)s->swc->geometry.width);
}

/* a panel of 200 dots an inch or more; what is no size at all is a television */
static int
sharp(struct swc_screen *s, const struct swc_mode *m)
{
	return s->width_mm >= 100 && m->height >= 1200 &&
	    m->width * 254 / s->width_mm >= 2000;
}

static struct swc_mode
mode_of(struct scr *s)
{
	struct swc_mode v[MAXMODE], *best = &v[0];
	int i, n = MIN(swc_screen_get_modes(s->swc, v, MAXMODE), MAXMODE);
	unsigned w, h, hz;
	const char *want = NULL;
	size_t len = strlen(s->swc->name);

	for (i = 0; i < n; i++)
		if (v[i].preferred)
			best = &v[i];
	if (trying && strncmp(tried, s->swc->name, len) == 0 && tried[len] == ' ')
		want = tried + len + 1;
	if (!want)
		want = conf(s, "mode");
	if (want && sscanf(want, "%ux%u@%u", &w, &h, &hz) == 3)
		for (i = 0; i < n; i++)
			if (v[i].width == w && v[i].height == h && v[i].refresh / 1000 == hz)
				return v[i];
	return *best;
}

static struct swc_rectangle
moved(struct swc_rectangle r, const struct swc_rectangle *from, struct swc_screen *to, int top)
{
	const struct swc_rectangle *u = &to->usable_geometry;

	r.x += to->geometry.x - from->x;
	r.y += to->geometry.y - from->y;
	r.x = MAX(MIN(r.x, u->x + (int)u->width - (int)r.width), u->x);
	r.y = MAX(MIN(r.y, u->y + (int)u->height - (int)r.height), u->y + top);
	return r;
}

/* The windows go along with their screens, or to the main one. */
static void
follow(struct scr *gone)
{
	struct swc_rectangle r;
	struct win *w;
	struct scr *s;

	wl_list_for_each(w, &wins, link) {
		wl_list_for_each(s, &screens, link)
			if (s->swc == w->on)
				break;
		if (&s->link == &screens || s->mirror) {
			w->on = screen;
			if (&s->link == &screens)
				s = gone;
		} else if (memcmp(&s->was, &s->swc->geometry, sizeof(s->was)) == 0)
			continue;
		if (!s)
			continue;
		w->back = moved(w->back, &s->was, w->on, w->swc->client_decorated ? 0 : TITLE);
		if (w->zoomed || w->full) {
			win_fill(w);
			continue;
		}
		swc_window_get_geometry(w->swc, &r);
		r = moved(r, &s->was, w->on, w->bar ? TITLE : 0);
		swc_window_set_position(w->swc, r.x, r.y);
	}
}

static void
arrange(struct scr *gone)
{
	const char *names[MAXSCR];
	struct swc_placement v[MAXSCR];
	struct scr *all[MAXSCR], *s;
	struct win *w;
	int order[MAXSCR], i, n = 0, x = 0, main, mirror = k_confnum("screens.mirror", 0, 0, 1);

	spread(0);
	wl_list_for_each(w, &wins, link)
		w->on = win_screen(w);
	wl_list_for_each(s, &screens, link)
		s->was = s->swc->geometry;
	if (gone)
		wl_list_remove(&gone->link);
	wl_list_for_each(s, &screens, link)
		if (n < MAXSCR) {
			all[n] = s;
			names[n++] = s->swc->name;
		}
	if (n == 0)
		return;
	main = k_screenorder(names, n, order);
	for (i = 0; i < n; i++) {
		const char *scale = conf(s = all[order[i]], "scale");
		struct swc_placement *p = &v[i];

		p->screen = s->swc;
		p->mode = mode_of(s);
		p->scale = 1 + (scale ? *scale == '2' : sharp(s->swc, &p->mode));
		p->mirror = s->mirror = mirror && order[i] != main;
		p->x = x;
		p->y = 0;
		if (!mirror)
			x += p->mode.width / p->scale;
		else
			p->x = 0;
		if (order[i] == main) {		/* it goes first */
			struct swc_placement m = *p;

			memmove(v + 1, v, i * sizeof(*v));
			v[0] = m;
		}
	}
	screen = v[0].screen;
	swc_place_screens(v, n);
	wallpaper();
	follow(gone);
	wl_list_for_each(w, &wins, link)
		frame_scale(w, win_screen(w)->scale);
}

static void
gone(void *data)
{
	struct scr *s = data;

	arrange(s);
	wallpaper_free(s);
	free(s);
}

static void
usable_changed(void *data)
{
	win_usable(((struct scr *)data)->swc);
}

void
screen_come(struct swc_screen *swc)
{
	static const struct swc_screen_handler h = {
		.destroy = gone,
		.usable_geometry_changed = usable_changed,
	};
	struct scr *s = calloc(1, sizeof(*s));

	if (!s)
		abort();
	s->swc = swc;
	wl_list_insert(screens.prev, &s->link);
	if (!screen)
		screen = swc;
	swc_screen_set_handler(swc, &h, s);
	if (running)
		arrange(NULL);
}

static int
trial_over(void *data)
{
	trying = 0;
	arrange(NULL);
	return 0;
}

/* Read the settings.  If nobody keeps or drops a mode on trial, and Settings
 * itself may have gone, the time is up all the same.  One found at the start
 * was never kept. */
void
screens_reload(void)
{
	char now[sizeof(tried)] = "";
	const char *m;
	struct scr *s;

	wl_list_for_each(s, &screens, link)
		if ((m = conf(s, "try")))
			snprintf(now, sizeof(now), "%s %s", s->swc->name, m);
	if (strcmp(now, tried) != 0) {
		snprintf(tried, sizeof(tried), "%s", now);
		if (!trial)
			trial = wl_event_loop_add_timer(wl_display_get_event_loop(server),
			    trial_over, NULL);
		trying = *now && running && trial;
		if (trial)
			wl_event_source_timer_update(trial, trying ? TRIAL : 0);
	}
	running = 1;
	arrange(NULL);
}
