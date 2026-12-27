/* The screen's dumb buffers against a pretended device that loses one of them. */
#include "drm.h"
#include "internal.h"
#include "primary_plane.h"
#include "shm.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wld/drm.h>
#include <wld/wld.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

enum { W = 64, H = 40, ROOM = 1 << 16 };

static uint32_t handles, shown, sets;

int
drmIoctl(int fd, unsigned long request, void *arg)
{
	struct drm_mode_create_dumb *c = arg;
	struct drm_mode_map_dumb *m = arg;

	if (request == DRM_IOCTL_MODE_CREATE_DUMB) {
		c->pitch = c->width * 4;
		c->size = c->pitch * c->height;
		c->handle = ++handles;
		return ftruncate(fd, (handles + 1) * ROOM);
	}
	if (request == DRM_IOCTL_MODE_MAP_DUMB) {
		m->offset = m->handle * ROOM;
	}
	return 0;
}

int
drmModeAddFB2(int fd, uint32_t w, uint32_t h, uint32_t format,
              const uint32_t handle[4], const uint32_t pitch[4],
              const uint32_t offset[4], uint32_t *id, uint32_t flags)
{
	*id = handle[0];
	return 0;
}

int
drmModeSetCrtc(int fd, uint32_t crtc, uint32_t fb, uint32_t x, uint32_t y,
               uint32_t *connectors, int count, drmModeModeInfoPtr mode)
{
	++sets;
	shown = fb;
	return 0;
}

int
drmModePageFlip(int fd, uint32_t crtc, uint32_t fb, uint32_t flags, void *data)
{
	shown = fb;
	return 0;
}

drmModeCrtcPtr
drmModeGetCrtc(int fd, uint32_t crtc)
{
	return drmMalloc(sizeof(drmModeCrtc));
}

int
main(void)
{
	struct primary_plane plane;
	struct mode mode = {.width = W, .height = H};
	struct wld_buffer *picture;
	pixman_region32_t damage;
	uint32_t connector = 1, *screens;
	int i, frame;

	swc.display = wl_display_create();
	swc.event_loop = wl_display_get_event_loop(swc.display);
	wl_signal_init(&swc.event_signal);
	swc.shm = shm_create(swc.display);
	swc.drm->fd = memfd_create("drm", 0);
	swc.drm->context = wld_drm_create_context(swc.drm->fd);
	assert(primary_plane_initialize(&plane, 1, &mode, &connector, 1));
	picture = wld_create_buffer(swc.shm->context, W, H, WLD_FORMAT_XRGB8888,
	                            WLD_FLAG_MAP);
	for (i = 0; i < W * H; ++i) {
		((uint32_t *)picture->map)[i] = 0x010101 + i;
	}
	pixman_region32_init_rect(&damage, 0, 0, W, H);
	for (frame = 0; frame < 8; ++frame) {
		if (frame == 4) { /* the one that is not on the screen */
			assert(handles == 2);
			screens = mmap(NULL, 3 * ROOM, PROT_READ | PROT_WRITE, MAP_SHARED,
			               swc.drm->fd, 0);
			memset((uint8_t *)screens + (3 - shown) * ROOM, 0, ROOM);
		}
		assert(primary_plane_flip(&plane, picture, &damage) == 0);
		if (frame == 0) {
			wl_event_loop_dispatch_idle(swc.event_loop);
			pixman_region32_fini(&damage);
			pixman_region32_init_rect(&damage, 3, 3, 1, 1);
		} else {
			plane.drm_handler.page_flip(&plane.drm_handler, 0);
		}
		if (frame >= 4) {
			assert(memcmp((uint8_t *)screens + shown * ROOM, picture->map,
			              W * H * 4) == 0);
		}
	}
	puts("ok	a screen buffer that the kernel has emptied is painted again");

	/* two frames of the GPU, two copies */
	assert(sets == 1);
	for (frame = 0; frame < 4; ++frame) {
		plane.gpu_frame = frame < 2 ? 77 : 0;
		assert(primary_plane_flip(&plane, picture, &damage) == 0);
		assert(sets == (frame < 2 ? 2 : 3));
		assert(frame < 2 ? shown == 77 && !plane.next
		                 : shown != 77 && plane.next);
		if (frame % 2 == 0) {
			wl_event_loop_dispatch_idle(swc.event_loop);
		} else {
			plane.drm_handler.page_flip(&plane.drm_handler, 0);
		}
	}
	puts("ok	the GPU's frames are shown, and copies after them");
	return 0;
}
