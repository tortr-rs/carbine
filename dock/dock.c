/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <sys/stat.h>
#include <err.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dock.h"

#define TALL	210		/* of the surface: room for big icons and names */
#define BIG	92
#define PAD	7
#define GAP	8
#define FOOT	12		/* below the icons, for the dot */
#define EDGE	5		/* between dock and screen edge */
#define REACH	150.0		/* how far from the pointer icons still grow */
#define BOUNCE	620.0		/* ms, up and down */

enum { APP, LINE, MIN_, TRASH };

struct item {
	int	kind, kept, gone;
	char	*id, *name, *icon;
	struct entry *e;
	uint32_t app, win;		/* running, minimised window */
	uint32_t start;			/* started then, not here yet */
	double	grow;			/* 0 to 1 as it comes */
	double	x, w;			/* centre and slot, as drawn */
	double	slide;			/* px off its place after a swap */
	struct item *next;
};

static struct kwin *win, *askwin;
static struct kw *dock;
static struct item *items, *hot, *held, *menuof, *dropon;
static int base = 48, inside, menuopen, moved, dragoff, full;
static double mx, my, zoom, px, pw;
static double downx, downy;
static uint32_t last;
static struct kitem menu[8];

static void wake(void) { k_animate(dock); }

static void
set(char **p, const char *s)
{
	char *new = strdup(s);

	free(*p);
	*p = new;
}

/* items */

static struct item *
item_new(int kind, const char *id, struct item *before)
{
	struct item *i = k_new(sizeof *i), **p;

	i->kind = kind;
	i->id = strdup(id);
	set(&i->name, id);
	set(&i->icon, "application-x-executable");
	if (kind == APP && (i->e = entry_find(id))) {
		set(&i->name, i->e->name);
		set(&i->icon, i->e->icon);
	}
	for (p = &items; *p && *p != before; p = &(*p)->next)
		;
	i->next = *p;
	*p = i;
	wake();
	return i;
}

static struct item *
line(void)
{
	struct item *i;

	for (i = items; i && i->kind != LINE; i = i->next)
		;
	return i;
}

static struct item *
trash(void)
{
	struct item *i;

	for (i = items; i && i->kind != TRASH; i = i->next)
		;
	return i;
}

static const char *
conf(void)
{
	static char path[1024];
	const char *home = getenv("HOME"), *xdg = getenv("XDG_CONFIG_HOME");

	if (xdg && *xdg)
		snprintf(path, sizeof path, "%s/carbine", xdg);
	else
		snprintf(path, sizeof path, "%s/.config/carbine", home ? home : "");
	return path;
}

static void
save(void)
{
	char path[1100], tmp[1100], *s;
	struct item *i;
	FILE *f;

	snprintf(path, sizeof path, "%s/dock", conf());
	snprintf(tmp, sizeof tmp, "%s.new", path);
	for (s = path + 1; (s = strchr(s, '/')); *s++ = '/') {
		*s = 0;
		mkdir(path, 0755);
	}
	if ((f = fopen(tmp, "w")) == NULL) {
		warn("%s", tmp);
		return;
	}
	for (i = items; i; i = i->next)
		if (i->kind == APP && i->kept)
			fprintf(f, "%s\n", i->id);
	if (fclose(f) == 0)
		rename(tmp, path);
}

static void
start(void)
{
	static const char *const first[] = { "carbine-files", "firefox", "carbine-edit", "foot" };
	char path[1100], id[256];
	struct item *i;
	size_t n;
	FILE *f;

	item_new(LINE, "", NULL)->grow = 1;
	i = item_new(TRASH, "", NULL);
	set(&i->name, "Trash");
	i->grow = 1;
	snprintf(path, sizeof path, "%s/dock", conf());
	if ((f = fopen(path, "r"))) {
		while (fgets(id, sizeof id, f)) {
			id[strcspn(id, "\n")] = 0;
			if (id[0])
				item_new(APP, id, line())->kept = 1;
		}
		fclose(f);
	} else
		for (n = 0; n < sizeof first / sizeof first[0]; n++)
			if (entry_find(first[n]))
				item_new(APP, first[n], line())->kept = 1;
	for (i = items; i; i = i->next)
		i->grow = 1;
}

