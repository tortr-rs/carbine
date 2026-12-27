/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <err.h>
#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "bar.h"
#include "look.h"
#include "media.h"

enum { LOGOUT, RESTART, SHUTDOWN };

/* what can be clicked: 0 the logo, then the app's menus, then what is on the right */
struct spot { int x, w, style; const char *text, *symbol; struct kitem *menu; };

static struct kwin *win, *askwin;
static struct kw *bar;
static struct spot spots[48];
static int nspots, open = -1, slider, sun, watching;
static char trackname[100], tracktitle[128], trackby[200], clocktext[64], datetext[64], battext[16], batline[64];
static int ending, tries, talks;
static struct ktimer *telling;

static void about(struct kitem *i) { about_computer(); }

static void
settings(struct kitem *i)
{
	char *prog = (char *)k_program("settings", "carbine-settings");

	if (k_spawn((char *[]){ prog, i->u, NULL }) < 0)
		warn("%s", prog);
}
static void leave(struct kitem *);
static void lock(struct kitem *);
static void
nap(struct kitem *i)
{
	if (!getenv("SWC_HEADLESS"))	/* a test on somebody's running computer */
		k_spawn((char *[]){ "/usr/sbin/acpiconf", "-s", "3", NULL });
}
static void changed(void);
static void
volume_to(int v, int mute)
{
	k_volume_set(v < 0 ? 0 : v > 100 ? 100 : v, mute);
	if (status_levels())
		changed();
}
static void volume(struct kitem *i) { volume_to(slider, 0); }
static void mute(struct kitem *i) { volume_to(st.volume, !st.mute); }
static void light(struct kitem *i) { k_brightness_set(sun); status_levels(); }
static void media(struct kitem *i) { media_do(i->u); }

static struct kitem logomenu[] = {
	{ "About This Computer", NULL, about },
	{ "-" },
	{ "Settings…", NULL, settings },
	{ "-" },
	{ "Lock", NULL, lock },
	{ "Log Out…", NULL, leave, (void *)LOGOUT },
	{ "-" },
	{ "Sleep", NULL, nap },
	{ "Restart…", NULL, leave, (void *)RESTART },
	{ "Shut Down…", NULL, leave, (void *)SHUTDOWN },
	{0}
};
static struct kitem soundmenu[] = { { "sound", NULL, volume, &slider, .flags = KSLIDER }, { "-" }, { "Mute", NULL, mute },
	{ "Sound Settings…", NULL, settings, "Sound" }, {0} };
static struct kitem lightmenu[] = { { "brightness", NULL, light, &sun, .flags = KSLIDER }, { "-" },
	{ "Display Settings…", NULL, settings, "Displays" }, {0} };
static struct kitem mediamenu[] = {
	{ tracktitle, .flags = KOFF },
	{ trackby, .flags = KOFF },
	{ "-" },
	{ "Pause", NULL, media, "PlayPause" },
	{ "Next", NULL, media, "Next" },
	{ "Previous", NULL, media, "Previous" },
	{0}
};
static struct kitem clockmenu[] = { { datetext, .flags = KOFF }, {0} };
static struct kitem batmenu[] = { { batline, .flags = KOFF }, {0} };
static struct kitem netmenu[36];

static struct { const char *title, *text, *verb; } ends[] = {
	{ "Log out of Carbine?", "Programs are asked to quit first, and can still save.", "Log Out" },
	{ "Restart the computer?", "Programs are asked to quit first, and can still save.", "Restart" },
	{ "Shut down the computer?", "Programs are asked to quit first, and can still save.", "Shut Down" }
};

static void
end(void)
{
	const char *cmd = getenv("CARBINE_SHUTDOWN");

	if (ending == LOGOUT) {
		if (talks)	/* then the compositor started us */
			kill(getppid(), SIGTERM);
		return;
	}
	if (getenv("SWC_HEADLESS")) {	/* a test on somebody's running computer */
		warnx("would %s", ending == RESTART ? "restart" : "shut down");
		return;
	}
	if (k_spawn((char *[]){ (char *)(cmd ? cmd : "/sbin/shutdown"),
	    ending == RESTART ? "-r" : "-p", "now", NULL }) < 0)
		warn("shutdown");
}

