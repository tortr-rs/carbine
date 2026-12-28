/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#include <ctype.h>
#include <dev/evdev/input-event-codes.h>
#include <stdlib.h>
#include <string.h>

#include "carbine.h"
#include "desk-server-protocol.h"

struct wl_list apps, wins;
struct app *front;
struct win *focused, *hot;
int pressed = B_NONE;
int curdesk;
struct swc_rectangle dockplace;

static uint32_t lastid;
static struct {
	struct win *w;
	enum { IDLE, MOVE, SIZE, PRESS } what;
	int button;
	struct win *clicked;		/* on the title, last */
	uint32_t when;
	struct swc_rectangle from, back;	/* before a move: where it was, and its size when not zoomed */
} grab;
static struct win *kept;		/* had the keyboard before the lock */

struct app *
app_new(const char *app_id, struct wl_client *client, pid_t pid)
{
	struct app *a = calloc(1, sizeof(*a));
	const char *name;
	char *p;

	a->id = ++lastid;
	a->client = client;
	a->pid = pid;
	wl_list_init(&a->wins);
	wl_list_insert(apps.prev, &a->link);
	name = strrchr(app_id, '.');
	name = name && name[1] ? name + 1 : app_id;
	p = strdup(name);
	*p = toupper((unsigned char)*p);
	if (strcasecmp(p, "icecat-default") == 0)	/* -default is Mozilla's, for its profile */
		strcpy(p, "IceCat");
	app_describe(a, app_id, p, app_id);
	free(p);
	return a;
}

void
app_describe(struct app *a, const char *app_id, const char *name, const char *icon)
{
	char *old[] = { a->app_id, a->name, a->icon };
	int i;

	a->app_id = strdup(app_id);
	a->name = strdup(name);
	a->icon = strdup(icon);
	for (i = 0; i < 3; i++)
		free(old[i]);
	shell_app(a);
	shell_changed();
}

static struct app *
app_find(struct swc_window *s)
{
	const char *id = s->app_id && *s->app_id ? s->app_id :
	    s->title && *s->title ? s->title : "program";
	struct app *a;

	wl_list_for_each(a, &apps, link)
		if (a->client && a->client == s->client)
			return a;
	wl_list_for_each(a, &apps, link)
		if (!a->client && strcmp(a->app_id, id) == 0)
			return a;
	return app_new(id, NULL, swc_window_get_pid(s));
}

int
win_shown(struct win *w)
{
	return !w->minimised && !w->app->hidden && w->desk == curdesk;
}

/* The app's window last used, of those on this desktop and not in the dock. */
static struct win *
first(struct app *a)
{
	struct win *w;

	wl_list_for_each(w, &a->wins, alink)
		if (!w->minimised && w->desk == curdesk)
			return w;
	return NULL;
}

static void
next_app(struct app *not)
{
	struct app *a;

	front = NULL;
	wl_list_for_each(a, &apps, link)
		if (a != not && !a->hidden && first(a)) {
			win_focus(first(a));
			return;
		}
	win_focus(NULL);
}

/* The app has no windows, and no desk_app_v1 either. */
void
app_free(struct app *a)
{
	wl_list_remove(&a->link);
	if (front == a)
		next_app(a);
	shell_app_gone(a);
	menu_free(&a->menu);
	menu_free(&a->next);
	free(a->app_id);
	free(a->name);
	free(a->icon);
	free(a);
	shell_changed();
}

static void
set_front(struct app *a)
{
	front = a;
	wl_list_remove(&a->link);
	wl_list_insert(&apps, &a->link);
	shell_changed();
}

static struct win *
win_of(struct swc_window *s)
{
	struct win *w;

	wl_list_for_each(w, &wins, link)
		if (w->swc == s)
			return w;
	return NULL;
}

static void
raise_tree(struct win *w)
{
	struct win *c;

	swc_window_raise(w->swc);
	wl_list_for_each_reverse(c, &wins, link)
		if (c->swc->parent == w->swc)
			raise_tree(c);
}

