/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* a window: toolbar, sidebar, one folder as icons or a list */

#include <sys/param.h>
#define klist knlist_of_the_system	/* kit has its own */
#include <sys/event.h>
#undef klist
#include <sys/mount.h>
#include <sys/statvfs.h>
#include <ctype.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "../dock/dock.h"
#include "files.h"
#include "usb.h"

#define ICON	64

enum { BYNAME, BYDATE, BYSIZE, BYKIND };

struct fwin *wins, *front;
int showhidden;
static int lastview = KGRID;

static void sides_fill(void);

static struct place {
	const char *title, *icon;
	char	path[PATH_MAX];
	int	stick;			/* 1 + its number, or 0 */
} places[64];
static int nplaces;

/* an icon's name has to outlive the folder it was seen in: drags keep it */
static const char *
intern(const char *s)
{
	static char **v;
	static int n;
	int i;

	for (i = 0; i < n; i++)
		if (strcmp(v[i], s) == 0)
			return v[i];
	if ((v = reallocarray(v, n + 1, sizeof *v)) == NULL)
		err(1, NULL);
	return v[n++] = strdup(s);
}

static const char *
home(void)
{
	const char *h = getenv("HOME");

	return h && h[0] == '/' ? h : "/";
}

int
intrash(struct fwin *w)
{
	char files[PATH_MAX];

	snprintf(files, sizeof files, "%s/files", k_trashdir());
	return strcmp(w->dir, files) == 0;
}

static int
inapps(struct fwin *w)
{
	return strcmp(w->dir, APPDIR) == 0;
}

void
win_path(struct fwin *w, int row, char *out, size_t n)
{
	snprintf(out, n, "%s/%s", strcmp(w->dir, "/") ? w->dir : "", w->v[row].name);
}

int win_row(struct fwin *w) { return k_list_next(w->list, -1); }

char **
win_selected(struct fwin *w)
{
	char path[PATH_MAX], **v = NULL;
	int i, n = 0;

	for (i = -1; (i = k_list_next(w->list, i)) >= 0; ) {
		if ((v = reallocarray(v, n + 2, sizeof *v)) == NULL)
			err(1, NULL);
		win_path(w, i, path, sizeof path);
		v[n++] = strdup(path);
		v[n] = NULL;
	}
	return v;
}

/* questions and complaints */

static void
told(int n, void *u)
{
	((struct fwin *)u)->busy = 0;
}

void
win_ask(struct fwin *w, const char *title, const char *text, const char *const *buttons,
    void (*done)(int, void *))
{
	w->busy = 1;
	k_alert(w->win, title, text, buttons, done, w);
}

void
win_message(struct fwin *w, const char *title, const char *text)
{
	static const char *const ok[] = { "OK", NULL };

	if (!w->busy)
		win_ask(w, title, text, ok, told);
}

/* what is in the folder */

static int
natural(const char *a, const char *b)
{
	const char *x = a, *y = b;
	size_t n, m;
	int r;

	while (*x && *y)
		if (isdigit((unsigned char)*x) && isdigit((unsigned char)*y)) {
			x += strspn(x, "0");
			y += strspn(y, "0");
			n = strspn(x, "0123456789");
			m = strspn(y, "0123456789");
			if (n != m)
				return n < m ? -1 : 1;
			if ((r = memcmp(x, y, n)))
				return r;
			x += n;
			y += n;
		} else if ((r = tolower((unsigned char)*x++) - tolower((unsigned char)*y++)))
			return r;
	r = (unsigned char)*x - (unsigned char)*y;
	return r ? r : strcmp(a, b);
}

