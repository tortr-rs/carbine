/* swc: libswc/window.h
 *
 * Copyright (c) 2013 Michael Forney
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

#ifndef SWC_WINDOW_H
#define SWC_WINDOW_H

#include "pointer.h"
#include "swc.h"

#include <stdint.h>
#include <wayland-server.h>

struct window_pointer_interaction {
	bool active;
	uint32_t serial;
	struct pointer_handler handler, *original_handler;
};

struct window {
	struct swc_window base;
	const struct window_impl *impl;
	const struct swc_window_handler *handler;
	void *handler_data;

	struct compositor_view *view;
	struct view_handler view_handler;
	struct wl_list link;
	bool managed;
	bool focused;
	uint32_t state;

	struct {
		struct window_pointer_interaction interaction;
		int32_t dx, dy;

		/* where to go when the size asked for has come */
		bool pending;
		int32_t x, y;
	} move;

	struct {
		struct window_pointer_interaction interaction;
		int32_t dx, dy;
		uint32_t edges;
		bool wanted;
		uint32_t width, height;
	} resize;

	struct {
		bool pending, acknowledged;
		uint32_t time, since, width, height;
	} configure;
};

struct window_impl {
	void (*move)(struct window *window, int32_t x, int32_t y);
	void (*configure)(struct window *window, uint32_t width, uint32_t height);
	void (*focus)(struct window *window);
	void (*unfocus)(struct window *window);
	void (*close)(struct window *window);
	void (*set_state)(struct window *window);
};

extern struct wl_listener window_enter_listener;

bool
window_initialize(struct window *window, const struct window_impl *impl,
                  struct surface *surface);
void
window_finalize(struct window *window);
void
window_answered(struct window *window);
void
window_manage(struct window *window);
void
window_unmanage(struct window *window);
void
window_set_title(struct window *window, const char *title, size_t length);
void
window_set_app_id(struct window *window, const char *app_id);
void
window_set_parent(struct window *window, struct window *parent);
void
window_set_client_decorated(struct window *window, bool on);
void
window_begin_move(struct window *window, struct button *button);
void
window_begin_resize(struct window *window, uint32_t edges,
                    struct button *button);

/* A menu, or a layer surface that asks for the keyboard, has it instead of the
 * focused window until it is NULL again. */
enum { WINDOW_FOCUS_LAYER, WINDOW_FOCUS_POPUP, WINDOW_FOCUS_LAST };
void
window_update_focus(void);
void
window_override_focus(unsigned kind, struct compositor_view *view);

#endif