static int
same(struct item *i, struct sapp *a)
{
	struct entry *e;

	return strcasecmp(i->id, a->app_id) == 0 ||
	    (i->e && (e = entry_find(a->app_id)) && strcmp(e->id, i->e->id) == 0);
}

static void
changed(void)
{
	struct item *i;
	struct sapp *a;
	struct smin *m;

	for (a = sh_apps; a; a = a->next) {
		for (i = items; i && (i->kind != APP || i->app != a->id); i = i->next)
			;
		if (i && strcmp(i->id, a->app_id) != 0 && (i->e == NULL || !same(i, a))) {	/* it said who it is only now */
			i->app = 0;
			i->gone = !i->kept;
			i = NULL;
		}
		if (i == NULL)
			for (i = items; i && (i->kind != APP || (i->app && sh_app(i->app)) || !same(i, a)); i = i->next)
				;
		if (i == NULL) {
			if (a->app_id[0] == 0 && a->windows == 0)
				continue;
			i = item_new(APP, a->app_id, line());
		}
		i->app = a->id;
		i->start = 0;
		i->gone = 0;
		if (i->e == NULL) {
			set(&i->name, a->name[0] ? a->name : a->app_id);
			if (a->icon[0])
				set(&i->icon, a->icon);
		}
	}
	for (i = items; i; i = i->next)
		if (i->kind == APP && i->app && sh_app(i->app) == NULL) {
			i->app = 0;
			if (i->e == NULL)
				set(&i->icon, "application-x-executable");
			i->gone = !i->kept;
		}
	for (m = sh_mins; m; m = m->next) {
		for (i = items; i && i->win != m->id; i = i->next)
			;
		if (i == NULL) {
			i = item_new(MIN_, "", trash());
			i->win = m->id;
		}
		set(&i->name, m->title);
	}
	for (i = items; i; i = i->next)
		if (i->kind == MIN_) {
			for (m = sh_mins; m && m->id != i->win; m = m->next)
				;
			i->gone = m == NULL;
			i->app = m ? m->app : 0;
			set(&i->icon, "application-x-executable");
			for (struct item *j = items; m && j; j = j->next)
				if (j->kind == APP && j->app == m->app)
					set(&i->icon, j->icon);
		}
	wake();
}

static void
launch(struct item *i, char **files)
{
	if (i->e == NULL)
		return;
	if (entry_run(i->e, files) < 0)
		warn("%s", i->e->exec);
	else if (i->app == 0 && i->start == 0) {
		i->start = k_now();
		wake();
	}
}

/* sizes and places */

static double
slot(struct item *i)
{
	return (i->kind == LINE ? 17 : base + GAP) * i->grow;
}

static double
swell(struct item *i, double centre)
{
	double d = fabs(mx - centre), t;

	if (i->kind == LINE || d > REACH || base >= BIG)
		return 1;
	t = cos(d / REACH * M_PI / 2);
	return 1 + (BIG - base) / (double)base * t * t * zoom;
}

/*
 * Slots are laid out at rest first; the point under the pointer then stays
 * where it is while the slots around it grow.
 */
static void
arrange(void)
{
	struct item *i;
	double all = 0, x, at, grown = 0, big = 0;
	int n = 0;

	for (i = items; i; i = i->next)
		n += i->kind != LINE;
	base = MIN(48, (dock->w - 120) / MAX(n, 1) - GAP);
	base = MAX(base, 16);
	for (i = items; i; i = i->next)
		all += slot(i);
	x = (dock->w - all) / 2;
	at = CLAMP(mx, x, x + all);
	for (i = items; i; i = i->next) {
		double s = slot(i), c = x + s / 2;

		i->w = s * swell(i, c);
		if (at >= x + s)
			grown += i->w;
		else if (at > x)
			grown += i->w * (at - x) / s;
		big += i->w;
		x += s;
	}
	px = at - grown;
	pw = big;
	for (x = px, i = items; i; i = i->next) {
		i->x = x + i->w / 2;
		x += i->w;
	}
}