static void
ask_close(int n, void *u)
{
	void (*f)(void) = u;

	k_close(askwin);
	askwin = NULL;
	if (n == 0 && f)
		f();
}

static void
ask(const char *title, const char *text, const char *verb, void (*yes)(void))
{
	const char *b[] = { verb, yes ? "Cancel" : NULL, NULL };

	if (askwin)
		return;
	askwin = k_layer("ask", 3, 1 | 2 | 4 | 8, 0, 0, -1, 1);
	k_alert(askwin, title, text, b, ask_close, yes);
}

/* the ones that talk to us get 20 seconds; the rest go down with the compositor */
static int
wait_apps(void *u)
{
	static char msg[192];
	struct sapp *a;

	for (a = sh_apps; a && !(a->state & SSPEAKS); a = a->next)
		;
	if (a == NULL) {
		end();
		return 0;
	}
	if (++tries < 80)
		return 1;
	snprintf(msg, sizeof msg, "“%s” is still open", a->name);
	ask(msg, "It did not quit, so nothing was done.", "OK", NULL);
	return 0;
}

static void
begin(void)
{
	struct sapp *a;

	tries = 0;
	for (a = sh_apps; a; a = a->next)
		sh_quit(a->id);
	k_timer(250, wait_apps, NULL);
}

static void
leave(struct kitem *i)
{
	ending = (intptr_t)i->u;
	ask(ends[ending].title, ends[ending].text, ends[ending].verb, begin);
}

static void
lock(struct kitem *i)
{
	sh_lock();
}

/* drawing */

static void
add(int *x, int right, const char *text, const char *symbol, struct kitem *menu, int style)
{
	struct spot *s = &spots[nspots];
	int w = 0;

	if (nspots == (int)(sizeof spots / sizeof spots[0]))
		return;
	style |= look.menubarstyle;
	if (text)
		k_textsize(text, style, 0, &w, NULL);
	s->text = text;
	s->symbol = symbol;
	s->menu = menu;
	s->style = style;
	s->w = w + (symbol ? text ? 27 : 16 : 0) + (right && !text ? 14 : 20);
	if (right)
		*x -= s->w;
	s->x = *x;
	if (!right)
		*x += s->w;
	nspots++;
}

static void
layout(struct kw *w)
{
	struct kitem *m;
	int x = 9;

	nspots = 0;
	add(&x, 0, NULL, "chamesle", logomenu, 0);
	for (m = sh_menus; m && m->title && nspots < 30; m++)
		add(&x, 0, m->title, NULL, m->sub, m == sh_menus ? KBOLD : 0);
	x = w->w - 4;
	add(&x, 1, clocktext, NULL, clockmenu, 0);
	if (st.battery >= 0)
		add(&x, 1, battext, "battery", batmenu, 0);
	add(&x, 1, NULL, st.net == 2 ? "wifi" : st.net == 1 ? "wired" : "offline", netmenu, 0);
	if (st.volume >= 0)
		add(&x, 1, NULL, st.mute || st.volume == 0 ? "sound-off" : st.volume < 50 ? "sound-low" :
		    "sound", soundmenu, 0);
	if (st.light >= 0)
		add(&x, 1, NULL, "brightness", lightmenu, 0);
	if (trackname[0])	/* the last: it comes and goes, and an open menu is known by its number */
		add(&x, 1, trackname, "music", mediamenu, 0);
	if (open >= nspots)
		open = -1;
}


static void
draw(struct kw *w, cairo_t *cr)
{
	struct spot *s;
	int i, x, h;

	look_menubar(cr, w->w);
	for (i = 0; i < nspots; i++) {
		s = &spots[i];
		if (i == open)
			look_menubaropen(cr, s->x, s->w);
		x = s->x + 10;
		if (s->symbol && strcmp(s->symbol, "chamesle") == 0)
			look_logo(cr, x, 3, i == open);
		else if (s->symbol && strcmp(s->symbol, "battery") == 0)
			look_battery(cr, x, 3, st.battery, st.plugged, i == open);
		else if (s->symbol) {
			look_menubarink(cr, i == open);
			k_symbol(cr, s->symbol, x, 3, 16);
		}
		if (s->text) {
			look_menubarink(cr, i == open);
			k_textsize(s->text, s->style, 0, NULL, &h);
			k_text(cr, s->text, x + (s->symbol ? 27 : 0), (look.menubar - h) / 2, 0, s->style);
		}
	}
}

