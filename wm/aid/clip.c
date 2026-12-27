/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * clip x|w clipboard|primary|drag own TYPE FILE [BYTES]	copy; die after BYTES, or never answer if -1
 * clip x|w clipboard|primary|drag get TYPE [BYTES]	paste to stdout; die after BYTES
 * clip w awake						only ask the computer not to sleep
 * For wm/test: an X11 or Wayland program that copies or pastes one thing.  With drag it has a window, titled drag
 * or drop, and anything dragged from the one or dropped on the other is that thing.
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

#include "idle-inhibit-unstable-v1-client-protocol.h"
#include "primary-selection-unstable-v1-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#define PIECE	100000		/* not what the compositor uses */

static const char *type;
static char *data;
static size_t len;
static long limit;
static int primary, drag, own;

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

static xcb_window_t from;	/* or to */

static void
tell(xcb_window_t w, const char *what, const uint32_t *l)
{
	xcb_client_message_event_t e = { .response_type = XCB_CLIENT_MESSAGE, .format = 32, .window = w, .type = atom(what) };

	memcpy(e.data.data32, l, 20);
	xcb_send_event(c, 0, w, 0, (char *)&e);
	xcb_flush(c);
}

static int
aware(xcb_window_t w)
{
	xcb_get_property_reply_t *r = xcb_get_property_reply(c, xcb_get_property(c, 0, w, atom("XdndAware"), 0, 0, 1), NULL);

	return r && xcb_get_property_value_length(r) == 4;
}

static void
x_drag(xcb_window_t root, xcb_generic_event_t *e)
{
	static int accepted;
	xcb_client_message_event_t *m = (void *)e;
	xcb_motion_notify_event_t *v = (void *)e;
	xcb_translate_coordinates_reply_t *r;
	uint32_t *l = m->data.data32;

	switch (e->response_type & 0x7f) {
	case XCB_CLIENT_MESSAGE:
		if (m->type == atom("XdndStatus"))
			accepted = l[1] & 1;
		else if (m->type == atom("XdndFinished")) {
			fprintf(stderr, "finished %d\n", l[1]);
			_exit(0);
		} else if (m->type == atom("XdndPosition"))
			tell(from = l[0], "XdndStatus", (uint32_t[5]){ win, 1, 0, 0, l[4] });
		else if (m->type == atom("XdndDrop"))
			xcb_convert_selection(c, win, atom("XdndSelection"), atom(type), atom("CLIP"), l[2]);
		break;
	case XCB_BUTTON_PRESS:
		if (own)
			xcb_set_selection_owner(c, win, atom("XdndSelection"), v->time);
		break;
	case XCB_MOTION_NOTIFY:
		r = xcb_translate_coordinates_reply(c, xcb_translate_coordinates(c, root, root, v->root_x, v->root_y), NULL);
		if (r->child != from) {
			if (from)
				tell(from, "XdndLeave", (uint32_t[5]){ win });
			accepted = 0;
			if ((from = r->child && aware(r->child) ? r->child : 0))
				tell(from, "XdndEnter", (uint32_t[5]){ win, 5 << 24, atom(type) });
		}
		if (from)
			tell(from, "XdndPosition", (uint32_t[5]){ win, 0, v->root_x << 16 | v->root_y, v->time, atom("XdndActionCopy") });
		break;
	case XCB_BUTTON_RELEASE:
		if (from)
			tell(from, accepted ? "XdndDrop" : "XdndLeave", (uint32_t[5]){ win, 0, v->time });
		if (!accepted)
			errx(3, "nobody wants it");
		break;
	}
	xcb_flush(c);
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
	sel = atom(drag ? "XdndSelection" : primary ? "PRIMARY" : "CLIPBOARD");
	prop = atom("CLIP");
	if (drag) {
		mask |= XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_BUTTON_MOTION;
		xcb_create_window(c, XCB_COPY_FROM_PARENT, win, s->root, 0, 0, 200, 100, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, 0,
		    XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK, (uint32_t[]){ s->white_pixel, mask });
		xcb_change_property(c, 0, win, XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 8, 4, own ? "drag" : "drop");
		if (!own)
			xcb_change_property(c, 0, win, atom("XdndAware"), XCB_ATOM_ATOM, 32, 1, &(uint32_t){ 5 });
		xcb_map_window(c, win);
	} else
		xcb_create_window(c, 0, win, s->root, 0, 0, 1, 1, 0, XCB_WINDOW_CLASS_INPUT_ONLY, 0, XCB_CW_EVENT_MASK, &mask);
	if (drag)
		;
	else if (own)
		xcb_set_selection_owner(c, win, sel, 0);
	else
		xcb_convert_selection(c, win, sel, atom(type), prop, 0);
	xcb_flush(c);
	while ((e = xcb_wait_for_event(c))) {
		p = (void *)e;
		if (drag)
			x_drag(s->root, e);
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
				goto out;
			break;
		case XCB_PROPERTY_NOTIFY:
			if (incr && p->atom == prop && p->state == XCB_PROPERTY_NEW_VALUE && x_get(prop, &incr) == 0)
				goto out;
			break;
		}
		free(e);
	}
	return;
out:
	if (drag)
		tell(from, "XdndFinished", (uint32_t[5]){ win, 1, atom("XdndActionCopy") });
}

