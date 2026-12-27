/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef IMPL_H
#define IMPL_H

#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include "kit.h"
#include "desk-client.h"
#include "wlr-layer-shell-client.h"
#include "xdg-shell-client.h"

#define nitems(a)	(sizeof(a) / sizeof((a)[0]))

struct box { int x0, y0, x1, y1; };

struct buf {
	struct wl_buffer *wl;
	cairo_surface_t *img;
	void	*mem;
	size_t	size;
	int	w, h, busy;
	struct box dirty;
};

struct ksurf {
	struct wl_surface *wl;
	struct xdg_surface *xdg;
	struct xdg_toplevel *top;
	struct xdg_popup *pop;
	struct zwlr_layer_surface_v1 *layer;
	struct wl_callback *frame;
	struct wl_output *out;
	struct buf buf[3];
	struct box damage;
	int	w, h, scale;
	uint32_t on;			/* bits of the screens */
	int	x, y;			/* a popup: from its parent's corner */
	int	margin;			/* a popup: room for the shadow */
	int	toolbar;		/* its height, as last told */
	int	opaque, ready, need, anim, dead, bottom, filled;	/* filled: maximised or full screen */
	struct kwin *win;
	void	(*draw)(struct ksurf *, cairo_t *);
	void	(*gone)(struct ksurf *);
	void	*u;
	struct ksurf *parent, *next;
};

struct seat {
	struct wl_seat *wl;
	struct wl_pointer *ptr;
	struct wl_keyboard *kbd;
	struct wl_touch *touch;
	struct ksurf *s;		/* under the pointer */
	struct ksurf *ks;		/* with the keyboard */
	double	x, y;
	uint32_t serial, enter;
	unsigned mods;
	int	cursor;
	struct kw *hover, *down, *over;
};

extern struct wl_display *dpy;
extern struct wl_compositor *compositor;
extern struct desk_app_v1 *desk;
extern struct seat seat;

void	start(const char *id, int app);
struct ksurf *surf_new(void (*draw)(struct ksurf *, cairo_t *));
void	surf_free(struct ksurf *);
void	surf_dirty(struct ksurf *, int x, int y, int w, int h);
void	surf_resize(struct ksurf *, int w, int h);
struct ksurf *surf_popup(struct ksurf *up, int x, int y, int w, int h, int margin,
	    int aw, int ah, uint32_t gravity, void (*draw)(struct ksurf *, cairo_t *));
void	set_cursor(int);
xkb_keysym_t latin(struct xkb_state *, xkb_keycode_t);

void	place(struct kw *, int x, int y, int w, int h);
struct kw *field_new(void (*enter)(struct kw *), void (*blur)(struct kw *), void *u);
void	win_cancel(struct kwin *);
void	paint(struct kw *, cairo_t *);
void	win_draw(struct ksurf *, cairo_t *);
void	win_layout(struct kwin *);
void	win_pointer(struct kwin *, struct kev *);
void	win_leave(struct kwin *);
void	win_key(struct kwin *, struct kev *);
void	win_active(struct kwin *, int);
void	win_frames(struct kwin *, uint32_t);
void	win_gone(struct kwin *);
int	win_scrolls(struct kwin *, double x, double y, int vert);
int	win_drag(struct kwin *, struct kev *);
int	win_toolbar(struct kwin *);
int	send_ev(struct kw *, struct kev *);

int	menu_open(void);
void	menu_pointer(struct ksurf *, struct kev *);
void	menu_key(struct kev *);
int	app_key(struct kev *);
void	app_front(struct kwin *, int gone);
void	drag_gone(struct ksurf *);
const char *app_icon(void);

struct zwp_primary_selection_device_manager_v1;
void	watch_out(int fd, void (*f)(int, void *), void *u);	/* k_watch() for writing */
void	clip_init(struct wl_data_device_manager *, struct zwp_primary_selection_device_manager_v1 *, struct wl_seat *);
void	clip_forget(void *);
char	**uri_parse(const char *);
void	*xmalloc(size_t);
char	*xstrdup(const char *);

#endif
