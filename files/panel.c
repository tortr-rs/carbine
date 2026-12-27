/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* the preview, the information window and Go to Folder */

#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "files.h"

#define TEXTMAX	(64 << 10)
#define ROWS	9

void
size_text(off_t n, char *out, size_t len)
{
	static const char *const unit[] = { "KB", "MB", "GB", "TB" };
	double v = n / 1000.0;
	int i = 0;

	if (n < 1000) {
		snprintf(out, len, "%jd bytes", (intmax_t)n);
		return;
	}
	while (v >= 999.5 && i < 3) {
		v /= 1000;
		i++;
	}
	snprintf(out, len, i && v < 100 ? "%.1f %s" : "%.0f %s", v, unit[i]);
}

void
date_text(time_t t, char *out, size_t len)
{
	time_t now = time(NULL), y = now - 86400;
	struct tm a, b, c;

	localtime_r(&t, &a);
	localtime_r(&now, &b);
	localtime_r(&y, &c);
	if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday)
		strftime(out, len, "Today, %H:%M", &a);
	else if (a.tm_year == c.tm_year && a.tm_yday == c.tm_yday)
		strftime(out, len, "Yesterday, %H:%M", &a);
	else
		strftime(out, len, "%e %b %Y, %H:%M", &a);
}

/* preview */

struct view { struct kw w; cairo_surface_t *pic; char *text, name[NAME_MAX + 1], about[96]; const char *icon; };

static PangoLayout *
paged(const char *text)
{
	PangoLayout *p = k_layout(KMONO);

	pango_layout_set_single_paragraph_mode(p, FALSE);
	pango_layout_set_text(p, text, -1);
	return p;
}

static struct kwin *pv;
static struct fwin *owner;

static void
view_draw(struct kw *w, cairo_t *cr)
{
	struct view *v = (struct view *)w;
	PangoLayout *p;
	double k;
	int pw, ph;

	k_color(cr, KC_BASE);
	cairo_paint(cr);
	if (v->pic) {
		pw = cairo_image_surface_get_width(v->pic);
		ph = cairo_image_surface_get_height(v->pic);
		k = MIN(1, MIN((double)w->w / pw, (double)w->h / ph));
		cairo_translate(cr, (int)(w->w - pw * k) / 2, (int)(w->h - ph * k) / 2);
		cairo_scale(cr, k, k);
		cairo_set_source_surface(cr, v->pic, 0, 0);
		cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
		cairo_paint(cr);
	} else if (v->text) {
		p = paged(v->text);
		k_color(cr, KC_TEXT);
		cairo_move_to(cr, 10, 8);
		pango_cairo_show_layout(cr, p);
		g_object_unref(p);
	} else {
		k_icon(cr, v->icon, (w->w - 128) / 2, w->h / 2 - 110, 128);
		k_color(cr, KC_TEXT);
		k_text(cr, v->name, 10, w->h / 2 + 34, w->w - 20, KBOLD | KCENTER);
		k_text(cr, v->about, 10, w->h / 2 + 56, w->w - 20, KSMALL | KCENTER | KDIM);
	}
}

static void
view_free(struct kw *w)
{
	struct view *v = (struct view *)w;

	if (v->pic)
		cairo_surface_destroy(v->pic);
	g_free(v->text);
}

void
preview_close(struct fwin *w)
{
	if (pv && (w == NULL || w == owner)) {
		k_close(pv);
		pv = NULL;
	}
}

static void closed(struct kwin *w) { preview_close(NULL); }

static int
key(struct kwin *w, struct kev *e)
{
	if (e->sym == XKB_KEY_space || e->sym == XKB_KEY_Escape)
		preview_close(NULL);
	else if (e->sym == XKB_KEY_Up || e->sym == XKB_KEY_Down || e->sym == XKB_KEY_Left ||
	    e->sym == XKB_KEY_Right)
		owner->list->event(owner->list, e);
	else
		return 0;
	return 1;
}

static void
load(struct view *v, const char *path, const struct stat *st)
{
	const char *mime = mime_of(path, st->st_mode, 1);
	char size[32], *buf;
	ssize_t n;
	int fd, tw, th;
	PangoLayout *p;

	v->icon = S_ISDIR(st->st_mode) ? "folder" : mime_icon(mime);
	size_text(st->st_size, size, sizeof size);
	snprintf(v->about, sizeof v->about, S_ISDIR(st->st_mode) ? "%s" : "%s, %s", mime_kind(mime), size);
	if (!S_ISREG(st->st_mode))
		return;
	if (strcmp(mime, "image/png") == 0 || strcmp(mime, "image/jpeg") == 0)
		v->pic = k_picture(path);
	else if (strncmp(mime, "text/", 5) == 0 || strcmp(mime, "application/x-shellscript") == 0) {
		if ((fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC)) < 0)
			return;
		buf = malloc(TEXTMAX);
		if ((n = read(fd, buf, TEXTMAX)) >= 0 && memchr(buf, 0, n) == NULL) {
			v->text = g_utf8_make_valid(buf, n);
			p = paged(v->text);
			pango_layout_get_pixel_size(p, &tw, &th);
			g_object_unref(p);
			v->w.minw = tw + 20;
			v->w.minh = th + 16;
		}
		free(buf);
		close(fd);
	}
}

