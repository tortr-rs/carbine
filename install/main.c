/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * carbine-install: the questions, one page each, and then the installing, which
 * chamesle-install does.  `carbine -i` starts it, alone on the screen, again if it dies.
 * CARBINE_INSTALLER, CARBINE_WIFICTL, CARBINE_NETSTATUS and CARBINE_INSTALL_LOG are for tests.
 */

#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "shell.h"
#include "../bar/netrun.h"
#include "../bar/wpa.h"
#include "engine.h"
#include "rules.h"

#define nitems(a)	(int)(sizeof(a) / sizeof((a)[0]))
#undef MIN
#define MIN(a, b)	((a) < (b) ? (a) : (b))

enum { WIDTH = 780, HEIGHT = 510, SIDE = 184, LABEL = 118, MAXNETS = 20 };
enum { HELLO, NET, DISK, YOU, DESK, READY, WORK, DONE, FAILED, CLOSED };	/* CLOSED comes after HELLO, if at all */
enum { TEXT = 10, CONSOLE };		/* how we end: carbine -i ends with the same */
enum { LEAVE_NOT, LEAVE_RESTART, LEAVE_TEXT, LEAVE_CONSOLE };

static const char *const steps[] = { "Welcome", "Internet", "Disk", "You", "Desktop",
    "Ready", "Install", "Done" };

/* the columns of the tables */
enum { ID, NAME, KLAYOUT, KVARIANT };		/* keyboards */
enum { BYTES = 1, MODEL, WHAT };		/* disks */
enum { SENTENCE = 2, LOAD, ROOM };		/* filesystems, desktops */
static struct table kbds, disks, fss, zones, desks, closeds;	/* closeds: id, name, sentence */
static int ticked[8], closed_told, wifi_used;

static struct kwin *win;
static struct kw *body, *foot, *side, *back, *next;
static int page = HELLO, sheet;
static struct answers a;
static int kbd = -1, fs, desk = -1;

static int online, skip, offline;		/* offline: chosen by the user */
static int nosource;			/* the engine does not know its own stick */
static char netname[128];

static struct kw *list, *letters, *progress, *said, *lines, *logview, *loglist, *note, *join, *pass, *without;
static int percent = -1, erasing, leaving, over;
static char now[256], trouble[1024], warned[1024];

static void show(int);
static void state(void);
static void ask_desks(void);

/* small things */

static uint64_t num(const char *s) { return strtoumax(s, NULL, 10); }

/* the tests follow us by this */
static void __printflike(1, 2)
trace(const char *fmt, ...)
{
	va_list ap;

	if (!getenv("SWC_HEADLESS"))
		return;
	va_start(ap, fmt);
	fprintf(stderr, "install: ");
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
	va_end(ap);
}

static struct kw *
button(const char *text, void (*f)(struct kw *))
{
	struct kw *w = k_button(text, f, NULL);

	w->canfocus = 1;
	return w;
}

static struct kw *
text(const char *s, int style)
{
	return k_add(body, k_label(s, style | KWRAP), 0);
}

static struct kw *
row(const char *label, struct kw *w, int flex)
{
	struct kw *r = k_row(8, 0), *l = k_label(label, KRIGHT);

	l->minw = LABEL;
	k_add(r, l, 0);
	k_add(r, w, flex);
	k_add(body, r, 0);
	return r;
}

/* small print beside something else: two lines, in the middle of its height */
struct words { struct kw w; char text[320]; int wrong; };

static void
words_draw(struct kw *w, cairo_t *cr)
{
	struct words *s = (struct words *)w;
	int h, x = s->wrong ? 20 : 0;

	if (!*s->text)
		return;
	if (s->wrong)
		k_icon(cr, "dialog-warning", 0, (w->h - 16) / 2, 16);
	k_textsize(s->text, KSMALL | KWRAP, w->w - x, NULL, &h);
	k_color(cr, s->wrong ? KC_TEXT : KC_DIM);
	k_text(cr, s->text, x, (w->h - h) / 2, w->w - x, KSMALL | KWRAP);
}

static void
words_set(struct kw *w, const char *s)
{
	snprintf(((struct words *)w)->text, 320, "%s", s);
	k_dirty(w);
}

static struct kw *
words(const char *s, int wrong)
{
	struct words *w = k_new(sizeof *w);

	w->w.minh = 28;
	w->w.draw = words_draw;
	w->wrong = wrong;
	snprintf(w->text, sizeof w->text, "%s", s);
	return &w->w;
}

/* good until the next call */
static const char *
diskname(int i)
{
	static char s[200];
	const char *model = disks.v[i][MODEL];
	int j;

	clean(s, 120, *model ? model : disks.v[i][ID]);
	for (j = 0; j < disks.n; j++)	/* two of a kind: only this tells them apart */
		if (j != i && *model && strcmp(model, disks.v[j][MODEL]) == 0) {
			shorten(s, 20);
			strlcat(s, " (", sizeof s);
			strlcat(s, disks.v[i][ID], sizeof s);
			strlcat(s, ")", sizeof s);
			break;
		}
	return s;
}

/* the one chosen, or -1 if it is gone */
static int disk(void) { return *a.disk ? table_find(&disks, a.disk) : -1; }

/* cards: a list with big icons and room for a sentence */

enum { CARD = 76 };
struct card { char title[160], text[320], right[32]; const char *icon; int off; };
struct cards {
	struct kw w;
	int	n, sel;
	void	(*get)(int, struct card *);
	void	(*pick)(int);
};

static void
cards_draw(struct kw *w, cairo_t *cr)
{
	struct cards *l = (struct cards *)w;
	struct card c;
	int i, y, tw, on;

	k_color(cr, KC_BASE);
	cairo_paint(cr);
	for (i = 0; i < l->n; i++) {
		c = (struct card){0};
		l->get(i, &c);
		y = i * CARD;
		if ((on = i == l->sel)) {
			k_color(cr, w->focus ? KC_SEL : KC_SELOFF);
			cairo_rectangle(cr, 0, y, w->w, CARD - 1);
			cairo_fill(cr);
		}
		on = on && w->focus;
		k_color(cr, KC_LINE);
		cairo_rectangle(cr, 0, y + CARD - 1, w->w, 1);
		cairo_fill(cr);
		cairo_push_group(cr);
		k_icon(cr, c.icon, 14, y + 6, 64);
		cairo_pop_group_to_source(cr);
		cairo_paint_with_alpha(cr, c.off ? .4 : 1);
		k_textsize(c.right, KSMALL, 0, &tw, NULL);
		tw = *c.right ? tw + 12 : 0;
		k_color(cr, on ? KC_SELTEXT : c.off ? KC_DIM : KC_TEXT);
		k_text(cr, c.title, 92, y + 14, w->w - 92 - 16 - tw, KBOLD);
		if (*c.right)
			k_text(cr, c.right, w->w - tw - 4, y + 16, 0, KSMALL);
		if (!on)
			k_color(cr, KC_DIM);
		k_text(cr, c.text, 92, y + 35, w->w - 92 - 16, KSMALL | KWRAP);
	}
}

