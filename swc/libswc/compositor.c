/* swc: libswc/compositor.c
 *
 * Copyright (c) 2013-2020 Michael Forney
 *
 * Based in part upon compositor.c from weston, which is:
 *
 *     Copyright © 2010-2011 Intel Corporation
 *     Copyright © 2008-2011 Kristian Høgsberg
 *     Copyright © 2012 Collabora, Ltd.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "compositor.h"
#include "backend.h"
#include "data_device.h"
#include "event.h"
#include "gpu.h"
#include "internal.h"
#include "launch.h"
#include "output.h"
#include "paint.h"
#include "pointer.h"
#include "region.h"
#include "screen.h"
#include "seat.h"
#include "shm.h"
#include "surface.h"
#include "swc.h"
#include "touch.h"
#include "util.h"
#include "view.h"
#include "window.h"
#include "cursor/cursor_data.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <wld/wld.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#define CORNER 2 /* of a frame, where no line is drawn */
#define EDGE 6 /* where a window can be resized from outside */

struct target {
	struct wld_buffer *buffer; /* in the screen's pixels */
	pixman_image_t *image, *background, *overlay;
	struct gpu_screen *gpu;
	int32_t overlay_x, overlay_y;
	struct screen *screen;
	pixman_region32_t damage;
	struct view_handler view_handler;
	struct wl_listener screen_destroy_listener;
	bool pending; /* waits for the last frame to be shown */
	bool due;
	bool bars; /* a mirror: what is around the picture is to be painted */
};

static bool
handle_motion(struct pointer_handler *handler, uint32_t time, wl_fixed_t x,
              wl_fixed_t y);
static bool
handle_button(struct pointer_handler *handler, uint32_t time,
              struct button *button, uint32_t state);
static void
perform_update(void *data);
static void
paint_ghosts(pixman_image_t *dst, const struct swc_rectangle *screen);
static void
move_ghosts(void);
static void
leave_ghost(struct compositor_view *view);
static void
forget_ghosts(struct compositor_view *view);

static struct pointer_handler pointer_handler = {
    .motion = handle_motion,
    .button = handle_button,
};

struct swc_compositor swc_compositor = {
    .pointer_handler = &pointer_handler,
};

static struct {
	struct wl_list roots; /* top first */
	struct wl_list views; /* all visible ones, top first */
	pixman_region32_t damage, opaque;
	struct wl_listener swc_listener;
	struct wl_event_source *idle;
	struct wl_global *global;
	bool restacked;
	bool wm_pointer; /* the window manager took the last motion */

	uint32_t wanted; /* screens with surfaces that wait for a frame */
	int dim;
	bool locked;		  /* only the locker is seen and gets input */
	struct wl_client *locker; /* NULL: nobody is */
	struct swc_rectangle cursor;
	struct swc_frame_stats stats;
} compositor;

/* Targets {{{ */

static void
handle_screen_destroy(struct wl_listener *listener, void *data)
{
	struct target *target =
	    wl_container_of(listener, target, screen_destroy_listener);

	gpu_screen_free(target->gpu);
	pixman_image_unref(target->image);
	wld_buffer_unreference(target->buffer);
	if (target->background) {
		pixman_image_unref(target->background);
	}
	if (target->overlay) {
		pixman_image_unref(target->overlay);
	}
	pixman_region32_fini(&target->damage);
	free(target);
}

static struct target *
target_get(struct screen *screen)
{
	struct wl_listener *listener =
	    wl_signal_get(&screen->destroy_signal, &handle_screen_destroy);
	struct target *target;

	return listener ? wl_container_of(listener, target, screen_destroy_listener)
	                : NULL;
}

static void
schedule(void)
{
	if (!compositor.idle && swc.active) {
		compositor.idle =
		    wl_event_loop_add_idle(swc.event_loop, &perform_update, NULL);
	}
}

static void
handle_screen_frame(struct view_handler *handler, uint32_t time)
{
	struct target *target = wl_container_of(handler, target, view_handler);
	struct compositor_view *view;

	target->pending = false;
	gpu_shown(target->gpu);
	wl_list_for_each(view, &compositor.views, link)
	{
		if (view->base.screens & screen_mask(target->screen)) {
			view_frame(&view->base, time);
		}
	}
	if (target->due) {
		schedule();
	}
	move_ghosts();
	if (swc.manager->frame) {
		swc.manager->frame(time);
	}
}

static const struct view_handler_impl screen_view_handler = {
    .frame = handle_screen_frame,
};

static pixman_image_t *
buffer_image(struct wld_buffer *buffer)
{
	if (!wld_map(buffer)) {
		return NULL;
	}
	return pixman_image_create_bits_no_clear(
	    buffer->format == WLD_FORMAT_ARGB8888 ? PIXMAN_a8r8g8b8
	                                          : PIXMAN_x8r8g8b8,
	    buffer->width, buffer->height, buffer->map, buffer->pitch);
}

/* A buffer for the screen's mode, unless there is one already. */
static bool
target_resize(struct target *target)
{
	const struct mode *mode = &target->screen->planes.primary.mode;
	struct wld_buffer *buffer;
	pixman_image_t *image;

	if (target->buffer && target->buffer->width == mode->width &&
	    target->buffer->height == mode->height) {
		return true;
	}
	buffer = wld_create_buffer(swc.shm->context, mode->width, mode->height,
	                           WLD_FORMAT_XRGB8888, WLD_FLAG_MAP);
	if (!buffer) {
		return false;
	}
	if (!(image = buffer_image(buffer))) {
		wld_buffer_unreference(buffer);
		return false;
	}
	if (target->buffer) {
		gpu_screen_free(target->gpu);
		target->gpu = NULL;
		pixman_image_unref(target->image);
		wld_buffer_unreference(target->buffer);
	}
	target->buffer = buffer;
	target->image = image;
	return true;
}

bool
compositor_add_screen(struct screen *screen)
{
	struct target *target;

	if (!(target = calloc(1, sizeof(*target)))) {
		return false;
	}
	target->screen = screen;
	if (!target_resize(target)) {
		free(target);
		return false;
	}
	pixman_region32_init(&target->damage);
	target->view_handler.impl = &screen_view_handler;
	wl_list_insert(&screen->planes.primary.view.handlers,
	               &target->view_handler.link);
	target->screen_destroy_listener.notify = &handle_screen_destroy;
	wl_signal_add(&screen->destroy_signal, &target->screen_destroy_listener);

	return true;
}

static void
damage_box(const pixman_box32_t *box)
{
	if (box->x2 > box->x1 && box->y2 > box->y1) {
		pixman_region32_union_rect(&compositor.damage, &compositor.damage,
		                           box->x1, box->y1, box->x2 - box->x1,
		                           box->y2 - box->y1);
		schedule();
	}
}

/* All of it, whatever the views do. */
static void
damage_target(struct target *target)
{
	struct screen *from = target->screen;
	struct target *first;

	if (from->mirror) { /* its damage is in pixels of the first screen */
		from = wl_container_of(swc.screens.next, from, link);
		first = target_get(from);
		target->bars = true;
		pixman_region32_union_rect(&target->damage, &target->damage, 0, 0,
		                           first->buffer->width, first->buffer->height);
	} else {
		pixman_region32_union_rect(
		    &target->damage, &target->damage, from->base.geometry.x,
		    from->base.geometry.y, from->base.geometry.width,
		    from->base.geometry.height);
	}
	target->due = true;
}

static void
damage_all(void)
{
	struct screen *screen;

	wl_list_for_each(screen, &swc.screens, link)
	{
		struct swc_rectangle *g = &screen->base.geometry;

		damage_box(&(pixman_box32_t){g->x, g->y, g->x + g->width,
		                             g->y + g->height});
	}
}

/* }}} */

/* Lock {{{ */

static bool
shut_out(struct compositor_view *view)
{
	return compositor.locked &&
	       (!compositor.locker || !view->surface ||
	        wl_resource_get_client(view->surface->resource) !=
	            compositor.locker);
}

bool
compositor_locked(void)
{
	return compositor.locked;
}

struct compositor_view *
compositor_lock_view(void)
{
	struct compositor_view *view;

	wl_list_for_each(view, &compositor.roots, sibling)
	{
		if (view->visible && !shut_out(view)) {
			return view;
		}
	}
	return NULL;
}

/* }}} */

/* Painting {{{ */

/* Pixels of what is painted on to one of the desktop. */
static int zoom = 1;

