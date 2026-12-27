/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/*
 * What takes long runs in a child, which tells over a pipe how far it is and
 * asks about names that are taken.  The window has a sheet with Cancel.
 */

#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <unistd.h>

#include "files.h"

struct task {
	struct fwin *w;
	pid_t	pid;
	int	in, out, kind, percent, up;
	struct kw *bar, *text;
	struct ktimer *show;
	char	what[NAME_MAX + 64], err[PATH_MAX + 160];
	char	buf[2 * PATH_MAX + 256];
	size_t	n;
};

static int running;

int jobs(void) { return running; }

/* in the child */

static struct job job;
static int up = 3, down = 4;		/* to and from the parent */
static off_t total;

static void
say(const char *fmt, ...)
{
	char buf[2 * PATH_MAX + 256];
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	write(up, buf, MIN(n + 1, (int)sizeof buf));
}

static int
clash(struct job *j, const char *dst)
{
	char c;

	say("C%s", dst);
	return read(down, &c, 1) == 1 && c != 's' && !j->stop ? c == 'r' ? CL_REPLACE : CL_KEEP : CL_STOP;
}

static void
tick(struct job *j, const char *path)
{
	static uint32_t last;
	uint32_t now = k_now();

	if (now - last < 100)
		return;
	last = now;
	say("P%d", total > 0 ? (int)(MIN(j->done, total) * 100 / total) : -1);
}

static void stopped(int sig) { job.stop = 1; }

static int
tar(char **argv)
{
	extern char **environ;
	int status, e;
	pid_t pid;

	if ((e = posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ))) {
		errno = e;
		return -1;
	}
	while (waitpid(pid, &status, 0) < 0) {
		if (errno != EINTR)
			return -1;
		if (job.stop)
			kill(pid, SIGTERM);
	}
	errno = EIO;
	return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : -1;
}

/* the new folder is ours alone until tar has filled it */
static void
extract(const char *src, const char *dst)
{
	char to[PATH_MAX];

	if (op_unique(to, sizeof to, dst, NULL) < 0 || mkdir(to, 0777) < 0)
		snprintf(job.err, sizeof job.err, "%s: %s", dst, strerror(errno));
	else if (tar((char *[]){ "tar", "-xf", (char *)src, "-C", to, NULL }) < 0) {
		snprintf(job.err, sizeof job.err, "“%s” could not be extracted.", strrchr(src, '/') + 1);
		op_remove(to);
	}
}

static void
compress(char **src, const char *dst)
{
	char tmp[PATH_MAX], to[PATH_MAX], dir[PATH_MAX], **v;
	int i, n;

	for (n = 0; src[n]; n++)
		;
	v = calloc(n + 7, sizeof *v);
	strlcpy(dir, src[0], sizeof dir);
	*strrchr(dir, '/') = 0;
	if (op_temp(tmp, sizeof tmp, dst, ".zip") < 0)
		goto bad;
	memcpy(v, (char *[]){ "tar", "-caf", tmp, "-C", dir[0] ? dir : "/", "--" }, 6 * sizeof *v);
	for (i = 0; i < n; i++)	/* ./ so that no name is an option or an @archive */
		asprintf(&v[6 + i], "./%s", strrchr(src[i], '/') + 1);
	if (tar(v) < 0 || op_unique(to, sizeof to, dst, NULL) < 0 || rename(tmp, to) < 0) {
		unlink(tmp);
		goto bad;
	}
	return;
bad:
	snprintf(job.err, sizeof job.err, "The archive could not be made.");
}

static void
child(int kind, char **src, char **dst, int how)
{
	struct sigaction sa = { .sa_handler = stopped }, dfl = { .sa_handler = SIG_DFL };
	int i;

	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGCHLD, &dfl, NULL);
	job.clash = clash;
	job.tick = tick;
	switch (kind) {
	case J_PUT:
		for (i = 0; src[i]; i++)
			total += op_size(src[i]);
		for (i = 0; src[i] && !job.stop && !job.err[0]; i++)
			op_put(&job, src[i], dst[i], how);
		break;
	case J_DELETE:
		for (i = 0; src[i] && !job.stop; i++)
			if (op_remove(src[i]) < 0)
				snprintf(job.err, sizeof job.err, "%s: %s", src[i], strerror(errno));
		break;
	case J_EMPTY:
		if (k_trashempty() < 0)
			snprintf(job.err, sizeof job.err, "Some of it could not be removed.");
		break;
	case J_EXTRACT:
		for (i = 0; src[i] && !job.stop; i++)
			extract(src[i], dst[i]);
		break;
	case J_COMPRESS:
		compress(src, dst[0]);
		break;
	}
	if (job.err[0] && !job.stop)
		say("E%s", job.err);
	_exit(0);
}