static void
cards_go(struct cards *l, int i)
{
	struct card c = {0};

	if (i < 0 || i >= l->n || i == l->sel)
		return;
	l->get(i, &c);
	if (c.off)
		return;
	l->sel = i;
	k_reveal(&l->w, 0, i * CARD, 1, CARD);
	k_dirty(&l->w);
	l->pick(i);
}

static int
cards_event(struct kw *w, struct kev *e)
{
	struct cards *l = (struct cards *)w;
	int i, d;

	switch (e->type) {
	case KFOCUS:
	case KBLUR:
		k_dirty(w);
		return 0;
	case KDOWN:
		if (e->button == 1)
			cards_go(l, (int)e->y / CARD);
		return e->button == 1;
	case KKEY:
		if (e->sym != XKB_KEY_Up && e->sym != XKB_KEY_Down)
			return 0;
		d = e->sym == XKB_KEY_Up ? -1 : 1;
		for (i = l->sel < 0 && d < 0 ? l->n - 1 : l->sel + d; i >= 0 && i < l->n; i += d) {
			struct card c = {0};

			l->get(i, &c);
			if (!c.off) {
				cards_go(l, i);
				break;
			}
		}
		return 1;
	}
	return 0;
}

static void
frame_draw(struct kw *w, cairo_t *cr)
{
	k_color(cr, KC_LINE);
	cairo_paint(cr);
}

/* w in a box that scrolls, with a line around it */
static struct kw *
framed(struct kw *w)
{
	struct kw *f = k_col(0, 1), *s = k_scroll(w);

	f->draw = frame_draw;
	k_add(f, s, 1);
	k_add(body, f, 1);
	return s;
}

static struct kw *
cards(int n, int sel, void (*get)(int, struct card *), void (*pick)(int))
{
	struct cards *l = k_new(sizeof *l);

	l->n = n;
	l->sel = sel;
	l->get = get;
	l->pick = pick;
	l->w.canfocus = 1;
	l->w.minh = n * CARD;
	l->w.draw = cards_draw;
	l->w.event = cards_event;
	framed(&l->w);
	return &l->w;
}

/* leaving */

static void
unsheet(struct kw *w)
{
	sheet = 0;
	k_unsheet(win);
}

static int
unsheet_later(void *u)		/* not under the feet of the widget that asks */
{
	if (sheet)
		unsheet(NULL);
	return 0;
}
static void close_sheet(struct kw *w) { k_timer(0, unsheet_later, NULL); }

static void
tell(const char *title, const char *s)
{
	static const char *const ok[] = { "OK", NULL };

	trace("says %s", title);
	sheet = 0;
	k_alert(win, title, s, ok, NULL, NULL);
}

static void
restarted(char *out, int ok)
{
	k_off(next, ok);
	if (!ok)
		tell("It did not restart", "Hold the power button until the computer is off, take the "
		    "stick out and turn it on again.");
}

static void
leave(int how)
{
	explicit_bzero(a.pass, sizeof a.pass);
	if (how == LEAVE_RESTART) {
		trace("restart");
		k_off(next, 1);
		job((char *[]){ (char *)engine(), "restart", NULL }, NULL, restarted);
		return;
	}
	run_forget();
	exit(how == LEAVE_TEXT ? TEXT : CONSOLE);
}

static int
leave_later(void *u)
{
	int how = (intptr_t)u;

	if (sheet)
		unsheet(NULL);
	if (page == WORK && erasing)	/* it began while the question was up */
		return 0;
	if (page != WORK) {
		leave(how);
		return 0;
	}
	/* it goes on until it has ended, or has said `erasing` after all */
	leaving = how;
	k_label_set(said, "Stopping…");
	k_off(back, 1);
	run_stop();
	return 0;
}

static void leave_restart(struct kw *w) { k_timer(0, leave_later, (void *)(intptr_t)LEAVE_RESTART); }
static void leave_text(struct kw *w) { k_timer(0, leave_later, (void *)(intptr_t)LEAVE_TEXT); }
static void leave_console(struct kw *w) { k_timer(0, leave_later, (void *)(intptr_t)LEAVE_CONSOLE); }

static void
ask_leave(void)
{
	struct kw *col = k_col(10, 20), *r = k_row(8, 0), *w;

	if (sheet) {
		close_sheet(NULL);
		return;
	}
	if (page == WORK && erasing) {
		tell("Chamesle is being installed", "The disk is half written now. Please wait until it is done.");
		return;
	}
	if (page == DONE) {
		leave(LEAVE_RESTART);
		return;
	}
	trace("asks to leave");
	k_add(col, k_label("Stop installing Chamesle?", KBOLD), 0);
	k_add(col, k_label(page == FAILED && erasing ? "The disk is erased and has no system on it now." :
	    "Nothing on this computer has been changed.", KWRAP), 0);
	k_add(col, k_space(0), 1);
	k_add(r, button("Restart", leave_restart), 0);
	k_add(r, button("Text Installer", leave_text), 0);
	k_add(r, button("Console", leave_console), 0);
	k_add(r, k_space(0), 1);
	w = k_add(r, button("Go Back", close_sheet), 0);
	k_button_key(w, 1);
	k_add(col, r, 0);
	k_sheet(win, col, 500, 140);
	sheet = 1;
	k_focus(w);
}

static void closed(struct kwin *w) { ask_leave(); }

static void told(int n, void *u) { ask_leave(); }

/* the engine or its lists are not there: nothing here can work */
static void
broken(void)
{
	static const char *const ok[] = { "OK", NULL };

	trace("broken");
	k_alert(win, "The installer is damaged", "This stick can not install Chamesle: a part of it does not "
	    "answer. Write the image to the stick again.", ok, told, NULL);
}

/* the frame: the steps at the left, the page, the two buttons at the foot */

static void
side_draw(struct kw *w, cairo_t *cr)
{
	int i, y = 128, at = page == FAILED ? WORK : page == CLOSED ? HELLO : page;

	k_color(cr, KC_SIDE);
	cairo_paint(cr);
	k_color(cr, KC_LINE);
	cairo_rectangle(cr, w->w - 1, 0, 1, w->h);
	cairo_fill(cr);
	k_icon(cr, "chamesle", (w->w - 64) / 2, 32, 64);
	for (i = 0; i < nitems(steps); i++, y += 32) {
		if (i < at) {
			k_color(cr, KC_DIM);
			k_symbol(cr, "tick", 27, y + 2, 14);
		} else {
			k_color(cr, i == at ? KC_ACCENT : KC_LINE);
			cairo_arc(cr, 34, y + 8.5, i == at ? 5 : 3.5, 0, 2 * M_PI);
			cairo_fill(cr);
		}
		k_color(cr, i <= at ? KC_TEXT : KC_DIM);
		k_text(cr, steps[i], 52, y, 0, i == at ? KBOLD : 0);
	}
}

