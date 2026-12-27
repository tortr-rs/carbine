/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#include <string.h>

#include "netrun.h"
#include "wpa.h"

void
nr_status(const char *s, struct nrstat *st)
{
	char name[16];
	int n, len;

	memset(st, 0, sizeof *st);
	for (; *s; s += len + (s[len] == '\n')) {
		len = strcspn(s, "\n");
		n = 0;
		sscanf(s, "%15s %n", name, &n);
		if (strncmp(name, "wlan", 4) != 0 || n == 0 || n > len ||
		    (st->ifname[0] && strcmp(name, st->ifname) != 0))
			continue;
		if (len - n == 3 && strncmp(s + n, "off", 3) == 0)
			st->off = 1;
		else if (len - n > 5 && strncmp(s + n, "wifi ", 5) == 0)
			snprintf(st->state, sizeof st->state, "%.*s", len - n - 5, s + n + 5);
		strcpy(st->ifname, name);
	}
}

int
nr_is(const struct nrstat *st, const char *what, const char *ssid)
{
	size_t n = strlen(what);

	return strncmp(st->state, what, n) == 0 && st->state[n] == ' ' &&
	    strcmp(st->state + n + 1, ssid) == 0;
}

static int
hex(int c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

int
nr_scan(const char *s, struct wnet *v, int max)
{
	char sec[8], known[8], name[65];
	int n = 0, len, i, at, dbm, hi, lo;

	for (; *s && n < max; s += len + (s[len] == '\n')) {
		struct wnet w = {0};

		len = strcspn(s, "\n");
		at = 0;
		if (sscanf(s, "%d %7s %7s %n", &dbm, sec, known, &at) != 3 || at == 0 || at >= len ||
		    len - at > 64 || (len - at) % 2)
			continue;
		memcpy(name, s + at, len - at);
		for (i = 0; i < (len - at) / 2; i++) {
			hi = hex(name[2 * i]);
			lo = hex(name[2 * i + 1]);
			if (hi < 0 || lo < 0 || (hi == 0 && lo == 0))
				break;	/* a NUL cannot be an argument */
			w.ssid[w.len++] = hi << 4 | lo;
		}
		if (w.len != (len - at) / 2)
			continue;
		for (i = 0; i < n && strcmp(v[i].ssid, w.ssid) != 0; i++)
			;
		if (i < n)
			continue;
		w.signal = dbm;
		w.kind = strcmp(sec, "open") == 0 ? W_OPEN : strcmp(sec, "wpa2") == 0 ? W_PSK : W_OTHER;
		w.id = strcmp(known, "known") == 0 ? 0 : -1;
		v[n++] = w;
	}
	return n;
}
