/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <sys/stat.h>
#include <err.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>

#include "dock.h"
#include "look.h"

#define TALL	210		/* of the surface: room for big icons and names */
#define REACH	150.0		/* how far from the pointer icons still grow */
#define BOUNCE	620.0		/* ms, up and down */

enum { APP, LINE, MIN_, TRASH, HOLE };	/* HOLE: where what is dragged would land */

struct item {
	int	kind, kept, gone;
	char	*id, *name, *icon;
	struct entry *e;
	uint32_t app, win;		/* running, minimised window */
	int	told;			/* the place the compositor knows */
	uint32_t start;			/* started then, not here yet */
	double	grow;			/* 0 to 1 as it comes */
	double	x, w;			/* centre and slot, as drawn */
	double	slide;			/* px off its place after a swap */
	struct item *next;
};

static struct kwin *win, *askwin;
static struct kw *dock;
static struct item *items, *hot, *held, *menuof, *dropon, *hole;
static int base, inside, menuopen, moved, dragoff, full, hide;
static double up = 1;		/* 0: hidden below the edge */
static int icon, big;		/* the settings' sizes: at rest, under the pointer */
static double mx, my, zoom, px, pw;
static double downx, downy;
static uint32_t last;
static struct kitem menu[8];

static void wake(void) { k_animate(dock); }
static void arrange(void);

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

static void
save(void)
{
	char path[1100], tmp[1100], *s;
	struct item *i;
	FILE *f;

	snprintf(path, sizeof path, "%s/dock", dock_dir());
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

/* i to the place before that one */
static void
put(struct item *i, struct item *before)
{
	struct item **p;

	if (i == before)
		return;
	for (p = &items; *p != i; p = &(*p)->next)
		;
	*p = i->next;
	for (p = &items; *p && *p != before; p = &(*p)->next)
		;
	i->next = *p;
	*p = i;
}

/* The program id in the dock for good, once; before NULL: where it is, or last. */
static int
keep(const char *id, struct item *before)
{
	struct entry *e = entry_find(id);
	struct item *i;
	double was;

	if (e == NULL || strcmp(e->id, id) != 0)
		return 0;
	for (i = items; i && (i->kind != APP || i->e == NULL || strcmp(i->e->id, id) != 0); i = i->next)
		;
	if (i == NULL)
		i = item_new(APP, id, before ? before : line());
	else if (before) {
		was = i->x;
		put(i, before);
		arrange();
		i->slide = was - i->x;
	}
	i->kept = 1;
	i->gone = 0;
	return 1;
}

/* Others do not write the list, they leave a line "+id" or "-id" here and send a reload. */
static void
asked(void)
{
	char path[1100], mine[1100], id[256];
	struct item *i;
	FILE *f;

	snprintf(path, sizeof path, "%s/dock.ask", dock_dir());
	snprintf(mine, sizeof mine, "%s/dock.asked", dock_dir());
	if (rename(path, mine) < 0 || (f = fopen(mine, "r")) == NULL)
		return;
	while (fgets(id, sizeof id, f)) {
		id[strcspn(id, "\n")] = 0;
		if (id[0] == '+')
			keep(id + 1, NULL);
		else if (id[0] == '-')
			for (i = items; i; i = i->next)
				if (i->kind == APP && i->e && strcmp(i->e->id, id + 1) == 0) {
					i->kept = 0;
					i->gone = !i->app;
				}
	}
	fclose(f);
	unlink(mine);
	save();
	wake();
}

static void
start(void)
{
	char path[1100], id[256];
	struct item *i;
	size_t n;
	FILE *f;

	item_new(LINE, "", NULL)->grow = 1;
	i = item_new(TRASH, "", NULL);
	set(&i->name, "Trash");
	i->grow = 1;
	snprintf(path, sizeof path, "%s/dock", dock_dir());
	if ((f = fopen(path, "r"))) {
		while (fgets(id, sizeof id, f)) {
			id[strcspn(id, "\n")] = 0;
			if (id[0])
				item_new(APP, id, line())->kept = 1;
		}
		fclose(f);
	} else
		for (n = 0; dock_first[n]; n++)
			if (entry_find(dock_first[n]))
				item_new(APP, dock_first[n], line())->kept = 1;
	asked();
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
	return (i->kind == LINE ? look.dockline : base + look.dockgap) * i->grow;
}

static double
swell(struct item *i, double centre)
{
	double d = fabs(mx - centre), t;

	if (i->kind == LINE || d > REACH || base >= big)
		return 1;
	t = cos(d / REACH * M_PI / 2);
	return 1 + (big - base) / (double)base * t * t * zoom;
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
	base = MIN(icon, (dock->w - 120) / MAX(n, 1) - look.dockgap);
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
		/* one more moves all the others by half a slot */
		n = i->kind == TRASH ? i->x - i->w / 2 : i->x;
		if ((i->kind == MIN_ || i->kind == TRASH) && n != i->told)
			sh_place(i->win, i->told = n, look.dockfoot + base / 2, base);
	}
}

