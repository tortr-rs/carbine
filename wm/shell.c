/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* desk_app_v1 and desk_shell_v1, see proto/desk.xml */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "carbine.h"
#include "desk-server-protocol.h"

static struct wl_list shells;
static struct wl_event_source *idle;

#define I(x)	DESK_APP_V1_ITEM_##x
#define OFF	DESK_APP_V1_FLAG_DISABLED
#define LINE	DESK_APP_V1_FLAG_SEPARATOR
#define TICK	DESK_APP_V1_FLAG_CHECKED

/* Menus. */

static void
add(struct menu *m, uint32_t id, uint32_t parent, const char *title,
    const char *key, uint32_t flags)
{
	struct item *v = realloc(m->v, (m->n + 1) * sizeof(*v));

	if (!v)
		abort();
	m->v = v;
	v[m->n++] = (struct item){ id, parent, flags, strdup(title), strdup(key) };
}

void
menu_free(struct menu *m)
{
	int i;

	for (i = 0; i < m->n; i++) {
		free(m->v[i].title);
		free(m->v[i].key);
	}
	free(m->v);
	memset(m, 0, sizeof(*m));
}

static struct item *
find(struct menu *m, uint32_t id)
{
	int i;

	for (i = 0; i < m->n; i++)
		if (m->v[i].id == id)
			return &m->v[i];
	return NULL;
}

/* Programs in which Cmd+W is for a tab. */
static int
has_tabs(struct app *a)
{
	static const char *const ids[] = { "firefox", "icecat", "librewolf", "chrom",
	    "google-chrome", "brave", "thunar", "nautilus" };
	size_t i;

	for (i = 0; i < nitems(ids); i++)
		if (strcasestr(a->app_id, ids[i]))
			return 1;
	return 0;
}

/* The whole bar for an app: its own menus between ours. Valid until the next
 * call. */
struct menu *
menu_of(struct app *a)
{
	static struct menu m;
	struct app *b;
	struct win *w;
	uint32_t none = focused && focused->app == a ? 0 : OFF, others = OFF, hid = OFF;
	char s[256];
	int i, own = 0;

	menu_free(&m);
	if (!a)
		return &m;
	wl_list_for_each(b, &apps, link) {
		if (b->hidden)
			hid = 0;
		else if (b != a && !wl_list_empty(&b->wins))
			others = 0;
	}
	add(&m, I(APP_MENU), 0, a->name, "", 0);
	snprintf(s, sizeof(s), "About %s", a->name);
	add(&m, I(ABOUT), I(APP_MENU), s, "", 0);
	add(&m, 0, I(APP_MENU), "", "", LINE);
	for (i = 0; i < a->menu.n; i++)
		if (a->menu.v[i].parent == I(APP_MENU)) {
			struct item *t = &a->menu.v[i];

			add(&m, t->id, t->parent, t->title, t->key, t->flags);
			own = 1;
		}
	if (own)
		add(&m, 0, I(APP_MENU), "", "", LINE);
	snprintf(s, sizeof(s), "Hide %s", a->name);
	add(&m, I(HIDE), I(APP_MENU), s, "h", 0);
	add(&m, I(HIDE_OTHERS), I(APP_MENU), "Hide Others", "Alt+h", others);
	add(&m, I(SHOW_ALL), I(APP_MENU), "Show All", "", hid);
	add(&m, 0, I(APP_MENU), "", "", LINE);
	snprintf(s, sizeof(s), "Quit %s", a->name);
	add(&m, I(QUIT), I(APP_MENU), s, "q", 0);

	for (i = 0; i < a->menu.n; i++)
		if (a->menu.v[i].parent != I(APP_MENU)) {
			struct item *t = &a->menu.v[i];

			add(&m, t->id, t->parent, t->title, t->key, t->flags);
		}

	add(&m, I(WINDOW_MENU), 0, "Window", "", 0);
	if (!find(&a->menu, I(CLOSE)))
		add(&m, I(CLOSE), I(WINDOW_MENU), "Close", has_tabs(a) ? "" : "w", none);
	add(&m, I(MINIMISE), I(WINDOW_MENU), "Minimise", "m", none);
	add(&m, I(ZOOM), I(WINDOW_MENU), "Zoom", "", none);
	add(&m, 0, I(WINDOW_MENU), "", "", LINE);
	add(&m, I(LEFT_HALF), I(WINDOW_MENU), "Left Half", "Ctrl+Left", none);
	add(&m, I(RIGHT_HALF), I(WINDOW_MENU), "Right Half", "Ctrl+Right", none);
	add(&m, I(FILL), I(WINDOW_MENU), "Fill", "Ctrl+Up", none);
	add(&m, I(PUT_BACK), I(WINDOW_MENU), "Put Back", "Ctrl+Down", none);
	if (!wl_list_empty(&a->wins))
		add(&m, 0, I(WINDOW_MENU), "", "", LINE);
	wl_list_for_each(w, &a->wins, alink)
		add(&m, I(FIRST_WINDOW) + w->id, I(WINDOW_MENU),
		    win_title(w), "",
		    w == focused ? TICK : 0);
	return &m;
}

