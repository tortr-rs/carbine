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
const char *dock_dir(void);	/* where the dock's list is */
extern const char *const dock_first[];	/* what it has before there is one */
int	dock_kept(const char *id);
void	dock_ask(const char *id, int keep);	/* the dock writes its list itself */
int	entry_run(struct entry *, char **files);
