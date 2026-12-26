/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <sys/stat.h>
#include <librsvg/rsvg.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "impl.h"

#ifndef DATADIR
#define DATADIR "/usr/local/share/carbine"
#endif

static double devscale(cairo_t *);

static const uint32_t palette[] = {
	[KC_BG] = 0xf2f2f4, [KC_BASE] = 0xffffff, [KC_SIDE] = 0xe8e9ed, [KC_LINE] = 0xd6d7dc,
	[KC_TEXT] = 0x22242a, [KC_DIM] = 0x7b7e88, [KC_ACCENT] = 0x3b5bff,
	[KC_SEL] = 0x3b5bff, [KC_SELOFF] = 0xd9dbe2, [KC_SELTEXT] = 0xffffff
};

void
k_color(cairo_t *cr, enum kcolor c)
{
	uint32_t v = palette[c];

	cairo_set_source_rgb(cr, (v >> 16) / 255.0, (v >> 8 & 255) / 255.0, (v & 255) / 255.0);
}

void
k_rrect(cairo_t *cr, double x, double y, double w, double h, double r)
{
	r = MIN(r, MIN(w, h) / 2);
	cairo_new_sub_path(cr);
	cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
	cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
	cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
	cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
	cairo_close_path(cr);
}

/* outside the box only, so that what is drawn on it may be translucent */
static void
shadow(cairo_t *cr, double x, double y, double w, double h, double r, double size, double alpha)
{
	double i, t;

	cairo_save(cr);
	cairo_rectangle(cr, x - 2 * size, y - 2 * size, w + 4 * size, h + 4 * size);
	k_rrect(cr, x, y, w, h, r);
	cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
	cairo_clip(cr);
	cairo_set_fill_rule(cr, CAIRO_FILL_RULE_WINDING);
	for (i = size; i > -size / 2; i -= 1) {
		t = (size - i) / (1.5 * size);
		cairo_set_source_rgba(cr, 0.05, 0.06, 0.12, alpha * 2 * t * (1 - t) * 2 / size);
		k_rrect(cr, x - i, y - i + size / 3, w + 2 * i, h + 2 * i, r + MAX(i, 0));
		cairo_fill(cr);
	}
	cairo_restore(cr);
}

/* drawn once for each kind, then its corners are copied and its sides stretched */
void
k_shadow(cairo_t *cr, double x, double y, double w, double h, double r, double size, double alpha)
{
	static struct tile { double r, size, alpha, k; cairo_surface_t *img; struct tile *next; } *tiles;
	struct tile *t;
	double k = devscale(cr), out = ceil(size * 4 / 3) + 1, in = ceil(r + size), c = out + in;
	double sx[] = { 0, c, c + 1 }, sw[] = { c, 1, c };
	double dx[] = { x - out, x + in, x + w - in }, dw[] = { c, w - 2 * in, c };
	double dy[] = { y - out, y + in, y + h - in }, dh[] = { c, h - 2 * in, c };
	cairo_t *tc;
	int i, j;

	if (w < 2 * in || h < 2 * in) {
		shadow(cr, x, y, w, h, r, size, alpha);
		return;
	}
	for (t = tiles; t && (t->r != r || t->size != size || t->alpha != alpha || t->k != k); t = t->next)
		;
	if (t == NULL) {
		t = xmalloc(sizeof *t);
		*t = (struct tile){ r, size, alpha, k, .next = tiles };
		t->img = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (2 * c + 1) * k, (2 * c + 1) * k);
		cairo_surface_set_device_scale(t->img, k, k);
		tc = cairo_create(t->img);
		shadow(tc, out, out, 2 * in + 1, 2 * in + 1, r, size, alpha);
		cairo_destroy(tc);
		tiles = t;
	}
	for (j = 0; j < 3; j++)
		for (i = 0; i < 3; i++) {
			if ((i == 1 && j == 1) || dw[i] <= 0 || dh[j] <= 0)
				continue;
			cairo_save(cr);
			cairo_rectangle(cr, dx[i], dy[j], dw[i], dh[j]);
			cairo_clip(cr);
			cairo_translate(cr, dx[i], dy[j]);
			cairo_scale(cr, dw[i] / sw[i], dh[j] / sw[j]);
			cairo_set_source_surface(cr, t->img, -sx[i], -sx[j]);
			cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
			cairo_paint(cr);
			cairo_restore(cr);
		}
}

/* text */

static PangoContext *
textctx(void)
{
	static PangoContext *ctx;
	cairo_font_options_t *o;

	if (ctx)
		return ctx;
	ctx = pango_font_map_create_context(pango_cairo_font_map_get_default());
	o = cairo_font_options_create();
	cairo_font_options_set_antialias(o, CAIRO_ANTIALIAS_GRAY);
	cairo_font_options_set_hint_style(o, CAIRO_HINT_STYLE_SLIGHT);
	cairo_font_options_set_hint_metrics(o, CAIRO_HINT_METRICS_OFF);
	pango_cairo_context_set_font_options(ctx, o);
	cairo_font_options_destroy(o);
	pango_context_set_round_glyph_positions(ctx, FALSE);
	return ctx;
}

