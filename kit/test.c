/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * What can be checked without a compositor, in a home of its own.
 */

#include <sys/stat.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "impl.h"

/* Ctrl+C on a Greek layout, and keys that are no letters */
static void
keys(void)
{
	struct xkb_context *x = xkb_context_new(0);
	struct xkb_keymap *map = xkb_keymap_new_from_names(x, &(struct xkb_rule_names){ .layout = "gr,us" }, 0);
	struct xkb_state *st;

	assert(map && (st = xkb_state_new(map)));
	assert(xkb_state_key_get_one_sym(st, 54) == XKB_KEY_Greek_psi && latin(st, 54) == XKB_KEY_c);
	assert(latin(st, 36) == XKB_KEY_Return && latin(st, 113) == XKB_KEY_Left);
	xkb_state_unref(st);
	xkb_keymap_unref(map);
	xkb_context_unref(x);
}

int
main(void)
{
	char home[] = "/tmp/kit.XXXXXX", p[256], **v;
	int i;

	keys();
	assert(mkdtemp(home));
	setenv("HOME", home, 1);
	unsetenv("XDG_DATA_HOME");

	v = uri_parse("file:///a%20b\r\n#no\r\nhttp://x/\r\nfile://host/c%25%\r\n");
	assert(strcmp(v[0], "/a b") == 0 && strcmp(v[1], "/c%%") == 0 && v[2] == NULL);
	k_freepaths(v);

	for (i = 0; i < 3; i++) {
		snprintf(p, sizeof p, "%s/a b%%.txt", home);
		fclose(fopen(p, "w"));
		assert(k_trash(p) == 0 && access(p, F_OK) < 0);
	}
	snprintf(p, sizeof p, "cd %s && mkdir -p d/ro out && touch d/ro/x out/safe && "
	    "ln -s %s/out d/link && chmod 500 d/ro", home, home);
	assert(system(p) == 0);
	snprintf(p, sizeof p, "%s/d", home);
	assert(k_trash(p) == 0 && k_trashcount() == 4);
	assert(k_trash("/none/such") < 0 && k_trash("relative") < 0);
	assert(k_trashempty() == 0 && k_trashcount() == 0);
	snprintf(p, sizeof p, "%s/out/safe", home);
	assert(access(p, F_OK) == 0);

	snprintf(p, sizeof p, "rm -r %s", home);
	assert(system(p) == 0);
	puts("kit: ok");
	return 0;
}