void
choose(struct app *a, uint32_t id)
{
	struct win *w = focused && focused->app == a ? focused : NULL, *v;

	switch (id) {
	case I(HIDE):
		app_hide(a, 1);
		return;
	case I(HIDE_OTHERS):
		app_hide_others(a);
		return;
	case I(SHOW_ALL):
		app_show_all();
		return;
	case I(QUIT):
		app_quit(a);
		return;
	case I(CLOSE):
		if (w)
			swc_window_close(w->swc);
		return;
	case I(MINIMISE):
		if (w)
			win_minimise(w);
		return;
	case I(ZOOM):
		if (w)
			win_zoom(w);
		return;
	case I(LEFT_HALF):
	case I(RIGHT_HALF):
	case I(FILL):
	case I(PUT_BACK):
		if (w)
			win_snap(w, id == I(LEFT_HALF) ? LEFT : id == I(RIGHT_HALF) ? RIGHT : id == I(FILL) ? WHOLE : 0);
		return;
	}
	if (id > I(FIRST_WINDOW)) {
		wl_list_for_each(v, &a->wins, alink)
			if (id == I(FIRST_WINDOW) + v->id) {
				win_restore(v);
				return;
			}
	} else if (a->res)
		desk_app_v1_send_chosen(a->res, id);
}

/* To the bar and the dock. */

static uint32_t
state(struct app *a)
{
	return (a == front ? DESK_SHELL_V1_STATE_FRONT : 0) |
	    (a->hidden ? DESK_SHELL_V1_STATE_HIDDEN : 0) |
	    (a->res ? DESK_SHELL_V1_STATE_SPEAKS : 0);
}

static void
send_menu(struct wl_resource *r)
{
	struct menu *m = menu_of(front);
	int i;

	desk_shell_v1_send_menu_begin(r, front ? front->id : 0);
	for (i = 0; i < m->n; i++)
		desk_shell_v1_send_menu_item(r, m->v[i].id, m->v[i].parent,
		    m->v[i].title, m->v[i].key, m->v[i].flags);
}

static void
flush(void *data)
{
	struct wl_resource *r;
	struct app *a;
	uint32_t n, s;

	idle = NULL;
	wl_list_for_each(a, &apps, link) {
		n = wl_list_length(&a->wins);
		s = state(a);
		if (n == a->sent_wins && s == a->sent_state)
			continue;
		a->sent_wins = n;
		a->sent_state = s;
		wl_resource_for_each(r, &shells)
			desk_shell_v1_send_app_state(r, a->id, n, s);
	}
	wl_resource_for_each(r, &shells) {
		send_menu(r);
		desk_shell_v1_send_done(r);
	}
}

/* Something the shell shows is different; it is told once all is settled. */
void
shell_changed(void)
{
	if (!idle)
		idle = wl_event_loop_add_idle(wl_display_get_event_loop(server), flush, NULL);
}

static void
send_app(struct wl_resource *r, struct app *a)
{
	desk_shell_v1_send_app(r, a->id, a->app_id, a->name, a->icon, a->pid);
}

void
shell_app(struct app *a)
{
	struct wl_resource *r;

	wl_resource_for_each(r, &shells)
		send_app(r, a);
}