/* menus */

static void
closed(void *u)
{
	open = -1;
	k_dirty(bar);
}

/* while one with a slider is open, the keys move it */
static int
watch(void *u)
{
	int was = st.volume, wasmute = st.mute;

	if (open < 0 || open >= nspots || (spots[open].menu != soundmenu && spots[open].menu != lightmenu))
		return watching = 0;
	if (status_levels() && !k_popup_sliding()) {
		slider = st.volume;
		sun = st.light;
		soundmenu[2].flags = st.mute ? KTICK : 0;
		k_popup_dirty();
		if (st.volume != was || st.mute != wasmute)
			changed();
	}
	return 1;
}

static void
pull(int i)
{
	int n;

	if (i == open || spots[i].menu == NULL)
		return;
	if (spots[i].menu == soundmenu || spots[i].menu == lightmenu) {
		status_levels();
		slider = st.volume;
		sun = st.light;
		soundmenu[2].flags = st.mute ? KTICK : 0;
	} else if (spots[i].menu == netmenu) {
		memset(netmenu, 0, sizeof netmenu);
		for (n = 0; n < st.nnets; n++)
			netmenu[n] = (struct kitem){ st.nets[n], .flags = KOFF };
		if (n == 0)
			netmenu[0] = (struct kitem){ "Not connected", .flags = KOFF };
		wifi_menu(netmenu, 34);
	} else if (spots[i].menu == logomenu)
		logomenu[4].flags = sh_lockable ? 0 : KOFF;
	k_popup(bar, spots[i].x, look.menubar, spots[i].menu, closed, NULL);
	open = i;
	if (!watching && (spots[i].menu == soundmenu || spots[i].menu == lightmenu)) {
		watching = 1;
		k_timer(50, watch, NULL);
	}
	k_dirty(bar);
}

static int
event(struct kw *w, struct kev *e)
{
	int i;

	if (e->type != KDOWN && e->type != KMOVE && e->type != KSCROLL)
		return 0;
	for (i = 0; i < nspots && (e->x < spots[i].x || e->x >= spots[i].x + spots[i].w); i++)
		;
	if (e->y < 0 || e->y >= look.menubar || i == nspots)
		return e->type == KDOWN;
	if (e->type == KSCROLL) {
		static double left;

		if (spots[i].menu != soundmenu && spots[i].menu != lightmenu)
			return 0;
		left -= e->dy;
		if (left > 10 || left < -10) {
			if (spots[i].menu == soundmenu)
				volume_to(st.volume + (int)(left / 10), 0);
			else
				k_brightness_set(st.light + (int)(left / 10));
			status_levels();
			left = 0;
			k_dirty(w);
		}
		return 1;
	}
	if (e->type == KDOWN || open >= 0)
		pull(i);
	return 1;
}

static int
key(struct kwin *w, struct kev *e)
{
	int i, d = e->sym == XKB_KEY_Right ? 1 : e->sym == XKB_KEY_Left ? -1 : 0;

	if (d == 0 || open < 0)
		return 0;
	for (i = (open + d + nspots) % nspots; spots[i].menu == NULL; i = (i + d + nspots) % nspots)
		;
	pull(i);
	return 1;
}

/* changes */

static void
changed(void)
{
	layout(bar);
	k_dirty(bar);
}

/* title and artist may come one after the other */
static int
tell_track(void *u)
{
	const struct track *t = media_now();

	telling = NULL;
	if (t && t->playing && t->title[0])
		notice(N_TRACK, "audacious", t->title, t->artist[0] ? t->artist : t->player, 0);
	return 0;
}

static void
news(void)
{
	static char was[96];
	char now[96] = "", text[160];
	const char *end;
	int n;

	if (st.nnets && (end = strstr(st.nets[0], "   ")))
		snprintf(now, sizeof now, "%.*s", (int)(end - st.nets[0]), st.nets[0]);
	if ((n = net_news(now, was, sizeof was, 3))) {
		snprintf(text, sizeof text, n > 0 ? "Connected to %s" : "%s is gone", was);
		notice(N_NET, "network-wireless", n > 0 ? "Network" : "No network", text, 0);
		if (n < 0)
			was[0] = 0;
	}
	if ((n = battery_warn(st.battery, st.plugged))) {
		const char *when = n == 5 ? "now, or save your work" : "soon";

		if (st.minutes > 0)
			snprintf(text, sizeof text, "About %d minutes left. Plug the computer in %s.", st.minutes, when);
		else
			snprintf(text, sizeof text, "Plug the computer in %s.", when);
		notice(N_BATTERY, n == 5 ? "battery-low" : "battery-caution", n == 5 ? "The battery is almost empty" :
		    "The battery is low", text, n == 5);
	}
}

