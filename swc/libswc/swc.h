/* swc: libswc/swc.h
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

#ifndef SWC_H
#define SWC_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

struct libinput_device;
struct wl_client;
struct wl_display;
struct wl_event_loop;
struct wld_buffer;

/**
 * Get the current cursor position.
 *
 * The returned coordinates are in compositor-global space, in wl_fixed_t
 * (24.8) fixed-point units, but exposed as raw int32_t to avoid needing
 * wayland headers.
 *
 */
bool
swc_cursor_position(int32_t *x, int32_t *y);

/**
 * Set the cursor position.
 *
 * The coordinates are in compositor-global space, exposed as raw int32_t
 * to avoid needing wayland headers. This has the same effect as the
 * cursor being moved there by an input device.
 */
bool
swc_cursor_set_position(int32_t x, int32_t y);

/**
 * Send a pointer button event to the currently focused client.
 *
 * This is intended for window managers which intercept button events (for
 * example for mouse chords) but want normal clicks to still reach clients.
 */
void
swc_pointer_send_button(uint32_t time, uint32_t button, uint32_t state);

/**
 * Send a pointer axis event to the currently focused client.
 *
 * This is intended for window managers which intercept axis events (for
 * example for mouse chords) but want normal scrolling to still reach clients.
 *
 * value120 uses the wl_pointer "120 units" convention.
 */
void
swc_pointer_send_axis(uint32_t time, uint32_t axis, int32_t value120);

/* Cursor control (compositor-internal cursor) */
enum swc_cursor_kind {
	SWC_CURSOR_DEFAULT = 0,
	SWC_CURSOR_BOX = 1,
	SWC_CURSOR_CROSS = 2,
	SWC_CURSOR_SIGHT = 3,
	SWC_CURSOR_UP = 4,
	SWC_CURSOR_DOWN = 5,
};

enum swc_cursor_mode {
	/* Allow clients to set their own cursors (I-beam, resize, etc). */
	SWC_CURSOR_MODE_CLIENT = 0,
	/* Force compositor cursor; ignore client wl_pointer.set_cursor. */
	SWC_CURSOR_MODE_COMPOSITOR = 1,
};

/**
 * Override the compositor's internal cursor.
 *
 * this is intended for window managers to show mode cursors
 * (move/resize/select) like the ones in hevel If a client has set its own
 * cursor surface, swc may ignore the override.
 */
void
swc_set_cursor(enum swc_cursor_kind kind);

/**
 * Control whether client cursor surfaces are honored.
 */
void
swc_set_cursor_mode(enum swc_cursor_mode mode);

/**
 * set a custom argb8888 cursor image for a given kind
 *
 * `argb8888` is a pointer to `width*height` pixels in ARGB8888 order.
 * the caller has to keep the pixel memory alive for as long as it may be used
 */
void
swc_set_cursor_image(enum swc_cursor_kind kind, const uint32_t *argb8888,
                     uint32_t width, uint32_t height, int32_t hotspot_x,
                     int32_t hotspot_y);

void
swc_clear_cursor_image(enum swc_cursor_kind kind);

/* Rectangles {{{ */

struct swc_rectangle {
	int32_t x, y;
	uint32_t width, height;
};

/* }}} */

/* Pictures {{{ */

/* Premultiplied ARGB8888. The caller keeps the pixels until it sets another
 * picture; after drawing in them it sets the same one again. */
struct swc_picture {
	uint32_t width, height, stride;
	const uint32_t *data;
};

/* Drawn over everything but the cursor; NULL for none. */
void
swc_set_overlay(const struct swc_picture *picture, int32_t x, int32_t y);

/* From the top left corner of each screen; NULL for a plain colour. */
void
swc_set_background(const struct swc_picture *picture);

/* Time spent painting since the last call. */
struct swc_frame_stats {
	uint32_t frames, total_us, max_us;
};

void
swc_get_frame_stats(struct swc_frame_stats *stats);

/* }}} */

/* Screens {{{ */

struct swc_screen_handler {
	/**
	 * Called when the screen is about to be destroyed.
	 *
	 * After this is called, the screen is no longer valid.
	 */
	void (*destroy)(void *data);

	/**
	 * Called when the total area of the screen has changed.
	 */
	void (*geometry_changed)(void *data);

	/**
	 * Called when the geometry of the screen available for laying out windows
	 * has changed.
	 *
	 * A window manager should respond by making sure all visible windows are
	 * within this area.
	 */
	void (*usable_geometry_changed)(void *data);

