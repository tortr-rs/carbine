/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * wpa.c against a stand-in for wpa_supplicant; the real one is not touched.
 * "test serve DIR" only stands in, to look at the menu.
 */
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <err.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bar.h"
#include "media.h"
#include "netrun.h"
#include "wpa.h"

/* the password of every network here */
#define PASS	"open \"sesame\""

static void
serve(int fd, const char *log)
{
	static struct { char ssid[65], psk[80]; int gone; } net[16] = { { "486f6d65", "\"" PASS "\"" } };
	int nnet = 1, cur = 0, up = 1, i, id;
	char in[512], out[4096], a[80];

	for (;;) {
		struct sockaddr_un from;
		socklen_t fl = sizeof from;
		ssize_t n = recvfrom(fd, in, sizeof in - 1, 0, (struct sockaddr *)&from, &fl);
		FILE *f;

		if (n < 0)
			continue;
		in[n] = 0;
		if (log && (f = fopen(log, "a"))) {
			fprintf(f, "%s\n", in);
			fclose(f);
		}
		strcpy(out, "OK\n");
		if (strcmp(in, "SCAN_RESULTS") == 0)
			strcpy(out, "bssid / frequency / signal level / flags / ssid\n"
			    "00:00:00:00:00:01\t2412\t-48\t[WPA2-PSK-CCMP][ESS]\tHome\n"
			    "00:00:00:00:00:02\t2412\t-80\t[WPA2-PSK-CCMP][ESS]\tHome\n"
			    "00:00:00:00:00:03\t2437\t-63\t[ESS]\tCaf\\xc3\\xa9 $(reboot); \\\"q\\\"\n"
			    "00:00:00:00:00:04\t2462\t-70\t[WPA2-PSK-CCMP][ESS]\tNext door\n"
			    "00:00:00:00:00:05\t5180\t-77\t[WPA2-EAP-CCMP][ESS]\tOffice\n"
			    "00:00:00:00:00:06\t5180\t-90\t[ESS]\t-\n"
			    "00:00:00:00:00:07\t5180\t-91\t[ESS]\t\\x00\\x00\n");
		else if (strcmp(in, "LIST_NETWORKS") == 0) {
			strcpy(out, "network id / ssid / bssid / flags\n");
			if (!net[0].gone)
				snprintf(out + strlen(out), 100, "0\tHome\tany\t%s\n", cur == 0 ? "[CURRENT]" : "");
		} else if (strcmp(in, "STATUS") == 0) {
			id = cur >= 0 && (!net[cur].psk[0] || !strcmp(net[cur].psk, "\"" PASS "\"")) ? cur : -1;
			snprintf(out, sizeof out, "bssid=x\nid=%d\nwpa_state=%s\n", id,
			    up && id >= 0 ? "COMPLETED" : "SCANNING");
		} else if (strcmp(in, "ADD_NETWORK") == 0)
			snprintf(out, sizeof out, "%d\n", nnet++);
		else if (sscanf(in, "SET_NETWORK %d ssid %64s", &id, a) == 2 && id < 16)
			strcpy(net[id].ssid, a);
		else if (sscanf(in, "SET_NETWORK %d psk %79[^\n]", &id, a) == 2 && id < 16)
			strcpy(net[id].psk, a);
		else if (sscanf(in, "SELECT_NETWORK %d", &i) == 1)
			cur = i;
		else if (sscanf(in, "REMOVE_NETWORK %d", &i) == 1 && i < 16) {
			net[i].gone = 1;
			if (cur == i)
				cur = -1;
		} else if (strcmp(in, "DISCONNECT") == 0)
			up = 0;
		else if (strcmp(in, "RECONNECT") == 0)
			up = 1;
		sendto(fd, out, strlen(out), 0, (struct sockaddr *)&from, fl);
	}
}

static int bad;

static void
is(const char *what, int ok)
{
	printf("%s\t%s\n", ok ? "ok" : "NOT", what);
	bad |= !ok;
}

static int
logged(const char *log, const char *line)
{
	char buf[512];
	int found = 0;
	FILE *f = fopen(log, "r");

	while (f && fgets(buf, sizeof buf, f)) {
		buf[strcspn(buf, "\n")] = 0;
		found |= strcmp(buf, line) == 0;
	}
	if (f)
		fclose(f);
	return found;
}

static void
net_run(void)
{
	struct nrstat st;
	struct wnet w[8];

	nr_status("em0 link up\nwlan0 wifi joined My Home\nwlan0 link up\nwlan1 off\n", &st);
	is("the first wlan", !strcmp(st.ifname, "wlan0") && !st.off);
	is("joined, spaces and all", nr_is(&st, "joined", "My Home") && !nr_is(&st, "joined", "My") &&
	    !nr_is(&st, "refused", "My Home"));
	nr_status("wlan0 off\n", &st);
	is("off", st.off && !strcmp(st.ifname, "wlan0"));
	nr_status("em0 off\n", &st);
	is("no wlan", !st.ifname[0]);
	/* Home twice, a quote and a command, a NUL, odd hex, junk, hidden */
	is("a scan", nr_scan("-40 wpa2 known 486f6d65\n-50 wpa2 - 486f6d65\n-60 open - 2428782922\n"
	    "-61 open - 410041\n-62 open - 414\ndoas: no\n-63 open - \n-70 wpa3 - 4e\n", w, 8) == 3 &&
	    !strcmp(w[0].ssid, "Home") && w[0].kind == W_PSK && w[0].id == 0 && w[0].signal == -40 &&
	    !strcmp(w[1].ssid, "$(x)\"") && w[1].kind == W_OPEN && w[1].id == -1 && w[2].kind == W_OTHER);
}

