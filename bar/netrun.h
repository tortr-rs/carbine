/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* What `net run` says in its status file and `wifictl scan` prints. */

struct wnet;

struct nrstat {
	char	ifname[16];		/* the first wlan; "": none */
	int	off;
	char	state[48];		/* "joined NAME", "refused NAME", "looking"... */
};

void	nr_status(const char *text, struct nrstat *);
/* 1: the state is what, for the network of this name */
int	nr_is(const struct nrstat *, const char *what, const char *ssid);
/* strongest first as they come, each name once; known ones have id 0, others -1 */
int	nr_scan(const char *text, struct wnet *, int max);