static void
multiply(pixman_region32_t *region, int k)
{
	pixman_box32_t *b;
	pixman_region32_t big;
	int n;

	if (k == 1) {
		return;
	}
	pixman_region32_init(&big);
	for (b = pixman_region32_rectangles(region, &n); n--; ++b) {
		pixman_region32_union_rect(&big, &big, b->x1 * k, b->y1 * k,
		                           (b->x2 - b->x1) * k, (b->y2 - b->y1) * k);
	}
	pixman_region32_copy(region, &big);
	pixman_region32_fini(&big);
}

static void
to_pixels(pixman_region32_t *region, const struct swc_rectangle *screen)
{
	pixman_region32_translate(region, -screen->x, -screen->y);
	multiply(region, zoom);
}

/* The shadow of any rectangle is made of the corners and edges of this one. The
 * edges are single lines of it, repeated. */
struct swc_shadow {
	int reach, down;
	uint16_t alpha, line;
	pixman_image_t *all, *row, *column;
	struct swc_shadow *sharp; /* twice as big */
};

EXPORT struct swc_shadow *
swc_shadow_new(int reach, int down, int alpha, int line)
{
	struct swc_shadow *shadow = malloc(sizeof(*shadow));
	int c, n, x, y, stride;
	double f[4 * 128 + 1], s;
	uint8_t *p;

	if (!shadow) {
		return NULL;
	}
	reach = MAX(MIN(reach, 128), 2) & ~1; /* a8 images start at whole words */
	c = 2 * reach;
	n = 2 * c + 1;
	s = reach / 2.5 * M_SQRT2;
	*shadow = (struct swc_shadow){.reach = reach, .down = down,
	                              .alpha = alpha * 257, .line = line * 257};
	if (!(shadow->all = pixman_image_create_bits(PIXMAN_a8, n, n, NULL, 0))) {
		free(shadow);
		return NULL;
	}
	for (x = 0; x < n; ++x) {
		f[x] = (erf((x - reach + .5) / s) - erf((x - 3 * reach - .5) / s)) / 2;
	}
	p = (uint8_t *)pixman_image_get_data(shadow->all);
	stride = pixman_image_get_stride(shadow->all);
	for (y = 0; y < n; ++y) {
		for (x = 0; x < n; ++x) {
			p[y * stride + x] = 255 * f[x] * f[y] + .5;
		}
	}
	shadow->row = pixman_image_create_bits(PIXMAN_a8, n, 1,
	                                       (uint32_t *)(p + c * stride), stride);
	shadow->column = pixman_image_create_bits(PIXMAN_a8, 1, n,
	                                          (uint32_t *)(p + c), stride);
	pixman_image_set_repeat(shadow->row, PIXMAN_REPEAT_NORMAL);
	pixman_image_set_repeat(shadow->column, PIXMAN_REPEAT_NORMAL);
	return shadow;
}

static void
paint_shadow(pixman_image_t *dst, struct swc_shadow *shadow,
             const struct swc_rectangle *r, uint32_t alpha)
{
	if (zoom > 1) {
		if (!shadow->sharp) {
			shadow->sharp =
			    swc_shadow_new(2 * shadow->reach, 2 * shadow->down,
			                   shadow->alpha / 257, shadow->line / 257);
		}
		shadow = shadow->sharp ? shadow->sharp : shadow;
	}
	int reach = shadow->reach, c = 2 * reach, i, j, corner = CORNER * zoom;
	int w = (int)r->width - c, h = (int)r->height - c;
	int x[] = {r->x - reach, r->x + reach, r->x + reach + w};
	int y[] = {r->y - reach, r->y + reach, r->y + reach + h};
	int src[] = {0, c, c + 1}, sw[] = {c, w, c}, sh[] = {c, h, c};
	int x2 = r->x + (int)r->width, y2 = r->y + (int)r->height;
	pixman_color_t color = {.alpha = shadow->alpha * alpha / 255};
	pixman_color_t line = {.alpha = shadow->line * alpha / 255};
	/* the frame's picture has the round corners */
	pixman_box32_t lines[] = {
	    {r->x + corner, r->y - 1, x2 - corner, r->y},
	    {r->x - 1, r->y + corner, r->x, y2 + 1},
	    {x2, r->y + corner, x2 + 1, y2 + 1},
	    {r->x, y2, x2, y2 + 1},
	};
	pixman_image_t *black, *mask;

	if (w < 1 || h < 1 || !(black = pixman_image_create_solid_fill(&color))) {
		return;
	}
	for (j = 0; j < 3; ++j) {
		for (i = 0; i < 3; ++i) {
			if (i == 1 && j == 1) {
				continue;
			}
			mask = i == 1   ? shadow->column
			       : j == 1 ? shadow->row
			                : shadow->all;
			pixman_image_composite32(PIXMAN_OP_OVER, black, mask, dst, 0, 0,
			                         i == 1 ? 0 : src[i], j == 1 ? 0 : src[j],
			                         x[i], y[j] + shadow->down, sw[i], sh[j]);
		}
	}
	pixman_image_unref(black);
	pixman_image_fill_boxes(PIXMAN_OP_OVER, dst, &line, 4, lines);
}

static void
fill_box(pixman_image_t *dst, uint32_t argb, int x1, int y1, int x2, int y2)
{
	pixman_color_t color = {
	    .red = (argb >> 16 & 0xff) * 257,
	    .green = (argb >> 8 & 0xff) * 257,
	    .blue = (argb & 0xff) * 257,
	    .alpha = 0xffff,
	};

	if (x2 > x1 && y2 > y1) {
		pixman_image_fill_boxes(PIXMAN_OP_SRC, dst, &color, 1,
		                        &(pixman_box32_t){x1, y1, x2, y2});
	}
}

/* Frame and contents of a root view. */
static struct swc_rectangle
outer_rectangle(struct compositor_view *root)
{
	struct swc_rectangle r = root->base.geometry;

	r.y -= root->look.top;
	r.height += root->look.top;
	return r;
}

/* Where r goes when the root's look is applied. */
static struct swc_rectangle
placed(struct compositor_view *root, struct swc_rectangle r)
{
	struct swc_rectangle from = outer_rectangle(root), *to = &root->look.box;
	double sx, sy;
	int x2, y2;

	if (!root->look.scaled || !from.width || !from.height) {
		return r;
	}
	sx = (double)to->width / from.width;
	sy = (double)to->height / from.height;
	x2 = lround(to->x + (r.x + (int)r.width - from.x) * sx);
	y2 = lround(to->y + (r.y + (int)r.height - from.y) * sy);
	r.x = lround(to->x + (r.x - from.x) * sx);
	r.y = lround(to->y + (r.y - from.y) * sy);
	r.width = MAX(x2 - r.x, 1);
	r.height = MAX(y2 - r.y, 1);
	return r;
}

struct crop {
	double x, y, width, height;
};

/* Paint the part c of src, which covers r, where the root's look puts it. */
static void
paint_image(pixman_image_t *dst, pixman_op_t op, pixman_image_t *src,
            const struct crop *c, struct compositor_view *root,
            struct swc_rectangle r,
            const struct swc_rectangle *screen)
{
	struct swc_rectangle p = placed(root, r);
	bool scaled;
	pixman_image_t *mask = NULL;
	pixman_transform_t t;

	if (!r.width || !r.height) {
		return;
	}
	p.x = (p.x - screen->x) * zoom;
	p.y = (p.y - screen->y) * zoom;
	p.width *= zoom;
	p.height *= zoom;
	scaled = p.width != c->width || p.height != c->height || c->x || c->y;
	if (scaled) {
		pixman_transform_init_scale(
		    &t, pixman_double_to_fixed(c->width / p.width),
		    pixman_double_to_fixed(c->height / p.height));
		t.matrix[0][2] = pixman_double_to_fixed(c->x);
		t.matrix[1][2] = pixman_double_to_fixed(c->y);
		pixman_image_set_transform(src, &t);
		pixman_image_set_filter(src, PIXMAN_FILTER_BILINEAR, NULL, 0);
		pixman_image_set_repeat(src, PIXMAN_REPEAT_PAD);
	}
	if (root->look.alpha < 255) {
		mask = pixman_image_create_solid_fill(
		    &(pixman_color_t){.alpha = root->look.alpha * 257});
		op = PIXMAN_OP_OVER;
	}
	pixman_image_composite32(op, src, mask, dst, 0, 0, 0, 0, p.x, p.y, p.width,
	                         p.height);
	if (scaled) { /* the frame's image is used again */
		pixman_image_set_transform(src, NULL);
		pixman_image_set_filter(src, PIXMAN_FILTER_NEAREST, NULL, 0);
		pixman_image_set_repeat(src, PIXMAN_REPEAT_NONE);
	}
	if (mask) {
		pixman_image_unref(mask);
	}
}

static bool
plain(struct compositor_view *root)
{
	return !root->look.scaled && root->look.alpha == 255;
}

