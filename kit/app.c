/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <sys/socket.h>
#include <sys/un.h>
#include <err.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "impl.h"

static struct kapp *app;

const char *app_icon(void) { return app ? app->icon : "dialog-warning"; }
static struct kitem *byid[1024];
static uint32_t nid;
static struct kwin *front, *aboutwin;

/* menus */

static void
send_items(struct kitem *i, uint32_t up)
{
	uint32_t id, fl;

	for (; i && i->title; i++) {
		if (strcmp(i->title, "-") == 0) {
			desk_app_v1_menu_item(desk, 0, up, "", "", DESK_APP_V1_FLAG_SEPARATOR);
			continue;
		}
		if ((id = i->id) == 0) {
			if (nid + 1 >= nitems(byid))
				errx(1, "too many menu items");
			byid[id = ++nid] = i;
		}
		fl = (i->flags & KOFF ? DESK_APP_V1_FLAG_DISABLED : 0) |
		    (i->flags & KTICK ? DESK_APP_V1_FLAG_CHECKED : 0);
		desk_app_v1_menu_item(desk, id, up, i->title, i->key ? i->key : "", fl);
		send_items(i->sub, id);
	}
}

void
k_menus(void)
{
	if (desk == NULL || app == NULL)
		return;
	nid = 0;
	desk_app_v1_menu_begin(desk);
	send_items(app->menus, 0);
	desk_app_v1_menu_end(desk);
}

static void
edit(struct kitem *i)
{
	struct kev e = { .type = KCMD, .cmd = (intptr_t)i->u };
	struct kw *w;

	for (w = front ? front->focus : NULL; w && !send_ev(w, &e); w = w->up)
		;
}

struct kitem k_editmenu[] = {
	{ "Undo", "z", edit, (void *)KUNDO },
	{ "Redo", "Shift+z", edit, (void *)KREDO },
	{ "-" },
	{ "Cut", "x", edit, (void *)KCUT },
	{ "Copy", "c", edit, (void *)KCOPY },
	{ "Paste", "v", edit, (void *)KPASTE },
	{ "Delete", NULL, edit, (void *)KDELETE },
	{ "Select All", "a", edit, (void *)KSELALL },
	{0}
};

static void
quit(void)
{
	if (app->quit)
		app->quit();
	else
		k_quit();
}

static void
win_close(struct kwin *w)
{
	if (w->close)
		w->close(w);
	else
		k_close(w);
}

/* with no compositor of ours the app finds its own shortcuts */

static int
matches(const char *k, struct kev *e)
{
	static const struct { const char *pre; unsigned bit; } mods[] = {
		{ "Shift+", KSHIFT }, { "Alt+", KALT }, { "Ctrl+", KCTRL }
	};
	unsigned want = KSUPER;
	size_t i;

	if (k == NULL || k[0] == 0)
		return 0;
	for (i = 0; i < nitems(mods); i++)
		if (strncmp(k, mods[i].pre, strlen(mods[i].pre)) == 0) {
			want |= mods[i].bit;
			k += strlen(mods[i].pre);
		}
	return e->mods == want && xkb_keysym_to_lower(e->sym) ==
	    xkb_keysym_to_lower(xkb_keysym_from_name(k, XKB_KEYSYM_CASE_INSENSITIVE));
}

static int
find_key(struct kitem *i, struct kev *e)
{
	for (; i && i->title; i++) {
		if (i->sub && find_key(i->sub, e))
			return 1;
		if (i->flags & KOFF || !matches(i->key, e))
			continue;
		if (i->id == KI_CLOSE && front)
			win_close(front);
		else if (i->f)
			i->f(i);
		return 1;
	}
	return 0;
}

int
app_key(struct kev *e)
{
	if (desk || app == NULL || !(e->mods & KSUPER))
		return 0;
	if (find_key(app->menus, e))
		return 1;
	if (matches("q", e))
		quit();
	else if (matches("w", e) && front)
		win_close(front);
	else
		return 0;
	return 1;
}

void
app_front(struct kwin *w, int gone)
{
	if (!gone)
		front = w;
	else {
		if (front == w)
			front = NULL;
		if (aboutwin == w)
			aboutwin = NULL;
		if (app && desk == NULL && k_nwins() == 0)
			k_quit();
	}
}

/* about */

