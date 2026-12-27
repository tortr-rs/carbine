#ifndef SWC_BACKEND_H
#define SWC_BACKEND_H

#include <pixman.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct mode;
struct primary_plane;
struct screen;
struct wld_buffer;
struct wld_context;

/* Screens are composed in memory; a backend copies the damaged part out. */
struct swc_backend {
	struct wld_context *cursor_context;
	uint32_t cursor_width;
	uint32_t cursor_height;
	bool input; /* devices come from libinput */

	bool (*create_screens)(void);
	/* 0 when shown; the plane's view gets its frame event later */
	int (*present)(struct primary_plane *plane, struct wld_buffer *buffer,
	               pixman_region32_t *damage);
	void (*finalize)(void);
};

/* DRM if it opens, else vt(4); memory only with SWC_HEADLESS */
bool backend_initialize(void);
bool drm_initialize(void);
bool vt_initialize(void);
bool mem_initialize(void);

/* for backends with no page flip event: the frame comes 1/60 s after the last */
struct screen *backend_create_screen(const struct mode *modes, size_t n,
                                     uint32_t mm_width, uint32_t mm_height,
                                     const char *name);
void backend_frame_later(struct primary_plane *plane);

#endif
