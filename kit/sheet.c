/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <sys/stat.h>
#include <dirent.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "impl.h"
#include "look.h"

/* a sheet covers the window, so what is under it gets nothing */

#define SLIDE 200		/* ms */
#define ALERTW	420
#define ALERTX	106		/* its text */

struct sheet { struct kw w; int cw, ch; uint32_t t0; double t; struct kw *was; };

/* in a window it hangs from the title bar; alone on the screen it is a panel */
/*
 * In a window it hangs from under the toolbar, and slides out of there: the
 * kid, below the toolbar, cuts it off.  Alone on the screen it is a panel.
 */
static void
sheet_layout(struct kw *w)
{
	struct sheet *s = (struct sheet *)w;
	int top = w->win->s->top != NULL, bar = top ? win_toolbar(w->win) : 0;
	int cw = MIN(s->cw, w->w - 24), ch = MIN(s->ch, w->h - bar - 16), y;

	place(w->kids, w->x, w->y + bar, w->w, w->h - bar);
	y = top ? -lround((1 - s->t) * ch) : (w->h - ch) * 2 / 5;
	place(w->kids->kids, w->x + (w->w - cw) / 2, w->y + bar + y, cw, ch);
}

static void
sheet_draw(struct kw *w, cairo_t *cr)
{
	struct kw *b = w->kids;

	if (w->win->s->top)
		look_sheet(cr, b->x - w->x, b->y - w->y, b->w, b->h);
	else
		look_panel(cr, NULL, b->x, b->y - look.paneltitle, b->w, b->h + look.paneltitle, 0);
}

static int
sheet_event(struct kw *w, struct kev *e)
{
	struct sheet *s = (struct sheet *)w;

	if (e->type == KFRAME) {
		if (s->t0 == 0)
			s->t0 = e->time;
		s->t = MIN((e->time - s->t0) / (double)SLIDE, 1);
		s->t = 1 - (1 - s->t) * (1 - s->t);
		sheet_layout(w);
		k_dirty(w);
		if (s->t < 1)
			k_animate(w);
	}
	return e->type != KKEY && e->type != KCMD;
}

static struct kw *
sheet_of(struct kwin *win)
{
	struct kw *k = win->root && win->root->kids ? win->root->kids->next : NULL;

	return k && k->event == sheet_event ? k : NULL;
}

/* A sheet that is done slides back as a picture. */
struct gone { struct kw w; cairo_surface_t *pic; int x, y; uint32_t t0; double t; };

static void
gone_draw(struct kw *w, cairo_t *cr)
{
	struct gone *g = (struct gone *)w;

	cairo_rectangle(cr, 0, g->y, w->w, w->h - g->y);
	cairo_clip(cr);
	cairo_set_source_surface(cr, g->pic, g->x,
	    g->y - g->t * g->t * cairo_image_surface_get_height(g->pic));
	cairo_paint(cr);
}

static int
gone_event(struct kw *w, struct kev *e)
{
	struct gone *g = (struct gone *)w;

	if (e->type != KFRAME)
		return 0;
	if (g->t0 == 0)
		g->t0 = e->time;
	g->t = (e->time - g->t0) / (double)SLIDE;
	k_dirty(w);
	if (g->t < 1)
		k_animate(w);
	else
		k_remove(w);
	return 1;
}

static void gone_free(struct kw *w) { cairo_surface_destroy(((struct gone *)w)->pic); }

static struct gone *
gone_new(struct sheet *s)
{
	struct kw *b = s->w.kids->kids;
	struct gone *g = k_new(sizeof *g);
	cairo_t *cr;

	g->pic = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, MAX(b->w, 1), MAX(b->h, 1));
	g->x = b->x - s->w.x;
	g->y = s->w.kids->y - s->w.y;
	cr = cairo_create(g->pic);
	cairo_translate(cr, -b->x, -b->y);
	paint(s->w.kids, cr);
	cairo_destroy(cr);
	g->w.draw = gone_draw;
	g->w.event = gone_event;
	g->w.free = gone_free;
	return g;
}

