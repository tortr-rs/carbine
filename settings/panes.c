/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * The panes.  What the tests must not really run has a name in the
 * environment: CARBINE_TERMINAL, CARBINE_MIXER, CARBINE_BACKLIGHT,
 * CARBINE_SNDSTAT.
 */

#include <sys/param.h>
#include <sys/socket.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/utsname.h>
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <ifaddrs.h>
#include <limits.h>
#include <math.h>
#include <net/if.h>
#include <net/if_media.h>
#include <netinet/in.h>
#include <pwd.h>
#include <sys/ioctl.h>
#include <sys/sockio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "settings.h"

#undef nitems
#define nitems(a)	(int)(sizeof(a) / sizeof((a)[0]))

static const char *
tool(const char *env, const char *def)
{
	const char *s = getenv(env);

	return s ? s : def;
}

static const char *
home(const char *sub)
{
	static char path[PATH_MAX];
	const char *h = getenv("HOME");

	snprintf(path, sizeof path, "%s/%s", h ? h : "", sub);
	return path;
}

static struct kw *
pane(void)
{
	return k_col(10, 20);
}

/* Desktop */

static int filling;	/* a list is told what is chosen already */

#define NPIC	64
static struct { char path[PATH_MAX], name[64]; cairo_surface_t *thumb; } pics[NPIC];
static int npics;

static cairo_surface_t *
thumbnail(const char *path)
{
	enum { W = 160, H = 100 };
	cairo_surface_t *im = k_picture_at(path, W, H), *s;
	cairo_t *cr;
	double iw, ih, k;

	if (!im)
		return NULL;
	iw = cairo_image_surface_get_width(im);
	ih = cairo_image_surface_get_height(im);
	k = MAX(W / iw, H / ih);
	s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H);
	cr = cairo_create(s);
	cairo_translate(cr, (W - iw * k) / 2, (H - ih * k) / 2);
	cairo_scale(cr, k, k);
	cairo_set_source_surface(cr, im, 0, 0);
	cairo_paint(cr);
	cairo_destroy(cr);
	cairo_surface_destroy(im);
	return s;
}

static void
picture_add(const char *path)
{
	const char *s = strrchr(path, '/');
	int i;

	for (i = 0; i < npics; i++)
		if (strcmp(pics[i].path, path) == 0)
			return;
	if (npics == NPIC || !(pics[npics].thumb = thumbnail(path)))
		return;
	snprintf(pics[npics].path, sizeof pics->path, "%s", path);
	snprintf(pics[npics].name, sizeof pics->name, "%s", s ? s + 1 : path);
	if ((s = strrchr(pics[npics].name, '.')))
		pics[npics].name[s - pics[npics].name] = 0;
	for (i = 0; pics[npics].name[i]; i++)
		if (pics[npics].name[i] == '-')
			pics[npics].name[i] = ' ';
	pics[npics].name[0] = toupper((unsigned char)pics[npics].name[0]);
	npics++;
}

static int
is_picture(const struct dirent *d)
{
	const char *s = strrchr(d->d_name, '.');

	return s && (!strcasecmp(s, ".png") || !strcasecmp(s, ".jpg") || !strcasecmp(s, ".jpeg"));
}

/* ours: installed, or else in the tree */
static void
pictures(void)
{
	static const char *const dirs[] = { "wallpapers", "../../art/wallpaper" };
	char dir[PATH_MAX], path[PATH_MAX + 256];
	struct dirent **v;
	int i, j, n;

	for (i = 0; i < nitems(dirs) && !npics; i++) {
		snprintf(dir, sizeof dir, "%s/%s", k_datadir(), dirs[i]);
		if ((n = scandir(dir, &v, is_picture, alphasort)) < 0)
			continue;
		for (j = 0; j < n; j++) {
			snprintf(path, sizeof path, "%s/%s", dir, v[j]->d_name);
			picture_add(path);
			free(v[j]);
		}
		free(v);
	}
}

