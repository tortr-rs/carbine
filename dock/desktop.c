/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <sys/stat.h>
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
	free(e->generic);
	free(e->icon);
	free(e->exec);
	free(e->class);
	free(e->mime);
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
		else if (strcmp(line, "GenericName") == 0 && e->generic == NULL)
			e->generic = strdup(v);
		else if (strcmp(line, "Icon") == 0)
			e->icon = strdup(v);
		else if (strcmp(line, "Exec") == 0)
			e->exec = strdup(v);
		else if (strcmp(line, "MimeType") == 0)
			e->mime = strdup(v);
		else if (strcmp(line, "StartupWMClass") == 0)
			e->class = strdup(v);
		else if (strcmp(line, "Terminal") == 0)
			e->term = strcmp(v, "true") == 0;
		else if (strcmp(line, "NoDisplay") == 0 || strcmp(line, "Hidden") == 0)
			e->hide |= strcmp(v, "true") == 0;
		else if (strcmp(line, "OnlyShowIn") == 0)
			e->hide |= strstr(v, "Carbine") == NULL;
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

struct entry *
entry_load(const char *path)
{
	const char *file = strrchr(path, '/');

	return load(path, file ? file + 1 : path);
}

static void
datadirs(char *s, size_t n)
{
	const char *home = getenv("HOME"), *own = getenv("XDG_DATA_HOME"), *xdg = getenv("XDG_DATA_DIRS");

	snprintf(s, n, "%s%s:%s", own && *own ? own : home ? home : "", own && *own ? "" : "/.local/share",
	    xdg && *xdg ? xdg : "/usr/local/share:/usr/share");
}

struct entry *
entry_all(void)
{
	char dirs[2048], path[2048], *p = dirs, *d;
	struct entry *v = NULL, *e;
	struct dirent *f;
	DIR *dir;
	size_t n;

	datadirs(dirs, sizeof dirs);
	while ((d = strsep(&p, ":"))) {
		snprintf(path, sizeof path, "%s/applications", d);
		if ((dir = opendir(path)) == NULL)
			continue;
		while ((f = readdir(dir))) {
			n = strlen(f->d_name);
			if (n < 9 || strcmp(f->d_name + n - 8, ".desktop") != 0)
				continue;
			for (e = v; e && (strlen(e->id) != n - 8 || strncmp(e->id, f->d_name, n - 8) != 0); e = e->next)
				;
			if (e)
				continue;
			snprintf(path, sizeof path, "%s/applications/%s", d, f->d_name);
			if ((e = load(path, f->d_name))) {
				e->next = v;
				v = e;
			}
		}
		closedir(dir);
	}
	return v;
}

static struct entry *
search(const char *id)
{
	const char *base;
	char dirs[2048], path[2048], *p = dirs, *d;
	struct entry *e, *best = NULL;
	struct dirent *f;
	DIR *dir;
	size_t n;
	int score, top = 0;

	datadirs(dirs, sizeof dirs);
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
	if ((e = search(id)) == NULL)	/* the browser is Firefox where IceCat did not come */
		return strcmp(id, "icecat") == 0 ? entry_find("firefox") : NULL;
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

/* the dock's list, for who only reads it */

const char *const dock_first[] = {
	"carbine-files", "icecat", "thunderbird", "libreoffice-startcenter", "org.xfce.ristretto", "audacious",
	"mpv", "featherpad", "emacs", "galculator", "org.chamesle.barrel", "magazine", "carbine-settings", NULL
};

const char *
dock_dir(void)
{
	static char path[1024];
	const char *home = getenv("HOME"), *xdg = getenv("XDG_CONFIG_HOME");

	if (xdg && *xdg)
		snprintf(path, sizeof path, "%s/carbine", xdg);
	else
		snprintf(path, sizeof path, "%s/.config/carbine", home ? home : "");
	return path;
}

int
dock_kept(const char *id)
{
	char path[1100], line[256];
	struct entry *e;
	int i, yes = 0;
	FILE *f;

	snprintf(path, sizeof path, "%s/dock", dock_dir());
	if ((f = fopen(path, "r")) == NULL) {
		for (i = 0; dock_first[i] && !yes; i++)
			yes = strcmp(dock_first[i], id) == 0 || ((e = entry_find(dock_first[i])) && strcmp(e->id, id) == 0);
		return yes;
	}
	while (!yes && fgets(line, sizeof line, f)) {
		line[strcspn(line, "\n")] = 0;
		yes = strcmp(line, id) == 0 || ((e = entry_find(line)) && strcmp(e->id, id) == 0);
	}
	fclose(f);
	return yes;
}

void
dock_ask(const char *id, int keep)
{
	char path[1100], *s;
	FILE *f;

	snprintf(path, sizeof path, "%s/dock.ask", dock_dir());
	for (s = path + 1; (s = strchr(s, '/')); *s++ = '/') {
		*s = 0;
		mkdir(path, 0755);
	}
	if ((f = fopen(path, "a")) == NULL)
		return;
	fprintf(f, "%c%s\n", keep ? '+' : '-', id);
	fclose(f);
	sh_reload();
}