/* What the surface shows of its buffer: all of it, so that clients which draw
 * their own frame keep their shadow, but under our frame just the contents. */
static struct swc_rectangle
content_rectangle(struct compositor_view *view)
{
	struct swc_rectangle r = view->base.geometry;
	struct viewport v;

	if (!view->look.frame && view->base.buffer) {
		r.x -= view->buffer_offset_x;
		r.y -= view->buffer_offset_y;
		r.width = view->base.buffer->width;
		r.height = view->base.buffer->height;
		if (surface_viewport(view->surface, view->base.buffer, &v)) {
			r.width = v.width;
			r.height = v.height;
		}
	}
	return r;
}

/* In global coordinates, for views that are not scaled. */
static void
opaque_region(struct compositor_view *view, pixman_region32_t *region)
{
	struct swc_rectangle r = content_rectangle(view);
	struct viewport v;

	if (view->base.buffer->format == WLD_FORMAT_XRGB8888) {
		if (surface_viewport(view->surface, view->base.buffer, &v)) {
			r.width = MIN((int32_t)r.width, v.width);
			r.height = MIN((int32_t)r.height, v.height);
		}
		pixman_region32_init_rect(region, r.x, r.y, r.width, r.height);
		return;
	}
	pixman_region32_init(region);
	pixman_region32_copy(region, &view->surface->state.opaque);
	pixman_region32_translate(region,
	                          view->base.geometry.x - view->buffer_offset_x,
	                          view->base.geometry.y - view->buffer_offset_y);
	pixman_region32_intersect_rect(region, region, r.x, r.y, r.width,
	                               r.height);
}

/* The image, and the part of it, that covers content_rectangle(). */
static pixman_image_t *
content_image(struct compositor_view *view, struct swc_rectangle *r,
              struct crop *c)
{
	struct wld_buffer *b = view->base.buffer;
	int32_t x = MAX(view->buffer_offset_x, 0),
	        y = MAX(view->buffer_offset_y, 0);

	struct viewport v;
	double sx, sy;

	if (b && (view->surface->viewport || view->surface->state.scale > 1) &&
	    surface_viewport(view->surface, b, &v)) {
		if (!view->look.frame) {
			x = y = 0;
		} else if (x >= v.width || y >= v.height) {
			return NULL;
		}
		r->width = MIN((int32_t)r->width, v.width - x);
		r->height = MIN((int32_t)r->height, v.height - y);
		sx = v.w / v.width;
		sy = v.h / v.height;
		*c = (struct crop){v.x + x * sx, v.y + y * sy, r->width * sx,
		                   r->height * sy};
		return buffer_image(b);
	}
	*c = (struct crop){0, 0, r->width, r->height};
	if (!b || !view->look.frame) {
		return b ? buffer_image(b) : NULL;
	}
	if (x >= b->width || y >= b->height || !wld_map(b)) {
		return NULL;
	}
	r->width = MIN(r->width, b->width - x);
	r->height = MIN(r->height, b->height - y);
	*c = (struct crop){0, 0, r->width, r->height};
	return pixman_image_create_bits_no_clear(
	    b->format == WLD_FORMAT_ARGB8888 ? PIXMAN_a8r8g8b8 : PIXMAN_x8r8g8b8,
	    r->width, r->height,
	    (uint32_t *)((uint8_t *)b->map + y * b->pitch) + x, b->pitch);
}

/* Shadow and title bar; clip is in the target's coordinates. */
static void
paint_look(pixman_image_t *dst, struct compositor_view *view,
           pixman_region32_t *clip, const struct swc_rectangle *screen)
{
	struct compositor_look *look = &view->look;
	struct swc_rectangle o = placed(view, outer_rectangle(view)), f;
	pixman_region32_t around;
	struct crop c;

	o.x = (o.x - screen->x) * zoom;
	o.y = (o.y - screen->y) * zoom;
	o.width *= zoom;
	o.height *= zoom;
	if (look->shadow) {
		/* not under the window, but for its round corners */
		pixman_region32_init_rect(&around, o.x, o.y + 12 * zoom, o.width,
		                          MAX((int)o.height - 12 * zoom, 0));
		pixman_region32_subtract(&around, clip, &around);
		pixman_image_set_clip_region32(dst, &around);
		paint_shadow(dst, look->shadow, &o, look->alpha);
		pixman_region32_fini(&around);
	}
	if (look->frame) {
		f = outer_rectangle(view);
		f.height = look->top;
		pixman_image_set_clip_region32(dst, clip);
		c = (struct crop){0, 0, f.width * look->scale, f.height * look->scale};
		paint_image(dst, PIXMAN_OP_OVER, look->frame, &c, view, f, screen);
	}
}

static void
paint_view(struct target *target, struct compositor_view *view,
           pixman_region32_t *damage)
{
	const struct swc_rectangle *screen = &target->screen->base.geometry;
	struct compositor_view *root = compositor_view_root(view);
	struct swc_rectangle r = content_rectangle(view);
	pixman_region32_t clip, opaque;
	pixman_image_t *dst = target->image, *src;
	struct crop c;

	pixman_region32_init_with_extents(&clip, &view->extents);
	pixman_region32_intersect(&clip, &clip, damage);
	pixman_region32_subtract(&clip, &clip, &view->clip);
	to_pixels(&clip, screen);
	if (!pixman_region32_not_empty(&clip)) {
		goto done;
	}
	if (view == root) {
		paint_look(dst, view, &clip, screen);
	}
	if (!(src = content_image(view, &r, &c))) {
		goto done;
	}
	gpu_contents_use(&view->contents, view->base.buffer, src);
	if (plain(root)) {
		opaque_region(view, &opaque);
		to_pixels(&opaque, screen);
		pixman_region32_intersect(&opaque, &opaque, &clip);
		pixman_region32_subtract(&clip, &clip, &opaque);
		pixman_image_set_clip_region32(dst, &opaque);
		paint_image(dst, PIXMAN_OP_SRC, src, &c, root, r, screen);
		pixman_region32_fini(&opaque);
	}
	if (pixman_region32_not_empty(&clip)) {
		pixman_image_set_clip_region32(dst, &clip);
		paint_image(dst, PIXMAN_OP_OVER, src, &c, root, r, screen);
	}
	pixman_image_unref(src);
done:
	pixman_region32_fini(&clip);
}

static void
paint_views(struct target *target, pixman_region32_t *damage, bool layers,
            bool windows)
{
	struct compositor_view *view;

	wl_list_for_each_reverse(view, &compositor.views, link)
	{
		if (view->base.screens & screen_mask(target->screen) &&
		    !shut_out(view) &&
		    (compositor_view_root(view)->window ? windows : layers)) {
			paint_view(target, view, damage);
		}
	}
}

static void
paint_background(struct target *target, pixman_region32_t *region)
{
	int w = target->buffer->width, h = target->buffer->height;

	pixman_image_set_clip_region32(target->image, region);
	if (compositor.locked) {
		fill_box(target->image, 0xff000000, 0, 0, w, h);
	} else if (target->background) {
		pixman_image_composite32(PIXMAN_OP_SRC, target->background, NULL,
		                         target->image, 0, 0, 0, 0, 0, 0, w, h);
	} else {
		fill_box(target->image, 0xff5c6670, 0, 0, w, h);
	}
}

static void
paint_top(struct target *target)
{
	const struct swc_rectangle *g = &target->screen->base.geometry;
	struct view *cursor = swc.seat ? &swc.seat->pointer->cursor.view : NULL;
	pixman_image_t *src;
	pixman_transform_t t;
	int scale;

	if (!compositor.locked) {
		paint_ghosts(target->image, g);
	}
	if (target->overlay && !compositor.locked) {
		pixman_image_composite32(
		    PIXMAN_OP_OVER, target->overlay, NULL, target->image, 0, 0, 0, 0,
		    target->overlay_x, target->overlay_y,
		    pixman_image_get_width(target->overlay),
		    pixman_image_get_height(target->overlay));
	}
	if (cursor && cursor->buffer && !screen_cursor_plane(target->screen) &&
	    (src = buffer_image(swc.seat->pointer->cursor.buffer))) {
		scale = swc.seat->pointer->cursor.scale;
		if (scale != zoom) { /* it is half on another screen */
			pixman_transform_init_scale(
			    &t, pixman_double_to_fixed((double)scale / zoom),
			    pixman_double_to_fixed((double)scale / zoom));
			pixman_image_set_transform(src, &t);
		}
		pixman_image_composite32(PIXMAN_OP_OVER, src, NULL, target->image, 0, 0,
		                         0, 0, (cursor->geometry.x - g->x) * zoom,
		                         (cursor->geometry.y - g->y) * zoom,
		                         cursor->geometry.width * zoom,
		                         cursor->geometry.height * zoom);
		pixman_image_unref(src);
		compositor.cursor = cursor->geometry;
	}
}

