/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * clip x|w clipboard|primary own TYPE FILE [BYTES]	copy; die after BYTES, or never answer if -1
 * clip x|w clipboard|primary get TYPE [BYTES]		paste to stdout; die after BYTES
 * For wm/test: an X11 or Wayland program that copies or pastes one thing, in a small window.
 */

#include <sys/mman.h>
#include <err.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xcb/xcb.h>

#include "primary-selection-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#define PIECE	100000		/* not what the compositor uses */

static const char *type;
static char *data;
static size_t len;
static long limit;
static int primary, own;

/* got some; dies when that was enough */
static void
out(const void *p, size_t n)
{
	static size_t all;

	fwrite(p, 1, n, stdout);
	all += n;
	if (limit && all >= (size_t)limit)
		_exit(fflush(stdout));
}

/* X11 */

static xcb_connection_t *c;
static xcb_window_t win;

static xcb_atom_t
atom(const char *s)
{
	xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, strlen(s), s), NULL);

	return r->atom;
}

static void
put(xcb_window_t to, xcb_atom_t prop, xcb_atom_t t, size_t *at)
{
	size_t n = len - *at < PIECE ? len - *at : PIECE;

	if (limit && *at >= (size_t)limit)
		_exit(0);
	xcb_change_property(c, XCB_PROP_MODE_REPLACE, to, prop, t, 8, n, data + *at);
	*at += n;
}

static void
x_serve(xcb_selection_request_event_t *e)
{
	static struct { xcb_window_t to; xcb_atom_t prop, type; size_t at; } v[8];
	static int nv;
	union { xcb_selection_notify_event_t e; char b[32]; } u = { .b = { 0 } };
	xcb_atom_t targets[2] = { atom("TARGETS"), atom(type) };
	uint32_t n = len, mask = XCB_EVENT_MASK_PROPERTY_CHANGE;
	xcb_generic_event_t *ev;
	xcb_property_notify_event_t *p;
	int i;

	if (limit < 0 && e->target != targets[0])
		return;
	u.e = (xcb_selection_notify_event_t){ .response_type = XCB_SELECTION_NOTIFY, .time = e->time,
	    .requestor = e->requestor, .selection = e->selection, .target = e->target, .property = e->property };
	if (e->target == targets[0])
		xcb_change_property(c, 0, e->requestor, e->property, XCB_ATOM_ATOM, 32, 2, targets);
	else if (e->target != targets[1])
		u.e.property = 0;
	else if (len <= PIECE)
		put(e->requestor, e->property, e->target, &(size_t){ 0 });
	else {
		xcb_change_window_attributes(c, e->requestor, XCB_CW_EVENT_MASK, &mask);
		xcb_change_property(c, 0, e->requestor, e->property, atom("INCR"), 32, 1, &n);
		v[nv].to = e->requestor;
		v[nv].prop = e->property;
		v[nv].type = e->target;
		v[nv++].at = 0;
	}
	xcb_send_event(c, 0, e->requestor, 0, u.b);
	xcb_flush(c);
	/* here until all are served */
	while (nv && (ev = xcb_wait_for_event(c))) {
		p = (void *)ev;
		if ((ev->response_type & 0x7f) == XCB_SELECTION_REQUEST)
			x_serve((void *)ev);
		else if ((ev->response_type & 0x7f) == XCB_PROPERTY_NOTIFY && p->state == XCB_PROPERTY_DELETE)
			for (i = 0; i < nv; i++)
				if (v[i].to == p->window && v[i].prop == p->atom) {
					size_t was = v[i].at;

					put(v[i].to, v[i].prop, v[i].type, &v[i].at);
					if (v[i].at == was)
						v[i] = v[--nv];
					xcb_flush(c);
					break;
				}
		free(ev);
	}
}

static int
x_get(xcb_atom_t prop, int *incr)
{
	xcb_get_property_reply_t *r;
	int n;

	r = xcb_get_property_reply(c, xcb_get_property(c, 1, win, prop, 0, 0, 1 << 22), NULL);
	if (r == NULL)
		errx(1, "no property");
	if (r->type == atom("INCR"))
		return *incr = 1;
	n = xcb_get_property_value_length(r);
	out(xcb_get_property_value(r), n);
	free(r);
	return n;
}

