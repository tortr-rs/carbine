/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <sys/mman.h>
#include <dev/evdev/input-event-codes.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <wayland-cursor.h>
#include <xkbcommon/xkbcommon-compose.h>

#include "impl.h"
#include "cursor-shape-client.h"
#include "primary-selection-client.h"
#include "xdg-decoration-client.h"

struct ktimer {
	uint32_t at;
	int	ms, dead;
	int	(*f)(void *);
	void	*u;
	struct ktimer *next;
};
struct watch { int fd, events; void (*f)(int, void *); void *u; };

struct wl_display *dpy;
struct wl_compositor *compositor;
struct desk_app_v1 *desk;
struct seat seat;
struct kscreen *k_screens;
void (*k_screenschanged)(void);

static struct xdg_wm_base *wmbase;
static struct wl_shm *shm;
static struct zwlr_layer_shell_v1 *layershell;
static struct zxdg_decoration_manager_v1 *decoman;
static struct wp_cursor_shape_manager_v1 *shapes;
static struct wp_cursor_shape_device_v1 *shape;
static struct wl_data_device_manager *dataman;
static struct zwp_primary_selection_device_manager_v1 *primary;
static struct ksurf *surfs;
static struct ktimer *timers;
static struct watch *watches;
static int nwatch, done, nwins;
static const char *appid;

static struct xkb_context *xkb;
static struct xkb_keymap *keymap;
static struct xkb_state *kstate;
static struct xkb_compose_state *compose;
static int rate = 30, delay = 400;
static uint32_t held;
static struct ktimer *repeat;

/* v: px/ms after a flick; r: px left to go after a wheel */
static struct {
	double	vx, vy, rx, ry, dx, dy;
	uint32_t last, prev, stamp;
	int	src, stop;
	struct ktimer *t;
} sc;

void *
xmalloc(size_t n)
{
	void *p = calloc(1, n);

	if (p == NULL)
		err(1, NULL);
	return p;
}

char *
xstrdup(const char *s)
{
	char *p = strdup(s ? s : "");

	if (p == NULL)
		err(1, NULL);
	return p;
}

uint32_t
k_now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

struct ktimer *
k_timer(int ms, int (*f)(void *), void *u)
{
	struct ktimer *t = xmalloc(sizeof *t);

	*t = (struct ktimer){ .at = k_now() + ms, .ms = ms, .f = f, .u = u, .next = timers };
	return timers = t;
}

void
k_untimer(struct ktimer *t)
{
	if (t)
		t->dead = 1;
}

static int
run_timers(void)
{
	struct ktimer *t, **p;
	int left, wait = -1;
	uint32_t now = k_now();

	for (t = timers; t; t = t->next)
		if (!t->dead && (int32_t)(t->at - now) <= 0) {
			t->at = now + t->ms;
			if (!t->f(t->u))
				t->dead = 1;
		}
	now = k_now();
	for (p = &timers; (t = *p); ) {
		if (t->dead) {
			*p = t->next;
			free(t);
			continue;
		}
		left = MAX((int32_t)(t->at - now), 0);
		if (wait < 0 || left < wait)
			wait = left;
		p = &t->next;
	}
	return wait;
}

static void
watch(int fd, int events, void (*f)(int, void *), void *u)
{
	if ((watches = reallocarray(watches, nwatch + 1, sizeof *watches)) == NULL)
		err(1, NULL);
	watches[nwatch++] = (struct watch){ fd, events, f, u };
}

void k_watch(int fd, void (*f)(int, void *), void *u) { watch(fd, POLLIN, f, u); }
void watch_out(int fd, void (*f)(int, void *), void *u) { watch(fd, POLLOUT, f, u); }

void
k_unwatch(int fd)
{
	int i;

	for (i = 0; i < nwatch; i++)
		if (watches[i].fd == fd)
			watches[i] = watches[--nwatch];
}

int
k_spawn(char *const argv[])
{
	extern char **environ;
	posix_spawnattr_t a;
	sigset_t def;
	pid_t pid;
	int e;

	sigemptyset(&def);
	sigaddset(&def, SIGPIPE);
	sigaddset(&def, SIGCHLD);
	posix_spawnattr_init(&a);
	posix_spawnattr_setsigdefault(&a, &def);
	posix_spawnattr_setpgroup(&a, 0);
	posix_spawnattr_setflags(&a, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF);
	e = posix_spawnp(&pid, argv[0], NULL, &a, argv, environ);
	posix_spawnattr_destroy(&a);
	errno = e;
	return e ? -1 : 0;
}

/* buffers: each keeps its own dirty box, so what is still right is not redrawn */

static struct box
join(struct box a, struct box b)
{
	if (a.x1 <= a.x0)
		return b;
	if (b.x1 <= b.x0)
		return a;
	return (struct box){ MIN(a.x0, b.x0), MIN(a.y0, b.y0), MAX(a.x1, b.x1), MAX(a.y1, b.y1) };
}

static void
buf_free(struct buf *b)
{
	if (b->wl == NULL)
		return;
	wl_buffer_destroy(b->wl);
	cairo_surface_destroy(b->img);
	munmap(b->mem, b->size);
	*b = (struct buf){0};
}

static void
buf_release(void *u, struct wl_buffer *wl)
{
	((struct buf *)u)->busy = 0;
}

static const struct wl_buffer_listener buf_listener = { buf_release };

