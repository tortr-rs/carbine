/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * The app store, a window over mag.
 */

#include <err.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../dock/dock.h"
#include "store.h"

#define nitems(a)	(int)(sizeof(a) / sizeof((a)[0]))

enum { PICKS, INSTALLED, UPDATES };
enum { MAXROWS = 100 };
enum what { NONE, INSTALL, REMOVE, UPGRADE, UPDATE };

struct item {				/* the text of a row; its buttons stand beside it */
	struct kw w;
	char	name[160], title[160], line[320], icon[96];
};

static struct kwin *win;
static struct kw *list, *scroll, *side, *search, *status, *bar;
static struct set all, have;	/* mag's catalogue, what is installed */
static struct pick *picks;
static char *cats[16], filter[128];
static int npicks, ncats, page = PICKS, cat = -1;
static int reading, listing, checking, closing;
static enum what busy;
static char busyname[160], *upgtext;
static struct pkg upg[512];
static int nupg = -1;

static void build(void);
static void reload_have(void);
static void reload_all(void);
static void check_updates(void);

static char *
prog(const char *env, char *name)
{
	char *s = getenv(env);

	return s && *s ? s : name;
}
#define MAG	prog("CARBINE_MAG", "mag")
#define DOAS	prog("CARBINE_DOAS", "doas")

static void
tell(const char *title, const char *text)
{
	static const char *const b[] = { "OK", NULL };

	if (win == NULL)
		return;
	k_alert(win, title, text, b, NULL, NULL);
}

/* the last lines of what was said: that is where the error is */
static const char *
tail(const char *s, int lines)
{
	const char *p = s + strlen(s);

	while (p > s && (p[-1] == '\n' || p[-1] == ' '))
		p--;
	while (p > s && (p[-1] != '\n' || --lines > 0))
		p--;
	return p;
}

static void
say(const char *s)
{
	if (status)
		k_label_set(status, s);
}

static void
idle(void)
{
	char s[96];

	if (bar)
		k_hide(bar, busy == NONE);
	if (busy != NONE)
		return;
	if (reading)
		say("Reading what mag knows…");
	else if (all.n) {
		snprintf(s, sizeof s, "%d packages in mag's catalogue", all.n);
		say(s);
	} else
		say("mag has no catalogue yet: Check Now, under Updates, gets it.");
}

/* what is there */

static void
got_all(struct job *j, int ok)
{
	reading = 0;
	if (j->len) {		/* one family failing leaves the rest */
		set_read(&all, j->out);
		j->out = NULL;
	}
	idle();
	build();
}

static void
reload_all(void)
{
	char *v[] = { MAG, "search", "", NULL };

	if (job_run(v, got_all, NULL))		/* again if one runs: it may be old */
		reading = 1;
	idle();
}

static void
got_have(struct job *j, int ok)
{
	listing = 0;
	if (ok) {
		set_read(&have, j->out);
		j->out = NULL;
	} else
		tell("mag could not say what is installed", tail(j->out, 6));
	build();
}

static void
reload_have(void)
{
	char *v[] = { MAG, "list", NULL };

	if (job_run(v, got_have, NULL))
		listing = 1;
}

static void
got_updates(struct job *j, int ok)
{
	checking = 0;
	free(upgtext);
	upgtext = j->out;
	j->out = NULL;
	nupg = upgrades(upgtext, upg, nitems(upg));
	if (!ok && nupg == 0) {
		nupg = -1;
		tell("mag could not look for updates", tail(upgtext, 6));
	}
	build();
}

static void
check_updates(void)
{
	char *v[] = { MAG, "-n", "upgrade", NULL };

	if (!checking && job_run(v, got_updates, NULL))
		checking = 1;
}

/* changes: one at a time, as root */

static void
finished(int ok, const char *out)
{
	static const char *const verb[] = { "", "install", "remove", "upgrade", "update" };
	char s[256];
	enum what was = busy;

	busy = NONE;
	idle();
	if (!ok) {
		snprintf(s, sizeof s, was == UPDATE ? "mag could not fetch everything" :
		    was == UPGRADE ? "Could not %s" : "Could not %s %s", verb[was], busyname);
		tell(s, out);
	}
	reload_have();
	if (was == UPDATE)
		reload_all();
	if (was == UPDATE || was == UPGRADE) {
		nupg = -1;
		check_updates();
	}
	if (closing && win == NULL)
		k_quit();
	build();
}

