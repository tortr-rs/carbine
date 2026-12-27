/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * desk_shell_v1 for the bar and the dock; not for apps.
 */

#ifndef SHELL_H
#define SHELL_H

#include "kit.h"

enum { SFRONT = 1, SHIDDEN = 2, SSPEAKS = 4 };

struct sapp {
	uint32_t id;
	char	*app_id, *name, *icon;
	int	pid, windows, state;
	struct sapp *next;
};
struct smin {			/* a minimised window */
	uint32_t id, app;
	char	*title;
	struct smin *next;
};

extern struct sapp *sh_apps;	/* oldest first */
extern struct smin *sh_mins;
extern struct kitem *sh_menus;	/* of the app in front; u of each is its id */
extern uint32_t sh_menuapp;	/* 0: nothing in front */
extern int sh_lockable;
extern void (*sh_reloaded)(void);	/* the settings changed; set before sh_init() */

int	sh_init(void (*changed)(void), void (*chosen)(struct kitem *));	/* 0: no such global */
struct sapp *sh_app(uint32_t id);
void	sh_activate(uint32_t app);
void	sh_hide(uint32_t app);
void	sh_quit(uint32_t app);
void	sh_choose(uint32_t app, uint32_t item);
void	sh_restore(uint32_t win);
void	sh_spread(void);
void	sh_lock(void);
void	sh_unlock(void);		/* the lock program only */
void	sh_reload(void);		/* after writing the settings; any program */
void	sh_place(uint32_t win, int x, int up, int size);	/* win 0: the next one */

#endif