PangoLayout *
k_layout(int style)
{
	PangoLayout *l = pango_layout_new(textctx());
	PangoFontDescription *d;

	d = pango_font_description_from_string(style & KMONO ? "JetBrains Mono,Noto Sans Mono,DejaVu Sans Mono,monospace" :
	    "Geist,Noto Sans,sans-serif");
	pango_font_description_set_absolute_size(d,
	    (style & KSMALL ? 11 : style & KLARGE ? 17 : 13) * PANGO_SCALE);
	pango_font_description_set_weight(d, style & KBOLD ? PANGO_WEIGHT_SEMIBOLD :
	    style & KMEDIUM ? PANGO_WEIGHT_MEDIUM : PANGO_WEIGHT_NORMAL);
	pango_layout_set_font_description(l, d);
	pango_font_description_free(d);
	pango_layout_set_alignment(l, style & KCENTER ? PANGO_ALIGN_CENTER :
	    style & KRIGHT ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT);
	if (style & KWRAP)
		pango_layout_set_wrap(l, PANGO_WRAP_WORD_CHAR);
	else {
		pango_layout_set_single_paragraph_mode(l, TRUE);
		pango_layout_set_ellipsize(l, PANGO_ELLIPSIZE_MIDDLE);
	}
	return l;
}

static void
settext(PangoLayout *l, const char *s)
{
	char *v;

	if (g_utf8_validate(s, -1, NULL)) {
		pango_layout_set_text(l, s, -1);
		return;
	}
	v = g_utf8_make_valid(s, -1);
	pango_layout_set_text(l, v, -1);
	g_free(v);
}

int
k_text(cairo_t *cr, const char *s, int x, int y, int w, int style)
{
	PangoLayout *l = k_layout(style);
	int tw;

	settext(l, s);
	if (w > 0)
		pango_layout_set_width(l, w * PANGO_SCALE);
	if (style & KDIM)
		k_color(cr, KC_DIM);
	cairo_move_to(cr, x, y);
	pango_cairo_show_layout(cr, l);
	pango_layout_get_pixel_size(l, &tw, NULL);
	g_object_unref(l);
	return tw;
}

void
k_textsize(const char *s, int style, int wrap, int *w, int *h)
{
	PangoLayout *l = k_layout(style);

	settext(l, s);
	if (wrap > 0)
		pango_layout_set_width(l, wrap * PANGO_SCALE);
	pango_layout_get_pixel_size(l, w, h);
	g_object_unref(l);
}

/* icons: ours first, then the themes; of the sizes found the best one wins */

struct icon { char *name; int px, sym; cairo_surface_t *img; struct icon *next; };
struct dir { char *path; int size; struct dir *next; };	/* size 0: drawn for any */

static struct dir *dirs, **dirtail = &dirs;

static void
dir_add(const char *path, int size)
{
	struct dir *d;
	struct stat st;

	if (stat(path, &st) < 0 || !S_ISDIR(st.st_mode))
		return;
	d = xmalloc(sizeof *d);
	d->path = xstrdup(path);
	d->size = size;
	*dirtail = d;
	dirtail = &d->next;
}

static void
theme_add(const char *base, const char *theme)
{
	char path[1024], line[1024], sect[256] = "";
	FILE *f;
	int size = 0, scale = 1, any = 0;

	snprintf(path, sizeof path, "%s/icons/%s/index.theme", base, theme);
	if ((f = fopen(path, "r")) == NULL)
		return;
	while (fgets(line, sizeof line, f)) {
		line[strcspn(line, "]\r\n")] = 0;
		if (line[0] == '[') {
			snprintf(path, sizeof path, "%s/icons/%s/%s", base, theme, sect);
			if (size)
				dir_add(path, any ? 0 : size * scale);
			strlcpy(sect, line + 1, sizeof sect);
			size = any = 0;
			scale = 1;
		} else if (strncmp(line, "Size=", 5) == 0)
			size = atoi(line + 5);
		else if (strncmp(line, "Scale=", 6) == 0)
			scale = atoi(line + 6);
		else if (strcmp(line, "Type=Scalable") == 0)
			any = 1;
	}
	snprintf(path, sizeof path, "%s/icons/%s/%s", base, theme, sect);
	if (size)
		dir_add(path, any ? 0 : size * scale);
	fclose(f);
}

static const char *
datadir(void)
{
	const char *d = getenv("CARBINE_DATA");

	return d ? d : DATADIR;
}

