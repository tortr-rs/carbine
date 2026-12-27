/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * Barrel, the terminal: windows, tabs, menus.
 */

#include <err.h>
#include <langinfo.h>
#include <limits.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "barrel.h"

#define STRIP	23
#define PLUS	24

struct window {
	struct kwin *win;
	struct kw *col, *bar, *search, *none, *strip;
	struct view **v;
	int	n, cur, px;
	struct ktimer *look;		/* at the title, and for a second after the last output */
	int	fresh;
	struct window *next;
};
struct strip { struct kw w; struct window *o; int over; };

static struct window *windows;		/* the one used last is the first */
static int size0 = 11;			/* text size of a new one */

/* what waits for an answer */
static struct { enum { TAB, WINDOW, QUIT } what; struct view *v; struct window *o; } asked;

static void place_tabs(struct window *);
static void resize_text(struct window *, int);

/* what runs in it */

static const char *
dir_of(struct view *v)
{
	const char *s = v ? proc_dir(v->t) : NULL;

	return s ? s : getenv("HOME");
}

static int
busy(struct view *v)
{
	return v->t->cmdfd != -1 && v->started && (v->asks || proc_group(v->t) != v->t->pid);
}

/* windows and tabs */

static struct window *
owner(struct view *v)
{
	struct window *o;
	int i;

	for (o = windows; o; o = o->next)
		for (i = 0; i < o->n; i++)
			if (o->v[i] == v)
				return o;
	return NULL;
}

static struct view *now(struct window *o) { return o ? o->v[o->cur] : NULL; }

static struct window *
front(void)
{
	struct window *o, **p;

	for (p = &windows; (o = *p); p = &o->next)
		if (o->win->active) {
			*p = o->next;
			o->next = windows;
			return windows = o;
		}
	return windows;
}

static void
name(struct view *v, char *s, size_t size)
{
	if (v->t->title[0])
		strlcpy(s, v->t->title, size);
	else
		proc_name(v->t, s, size);
}

static int
retitle(void *u)
{
	struct window *o = u;
	struct view *v = now(o);
	char s[600], p[64], *has = v->t->title;

	proc_name(v->t, p, sizeof p);
	snprintf(s, sizeof s, "%s%s%s — %d×%d", has, *has && *p ? " — " : "", p, v->t->col, v->t->row);
	k_title(o->win, s);
	if (o->n > 1)
		k_dirty(o->strip);
	if (--o->fresh > 0)
		return 1;
	o->look = NULL;
	return 0;
}

static void
changed(struct view *v)
{
	struct window *o = owner(v);

	if (o)
		o->fresh = 6;
	if (o && o->look == NULL)
		o->look = k_timer(150, retitle, o);
}

static void
show(struct window *o, int i)
{
	o->cur = i;
	place_tabs(o);
	k_focus(&now(o)->w);
	k_animate(&now(o)->w);
	changed(now(o));
}

/* what the window has besides the terminal */
static int
extra(struct window *o)
{
	return (o->bar->hidden ? 0 : o->bar->minh) + (o->strip->hidden ? 0 : STRIP);
}

static void
fit(struct kwin *win, int *w, int *h)
{
	struct window *o = win->u;
	int e = extra(o);

	*h -= e;
	view_round(o->px, w, h);
	*h += e;
}

static void
place_tabs(struct window *o)
{
	int i;

	for (i = 0; i < o->n; i++)
		k_hide(o->v[i]->w.up, i != o->cur);
	for (i = 0; i < o->n; i++)	/* a hidden one does nothing for the picture */
		o->v[i]->w.hidden = i != o->cur;
	k_hide(o->strip, o->n < 2);
	k_dirty(o->strip);
}

static void
tab_new(struct window *o, const char *dir, char **args)
{
	struct view *v = view_new(dir, args, o->px);
	struct kw *s = k_scroll(&v->w);

	if ((o->v = reallocarray(o->v, o->n + 1, sizeof *o->v)) == NULL)
		err(1, NULL);
	if (o->n)
		o->cur++;
	memmove(o->v + o->cur + 1, o->v + o->cur, (o->n++ - o->cur) * sizeof *o->v);
	o->v[o->cur] = v;
	k_scroll_always(s);
	k_add(o->col, s, 1);
	show(o, o->cur);
}