static void
buf_make(struct ksurf *s, struct buf *b)
{
	struct wl_shm_pool *pool;
	int fd, w = s->w * s->scale, h = s->h * s->scale;

	buf_free(b);
	b->size = (size_t)w * h * 4;
	if ((fd = shm_open(SHM_ANON, O_RDWR | O_CLOEXEC, 0600)) < 0 || ftruncate(fd, b->size) < 0)
		err(1, "shm");
	b->mem = mmap(NULL, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (b->mem == MAP_FAILED)
		err(1, "mmap");
	pool = wl_shm_create_pool(shm, fd, b->size);
	b->wl = wl_shm_pool_create_buffer(pool, 0, w, h, w * 4,
	    s->opaque ? WL_SHM_FORMAT_XRGB8888 : WL_SHM_FORMAT_ARGB8888);
	wl_shm_pool_destroy(pool);
	close(fd);
	wl_buffer_add_listener(b->wl, &buf_listener, b);
	b->img = cairo_image_surface_create_for_data(b->mem,
	    s->opaque ? CAIRO_FORMAT_RGB24 : CAIRO_FORMAT_ARGB32, w, h, w * 4);
	b->w = w;
	b->h = h;
	b->dirty = (struct box){ 0, 0, s->w, s->h };
}

/* surfaces */

static void
surf_frame(void *u, struct wl_callback *cb, uint32_t t)
{
	wl_callback_destroy(cb);
	((struct ksurf *)u)->frame = NULL;
}

static const struct wl_callback_listener frame_listener = { surf_frame };

static void
surf_paint(struct ksurf *s)
{
	struct buf *b;
	struct box d;
	cairo_t *cr;
	int i;

	if (s->anim) {
		s->anim = 0;
		if (s->win)
			win_frames(s->win, k_now());
	}
	if (s->need) {
		for (b = NULL, i = 0; i < 3; i++)
			if (!s->buf[i].busy && (b == NULL || s->buf[i].w == s->w * s->scale))
				b = &s->buf[i];
		if (b == NULL)
			return;
		if (b->w != s->w * s->scale || b->h != s->h * s->scale)
			buf_make(s, b);
		s->need = 0;
		d = b->dirty;
		cr = cairo_create(b->img);
		cairo_scale(cr, s->scale, s->scale);
		cairo_rectangle(cr, d.x0, d.y0, d.x1 - d.x0, d.y1 - d.y0);
		cairo_clip(cr);
		if (!s->opaque) {
			cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
			cairo_paint(cr);
			cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
		}
		s->draw(s, cr);
		cairo_destroy(cr);
		cairo_surface_flush(b->img);
		b->dirty = (struct box){0};
		b->busy = 1;
		wl_surface_set_buffer_scale(s->wl, s->scale);
		wl_surface_attach(s->wl, b->wl, 0, 0);
		d = s->damage;
		wl_surface_damage_buffer(s->wl, d.x0 * s->scale, d.y0 * s->scale,
		    (d.x1 - d.x0) * s->scale, (d.y1 - d.y0) * s->scale);
		s->damage = (struct box){0};
	}
	s->frame = wl_surface_frame(s->wl);
	wl_callback_add_listener(s->frame, &frame_listener, s);
	wl_surface_commit(s->wl);
	/* the title bar is drawn as one piece with the toolbar; only a window with contents can say so */
	if (s->top && desk && desk_app_v1_get_version(desk) >= 2 && (i = win_toolbar(s->win)) != s->toolbar)
		desk_app_v1_toolbar(desk, s->wl, s->toolbar = i);
}

void
surf_dirty(struct ksurf *s, int x, int y, int w, int h)
{
	struct box b = { MAX(x, 0), MAX(y, 0), MIN(x + w, s->w), MIN(y + h, s->h) };
	int i;

	if (b.x1 <= b.x0 || b.y1 <= b.y0)
		return;
	for (i = 0; i < 3; i++)
		s->buf[i].dirty = join(s->buf[i].dirty, b);
	s->damage = join(s->damage, b);
	s->need = 1;
}

void
surf_resize(struct ksurf *s, int w, int h)
{
	s->w = w;
	s->h = h;
	s->damage = (struct box){0};
	surf_dirty(s, 0, 0, w, h);
	if (s->win) {
		s->win->w = w;
		s->win->h = h;
		win_layout(s->win);
	}
}

static void
surf_setscale(struct ksurf *s, int n)
{
	if (n < 1 || n == s->scale)
		return;
	s->scale = n;
	if (s->win)
		s->win->scale = n;
	surf_dirty(s, 0, 0, s->w, s->h);
}

static struct kscreen *
out_find(struct wl_output *wl)
{
	struct kscreen *o;

	for (o = k_screens; o && o->wl != wl; o = o->next)
		;
	return o;
}

/* As sharp as the sharpest screen that it is on. */
static void
surf_rescale(struct ksurf *s)
{
	struct kscreen *o;
	int n = 0;

	if (wl_surface_get_version(s->wl) >= WL_SURFACE_PREFERRED_BUFFER_SCALE_SINCE_VERSION)
		return;
	for (o = k_screens; o; o = o->next)
		if (s->on & o->bit)
			n = MAX(n, o->scale);
	surf_setscale(s, n);
}

/* shortcut: whole scales only; fractional-scale-v1 when a screen needs 1.5 */
static void
surf_enter(void *u, struct wl_surface *wl, struct wl_output *out)
{
	struct ksurf *s = u;
	struct kscreen *o = out_find(out);

	s->out = out;
	if (o)
		s->on |= o->bit;
	surf_rescale(s);
}

static void
surf_left(void *u, struct wl_surface *wl, struct wl_output *out)
{
	struct ksurf *s = u;
	struct kscreen *o = out_find(out);

	if (o)
		s->on &= ~o->bit;
	if (s->out == out)	/* the other one that it is on, if any */
		for (o = k_screens; o; o = o->next)
			if (s->on & o->bit)
				s->out = o->wl;
	surf_rescale(s);
}

static void surf_pscale(void *u, struct wl_surface *wl, int32_t n) { surf_setscale(u, n); }
static void surf_ptransform(void *u, struct wl_surface *wl, uint32_t t) {}

static const struct wl_surface_listener surf_listener = {
	surf_enter, surf_left, surf_pscale, surf_ptransform
};

struct ksurf *
surf_new(void (*draw)(struct ksurf *, cairo_t *))
{
	struct ksurf *s = xmalloc(sizeof *s);

	s->wl = wl_compositor_create_surface(compositor);
	s->scale = k_screens ? k_screens->scale : 1;
	s->draw = draw;
	s->next = surfs;
	surfs = s;
	wl_surface_add_listener(s->wl, &surf_listener, s);
	return s;
}

/* off the screen now, freed by the loop: a callback of its own may be running */
static void touch_over(void);

void
surf_free(struct ksurf *s)
{
	if (s->dead)
		return;
	s->dead = 1;
	if (seat.s == s) {
		seat.s = NULL;
		seat.hover = seat.down = NULL;
		touch_over();	/* nobody will tell of it */
	}
	drag_gone(s);
	if (seat.ks == s)
		seat.ks = NULL;
	if (s->frame)
		wl_callback_destroy(s->frame);
	if (s->pop)
		xdg_popup_destroy(s->pop);
	if (s->top)
		xdg_toplevel_destroy(s->top);
	if (s->xdg)
		xdg_surface_destroy(s->xdg);
	if (s->layer)
		zwlr_layer_surface_v1_destroy(s->layer);
	wl_surface_destroy(s->wl);
}

static void
reap(void)
{
	struct ksurf *s, **p;
	int i;

	for (p = &surfs; (s = *p); ) {
		if (!s->dead) {
			p = &s->next;
			continue;
		}
		*p = s->next;
		for (i = 0; i < 3; i++)
			buf_free(&s->buf[i]);
		if (s->win)
			win_gone(s->win);
		free(s);
	}
}

static void
xdg_configure(void *u, struct xdg_surface *xdg, uint32_t serial)
{
	struct ksurf *s = u;

	xdg_surface_ack_configure(xdg, serial);
	if (!s->ready)
		surf_resize(s, s->w, s->h);
	s->ready = 1;
	if (!s->need)		/* or the compositor waits for the answer */
		wl_surface_commit(s->wl);
}

static const struct xdg_surface_listener xdg_listener = { xdg_configure };

static void
top_configure(void *u, struct xdg_toplevel *top, int32_t w, int32_t h, struct wl_array *st)
{
	struct ksurf *s = u;
	uint32_t *p;
	int active = 0;

	s->filled = 0;
	wl_array_for_each(p, st)
		if (*p == XDG_TOPLEVEL_STATE_ACTIVATED)
			active = 1;
		else if (*p == XDG_TOPLEVEL_STATE_MAXIMIZED || *p == XDG_TOPLEVEL_STATE_FULLSCREEN)
			s->filled = 1;
	if (w > 0 && h > 0) {
		if (s->win->fit && !s->filled)
			s->win->fit(s->win, &w, &h);
		if (w != s->w || h != s->h)
			surf_resize(s, w, h);
	}
	if (active != s->win->active)
		win_active(s->win, active);
}

static void
top_close(void *u, struct xdg_toplevel *top)
{
	struct ksurf *s = u;

	if (s->win->close)
		s->win->close(s->win);
	else
		k_close(s->win);
}

static void top_bounds(void *u, struct xdg_toplevel *t, int32_t w, int32_t h) {}
static void top_caps(void *u, struct xdg_toplevel *t, struct wl_array *a) {}

static const struct xdg_toplevel_listener top_listener = {
	top_configure, top_close, top_bounds, top_caps
};

static void
pop_configure(void *u, struct xdg_popup *p, int32_t x, int32_t y, int32_t w, int32_t h)
{
	struct ksurf *s = u;

	s->x = x;
	s->y = y;
}

static void
pop_done(void *u, struct xdg_popup *p)
{
	struct ksurf *s = u;

	if (s->gone)
		s->gone(s);
}

static void pop_repositioned(void *u, struct xdg_popup *p, uint32_t t) {}

static const struct xdg_popup_listener pop_listener = { pop_configure, pop_done, pop_repositioned };

static void
layer_configure(void *u, struct zwlr_layer_surface_v1 *l, uint32_t serial, uint32_t w, uint32_t h)
{
	struct ksurf *s = u;

	zwlr_layer_surface_v1_ack_configure(l, serial);
	if (!s->ready || (int)w != s->w || (int)h != s->h)
		surf_resize(s, w ? (int)w : s->w, h ? (int)h : s->h);
	s->ready = 1;
}

static void
layer_closed(void *u, struct zwlr_layer_surface_v1 *l)
{
	k_close(((struct ksurf *)u)->win);
}

static const struct zwlr_layer_surface_v1_listener layer_listener = {
	layer_configure, layer_closed
};

/*
 * It hangs on the box x y aw ah of its parent: to the right of a box, so that
 * a submenu can flip to the left, or down from a point, or up from it.
 */
struct ksurf *
surf_popup(struct ksurf *up, int x, int y, int w, int h, int margin, int aw, int ah,
    uint32_t gravity, void (*draw)(struct ksurf *, cairo_t *))
{
	struct ksurf *s = surf_new(draw);
	struct xdg_positioner *p = xdg_wm_base_create_positioner(wmbase);
	struct wl_region *r;

	s->w = w + 2 * margin;
	s->h = h + 2 * margin;
	s->margin = margin;
	s->scale = up->scale;
	s->parent = up;
	s->x = x + (aw > 1 ? aw : 0);
	s->y = gravity == XDG_POSITIONER_GRAVITY_TOP_RIGHT ? y - h : y;
	xdg_positioner_set_size(p, w, h);
	xdg_positioner_set_anchor_rect(p, x, y, MAX(aw, 1), MAX(ah, 1));
	xdg_positioner_set_anchor(p, aw > 1 ? XDG_POSITIONER_ANCHOR_TOP_RIGHT :
	    XDG_POSITIONER_ANCHOR_TOP_LEFT);
	xdg_positioner_set_gravity(p, gravity);
	xdg_positioner_set_constraint_adjustment(p,
	    (aw > 1 ? XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_X : 0) |
	    XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X |
	    XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y);
	s->xdg = xdg_wm_base_get_xdg_surface(wmbase, s->wl);
	xdg_surface_add_listener(s->xdg, &xdg_listener, s);
	s->pop = xdg_surface_get_popup(s->xdg, up->xdg, p);
	xdg_popup_add_listener(s->pop, &pop_listener, s);
	if (up->layer)
		zwlr_layer_surface_v1_get_popup(up->layer, s->pop);
	xdg_surface_set_window_geometry(s->xdg, margin, margin, w, h);
	r = wl_compositor_create_region(compositor);
	wl_region_add(r, margin, margin, w, h);
	wl_surface_set_input_region(s->wl, r);
	wl_region_destroy(r);
	xdg_popup_grab(s->pop, seat.wl, seat.serial);
	xdg_positioner_destroy(p);
	wl_surface_commit(s->wl);
	return s;
}

/* windows */

static struct kwin *
win_new(int w, int h)
{
	struct kwin *win = xmalloc(sizeof *win);

	win->s = surf_new(win_draw);
	win->s->win = win;
	win->w = win->s->w = w;
	win->h = win->s->h = h;
	win->scale = win->s->scale;
	return win;
}

struct kwin *
k_window(const char *title, int w, int h)
{
	struct kwin *win = win_new(w, h);
	struct ksurf *s = win->s;

	s->opaque = 1;
	s->xdg = xdg_wm_base_get_xdg_surface(wmbase, s->wl);
	xdg_surface_add_listener(s->xdg, &xdg_listener, s);
	s->top = xdg_surface_get_toplevel(s->xdg);
	xdg_toplevel_add_listener(s->top, &top_listener, s);
	xdg_toplevel_set_app_id(s->top, appid);
	xdg_toplevel_set_title(s->top, title);
	xdg_toplevel_set_min_size(s->top, 200, 120);
	if (decoman)
		zxdg_toplevel_decoration_v1_set_mode(
		    zxdg_decoration_manager_v1_get_toplevel_decoration(decoman, s->top),
		    ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
	wl_surface_commit(s->wl);
	nwins++;
	return win;
}

void
k_resize(struct kwin *win, int w, int h)
{
	if (!win->s->filled && (w != win->w || h != win->h))
		surf_resize(win->s, w, h);
}

struct kwin *
k_layer(const char *name, int layer, int edges, int w, int h, int zone, int keyboard)
{
	return k_layer_on(NULL, name, layer, edges, w, h, zone, keyboard);
}

struct kwin *
k_layer_on(struct kscreen *on, const char *name, int layer, int edges, int w, int h, int zone,
    int keyboard)
{
	struct kwin *win = win_new(w, h);
	struct ksurf *s = win->s;

	if (layershell == NULL)
		errx(1, "the compositor has no layer shell");
	s->layer = zwlr_layer_shell_v1_get_layer_surface(layershell, s->wl,
	    on ? on->wl : NULL, layer, name);
	zwlr_layer_surface_v1_add_listener(s->layer, &layer_listener, s);
	zwlr_layer_surface_v1_set_anchor(s->layer, edges);
	zwlr_layer_surface_v1_set_keyboard_interactivity(s->layer, keyboard);
	s->bottom = (edges & 3) == 2;
	k_layer_size(win, w, h, zone);
	return win;
}

void
k_layer_size(struct kwin *win, int w, int h, int zone)
{
	zwlr_layer_surface_v1_set_size(win->s->layer, w, h);
	zwlr_layer_surface_v1_set_exclusive_zone(win->s->layer, zone);
	wl_surface_commit(win->s->wl);
}

void
k_input(struct kwin *win, int x, int y, int w, int h)
{
	struct wl_region *r = wl_compositor_create_region(compositor);

	wl_region_add(r, x, y, w, h);
	wl_surface_set_input_region(win->s->wl, r);
	wl_region_destroy(r);
	win->s->need = 1;
}

const char *
k_output(struct kwin *win)
{
	struct kscreen *o = win->s->out ? out_find(win->s->out) : k_screens && !k_screens->next ? k_screens : NULL;

	return o ? o->name : "";
}

int
k_resolution(struct kwin *win, int *w, int *h)
{
	struct kscreen *o = win->s->out ? out_find(win->s->out) : k_screens;
	int i;

	for (i = 0; o && i < o->nmodes; i++)
		if (o->modes[i].now) {
			*w = o->modes[i].w;
			*h = o->modes[i].h;
			return 1;
		}
	return 0;
}

void
k_title(struct kwin *win, const char *t)
{
	if (win->s->top)
		xdg_toplevel_set_title(win->s->top, t);
}

void
k_close(struct kwin *win)
{
	if (win->s->dead)
		return;
	k_unpopup();
	if (win->s->top) {
		nwins--;
		app_front(win, 1);
	}
	surf_free(win->s);
}

int k_nwins(void) { return nwins; }

/* pointer */

void
set_cursor(int c)
{
	static const uint32_t shapeof[] = {
		WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT,
		WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT,
		WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_COL_RESIZE
	};
	static const char *names[][2] = {
		{ "default", "left_ptr" }, { "text", "xterm" }, { "col-resize", "left_side" }
	};
	static struct wl_cursor_theme *theme;
	static struct wl_surface *ws;
	static int scale;
	struct wl_cursor *cur;
	struct wl_cursor_image *im;

	if (c == seat.cursor || seat.s == NULL || seat.ptr == NULL)
		return;
	seat.cursor = c;
	if (shape) {
		wp_cursor_shape_device_v1_set_shape(shape, seat.enter, shapeof[c]);
		return;
	}
	if (theme == NULL || scale != seat.s->scale) {
		if (theme)
			wl_cursor_theme_destroy(theme);
		scale = seat.s->scale;
		theme = wl_cursor_theme_load(getenv("XCURSOR_THEME"), 24 * scale, shm);
	}
	if (theme == NULL || ((cur = wl_cursor_theme_get_cursor(theme, names[c][0])) == NULL &&
	    (cur = wl_cursor_theme_get_cursor(theme, names[c][1])) == NULL))
		return;
	if (ws == NULL)
		ws = wl_compositor_create_surface(compositor);
	im = cur->images[0];
	wl_surface_set_buffer_scale(ws, scale);
	wl_surface_attach(ws, wl_cursor_image_get_buffer(im), 0, 0);
	wl_surface_damage_buffer(ws, 0, 0, im->width, im->height);
	wl_surface_commit(ws);
	wl_pointer_set_cursor(seat.ptr, seat.enter, ws, im->hotspot_x / scale, im->hotspot_y / scale);
}

static void
pointer_send(struct kev *e)
{
	if (seat.s == NULL)
		return;
	e->x = seat.x;
	e->y = seat.y;
	e->mods = seat.mods;
	if (menu_open())
		menu_pointer(seat.s, e);
	else if (seat.s->win)
		win_pointer(seat.s->win, e);
}

static void
ptr_enter(void *u, struct wl_pointer *p, uint32_t serial, struct wl_surface *wl,
    wl_fixed_t x, wl_fixed_t y)
{
	struct kev e = { .type = KMOVE };

	seat.enter = serial;
	seat.cursor = -1;
	seat.s = wl ? wl_surface_get_user_data(wl) : NULL;
	seat.x = wl_fixed_to_double(x);
	seat.y = wl_fixed_to_double(y);
	set_cursor(KARROW);
	pointer_send(&e);
}

static void
ptr_leave(void *u, struct wl_pointer *p, uint32_t serial, struct wl_surface *wl)
{
	struct kev e = { .type = KLEAVE };

	if (seat.s && menu_open())
		menu_pointer(seat.s, &e);
	if (seat.s && seat.s->win)
		win_leave(seat.s->win);
	seat.s = NULL;
}

static void
ptr_motion(void *u, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y)
{
	struct kev e = { .type = KMOVE, .time = t };

	seat.x = wl_fixed_to_double(x);
	seat.y = wl_fixed_to_double(y);
	pointer_send(&e);
}

/* one finger; more do nothing */
static struct {
	enum { NOWHERE, RESTS, SCROLLS, PRESSES } state;
	int	id;
	uint32_t serial;
	double	x, y;
	struct ktimer *t;
} finger;

static void
ptr_button(void *u, struct wl_pointer *p, uint32_t serial, uint32_t t, uint32_t b, uint32_t st)
{
	static struct { uint32_t t; int button, n; double x, y; struct ksurf *s; } last;
	struct kev e = { .type = st ? KDOWN : KUP, .time = t };

	sc.vx = sc.vy = sc.rx = sc.ry = 0;
	if (st) {
		seat.serial = serial;
		e.button = b == BTN_LEFT ? 1 : b == BTN_MIDDLE ? 2 : b == BTN_RIGHT ? 3 : 0;
		if (e.button == 1 && seat.mods & KCTRL)
			e.button = 3;
		if (last.button == e.button && last.s == seat.s && t - last.t < 400 &&
		    fabs(last.x - seat.x) + fabs(last.y - seat.y) < (finger.state ? 24 : 6))
			last.n++;
		else
			last.n = 1;
		last.t = t;
		last.button = e.button;
		last.x = seat.x;
		last.y = seat.y;
		last.s = seat.s;
	} else
		e.button = last.button;
	e.clicks = last.n;
	pointer_send(&e);
}

static int
scroll_tick(void *u)
{
	struct kev e = { .type = KSCROLL };
	uint32_t now = k_now();
	double dt = MIN(now - sc.stamp, 50), k;

	sc.stamp = now;
	if (sc.rx || sc.ry) {
		k = fabs(sc.rx) + fabs(sc.ry) < 1 ? 1 : 1 - exp(-dt / 45);
		sc.rx -= e.dx = sc.rx * k;
		sc.ry -= e.dy = sc.ry * k;
	} else {
		e.dx = sc.vx * dt;
		e.dy = sc.vy * dt;
		k = exp(-dt / 325);
		sc.vx *= k;
		sc.vy *= k;
		if (fabs(sc.vx) + fabs(sc.vy) < 0.03)
			sc.vx = sc.vy = 0;
	}
	if (e.dx || e.dy)
		pointer_send(&e);
	if (sc.rx || sc.ry || sc.vx || sc.vy)
		return 1;
	sc.t = NULL;
	return 0;
}

static void
scroll_start(void)
{
	if (sc.t)
		return;
	sc.stamp = k_now();
	sc.t = k_timer(8, scroll_tick, NULL);
}

static void
ptr_axis(void *u, struct wl_pointer *p, uint32_t t, uint32_t axis, wl_fixed_t v)
{
	if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL)
		sc.dy += wl_fixed_to_double(v);
	else
		sc.dx += wl_fixed_to_double(v);
	sc.last = t;
}

static void
ptr_frame(void *u, struct wl_pointer *p)
{
	struct kev e = { .type = KSCROLL };
	double dt;

	if (sc.src != WL_POINTER_AXIS_SOURCE_FINGER && sc.src != WL_POINTER_AXIS_SOURCE_CONTINUOUS) {
		if (sc.dx || sc.dy) {
			sc.vx = sc.vy = 0;
			sc.rx += sc.dx * 4;
			sc.ry += sc.dy * 4;
			scroll_start();
		}
	} else if (sc.dx || sc.dy) {
		if (sc.t) {
			k_untimer(sc.t);
			sc.t = NULL;
			sc.vx = sc.vy = 0;
		}
		dt = CLAMP((double)(sc.last - sc.prev), 4, 100);
		sc.prev = sc.last;
		sc.vx = sc.vx * 0.4 + sc.dx / dt * 0.6;
		sc.vy = sc.vy * 0.4 + sc.dy / dt * 0.6;
		e.dx = sc.dx;
		e.dy = sc.dy;
		pointer_send(&e);
	}
	if (sc.stop) {
		if (sc.last - sc.prev > 60 || fabs(sc.vx) + fabs(sc.vy) < 0.1)
			sc.vx = sc.vy = 0;
		else
			scroll_start();
	}
	sc.dx = sc.dy = sc.stop = 0;
	sc.src = WL_POINTER_AXIS_SOURCE_WHEEL;
}

static void ptr_source(void *u, struct wl_pointer *p, uint32_t src) { sc.src = src; }

static void
ptr_stop(void *u, struct wl_pointer *p, uint32_t t, uint32_t axis)
{
	sc.stop = 1;
	sc.last = t;
}

static void ptr_discrete(void *u, struct wl_pointer *p, uint32_t axis, int32_t n) {}
static void ptr_120(void *u, struct wl_pointer *p, uint32_t axis, int32_t n) {}

static const struct wl_pointer_listener ptr_listener = {
	ptr_enter, ptr_leave, ptr_motion, ptr_button, ptr_axis, ptr_frame, ptr_source,
	ptr_stop, ptr_discrete, ptr_120
};

/*
 * touch: a tap is a click.  A finger that moves scrolls what can be scrolled that way, and is the
 * pointer with its button held for anything else, or when it has rested first.
 */

static void
touch_press(uint32_t t)
{
	k_untimer(finger.t);
	finger.t = NULL;
	finger.state = PRESSES;
	ptr_motion(NULL, NULL, t, wl_fixed_from_double(finger.x), wl_fixed_from_double(finger.y));
	ptr_button(NULL, NULL, finger.serial, t, BTN_LEFT, 1);
}

static int
touch_rested(void *u)
{
	finger.t = NULL;
	touch_press(k_now());
	return 0;
}

static void
touch_scroll(uint32_t t, double x, double y)
{
	sc.src = WL_POINTER_AXIS_SOURCE_FINGER;
	sc.dx = finger.x - x;
	sc.dy = finger.y - y;
	sc.last = t;
	finger.x = x;
	finger.y = y;
	ptr_frame(NULL, NULL);
}

static void
touch_down(void *u, struct wl_touch *wl, uint32_t serial, uint32_t t, struct wl_surface *s, int32_t id,
    wl_fixed_t x, wl_fixed_t y)
{
	int moving = sc.t != NULL;

	if (finger.state || s == NULL)
		return;
	seat.s = wl_surface_get_user_data(s);
	seat.x = finger.x = wl_fixed_to_double(x);
	seat.y = finger.y = wl_fixed_to_double(y);
	seat.cursor = -1;
	finger.id = id;
	finger.serial = serial;
	finger.state = RESTS;
	sc.vx = sc.vy = 0;
	sc.prev = t;
	if (menu_open() || seat.s->win == NULL || seat.s->layer)
		touch_press(t);
	else if (moving)	/* this stops it */
		finger.state = SCROLLS;
	else
		finger.t = k_timer(500, touch_rested, NULL);
}

static void
touch_over(void)
{
	k_untimer(finger.t);
	finger.t = NULL;
	finger.state = NOWHERE;
}

static void
touch_up(void *u, struct wl_touch *wl, uint32_t serial, uint32_t t, int32_t id)
{
	if (!finger.state || id != finger.id)
		return;
	if (finger.state == SCROLLS) {
		sc.src = WL_POINTER_AXIS_SOURCE_FINGER;
		sc.stop = 1;
		sc.last = t;
		ptr_frame(NULL, NULL);
		touch_over();
		return;
	}
	if (finger.state == RESTS)
		touch_press(t);
	ptr_button(NULL, NULL, serial, t, BTN_LEFT, 0);
	touch_over();
	ptr_leave(NULL, NULL, 0, NULL);
}

static void
touch_motion(void *u, struct wl_touch *wl, uint32_t t, int32_t id, wl_fixed_t fx, wl_fixed_t fy)
{
	double x = wl_fixed_to_double(fx), y = wl_fixed_to_double(fy), dx = fabs(x - finger.x), dy = fabs(y - finger.y);

	if (!finger.state || id != finger.id)
		return;
	if (finger.state == RESTS) {
		if (dx + dy < 10)
			return;
		if (seat.s && seat.s->win && win_scrolls(seat.s->win, finger.x, finger.y, dy > dx)) {
			k_untimer(finger.t);
			finger.t = NULL;
			finger.state = SCROLLS;
		} else
			touch_press(t);
	}
	if (finger.state == SCROLLS)
		touch_scroll(t, x, y);
	else
		ptr_motion(NULL, NULL, t, fx, fy);
}

static void
touch_cancel(void *u, struct wl_touch *wl)
{
	if (finger.state)
		ptr_leave(NULL, NULL, 0, NULL);
	touch_over();
}

static void touch_frame(void *u, struct wl_touch *wl) {}
static void touch_shape(void *u, struct wl_touch *wl, int32_t id, wl_fixed_t a, wl_fixed_t b) {}
static void touch_turn(void *u, struct wl_touch *wl, int32_t id, wl_fixed_t a) {}

static const struct wl_touch_listener touch_listener = {
	touch_down, touch_up, touch_motion, touch_frame, touch_cancel, touch_shape, touch_turn
};

/* keyboard */

/* shortcuts are Latin letters: on another layout, what the key is on the first Latin one */
xkb_keysym_t
latin(struct xkb_state *st, xkb_keycode_t code)
{
	xkb_keysym_t sym = xkb_state_key_get_one_sym(st, code);
	struct xkb_keymap *map = xkb_state_get_keymap(st);
	const xkb_keysym_t *v;
	xkb_layout_index_t l;

	if (sym > 0x7f)
		for (l = 0; l < xkb_keymap_num_layouts_for_key(map, code); l++)
			if (xkb_keymap_key_get_syms_by_level(map, code, l,
			    xkb_state_key_get_level(st, code, l), &v) == 1 && v[0] <= 0x7f)
				return v[0];
	return sym;
}

static void
key_send(uint32_t code)
{
	struct kev e = { .type = KKEY, .mods = seat.mods };
	enum xkb_compose_status st;

	e.sym = xkb_state_key_get_one_sym(kstate, code);
	xkb_state_key_get_utf8(kstate, code, e.text, sizeof e.text);
	if (compose && xkb_compose_state_feed(compose, e.sym) == XKB_COMPOSE_FEED_ACCEPTED) {
		st = xkb_compose_state_get_status(compose);
		if (st == XKB_COMPOSE_COMPOSING)
			return;
		if (st == XKB_COMPOSE_COMPOSED) {
			e.sym = xkb_compose_state_get_one_sym(compose);
			xkb_compose_state_get_utf8(compose, e.text, sizeof e.text);
		}
	}
	if (e.mods & (KCTRL | KSUPER))
		e.sym = latin(kstate, code);
	if (e.mods & (KCTRL | KSUPER) || (unsigned char)e.text[0] < ' ' || e.text[0] == 0x7f)
		e.text[0] = 0;
	if (menu_open())
		menu_key(&e);
	else if (seat.ks && seat.ks->win && !app_key(&e) && seat.ks)
		win_key(seat.ks->win, &e);
}

static int
key_repeat(void *u)
{
	repeat->ms = MAX(1000 / rate, 1);
	repeat->at = k_now() + repeat->ms;
	key_send(held);
	return 1;
}

static void
key_unrepeat(void)
{
	k_untimer(repeat);
	repeat = NULL;
}

static void
kbd_keymap(void *u, struct wl_keyboard *k, uint32_t fmt, int fd, uint32_t size)
{
	struct xkb_compose_table *t;
	const char *loc;
	char *s;

	s = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (s == MAP_FAILED)
		return;
	xkb_state_unref(kstate);
	xkb_keymap_unref(keymap);
	keymap = xkb_keymap_new_from_string(xkb, s, XKB_KEYMAP_FORMAT_TEXT_V1, 0);
	munmap(s, size);
	kstate = keymap ? xkb_state_new(keymap) : NULL;
	if (compose)
		return;
	if ((loc = getenv("LC_ALL")) == NULL && (loc = getenv("LC_CTYPE")) == NULL &&
	    (loc = getenv("LANG")) == NULL)
		loc = "en_US.UTF-8";
	if ((t = xkb_compose_table_new_from_locale(xkb, loc, 0)))
		compose = xkb_compose_state_new(t, 0);
}

static void
kbd_enter(void *u, struct wl_keyboard *k, uint32_t serial, struct wl_surface *wl, struct wl_array *a)
{
	seat.ks = wl ? wl_surface_get_user_data(wl) : NULL;
	if (seat.ks && seat.ks->layer)
		win_active(seat.ks->win, 1);
}

static void
kbd_leave(void *u, struct wl_keyboard *k, uint32_t serial, struct wl_surface *wl)
{
	if (seat.ks && seat.ks->layer)
		win_active(seat.ks->win, 0);
	seat.ks = NULL;
	key_unrepeat();
}

static void
kbd_key(void *u, struct wl_keyboard *k, uint32_t serial, uint32_t t, uint32_t key, uint32_t st)
{
	if (kstate == NULL)
		return;
	key += 8;
	if (st == WL_KEYBOARD_KEY_STATE_PRESSED) {
		seat.serial = serial;
		key_unrepeat();
		if (rate && xkb_keymap_key_repeats(keymap, key)) {
			held = key;
			repeat = k_timer(delay, key_repeat, NULL);
		}
		key_send(key);
	} else if (st == WL_KEYBOARD_KEY_STATE_RELEASED && key == held)
		key_unrepeat();
}

static void
kbd_mods(void *u, struct wl_keyboard *k, uint32_t serial, uint32_t dep, uint32_t lat,
    uint32_t lock, uint32_t group)
{
	static const struct { const char *name; int bit; } m[] = {
		{ XKB_MOD_NAME_SHIFT, KSHIFT }, { XKB_MOD_NAME_CTRL, KCTRL },
		{ XKB_MOD_NAME_ALT, KALT }, { XKB_MOD_NAME_LOGO, KSUPER }
	};
	size_t i;

	if (kstate == NULL)
		return;
	xkb_state_update_mask(kstate, dep, lat, lock, 0, 0, group);
	for (seat.mods = 0, i = 0; i < nitems(m); i++)
		if (xkb_state_mod_name_is_active(kstate, m[i].name, XKB_STATE_MODS_EFFECTIVE) > 0)
			seat.mods |= m[i].bit;
}

static void
kbd_repeat(void *u, struct wl_keyboard *k, int32_t r, int32_t d)
{
	rate = r;
	delay = d;
}

static const struct wl_keyboard_listener kbd_listener = {
	kbd_keymap, kbd_enter, kbd_leave, kbd_key, kbd_mods, kbd_repeat
};

static void
seat_caps(void *u, struct wl_seat *wl, uint32_t caps)
{
	if (caps & WL_SEAT_CAPABILITY_POINTER && seat.ptr == NULL) {
		seat.ptr = wl_seat_get_pointer(wl);
		wl_pointer_add_listener(seat.ptr, &ptr_listener, NULL);
		if (shapes)
			shape = wp_cursor_shape_manager_v1_get_pointer(shapes, seat.ptr);
	}
	if (caps & WL_SEAT_CAPABILITY_TOUCH && seat.touch == NULL) {
		seat.touch = wl_seat_get_touch(wl);
		wl_touch_add_listener(seat.touch, &touch_listener, NULL);
	}
	if (caps & WL_SEAT_CAPABILITY_KEYBOARD && seat.kbd == NULL) {
		seat.kbd = wl_seat_get_keyboard(wl);
		wl_keyboard_add_listener(seat.kbd, &kbd_listener, NULL);
	}
}

static void seat_name(void *u, struct wl_seat *wl, const char *name) {}
static const struct wl_seat_listener seat_listener = { seat_caps, seat_name };

/* globals */

static void
out_geom(void *u, struct wl_output *wl, int32_t x, int32_t y, int32_t w, int32_t h,
    int32_t sub, const char *make, const char *model, int32_t tr)
{
	struct kscreen *o = u;

	o->wmm = w;
	o->hmm = h;
}

/* all of them at first, later the one it changes to */
static void
out_mode(void *u, struct wl_output *wl, uint32_t f, int32_t w, int32_t h, int32_t hz)
{
	struct kscreen *o = u;
	struct kmode *m = NULL;
	int i, now = (f & WL_OUTPUT_MODE_CURRENT) != 0;

	for (i = 0; i < o->nmodes; i++) {
		if (o->modes[i].w == w && o->modes[i].h == h && o->modes[i].hz == hz)
			m = &o->modes[i];
		if (now)
			o->modes[i].now = 0;
	}
	if (m == NULL) {
		if ((m = reallocarray(o->modes, o->nmodes + 1, sizeof *m)) == NULL)
			err(1, NULL);
		o->modes = m;
		m += o->nmodes++;
	}
	*m = (struct kmode){ w, h, hz, (f & WL_OUTPUT_MODE_PREFERRED) != 0, now };
}

static void
out_done(void *u, struct wl_output *wl)
{
	if (k_screenschanged)
		k_screenschanged();
}

/* the surfaces on it get no new enter */
static void
out_scale(void *u, struct wl_output *wl, int32_t n)
{
	struct kscreen *o = u;
	struct ksurf *s;

	if (o->scale == n)
		return;
	o->scale = n;
	for (s = surfs; s; s = s->next)
		if (!s->dead)
			surf_rescale(s);
}

static void out_desc(void *u, struct wl_output *o, const char *s) {}

static void
out_name(void *u, struct wl_output *wl, const char *s)
{
	struct kscreen *o = u;

	strlcpy(o->name, s, sizeof o->name);
}

static const struct wl_output_listener out_listener = {
	out_geom, out_mode, out_done, out_scale, out_name, out_desc
};

static void
wm_ping(void *u, struct xdg_wm_base *b, uint32_t serial)
{
	xdg_wm_base_pong(b, serial);
}

static const struct xdg_wm_base_listener wm_listener = { wm_ping };

static void
reg_global(void *u, struct wl_registry *r, uint32_t name, const char *iface, uint32_t v)
{
	struct kscreen *o, *p;
	uint32_t used = 0;
	size_t i;
	const struct {
		const struct wl_interface *i;
		void	**p;
		uint32_t max;
	} want[] = {
		{ &wl_compositor_interface, (void **)&compositor, 6 },
		{ &wl_shm_interface, (void **)&shm, 1 },
		{ &wl_seat_interface, (void **)&seat.wl, 8 },
		{ &wl_data_device_manager_interface, (void **)&dataman, 3 },
		{ &zwp_primary_selection_device_manager_v1_interface, (void **)&primary, 1 },
		{ &xdg_wm_base_interface, (void **)&wmbase, 3 },
		{ &zwlr_layer_shell_v1_interface, (void **)&layershell, 4 },
		{ &zxdg_decoration_manager_v1_interface, (void **)&decoman, 1 },
		{ &wp_cursor_shape_manager_v1_interface, (void **)&shapes, 1 },
		{ &desk_app_v1_interface, u ? (void **)&desk : NULL, 2 },
	};

	for (i = 0; i < nitems(want); i++)
		if (strcmp(iface, want[i].i->name) == 0 && want[i].p && *want[i].p == NULL)
			*want[i].p = wl_registry_bind(r, name, want[i].i, MIN(v, want[i].max));
	if (strcmp(iface, "wl_output") == 0) {
		o = xmalloc(sizeof *o);
		o->wl = wl_registry_bind(r, name, &wl_output_interface, MIN(v, 4));
		o->id = name;
		o->scale = 1;
		for (p = k_screens; p; p = p->next)
			used |= p->bit;
		o->bit = ~used & (used + 1);
		o->next = k_screens;
		k_screens = o;
		wl_output_add_listener(o->wl, &out_listener, o);
	}
}

static void
reg_gone(void *u, struct wl_registry *r, uint32_t name)
{
	struct kscreen *o, **p;
	struct ksurf *s;

	for (p = &k_screens; (o = *p); p = &o->next)
		if (o->id == name) {
			*p = o->next;
			for (s = surfs; s; s = s->next) {
				if (s->out == o->wl)
					s->out = NULL;
				s->on &= ~o->bit;
				if (!s->dead)
					surf_rescale(s);
			}
			wl_output_destroy(o->wl);
			free(o->modes);
			free(o);
			if (k_screenschanged)
				k_screenschanged();
			return;
		}
}

static const struct wl_registry_listener reg_listener = { reg_global, reg_gone };

void
start(const char *id, int app)
{
	struct sigaction pipe = { .sa_handler = SIG_IGN };
	struct sigaction chld = { .sa_handler = SIG_IGN, .sa_flags = SA_NOCLDWAIT };

	appid = id;
	sigaction(SIGPIPE, &pipe, NULL);
	sigaction(SIGCHLD, &chld, NULL);
	if ((dpy = wl_display_connect(NULL)) == NULL)
		errx(1, "no Wayland display");
	xkb = xkb_context_new(0);
	wl_registry_add_listener(wl_display_get_registry(dpy), &reg_listener, app ? &appid : NULL);
	wl_display_roundtrip(dpy);
	if (compositor == NULL || shm == NULL || wmbase == NULL || seat.wl == NULL)
		errx(1, "the compositor lacks something basic");
	xdg_wm_base_add_listener(wmbase, &wm_listener, NULL);
	wl_seat_add_listener(seat.wl, &seat_listener, NULL);
	clip_init(dataman, primary, seat.wl);
	wl_display_roundtrip(dpy);
}

void k_init(const char *id) { start(id, 0); }
void k_quit(void) { done = 1; }

int
k_loop(void)
{
	static struct pollfd *p;
	static struct watch *w;
	struct ksurf *s;
	int i, j, n, wait;

	while (!done) {
		wait = run_timers();
		if (wl_display_dispatch_pending(dpy) < 0)
			return 1;
		reap();
		for (s = surfs; s; s = s->next)
			if (s->ready && !s->dead && s->frame == NULL && (s->need || s->anim))
				surf_paint(s);
		if (done)
			break;
		n = nwatch;
		if ((p = reallocarray(p, n + 1, sizeof *p)) == NULL || (w = reallocarray(w, n + 1, sizeof *w)) == NULL)
			err(1, NULL);
		if (wl_display_prepare_read(dpy) < 0)
			continue;
		p[0] = (struct pollfd){ wl_display_get_fd(dpy), POLLIN, 0 };
		if (wl_display_flush(dpy) < 0) {
			if (errno != EAGAIN) {
				wl_display_cancel_read(dpy);
				return 1;
			}
			p[0].events |= POLLOUT;
		}
		for (i = 0; i < n; i++) {
			w[i] = watches[i];
			p[i + 1] = (struct pollfd){ w[i].fd, w[i].events, 0 };
		}
		if (poll(p, n + 1, wait) < 0) {
			if (errno != EINTR)
				err(1, "poll");
			wl_display_cancel_read(dpy);
			continue;
		}
		if (p[0].revents & POLLIN) {
			if (wl_display_read_events(dpy) < 0)
				return 1;
		} else {
			wl_display_cancel_read(dpy);
			if (p[0].revents & (POLLHUP | POLLERR))
				return 1;
		}
		for (i = 0; i < n; i++)
			for (j = 0; p[i + 1].revents && j < nwatch; j++)
				/* the number may belong to another file by now */
				if (watches[j].fd == w[i].fd && watches[j].f == w[i].f && watches[j].u == w[i].u) {
					w[i].f(w[i].fd, w[i].u);
					break;
				}
	}
	wl_display_flush(dpy);
	return 0;
}
