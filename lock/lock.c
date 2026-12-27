/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * The lock screen.  The compositor starts it while locked and takes the
 * unlock from it alone.
 */

#include <sys/param.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <ctype.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "shell.h"

enum { PANELW = 320, PANELH = 292, SHAKE = 400 };

static struct kw *root, *field, *buttons[3];
static cairo_surface_t *back, *face;
static char name[256], checker[PATH_MAX + 32];
static pid_t checking;
static uint32_t shaken;
static int shake;			/* how far the panel is off */

static int px(void) { return (root->w - PANELW) / 2; }
static int py(void) { return (root->h - PANELH) / 2; }

static void
layout(struct kw *w)
{
	int i, x = px() - 20;

	field->x = px() + 40 + shake;
	field->y = py() + PANELH - 56;
	field->w = PANELW - 80;
	field->h = field->minh;
	for (i = 0; i < 3; i++, x += 124) {
		buttons[i]->x = x;
		buttons[i]->y = py() + PANELH + 28;
		buttons[i]->w = 112;
		buttons[i]->h = buttons[i]->minh;
	}
}

/* The desktop's picture, darkened, as big as the widget. */
static cairo_surface_t *
background(struct kw *of)
{
	int w = of->w * of->win->scale, h = of->h * of->win->scale;
	char path[PATH_MAX + 64];
	const char *files[] = { getenv("CARBINE_BACKGROUND"), k_conf("wallpaper"),
	    "/wallpapers/crete-coast.jpg", "/../../art/wallpaper/crete-coast.jpg" };
	cairo_surface_t *back, *im;
	cairo_pattern_t *g;
	cairo_t *cr;
	double iw, ih, k;
	int i;

	back = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
	cr = cairo_create(back);
	g = cairo_pattern_create_linear(0, 0, 0, h);
	cairo_pattern_add_color_stop_rgb(g, 0, .22, .23, .26);
	cairo_pattern_add_color_stop_rgb(g, 1, .08, .08, .10);
	cairo_set_source(cr, g);
	cairo_paint(cr);
	cairo_pattern_destroy(g);
	for (i = 0; i < 4; i++) {
		if (files[i] == NULL)
			continue;
		snprintf(path, sizeof path, "%s%s", i > 1 ? k_datadir() : "", files[i]);
		if ((im = k_picture_at(path, w, h)) == NULL)
			continue;
		iw = cairo_image_surface_get_width(im);
		ih = cairo_image_surface_get_height(im);
		k = MAX(w / iw, h / ih);
		cairo_save(cr);
		cairo_translate(cr, (w - iw * k) / 2, (h - ih * k) / 2);
		cairo_scale(cr, k, k);
		cairo_set_source_surface(cr, im, 0, 0);
		cairo_paint(cr);
		cairo_restore(cr);
		cairo_surface_destroy(im);
		cairo_set_source_rgba(cr, 0, 0, 0, .45);
		cairo_paint(cr);
		break;
	}
	cairo_destroy(cr);
	cairo_surface_set_device_scale(back, of->win->scale, of->win->scale);
	return back;
}

static void
line(cairo_t *cr, const char *s, int y, const char *font, int w)
{
	PangoLayout *l = pango_cairo_create_layout(cr);
	PangoFontDescription *d = pango_font_description_from_string(font);

	pango_layout_set_font_description(l, d);
	pango_layout_set_width(l, w * PANGO_SCALE);
	pango_layout_set_alignment(l, PANGO_ALIGN_CENTER);
	pango_layout_set_ellipsize(l, PANGO_ELLIPSIZE_END);
	pango_layout_set_text(l, s, -1);
	cairo_move_to(cr, (root->w - w) / 2, y);
	pango_cairo_show_layout(cr, l);
	pango_font_description_free(d);
	g_object_unref(l);
}