static void
terminal_done(struct job *j, int ok)
{
	/* what went wrong was read in the terminal */
	finished(1, "");
}

/* doas wants a password: the same command in a Barrel window, as Settings does */
static void
terminal(const char *const argv[])
{
	const char *barrel = getenv("CARBINE_TERMINAL");
	char *v[20] = { NULL, "-e", "/bin/sh", "-c",
	    "\"$@\"; echo; printf 'Press Return to close. '; read x", "sh" };
	int i, n = 6;

	v[0] = (char *)(barrel ? barrel : k_program("term", "barrel"));
	for (i = 0; argv[i] && n < nitems(v) - 1; i++)
		v[n++] = (char *)argv[i];
	if (job_run(v, terminal_done, NULL) == NULL) {
		finished(0, "Barrel did not start.");
		return;
	}
	say("Type your password in the terminal window.");
}

static const char *cmdline[8];

static void
changed(struct job *j, int ok)
{
	if (!ok && strncmp(j->out, "doas: Auth", 10) == 0) {
		cmdline[1] = cmdline[0];	/* without -n */
		terminal(cmdline + 1);
		return;
	}
	finished(ok, tail(j->out, 8));
}

static void
progress(struct job *j)
{
	char s[160];
	const char *l = tail(j->out, 1);

	if (*l) {
		snprintf(s, sizeof s, "%.*s", (int)strcspn(l, "\r\n"), l);
		say(s);
	}
}

static void
change(enum what what, const char *verb, const char *name)
{
	struct job *j;
	int n = 0;
	char s[224];

	if (busy != NONE || (name && !name_ok(name)))
		return;
	busy = what;
	snprintf(busyname, sizeof busyname, "%s", name ? name : "");
	cmdline[n++] = DOAS;
	cmdline[n++] = "-n";
	cmdline[n++] = MAG;
	cmdline[n++] = "-y";
	cmdline[n++] = verb;
	if (name)
		cmdline[n++] = busyname;
	cmdline[n] = NULL;
	k_hide(bar, 0);
	k_progress_set(bar, -1);
	snprintf(s, sizeof s, "mag %s %s…", verb, busyname);
	say(s);
	if ((j = job_run((char *const *)cmdline, changed, NULL)) == NULL) {
		finished(0, "doas did not start.");
		return;
	}
	j->watch = progress;
	build();
}

static char asked[160];

static void
remove_answer(int n, void *u)
{
	if (n == 0)
		change(REMOVE, "remove", asked);
}

static void
got_rdeps(struct job *j, int ok)
{
	static const char *const b[] = { "Remove", "Cancel", NULL };	/* the second answers Escape */
	char s[600], needs[400] = "", *p, *line;
	size_t n = 0;

	if (win == NULL)
		return;
	if (!ok) {
		tell("mag could not say what needs it", tail(j->out, 6));
		return;
	}
	for (p = j->out; (line = strsep(&p, "\n")); )
		if (*line && strchr(line, ' ') == NULL && n < sizeof needs - 1)
			n += snprintf(needs + n, sizeof needs - n, "%s%s", n ? ", " : "", line);
	if (needs[0]) {
		snprintf(s, sizeof s, "These need it: %s. Remove them first.", needs);
		tell("It stays installed", s);
		return;
	}
	snprintf(s, sizeof s, "Remove %s?", asked);
	k_alert(win, s, "Nothing else goes with it. Your own files stay.", b, remove_answer, NULL);
}

static void
do_remove(struct kw *b)
{
	struct item *it = b->u;
	char *v[] = { MAG, "rdeps", asked, NULL };

	if (essential(it->name) || !name_ok(it->name))
		return;
	snprintf(asked, sizeof asked, "%s", it->name);
	job_run(v, got_rdeps, NULL);
}

static void
do_install(struct kw *b)
{
	struct item *it = b->u;

	change(INSTALL, "install", it->name);
}

static void do_upgrade(struct kw *b) { change(UPGRADE, "upgrade", NULL); }
static void do_update(struct kw *b) { change(UPDATE, "update", NULL); }

