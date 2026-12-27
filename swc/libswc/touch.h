#ifndef SWC_TOUCH_H
#define SWC_TOUCH_H

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server.h>

struct compositor_view;

struct wl_resource *
touch_bind(struct wl_client *client, uint32_t version, uint32_t id);

/* A finger on a program that knows of touch is told to it. Any other first
 * finger is the pointer with its left button. */
void
touch_down(uint32_t time, int32_t id, wl_fixed_t x, wl_fixed_t y);
void
touch_motion(uint32_t time, int32_t id, wl_fixed_t x, wl_fixed_t y);
void
touch_up(uint32_t time, int32_t id);
void
touch_frame(void);
/* all fingers are forgotten, and do nothing more */
void
touch_cancel(void);

/* The finger that went down with serial becomes the pointer, to drag or move
 * something. NULL if there is none. */
struct button *
touch_take(uint32_t serial);
/* the program with this view gets touch events */
bool
touch_wanted(struct compositor_view *view);

#endif
