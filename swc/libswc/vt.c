/* The framebuffer of a vt(4) console, for machines without a DRM driver. The
 * launcher owns the console: it sets graphics mode, handles switching and puts
 * everything back, also after a crash. */
#include "backend.h"
#include "drm.h"
#include "internal.h"
#include "launch.h"
#include "launch/protocol.h"
#include "screen.h"
#include "util.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/consio.h>
#include <sys/fbio.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wld/pixman.h>
#include <wld/wld.h>

static struct {
	int fd;
	uint32_t width, height, pitch;
	uint8_t *map;
} vt;

static bool
create_screens(void)
{
	struct mode mode = {0};

	mode_initialize_simple(&mode, vt.width, vt.height, 60000);
	return backend_create_screen(&mode, 1, 0, 0, "console") != NULL;
}

static int
present(struct primary_plane *plane, struct wld_buffer *buffer,
        pixman_region32_t *damage)
{
	pixman_box32_t *b;
	int n, y;

	for (b = pixman_region32_rectangles(damage, &n); n--; ++b) {
		for (y = b->y1; y < b->y2; ++y) {
			memcpy(vt.map + (size_t)y * vt.pitch + b->x1 * 4,
			       (uint8_t *)buffer->map + (size_t)y * buffer->pitch +
			           b->x1 * 4,
			       (b->x2 - b->x1) * 4);
		}
	}
	backend_frame_later(plane);
	return 0;
}

static void
finalize(void)
{
	munmap(vt.map, (size_t)vt.pitch * vt.height);
	close(vt.fd);
}

static struct swc_backend backend = {
    .cursor_width = 64,
    .cursor_height = 64,
    .input = true,
    .create_screens = &create_screens,
    .present = &present,
    .finalize = &finalize,
};

bool
vt_initialize(void)
{
	const char *tty = getenv(SWC_LAUNCH_TTY_ENV);
	struct fbtype type;
	u_int pitch;

	if (!tty || (vt.fd = launch_open_device(tty, O_RDWR | O_CLOEXEC)) < 0) {
		ERROR("Could not open the console\n");
		return false;
	}
	if (ioctl(vt.fd, FBIOGTYPE, &type) < 0 ||
	    ioctl(vt.fd, FBIO_GETLINEWIDTH, &pitch) < 0) {
		ERROR("The console has no framebuffer: %s\n", strerror(errno));
		goto error;
	}
	if (type.fb_depth != 32 || type.fb_width <= 0 || type.fb_height <= 0 ||
	    pitch < (u_int)type.fb_width * 4) {
		ERROR("Console of %dx%d, %d bits: only 32 are supported\n",
		      type.fb_width, type.fb_height, type.fb_depth);
		goto error;
	}
	vt.width = type.fb_width;
	vt.height = type.fb_height;
	vt.pitch = pitch;
	vt.map = mmap(NULL, (size_t)pitch * vt.height, PROT_READ | PROT_WRITE,
	              MAP_SHARED, vt.fd, 0);
	if (vt.map == MAP_FAILED) {
		ERROR("Could not map the console: %s\n", strerror(errno));
		goto error;
	}
	backend.cursor_context = wld_pixman_create_context();
	swc.backend = &backend;
	return true;

error:
	close(vt.fd);
	return false;
}