static void
pic_cell(struct kw *w, int row, int col, struct kcell *c)
{
	snprintf(c->text, sizeof c->text, "%s", pics[row].name);
	c->image = pics[row].thumb;
}

static void
pic_select(struct kw *w)
{
	int i = k_list_next(w, -1);

	if (i >= 0 && !filling)
		set("wallpaper", pics[i].path);
}

static const struct klist pic_ops = { .cell = pic_cell, .select = pic_select };

static void
pic_chosen(const char *path, void *u)
{
	cairo_surface_t *s;

	if (!path)
		return;
	if (!(s = k_picture_at(path, 64, 64))) {
		tell("That is no picture", "Choose a PNG or a JPEG.");
		return;
	}
	cairo_surface_destroy(s);
	set("wallpaper", path);
	reshow();
}

static void pic_choose(struct kw *w) { k_askfile(win, 0, home("Pictures"), pic_chosen, NULL); }

struct kw *
desktop_pane(void)
{
	struct kw *col = k_col(10, 12), *list, *row = k_row(8, 0);
	const char *now = k_conf("wallpaper");
	int i;

	pictures();
	if (now)
		picture_add(now);
	list = k_list(&pic_ops, KGRID, NULL);
	k_list_view(list, KGRID, 120);
	k_add(col, k_scroll(list), 1);
	k_add(row, k_space(0), 1);
	k_add(row, button("Choose…", pic_choose, NULL), 0);
	k_add(col, row, 0);
	k_list_rows(list, npics);
	filling = 1;
	for (i = 0; now && i < npics; i++)
		if (strcmp(pics[i].path, now) == 0)
			k_list_go(list, i);
	filling = 0;
	return col;
}

/* Dock */

static struct kw *bigger;

static void dock_size(struct kw *w) { setnum("dock.size", k_value(w)); }
static void dock_big(struct kw *w) { setnum("dock.big", k_value(w)); }
static void dock_hide(struct kw *w) { setnum("dock.hide", k_checked(w)); }

static void
dock_magnify(struct kw *w)
{
	k_off(bigger, !k_checked(w));
	setnum("dock.magnify", k_checked(w));
}

struct kw *
dock_pane(void)
{
	struct kw *col = pane();
	int on = k_confnum("dock.magnify", 1, 0, 1);

	k_add(col, labelled("Size:", k_slider(32, 96, k_confnum("dock.size", 54, 32, 96), dock_size, NULL)), 0);
	k_add(col, labelled("", k_check("Magnification", on, dock_magnify, NULL)), 0);
	bigger = k_slider(64, 160, k_confnum("dock.big", 108, 64, 160), dock_big, NULL);
	k_off(bigger, !on);
	k_add(col, labelled("Magnified size:", bigger), 0);
	k_add(col, labelled("", k_check("Automatically hide and show the Dock",
	    k_confnum("dock.hide", 0, 0, 1), dock_hide, NULL)), 0);
	return col;
}

/* Displays */

static void
brightness(struct kw *w)
{
	char n[8];

	snprintf(n, sizeof n, "%d", k_value(w));
	capture((char *[]){ (char *)tool("CARBINE_BACKLIGHT", "/usr/bin/backlight"), n, NULL }, NULL, 0);
}

struct kw *
displays_pane(void)
{
	struct kw *col = pane();
	char s[64];
	int w, h;

	if (k_resolution(win, &w, &h))
		snprintf(s, sizeof s, "%d × %d", w, h);
	else
		strcpy(s, "Unknown");
	k_add(col, labelled("Resolution:", k_label(s, 0)), 0);
	if (capture((char *[]){ (char *)tool("CARBINE_BACKLIGHT", "/usr/bin/backlight"), "-q", NULL }, s, sizeof s))
		k_add(col, labelled("Brightness:", k_slider(5, 100, atoi(s), brightness, NULL)), 0);
	return col;
}