/* a held Return, or a double click, answers one page and not the next ones too */
static int
again(void)
{
	static uint32_t last;
	uint32_t t = k_now();
	int soon = last && t - last < 600;

	last = t;
	return soon;
}

static void go_next(struct kw *);
static void go_back(struct kw *);
static void disk_enter(void);

static void heading(const char *s) { k_add(body, k_label(s, KLARGE | KBOLD), 0); }

static void
buttons(const char *left, void (*l)(struct kw *), const char *right, void (*r)(struct kw *))
{
	if (foot->kids)
		k_remove(foot->kids);
	k_add(foot, k_row(12, 0), 1);
	back = next = NULL;
	if (left)
		back = k_add(foot->kids, button(left, l), 0);
	k_add(foot->kids, k_space(0), 1);
	if (right) {
		next = button(right, r);
		if (next->minw < 110)
			next->minw = 110;
		k_add(foot->kids, next, 0);
		k_button_key(next, 1);
	}
}

/* 1: welcome */

static void
kbd_cell(struct kw *w, int i, int col, struct kcell *c)
{
	clean(c->text, sizeof c->text, kbds.v[i][NAME]);
}

static void
kbd_pick(struct kw *w)
{
	int i = k_list_next(w, -1);

	if (i < 0)
		return;
	kbd = i;
	k_confset("kbd.variant", *kbds.v[i][KVARIANT] ? kbds.v[i][KVARIANT] : NULL);
	k_confset("kbd.layout", kbds.v[i][KLAYOUT]);
	sh_reload();
	k_label_set(letters, strchr(kbds.v[i][KLAYOUT], ',') ?
	    "Type here to see that every letter is right. Alt and Shift together switch the alphabet." :
	    "Type here to see that every letter is right.");
	state();
}

static void row_open(struct kw *w, int i) { go_next(w); }

static const struct klist kbd_ops = { .cell = kbd_cell, .select = kbd_pick, .open = row_open };

static void
got_kbds(char *out, int ok)
{
	table_read(&kbds, out);
	if (!ok || kbds.n == 0)
		broken();
	else if (page == HELLO)
		show(HELLO);
}

/* a window before this one may have set it */
static int
kbd_first(void)
{
	const char *l = k_conf("kbd.layout"), *v = k_conf("kbd.variant");
	int i;

	for (i = 0; l && i < kbds.n; i++)
		if (strcmp(kbds.v[i][KLAYOUT], l) == 0 && strcmp(kbds.v[i][KVARIANT], v ? v : "") == 0)
			return i;
	return 0;
}

static void
hello(void)
{
	heading("Welcome to Chamesle GNU/Noel");
	text("A few questions, and Chamesle is on this computer. First: which keyboard is this?", 0);
	list = k_list(&kbd_ops, KLIST, NULL);
	framed(list);
	letters = text("Type here to see that every letter is right.", 0);
	k_add(body, k_field("Try it", NULL, go_next, NULL), 0);
	k_list_rows(list, kbds.n);
	if (kbds.n)
		k_list_go(list, kbd >= 0 ? kbd : kbd_first());
	buttons(NULL, NULL, "Continue", go_next);
	k_focus(list);
}

/* software whose makers keep the source closed, if something here wants it: nothing of it without a yes */

static void tick_it(struct kw *w) { ticked[(int)(intptr_t)w->u] = k_checked(w); }

static void
closed_page(void)
{
	struct kw *w, *first = NULL;
	char s[320];
	int i;

	heading("Closed software");
	text("Chamesle is almost entirely free software. Some hardware in this computer wants software whose makers keep its source "
	    "closed. It stays off this computer unless you tick it here.", 0);
	k_add(body, k_space(4), 0);
	for (i = 0; i < closeds.n && i < nitems(ticked); i++) {
		clean(s, sizeof s, closeds.v[i][NAME]);
		w = k_add(body, k_check(s, ticked[i], tick_it, (void *)(intptr_t)i), 0);
		if (!first)
			first = w;
		clean(s, sizeof s, closeds.v[i][SENTENCE]);
		k_add(body, k_label(s, KSMALL | KDIM), 0);
	}
	k_add(body, k_space(0), 1);
	buttons("Back", go_back, "Continue", go_next);
	k_focus(first);
}

static int
wifi_closed(void)
{
	int i = table_find(&closeds, "wifi");

	return i >= 0 && !ticked[i];
}

static void
used(char *out, int ok)
{
	trace("closed Wi-Fi firmware in use: %d", ok);
	wifi_used = ok;
	if (page == NET)
		show(NET);
}

static const char *
closed_names(void)
{
	static char s[320];
	int i;

	*s = 0;
	for (i = 0; i < closeds.n && i < nitems(ticked); i++)
		if (ticked[i]) {
			strlcat(s, *s ? ", " : "", sizeof s);
			strlcat(s, closeds.v[i][NAME], sizeof s);
		}
	return s;
}

static void
closed_take(void)
{
	int i;

	*a.closed = 0;
	for (i = 0; i < closeds.n && i < nitems(ticked); i++)
		if (ticked[i]) {
			strlcat(a.closed, *a.closed ? " " : "", sizeof a.closed);
			strlcat(a.closed, closeds.v[i][ID], sizeof a.closed);
		}
	trace("closed %s", *a.closed ? a.closed : "nothing");
	if ((i = table_find(&closeds, "wifi")) >= 0 && ticked[i] && !wifi_used)
		job((char *[]){ (char *)engine(), "use", "wifi", NULL }, NULL, used);
}

static void
got_closed(char *out, int ok)
{
	table_read(&closeds, ok ? out : "");
	closed_told = 1;
	state();
}

/* 2: the internet */

static struct nrstat wlan;
static struct wnet nets[MAXNETS], want;
static int nnets, scanning, asking, mine, trying;	/* trying: half seconds left */

static void
net_read(void)
{
	const char *path = tool("CARBINE_NETSTATUS",
	    getenv("SWC_HEADLESS") ? "/dev/null" : "/var/run/net.status");
	char s[1024];
	ssize_t n = -1;
	int fd;

	if ((fd = open(path, O_RDONLY | O_CLOEXEC)) >= 0) {
		n = read(fd, s, sizeof s - 1);
		close(fd);
	}
	s[n > 0 ? n : 0] = 0;
	nr_status(s, &wlan);
}

static void
net_note(const char *fmt, const char *ssid)
{
	char name[136], s[256];

	clean(name, sizeof name, ssid);
	snprintf(s, sizeof s, fmt, name);
	if (page != NET)
		return;
	trace("net %s", s);
	k_label_set(note, s);
}

