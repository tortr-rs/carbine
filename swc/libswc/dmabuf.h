#ifndef SWC_DMABUF_H
#define SWC_DMABUF_H

struct wl_display;
struct wl_global;

/* NULL without a GPU */
struct wl_global *
dmabuf_create(struct wl_display *display);

#endif
