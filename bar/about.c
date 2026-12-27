/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <sys/types.h>
#include <sys/sysctl.h>
#include <sys/utsname.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bar.h"
#include "look.h"

#define W 300

struct panel { struct kw w; char title[160], icon[256], name[128], sub[128]; char line[5][2][128]; int n; };

static struct kwin *win;

static void
draw(struct kw *w, cairo_t *cr)
{
	struct panel *p = (struct panel *)w;
	int i, m = look.sheet, y = m + 190;

	look_panel(cr, p->title, m, m, W, w->h - 2 * m, 1);
	k_icon(cr, p->icon, m + (W - 96) / 2, m + 34, 96);
	k_color(cr, KC_TEXT);
	k_text(cr, p->name, m + 16, m + 138, W - 32, KLARGE | KBOLD | KCENTER);
	k_text(cr, p->sub, m + 16, m + 162, W - 32, KSMALL | KCENTER | KDIM);
	for (i = 0; i < p->n; i++, y += 18) {
		k_color(cr, KC_TEXT);
		k_text(cr, p->line[i][0], m + 12, y, 82, KSMALL | KBOLD | KRIGHT);
		k_text(cr, p->line[i][1], m + 100, y, W - 112, KSMALL);
	}
}

static int
event(struct kw *w, struct kev *e)
{
	if (e->type == KDOWN && look_closehit(e->x - look.sheet, e->y - look.sheet)) {
		k_close(win);
		win = NULL;
	}
	return e->type == KDOWN;
}

static struct panel *
panel(int h)
{
	struct panel *p = k_new(sizeof *p);

	if (win)
		k_close(win);
	win = k_layer("about", 2, 0, W + 2 * look.sheet, h + 2 * look.sheet, 0, 0);
	k_input(win, look.sheet, look.sheet, W, h);
	p->w.draw = draw;
	p->w.event = event;
	k_content(win, &p->w);
	return p;
}

void
about_app(const char *name, const char *icon)
{
	struct panel *p = panel(200);

	strlcpy(p->name, name, sizeof p->name);
	snprintf(p->title, sizeof p->title, "About %s", name);
	strlcpy(p->icon, icon, sizeof p->icon);
}

static void
str(const char *name, char *buf, size_t n)
{
	if (sysctlbyname(name, buf, &n, NULL, 0) < 0)
		strcpy(buf, "?");
}

void
about_computer(void)
{
	static const char *const what[] = { "Processor", "Memory", "Kernel", "Name", "Licence" };
	struct panel *p = panel(302);
	unsigned long mem = 0;
	size_t n = sizeof mem;
	struct utsname u;
	char cpu[128];
	char *s;
	int i;

	strcpy(p->icon, "chamesle");
	strcpy(p->name, "Chamesle GNU/Noel");
	strcpy(p->sub, "with the Carbine desktop");
	strcpy(p->title, "About This Computer");
	for (i = 0; i < (int)(sizeof what / sizeof *what); i++)
		strcpy(p->line[i][0], what[i]);
	p->n = (int)(sizeof what / sizeof *what);
	str("hw.model", p->line[0][1], sizeof p->line[0][1]);
	while ((s = strstr(p->line[0][1], "(R)")) || (s = strstr(p->line[0][1], "(TM)")))
		memmove(s, strchr(s, ')') + 1, strlen(strchr(s, ')')));
	if ((s = strstr(p->line[0][1], " CPU @ "))) {	/* the speed first */
		strlcpy(cpu, p->line[0][1], sizeof cpu);
		i = s - p->line[0][1];
		snprintf(p->line[0][1], sizeof p->line[0][1], "%s %.*s", cpu + i + 7, i, cpu);
	}
	sysctlbyname("hw.realmem", &mem, &n, NULL, 0);
	snprintf(p->line[1][1], sizeof p->line[1][1], "%.0f GB", mem / 1073741824.0);
	uname(&u);
	snprintf(p->line[2][1], sizeof p->line[2][1], "%.60s %.60s", u.sysname, u.release);
	strlcpy(p->line[3][1], u.nodename, sizeof p->line[3][1]);
	strcpy(p->line[4][1], "GNU GPL 3 or later, and others");
}
