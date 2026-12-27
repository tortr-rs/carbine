/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>

#include "kit.h"

static struct kwin *win;
static struct kw *label, *name;

static void
greet(struct kw *w)
{
	char s[256];

	snprintf(s, sizeof s, "Hello, %s", k_field_text(name)[0] ? k_field_text(name) : "you");
	k_label_set(label, s);
}

static void
cleared(int button, void *u)
{
	if (button == 0) {
		k_field_set(name, "");
		k_label_set(label, "Who is there?");
	}
}

static void
clear(struct kitem *i)
{
	static const char *const b[] = { "Clear", "Cancel", NULL };

	if (win)
		k_alert(win, "Clear the name?", "It is not kept anywhere.", b, cleared, NULL);
}

static void
closed(struct kwin *w)
{
	win = NULL;
	k_close(w);
}

static void
reopen(void)
{
	struct kw *col, *row;

	if (win)
		return;
	win = k_window("Hello", 360, 150);
	win->close = closed;
	col = k_col(12, 20);
	label = k_add(col, k_label("Who is there?", KLARGE | KBOLD), 0);
	k_add(col, k_space(0), 1);
	row = k_add(col, k_row(8, 0), 0);
	name = k_add(row, k_field("Name", NULL, greet, NULL), 1);
	k_button_key(k_add(row, k_button("Greet", greet, NULL), 0), 1);
	k_content(win, col);
	k_focus(name);
}

static struct kitem file[] = {
	{ "Clear", "BackSpace", clear },
	{ "-" },
	{ "Close", "w", .id = KI_CLOSE },
	{0}
};
static struct kitem menus[] = {
	{ "File", .sub = file },
	{ "Edit", .sub = k_editmenu },
	{0}
};

int
main(int argc, char **argv)
{
	struct kapp app = {
		.id = "hello", .name = "Hello", .icon = "application-x-executable",
		.about = "The smallest program on kit", .menus = menus, .reopen = reopen
	};

	return k_run(&app, argc, argv);
}
