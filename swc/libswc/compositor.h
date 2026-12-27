/* swc: libswc/compositor.h
 *
 * Copyright (c) 2013, 2014 Michael Forney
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

#ifndef SWC_COMPOSITOR_H
#define SWC_COMPOSITOR_H

#include "view.h"

#include <pixman.h>
#include <stdbool.h>
#include <wayland-server.h>

struct screen;
struct wld_buffer;

enum compositor_stack_layer {
	STACK_LAYER_BACKGROUND = 0,
	STACK_LAYER_BOTTOM = 1,
	STACK_LAYER_NORMAL = 2,
	STACK_LAYER_TOP = 3,
	STACK_LAYER_OVERLAY = 4,
};

struct swc_compositor {
	struct pointer_handler *const pointer_handler;
	struct {
		/* data is the struct surface just created */
		struct wl_signal new_surface;
	} signal;
};

/* What is drawn of a window besides its surface; a root view's children are
 * scaled and faded along with it. */
struct compositor_look {
	pixman_image_t *frame; /* drawn above the contents, overlapping none */
	uint32_t top;
	int scale;             /* of the frame */
	struct swc_shadow *shadow;
	bool scaled;
	struct swc_rectangle box; /* where frame and contents go if scaled */
	uint32_t alpha;           /* 0-255 */
};

/* Views form trees: a window or layer surface with its subsurfaces and popups.
 * The order of roots, and of children within a parent, gives the stack. */
struct compositor_view {
	struct view base;
	struct surface *surface;
	struct window *window;
	struct compositor_view *parent;
	int32_t buffer_offset_x;
	int32_t buffer_offset_y;

	bool shown;   /* wants to be */
	bool visible; /* and all its parents are */
	bool below;   /* under its parent's contents */
	bool popup;   /* above its parent's other children */
	bool moved;
	bool ghost;   /* takes no input */
	uint32_t stack_layer;
	struct compositor_look look;

	struct gpu_contents *contents;

	/* everything the view draws on */
	pixman_box32_t extents;
	/* covered by opaque views above */
	pixman_region32_t clip;

	struct wl_list children; /* top first */
	struct wl_list sibling;
	struct wl_list link; /* flattened stack */
	struct wl_signal destroy_signal;
	struct view_handler handler;
};

bool
compositor_initialize(void);
void
compositor_finalize(void);

/* what screens are made and placed with, see screen.c */
bool
compositor_add_screen(struct screen *screen);
void
compositor_leave_screen(struct screen *screen);
void
compositor_place_screens(void);

/* paint what is due now, whatever the display is doing */
void
compositor_flush(void);
void
compositor_count_size(uint32_t ms);
void
compositor_damage_cursor(void);
struct wld_buffer *
compositor_get_buffer(struct screen *screen);
/* For tests: paint what the GPU has painted with pixman. Returns by how much a
 * channel differs, and where that is more than most; -1 if the GPU did not. */
int
compositor_compare(struct screen *screen, pixman_region32_t *where, int most);
/* "title" x y width height, topmost first, for tests */
void
compositor_list(char *buf, size_t size);
struct compositor_view *
compositor_view_at(int32_t x, int32_t y);

struct compositor_view *
compositor_create_view(struct surface *surface);
void
compositor_view_destroy(struct compositor_view *view);

/* NULL if view is not a compositor_view */
struct compositor_view *
compositor_view(struct view *view);
bool
compositor_locked(void);
/* the locker's topmost surface, or NULL */
struct compositor_view *
compositor_lock_view(void);

struct compositor_view *
compositor_view_root(struct compositor_view *view);

void
compositor_view_set_parent(struct compositor_view *view,
                           struct compositor_view *parent);
/* to the front of its layer, or of its parent's children */
void
compositor_view_raise(struct compositor_view *view);
/* to the back */
void
compositor_view_lower(struct compositor_view *view);
void
compositor_view_set_stack_layer(struct compositor_view *view, uint32_t layer);
void
compositor_view_show(struct compositor_view *view);
void
compositor_view_hide(struct compositor_view *view);

#endif
