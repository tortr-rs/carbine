/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#include <limits.h>

#define NSTICK	16

struct stick {
	char	disk[24], dev[32];	/* da0, da0s1 */
	char	name[64];		/* its label, or what it is */
	char	fs[12];			/* what the label says it holds, or "" */
	char	dir[PATH_MAX];		/* mounted there, or "" */
};

extern struct stick sticks[NSTICK];
extern int nsticks;

/* conf: kern.geom.conftxt.  used: devices the system runs from, a space around each. */
int	sticks_parse(const char *conf, const char *used, const char *kinds, struct stick *, int max);
int	sticks_read(void);		/* 1: not what it was */
int	stick_gone(char *disk, size_t);	/* pulled out while mounted */
/* done gets NULL, or what went wrong; mounted, the stick's dir is set */
void	stick_mount(const struct stick *, void (*done)(const char *, const char *dir, void *), void *u);
void	stick_eject(const char *disk, void (*done)(const char *, const char *disk, void *), void *u);