void
shell_app_gone(struct app *a)
{
	struct wl_resource *r;

	wl_resource_for_each(r, &shells)
		desk_shell_v1_send_app_gone(r, a->id);
}

void
shell_minimised(struct win *w)
{
	struct wl_resource *r;

	wl_resource_for_each(r, &shells)
		desk_shell_v1_send_minimised(r, w->id, w->app->id,
		    win_title(w));
	shell_changed();
}

void
shell_restored(struct win *w)
{
	struct wl_resource *r;

	wl_resource_for_each(r, &shells)
		desk_shell_v1_send_restored(r, w->id);
	shell_changed();
}

/* Requests of the shell. */

static struct app *
app_by_id(uint32_t id)
{
	struct app *a;

	wl_list_for_each(a, &apps, link)
		if (a->id == id)
			return a;
	return NULL;
}

static void
destroy(struct wl_client *c, struct wl_resource *r)
{
	wl_resource_destroy(r);
}

static void
s_activate(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
	struct app *a = app_by_id(id);

	spread(0);
	if (a)
		app_activate(a);
}

static void
s_hide(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
	struct app *a = app_by_id(id);

	if (a)
		app_hide(a, 1);
}

static void
s_quit(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
	struct app *a = app_by_id(id);

	if (a)
		app_quit(a);
}

static void
s_choose(struct wl_client *c, struct wl_resource *r, uint32_t id, uint32_t item)
{
	struct app *a = app_by_id(id);

	if (a)
		choose(a, item);
}

static void
s_restore(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
	struct win *w;

	spread(0);
	wl_list_for_each(w, &wins, link)
		if (w->id == id) {
			win_restore(w);
			return;
		}
}

static void
s_spread(struct wl_client *c, struct wl_resource *r)
{
	spread(-1);
}

static void
s_place(struct wl_client *c, struct wl_resource *r, uint32_t id, int32_t x, int32_t up, int32_t size)
{
	struct swc_rectangle *g = &screen->geometry;
	struct win *w;

	if (size < 1 || size > 512)
		return;
	x += g->x - size / 2;
	up = g->y + (int)g->height - up - size / 2;
	if (id == 0)
		dockplace = (struct swc_rectangle){ x, up, size, size };
	wl_list_for_each(w, &wins, link)
		if (w->id == id)
			w->docked = (struct swc_rectangle){ x, up, size, size };
}

static void
s_lock(struct wl_client *c, struct wl_resource *r)
{
	lock();
}

static void
s_unlock(struct wl_client *c, struct wl_resource *r)
{
	unlock(c);
}

static void
s_reload(struct wl_client *c, struct wl_resource *r)
{
	settings_reload();
}

static const struct desk_shell_v1_interface shell_impl = {
	.destroy = destroy,
	.activate = s_activate,
	.hide = s_hide,
	.quit = s_quit,
	.choose = s_choose,
	.restore = s_restore,
	.spread = s_spread,
	.place = s_place,
	.lock = s_lock,
	.unlock = s_unlock,
	.reload = s_reload,
};

/* what any other program gets: it may tell us of new settings, no more */
static void no_app(struct wl_client *c, struct wl_resource *r, uint32_t id) {}
static void no_item(struct wl_client *c, struct wl_resource *r, uint32_t id, uint32_t item) {}
static void no_arg(struct wl_client *c, struct wl_resource *r) {}
static void no_place(struct wl_client *c, struct wl_resource *r, uint32_t id, int32_t x, int32_t up, int32_t size) {}

static const struct desk_shell_v1_interface other_impl = {
	.destroy = destroy,
	.activate = no_app,
	.hide = no_app,
	.quit = no_app,
	.choose = no_item,
	.restore = no_app,
	.spread = no_arg,
	.place = no_place,
	.lock = no_arg,
	.unlock = no_arg,
	.reload = s_reload,
};

void
shell_reload(void)
{
	struct wl_resource *r;

	wl_resource_for_each(r, &shells)
		if (wl_resource_get_version(r) >= DESK_SHELL_V1_RELOAD_SINCE_VERSION)
			desk_shell_v1_send_reload(r);
}

static void
unlink_shell(struct wl_resource *r)
{
	wl_list_remove(wl_resource_get_link(r));
}