static void
got_network(char *out, int ok)
{
	struct table t = {0};
	static int was = -1;

	asking = 0;
	table_read(&t, out);
	online = ok && t.n && strcmp(t.v[0][0], "online") == 0;
	clean(netname, sizeof netname, online ? t.v[0][2] : "");
	if (online)
		offline = 0;
	if (was < online)	/* with the internet it knows the real sizes */
		ask_desks();
	was = online;
	table_read(&t, "");
	if (page == NET && online && skip)
		disk_enter();
	else if (page == NET && online) {
		trying = 0;
		net_note(*netname ? "This computer is online, through “%s”." : "This computer is online.", netname);
	}
	skip = 0;
	if (page == NET)
		state();
}

static void
ask_network(void)
{
	if (asking++)
		return;
	job((char *[]){ (char *)engine(), "list", "network", NULL }, NULL, got_network);
}

static int wifi_row(void) { return list ? k_list_next(list, -1) : -1; }

/* a password is wanted for the one that is chosen */
static int
wifi_locked(void)
{
	int i = wifi_row();

	return i >= 0 && nets[i].kind == W_PSK && nets[i].id < 0;
}

static void
got_scan(char *out, int ok)
{
	struct wnet v[MAXNETS];
	char ssid[33] = "";
	int i, n;

	scanning = 0;
	if (page != NET || !list || !ok || (n = nr_scan(out, v, MAXNETS)) == 0)
		return;
	if ((i = wifi_row()) >= 0)
		strcpy(ssid, nets[i].ssid);
	memcpy(nets, v, sizeof nets);
	nnets = n;
	k_list_rows(list, n);
	for (i = 0; i < n; i++)
		if (*ssid && strcmp(nets[i].ssid, ssid) == 0)
			k_list_set(list, i, 1);
	if (!online && !trying)
		net_note("Choose your Wi-Fi network, or plug in a cable.", "");
}

static void
scan(void)
{
	if (scanning || trying || !*wlan.ifname)
		return;
	scanning = 1;
	job((char *[]){ (char *)tool("CARBINE_WIFICTL", "wifictl"), "scan", wlan.ifname, NULL }, NULL, got_scan);
}

static void
wifi_cell(struct kw *w, int i, int col, struct kcell *c)
{
	static cairo_surface_t *lock;	/* by its name some icon themes have another one */
	cairo_t *cr;

	if (!lock) {
		lock = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 16, 16);
		cr = cairo_create(lock);
		k_color(cr, KC_DIM);
		k_symbol(cr, "lock", 0, 0, 16);
		cairo_destroy(cr);
	}
	if (col == 0)
		clean(c->text, sizeof c->text, nets[i].ssid);
	else if (col == 1)
		c->image = nets[i].kind == W_OPEN ? NULL : lock;
	else
		c->icon = nets[i].signal > -60 ? "wifi" : nets[i].signal > -72 ? "wifi-2" : "wifi-1";
	c->dim = nets[i].kind == W_OTHER;
}

static void
wifi_pick(struct kw *w)
{
	int i = wifi_row();

	if (i >= 0 && nets[i].kind == W_OTHER)
		net_note("“%s” wants a kind of login that is not possible here.", nets[i].ssid);
	state();
}

static void nothing_said(char *out, int ok) {}

static void
joining(char *out, int ok)
{
	if (!ok && trying) {
		trying = 0;
		net_note("Could not join “%s”.", want.ssid);
		state();
	}
}

static void
join_it(struct kw *w)
{
	int i = wifi_row();
	char line[80] = "";

	if (i < 0 || nets[i].kind == W_OTHER || (wifi_locked() && !wpa_passok(k_field_text(pass))))
		return;
	want = nets[i];
	mine = want.id < 0;
	if (mine && want.kind == W_PSK)
		snprintf(line, sizeof line, "%s", k_field_text(pass));
	job((char *[]){ (char *)tool("CARBINE_WIFICTL", "wifictl"), mine ? "join" : "use",
	    want.ssid, NULL }, mine ? line : NULL, joining);
	explicit_bzero(line, sizeof line);
	trying = 80;
	net_note("Joining “%s”…", want.ssid);
	state();
}

static void
wifi_open(struct kw *w, int i)
{
	if (online)
		go_next(w);
	else if (wifi_locked())
		k_focus(pass);
	else
		join_it(w);
}

static const struct kcol wifi_cols[] = { { "" }, { "", 26 }, { "", 30 }, {0} };
static const struct klist wifi_ops = { .cols = wifi_cols, .cell = wifi_cell, .select = wifi_pick, .open = wifi_open };

/* twice a second while the page is there */
static void
net_tick(void)
{
	static int n;

	net_read();
	if (!list && *wlan.ifname) {	/* a stick with Wi-Fi was put in */
		show(NET);
		return;
	}
	if (++n % 4 == 0)
		ask_network();
	if (n % 24 == 0)
		scan();
	if (!trying)
		return;
	/* for a moment it may still say so of the last try */
	if (trying < 77 && nr_is(&wlan, "refused", want.ssid)) {
		trying = 0;
		if (mine)
			job((char *[]){ (char *)tool("CARBINE_WIFICTL", "wifictl"), "forget", want.ssid, NULL }, NULL,
			    nothing_said);
		else		/* what is saved is no good */
			for (int i = 0; i < nnets; i++)
				if (strcmp(nets[i].ssid, want.ssid) == 0)
					nets[i].id = -1;
		k_field_set(pass, "");
		net_note("“%s” did not take the password. Try again.", want.ssid);
		state();
		if (wifi_locked())
			k_focus(pass);
	} else if (--trying == 0) {
		net_note("“%s” did not answer. Try again, or another one.", want.ssid);
		state();
	}
}

static void
go_offline(struct kw *w)
{
	if (again())
		return;
	offline = 1;
	disk_enter();
}

static void
net(void)
{
	struct kw *r;

	heading("Connect to the internet");
	text("Chamesle fetches the desktop from the internet.", 0);
	net_read();
	list = pass = join = NULL;
	if (*wlan.ifname) {
		if (wlan.off)
			job((char *[]){ (char *)tool("CARBINE_WIFICTL", "wifictl"), "on", wlan.ifname, NULL }, NULL,
			    nothing_said);
		list = k_list(&wifi_ops, KLIST, NULL);
		framed(list);
		k_list_rows(list, nnets);
		r = k_add(body, k_row(8, 0), 0);
		k_add(r, k_label("Password:", 0), 0);
		pass = k_add(r, k_field("", NULL, join_it, NULL), 1);
		k_field_secret(pass);
		join = k_add(r, button("Join", join_it), 0);
		note = text(nnets ? "Choose your Wi-Fi network, or plug in a cable." : "Looking for networks…", 0);
	} else {
		k_add(body, k_space(0), 1);
		text(wifi_closed() ? "The Wi-Fi here needs its closed firmware: Back leads to it." :
		    "No Wi-Fi was found in this computer.", KBOLD | KCENTER);
		note = text("Plug in a cable from your router. It is noticed by itself.", KCENTER);
		k_add(body, k_space(0), 1);
	}
	r = without = k_add(body, k_row(12, 0), 0);
	k_add(r, words("Without internet only Chamesle itself is installed, with no desktop.", 0), 1);
	k_add(r, button("Go On Without Internet", go_offline), 0);
	buttons("Back", go_back, "Continue", go_next);
	if (list)
		k_focus(list);
	ask_network();
	scan();
}

