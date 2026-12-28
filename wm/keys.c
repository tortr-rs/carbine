/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#include <dev/evdev/input-event-codes.h>
#include <string.h>
#include <xkbcommon/xkbcommon.h>

#include "kit.h"
#include "carbine.h"
#include "desk-server-protocol.h"

static struct app *choice;		/* in the switcher, while Cmd is down */

/* Where Ctrl+letter belongs to the program inside. */
static int
is_terminal(struct app *a)
{
	static const char *const ids[] = { "barrel", "foot", "footclient", "xterm", "st",
	    "alacritty", "kitty", "urxvt" };
	const char *id = strrchr(a->app_id, '.');
	size_t i;

	id = id ? id + 1 : a->app_id;
	for (i = 0; i < nitems(ids); i++)
		if (strncasecmp(id, ids[i], strlen(ids[i])) == 0 &&
		    (id[strlen(ids[i])] == '\0' || id[strlen(ids[i])] == '-'))
			return 1;
	return 0;
}

/* "Shift+Alt+Ctrl+keysym" */
static int
matches(const char *s, uint32_t sym, uint32_t mods)
{
	uint32_t want = 0;

	if (!*s)
		return 0;
	if (strncmp(s, "Shift+", 6) == 0)
		want |= SWC_MOD_SHIFT, s += 6;
	if (strncmp(s, "Alt+", 4) == 0)
		want |= SWC_MOD_ALT, s += 4;
	if (strncmp(s, "Ctrl+", 5) == 0)
		want |= SWC_MOD_CTRL, s += 5;
	return want == (mods & ~SWC_MOD_LOGO) &&
	    xkb_keysym_to_lower(xkb_keysym_from_name(s, XKB_KEYSYM_CASE_INSENSITIVE)) ==
	    xkb_keysym_to_lower(sym);
}

static int
from_menu(uint32_t sym, uint32_t mods)
{
	struct menu *m = menu_of(front);
	int i;

	for (i = 0; i < m->n; i++)
		if (matches(m->v[i].key, sym, mods)) {
			if (!(m->v[i].flags & DESK_APP_V1_FLAG_DISABLED))
				choose(front, m->v[i].id);
			return 1;
		}
	return 0;
}

static void
next(int back)
{
	struct wl_list *l;

	if (wl_list_empty(&apps))
		return;
	if (!choice)
		choice = front ? front : wl_container_of(apps.prev, choice, link);
	l = back ? choice->link.prev : choice->link.next;
	if (l == &apps)
		l = back ? l->prev : l->next;
	choice = wl_container_of(l, choice, link);
	switcher(choice);
}

static void
switched(int go)
{
	struct app *a = choice, *b;

	if (!a)
		return;
	choice = NULL;
	overlay_clear();
	wl_list_for_each(b, &apps, link)	/* it may have gone meanwhile */
		if (go && b == a) {
			spread(0);
			app_activate(a);
			return;
		}
}

void
keys_reset(void)
{
	switched(0);
}

/* Our own apps know what Cmd is. */
bool
sees_cmd(struct wl_client *c)
{
	struct app *a;

	wl_list_for_each(a, &apps, link)
		if (a->client == c)
			return true;
	return is_shell(c);
}

/* The keys with pictures on them; each then says how it is now. */
#define VOL	" >/dev/null; mixer -o vol.volume vol.mute"
static int
media(uint32_t sym)
{
	static const struct { uint32_t sym; int osd; const char *cmd; } v[] = {
		{ XKB_KEY_XF86AudioMute, OSD_SOUND, "mixer vol.mute=^" VOL },
		{ XKB_KEY_XF86AudioLowerVolume, OSD_SOUND, "mixer vol.volume=-5%" VOL },
		{ XKB_KEY_XF86AudioRaiseVolume, OSD_SOUND, "mixer vol.mute=off vol.volume=+5%" VOL },
		{ XKB_KEY_XF86AudioMicMute, OSD_MIC,
		    "mixer rec.mute=^ >/dev/null; mixer -o rec.volume rec.mute" },
		/* never so dark that nobody finds the way back */
		{ XKB_KEY_XF86MonBrightnessDown, OSD_BRIGHT,
		    "b=$(backlight -q) && backlight $((b > 15 ? b - 10 : 5)) && backlight -q" },
		{ XKB_KEY_XF86MonBrightnessUp, OSD_BRIGHT, "backlight incr 10 && backlight -q" },
	};
	static const struct { uint32_t sym; const char *what; } play[] = {
		{ XKB_KEY_XF86AudioPlay, "PlayPause" }, { XKB_KEY_XF86AudioPause, "PlayPause" },
		{ XKB_KEY_XF86AudioNext, "Next" }, { XKB_KEY_XF86AudioPrev, "Previous" }, { XKB_KEY_XF86AudioStop, "Stop" }
	};
	struct app *a;
	size_t i;

	for (i = 0; i < nitems(play); i++)
		if (play[i].sym == sym) {
			start_media(play[i].what);
			return 1;
		}
	if (sym == XKB_KEY_XF86Tools) {
		wl_list_for_each(a, &apps, link)
			if (strcmp(a->app_id, "carbine-settings") == 0) {
				app_activate(a);
				return 1;
			}
		start_part("settings");
		return 1;
	}
	for (i = 0; i < nitems(v); i++)
		if (v[i].sym == sym) {
			osd_run(v[i].cmd, v[i].osd);
			return 1;
		}
	return 0;
}

