/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "impl.h"
#include "primary-selection-client.h"

#define TEXT	"text/plain;charset=utf-8"
#define URIS	"text/uri-list"
#define PROGRAMS	"application/x-carbine-programs"	/* only its being there says something */

typedef struct zwp_primary_selection_source_v1 psource;
typedef struct zwp_primary_selection_offer_v1 poffer;

/* either wl or p; p: what is only selected, for the middle button */
struct src { struct wl_data_source *wl; psource *p; char *text, *uris; };
struct offer { struct wl_data_offer *wl; poffer *p; int text, uris, programs; uint32_t actions; };
struct writer { char *buf; size_t n, at; };
struct reader {
	char	*buf;
	size_t	n;
	void	(*text)(const char *, void *);
	void	(*files)(char **, void *);
	void	*u;
	int	fd;
	struct reader *next;
};

static struct wl_data_device_manager *man;
static struct wl_data_device *dev;
static struct zwp_primary_selection_device_manager_v1 *pman;
static struct zwp_primary_selection_device_v1 *pdev;
static struct src *own, *picked;	/* what this process copied, and selected */
static struct reader *readers;
static struct offer *sel, *psel, *drag;
static struct ksurf *over, *icon;
static struct kev at;			/* where the drag is */
static uint32_t action;

void
k_freepaths(char **p)
{
	int i;

	for (i = 0; p && p[i]; i++)
		free(p[i]);
	free(p);
}

static char *
uri_list(char **paths)
{
	static const char ok[] = "-_.~/";
	size_t n = 1;
	int i;
	char *s, *o;
	const char *p;

	for (i = 0; paths[i]; i++)
		n += 3 * strlen(paths[i]) + 9;
	s = o = xmalloc(n);
	for (i = 0; paths[i]; i++) {
		o = stpcpy(o, "file://");
		for (p = paths[i]; *p; p++)
			if (isalnum((unsigned char)*p) || strchr(ok, *p))
				*o++ = *p;
			else
				o += sprintf(o, "%%%02X", (unsigned char)*p);
		o = stpcpy(o, "\r\n");
	}
	return s;
}

char **
uri_parse(const char *s)
{
	char **v = xmalloc(sizeof *v), *o;
	const char *e;
	unsigned c;
	int n = 0;

	for (; *s; s = e + strspn(e, "\r\n")) {
		e = s + strcspn(s, "\r\n");
		if (strncmp(s, "file://", 7) != 0)
			continue;
		for (s += 7; s < e && *s != '/'; s++)
			;
		v = realloc(v, (n + 2) * sizeof *v);
		v[n++] = o = xmalloc(e - s + 1);
		v[n] = NULL;
		while (s < e)
			if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
				sscanf(s + 1, "%2x", &c);
				*o++ = c;
				s += 3;
			} else
				*o++ = *s++;
	}
	return v;
}

/* sources */

static void
write_some(int fd, void *u)
{
	struct writer *w = u;
	ssize_t r = 0;

	while (w->at < w->n && (r = write(fd, w->buf + w->at, w->n - w->at)) > 0)
		w->at += r;
	if (w->at < w->n && r < 0 && (errno == EAGAIN || errno == EINTR))
		return;
	k_unwatch(fd);
	close(fd);
	free(w->buf);
	free(w);
}

static void
src_write(struct src *s, const char *mime, int fd)
{
	struct writer *w = xmalloc(sizeof *w);

	w->buf = xstrdup(strcmp(mime, URIS) == 0 ? s->uris : s->text ? s->text : s->uris);
	w->n = strlen(w->buf);
	fcntl(fd, F_SETFL, O_NONBLOCK);
	watch_out(fd, write_some, w);
	write_some(fd, w);
}

static void
src_send(void *u, struct wl_data_source *wl, const char *mime, int fd)
{
	src_write(u, mime, fd);
}

static void
src_free(struct src *s)
{
	if (s->wl)
		wl_data_source_destroy(s->wl);
	if (s->p)
		zwp_primary_selection_source_v1_destroy(s->p);
	free(s->text);
	free(s->uris);
	free(s);
}

