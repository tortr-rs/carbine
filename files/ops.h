/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#include <sys/types.h>
#include <limits.h>
#include <signal.h>

enum { OP_COPY, OP_MOVE, OP_DRAG };	/* a drag moves on the same disk, else copies */
enum { CL_REPLACE, CL_KEEP, CL_STOP };

struct job {
	int	(*clash)(struct job *, const char *dst);	/* CL_ */
	void	(*tick)(struct job *, const char *path);
	volatile sig_atomic_t stop;
	off_t	done;
	char	err[PATH_MAX + 128];
};

int	op_put(struct job *, const char *src, const char *dst, int how);
int	op_remove(const char *path);
int	op_rename(const char *path, const char *name);
int	op_unique(char *out, size_t, const char *path, const char *word);
int	op_temp(char *out, size_t, const char *dst, const char *suffix);
int	op_origin(const char *trashed, char *out, size_t);
int	op_intrash(const char *path);
off_t	op_size(const char *path);