/* toggle: open or close it; else show what is selected now, if it is open */
void
preview(struct fwin *w, int toggle)
{
	char path[PATH_MAX];
	struct view *v;
	struct stat st;
	int i = win_row(w);

	if (!toggle && (pv == NULL || w != owner))
		return;
	if (toggle && pv) {
		preview_close(NULL);
		return;
	}
	if (i < 0)
		return;
	win_path(w, i, path, sizeof path);
	if (stat(path, &st) < 0)
		return;
	v = k_new(sizeof *v);
	strlcpy(v->name, w->v[i].name, sizeof v->name);
	v->w.draw = view_draw;
	v->w.free = view_free;
	load(v, path, &st);
	if (pv == NULL) {
		pv = k_window(v->name, 640, 480);
		pv->close = closed;
		pv->key = key;
		owner = w;
	} else
		k_title(pv, v->name);
	k_content(pv, v->text ? k_scroll(&v->w) : &v->w);
}

/* information */

struct about { struct kw w; const char *icon; char name[NAME_MAX + 1], val[ROWS][PATH_MAX]; };

static void
about_draw(struct kw *w, cairo_t *cr)
{
	static const char *const what[ROWS] = { "Kind:", "Size:", "Where:", "Created:", "Modified:", "Opened:",
	    "Owner:", "Group:", "Permissions:" };
	struct about *a = (struct about *)w;
	int i, y, h;

	k_color(cr, KC_BG);
	cairo_paint(cr);
	k_icon(cr, a->icon, 14, 12, 48);
	k_color(cr, KC_TEXT);
	k_text(cr, a->name, 72, 27, w->w - 84, KBOLD);
	for (i = 0, y = 76; i < ROWS; i++, y += h + 5) {
		k_textsize(a->val[i], KSMALL | KWRAP, w->w - 108, NULL, &h);
		k_color(cr, KC_DIM);
		k_text(cr, what[i], 10, y, 82, KSMALL | KRIGHT);
		k_color(cr, KC_TEXT);
		k_text(cr, a->val[i], 98, y, w->w - 108, KSMALL | KWRAP);
	}
}

void
info(const char *path)
{
	struct about *a;
	struct kwin *win;
	char title[NAME_MAX + 16], size[32];
	const char *mime, *name = strrchr(path, '/') + 1;
	struct passwd *pw;
	struct group *gr;
	struct stat st;
	DIR *d;
	int i, n = 0;

	if (lstat(path, &st) < 0)
		return;
	a = k_new(sizeof *a);
	mime = mime_of(path, st.st_mode, 1);
	a->icon = S_ISDIR(st.st_mode) ? "folder" : mime_icon(mime);
	strlcpy(a->name, name[0] ? name : "Chamesle", sizeof a->name);
	strlcpy(a->val[0], S_ISLNK(st.st_mode) ? "Link" : mime_kind(mime), sizeof a->val[0]);
	/* a folder is not walked: it could be the whole disk */
	if (S_ISDIR(st.st_mode) && (d = opendir(path))) {
		while (readdir(d))
			n++;
		closedir(d);
		snprintf(a->val[1], sizeof a->val[1], "%d items", n - 2);
	} else {
		size_text(st.st_size, size, sizeof size);
		if (st.st_size < 1000)
			strlcpy(a->val[1], size, sizeof a->val[1]);
		else
			snprintf(a->val[1], sizeof a->val[1], "%s (%jd bytes)", size, (intmax_t)st.st_size);
	}
	snprintf(a->val[2], sizeof a->val[2], "%.*s", (int)MAX(name - path - 1, 1), path);
	date_text(st.st_birthtime, a->val[3], sizeof a->val[3]);
	date_text(st.st_mtime, a->val[4], sizeof a->val[4]);
	date_text(st.st_atime, a->val[5], sizeof a->val[5]);
	pw = getpwuid(st.st_uid);
	gr = getgrgid(st.st_gid);
	snprintf(a->val[6], sizeof a->val[6], "%s", pw ? pw->pw_name : "unknown");
	snprintf(a->val[7], sizeof a->val[7], "%s", gr ? gr->gr_name : "unknown");
	for (i = 0; i < 9; i++)
		a->val[8][i] = st.st_mode & 0400 >> i ? "rwx"[i % 3] : '-';
	snprintf(a->val[8] + 9, sizeof a->val[8] - 9, " (%03o)", st.st_mode & 07777);
	snprintf(title, sizeof title, "%s Info", a->name);
	win = k_window(title, 300, 300);
	a->w.draw = about_draw;
	k_content(win, &a->w);
}

/* go to a folder */

static struct kw *field, *wrong;

static void
done(struct fwin *w)
{
	w->busy = 0;
	k_unsheet(w->win);
	k_focus(w->list);
}

static void cancel(struct kw *b) { done(b->u); }

static void
go(struct kw *b)
{
	struct fwin *w = b->u;
	const char *s = k_field_text(field), *home = getenv("HOME");
	char path[PATH_MAX];
	struct stat st;

	if (s[0] == '~' && (s[1] == '/' || s[1] == 0))
		snprintf(path, sizeof path, "%s%s", home ? home : "", s + 1);
	else if (s[0] == '/')
		strlcpy(path, s, sizeof path);
	else
		snprintf(path, sizeof path, "%s/%s", w->dir, s);
	if (stat(path, &st) < 0 || !S_ISDIR(st.st_mode)) {
		k_label_set(wrong, "There is no such folder.");
		return;
	}
	done(w);
	win_go(w, path, 1);
}

void
goto_ask(struct fwin *w)
{
	struct kw *col = k_col(8, 20), *row = k_row(12, 0), *b;

	k_add(col, k_label("Go to the folder:", 0), 0);
	field = k_add(col, k_field("/usr/local", NULL, go, w), 0);
	wrong = k_add(row, k_label("", KSMALL | KDIM), 1);
	b = k_add(row, k_button("Cancel", cancel, w), 0);
	k_button_key(b, 2);
	k_button_key(k_add(row, k_button("Go", go, w), 0), 1);
	k_add(col, row, 0);
	w->busy = 1;
	k_sheet(w->win, col, 420, 122);
}