static int
top(void)
{
	return dock->h - look.dockfoot - base;
}

static struct item *
at(double x, double y)
{
	struct item *i;

	for (i = items; i; i = i->next)
		if (i->kind != LINE && i->kind != HOLE && !i->gone && fabs(x - i->x) <= i->w / 2 && y > top() - MAX(big - base, 0) * zoom - 8)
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
	goal = !hide || inside || menuopen || dropon || hole || held;
	if (fabs(goal - up) > 0.01) {
		up += (goal - up) * k;
		busy = 1;
	} else
		up = goal;
	goal = (inside || menuopen || dropon || hole) && !dragoff ? 1 : 0;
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
	x = px - look_shelfside(base);
	w = pw + 2 * look_shelfside(base);
	y = top() - (zoom > 0.02 ? MAX(big - base, 0) * zoom + 6 : 0);
	if (hide && !inside && !menuopen && !dropon && !hole && !held)
		y = dock->h - 2;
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
	if ((s = k_iconimg(name, big, win->scale)) == NULL &&
	    (s = k_iconimg("application-x-executable", big, win->scale)) == NULL)
		return;
	cairo_save(cr);
	cairo_translate(cr, x, y);
	cairo_scale(cr, size / (double)big, size / (double)big);
	cairo_set_source_surface(cr, s, 0, 0);
	cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
	cairo_paint_with_alpha(cr, alpha);
	cairo_restore(cr);
}

static double size(struct item *i) { return MAX(i->w - look.dockgap * i->w / (base + look.dockgap), 0); }

static void
draw_item(cairo_t *cr, struct item *i, uint32_t now)
{
	double s = size(i), x = i->x + i->slide - s / 2, y = dock->h - look.dockfoot - s - hop(i, now);

	if (i->kind == LINE || i->kind == HOLE || (i == held && moved))
		return;
	if (i->w == base + look.dockgap) {
		x = round(x);
		y = round(y);
		s = base;
	}
	if (i->kind == MIN_) {
		look_mini(cr, x, y, s);
		image(cr, i->icon, x + s * 0.56, y + s * 0.56, s * 0.44, 0.999);
		return;
	}
	if (i == dropon)
		look_target(cr, x, y, s);
	image(cr, i->kind == TRASH ? (full ? "user-trash-full" : "user-trash") : i->icon, x, y, s, 1);
}


static void
draw(struct kw *w, cairo_t *cr)
{
	uint32_t now = k_now();
	struct item *i;

	/* clear of the shelf, the lights and the mirror */
	cairo_translate(cr, 0, round((1 - up) * (dock->h - top() + 16)));
	look_shelf(cr, round(px), round(pw), dock->h, base);
	look_mirror(cr, dock->h, base);
	for (i = items; i; i = i->next)
		draw_item(cr, i, now);
	look_mirrored(cr, dock->h);
	for (i = items; i; i = i->next)
		if (i->kind == LINE)
			look_shelfline(cr, i->x, dock->h, base);
		else if (i->kind == APP && i->app && !i->gone)
			look_light(cr, round(i->x + i->slide), dock->h);
	for (i = items; i; i = i->next)
		draw_item(cr, i, now);
	if (held && moved)
		image(cr, held->icon, mx - base * 0.6, MAX(my - base * 0.6, 0), base * 1.2, 0.9);
	else if (hot && !menuopen && zoom > 0.3)
		look_bubble(cr, hot->name, hot->x, dock->h - look.dockfoot - size(hot) - 6, dock->w);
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
	k_popup(dock, i->x - 60, dock->h - look.dockfoot - MAX(big, base) - 8, menu, menuclosed, NULL);
	menuopen = 1;
	menuof = i;
}

