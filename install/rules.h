/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * What the installer thinks, without a window: tables, answers, names.
 */

#include <stddef.h>
#include <stdint.h>

/* what `chamesle-install list` prints: a record a line, split by tabs */
enum { NFIELD = 5 };
struct table {
	char	*(*v)[NFIELD];		/* missing ones are "" */
	int	 n;
};
void	table_read(struct table *, const char *text);	/* what was in it goes */
int	table_find(const struct table *, const char *id);	/* or -1 */

struct answers {
	char	name[128], user[24], pass[512], host[72], zone[72], disk[72];
	char	closed[64];		/* what was ticked, with spaces between; may be empty */
	const char *keyboard, *fs, *desktop;
};
/* for the engine's standard input; the length, or -1: something cannot be sent */
int	answers_write(const struct answers *, char *buf, size_t n);

/* What is wrong in a few words, or NULL.  "" is wrong but needs no words yet. */
const char *name_wrong(const char *);
const char *user_wrong(const char *);
const char *host_wrong(const char *);
const char *pass_wrong(const char *);
const char *again_wrong(const char *pass, const char *again);

void	user_from(const char *name, char *user, size_t n);	/* "Ada Lovelace": ada */
void	clean(char *out, size_t n, const char *s);	/* one line of whole letters */
void	shorten(char *s, int letters);			/* with a … at the end */
void	human(uint64_t bytes, char *s, size_t n);	/* 500 GB, as on the box */