static void
window_free(struct window *o)
{
	struct window **p;

	for (p = &windows; *p != o; p = &(*p)->next)
		;
	*p = o->next;
	k_untimer(o->look);
	k_close(o->win);
	free(o->v);
	free(o);
}

static void
tab_close(struct view *v)
{
	struct window *o = owner(v);
	int i;

	if (o->n == 1) {
		window_free(o);
		return;
	}
	for (i = 0; o->v[i] != v; i++)
		;
	memmove(o->v + i, o->v + i + 1, (--o->n - i) * sizeof *o->v);
	if (o->cur > i || o->cur == o->n)
		o->cur--;
	show(o, o->cur);
	k_remove(v->w.up);
}

static void
ended(struct view *v)
{
	if (owner(v))
		tab_close(v);
}

/* closing, and asking first */

static void
answered(int button, void *u)
{
	struct window *o;

	if (button != 0)
		return;
	if (asked.what == QUIT)
		k_quit();
	else if (asked.what == TAB && owner(asked.v))
		tab_close(asked.v);
	else if (asked.what == WINDOW)
		for (o = windows; o; o = o->next)
			if (o == asked.o) {
				window_free(o);
				return;
			}
}

static void
ask(int what, struct view *v, struct window *o)
{
	static const char *const close[] = { "Close", "Cancel", NULL }, *const quit[] = { "Quit", "Cancel", NULL };
	char p[64] = "", s[256];
	struct window *a;
	int i, n = 0;

	for (a = windows; a; a = a->next)
		for (i = 0; i < a->n; i++)
			if ((what == QUIT || a == o) && (what != TAB || a->v[i] == v) && busy(a->v[i])) {
				proc_name(a->v[i]->t, p, sizeof p);
				n++;
			}
	asked.what = what;
	asked.v = v;
	asked.o = o;
	if (n == 0) {
		answered(0, NULL);
		return;
	}
	if (n == 1)
		snprintf(s, sizeof s, "“%s” is still running, and will be ended.", p);
	else
		snprintf(s, sizeof s, "%d programs are still running, and will be ended.", n);
	k_alert(o->win, what == QUIT ? "Quit Barrel?" : what == TAB ? "Close this tab?" : "Close this window?",
	    s, what == QUIT ? quit : close, answered, NULL);
}

static void win_close(struct kwin *win) { ask(WINDOW, NULL, win->u); }

static void
quit(void)
{
	if (front())
		ask(QUIT, NULL, front());
	else
		k_quit();
}

/* the tabs */

static int
tab_w(struct strip *s)
{
	return MAX((s->w.w - PLUS) / MAX(s->o->n, 1), 1);
}

static void
strip_draw(struct kw *w, cairo_t *cr)
{
	struct strip *s = (struct strip *)w;
	struct window *o = s->o;
	int i, x, tw = tab_w(s);
	char t[256];

	k_color(cr, KC_BG);
	cairo_paint(cr);
	cairo_set_source_rgba(cr, 0, 0, 0, w->win->active ? .28 : .14);
	cairo_paint(cr);
	for (i = 0; i < o->n; i++) {
		x = i * tw;
		if (i == o->cur) {
			cairo_rectangle(cr, x, 0, tw, w->h);
			k_color(cr, KC_BG);
			cairo_fill(cr);
		}
		cairo_rectangle(cr, x + tw - 1, 0, 1, w->h);
		cairo_set_source_rgba(cr, 0, 0, 0, .35);
		cairo_fill(cr);
		cairo_set_source_rgba(cr, 0, 0, 0, s->over == i ? .6 : .3);
		k_symbol(cr, "clear", x + 6, (w->h - 12) / 2, 12);
		name(o->v[i], t, sizeof t);
		k_color(cr, KC_TEXT);
		k_text(cr, t, x + 22, 5, MAX(tw - 44, 1), KSMALL | KCENTER);
	}
	cairo_set_source_rgba(cr, 0, 0, 0, .6);
	k_symbol(cr, "plus", w->w - PLUS + 6, (w->h - 12) / 2, 12);
	cairo_rectangle(cr, 0, w->h - 1, w->w, 1);
	cairo_set_source_rgba(cr, 0, 0, 0, .35);
	cairo_fill(cr);
}

