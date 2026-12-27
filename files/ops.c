/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* copying, moving, removing; no windows in here */

#include <sys/stat.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fts.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../kit/kit.h"
#include "ops.h"

static int
fail(struct job *j, const char *path)
{
	if (!j->err[0])
		snprintf(j->err, sizeof j->err, "%s: %s", path, strerror(errno));
	return -1;
}

static const char *
base(const char *path)
{
	const char *s = strrchr(path, '/');

	return s ? s + 1 : path;
}

static void
parent(const char *path, char *out, size_t n)
{
	char *s;

	strlcpy(out, path, n);
	if ((s = strrchr(out, '/')))
		s[s == out] = 0;
}

static int
same(const struct stat *a, const struct stat *b)
{
	return a->st_dev == b->st_dev && a->st_ino == b->st_ino;
}

/* is dir, or anything above it, st? */
static int
under(const char *dir, const struct stat *st)
{
	char p[PATH_MAX];
	struct stat d;
	char *s;

	if (realpath(dir, p) == NULL)
		return 0;
	for (;;) {
		if (stat(p, &d) == 0 && same(&d, st))
			return 1;
		if ((s = strrchr(p, '/')) == NULL || p[1] == 0)
			return 0;
		s[s == p] = 0;
	}
}

/* "name 2.ext", or with a word "name copy.ext", "name copy 2.ext" */
int
op_unique(char *out, size_t n, const char *path, const char *word)
{
	const char *name = base(path), *ext = strrchr(name, '.');
	struct stat st;
	int i, len, r, dir = lstat(path, &st) == 0 && S_ISDIR(st.st_mode);

	if (dir || ext == NULL || ext == name)
		ext = name + strlen(name);
	else if (ext - name > 4 && strncmp(ext - 4, ".tar", 4) == 0)
		ext -= 4;
	len = ext - path;
	for (i = 1; i < 10000; i++) {
		if (word && i == 1)
			r = snprintf(out, n, "%.*s %s%s", len, path, word, ext);
		else if (word)
			r = snprintf(out, n, "%.*s %s %d%s", len, path, word, i, ext);
		else if (i == 1)
			r = snprintf(out, n, "%s", path);
		else
			r = snprintf(out, n, "%.*s %d%s", len, path, i, ext);
		if (r >= (int)n)
			break;
		if (lstat(out, &st) < 0)
			return errno == ENOENT ? 0 : -1;
	}
	errno = ENAMETOOLONG;
	return -1;
}

/* a name not yet taken beside dst */
int
op_temp(char *out, size_t n, const char *dst, const char *suffix)
{
	static unsigned seq;
	char dir[PATH_MAX];
	struct stat st;

	parent(dst, dir, sizeof dir);
	do
		if (snprintf(out, n, "%s/.carbine-%d-%u%s", dir, (int)getpid(), seq++, suffix) >= (int)n) {
			errno = ENAMETOOLONG;
			return -1;
		}
	while (lstat(out, &st) == 0);
	return 0;
}

off_t
op_size(const char *path)
{
	char *v[] = { (char *)path, NULL };
	off_t n = 0;
	FTSENT *e;
	FTS *f;

	if ((f = fts_open(v, FTS_PHYSICAL | FTS_NOCHDIR, NULL)) == NULL)
		return 0;
	while ((e = fts_read(f)))
		if (e->fts_info == FTS_F)
			n += e->fts_statp->st_size;
	fts_close(f);
	return n;
}

/* no links followed, no other disk entered */
int
op_remove(const char *path)
{
	char *v[] = { (char *)path, NULL };
	int bad = 0;
	FTSENT *e;
	FTS *f;

	if ((f = fts_open(v, FTS_PHYSICAL | FTS_NOCHDIR | FTS_XDEV, NULL)) == NULL)
		return -1;
	while ((e = fts_read(f)))
		switch (e->fts_info) {
		case FTS_D:
			if ((e->fts_statp->st_mode & S_IRWXU) != S_IRWXU)
				chmod(e->fts_accpath, e->fts_statp->st_mode | S_IRWXU);
			break;
		case FTS_DP:
			if (rmdir(e->fts_accpath) < 0)
				bad = errno;
			break;
		case FTS_DNR:
		case FTS_ERR:
		case FTS_NS:
			bad = e->fts_errno;
			break;
		default:
			if (unlink(e->fts_accpath) < 0)
				bad = errno;
		}
	fts_close(f);
	errno = bad;
	return bad ? -1 : 0;
}