static void
src_cancelled(void *u, struct wl_data_source *wl)
{
	if (u == own)
		own = NULL;
	else if (icon) {
		surf_free(icon);
		icon = NULL;
	}
	src_free(u);
}

static void
src_finished(void *u, struct wl_data_source *wl)
{
	src_cancelled(u, wl);
}

static void src_target(void *u, struct wl_data_source *wl, const char *mime) {}
static void src_dropped(void *u, struct wl_data_source *wl) {}
static void src_action(void *u, struct wl_data_source *wl, uint32_t a) {}

static const struct wl_data_source_listener src_listener = {
	src_target, src_send, src_cancelled, src_dropped, src_finished, src_action
};

int
k_programs(char **paths)
{
	size_t n;

	if (paths == NULL || *paths == NULL)
		return 0;
	for (; *paths; paths++)
		if ((n = strlen(*paths)) < 9 || strcmp(*paths + n - 8, ".desktop") != 0)
			return 0;
	return 1;
}

static struct src *
src_new(const char *text, char **paths)
{
	struct src *s = xmalloc(sizeof *s);

	s->wl = wl_data_device_manager_create_data_source(man);
	wl_data_source_add_listener(s->wl, &src_listener, s);
	if (paths) {
		s->uris = uri_list(paths);
		wl_data_source_offer(s->wl, URIS);
		if (k_programs(paths))
			wl_data_source_offer(s->wl, PROGRAMS);
	}
	if (text)
		s->text = xstrdup(text);
	wl_data_source_offer(s->wl, TEXT);
	wl_data_source_offer(s->wl, "UTF8_STRING");
	wl_data_source_offer(s->wl, "text/plain");
	return s;
}

void
k_copy(const char *text, char **paths)
{
	struct src *old = own;

	if (dev == NULL)
		return;
	own = src_new(text, paths);
	wl_data_device_set_selection(dev, own->wl, seat.serial);
	if (old)
		src_free(old);
}

static void psrc_send(void *u, psource *p, const char *mime, int fd) { src_write(u, mime, fd); }

static void
psrc_cancelled(void *u, psource *p)
{
	if (u == picked)
		picked = NULL;
	src_free(u);
}

static const struct zwp_primary_selection_source_v1_listener psrc_listener = { psrc_send, psrc_cancelled };

void
k_select(const char *text)
{
	struct src *old = picked;

	if (pdev == NULL)
		return;
	picked = xmalloc(sizeof *picked);
	picked->text = xstrdup(text);
	picked->p = zwp_primary_selection_device_manager_v1_create_source(pman);
	zwp_primary_selection_source_v1_add_listener(picked->p, &psrc_listener, picked);
	zwp_primary_selection_source_v1_offer(picked->p, TEXT);
	zwp_primary_selection_source_v1_offer(picked->p, "UTF8_STRING");
	zwp_primary_selection_source_v1_offer(picked->p, "text/plain");
	zwp_primary_selection_device_v1_set_selection(pdev, picked->p, seat.serial);
	if (old)
		src_free(old);
}

static void
draw_icon(struct ksurf *s, cairo_t *cr)
{
	k_icon(cr, s->u, 0, 0, s->w);
}

int
k_drag(struct kw *w, char **paths, const char *name)
{
	struct src *s;

	if (dev == NULL || wl_data_device_manager_get_version(man) < 3)
		return 0;
	s = src_new(NULL, paths);
	wl_data_source_set_actions(s->wl, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY |
	    WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE);
	icon = surf_new(draw_icon);
	icon->u = (void *)name;
	wl_data_device_start_drag(dev, s->wl, w->win->s->wl, icon->wl, seat.serial);
	surf_resize(icon, 48, 48);
	icon->ready = 1;
	seat.down = NULL;
	return 1;
}

/* offers */

static void
reader_end(struct reader *r)
{
	struct reader **p;

	for (p = &readers; *p != r; p = &(*p)->next)
		;
	*p = r->next;
	k_unwatch(r->fd);
	close(r->fd);
}