static void
draw(struct kw *w, cairo_t *cr)
{
	int x = px() + shake, y = py();
	time_t t = time(NULL);
	char clock[16], date[64];
	double k;
	int fw, fh;

	if (!back || cairo_image_surface_get_width(back) != w->w * w->win->scale ||
	    cairo_image_surface_get_height(back) != w->h * w->win->scale) {
		cairo_surface_destroy(back);
		back = background(w);
	}
	cairo_set_source_surface(cr, back, 0, 0);
	cairo_paint(cr);

	strftime(clock, sizeof clock, k_confnum("clock.24h", 1, 0, 1) ? "%H:%M" : "%l:%M",
	    localtime(&t));
	strftime(date, sizeof date, "%A %e %B", localtime(&t));
	cairo_set_source_rgb(cr, 1, 1, 1);
	line(cr, clock, w->h / 14, "Go,Geist,sans-serif 56", w->w);
	line(cr, date, w->h / 14 + 84, "Go,Geist,sans-serif 14", w->w);

	k_shadow(cr, x, y, PANELW, PANELH, 10, 30, .5);
	k_rrect(cr, x, y, PANELW, PANELH, 10);
	k_color(cr, KC_BG);
	cairo_fill(cr);
	k_icon(cr, "chamesle", x + PANELW / 2 - 24, y + 18, 48);
	if (face) {
		fw = cairo_image_surface_get_width(face);
		fh = cairo_image_surface_get_height(face);
		k = 96.0 / MIN(fw, fh);		/* fill the square */
		cairo_save(cr);
		k_rrect(cr, x + PANELW / 2 - 48, y + 80, 96, 96, 6);
		cairo_clip(cr);
		cairo_translate(cr, x + PANELW / 2 - fw * k / 2, y + 128 - fh * k / 2);
		cairo_scale(cr, k, k);
		cairo_set_source_surface(cr, face, 0, 0);
		cairo_paint(cr);
		cairo_restore(cr);
	} else
		k_icon(cr, "user-identity", x + PANELW / 2 - 48, y + 80, 96);
	cairo_save(cr);
	cairo_translate(cr, shake, 0);
	k_color(cr, KC_TEXT);
	line(cr, name, y + 196, "Go,Geist,sans-serif Bold 12", PANELW - 32);
	cairo_restore(cr);
}

static void
panel_dirty(void)
{
	layout(root);
	k_dirtyrect(root, px() - 60, py() - 40, PANELW + 120, PANELH + 90);
}

static int
shaking(void *u)
{
	double t = (double)(k_now() - shaken) / SHAKE;

	shake = t < 1 ? lround(sin(t * 6 * M_PI) * 14 * (1 - t)) : 0;
	panel_dirty();
	return t < 1;
}

static void
wrong(void)
{
	k_field_set(field, "");
	k_off(field, 0);
	k_focus(field);
	shaken = k_now();
	k_timer(15, shaking, NULL);
}

static int
answered(void *u)
{
	int st;
	pid_t pid = waitpid(checking, &st, WNOHANG);

	if (pid == 0)
		return 1;
	checking = 0;
	if (pid > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0) {
		sh_unlock();
		k_quit();
	} else
		wrong();
	return 0;
}

/* The password goes down a pipe: it is in no argument and no environment. */
static void
submit(struct kw *w)
{
	extern char **environ;
	char *argv[] = { "carbine-check", NULL };
	const char *pass = k_field_text(field);
	posix_spawn_file_actions_t a;
	int p[2], e;

	if (checking || !*pass)
		return;
	if (pipe2(p, O_CLOEXEC) < 0) {
		wrong();
		return;
	}
	posix_spawn_file_actions_init(&a);
	posix_spawn_file_actions_adddup2(&a, p[0], 0);
	e = posix_spawn(&checking, checker, &a, NULL, argv, environ);
	posix_spawn_file_actions_destroy(&a);
	close(p[0]);
	if (e == 0) {	/* shorter than the pipe: cannot block */
		write(p[1], pass, strlen(pass));
		write(p[1], "\n", 1);
		k_off(field, 1);
		k_timer(50, answered, NULL);
	} else {
		checking = 0;
		wrong();
	}
	close(p[1]);
}

/* As the bar does it. */
static void
power(struct kw *w)
{
	const char *cmd = getenv("CARBINE_SHUTDOWN"), *what = w->u;

	k_focus(field);		/* the button took it */
	if (getenv("SWC_HEADLESS")) {	/* a test on somebody's running computer */
		fprintf(stderr, "carbine-lock: would %s\n", what);
		return;
	}
	if (strcmp(what, "sleep") == 0)
		k_spawn((char *[]){ "/usr/sbin/acpiconf", "-s", "3", NULL });
	else
		k_spawn((char *[]){ (char *)(cmd ? cmd : "/sbin/shutdown"),
		    strcmp(what, "restart") ? "-p" : "-r", "now", NULL });
}

