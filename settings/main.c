/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * Settings: a grid of panes, one window.
 */

#include <sys/wait.h>
#include <err.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "settings.h"

#define nitems(a)	(int)(sizeof(a) / sizeof((a)[0]))

enum { BAND = 104, CELL = 110, ICON = 48, HISTORY = 64 };

static const char *const groups[] = { "Personal", "Hardware", "Network", "System" };
static const struct pane {
	const char *name, *icon;
	int	group;
	struct kw *(*make)(void);
} panes[] = {
	{ "Desktop", "preferences-desktop-wallpaper", 0, desktop_pane },
	{ "Dock", "preferences-desktop", 0, dock_pane },
	{ "Displays", "video-display", 1, displays_pane },
	{ "Keyboard & Touchpad", "input-keyboard", 1, keyboard_pane },
	{ "Sound", "multimedia-volume-control", 1, sound_pane },
	{ "Printers", "printer", 1, printers_pane },
	{ "Network", "preferences-system-network", 2, network_pane },
	{ "Bluetooth", "preferences-bluetooth", 2, bluetooth_pane },
	{ "Date & Time", "preferences-system-time", 3, time_pane },
	{ "Users", "system-users", 3, users_pane },
	{ "Software Update", "system-software-update", 3, update_pane },
	{ "About", "computer", 3, about_pane }
};

struct kwin *win;
static struct kw *col, *page, *back, *forward;
static struct ktimer *timer;
static void (*again)(void);
/* what was shown, -1 for the grid */
static int history[HISTORY], at, last;
static int picked, keyed;

/* what the panes use */

void
set(const char *key, const char *value)
{
	if (k_confset(key, value) < 0)
		warn("settings: %s", key);
	sh_reload();
}

void
setnum(const char *key, int n)
{
	char s[16];

	snprintf(s, sizeof s, "%d", n);
	set(key, s);
}

int
capture(char *const argv[], char *out, size_t n)
{
	extern char **environ;
	posix_spawn_file_actions_t a;
	size_t len = 0;
	ssize_t r;
	char rest[256];
	int p[2], e, st = 0, ok;
	struct sigaction dfl = { .sa_handler = SIG_DFL }, was;
	pid_t pid;

	if (n)
		out[0] = 0;
	if (pipe(p) < 0)
		return 0;
	posix_spawn_file_actions_init(&a);
	posix_spawn_file_actions_adddup2(&a, p[1], 1);
	posix_spawn_file_actions_addclose(&a, p[0]);
	posix_spawn_file_actions_addclose(&a, p[1]);
	sigaction(SIGCHLD, &dfl, &was);		/* kit does not wait; we do */
	e = posix_spawnp(&pid, argv[0], &a, NULL, argv, environ);
	posix_spawn_file_actions_destroy(&a);
	close(p[1]);
	while (e == 0 && (r = read(p[0], rest, sizeof rest)) > 0)
		if (len + 1 < n) {
			r = (size_t)r < n - 1 - len ? r : (ssize_t)(n - 1 - len);
			memcpy(out + len, rest, r);
			out[len += r] = 0;
		}
	close(p[0]);
	ok = e == 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0;
	sigaction(SIGCHLD, &was, NULL);
	return ok;
}

/* argv run with its output to be read later; -1: it did not start */
int
spawn_reading(char *const argv[])
{
	extern char **environ;
	posix_spawn_file_actions_t a;
	int p[2], e;
	pid_t pid;

	if (pipe2(p, O_CLOEXEC) < 0)
		return -1;
	posix_spawn_file_actions_init(&a);
	posix_spawn_file_actions_adddup2(&a, p[1], 1);
	e = posix_spawnp(&pid, argv[0], &a, NULL, argv, environ);
	posix_spawn_file_actions_destroy(&a);
	close(p[1]);
	if (e) {
		close(p[0]);
		return -1;
	}
	return p[0];
}

