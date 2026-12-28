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

#include <time.h>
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
	int scale; /* of a frame or cursor made for a sharp screen, else 0 */
};

struct swc_cursor {
	struct swc_picture picture; /* at most 64x64 */
	int32_t hotspot_x, hotspot_y;
	const struct swc_cursor *sharp; /* the same at scale 2, or NULL */
};

/* The arrow, where nobody sets another. */
void
swc_set_default_cursor(const struct swc_cursor *cursor);

/* For while the window manager has the pointer; NULL for the default. A client
 * that gets the pointer sets its own. */
void
swc_set_cursor(const struct swc_cursor *cursor);

/* Drawn over everything but the cursor, x and y pixels from the screen's top left
 * corner; NULL for none. */
struct swc_screen;
void
swc_screen_set_overlay(struct swc_screen *screen,
                       const struct swc_picture *picture, int32_t x, int32_t y);

/* What is on it now, in its pixels, XRGB8888, good until the next frame; false
 * while locked. */
bool
swc_screen_picture(struct swc_screen *screen, struct swc_picture *picture);

/* From the top left corner of the screen; NULL for a plain colour. */
void
swc_screen_set_background(struct swc_screen *screen,
                          const struct swc_picture *picture);

/**
 * While locked only the surfaces of client are painted, over black, and get
 * input; with no client there is just black.  The manager hears of no input.
 */
void swc_set_lock(bool locked, struct wl_client *client);

/* Darken all but the windows, 0-255. Windows are above everything meanwhile. */
void
swc_set_dim(int alpha);

/* The toplevel of a wl_surface; NULL for others. */
struct wl_resource;
struct swc_window *
swc_window_of(struct wl_resource *surface);

/* Time spent painting since the last call. */
struct swc_frame_stats {
	uint32_t frames, total_us, max_us;
	/* sizes asked of windows, and how long the clients took to draw them */
	uint32_t sizes, sizes_ms, max_size_ms;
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

	const char *name; /* of its connector: "eDP-1" */
	uint32_t width_mm, height_mm; /* 0 if it does not say */
	int scale;        /* pixels in a unit of geometry */
};

struct swc_mode {
	uint32_t width, height; /* pixels */
	uint32_t refresh;       /* mHz */
	bool preferred, current;
};

/* Put up to n of the screen's modes in v; how many it has. */
size_t
swc_screen_get_modes(struct swc_screen *screen, struct swc_mode *v, size_t n);

struct swc_placement {
	struct swc_screen *screen;
	struct swc_mode mode; /* one of the screen's */
	int scale;
	int32_t x, y;
	bool mirror; /* show what the first screen shows; x and y do not count */
};

/* Arrange all screens at once.  The first is the main one: it gets the layer
 * surfaces that name no screen.  To be called when a screen has come, or from
 * the destroy handler of one that goes, with those that are left. */
void
swc_place_screens(const struct swc_placement *v, size_t n);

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

/* A black shadow that reaches so far beyond a window (64 at most), is moved down
 * and has this alpha (0-255), and the alpha of a line right around the window.
 * They are never freed. */
struct swc_shadow;
struct swc_shadow *
swc_shadow_new(int reach, int down, int alpha, int line);

/* Draw frame above the contents, and a shadow around both. NULL for windows that
 * draw their own. */
void
swc_window_set_frame(struct swc_window *window, const struct swc_picture *frame,
                     struct swc_shadow *shadow);

/* Draw frame and contents scaled into box, NULL for in place. Meanwhile the
 * window gets no pointer events. alpha is 0-255. */
void
swc_window_set_box(struct swc_window *window, const struct swc_rectangle *box,
                   int alpha);

/* Let the window run into a place in the dock and hide it, or come back out of
 * there and show it at the end. */
void
swc_window_genie(struct swc_window *window, const struct swc_rectangle *into,
                 bool back);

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

enum swc_part {
	SWC_PART_CONTENTS,
	SWC_PART_FRAME,
	SWC_PART_EDGE, /* just outside of a window with a frame */
};

/* The window that can be seen, or grabbed by its edge, at that point; NULL if
 * there is none or a panel is above it. */
struct swc_window *
swc_window_at(int32_t x, int32_t y, enum swc_part *part);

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

/* Changes the layout (an xkb one, with its variant or NULL; NULL: keep it) and the repeat, and tells the
 * clients. Alt+Shift switches between several, as in
 * "us,ru"; one without Latin letters gets "us" beside it. False if xkb cannot make it. */
bool
swc_set_keyboard(const char *layout, const char *variant, int32_t rate, int32_t delay);

/**
 * When somebody last used a key, the pointer or the screen; the program may set it.
 */
extern time_t swc_input_time;

/* Send the focused client a key with these modifiers added to the ones that are
 * down. Send the release too. */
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

	/* The device is gone. */
	void (*remove_device)(struct libinput_device *device);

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

	/* Other clients are not told when LOGO is down. */
	bool (*sees_logo)(struct wl_client *client);

	/* The client under the pointer wants this cursor, by its CSS name:
	 * answer with swc_set_cursor(). */
	void (*cursor)(const char *name);

	/* The last frame is on the screen: the time to change what moves. Comes
	 * once after each change to what is shown. */
	void (*frame)(uint32_t time);

	/* Three fingers moved right (1, 0), left (-1, 0), down (0, 1) or up. */
	void (*swipe)(int dx, int dy);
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
