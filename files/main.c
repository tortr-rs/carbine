/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* Files: the file browser of Carbine */

#include <errno.h>
#include <stdio.h>
#include <unistd.h>

#include "../dock/dock.h"
#include "files.h"

/* the window a menu means, unless a sheet is up in it */
static struct fwin *
cur(void)
{
	return front && !front->busy ? front : NULL;
}

/* the same for what acts on files: not while a name or a search is typed */
static struct fwin *
onfiles(void)
{
	struct fwin *w = cur();

	return w && w->win->active && (w->win->focus == w->list || w->win->focus == w->side) ? w : NULL;
}

static const char *
home(void)
{
	return getenv("HOME") ? getenv("HOME") : "/";
}

static void
go_under(const char *name)
{
	char p[PATH_MAX];

	if (name)
		snprintf(p, sizeof p, "%s/%s", home(), name);
	else
		strlcpy(p, home(), sizeof p);
	if (cur())
		win_go(cur(), p, 1);
	else if (!front)
		win_new(p);
}

void
open_selection(struct fwin *w)
{
	char **v = win_selected(w);
	const struct entry *app;
	struct stat st;
	int i, many = v && v[1];

	for (i = 0; v && v[i] && !w->busy; i++) {
		if (stat(v[i], &st) == 0 && S_ISDIR(st.st_mode)) {
			if (many)
				win_new(v[i]);
			else
				win_go(w, v[i], 1);
		} else if (strncmp(v[i], APPDIR "/", sizeof APPDIR) == 0 &&
		    (app = app_of(strrchr(v[i], '/') + 1)))
			entry_run((struct entry *)app, NULL);
		else
			open_file(w, v[i], !many);
	}
	k_freepaths(v);
}

/* the trash */

static void
delete_asked(int n, void *u)
{
	struct fwin *w = u;
	char **v = w->pending;

	w->pending = NULL;
	w->busy = 0;
	if (n == 0)
		job_start(w, J_DELETE, v, NULL, 0);
	k_freepaths(v);
}

/* what is on another disk has no trash to go to: ask to delete it */
void
to_trash(struct fwin *w, char **paths)
{
	static const char *const b[] = { "Delete", "Cancel", NULL };
	char msg[PATH_MAX + 64], **far = NULL;
	int i, n = 0;

	for (i = 0; paths[i]; i++) {
		if (op_intrash(paths[i]) || k_trash(paths[i]) == 0)
			continue;
		if (errno == EXDEV) {
			far = reallocarray(far, n + 2, sizeof *far);
			far[n++] = strdup(paths[i]);
			far[n] = NULL;
		} else {
			snprintf(msg, sizeof msg, "%s: %s", paths[i], strerror(errno));
			win_message(w, "That did not go to the Trash.", msg);
		}
	}
	if (far && !w->busy) {
		if (n == 1)
			snprintf(msg, sizeof msg, "Delete “%s” at once?", strrchr(far[0], '/') + 1);
		else
			snprintf(msg, sizeof msg, "Delete %d items at once?", n);
		w->pending = far;
		win_ask(w, msg, "Its disk has no Trash. This cannot be undone.", b, delete_asked);
	} else
		k_freepaths(far);
	win_later(w);
}

static void
empty_asked(int n, void *u)
{
	struct fwin *w = u;

	w->busy = 0;
	if (n == 0)
		job_start(w, J_EMPTY, NULL, NULL, 0);
}

void
do_empty(struct fwin *w)
{
	static const char *const b[] = { "Empty Trash", "Cancel", NULL };

	if (k_trashcount() > 0)
		win_ask(w, "Empty the Trash?", "What is in it is removed for good.", b, empty_asked);
}

static void
mkparents(const char *path)
{
	char p[PATH_MAX], *s;

	strlcpy(p, path, sizeof p);
	for (s = p + 1; (s = strchr(s, '/')); *s++ = '/') {
		*s = 0;
		mkdir(p, 0777);
	}
}

void
do_putback(struct fwin *w)
{
	char **v, **src, **dst, to[PATH_MAX];
	int i, n = 0, lost = 0;

	if (!intrash(w) || (v = win_selected(w)) == NULL)
		return;
	while (v[n])
		n++;
	src = calloc(n + 1, sizeof *src);
	dst = calloc(n + 1, sizeof *dst);
	for (i = 0, n = 0; v[i]; i++)
		if (op_origin(v[i], to, sizeof to) == 0) {
			mkparents(to);
			src[n] = strdup(v[i]);
			dst[n++] = strdup(to);
		} else
			lost++;
	if (n)
		job_start(w, J_PUT, src, dst, OP_MOVE);
	else if (lost)
		win_message(w, "It cannot be put back.", "Where it came from was not written down.");
	k_freepaths(v);
	k_freepaths(src);
	k_freepaths(dst);
}