/* Raise w, with its dialogs, and give it the keyboard, on its desktop; NULL for no window. */
void
win_focus(struct win *w)
{
	struct win *old, *top, *p;

	if (w)
		desk_go(w->desk);
	old = focused;
	focused = w;
	/* first: it brings a fullscreen window down to the others */
	swc_window_focus(w ? w->swc : NULL);
	if (w) {
		wl_list_remove(&w->link);
		wl_list_insert(&wins, &w->link);
		wl_list_remove(&w->alink);
		wl_list_insert(&w->app->wins, &w->alink);
		for (top = w; top->swc->parent && (p = win_of(top->swc->parent)); )
			top = p;
		raise_tree(top);
		if (front != w->app)
			set_front(w->app);
	}
	if (old && old != w)
		frame_draw(old);
	if (w)
		frame_draw(w);
	shell_changed();
}

void
app_activate(struct app *a)
{
	struct win *w;

	if (a->hidden)
		app_hide(a, 0);
	if (!first(a))		/* its last one on another desktop */
		wl_list_for_each(w, &a->wins, alink)
			if (!w->minimised) {
				desk_go(w->desk);
				break;
			}
	if (first(a)) {
		wl_list_for_each_reverse(w, &a->wins, alink)
			if (win_shown(w))
				swc_window_raise(w->swc);
		win_focus(first(a));
	} else if (!wl_list_empty(&a->wins)) {
		win_restore(wl_container_of(a->wins.next, w, alink));
	} else {
		set_front(a);
		win_focus(NULL);
		if (a->res)
			desk_app_v1_send_reopen(a->res);
	}
}

void
app_hide(struct app *a, int hide)
{
	struct win *w;

	if (a->hidden == hide)
		return;
	a->hidden = hide;
	wl_list_for_each(w, &a->wins, alink) {
		if (w->minimised || w->desk != curdesk)
			continue;
		if (hide)
			swc_window_hide(w->swc);
		else {
			animate(w, win_outer(w), win_outer(w), 0, 255, NULL);
			swc_window_show(w->swc);
		}
	}
	if (hide && front == a)
		next_app(a);
	shell_changed();
}

void
app_hide_others(struct app *a)
{
	struct app *b;

	app_activate(a);
	wl_list_for_each(b, &apps, link)
		if (b != a)
			app_hide(b, 1);
}

void
app_show_all(void)
{
	struct app *a;

	wl_list_for_each(a, &apps, link)
		app_hide(a, 0);
}

void
app_quit(struct app *a)
{
	struct win *w;

	if (a->res) {
		desk_app_v1_send_quit(a->res);
		return;
	}
	wl_list_for_each(w, &a->wins, alink)
		swc_window_close(w->swc);
}

/* The app's window longest unused, so that all come round; or the last. */
void
win_next(struct app *a, int back)
{
	struct win *w, *found = NULL;

	wl_list_for_each(w, &a->wins, alink) {
		if (!win_shown(w) || w == focused)
			continue;
		found = w;
		if (back)
			break;
	}
	if (found)
		win_focus(found);
}

const char *
win_title(struct win *w)
{
	return w->swc->title && *w->swc->title ? w->swc->title : w->app->name;
}

/* Contents and title bar. */
struct swc_rectangle
win_outer(struct win *w)
{
	struct swc_rectangle r;

	swc_window_get_geometry(w->swc, &r);
	if (w->bar) {
		r.y -= TITLE;
		r.height += TITLE;
	}
	return r;
}

void
win_minimise(struct win *w)
{
	if (w->minimised || alone)
		return;
	w->minimised = 1;
	w->anim.on = 0;
	w->docked = dockplace;
	if (w->docked.width == 0)	/* no dock */
		w->docked = (struct swc_rectangle){ screen->geometry.x + screen->geometry.width / 2,
		    screen->geometry.y + screen->geometry.height - 60, 48, 48 };
	if (w->desk == curdesk)
		swc_window_genie(w->swc, &w->docked, 0);
	shell_minimised(w);
	if (focused == w) {
		if (first(w->app))
			win_focus(first(w->app));
		else if (w->app->res)
			win_focus(NULL);
		else
			next_app(w->app);
	}
	shell_changed();
}