/* What the first screen shows, as big as it goes. */
static void
copy_first(struct target *target, pixman_region32_t *damage)
{
	struct target *first =
	    target_get(wl_container_of(swc.screens.next, first->screen, link));
	int w = target->buffer->width, h = target->buffer->height;
	int fw = first->buffer->width, fh = first->buffer->height, x, y, n;
	double k = MIN((double)w / fw, (double)h / fh);
	int sw = lround(fw * k), sh = lround(fh * k);
	pixman_region32_t clip;
	pixman_transform_t t;
	pixman_box32_t *b;

	x = (w - sw) / 2;
	y = (h - sh) / 2;
	pixman_region32_init(&clip);
	for (b = pixman_region32_rectangles(damage, &n); n--; ++b) {
		/* a pixel more: the filter looks at its neighbours */
		int x1 = floor(b->x1 * k) - 1, y1 = floor(b->y1 * k) - 1;

		pixman_region32_union_rect(&clip, &clip, x + x1, y + y1,
		                           ceil(b->x2 * k) + 1 - x1,
		                           ceil(b->y2 * k) + 1 - y1);
	}
	pixman_region32_intersect_rect(&clip, &clip, x, y, sw, sh);
	pixman_region32_copy(damage, &clip);
	pixman_image_set_clip_region32(target->image, &clip);
	if (k != 1) {
		pixman_transform_init_scale(&t, pixman_double_to_fixed(1 / k),
		                            pixman_double_to_fixed(1 / k));
		pixman_image_set_transform(first->image, &t);
		pixman_image_set_filter(first->image, PIXMAN_FILTER_BILINEAR, NULL, 0);
		pixman_image_set_repeat(first->image, PIXMAN_REPEAT_PAD);
	}
	pixman_image_set_clip_region32(first->image, NULL);
	pixman_image_composite32(PIXMAN_OP_SRC, first->image, NULL, target->image, 0,
	                         0, 0, 0, x, y, sw, sh);
	if (k != 1) {
		pixman_image_set_transform(first->image, NULL);
		pixman_image_set_filter(first->image, PIXMAN_FILTER_NEAREST, NULL, 0);
		pixman_image_set_repeat(first->image, PIXMAN_REPEAT_NONE);
	}
	if (target->bars) {
		target->bars = false;
		pixman_region32_fini(&clip);
		pixman_region32_init_rect(&clip, 0, 0, w, h);
		pixman_region32_copy(damage, &clip);
		pixman_region32_init_rect(&clip, x, y, sw, sh);
		pixman_region32_subtract(&clip, damage, &clip);
		pixman_image_set_clip_region32(target->image, &clip);
		fill_box(target->image, 0xff000000, 0, 0, w, h);
	}
	pixman_region32_fini(&clip);
}

/* Compose the damage, and turn it into pixels of the target. */
static void
paint(struct target *target, pixman_region32_t *damage)
{
	const struct swc_rectangle *g = &target->screen->base.geometry;
	pixman_region32_t background;
	int dim = compositor.locked ? 0 : compositor.dim;

	zoom = target->screen->base.scale;
	pixman_region32_init(&background);
	pixman_region32_subtract(&background, damage, &compositor.opaque);
	to_pixels(&background, g);
	paint_background(target, &background);
	pixman_region32_fini(&background);

	/* what is dimmed goes below the windows */
	if (dim) {
		paint_views(target, damage, true, false);
		pixman_region32_init(&background);
		pixman_region32_copy(&background, damage);
		to_pixels(&background, g);
		pixman_image_set_clip_region32(target->image, &background);
		pixman_region32_fini(&background);
		pixman_image_fill_boxes(
		    PIXMAN_OP_OVER, target->image,
		    &(pixman_color_t){.alpha = dim * 257}, 1,
		    &(pixman_box32_t){0, 0, target->buffer->width,
		                      target->buffer->height});
	}
	paint_views(target, damage, !dim, true);
	to_pixels(damage, g);
	pixman_image_set_clip_region32(target->image, damage);
	paint_top(target);
}

static void
update_screen(struct target *target)
{
	struct target *other;
	struct screen *screen;
	struct swc_rectangle whole = target->screen->base.geometry;
	pixman_region32_t damage;
	struct timespec t0, t1;
	uint32_t us;

	clock_gettime(CLOCK_MONOTONIC, &t0);
	pixman_region32_init(&damage);
	if (target->screen->mirror) { /* its damage is in the first one's pixels */
		screen = wl_container_of(swc.screens.next, screen, link);
		other = target_get(screen);
		whole = (struct swc_rectangle){0, 0, other->buffer->width,
		                               other->buffer->height};
	}
	do {
		pixman_region32_copy(&damage, &target->damage);
		gpu_begin(&target->gpu, target->image, &damage, &whole);
		if (target->screen->mirror) {
			/* the GPU has several frames, and each is new once */
			target->bars |=
			    pixman_region32_contains_rectangle(
			        &damage, &(pixman_box32_t){0, 0, whole.width,
			                                   whole.height}) ==
			    PIXMAN_REGION_IN;
			copy_first(target, &damage);
		} else {
			paint(target, &damage);
		}
	} while (!gpu_end(target->gpu, &target->screen->planes.primary.gpu_frame));
	if (target->screen->link.prev == &swc.screens) {
		wl_list_for_each(screen, &swc.screens, link)
		{
			if (screen->mirror && (other = target_get(screen))) {
				pixman_region32_union(&other->damage, &other->damage,
				                      &damage);
			}
		}
	}
	if (target->pending) { /* it is for a picture, and is shown after that */
		target->due = true;
		pixman_region32_fini(&damage);
		return;
	}
	gpu_shows(target->gpu);
	pixman_region32_clear(&target->damage);

	target->pending = true;
	switch (swc.backend->present(&target->screen->planes.primary,
	                             target->buffer, &damage)) {
	case 0:
		break;
	case -EACCES:
		/* The session is being deactivated, but the signal from swc-launch
		 * has not come yet. */
		swc_deactivate();
		break;
	default: /* once more, a frame later */
		gpu_not_shown(target->gpu);
		damage_target(target);
		backend_frame_later(&target->screen->planes.primary);
	}
	pixman_region32_fini(&damage);

	clock_gettime(CLOCK_MONOTONIC, &t1);
	us = (t1.tv_sec - t0.tv_sec) * 1000000 + (t1.tv_nsec - t0.tv_nsec) / 1000;
	++compositor.stats.frames;
	compositor.stats.total_us += us;
	compositor.stats.max_us = MAX(compositor.stats.max_us, us);
}

/* }}} */

/* Stack {{{ */

static void
flatten(struct compositor_view *view)
{
	struct compositor_view *child;
	int pass;

	if (!view->visible) {
		return;
	}
	for (pass = 0; pass < 3; ++pass) { /* popups, above, below */
		if (pass == 2) {
			wl_list_insert(compositor.views.prev, &view->link);
		}
		wl_list_for_each(child, &view->children, sibling)
		{
			if (pass == (child->popup ? 0 : child->below ? 2 : 1)) {
				flatten(child);
			}
		}
	}
}

static void
restack(void)
{
	struct compositor_view *view, *tmp;

	if (!compositor.restacked) {
		return;
	}
	compositor.restacked = false;
	wl_list_for_each_safe(view, tmp, &compositor.views, link)
	{
		wl_list_remove(&view->link);
		wl_list_init(&view->link);
	}
	wl_list_for_each(view, &compositor.roots, sibling) flatten(view);
}

struct compositor_view *
compositor_view_root(struct compositor_view *view)
{
	while (view->parent) {
		view = view->parent;
	}
	return view;
}

static void
update_extents(struct compositor_view *view)
{
	struct compositor_view *root = compositor_view_root(view);
	struct swc_rectangle r = placed(root, content_rectangle(view)), o;
	int m;

	view->extents = (pixman_box32_t){r.x, r.y, r.x + (int)r.width,
	                                 r.y + (int)r.height};
	if (view != root) {
		return;
	}
	o = placed(root, outer_rectangle(root));
	m = view->look.shadow ? view->look.shadow->reach + view->look.shadow->down
	                      : 0;
	view->extents.x1 = MIN(view->extents.x1, o.x - m);
	view->extents.y1 = MIN(view->extents.y1, o.y - m);
	view->extents.x2 = MAX(view->extents.x2, o.x + (int)o.width + m);
	view->extents.y2 = MAX(view->extents.y2, o.y + (int)o.height + m);
}