static void
x11(void)
{
	xcb_atom_t sel, prop;
	xcb_screen_t *s;
	xcb_generic_event_t *e;
	xcb_property_notify_event_t *p;
	uint32_t mask = XCB_EVENT_MASK_PROPERTY_CHANGE;
	int incr = 0;

	c = xcb_connect(NULL, NULL);
	if (xcb_connection_has_error(c))
		errx(1, "no X11 display");
	s = xcb_setup_roots_iterator(xcb_get_setup(c)).data;
	win = xcb_generate_id(c);
	xcb_create_window(c, 0, win, s->root, 0, 0, 1, 1, 0, XCB_WINDOW_CLASS_INPUT_ONLY, 0, XCB_CW_EVENT_MASK, &mask);
	sel = atom(primary ? "PRIMARY" : "CLIPBOARD");
	prop = atom("CLIP");
	if (own)
		xcb_set_selection_owner(c, win, sel, 0);
	else
		xcb_convert_selection(c, win, sel, atom(type), prop, 0);
	xcb_flush(c);
	while ((e = xcb_wait_for_event(c))) {
		p = (void *)e;
		switch (e->response_type & 0x7f) {
		case XCB_SELECTION_REQUEST:
			x_serve((void *)e);
			break;
		case XCB_SELECTION_CLEAR:
			return;
		case XCB_SELECTION_NOTIFY:
			if (((xcb_selection_notify_event_t *)e)->property == 0)
				errx(2, "refused");
			x_get(prop, &incr);
			if (!incr)
				return;
			break;
		case XCB_PROPERTY_NOTIFY:
			if (incr && p->atom == prop && p->state == XCB_PROPERTY_NEW_VALUE && x_get(prop, &incr) == 0)
				return;
			break;
		}
		free(e);
	}
}

/* Wayland */

static struct wl_display *d;
static struct wl_compositor *comp;
static struct wl_shm *shm;
static struct wl_seat *seat;
static struct xdg_wm_base *base;
static struct wl_data_device_manager *man;
static struct zwp_primary_selection_device_manager_v1 *pman;
static struct wl_surface *surf;
static int done;

static void
w_send(int fd)
{
	size_t n = limit > 0 ? (size_t)limit : len, at = 0;
	ssize_t r;

	if (limit < 0)
		return;		/* and keeps it open */
	while (at < n && (r = write(fd, data + at, n - at)) > 0)
		at += r;
	close(fd);
	if (limit)
		_exit(0);
}

static void src_target(void *u, struct wl_data_source *s, const char *t) {}
static void src_send(void *u, struct wl_data_source *s, const char *t, int fd) { w_send(fd); }
static void src_cancelled(void *u, struct wl_data_source *s) { done = 1; }
static const struct wl_data_source_listener src = { src_target, src_send, src_cancelled };
static void psrc_send(void *u, struct zwp_primary_selection_source_v1 *s, const char *t, int fd) { w_send(fd); }
static void psrc_cancelled(void *u, struct zwp_primary_selection_source_v1 *s) { done = 1; }
static const struct zwp_primary_selection_source_v1_listener psrc = { psrc_send, psrc_cancelled };

static void
w_get(void *offer)
{
	char buf[8192];
	ssize_t n;
	int fd[2];

	if (offer == NULL)
		errx(2, "nothing to paste");
	pipe2(fd, O_CLOEXEC);
	if (primary)
		zwp_primary_selection_offer_v1_receive(offer, type, fd[1]);
	else
		wl_data_offer_receive(offer, type, fd[1]);
	wl_display_flush(d);
	close(fd[1]);
	while ((n = read(fd[0], buf, sizeof buf)) > 0)
		out(buf, n);
	done = 1;
}

static void offered(void *u, struct wl_data_device *v, struct wl_data_offer *o) {}
static void enter(void *u, struct wl_data_device *v, uint32_t n, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y,
    struct wl_data_offer *o) {}
static void leave(void *u, struct wl_data_device *v) {}
static void motion(void *u, struct wl_data_device *v, uint32_t t, wl_fixed_t x, wl_fixed_t y) {}
static void drop(void *u, struct wl_data_device *v) {}
static void selection(void *u, struct wl_data_device *v, struct wl_data_offer *o) { if (!own && !primary) w_get(o); }
static const struct wl_data_device_listener dev = { offered, enter, leave, motion, drop, selection };
static void poffered(void *u, struct zwp_primary_selection_device_v1 *v, struct zwp_primary_selection_offer_v1 *o) {}
static void
pselection(void *u, struct zwp_primary_selection_device_v1 *v, struct zwp_primary_selection_offer_v1 *o)
{
	if (!own && primary)
		w_get(o);
}
static const struct zwp_primary_selection_device_v1_listener pdev = { poffered, pselection };

