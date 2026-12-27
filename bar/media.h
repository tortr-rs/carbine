/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* What plays, by MPRIS: the player that started last, else one that is paused. */
struct track {
	int	playing;
	char	title[128], artist[128], player[64];
};

int	media_init(void (*changed)(void));	/* 0: no session bus */
const struct track *media_now(void);		/* NULL: nothing */
void	media_poll(void);
void	media_do(const char *what);		/* PlayPause, Next, Previous, Stop */
int	media_key(const char *what);		/* the same in a process of its own; exit status */
/* a notification; a later one of the same kind takes its place */
enum { N_TRACK, N_BATTERY, N_NET, N_KINDS };
void	notice(int kind, const char *icon, const char *title, const char *text, int urgent);
void	media_text(char *to, size_t n, const char *from);	/* one line, cut between letters */