/* u is going away, and would have got something */
void
clip_forget(void *u)
{
	struct reader *r, *next;

	for (r = readers; r; r = next) {
		next = r->next;
		if (r->u == u) {
			reader_end(r);
			free(r->buf);
			free(r);
		}
	}
}

static void
read_some(int fd, void *u)
{
	struct reader *r = u;
	char buf[8192], **v;
	ssize_t n = read(fd, buf, sizeof buf);

	if (n > 0) {
		if ((r->buf = realloc(r->buf, r->n + n + 1)) == NULL)
			abort();
		memcpy(r->buf + r->n, buf, n);
		r->n += n;
		r->buf[r->n] = 0;
		return;
	}
	reader_end(r);
	if (r->text)
		r->text(r->buf ? r->buf : "", r->u);
	else {
		v = uri_parse(r->buf ? r->buf : "");
		r->files(v[0] ? v : NULL, r->u);
		k_freepaths(v);
	}
	free(r->buf);
	free(r);
}

static void
receive(struct offer *o, const char *mime, struct reader r)
{
	struct reader *p;
	int fd[2];

	if (pipe2(fd, O_CLOEXEC) < 0)
		return;
	p = xmalloc(sizeof *p);
	*p = r;
	p->fd = fd[0];
	p->next = readers;
	readers = p;
	if (o->p)
		zwp_primary_selection_offer_v1_receive(o->p, mime, fd[1]);
	else
		wl_data_offer_receive(o->wl, mime, fd[1]);
	close(fd[1]);
	k_watch(fd[0], read_some, p);
}

static void
paste(struct src *mine, struct offer *o, void (*f)(const char *, void *), void *u)
{
	if (mine)
		f(mine->text ? mine->text : mine->uris, u);
	else if (o && o->text)
		receive(o, o->text == 1 ? TEXT : "text/plain", (struct reader){ .text = f, .u = u });
	else
		f(NULL, u);
}

void
k_paste(void (*f)(const char *, void *), void *u)
{
	paste(own, sel, f, u);
}

void
k_pasteselected(void (*f)(const char *, void *), void *u)
{
	paste(picked, psel, f, u);
}

void
k_pastefiles(void (*f)(char **, void *), void *u)
{
	char **v;

	if (own && own->uris) {
		v = uri_parse(own->uris);
		f(v, u);
		k_freepaths(v);
	} else if (!own && sel && sel->uris)
		receive(sel, URIS, (struct reader){ .files = f, .u = u });
	else
		f(NULL, u);
}

static void
add_mime(struct offer *o, const char *mime)
{
	if (strcmp(mime, TEXT) == 0)
		o->text = 1;
	else if (strcmp(mime, "text/plain") == 0 && !o->text)
		o->text = 2;
	else if (strcmp(mime, URIS) == 0)
		o->uris = 1;
	else if (strcmp(mime, PROGRAMS) == 0)
		o->programs = 1;
}

static void offer_mime(void *u, struct wl_data_offer *wl, const char *mime) { add_mime(u, mime); }
static void poffer_mime(void *u, poffer *p, const char *mime) { add_mime(u, mime); }

static void offer_src(void *u, struct wl_data_offer *wl, uint32_t a) { ((struct offer *)u)->actions = a; }
static void offer_action(void *u, struct wl_data_offer *wl, uint32_t a) { action = a; }

static const struct wl_data_offer_listener offer_listener = { offer_mime, offer_src, offer_action };
static const struct zwp_primary_selection_offer_v1_listener poffer_listener = { poffer_mime };

static void
offer_free(struct offer *o)
{
	if (o == NULL)
		return;
	if (o->wl)
		wl_data_offer_destroy(o->wl);
	if (o->p)
		zwp_primary_selection_offer_v1_destroy(o->p);
	free(o);
}

static void
dev_offer(void *u, struct wl_data_device *d, struct wl_data_offer *wl)
{
	struct offer *o = xmalloc(sizeof *o);

	o->wl = wl;
	wl_data_offer_add_listener(wl, &offer_listener, o);
}