/* Keyboard and touchpad */

static struct { char code[24], name[64]; } *layouts;
static int nlayouts;

static void
layouts_load(void)
{
	const char *root = getenv("XKB_CONFIG_ROOT");
	const char *files[] = { root, DATADIR "/../X11/xkb", "/usr/local/share/X11/xkb" };
	static const char *const few[][2] = { { "us", "English (US)" }, { "fr", "French" }, { "ara", "Arabic" },
	    { "gb", "English (UK)" }, { "de", "German" }, { "es", "Spanish" } };
	char path[PATH_MAX], line[256], code[24], name[64];
	FILE *f = NULL;
	int i, in = 0;

	if (nlayouts)
		return;
	for (i = 0; i < nitems(files) && !f; i++)
		if (files[i]) {
			snprintf(path, sizeof path, "%s/rules/evdev.lst", files[i]);
			f = fopen(path, "r");
		}
	while (f && fgets(line, sizeof line, f)) {
		if (line[0] == '!') {
			in = strncmp(line, "! layout", 8) == 0;
			continue;
		}
		if (!in || sscanf(line, " %23s %63[^\n]", code, name) != 2 || strcmp(code, "custom") == 0)
			continue;
		if (!(layouts = realloc(layouts, (nlayouts + 1) * sizeof *layouts)))
			abort();
		strcpy(layouts[nlayouts].code, code);
		strcpy(layouts[nlayouts++].name, name);
	}
	if (f)
		fclose(f);
	if (nlayouts)
		return;
	if (!(layouts = calloc(nitems(few), sizeof *layouts)))
		abort();
	for (; nlayouts < nitems(few); nlayouts++) {
		strcpy(layouts[nlayouts].code, few[nlayouts][0]);
		strcpy(layouts[nlayouts].name, few[nlayouts][1]);
	}
}

static void
layout_cell(struct kw *w, int row, int col, struct kcell *c)
{
	snprintf(c->text, sizeof c->text, "%s", col ? layouts[row].code : layouts[row].name);
}

static void
layout_select(struct kw *w)
{
	int i = k_list_next(w, -1);

	if (i >= 0 && !filling) {
		k_confset("kbd.variant", NULL);	/* it is the old layout's */
		set("kbd.layout", layouts[i].code);
	}
}

static const struct kcol layout_cols[] = { { "Layout" }, { "", 44, KDIM }, {0} };
static const struct klist layout_ops = { .cols = layout_cols, .cell = layout_cell, .select = layout_select };

static void key_rate(struct kw *w) { setnum("kbd.rate", k_value(w)); }
static void key_delay(struct kw *w) { setnum("kbd.delay", k_value(w)); }
static void tap(struct kw *w) { setnum("touch.tap", k_checked(w)); }
static void natural(struct kw *w) { setnum("touch.natural", k_checked(w)); }
static void speed(struct kw *w) { setnum("pointer.speed", k_value(w)); }

static void
control(struct kw *col, const char *label, struct kw *w)
{
	k_add(col, k_label(label, 0), 0);
	k_add(col, w, 0);
}

