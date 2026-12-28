/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#ifndef KIT_H
#define KIT_H

#include <pango/pangocairo.h>
#include <stddef.h>
#include <stdint.h>

struct kw;
struct kwin;
struct ktimer;

/*
 * Menus: arrays that end with {0}.  Change title or flags in place, then call
 * k_menus() for the bar's.  A key has Cmd implied: "s", "Shift+s", "comma";
 * after any of "Shift+", "Alt+", "Ctrl+" in that order, an xkb keysym name.
 */
enum { KOFF = 1, KTICK = 2, KSLIDER = 4 };	/* slider: u is an int *, 0 to 100; f on each change */
enum {			/* kitem.id of what the compositor does itself */
	KI_ABOUT = 0xff000001, KI_HIDE, KI_HIDEOTHERS, KI_SHOWALL, KI_QUIT,
	KI_CLOSE = 0xff000007, KI_MINIMISE, KI_ZOOM
};

struct kitem {
	const char *title;		/* "-" is a line */
	const char *key;
	void	(*f)(struct kitem *);
	void	*u;
	struct kitem *sub;
	int	flags;
	uint32_t id;			/* 0, or KI_ */
	const char *mark[2];		/* symbols at the right, the last one outermost */
};

extern struct kitem k_editmenu[];	/* Undo to Select All, for the focused widget */

/*
 * An app.  k_run() hands the files on the command line to open(), or calls
 * reopen() if there are none, and returns when k_quit() is called.  One
 * process serves each id: a second one hands its files to the first and exits.
 */
struct kapp {
	const char *id;			/* the .desktop name */
	const char *name;
	const char *icon;
	const char *about;		/* text of the About box */
	struct kitem *menus;		/* File, Edit...; not the app's own, not Window */
	void	(*open)(const char *path);
	void	(*reopen)(void);	/* no window is open: open the usual one */
	void	(*quit)(void);		/* asked to quit; NULL: k_quit() */
};

int	k_run(struct kapp *, int argc, char **argv);
void	k_quit(void);
void	k_menus(void);

/* the loop, for programs that are no app */
void	k_init(const char *id);
int	k_loop(void);

struct ktimer *k_timer(int ms, int (*f)(void *), void *u);	/* again while f returns 1 */
void	k_untimer(struct ktimer *);
void	k_watch(int fd, void (*f)(int fd, void *u), void *u);	/* readable or closed */
void	k_unwatch(int fd);
uint32_t k_now(void);						/* ms */
/* sound and the screen's light, 0 to 100, -1: there is none; -lmixer */
int	k_volume(int *mute);
void	k_volume_set(int volume, int mute);
int	k_brightness(void);
void	k_brightness_set(int);
int	k_spawn(char *const argv[]);				/* detached; 0 or -1 */

/* events */
enum {
	KDOWN, KUP, KMOVE,		/* x y button clicks mods; KMOVE also while held */
	KENTER, KLEAVE,
	KSCROLL,			/* dx dy */
	KKEY,				/* sym text mods */
	KFOCUS, KBLUR,
	KCMD,				/* cmd */
	KFRAME,				/* time; asked for with k_animate() */
	KDRAGOVER, KDRAGLEAVE, KDROP	/* x y paths move; return 1 to accept */
};
enum { KSHIFT = 1, KCTRL = 2, KALT = 4, KSUPER = 8 };
enum { KUNDO = 1, KREDO, KCUT, KCOPY, KPASTE, KDELETE, KSELALL };

struct kev {
	int	type;
	double	x, y;			/* in the widget */
	double	dx, dy;
	int	button;			/* 1 left, 2 middle, 3 right */
	int	clicks;
	unsigned mods;
	uint32_t sym;			/* xkb keysym */
	char	text[16];		/* what the key types, or "" */
	int	cmd;
	uint32_t time;
	char	**paths;		/* KDROP only; ends with NULL */
	int	move;
	int	programs;		/* drags: .desktop files and nothing else */
};

