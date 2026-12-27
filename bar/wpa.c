/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "wpa.h"

static char ctrl[PATH_MAX], ifname[16];

const char *
wpa_if(void)
{
	return ifname;
}

int
wpa_open(const char *dir)
{
	struct dirent *d;
	struct stat st;
	DIR *dp;

	ifname[0] = 0;
	if (!dir || !(dp = opendir(dir)))
		return 0;
	while ((d = readdir(dp))) {
		snprintf(ctrl, sizeof ctrl, "%s/%s", dir, d->d_name);
		if (strlen(d->d_name) < sizeof ifname && stat(ctrl, &st) == 0 && S_ISSOCK(st.st_mode) &&
		    strncmp(d->d_name, "p2p", 3) != 0) {
			strcpy(ifname, d->d_name);
			break;
		}
	}
	closedir(dp);
	return ifname[0] != 0;
}

int
wpa_ask(const char *cmd, char *reply, size_t n)
{
	struct sockaddr_un me = { .sun_family = AF_UNIX }, it = { .sun_family = AF_UNIX };
	struct timeval tv = { 1, 0 };
	const char *run = getenv("XDG_RUNTIME_DIR");
	ssize_t r = -1;
	int fd;

	reply[0] = 0;
	if (!ifname[0] || strlen(ctrl) >= sizeof it.sun_path ||
	    (size_t)snprintf(me.sun_path, sizeof me.sun_path, "%s/wpa-%d", run ? run : "/tmp",
	    (int)getpid()) >= sizeof me.sun_path)
		return 0;
	strcpy(it.sun_path, ctrl);
	if ((fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0)) < 0)
		return 0;
	unlink(me.sun_path);
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
	if (bind(fd, (struct sockaddr *)&me, sizeof me) == 0 &&
	    connect(fd, (struct sockaddr *)&it, sizeof it) == 0 &&
	    send(fd, cmd, strlen(cmd), 0) >= 0)
		r = recv(fd, reply, n - 1, 0);
	close(fd);
	unlink(me.sun_path);
	reply[r < 0 ? 0 : r] = 0;
	return r >= 0;
}

int
wpa_ok(const char *fmt, ...)
{
	char cmd[256], reply[64];
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(cmd, sizeof cmd, fmt, ap);
	va_end(ap);
	return n < (int)sizeof cmd && wpa_ask(cmd, reply, sizeof reply) && strncmp(reply, "OK", 2) == 0;
}

static int
hex(int c)
{
	return isdigit(c) ? c - '0' : (tolower(c) - 'a') + 10;
}

/* names come as printf_encode wrote them; returns the length */
static int
decode(const char *s, char out[33])
{
	int n = 0;

	for (; *s && n < 32; s++) {
		if (*s != '\\' || !s[1]) {
			out[n++] = *s;
			continue;
		}
		switch (*++s) {
		case 'n': out[n++] = '\n'; break;
		case 'r': out[n++] = '\r'; break;
		case 't': out[n++] = '\t'; break;
		case 'e': out[n++] = 033; break;
		case 'x':
			if (isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
				out[n++] = hex((unsigned char)s[1]) * 16 + hex((unsigned char)s[2]);
				s += 2;
			}
			break;
		default: out[n++] = *s;
		}
	}
	out[n] = 0;
	return n;
}

static struct wnet *
named(struct wnet *v, int n, const char *ssid, int len)
{
	int i;

	for (i = 0; i < n; i++)
		if (v[i].len == len && memcmp(v[i].ssid, ssid, len) == 0)
			return &v[i];
	return NULL;
}

/* tab separated fields; the last takes what is left */
static int
fields(char *line, char *f[], int n)
{
	int i;

	for (i = 0; i < n && line; i++)
		f[i] = i == n - 1 ? line : strsep(&line, "\t");
	return i;
}

static int
stronger(const void *a, const void *b)
{
	return ((const struct wnet *)b)->signal - ((const struct wnet *)a)->signal;
}