struct kw *
keyboard_pane(void)
{
	struct kw *row = k_row(20, 16), *col = k_col(5, 0), *list, *field;
	const char *now = k_conf("kbd.layout"), *env = getenv("XKB_DEFAULT_LAYOUT");
	int i;

	layouts_load();
	if (!now)
		now = env && *env ? env : "us";
	list = k_list(&layout_ops, KLIST, NULL);
	k_add(row, k_scroll(list), 1);
	control(col, "Key repeat rate", k_slider(5, 60, k_confnum("kbd.rate", 40, 5, 60), key_rate, NULL));
	control(col, "Delay until repeat (ms)", k_slider(150, 1000, k_confnum("kbd.delay", 500, 150, 1000), key_delay, NULL));
	field = k_field("Type here to try it", NULL, NULL, NULL);
	k_add(col, field, 0);
	k_add(col, k_space(8), 0);
	k_add(col, k_label("Touchpad and mouse", KBOLD), 0);
	k_add(col, k_check("Tap to click", k_confnum("touch.tap", 1, 0, 1), tap, NULL), 0);
	k_add(col, k_check("Natural scrolling", k_confnum("touch.natural", 1, 0, 1), natural, NULL), 0);
	control(col, "Pointer speed", k_slider(-100, 100, k_confnum("pointer.speed", 0, -100, 100), speed, NULL));
	k_add(row, col, 0);
	k_list_rows(list, nlayouts);
	filling = 1;
	for (i = 0; i < nlayouts; i++)
		if (strlen(layouts[i].code) == strcspn(now, ",") &&
		    strncmp(layouts[i].code, now, strlen(layouts[i].code)) == 0)
			k_list_go(list, i);
	filling = 0;
	return row;
}

/* Sound */

static struct kw *volume, *muted, *output;
static int units[16], nunits;

static int
mixer(const char *what, char *out, size_t n)
{
	const char *m = tool("CARBINE_MIXER", "/usr/sbin/mixer");

	if (out)
		return capture((char *[]){ (char *)m, "-o", (char *)what, NULL }, out, n);
	return capture((char *[]){ (char *)m, (char *)what, NULL }, NULL, 0);
}

static void
volume_set(struct kw *w)
{
	char s[32];

	snprintf(s, sizeof s, "vol.volume=%.2f", k_value(w) / 100.0);
	mixer(s, NULL, 0);
}

static void mute_set(struct kw *w) { mixer(k_checked(w) ? "vol.mute=on" : "vol.mute=off", NULL, 0); }

/* that is root's to change */
static void
output_set(struct kw *w)
{
	char s[40];

	snprintf(s, sizeof s, "hw.snd.default_unit=%d", units[k_chosen(w)]);
	terminal((char *[]){ "doas", "sysctl", s, NULL });
}

static void
sound_read(void)
{
	char s[128], *p;
	int unit = 0, i;
	size_t n = sizeof unit;

	if (mixer("vol.volume", s, sizeof s) && (p = strchr(s, '=')))
		k_slider_set(volume, lround(atof(p + 1) * 100));
	if (mixer("vol.mute", s, sizeof s) && (p = strchr(s, '=')))
		k_check_set(muted, strncmp(p + 1, "on", 2) == 0);
	if (output && sysctlbyname("hw.snd.default_unit", &unit, &n, NULL, 0) == 0)
		for (i = 0; i < nunits; i++)
			if (units[i] == unit)
				k_choose(output, i);
}

struct kw *
sound_pane(void)
{
	struct kw *col = pane();
	static char names[nitems(units)][96];
	const char *items[nitems(units) + 1];
	char line[256], *a, *b;
	FILE *f;
	int unit;

	output = NULL;
	nunits = 0;
	if (!mixer("vol.volume", line, sizeof line)) {
		k_add(col, k_label("There is no mixer: no sound device was found.", 0), 0);
		return col;
	}
	volume = k_slider(0, 100, 0, volume_set, NULL);
	k_add(col, labelled("Volume:", volume), 0);
	muted = k_check("Mute", 0, mute_set, NULL);
	k_add(col, labelled("", muted), 0);
	if ((f = fopen(tool("CARBINE_SNDSTAT", "/dev/sndstat"), "r"))) {
		while (nunits < nitems(units) && fgets(line, sizeof line, f))
			if (sscanf(line, "pcm%d:", &unit) == 1 && (a = strchr(line, '<')) &&
			    (b = strrchr(line, '>')) && b > a && strstr(b, "play")) {
				*b = 0;
				units[nunits] = unit;
				snprintf(names[nunits], sizeof *names, "%s", a + 1);
				items[nunits] = names[nunits];
				nunits++;
			}
		fclose(f);
	}
	if (nunits) {
		items[nunits] = NULL;
		output = k_popupbutton(items, 0, output_set, NULL);
		k_add(col, labelled("Output device:", output), 0);
		k_add(col, labelled("", k_label("Changing the device asks for doas in Barrel.", KSMALL | KDIM)), 0);
	}
	sound_read();
	refresh(1500, sound_read);
	return col;
}