/* copying */

void
do_copy(struct fwin *w)
{
	char **v = win_selected(w), *text = NULL, *t;
	int i;

	if (v == NULL)
		return;
	for (i = 0; v[i]; i++) {
		asprintf(&t, "%s%s%s", text ? text : "", text ? "\n" : "", strrchr(v[i], '/') + 1);
		free(text);
		text = t;
	}
	k_copy(text, v);
	free(text);
	k_freepaths(v);
}

static void
pasted(char **paths, void *u)
{
	struct fwin *w = wins;
	char **dst;
	int i, n = 0;

	while (w && w != u)	/* it may be closed by now */
		w = w->up;
	if (w == NULL || w->busy || paths == NULL || intrash(w))
		return;
	while (paths[n])
		n++;
	dst = calloc(n + 1, sizeof *dst);
	for (i = 0; i < n; i++)
		asprintf(&dst[i], "%s%s", strcmp(w->dir, "/") ? w->dir : "", strrchr(paths[i], '/'));
	job_start(w, J_PUT, paths, dst, OP_COPY);
	k_freepaths(dst);
}

void
do_paste(struct fwin *w)
{
	if (!w->busy)
		k_pastefiles(pasted, w);
}

static void
duplicate(struct fwin *w)
{
	char **v = win_selected(w), **dst, to[PATH_MAX];
	int i, n = 0;

	if (v == NULL || intrash(w))
		goto out;
	while (v[n])
		n++;
	dst = calloc(n + 1, sizeof *dst);
	for (i = 0; i < n && op_unique(to, sizeof to, v[i], "copy") == 0; i++)
		dst[i] = strdup(to);
	if (i == n)
		job_start(w, J_PUT, v, dst, OP_COPY);
	k_freepaths(dst);
out:
	k_freepaths(v);
}

static void
new_folder(struct fwin *w)
{
	char p[PATH_MAX], name[32];
	int i;

	if (intrash(w))
		return;
	for (i = 1; i < 1000; i++) {
		snprintf(name, sizeof name, i == 1 ? "untitled folder" : "untitled folder %d", i);
		snprintf(p, sizeof p, "%s/%s", strcmp(w->dir, "/") ? w->dir : "", name);
		if (mkdir(p, 0777) == 0) {
			k_field_set(w->search, "");
			w->edit = 1;
			win_select(w, name);
			return;
		}
		if (errno != EEXIST)
			break;
	}
	win_message(w, "A folder could not be made here.", strerror(errno));
}

static void
compress(struct fwin *w)
{
	char **v = win_selected(w), *to;

	if (v == NULL)
		return;
	asprintf(&to, "%s/%s.zip", strcmp(w->dir, "/") ? w->dir : "", v[1] ? "Archive" : strrchr(v[0], '/') + 1);
	job_start(w, J_COMPRESS, v, &to, 0);
	free(to);
	k_freepaths(v);
}

static void
extract(struct fwin *w)
{
	char **v = win_selected(w), **src, **dst;
	const char *ext;
	int i, n = 0;

	if (v == NULL)
		return;
	while (v[n])
		n++;
	src = calloc(n + 1, sizeof *src);
	dst = calloc(n + 1, sizeof *dst);
	for (i = 0, n = 0; v[i]; i++)
		if ((ext = extension(strrchr(v[i], '/') + 1))) {
			src[n] = strdup(v[i]);
			dst[n++] = strndup(v[i], strlen(v[i]) - strlen(ext));
		}
	if (n)
		job_start(w, J_EXTRACT, src, dst, 0);
	k_freepaths(v);
	k_freepaths(src);
	k_freepaths(dst);
}

/* menus */

/* the program under the menu, by its .desktop file */
static void
mi_keep(struct kitem *i)
{
	static int shell;
	struct fwin *w = onfiles();
	char **v = w ? win_selected(w) : NULL, id[NAME_MAX + 1];

	if (v && k_programs(v)) {
		if (!shell)
			shell = sh_init(NULL, NULL);
		strlcpy(id, strrchr(v[0], '/') + 1, sizeof id);
		id[strlen(id) - 8] = 0;
		dock_ask(id, !(i->flags & KTICK));
	}
	k_freepaths(v);
}