static void
got_files(struct job *j, int ok)
{
	const char *c = strchr(asked, ':'), *name = c ? c + 1 : asked;
	char *p, *line, *s, root[64] = "", path[PATH_MAX];
	struct entry *e, *best = NULL;

	if (c)
		snprintf(root, sizeof root, "/compat/%.*s", (int)(c - asked), asked);
	for (p = j->out; (line = strsep(&p, "\n")); ) {
		s = strstr(line, "/share/applications/");
		if (line[0] != '/' || s == NULL || strlen(line) < 8 ||
		    strcmp(line + strlen(line) - 8, ".desktop") != 0)
			continue;
		snprintf(path, sizeof path, "%s%s", strncmp(line, "/compat/", 8) ? root : "", line);
		if ((e = entry_load(path)) == NULL || e->hide)
			continue;
		if (best == NULL || strstr(e->id, name))
			best = e;
	}
	if (best == NULL) {
		tell("Nothing to open", "It has no window of its own. Use it from the terminal.");
		return;
	}
	/* a family's program is on the path by its bare name */
	if (root[0] && best->exec[0] == '/') {
		for (s = best->exec + strcspn(best->exec, " "); s > best->exec && s[-1] != '/'; s--)
			;
		best->exec = s;
	}
	if (entry_run(best, NULL) < 0)
		tell("It did not start", best->name);
}

static void
do_open(struct kw *b)
{
	struct item *it = b->u;
	char *v[] = { MAG, "files", asked, NULL };

	if (!name_ok(it->name))
		return;
	snprintf(asked, sizeof asked, "%s", it->name);
	job_run(v, got_files, NULL);
}

/* rows */

/* "firefox,internet-web-browser": the first the theme has */
static const char *
first_icon(const char *list)
{
	static char name[96];
	const char *p = list;
	size_t n;

	for (; *p; p += n + (p[n] == ',')) {
		n = strcspn(p, ",");
		snprintf(name, sizeof name, "%.*s", (int)n, p);
		if (k_iconimg(name, 32, 1))
			return name;
	}
	return name;
}

static void
item_draw(struct kw *w, cairo_t *cr)
{
	struct item *it = (struct item *)w;

	k_icon(cr, first_icon(it->icon), 6, (w->h - 32) / 2, 32);
	k_color(cr, KC_TEXT);
	k_text(cr, it->title, 48, 6, w->w - 52, KBOLD);
	k_text(cr, it->line, 48, 25, w->w - 52, KSMALL | KDIM);
}

static int
marked(const char *full)	/* installed because somebody asked */
{
	const char *c = strchr(full, ':'), *r = getenv("MAG_ROOT");
	char path[PATH_MAX];

	if (c)
		snprintf(path, sizeof path, "%s/compat/%.*s/var/lib/mag/%s/explicit", r ? r : "",
		    (int)(c - full), full, c + 1);
	else
		snprintf(path, sizeof path, "%s/var/lib/mag/%s/explicit", r ? r : "", full);
	return access(path, F_OK) == 0;
}

static struct kw *
button(const char *text, void (*f)(struct kw *), void *u, int off)
{
	struct kw *b = k_button(text, f, u);

	b->canfocus = 1;
	k_off(b, off);
	return b;
}

/* a button takes its own height and the middle of the row */
static void
beside(struct kw *row, struct kw *w)
{
	struct kw *col = k_col(0, 0);

	k_add(col, k_space(0), 1);
	k_add(col, w, 0);
	k_add(col, k_space(0), 1);
	k_add(row, col, 0);
}

static void
app_row(const char *name, const char *title, const char *icon, const char *line)
{
	struct kw *row = k_add(list, k_row(8, 4), 0);
	struct item *it = k_new(sizeof *it);
	int here = set_find(&have, name) != NULL;

	snprintf(it->name, sizeof it->name, "%s", name);
	snprintf(it->title, sizeof it->title, "%s", title);
	snprintf(it->line, sizeof it->line, "%s", line);
	snprintf(it->icon, sizeof it->icon, "%s", icon);
	it->w.draw = item_draw;
	it->w.minh = 44;
	it->w.minw = 220;
	k_add(row, &it->w, 1);
	if (busy != NONE && strcmp(busyname, name) == 0)
		beside(row, k_label(busy == REMOVE ? "Removing…" : "Installing…", KDIM));
	else if (listing && !have.n)
		return;
	else if (here) {
		beside(row, button("Open", do_open, it, 0));
		if (!essential(name))
			beside(row, button("Remove", do_remove, it, busy != NONE));
	} else
		beside(row, button("Install", do_install, it, busy != NONE));
}

