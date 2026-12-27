/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * org.mpris.MediaPlayer2, what Firefox, VLC, Audacious, mpv and the rest speak.
 * Nothing here waits for a player, which may hang.
 */

#include <sys/param.h>
#include <dbus/dbus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../kit/kit.h"
#include "media.h"

#define NAME	"org.mpris.MediaPlayer2."
#define PATH	"/org/mpris/MediaPlayer2"
#define PLAYER	"org.mpris.MediaPlayer2.Player"
#define PROPS	"org.freedesktop.DBus.Properties"

static struct player {
	char name[256], owner[64], status[16];
	unsigned since;		/* when it last began to play */
	struct track t;
} players[8];
static int nplayers;
static unsigned count;
static DBusConnection *bus;
static void (*tell)(void);

void
media_text(char *to, size_t n, const char *from)
{
	size_t i;

	for (i = 0; from[i] && i < n - 1; i++)
		to[i] = (unsigned char)from[i] < ' ' || from[i] == 127 ? ' ' : from[i];
	while (from[i] && i > 0 && ((unsigned char)from[i] & 0xc0) == 0x80)
		i--;
	to[i] = 0;
}

static struct player *
best(void)
{
	struct player *p, *b = NULL;

	for (p = players; p < players + nplayers; p++)
		if (strcmp(p->status, "Playing") == 0 || strcmp(p->status, "Paused") == 0)
			if (!b || p->t.playing > b->t.playing ||
			    (p->t.playing == b->t.playing && p->since > b->since))
				b = p;
	return b;
}

const struct track *
media_now(void)
{
	struct player *p = best();

	return p ? &p->t : NULL;
}

/* a{sv}, each to f with its value */
static void
each(DBusMessageIter *dict, struct player *p, void (*f)(struct player *, const char *, DBusMessageIter *))
{
	DBusMessageIter all, one, v;
	const char *key;

	if (dbus_message_iter_get_arg_type(dict) != DBUS_TYPE_ARRAY ||
	    dbus_message_iter_get_element_type(dict) != DBUS_TYPE_DICT_ENTRY)
		return;
	for (dbus_message_iter_recurse(dict, &all); dbus_message_iter_get_arg_type(&all) == DBUS_TYPE_DICT_ENTRY;
	    dbus_message_iter_next(&all)) {
		dbus_message_iter_recurse(&all, &one);
		if (dbus_message_iter_get_arg_type(&one) != DBUS_TYPE_STRING)
			return;
		dbus_message_iter_get_basic(&one, &key);
		dbus_message_iter_next(&one);
		if (dbus_message_iter_get_arg_type(&one) != DBUS_TYPE_VARIANT)
			return;
		dbus_message_iter_recurse(&one, &v);
		f(p, key, &v);
	}
}

static void
meta(struct player *p, const char *key, DBusMessageIter *v)
{
	DBusMessageIter names;
	const char *s;

	if (strcmp(key, "xesam:title") == 0 && dbus_message_iter_get_arg_type(v) == DBUS_TYPE_STRING) {
		dbus_message_iter_get_basic(v, &s);
		media_text(p->t.title, sizeof p->t.title, s);
	} else if (strcmp(key, "xesam:artist") == 0 && dbus_message_iter_get_arg_type(v) == DBUS_TYPE_ARRAY) {
		dbus_message_iter_recurse(v, &names);
		if (dbus_message_iter_get_arg_type(&names) == DBUS_TYPE_STRING) {
			dbus_message_iter_get_basic(&names, &s);
			media_text(p->t.artist, sizeof p->t.artist, s);
		}
	}
}

static void
prop(struct player *p, const char *key, DBusMessageIter *v)
{
	const char *s;

	if (strcmp(key, "PlaybackStatus") == 0 && dbus_message_iter_get_arg_type(v) == DBUS_TYPE_STRING) {
		dbus_message_iter_get_basic(v, &s);
		snprintf(p->status, sizeof p->status, "%s", s);
		if (strcmp(s, "Playing") == 0 && !p->t.playing)
			p->since = ++count;
		p->t.playing = strcmp(s, "Playing") == 0;
	} else if (strcmp(key, "Metadata") == 0) {
		p->t.title[0] = p->t.artist[0] = 0;
		each(v, p, meta);
	}
}

static struct player *
find(const char *name, const char *owner)
{
	struct player *p;

	for (p = players; p < players + nplayers; p++)
		if ((name && strcmp(p->name, name) == 0) || (owner && strcmp(p->owner, owner) == 0))
			return p;
	return NULL;
}

