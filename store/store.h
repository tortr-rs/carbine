/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#include <sys/types.h>

#include "../kit/kit.h"
#include "repo.h"

struct job {
	pid_t	pid;
	int	fd;
	char	*out;			/* all it wrote, ends with 0; freed after done */
	size_t	len, cap;
	void	(*watch)(struct job *);	/* while it runs */
	void	(*done)(struct job *, int ok);
	void	*u;
	struct job *next;
};

struct job *job_run(char *const argv[], void (*done)(struct job *, int), void *u);	/* NULL: not started */
