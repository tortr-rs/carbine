/*-
 * SPDX-License-Identifier: BSD-2-Clause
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

enum { LOGOUT, RESTART, SHUTDOWN };

/* what can be clicked: 0 the logo, then the app's menus, then what is on the right */
struct spot { int x, w, style; const char *text, *symbol; struct kitem *menu; };

static struct kwin *win, *askwin;
static struct kw *bar;
static struct spot spots[48];
static int nspots, open = -1, slider;
static char clocktext[64], datetext[64], battext[16], batline[64];
static int ending, tries, talks;

static void about(struct kitem *i) { about_computer(); }

static void
settings(struct kitem *i)
{
	char *prog = (char *)k_program("settings", "carbine-settings");

	if (k_spawn((char *[]){ prog, NULL }) < 0)
		warn("%s", prog);
}
static void leave(struct kitem *);
static void lock(struct kitem *);
static void volume(struct kitem *i) { status_volume(slider, 0); k_dirty(bar); }
static void mute(struct kitem *i) { status_volume(st.volume, !st.mute); k_dirty(bar); }

static struct kitem logomenu[] = {
	{ "About This Computer", NULL, about },
	{ "-" },
	{ "Settings…", NULL, settings },
	{ "-" },
	{ "Lock", NULL, lock },
	{ "Log Out…", NULL, leave, (void *)LOGOUT },
	{ "-" },
	{ "Restart…", NULL, leave, (void *)RESTART },
	{ "Shut Down…", NULL, leave, (void *)SHUTDOWN },
	{0}
};
static struct kitem soundmenu[] = { { "sound", NULL, volume, &slider, .flags = KSLIDER }, { "-" }, { "Mute", NULL, mute }, {0} };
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

static void
pull(int i)
{
	int n;

	if (i == open || spots[i].menu == NULL)
		return;
	if (spots[i].menu == soundmenu) {
		slider = st.volume;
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

		if (spots[i].menu != soundmenu)
			return 0;
		left -= e->dy;
		if (left > 10 || left < -10) {
			i = st.volume + (int)(left / 10);
			status_volume(i < 0 ? 0 : i > 100 ? 100 : i, 0);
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
	int new = 0;

	strftime(s, sizeof s, k_confnum("clock.24h", 1, 0, 1) ?
	    (k_confnum("clock.seconds", 0, 0, 1) ? "%a %e %b  %H:%M:%S" : "%a %e %b  %H:%M") :
	    (k_confnum("clock.seconds", 0, 0, 1) ? "%a %e %b  %l:%M:%S %p" : "%a %e %b  %l:%M %p"), tm);
	if (strcmp(s, clocktext)) {
		strcpy(clocktext, s);
		strftime(datetext, sizeof datetext, "%A, %e %B %Y", tm);
		new = 1;
	}
	if (n++ % 4 == 0 && status_read()) {
		snprintf(battext, sizeof battext, "%d%%", st.battery);
		if (st.plugged)
			snprintf(batline, sizeof batline, st.battery > 98 ? "Charged" : "%d%%, plugged in", st.battery);
		else if (st.minutes > 0)
			snprintf(batline, sizeof batline, "%d:%02d left", st.minutes / 60, st.minutes % 60);
		else
			snprintf(batline, sizeof batline, "%d%%, on battery", st.battery);
		new = 1;
	}
	if (new)
		changed();
	return 1;
}

static void reloaded(void) { tick(NULL); }

int
main(void)
{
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
	k_timer(500, tick, NULL);	/* seconds, when shown, must not be skipped */
	return k_loop();
}