static void mi_new(struct kitem *i) { win_new(home()); }
static void mi_folder(struct kitem *i) { if (cur()) new_folder(cur()); }
static void mi_open(struct kitem *i) { if (onfiles()) open_selection(onfiles()); }
static void mi_dup(struct kitem *i) { if (onfiles()) duplicate(onfiles()); }
static void mi_compress(struct kitem *i) { if (onfiles()) compress(onfiles()); }
static void mi_extract(struct kitem *i) { if (onfiles()) extract(onfiles()); }
static void mi_putback(struct kitem *i) { if (onfiles()) do_putback(onfiles()); }
static void mi_empty(struct kitem *i) { if (cur()) do_empty(cur()); }
static void mi_copy(struct kitem *i) { if (onfiles()) do_copy(onfiles()); }
static void mi_paste(struct kitem *i) { if (cur()) do_paste(cur()); }

static void
mi_trash(struct kitem *i)
{
	struct fwin *w = onfiles();
	char **v = w ? win_selected(w) : NULL;

	if (v)
		to_trash(w, v);
	k_freepaths(v);
}

static void
mi_rename(struct kitem *i)
{
	struct fwin *w = onfiles();

	if (w && !intrash(w))
		k_list_edit(w->list, win_row(w));
}

static void
mi_info(struct kitem *i)
{
	struct fwin *w = cur();
	char **v;
	int n;

	if (w == NULL)
		return;
	if ((v = win_selected(w)) == NULL)
		info(w->dir);
	for (n = 0; v && v[n] && n < 8; n++)
		info(v[n]);
	k_freepaths(v);
}

static void
mi_terminal(struct kitem *i)
{
	struct fwin *w = cur();
	char path[PATH_MAX];
	int r;

	if (w == NULL)
		return;
	r = win_row(w);
	if (r >= 0 && S_ISDIR(w->v[r].mode))
		win_path(w, r, path, sizeof path);
	else
		strlcpy(path, w->dir, sizeof path);
	k_spawn((char *[]){ "barrel", path, NULL });
}

static void mi_view(struct kitem *i) { if (cur()) win_view(cur(), (intptr_t)i->u); }
static void mi_sort(struct kitem *i) { if (cur()) win_sort(cur(), (intptr_t)i->u, (intptr_t)i->u == 1 || (intptr_t)i->u == 2); }
static void mi_back(struct kitem *i) { if (cur()) win_step(cur(), 1); }
static void mi_fwd(struct kitem *i) { if (cur()) win_step(cur(), 0); }
static void mi_up(struct kitem *i) { if (cur()) win_up(cur()); }
static void mi_under(struct kitem *i) { go_under(i->u); }
static void mi_goto(struct kitem *i) { if (cur()) goto_ask(cur()); }

static void
mi_apps(struct kitem *i)
{
	if (cur())
		win_go(cur(), APPDIR, 1);
}

static void
mi_trashcan(struct kitem *i)
{
	char p[PATH_MAX];

	snprintf(p, sizeof p, "%s/files", k_trashdir());
	mkparents(p);
	mkdir(p, 0700);
	if (cur())
		win_go(cur(), p, 1);
	else if (!front)
		win_new(p);
}

static void
mi_hidden(struct kitem *i)
{
	struct fwin *w;

	showhidden = !showhidden;
	i->flags = showhidden ? KTICK : 0;
	k_menus();
	for (w = wins; w; w = w->up)
		win_load(w);
}

static struct kitem sortmenu[] = {
	{ "Name", NULL, mi_sort, (void *)0 }, { "Date Modified", NULL, mi_sort, (void *)1 },
	{ "Size", NULL, mi_sort, (void *)2 }, { "Kind", NULL, mi_sort, (void *)3 }, {0}
};
static struct kitem filemenu[] = {
	{ "New Window", "n", mi_new }, { "New Folder", "Shift+n", mi_folder }, { "Open", "o", mi_open },
	{ "Close Window", "w", .id = KI_CLOSE }, { "-" },
	{ "Get Info", "i", mi_info }, { "Duplicate", "d", mi_dup }, { "Rename", NULL, mi_rename },
	{ "Compress", NULL, mi_compress }, { "Extract", NULL, mi_extract }, { "-" },
	{ "Move to Trash", "BackSpace", mi_trash }, { "Put Back", NULL, mi_putback },
	{ "Empty Trash…", "Shift+BackSpace", mi_empty }, { "-" },
	{ "Open Terminal Here", NULL, mi_terminal }, {0}
};
static struct kitem viewmenu[] = {
	{ "as Icons", "1", mi_view, (void *)KGRID }, { "as List", "2", mi_view, (void *)KLIST }, { "-" },
	{ "Sort By", .sub = sortmenu }, { "Show Hidden Files", "Shift+period", mi_hidden }, {0}
};
static struct kitem gomenu[] = {
	{ "Back", "bracketleft", mi_back }, { "Forward", "bracketright", mi_fwd },
	{ "Enclosing Folder", "Up", mi_up }, { "-" },
	{ "Home", "Shift+h", mi_under }, { "Desktop", "Shift+d", mi_under, "Desktop" },
	{ "Documents", "Shift+o", mi_under, "Documents" }, { "Downloads", "Alt+l", mi_under, "Downloads" },
	{ "Applications", "Shift+a", mi_apps }, { "Trash", NULL, mi_trashcan }, { "-" },
	{ "Go to Folder…", "Shift+g", mi_goto }, {0}
};
static struct kitem menus[] = {
	{ "File", .sub = filemenu }, { "Edit", .sub = k_editmenu }, { "View", .sub = viewmenu },
	{ "Go", .sub = gomenu }, {0}
};