/* a copy that is not ours does not get to be setuid */
static mode_t
mode(const struct stat *st)
{
	return st->st_mode & (st->st_uid == getuid() ? 07777 : 01777);
}

static int
copy_data(struct job *j, const char *src, const char *dst, int sync)
{
	static char buf[1 << 17];
	struct stat st;
	ssize_t r = -1, w, o;
	int in, out = -1, e;

	if ((in = open(src, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)) < 0)
		return fail(j, src);
	if (fstat(in, &st) < 0 || (out = open(dst, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600)) < 0)
		goto bad;
	while ((r = read(in, buf, sizeof buf)) > 0) {
		for (o = 0; o < r; o += w)
			if ((w = write(out, buf + o, r - o)) < 0)
				goto bad;
		j->done += r;
		if (j->tick)
			j->tick(j, src);
		if (j->stop) {
			errno = ECANCELED;
			goto bad;
		}
	}
	if (r < 0)
		goto bad;
	/* sticks may take no modes or times; that is no reason to fail */
	fchmod(out, mode(&st));
	futimens(out, (struct timespec[]){ st.st_atim, st.st_mtim });
	if (sync && fsync(out) < 0)
		goto bad;
	close(in);
	return close(out) < 0 ? fail(j, dst) : 0;
bad:
	e = errno;
	close(in);
	if (out >= 0)
		close(out);
	errno = e;
	return fail(j, dst);
}

static int
copy_tree(struct job *j, const char *src, const char *dst, int sync)
{
	char s[PATH_MAX], d[PATH_MAX], to[PATH_MAX];
	struct timespec t[2];
	struct dirent *e;
	struct stat st;
	ssize_t n;
	DIR *dir;
	int r = 0, fd;

	if (j->stop) {
		errno = ECANCELED;
		return fail(j, src);
	}
	if (lstat(src, &st) < 0)
		return fail(j, src);
	t[0] = st.st_atim;
	t[1] = st.st_mtim;
	if (S_ISREG(st.st_mode))
		return copy_data(j, src, dst, sync);
	if (S_ISLNK(st.st_mode)) {
		if ((n = readlink(src, to, sizeof to - 1)) < 0)
			return fail(j, src);
		to[n] = 0;
		if (symlink(to, dst) < 0)
			return fail(j, dst);
		utimensat(AT_FDCWD, dst, t, AT_SYMLINK_NOFOLLOW);
		return 0;
	}
	if (S_ISFIFO(st.st_mode))
		return mkfifo(dst, mode(&st)) < 0 ? fail(j, dst) : 0;
	if (!S_ISDIR(st.st_mode)) {
		errno = EOPNOTSUPP;
		return fail(j, src);
	}
	if (mkdir(dst, 0700) < 0)
		return fail(j, dst);
	if ((dir = opendir(src)) == NULL)
		return fail(j, src);
	while (r == 0 && (errno = 0, e = readdir(dir))) {
		if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
			continue;
		if (snprintf(s, sizeof s, "%s/%s", src, e->d_name) >= (int)sizeof s ||
		    snprintf(d, sizeof d, "%s/%s", dst, e->d_name) >= (int)sizeof d) {
			errno = ENAMETOOLONG;
			r = fail(j, src);
		} else
			r = copy_tree(j, s, d, sync);
	}
	if (r == 0 && errno)
		r = fail(j, src);
	closedir(dir);
	chmod(dst, mode(&st));
	utimensat(AT_FDCWD, dst, t, 0);
	if (r == 0 && sync && (fd = open(dst, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) >= 0) {
		if (fsync(fd) < 0)
			r = fail(j, dst);
		close(fd);
	}
	return r;
}

int
op_intrash(const char *path)
{
	char dir[PATH_MAX], files[PATH_MAX];
	struct stat a, b;

	parent(path, dir, sizeof dir);
	snprintf(files, sizeof files, "%s/files", k_trashdir());
	return stat(dir, &a) == 0 && stat(files, &b) == 0 && same(&a, &b);
}

static void
forget(const char *name)
{
	char info[PATH_MAX];

	snprintf(info, sizeof info, "%s/info/%s.trashinfo", k_trashdir(), name);
	unlink(info);
}

/* where a file in the trash came from */
int
op_origin(const char *trashed, char *out, size_t n)
{
	char path[PATH_MAX], line[3 * PATH_MAX + 8], *s;
	unsigned c;
	size_t i = 0;
	FILE *f;

	snprintf(path, sizeof path, "%s/info/%s.trashinfo", k_trashdir(), base(trashed));
	if ((f = fopen(path, "r")) == NULL)
		return -1;
	while (fgets(line, sizeof line, f)) {
		if (strncmp(line, "Path=/", 6) != 0)
			continue;
		line[strcspn(line, "\r\n")] = 0;
		for (s = line + 5; *s && i + 1 < n; s++)
			if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
				sscanf(s + 1, "%2x", &c);
				out[i++] = c;
				s += 2;
			} else
				out[i++] = *s;
		break;
	}
	fclose(f);
	out[i] = 0;
	return i ? 0 : -1;
}

