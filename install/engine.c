/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "engine.h"
#include "kit.h"

enum { MOST = 1 << 20 };

struct job {
	int	fd;
	pid_t	pid;
	char	*buf;
	size_t	n;
	void	(*f)(char *, int);
	struct job *next;
};
static struct job *jobs;

static int events = -1;
static pid_t runner;			/* as it says itself, in the first line */
static char held[4096];			/* a line that has not ended yet */
static size_t nheld;

const char *
tool(const char *env, const char *def)
{
	const char *s = getenv(env);

	return s ? s : def;
}

const char *engine(void) { return tool("CARBINE_INSTALLER", "chamesle-install"); }

/* in the child: nothing of ours but in and out */
static void
become(char *const argv[], int in, int out)
{
	sigset_t none;

	setsid();
	sigemptyset(&none);
	sigprocmask(SIG_SETMASK, &none, NULL);
	signal(SIGPIPE, SIG_DFL);
	signal(SIGCHLD, SIG_DFL);
	dup2(in, 0);
	dup2(out, 1);
	closefrom(3);
	execvp(argv[0], argv);
	_exit(127);
}

static void
heard(int fd, void *u)
{
	struct job *j = u, **p;
	ssize_t n;
	int st = -1;

	if (!(j->buf = realloc(j->buf, j->n + 4097)))
		abort();
	if (j->n < MOST && (n = read(fd, j->buf + j->n, 4096)) > 0) {
		j->n += n;
		return;
	}
	j->buf[j->n] = 0;
	k_unwatch(fd);
	close(fd);
	if (j->n >= MOST)
		kill(j->pid, SIGTERM);
	waitpid(j->pid, &st, 0);
	for (p = &jobs; *p != j; p = &(*p)->next)
		;
	*p = j->next;
	j->f(j->buf, st == 0);
	free(j->buf);
	free(j);
}

void
job(char *const argv[], const char *line, void (*f)(char *, int))
{
	struct job *j = calloc(1, sizeof *j);
	int in[2], out[2];

	if (!j)
		abort();
	signal(SIGCHLD, SIG_DFL);	/* kit does not wait; we do */
	if (pipe2(in, O_CLOEXEC) < 0 || pipe2(out, O_CLOEXEC) < 0)
		err(1, "pipe");
	if (line)			/* it fits in the pipe */
		dprintf(in[1], "%s\n", line);
	if ((j->pid = fork()) == 0) {
		dup2(out[1], 2);
		become(argv, in[0], out[1]);
	}
	close(in[0]);
	close(in[1]);
	close(out[1]);
	j->fd = out[0];
	j->f = f;
	j->next = jobs;
	jobs = j;
	k_watch(j->fd, heard, j);
}

static const char *
path(void)
{
	static char s[PATH_MAX];

	snprintf(s, sizeof s, "%s/carbine-install.run", tool("XDG_RUNTIME_DIR", "/var/run"));
	return s;
}

int
run_there(void)
{
	struct stat st;

	return stat(path(), &st) == 0 && st.st_size > 0;
}

int
run_start(const char *answers, size_t n)
{
	int in[2], out;
	pid_t pid;

	run_forget();
	if ((out = open(path(), O_RDWR | O_CREAT | O_EXCL | O_APPEND | O_CLOEXEC, 0600)) < 0)
		return 0;
	/* it is the open file that is locked: until the last of the engine's programs ends */
	if (flock(out, LOCK_EX | LOCK_NB) < 0 || pipe2(in, O_CLOEXEC) < 0) {
		close(out);
		return 0;
	}
	signal(SIGCHLD, SIG_DFL);
	if ((pid = fork()) == 0) {
		dprintf(out, "pid %d\n", (int)getpid());
		become((char *[]){ (char *)engine(), "run", NULL }, in[0], out);
	}
	close(in[0]);
	close(out);
	write(in[1], answers, n);	/* shorter than the pipe; if it is gone run_poll() tells */
	close(in[1]);
	return pid > 0 && run_follow();
}

int
run_follow(void)
{
	nheld = 0;
	runner = 0;
	if (events >= 0)
		close(events);
	return (events = open(path(), O_RDONLY | O_CLOEXEC)) >= 0;
}

static void
line(char *s, void (*event)(const char *, const char *))
{
	char *rest = s;

	strsep(&rest, " ");
	if (strcmp(s, "pid") == 0 && !runner && rest)
		runner = atoi(rest);
	else
		event(s, rest ? rest : "");
}

int
run_poll(void (*event)(const char *, const char *))
{
	char buf[4096];
	ssize_t n, i;
	int over;

	if (events < 0)
		return 0;
	if (runner > 0)			/* ours, or init has it */
		waitpid(runner, NULL, WNOHANG);
	over = flock(events, LOCK_SH | LOCK_NB) == 0;	/* before reading: then nothing is missed */
	while ((n = read(events, buf, sizeof buf)) > 0)
		for (i = 0; i < n; i++)
			if (buf[i] == '\n') {
				held[nheld] = 0;
				nheld = 0;
				line(held, event);
				if (events < 0)
					return 0;
			} else if (nheld < sizeof held - 1)
				held[nheld++] = buf[i];
	if (over && nheld) {		/* it ended in the middle of one */
		held[nheld] = 0;
		nheld = 0;
		line(held, event);
	}
	return !over;
}

void
run_stop(void)
{
	if (runner > 1)
		kill(runner, SIGTERM);
}

void
run_forget(void)
{
	if (events >= 0)
		close(events);
	events = -1;
	unlink(path());
}
