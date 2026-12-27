/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* What wpa_supplicant knows, asked over its control socket: no root, no shell.
 * The socket is wheel's. */

enum { W_OPEN, W_PSK, W_OTHER };

struct wnet {
	char	ssid[33];		/* the bytes of the name */
	int	len;
	int	signal;			/* dBm */
	int	kind;
	int	id;			/* known: its number there, else -1 */
	int	current;
};

int	wpa_open(const char *dir);	/* the first interface in dir; 0: none */
const char *wpa_if(void);
int	wpa_ask(const char *cmd, char *reply, size_t n);	/* 1: answered */
int	wpa_ok(const char *fmt, ...);	/* 1: it said OK */
int	wpa_scan(struct wnet *, int max);	/* strongest first, each name once */

/* 8 to 63 printable characters, or 64 hex digits */
int	wpa_passok(const char *);
/* starts joining; the network's number, or -1.  pass NULL: open, or known */
int	wpa_join(const struct wnet *, const char *pass);
int	wpa_joined(int id);
/* it worked: the others stay usable, and /etc/wpa_supplicant.conf learns it */
int	wpa_keep(void);
void	wpa_undo(const struct wnet *, int id);
