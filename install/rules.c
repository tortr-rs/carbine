/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#include <sys/types.h>
#include <glib.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rules.h"

#define LOWER	"abcdefghijklmnopqrstuvwxyz"
#define DIGIT	"0123456789"

void
clean(char *out, size_t n, const char *s)
{
	char *v = g_utf8_make_valid(s, -1), *p;

	for (p = v; *p; p++)
		if ((unsigned char)*p < ' ' || *p == 127)
			*p = '?';
	if (strlen(v) >= n) {
		*g_utf8_find_prev_char(v, v + n) = 0;
	}
	snprintf(out, n, "%s", v);
	g_free(v);
}

void
shorten(char *s, int letters)
{
	if (g_utf8_strlen(s, -1) > letters)
		strcpy(g_utf8_offset_to_pointer(s, letters - 3), "…");
}

void
table_read(struct table *t, const char *text)
{
	char *line, *copy, *rest, *p;
	int i;

	for (i = 0; i < t->n; i++)
		free(t->v[i][0]);
	free(t->v);
	*t = (struct table){0};
	if (!(rest = copy = strdup(text)))
		abort();
	while ((line = strsep(&rest, "\n"))) {
		if (!*line || *line == '\t')
			continue;
		if (!(t->v = realloc(t->v, (t->n + 1) * sizeof *t->v)) || !(p = strdup(line)))
			abort();
		for (i = 0; i < NFIELD; i++)
			t->v[t->n][i] = p ? strsep(&p, "\t") : "";
		t->n++;
	}
	free(copy);
}

int
table_find(const struct table *t, const char *id)
{
	int i;

	for (i = 0; i < t->n; i++)
		if (strcmp(t->v[i][0], id) == 0)
			return i;
	return -1;
}

int
answers_write(const struct answers *a, char *buf, size_t size)
{
	const char *v[][2] = {
		{ "keyboard", a->keyboard }, { "disk", a->disk }, { "fs", a->fs }, { "zone", a->zone },
		{ "name", a->name }, { "user", a->user }, { "password", a->pass }, { "host", a->host },
		{ "desktop", a->desktop }, { "closed", a->closed }
	};
	const char *p;
	size_t i, n = 0;

	for (i = 0; i < sizeof v / sizeof *v; i++) {
		for (p = v[i][1]; *p; p++)
			if ((unsigned char)*p < ' ' || *p == 127)
				return -1;
		if (p == v[i][1]) {
			if (p == a->closed)
				continue;
			return -1;
		}
		n += snprintf(buf + n, size - n, "%s=%s\n", v[i][0], v[i][1]);
		if (n + 2 >= size)
			return -1;
	}
	memcpy(buf + n, ".\n", 2);
	return n + 2;
}

const char *
name_wrong(const char *s)
{
	if (!s[strspn(s, " ")])
		return "";
	if (strpbrk(s, ":,&\\"))
		return "No : , & or \\ please.";
	return strlen(s) > 100 ? "That is too long." : NULL;
}

const char *
user_wrong(const char *s)
{
	if (!*s)
		return "";
	if (s[strspn(s, LOWER DIGIT "_-")])
		return "Only small letters a to z, digits, - and _.";
	if (!strchr(LOWER, *s))
		return "It has to begin with a letter.";
	if (strlen(s) > 16)
		return "16 letters at most, please.";
	/* the new system begins with the users of this one */
	return getpwnam(s) ? "The system uses this name itself." : NULL;
}

const char *
host_wrong(const char *s)
{
	size_t n = strlen(s);

	if (!n)
		return "";
	if (s[strspn(s, LOWER DIGIT "ABCDEFGHIJKLMNOPQRSTUVWXYZ-")])
		return "Only letters a to z, digits and -.";
	if (*s == '-' || s[n - 1] == '-')
		return "It can not begin or end with -.";
	return n > 63 ? "That is too long." : NULL;
}

const char *
pass_wrong(const char *s)
{
	return !*s ? "" : strlen(s) > 127 ? "That is too long." : NULL;
}

const char *
again_wrong(const char *pass, const char *again)
{
	return strcmp(pass, again) == 0 ? NULL : !*again ? "" : "The two are not the same.";
}

void
user_from(const char *name, char *user, size_t size)
{
	char *s = g_str_to_ascii(name, "C"), *p;
	size_t n = 0;

	for (p = s; *p && n + 1 < size && !(*p == ' ' && n); p++) {
		*p = g_ascii_tolower(*p);
		if (strchr(LOWER, *p) || (n && strchr(DIGIT "-_", *p)))
			user[n++] = *p;
	}
	user[n] = 0;
	g_free(s);
}

void
human(uint64_t b, char *s, size_t n)
{
	static const char *const unit[] = { "bytes", "KB", "MB", "GB", "TB", "PB" };
	double v = b;
	int i = 0;

	while (v >= 999.5 && i < 5)
		v /= 1000, i++;
	snprintf(s, n, v < 9.95 && i > 2 && (int)(v * 10 + .5) % 10 ? "%.1f %s" : "%.0f %s", v, unit[i]);
}