/*
 * Widgets.  Put struct kw first in your own.  draw() has its origin at the
 * widget's corner and is clipped to it; event() returns 1 if it used it, and
 * then gets every KMOVE until KUP.  k_new() gives size zeroed bytes.
 */
enum { KARROW, KIBEAM, KRESIZEH };

struct kw {
	int	x, y, w, h;		/* in the window; set by the parent */
	int	minw, minh;		/* natural size; set by the widget */
	int	flex;			/* share of what is left over */
	unsigned hidden:1, off:1, canfocus:1, hover:1, focus:1, anim:1;
	int	cursor;
	struct kwin *win;
	struct kw *up, *kids, *next;
	void	(*draw)(struct kw *, cairo_t *);
	int	(*event)(struct kw *, struct kev *);
	void	(*layout)(struct kw *);
	void	(*free)(struct kw *);
	void	*u;
};

void	*k_new(size_t size);
struct kw *k_add(struct kw *up, struct kw *w, int flex);	/* returns w */
void	k_remove(struct kw *);					/* and free */
void	k_dirty(struct kw *);
void	k_dirtyrect(struct kw *, int x, int y, int w, int h);
void	k_relayout(struct kw *);	/* its natural size changed */
void	k_hide(struct kw *, int);
void	k_off(struct kw *, int);	/* grey */
void	k_focus(struct kw *);
void	k_animate(struct kw *);		/* one KFRAME before the next picture */
void	k_visible(struct kw *, int *x, int *y, int *w, int *h);	/* part inside k_scroll() */
void	k_reveal(struct kw *, int x, int y, int w, int h);	/* scroll there */

struct kw *k_row(int gap, int pad);
struct kw *k_col(int gap, int pad);
struct kw *k_bar(void);			/* toolbar, in one piece with the title bar */
struct kw *k_foot(void);		/* the same at the foot of a window, for a line of text */
struct kw *k_space(int size);		/* 0: takes what is left */
struct kw *k_split(struct kw *left, struct kw *right, int width);
struct kw *k_scroll(struct kw *);	/* child as big as its minw, minh */
void	k_scrollto(struct kw *scroll, int x, int y);
void	k_scroll_always(struct kw *scroll);	/* the bar at the right stays, empty when all fits */

struct kw *k_label(const char *, int style);
void	k_label_set(struct kw *, const char *);
struct kw *k_button(const char *, void (*f)(struct kw *), void *u);
struct kw *k_iconbutton(const char *symbol, void (*f)(struct kw *), void *u);	/* in k_row(0, 0): joined */
void	k_button_on(struct kw *, int);	/* pressed in */
void	k_button_key(struct kw *, int);	/* 1: blue, answers Return; 2: answers Escape */
struct kw *k_progress(void);
void	k_progress_set(struct kw *, int percent);	/* -1: busy, no end known */

/* f is called when the user changes them; space and the arrows do too */
struct kw *k_check(const char *, int on, void (*f)(struct kw *), void *u);
struct kw *k_radio(const char *, int on, void (*f)(struct kw *), void *u);	/* its siblings go off */
int	k_checked(struct kw *);
void	k_check_set(struct kw *, int on);
struct kw *k_slider(int min, int max, int value, void (*f)(struct kw *), void *u);
int	k_value(struct kw *);
void	k_slider_set(struct kw *, int);
struct kw *k_popupbutton(const char *const *items,	/* ends with NULL; copied */
	    int chosen, void (*f)(struct kw *), void *u);
int	k_chosen(struct kw *);
void	k_choose(struct kw *, int);

struct kw *k_field(const char *hint, void (*change)(struct kw *),
	    void (*enter)(struct kw *), void *u);
struct kw *k_search(const char *hint, void (*change)(struct kw *), void *u);
const char *k_field_text(struct kw *);
void	k_field_secret(struct kw *);	/* a new field: dots, no copy, wiped */
void	k_field_set(struct kw *, const char *);
void	k_field_select(struct kw *, int from, int to);	/* bytes; to -1: the end */

/*
 * List and icon grid, one widget with two views.  Goes inside k_scroll().
 * cell() fills in one cell; in the grid only column 0 is asked for.
 */