bool
key(uint32_t time, uint32_t code, uint32_t sym, uint32_t mods, uint32_t state)
{
	static uint32_t sent, sentmods;	/* a key given to the client changed */
	static int lone;		/* right Control, and nothing else yet */
	const char *cmd = alone ? NULL : k_conf("key.rightctrl");
	uint32_t add;

	if (!state) {
		if (sym == XKB_KEY_Control_R && lone && cmd && *cmd)
			start_command(cmd);
		if (sym == XKB_KEY_Super_L || sym == XKB_KEY_Super_R)
			switched(1);
		if (sent == code + 1) {
			sent = 0;
			swc_keyboard_send(time, code, sentmods, 0);
		}
		return true;
	}
	lone = sym == XKB_KEY_Control_R && !mods;
	if (sym == XKB_KEY_Super_L || sym == XKB_KEY_Super_R || (sym == XKB_KEY_Control_R && cmd && *cmd))
		return true;
	if (alone && (sym == XKB_KEY_XF86Tools || mods & SWC_MOD_LOGO))
		return true;
	if (shooting) {
		shot_key(sym);
		return true;
	}
	if (media(sym))
		return true;
	if (alone)
		return false;
	if (sym == XKB_KEY_F3 && !mods) {
		spread(-1);
		return true;
	}
	if (mods == SWC_MOD_CTRL && (sym == XKB_KEY_Up || sym == XKB_KEY_Down)) {
		spread(sym == XKB_KEY_Up ? -1 : 0);
		return true;
	}
	if (sym == XKB_KEY_Escape && (spreading || choice)) {
		switched(0);
		spread(0);
		return true;
	}
	if (!(mods & SWC_MOD_LOGO))
		return spreading;

	if (mods == (SWC_MOD_CTRL | SWC_MOD_LOGO) && sym == XKB_KEY_q) {
		lock();
		return true;
	}

	/* by key, as below */
	if ((mods & ~SWC_MOD_SHIFT) == (SWC_MOD_CTRL | SWC_MOD_LOGO) && code >= KEY_1 && code < KEY_1 + DESKS) {
		switched(0);
		if (!(mods & SWC_MOD_SHIFT))
			desk_go(code - KEY_1);
		else if (focused)
			win_send(focused, code - KEY_1);
		return true;
	}
	if (mods == (SWC_MOD_SHIFT | SWC_MOD_LOGO) && (code == KEY_3 || code == KEY_4)) {
		switched(0);	/* by key: in French a 3 is typed with Shift */
		if (code == KEY_3)
			shot_screen();
		else
			shot_choose();
		return true;
	}
	if (sym == XKB_KEY_space) {
		switched(0);
		spread(0);
		launcher();
		return true;
	}
	if (sym == XKB_KEY_Tab) {
		next(mods & SWC_MOD_SHIFT);
		return true;
	}
	if (choice) {
		if (sym == XKB_KEY_q)
			app_quit(choice);
		else if (sym == XKB_KEY_Left || sym == XKB_KEY_Right)
			next(sym == XKB_KEY_Left);
		return true;
	}
	if (!front || spreading)
		return true;
	if (sym == XKB_KEY_grave) {
		win_next(front, mods & SWC_MOD_SHIFT);
		return true;
	}
	if (from_menu(sym, mods))
		return true;
	if (front->res)
		return false;
	if (is_terminal(front))
		add = SWC_MOD_CTRL | SWC_MOD_SHIFT;
	else
		add = SWC_MOD_CTRL;
	sent = code + 1;
	sentmods = add;
	swc_keyboard_send(time, code, add, 1);
	return true;
}