/* Network: shown, never changed */

static struct { char name[IFNAMSIZ], state[16], addr[160]; } ifs[16];
static int nifs;
static struct kw *iflist;

static void
if_cell(struct kw *w, int row, int col, struct kcell *c)
{
	snprintf(c->text, sizeof c->text, "%s",
	    col == 0 ? ifs[row].name : col == 1 ? ifs[row].state : ifs[row].addr);
}

static const struct kcol if_cols[] = { { "Interface", 110 }, { "State", 110 }, { "Address" }, {0} };
static const struct klist if_ops = { .cols = if_cols, .cell = if_cell };

static void
net_read(void)
{
	struct ifaddrs *all, *a;
	char was[sizeof ifs], ip[INET6_ADDRSTRLEN];
	int fd, i, n = nifs;
	const void *p;

	memcpy(was, ifs, sizeof ifs);
	memset(ifs, 0, sizeof ifs);
	nifs = 0;
	if (getifaddrs(&all) == 0) {
		fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
		for (a = all; a; a = a->ifa_next) {
			if (a->ifa_flags & IFF_LOOPBACK)
				continue;
			for (i = 0; i < nifs && strcmp(ifs[i].name, a->ifa_name); i++)
				;
			if (i == nifs) {
				struct ifmediareq m = {0};

				if (nifs == nitems(ifs))
					continue;
				strlcpy(ifs[i].name, a->ifa_name, sizeof ifs->name);
				strlcpy(m.ifm_name, a->ifa_name, sizeof m.ifm_name);
				strcpy(ifs[i].state, !(a->ifa_flags & IFF_UP) ? "Off" :
				    ioctl(fd, SIOCGIFMEDIA, &m) == 0 && m.ifm_status & IFM_AVALID &&
				    !(m.ifm_status & IFM_ACTIVE) ? "Not connected" : "Connected");
				nifs++;
			}
			if (!a->ifa_addr)
				continue;
			if (a->ifa_addr->sa_family == AF_INET)
				p = &((struct sockaddr_in *)a->ifa_addr)->sin_addr;
			else if (a->ifa_addr->sa_family == AF_INET6 &&
			    !IN6_IS_ADDR_LINKLOCAL(&((struct sockaddr_in6 *)a->ifa_addr)->sin6_addr))
				p = &((struct sockaddr_in6 *)a->ifa_addr)->sin6_addr;
			else
				continue;
			inet_ntop(a->ifa_addr->sa_family, p, ip, sizeof ip);
			if (ifs[i].addr[0])
				strlcat(ifs[i].addr, ", ", sizeof ifs->addr);
			strlcat(ifs[i].addr, ip, sizeof ifs->addr);
		}
		close(fd);
		freeifaddrs(all);
	}
	if (n != nifs || memcmp(was, ifs, sizeof ifs))
		k_list_rows(iflist, nifs);
}

static void
networks(struct kw *w)
{
	terminal((char *[]){ "/bin/sh", "-c", "net; exec \"${SHELL:-/bin/sh}\"", NULL });
}

struct kw *
network_pane(void)
{
	struct kw *col = k_col(10, 12), *row = k_row(8, 0);

	nifs = 0;
	iflist = k_list(&if_ops, KLIST, NULL);
	k_add(col, k_scroll(iflist), 1);
	k_add(row, k_space(0), 1);
	k_add(row, button("Networks…", networks, NULL), 0);
	k_add(col, row, 0);
	net_read();
	refresh(3000, net_read);
	return col;
}

/* Date and time */

