/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * What mag says, read.
 */

#include <ctype.h>
#include <err.h>
#include <fnmatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "repo.h"

static void *
more(void *p, int n, size_t size)
{
	if (n & (n + 1))	/* grows at 0, 1, 3, 7... */
		return p;
	if ((p = reallocarray(p, 2 * (n + 1), size)) == NULL)
		err(1, NULL);
	return p;
}

/* "arch:" on a line of its own begins that system's share */
static char *
section(char *line)
{
	size_t n = strlen(line);

	if (n < 2 || line[n - 1] != ':' || strchr(line, ' '))
		return NULL;
	line[n - 1] = 0;
	return line;
}

static int
cmp(const void *a, const void *b)
{
	const struct pkg *p = a, *q = b;
	int c = strcmp(p->fam, q->fam);

	return c ? c : strcmp(p->name, q->name);
}

void
set_read(struct set *s, char *text)
{
	const char *fam = "";
	char *p, *line, *v, *d;
	size_t i, len = strlen(text);
	int n, m;

	set_free(s);
	s->text = text;
	if ((s->low = malloc(len + 1)) == NULL)
		err(1, NULL);
	for (i = 0; i <= len; i++)
		s->low[i] = tolower((unsigned char)text[i]);
	for (p = text; (line = strsep(&p, "\n")); ) {
		s->low[line - text + strlen(line)] = 0;
		if ((v = section(line))) {
			fam = v;
			continue;
		}
		if ((v = strchr(line, ' ')) == NULL || v == line)
			continue;
		*v++ = 0;
		s->low[v - 1 - text] = 0;
		if ((d = strstr(v, "  "))) {
			*d = 0;
			d += 2;
		}
		s->v = more(s->v, s->n, sizeof *s->v);
		s->v[s->n++] = (struct pkg){ fam, line, v, d ? d : "",
		    s->low + (line - text), d ? s->low + (d - text) : "" };
	}
	if (s->n == 0)
		return;
	qsort(s->v, s->n, sizeof *s->v, cmp);
	for (n = m = 1; n < s->n; n++)		/* one of a name is enough */
		if (cmp(&s->v[n], &s->v[m - 1]))
			s->v[m++] = s->v[n];
	s->n = m;
}

void
set_free(struct set *s)
{
	free(s->v);
	free(s->text);
	free(s->low);
	*s = (struct set){0};
}

struct pkg *
set_find(struct set *s, const char *full)
{
	const char *c = strchr(full, ':');
	char fam[32] = "";
	struct pkg key;

	if (c)
		snprintf(fam, sizeof fam, "%.*s", (int)(c - full), full);
	key.fam = fam;
	key.name = c ? c + 1 : full;
	return s->n ? bsearch(&key, s->v, s->n, sizeof *s->v, cmp) : NULL;
}

void
full_name(const struct pkg *p, char *s, size_t n)
{
	snprintf(s, n, "%s%s%s", p->fam, p->fam[0] ? ":" : "", p->name);
}

/* the name itself first, then names that begin so, names that hold it, descriptions; ours before others */
int
set_search(struct set *s, const char *word, struct pkg **out, int max)
{
	char w[128];
	const char *at;
	size_t len;
	int i, rank, n = 0, total = 0;

	for (i = 0; word[i] && i < (int)sizeof w - 1; i++)
		w[i] = tolower((unsigned char)word[i]);
	w[i] = 0;
	if ((len = i) == 0)
		return 0;
	for (rank = 0; rank < 4; rank++)
		for (i = 0; i < s->n; i++) {
			at = strstr(s->v[i].lname, w);
			if (rank != (at ? strcmp(at, w) == 0 && at == s->v[i].lname ? 0 :
			    at == s->v[i].lname ? 1 : 2 : strstr(s->v[i].ldesc, w) ? 3 : -1))
				continue;
			if (n < max)
				out[n++] = &s->v[i];
			total++;
		}
	return total;
}

int
name_ok(const char *s)
{
	if (*s == 0 || *s == '-')
		return 0;
	for (; *s; s++)
		if (*s == '/' || isspace((unsigned char)*s))
			return 0;
	return 1;
}

/* mag keeps what others need; these may have nobody asking for them and are still needed */
int
essential(const char *full)
{
	static const char *const pat[] = {
		"mag", "mag-*", "rifle*", "chamesle*", "noel*", "carbine*", "winchester*", "base*", "pkg",
		"doas", "sudo", "mksh", "oksh", "bash", "coreutils", "filesystem", "glibc", "systemd*",
		"ca_root_nss", "*-kmod", "*-kmod-*", "gpu-firmware*", "wifi-firmware*", "cpu-microcode*",
		"mesa*", "alsa*", "xwayland", "wayland*", "libinput", "seatd", "dbus*", "polkit", "xkeyboard-config",
		"cairo", "pango", "fontconfig", "freetype2", "pixman", "gtk3", "gtk4", "glib", "jpeg-turbo",
		"hicolor-icon-theme", "adwaita-icon-theme*", "shared-mime-info", "lib*",
	};
	const char *c = strchr(full, ':'), *name = c ? c + 1 : full;
	size_t i;

	if (strncmp(name, "libreoffice", 11) == 0)
		return 0;
	for (i = 0; i < sizeof pat / sizeof *pat; i++)
		if (fnmatch(pat[i], name, 0) == 0)
			return 1;
	return 0;
}

/* "  name  new  repo, was old" */
int
upgrades(char *text, struct pkg *out, int max)
{
	const char *fam = "";
	char *p, *line, *was, *name, *ver, *s;
	int n = 0;

	for (p = text; (line = strsep(&p, "\n")) && n < max; ) {
		if ((s = section(line))) {
			fam = s;
			continue;
		}
		if (strncmp(line, "  ", 2) != 0 || (was = strstr(line, ", was ")) == NULL)
			continue;
		*was = 0;
		s = line + 2;
		name = strsep(&s, " ");
		if (s == NULL)
			continue;
		s += strspn(s, " ");
		ver = strsep(&s, " ");
		out[n++] = (struct pkg){ fam, name, ver, was + 6, "", "" };	/* desc: the old one */
	}
	return n;
}

/* "[Category]", then a line each: name, title, icon, what it is; tabs between */
int
picks_read(const char *file, struct pick **v)
{
	char line[512], cat[64] = "", *f[4], *p;
	FILE *in;
	int i, n = 0;

	*v = NULL;
	if ((in = fopen(file, "r")) == NULL)
		return -1;
	while (fgets(line, sizeof line, in)) {
		line[strcspn(line, "\n")] = 0;
		if (line[0] == '[') {
			snprintf(cat, sizeof cat, "%.*s", (int)strcspn(line + 1, "]"), line + 1);
			continue;
		}
		for (p = line, i = 0; i < 4; i++)
			f[i] = strsep(&p, "\t");
		if (line[0] == '#' || f[3] == NULL || !name_ok(f[0]))
			continue;
		*v = more(*v, n, sizeof **v);
		(*v)[n++] = (struct pick){ strdup(cat), strdup(f[0]), strdup(f[1]), strdup(f[2]), strdup(f[3]) };
	}
	fclose(in);
	return n;
}
