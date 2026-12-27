/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdlib.h>
#include <string.h>

#include "impl.h"
#include "shell.h"

struct flat { uint32_t id, up, flags; char *title, *key; };
struct old { struct kitem *m; struct old *next; };

struct sapp *sh_apps;
struct smin *sh_mins;
struct kitem *sh_menus;
uint32_t sh_menuapp;

static struct desk_shell_v1 *shell;
int sh_lockable;
void (*sh_reloaded)(void);
static struct flat *flat;
static int nflat, fresh;
static uint32_t newapp;
static struct old *olds;
static void (*changed)(void);
static void (*chosen)(struct kitem *);

struct sapp *
sh_app(uint32_t id)
{
	struct sapp *a;

	for (a = sh_apps; a && a->id != id; a = a->next)
		;
	return a;
}

static void
ev_app(void *u, struct desk_shell_v1 *s, uint32_t id, const char *app_id, const char *name,
    const char *icon, int32_t pid)
{
	struct sapp *a = sh_app(id), **p;

	if (a == NULL) {
		for (p = &sh_apps; *p; p = &(*p)->next)
			;
		*p = a = xmalloc(sizeof *a);
		a->id = id;
	}
	free(a->app_id);
	free(a->name);
	free(a->icon);
	a->app_id = xstrdup(app_id);
	a->name = xstrdup(name);
	a->icon = xstrdup(icon);
	a->pid = pid;
}

static void
ev_state(void *u, struct desk_shell_v1 *s, uint32_t id, uint32_t windows, uint32_t state)
{
	struct sapp *a = sh_app(id);

	if (a) {
		a->windows = windows;
		a->state = state;
	}
}

static void
ev_gone(void *u, struct desk_shell_v1 *s, uint32_t id)
{
	struct sapp *a, **p;

	for (p = &sh_apps; (a = *p); p = &a->next)
		if (a->id == id) {
			*p = a->next;
			free(a->app_id);
			free(a->name);
			free(a->icon);
			free(a);
			return;
		}
}

static void
ev_min(void *u, struct desk_shell_v1 *s, uint32_t id, uint32_t app, const char *title)
{
	struct smin **p;

	for (p = &sh_mins; *p && (*p)->id != id; p = &(*p)->next)
		;
	if (*p == NULL)
		*p = xmalloc(sizeof **p);
	free((*p)->title);
	(*p)->id = id;
	(*p)->app = app;
	(*p)->title = xstrdup(title);
}

static void
ev_restored(void *u, struct desk_shell_v1 *s, uint32_t id)
{
	struct smin *m, **p;

	for (p = &sh_mins; (m = *p); p = &m->next)
		if (m->id == id) {
			*p = m->next;
			free(m->title);
			free(m);
			return;
		}
}

static void
flat_clear(void)
{
	while (nflat > 0) {
		free(flat[--nflat].title);
		free(flat[nflat].key);
	}
}

static void
ev_begin(void *u, struct desk_shell_v1 *s, uint32_t app)
{
	flat_clear();
	newapp = app;
	fresh = 1;
}

static void
ev_item(void *u, struct desk_shell_v1 *s, uint32_t id, uint32_t up, const char *title,
    const char *key, uint32_t flags)
{
	if ((flat = realloc(flat, (nflat + 1) * sizeof *flat)) == NULL)
		abort();
	flat[nflat++] = (struct flat){ id, up, flags, xstrdup(title), xstrdup(key) };
}