static char (*zones)[48];
static int nzones, *shown, nshown;
static struct kw *zlist, *zsearch, *znow;

static int bytext(const void *a, const void *b) { return strcmp(a, b); }

static void
zones_load(void)
{
	char line[256], zone[48];
	FILE *f;

	if (nzones || !(f = fopen("/usr/share/zoneinfo/zone1970.tab", "r")))
		return;
	while (fgets(line, sizeof line, f))
		if (line[0] != '#' && sscanf(line, "%*s %*s %47s", zone) == 1) {
			if (!(zones = realloc(zones, (nzones + 2) * sizeof *zones)))
				abort();
			strcpy(zones[nzones++], zone);
		}
	fclose(f);
	if (!nzones)
		return;
	strcpy(zones[nzones++], "UTC");
	qsort(zones, nzones, sizeof *zones, bytext);
	if (!(shown = calloc(nzones, sizeof *shown)))
		abort();
}

static void
zone_cell(struct kw *w, int row, int col, struct kcell *c)
{
	snprintf(c->text, sizeof c->text, "%s", zones[shown[row]]);
}

static const struct klist zone_ops = { .cell = zone_cell };

static void
zone_filter(struct kw *w)
{
	const char *s = k_field_text(zsearch);
	int i;

	for (nshown = i = 0; i < nzones; i++)
		if (strcasestr(zones[i], s))
			shown[nshown++] = i;
	k_list_rows(zlist, nshown);
}

static void
zone_now(void)
{
	char s[PATH_MAX] = "", *p = s, line[PATH_MAX + 16];
	ssize_t n;

	if ((n = readlink("/etc/localtime", s, sizeof s - 1)) > 0) {
		s[n] = 0;
		if ((p = strstr(s, "zoneinfo/")))
			p += 9;
		else
			p = s;
	}
	snprintf(line, sizeof line, "%s", *p ? p : "Not set");
	k_label_set(znow, line);
}

static void
zone_set(struct kw *w)
{
	int i = k_list_next(zlist, -1);
	char file[96];

	if (i < 0)
		return;
	snprintf(file, sizeof file, "/usr/share/zoneinfo/%s", zones[shown[i]]);
	terminal((char *[]){ "doas", "ln", "-sf", file, "/etc/localtime", NULL });
}

static void hours(struct kw *w) { setnum("clock.24h", w->u != NULL); }
static void seconds(struct kw *w) { setnum("clock.seconds", k_checked(w)); }

struct kw *
time_pane(void)
{
	struct kw *col = k_col(8, 16), *row = k_row(16, 0);
	int h24 = k_confnum("clock.24h", 1, 0, 1);

	zones_load();
	k_add(row, labelw(100, "Clock:", KBOLD), 0);
	k_add(row, k_radio("24-hour", h24, hours, "24"), 0);
	k_add(row, k_radio("12-hour", !h24, hours, NULL), 0);
	k_add(row, k_check("Show seconds", k_confnum("clock.seconds", 0, 0, 1), seconds, NULL), 0);
	k_add(col, row, 0);
	row = k_row(16, 0);
	k_add(row, labelw(100, "Time zone:", KBOLD), 0);
	k_add(row, znow = k_label("", 0), 1);
	k_add(col, row, 0);
	zsearch = k_add(col, k_search("Search", zone_filter, NULL), 0);
	zlist = k_list(&zone_ops, KLIST, NULL);
	k_add(col, k_scroll(zlist), 1);
	row = k_row(8, 0);
	k_add(row, k_space(0), 1);
	k_add(row, button("Set Time Zone…", zone_set, NULL), 0);
	k_add(col, row, 0);
	zone_filter(zsearch);
	zone_now();
	refresh(2000, zone_now);
	return col;
}

/* Users */