static void
add(struct kitem **m, const char *title, void (*f)(struct kitem *), int off)
{
	*(*m)++ = (struct kitem){ title, NULL, f, .flags = off ? KOFF : 0 };
}

void
context_menu(struct fwin *w, int row, int x, int y)
{
	static struct kitem v[24];
	struct kitem *m = v, *sub;
	char path[PATH_MAX];
	int one, apps = strcmp(w->dir, APPDIR) == 0;

	front = w;
	if (w->busy)
		return;
	if (row < 0) {
		add(&m, "New Folder", mi_folder, intrash(w) || apps);
		add(&m, "Paste", mi_paste, intrash(w) || apps);
		add(&m, "-", NULL, 0);
		if (intrash(w))
			add(&m, "Empty Trash…", mi_empty, k_trashcount() == 0);
		add(&m, "Get Info", mi_info, 0);
		add(&m, "Open Terminal Here", mi_terminal, 0);
		*m = viewmenu[4];
		m++;
	} else {
		one = k_list_next(w->list, k_list_next(w->list, -1)) < 0;
		win_path(w, row, path, sizeof path);
		add(&m, "Open", mi_open, 0);
		if (!S_ISDIR(w->v[row].mode) && !apps && (sub = open_with(path)))
			*m++ = (struct kitem){ "Open With", .sub = sub };
		if (apps && strlen(w->v[row].name) > 8) {
			strlcpy(path, w->v[row].name, sizeof path);
			path[strlen(path) - 8] = 0;
			*m++ = (struct kitem){ "Keep in Dock", NULL, mi_keep, .flags = !one || !entry_find(path) ? KOFF : dock_kept(path) ? KTICK : 0 };
		}
		add(&m, "-", NULL, 0);
		if (intrash(w)) {
			add(&m, "Put Back", mi_putback, 0);
			add(&m, "Empty Trash…", mi_empty, 0);
		} else
			add(&m, "Move to Trash", mi_trash, apps);
		add(&m, "-", NULL, 0);
		add(&m, "Get Info", mi_info, 0);
		add(&m, "Rename", mi_rename, !one || intrash(w) || apps);
		add(&m, "Duplicate", mi_dup, intrash(w) || apps);
		add(&m, "Copy", mi_copy, 0);
		if (!intrash(w) && !apps) {
			add(&m, "Compress", mi_compress, 0);
			if (!S_ISDIR(w->v[row].mode) && extension(w->v[row].name))
				add(&m, "Extract", mi_extract, 0);
		}
		add(&m, "-", NULL, 0);
		add(&m, "Open Terminal Here", mi_terminal, 0);
	}
	*m = (struct kitem){0};
	k_popup(w->list, x, y, v, NULL, NULL);
}

/* the app */

static void
open_path(const char *path)
{
	char dir[PATH_MAX], *s;
	struct stat st;

	if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
		win_new(path);
		return;
	}
	strlcpy(dir, path, sizeof dir);
	if ((s = strrchr(dir, '/')) == NULL)
		return;
	s[s == dir] = 0;
	win_select(win_new(dir), strrchr(path, '/') + 1);
}

static void reopen(void) { win_new(home()); }
static void quit(void) { if (!jobs()) k_quit(); }	/* a copy is not cut in two */

int
main(int argc, char **argv)
{
	static struct kapp app = { "carbine-files", "Files", "system-file-manager", "The files of Chamesle",
	    menus, open_path, reopen, quit };

	return k_run(&app, argc, argv);
}