void
k_unsheet(struct kwin *win)
{
	struct sheet *s = (struct sheet *)sheet_of(win);
	struct kw *was;
	struct gone *g;

	if (s == NULL)
		return;
	was = s->was;
	g = win->s->top && s->t == 1 ? gone_new(s) : NULL;
	k_remove(&s->w);
	if (g) {
		k_add(win->root, &g->w, 0);
		k_animate(&g->w);
	}
	if (was)
		k_focus(was);
}

static struct kw *
firstfocus(struct kw *w)
{
	struct kw *k, *f;

	if (w->canfocus)
		return w;
	for (k = w->kids; k; k = k->next)
		if ((f = firstfocus(k)))
			return f;
	return NULL;
}

void
k_sheet(struct kwin *win, struct kw *body, int cw, int ch)
{
	struct sheet *s = k_new(sizeof *s);
	struct kw *f;

	if (sheet_of(win))	/* the one that is up hears that it is cancelled */
		win_cancel(win);
	k_unsheet(win);
	if (win->root && win->root->kids && win->root->kids->next)
		k_remove(win->root->kids->next);
	if (win->root == NULL)
		k_content(win, k_new(sizeof(struct kw)));
	s->cw = cw;
	s->ch = ch;
	s->was = win->focus;
	k_add(&s->w, k_new(sizeof(struct kw)), 0)->draw = sheet_draw;
	s->w.event = sheet_event;
	k_add(s->w.kids, body, 0);
	s->w.layout = sheet_layout;
	k_add(win->root, &s->w, 0);
	if ((f = firstfocus(body)))
		k_focus(f);
	else if (win->focus) {
		win->focus->focus = 0;
		win->focus = NULL;
	}
	k_animate(&s->w);
}

/* alert */

struct alert { struct kw w; char *title, *text; void (*done)(int, void *); void *u; int own; };

static void
alert_draw(struct kw *w, cairo_t *cr)
{
	struct alert *a = (struct alert *)w;
	int h;

	k_icon(cr, app_icon(), 24, 18, 64);
	k_color(cr, KC_TEXT);
	k_textsize(a->title, KBOLD | KWRAP, w->w - ALERTX - 24, NULL, &h);
	k_text(cr, a->title, ALERTX, 18, w->w - ALERTX - 24, KBOLD | KWRAP);
	k_text(cr, a->text, ALERTX, 26 + h, w->w - ALERTX - 24, KSMALL | KWRAP);
}

static void
alert_free(struct kw *w)
{
	free(((struct alert *)w)->title);
	free(((struct alert *)w)->text);
}

static void
alert_done(struct kw *b)
{
	struct alert *a = (struct alert *)b->up->up;
	struct kwin *win = b->win;
	void (*done)(int, void *) = a->done;
	void *u = a->u;
	int n = (intptr_t)b->u;

	if (a->own)
		k_close(win);
	else
		k_unsheet(win);
	if (done)
		done(n, u);
}

static void
alert_layout(struct kw *w)
{
	place(w->kids, w->x + 20, w->y + w->h - look.buttonh - 16, w->w - 40, look.buttonh);
}

void
k_alert(struct kwin *win, const char *title, const char *text, const char *const *buttons,
    void (*done)(int, void *), void *u)
{
	struct alert *a = k_new(sizeof *a);
	struct kw *row = k_row(12, 0), *b;
	int i, n, th, h;

	a->title = xstrdup(title);
	a->text = xstrdup(text);
	a->done = done;
	a->u = u;
	a->own = win == NULL;
	a->w.draw = alert_draw;
	a->w.free = alert_free;
	for (n = 0; buttons[n]; n++)
		;
	if (n < 3)
		k_add(row, k_space(0), 1);
	for (i = n - 1; i >= 0; i--) {
		b = k_button(buttons[i], alert_done, (void *)(intptr_t)i);
		k_button_key(b, i == 0 ? 1 : i == 1 ? 2 : 0);
		k_add(row, b, 0);
		if (n > 2 && i == n - 1)
			k_add(row, k_space(0), 1);
	}
	k_add(&a->w, row, 0);
	a->w.layout = alert_layout;
	k_textsize(title, KBOLD | KWRAP, ALERTW - ALERTX - 24, NULL, &th);
	k_textsize(text, KSMALL | KWRAP, ALERTW - ALERTX - 24, NULL, &h);
	h = MAX(26 + th + h, 82) + 18 + look.buttonh + 16;
	if (win) {
		k_sheet(win, &a->w, ALERTW, h);
		return;
	}
	win = k_window("", ALERTW, h);
	win->close = win_cancel;
	k_content(win, &a->w);
}

