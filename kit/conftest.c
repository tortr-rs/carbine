/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* the settings file: bad lines, huge values, writing */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "kit.h"

int
main(void)
{
	char dir[] = "/tmp/conf.XXXXXX", file[64], sub[64];
	FILE *f;
	int i;

	assert(mkdtemp(dir));
	setenv("XDG_CONFIG_HOME", dir, 1);
	assert(!k_conf("a") && k_confnum("a", 7, 0, 9) == 7);
	assert(k_confset("a", "1") == 0 && k_confnum("a", 7, 0, 9) == 1);
	snprintf(sub, sizeof sub, "%s/carbine", dir);
	snprintf(file, sizeof file, "%s/settings", sub);
	assert((f = fopen(file, "w")));
	fputs("\nnoise\n a 3\nhuge 99999999999999999999999\nlow -99999999999999999999999\n"
	    "word ten\ntail 5x\nempty \npic /a b/c d.png\nctl x\ty\n", f);
	fwrite("nul 1\0 2\n", 1, 9, f);
	fputs("long ", f);
	for (i = 0; i < 100000; i++)
		fputc('9', f);
	fputs("\nlast 4\nlast 5", f);
	fclose(f);
	k_confload();
	assert(k_confnum("huge", 1, 0, 100) == 100 && k_confnum("low", 1, -5, 5) == -5);
	assert(k_confnum("word", 2, 0, 9) == 2 && k_confnum("tail", 2, 0, 9) == 2);
	assert(!k_conf("a") && !k_conf("empty") && !k_conf("ctl") && !k_conf("long") && !k_conf("nul"));
	assert(strcmp(k_conf("pic"), "/a b/c d.png") == 0 && k_confnum("last", 0, 0, 9) == 5);
	assert(k_confset("bad key", "1") < 0 && k_confset("k", "two\nlines") < 0);
	assert(k_confset("last", "6") == 0 && k_confset("word", NULL) == 0);
	k_confload();
	assert(k_confnum("last", 0, 0, 9) == 6 && !k_conf("word") && k_conf("pic"));
	{
		const char *const v[] = { "HDMI-A-2", "eDP-1", "DP-1" };
		int o[3];

		assert(k_screenorder(v, 3, o) == 1 && o[0] == 1 && o[1] == 2 && o[2] == 0);
		assert(k_screenorder(v, 1, o) == 0 && o[0] == 0);
		assert(k_confset("screens.main", "DP-1") == 0);
		assert(k_confset("screens.order", "HDMI-A-2 HDMI-A-1  gone DP-1 DP-1") == 0);
		assert(k_screenorder(v, 3, o) == 2 && o[0] == 0 && o[1] == 2 && o[2] == 1);
	}
	unlink(file);
	rmdir(sub);
	assert(rmdir(dir) == 0);	/* no temporary file left */
	puts("settings file: ok");
	return 0;
}
