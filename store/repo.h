/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#include <stddef.h>

struct pkg {
	const char *fam;		/* "" or "arch" and the like */
	const char *name, *ver, *desc;
	const char *lname, *ldesc;	/* lowercase, to search */
};
struct set {				/* what mag search or mag list said */
	struct pkg *v;
	int	n;
	char	*text, *low;
};

struct pick {
	char	*cat, *name, *title, *icon, *line;
};

void	set_read(struct set *, char *text);	/* takes the malloced text */
void	set_free(struct set *);
struct pkg *set_find(struct set *, const char *full);	/* "name" or "fam:name" */
void	full_name(const struct pkg *, char *, size_t);
int	set_search(struct set *, const char *word, struct pkg **out, int max);	/* all that match */

int	name_ok(const char *);
int	essential(const char *full);	/* the system needs it: never offered for removal */
int	upgrades(char *text, struct pkg *out, int max);	/* of mag -n upgrade; points into text */
int	picks_read(const char *file, struct pick **);	/* -1: no file */
