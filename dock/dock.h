/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "../kit/shell.h"

struct entry {			/* a .desktop file */
	char	*id, *name, *generic, *icon, *exec, *class, *mime;
	int	term, hide;
	struct entry *next;
};

struct entry *entry_load(const char *path);	/* a path ending .desktop; malloced */
struct entry *entry_all(void);	/* each id once; malloced */
struct entry *entry_find(const char *app_id);	/* also by class, any case, or org.x.name */
int	entry_run(struct entry *, char **files);