static int
top(void)
{
	return dock->h - EDGE - FOOT - base - PAD;
}

static struct item *
at(double x, double y)
{
	struct item *i;

	for (i = items; i; i = i->next)
		if (i->kind != LINE && !i->gone && fabs(x - i->x) <= i->w / 2 && y > top() - (BIG - base) * zoom - 8)
			return i;
	return NULL;
}

static double
hop(struct item *i, uint32_t now)
{
	double t;

	if (i->start == 0)
		return 0;
	t = fmod(now - i->start, BOUNCE) / BOUNCE;
	return 4 * t * (1 - t) * base * 0.55;
}

static void
frame(uint32_t now)
{
	static int ix, iw, iy;
	struct item *i, **p;
	double dt = last && now - last < 100 ? now - last : 16, k = 1 - exp(-dt / 55), goal;
	int busy = 0, x, y, w;

	last = now;
	goal = (inside || menuopen || dropon) && !dragoff ? 1 : 0;
	if (fabs(goal - zoom) > 0.004) {
		zoom += (goal - zoom) * k;
		busy = 1;
	} else
		zoom = goal;
	for (p = &items; (i = *p); ) {
		goal = i->gone || (i == held && dragoff) ? 0 : 1;
		if (fabs(goal - i->grow) > 0.01) {
			i->grow += (goal - i->grow) * k;
			busy = 1;
		} else
			i->grow = goal;
		if (fabs(i->slide) > 0.5) {
			i->slide *= 1 - k;
			busy = 1;
		} else
			i->slide = 0;
		if (i->start && now - i->start > 15000)
			i->start = 0;
		busy |= i->start != 0;
		if (i->gone && i->grow == 0) {
			*p = i->next;
			if (hot == i)
				hot = NULL;
			if (held == i)
				held = NULL;
			if (menuof == i)
				k_unpopup();
			free(i->id);
			free(i->icon);
			free(i->name);
			free(i);
		} else
			p = &i->next;
	}
	arrange();
	if (inside && !held)
		hot = at(mx, my);
	x = px - PAD;
	w = pw + 2 * PAD;
	y = top() - (zoom > 0.02 ? (BIG - base) * zoom + 6 : 0);
	if (x != ix || w != iw || y != iy)
		k_input(win, ix = x, iy = y, iw = w, dock->h);
	k_dirty(dock);
	if (busy || held)
		wake();
	else
		last = 0;
}

/* drawing */

static void
image(cairo_t *cr, const char *name, double x, double y, double size, double alpha)
{
	cairo_surface_t *s;

	if (size < 1)
		return;
	if (size == base && x == floor(x) && y == floor(y) && alpha == 1) {
		k_icon(cr, name, x, y, size);
		return;
	}
	if ((s = k_iconimg(name, BIG, win->scale)) == NULL &&
	    (s = k_iconimg("application-x-executable", BIG, win->scale)) == NULL)
		return;
	cairo_save(cr);
	cairo_translate(cr, x, y);
	cairo_scale(cr, size / BIG, size / BIG);
	cairo_set_source_surface(cr, s, 0, 0);
	cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
	cairo_paint_with_alpha(cr, alpha);
	cairo_restore(cr);
}

