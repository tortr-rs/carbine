/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A bit of everything, to try kit with.  Prints what it is told.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kit.h"

#define N 200

static struct kwin *win;
static struct kw *list, *status;
static char names[N][64];
static int view = KLIST;

static const struct kcol cols[] = {
	{ "Name" }, { "Kind", 120, KDIM }, { "Size", 90, KRIGHT | KDIM }, {0}
};
static const char *kinds[] = { "Folder", "Text", "Picture", "Music", "Film", "Archive", "Program" };
static const char *icons[] = { "folder", "text-x-generic", "image-x-generic", "audio-x-generic",
	"video-x-generic", "package-x-generic", "application-x-executable" };
static const char *places[][2] = { { "Places" }, { "Home", "user-home" }, { "Desktop", "user-desktop" },
	{ "Documents", "folder-documents" }, { "Downloads", "folder-downloads" }, { "Pictures", "folder-pictures" },
	{ "Music", "folder-music" }, { "Devices" }, { "Chamesle", "drive-harddisk" } };

#define say(...) (printf(__VA_ARGS__), putchar('\n'), fflush(stdout))

static void
cell(struct kw *w, int row, int col, struct kcell *c)
{
	if (col == 0) {
		strlcpy(c->text, names[row], sizeof c->text);
		c->icon = icons[row % 7];
	} else if (col == 1)
		strlcpy(c->text, kinds[row % 7], sizeof c->text);
	else if (row % 7)
		snprintf(c->text, sizeof c->text, "%d KB", (row * 7919) % 4096);
}

static void
selected(struct kw *w)
{
	char s[64];
	int i, n = 0;

	for (i = -1; (i = k_list_next(w, i)) >= 0; )
		n++;
	snprintf(s, sizeof s, n ? "%d of %d selected" : "%2$d items", n, N);
	k_label_set(status, s);
}

static void opened(struct kw *w, int row) { say("open %s", names[row]); }
static void renamed(struct kw *w, int row, const char *s) { say("rename %s: %s", names[row], s); strlcpy(names[row], s, 64); }
static void sorted(struct kw *w, int col) { static int d; k_list_sorted(w, col, d = !d); say("sort %d", col); }

static char **
drag(struct kw *w)
{
	char **v = calloc(N + 1, sizeof *v);
	int i, n = 0;

	for (i = -1; (i = k_list_next(w, i)) >= 0; )
		asprintf(&v[n++], "/tmp/%s", names[i]);
	return v;
}

static int
drop(struct kw *w, int row, char **paths, int move)
{
	if (row > 0 && row % 7)
		return 0;
	if (paths)
		say("drop %s on %s, %s", paths[0], row < 0 ? "all" : names[row], move ? "move" : "copy");
	return 1;
}

static void chosen(struct kitem *i) { say("chosen %s", i->title); }
static void answer(int n, void *u) { say("answer %d", n); }
static void file(const char *p, void *u) { say("file %s", p ? p : "none"); }

static void
ask(struct kitem *i)
{
	static const char *const b[] = { "Save", "Cancel", "Don't Save", NULL };

	k_alert(win, "Save the changes to “Letter”?", "They are lost if you do not save them.", b, answer, NULL);
}

static void open_file(struct kitem *i) { k_askfile(win, 0, NULL, file, NULL); }
static void save_file(struct kitem *i) { k_askfile(win, 1, "Letter.txt", file, NULL); }

/* a sheet of one's own */
static struct kw *meter;
static struct ktimer *copying;

static void
stop(struct kw *w)
{
	k_untimer(copying);
	copying = NULL;
	k_unsheet(win);
	say("copied");
}

static int
copy_some(void *u)
{
	static int n;

	n = n < 100 ? n + 1 : -20;
	k_progress_set(meter, MAX(n, -1));
	return 1;
}