/* its name comes along: by then the player may have moved in the list, or gone */
static void
answer(DBusPendingCall *call, void *name)
{
	DBusMessage *m = dbus_pending_call_steal_reply(call);
	struct player *p = find(name, NULL);
	DBusMessageIter i;

	if (p && m && dbus_message_get_type(m) == DBUS_MESSAGE_TYPE_METHOD_RETURN) {
		snprintf(p->owner, sizeof p->owner, "%s", dbus_message_get_sender(m) ? dbus_message_get_sender(m) : "");
		if (dbus_message_iter_init(m, &i))
			each(&i, p, prop);
		tell();
	}
	if (m)
		dbus_message_unref(m);
	dbus_pending_call_unref(call);
}

static void
ask(const char *name)
{
	const char *iface = PLAYER;
	DBusMessage *m = dbus_message_new_method_call(name, PATH, PROPS, "GetAll");
	DBusPendingCall *call = NULL;
	char *copy;

	if (m && dbus_message_append_args(m, DBUS_TYPE_STRING, &iface, DBUS_TYPE_INVALID) &&
	    dbus_connection_send_with_reply(bus, m, &call, 5000) && call &&
	    (copy = strdup(name)) && !dbus_pending_call_set_notify(call, answer, copy, free))
		free(copy);
	if (m)
		dbus_message_unref(m);
	dbus_connection_flush(bus);
}

static void
came(const char *name)
{
	struct player *p = find(name, NULL);

	if (strncmp(name, NAME, strlen(NAME)) || strlen(name) >= sizeof p->name || (!p && nplayers == nitems(players)))
		return;
	if (!p)
		p = &players[nplayers++];
	memset(p, 0, sizeof *p);
	strcpy(p->name, name);
	media_text(p->t.player, sizeof p->t.player, name + strlen(NAME));
	p->t.player[strcspn(p->t.player, ".")] = 0;
	if (p->t.player[0] >= 'a' && p->t.player[0] <= 'z')
		p->t.player[0] -= 'a' - 'A';
	ask(name);
}

static void
went(const char *name)
{
	struct player *p = find(name, NULL);

	if (!p)
		return;
	memmove(p, p + 1, (char *)&players[nplayers] - (char *)(p + 1));
	nplayers--;
	tell();
}

static void
names(DBusPendingCall *call, void *u)
{
	DBusMessage *m = dbus_pending_call_steal_reply(call);
	char **v;
	int i, n;

	if (m && dbus_message_get_args(m, NULL, DBUS_TYPE_ARRAY, DBUS_TYPE_STRING, &v, &n, DBUS_TYPE_INVALID)) {
		for (i = 0; i < n; i++)
			if (!find(v[i], NULL))
				came(v[i]);
		dbus_free_string_array(v);
	}
	if (m)
		dbus_message_unref(m);
	dbus_pending_call_unref(call);
}

static DBusHandlerResult
message(DBusConnection *c, DBusMessage *m, void *u)
{
	const char *name, *was, *now;
	struct player *p;
	DBusMessageIter i;

	if (dbus_message_is_signal(m, DBUS_INTERFACE_DBUS, "NameOwnerChanged") &&
	    dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &was,
	    DBUS_TYPE_STRING, &now, DBUS_TYPE_INVALID)) {
		if (*now)
			came(name);
		else
			went(name);
	} else if (dbus_message_is_signal(m, PROPS, "PropertiesChanged") && dbus_message_get_sender(m) &&
	    (p = find(NULL, dbus_message_get_sender(m))) && dbus_message_iter_init(m, &i) &&
	    dbus_message_iter_get_arg_type(&i) == DBUS_TYPE_STRING) {
		dbus_message_iter_get_basic(&i, &name);
		if (strcmp(name, PLAYER) == 0 && dbus_message_iter_next(&i)) {
			each(&i, p, prop);
			tell();
		}
	}
	return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

/* a call that waited to be sent may have read too: the descriptor does not tell of that */
void
media_poll(void)
{
	int fd, alive;

	if (!bus)
		return;
	dbus_connection_get_unix_fd(bus, &fd);
	alive = dbus_connection_read_write(bus, 0);

	while (dbus_connection_dispatch(bus) == DBUS_DISPATCH_DATA_REMAINS)
		;
	if (!alive) {
		k_unwatch(fd);
		dbus_connection_unref(bus);
		bus = NULL;
		nplayers = 0;
		tell();
	}
}

static void readable(int fd, void *u) { media_poll(); }

static dbus_uint32_t shown[N_KINDS];

static void
noted(DBusPendingCall *call, void *kind)
{
	DBusMessage *m = dbus_pending_call_steal_reply(call);

	if (m) {
		dbus_message_get_args(m, NULL, DBUS_TYPE_UINT32, &shown[(intptr_t)kind], DBUS_TYPE_INVALID);
		dbus_message_unref(m);
	}
	dbus_pending_call_unref(call);
}

