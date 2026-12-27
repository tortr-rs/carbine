/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * Programs run beside the window.  They write into a file without a name,
 * not a pipe: mag goes on if we are gone.
 */

#include <sys/wait.h>
#include <err.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "store.h"

static struct job *jobs;
static struct ktimer *timer;

static void
drain(struct job *j)
{
	ssize_t r;

	for (;;) {
		if (j->cap - j->len < 65536) {
			j->cap = j->cap * 2 + 131072;
			if ((j->out = realloc(j->out, j->cap)) == NULL)
				err(1, NULL);
		}
		r = pread(j->fd, j->out + j->len, j->cap - j->len - 1, j->len);
		if (r <= 0)
			break;
		j->len += r;
	}
	j->out[j->len] = 0;
}

static int
poll_jobs(void *u)
{
	struct job **p = &jobs, *j;
	int st;

	while ((j = *p)) {
		pid_t got = waitpid(j->pid, &st, WNOHANG);

		drain(j);
		if (j->watch)
			j->watch(j);
		if (got == 0) {
			p = &j->next;
			continue;
		}
		*p = j->next;
		close(j->fd);
		/* done may start the next one, at the head */
		j->done(j, got == j->pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
		free(j->out);
		free(j);
		p = &jobs;
	}
	if (jobs == NULL) {
		while (waitpid(-1, &st, WNOHANG) > 0)	/* what was opened and has ended */
			;
		timer = NULL;
		return 0;
	}
	return 1;
}

struct job *
job_run(char *const argv[], void (*done)(struct job *, int), void *u)
{
	extern char **environ;
	struct sigaction dfl = { .sa_handler = SIG_DFL };
	posix_spawn_file_actions_t a;
	posix_spawnattr_t at;
	const char *tmp = getenv("TMPDIR");
	char path[1024];
	sigset_t def;
	struct job *j = k_new(sizeof *j);
	int e;

	sigaction(SIGCHLD, &dfl, NULL);		/* kit does not wait; we do */
	snprintf(path, sizeof path, "%s/magazine.XXXXXX", tmp && *tmp ? tmp : "/tmp");
	if ((j->fd = mkostemp(path, O_CLOEXEC)) < 0) {
		warn("%s", path);
		free(j);
		return NULL;
	}
	unlink(path);
	sigemptyset(&def);
	sigaddset(&def, SIGPIPE);
	posix_spawn_file_actions_init(&a);
	posix_spawn_file_actions_addopen(&a, 0, "/dev/null", O_RDONLY, 0);
	posix_spawn_file_actions_adddup2(&a, j->fd, 1);
	posix_spawn_file_actions_adddup2(&a, j->fd, 2);
	posix_spawnattr_init(&at);
	posix_spawnattr_setsigdefault(&at, &def);
	posix_spawnattr_setpgroup(&at, 0);
	posix_spawnattr_setflags(&at, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF);
	e = posix_spawnp(&j->pid, argv[0], &a, &at, argv, environ);
	posix_spawn_file_actions_destroy(&a);
	posix_spawnattr_destroy(&at);
	if (e) {
		warnx("%s: %s", argv[0], strerror(e));
		close(j->fd);
		free(j);
		return NULL;
	}
	j->done = done;
	j->u = u;
	j->next = jobs;
	jobs = j;
	if (timer == NULL)
		timer = k_timer(100, poll_jobs, NULL);
	return j;
}
