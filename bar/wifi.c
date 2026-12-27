/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Wi-Fi in the menu bar: wpa.c asks and tells wpa_supplicant; turning the card
 * off and on is root's, through doas.
 */

#include <sys/socket.h>
#include <sys/wait.h>
#include <err.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bar.h"
#include "wpa.h"

enum { MAXNETS = 20, TRIES = 50 };

static struct wnet nets[MAXNETS], want;
static char titles[MAXNETS][136];
static struct kwin *askwin;
static struct kw *field;
static struct ktimer *poll;
static int trying = -1, tries;

static const char *
tool(const char *env, const char *def)
{
	const char *s = getenv(env);

	return s ? s : def;
}

/* in a test the real one is left alone */
static int
open_wpa(void)
{
	return wpa_open(tool("CARBINE_WPA", getenv("SWC_HEADLESS") ? NULL : "/var/run/wpa_supplicant"));
}

/* A name is anybody's: whole letters, one line, and never a separator. */
static void
title(const char *ssid, char *out, size_t n)
{
	char *s = g_utf8_make_valid(ssid, -1), *p;

	for (p = s; *p; p++)
		if ((unsigned char)*p < 32 || *p == 127)
			*p = '?';
	snprintf(out, n, "%s%s", s, strcmp(s, "-") == 0 ? " " : "");
	g_free(s);
}

static int
up(void)
{
	struct ifaddrs *all, *a;
	int on = 1;

	if (getifaddrs(&all) < 0)
		return on;
	for (a = all; a; a = a->ifa_next)
		if (strcmp(a->ifa_name, wpa_if()) == 0)
			on = (a->ifa_flags & IFF_UP) != 0;
	freeifaddrs(all);
	return on;
}

/* 1: done; else doas wants a password, and gets a terminal to ask in */
static void
radio(int on)
{
	const char *doas = tool("CARBINE_DOAS", "doas"), *way = on ? "up" : "down";
	char *barrel = (char *)tool("CARBINE_TERMINAL", k_program("term", "barrel"));
	int st = -1;
	pid_t pid;

	if (!on)
		wpa_ok("DISCONNECT");
	signal(SIGCHLD, SIG_DFL);	/* kit does not wait; we do */
	if ((pid = fork()) == 0) {
		execlp(doas, doas, "-n", "ifconfig", wpa_if(), way, NULL);
		_exit(127);
	}
	if (pid > 0)
		waitpid(pid, &st, 0);
	signal(SIGCHLD, SIG_IGN);
	if (st != 0 && k_spawn((char *[]){ barrel, "-e", "/bin/sh", "-c",
	    "doas ifconfig \"$1\" \"$2\" || { printf 'Press Return to close. '; read x; }",
	    "sh", (char *)wpa_if(), (char *)way, NULL }) < 0)
		warn("%s", barrel);
	if (on)
		wpa_ok("RECONNECT");
}

static void toggle(struct kitem *i) { radio(i->u != NULL); }

static int
shut(void *u)
{
	if (askwin)
		k_close(askwin);
	askwin = NULL;
	field = NULL;
	return 0;
}

static void
told(int n, void *u)
{
	shut(NULL);
}

static void
say(const char *head, const char *text)
{
	static const char *const b[] = { "OK", NULL };

	if (askwin)
		return;
	askwin = k_layer("ask", 3, 1 | 2 | 4 | 8, 0, 0, -1, 1);
	k_alert(askwin, head, text, b, told, NULL);
}

static void password(const struct wnet *);