enum { KLIST, KSIDEBAR, KGRID };

struct kcol {
	const char *title;		/* all NULL: no header */
	int	width;			/* 0: what is left */
	int	style;			/* KRIGHT, KDIM */
};
struct kcell {
	char	text[256];
	const char *icon;		/* name or path, in KSIDEBAR also a symbol; kept until the next cell() */
	cairo_surface_t *image;		/* or this, not freed */
	const char *button;	/* KSIDEBAR: a symbol at the right that can be clicked */
	unsigned head:1, dim:1;		/* heading: not selectable */
};
struct klist {
	const struct kcol *cols;	/* ends with {0}; NULL: one */
	void	(*cell)(struct kw *, int row, int col, struct kcell *);
	void	(*select)(struct kw *);
	void	(*open)(struct kw *, int row);		/* double click */
	void	(*menu)(struct kw *, int row, int x, int y);	/* right click; row -1: none */
	void	(*sort)(struct kw *, int col);		/* title clicked */
	void	(*rename)(struct kw *, int row, const char *);
	char	**(*drag)(struct kw *);			/* malloced paths of the selection */
	int	(*drop)(struct kw *, int row, char **paths, int move);	/* paths NULL: may I? */
	int	(*key)(struct kw *, struct kev *);	/* before the list's own keys */
	void	(*button)(struct kw *, int row);	/* of the cell, clicked */
};

struct kw *k_list(const struct klist *, int view, void *u);
void	k_list_rows(struct kw *, int n);	/* new contents; clears the selection */
void	k_list_view(struct kw *, int view, int icon);
void	k_list_sorted(struct kw *, int col, int down);
int	k_list_isset(struct kw *, int row);
int	k_list_next(struct kw *, int row);	/* first selected after row, or -1 */
void	k_list_set(struct kw *, int row, int on);	/* row -1: all */
void	k_list_go(struct kw *, int row);	/* select only this and show it */
void	k_list_edit(struct kw *, int row);	/* rename in place */

/* windows */
struct kwin {
	int	w, h;
	int	scale;
	int	active;
	struct kw *root;
	struct kw *focus, *was;		/* was: before the sheet came */
	void	(*close)(struct kwin *);	/* NULL: k_close() */
	int	(*key)(struct kwin *, struct kev *);	/* what no widget used */
	void	(*fit)(struct kwin *, int *w, int *h);	/* change a size it is about to get, as to whole lines */
	void	*u;
	struct ksurf *s;
};

struct kwin *k_window(const char *title, int w, int h);
void	k_title(struct kwin *, const char *);
void	k_resize(struct kwin *, int w, int h);	/* nothing while it fills the screen */
void	k_content(struct kwin *, struct kw *);
void	k_close(struct kwin *);
int	k_nwins(void);

/* layer: 0 background, 1 bottom, 2 top, 3 overlay; edges: 1 top 2 bottom 4 left 8 right */
struct kwin *k_layer(const char *name, int layer, int edges, int w, int h,
	    int zone, int keyboard);
void	k_layer_size(struct kwin *, int w, int h, int zone);

struct kmode { int w, h, hz, best, now; };	/* hz: of a thousandth, as 59940 */
struct kscreen {
	char	name[32];		/* "eDP-1" */
	int	scale, wmm, hmm, nmodes;	/* wmm hmm: 0 if it does not say */
	struct kmode *modes;
	struct kscreen *next;
	struct wl_output *wl;
	uint32_t id, bit;
};
extern struct kscreen *k_screens;	/* in no order, see k_screenorder() */
extern void (*k_screenschanged)(void);	/* one came, went or changed */
/* a layer that goes when its screen does; the others move to another one */
struct kwin *k_layer_on(struct kscreen *, const char *name, int layer, int edges,
	    int w, int h, int zone, int keyboard);
void	k_input(struct kwin *, int x, int y, int w, int h);	/* rest lets clicks through */
const char *k_output(struct kwin *);	/* "eDP-1"; "" if unknown */
int	k_resolution(struct kwin *, int *w, int *h);	/* of its screen; 0: unknown */