	/**
	 * Called when the pointer enters the screen.
	 */
	void (*entered)(void *data);
};

struct swc_screen {
	/**
	 * The total area of the screen.
	 */
	struct swc_rectangle geometry;

	/**
	 * The area of the screen available for placing windows.
	 */
	struct swc_rectangle usable_geometry;
};

/**
 * Set the handler associated with this screen.
 */
void
swc_screen_set_handler(struct swc_screen *screen,
                       const struct swc_screen_handler *handler, void *data);

/* }}} */

/* Windows {{{ */

struct swc_window_handler {
	/**
	 * Called when the window is about to be destroyed.
	 *
	 * After this is called, the window is no longer valid.
	 */
	void (*destroy)(void *data);

	/**
	 * Called when the window's title changes.
	 */
	void (*title_changed)(void *data);

	/**
	 * Called when the window's application identifier changes.
	 */
	void (*app_id_changed)(void *data);

	/**
	 * Called when the window's parent changes.
	 *
	 * This can occur when the window becomes a transient for another window, or
	 * becomes a toplevel window.
	 */
	void (*parent_changed)(void *data);

	/**
	 * Called when the pointer enters the window.
	 */
	void (*entered)(void *data);

	/* An interactive move is about to put the contents at x, y; the window
	 * manager may correct that. */
	void (*moving)(void *data, int32_t *x, int32_t *y);

	/* The contents have a new size, and are on the screen with the next
	 * frame. */
	void (*resized)(void *data);

	/* The client asks for these. */
	void (*minimize)(void *data);
	void (*maximize)(void *data, bool on);
	void (*fullscreen)(void *data, bool on);
	void (*activate)(void *data);

	/* client_decorated changed */
	void (*decoration)(void *data);
};

struct swc_window {
	char *title;
	char *app_id;

	struct swc_window *parent;
	/* it draws its own title bar */
	bool client_decorated;
	bool x11;
	struct wl_client *client;
	uint32_t min_width;
	uint32_t min_height;
	uint32_t max_width;
	uint32_t max_height;
};

/**
 * Set the handler associated with this window.
 */
void
swc_window_set_handler(struct swc_window *window,
                       const struct swc_window_handler *handler, void *data);

/**
 * Request that the specified window close.
 */
void
swc_window_close(struct swc_window *window);

/**
 * Make the specified window visible.
 */
void
swc_window_show(struct swc_window *window);

/**
 * Make the specified window hidden.
 */
void
swc_window_hide(struct swc_window *window);

/**
 * Set the keyboard focus to the specified window.
 *
 * If window is NULL, the keyboard will have no focus.
 */
void
swc_window_focus(struct swc_window *window);

enum {
	SWC_WINDOW_MAXIMIZED = 1 << 0,
	SWC_WINDOW_FULLSCREEN = 1 << 1,
	SWC_WINDOW_RESIZING = 1 << 2,
};

/* What the client is told; its geometry is set apart. */
void
swc_window_set_state(struct swc_window *window, uint32_t state);

/* Geometry is that of the contents, without frame. A new size takes effect when
 * the client has drawn it; a position given along with it waits for that. */
void
swc_window_set_position(struct swc_window *window, int32_t x, int32_t y);
void
swc_window_set_size(struct swc_window *window, uint32_t width, uint32_t height);
void
swc_window_set_geometry(struct swc_window *window,
                        const struct swc_rectangle *geometry);
bool
swc_window_get_geometry(const struct swc_window *window,
                        struct swc_rectangle *geometry);

pid_t
swc_window_get_pid(struct swc_window *window);

/* Draw frame above the contents, and a shadow (0-255) around both. NULL and 0
 * for windows that draw their own. */
void
swc_window_set_frame(struct swc_window *window, const struct swc_picture *frame,
                     int shadow);

/* Draw frame and contents scaled into box, NULL for in place. Meanwhile the
 * window gets no pointer events. alpha is 0-255. */
void
swc_window_set_box(struct swc_window *window, const struct swc_rectangle *box,
                   int alpha);

/* A line around the window, 0 for none. */
void
swc_window_set_ring(struct swc_window *window, uint32_t color);

/**
 * Begin an interactive move of the specified window.
 */
void
swc_window_begin_move(struct swc_window *window);

/**
 * End an interactive move of the specified window.
 */
