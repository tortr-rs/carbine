/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <assert.h>
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rules.h"

static void
from(const char *name, const char *want)
{
	char s[33];

	user_from(name, s, sizeof s);
	if (strcmp(s, want) != 0)
		printf("NOT	user from %s: %s\n", name, s), exit(1);
}

static void
size(uint64_t n, const char *want)
{
	char s[32];

	human(n, s, sizeof s);
	if (strcmp(s, want) != 0)
		printf("NOT	size %s: %s\n", want, s), exit(1);
}

int
main(void)
{
	struct table t = {0};
	struct answers a = { .name = "Ada = $(x) \"L\"", .user = "ada", .pass = " a=b'\"$ é", .host = "box",
	    .zone = "Europe/Paris", .disk = "ada0", .keyboard = "us", .fs = "ufs", .desktop = "full" };
	char s[2048], small[16];
	int n;

	from("Ada Lovelace", "ada");
	from("Zoë Müller", "zoe");
	from("  42 Jean-Luc", "jean-luc");
	from("محمد", "");
	from("", "");

	assert(!user_wrong("ada") && !user_wrong("a-b_c9"));
	assert(!*user_wrong(""));
	assert(*user_wrong("root") && *user_wrong("9a") && *user_wrong("-a") && *user_wrong("Ada") && *user_wrong("a b") &&
	    *user_wrong("a:b") && *user_wrong("a$(x)") && *user_wrong("é") &&
	    *user_wrong("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
	assert(!name_wrong("Ada \"$x\" O'Neil") && *name_wrong("a:b") && name_wrong("  "));
	assert(!host_wrong("my-box") && *host_wrong("-a") && *host_wrong("a.b") && host_wrong(""));
	assert(!again_wrong("a", "a") && *again_wrong("a", "b") && pass_wrong(""));

	size(500107862016, "500 GB");
	size(1000204886016, "1 TB");
	size(1840000000, "1.8 GB");
	size(999999999, "1 GB");
	size(210000000, "210 MB");
	size(0, "0 bytes");

	table_read(&t, "ada0\t5\tA \"$x\" `y`\tWindows\n\nnda0\t7\n\tno id\nda1\t1\t2\t3\t4\t5\t6");
	assert(t.n == 3 && strcmp(t.v[0][2], "A \"$x\" `y`") == 0 && strcmp(t.v[1][3], "") == 0 && strcmp(t.v[2][4], "4") == 0);
	assert(table_find(&t, "da1") == 2 && table_find(&t, "da") == -1);
	table_read(&t, "");
	assert(t.n == 0);

	clean(small, sizeof small, "a\nb\xff\xfe\x01");
	assert(g_utf8_validate(small, -1, NULL) && !strchr(small, '\n') && strncmp(small, "a?b", 3) == 0);
	clean(small, sizeof small, "éééééééééééé");
	assert(g_utf8_validate(small, -1, NULL) && strlen(small) == 14);
	strcpy(s, "éàéàéàéà");
	shorten(s, 6);
	assert(strcmp(s, "éàé…") == 0);

	n = answers_write(&a, s, sizeof s);
	assert(n > 0 && n == (int)strlen("keyboard=us\ndisk=ada0\nfs=ufs\nzone=Europe/Paris\nname=Ada = $(x) \"L\"\nuser=ada\n"
	    "password= a=b'\"$ é\nhost=box\ndesktop=full\n.\n") && memcmp(s + n - 3, "\n.\n", 3) == 0);
	strcpy(a.closed, "wifi cpu");
	n = answers_write(&a, s, sizeof s);
	assert(n > 0 && strstr(s, "\nclosed=wifi cpu\n.\n"));
	assert(answers_write(&a, s, 40) == -1);
	strcpy(a.name, "x\ndisk=ada1");
	assert(answers_write(&a, s, sizeof s) == -1);
	strcpy(a.name, "");
	assert(answers_write(&a, s, sizeof s) == -1);
	puts("ok	names, sizes, tables, answers");
	return 0;
}