static int
strip_event(struct kw *w, struct kev *e)
{
	struct strip *s = (struct strip *)w;
	struct window *o = s->o;
	int tw = tab_w(s), i = e->x / tw, x = (int)e->x % tw;

	if (e->x < 0 || i >= o->n)
		i = -1;
	switch (e->type) {
	case KMOVE:
	case KLEAVE:
		if (e->type == KLEAVE || x < 4 || x > 20)
			i = -1;
		if (s->over != i)
			k_dirty(w);
		s->over = i;
		return 1;
	case KDOWN:
		if (e->button == 3)
			return 1;
		if (i < 0)
			tab_new(o, dir_of(now(o)), NULL);
		else if (e->button == 2 || (x >= 4 && x <= 20))
			ask(TAB, o->v[i], o);
		else
			show(o, i);
		return 1;
	}
	return e->type != KSCROLL && e->type != KKEY;
}

/* find */

static void
find(struct window *o, int up)
{
	const char *s = k_field_text(o->search);
	int ok = view_find(now(o), s, up);

	k_label_set(o->none, ok || !*s ? "" : "Not found");
}

static void search_changed(struct kw *w) { struct window *o = w->u; selclear(now(o)->t); find(o, 1); }
static void search_up(struct kw *w) { find(w->u, 1); }
static void search_down(struct kw *w) { find(w->u, 0); }

static void
search_done(struct kw *w)
{
	struct window *o = w->u;

	k_hide(o->bar, 1);
	k_focus(&now(o)->w);
}

/* the field, but Escape and Return are for the search */
static int (*field_event)(struct kw *, struct kev *);

static int
search_event(struct kw *w, struct kev *e)
{
	if (e->type == KKEY && e->sym == XKB_KEY_Escape)
		search_done(w);
	else if (e->type == KKEY && (e->sym == XKB_KEY_Return || e->sym == XKB_KEY_KP_Enter))
		find(w->u, !(e->mods & KSHIFT));
	else
		return field_event(w, e);
	return 1;
}

/* keys no menu has */
static int
win_key(struct kwin *win, struct kev *e)
{
	struct window *o = win->u;
	int i;

	if (!o->bar->hidden && e->sym == XKB_KEY_Escape) {
		search_done(o->bar);
		return 1;
	}
	if (!(e->mods & KSUPER))
		return 0;
	if (e->sym >= XKB_KEY_1 && e->sym <= XKB_KEY_9) {
		i = e->sym - XKB_KEY_1;
		if (i < o->n)
			show(o, i);
	} else if (e->sym == XKB_KEY_plus || e->sym == XKB_KEY_KP_Add || e->sym == XKB_KEY_equal)
		resize_text(o, o->px + 1);
	else if (e->sym == XKB_KEY_braceleft || e->sym == XKB_KEY_braceright)	/* without a compositor of ours */
		show(o, (o->cur + (e->sym == XKB_KEY_braceright ? 1 : o->n - 1)) % o->n);
	else
		return 0;
	return 1;
}