static void
update_screens(struct compositor_view *view)
{
	const pixman_box32_t *e = &view->extents;
	struct screen *screen;
	uint32_t screens = 0;

	if (view->visible) {
		wl_list_for_each(screen, &swc.screens, link)
		{
			const struct swc_rectangle *g = &screen->base.geometry;

			if (e->x1 < g->x + (int)g->width && e->x2 > g->x &&
			    e->y1 < g->y + (int)g->height && e->y2 > g->y) {
				screens |= screen_mask(screen);
			}
		}
	}
	view_set_screens(&view->base, screens);
}

/* Damage where the view was and where it is. */
static void
changed(struct compositor_view *view)
{
	if (view->visible) {
		damage_box(&view->extents);
	}
	update_extents(view);
	if (view->visible) {
		damage_box(&view->extents);
	}
	update_screens(view);
}

static void
changed_tree(struct compositor_view *view)
{
	struct compositor_view *child;

	changed(view);
	wl_list_for_each(child, &view->children, sibling) changed_tree(child);
}

static void
leave_screen(struct compositor_view *view, uint32_t mask)
{
	struct compositor_view *child;

	view_set_screens(&view->base, view->base.screens & ~mask);
	wl_list_for_each(child, &view->children, sibling)
	    leave_screen(child, mask);
}

void
compositor_leave_screen(struct screen *screen)
{
	struct compositor_view *view;

	wl_list_for_each(view, &compositor.roots, sibling)
	    leave_screen(view, screen_mask(screen));
}

void
compositor_place_screens(void)
{
	struct compositor_view *view;
	struct screen *screen;
	struct target *target;

	wl_list_for_each(view, &compositor.roots, sibling) changed_tree(view);
	wl_list_for_each(screen, &swc.screens, link)
	{
		if ((target = target_get(screen))) {
			if (!target_resize(target)) {
				ERROR("No memory for %s\n", screen->base.name);
			}
			pixman_region32_clear(&target->damage);
			damage_target(target);
		}
	}
	schedule();
}

static void
update_visible(struct compositor_view *view)
{
	struct compositor_view *child;
	bool visible = view->shown && (!view->parent || view->parent->visible);

	if (visible != view->visible) {
		if (!visible) {
			if (!view->shown) {
				leave_ghost(view);
			}
			damage_box(&view->extents);
		}
		view->visible = visible;
		compositor.restacked = true;
		changed(view);
		if (compositor.locked) {
			window_update_focus();
		}
	}
	wl_list_for_each(child, &view->children, sibling) update_visible(child);
}

/* Put view at the front or back of its layer, or of its siblings. */
static void
insert_view(struct compositor_view *view, bool front)
{
	struct wl_list *list =
	    view->parent ? &view->parent->children : &compositor.roots;
	struct wl_list *pos = list;
	struct compositor_view *other;

	wl_list_remove(&view->sibling);
	wl_list_for_each(other, list, sibling)
	{
		if (front ? other->stack_layer <= view->stack_layer
		          : other->stack_layer < view->stack_layer) {
			break;
		}
		pos = &other->sibling;
	}
	wl_list_insert(pos, &view->sibling);
	compositor.restacked = true;
	if (view->visible) {
		changed_tree(view);
	}
}

void
compositor_view_raise(struct compositor_view *view)
{
	insert_view(view, true);
}

void
compositor_view_lower(struct compositor_view *view)
{
	insert_view(view, false);
}

void
compositor_view_set_stack_layer(struct compositor_view *view, uint32_t layer)
{
	if (view->stack_layer != layer) {
		view->stack_layer = layer;
		insert_view(view, true);
	}
}

/* }}} */

/* Views {{{ */

static bool
update(struct view *base)
{
	struct compositor_view *view = (void *)base;
	pixman_region32_t *damage = &view->surface->state.damage, pixels;
	struct wld_buffer *b = base->buffer;
	int scale = view->surface->state.scale;

	if (view->surface->viewport || !b) {
		gpu_contents_damage(&view->contents, NULL);
	} else {
		pixman_region32_init(&pixels);
		pixman_region32_intersect_rect(&pixels, damage, 0, 0, b->width / scale,
		                               b->height / scale);
		multiply(&pixels, scale);
		gpu_contents_damage(&view->contents, &pixels);
		pixman_region32_fini(&pixels);
	}
	if (view->visible && pixman_region32_not_empty(damage)) {
		if (compositor_view_root(view)->look.scaled) {
			damage_box(&view->extents);
		} else {
			pixman_region32_translate(
			    damage, view->base.geometry.x - view->buffer_offset_x,
			    view->base.geometry.y - view->buffer_offset_y);
			pixman_region32_union(&compositor.damage, &compositor.damage,
			                      damage);
		}
	}
	pixman_region32_clear(damage);
	if (!view->visible) {
		return false;
	}
	/* even with no damage, for the frame callback */
	compositor.wanted |= view->base.screens;
	schedule();

	return true;
}

static int
attach(struct view *base, struct wld_buffer *buffer)
{
	struct compositor_view *view = (void *)base;
	struct surface *s = view->surface;
	uint32_t width = buffer ? buffer->width : 0,
	         height = buffer ? buffer->height : 0;
	int32_t x = 0, y = 0;
	struct viewport v;

	if (buffer && surface_viewport(s, buffer, &v)) {
		width = v.width;
		height = v.height;
	}

	if (buffer && s->has_window_geometry) {
		x = s->window_x;
		y = s->window_y;
		width = s->window_width;
		height = s->window_height;
	}
	if (!buffer) { /* that takes it off the screen */
		leave_ghost(view);
	}
	if (x != view->buffer_offset_x || y != view->buffer_offset_y) {
		view->buffer_offset_x = x;
		view->buffer_offset_y = y;
		view->moved = true;
	}
	view_set_size(&view->base, width, height);

	return 0;
}

/* The new buffer is in place. */
static void
handle_attached(struct view_handler *handler)
{
	struct compositor_view *view = wl_container_of(handler, view, handler);
	pixman_box32_t old = view->extents;

	update_extents(view);
	if (memcmp(&old, &view->extents, sizeof(old)) != 0 || view->moved) {
		view->moved = false;
		if (view->visible) {
			damage_box(&old);
		}
		changed_tree(view);
	}
}

static const struct view_handler_impl attached_handler = {
    .attach = handle_attached,
};

static bool
move(struct view *base, int32_t x, int32_t y)
{
	struct compositor_view *view = (void *)base, *child;
	int32_t dx = x - base->geometry.x, dy = y - base->geometry.y;

	if (!view_set_position(base, x, y)) {
		return true;
	}
	changed(view);
	wl_list_for_each(child, &view->children, sibling)
	{
		view_move(&child->base, child->base.geometry.x + dx,
		          child->base.geometry.y + dy);
	}

	return true;
}

static const struct view_impl view_impl = {
    .update = update,
    .attach = attach,
    .move = move,
};

struct compositor_view *
compositor_create_view(struct surface *surface)
{
	struct compositor_view *view;

	if (!(view = calloc(1, sizeof(*view)))) {
		return NULL;
	}
	view_initialize(&view->base, &view_impl);
	view->surface = surface;
	view->stack_layer = STACK_LAYER_NORMAL;
	view->look.alpha = 255;
	view->look.scale = 1;
	pixman_region32_init(&view->clip);
	wl_signal_init(&view->destroy_signal);
	wl_list_init(&view->children);
	wl_list_init(&view->link);
	wl_list_init(&view->sibling);
	view->handler.impl = &attached_handler;
	wl_list_insert(&view->base.handlers, &view->handler.link);
	insert_view(view, true);
	surface_set_view(surface, &view->base);

	return view;
}

void
compositor_view_destroy(struct compositor_view *view)
{
	struct compositor_view *child, *tmp;

	/* the focus moves on in here, and takes listeners away */
	wl_signal_emit_mutable(&view->destroy_signal, NULL);
	compositor_view_hide(view);
	wl_list_for_each_safe(child, tmp, &view->children, sibling)
	    compositor_view_set_parent(child, NULL);
	surface_set_view(view->surface, NULL);
	view_finalize(&view->base);
	if (view->look.frame) {
		pixman_image_unref(view->look.frame);
	}
	gpu_contents_free(&view->contents);
	pixman_region32_fini(&view->clip);
	wl_list_remove(&view->sibling);
	wl_list_remove(&view->link);
	free(view);
}

struct compositor_view *
compositor_view(struct view *view)
{
	return view && view->impl == &view_impl ? (struct compositor_view *)view
	                                        : NULL;
}

void
compositor_view_set_parent(struct compositor_view *view,
                           struct compositor_view *parent)
{
	view->parent = parent;
	if (!parent) {
		view->shown = false;
	}
	insert_view(view, true);
	update_visible(view);
}

