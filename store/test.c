/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * mag's words read, on samples; the list of picks.
 */

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "repo.h"

int
main(int argc, char **argv)
{
	struct set s = {0};
	struct pkg *f[4], u[4], *p;
	struct pick *picks;
	char name[64], up[] = "install (2)\n  vlc  3.1  latest, was 3.0\n  new  1  latest\n\narch:\ninstall (1)\n"
	    "  steam  2  extra, built here, was 1\n\ngentoo:\neverything is up to date\n";
	int i, n;

	set_read(&s, strdup("vlc 3.0  Plays Video  [deb]\nvlc 2.0  old\nxvlc 1  x\nbare 1.0\n\narch:\n"
	    "steam 1.0  Valve's: store:\nvlc 3.1  vlc again\nplayer 1  wraps VLC\n"));
	assert(s.n == 6);
	assert((p = set_find(&s, "arch:steam")) && strcmp(p->desc, "Valve's: store:") == 0);
	assert(set_find(&s, "bare") && !set_find(&s, "steam") && !set_find(&s, "arch:bare"));
	assert(set_search(&s, "VLC", f, 4) == 4);
	full_name(f[0], name, sizeof name);
	assert(strcmp(name, "vlc") == 0);		/* itself, ours first */
	full_name(f[1], name, sizeof name);
	assert(strcmp(name, "arch:vlc") == 0);
	assert(strcmp(f[2]->name, "xvlc") == 0 && strcmp(f[3]->name, "player") == 0);
	assert(set_search(&s, "v", f, 1) > 1);		/* counted past what fits */
	set_free(&s);
	set_read(&s, strdup(""));
	assert(s.n == 0 && !set_find(&s, "x") && set_search(&s, "x", f, 4) == 0);

	assert(upgrades(up, u, 4) == 2);
	assert(!strcmp(u[0].name, "vlc") && !strcmp(u[0].ver, "3.1") && !strcmp(u[0].desc, "3.0"));
	assert(!strcmp(u[1].fam, "arch") && !strcmp(u[1].name, "steam") && !strcmp(u[1].desc, "1"));

	assert(name_ok("arch:steam") && name_ok("gtk+3") && !name_ok("-f") && !name_ok("./x.deb") &&
	    !name_ok("a b") && !name_ok(""));
	assert(essential("doas") && essential("mag") && essential("arch:glibc") && essential("libX11") &&
	    essential("drm-612-kmod") && essential("gpu-firmware-intel-kmod-skylake"));
	assert(!essential("firefox") && !essential("libreoffice") && !essential("arch:steam"));

	n = picks_read(argc > 1 ? argv[1] : "picks", &picks);
	assert(n >= 40);
	for (i = 0; i < n; i++)		/* a pick can always be taken off again */
		assert(picks[i].cat[0] && picks[i].line[0] && !essential(picks[i].name));
	puts("store: ok");
	return 0;
}