void
win_restore(struct win *w)
{
	if (w->app->hidden)
		app_hide(w->app, 0);
	if (w->minimised) {
		w->minimised = 0;
		w->desk = curdesk;		/* the dock is on all of them */
		swc_window_genie(w->swc, &w->docked, 1);
		shell_restored(w);
	}
	win_focus(w);
}

/* After curdesk or a window's changed. */
static void
desk_show(void)
{
	struct win *w;

	wl_list_for_each(w, &wins, link) {
		if (w->minimised || w->app->hidden)
			continue;
		if (w->desk == curdesk)
			swc_window_show(w->swc);
		else
			swc_window_hide(w->swc);
	}
	if (!focused || !win_shown(focused))
		next_app(NULL);
	shell_changed();
}

static void
tree_desk(struct win *w, int n)
{
	struct win *c;

	w->desk = n;
	wl_list_for_each(c, &wins, link)
		if (c->swc->parent == w->swc)
			tree_desk(c, n);
}

/* With its dialogs, or with the window it is a dialog of. */
void
win_send(struct win *w, int n)
{
	struct win *p;

	if (w->desk == n || alone)
		return;
	while (w->swc->parent && (p = win_of(w->swc->parent)))
		w = p;
	spread(0);
	tree_desk(w, n);
	desk_show();
}

void
desk_go(int n)
{
	if (n == curdesk || alone)
		return;
	spread(0);
	if (grab.w)		/* what is held comes along */
		tree_desk(grab.w, n);
	curdesk = n;
	desk_show();
	osd_desk();
}

/* The releases of what is held will not come to us. */
void
win_lock(void)
{
	kept = focused;
	memset(&grab, 0, sizeof(grab));
	pressed = B_NONE;
}

void
win_unlock(void)
{
	if (kept && kept != focused && win_shown(kept))
		win_focus(kept);
	kept = NULL;
}

/* Where it goes, title bar and all: a half gives way to what the window needs, on its own side. */
static struct swc_rectangle
filled(struct win *w)
{
	struct swc_rectangle r = w->on->usable_geometry;
	uint32_t half = r.width / 2, all = r.width;

	if (w->full)
		return w->on->geometry;
	if (w->zoomed == LEFT || w->zoomed == RIGHT) {
		r.width = MIN(MAX(w->zoomed == LEFT ? half : all - half, w->swc->min_width), all);
		if (w->zoomed == RIGHT)
			r.x += all - r.width;
	}
	return r;
}

void
win_fill(struct win *w)
{
	struct swc_rectangle r = filled(w);

	if (!w->full && w->bar) {
		r.y += TITLE;
		r.height -= TITLE;
	}
	swc_window_set_geometry(w->swc, &r);
}

static void
set_size(struct win *w, int zoomed, int full)
{
	struct swc_rectangle *u, from = win_outer(w), to;

	if (alone)
		return;
	if (!w->zoomed && !w->full)
		w->on = win_screen(w);
	u = &w->on->usable_geometry;
	if (!w->zoomed && !w->full) {
		swc_window_get_geometry(w->swc, &w->back);
		w->back.width = MIN(w->back.width, u->width);
		w->back.height = MIN(w->back.height, u->height - TITLE);
	}
	w->zoomed = zoomed;
	w->full = full;
	frame_draw(w);
	swc_window_set_state(w->swc, (zoomed ? SWC_WINDOW_MAXIMIZED : 0) |
	    (full ? SWC_WINDOW_FULLSCREEN : 0));
	if (zoomed || full)
		win_fill(w);
	else
		swc_window_set_geometry(w->swc, &w->back);
	if (!win_shown(w) || spreading)
		return;
	to = full || zoomed ? filled(w) : w->back;
	if (!full && !zoomed && w->bar) {
		to.y -= TITLE;
		to.height += TITLE;
	}
	animate(w, w->anim.on ? w->anim.now : from, to, 255, 255, NULL);
}

void
win_zoom(struct win *w)
{
	if (!w->full)
		set_size(w, w->zoomed == WHOLE ? 0 : WHOLE, 0);
}