void
compositor_view_show(struct compositor_view *view)
{
	view->shown = true;
	update_visible(view);
}

void
compositor_view_hide(struct compositor_view *view)
{
	forget_ghosts(view);
	view->shown = false;
	update_visible(view);
}

static struct compositor_view *
part_at(int32_t x, int32_t y, enum swc_part *part)
{
	struct compositor_view *view;
	struct swc_rectangle r;

	restack();
	wl_list_for_each(view, &compositor.views, link)
	{
		if (view->ghost || shut_out(view) ||
		    compositor_view_root(view)->look.scaled) {
			continue;
		}
		r = content_rectangle(view);
		if (rectangle_contains_point(&r, x, y) &&
		    pixman_region32_contains_point(
		        &view->surface->state.input,
		        x - view->base.geometry.x + view->buffer_offset_x,
		        y - view->base.geometry.y + view->buffer_offset_y, NULL)) {
			*part = SWC_PART_CONTENTS;
			return view;
		}
		if (!view->look.frame) {
			continue;
		}
		r = outer_rectangle(view);
		if (rectangle_contains_point(&r, x, y)) {
			*part = SWC_PART_FRAME;
			return view;
		}
		r.x -= EDGE;
		r.y -= EDGE;
		r.width += 2 * EDGE;
		r.height += 2 * EDGE;
		if (rectangle_contains_point(&r, x, y)) {
			*part = SWC_PART_EDGE;
			return view;
		}
	}

	return NULL;
}

struct compositor_view *
compositor_view_at(int32_t x, int32_t y)
{
	enum swc_part part;
	struct compositor_view *view = part_at(x, y, &part);

	return view && part == SWC_PART_CONTENTS ? view : NULL;
}

/* }}} */

/* Ghosts {{{ */

/* What has left the screen, or comes back to it, as a picture in motion. */
struct ghost {
	struct wl_list link;
	pixman_image_t *image;
	int scale; /* its pixels to one of the desktop */
	pixman_box32_t box, now;
	pixman_region32_t clip;       /* what was above it */
	struct swc_rectangle into;    /* genie: the place in the dock */
	struct compositor_view *view; /* genie: until it is gone */
	uint32_t start, length;
	double t;
	bool genie, back;
};
static struct wl_list ghosts = {&ghosts, &ghosts};

static void
paint_whole(pixman_image_t *dst, struct compositor_view *view,
            const struct swc_rectangle *at)
{
	struct compositor_view *root = compositor_view_root(view), *child;
	struct swc_rectangle r = content_rectangle(view);
	struct crop c;
	pixman_region32_t clip;
	pixman_image_t *src;
	int pass;

	for (pass = 0; pass < 3; ++pass) { /* below, above, popups */
		if (pass == 1) {
			pixman_region32_init_rect(&clip, 0, 0, at->width * zoom,
			                          at->height * zoom);
			if (view == root) {
				paint_look(dst, view, &clip, at);
			}
			pixman_image_set_clip_region32(dst, &clip);
			if ((src = content_image(view, &r, &c))) {
				gpu_contents_use(&view->contents, view->base.buffer, src);
				paint_image(dst, PIXMAN_OP_OVER, src, &c, root, r, at);
				pixman_image_unref(src);
			}
			pixman_region32_fini(&clip);
		}
		wl_list_for_each_reverse(child, &view->children, sibling)
		{
			if (child->shown && pass == (child->below ? 0 : child->popup ? 2 : 1)) {
				paint_whole(dst, child, at);
			}
		}
	}
}

static struct ghost *
ghost_new(struct compositor_view *view, uint32_t length)
{
	struct compositor_look *look = &compositor_view_root(view)->look, was = *look;
	struct screen *screen;
	struct ghost *ghost;
	pixman_box32_t *b;

	if (!swc.active || !view->base.buffer ||
	    !(ghost = calloc(1, sizeof(*ghost)))) {
		return NULL;
	}
	look->scaled = false;
	look->alpha = 255;
	update_extents(view);
	b = &ghost->box;
	*b = ghost->now = view->extents;
	zoom = 1;
	wl_list_for_each(screen, &swc.screens, link)
	{
		if (view->base.screens & screen_mask(screen)) {
			zoom = MAX(zoom, screen->base.scale);
		}
	}
	ghost->scale = zoom;
	ghost->image =
	    pixman_image_create_bits(PIXMAN_a8r8g8b8, (b->x2 - b->x1) * zoom,
	                             (b->y2 - b->y1) * zoom, NULL, 0);
	if (ghost->image) {
		paint_whole(ghost->image, view,
		            &(struct swc_rectangle){b->x1, b->y1, b->x2 - b->x1,
		                                    b->y2 - b->y1});
	}
	*look = was;
	update_extents(view);
	if (!ghost->image) {
		free(ghost);
		return NULL;
	}
	pixman_image_set_clip_region32(ghost->image, NULL);
	pixman_region32_init(&ghost->clip);
	ghost->start = get_time();
	ghost->length = length;
	wl_list_insert(&ghosts, &ghost->link);
	damage_box(&ghost->now);
	return ghost;
}

static void
ghost_free(struct ghost *ghost)
{
	damage_box(&ghost->now);
	wl_list_remove(&ghost->link);
	pixman_image_unref(ghost->image);
	pixman_region32_fini(&ghost->clip);
	free(ghost);
}

static void
forget_ghosts(struct compositor_view *view)
{
	struct ghost *ghost, *tmp;

	wl_list_for_each_safe(ghost, tmp, &ghosts, link)
	{
		if (ghost->view == view) {
			ghost_free(ghost);
		}
	}
}

/* Windows, layers and popups fade when they go. */
static void
leave_ghost(struct compositor_view *view)
{
	struct compositor_view *other;
	pixman_region32_t region;
	struct ghost *ghost;

	if (!view->visible || view->ghost || (view->parent && !view->popup) ||
	    !plain(compositor_view_root(view)) || !(ghost = ghost_new(view, 150))) {
		return;
	}
	pixman_region32_copy(&ghost->clip, &view->clip);
	/* the bar and the dock are not opaque */
	wl_list_for_each(other, &compositor.views, link)
	{
		if (other == view) {
			break;
		}
		if (other->window || other->parent || !other->surface) {
			continue;
		}
		pixman_region32_init(&region);
		pixman_region32_copy(&region, &other->surface->state.input);
		pixman_region32_translate(&region, other->base.geometry.x,
		                          other->base.geometry.y);
		pixman_region32_intersect_rect(
		    &region, &region, other->base.geometry.x, other->base.geometry.y,
		    other->base.geometry.width, other->base.geometry.height);
		pixman_region32_union(&ghost->clip, &ghost->clip, &region);
		pixman_region32_fini(&region);
	}
}

static double
ease(double t)
{
	t = t < 0 ? 0 : t > 1 ? 1 : t;
	return t * t * (3 - 2 * t);
}

/* The sides bend towards the dock, then the picture runs down between them. */
static void
paint_genie(pixman_image_t *dst, struct ghost *ghost,
            const struct swc_rectangle *screen)
{
	pixman_box32_t box = ghost->box, *b = &box;
	struct swc_rectangle into = ghost->into, *to = &into;
	double t = ghost->back ? 1 - ghost->t : ghost->t;
	double bend = ease(t / 0.45), run = ease((t - 0.25) / 0.75);
	int iw = pixman_image_get_width(ghost->image);
	int ih = pixman_image_get_height(ghost->image);
	int h, end, y;
	double way, tall, top, k, x1, x2;
	pixman_transform_t m;

	/* in pixels of the screen */
	b->x1 = (b->x1 - screen->x) * zoom;
	b->y1 = (b->y1 - screen->y) * zoom;
	b->x2 = (b->x2 - screen->x) * zoom;
	b->y2 = (b->y2 - screen->y) * zoom;
	to->x = (to->x - screen->x) * zoom;
	to->y = (to->y - screen->y) * zoom;
	to->width *= zoom;
	to->height *= zoom;
	h = b->y2 - b->y1;
	end = to->y + to->height;
	way = end - b->y1;
	tall = h + (MAX(way, h) - h) * bend;
	top = b->y1 + way * run;

	pixman_transform_init_identity(&m);
	pixman_image_set_filter(ghost->image, PIXMAN_FILTER_BILINEAR, NULL, 0);
	for (y = top; y < end && y < top + tall; ++y) {
		k = ease((y - b->y1) / way) * bend;
		x1 = b->x1 + (to->x - b->x1) * k;
		x2 = b->x2 + (to->x + (int)to->width - b->x2) * k;
		if (x2 - x1 < 1) {
			continue;
		}
		m.matrix[0][0] = pixman_double_to_fixed(iw / (x2 - x1));
		m.matrix[1][2] = pixman_int_to_fixed(
		    MAX(MIN((int)((y - top) * ih / tall), ih - 1), 0));
		pixman_image_set_transform(ghost->image, &m);
		pixman_image_composite32(PIXMAN_OP_OVER, ghost->image, NULL, dst, 0, 0,
		                         0, 0, lround(x1), y, lround(x2 - x1), 1);
	}
}