/* The window stays until Return, so that what went wrong can be read. */
void
terminal(char *const argv[])
{
	const char *barrel = getenv("CARBINE_TERMINAL");
	char *v[24] = { NULL, "-e", "/bin/sh", "-c",
	    "\"$@\"; echo; printf 'Press Return to close. '; read x", "sh" };
	int i, n = 6;

	v[0] = (char *)(barrel ? barrel : k_program("term", "barrel"));
	for (i = 0; argv[i] && n < nitems(v) - 1; i++)
		v[n++] = argv[i];
	if (k_spawn(v) < 0)
		tell("Barrel did not start", v[0]);
}

void
tell(const char *title, const char *text)
{
	static const char *const b[] = { "OK", NULL };

	k_alert(win, title, text, b, NULL, NULL);
}

static int
tick(void *u)
{
	again();
	return 1;
}

void
refresh(int ms, void (*f)(void))
{
	again = f;
	timer = k_timer(ms, tick, NULL);
}

struct kw *
button(const char *text, void (*f)(struct kw *), void *u)
{
	struct kw *w = k_button(text, f, u);

	w->canfocus = 1;
	return w;
}

struct kw *
labelw(int width, const char *text, int style)
{
	struct kw *w = k_label(text, style);

	w->minw = width;
	return w;
}

struct kw *
labelled(const char *text, struct kw *w)
{
	struct kw *row = k_row(8, 0);

	k_add(row, labelw(160, text, KRIGHT), 0);
	k_add(row, w, 0);
	return row;
}

/* the grid */

static void
cellat(struct kw *w, int i, int *x, int *y)
{
	int j, n = 0;

	for (j = 0; j < i; j++)
		n += panes[j].group == panes[i].group;
	*x = 16 + n * CELL;
	*y = panes[i].group * BAND;
}

static void
grid_draw(struct kw *w, cairo_t *cr)
{
	int i, x, y;

	for (i = 0; i < nitems(groups); i++) {
		if (i % 2) {
			cairo_set_source_rgba(cr, 0, 0, 0, .045);
			cairo_rectangle(cr, 0, i * BAND, w->w, BAND);
			cairo_fill(cr);
		}
		k_color(cr, KC_TEXT);
		k_text(cr, groups[i], 16, i * BAND + 6, 0, KBOLD);
	}
	for (i = 0; i < nitems(panes); i++) {
		cellat(w, i, &x, &y);
		if (i == picked && w->focus && keyed) {
			k_color(cr, KC_SELOFF);
			k_rrect(cr, x + 2, y + 23, CELL - 4, BAND - 24, 6);
			cairo_fill(cr);
		}
		k_icon(cr, panes[i].icon, x + (CELL - ICON) / 2, y + 27, ICON);
		k_color(cr, KC_TEXT);
		k_text(cr, panes[i].name, x, y + 79, CELL, KSMALL | KCENTER | KWRAP);
	}
}

static int
cellunder(struct kw *w, double px, double py)
{
	int i, x, y;

	for (i = 0; i < nitems(panes); i++) {
		cellat(w, i, &x, &y);
		if (px >= x && px < x + CELL && py >= y + 24 && py < y + BAND)
			return i;
	}
	return -1;
}

static void show(int);

static void
go(int n)
{
	if (n == history[at])
		return;
	if (at == HISTORY - 1)
		memmove(history, history + 1, (--at + 1) * sizeof *history);
	history[++at] = n;
	last = at;
	show(n);
}

/* left and right go along, up and down to the next group */
static int
step(int i, uint32_t sym)
{
	int d = sym == XKB_KEY_Left || sym == XKB_KEY_Up ? -1 : 1, j = i, k;

	if (sym == XKB_KEY_Left || sym == XKB_KEY_Right)
		return (i + d + nitems(panes)) % nitems(panes);
	for (; j >= 0 && j < nitems(panes); j += d)
		if (panes[j].group == panes[i].group + d) {
			for (k = 0; k < nitems(panes); k++)
				if (panes[k].group == panes[j].group)
					return k;
		}
	return i;
}

