/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bt.h"

/* each device has its lines between two marks, so that they can go again */
#define DROP	"drop() { [ -f \"$1\" ] && sed \"/^# carbine $a\\$/,/^# end $a\\$/d\" \"$1\" >\"$1.new\" && " \
		"cat \"$1.new\" >\"$1\" && rm \"$1.new\"; }\n"
#define RESTART	"service hcsecd restart\nservice bthidd restart\n"

/* Chamesle has no sysrc; its service is svc, which takes its own enable */
const char cups_start[] =
    "if command -v sysrc >/dev/null; then sysrc cupsd_enable=YES; else svc enable cupsd; fi && "
    "service cupsd start";

const char bt_pair[] =
    "a=$1 pin=$2 h=$3 d=$4\n"
    DROP
    "drop \"$h\"\n"
    "printf '# carbine %s\\ndevice {\\n\\tbdaddr\\t%s;\\n\\tname\\t\"carbine\";\\n\\tkey\\tnokey;\\n"
    "\\tpin\\t\"%s\";\\n}\\n# end %s\\n' \"$a\" \"$a\" \"$pin\" \"$a\" >>\"$h\" || exit 1\n"
    "if command -v sysrc >/dev/null; then sysrc hcsecd_enable=YES bthidd_enable=YES; "
    "else svc enable hcsecd bthidd; fi\n"
    "service hcsecd restart\n"
    "if ! q=$(bthidcontrol -a \"$a\" query) || [ -z \"$q\" ]; then\n"
    "	echo 'The device did not answer.  Is it still waiting to be paired?' >&2\n"
    "	drop \"$h\"; service hcsecd restart; exit 1\n"
    "fi\n"
    "drop \"$d\"\n"
    "printf '# carbine %s\\n%s\\n# end %s\\n' \"$a\" \"$q\" \"$a\" >>\"$d\" || exit 1\n"
    "chmod 644 \"$d\"\n"
    "service bthidd restart\n";

const char bt_forget[] =
    "a=$1 h=$3 d=$4\n"
    DROP
    "drop \"$h\"\n"
    "drop \"$d\"\n"
    "bthidcontrol -a \"$a\" forget\n"
    RESTART;

int
bt_addr(const char *s)
{
	int i;

	for (i = 0; i < 17; i++)
		if (i % 3 == 2 ? s[i] != ':' : !isxdigit((unsigned char)s[i]))
			return 0;
	return s[17] == 0;
}

/* "	BD_ADDR: xx" and "	Class: b2:b1:b0" for each */
int
bt_inquiry(char *s, struct btdev *v, int max)
{
	char *line, addr[18] = "";
	unsigned b1, b0;
	int n = 0, i, kind;

	while ((line = strsep(&s, "\n"))) {
		line += strspn(line, " \t");
		if (strncmp(line, "BD_ADDR: ", 9) == 0)
			snprintf(addr, sizeof addr, "%s", line + 9);
		if (sscanf(line, "Class: %*x:%x:%x", &b1, &b0) != 2 || !bt_addr(addr))
			continue;
		kind = (b1 & 0x1f) == 5 ? (b0 & 0x40 ? BT_KEYBOARD : 0) | (b0 & 0x80 ? BT_MOUSE : 0) : 0;
		for (i = 0; i < n && strcmp(v[i].addr, addr); i++)
			;
		if (kind && i == n && n < max) {
			memset(&v[n], 0, sizeof *v);
			strcpy(v[n].addr, addr);
			v[n++].kind = kind;
		}
		addr[0] = 0;
	}
	return n;
}

int
bt_name(char *s, char *name, size_t n)
{
	char *line, *p;

	while ((line = strsep(&s, "\n")))
		if (strncmp(line, "Name: ", 6) == 0) {
			snprintf(name, n, "%s", line + 6);
			for (p = name; *p; p++)
				if ((unsigned char)*p < 32 || *p == 127)
					*p = '?';
			return *name != 0;
		}
	return 0;
}

int
bt_known(char *s, struct btdev *v, int max)
{
	char *line, addr[18];
	int n = 0;

	while ((line = strsep(&s, "\n")) && n < max) {
		line += strspn(line, " \t");
		if (strncmp(line, "bdaddr", 6) || sscanf(line + 6, " %17[0-9a-fA-F:];", addr) != 1 ||
		    !bt_addr(addr))
			continue;
		memset(&v[n], 0, sizeof *v);
		strcpy(v[n++].addr, addr);
	}
	return n;
}