static void
paint_ghosts(pixman_image_t *dst, const struct swc_rectangle *screen)
{
	pixman_region32_t clip;
	struct ghost *ghost;
	pixman_image_t *mask;
	pixman_transform_t t;
	double k;

	wl_list_for_each_reverse(ghost, &ghosts, link)
	{
		const pixman_box32_t *b = &ghost->box;

		if (ghost->genie) {
			paint_genie(dst, ghost, screen);
			continue;
		}
		pixman_region32_init_with_extents(&clip, &ghost->box);
		pixman_region32_subtract(&clip, &clip, &ghost->clip);
		if (ghost->scale == zoom) {
			to_pixels(&clip, &(struct swc_rectangle){b->x1, b->y1});
			pixman_image_set_clip_region32(ghost->image, &clip);
			pixman_image_set_source_clipping(ghost->image, 1);
			pixman_image_set_has_client_clip(ghost->image, 1); /* or it is ignored */
			pixman_image_set_transform(ghost->image, NULL);
		} else { /* shortcut: over what was above it, if a window that goes
		          * lies on screens of two scales */
			k = (double)ghost->scale / zoom;
			pixman_transform_init_scale(&t, pixman_double_to_fixed(k),
			                            pixman_double_to_fixed(k));
			pixman_image_set_source_clipping(ghost->image, 0);
			pixman_image_set_transform(ghost->image, &t);
		}
		pixman_region32_fini(&clip);
		mask = pixman_image_create_solid_fill(
		    &(pixman_color_t){.alpha = (1 - ghost->t) * 0xffff});
		pixman_image_composite32(PIXMAN_OP_OVER, ghost->image, mask, dst, 0, 0,
		                         0, 0, (b->x1 - screen->x) * zoom,
		                         (b->y1 - screen->y) * zoom,
		                         (b->x2 - b->x1) * zoom, (b->y2 - b->y1) * zoom);
		pixman_image_unref(mask);
	}
}

/* After every frame. */
static void
move_ghosts(void)
{
	struct ghost *ghost, *tmp;
	uint32_t now = get_time();

	wl_list_for_each_safe(ghost, tmp, &ghosts, link)
	{
		ghost->t = (double)(now - ghost->start) / ghost->length;
		if (ghost->t < 1) {
			damage_box(&ghost->now);
			continue;
		}
		if (ghost->back) {
			compositor_view_show(ghost->view);
		}
		ghost_free(ghost);
	}
}

/* }}} */

static void
clip_views(void)
{
	struct compositor_view *view;
	pixman_region32_t opaque;

	pixman_region32_clear(&compositor.opaque);
	wl_list_for_each(view, &compositor.views, link)
	{
		pixman_region32_copy(&view->clip, &compositor.opaque);
		if (view->base.buffer && !shut_out(view) &&
		    plain(compositor_view_root(view))) {
			opaque_region(view, &opaque);
			pixman_region32_union(&compositor.opaque, &compositor.opaque,
			                      &opaque);
			pixman_region32_fini(&opaque);
		}
	}
}

static void
update_due(bool force)
{
	struct screen *screen;
	struct target *target;
	bool clipped = false;

	if (!swc.active) {
		return;
	}
	restack();
	wl_list_for_each(screen, &swc.screens, link)
	{
		struct swc_rectangle *g = &screen->base.geometry;
		pixman_region32_t part;

		if (!(target = target_get(screen))) {
			continue;
		}
		if (!screen->mirror) { /* they get it from the first one */
			pixman_region32_init(&part);
			pixman_region32_intersect_rect(&part, &compositor.damage, g->x,
			                               g->y, g->width, g->height);
			pixman_region32_union(&target->damage, &target->damage, &part);
			pixman_region32_fini(&part);
		}
		if (!target->due && !(compositor.wanted & screen_mask(screen)) &&
		    !pixman_region32_not_empty(&target->damage)) {
			continue;
		}
		target->due = true;
		if (target->pending && !force) {
			continue;
		}
		if (!clipped) {
			clip_views();
			clipped = true;
		}
		target->due = false;
		update_screen(target);
	}
	pixman_region32_clear(&compositor.damage);
	compositor.wanted = 0;
}

static void
perform_update(void *data)
{
	compositor.idle = NULL;
	update_due(false);
	/* what is under the pointer may have changed */
	if (swc.seat && swc.seat->pointer->buttons.size == 0) {
		handle_motion(&pointer_handler, get_time(), swc.seat->pointer->x,
		              swc.seat->pointer->y);
	}
}

void
compositor_flush(void)
{
	update_due(true);
}

struct wld_buffer *
compositor_get_buffer(struct screen *screen)
{
	struct target *target = target_get(screen);

	if (!target) {
		return NULL;
	}
	gpu_read(target->gpu);
	return target->buffer;
}

int
compositor_compare(struct screen *screen, pixman_region32_t *where, int most)
{
	struct target *target = target_get(screen);
	struct swc_rectangle *g = &screen->base.geometry;
	struct wld_buffer *b;
	uint8_t *was, *p, *q;
	pixman_region32_t all;
	uint32_t x, y;
	int d, worst = 0;

	compositor_flush();
	b = target->buffer;
	if (!gpu_read(target->gpu) || !(was = malloc(b->pitch * b->height))) {
		return -1;
	}
	memcpy(was, b->map, b->pitch * b->height);
	pixman_region32_init_rect(&all, g->x, g->y, g->width, g->height);
	paint(target, &all);
	pixman_region32_fini(&all);
	for (y = 0; y < b->height; ++y) {
		p = was + y * b->pitch;
		q = (uint8_t *)b->map + y * b->pitch;
		for (x = 0; x < b->width * 4; ++x) {
			d = x % 4 == 3 ? 0 : abs(p[x] - q[x]);
			worst = MAX(worst, d);
			if (d > most) {
				pixman_region32_union_rect(where, where, x / 4, y, 1, 1);
			}
		}
	}
	free(was);
	return worst;
}

static void
damage_rectangle(const struct swc_rectangle *r)
{
	damage_box(&(pixman_box32_t){r->x, r->y, r->x + (int)r->width,
	                             r->y + (int)r->height});
}

void
compositor_damage_cursor(void)
{
	damage_rectangle(&compositor.cursor);
	if (swc.seat) {
		damage_rectangle(&swc.seat->pointer->cursor.view.geometry);
	}
}

void
compositor_list(char *buf, size_t size)
{
	struct compositor_view *view;
	size_t n = 0;

	*buf = '\0';
	restack();
	wl_list_for_each(view, &compositor.views, link)
	{
		struct swc_rectangle *g = &view->base.geometry;

		if (view->window && n < size) {
			n += snprintf(buf + n, size - n, "\"%s\" %d %d %u %u; ",
			              view->window->base.title ? view->window->base.title
			                                       : "",
			              g->x, g->y, g->width, g->height);
		}
	}
}

/* Public interface {{{ */

static void
damage_overlay(struct target *target)
{
	const struct swc_screen *s = &target->screen->base;
	int32_t x = target->overlay_x, y = target->overlay_y;

	if (target->overlay) {
		damage_box(&(pixman_box32_t){
		    s->geometry.x + x / s->scale, s->geometry.y + y / s->scale,
		    s->geometry.x +
		        (x + pixman_image_get_width(target->overlay)) / s->scale + 1,
		    s->geometry.y +
		        (y + pixman_image_get_height(target->overlay)) / s->scale + 1});
	}
}

static void
set_image(pixman_image_t **image, const struct swc_picture *p,
          pixman_format_code_t format)
{
	if (*image) {
		pixman_image_unref(*image);
	}
	*image = p ? pixman_image_create_bits_no_clear(format, p->width, p->height,
	                                               (uint32_t *)p->data,
	                                               p->stride)
	           : NULL;
}

EXPORT void
swc_screen_set_overlay(struct swc_screen *base,
                       const struct swc_picture *picture, int32_t x, int32_t y)
{
	struct target *target = target_get((struct screen *)base);

	if (!target) {
		return;
	}
	damage_overlay(target);
	set_image(&target->overlay, picture, PIXMAN_a8r8g8b8);
	target->overlay_x = x;
	target->overlay_y = y;
	damage_overlay(target);
}