static void
played(void)
{
	const struct track *t = media_now();
	char title[128], by[200];
	int n = open >= 0 && open < nspots && spots[open].menu == mediamenu ? open : -1;

	snprintf(title, sizeof title, "%s", !t ? "" : t->title[0] ? t->title : t->player);
	snprintf(by, sizeof by, "%s", !t ? "" : t->artist[0] ? t->artist : t->player);
	mediamenu[3].title = t && t->playing ? "Pause" : "Play";
	if (strcmp(title, tracktitle) || strcmp(by, trackby)) {
		if (n >= 0)	/* another size */
			k_unpopup();
		strcpy(tracktitle, title);
		strcpy(trackby, by);
		if (t && t->playing && !telling)
			telling = k_timer(500, tell_track, NULL);
		media_text(trackname, 40, title);
		if (strlen(title) > strlen(trackname))
			strlcat(trackname, "…", sizeof trackname);
		changed();
		if (n >= 0 && t)
			pull(n);
	} else if (n >= 0)
		k_popup_dirty();
}

static void
chosen(struct kitem *i)
{
	uint32_t id = (uintptr_t)i->u;
	struct sapp *a = sh_app(sh_menuapp);

	if (id == KI_ABOUT && a && !(a->state & SSPEAKS))
		about_app(a->name, a->icon);
	else
		sh_choose(sh_menuapp, id);
}

static int
tick(void *u)
{
	static int n;
	char s[64];
	time_t t = time(NULL);
	struct tm *tm = localtime(&t);
	int new = 0, unread;

	strftime(s, sizeof s, k_confnum("clock.24h", 1, 0, 1) ?
	    (k_confnum("clock.seconds", 0, 0, 1) ? "%a %e %b  %H:%M:%S" : "%a %e %b  %H:%M") :
	    (k_confnum("clock.seconds", 0, 0, 1) ? "%a %e %b  %l:%M:%S %p" : "%a %e %b  %l:%M %p"), tm);
	if (strcmp(s, clocktext)) {
		strcpy(clocktext, s);
		strftime(datetext, sizeof datetext, "%A, %e %B %Y", tm);
		new = 1;
	}
	media_poll();
	new |= status_levels();
	if (n % 4 == 0 && (unread = status_read(), news(), unread)) {
		snprintf(battext, sizeof battext, "%d%%", st.battery);
		if (st.plugged)
			snprintf(batline, sizeof batline, st.battery > 98 ? "Charged" : "%d%%, plugged in", st.battery);
		else if (st.minutes > 0)
			snprintf(batline, sizeof batline, "%d:%02d left", st.minutes / 60, st.minutes % 60);
		else
			snprintf(batline, sizeof batline, "%d%%, on battery", st.battery);
		new = 1;
	}
	n++;
	if (new)
		changed();
	return 1;
}

static void reloaded(void) { tick(NULL); }

int
main(int argc, char **argv)
{
	if (argc == 3 && strcmp(argv[1], "-m") == 0)
		return media_key(argv[2]);
	setlocale(LC_ALL, "");
	k_init("carbine-bar");
	win = k_layer("bar", 2, 1 | 4 | 8, 0, look.menubar + look.menubarshade, look.menubar, 0);
	k_input(win, 0, 0, 1 << 16, look.menubar);
	win->key = key;
	bar = k_new(sizeof *bar);
	bar->draw = draw;
	bar->event = event;
	bar->layout = layout;
	tick(NULL);
	k_content(win, bar);
	sh_reloaded = reloaded;
	if (!(talks = sh_init(changed, chosen)))
		warnx("no desk_shell_v1: no menus");
	media_init(played);
	k_timer(500, tick, NULL);	/* seconds, when shown, must not be skipped */
	return k_loop();
}