static void
heading(const char *text)
{
	struct kw *row = k_add(list, k_row(8, 8), 0);

	k_add(row, k_label(text, KBOLD | KLARGE), 1);
}

static void
note(const char *text)
{
	struct kw *row = k_add(list, k_row(8, 8), 0);

	k_add(row, k_label(text, KDIM | KWRAP), 1);
}

/* a package from the catalogue: its pick's words if it is one */
static void
pkg_row(const struct pkg *p, const char *name, const char *ver)
{
	char title[160], line[320];
	int i;

	for (i = 0; i < npicks; i++)
		if (strcmp(picks[i].name, name) == 0) {
			app_row(name, picks[i].title, picks[i].icon, picks[i].line);
			return;
		}
	snprintf(title, sizeof title, "%s  %s", name, ver);
	snprintf(line, sizeof line, "%s", p ? p->desc : "");
	app_row(name, title, p ? p->name : name, line);
}

static void
build_search(void)
{
	static struct pkg *found[MAXROWS];
	char name[160], s[96];
	int i, n;

	if (!all.n) {
		note(reading ? "Reading what mag knows…" : "mag has no catalogue yet.");
		return;
	}
	n = set_search(&all, filter, found, MAXROWS);
	if (n == 0)
		note("Nothing by that name.");
	for (i = 0; i < n && i < MAXROWS; i++) {
		full_name(found[i], name, sizeof name);
		pkg_row(found[i], name, found[i]->ver);
	}
	if (n > MAXROWS) {
		snprintf(s, sizeof s, "%d more. Type more of the name.", n - MAXROWS);
		note(s);
	}
}

static void
build_picks(void)
{
	const char *last = "";
	int i;

	if (npicks <= 0)
		note("The list of apps is missing.");
	for (i = 0; i < npicks; i++) {
		if (cat >= 0 && strcmp(picks[i].cat, cats[cat]) != 0)
			continue;
		if (all.n && set_find(&all, picks[i].name) == NULL && set_find(&have, picks[i].name) == NULL)
			continue;	/* no repo of this machine has it */
		if (strcmp(last, picks[i].cat) != 0)
			heading(last = picks[i].cat);
		app_row(picks[i].name, picks[i].title, picks[i].icon, picks[i].line);
	}
}

static void
build_installed(void)
{
	char name[160];
	int i, n = 0;

	heading("Installed");
	if (listing && !have.n) {
		note("Looking…");
		return;
	}
	for (i = 0; i < have.n; i++) {
		full_name(&have.v[i], name, sizeof name);
		if (!marked(name))
			continue;
		pkg_row(set_find(&all, name), name, have.v[i].ver);
		n++;
	}
	if (n == 0)
		note("Nothing yet.");
}

static void
build_updates(void)
{
	struct kw *row;
	char name[160], s[256];
	int i;

	heading("Updates");
	row = k_add(list, k_row(8, 8), 0);
	k_add(row, button("Check Now", do_update, NULL, busy != NONE), 0);
	k_add(row, button("Update All", do_upgrade, NULL, busy != NONE || nupg <= 0), 0);
	if (checking || nupg < 0) {
		note(checking ? "Looking…" : "Check Now asks the repositories what is new.");
		return;
	}
	if (nupg == 0)
		note("Everything is up to date.");
	for (i = 0; i < nupg; i++) {
		struct item *it = k_new(sizeof *it);

		full_name(&upg[i], name, sizeof name);
		snprintf(it->title, sizeof it->title, "%s", name);
		snprintf(s, sizeof s, "%s, you have %s", upg[i].ver, upg[i].desc);
		snprintf(it->line, sizeof it->line, "%s", s);
		snprintf(it->icon, sizeof it->icon, "%s", upg[i].name);
		it->w.draw = item_draw;
		it->w.minh = 44;
		row = k_add(list, k_row(8, 4), 0);
		k_add(row, &it->w, 1);
	}
}

static void
build(void)
{
	if (win == NULL)
		return;
	while (list->kids)
		k_remove(list->kids);
	if (filter[0])
		build_search();
	else if (page == PICKS)
		build_picks();
	else if (page == INSTALLED)
		build_installed();
	else
		build_updates();
	k_relayout(list);
	k_dirty(list);
}

/* the sidebar: the pages, then the kinds of app */