static void
about_draw(struct kw *w, cairo_t *cr)
{
	k_color(cr, KC_BG);
	cairo_paint(cr);
	k_icon(cr, app->icon, (w->w - 80) / 2, 18, 80);
	k_color(cr, KC_TEXT);
	k_text(cr, app->name, 10, 108, w->w - 20, KBOLD | KLARGE | KCENTER);
	if (app->about)
		k_text(cr, app->about, 24, 138, w->w - 48, KSMALL | KCENTER | KWRAP | KDIM);
	k_text(cr, "Free software, GNU GPL 3 or later", 24, 188, w->w - 48, KSMALL | KCENTER | KDIM);
}

static void
about(void)
{
	struct kw *w;

	if (aboutwin)
		return;
	aboutwin = k_window(app->name, 300, 220);
	w = k_new(sizeof *w);
	w->draw = about_draw;
	k_content(aboutwin, w);
}

static void
desk_chosen(void *u, struct desk_app_v1 *d, uint32_t id)
{
	if (id == KI_ABOUT)
		about();
	else if (id > 0 && id <= nid && byid[id]->f && !(byid[id]->flags & KOFF))
		byid[id]->f(byid[id]);
}

static void desk_quit(void *u, struct desk_app_v1 *d) { quit(); }
static void desk_reopen(void *u, struct desk_app_v1 *d) { app->reopen(); }

static const struct desk_app_v1_listener desk_listener = { desk_chosen, desk_quit, desk_reopen };

/* one process for each app: paths come in over a socket, each ended by a 0 */

static void
incoming(int fd, void *u)
{
	char buf[65536], *p, *end;
	size_t n = 0;
	ssize_t r;
	uid_t uid;
	gid_t gid;
	int c;

	if ((c = accept4(fd, NULL, NULL, SOCK_CLOEXEC)) < 0)
		return;
	if (getpeereid(c, &uid, &gid) == 0 && uid == getuid()) {
		setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &(struct timeval){ 1, 0 }, sizeof(struct timeval));
		while (n < sizeof buf && (r = read(c, buf + n, sizeof buf - n)) > 0)
			n += r;
		if (n == 0 || app->open == NULL)
			app->reopen();
		else
			for (p = buf; (end = memchr(p, 0, buf + n - p)); p = end + 1)
				app->open(p);
	}
	close(c);
}

static void
single(char **paths)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	const char *dir = getenv("XDG_RUNTIME_DIR"), *way = getenv("WAYLAND_DISPLAY");
	int fd, i;

	if (dir == NULL)
		return;
	if (way && (way = strrchr(way, '/') ? strrchr(way, '/') + 1 : way) == NULL)
		way = "";
	if (snprintf(a.sun_path, sizeof a.sun_path, "%s/carbine-%s.%s", dir, app->id,
	    way ? way : "") >= (int)sizeof a.sun_path)
		return;
	if ((fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)) < 0)
		return;
	if (connect(fd, (struct sockaddr *)&a, SUN_LEN(&a)) == 0) {
		for (i = 0; paths[i]; i++)
			if (write(fd, paths[i], strlen(paths[i]) + 1) < 0)
				err(1, "%s", a.sun_path);
		exit(0);
	}
	unlink(a.sun_path);
	if (bind(fd, (struct sockaddr *)&a, SUN_LEN(&a)) < 0 || listen(fd, 8) < 0) {
		warn("%s", a.sun_path);
		close(fd);
		return;
	}
	k_watch(fd, incoming, NULL);
}

int
k_run(struct kapp *a, int argc, char **argv)
{
	char path[PATH_MAX], **paths = xmalloc((argc + 1) * sizeof *paths);
	int i, n = 0;

	app = a;
	for (i = 1; i < argc; i++)	/* a file to be made need not exist */
		if (realpath(argv[i], path) || argv[i][0] == '/')
			paths[n++] = xstrdup(argv[i][0] == '/' ? argv[i] : path);
		else if (getcwd(path, sizeof path) && strlcat(path, "/", sizeof path) < sizeof path &&
		    strlcat(path, argv[i], sizeof path) < sizeof path)
			paths[n++] = xstrdup(path);
	single(paths);
	start(a->id, 1);
	if (desk) {
		desk_app_v1_add_listener(desk, &desk_listener, NULL);
		desk_app_v1_describe(desk, a->id, a->name, a->icon);
		k_menus();
	}
	if (n == 0 || a->open == NULL)
		a->reopen();
	else
		for (i = 0; i < n; i++)
			a->open(paths[i]);
	k_freepaths(paths);
	return k_loop();
}