EXPORT void
swc_screen_set_background(struct swc_screen *base,
                          const struct swc_picture *picture)
{
	struct screen *screen = (struct screen *)base;
	struct target *target = target_get(screen);
	const struct swc_rectangle *g = &screen->base.geometry;

	if (target) {
		set_image(&target->background, picture, PIXMAN_x8r8g8b8);
		damage_box(&(pixman_box32_t){g->x, g->y, g->x + (int)g->width,
		                             g->y + (int)g->height});
	}
}

EXPORT void
swc_set_lock(bool locked, struct wl_client *client)
{
	compositor.locked = locked;
	compositor.locker = locked ? client : NULL;
	compositor.wm_pointer = false;
	if (locked) {
		data_device_cancel_drag();
		touch_cancel();
	}
	pointer_set_focus(swc.seat->pointer, NULL);
	if (locked) { /* a client's cursor surface can show anything */
		pointer_set_cursor(swc.seat->pointer, cursor_left_ptr);
	}
	window_update_focus();
	damage_all();
}

EXPORT void
swc_set_dim(int alpha)
{
	if (compositor.dim != alpha) {
		compositor.dim = alpha;
		damage_all();
	}
}

#define VIEW(w) (((struct window *)(w))->view)

EXPORT void
swc_window_set_frame(struct swc_window *window, const struct swc_picture *frame,
                     struct swc_shadow *shadow)
{
	struct compositor_look *look = &VIEW(window)->look;

	set_image(&look->frame, frame, PIXMAN_a8r8g8b8);
	look->scale = frame ? MAX(frame->scale, 1) : 1;
	look->top = frame ? frame->height / look->scale : 0;
	look->shadow = shadow;
	changed_tree(VIEW(window));
}

EXPORT void
swc_window_set_box(struct swc_window *window, const struct swc_rectangle *box,
                   int alpha)
{
	struct compositor_look *look = &VIEW(window)->look;

	if (box) {
		look->box = *box;
	}
	look->scaled = box != NULL;
	look->alpha = alpha;
	changed_tree(VIEW(window));
}

EXPORT void
swc_window_genie(struct swc_window *window, const struct swc_rectangle *into,
                 bool back)
{
	struct compositor_view *view = VIEW(window);
	struct ghost *ghost;

	forget_ghosts(view);
	if ((ghost = ghost_new(view, 420))) {
		ghost->genie = true;
		ghost->back = back;
		ghost->t = 0;
		ghost->into = *into;
		ghost->now.x1 = MIN(ghost->box.x1, into->x);
		ghost->now.x2 = MAX(ghost->box.x2, into->x + (int)into->width);
		ghost->now.y2 = MAX(ghost->box.y2, into->y + (int)into->height);
		damage_box(&ghost->now);
		view->look.alpha = 0; /* it goes without a fade */
	}
	compositor_view_hide(view);
	if (ghost) {
		ghost->view = view;
	}
	view->look.alpha = 255;
	view->look.scaled = false;
	if (back && !ghost) {
		compositor_view_show(view);
	}
}

EXPORT void
swc_window_raise(struct swc_window *window)
{
	compositor_view_raise(VIEW(window));
}

EXPORT void
swc_window_lower(struct swc_window *window)
{
	compositor_view_lower(VIEW(window));
}

EXPORT struct swc_window *
swc_window_at(int32_t x, int32_t y, enum swc_part *part)
{
	struct compositor_view *view = part_at(x, y, part);

	if (view) {
		view = compositor_view_root(view);
	}
	return view && view->window ? &view->window->base : NULL;
}

EXPORT struct swc_window *
swc_window_of(struct wl_resource *resource)
{
	struct surface *surface = wl_resource_get_user_data(resource);
	struct compositor_view *view = compositor_view(surface->view);

	return view && view->window ? &view->window->base : NULL;
}

void
compositor_count_size(uint32_t ms)
{
	++compositor.stats.sizes;
	compositor.stats.sizes_ms += ms;
	compositor.stats.max_size_ms = MAX(compositor.stats.max_size_ms, ms);
}

EXPORT void
swc_get_frame_stats(struct swc_frame_stats *stats)
{
	*stats = compositor.stats;
	memset(&compositor.stats, 0, sizeof(compositor.stats));
}

EXPORT bool
swc_screen_picture(struct swc_screen *screen, struct swc_picture *p)
{
	struct wld_buffer *b;

	if (compositor.locked) {
		return false;
	}
	compositor_flush();
	if (!(b = compositor_get_buffer((struct screen *)screen)) || !b->map) {
		return false;
	}
	*p = (struct swc_picture){b->width, b->height, b->pitch, b->map};
	return true;
}

/* }}} */

/* Input {{{ */

static bool
handle_motion(struct pointer_handler *handler, uint32_t time, wl_fixed_t fx,
              wl_fixed_t fy)
{
	int32_t x = wl_fixed_to_int(fx), y = wl_fixed_to_int(fy);
	struct compositor_view *view;

	/* the pressed surface keeps the pointer */
	if (swc.seat->pointer->buttons.size > 0 && !compositor.wm_pointer) {
		return false;
	}
	compositor.wm_pointer = !compositor.locked && swc.manager->motion &&
	                        swc.manager->motion(time, x, y);
	view = compositor.wm_pointer ? NULL : compositor_view_at(x, y);
	/* a finger, and the program will be told of it as one */
	if (view && swc.seat->pointer->touched && touch_wanted(view)) {
		view = NULL;
	}
	pointer_set_focus(swc.seat->pointer, view);

	return compositor.wm_pointer;
}

static bool
handle_button(struct pointer_handler *handler, uint32_t time,
              struct button *button, uint32_t state)
{
	return !compositor.locked && swc.manager->button &&
	       swc.manager->button(time, button->press.value, state);
}

static void
handle_switch_vt(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	if (state == WL_KEYBOARD_KEY_STATE_PRESSED) {
		launch_activate_vt(value - XKB_KEY_XF86Switch_VT_1 + 1);
	}
}

/* }}} */

static void
handle_swc_event(struct wl_listener *listener, void *data)
{
	struct event *event = data;
	struct screen *screen;
	struct target *target;

	if (event->type == SWC_EVENT_ACTIVATED) {
		/* flips that were under way are lost */
		wl_list_for_each(screen, &swc.screens, link)
		{
			if ((target = target_get(screen))) {
				target->pending = false;
				gpu_shown(target->gpu);
			}
		}
		damage_all();
	}
}

static void
create_surface(struct wl_client *client, struct wl_resource *resource,
               uint32_t id)
{
	struct surface *surface;

	surface = surface_new(client, wl_resource_get_version(resource), id);
	if (!surface) {
		wl_resource_post_no_memory(resource);
		return;
	}
	wl_signal_emit(&swc_compositor.signal.new_surface, surface);
}

static void
create_region(struct wl_client *client, struct wl_resource *resource,
              uint32_t id)
{
	if (!region_new(client, wl_resource_get_version(resource), id)) {
		wl_resource_post_no_memory(resource);
	}
}

static const struct wl_compositor_interface compositor_impl = {
    .create_surface = create_surface,
    .create_region = create_region,
};

static void
bind_compositor(struct wl_client *client, void *data, uint32_t version,
                uint32_t id)
{
	struct wl_resource *resource;

	resource =
	    wl_resource_create(client, &wl_compositor_interface, version, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &compositor_impl, NULL, NULL);
}

bool
compositor_initialize(void)
{
	uint32_t keysym;

	compositor.global = wl_global_create(swc.display, &wl_compositor_interface,
	                                     4, NULL, &bind_compositor);
	if (!compositor.global) {
		return false;
	}
	pixman_region32_init(&compositor.damage);
	pixman_region32_init(&compositor.opaque);
	wl_list_init(&compositor.roots);
	wl_list_init(&compositor.views);
	wl_signal_init(&swc_compositor.signal.new_surface);
	compositor.swc_listener.notify = &handle_swc_event;
	wl_signal_add(&swc.event_signal, &compositor.swc_listener);

	damage_all();

	for (keysym = XKB_KEY_XF86Switch_VT_1; keysym <= XKB_KEY_XF86Switch_VT_12;
	     ++keysym) {
		swc_add_binding(SWC_BINDING_KEY, SWC_MOD_ANY, keysym, &handle_switch_vt,
		                NULL);
	}

	return true;
}

void
compositor_finalize(void)
{
	if (compositor.idle) {
		wl_event_source_remove(compositor.idle);
	}
	pixman_region32_fini(&compositor.damage);
	pixman_region32_fini(&compositor.opaque);
	wl_global_destroy(compositor.global);
}
