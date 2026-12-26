/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dock.h"

static struct entry *entries;

static void
drop(struct entry *e)
{
	if (e == NULL)
		return;
	free(e->id);
	free(e->name);
	free(e->icon);
	free(e->exec);
	free(e->class);
	free(e);
}

static struct entry *
load(const char *path, const char *file)
{
	struct entry *e = k_new(sizeof *e);
	char line[2048], *v;
	FILE *f;
	int in = 0;

	if ((f = fopen(path, "r")) == NULL) {
		drop(e);
		return NULL;
	}
	while (fgets(line, sizeof line, f)) {
		line[strcspn(line, "\r\n")] = 0;
		if (line[0] == '[')
			in = strcmp(line, "[Desktop Entry]") == 0;
		if (!in || (v = strchr(line, '=')) == NULL)
			continue;
		*v++ = 0;
		v += strspn(v, " ");
		line[strcspn(line, " ")] = 0;
		if (strcmp(line, "Name") == 0 && e->name == NULL)
			e->name = strdup(v);
		else if (strcmp(line, "Icon") == 0)
			e->icon = strdup(v);
		else if (strcmp(line, "Exec") == 0)
			e->exec = strdup(v);
		else if (strcmp(line, "StartupWMClass") == 0)
			e->class = strdup(v);
		else if (strcmp(line, "Terminal") == 0)
			e->term = strcmp(v, "true") == 0;
	}
	fclose(f);
	if (e->name == NULL || e->exec == NULL) {
		drop(e);
		return NULL;
	}
	e->id = strndup(file, strlen(file) - 8);
	if (e->icon == NULL)
		e->icon = strdup("application-x-executable");
	return e;
}

static struct entry *
search(const char *id)
{
	const char *home = getenv("HOME"), *own = getenv("XDG_DATA_HOME"), *xdg = getenv("XDG_DATA_DIRS"), *base;
	char dirs[2048], path[2048], *p = dirs, *d;
	struct entry *e, *best = NULL;
	struct dirent *f;
	DIR *dir;
	size_t n;
	int score, top = 0;

	snprintf(dirs, sizeof dirs, "%s%s:%s", own && *own ? own : home ? home : "", own && *own ? "" : "/.local/share",
	    xdg && *xdg ? xdg : "/usr/local/share:/usr/share");
	while (top < 5 && (d = strsep(&p, ":"))) {
		snprintf(path, sizeof path, "%s/applications", d);
		if ((dir = opendir(path)) == NULL)
			continue;
		while (top < 5 && (f = readdir(dir))) {
			n = strlen(f->d_name);
			if (n < 9 || strcmp(f->d_name + n - 8, ".desktop") != 0)
				continue;
			snprintf(path, sizeof path, "%s/applications/%s", d, f->d_name);
			f->d_name[n - 8] = 0;
			base = strrchr(f->d_name, '.');
			score = strcmp(f->d_name, id) == 0 ? 5 : strcasecmp(f->d_name, id) == 0 ? 4 :
			    base && strcasecmp(base + 1, id) == 0 ? 2 : 0;
			f->d_name[n - 8] = '.';
			if (score > 0 && score <= top)
				continue;
			if ((e = load(path, f->d_name)) == NULL)
				continue;
			if (score == 0 && e->class && strcasecmp(e->class, id) == 0)
				score = 3;
			if (score > top) {
				top = score;
				drop(best);
				best = e;
			} else
				drop(e);
		}
		closedir(dir);
	}
	return best;
}

struct entry *
entry_find(const char *id)
{
	struct entry *e;

	if (id == NULL || id[0] == 0)
		return NULL;
	for (e = entries; e; e = e->next)
		if (strcmp(e->id, id) == 0)
			return e;
	if ((e = search(id)) == NULL)
		return NULL;
	e->next = entries;
	return entries = e;
}

/* Exec, split as the desktop entry specification says */
int
entry_run(struct entry *e, char **files)
{
	char *argv[128], buf[4096], *o = buf, *w;
	const char *p = e->exec + strspn(e->exec, " ");
	int n = 0, i, put = 0, quote;

	if (e->term) {
		argv[n++] = getenv("TERMINAL") ? getenv("TERMINAL") : "barrel";
		argv[n++] = "-e";
	}
	while (*p && n < 64) {
		for (w = o, quote = 0; *p && (quote || *p != ' ') && o < buf + sizeof buf - 1; p++)
			if (*p == '"')
				quote = !quote;
			else if (*p == '\\' && quote && p[1])
				*o++ = *++p;
			else
				*o++ = *p;
		*o++ = 0;
		p += strspn(p, " ");
		if (w[0] != '%' || w[1] == 0 || w[2] != 0)
			argv[n++] = w;
		else if (strchr("fFuU", w[1]))
			for (put = 1, i = 0; files && files[i] && n < 100; i++)
				argv[n++] = files[i];
	}
	for (i = 0; files && !put && files[i] && n < 127; i++)
		argv[n++] = files[i];
	argv[n] = NULL;
	return n ? k_spawn(argv) : -1;
}