/* 3: the disk */

static struct kw *warning;

/* what the engine wants for Chamesle alone; it looks again itself */
#define LEAST	6000000000

static void
disk_card(int i, struct card *c)
{
	char size[32], what[96];

	c->off = num(disks.v[i][BYTES]) < LEAST;
	snprintf(c->title, sizeof c->title, "%s", diskname(i));
	human(num(disks.v[i][BYTES]), size, sizeof size);
	clean(what, sizeof what, disks.v[i][WHAT]);
	snprintf(c->text, sizeof c->text, "%s\n%s%s", size, c->off ? "Too small: Chamesle needs 6 GB" : !*what ? "Something Chamesle does not know may be on it" :
	    strcmp(what, "empty") == 0 ? "Nothing is on it" : what,
	    !c->off && *what && strcmp(what, "empty") ? strstr(what, " and ") ? " are on it" : " is on it" : "");
	c->icon = "drive-harddisk";
}

static void
disk_pick(int i)
{
	char s[512], what[96], name[200];

	snprintf(a.disk, sizeof a.disk, "%s", disks.v[i][ID]);
	snprintf(name, sizeof name, "%s", diskname(i));
	shorten(name, 40);
	clean(what, sizeof what, disks.v[i][WHAT]);
	if (*what && strcmp(what, "empty"))
		snprintf(s, sizeof s, strstr(what, " and ") ? "%s are on “%s”. They will be erased, with every file." :
		    "%s is on “%s”. It will be erased, with every file.", what, name);
	else
		snprintf(s, sizeof s, "Everything on “%s” will be erased.", name);
	trace("disk %s", s);
	k_label_set(warning, s);
	state();
}

static void look_again(struct kw *w);

static void
disk_page(void)
{
	struct kw *r, *w;

	heading("Where shall Chamesle go?");
	if (disks.n == 0) {
		k_add(body, k_space(0), 1);
		text(nosource ? "Chamesle can not tell which disk it started from." :
		    "No disk was found in this computer.", KBOLD | KCENTER);
		text(nosource ? "So it will not write to any. Start the computer from the stick again." :
		    "The stick that Chamesle starts from does not count.", KCENTER);
		r = k_add(body, k_row(0, 0), 0);
		k_add(r, k_space(0), 1);
		w = k_add(r, button("Look Again", look_again), 0);
		k_add(r, k_space(0), 1);
		k_add(body, k_space(0), 1);
		buttons("Back", go_back, "Continue", go_next);
		k_focus(w);
		return;
	}
	text("Chamesle takes a whole disk, and erases everything on it for good.", 0);
	if (disk() < 0)
		*a.disk = 0;
	w = cards(disks.n, disk(), disk_card, disk_pick);
	warning = text(" ", KBOLD);
	buttons("Back", go_back, "Continue", go_next);
	if (disk() >= 0)
		disk_pick(disk());
	else if (disks.n == 1)
		cards_go((struct cards *)w, 0);
	k_focus(w);
}

static void
got_disks(char *out, int ok)
{
	static char *was;

	if (was && strcmp(was, out) == 0)
		return;
	free(was);
	was = strdup(out);
	nosource = !ok;
	table_read(&disks, out);
	trace("disks %d", disks.n);
	if (page == DISK)
		show(DISK);
}

static void
ask_disks(void)
{
	job((char *[]){ (char *)engine(), "list", "disks", NULL }, NULL, got_disks);
}

static void look_again(struct kw *w) { ask_disks(); }

/* one may have been put in or taken out since the last time */
static void
disk_enter(void)
{
	show(DISK);
	ask_disks();
}

/* 4: you */

enum { FNAME, FUSER, FPASS, FAGAIN, FHOST, NFIELDS };
static struct kw *fields[NFIELDS], *wrongs[NFIELDS], *zonebutton, *zonelist, *zonefind;
static int usertyped, *zonerows, nzonerows;

static const char *
wrong(int i)
{
	const char *s = k_field_text(fields[i]);

	switch (i) {
	case FNAME:	return name_wrong(s);
	case FUSER:	return user_wrong(s);
	case FPASS:	return pass_wrong(s);
	case FAGAIN:	return again_wrong(k_field_text(fields[FPASS]), s);
	default:	return host_wrong(s);
	}
}

static int
you_fine(void)
{
	int i;

	for (i = 0; i < NFIELDS; i++)
		if (wrong(i))
			return 0;
	return *a.zone != 0;
}

static void
you_changed(struct kw *w)
{
	char user[17];
	const char *s;
	int i;

	if (w == fields[FUSER])
		usertyped = *k_field_text(w) != 0;
	if (w == fields[FNAME] && !usertyped) {
		user_from(k_field_text(w), user, sizeof user);
		k_field_set(fields[FUSER], user);
	}
	for (i = 0; i < NFIELDS; i++) {
		if ((s = wrong(i)) && *s)
			trace("wrong %d %s", i, s);
		words_set(wrongs[i], s ? s : "");
	}
	snprintf(a.name, sizeof a.name, "%s", k_field_text(fields[FNAME]));
	snprintf(a.user, sizeof a.user, "%s", k_field_text(fields[FUSER]));
	snprintf(a.pass, sizeof a.pass, "%s", k_field_text(fields[FPASS]));
	snprintf(a.host, sizeof a.host, "%s", k_field_text(fields[FHOST]));
	state();
}

/* Return: to the next one that is not right yet */
static void
you_enter(struct kw *w)
{
	int i, from = 0;

	if (you_fine()) {
		go_next(w);
		return;
	}
	for (i = 0; i < NFIELDS; i++)
		if (fields[i] == w)
			from = i;
	for (i = 1; i <= NFIELDS; i++)
		if (wrong((from + i) % NFIELDS)) {
			k_focus(fields[(from + i) % NFIELDS]);
			return;
		}
	k_focus(zonebutton);
}

/* "America/Argentina/Ushuaia": the city, and where it is */
static void
zone_words(const char *zone, char *s, size_t n)
{
	const char *city = strrchr(zone, '/');
	char *p, t[72];

	clean(t, sizeof t, zone);
	if (city && city - zone < (int)sizeof t)
		t[city - zone] = 0;
	if (city)
		snprintf(s, n, "%s, %s", city + 1, t);
	else
		snprintf(s, n, "%s", t);
	for (p = s; *p; p++)
		if (*p == '_')
			*p = ' ';
}

static void
zone_cell(struct kw *w, int i, int col, struct kcell *c)
{
	zone_words(zones.v[zonerows[i]][ID], c->text, sizeof c->text);
}