/* the GECOS name; "&" in it stands for the login name, capitalised */
static void
full_name(const struct passwd *pw, char *out, size_t n)
{
	const char *s;
	size_t len = 0;

	for (s = pw->pw_gecos; *s && *s != ',' && len + 1 < n; s++)
		if (*s == '&' && *pw->pw_name)
			len += snprintf(out + len, n - len, "%c%s",
			    toupper((unsigned char)*pw->pw_name), pw->pw_name + 1);
		else
			out[len++] = *s;
	out[MIN(len, n - 1)] = 0;
}

static cairo_surface_t *face;
static struct kw *fullname;

static void
face_draw(struct kw *w, cairo_t *cr)
{
	if (face) {
		double k = 96.0 / MIN(cairo_image_surface_get_width(face), cairo_image_surface_get_height(face));

		k_rrect(cr, 0, 0, 96, 96, 6);
		cairo_clip(cr);
		cairo_translate(cr, (96 - cairo_image_surface_get_width(face) * k) / 2,
		    (96 - cairo_image_surface_get_height(face) * k) / 2);
		cairo_scale(cr, k, k);
		cairo_set_source_surface(cr, face, 0, 0);
		cairo_paint(cr);
	} else
		k_icon(cr, "user-identity", 0, 0, 96);
}

/* the middle square, 256 px, as ~/.face */
static void
face_chosen(const char *path, void *u)
{
	cairo_surface_t *im, *s;
	cairo_t *cr;
	char tmp[PATH_MAX + 8];
	double w, h, k;
	int ok;

	if (!path)
		return;
	if (!(im = k_picture_at(path, 256, 256))) {
		tell("That is no picture", "Choose a PNG or a JPEG.");
		return;
	}
	w = cairo_image_surface_get_width(im);
	h = cairo_image_surface_get_height(im);
	k = 256 / MIN(w, h);
	s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 256, 256);
	cr = cairo_create(s);
	cairo_translate(cr, (256 - w * k) / 2, (256 - h * k) / 2);
	cairo_scale(cr, k, k);
	cairo_set_source_surface(cr, im, 0, 0);
	cairo_paint(cr);
	cairo_destroy(cr);
	snprintf(tmp, sizeof tmp, "%s.new", home(".face"));
	ok = cairo_surface_write_to_png(s, tmp) == CAIRO_STATUS_SUCCESS && rename(tmp, home(".face")) == 0;
	cairo_surface_destroy(s);
	cairo_surface_destroy(im);
	if (!ok) {
		unlink(tmp);
		tell("The picture was not saved", home(".face"));
		return;
	}
	reshow();
}

static void face_choose(struct kw *w) { k_askfile(win, 0, home("Pictures"), face_chosen, NULL); }
static void password(struct kw *w) { terminal((char *[]){ "passwd", NULL }); }

/* the rest of the GECOS field, office and telephone, stays */
static void
rename_user(struct kw *w)
{
	struct passwd *pw = getpwuid(getuid());
	const char *s = k_field_text(fullname), *rest;
	char gecos[512];

	if (!pw)
		return;
	if (!*s || strpbrk(s, ":,&\n")) {
		tell("That name cannot be used", "It may not be empty or hold “:”, “,” or “&”.");
		return;
	}
	rest = strchr(pw->pw_gecos, ',');
	snprintf(gecos, sizeof gecos, "%s%s", s, rest ? rest : "");
	terminal((char *[]){ "doas", "pw", "usermod", pw->pw_name, "-c", gecos, NULL });
}

