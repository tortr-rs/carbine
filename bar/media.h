/*-
 * SPDX-License-Identifier: BSD-2-Clause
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
void	media_text(char *to, size_t n, const char *from);	/* one line, cut between letters */