static void
dev_selection(void *u, struct wl_data_device *d, struct wl_data_offer *wl)
{
	offer_free(sel);
	sel = wl ? wl_data_offer_get_user_data(wl) : NULL;
}

static void
pdev_offer(void *u, struct zwp_primary_selection_device_v1 *d, poffer *p)
{
	struct offer *o = xmalloc(sizeof *o);

	o->p = p;
	zwp_primary_selection_offer_v1_add_listener(p, &poffer_listener, o);
}

static void
pdev_selection(void *u, struct zwp_primary_selection_device_v1 *d, poffer *p)
{
	offer_free(psel);
	psel = p ? zwp_primary_selection_offer_v1_get_user_data(p) : NULL;
}

static const struct zwp_primary_selection_device_v1_listener pdev_listener = { pdev_offer, pdev_selection };

static void
drag_at(wl_fixed_t x, wl_fixed_t y)
{
	int ok, act;

	at.type = KDRAGOVER;
	at.x = wl_fixed_to_double(x);
	at.y = wl_fixed_to_double(y);
	at.mods = seat.mods;
	at.programs = drag->programs;
	at.move = !(seat.mods & KALT) && drag->actions & WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE;
	ok = drag->uris && over && over->win && win_drag(over->win, &at);
	act = !ok ? 0 : at.move ? WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE : WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY;
	wl_data_offer_accept(drag->wl, seat.enter, ok ? URIS : NULL);
	if (wl_data_offer_get_version(drag->wl) >= 3)
		wl_data_offer_set_actions(drag->wl, act, act);
}

static void
dev_enter(void *u, struct wl_data_device *d, uint32_t serial, struct wl_surface *wl,
    wl_fixed_t x, wl_fixed_t y, struct wl_data_offer *o)
{
	drag = o ? wl_data_offer_get_user_data(o) : NULL;
	over = wl ? wl_surface_get_user_data(wl) : NULL;
	seat.enter = serial;
	if (drag)
		drag_at(x, y);
}

static void
dev_leave(void *u, struct wl_data_device *d)
{
	if (drag == NULL)
		return;
	at.type = KDRAGLEAVE;
	if (over && over->win)
		win_drag(over->win, &at);
	offer_free(drag);
	drag = NULL;
	over = NULL;
}

static void
dev_motion(void *u, struct wl_data_device *d, uint32_t t, wl_fixed_t x, wl_fixed_t y)
{
	if (drag)
		drag_at(x, y);
}

static void
dropped(char **paths, void *u)
{
	struct offer *o = u;

	at.type = KDROP;
	at.paths = paths;
	at.programs = k_programs(paths);
	if (paths && over && over->win)
		win_drag(over->win, &at);
	at.paths = NULL;
	if (wl_data_offer_get_version(o->wl) >= 3)
		wl_data_offer_finish(o->wl);
	offer_free(o);
}

static void
dev_drop(void *u, struct wl_data_device *d)
{
	struct offer *o = drag;

	drag = NULL;
	if (o == NULL)
		return;
	if (!o->uris) {
		offer_free(o);
		return;
	}
	at.move = action == WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE;
	receive(o, URIS, (struct reader){ .files = dropped, .u = o });
}

static const struct wl_data_device_listener dev_listener = {
	dev_offer, dev_enter, dev_leave, dev_motion, dev_drop, dev_selection
};

void
clip_init(struct wl_data_device_manager *m, struct zwp_primary_selection_device_manager_v1 *pm, struct wl_seat *s)
{
	if ((pman = pm)) {
		pdev = zwp_primary_selection_device_manager_v1_get_device(pman, s);
		zwp_primary_selection_device_v1_add_listener(pdev, &pdev_listener, NULL);
	}
	if (m == NULL)
		return;
	man = m;
	dev = wl_data_device_manager_get_data_device(man, s);
	wl_data_device_add_listener(dev, &dev_listener, NULL);
}

void
drag_gone(struct ksurf *s)
{
	if (over == s)
		over = NULL;
}