/* the text may be marked up, and a title comes from anybody's web page */
static void
escape(char *to, size_t n, const char *s)
{
	size_t i = 0;
	const char *e;

	for (to[0] = 0; *s; s++) {
		e = *s == '&' ? "&amp;" : *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : NULL;
		if (i + (e ? strlen(e) : 1) >= n)
			return;
		i += e ? strlcpy(to + i, e, n - i) : snprintf(to + i, 2, "%c", *s);
	}
}

void
notice(int kind, const char *icon, const char *title, const char *text, int urgent)
{
	DBusMessage *m;
	DBusMessageIter i, a, e, v;
	DBusPendingCall *call = NULL;
	const char *app = "Carbine", *key = "urgency", *body;
	char safe[1024], path[1024];
	dbus_int32_t time = -1;
	unsigned char level = urgent ? 2 : 1;

	if (!bus || !(m = dbus_message_new_method_call("org.freedesktop.Notifications",
	    "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify")))
		return;
	escape(safe, sizeof safe, text);
	body = safe;
	dbus_message_iter_init_append(m, &i);
	dbus_message_iter_append_basic(&i, DBUS_TYPE_STRING, &app);
	dbus_message_iter_append_basic(&i, DBUS_TYPE_UINT32, &shown[kind]);
	if (k_iconpath(icon, 48, path, sizeof path))	/* who shows it may not know our icons */
		icon = path;
	dbus_message_iter_append_basic(&i, DBUS_TYPE_STRING, &icon);
	dbus_message_iter_append_basic(&i, DBUS_TYPE_STRING, &title);
	dbus_message_iter_append_basic(&i, DBUS_TYPE_STRING, &body);
	dbus_message_iter_open_container(&i, DBUS_TYPE_ARRAY, "s", &a);
	dbus_message_iter_close_container(&i, &a);
	dbus_message_iter_open_container(&i, DBUS_TYPE_ARRAY, "{sv}", &a);
	dbus_message_iter_open_container(&a, DBUS_TYPE_DICT_ENTRY, NULL, &e);
	dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &key);
	dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "y", &v);
	dbus_message_iter_append_basic(&v, DBUS_TYPE_BYTE, &level);
	dbus_message_iter_close_container(&e, &v);
	dbus_message_iter_close_container(&a, &e);
	dbus_message_iter_close_container(&i, &a);
	dbus_message_iter_append_basic(&i, DBUS_TYPE_INT32, &time);
	if (dbus_connection_send_with_reply(bus, m, &call, 5000) && call)
		dbus_pending_call_set_notify(call, noted, (void *)(intptr_t)kind, NULL);
	dbus_message_unref(m);
	dbus_connection_flush(bus);
}

int
media_init(void (*changed)(void))
{
	DBusMessage *m;
	DBusPendingCall *call = NULL;
	int fd;

	/* without an address libdbus would start a bus of its own */
	if (!getenv("DBUS_SESSION_BUS_ADDRESS") || !(bus = dbus_bus_get(DBUS_BUS_SESSION, NULL)))
		return 0;
	tell = changed;
	dbus_connection_set_exit_on_disconnect(bus, 0);
	dbus_connection_add_filter(bus, message, NULL, NULL);
	dbus_bus_add_match(bus, "type='signal',sender='" DBUS_SERVICE_DBUS "',member='NameOwnerChanged',"
	    "arg0namespace='org.mpris.MediaPlayer2'", NULL);
	dbus_bus_add_match(bus, "type='signal',path='" PATH "',interface='" PROPS "',member='PropertiesChanged'", NULL);
	m = dbus_message_new_method_call(DBUS_SERVICE_DBUS, DBUS_PATH_DBUS, DBUS_INTERFACE_DBUS, "ListNames");
	if (m && dbus_connection_send_with_reply(bus, m, &call, 5000) && call)
		dbus_pending_call_set_notify(call, names, NULL, NULL);
	if (m)
		dbus_message_unref(m);
	dbus_connection_flush(bus);
	if (dbus_connection_get_unix_fd(bus, &fd))
		k_watch(fd, readable, NULL);
	return 1;
}

void
media_do(const char *what)
{
	struct player *p = best();
	DBusMessage *m;

	if (!bus || !p || !(m = dbus_message_new_method_call(p->name, PATH, PLAYER, what)))
		return;
	dbus_message_set_no_reply(m, 1);
	dbus_connection_send(bus, m, NULL);
	dbus_connection_flush(bus);
	dbus_message_unref(m);
}

static void nothing(void) { }

int
media_key(const char *what)
{
	int i;

	if (!media_init(nothing))
		return 1;
	/* who is there, then how each is: half a second for both */
	for (i = 0; i < 10; i++) {
		dbus_connection_read_write(bus, 50);
		while (dbus_connection_dispatch(bus) == DBUS_DISPATCH_DATA_REMAINS)
			;
		if (best() && best()->t.playing)
			break;
	}
	media_do(what);
	return best() == NULL;
}
