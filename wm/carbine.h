/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#include <sys/types.h>
#include <stdint.h>
#include <wayland-server.h>

#include "swc.h"

#define nitems(a)	(sizeof(a) / sizeof((a)[0]))
#undef MAX
#undef MIN
#define MAX(a, b)	((a) > (b) ? (a) : (b))
#define MIN(a, b)	((a) < (b) ? (a) : (b))

struct win;

struct item {
	uint32_t id, parent, flags;
	char	*title, *key;
};
struct menu {
	struct item *v;
	int	 n;
};

struct app {
	struct wl_list link;		/* last used first */
	struct wl_list wins;		/* last used first */
	uint32_t id;
	char	*app_id, *name, *icon;
	pid_t	 pid;
	struct wl_client *client;	/* only if it speaks desk_app_v1 */
	struct wl_resource *res;
	int	 hidden;
	struct menu menu, next;
	int	 building;
	uint32_t sent_wins, sent_state;	/* last told to the shell */
};

struct anim {
	int	 on;
	struct swc_rectangle from, to, now;
	int	 afrom, ato, alpha;
	uint32_t start;
	void	(*done)(struct win *);
};

struct win {
	struct wl_list link;		/* of all, last used first */
	struct wl_list alink;		/* of the app's */
	struct app *app;
	struct swc_window *swc;
	uint32_t id;
	int	 minimised, zoomed, full;
	int	 desk;			/* its desktop */
	int	 scale;			/* of bar */
	struct swc_screen *on;		/* its screen, while it fills it */
	struct swc_rectangle back;	/* geometry before zoom or fullscreen */
	struct _cairo_surface *bar;
	int	 toolbar;		/* height of the one that goes on from the title bar */
	struct anim anim;
	struct swc_rectangle slot;	/* its place in the spread */
	struct swc_rectangle docked;	/* and in the dock */
};

struct scr {
	struct wl_list link;
	struct swc_screen *swc;
	int	 mirror;		/* shows the main one; no window is on it */
	struct swc_rectangle was;	/* before it was placed again */
	struct _cairo_surface *wall, *over;
	char	*wallfile;
};

enum { DESKS = 9 };

/* what zoomed is: nothing, all of the screen's usable part, or a half of it */
enum { WHOLE = 1, LEFT, RIGHT };

/* what the pointer is on in a title bar */
enum { B_NONE = -1, B_CLOSE, B_MINIMISE, B_ZOOM, B_LAST };

/* main.c */
extern struct wl_display *server;
extern char here[];			/* directory of this program */
extern int alone;			/* the installer has the screen: no way to anything else */
int	is_shell(const struct wl_client *);
void	start_part(const char *);	/* carbine-NAME */
void	start_media(const char *);	/* PlayPause, Next, ... */
void	start_command(const char *);	/* for sh */
int	start_reading(const char *);	/* and its output */
void	launcher(void);			/* the launcher, open or shut */
void	cursor(const char *);
int	can_lock(void);
void	lock(void);
void	unlock(const struct wl_client *);
void	settings_reload(void);

/* power.c */
void	power_init(void);

/* screens.c */
extern struct wl_list screens;
extern struct swc_screen *screen;	/* the main one, with bar and dock */
void	screen_come(struct swc_screen *);
void	screens_reload(void);		/* from the settings */
struct scr *screen_main(void);
struct swc_screen *screen_at(struct swc_rectangle);
struct swc_screen *pointer_screen(void);
struct swc_screen *win_screen(struct win *);
void	screens_box(int *x1, int *x2);

/* win.c */
extern struct wl_list apps, wins;
extern struct app *front;
extern struct win *focused;
extern struct win *hot;			/* pointer on its buttons */
extern int pressed;			/* and one is held down */
extern int curdesk;			/* the desktop in front, from 0 */
extern struct swc_rectangle dockplace;	/* for the next one minimised */
struct app *app_new(const char *app_id, struct wl_client *, pid_t);
void	app_describe(struct app *, const char *, const char *, const char *);
void	app_free(struct app *);
void	app_activate(struct app *);
void	app_hide(struct app *, int);
void	app_hide_others(struct app *);
void	app_quit(struct app *);
void	app_show_all(void);
void	win_new(struct swc_window *);
struct swc_rectangle win_outer(struct win *);
int	win_shown(struct win *);
const char *win_title(struct win *);
void	win_focus(struct win *);
void	win_minimise(struct win *);
void	win_restore(struct win *);
void	win_zoom(struct win *);
void	win_snap(struct win *, int);	/* WHOLE, LEFT, RIGHT, or 0: back */
void	win_next(struct app *, int);
void	win_send(struct win *, int);	/* to another desktop */
void	desk_go(int);
void	win_adopt(struct app *);
void	win_fill(struct win *);		/* its screen, once more */
void	win_usable(struct swc_screen *);	/* the bar or the dock changed */
bool	motion(uint32_t, int32_t, int32_t);
bool	button(uint32_t, uint32_t, uint32_t);
void	win_lock(void);
void	win_unlock(void);

/* frame.c */
extern const int TITLE, DIM;
void	look_init(void);
void	wallpaper(void);		/* on all screens, where it changed */
void	wallpaper_free(struct scr *);
void	frame_draw(struct win *);
void	frame_scale(struct win *, int);	/* draw it for a screen of that scale */
void	frame_free(struct win *);
int	frame_hit(struct win *, int, int);
void	names(struct win *);
void	switcher(struct app *);
void	overlay_clear(void);
void	osd_draw(const char *, int, double);	/* symbol or number, steps of 16, alpha; NULL: away */
void	shot_draw(const struct swc_rectangle *, int);

/* osd.c */
enum { OSD_SOUND, OSD_MIC, OSD_BRIGHT, OSD_DESK };
void	osd_run(const char *, int);
void	osd_desk(void);

/* shot.c */
extern int shooting;
void	shot_screen(void);
void	shot_choose(void);
void	shot_cancel(void);
void	shot_key(uint32_t);
void	shot_motion(int, int);
void	shot_button(uint32_t, uint32_t);

/* spread.c */
extern int spreading;
void	animate(struct win *, struct swc_rectangle, struct swc_rectangle, int, int,
	    void (*)(struct win *));
void	frame(uint32_t);
void	spread(int);			/* 1, 0, or -1 for the other way */
struct win *spread_at(int, int);
void	spread_hover(int, int);
void	spread_gone(struct win *);

/* shell.c */
void	shell_init(void);
void	shell_changed(void);
void	shell_reload(void);
void	shell_app(struct app *);
void	shell_app_gone(struct app *);
void	shell_minimised(struct win *);
void	shell_restored(struct win *);
struct menu *menu_of(struct app *);
void	menu_free(struct menu *);
void	choose(struct app *, uint32_t);

/* keys.c */
bool	key(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
bool	sees_cmd(struct wl_client *);
void	keys_reset(void);