static void
copy(struct kitem *i)
{
	struct kw *col = k_col(8, 20), *row = k_row(12, 0);

	if (win == NULL || copying)
		return;
	k_add(col, k_label("Copying 12 files to “Pictures”", KBOLD), 0);
	k_add(row, meter = k_progress(), 1);
	k_button_key(k_add(row, k_button("Cancel", stop, NULL), 0), 2);
	k_add(col, row, 0);
	copying = k_timer(60, copy_some, NULL);
	k_sheet(win, col, 420, 90);
}

static struct kitem more[] = { { "Name", "1", chosen, .flags = KTICK }, { "Kind", "2", chosen }, { "Size", "3", chosen }, {0} };
static struct kitem filemenu[] = {
	{ "New", "n", chosen }, { "Open…", "o", open_file }, { "-" }, { "Save", "s", chosen, .flags = KOFF },
	{ "Save As…", "Shift+s", save_file }, { "Ask", "k", ask }, { "Copy", "d", copy }, { "Sort by", .sub = more }, { "-" },
	{ "Close", "w", .id = KI_CLOSE }, {0}
};
static struct kitem menus[] = { { "File", .sub = filemenu }, { "Edit", .sub = k_editmenu }, {0} };

static void context(struct kw *w, int row, int x, int y) { k_popup(w, x, y, filemenu, NULL, NULL); }

static const struct klist ops = { cols, cell, selected, opened, context, sorted, renamed, drag, drop };

static void
place_cell(struct kw *w, int row, int col, struct kcell *c)
{
	strlcpy(c->text, places[row][0], sizeof c->text);
	c->icon = places[row][1];
	c->head = c->icon == NULL;
}

static const struct klist places_ops = { .cell = place_cell };

static struct kw *asgrid, *aslist;

static void
setview(struct kw *b)
{
	view = b == asgrid ? KGRID : KLIST;
	k_list_view(list, view, 64);
	k_button_on(asgrid, view == KGRID);
	k_button_on(aslist, view == KLIST);
}

static void search(struct kw *w) { say("search %s", k_field_text(w)); }
static void closed(struct kwin *w) { win = NULL; k_close(w); say("closed, %d left", k_nwins()); }

static void
reopen(void)
{
	struct kw *col = k_col(0, 0), *bar, *row, *side, *right;

	win = k_window("Demo", 760, 460);
	win->close = closed;
	bar = k_add(col, k_bar(), 0);
	row = k_add(bar, k_row(0, 0), 0);
	k_add(row, k_iconbutton("left", NULL, NULL), 0);
	k_off(k_add(row, k_iconbutton("right", NULL, NULL), 0), 1);
	row = k_add(bar, k_row(0, 0), 0);
	asgrid = k_add(row, k_iconbutton("grid", setview, NULL), 0);
	aslist = k_add(row, k_iconbutton("list", setview, NULL), 0);
	k_button_on(aslist, 1);
	k_add(bar, k_space(0), 1);
	k_add(bar, k_search("Search", search, NULL), 0);
	side = k_list(&places_ops, KSIDEBAR, NULL);
	list = k_list(&ops, KLIST, NULL);
	status = k_label("", KSMALL | KCENTER);
	right = k_col(0, 0);
	k_add(right, k_scroll(list), 1);
	k_add(col, k_split(k_scroll(side), right, 180), 1);
	k_add(k_add(col, k_foot(), 0), status, 1);
	k_content(win, col);
	k_list_rows(side, 9);
	k_list_set(side, 1, 1);
	k_list_rows(list, N);
	k_list_sorted(list, 0, 0);
	selected(list);
	k_focus(list);
}

int
main(int argc, char **argv)
{
	struct kapp app = { "demo", "Demo", "application-x-executable", "Everything in kit", menus, NULL, reopen };
	int i;

	for (i = 0; i < N; i++)
		snprintf(names[i], sizeof names[i], i % 9 == 4 ? "A rather long name for number %d.txt" : "Item %d", i);
	return k_run(&app, argc, argv);
}
