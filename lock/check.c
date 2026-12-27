/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * Setuid root.  Exit 0 if the line on stdin is the password of the user who
 * runs it, 1 if not.
 */

#include <pwd.h>
#include <string.h>
#include <unistd.h>

int
main(int argc, char *argv[])
{
	char pass[1024], *hash, *got;
	unsigned char bad = 1;
	struct passwd *pw;
	size_t i, n = 0;

	if (argc > 1)
		return 1;
	while (n < sizeof(pass) - 1 && read(0, pass + n, 1) == 1 && pass[n] != '\n')
		n++;
	pass[n] = '\0';
	if ((pw = getpwuid(getuid())) && (hash = pw->pw_passwd) && *hash &&
	    *hash != '*' && (got = crypt(pass, hash)) && strlen(got) == strlen(hash))
		for (bad = 0, i = 0; hash[i]; i++)
			bad |= got[i] ^ hash[i];
	explicit_bzero(pass, sizeof(pass));
	if (bad)
		usleep(1500000);
	return bad != 0;
}