static void
configured(void *u, struct xdg_surface *x, uint32_t n)
{
	struct wl_buffer *b;
	int fd = shm_open(SHM_ANON, O_RDWR, 0600);

	xdg_surface_ack_configure(x, n);
	ftruncate(fd, 200 * 100 * 4);
	b = wl_shm_pool_create_buffer(wl_shm_create_pool(shm, fd, 200 * 100 * 4), 0, 200, 100, 200 * 4,
	    WL_SHM_FORMAT_XRGB8888);
	close(fd);
	wl_surface_attach(surf, b, 0, 0);
	wl_surface_commit(surf);
}
static const struct xdg_surface_listener xsurf = { configured };

static void
global(void *u, struct wl_registry *r, uint32_t n, const char *i, uint32_t v)
{
#define BIND(p, t) if (strcmp(i, t.name) == 0) p = wl_registry_bind(r, n, &t, 1)
	BIND(comp, wl_compositor_interface);
	BIND(shm, wl_shm_interface);
	BIND(seat, wl_seat_interface);
	BIND(base, xdg_wm_base_interface);
	BIND(man, wl_data_device_manager_interface);
	BIND(pman, zwp_primary_selection_device_manager_v1_interface);
}
static void gone(void *u, struct wl_registry *r, uint32_t n) {}
static const struct wl_registry_listener reg = { global, gone };

static void
wayland(void)
{
	struct wl_data_device *v;
	struct zwp_primary_selection_device_v1 *pv;
	struct wl_data_source *s;
	struct zwp_primary_selection_source_v1 *ps;
	struct xdg_surface *x;

	if ((d = wl_display_connect(NULL)) == NULL)
		errx(1, "no Wayland display");
	wl_registry_add_listener(wl_display_get_registry(d), &reg, NULL);
	wl_display_roundtrip(d);
	v = wl_data_device_manager_get_data_device(man, seat);
	pv = zwp_primary_selection_device_manager_v1_get_device(pman, seat);
	if (own && primary) {
		ps = zwp_primary_selection_device_manager_v1_create_source(pman);
		zwp_primary_selection_source_v1_add_listener(ps, &psrc, NULL);
		zwp_primary_selection_source_v1_offer(ps, type);
		zwp_primary_selection_device_v1_set_selection(pv, ps, 0);
	} else if (own) {
		s = wl_data_device_manager_create_data_source(man);
		wl_data_source_add_listener(s, &src, NULL);
		wl_data_source_offer(s, type);
		wl_data_device_set_selection(v, s, 0);
	} else {	/* only the focus is told */
		wl_data_device_add_listener(v, &dev, NULL);
		zwp_primary_selection_device_v1_add_listener(pv, &pdev, NULL);
		surf = wl_compositor_create_surface(comp);
		x = xdg_wm_base_get_xdg_surface(base, surf);
		xdg_surface_add_listener(x, &xsurf, NULL);
		xdg_toplevel_set_title(xdg_surface_get_toplevel(x), "clip");
		wl_surface_commit(surf);
	}
	while (!done && wl_display_dispatch(d) >= 0)
		;
}

int
main(int argc, char **argv)
{
	FILE *f;

	if (argc < 5)
		errx(1, "see the source");
	signal(SIGPIPE, SIG_IGN);
	primary = strcmp(argv[2], "primary") == 0;
	own = strcmp(argv[3], "own") == 0;
	type = argv[4];
	if (own) {
		if ((f = fopen(argv[5], "r")) == NULL)
			err(1, "%s", argv[5]);
		fseek(f, 0, SEEK_END);
		len = ftell(f);
		rewind(f);
		data = malloc(len + 1);
		fread(data, 1, len, f);
	}
	if (argc > 5 + own)
		limit = atol(argv[5 + own]);
	(*argv[1] == 'x' ? x11 : wayland)();
	return fflush(stdout) != 0;
}