static void
bind_shell(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *r;
	struct app *a;
	struct win *w;

	if (!(r = wl_resource_create(c, &desk_shell_v1_interface, version, id))) {
		wl_client_post_no_memory(c);
		return;
	}
	if (!is_shell(c)) {
		wl_resource_set_implementation(r, &other_impl, NULL, NULL);
		return;
	}
	wl_resource_set_implementation(r, &shell_impl, NULL, unlink_shell);
	wl_list_insert(&shells, wl_resource_get_link(r));
	wl_list_for_each(a, &apps, link) {
		send_app(r, a);
		desk_shell_v1_send_app_state(r, a->id, wl_list_length(&a->wins), state(a));
	}
	wl_list_for_each(w, &wins, link)
		if (w->minimised)
			desk_shell_v1_send_minimised(r, w->id, w->app->id,
			    win_title(w));
	send_menu(r);
	if (version >= 3 && can_lock())
		desk_shell_v1_send_lockable(r);
	desk_shell_v1_send_done(r);
}

/* Requests of apps. */

static void
a_describe(struct wl_client *c, struct wl_resource *r, const char *app_id,
    const char *name, const char *icon)
{
	app_describe(wl_resource_get_user_data(r), app_id, name, icon);
}

static void
a_menu_begin(struct wl_client *c, struct wl_resource *r)
{
	struct app *a = wl_resource_get_user_data(r);

	menu_free(&a->next);
	a->building = 1;
}

static void
a_menu_item(struct wl_client *c, struct wl_resource *r, uint32_t id,
    uint32_t parent, const char *title, const char *key, uint32_t flags)
{
	struct app *a = wl_resource_get_user_data(r);

	if (!a->building || (parent && parent != I(APP_MENU) && !find(&a->next, parent)) ||
	    (id >= I(APP_MENU) && (id < I(HIDE) || id > I(ZOOM) || id == I(WINDOW_MENU)))) {
		wl_resource_post_error(r, DESK_APP_V1_ERROR_MENU,
		    "bad menu item %u in %u: %s", id, parent, title);
		return;
	}
	add(&a->next, id, parent, title, key, flags);
}

static void
a_menu_end(struct wl_client *c, struct wl_resource *r)
{
	struct app *a = wl_resource_get_user_data(r);

	if (!a->building)
		return;
	a->building = 0;
	menu_free(&a->menu);
	a->menu = a->next;
	memset(&a->next, 0, sizeof(a->next));
	if (a == front)
		shell_changed();
}

static void
a_toolbar(struct wl_client *c, struct wl_resource *r, struct wl_resource *surface,
    uint32_t height)
{
	struct swc_window *s = swc_window_of(surface);
	struct win *w;

	wl_list_for_each(w, &wins, link)
		if (w->swc == s) {
			w->toolbar = MIN(height, 200);
			frame_draw(w);
		}
}

static const struct desk_app_v1_interface app_impl = {
	.destroy = destroy,
	.describe = a_describe,
	.menu_begin = a_menu_begin,
	.menu_item = a_menu_item,
	.menu_end = a_menu_end,
	.toolbar = a_toolbar,
};

static void
app_gone(struct wl_resource *r)
{
	struct app *a = wl_resource_get_user_data(r);

	a->client = NULL;
	a->res = NULL;
	if (wl_list_empty(&a->wins))
		app_free(a);
	else
		win_adopt(a);
}

static void
bind_app(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *r;
	struct app *a;
	pid_t pid;

	wl_list_for_each(a, &apps, link)
		if (a->client == c) {
			wl_client_post_implementation_error(c, "desk_app_v1 bound twice");
			return;
		}
	if (!(r = wl_resource_create(c, &desk_app_v1_interface, version, id))) {
		wl_client_post_no_memory(c);
		return;
	}
	wl_client_get_credentials(c, &pid, NULL, NULL);
	a = app_new("program", c, pid);
	a->res = r;
	wl_resource_set_implementation(r, &app_impl, a, app_gone);
	win_adopt(a);
}

void
shell_init(void)
{
	wl_list_init(&shells);
	wl_global_create(server, &desk_app_v1_interface, 2, NULL, bind_app);
	wl_global_create(server, &desk_shell_v1_interface, 4, NULL, bind_shell);
}
