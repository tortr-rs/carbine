/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The other programs: chamesle-install, which does the work, and wifictl.
 *
 * A run writes its events into a file, not a pipe, and holds a lock on it: so it lives on
 * if the window dies, and the next window finds it there and goes on showing it.
 */

#include <stddef.h>

const char *tool(const char *env, const char *def);
const char *engine(void);

/* runs argv, line on its standard input; then f gets all it said, and 1 if it went well */
void	job(char *const argv[], const char *line, void (*f)(char *out, int ok));

int	run_there(void);		/* one was begun, maybe by a window before this one */
int	run_start(const char *answers, size_t n);
int	run_follow(void);		/* from its first event on */
/* new events, a word and the rest; 0: it has ended and all is told */
int	run_poll(void (*event)(const char *word, const char *text));
void	run_stop(void);			/* TERM */
void	run_forget(void);