static struct window *
window_new(const char *dir, char **args)
{
	struct window *o = k_new(sizeof *o);
	struct strip *s = k_new(sizeof *s);
	struct kw *row;
	int w, h;

	o->px = size0;
	view_size(o->px, 80, 24, &w, &h);
	o->win = k_window("Barrel", w, h);
	o->win->u = o;
	o->win->close = win_close;
	o->win->fit = fit;
	o->win->key = win_key;
	o->next = windows;
	windows = o;
	o->col = k_col(0, 0);

	o->bar = k_add(o->col, k_bar(), 0);
	o->bar->u = o;
	k_add(o->bar, k_space(0), 1);
	o->none = k_add(o->bar, k_label("", KSMALL), 0);
	o->search = k_add(o->bar, k_search("Find", search_changed, o), 0);
	field_event = o->search->event;
	o->search->event = search_event;
	row = k_add(o->bar, k_row(0, 0), 0);
	k_add(row, k_iconbutton("up", search_up, o), 0);
	k_add(row, k_iconbutton("down", search_down, o), 0);
	k_add(o->bar, k_button("Done", search_done, o), 0);
	o->bar->hidden = 1;

	s->o = o;
	s->over = -1;
	s->w.minh = STRIP;
	s->w.draw = strip_draw;
	s->w.event = strip_event;
	s->w.hidden = 1;
	o->strip = k_add(o->col, &s->w, 0);
	k_content(o->win, o->col);
	tab_new(o, dir, args);
	return o;
}

/* menus */

static void do_window(struct kitem *i) { window_new(dir_of(now(front())), NULL); }

static void
do_tab(struct kitem *i)
{
	if (front())
		tab_new(front(), dir_of(now(front())), NULL);
	else
		window_new(getenv("HOME"), NULL);
}

static void do_close(struct kitem *i) { if (front()) ask(TAB, now(front()), front()); }
static void do_closewin(struct kitem *i) { if (front()) ask(WINDOW, NULL, front()); }
static void do_clear(struct kitem *i) { if (front()) view_clear(now(front())); }

static void
do_find(struct kitem *i)
{
	struct window *o = front();

	if (o == NULL)
		return;
	if (i->u == NULL) {
		k_hide(o->bar, 0);
		k_focus(o->search);
		k_field_select(o->search, 0, -1);
	} else
		find(o, (intptr_t)i->u > 1);
}

static void
do_next(struct kitem *i)
{
	struct window *o = front();

	if (o)
		show(o, (o->cur + o->n + (intptr_t)i->u) % o->n);
}

static void save(void);

static void
resize_text(struct window *o, int px)
{
	int i;

	if (o == NULL || px < 6 || px > 72)
		return;
	size0 = o->px = px;
	for (i = 0; i < o->n; i++)
		view_font(o->v[i], px);
	save();
}

static void do_bigger(struct kitem *i) { if (front()) resize_text(front(), front()->px + 1); }
static void do_smaller(struct kitem *i) { if (front()) resize_text(front(), front()->px - 1); }
static void do_normal(struct kitem *i) { resize_text(front(), 11); }

static void do_look(struct kitem *);

static struct kitem shellmenu[] = {
	{ "New Window", "n", do_window }, { "New Tab", "t", do_tab }, { "-" },
	{ "Close Tab", "w", do_close }, { "Close Window", "Shift+w", do_closewin }, {0}
};
static struct kitem findmenu[] = {
	{ "Find…", "f", do_find }, { "Find Next", "g", do_find, (void *)1 },
	{ "Find Previous", "Shift+g", do_find, (void *)2 }, {0}
};
static struct kitem editmenu[] = {
	{0}, {0}, {0}, {0}, { "-" }, { "Clear Scrollback", "k", do_clear }, { "Find", .sub = findmenu }, {0}
};
static struct kitem viewmenu[] = {
	{ "Bigger Text", "plus", do_bigger }, { "Smaller Text", "minus", do_smaller },
	{ "Normal Size", "0", do_normal }, { "-" },
	{ "", NULL, do_look }, { "", NULL, do_look }, { "", NULL, do_look }, { "-" },
	{ "Next Tab", "Shift+bracketright", do_next, (void *)1 },
	{ "Previous Tab", "Shift+bracketleft", do_next, (void *)-1 }, {0}
};
static struct kitem menus[] = {
	{ "Shell", .sub = shellmenu }, { "Edit", .sub = editmenu }, { "View", .sub = viewmenu }, {0}
};
#define LOOKS	(viewmenu + 4)

static void
do_look(struct kitem *item)
{
	struct window *o;
	int i;

	view_look = item - LOOKS;
	for (i = 0; i < NLOOK; i++)
		LOOKS[i].flags = i == view_look ? KTICK : 0;
	k_menus();
	for (o = windows; o; o = o->next)
		for (i = 0; i < o->n; i++)
			view_redo(o->v[i]);

	save();
}