static void
draw_item(cairo_t *cr, struct item *i, uint32_t now)
{
	double s = i->kind == LINE ? 0 : MAX(i->w - GAP * i->w / (base + GAP), 0);
	double x = i->x + i->slide - s / 2, y = dock->h - EDGE - FOOT - s;

	if (i->kind == LINE) {
		cairo_set_source_rgba(cr, 0, 0, 0.05, 0.22);
		cairo_rectangle(cr, floor(i->x), top() + PAD + 2, 1, base - 2);
		cairo_fill(cr);
		return;
	}
	if (i == held && moved)
		return;
	y -= hop(i, now);
	if (i->w == base + GAP) {
		x = round(x);
		y = round(y);
		s = base;
	}
	if (i->kind == MIN_) {
		double w = s * 0.96, h = s * 0.74, wx = x + (s - w) / 2, wy = y + (s - h) * 0.6;

		k_shadow(cr, wx, wy, w, h, s * 0.08, 5, 0.3);
		k_color(cr, KC_BASE);
		k_rrect(cr, wx, wy, w, h, s * 0.08);
		cairo_fill(cr);
		k_color(cr, KC_BG);
		k_rrect(cr, wx, wy, w, h * 0.22, s * 0.08);
		cairo_fill(cr);
		for (int n = 0; n < 3; n++) {
			cairo_set_source_rgb(cr, n == 0, n == 1 ? 0.75 : 0.2, n == 1 ? 0.39 : n == 0 ? 0.2 : 1);
			cairo_arc(cr, wx + s * (0.08 + 0.09 * n), wy + h * 0.11, s * 0.03, 0, 7);
			cairo_fill(cr);
		}
		image(cr, i->icon, x + s * 0.3, wy + h * 0.32, s * 0.4, 0.999);
	} else {
		if (i == dropon) {
			cairo_set_source_rgba(cr, 0, 0, 0.05, 0.16);
			k_rrect(cr, x - 4, y - 4, s + 8, s + 8, 12);
			cairo_fill(cr);
		}
		image(cr, i->kind == TRASH ? (full ? "user-trash-full" : "user-trash") : i->icon, x, y, s, 1);
	}
	if (i->kind == APP && i->app && !i->gone) {
		cairo_set_source_rgba(cr, 0.13, 0.14, 0.17, 0.75);
		cairo_arc(cr, round(i->x + i->slide), dock->h - EDGE - 5.5, 2, 0, 7);
		cairo_fill(cr);
	}
}

static void
draw_name(cairo_t *cr, struct item *i)
{
	double s = i->w - GAP * i->w / (base + GAP), x, y;
	int w, h;

	k_textsize(i->name, KMEDIUM, 0, &w, &h);
	w = MIN(w, 320);
	x = CLAMP(round(i->x - w / 2.0 - 11), 4, dock->w - w - 26);
	y = round(dock->h - EDGE - FOOT - s - 40);
	k_shadow(cr, x, y, w + 22, h + 9, 7, 10, 0.3);
	cairo_set_source_rgba(cr, 0.975, 0.975, 0.985, 0.97);
	k_rrect(cr, x, y, w + 22, h + 9, 7);
	cairo_move_to(cr, i->x - 6, y + h + 9);
	cairo_line_to(cr, i->x + 6, y + h + 9);
	cairo_line_to(cr, i->x, y + h + 15);
	cairo_close_path(cr);
	cairo_fill(cr);
	k_color(cr, KC_TEXT);
	k_text(cr, i->name, x + 11, y + 4, w + 1, KMEDIUM);
}

static void
draw(struct kw *w, cairo_t *cr)
{
	uint32_t now = k_now();
	struct item *i;
	double x = round(px - PAD), y = top(), pwide = round(pw + 2 * PAD), tall = base + PAD + FOOT;

	k_shadow(cr, x, y, pwide, tall, 17, 16, 0.26);
	cairo_set_source_rgba(cr, 0.93, 0.94, 0.96, 0.66);
	k_rrect(cr, x, y, pwide, tall, 17);
	cairo_fill(cr);
	cairo_set_line_width(cr, 1);
	cairo_set_source_rgba(cr, 1, 1, 1, 0.55);
	k_rrect(cr, x + 0.5, y + 0.5, pwide - 1, tall - 1, 16.5);
	cairo_stroke(cr);
	for (i = items; i; i = i->next)
		draw_item(cr, i, now);
	if (held && moved)
		image(cr, held->icon, mx - base * 0.6, MAX(my - base * 0.6, 0), base * 1.2, 0.9);
	else if (hot && !menuopen && zoom > 0.3)
		draw_name(cr, hot);
}