/* looked up when a row is first shown: a folder may hold thousands */
static void
describe(struct fwin *w, struct ent *e)
{
	static const char *const special[][2] = { { "Desktop", "user-desktop" },
	    { "Documents", "folder-documents" }, { "Downloads", "folder-downloads" },
	    { "Pictures", "folder-pictures" }, { "Music", "folder-music" }, { "Videos", "folder-videos" } };
	size_t i;

	if (e->kind)
		return;
	e->mime = mime_of(e->name, e->mode, 0);
	if (S_ISDIR(e->mode)) {
		e->kind = "Folder";
		e->icon = "folder";
		for (i = 0; strcmp(w->dir, home()) == 0 && i < sizeof special / sizeof *special; i++)
			if (strcmp(e->name, special[i][0]) == 0)
				e->icon = special[i][1];
	} else if (strcmp(e->mime, "application/octet-stream") == 0) {
		e->kind = e->mode & 0111 ? "Unix Program" : "Document";
		e->icon = e->mode & 0111 ? "application-x-executable" : "text-x-generic";
	} else {
		e->kind = mime_kind(e->mime);
		e->icon = mime_icon(e->mime);
	}
}

static struct fwin *sorting;

static int
compare(const void *x, const void *y)
{
	const struct ent *a = x, *b = y;
	int r = 0;

	switch (sorting->sort) {
	case BYDATE:
		r = a->mtime < b->mtime ? -1 : a->mtime > b->mtime;
		break;
	case BYSIZE:
		r = (S_ISDIR(a->mode) ? -1 : a->size) < (S_ISDIR(b->mode) ? -1 : b->size) ? -1 : 1;
		if (a->size == b->size && !S_ISDIR(a->mode) == !S_ISDIR(b->mode))
			r = 0;
		break;
	case BYKIND:
		r = strcmp(a->kind, b->kind);
		break;
	}
	if (r == 0)
		r = natural(a->label ? a->label : a->name, b->label ? b->label : b->name);
	return sorting->down ? -r : r;
}

static int
status_now(void *u)
{
	struct fwin *w = u;
	char s[128], avail[32] = "";
	struct statvfs v;
	int i, n = 0;

	w->status = NULL;
	for (i = -1; (i = k_list_next(w->list, i)) >= 0; )
		n++;
	if (statvfs(w->dir, &v) == 0)
		size_text((off_t)v.f_bavail * v.f_frsize, avail, sizeof avail);
	if (n)
		snprintf(s, sizeof s, "%d of %d selected, %s available", n, w->n, avail);
	else
		snprintf(s, sizeof s, "%d item%s, %s available", w->n, w->n == 1 ? "" : "s", avail);
	k_label_set(w->foot, s);
	preview(w, 0);
	return 0;
}

static void
selected(struct kw *l)
{
	struct fwin *w = l->u;

	if (w->status == NULL)
		w->status = k_timer(0, status_now, w);
}