/* what is kept: the look, the text size */

static const char *
conf(void)
{
	static char path[1024];
	const char *home = getenv("HOME"), *xdg = getenv("XDG_CONFIG_HOME");

	if (xdg && *xdg)
		snprintf(path, sizeof path, "%s/carbine/barrel", xdg);
	else
		snprintf(path, sizeof path, "%s/.config/carbine/barrel", home ? home : "");
	return path;
}

static void
save(void)
{
	char path[1024], *s;
	FILE *f;

	strlcpy(path, conf(), sizeof path);
	for (s = path + 1; (s = strchr(s, '/')); *s++ = '/') {
		*s = 0;
		mkdir(path, 0755);
	}
	if ((f = fopen(path, "w")) == NULL) {
		warn("%s", path);
		return;
	}
	fprintf(f, "look %d\nsize %d\n", view_look, size0);
	fclose(f);
}

static void
load(void)
{
	FILE *f = fopen(conf(), "r");
	int look, size;

	if (f == NULL)
		return;
	if (fscanf(f, "look %d size %d", &look, &size) == 2) {
		view_look = CLAMP(look, 0, NLOOK - 1);
		size0 = CLAMP(size, 6, 72);
	}
	fclose(f);
}

/*
 * What one process says to the other is a list of paths.  A program to run is
 * "/\1N", then the directory, then N arguments, each with a / before it.
 */
static void
opened(const char *s)
{
	static char **args, *dir;
	static int want = -1, n;

	if (s[0] == '/' && s[1] == '\1') {
		want = CLAMP(atoi(s + 2), 1, 1000);
		args = k_new((want + 1) * sizeof *args);
		dir = NULL;
		n = 0;
	} else if (want < 0)
		window_new(s, NULL);
	else if (dir == NULL)
		dir = strdup(s + 1);
	else {
		args[n++] = strdup(s + 1);
		if (n == want) {
			window_new(dir, args);	/* they are its own now */
			free(dir);
			want = -1;
		}
	}
}

static void reopen(void) { window_new(getenv("HOME"), NULL); }

int
main(int argc, char **argv)
{
	struct kapp app = {
		.id = "org.chamesle.barrel", .name = "Barrel", .icon = "terminal",
		.about = "The terminal of Carbine, from st", .menus = menus,
		.open = opened, .reopen = reopen, .quit = quit
	};
	char dir[PATH_MAX], **v;
	int i, n = 1;

	if (setlocale(LC_CTYPE, "") == NULL || strcmp(nl_langinfo(CODESET), "UTF-8") != 0)
		setlocale(LC_CTYPE, "C.UTF-8");
	if (getcwd(dir, sizeof dir) == NULL)
		strlcpy(dir, "/", sizeof dir);
	v = k_new((argc + 3) * sizeof *v);
	v[0] = argv[0];
	if (argc > 1 && strcmp(argv[1], "-e") == 0) {
		if (argc == 2)
			errx(1, "usage: barrel [directory | -e program [argument ...]]");
		asprintf(&v[n++], "/\1%d", argc - 2);
		asprintf(&v[n++], "/%s", dir);
		for (i = 2; i < argc; i++)
			asprintf(&v[n++], "/%s", argv[i]);
	} else if (argc > 1)
		for (i = 1; i < argc; i++)
			v[n++] = argv[i];
	else
		v[n++] = dir;

	view_changed = changed;
	view_ended = ended;
	load();
	editmenu[0] = k_editmenu[3];	/* Cut, Copy, Paste, Select All: for the field too */
	editmenu[1] = k_editmenu[4];
	editmenu[2] = k_editmenu[5];
	editmenu[3] = k_editmenu[7];
	for (i = 0; i < NLOOK; i++) {
		LOOKS[i].title = view_looks[i];
		LOOKS[i].flags = i == view_look ? KTICK : 0;
	}
	return k_run(&app, n, v);
}