/* in the parent */

static void
cancel(struct kw *b)
{
	struct task *t = b->u;

	kill(t->pid, SIGTERM);
	write(t->out, "s", 1);
}

static int
show(void *u)
{
	struct task *t = u;
	struct kw *col = k_col(8, 20), *row = k_row(12, 0);

	t->show = NULL;
	t->up = 1;
	k_add(col, t->text = k_label(t->what, KBOLD), 0);
	k_add(row, t->bar = k_progress(), 1);
	k_progress_set(t->bar, t->percent);
	k_button_key(k_add(row, k_button("Cancel", cancel, t), 0), 2);
	k_add(col, row, 0);
	k_sheet(t->w->win, col, 420, 90);
	return 0;
}

static void
unshow(struct task *t)
{
	k_untimer(t->show);
	t->show = NULL;
	if (t->up)
		k_unsheet(t->w->win);
	t->up = 0;
}

static void
answered(int n, void *u)
{
	struct task *t = u;

	write(t->out, n == 0 ? "k" : n == 2 ? "r" : "s", 1);
	show(t);
}

static void
record(struct task *t, char *s)
{
	static const char *const b[] = { "Keep Both", "Stop", "Replace", NULL };
	char msg[NAME_MAX + 96];

	if (s[0] == 'P') {
		t->percent = atoi(s + 1);
		if (t->up)
			k_progress_set(t->bar, t->percent);
	} else if (s[0] == 'E')
		strlcpy(t->err, s + 1, sizeof t->err);
	else if (s[0] == 'C') {
		unshow(t);
		snprintf(msg, sizeof msg, "“%s” is already there.", strrchr(s + 1, '/') + 1);
		k_alert(t->w->win, msg, "Keep both, stop, or replace the one there with the one you are putting in?",
		    b, answered, t);
	}
}

static void
heard(int fd, void *u)
{
	struct task *t = u;
	struct fwin *w = t->w;
	ssize_t r;
	char *end;

	if ((r = read(fd, t->buf + t->n, sizeof t->buf - t->n)) > 0) {
		t->n += r;
		while ((end = memchr(t->buf, 0, t->n))) {
			record(t, t->buf);
			t->n -= end + 1 - t->buf;
			memmove(t->buf, end + 1, t->n);
		}
		if (t->n == sizeof t->buf)
			t->n = 0;
		return;
	}
	if (r < 0 && errno == EINTR)
		return;
	k_unwatch(fd);
	close(t->in);
	close(t->out);
	unshow(t);
	running--;
	w->task = NULL;
	w->busy = 0;
	if (t->err[0])
		win_message(w, "That did not work.", t->err);
	free(t);
	win_later(w);
}

void
job_start(struct fwin *w, int kind, char **src, char **dst, int how)
{
	static const char *const verb[] = { "Copying", "Deleting", "Emptying the Trash", "Extracting", "Compressing" };
	struct task *t = calloc(1, sizeof *t);
	int a[2] = { -1, -1 }, b[2] = { -1, -1 }, n = 0;

	while (src && src[n])
		n++;
	t->w = w;
	t->kind = kind;
	t->percent = kind == J_PUT ? 0 : -1;
	if (kind == J_EMPTY)
		strlcpy(t->what, verb[kind], sizeof t->what);
	else if (n == 1)
		snprintf(t->what, sizeof t->what, "%s “%s”",
		    kind == J_PUT && how == OP_MOVE ? "Moving" : verb[kind], strrchr(src[0], '/') + 1);
	else
		snprintf(t->what, sizeof t->what, "%s %d items", kind == J_PUT && how == OP_MOVE ? "Moving" : verb[kind], n);
	if (pipe2(a, O_CLOEXEC) < 0 || pipe2(b, O_CLOEXEC) < 0 || (t->pid = fork()) < 0) {
		win_message(w, "That did not work.", strerror(errno));
		close(a[0]), close(a[1]), close(b[0]), close(b[1]);
		free(t);
		return;
	}
	if (t->pid == 0) {
		/* out of the way of 3 and 4 first; nothing else is kept */
		int to = fcntl(a[1], F_DUPFD, 10), from = fcntl(b[0], F_DUPFD, 10);

		dup2(to, up);
		dup2(from, down);
		closefrom(5);
		fcntl(up, F_SETFD, FD_CLOEXEC);
		fcntl(down, F_SETFD, FD_CLOEXEC);
		child(kind, src, dst, how);
	}
	close(a[1]);
	close(b[0]);
	t->in = a[0];
	t->out = b[1];
	w->task = t;
	w->busy = 1;
	running++;
	k_watch(t->in, heard, t);
	t->show = k_timer(300, show, t);
}