struct kw *
users_pane(void)
{
	struct kw *col = pane(), *row = k_row(16, 0), *who = k_col(6, 0), *pic = k_new(sizeof *pic), *r;
	struct passwd *pw = getpwuid(getuid());
	char name[256] = "", login[96];

	if (pw)
		full_name(pw, name, sizeof name);
	snprintf(login, sizeof login, "Login name: %s", pw ? pw->pw_name : "?");
	cairo_surface_destroy(face);
	face = k_picture_at(home(".face"), 96, 96);
	pic->minw = pic->minh = 96;
	pic->draw = face_draw;
	k_add(row, pic, 0);
	k_add(who, k_label(*name ? name : pw ? pw->pw_name : "?", KLARGE | KBOLD), 0);
	k_add(who, k_label(login, KDIM), 0);
	r = k_row(0, 0);
	k_add(r, button("Change Picture…", face_choose, NULL), 0);
	k_add(who, r, 0);
	k_add(row, who, 1);
	k_add(col, row, 0);
	k_add(col, k_space(8), 0);
	r = k_row(8, 0);
	k_add(r, labelw(100, "Full name:", KRIGHT), 0);
	fullname = k_add(r, k_field("Full name", NULL, rename_user, NULL), 1);
	k_add(r, button("Change Name…", rename_user, NULL), 0);
	k_add(col, r, 0);
	k_field_set(fullname, name);
	r = k_row(8, 0);
	k_add(r, k_space(100), 0);
	k_add(r, button("Change Password…", password, NULL), 0);
	k_add(col, r, 0);
	return col;
}

/* Software update */

static void
update(struct kw *w)
{
	terminal((char *[]){ "/bin/sh", "-c", "doas mag update && doas mag upgrade", NULL });
}

struct kw *
update_pane(void)
{
	struct kw *col = pane(), *row = k_row(8, 0);

	k_add(col, k_label("mag, the system management of Chamesle, fetches what is new and installs it "
	    "in a Barrel window, where you see all it does and give your password.", KWRAP), 0);
	k_add(row, button("Update Now…", update, NULL), 0);
	k_add(col, row, 0);
	return col;
}

/* About */

static void
logo_draw(struct kw *w, cairo_t *cr)
{
	k_icon(cr, "chamesle", (w->w - 96) / 2, 0, 96);
}

static void
fact(struct kw *col, const char *label, const char *value)
{
	struct kw *row = k_row(8, 0);

	k_add(row, labelw(160, label, KBOLD | KRIGHT), 0);
	k_add(row, k_label(value, 0), 1);
	k_add(col, row, 0);
}

struct kw *
about_pane(void)
{
	struct kw *col = k_col(6, 20), *logo = k_new(sizeof *logo);
	char s[256], version[64] = "1";
	struct utsname u;
	struct statfs fs;
	unsigned long mem = 0;
	size_t n = sizeof mem;
	FILE *f;

	logo->minw = logo->minh = 96;
	logo->draw = logo_draw;
	k_add(col, logo, 0);
	if ((f = fopen("/usr/share/chamesle/version", "r"))) {
		if (fgets(version, sizeof version, f))
			version[strcspn(version, "\n")] = 0;
		fclose(f);
	}
	snprintf(s, sizeof s, "Chamesle %s", version);
	k_add(col, k_label(s, KLARGE | KBOLD | KCENTER), 0);
	k_add(col, k_label("with the Carbine desktop", KSMALL | KDIM | KCENTER), 0);
	k_add(col, k_space(8), 0);
	if (uname(&u) == 0) {
		snprintf(s, sizeof s, "%.60s %.60s", u.sysname, u.release);
		fact(col, "Kernel:", s);
	}
	n = sizeof s;
	if (sysctlbyname("hw.model", s, &n, NULL, 0) == 0)
		fact(col, "Processor:", s);
	n = sizeof mem;
	if (sysctlbyname("hw.realmem", &mem, &n, NULL, 0) == 0) {
		snprintf(s, sizeof s, "%.0f GB", mem / 1073741824.0);
		fact(col, "Memory:", s);
	}
	if (statfs("/", &fs) == 0) {
		snprintf(s, sizeof s, "%.0f GB, %.0f GB free", fs.f_blocks * (double)fs.f_bsize / 1e9,
		    MAX(fs.f_bavail, 0) * (double)fs.f_bsize / 1e9);
		fact(col, "Disk:", s);
	}
	return col;
}
