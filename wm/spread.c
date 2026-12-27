/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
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
/* room around a window in its cell */
#define GAP 16
#define ABOVE 10
#define BELOW 46			/* its name too */

int spreading;
static struct win *over;
static uint32_t began;
static int dim, dimfrom;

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
	int to = spreading ? DIM : 0;

	if (dim != to) {
		dim = lround(mix(dimfrom, to, MIN((double)(now - began) / LENGTH, 1)));
		swc_set_dim(dim);
		if (spreading && dim == DIM)
			names(over);
	}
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

/* As big as they go in equal cells, in the order they lie on the screen; those
 * of a row stand on one line. */
static double
arrange(struct win **v, int n, int rows, const struct swc_rectangle *u)
{
	struct swc_rectangle o;
	int cols = (n + rows - 1) / rows, cw = u->width / cols, ch = u->height / rows;
	int r, i, k, m, tall;
	double s, sum = 0;

	qsort(v, n, sizeof(*v), by_y);
	for (r = i = 0; r < rows; r++, i += m) {
		m = MIN(cols, n - i);
		qsort(v + i, m, sizeof(*v), by_x);
		for (tall = k = 0; k < m; k++) {
			o = win_outer(v[i + k]);
			s = MIN(MIN((double)(cw - GAP) / o.width,
			    (double)(ch - ABOVE - BELOW) / o.height), 1);
			s = MAX(s, .02);
			sum += s;
			o.width *= s;
			o.height *= s;
			o.x = u->x + ((int)u->width - m * cw) / 2 + k * cw +
			    (cw - (int)o.width) / 2;
			tall = MAX(tall, (int)o.height);
			v[i + k]->slot = o;
		}
		for (k = 0; k < m; k++)
			v[i + k]->slot.y = u->y + r * ch + (ch + ABOVE - BELOW + tall) / 2 -
			    (int)v[i + k]->slot.height;
	}
	return sum;
}

static void
spread_on(struct swc_screen *s)
{
	struct win *w, **v = calloc(wl_list_length(&wins), sizeof(*v));
	double sum, most = 0;
	int n = 0, rows, best = 1;

	if (!v)
		abort();
	wl_list_for_each(w, &wins, link)
		if (win_shown(w) && win_screen(w) == s)
			v[n++] = w;
	for (rows = 1; rows <= n; rows++)
		if ((sum = arrange(v, n, rows, &s->usable_geometry)) > most) {
			most = sum;
			best = rows;
		}
	if (n > 0)
		arrange(v, n, best, &s->usable_geometry);
	free(v);
}

void
spread(int on)
{
	struct swc_rectangle from;
	struct win *w;
	struct scr *s;
	int n = 0;

	if (on == -1)
		on = !spreading;
	if (on == spreading)
		return;
	wl_list_for_each(w, &wins, link)
		n += win_shown(w);
	if (on && !n)
		return;
	over = NULL;
	overlay_clear();
	spreading = on;
	began = now_ms();
	dimfrom = dim;
	dim += on ? 1 : -1;
	swc_set_dim(dim);
	if (on)
		wl_list_for_each(s, &screens, link)
			if (!s->mirror)
				spread_on(s->swc);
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
	over = w;
	if (spreading && dim == DIM)
		names(over);
}

void
spread_gone(struct win *w)
{
	w->anim.on = 0;
	if (over == w)
		over = NULL;
	if (spreading && dim == DIM)
		names(over);
}