/* what the menu does */

static void
mi_open(struct kitem *k)
{
	struct item *i = k->u;

	if (i->kind == TRASH) {
		struct entry *e = entry_find("carbine-files");
		char dir[1100];

		snprintf(dir, sizeof dir, "%s/files", k_trashdir());
		if (e)
			entry_run(e, (char *[]){ dir, NULL });
	} else if (i->kind == MIN_)
		sh_restore(i->win);
	else if (i->app)
		sh_activate(i->app);
	else
		launch(i, NULL);
}

static void
mi_keep(struct kitem *k)
{
	struct item *i = k->u;

	i->kept = !i->kept;
	i->gone = !i->kept && !i->app;
	save();
	wake();
}

static void mi_hide(struct kitem *k) { sh_hide(((struct item *)k->u)->app); }
static void mi_quit(struct kitem *k) { sh_quit(((struct item *)k->u)->app); }

static void
emptied(int n, void *u)
{
	k_close(askwin);
	askwin = NULL;
	if (n == 0 && k_trashempty() < 0)
		warn("trash");
	full = k_trashcount() > 0;
	wake();
}

static void
mi_empty(struct kitem *k)
{
	static const char *const b[] = { "Empty Trash", "Cancel", NULL };

	if (askwin)
		return;
	askwin = k_layer("ask", 3, 1 | 2 | 4 | 8, 0, 0, -1, 1);
	k_alert(askwin, "Delete everything in the Trash?", "It cannot be brought back.", b, emptied, NULL);
}

static void
menuclosed(void *u)
{
	menuopen = 0;
	menuof = NULL;
	wake();
}

static void
context(struct item *i)
{
	struct sapp *a = i->app ? sh_app(i->app) : NULL;
	int n = 0;

	memset(menu, 0, sizeof menu);
	if (i->kind == MIN_)
		menu[n++] = (struct kitem){ "Restore", NULL, mi_open, i };
	else if (i->kind == TRASH) {
		menu[n++] = (struct kitem){ "Open", NULL, mi_open, i };
		menu[n++] = (struct kitem){ "-" };
		menu[n++] = (struct kitem){ "Empty Trash…", NULL, mi_empty, i, .flags = full ? 0 : KOFF };
	} else {
		if (a)
			menu[n++] = (struct kitem){ "Show All Windows", NULL, mi_open, i,
			    .flags = a->windows ? 0 : KOFF };
		else
			menu[n++] = (struct kitem){ "Open", NULL, mi_open, i };
		menu[n++] = (struct kitem){ "Keep in Dock", NULL, mi_keep, i,
		    .flags = (i->kept ? KTICK : 0) | (i->e ? 0 : KOFF) };
		if (a) {
			menu[n++] = (struct kitem){ "-" };
			menu[n++] = (struct kitem){ "Hide", NULL, mi_hide, i, .flags = a->state & SHIDDEN ? KOFF : 0 };
			menu[n++] = (struct kitem){ "Quit", NULL, mi_quit, i };
		}
	}
	k_popup(dock, i->x - 60, dock->h - EDGE - FOOT - BIG - 8, menu, menuclosed, NULL);
	menuopen = 1;
	menuof = i;
}

/* moving an icon: it takes the place it is held over, the others make room */

static void
shift(void)
{
	struct item *i, **p;
	double was;

	for (i = items; i; i = i->next)
		if (i->kind == APP && i != held && fabs(mx - i->x - i->slide) < i->w / 3)
			break;
	if (i == NULL)
		return;
	was = i->x;
	if (held->x < i->x) {
		for (p = &items; *p != held; p = &(*p)->next)
			;
		*p = held->next;
		held->next = i->next;
		i->next = held;
	} else {
		for (p = &items; *p != held; p = &(*p)->next)
			;
		*p = held->next;
		for (p = &items; *p != i; p = &(*p)->next)
			;
		held->next = i;
		*p = held;
	}
	arrange();
	i->slide += was - i->x;
}