void
win_snap(struct win *w, int how)
{
	struct swc_window *s = w->swc;

	if (w->full || w->zoomed == how)
		return;
	if (s->max_width && s->max_width == s->min_width && s->max_height == s->min_height)
		return;		/* its size is not for us */
	set_size(w, how, 0);
}

void
win_usable(struct swc_screen *s)
{
	struct swc_rectangle o;
	struct win *w;

	wl_list_for_each(w, &wins, link) {
		if (win_screen(w) != s)
			continue;
		o = win_outer(w);
		if (w->zoomed || w->full)
			win_fill(w);
		else if (o.y < s->usable_geometry.y)	/* the bar came later */
			swc_window_set_position(w->swc, o.x,
			    s->usable_geometry.y + (w->bar ? TITLE : 0));
	}
}

static void
w_maximize(void *data, bool on)
{
	struct win *w = data;

	set_size(w, on, w->full);
}

static void
w_fullscreen(void *data, bool on)
{
	struct win *w = data;

	set_size(w, w->zoomed, on);
}

static void
w_minimize(void *data)
{
	win_minimise(data);
}

static void
w_activate(void *data)
{
	win_restore(data);
}

static void
w_title(void *data)
{
	struct win *w = data;

	frame_draw(w);
	if (w->minimised)
		shell_minimised(w);
	shell_changed();
}

static void
w_draw(void *data)
{
	frame_draw(data);
}

static void
join(struct win *w, struct app *a)
{
	struct app *old = w->app;

	if (old == a)
		return;
	if (old)
		wl_list_remove(&w->alink);
	w->app = a;
	wl_list_insert(a->wins.prev, &w->alink);
	if (a->hidden)
		app_hide(a, 0);
	if (w == focused)
		win_focus(w);
	if (old && wl_list_empty(&old->wins) && !old->res)
		app_free(old);
	shell_changed();
}

/* A client has just said that it is an app, or stopped saying so. */
void
win_adopt(struct app *a)
{
	struct win *w;

	wl_list_for_each(w, &wins, link)
		if (a->client ? w->swc->client == a->client : w->app == a)
			join(w, app_find(w->swc));
}

static void
w_app_id(void *data)
{
	struct win *w = data;

	join(w, app_find(w->swc));
}

/* Title bars stay below the menu bar and where they can be caught. */
static void
w_moving(void *data, int32_t *x, int32_t *y)
{
	struct win *w = data;
	struct swc_rectangle o = win_outer(w), *u = &pointer_screen()->usable_geometry;
	int x1, x2;

	screens_box(&x1, &x2);
	*y = MAX(MIN(*y, u->y + (int)u->height - 4), u->y + (w->bar ? TITLE : 0));
	*x = MAX(MIN(*x, x2 - 60), x1 + 60 - (int)o.width);
	w->zoomed = 0;
	o.x = *x;
	o.y = *y - (w->bar ? TITLE : 0);
	frame_scale(w, screen_at(o)->scale);
}

static void
w_destroy(void *data)
{
	struct win *w = data;
	struct app *a = w->app;
	int was = focused == w;

	if (hot == w)
		hot = NULL;
	if (kept == w)
		kept = NULL;
	if (grab.w == w || grab.clicked == w) {
		memset(&grab, 0, sizeof(grab));
		pressed = B_NONE;
	}
	if (w->minimised)
		shell_restored(w);
	wl_list_remove(&w->link);
	wl_list_remove(&w->alink);
	spread_gone(w);
	if (was) {
		focused = NULL;
		if (first(a) && !a->hidden)
			win_focus(first(a));
		else if (a->res)
			win_focus(NULL);	/* the app stays in front */
		else
			next_app(a);
	}
	if (wl_list_empty(&a->wins) && !a->res)
		app_free(a);
	frame_free(w);
	free(w);
	shell_changed();
}

static const struct swc_window_handler handler = {
	.destroy = w_destroy,
	.title_changed = w_title,
	.app_id_changed = w_app_id,
	.moving = w_moving,
	.resized = w_draw,
	.minimize = w_minimize,
	.maximize = w_maximize,
	.fullscreen = w_fullscreen,
	.activate = w_activate,
	.decoration = w_draw,
};