static void
zone_filter(struct kw *w)
{
	char s[160];
	int i;

	free(zonerows);
	if (!(zonerows = calloc(zones.n + 1, sizeof *zonerows)))
		abort();
	for (i = nzonerows = 0; i < zones.n; i++) {
		zone_words(zones.v[i][ID], s, sizeof s);
		if (strcasestr(s, k_field_text(zonefind)))
			zonerows[nzonerows++] = i;
	}
	k_list_rows(zonelist, nzonerows);
	if (nzonerows && *k_field_text(zonefind))
		k_list_go(zonelist, 0);
}

static int
zone_set(void *u)
{
	if (!sheet)
		return 0;
	unsheet(NULL);
	if (page == YOU) {
		show(YOU);
		k_focus(you_fine() ? next : zonebutton);
	}
	return 0;
}

static void
zone_take(struct kw *w)
{
	int i = k_list_next(zonelist, -1);

	if (i < 0)
		return;
	snprintf(a.zone, sizeof a.zone, "%s", zones.v[zonerows[i]][ID]);
	trace("zone %s", a.zone);
	k_timer(0, zone_set, NULL);
}

static void zone_open(struct kw *w, int i) { zone_take(w); }

static void
zone_ask(struct kw *w)
{
	static const struct klist ops = { .cell = zone_cell, .open = zone_open };
	struct kw *col = k_col(10, 16), *r = k_row(12, 0), *f = k_col(0, 1);

	k_add(col, k_label("Choose a city that has the same time as you", KBOLD), 0);
	zonefind = k_add(col, k_search("Type a big city near you", zone_filter, NULL), 0);
	zonelist = k_list(&ops, KLIST, NULL);
	f->draw = frame_draw;
	k_add(f, k_scroll(zonelist), 1);
	k_add(col, f, 1);
	k_add(r, k_space(0), 1);
	k_add(r, button("Cancel", close_sheet), 0);
	k_button_key(k_add(r, button("Choose", zone_take), 0), 1);
	k_add(col, r, 0);
	k_sheet(win, col, 380, 340);
	sheet = 1;
	zone_filter(NULL);
}

static void
you(void)
{
	static const char *const label[] = { "Your name:", "User name:", "Password:", "Password again:", "Computer’s name:" };
	const char *was[] = { a.name, a.user, a.pass, a.pass, *a.host ? a.host : "chamesle" };
	char zone[160], pw[sizeof a.pass];
	int i;

	heading("Who are you?");
	text("The password opens this computer, and is asked for when something changes the system. "
	    "Nobody can find it out for you: keep it well.", 0);
	k_add(body, k_space(2), 0);
	snprintf(pw, sizeof pw, "%s", a.pass);
	for (i = 0; i < NFIELDS; i++) {
		fields[i] = k_field("", you_changed, you_enter, NULL);
		fields[i]->minw = 210;
		if (i == FPASS || i == FAGAIN)
			k_field_secret(fields[i]);
		wrongs[i] = k_add(row(label[i], fields[i], 0), words("", 1), 1);
		k_field_set(fields[i], i == FPASS || i == FAGAIN ? pw : was[i]);
	}
	explicit_bzero(pw, sizeof pw);
	zone_words(*a.zone ? a.zone : "Choose…", zone, sizeof zone);
	zonebutton = button(zone, zone_ask);
	row("Time zone:", zonebutton, 0);
	buttons("Back", go_back, "Continue", go_next);
	k_focus(fields[*a.name ? FPASS : FNAME]);
	you_changed(NULL);
}

/* 5: the desktop */

static int
desk_off(int i)
{
	int d = disk();

	return (offline && num(desks.v[i][LOAD])) ||
	    (d >= 0 && LEAST + num(desks.v[i][LOAD]) + num(desks.v[i][ROOM]) > num(disks.v[d][BYTES]));
}

static void
desk_card(int i, struct card *c)
{
	const char *id = desks.v[i][ID];
	char s[32];

	clean(c->title, sizeof c->title - 20, desks.v[i][NAME]);
	if (i == 0 && !strstr(c->title, "recommended"))
		strlcat(c->title, " (recommended)", sizeof c->title);
	clean(c->text, sizeof c->text, desks.v[i][SENTENCE]);
	if (num(desks.v[i][LOAD])) {
		human(num(desks.v[i][LOAD]), s, sizeof s);
		snprintf(c->right, sizeof c->right, "%s to fetch", s);
	} else
		snprintf(c->right, sizeof c->right, "nothing to fetch");
	c->icon = strcmp(id, "none") == 0 ? "utilities-terminal" : "computer";
	c->off = desk_off(i);
}

static void
desk_pick(int i)
{
	desk = i;
	state();
}

static void
desk_page(void)
{
	struct kw *w;
	int i;

	heading("What do you want on it?");
	text(offline ? "Without internet a desktop can not be fetched. It can be added later." :
	    "You can add and remove programs later, whatever you choose here.", 0);
	if (desks.n == 0) {
		k_add(body, k_space(0), 1);
		text("Looking at what there is…", KCENTER);
		k_progress_set(k_add(body, k_progress(), 0), -1);
		k_add(body, k_space(0), 1);
		buttons("Back", go_back, "Continue", go_next);
		return;
	}
	if (desk >= 0 && desk_off(desk))
		desk = -1;
	for (i = 0; desk < 0 && i < desks.n; i++)
		if (!desk_off(i))
			desk = i;
	w = cards(desks.n, desk, desk_card, desk_pick);
	buttons("Back", go_back, "Continue", go_next);
	k_focus(w);
}

/* 6: ready */

static struct kw *options, *fssay;

static void
fs_say(void)
{
	char s[320];

	clean(s, sizeof s, fss.n ? fss.v[fs][SENTENCE] : "");
	words_set(fssay, s);
}

static void
fs_pick(struct kw *w)
{
	fs = k_chosen(w);
	fs_say();
}

static void
more(struct kw *w)
{
	k_hide(options, 0);
	k_hide(w->up, 1);
	k_focus(options->kids->next);
}

static void
fact(const char *what, const char *s)
{
	struct kw *l = k_label(s, KBOLD);

	l->minw = 0;		/* a long one is cut, not the window */
	row(what, l, 1);
}

static void
install(struct kw *w)
{
	char buf[2048];
	int n;

	if (again() || page != READY)
		return;
	a.keyboard = kbds.v[kbd][ID];
	a.fs = fss.v[fs][ID];
	a.desktop = desks.v[desk][ID];
	n = answers_write(&a, buf, sizeof buf);
	explicit_bzero(a.pass, sizeof a.pass);
	if (n < 0) {		/* the fields let nothing through that gets here */
		show(YOU);
		return;
	}
	erasing = leaving = over = 0;
	percent = -1;
	*now = *trouble = *warned = 0;
	n = run_start(buf, n);
	explicit_bzero(buf, sizeof buf);
	if (n)
		show(WORK);
	else
		tell("The installing did not start", "Nothing was changed. Restart, and try it again.");
}

