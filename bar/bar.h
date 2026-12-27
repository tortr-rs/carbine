/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "../kit/shell.h"

struct status {
	int	volume, mute;		/* volume -1: no mixer */
	int	battery;		/* -1: none */
	int	plugged, minutes;	/* minutes left, -1: unknown */
	int	net;			/* 0 none, 1 wired, 2 wireless */
	char	nets[8][96];		/* a line for each interface */
	int	nnets;
};

extern struct status st;
int	status_read(void);		/* 1: something changed */
void	status_volume(int volume, int mute);

void	about_computer(void);
void	about_app(const char *name, const char *icon);
void	wifi_menu(struct kitem *, int max);