static void
place(struct win *w)
{
	static int step;
	struct swc_rectangle o = win_outer(w), p, *u;
	struct win *parent = w->swc->parent ? win_of(w->swc->parent) : NULL;
	int x, y, top = w->bar ? TITLE : 0;

	u = &(parent ? win_screen(parent) : pointer_screen())->usable_geometry;
	if (o.width > u->width || o.height > u->height) {
		o.width = MIN(o.width, u->width);
		o.height = MIN(o.height, u->height);
		swc_window_set_size(w->swc, o.width, o.height - top);
	}
	if (parent) {
		p = win_outer(parent);
		x = p.x + ((int)p.width - (int)o.width) / 2;
		y = p.y + MIN(((int)p.height - (int)o.height) / 3, 80);
	} else if (alone) {
		x = u->x + ((int)u->width - (int)o.width) / 2;
		y = u->y + ((int)u->height - (int)o.height) / 2;
	} else {
		x = u->x + 40 + step * 24;
		y = u->y + 24 + step * 24;
		step = (step + 1) % 8;
	}
	x = MAX(MIN(x, u->x + (int)(u->width - o.width)), u->x);
	y = MAX(MIN(y, u->y + (int)(u->height - o.height)), u->y);
	swc_window_set_position(w->swc, x, y + top);
	frame_scale(w, win_screen(w)->scale);
}

void
win_new(struct swc_window *s)
{
	struct win *w = calloc(1, sizeof(*w));
	struct swc_rectangle o, small;
	struct win *parent = s->parent ? win_of(s->parent) : NULL;

	w->swc = s;
	w->desk = parent ? parent->desk : curdesk;
	w->id = ++lastid;
	w->on = screen;
	wl_list_insert(&wins, &w->link);
	join(w, app_find(s));
	swc_window_set_handler(s, &handler, w);
	frame_draw(w);
	place(w);
	if (!win_shown(w))	/* a dialog on another desktop waits there */
		return;
	small = o = win_outer(w);
	small.x += o.width / 20;
	small.y += o.height / 20;
	small.width -= o.width / 10;
	small.height -= o.height / 10;
	spread(0);
	animate(w, small, o, 0, 255, NULL);
	swc_window_show(s);
	win_focus(w);
}

/* Pointer. */

static uint32_t
edges(struct win *w, enum swc_part part, int x, int y)
{
	struct swc_rectangle o = win_outer(w);
	int x2 = o.x + o.width, y2 = o.y + o.height;
	int side = x < o.x || x >= x2, corner;
	uint32_t e = 0;

	if (alone)
		return 0;
	if (part == SWC_PART_FRAME && y >= o.y + 3)
		return 0;
	if (y < o.y + (side ? 12 : 3))
		e |= SWC_WINDOW_EDGE_TOP;
	else if (y >= y2 - (side ? 12 : 0))
		e |= SWC_WINDOW_EDGE_BOTTOM;
	corner = e ? 12 : 0;
	if (x < o.x + corner)
		e |= SWC_WINDOW_EDGE_LEFT;
	else if (x >= x2 - corner)
		e |= SWC_WINDOW_EDGE_RIGHT;
	return e;
}

static const char *
edge_cursor(uint32_t e)
{
	switch (e) {
	case 0:
		return NULL;
	case SWC_WINDOW_EDGE_TOP | SWC_WINDOW_EDGE_LEFT:
	case SWC_WINDOW_EDGE_BOTTOM | SWC_WINDOW_EDGE_RIGHT:
		return "nwse-resize";
	case SWC_WINDOW_EDGE_TOP | SWC_WINDOW_EDGE_RIGHT:
	case SWC_WINDOW_EDGE_BOTTOM | SWC_WINDOW_EDGE_LEFT:
		return "nesw-resize";
	case SWC_WINDOW_EDGE_LEFT:
	case SWC_WINDOW_EDGE_RIGHT:
		return "ew-resize";
	default:
		return "ns-resize";
	}
}

static void
set_hot(struct win *w)
{
	struct win *old = hot;

	if (w == old)
		return;
	hot = w;
	if (old)
		frame_draw(old);
	if (w)
		frame_draw(w);
}