/* installed, or next to us as built */
static void
find_checker(void)
{
	int mib[] = { CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1 };
	char here[PATH_MAX];
	size_t n = sizeof here;

	if (sysctl(mib, 4, here, &n, NULL, 0) != 0 || !strrchr(here, '/'))
		return;
	*strrchr(here, '/') = '\0';
	snprintf(checker, sizeof checker, "%s/../libexec/carbine-check", here);
	if (access(checker, X_OK) != 0)
		snprintf(checker, sizeof checker, "%s/carbine-check", here);
}

static void
who(void)
{
	struct passwd *pw = getpwuid(getuid());
	const char *home = getenv("HOME");
	char path[PATH_MAX], rest[256], *amp;

	if (pw) {
		snprintf(name, sizeof name, "%.*s", (int)strcspn(pw->pw_gecos, ","),
		    pw->pw_gecos);
		/* "&" stands for the login name, capitalised */
		if ((amp = strchr(name, '&'))) {
			snprintf(rest, sizeof rest, "%s", amp + 1);
			snprintf(amp, name + sizeof name - amp, "%c%s%s",
			    toupper((unsigned char)*pw->pw_name), pw->pw_name + 1, rest);
		}
		if (!*name)
			snprintf(name, sizeof name, "%s", pw->pw_name);
		if (!home)
			home = pw->pw_dir;
	}
	snprintf(path, sizeof path, "%s/.face", home ? home : "");
	face = k_picture(path);
}

static int
tick(void *u)
{
	k_dirtyrect(root, 0, root->h / 14, root->w, 120);
	return 1;
}

/* The other screens have the picture only; the one with the password covers
 * what is on its own. */
static struct over {
	char	name[32];
	struct kwin *win;
	struct over *next;
} *overs;

static void
draw_over(struct kw *w, cairo_t *cr)
{
	cairo_surface_t *s = background(w);

	cairo_set_source_surface(cr, s, 0, 0);
	cairo_paint(cr);
	cairo_surface_destroy(s);
}

static void
cover(void)
{
	struct kscreen *s;
	struct over *o, **p;
	struct kw *w;

	for (p = &overs; (o = *p); ) {
		for (s = k_screens; s && strcmp(s->name, o->name) != 0; s = s->next)
			;
		if (s) {
			p = &o->next;
			continue;
		}
		*p = o->next;		/* kit closes the window */
		free(o);
	}
	for (s = k_screens; s; s = s->next) {
		for (o = overs; o && strcmp(s->name, o->name) != 0; o = o->next)
			;
		if (o || !*s->name)
			continue;
		if ((o = calloc(1, sizeof *o)) == NULL)
			return;
		snprintf(o->name, sizeof o->name, "%s", s->name);
		o->win = k_layer_on(s, "lock", 2, 1 | 2 | 4 | 8, 0, 0, -1, 0);
		w = k_new(sizeof *w);
		w->draw = draw_over;
		k_content(o->win, w);
		o->next = overs;
		overs = o;
	}
}

static void changed(void) {}

static void
reloaded(void)
{
	struct over *o;

	cairo_surface_destroy(back);
	back = NULL;
	k_dirty(root);
	for (o = overs; o; o = o->next)
		k_dirty(o->win->root);
}
static void chosen(struct kitem *i) {}

int
main(void)
{
	static const char *const label[] = { "Restart", "Shut Down", "Sleep" };
	static char *const what[] = { "restart", "shut down", "sleep" };
	struct kwin *win;
	int i;

	k_init("carbine-lock");
	signal(SIGCHLD, SIG_DFL);	/* we want the checker's answer */
	sh_reloaded = reloaded;
	if (!sh_init(changed, chosen))
		return 1;
	find_checker();
	who();
	root = k_new(sizeof *root);
	root->draw = draw;
	root->layout = layout;
	field = k_add(root, k_field("Password", NULL, submit, NULL), 0);
	k_field_secret(field);
	for (i = 0; i < 3; i++)
		buttons[i] = k_add(root, k_button(label[i], power, what[i]), 0);
	win = k_layer("lock", 3, 1 | 2 | 4 | 8, 0, 0, -1, 1);
	k_content(win, root);
	k_focus(field);
	k_screenschanged = cover;
	cover();
	k_timer(1000, tick, NULL);
	return k_loop();
}