static int
grid_event(struct kw *w, struct kev *e)
{
	static int down = -1;
	int i;

	switch (e->type) {
	case KFOCUS:
	case KBLUR:
		k_dirty(w);
		return 0;
	case KDOWN:
		down = e->button == 1 ? cellunder(w, e->x, e->y) : -1;
		keyed = 0;
		return down >= 0;
	case KUP:
		i = down;
		down = -1;
		if (i >= 0 && i == cellunder(w, e->x, e->y)) {
			picked = i;
			go(i);		/* we are gone after this */
		}
		return 1;
	case KKEY:
		if (e->mods)
			return 0;
		if (e->sym == XKB_KEY_Return || e->sym == XKB_KEY_space) {
			go(picked);
			return 1;
		}
		if (e->sym != XKB_KEY_Left && e->sym != XKB_KEY_Right &&
		    e->sym != XKB_KEY_Up && e->sym != XKB_KEY_Down)
			return 0;
		picked = keyed ? step(picked, e->sym) : picked;
		keyed = 1;
		k_dirty(w);
		return 1;
	}
	return 0;
}

static void
show(int n)
{
	struct kw *grid = NULL;

	if (timer)
		k_untimer(timer);
	timer = NULL;
	if (page)
		k_remove(page);
	if (n < 0) {
		page = grid = k_new(sizeof *grid);
		grid->canfocus = 1;
		grid->draw = grid_draw;
		grid->event = grid_event;
		grid->minh = nitems(groups) * BAND;
		k_add(col, page, 1);
		k_focus(grid);
	} else
		k_add(col, page = k_scroll(panes[n].make()), 1);
	k_title(win, n < 0 ? "Settings" : panes[n].name);
	k_off(back, at == 0);
	k_off(forward, at == last);
}

void
reshow(void)
{
	show(history[at]);
}

static void
move(int d)
{
	if (win && at + d >= 0 && at + d <= last)
		show(history[at += d]);
}

static void goback(struct kw *w) { move(-1); }
static void goon(struct kw *w) { move(1); }
static void showall(struct kw *w) { go(-1); }
static void m_back(struct kitem *i) { move(-1); }
static void m_on(struct kitem *i) { move(1); }
static void m_all(struct kitem *i) { if (win) go(-1); }

static void
closed(struct kwin *w)
{
	if (timer)
		k_untimer(timer);
	timer = NULL;
	win = NULL;
	page = NULL;
	k_close(w);
}

static void
reopen(void)
{
	struct kw *bar, *row;

	win = k_window("Settings", 680, 36 + 4 * BAND);
	win->close = closed;
	col = k_col(0, 0);
	bar = k_add(col, k_bar(), 0);
	row = k_add(bar, k_row(0, 0), 0);
	back = k_add(row, k_iconbutton("left", goback, NULL), 0);
	forward = k_add(row, k_iconbutton("right", goon, NULL), 0);
	k_add(bar, k_button("Show All", showall, NULL), 0);
	k_content(win, col);
	at = last = 0;
	history[0] = -1;
	show(-1);
}

/* carbine-settings Sound: that pane at once */
static void
open_pane(const char *path)
{
	const char *name = strrchr(path, '/');	/* k_run() takes it for a file */
	int i;

	if (!win)
		reopen();
	for (i = 0; i < nitems(panes); i++)
		if (name && strcmp(panes[i].name, name + 1) == 0)
			show(i);
}

static struct kitem view[] = {
	{ "Show All", "l", m_all }, { "Back", "bracketleft", m_back }, { "Forward", "bracketright", m_on }, {0}
};
static struct kitem menus[] = { { "Edit", .sub = k_editmenu }, { "View", .sub = view }, {0} };

static void nothing(void) {}
static void chosen(struct kitem *i) {}

/* k_run() connects: only then can the compositor be spoken to */
static int
join(void *u)
{
	sh_init(nothing, chosen);
	return 0;
}

int
main(int argc, char **argv)
{
	struct kapp app = { "carbine-settings", "Settings", "preferences-system",
	    "The settings of Carbine", menus, open_pane, reopen };

	k_timer(0, join, NULL);
	return k_run(&app, argc, argv);
}