/* choosing a file */

struct ent { char *name; int dir; };
struct ask {
	struct kwin *win;
	int	own, save, n;
	char	dir[PATH_MAX], path[PATH_MAX];
	struct ent *v;
	struct kw *list, *where, *name, *ok;
	void	(*done)(const char *, void *);
	void	*u;
};

static void ask_build(struct ask *);

static void
ask_clear(struct ask *a)
{
	while (a->n > 0)
		free(a->v[--a->n].name);
	free(a->v);
	a->v = NULL;
}

static void
ask_end(struct ask *a, const char *path)
{
	void (*done)(const char *, void *) = a->done;
	void *u = a->u;
	char p[PATH_MAX];

	if (path)
		strlcpy(p, path, sizeof p);
	if (a->own)
		k_close(a->win);
	else
		k_unsheet(a->win);
	ask_clear(a);
	free(a);
	done(path ? p : NULL, u);
}

static int
entcmp(const void *x, const void *y)
{
	const struct ent *a = x, *b = y;

	return a->dir != b->dir ? b->dir - a->dir : strcoll(a->name, b->name);
}

static void
ask_state(struct ask *a)
{
	k_off(a->ok, a->save ? k_field_text(a->name)[0] == 0 : k_list_next(a->list, -1) < 0);
}

static void
ask_read(struct ask *a, const char *dir)
{
	char p[PATH_MAX];
	struct dirent *e;
	struct stat st;
	DIR *d;

	if ((d = opendir(dir)) == NULL)
		return;
	if (dir != a->dir)
		strlcpy(a->dir, dir, sizeof a->dir);
	ask_clear(a);
	while ((e = readdir(d))) {
		if (e->d_name[0] == '.')
			continue;
		snprintf(p, sizeof p, "%s/%s", a->dir, e->d_name);
		if ((a->v = realloc(a->v, (a->n + 1) * sizeof *a->v)) == NULL)
			abort();
		a->v[a->n].name = xstrdup(e->d_name);
		a->v[a->n++].dir = stat(p, &st) == 0 && S_ISDIR(st.st_mode);
	}
	closedir(d);
	qsort(a->v, a->n, sizeof *a->v, entcmp);
	k_label_set(a->where, a->dir);
	k_list_rows(a->list, a->n);
	ask_state(a);
}

static void
ask_cell(struct kw *w, int row, int col, struct kcell *c)
{
	struct ask *a = w->u;

	strlcpy(c->text, a->v[row].name, sizeof c->text);
	c->icon = a->v[row].dir ? "folder" : "text-x-generic";
	c->dim = a->save && !a->v[row].dir;
}

static void
ask_select(struct kw *w)
{
	struct ask *a = w->u;
	int i = k_list_next(w, -1);

	if (a->save && i >= 0 && !a->v[i].dir)
		k_field_set(a->name, a->v[i].name);
	ask_state(a);
}

static void
replace_done(int n, void *u)
{
	struct ask *a = u;

	if (n) {
		ask_build(a);
		return;
	}
	ask_clear(a);
	a->done(a->path, a->u);
	free(a);
}

static void
ask_take(struct ask *a, const char *name)
{
	static const char *const b[] = { "Replace", "Cancel", NULL };
	char msg[PATH_MAX + 64];
	struct stat st;

	if (snprintf(a->path, sizeof a->path, "%s/%s", strcmp(a->dir, "/") ? a->dir : "", name) >=
	    (int)sizeof a->path)
		return;
	if (stat(a->path, &st) == 0) {
		if (S_ISDIR(st.st_mode)) {
			ask_read(a, a->path);
			return;
		}
		if (a->save) {
			snprintf(msg, sizeof msg, "“%s” is already there. Replace it?", name);
			if (a->own)
				k_close(a->win);
			k_alert(a->own ? NULL : a->win, msg,
			    "What is in it now will be lost.", b, replace_done, a);
			return;
		}
	}
	ask_end(a, a->path);
}