static void
drop(void)
{
	struct item *i = held;

	held = NULL;
	if (dragoff && i->kept) {
		i->kept = 0;
		i->gone = !i->app;
	} else if (!dragoff && i->e)
		i->kept = 1;
	dragoff = 0;
	i->slide = moved ? mx - i->x : 0;
	moved = 0;
	save();
	wake();
}

static void
told(int n, void *u)
{
	k_close(askwin);
	askwin = NULL;
}

static void
bin(char **paths)
{
	static const char *const b[] = { "OK", NULL };
	char msg[PATH_MAX + 64];
	const char *why;

	for (; *paths; paths++) {
		if (k_trash(*paths) == 0)
			continue;
		why = errno == EXDEV ? "It is on another disk, which has no Trash." : strerror(errno);
		snprintf(msg, sizeof msg, "“%s” did not go to the Trash", strrchr(*paths, '/') + 1);
		if (askwin == NULL) {
			askwin = k_layer("ask", 3, 1 | 2 | 4 | 8, 0, 0, -1, 1);
			k_alert(askwin, msg, why, b, told, NULL);
		}
		break;
	}
	full = k_trashcount() > 0;
}

static int
event(struct kw *w, struct kev *e)
{
	struct item *i;

	switch (e->type) {
	case KFRAME:
		frame(e->time);
		return 1;
	case KLEAVE:
		inside = 0;
		if (!menuopen)
			hot = NULL;
		wake();
		return 1;
	case KMOVE:
		if (menuopen)
			return 1;
		mx = e->x;
		my = e->y;
		inside = 1;
		if (held && !moved && held->kind == APP && fabs(mx - downx) + fabs(my - downy) > 8)
			moved = 1;
		if (held && moved) {
			dragoff = my < top() - base;
			if (!dragoff)
				shift();
		} else if (!held)
			hot = at(mx, my);
		wake();
		return 1;
	case KDOWN:
		if ((i = at(e->x, e->y)) == NULL)
			return 1;
		if (e->button == 3)
			context(i);
		else if (e->button == 1) {
			held = i;
			moved = 0;
			downx = e->x;
			downy = e->y;
		}
		return 1;
	case KUP:
		if (held == NULL)
			return 1;
		if (moved)
			drop();
		else {
			i = held;
			held = NULL;
			if (e->button == 1 && i == at(e->x, e->y))
				mi_open(&(struct kitem){ .u = i });
		}
		return 1;
	case KDRAGOVER:
	case KDROP:
		mx = e->x;
		my = e->y;
		i = at(mx, my);
		dropon = i && (i->kind == TRASH || (i->kind == APP && i->e)) ? i : NULL;
		i = dropon;
		if (e->type == KDROP) {
			dropon = NULL;
			if (i && i->kind == TRASH)
				bin(e->paths);
			else if (i)
				launch(i, e->paths);
		}
		wake();
		return i != NULL;
	case KDRAGLEAVE:
		dropon = NULL;
		wake();
		return 1;
	}
	return 0;
}

static void
layout(struct kw *w)
{
	mx = w->w / 2;
	arrange();
	wake();
}

static int
look(void *u)
{
	int was = full;

	full = k_trashcount() > 0;
	if (full != was)
		wake();
	return 1;
}

int
main(void)
{
	k_init("carbine-dock");
	win = k_layer("dock", 2, 2 | 4 | 8, 0, TALL, 48 + PAD + FOOT + EDGE + 3, 0);
	dock = k_new(sizeof *dock);
	dock->w = 1000;
	dock->h = TALL;
	full = k_trashcount() > 0;
	start();
	dock->draw = draw;
	dock->event = event;
	dock->layout = layout;
	k_content(win, dock);
	if (!sh_init(changed, NULL))
		warnx("no desk_shell_v1: only starts programs");
	k_timer(2000, look, NULL);
	return k_loop();
}