/* the dock's own menu, on the line or the bare shelf */
static void
mi_hiding(struct kitem *k)
{
	k_confset("dock.hide", hide ? "0" : "1");
	sh_reload();		/* comes back to reloaded() */
}

static void
mi_settings(struct kitem *k)
{
	char *prog = (char *)k_program("settings", "carbine-settings");

	if (k_spawn((char *[]){ prog, NULL }) < 0)
		warn("%s", prog);
}

static void
dockmenu(double x)
{
	memset(menu, 0, sizeof menu);
	menu[0] = (struct kitem){ hide ? "Turn Hiding Off" : "Turn Hiding On", NULL, mi_hiding };
	menu[1] = (struct kitem){ "Settings…", NULL, mi_settings };
	k_popup(dock, x - 60, dock->h - look.dockfoot - MAX(big, base) - 8, menu, menuclosed, NULL);
	menuopen = 1;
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

/* a program out of a folder of applications, and no file of somebody's */
static int
installed(const char *path)
{
	const char *s = strrchr(path, '/');

	return s && s - path >= 13 && strncmp(s - 13, "/applications", 13) == 0 &&
	    strlen(s) > 9 && strcmp(s + strlen(s) - 8, ".desktop") == 0;
}

static void
bin(char **paths)
{
	static const char *const b[] = { "OK", NULL };
	char msg[PATH_MAX + 64];
	const char *why;

	for (; *paths; paths++) {
		if (installed(*paths) || k_trash(*paths) == 0)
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

/* A program is dragged over the dock: the others make room where it would land, on the left of the line. */
static void
room(int on)
{
	struct item *i;

	if (!on) {
		if (hole)
			hole->gone = 1;
		hole = NULL;
		return;
	}
	for (i = items; i->kind != LINE && (i->kind != APP || i->gone || i->x < mx); i = i->next)
		;
	if (hole == NULL)
		hole = item_new(HOLE, "", i);
	else if (hole->next != i) {
		put(hole, i);
		arrange();
	}
}

/* they land there; what is no program the dock knows does not */
static void
land(char **paths)
{
	char id[256];
	int n = 0;

	room(1);
	for (; *paths; paths++) {
		strlcpy(id, strrchr(*paths, '/') + 1, sizeof id);
		id[strlen(id) - 8] = 0;
		n += keep(id, hole);
	}
	if (n) {
		hole->grow = 0;		/* its room is theirs */
		save();
	}
	room(0);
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
		if ((i = at(e->x, e->y)) == NULL) {
			if (e->button == 3)
				dockmenu(e->x);
			return 1;
		}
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
		if (e->programs && !(e->type == KDROP && i && i->kind == TRASH && !installed(e->paths[0]))) {
			dropon = NULL;
			room(my > top() - base);
			if (e->type == KDROP && hole)
				land(e->paths);
			wake();
			return hole != NULL || e->type == KDROP;
		}
		room(0);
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
		room(0);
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

static void
sizes(void)
{
	icon = k_confnum("dock.size", look.dockicon, 32, 96);
	big = k_confnum("dock.magnify", 1, 0, 1) ?
	    k_confnum("dock.big", look.dockbig, 64, TALL - 50) : icon;
	big = MAX(big, icon);
	hide = k_confnum("dock.hide", 0, 0, 1);
}

static void
reloaded(void)
{
	struct item *i;

	sizes();
	asked();
	for (i = items; i; i = i->next)
		i->told = 0;
	k_layer_size(win, 0, TALL, hide ? 0 : icon + look.dockfoot + 4);
	arrange();
	wake();
}

static int
check(void *u)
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
	sizes();
	up = !hide;
	win = k_layer("dock", 2, 2 | 4 | 8, 0, TALL, hide ? 0 : icon + look.dockfoot + 4, 0);
	dock = k_new(sizeof *dock);
	dock->w = 1000;
	dock->h = TALL;
	full = k_trashcount() > 0;
	start();
	dock->draw = draw;
	dock->event = event;
	dock->layout = layout;
	k_content(win, dock);
	sh_reloaded = reloaded;
	if (!sh_init(changed, NULL))
		warnx("no desk_shell_v1: only starts programs");
	k_timer(2000, check, NULL);
	return k_loop();
}