int
wpa_scan(struct wnet *v, int max)
{
	static char buf[16384];
	char *p, *line, *f[5], ssid[33];
	struct wnet *w;
	int n = 0, len;

	if (!wpa_ask("SCAN_RESULTS", buf, sizeof buf))
		return 0;
	for (p = buf, strsep(&p, "\n"); (line = strsep(&p, "\n")); ) {	/* a head line */
		if (fields(line, f, 5) != 5 || !(len = decode(f[4], ssid)) || !ssid[0])
			continue;
		if ((w = named(v, n, ssid, len))) {
			if (atoi(f[2]) > w->signal)
				w->signal = atoi(f[2]);
			continue;
		}
		if (n == max)
			continue;
		w = &v[n++];
		memcpy(w->ssid, ssid, sizeof ssid);
		w->len = len;
		w->signal = atoi(f[2]);
		w->kind = strstr(f[3], "PSK") ? W_PSK :
		    strstr(f[3], "WPA") || strstr(f[3], "RSN") || strstr(f[3], "WEP") ? W_OTHER : W_OPEN;
		w->id = -1;
		w->current = 0;
	}
	if (wpa_ask("LIST_NETWORKS", buf, sizeof buf))
		for (p = buf, strsep(&p, "\n"); (line = strsep(&p, "\n")); ) {
			if (fields(line, f, 4) != 4)
				continue;
			len = decode(f[1], ssid);
			if (!(w = named(v, n, ssid, len)))
				continue;
			if (w->id < 0 || strstr(f[3], "[CURRENT]"))
				w->id = atoi(f[0]);
			if (strstr(f[3], "[CURRENT]") && wpa_joined(w->id))
				w->current = 1;
		}
	qsort(v, n, sizeof *v, stronger);
	return n;
}

int
wpa_passok(const char *s)
{
	size_t i, n = strlen(s);

	if (n == 64)
		return strspn(s, "0123456789abcdefABCDEF") == 64;
	for (i = 0; i < n; i++)
		if ((unsigned char)s[i] < 32 || s[i] == 127)
			return 0;
	return n >= 8 && n <= 63;
}

int
wpa_join(const struct wnet *w, const char *pass)
{
	char name[65], reply[64], quote[2] = "";
	int i, id = w->id;

	if (id >= 0 && !pass)
		return wpa_ok("SELECT_NETWORK %d", id) ? id : -1;
	if (w->kind == W_OTHER || (w->kind == W_PSK) != (pass != NULL) || (pass && !wpa_passok(pass)))
		return -1;
	if (!wpa_ask("ADD_NETWORK", reply, sizeof reply) || !isdigit((unsigned char)reply[0]))
		return -1;
	id = atoi(reply);
	for (i = 0; i < w->len; i++)		/* in hex nothing in a name means anything */
		snprintf(name + 2 * i, 3, "%02x", (unsigned char)w->ssid[i]);
	if (pass && strlen(pass) != 64)
		strcpy(quote, "\"");
	if (!wpa_ok("SET_NETWORK %d ssid %s", id, name) ||
	    !(pass ? wpa_ok("SET_NETWORK %d psk %s%s%s", id, quote, pass, quote) :
	    wpa_ok("SET_NETWORK %d key_mgmt NONE", id)) ||
	    !wpa_ok("SELECT_NETWORK %d", id)) {
		wpa_ok("REMOVE_NETWORK %d", id);
		return -1;
	}
	return id;
}

int
wpa_joined(int id)
{
	char buf[1024], want[32], *p;

	if (!wpa_ask("STATUS", buf, sizeof buf) || !strstr(buf, "\nwpa_state=COMPLETED"))
		return 0;
	snprintf(want, sizeof want, "\nid=%d\n", id);
	p = strstr(buf, want);
	return p != NULL;
}

int
wpa_keep(void)
{
	wpa_ok("ENABLE_NETWORK all");
	return wpa_ok("SAVE_CONFIG");
}

/* it did not work: a new one is forgotten, and the old ones may be used again */
void
wpa_undo(const struct wnet *w, int id)
{
	if (id >= 0 && id != w->id)
		wpa_ok("REMOVE_NETWORK %d", id);
	wpa_ok("ENABLE_NETWORK all");
	wpa_ok("RECONNECT");
}
