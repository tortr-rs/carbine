/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#include <sys/stat.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>

#include "../kit/kit.h"
#include "ops.h"

#define APPDIR	"/usr/local/share/applications"
#define HIST	64

struct ent {
	char	*name, *label;		/* label: an application's own name */
	const char *icon, *kind, *mime;	/* filled in when first shown */
	off_t	size;
	time_t	mtime;
	mode_t	mode;
};

struct task;

struct fwin {
	struct kwin *win;
	struct kw *list, *scroll, *side, *foot, *search, *back, *fwd, *grid, *lines, *putback, *empty;
	char	dir[PATH_MAX];
	char	*past[HIST], *next[HIST];
	int	npast, nnext;
	struct ent *v;
	int	n;
	int	view, sort, down;
	int	kq, dirfd, busy;	/* busy: a sheet is up or a job runs */
	struct ktimer *reload, *status;
	char	want[NAME_MAX + 1];	/* to select after the next reading */
	int	edit;			/* and to rename */
	char	**pending;		/* what a question is about */
	struct task *task;
	struct fwin *up;
};

extern struct fwin *wins, *front;
extern int showhidden;

/* win.c */
struct fwin *win_new(const char *dir);
void	win_go(struct fwin *, const char *dir, int record);
void	win_step(struct fwin *, int back);
void	win_up(struct fwin *);
void	win_load(struct fwin *);
void	win_later(struct fwin *);
void	win_view(struct fwin *, int view);
void	win_sort(struct fwin *, int col, int down);
void	win_select(struct fwin *, const char *name);
char	**win_selected(struct fwin *);		/* k_freepaths() */
void	win_path(struct fwin *, int row, char *, size_t);
int	win_row(struct fwin *);			/* the one selected, or -1 */
void	win_message(struct fwin *, const char *title, const char *text);
void	win_ask(struct fwin *, const char *title, const char *text, const char *const *buttons,
	    void (*done)(int, void *));
int	intrash(struct fwin *);

/* main.c */
void	open_selection(struct fwin *);
void	context_menu(struct fwin *, int row, int x, int y);
void	to_trash(struct fwin *, char **paths);

/* job.c */
enum { J_PUT, J_DELETE, J_EMPTY, J_EXTRACT, J_COMPRESS };
void	job_start(struct fwin *, int kind, char **src, char **dst, int how);
int	jobs(void);

/* open.c */
const char *mime_of(const char *path, mode_t mode, int look);
const char *mime_icon(const char *mime);
const char *mime_kind(const char *mime);
const char *extension(const char *name);	/* of an archive, or NULL */
void	open_file(struct fwin *, const char *path, int ask);
struct kitem *open_with(const char *path);
const struct entry *app_of(const char *name);

/* thumb.c */
cairo_surface_t *thumb(const char *path, time_t mtime, off_t size);	/* NULL: not yet */

/* panel.c */
void	preview(struct fwin *, int toggle);
void	info(const char *path);
void	goto_ask(struct fwin *);
void	size_text(off_t, char *, size_t);
void	date_text(time_t, char *, size_t);
void	preview_close(struct fwin *);
void	do_copy(struct fwin *);
void	do_paste(struct fwin *);
void	do_putback(struct fwin *);
void	do_empty(struct fwin *);