static void
told(void)
{
	char was[32];

	is("10 and 5 percent, each once", !battery_warn(60, 0) && battery_warn(10, 0) == 10 && !battery_warn(11, 0) &&
	    !battery_warn(9, 0) && battery_warn(5, 0) == 5 && !battery_warn(3, 0));
	is("again after it was plugged in", !battery_warn(4, 1) && battery_warn(4, 0) == 5 && !battery_warn(-1, 0));
	is("no news at the start", net_news("Home", was, sizeof was, 2) == 0);
	is("a short gap is no news", !net_news("", was, sizeof was, 2) && !net_news("Home", was, sizeof was, 2));
	is("gone", !net_news("", was, sizeof was, 2) && net_news("", was, sizeof was, 2) == -1 && !strcmp(was, "Home"));
	was[0] = 0;
	is("and joined", net_news("Cafe", was, sizeof was, 2) == 1 && !strcmp(was, "Cafe"));
}

/* a title comes from anybody's web page */
static void
texts(void)
{
	char b[8];

	media_text(b, sizeof b, "a\nb\tc");
	is("a title is one line", strcmp(b, "a b c") == 0);
	media_text(b, sizeof b, "abcde\xc3\xa9\xc3\xa9");
	is("a title is cut between letters", strcmp(b, "abcde\xc3\xa9") == 0);
	media_text(b, sizeof b, "abcdef\xc3\xa9");
	is("and not inside one", strcmp(b, "abcdef") == 0);
}

int
main(int argc, char **argv)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	char tmp[] = "/tmp/wpa.XXXXXX", log[256] = "", *dir;
	struct wnet v[16];
	pid_t pid = 0;
	int fd, n, id;

	if (argc == 3 && strcmp(argv[1], "serve") == 0)
		dir = argv[2], snprintf(log, sizeof log, "%s/log", dir);
	else if (!(dir = mkdtemp(tmp)))
		err(1, "mkdtemp");
	else
		snprintf(log, sizeof log, "%s/log", dir);
	snprintf(a.sun_path, sizeof a.sun_path, "%s/wlan9", dir);
	unlink(a.sun_path);
	if ((fd = socket(AF_UNIX, SOCK_DGRAM, 0)) < 0 || bind(fd, (struct sockaddr *)&a, sizeof a) < 0)
		err(1, "%s", a.sun_path);
	if (dir != tmp || (pid = fork()) == 0)
		serve(fd, log[0] ? log : NULL);
	close(fd);
	setenv("XDG_RUNTIME_DIR", dir, 1);

	is("the interface", wpa_open(dir) && !strcmp(wpa_if(), "wlan9"));
	n = wpa_scan(v, 16);
	is("each name once, strongest first", n == 5 && !strcmp(v[0].ssid, "Home") && v[0].signal == -48);
	is("the current one", v[0].current && v[0].id == 0 && !v[1].current);
	is("a hostile name is its bytes", !strcmp(v[1].ssid, "Caf\xc3\xa9 $(reboot); \"q\""));
	is("open, password, other", v[1].kind == W_OPEN && v[2].kind == W_PSK && v[3].kind == W_OTHER);
	is("passwords", !wpa_passok("short") && wpa_passok(PASS) && !wpa_passok("line\nbreak!"));
	is("no password, no join", wpa_join(&v[2], NULL) == -1);
	is("another kind, no join", wpa_join(&v[3], PASS) == -1);
	id = wpa_join(&v[2], "wrong password");
	is("a wrong password", id > 0 && !wpa_joined(id));
	wpa_undo(&v[2], id);
	is("is forgotten", logged(log, "REMOVE_NETWORK 1") && !logged(log, "SAVE_CONFIG"));
	id = wpa_join(&v[2], PASS);
	is("joined", id > 0 && wpa_joined(id));
	is("the name goes in hex", logged(log, "SET_NETWORK 2 ssid 4e65787420646f6f72"));
	is("and is saved", wpa_keep() && logged(log, "SAVE_CONFIG"));
	id = wpa_join(&v[1], NULL);
	is("an open one", id > 0 && logged(log, "SET_NETWORK 3 key_mgmt NONE"));
	is("a known one needs nothing", wpa_join(&v[0], NULL) == 0 && wpa_joined(0));

	net_run();
	texts();
	told();

	kill(pid, SIGTERM);
	waitpid(pid, NULL, 0);
	unlink(a.sun_path);
	unlink(log);
	rmdir(dir);
	return bad;
}