bool
motion(uint32_t time, int32_t x, int32_t y)
{
	enum swc_part part;
	struct win *w;
	int b;

	if (shooting) {
		shot_motion(x, y);
		return true;
	}
	if (spreading) {
		cursor(NULL);
		spread_hover(x, y);
		return true;
	}
	if (grab.what == PRESS) {
		b = frame_hit(grab.w, x, y) == grab.button ? grab.button : B_NONE;
		if (b != pressed) {
			pressed = b;
			frame_draw(grab.w);
		}
		return true;
	}
	if (grab.what != IDLE)
		return true;
	w = win_of(swc_window_at(x, y, &part));
	b = w && part == SWC_PART_FRAME ? frame_hit(w, x, y) : B_NONE;
	set_hot(b == B_NONE ? NULL : w);
	if (!w || part == SWC_PART_CONTENTS) {
		cursor(NULL);
		return false;
	}
	cursor(hot ? NULL : edge_cursor(edges(w, part, x, y)));
	return true;
}

static void
press(struct win *w, uint32_t time, int x, int y, enum swc_part part)
{
	uint32_t e = edges(w, part, x, y);
	int b = part == SWC_PART_FRAME ? frame_hit(w, x, y) : B_NONE;

	grab.w = w;
	if (b != B_NONE) {
		grab.what = PRESS;
		grab.button = pressed = b;
		frame_draw(w);
		return;
	}
	win_focus(w);
	if (e) {
		grab.what = SIZE;
		w->zoomed = 0;
		swc_window_begin_resize(w->swc, e);
	} else if (grab.clicked == w && time - grab.when < 400) {
		grab.clicked = NULL;
		win_zoom(w);
	} else {
		grab.clicked = w;
		grab.when = time;
		grab.what = MOVE;
		swc_window_get_geometry(w->swc, &grab.from);
		grab.back = w->zoomed ? w->back : grab.from;
		swc_window_begin_move(w->swc);
	}
}

/* Let go of at the left or right edge of the screen, it takes that half. */
static void
drop(struct win *w)
{
	struct swc_rectangle *g = &pointer_screen()->geometry, r;
	int32_t x, y;

	swc_window_get_geometry(w->swc, &r);
	if (r.x == grab.from.x && r.y == grab.from.y)
		return;
	swc_cursor_position(&x, &y);
	x = wl_fixed_to_int(x);
	if (x > g->x && x < g->x + (int)g->width - 1)
		return;
	win_snap(w, x <= g->x ? LEFT : RIGHT);
	if (w->zoomed)
		w->back = grab.back;
}

static void
release(void)
{
	struct win *w = grab.w;
	int what = grab.what, b = pressed;

	grab.what = IDLE;
	grab.w = NULL;
	pressed = B_NONE;
	if (!w)
		return;
	switch (what) {
	case MOVE:
		swc_window_end_move(w->swc);
		drop(w);
		break;
	case SIZE:
		swc_window_end_resize(w->swc);
		break;
	case PRESS:
		frame_draw(w);
		if (b == B_CLOSE)
			swc_window_close(w->swc);
		else if (b == B_MINIMISE)
			win_minimise(w);
		else if (b == B_ZOOM) {
			win_focus(w);
			win_zoom(w);
		}
		break;
	}
}

bool
button(uint32_t time, uint32_t which, uint32_t state)
{
	enum swc_part part;
	struct win *w;
	int32_t x, y;

	if (shooting) {
		shot_button(which, state);
		return true;
	}
	if (!state) {
		if (which == BTN_LEFT)
			release();
		return true;
	}
	swc_cursor_position(&x, &y);
	x = wl_fixed_to_int(x);
	y = wl_fixed_to_int(y);
	if (spreading) {
		if ((w = spread_at(x, y)))
			win_focus(w);
		spread(0);
		return true;
	}
	if (!(w = win_of(swc_window_at(x, y, &part))))
		return false;
	if (part == SWC_PART_CONTENTS) {
		if (w != focused)
			win_focus(w);
		return false;
	}
	if (which == BTN_LEFT && (!alone || part == SWC_PART_FRAME))
		press(w, time, x, y, part);
	return true;
}
