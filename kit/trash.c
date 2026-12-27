/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <sys/param.h>
#include <sys/stat.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fts.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "kit.h"

/* freedesktop.org trash, the one in the home directory only */

const char *
k_trashdir(void)
{
	static char dir[PATH_MAX];
	const char *data = getenv("XDG_DATA_HOME"), *home = getenv("HOME");

	if (data && data[0] == '/')
		snprintf(dir, sizeof dir, "%s/Trash", data);
	else
		snprintf(dir, sizeof dir, "%s/.local/share/Trash", home && home[0] ? home : "/nonexistent");
	return dir;
}

static int
mkpath(const char *path)
{
	char p[PATH_MAX], *s;

	strlcpy(p, path, sizeof p);
	for (s = p + 1; (s = strchr(s, '/')); *s++ = '/') {
		*s = 0;
		if (mkdir(p, 0700) < 0 && errno != EEXIST)
			return -1;
	}
	return mkdir(p, 0700) < 0 && errno != EEXIST ? -1 : 0;
}

int
k_trash(const char *path)
{
	char files[PATH_MAX], info[PATH_MAX], name[NAME_MAX + 1], date[32];
	const char *base = strrchr(path, '/'), *p;
	time_t t = time(NULL);
	struct stat st;
	FILE *f;
	int fd = -1, i, e;

	if (path[0] != '/' || base[1] == 0) {
		errno = EINVAL;
		return -1;
	}
	base++;
	if (lstat(path, &st) < 0)
		return -1;
	snprintf(files, sizeof files, "%s/files", k_trashdir());
	snprintf(info, sizeof info, "%s/info", k_trashdir());
	if (mkpath(files) < 0 || mkpath(info) < 0)
		return -1;
	/* the info file is made first, and alone, to claim the name */
	for (i = 1; fd < 0 && i < 10000; i++) {
		if (i == 1)
			strlcpy(name, base, sizeof name);
		else
			snprintf(name, sizeof name, "%.200s %d", base, i);
		snprintf(files, sizeof files, "%s/files/%s", k_trashdir(), name);
		snprintf(info, sizeof info, "%s/info/%s.trashinfo", k_trashdir(), name);
		if (lstat(files, &st) == 0)
			continue;
		if ((fd = open(info, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600)) < 0 && errno != EEXIST)
			return -1;
	}
	if (fd < 0 || (f = fdopen(fd, "w")) == NULL)
		return -1;
	strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%S", localtime(&t));
	fputs("[Trash Info]\nPath=", f);
	for (p = path; *p; p++)
		if (isalnum((unsigned char)*p) || strchr("-_.~/", *p))
			putc(*p, f);
		else
			fprintf(f, "%%%02X", (unsigned char)*p);
	fprintf(f, "\nDeletionDate=%s\n", date);
	if (fclose(f) != 0 || rename(path, files) < 0) {
		e = errno;
		unlink(info);
		errno = e;	/* EXDEV: it is on another disk */
		return -1;
	}
	return 0;
}

int
k_trashcount(void)
{
	char p[PATH_MAX];
	struct dirent *e;
	DIR *d;
	int n = 0;

	snprintf(p, sizeof p, "%s/files", k_trashdir());
	if ((d = opendir(p)) == NULL)
		return 0;
	while ((e = readdir(d)))
		n += strcmp(e->d_name, ".") && strcmp(e->d_name, "..");
	closedir(d);
	return n;
}

int
k_trashempty(void)
{
	char files[PATH_MAX], info[PATH_MAX];
	FTSENT *e;
	FTS *f;
	int bad = 0;

	snprintf(files, sizeof files, "%s/files", k_trashdir());
	snprintf(info, sizeof info, "%s/info", k_trashdir());
	if ((f = fts_open((char *[]){ files, info, NULL }, FTS_PHYSICAL | FTS_NOCHDIR | FTS_XDEV, NULL)) == NULL)
		return -1;
	while ((e = fts_read(f))) {
		if (e->fts_level == 0)
			continue;
		if (e->fts_info == FTS_D)
			chmod(e->fts_accpath, 0700);
		else if (e->fts_info == FTS_DP)
			bad |= rmdir(e->fts_accpath) < 0;
		else
			bad |= unlink(e->fts_accpath) < 0;
	}
	fts_close(f);
	return bad ? -1 : 0;
}
