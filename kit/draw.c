/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <sys/types.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <librsvg/rsvg.h>
#include <setjmp.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <jpeglib.h>

#include "impl.h"
#include "look.h"

#ifndef DATADIR
#define DATADIR "/usr/local/share/carbine"
#endif

static double devscale(cairo_t *);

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

	look_type(l, style);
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

/* icons: the first theme that has it, there the size that fits best */

struct icon { char *name; int px, sym; cairo_surface_t *img; struct icon *next; };
struct dir { char *path; int size, theme; struct dir *next; };	/* size 0: drawn for any */

static struct dir *dirs, **dirtail = &dirs;
static int theme;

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
	d->theme = theme;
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

/* installed, or run from the tree: out/carbine-bar, out/kit/demo */
const char *
k_datadir(void)
{
	static char dir[PATH_MAX + 32];
	int mib[] = { CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1 };
	char prog[PATH_MAX], *env = getenv("CARBINE_DATA"), *s;
	size_t n = sizeof prog;

	if (env)
		return env;
	if (dir[0])
		return dir;
	if (sysctl(mib, 4, prog, &n, NULL, 0) == 0 && (s = strstr(prog, "/out/"))) {
		snprintf(dir, sizeof dir, "%.*s/kit/share", (int)(s - prog), prog);
		if (access(dir, R_OK) == 0)
			return dir;
	}
	return strcpy(dir, DATADIR);
}

const char *
k_program(const char *dir, const char *name)
{
	static char path[PATH_MAX + 96];
	int mib[] = { CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1 };
	char self[PATH_MAX], *s;
	size_t n = sizeof self;
	int i;

	if (sysctl(mib, 4, self, &n, NULL, 0) != 0 || (s = strrchr(self, '/')) == NULL)
		return name;
	*s = '\0';
	for (i = 0; i < 3; i++) {
		if (i < 2)
			snprintf(path, sizeof path, "%s/%s%s", self, i ? "../bin/" : "", name);
		else
			snprintf(path, sizeof path, "%s/../%s/%s", self, dir, name);
		if (access(path, X_OK) == 0)
			return path;
	}
	return name;
}

struct jerr {
	struct jpeg_error_mgr m;
	jmp_buf	env;
};

static void
jpeg_failed(j_common_ptr c)
{
	longjmp(((struct jerr *)c->err)->env, 1);
}

static void
jpeg_quiet(j_common_ptr c)
{
}

static cairo_surface_t *
jpeg(FILE *f, int w, int h)
{
	struct jpeg_decompress_struct c;
	struct jerr e;
	cairo_surface_t *volatile s = NULL;
	JSAMPROW row;

	c.err = jpeg_std_error(&e.m);
	e.m.error_exit = jpeg_failed;
	e.m.output_message = jpeg_quiet;
	if (setjmp(e.env)) {
		jpeg_destroy_decompress(&c);
		cairo_surface_destroy(s);
		return NULL;
	}
	jpeg_create_decompress(&c);
	jpeg_stdio_src(&c, f);
	jpeg_read_header(&c, TRUE);
	c.out_color_space = JCS_EXT_BGRX;	/* cairo's RGB24 */
	if (w > 0 && h > 0)	/* the decoder halves cheaply, up to three times */
		while (c.scale_denom < 8 && c.image_width / (2 * c.scale_denom) >= (unsigned)w &&
		    c.image_height / (2 * c.scale_denom) >= (unsigned)h)
			c.scale_denom *= 2;
	jpeg_start_decompress(&c);
	s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, c.output_width, c.output_height);
	if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS)
		longjmp(e.env, 1);
	while (c.output_scanline < c.output_height) {
		row = cairo_image_surface_get_data(s) +
		    (size_t)c.output_scanline * cairo_image_surface_get_stride(s);
		jpeg_read_scanlines(&c, &row, 1);
	}
	jpeg_finish_decompress(&c);
	jpeg_destroy_decompress(&c);
	cairo_surface_mark_dirty(s);
	return s;
}

/* A PNG or a JPEG, by what is in it; NULL if it is neither. */
cairo_surface_t *
k_picture_at(const char *file, int w, int h)
{
	cairo_surface_t *s = NULL;
	struct stat st;
	RsvgHandle *svg;
	cairo_t *cr;
	FILE *f;
	int c;

	/* a pipe or a device would never end */
	if (stat(file, &st) != 0 || !S_ISREG(st.st_mode) || (f = fopen(file, "rb")) == NULL)
		return NULL;
	c = getc(f);
	rewind(f);
	if (c == 0xff)
		s = jpeg(f, w, h);
	fclose(f);
	if (c == '<' && w > 0 && (svg = rsvg_handle_new_from_file(file, NULL))) {
		/* it says itself, with preserveAspectRatio, how it fills them */
		s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
		cr = cairo_create(s);
		rsvg_handle_render_document(svg, cr, &(RsvgRectangle){ 0, 0, w, h }, NULL);
		cairo_destroy(cr);
		g_object_unref(svg);
	}
	if (c == 0xff || s)
		return s;
	s = cairo_image_surface_create_from_png(file);
	if (cairo_surface_status(s) == CAIRO_STATUS_SUCCESS)
		return s;
	cairo_surface_destroy(s);
	return NULL;
}

cairo_surface_t *k_picture(const char *file) { return k_picture_at(file, 0, 0); }

static void
dirs_init(void)
{
	const char *xdg = getenv("XDG_DATA_DIRS"), *home = getenv("HOME");
	const char *names[] = { getenv("CARBINE_ICONS"), "Taupi", "crystal-remix", "oxygen", "Carbine", "hicolor", "elementary", "Papirus", "Adwaita", "AdwaitaLegacy" };
	char buf[2048], path[1024], *p, *d;
	size_t i;

	snprintf(path, sizeof path, "%s/icons", k_datadir());
	dir_add(path, 0);
	for (i = 0; i < nitems(names); i++) {
		theme++;
		/* the last one is there when run from the tree */
		snprintf(buf, sizeof buf, "%s/.local/share:%s:%s/../../art", home ? home : "",
		    xdg && *xdg ? xdg : "/usr/local/share:/usr/share", k_datadir());
		for (p = buf; names[i] && (d = strsep(&p, ":")); )
			theme_add(d, names[i]);
	}
	theme++;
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
	int i, score, top = 0, in = 0;

	if (dirs == NULL)
		dirs_init();
	for (d = dirs; d && (top == 0 || d->theme == in); d = d->next) {
		score = d->size == px ? 4000 : d->size == 0 ? 3000 : d->size > px ? 2000 - d->size : d->size;
		for (i = 0; score > top && i < 2; i++) {
			snprintf(path, sizeof path, "%s/%s.%s", d->path, name, ext[i]);
			if (access(path, R_OK) == 0) {
				strlcpy(best, path, n);
				top = score;
				in = d->theme;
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
		snprintf(path, sizeof path, "%s/symbols/%s.svg", k_datadir(), name);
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

int
k_iconpath(const char *name, int size, char *path, size_t n)
{
	path[0] = 0;
	find(name, size, path, n);
	return path[0] != 0;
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
