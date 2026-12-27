/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The launcher: type a part of a program's name, Return starts it.
 */

#include <err.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "../dock/dock.h"

enum { WIDTH = 520, HEAD = 46, ROW = 40, ROWS = 8 };

static struct entry **all, **hits;
static int nall, nhits, sel, top;
static struct entry *bad;		/* did not start */
static struct kw *box, *text;
static int (*typed)(struct kw *, struct kev *);

static int
byname(const void *a, const void *b)
{
	return strcasecmp((*(struct entry **)a)->name, (*(struct entry **)b)->name);
}

static int
score(struct entry *e, const char *s)
{
	const char *p = strcasestr(e->name, s);

	return p == e->name ? 5 : p && strchr(" -(", p[-1]) ? 4 : p ? 3 :
	    e->generic && strcasestr(e->generic, s) ? 2 : strcasestr(e->id, s) != NULL;
}

static void
look(struct kw *w)
{
	const char *s = w ? k_field_text(w) : "";
	int i, n;

	s += strspn(s, " ");
	for (nhits = 0, n = 5; n > 0; n--)
		for (i = 0; i < nall; i++)
			if (score(all[i], s) == n)
				hits[nhits++] = all[i];
	sel = top = 0;
	bad = NULL;
	k_dirty(box);
}

static void
step(int n)
{
	sel = MAX(MIN(sel + n, nhits - 1), 0);
	top = MIN(MAX(top, sel - ROWS + 1), sel);
	k_dirty(box);
}

static void
start(void)
{
	if (sel >= nhits)
		return;
	if (entry_run(hits[sel], NULL) == 0)
		k_quit();
	bad = hits[sel];
	k_dirty(box);
}

static int
key(struct kw *w, struct kev *e)
{
	if (e->type == KKEY)
		switch (e->sym) {
		case XKB_KEY_Up:	step(-1); return 1;
		case XKB_KEY_Down:	step(1); return 1;
		case XKB_KEY_Page_Up:	step(-ROWS); return 1;
		case XKB_KEY_Page_Down:	step(ROWS); return 1;
		case XKB_KEY_Return:
		case XKB_KEY_KP_Enter:	start(); return 1;
		case XKB_KEY_Escape:	k_quit(); return 1;
		}
	return typed(w, e);
}

static int px(struct kw *w) { return (w->w - WIDTH) / 2; }
static int py(struct kw *w) { return w->h / 4; }
static int shown(void) { return MIN(nhits - top, ROWS); }
static int height(void) { return HEAD + (nhits ? shown() * ROW + 6 : ROW); }

static int
event(struct kw *w, struct kev *e)
{
	static double turned, mx = -1, my;
	int i = (int)(e->y - py(w) - HEAD) / ROW, in;

	in = e->x >= px(w) && e->x < px(w) + WIDTH && e->y >= py(w) && e->y < py(w) + height();
	switch (e->type) {
	case KDOWN:
		if (!in)
			k_quit();
		return 1;
	case KMOVE:
		/* a pointer that rests where the list comes up chooses nothing */
		in &= mx >= 0 && (mx != e->x || my != e->y);
		mx = e->x;
		my = e->y;
		/* FALLTHROUGH */
	case KUP:
		if (!in || e->y < py(w) + HEAD || i >= shown())
			return 1;
		if (sel != top + i) {
			sel = top + i;
			k_dirty(w);
		}
		if (e->type == KUP)
			start();
		return 1;
	case KSCROLL:
		turned += e->dy;
		if ((i = turned / ROW))
			step(i);
		turned -= i * ROW;
		return 1;
	}
	return 0;
}

static void
draw(struct kw *w, cairo_t *cr)
{
	int x = px(w), y = py(w), h = height(), i, on, tw;
	char s[300];

	k_shadow(cr, x, y + 8, WIDTH, h, 8, 28, 0.5);
	k_rrect(cr, x, y, WIDTH, h, 8);
	cairo_clip(cr);
	k_color(cr, KC_BASE);
	cairo_paint(cr);
	k_color(cr, KC_BG);
	cairo_rectangle(cr, x, y, WIDTH, HEAD);
	cairo_fill(cr);
	k_color(cr, KC_LINE);
	cairo_rectangle(cr, x, y + HEAD - 1, WIDTH, 1);
	cairo_fill(cr);
	y += HEAD;
	if (nhits == 0) {
		k_color(cr, KC_DIM);
		k_text(cr, "Nothing found", x, y + 12, WIDTH, KCENTER);
	}
	for (i = top; i < top + shown(); i++, y += ROW) {
		if ((on = i == sel)) {
			k_color(cr, KC_SEL);
			cairo_rectangle(cr, x, y, WIDTH, ROW);
			cairo_fill(cr);
		}
		k_icon(cr, hits[i]->icon, x + 12, y + 4, 32);
		k_color(cr, on ? KC_SELTEXT : KC_TEXT);
		tw = k_text(cr, hits[i]->name, x + 56, y + 12, WIDTH - 72, KBOLD);
		snprintf(s, sizeof s, "%s", hits[i] == bad ? "did not start" :
		    hits[i]->generic ? hits[i]->generic : "");
		k_color(cr, on ? KC_SELTEXT : KC_DIM);
		if (tw < WIDTH - 140)
			k_text(cr, s, x + 72 + tw, y + 12, WIDTH - 88 - tw, KRIGHT);
	}
}

static void
layout(struct kw *w)
{
	text->x = px(w) + 12;
	text->w = WIDTH - 24;
	text->h = text->minh;
	text->y = py(w) + (HEAD - text->h) / 2;
}

int
main(void)
{
	struct entry *e;

	k_init("carbine-find");
	for (e = entry_all(); e; e = e->next)
		if (!e->hide) {
			if (nall % 64 == 0 && (all = realloc(all, (nall + 64) * sizeof *all)) == NULL)
				err(1, NULL);
			all[nall++] = e;
		}
	if (nall)
		qsort(all, nall, sizeof *all, byname);
	if ((hits = calloc(nall + 1, sizeof *hits)) == NULL)
		err(1, NULL);
	box = k_new(sizeof *box);
	box->draw = draw;
	box->event = event;
	box->layout = layout;
	text = k_add(box, k_search("Programs", look, NULL), 0);
	typed = text->event;
	text->event = key;
	look(NULL);
	k_content(k_layer("find", 3, 1 | 2 | 4 | 8, 0, 0, -1, 1), box);
	k_focus(text);
	return k_loop();
}