static void
dirs_init(void)
{
	const char *xdg = getenv("XDG_DATA_DIRS"), *home = getenv("HOME");
	const char *names[] = { getenv("CARBINE_ICONS"), "hicolor", "elementary", "Papirus", "Adwaita", "AdwaitaLegacy" };
	char buf[1024], path[1024], *p, *d;
	size_t i;

	snprintf(path, sizeof path, "%s/icons", datadir());
	dir_add(path, 0);
	for (i = 0; i < nitems(names); i++) {
		snprintf(buf, sizeof buf, "%s/.local/share:%s", home ? home : "",
		    xdg && *xdg ? xdg : "/usr/local/share:/usr/share");
		for (p = buf; names[i] && (d = strsep(&p, ":")); )
			theme_add(d, names[i]);
	}
	dir_add("/usr/local/share/pixmaps", 48);
}

static cairo_surface_t *
load(const char *path, int px)
{
	cairo_surface_t *in, *out;
	RsvgHandle *h;
	cairo_t *cr;
	double k;
	int w, hh;

	out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px, px);
	cr = cairo_create(out);
	if (strcmp(path + strlen(path) - 4, ".svg") == 0) {
		if ((h = rsvg_handle_new_from_file(path, NULL)) == NULL)
			goto bad;
		rsvg_handle_render_document(h, cr, &(RsvgRectangle){ 0, 0, px, px }, NULL);
		g_object_unref(h);
	} else {
		in = cairo_image_surface_create_from_png(path);
		if (cairo_surface_status(in) != CAIRO_STATUS_SUCCESS) {
			cairo_surface_destroy(in);
			goto bad;
		}
		w = cairo_image_surface_get_width(in);
		hh = cairo_image_surface_get_height(in);
		k = (double)px / MAX(w, hh);
		cairo_scale(cr, k, k);
		cairo_set_source_surface(cr, in, (px / k - w) / 2, (px / k - hh) / 2);
		cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
		cairo_paint(cr);
		cairo_surface_destroy(in);
	}
	cairo_destroy(cr);
	return out;
bad:
	cairo_destroy(cr);
	cairo_surface_destroy(out);
	return NULL;
}

static void
find(const char *name, int px, char *best, size_t n)
{
	static const char *ext[] = { "svg", "png" };
	char path[1024];
	struct dir *d;
	int i, score, top = 0;

	if (dirs == NULL)
		dirs_init();
	for (d = dirs; d; d = d->next) {
		score = d->size == 0 ? 3000 : d->size >= px ? 2000 - d->size : d->size;
		for (i = 0; score > top && i < 2; i++) {
			snprintf(path, sizeof path, "%s/%s.%s", d->path, name, ext[i]);
			if (access(path, R_OK) == 0) {
				strlcpy(best, path, n);
				top = score;
			}
		}
	}
}

static cairo_surface_t *
icon(const char *name, int px, int sym)
{
	static struct icon *cache;
	struct icon *i;
	char path[1024] = "";
	size_t n = strlen(name);

	for (i = cache; i; i = i->next)
		if (i->px == px && i->sym == sym && strcmp(i->name, name) == 0)
			return i->img;
	i = xmalloc(sizeof *i);
	i->name = xstrdup(name);
	i->px = px;
	i->sym = sym;
	if (sym)
		snprintf(path, sizeof path, "%s/symbols/%s.svg", datadir(), name);
	else if (name[0] == '/' && n > 4 &&
	    (strcmp(name + n - 4, ".svg") == 0 || strcmp(name + n - 4, ".png") == 0))
		strlcpy(path, name, sizeof path);
	else if (name[0] && strchr(name, '/') == NULL)
		find(name, px, path, sizeof path);
	if (path[0])
		i->img = load(path, px);
	i->next = cache;
	return (cache = i)->img;
}

cairo_surface_t *
k_iconimg(const char *name, int size, int scale)
{
	cairo_surface_t *s = icon(name, size * scale, 0);

	if (s)
		cairo_surface_set_device_scale(s, scale, scale);
	return s;
}

static double
devscale(cairo_t *cr)
{
	double x = 1, y = 0;

	cairo_user_to_device_distance(cr, &x, &y);
	return MAX(x, 1);
}

void
k_icon(cairo_t *cr, const char *name, double x, double y, double size)
{
	double k = devscale(cr);
	cairo_surface_t *s = icon(name, lround(size * k), 0);

	if (s == NULL && (s = icon("application-x-executable", lround(size * k), 0)) == NULL)
		return;
	cairo_surface_set_device_scale(s, k, k);
	cairo_set_source_surface(cr, s, x, y);
	cairo_paint(cr);
}

void
k_symbol(cairo_t *cr, const char *name, double x, double y, double size)
{
	double k = devscale(cr);
	cairo_surface_t *s = icon(name, lround(size * k), 1);

	if (s == NULL)
		return;
	cairo_surface_set_device_scale(s, k, k);
	cairo_mask_surface(cr, s, x, y);
}
