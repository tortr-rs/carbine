/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Wi-Fi in the menu bar: wpa.c asks and tells wpa_supplicant; turning the card
 * off and on is root's, through doas.  Where wpa_supplicant is not and `net run`
 * is, netrun.c reads it and rifle's wifictl does the rest, through doas.
 */

#include <sys/socket.h>
#include <sys/wait.h>
#include <err.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bar.h"
#include "wpa.h"
#include "netrun.h"

enum { MAXNETS = 20, TRIES = 50, NTRIES = 80 };

static struct wnet nets[MAXNETS], want;
static char titles[MAXNETS][136];
static struct kwin *askwin;
static struct kw *field;
static struct ktimer *poll;
static int trying = -1, tries;

/* net run: the card, the last scan, and if the saved password is the one just typed */
static struct nrstat net;
static struct wnet seen[MAXNETS];
static int nseen, scanfd = -1, mine;
static char heard[16384], problem[160];
static size_t nheard;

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

/* its exit status; the line, if any, on its standard input and never in argv */
static int
run(char *const argv[], const char *line)
{
	int st = -1, in[2];
	pid_t pid;

	if (pipe(in) < 0)
		return -1;
	if (line)		/* it fits in the pipe */
		dprintf(in[1], "%s\n", line);
	close(in[1]);
	signal(SIGCHLD, SIG_DFL);	/* kit does not wait; we do */
	if ((pid = fork()) == 0) {
		dup2(in[0], 0);
		execvp(argv[0], argv);
		_exit(127);
	}
	close(in[0]);
	if (pid > 0)
		waitpid(pid, &st, 0);
	signal(SIGCHLD, SIG_IGN);
	return st;
}

static void say(const char *, const char *);

/* 1: done */
static int
wifictl(const char *verb, const char *what, const char *line)
{
	if (run((char *[]){ (char *)tool("CARBINE_DOAS", "doas"), "-n", "wifictl",
	    (char *)verb, (char *)what, NULL }, line) == 0)
		return 1;
	say("Wi-Fi was not changed", "doas.conf needs the line "
	    "“permit nopass :wheel as root cmd wifictl”.");
	return 0;
}

/* 1: net run is here */
static int
net_read(void)
{
	const char *path = tool("CARBINE_NETSTATUS",
	    getenv("SWC_HEADLESS") ? NULL : "/var/run/net.status");
	char text[1024];
	ssize_t n = -1;
	int fd;

	if (path && (fd = open(path, O_RDONLY)) >= 0) {
		n = read(fd, text, sizeof text - 1);
		close(fd);
	}
	text[n > 0 ? n : 0] = 0;
	nr_status(text, &net);
	return net.ifname[0] != 0;
}

static void
scanned(int fd, void *u)
{
	ssize_t n = read(fd, heard + nheard, sizeof heard - 1 - nheard);
	struct wnet v[MAXNETS];
	int found;

	if (n > 0) {
		nheard += n;
		return;
	}
	k_unwatch(fd);
	close(fd);
	scanfd = -1;
	heard[nheard] = 0;
	found = nr_scan(heard, v, MAXNETS);
	problem[0] = 0;
	if (found) {
		memcpy(seen, v, found * sizeof *v);
		nseen = found;
	} else if (nheard)
		snprintf(problem, sizeof problem, "%.*s", (int)strcspn(heard, "\n"), heard);
}

/* takes seconds: the menu shows what the last one found */
static void
scan(void)
{
	int out[2];

	if (scanfd >= 0 || pipe(out) < 0)
		return;
	nheard = 0;
	if (fork() == 0) {
		dup2(out[1], 1);
		dup2(out[1], 2);
		close(out[0]);
		execlp(tool("CARBINE_DOAS", "doas"), "doas", "-n", "wifictl", "scan", net.ifname, NULL);
		_exit(127);
	}
	close(out[1]);
	fcntl(out[0], F_SETFD, FD_CLOEXEC);
	k_watch(scanfd = out[0], scanned, NULL);
}

/* 1: done; else doas wants a password, and gets a terminal to ask in */
static void
radio(int on)
{
	const char *way = on ? "up" : "down";
	char *barrel = (char *)tool("CARBINE_TERMINAL", k_program("term", "barrel"));

	if (net.ifname[0]) {
		wifictl(on ? "on" : "off", net.ifname, NULL);
		return;
	}
	if (!on)
		wpa_ok("DISCONNECT");
	if (run((char *[]){ (char *)tool("CARBINE_DOAS", "doas"), "-n", "ifconfig",
	    (char *)wpa_if(), (char *)way, NULL }, NULL) != 0 &&
	    k_spawn((char *[]){ barrel, "-e", "/bin/sh", "-c",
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
net_waiting(void *u)
{
	char head[192], name[136];

	net_read();
	if (nr_is(&net, "joined", want.ssid)) {
		poll = NULL;
		return 0;
	}
	if (!nr_is(&net, "refused", want.ssid) && ++tries < NTRIES)
		return 1;
	poll = NULL;
	if (mine)		/* what was just saved is no good */
		wifictl("forget", want.ssid, NULL);
	else if (want.kind == W_PSK) {
		password(&want);
		return 0;
	}
	title(want.ssid, name, sizeof name);
	snprintf(head, sizeof head, "Could not join “%s”", name);
	say(head, want.kind == W_PSK ? "Check the password." : "It did not answer.");
	return 0;
}

static void
net_join(const char *pass)
{
	if (poll)
		k_untimer(poll);
	poll = NULL;
	mine = pass || want.id < 0;
	if (!wifictl(mine ? "join" : "use", want.ssid, mine ? pass ? pass : "" : NULL))
		return;
	tries = 0;
	poll = k_timer(500, net_waiting, NULL);
}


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
	if (net.ifname[0]) {
		net_join(pass);
		return;
	}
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
	net.ifname[0] = 0;
	if (k + 4 > max || (!open_wpa() && !net_read()))
		return;
	m[k++] = (struct kitem){ "-" };
	if (net.ifname[0] ? net.off : !up()) {
		m[k++] = (struct kitem){ "Wi-Fi is off", .flags = KOFF };
		m[k] = (struct kitem){ "Turn Wi-Fi On", NULL, toggle, m };
		return;
	}
	if (net.ifname[0]) {
		scan();
		/* a copy: the items point here while the next scan comes in */
		memcpy(nets, seen, sizeof nets);
		for (i = 0; i < nseen; i++)
			if ((nets[i].current = nr_is(&net, "joined", nets[i].ssid)))
				nets[i].id = 0;
		n = nseen;
	} else {
		wpa_ok("SCAN");		/* for the next time it is opened */
		n = wpa_scan(nets, MAXNETS);
	}
	for (i = 0; i < n && k < max - 2; i++) {
		title(nets[i].ssid, titles[i], sizeof titles[i]);
		m[k++] = (struct kitem){ titles[i], NULL, chosen, &nets[i],
		    .flags = (nets[i].current ? KTICK : 0) | (nets[i].kind == W_OTHER ? KOFF : 0),
		    .mark = { nets[i].kind == W_OPEN ? NULL : "lock",
		    nets[i].signal > -60 ? "wifi" : nets[i].signal > -72 ? "wifi-2" : "wifi-1" } };
	}
	if (n == 0)
		m[k++] = (struct kitem){ net.ifname[0] && problem[0] ? problem :
		    "Looking for networks…", .flags = KOFF };
	m[k++] = (struct kitem){ "-" };
	m[k] = (struct kitem){ "Turn Wi-Fi Off", NULL, toggle, NULL };
}
