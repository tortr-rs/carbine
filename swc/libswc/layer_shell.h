#ifndef SWC_LAYER_SHELL_H
#define SWC_LAYER_SHELL_H

struct screen;
struct wl_display;
struct wl_global;

/* The screen goes: surfaces made for it are closed, the others wait for
 * layer_shell_place_screens(), which puts them on the first screen. */
void
layer_shell_leave_screen(struct screen *screen);
void
layer_shell_place_screens(void);

struct wl_global *
layer_shell_create(struct wl_display *display);

#endif
