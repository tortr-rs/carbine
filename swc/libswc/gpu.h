#ifndef SWC_GPU_H
#define SWC_GPU_H

#include <pixman.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

struct gpu_contents;
struct gpu_screen;
struct swc_rectangle;
struct wld_buffer;

/* as linux-dmabuf's table has them */
struct gpu_format {
	uint32_t format, pad;
	uint64_t modifier;
};

struct gpu_plane {
	int fd;
	uint32_t offset, stride;
};

/* SWC_GPU=0 leaves the GPU alone, SWC_GPU=programs lets only programs use it,
 * SWC_GPU=1 takes it in memory and if it is but software as well. */
void
gpu_initialize(void);
void
gpu_finalize(void);

/* for programs: NULL if they are to do without */
const struct gpu_format *
gpu_formats(size_t *count, dev_t *device);

/* A buffer that reads as memory after gpu_sync(). NULL if the driver will not
 * have it. */
struct wld_buffer *
gpu_import(const struct gpu_plane *planes, int count, uint32_t width,
           uint32_t height, uint32_t format, uint64_t modifier);

/* The rest takes any buffer, and does nothing to one that is not imported. */

/* a client has drawn on it */
void
gpu_changed(struct wld_buffer *buffer);
/* get what the GPU has into the buffer's memory */
void
gpu_sync(struct wld_buffer *buffer);

/* What a surface shows, kept as a texture. The damage is the buffer's, NULL is
 * all of it. */
void
gpu_contents_damage(struct gpu_contents **contents,
                    const pixman_region32_t *damage);
/* the image is of the buffer's memory */
void
gpu_contents_use(struct gpu_contents **contents, struct wld_buffer *buffer,
                 pixman_image_t *image);
void
gpu_contents_free(struct gpu_contents **contents);

/* A frame for the screen that the image is of: until gpu_end() the calls in
 * paint.h on the image go there. The damage grows by what else has to be
 * painted, at most by whole. If the GPU is not used this does nothing. */
void
gpu_begin(struct gpu_screen **screen, pixman_image_t *image,
          pixman_region32_t *damage, const struct swc_rectangle *whole);
/* false: it went wrong, paint once more, from gpu_begin() on. The framebuffer
 * is 0 if pixman has painted or there is no screen. */
bool
gpu_end(struct gpu_screen *screen, uint32_t *framebuffer);
/* the last frame goes to the screen */
void
gpu_shows(struct gpu_screen *screen);
/* it is there, or will never be */
void
gpu_shown(struct gpu_screen *screen);
void
gpu_not_shown(struct gpu_screen *screen);
/* Get the last frame into the image's memory. False if pixman has painted it. */
bool
gpu_read(struct gpu_screen *screen);
/* for tests: the next frame goes wrong */
void
gpu_break(void);
void
gpu_screen_free(struct gpu_screen *screen);

#endif
