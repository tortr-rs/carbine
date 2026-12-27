#ifndef SWC_GPU_H
#define SWC_GPU_H

#include <pixman.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

struct wl_resource;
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

#endif