/* menu at x y of w; the array must live until it closes */
void	k_popup(struct kw *, int x, int y, struct kitem *, void (*closed)(void *), void *u);
void	k_unpopup(void);
int	k_popup_sliding(void);		/* somebody holds its slider */
void	k_popup_dirty(void);		/* what its items show changed; not their size */

/* over the window, one at a time; done gets the number of the button, from 0 */
void	k_alert(struct kwin *, const char *title, const char *text,
	    const char *const *buttons,	/* the default first; ends with NULL */
	    void (*done)(int, void *), void *u);
void	k_sheet(struct kwin *, struct kw *, int w, int h);
void	k_unsheet(struct kwin *);
void	k_askfile(struct kwin *, int save, const char *path,	/* where to start, or NULL */
	    void (*done)(const char *path, void *), void *u);	/* NULL: cancelled */

/* clipboard and drags; paths may be NULL.  k_drag() only from KMOVE */
void	k_copy(const char *text, char **paths);
void	k_paste(void (*f)(const char *text, void *u), void *u);
void	k_select(const char *text);			/* what the middle button pastes */
void	k_pasteselected(void (*f)(const char *text, void *u), void *u);
void	k_pastefiles(void (*f)(char **paths, void *u), void *u);	/* NULL: none */
int	k_drag(struct kw *, char **paths, const char *icon);
int	k_programs(char **paths);	/* .desktop files and nothing else */
void	k_freepaths(char **);

/* the trash; k_trash() wants a whole path, and fails with EXDEV for one on another disk */
const char *k_trashdir(void);		/* files/ and info/ are in it */
int	k_trash(const char *path);
int	k_trashcount(void);
int	k_trashempty(void);			/* for good: ask first */

/* drawing */
const char *k_datadir(void);		/* where our own files are */
/* one of our programs: beside this one, installed, or as built in dir */
const char *k_program(const char *dir, const char *name);
cairo_surface_t *k_picture(const char *file);	/* PNG or JPEG, or NULL */
/* a JPEG made smaller while read, but still covering w by h; an SVG drawn for just that */
cairo_surface_t *k_picture_at(const char *file, int w, int h);

/*
 * ~/.config/carbine/settings, lines "key value".  Read on first use and by
 * k_confload(); k_confset() writes at once, NULL removes, -1 is failure.
 */
void	k_confload(void);
const char *k_conf(const char *key);		/* NULL: not set */
int	k_confnum(const char *key, int def, int min, int max);
int	k_confset(const char *key, const char *value);
/* order: which of names is where, left to right; the return value: which is the main one */
int	k_screenbuiltin(const char *name);	/* the panel of a laptop */
int	k_screenorder(const char *const names[], int n, int order[]);
enum { KBOLD = 1, KSMALL = 2, KLARGE = 4, KMONO = 8, KCENTER = 16, KRIGHT = 32,
	KWRAP = 64, KDIM = 128, KMEDIUM = 256 };
enum kcolor { KC_BG, KC_BASE, KC_SIDE, KC_LINE, KC_TEXT, KC_DIM, KC_ACCENT,
	KC_SEL, KC_SELOFF, KC_SELTEXT };

void	k_color(cairo_t *, enum kcolor);
void	k_rrect(cairo_t *, double x, double y, double w, double h, double r);
void	k_shadow(cairo_t *, double x, double y, double w, double h, double r,
	    double size, double alpha);
int	k_text(cairo_t *, const char *, int x, int y, int w, int style);	/* y: top; w 0: any; the width */
void	k_textsize(const char *, int style, int wrap, int *w, int *h);
PangoLayout *k_layout(int style);			/* unref it */
void	k_icon(cairo_t *, const char *name, double x, double y, double size);
void	k_symbol(cairo_t *, const char *name, double x, double y, double size);	/* in the current colour */
int	k_iconpath(const char *name, int size, char *path, size_t n);	/* 0: none */
cairo_surface_t *k_iconimg(const char *name, int size, int scale);	/* cached; NULL: none */

#endif
