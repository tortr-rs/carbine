/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <sys/types.h>
#include <sys/sysctl.h>
#include <sys/utsname.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bar.h"

#define W 340
#define M 40			/* the shadow */

struct panel { struct kw w; char icon[256], name[128], sub[128]; char line[4][2][128]; int n; };

static struct kwin *win;

static void
draw(struct kw *w, cairo_t *cr)
{
	struct panel *p = (struct panel *)w;
	int i, y = M + 176;

	k_shadow(cr, M, M, W, w->h - 2 * M, 14, 36, 0.36);
	k_color(cr, KC_BG);
	k_rrect(cr, M, M, W, w->h - 2 * M, 14);
	cairo_fill(cr);
	cairo_set_source_rgba(cr, 0, 0, 0.05, 0.16);
	cairo_set_line_width(cr, 1);
	k_rrect(cr, M + 0.5, M + 0.5, W - 1, w->h - 2 * M - 1, 13.5);
	cairo_stroke(cr);
	cairo_set_source_rgb(cr, 1, 0.2, 0.2);
	cairo_arc(cr, M + 18, M + 18, 6, 0, 7);
	cairo_fill(cr);
	k_icon(cr, p->icon, M + (W - 84) / 2, M + 30, 84);
	k_color(cr, KC_TEXT);
	k_text(cr, p->name, M + 16, M + 124, W - 32, KLARGE | KBOLD | KCENTER);
	k_text(cr, p->sub, M + 16, M + 149, W - 32, KSMALL | KCENTER | KDIM);
	for (i = 0; i < p->n; i++, y += 21) {
		k_color(cr, KC_TEXT);
		k_text(cr, p->line[i][0], M + 16, y, 86, KSMALL | KBOLD | KRIGHT);
		k_color(cr, KC_TEXT);
		k_text(cr, p->line[i][1], M + 112, y, W - 128, KSMALL);
	}
}

static int
event(struct kw *w, struct kev *e)
{
	if (e->type == KDOWN && e->x < M + 32 && e->y < M + 32) {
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
	win = k_layer("about", 2, 0, W + 2 * M, h + 2 * M, 0, 0);
	k_input(win, M, M, W, h);
	p->w.draw = draw;
	p->w.event = event;
	k_content(win, &p->w);
	return p;
}

void
about_app(const char *name, const char *icon)
{
	struct panel *p = panel(186);

	strlcpy(p->name, name, sizeof p->name);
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
	static const char *const what[] = { "Processor", "Memory", "Kernel", "Name" };
	struct panel *p = panel(278);
	unsigned long mem = 0;
	size_t n = sizeof mem;
	struct utsname u;
	char *s;
	int i;

	strcpy(p->icon, "chamesle");
	strcpy(p->name, "Chamesle");
	strcpy(p->sub, "with the Carbine desktop");
	for (i = 0; i < 4; i++)
		strcpy(p->line[i][0], what[i]);
	p->n = 4;
	str("hw.model", p->line[0][1], sizeof p->line[0][1]);
	while ((s = strstr(p->line[0][1], "(R)")) || (s = strstr(p->line[0][1], "(TM)")))
		memmove(s, strchr(s, ')') + 1, strlen(strchr(s, ')')));
	sysctlbyname("hw.realmem", &mem, &n, NULL, 0);
	snprintf(p->line[1][1], sizeof p->line[1][1], "%.0f GB", mem / 1073741824.0);
	uname(&u);
	snprintf(p->line[2][1], sizeof p->line[2][1], "%.60s %.60s", u.sysname, u.release);
	strlcpy(p->line[3][1], u.nodename, sizeof p->line[3][1]);
}