enum { S_HEAD, S_ALL, S_INSTALLED, S_UPDATES, S_HEAD2, S_CATS };

static void
side_cell(struct kw *w, int row, int col, struct kcell *c)
{
	static const char *const text[] = { "Store", "Featured", "Installed", "Updates", "Categories" };
	static const char *const icon[] = { NULL, "system-software-install", "computer",
	    "system-software-update" };

	c->head = row == S_HEAD || row == S_HEAD2;
	if (row < S_CATS) {
		snprintf(c->text, sizeof c->text, "%s", text[row]);
		if (row < nitems(icon))
			c->icon = icon[row];
	} else
		snprintf(c->text, sizeof c->text, "%s", cats[row - S_CATS]);
}

static void
side_select(struct kw *w)
{
	int r = k_list_next(w, -1);

	if (r < 0)
		return;
	page = r == S_INSTALLED ? INSTALLED : r == S_UPDATES ? UPDATES : PICKS;
	cat = r >= S_CATS ? r - S_CATS : -1;
	if (filter[0]) {
		filter[0] = 0;
		k_field_set(search, "");
	}
	if (page == UPDATES && nupg < 0 && busy == NONE)
		check_updates();
	if (page == INSTALLED)
		reload_have();
	k_scrollto(scroll, 0, 0);
	build();
}

static void
typed(struct kw *w)
{
	if (strcmp(filter, k_field_text(w)) == 0)
		return;
	snprintf(filter, sizeof filter, "%s", k_field_text(w));
	k_scrollto(scroll, 0, 0);
	build();
}

/* the window */

static void
closed(struct kwin *w)
{
	win = NULL;
	list = scroll = side = search = status = bar = NULL;
	filter[0] = 0;
	k_close(w);
}

static void
reopen(void)
{
	static const struct klist sideops = { .cell = side_cell, .select = side_select };
	struct kw *col, *head, *foot;

	if (win)
		return;
	win = k_window(NAME, 900, 600);
	win->close = closed;
	col = k_col(0, 0);
	head = k_add(col, k_bar(), 0);
	k_add(head, k_space(0), 1);
	search = k_add(head, k_search("Search all packages", typed, NULL), 0);
	search->minw = 240;
	side = k_list(&sideops, KSIDEBAR, NULL);
	list = k_col(0, 0);
	scroll = k_scroll(list);
	k_add(col, k_split(k_scroll(side), scroll, 170), 1);
	foot = k_add(col, k_foot(), 0);
	status = k_add(foot, k_label("", KSMALL | KDIM), 1);
	bar = k_add(foot, k_progress(), 0);
	k_content(win, col);
	k_list_rows(side, S_CATS + ncats);
	k_list_go(side, page == INSTALLED ? S_INSTALLED : page == UPDATES ? S_UPDATES :
	    cat >= 0 ? S_CATS + cat : S_ALL);
	k_focus(search);
	idle();
	build();
	reload_have();
	if (!all.n)
		reload_all();
}

/* mag is not left half way */
static void
quit(void)
{
	if (busy == NONE) {
		k_quit();
		return;
	}
	closing = 1;
	if (win)
		closed(win);
}

static void
m_find(struct kitem *i)
{
	if (win)
		k_focus(search);
}

static struct kitem view[] = { { "Find", "f", m_find }, {0} };
static struct kitem menus[] = { { "Edit", .sub = k_editmenu }, { "View", .sub = view }, {0} };

static void
load_picks(void)
{
	const char *d = k_datadir(), *s = strstr(d, "/kit/share");
	char path[PATH_MAX];
	int i, j;

	snprintf(path, sizeof path, "%s/store-picks", d);
	if (access(path, R_OK) != 0 && s)	/* run from the tree */
		snprintf(path, sizeof path, "%.*s/store/picks", (int)(s - d), d);
	if ((npicks = picks_read(path, &picks)) < 0)
		warn("%s", path);
	for (i = 0; i < npicks; i++) {
		for (j = 0; j < ncats && strcmp(cats[j], picks[i].cat) != 0; j++)
			;
		if (j == ncats && ncats < nitems(cats))
			cats[ncats++] = picks[i].cat;
	}
}

int
main(int argc, char **argv)
{
	struct kapp app = { "magazine", NAME, "system-software-install",
	    "Apps for Chamesle, through mag", menus, NULL, reopen, quit };

	load_picks();
	return k_run(&app, argc, argv);
}