static int bystr(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void
forget(struct fwin *w)
{
	int i;

	for (i = 0; i < w->n; i++) {
		free(w->v[i].name);
		free(w->v[i].label);
	}
	free(w->v);
	w->v = NULL;
	w->n = 0;
}

/* the names selected stay selected */
void
win_load(struct fwin *w)
{
	const char *find = k_field_text(w->search), *p;
	const struct entry *app;
	char **keep, *key;
	struct dirent *d;
	struct stat st;
	struct ent *e;
	int i, n = 0, cap = 0, first = -1;
	DIR *dir;

	while ((dir = opendir(w->dir)) == NULL) {	/* it is gone: the one above */
		char up[PATH_MAX];

		if (strcmp(w->dir, "/") == 0)
			return;
		strlcpy(up, w->dir, sizeof up);
		key = strrchr(up, '/');
		key[key == up] = 0;
		win_go(w, up, 0);
		return;
	}
	keep = calloc(w->n + 1, sizeof *keep);
	for (i = -1; (i = k_list_next(w->list, i)) >= 0; )
		keep[n++] = strdup(w->v[i].name);
	qsort(keep, n, sizeof *keep, bystr);
	forget(w);
	while ((d = readdir(dir))) {
		p = d->d_name;
		if (strcmp(p, ".") == 0 || strcmp(p, "..") == 0 || (p[0] == '.' && !showhidden))
			continue;
		app = inapps(w) ? app_of(p) : NULL;
		if (inapps(w) && (app == NULL || app->hide))
			continue;
		if (find[0] && strcasestr(app ? app->name : p, find) == NULL)
			continue;
		if (fstatat(dirfd(dir), p, &st, 0) < 0 && fstatat(dirfd(dir), p, &st, AT_SYMLINK_NOFOLLOW) < 0)
			continue;
		if (w->n == cap && (w->v = reallocarray(w->v, cap = cap * 2 + 64, sizeof *w->v)) == NULL)
			err(1, NULL);
		e = &w->v[w->n++];
		*e = (struct ent){ .name = strdup(p), .size = st.st_size, .mtime = st.st_mtime,
		    .mode = st.st_mode };
		if (app) {
			e->label = strdup(app->name);
			e->icon = intern(app->icon);
			e->kind = "Application";
			e->mime = "application/x-desktop";
		} else if (w->sort == BYKIND)
			describe(w, e);
	}
	closedir(dir);
	sorting = w;
	qsort(w->v, w->n, sizeof *w->v, compare);
	k_list_rows(w->list, w->n);
	for (i = 0; i < w->n; i++) {
		key = w->v[i].name;
		if (w->want[0] ? strcmp(key, w->want) == 0 : bsearch(&key, keep, n, sizeof *keep, bystr) != NULL) {
			k_list_set(w->list, i, 1);
			if (first < 0)
				first = i;
		}
	}
	if (w->want[0] && first >= 0) {
		k_list_go(w->list, first);
		if (w->edit)
			k_list_edit(w->list, first);
	}
	w->want[0] = 0;
	w->edit = 0;
	for (i = 0; i < n; i++)
		free(keep[i]);
	free(keep);
	selected(w->list);
}

static int
reload_now(void *u)
{
	struct fwin *w = u;

	if (w->list->kids)	/* a name is being typed */
		return 1;
	w->reload = NULL;
	win_load(w);
	return 0;
}

void
win_later(struct fwin *w)
{
	if (w->reload == NULL)
		w->reload = k_timer(150, reload_now, w);
}

static void
changed(int fd, void *u)
{
	struct kevent ev[8];

	kevent(fd, NULL, 0, ev, 8, &(struct timespec){0});
	win_later(u);
}

void
win_select(struct fwin *w, const char *name)
{
	strlcpy(w->want, name, sizeof w->want);
	win_load(w);
}

/* the sidebar */

static void
place(const char *title, const char *icon, const char *path)
{
	struct stat st;

	if (nplaces >= (int)(sizeof places / sizeof *places) ||
	    (path && (stat(path, &st) < 0 || !S_ISDIR(st.st_mode))))
		return;
	places[nplaces] = (struct place){ .title = title, .icon = icon };
	strlcpy(places[nplaces++].path, path ? path : "", PATH_MAX);
}

/* a stick that is there already */
static int
shown(const char *dir)
{
	int i;

	for (i = 0; i < nsticks && strcmp(sticks[i].dir, dir) != 0; i++)
		;
	return i < nsticks;
}

static void
places_read(void)
{
	static const char *const own[][2] = { { "Desktop", "user-desktop" }, { "Documents", "folder-documents" },
	    { "Downloads", "folder-downloads" }, { "Pictures", "folder-pictures" }, { "Music", "folder-music" } };
	char p[PATH_MAX];
	struct statfs *m;
	const char *dir;
	size_t i;
	int n, j;

	nplaces = 0;
	place("PLACES", NULL, NULL);
	place("Home", "user-home", home());
	for (i = 0; i < sizeof own / sizeof *own; i++) {
		snprintf(p, sizeof p, "%s/%s", home(), own[i][0]);
		place(own[i][0], own[i][1], p);
	}
	place("Applications", "folder-applications", APPDIR);
	place("DEVICES", NULL, NULL);
	place("Chamesle", "drive-harddisk", "/");
	sticks_read();
	for (j = 0; j < nsticks && nplaces < (int)(sizeof places / sizeof *places); j++) {
		places[nplaces] = (struct place){ intern(sticks[j].name), "drive-removable-media", "", j + 1 };
		strlcpy(places[nplaces++].path, sticks[j].dir, PATH_MAX);
	}
	n = getmntinfo(&m, MNT_NOWAIT);
	for (j = 0; j < n; j++) {
		dir = m[j].f_mntonname;
		if (!shown(dir) && (strncmp(dir, "/media/", 7) == 0 || strncmp(dir, "/mnt/", 5) == 0 ||
		    strcmp(dir, "/mnt") == 0))
			place(intern(strrchr(dir, '/') + 1), "drive-removable-media", dir);
	}
}

static void
side_cell(struct kw *l, int row, int col, struct kcell *c)
{
	strlcpy(c->text, places[row].title, sizeof c->text);
	c->icon = places[row].icon;
	c->head = c->icon == NULL;
	if (places[row].stick && places[row].path[0])
		c->button = "eject";
}

static void
side_mark(struct fwin *w)
{
	int i;

	for (i = 0; i < nplaces && strcmp(places[i].path, w->dir); i++)
		;
	k_list_set(w->side, -1, 0);
	if (i < nplaces)
		k_list_set(w->side, i, 1);
}

static void
sides_fill(void)
{
	struct fwin *w;

	places_read();
	for (w = wins; w; w = w->up) {
		k_list_rows(w->side, nplaces);
		side_mark(w);
	}
}

/* nothing of ours may sit on a stick that is leaving */
static void
leave(const char *disk)
{
	struct fwin *w;
	size_t n;
	int i;

	for (i = 0; i < nsticks; i++) {
		if (strcmp(sticks[i].disk, disk) != 0 || (n = strlen(sticks[i].dir)) == 0)
			continue;
		for (w = wins; w; w = w->up)
			if (strncmp(w->dir, sticks[i].dir, n) == 0 && (w->dir[n] == '/' || w->dir[n] == 0))
				win_go(w, home(), 0);
	}
}

static void
mounted(const char *why, const char *dir, void *u)
{
	struct fwin *w;

	sides_fill();
	for (w = wins; w && w != u; w = w->up)
		;
	if (w && why)
		win_message(w, "It could not be opened", why);
	else if (w)
		win_go(w, dir, 1);
}

static void
ejected(const char *why, const char *disk, void *u)
{
	sides_fill();
	if (why && front)
		win_message(front, "It was not ejected", why);
}

static void
side_select(struct kw *l)
{
	struct fwin *w = l->u;
	int i = k_list_next(l, -1);

	if (i < 0)
		return;
	if (places[i].stick && !places[i].path[0])
		stick_mount(&sticks[places[i].stick - 1], mounted, w);
	/* side_mark() selects the folder we are in, which does nothing here */
	else if (places[i].path[0] && strcmp(places[i].path, w->dir))
		win_go(w, places[i].path, 1);
}

static void
side_eject(struct kw *l, int row)
{
	char disk[24];

	if (!places[row].stick)
		return;
	strlcpy(disk, sticks[places[row].stick - 1].disk, sizeof disk);
	leave(disk);
	stick_eject(disk, ejected, NULL);
}

/* plugged in or pulled out: nothing tells of it but the list of disks */
static int
plugged(void *u)
{
	static char tried[24];
	char disk[24];

	/* once: if it will not go, do not ask every two seconds */
	if (!stick_gone(disk, sizeof disk))
		tried[0] = 0;
	else if (strcmp(disk, tried) != 0) {
		strlcpy(tried, disk, sizeof tried);
		stick_eject(disk, ejected, NULL);
	}
	if (sticks_read())
		sides_fill();
	return 1;
}

static void
mounts(int fd, void *u)
{
	struct kevent ev[8];
	struct fwin *w;

	kevent(fd, NULL, 0, ev, 8, &(struct timespec){0});
	places_read();
	for (w = wins; w; w = w->up) {
		k_list_rows(w->side, nplaces);
		side_mark(w);
		win_later(w);
	}
}

/* drops: onto a folder, or into the one shown */
static int
take(struct fwin *w, const char *to, char **paths, int move)
{
	char files[PATH_MAX], **src, **dst;
	int i, n = 0;

	if (paths == NULL)
		return 1;
	if (w->busy)
		return 0;
	snprintf(files, sizeof files, "%s/files", k_trashdir());
	if (strcmp(to, files) == 0) {
		if (move)
			to_trash(w, paths);
		return 1;
	}
	while (paths[n])
		n++;
	src = calloc(n + 1, sizeof *src);
	dst = calloc(n + 1, sizeof *dst);
	for (i = 0, n = 0; paths[i]; i++)
		if (strcmp(paths[i], to) && strrchr(paths[i], '/') && strrchr(paths[i], '/')[1]) {
			src[n] = strdup(paths[i]);
			asprintf(&dst[n++], "%s%s", strcmp(to, "/") ? to : "", strrchr(paths[i], '/'));
		}
	if (n)
		job_start(w, J_PUT, src, dst, move ? OP_DRAG : OP_COPY);
	k_freepaths(src);
	k_freepaths(dst);
	return 1;
}

static int
side_drop(struct kw *l, int row, char **paths, int move)
{
	if (row < 0 || !places[row].path[0] || strcmp(places[row].path, APPDIR) == 0)
		return 0;
	return take(l->u, places[row].path, paths, move);
}

static const struct klist side_ops = { .cell = side_cell, .select = side_select, .button = side_eject,
    .drop = side_drop };

/* the list */

static void
cell(struct kw *l, int row, int col, struct kcell *c)
{
	struct fwin *w = l->u;
	struct ent *e = &w->v[row];
	char path[PATH_MAX];

	describe(w, e);
	switch (col) {
	case 0:
		strlcpy(c->text, e->label ? e->label : e->name, sizeof c->text);
		c->icon = e->icon;
		c->dim = e->name[0] == '.';
		if (w->view == KGRID && S_ISREG(e->mode) &&
		    (strcmp(e->mime, "image/png") == 0 || strcmp(e->mime, "image/jpeg") == 0)) {
			win_path(w, row, path, sizeof path);
			c->image = thumb(path, e->mtime, e->size);
		}
		break;
	case 1:
		date_text(e->mtime, c->text, sizeof c->text);
		break;
	case 2:
		if (S_ISDIR(e->mode))
			strlcpy(c->text, "--", sizeof c->text);
		else
			size_text(e->size, c->text, sizeof c->text);
		break;
	case 3:
		strlcpy(c->text, e->kind, sizeof c->text);
		break;
	}
}

static void opened(struct kw *l, int row) { open_selection(l->u); }
static void menu(struct kw *l, int row, int x, int y) { context_menu(l->u, row, x, y); }

void
win_sort(struct fwin *w, int col, int down)
{
	w->sort = col;
	w->down = down;
	k_list_sorted(w->list, col, down);
	win_load(w);
}

static void
sorted(struct kw *l, int col)
{
	struct fwin *w = l->u;

	win_sort(w, col, w->sort == col ? !w->down : col == BYDATE || col == BYSIZE);
}

static void
renamed(struct kw *l, int row, const char *name)
{
	struct fwin *w = l->u;
	char path[PATH_MAX], msg[NAME_MAX + 64];

	if (intrash(w) || inapps(w) || strcmp(name, w->v[row].name) == 0)
		return;
	win_path(w, row, path, sizeof path);
	if (op_rename(path, name) < 0) {
		snprintf(msg, sizeof msg, "“%s” could not be renamed.", w->v[row].name);
		win_message(w, msg, errno == EEXIST ? "That name is taken." :
		    errno == EINVAL ? "A name cannot be empty or have a / in it." : strerror(errno));
		return;
	}
	strlcpy(w->want, name, sizeof w->want);
	win_later(w);
}

static char **drag(struct kw *l) { return win_selected(l->u); }

static int
drop(struct kw *l, int row, char **paths, int move)
{
	struct fwin *w = l->u;
	char to[PATH_MAX];

	if (row >= 0) {
		if (!S_ISDIR(w->v[row].mode))
			return 0;
		win_path(w, row, to, sizeof to);
	} else if (inapps(w))
		return 0;
	else
		strlcpy(to, w->dir, sizeof to);
	return take(w, to, paths, move);
}

static int
lkey(struct kw *l, struct kev *e)
{
	if (e->sym == XKB_KEY_Down && e->mods == KSUPER) {
		open_selection(l->u);
		return 1;
	}
	if (e->sym != XKB_KEY_space || e->mods)
		return 0;
	preview(l->u, 1);
	return 1;
}

static const struct kcol cols[] = {
	{ "Name" }, { "Date Modified", 150, KDIM }, { "Size", 80, KRIGHT | KDIM }, { "Kind", 120, KDIM }, {0}
};
static const struct klist ops = { cols, cell, selected, opened, menu, sorted, renamed, drag, drop, lkey };

/* going places */

static void
title(struct fwin *w)
{
	k_title(w->win, intrash(w) ? "Trash" : inapps(w) ? "Applications" :
	    strcmp(w->dir, "/") == 0 ? "Chamesle" : strrchr(w->dir, '/') + 1);
}

void
win_go(struct fwin *w, const char *to, int record)
{
	char dir[PATH_MAX], msg[PATH_MAX + 64];
	struct kevent ev;
	size_t n;
	DIR *d;

	strlcpy(dir, to, sizeof dir);
	for (n = strlen(dir); n > 1 && dir[n - 1] == '/'; )
		dir[--n] = 0;
	if ((d = opendir(dir)) == NULL) {
		snprintf(msg, sizeof msg, "%s: %s", dir, strerror(errno));
		if (w->dir[0] == 0) {		/* a window has to show something */
			win_go(w, strcmp(dir, home()) ? home() : "/", 0);
			record = 0;
		}
		win_message(w, "That folder cannot be opened.", msg);
		return;
	}
	closedir(d);
	if (record && w->dir[0] && strcmp(dir, w->dir)) {
		if (w->npast == HIST) {
			free(w->past[0]);
			memmove(w->past, w->past + 1, --w->npast * sizeof *w->past);
		}
		w->past[w->npast++] = strdup(w->dir);
		while (w->nnext)
			free(w->next[--w->nnext]);
	}
	/* the old selection means nothing in the new folder */
	k_list_rows(w->list, 0);
	forget(w);
	strlcpy(w->dir, dir, sizeof w->dir);
	k_field_set(w->search, "");
	if (w->dirfd >= 0)
		close(w->dirfd);	/* which ends its events */
	if ((w->dirfd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) >= 0) {
		EV_SET(&ev, w->dirfd, EVFILT_VNODE, EV_ADD | EV_CLEAR,
		    NOTE_WRITE | NOTE_EXTEND | NOTE_ATTRIB | NOTE_LINK | NOTE_DELETE | NOTE_RENAME | NOTE_REVOKE,
		    0, 0);
		kevent(w->kq, &ev, 1, NULL, 0, NULL);
	}
	title(w);
	win_load(w);
	k_scrollto(w->scroll, 0, 0);
	side_mark(w);
	k_off(w->back, w->npast == 0);
	k_off(w->fwd, w->nnext == 0);
	k_hide(w->putback, !intrash(w));
	k_hide(w->empty, !intrash(w));
}

void
win_step(struct fwin *w, int back)
{
	char **from = back ? w->past : w->next, **to = back ? w->next : w->past, *dir;
	int *nf = back ? &w->npast : &w->nnext, *nt = back ? &w->nnext : &w->npast;

	if (*nf == 0)
		return;
	dir = from[--*nf];
	if (*nt < HIST)
		to[(*nt)++] = strdup(w->dir);
	win_go(w, dir, 0);
	free(dir);
}

void
win_up(struct fwin *w)
{
	char dir[PATH_MAX], name[NAME_MAX + 1], *s;

	if (strcmp(w->dir, "/") == 0)
		return;
	strlcpy(dir, w->dir, sizeof dir);
	s = strrchr(dir, '/');
	strlcpy(name, s + 1, sizeof name);
	s[s == dir] = 0;
	win_go(w, dir, 1);
	win_select(w, name);
}

void
win_view(struct fwin *w, int view)
{
	w->view = lastview = view;
	k_list_view(w->list, view, ICON);
	k_button_on(w->grid, view == KGRID);
	k_button_on(w->lines, view == KLIST);
}

/* the window */

static void back(struct kw *b) { win_step(b->u, 1); }
static void forward(struct kw *b) { win_step(b->u, 0); }
static void asgrid(struct kw *b) { win_view(b->u, KGRID); }
static void aslist(struct kw *b) { win_view(b->u, KLIST); }
static void search(struct kw *s) { win_load(s->u); }
static void putback(struct kw *b) { do_putback(b->u); }
static void empty(struct kw *b) { do_empty(b->u); }

/* drawn again whenever it comes to the front, which tells the menus whom they mean */
static void
mark(struct kw *k, cairo_t *cr)
{
	if (k->win->active)
		front = k->u;
}

static int
clip(struct kw *k, struct kev *e)
{
	if (e->type != KCMD || (e->cmd != KCOPY && e->cmd != KPASTE))
		return 0;
	if (e->cmd == KCOPY)
		do_copy(k->u);
	else
		do_paste(k->u);
	return 1;
}

static void
gone(struct fwin *w)
{
	struct fwin **p;

	for (p = &wins; *p != w; p = &(*p)->up)
		;
	*p = w->up;
	if (front == w)
		front = wins;
	preview_close(w);
	k_untimer(w->reload);
	k_untimer(w->status);
	k_unwatch(w->kq);
	close(w->kq);
	if (w->dirfd >= 0)
		close(w->dirfd);
	k_close(w->win);
	forget(w);
	k_freepaths(w->pending);
	while (w->npast)
		free(w->past[--w->npast]);
	while (w->nnext)
		free(w->next[--w->nnext]);
	free(w);
}

static void
closed(struct kwin *kw)
{
	struct fwin *w = kw->u;

	if (w->task == NULL)	/* Cancel first */
		gone(w);
}

static int
winkey(struct kwin *kw, struct kev *e)
{
	struct fwin *w = kw->u;

	if (e->sym != XKB_KEY_Escape || w->busy)
		return 0;
	k_field_set(w->search, "");
	win_load(w);
	k_focus(w->list);
	return 1;
}

struct fwin *
win_new(const char *dir)
{
	static int fs = -1;
	struct fwin *w = calloc(1, sizeof *w);
	struct kw *col = k_col(0, 0), *bar, *row, *right, *foot;
	struct kevent ev;

	static struct ktimer *watch;

	if (watch == NULL)
		watch = k_timer(2000, plugged, NULL);
	if (fs < 0 && (fs = kqueue()) >= 0) {
		EV_SET(&ev, 0, EVFILT_FS, EV_ADD | EV_CLEAR, 0, 0, 0);
		if (kevent(fs, &ev, 1, NULL, 0, NULL) == 0)
			k_watch(fs, mounts, NULL);
	}
	places_read();
	w->view = lastview;
	w->dirfd = -1;
	w->kq = kqueue();
	k_watch(w->kq, changed, w);
	w->win = k_window("Files", 820, 500);
	w->win->u = w;
	w->win->close = closed;
	w->win->key = winkey;
	col->u = w;
	col->draw = mark;
	col->event = clip;
	bar = k_add(col, k_bar(), 0);
	row = k_add(bar, k_row(0, 0), 0);
	w->back = k_add(row, k_iconbutton("left", back, w), 0);
	w->fwd = k_add(row, k_iconbutton("right", forward, w), 0);
	row = k_add(bar, k_row(0, 0), 0);
	w->grid = k_add(row, k_iconbutton("grid", asgrid, w), 0);
	w->lines = k_add(row, k_iconbutton("list", aslist, w), 0);
	w->putback = k_add(bar, k_button("Put Back", putback, w), 0);
	w->empty = k_add(bar, k_button("Empty Trash", empty, w), 0);
	k_add(bar, k_space(0), 1);
	w->search = k_add(bar, k_search("Search", search, w), 0);
	w->side = k_list(&side_ops, KSIDEBAR, w);
	w->list = k_list(&ops, KLIST, w);
	right = k_col(0, 0);
	w->scroll = k_add(right, k_scroll(w->list), 1);
	k_add(col, k_split(k_scroll(w->side), right, 170), 1);
	foot = k_add(col, k_foot(), 0);
	w->foot = k_add(foot, k_label("", KSMALL | KCENTER), 1);
	k_content(w->win, col);
	w->up = wins;
	wins = front = w;
	sides_fill();
	k_list_sorted(w->list, 0, 0);
	win_view(w, w->view);
	win_go(w, dir, 0);
	k_focus(w->list);
	return w;
}