/* Wayland */

static struct wl_display *d;
static struct wl_compositor *comp;
static struct wl_shm *shm;
static struct wl_seat *seat;
static struct xdg_wm_base *base;
static struct zxdg_decoration_manager_v1 *deco;
static struct wl_data_device_manager *man;
static struct zwp_primary_selection_device_manager_v1 *pman;
static struct wl_surface *surf;
static struct wl_data_device *device;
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
static void src_dropped(void *u, struct wl_data_source *s) {}
static void src_finished(void *u, struct wl_data_source *s) { fprintf(stderr, "finished 1\n"); done = 1; }
static void src_action(void *u, struct wl_data_source *s, uint32_t a) {}
static const struct wl_data_source_listener src = { src_target, src_send, src_cancelled, src_dropped, src_finished, src_action };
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

static struct wl_data_offer *over;

static void offered(void *u, struct wl_data_device *v, struct wl_data_offer *o) {}
static void
enter(void *u, struct wl_data_device *v, uint32_t n, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y, struct wl_data_offer *o)
{
	if ((over = o) == NULL || own)
		return;
	wl_data_offer_accept(o, n, type);
	wl_data_offer_set_actions(o, 1, 1);
}
static void leave(void *u, struct wl_data_device *v) { over = NULL; }
static void motion(void *u, struct wl_data_device *v, uint32_t t, wl_fixed_t x, wl_fixed_t y) {}
static void
drop(void *u, struct wl_data_device *v)
{
	w_get(over);
	wl_data_offer_finish(over);
	wl_display_roundtrip(d);
}

static void penter(void *u, struct wl_pointer *p, uint32_t n, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y) {}
static void pleave(void *u, struct wl_pointer *p, uint32_t n, struct wl_surface *s) {}
static void pmotion(void *u, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y) {}
static void
pbutton(void *u, struct wl_pointer *p, uint32_t n, uint32_t t, uint32_t b, uint32_t down)
{
	struct wl_data_source *s;

	if (!down || !own)
		return;
	s = wl_data_device_manager_create_data_source(man);
	wl_data_source_add_listener(s, &src, NULL);
	wl_data_source_offer(s, type);
	wl_data_source_set_actions(s, 1);
	wl_data_device_start_drag(device, s, surf, NULL, n);
}
static void paxis(void *u, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v) {}
static const struct wl_pointer_listener ptr = { penter, pleave, pmotion, pbutton, paxis };

static void selection(void *u, struct wl_data_device *v, struct wl_data_offer *o) { if (!own && !primary && !drag) w_get(o); }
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

static struct zwp_idle_inhibit_manager_v1 *idle;
static int film;

static void
global(void *u, struct wl_registry *r, uint32_t n, const char *i, uint32_t v)
{
#define BIND(p, t) if (strcmp(i, t.name) == 0) p = wl_registry_bind(r, n, &t, v < 3 ? v : 3)
	BIND(comp, wl_compositor_interface);
	BIND(shm, wl_shm_interface);
	BIND(seat, wl_seat_interface);
	BIND(base, xdg_wm_base_interface);
	BIND(deco, zxdg_decoration_manager_v1_interface);
	BIND(man, wl_data_device_manager_interface);
	BIND(idle, zwp_idle_inhibit_manager_v1_interface);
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
	struct xdg_toplevel *top;

	if ((d = wl_display_connect(NULL)) == NULL)
		errx(1, "no Wayland display");
	wl_registry_add_listener(wl_display_get_registry(d), &reg, NULL);
	wl_display_roundtrip(d);
	if (film) {
		zwp_idle_inhibit_manager_v1_create_inhibitor(idle, wl_compositor_create_surface(comp));
		while (wl_display_dispatch(d) >= 0)
			;
		return;
	}
	v = wl_data_device_manager_get_data_device(man, seat);
	pv = zwp_primary_selection_device_manager_v1_get_device(pman, seat);
	if (own && primary) {
		ps = zwp_primary_selection_device_manager_v1_create_source(pman);
		zwp_primary_selection_source_v1_add_listener(ps, &psrc, NULL);
		zwp_primary_selection_source_v1_offer(ps, type);
		zwp_primary_selection_device_v1_set_selection(pv, ps, 0);
	} else if (own && !drag) {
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
		top = xdg_surface_get_toplevel(x);
		zxdg_toplevel_decoration_v1_set_mode(zxdg_decoration_manager_v1_get_toplevel_decoration(deco, top), 2);
		xdg_toplevel_set_title(top, !drag ? "clip" : own ? "drag" : "drop");
		device = v;
		if (drag)
			wl_pointer_add_listener(wl_seat_get_pointer(seat), &ptr, NULL);
		wl_surface_commit(surf);
	}
	while (!done && wl_display_dispatch(d) >= 0)
		;
}

int
main(int argc, char **argv)
{
	FILE *f;

	if (argc == 3 && strcmp(argv[2], "awake") == 0) {
		film = 1;
		wayland();
		return 0;
	}
	if (argc < 5)
		errx(1, "see the source");
	signal(SIGPIPE, SIG_IGN);
	primary = strcmp(argv[2], "primary") == 0;
	drag = strcmp(argv[2], "drag") == 0;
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
