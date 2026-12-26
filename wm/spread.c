/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* Windows in motion, and all of them side by side. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "carbine.h"

#define LENGTH 220			/* ms */
#define GAP 36

int spreading;
static struct win *over;

static double
mix(double a, double b, double t)
{
	return a + (b - a) * t;
}

static void
show(struct win *w, uint32_t now)
{
	struct anim *a = &w->anim;
	double t = MIN((double)(now - a->start) / LENGTH, 1);

	t = 1 - pow(1 - t, 3);
	a->now.x = lround(mix(a->from.x, a->to.x, t));
	a->now.y = lround(mix(a->from.y, a->to.y, t));
	a->now.width = MAX(lround(mix(a->from.width, a->to.width, t)), 1);
	a->now.height = MAX(lround(mix(a->from.height, a->to.height, t)), 1);
	a->alpha = lround(mix(a->afrom, a->ato, t));
	swc_window_set_box(w->swc, &a->now, a->alpha);
}

static uint32_t
now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void
animate(struct win *w, struct swc_rectangle from, struct swc_rectangle to,
    int afrom, int ato, void (*done)(struct win *))
{
	w->anim = (struct anim){ .on = 1, .from = from, .to = to, .afrom = afrom,
	    .ato = ato, .start = now_ms(), .done = done };
	show(w, w->anim.start);
}

/* After every frame. */
void
frame(uint32_t time)
{
	uint32_t now = now_ms();
	void (*done)(struct win *);
	struct win *w;

	wl_list_for_each(w, &wins, link) {
		if (!w->anim.on)
			continue;
		if (now - w->anim.start < LENGTH) {
			show(w, now);
			continue;
		}
		w->anim.on = 0;
		if (spreading && win_shown(w)) {
			swc_window_set_box(w->swc, &w->slot, 255);
			continue;
		}
		if ((done = w->anim.done))
			done(w);
		swc_window_set_box(w->swc, NULL, 255);
	}
}

static int
by_y(const void *a, const void *b)
{
	struct swc_rectangle p = win_outer(*(struct win **)a),
	    q = win_outer(*(struct win **)b);

	return (p.y + (int)p.height / 2) - (q.y + (int)q.height / 2);
}

static int
by_x(const void *a, const void *b)
{
	struct swc_rectangle p = win_outer(*(struct win **)a),
	    q = win_outer(*(struct win **)b);

	return (p.x + (int)p.width / 2) - (q.x + (int)q.width / 2);
}

/* Rows of about equal numbers, in the order the windows lie on the screen. */
static void
arrange(struct win **v, int n)
{
	struct swc_rectangle *u = &screen->usable_geometry, o;
	int rows, r, i, k, m, cw, ch;
	double s;

	for (rows = 1; rows * rows * u->width < n * u->height; rows++)
		;
	qsort(v, n, sizeof(*v), by_y);
	ch = u->height / rows;
	for (r = i = 0; r < rows; r++, i += m) {
		m = (n - i + rows - r - 1) / (rows - r);
		qsort(v + i, m, sizeof(*v), by_x);
		cw = u->width / MAX(m, 1);
		for (k = 0; k < m; k++) {
			o = win_outer(v[i + k]);
			s = MIN(MIN((double)(cw - GAP) / o.width,
			    (double)(ch - GAP) / o.height), 1);
			o.width *= s;
			o.height *= s;
			o.x = u->x + k * cw + (cw - (int)o.width) / 2;
			o.y = u->y + r * ch + (ch - (int)o.height) / 2;
			v[i + k]->slot = o;
		}
	}
}

void
spread(int on)
{
	struct swc_rectangle from;
	struct win *w, **v;
	int n = 0;

	if (on == -1)
		on = !spreading;
	if (on == spreading)
		return;
	wl_list_for_each(w, &wins, link)
		n += win_shown(w);
	if (on && !n)
		return;
	if (over) {
		swc_window_set_ring(over->swc, 0);
		over = NULL;
	}
	overlay_clear();
	spreading = on;
	if (on) {
		v = calloc(n, sizeof(*v));
		n = 0;
		wl_list_for_each(w, &wins, link)
			if (win_shown(w))
				v[n++] = w;
		arrange(v, n);
		free(v);
	}
	wl_list_for_each(w, &wins, link) {
		if (!win_shown(w))
			continue;
		from = w->anim.on ? w->anim.now : on ? win_outer(w) : w->slot;
		animate(w, from, on ? w->slot : win_outer(w), 255, 255, NULL);
	}
}

struct win *
spread_at(int x, int y)
{
	struct win *w;

	wl_list_for_each(w, &wins, link)
		if (win_shown(w) && x >= w->slot.x && y >= w->slot.y &&
		    x < w->slot.x + (int)w->slot.width &&
		    y < w->slot.y + (int)w->slot.height)
			return w;
	return NULL;
}

void
spread_hover(int x, int y)
{
	struct win *w = spread_at(x, y);

	if (w == over)
		return;
	if (over)
		swc_window_set_ring(over->swc, 0);
	overlay_clear();
	if ((over = w)) {
		swc_window_set_ring(w->swc, 0xff3b5bff);
		label(w->swc->title ? w->swc->title : w->app->name, &w->slot);
	}
}

void
spread_gone(struct win *w)
{
	w->anim.on = 0;
	if (over == w) {
		over = NULL;
		overlay_clear();
	}
}