static void
ready(void)
{
	const char *names[33];
	char s[512], t[256], size[32];
	struct kw *r;
	int i, d = disk();

	heading("Ready to install");
	text("Look at it once more. After this button there is no way back.", 0);
	k_add(body, k_space(4), 0);
	human(num(disks.v[d][BYTES]), size, sizeof size);
	snprintf(s, sizeof s, "%s, %s, all of it", diskname(d), size);
	fact("Disk:", s);
	clean(t, sizeof t, a.name);
	snprintf(s, sizeof s, "%s, as “%s”", t, a.user);
	fact("You:", s);
	fact("Computer’s name:", a.host);
	clean(t, sizeof t, desks.v[desk][NAME]);
	fact("Desktop:", t);
	clean(t, sizeof t, kbds.v[kbd][NAME]);
	fact("Keyboard:", t);
	zone_words(a.zone, t, sizeof t);
	fact("Time zone:", t);
	if (closeds.n)
		fact("Closed software:", *a.closed ? closed_names() : "none");
	k_add(body, k_space(4), 0);
	for (i = 0; i < fss.n && i < nitems(names) - 1; i++)
		names[i] = fss.v[i][NAME];
	names[i] = NULL;
	row("", button("More Options", more), 0);
	options = row("File system:", r = k_popupbutton(names, fs, fs_pick, NULL), 0);
	fssay = k_add(options, words("", 0), 1);
	fs_say();
	options->hidden = 1;
	snprintf(t, sizeof t, "%s", diskname(d));
	shorten(t, 32);
	snprintf(s, sizeof s, "Erase %s and Install", t);
	trace("button %s", s);
	buttons("Back", go_back, s, install);
	k_button_key(next, 0);		/* Return went through the pages so far: it does not erase */
	k_focus(back);
}

/* 7: the work */

static const char *const calm[] = {
	"Feel the Libre Breeze",
	"Chamesle: runs anything.",
	"Programs made for other systems run here, side by side.",
	"The kernel is called Noel.",
	"mag looks after the system: its programs, its services, its start.",
	"The everyday commands are GNU's. rifle has the rest.",
	"The mole is called Taupi.",
	"Chamesle's code is free: use it, change it, share it.",
};
static int line, logging;
static uint32_t since;			/* the first of them came */

static const char *
logfile(void)
{
	return tool("CARBINE_INSTALL_LOG", "/var/log/chamesle-install.log");
}

static char logtext[32769];
static char **logv;
static int nlog;

static void
log_cell(struct kw *w, int i, int col, struct kcell *c)
{
	clean(c->text, sizeof c->text, logv[i]);
}

/* its last 32 KB */
static void
log_read(void)
{
	static off_t was = -1;
	static struct kw *of;
	char *p, *s;
	off_t end = 0;
	ssize_t n = 0;
	int fd;

	if ((fd = open(logfile(), O_RDONLY | O_NONBLOCK | O_CLOEXEC)) >= 0) {
		end = lseek(fd, 0, SEEK_END);
		if (end == was && of == loglist) {
			close(fd);
			return;
		}
		n = pread(fd, logtext, sizeof logtext - 1, end > (off_t)sizeof logtext - 1 ? end - sizeof logtext + 1 : 0);
		close(fd);
	} else if (of == loglist)
		return;
	was = end;
	of = loglist;
	logtext[n > 0 ? n : 0] = 0;
	free(logv);
	if (!(logv = calloc(n > 0 ? n + 1 : 1, sizeof *logv)))
		abort();
	for (nlog = 0, p = logtext; (s = strsep(&p, "\n")); )
		if (*s)
			logv[nlog++] = s;
	k_list_rows(loglist, nlog);
	k_scrollto(logview, 0, 1 << 20);
}

static void
log_make(void)
{
	static const struct kcol cols[] = { { "", 0, KMONO | KSMALL }, {0} };
	static const struct klist ops = { .cols = cols, .cell = log_cell };

	loglist = k_list(&ops, KLIST, NULL);
	logview = framed(loglist);
	log_read();
}

static void
show_log(struct kw *w)
{
	logging = !logging;
	show(page);
}

static void
lines_draw(struct kw *w, cairo_t *cr)
{
	double t = ((k_now() - since) % 9000) / 9000.0, on = MIN(MIN(t, 1 - t) * 9, 1);
	const char *s = calm[line % nitems(calm)];
	int h;

	k_icon(cr, "drive-harddisk", (w->w - 96) / 2, w->h / 2 - 96, 96);
	k_textsize(s, KLARGE | KWRAP, w->w - 40, NULL, &h);
	cairo_push_group(cr);
	k_color(cr, KC_TEXT);
	k_text(cr, s, 20, w->h / 2 + 32, w->w - 40, KLARGE | KCENTER | KWRAP);
	cairo_pop_group_to_source(cr);
	cairo_paint_with_alpha(cr, on);
}

static struct ktimer *fader;

/* fades at both ends of its nine seconds, and rests between */
static int
lines_tick(void *u)
{
	static uint32_t was;
	uint32_t t = k_now() - since, at = t % 9000;

	if (!lines) {
		fader = NULL;
		return 0;
	}
	if (t / 9000 != was) {
		line++;
		was = t / 9000;
	}
	if (at < 1150 || at > 7900)
		k_dirty(lines);
	return 1;
}

static void stop(struct kw *w) { ask_leave(); }

static void
work_note(void)
{
	char s[300];

	if (percent >= 0 && !leaving)
		snprintf(s, sizeof s, "%s: %d%%", *now ? now : "Installing", percent);
	else
		snprintf(s, sizeof s, "%s…", leaving ? "Stopping" : *now ? now : "Starting");
	k_label_set(said, s);
	k_progress_set(progress, percent);
}

static void
work(void)
{
	heading("Installing Chamesle");
	progress = said = lines = NULL;
	if (logging)
		log_make();
	else {
		lines = k_new(sizeof *lines);
		lines->draw = lines_draw;
		k_add(body, lines, 1);
		if (!since)
			since = k_now();
		if (!fader)
			fader = k_timer(40, lines_tick, NULL);
	}
	said = k_add(body, k_label("", 0), 0);
	progress = k_add(body, k_progress(), 0);
	text("Leave the stick in and the power on.", KSMALL | KDIM);
	buttons(erasing ? NULL : "Cancel", stop, logging ? "Hide Log" : "Show Log", show_log);
	k_button_key(next, 0);
	k_focus(next);
	work_note();
	if (leaving && back)
		k_off(back, 1);
}

static void
event(const char *word, const char *s)
{
	size_t n = strlen(warned);

	if (over)
		return;
	if (strcmp(word, "step") == 0)
		clean(now, sizeof now, s);
	else if (strcmp(word, "progress") == 0)
		percent = atoi(s) < 0 ? 0 : MIN(atoi(s), 100);
	else if (strcmp(word, "erasing") == 0) {
		erasing = 1;
		leaving = 0;
		if (sheet)
			unsheet(NULL);
		if (page == WORK)
			show(WORK);
	} else if (strcmp(word, "warn") == 0)
		clean(warned + n, sizeof warned - n - 1, s);
	else if (strcmp(word, "error") == 0) {
		clean(trouble, sizeof trouble, s);
		over = FAILED;
	} else if (strcmp(word, "done") == 0)
		over = DONE;
	if (strcmp(word, "warn") == 0 && *s)
		strlcat(warned, "\n", sizeof warned);
	trace("event %s %s", word, s);
}

