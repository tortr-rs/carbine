#ifndef SWC_CURSOR_SHAPE_H
#define SWC_CURSOR_SHAPE_H

struct wl_display;

struct wl_global *
cursor_shape_manager_create(struct wl_display *display);

#endif
