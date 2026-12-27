/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "../kit/shell.h"

struct status {
	int	volume, mute;		/* volume -1: no mixer */
	int	light;			/* of the screen, -1: not to be changed */
	int	battery;		/* -1: none */
	int	plugged, minutes;	/* minutes left, -1: unknown */
	int	net;			/* 0 none, 1 wired, 2 wireless */
	char	nets[8][96];		/* a line for each interface */
	int	nnets;
};

extern struct status st;
int	status_read(void);		/* 1: something changed */
int	battery_warn(int life, int plugged);	/* 0, or the 10 or 5 it has just come to */
int	net_news(const char *now, char *was, size_t n, int sure);	/* 1: joined; -1: gone, was tells which */
int	status_levels(void);		/* the same for volume and light only */

void	about_computer(void);
void	about_app(const char *name, const char *icon);
void	wifi_menu(struct kitem *, int max);