static void
work_tick(void)
{
	int on = run_poll(event);

	if (!on && !over) {
		over = FAILED;
		strcpy(trouble, leaving ? "You stopped it." : "The installer stopped without saying why.");
	}
	if (over && leaving) {		/* as asked */
		leave(leaving);
		leaving = LEAVE_NOT;
	}
	if (over) {
		if (sheet)
			unsheet(NULL);
		logging = 0;
		show(over);
		return;
	}
	work_note();
}

/* 8: done, or not */

static void restart(struct kw *w) { if (!again()) leave(LEAVE_RESTART); }


static void
picture_draw(struct kw *w, cairo_t *cr)
{
	k_icon(cr, "computer", (w->w - 128) / 2, 0, 128);
}

static void
done(void)
{
	struct kw *w;

	heading("Chamesle is on this computer");
	if (logging)
		log_make();
	else {
		k_add(body, k_space(0), 1);
		w = k_new(sizeof *w);
		w->minh = 128;

		w->draw = picture_draw;
		k_add(body, w, 0);
		k_add(body, k_space(6), 0);
		text("Take the stick out and restart.", KLARGE | KCENTER);
		if (*warned) {
			k_add(body, k_space(6), 0);
			text("One thing is left to do:", KBOLD | KCENTER);
			text(warned, KCENTER);
		}
		k_add(body, k_space(0), 1);
	}
	buttons(logging ? "Hide Log" : "Show Log", show_log, "Restart", restart);
	k_focus(next);
}

static void
try_again(struct kw *w)
{
	if (again())
		return;
	run_forget();
	erasing = 0;
	if (kbd < 0)		/* a new window, that has asked nothing yet */
		show(HELLO);
	else
		disk_enter();
}

static void
failed(void)
{
	heading("Chamesle was not installed");
	text(trouble, KBOLD);
	text(erasing ? "The disk was erased already, so no system is on it now. Trying again starts from the beginning, "
	    "and hurts nothing more." : "Nothing on this computer was changed.", 0);
	text("This is what the installer wrote down:", 0);
	log_make();
	buttons("Restart", restart, "Try Again", try_again);
	k_focus(next);
}

/* from page to page */

static void
state(void)
{
	int ok = 1;

	if (!next)
		return;
	switch (page) {
	case HELLO:	ok = kbd >= 0 && closed_told; break;
	case NET:
		ok = online;
		k_hide(without, online);
		if (list) {
			k_off(pass, online || !wifi_locked() || trying);
			k_off(join, online || trying || wifi_row() < 0 || nets[wifi_row()].kind == W_OTHER);
		}
		break;
	case DISK:	ok = disk() >= 0; break;
	case YOU:	ok = you_fine(); break;
	case DESK:	ok = desk >= 0 && !desk_off(desk); break;
	case READY:	ok = fss.n > 0; break;
	}
	k_off(next, !ok);
}

static void
show(int n)
{
	static void (*const pages[])(void) = { hello, net, disk_page, you, desk_page, ready, work, done, failed, closed_page };
	struct kw *up = body->up;

	if (n != page)
		trace("page %d", n);
	page = n;
	/* what is gone with the page before; the rest is only used on its own page */
	list = lines = loglist = NULL;
	k_remove(body);
	k_remove(foot);
	k_add(up, body = k_col(10, 0), 1);
	k_add(up, foot = k_col(0, 0), 0);
	pages[n]();
	state();
	k_dirty(side);
}

static void
internet(void)
{
	skip = !online;
	if (online)
		disk_enter();
	else
		show(NET);
}

static void
go_next(struct kw *w)
{
	if (next->off || again())
		return;
	switch (page) {
	case HELLO:
		if (closeds.n)
			show(CLOSED);
		else
			internet();
		break;
	case CLOSED:
		closed_take();
		internet();
		break;
	case NET:
		disk_enter();
		break;
	default:
		show(page + 1);
	}
}

static void
go_back(struct kw *w)
{
	if (again())
		return;
	skip = 0;
	if (page == NET || (page == DISK && online))
		show(closeds.n ? CLOSED : HELLO);
	else
		show(page == CLOSED ? HELLO : page - 1);
}

static int
tick(void *u)
{
	if (page == NET)
		net_tick();
	else if (page == WORK)
		work_tick();
	if (loglist)
		log_read();
	return 1;
}

static void got_fss(char *out, int ok) { table_read(&fss, out); state(); }
static void got_zones(char *out, int ok) { table_read(&zones, out); }

static void
got_desks(char *out, int ok)
{
	table_read(&desks, out);
	if (page == DESK)
		show(DESK);
}

static void
ask_desks(void)
{
	job((char *[]){ (char *)engine(), "list", "desktops", NULL }, NULL, got_desks);
}

static int
key(struct kwin *w, struct kev *e)
{
	if (e->sym != XKB_KEY_Escape || !sheet)
		return 0;
	close_sheet(NULL);
	return 1;
}

static void nothing(void) {}
static void chosen(struct kitem *i) {}

static int
begin(void *u)
{
	static const struct { const char *what; void (*f)(char *, int); } lists[] = {
		{ "keyboards", got_kbds }, { "filesystems", got_fss }, { "zones", got_zones },
		{ "disks", got_disks }, { "closed", got_closed }
	};
	int i;

	sh_init(nothing, chosen);
	for (i = 0; i < nitems(lists); i++)
		job((char *[]){ (char *)engine(), "list", (char *)lists[i].what, NULL }, NULL, lists[i].f);
	ask_network();
	return 0;
}

static void
reopen(void)
{
	struct kw *r = k_row(0, 0), *col = k_col(14, 20);

	if (win)
		return;
	win = k_window("Install Chamesle", WIDTH, HEIGHT);
	win->close = closed;
	win->key = key;
	side = k_new(sizeof *side);
	side->minw = SIDE;
	side->draw = side_draw;
	k_add(r, side, 0);
	k_add(r, col, 1);
	k_content(win, r);
	body = k_add(col, k_col(10, 0), 1);
	foot = k_add(col, k_col(0, 0), 0);
	if (run_there() && run_follow())
		show(WORK);
	else
		show(HELLO);
}

static void quit(void) { ask_leave(); }

int
main(int argc, char **argv)
{
	struct kapp app = { .id = "carbine-install", .name = "Install Chamesle", .icon = "chamesle",
	    .reopen = reopen, .quit = quit };

	k_timer(0, begin, NULL);
	k_timer(500, tick, NULL);
	return k_run(&app, 1, argv);
}