static struct kitem *
tree(uint32_t up, int depth)
{
	struct kitem *v, *k;
	int i, n = 0;

	for (i = 0; i < nflat; i++)
		n += flat[i].up == up;
	if (n == 0 || depth > 8)
		return NULL;
	v = k = xmalloc((n + 1) * sizeof *v);
	for (i = 0; i < nflat; i++) {
		if (flat[i].up != up)
			continue;
		k->title = xstrdup(flat[i].flags & DESK_APP_V1_FLAG_SEPARATOR ? "-" : flat[i].title);
		k->key = xstrdup(flat[i].key);
		k->flags = (flat[i].flags & DESK_APP_V1_FLAG_DISABLED ? KOFF : 0) |
		    (flat[i].flags & DESK_APP_V1_FLAG_CHECKED ? KTICK : 0);
		k->u = (void *)(uintptr_t)flat[i].id;
		k->f = chosen;
		k->sub = flat[i].id ? tree(flat[i].id, depth + 1) : NULL;
		k++;
	}
	return v;
}

static void
tree_free(struct kitem *v)
{
	struct kitem *k;

	for (k = v; k && k->title; k++) {
		tree_free(k->sub);
		free((char *)k->title);
		free((char *)k->key);
	}
	free(v);
}

static void
ev_done(void *u, struct desk_shell_v1 *s)
{
	struct old *o;

	if (fresh) {
		o = xmalloc(sizeof *o);	/* one may still be open */
		o->m = sh_menus;
		o->next = olds;
		olds = o;
		sh_menus = tree(0, 0);
		sh_menuapp = newapp;
		flat_clear();
		fresh = 0;
	}
	while (!menu_open() && (o = olds)) {
		olds = o->next;
		tree_free(o->m);
		free(o);
	}
	changed();
}

static void
ev_lockable(void *u, struct desk_shell_v1 *s)
{
	sh_lockable = 1;
}

static void
ev_reload(void *u, struct desk_shell_v1 *s)
{
	k_confload();
	if (sh_reloaded)
		sh_reloaded();
}

static const struct desk_shell_v1_listener listener = {
	ev_app, ev_state, ev_gone, ev_min, ev_restored, ev_begin, ev_item, ev_done,
	ev_lockable, ev_reload
};

static void
global(void *u, struct wl_registry *r, uint32_t name, const char *iface, uint32_t v)
{
	if (strcmp(iface, desk_shell_v1_interface.name) == 0 && shell == NULL)
		shell = wl_registry_bind(r, name, &desk_shell_v1_interface, MIN(v, 4));
}

static void global_gone(void *u, struct wl_registry *r, uint32_t name) {}
static const struct wl_registry_listener reg = { global, global_gone };

int
sh_init(void (*f)(void), void (*g)(struct kitem *))
{
	changed = f;
	chosen = g;
	wl_registry_add_listener(wl_display_get_registry(dpy), &reg, NULL);
	wl_display_roundtrip(dpy);
	if (shell)
		desk_shell_v1_add_listener(shell, &listener, NULL);
	return shell != NULL;
}

void sh_activate(uint32_t a) { if (shell) desk_shell_v1_activate(shell, a); }
void sh_hide(uint32_t a) { if (shell) desk_shell_v1_hide(shell, a); }
void sh_quit(uint32_t a) { if (shell) desk_shell_v1_quit(shell, a); }
void sh_choose(uint32_t a, uint32_t i) { if (shell) desk_shell_v1_choose(shell, a, i); }
void sh_restore(uint32_t w) { if (shell) desk_shell_v1_restore(shell, w); }
void
sh_place(uint32_t w, int x, int up, int size)
{
	if (shell && desk_shell_v1_get_version(shell) >= 2)
		desk_shell_v1_place(shell, w, x, up, size);
}

void sh_spread(void) { if (shell) desk_shell_v1_spread(shell); }

void
sh_lock(void)
{
	if (shell && sh_lockable)
		desk_shell_v1_lock(shell);
}

void
sh_reload(void)
{
	if (shell && desk_shell_v1_get_version(shell) >= 4) {
		desk_shell_v1_reload(shell);
		wl_display_flush(dpy);
	}
}

void
sh_unlock(void)
{
	if (shell && desk_shell_v1_get_version(shell) >= 3) {
		desk_shell_v1_unlock(shell);
		wl_display_roundtrip(dpy);	/* before we are gone */
	}
}