void
swc_window_end_move(struct swc_window *window);

enum {
	SWC_WINDOW_EDGE_TOP = (1 << 0),
	SWC_WINDOW_EDGE_BOTTOM = (1 << 1),
	SWC_WINDOW_EDGE_LEFT = (1 << 2),
	SWC_WINDOW_EDGE_RIGHT = (1 << 3)
};

/**
 * Begin an interactive resize of the specified window.
 */
void
swc_window_begin_resize(struct swc_window *window, uint32_t edges);

/**
 * End an interactive resize of the specified window.
 */
void
swc_window_end_resize(struct swc_window *window);

/* The topmost window whose contents are at that point, or NULL. */
struct swc_window *
swc_window_at(int32_t x, int32_t y);

/* To the front or the back of all windows. */
void
swc_window_raise(struct swc_window *window);
void
swc_window_lower(struct swc_window *window);

/* }}} */

/* Keyboard repeat rate (characters per second) and delay (ms) definitions.
 * Exposed as extern so compositors can set them. 
 */
extern int32_t swc_repeat_rate, swc_repeat_delay;

/* Send the focused client a key with these modifiers added to the ones that are
 * down. Clients are not told of Cmd (LOGO) otherwise. Send the release too. */
void
swc_keyboard_send(uint32_t time, uint32_t key, uint32_t modifiers,
                  uint32_t state);

/* Bindings {{{ */

enum {
	SWC_MOD_CTRL = 1 << 0,
	SWC_MOD_ALT = 1 << 1,
	SWC_MOD_LOGO = 1 << 2,
	SWC_MOD_SHIFT = 1 << 3,
	SWC_MOD_ANY = ~0
};

enum swc_binding_type {
	SWC_BINDING_KEY,
	SWC_BINDING_BUTTON,
};

typedef void (*swc_binding_handler)(void *data, uint32_t time, uint32_t value,
                                    uint32_t state);
typedef void (*swc_axis_binding_handler)(void *data, uint32_t time,
                                         uint32_t axis, int32_t value120);

/**
 * Register a new input binding.
 *
 * Returns 0 on success, negative error code otherwise.
 */
int
swc_add_binding(enum swc_binding_type type, uint32_t modifiers, uint32_t value,
                swc_binding_handler handler, void *data);

/**
 * Unregister a registered input binding.
 *
 */
void
swc_remove_binding(enum swc_binding_type type, uint32_t modifiers,
                   uint32_t value);

/**
 * register a new pointer axis binding
 *
 * this will intercept axis events from clients; use swc_pointer_send_axis()
 * from the handler to forward events when appropriate
 */
int
swc_add_axis_binding(uint32_t modifiers, uint32_t axis,
                     swc_axis_binding_handler handler, void *data);

/* }}} */

/**
 * This is a user-provided structure that swc will use to notify the display
 * server of new windows, screens and input devices.
 */
struct swc_manager {
	/**
	 * Called when a new screen is created.
	 */
	void (*new_screen)(struct swc_screen *screen);

	/**
	 * Called when a window has something to show. When it no longer has, its
	 * destroy handler is called.
	 */
	void (*new_window)(struct swc_window *window);

	/**
	 * Called when a new input device is detected.
	 */
	void (*new_device)(struct libinput_device *device);

	/**
	 * Called when the session gets activated (for example, startup or VT
	 * switch).
	 */
	void (*activate)(void);

	/**
	 * Called when the session gets deactivated.
	 */
	void (*deactivate)(void);

	/* The first look at input, in whole pixels. True keeps the event from
	 * clients; who took a press gets its release. */
	bool (*motion)(uint32_t time, int32_t x, int32_t y);
	bool (*button)(uint32_t time, uint32_t button, uint32_t state);
	/* sym is what the key gives without modifiers */
	bool (*key)(uint32_t time, uint32_t key, uint32_t sym, uint32_t modifiers,
	            uint32_t state);

	/* Three fingers moved up (1) or down (-1). */
	void (*swipe)(int direction);
};

/**
 * Initializes the compositor using the specified display, event_loop, and
 * manager.
 */
bool
swc_initialize(struct wl_display *display, struct wl_event_loop *event_loop,
               const struct swc_manager *manager);

/**
 * Stops the compositor, releasing any used resources.
 */
void
swc_finalize(void);

#ifdef __cplusplus
}
#endif

#endif

/* vim: set fdm=marker : */