static int
waiting(void *u)
{
	char head[192], name[136];
	int id = trying;

	if (wpa_joined(id)) {
		if (want.id >= 0 && want.id != id)	/* it had an old password */
			wpa_ok("REMOVE_NETWORK %d", want.id);
		if (!wpa_keep())
			say("Joined, but not remembered", "wpa_supplicant may not write "
			    "/etc/wpa_supplicant.conf: it needs the line update_config=1.");
	} else if (++tries < TRIES)
		return 1;
	else {
		wpa_undo(&want, id);
		if (want.kind == W_PSK && id == want.id)
			password(&want);	/* what is saved is no good */
		else {
			title(want.ssid, name, sizeof name);
			snprintf(head, sizeof head, "Could not join “%s”", name);
			say(head, want.kind == W_PSK ? "Check the password." : "It did not answer.");
		}
	}
	trying = -1;
	poll = NULL;
	return 0;
}

static void
join(const char *pass)
{
	if (poll) {
		k_untimer(poll);
		poll = NULL;
		wpa_undo(&want, trying);
	}
	if ((trying = wpa_join(&want, pass)) < 0) {
		say("Could not join", "wpa_supplicant did not take the network.");
		return;
	}
	tries = 0;
	poll = k_timer(500, waiting, NULL);
}

static void
cancel(struct kw *w)
{
	k_timer(0, shut, NULL);		/* not under the button's feet */
}

static void
enter(struct kw *w)
{
	char pass[80];

	if (!field || !wpa_passok(k_field_text(field)))
		return;
	snprintf(pass, sizeof pass, "%s", k_field_text(field));
	k_timer(0, shut, NULL);
	join(pass);
	memset(pass, 0, sizeof pass);
}

static void
password(const struct wnet *n)
{
	struct kw *col = k_col(12, 20), *row = k_row(12, 0), *b;
	char head[192], name[136];

	if (askwin)
		return;
	want = *n;
	title(n->ssid, name, sizeof name);
	snprintf(head, sizeof head, "Password for “%s”", name);
	askwin = k_layer("ask", 3, 1 | 2 | 4 | 8, 0, 0, -1, 1);
	k_add(col, k_label(head, KBOLD), 0);
	field = k_field("8 characters or more", NULL, enter, NULL);
	k_field_secret(field);
	k_add(col, field, 0);
	k_add(row, k_space(0), 1);
	b = k_add(row, k_button("Cancel", cancel, NULL), 0);
	k_button_key(b, 2);
	b = k_add(row, k_button("Join", enter, NULL), 0);
	k_button_key(b, 1);
	k_add(col, row, 0);
	k_sheet(askwin, col, 380, 140);
}

static void
chosen(struct kitem *i)
{
	struct wnet *n = i->u;

	if (n->current)
		return;
	want = *n;
	if (n->id >= 0 || n->kind == W_OPEN)
		join(NULL);
	else
		password(n);
}

/* Appends to the menu at m, with room for max items before the {0}. */
void
wifi_menu(struct kitem *m, int max)
{
	int n, i, k = 0;

	while (m[k].title)
		k++;
	if (!open_wpa() || k + 4 > max)
		return;
	m[k++] = (struct kitem){ "-" };
	if (!up()) {
		m[k++] = (struct kitem){ "Wi-Fi is off", .flags = KOFF };
		m[k] = (struct kitem){ "Turn Wi-Fi On", NULL, toggle, m };
		return;
	}
	wpa_ok("SCAN");		/* for the next time it is opened */
	n = wpa_scan(nets, MAXNETS);
	for (i = 0; i < n && k < max - 2; i++) {
		title(nets[i].ssid, titles[i], sizeof titles[i]);
		m[k++] = (struct kitem){ titles[i], NULL, chosen, &nets[i],
		    .flags = (nets[i].current ? KTICK : 0) | (nets[i].kind == W_OTHER ? KOFF : 0),
		    .mark = { nets[i].kind == W_OPEN ? NULL : "lock",
		    nets[i].signal > -60 ? "wifi" : nets[i].signal > -72 ? "wifi-2" : "wifi-1" } };
	}
	if (n == 0)
		m[k++] = (struct kitem){ "Looking for networks…", .flags = KOFF };
	m[k++] = (struct kitem){ "-" };
	m[k] = (struct kitem){ "Turn Wi-Fi Off", NULL, toggle, NULL };
}
