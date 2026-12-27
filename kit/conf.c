/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* ~/.config/carbine/settings, lines "key value"; nothing but libc, for the test */
#include <sys/stat.h>
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "kit.h"

#define LONGEST	4096

static char **lines;
static int nlines, loaded;

static void
path(char *buf, size_t n)
{
	const char *home = getenv("HOME"), *xdg = getenv("XDG_CONFIG_HOME");

	if (xdg && *xdg == '/')
		snprintf(buf, n, "%s/carbine/settings", xdg);
	else
		snprintf(buf, n, "%s/.config/carbine/settings", home ? home : "");
}

static int
printable(const char *s)
{
	for (; *s; s++)
		if (iscntrl((unsigned char)*s))
			return 0;
	return 1;
}

void
k_confload(void)
{
	char file[PATH_MAX], *s = NULL, **v;
	struct stat st;
	size_t cap = 0;
	ssize_t n;
	FILE *f;

	while (nlines > 0)
		free(lines[--nlines]);
	loaded = 1;
	path(file, sizeof file);
	if (stat(file, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > 1 << 20 ||
	    !(f = fopen(file, "r")))
		return;
	while ((n = getline(&s, &cap, f)) > 0) {
		if (s[n - 1] == '\n')
			s[--n] = 0;
		if (n == 0 || n > LONGEST || (size_t)n != strlen(s) || !printable(s))
			continue;
		if (!(v = realloc(lines, (nlines + 1) * sizeof *v)))
			break;
		lines = v;
		if ((lines[nlines] = strdup(s)))
			nlines++;
	}
	free(s);
	fclose(f);
}

static int
is(const char *line, const char *key)
{
	size_t n = strlen(key);

	return strncmp(line, key, n) == 0 && line[n] == ' ';
}

const char *
k_conf(const char *key)
{
	int i;

	if (!loaded)
		k_confload();
	for (i = nlines - 1; i >= 0; i--)
		if (is(lines[i], key)) {
			const char *v = lines[i] + strlen(key) + 1;

			return *v ? v : NULL;
		}
	return NULL;
}

int
k_confnum(const char *key, int def, int min, int max)
{
	const char *v = k_conf(key);
	char *end;
	long n;

	if (!v)
		return def;
	n = strtol(v, &end, 10);	/* what does not fit comes out as the limit */
	if (end == v || *end)
		return def;
	return n < min ? min : n > max ? max : n;
}

int
k_confset(const char *key, const char *value)
{
	char file[PATH_MAX], tmp[PATH_MAX + 8], *s;
	int fd, i, bad;
	FILE *f;

	if (!*key || strchr(key, ' ') || !printable(key) ||
	    (value && (!printable(value) || strlen(key) + strlen(value) >= LONGEST)))
		return -1;
	k_confload();		/* what others wrote stays */
	path(file, sizeof file);
	for (s = file + 1; (s = strchr(s, '/')); *s++ = '/') {
		*s = 0;
		mkdir(file, 0755);
	}
	snprintf(tmp, sizeof tmp, "%s.XXXXXX", file);
	if ((fd = mkstemp(tmp)) < 0)
		return -1;
	if (!(f = fdopen(fd, "w"))) {
		close(fd);
		unlink(tmp);
		return -1;
	}
	for (i = 0; i < nlines; i++)
		if (!is(lines[i], key))
			fprintf(f, "%s\n", lines[i]);
	if (value)
		fprintf(f, "%s %s\n", key, value);
	bad = fflush(f) != 0 || ferror(f) || fsync(fd) != 0;
	if (fclose(f) != 0 || bad || rename(tmp, file) != 0) {
		unlink(tmp);
		return -1;
	}
	k_confload();
	return 0;
}