static void
ask_open(struct kw *w, int row)
{
	struct ask *a = w->u;

	ask_take(a, a->v[row].name);
}

static void
ask_ok(struct kw *w)
{
	struct ask *a = w->u;
	int i = k_list_next(a->list, -1);

	if (a->save && k_field_text(a->name)[0] && strchr(k_field_text(a->name), '/') == NULL)
		ask_take(a, k_field_text(a->name));
	else if (!a->save && i >= 0)
		ask_take(a, a->v[i].name);
}

static void ask_cancel(struct kw *w) { ask_end(w->u, NULL); }
static void ask_typed(struct kw *w) { ask_state(w->u); }

static void
ask_up(struct kw *w)
{
	struct ask *a = w->u;
	char p[PATH_MAX], *s;

	strlcpy(p, a->dir, sizeof p);
	if ((s = strrchr(p, '/')) == NULL)
		return;
	s[s == p] = 0;
	ask_read(a, p);
}

static void ask_home(struct kw *w) { ask_read(w->u, getenv("HOME") ? getenv("HOME") : "/"); }

static const struct klist asklist = { .cell = ask_cell, .select = ask_select, .open = ask_open };

static void
frame_draw(struct kw *w, cairo_t *cr) { look_frame(cr, w->w, w->h); }

static void
ask_build(struct ask *a)
{
	struct kw *col = k_col(10, 16), *row, *b;
	char name[NAME_MAX + 1] = "";
	const char *p;

	if (a->path[0] && (p = strrchr(a->path, '/')))
		strlcpy(name, p + 1, sizeof name);
	k_add(col, k_label(a->save ? "Save as" : "Open", KBOLD), 0);
	if (a->save) {
		a->name = k_field("Name", ask_typed, ask_ok, a);
		k_add(col, a->name, 0);
	}
	row = k_row(4, 0);
	k_add(row, k_iconbutton("up", ask_up, a), 0);
	k_add(row, k_iconbutton("home", ask_home, a), 0);
	k_add(row, k_space(4), 0);
	a->where = k_label("", KDIM);
	k_add(row, a->where, 1);
	k_add(col, row, 0);
	a->list = k_list(&asklist, KLIST, a);
	row = k_col(0, 1);
	row->draw = frame_draw;
	k_add(row, k_scroll(a->list), 1);
	k_add(col, row, 1);
	row = k_row(12, 0);
	k_add(row, k_space(0), 1);
	b = k_button("Cancel", ask_cancel, a);
	k_button_key(b, 2);
	k_add(row, b, 0);
	a->ok = k_button(a->save ? "Save" : "Open", ask_ok, a);
	k_button_key(a->ok, 1);
	k_add(row, a->ok, 0);
	k_add(col, row, 0);
	if (a->own) {
		a->win = k_window(a->save ? "Save as" : "Open", 500, 420);
		a->win->close = win_cancel;
		k_content(a->win, col);
		k_focus(a->save ? a->name : a->list);
	} else
		k_sheet(a->win, col, 500, 400);
	if (a->save) {
		k_field_set(a->name, name);
		k_field_select(a->name, 0, (p = strrchr(name, '.')) && p != name ? (int)(p - name) : -1);
	}
	ask_read(a, a->dir);
}

void
k_askfile(struct kwin *win, int save, const char *path, void (*done)(const char *, void *), void *u)
{
	struct ask *a = xmalloc(sizeof *a);
	const char *home = getenv("HOME");
	struct stat st;
	char *s;

	a->win = win;
	a->own = win == NULL;
	a->save = save;
	a->done = done;
	a->u = u;
	strlcpy(a->dir, path && path[0] == '/' ? path : home ? home : "/", sizeof a->dir);
	if (stat(a->dir, &st) < 0 || !S_ISDIR(st.st_mode)) {
		strlcpy(a->path, a->dir, sizeof a->path);
		s = strrchr(a->dir, '/');
		s[s == a->dir] = 0;
	} else if (path && path[0] && path[0] != '/')
		snprintf(a->path, sizeof a->path, "%s/%s", a->dir, path);
	ask_build(a);
}