/*
 * src becomes dst.  The new one is made under another name and takes its place
 * when it is whole; a source goes only after that.
 */
int
op_put(struct job *j, const char *src, const char *dst, int how)
{
	char dir[PATH_MAX], to[PATH_MAX], tmp[PATH_MAX], aside[PATH_MAX];
	struct stat st, dt, old;
	int move, replace = 0, trashed = op_intrash(src);

	if (lstat(src, &st) < 0)
		return fail(j, src);
	parent(dst, dir, sizeof dir);
	if (stat(dir, &dt) < 0)
		return fail(j, dir);
	if (S_ISDIR(st.st_mode) && under(dir, &st)) {
		snprintf(j->err, sizeof j->err, "“%s” cannot be put into itself.", base(src));
		return -1;
	}
	strlcpy(to, dst, sizeof to);
	if (lstat(dst, &old) == 0) {
		if (same(&st, &old)) {
			if (how != OP_COPY)
				return 0;	/* it is there already */
			if (op_unique(to, sizeof to, dst, "copy") < 0)
				return fail(j, dst);
		} else
			switch (j->clash ? j->clash(j, dst) : CL_STOP) {
			case CL_REPLACE:
				if (S_ISDIR(old.st_mode) && under(src, &old)) {
					snprintf(j->err, sizeof j->err,
					    "“%s” is inside what it would replace.", base(src));
					return -1;
				}
				replace = 1;
				break;
			case CL_KEEP:
				if (op_unique(to, sizeof to, dst, NULL) < 0)
					return fail(j, dst);
				break;
			default:
				j->stop = 1;
				return -1;
			}
	}
	move = how == OP_MOVE || (how == OP_DRAG && st.st_dev == dt.st_dev);
	if (replace && op_temp(aside, sizeof aside, to, "") < 0)
		return fail(j, to);
	if (move && st.st_dev == dt.st_dev) {
		if (replace) {
			if (rename(to, aside) < 0)
				return fail(j, to);
		} else if (lstat(to, &old) == 0) {
			errno = EEXIST;
			return fail(j, to);
		}
		if (rename(src, to) == 0)
			goto done;
		if (replace && rename(aside, to) < 0)
			return fail(j, aside);
		if (errno != EXDEV)
			return fail(j, src);
	}
	if (op_temp(tmp, sizeof tmp, to, "") < 0)
		return fail(j, to);
	if (copy_tree(j, src, tmp, move) < 0) {
		op_remove(tmp);
		return -1;
	}
	if (replace) {
		if (rename(to, aside) < 0) {
			fail(j, to);
			op_remove(tmp);
			return -1;
		}
	} else if (lstat(to, &old) == 0) {
		errno = EEXIST;
		fail(j, to);
		op_remove(tmp);
		return -1;
	}
	if (rename(tmp, to) < 0) {
		fail(j, to);
		if (replace)
			rename(aside, to);
		op_remove(tmp);
		return -1;
	}
	if (move && op_remove(src) < 0) {
		snprintf(j->err, sizeof j->err, "“%s” was copied, but the original could not be removed: %s",
		    base(src), strerror(errno));
		if (replace)
			op_remove(aside);
		return -1;
	}
done:
	if (move && trashed)
		forget(base(src));
	if (replace && op_remove(aside) < 0)
		return fail(j, aside);
	return 0;
}

int
op_rename(const char *path, const char *name)
{
	char dir[PATH_MAX], to[PATH_MAX];
	struct stat a, b;

	parent(path, dir, sizeof dir);
	if (!name[0] || strchr(name, '/') || strcmp(name, ".") == 0 || strcmp(name, "..") == 0 ||
	    snprintf(to, sizeof to, "%s/%s", strcmp(dir, "/") ? dir : "", name) >= (int)sizeof to) {
		errno = EINVAL;
		return -1;
	}
	if (strcmp(path, to) == 0)
		return 0;
	if (lstat(path, &a) < 0)
		return -1;
	if (lstat(to, &b) == 0 && !same(&a, &b)) {
		errno = EEXIST;
		return -1;
	}
	return rename(path, to);
}
