/* gputest show shm|MODIFIER [FRAMES [crop|wide]]	a window with a pattern; MODIFIER
 *	as in the formats' table, or "any"; crop: a part of it, stretched; wide: more
 *	than a texture can be
 * gputest bad	buffers that are none, each of which may only end its own client
 * gputest same A.png B.png MOST X Y WIDTH HEIGHT	no channel there differs by more
 * gputest	the modifiers there are */
#include <cairo.h>
#include <drm_fourcc.h>
#include <errno.h>
#include <fcntl.h>
#include <gbm.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xf86drm.h>

#include "linux-dmabuf-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "xdg-shell-client-protocol.h"

enum { W = 301, H = 203 };

struct format {
	uint32_t format, pad;
	uint64_t modifier;
};

static struct wl_display *display;
static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct wp_viewporter *viewporter;
static struct xdg_wm_base *wm;
static struct zwp_linux_dmabuf_v1 *dmabuf;
static struct format *formats;
static size_t count;
static dev_t device;
static bool configured, framed;
static int releases;
static struct gbm_device *gbm;

static void
ping(void *data, struct xdg_wm_base *w, uint32_t serial)
{
	xdg_wm_base_pong(w, serial);
}
static const struct xdg_wm_base_listener wm_listener = {ping};

static void
configure(void *data, struct xdg_surface *s, uint32_t serial)
{
	xdg_surface_ack_configure(s, serial);
	configured = true;
}
static const struct xdg_surface_listener surface_listener = {configure};

static void
size(void *data, struct xdg_toplevel *t, int32_t w, int32_t h,
     struct wl_array *states)
{
}
static void
done(void *data, struct xdg_toplevel *t)
{
	exit(0);
}
static void
none(void)
{
}
static const struct xdg_toplevel_listener toplevel_listener = {
    size, done, (void *)none, (void *)none};

static void
frame(void *data, struct wl_callback *c, uint32_t time)
{
	wl_callback_destroy(c);
	framed = true;
}
static const struct wl_callback_listener frame_listener = {frame};

static void
release(void *data, struct wl_buffer *b)
{
	*(bool *)data = false;
	++releases;
}
static const struct wl_buffer_listener buffer_listener = {release};

static void
table(void *data, struct zwp_linux_dmabuf_feedback_v1 *f, int32_t fd,
      uint32_t bytes)
{
	void *mine = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

	if (mine != MAP_FAILED || ftruncate(fd, 0) == 0) {
		puts("NOT	clients can change the table of formats");
		exit(1);
	}
	formats = mmap(NULL, bytes, PROT_READ, MAP_PRIVATE, fd, 0);
	count = bytes / sizeof(*formats);
	close(fd);
}
static void
main_device(void *data, struct zwp_linux_dmabuf_feedback_v1 *f,
            struct wl_array *a)
{
	memcpy(&device, a->data, sizeof(device));
}
static const struct zwp_linux_dmabuf_feedback_v1_listener feedback_listener = {
    (void *)none, table,        main_device,  (void *)none,
    (void *)none, (void *)none, (void *)none,
};

static void
global(void *data, struct wl_registry *r, uint32_t name, const char *interface,
       uint32_t version)
{
	if (strcmp(interface, "wl_compositor") == 0) {
		compositor = wl_registry_bind(r, name, &wl_compositor_interface, 4);
	} else if (strcmp(interface, "wl_shm") == 0) {
		shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
	} else if (strcmp(interface, "wp_viewporter") == 0) {
		viewporter = wl_registry_bind(r, name, &wp_viewporter_interface, 1);
	} else if (strcmp(interface, "xdg_wm_base") == 0) {
		wm = wl_registry_bind(r, name, &xdg_wm_base_interface, 1);
		xdg_wm_base_add_listener(wm, &wm_listener, NULL);
	} else if (strcmp(interface, "zwp_linux_dmabuf_v1") == 0) {
		dmabuf =
		    wl_registry_bind(r, name, &zwp_linux_dmabuf_v1_interface, 4);
		zwp_linux_dmabuf_feedback_v1_add_listener(
		    zwp_linux_dmabuf_v1_get_default_feedback(dmabuf),
		    &feedback_listener, NULL);
	}
}
static const struct wl_registry_listener registry_listener = {global,
                                                              (void *)none};

static void
meet(void)
{
	drmDevicePtr d;

	if (!(display = wl_display_connect(NULL))) {
		puts("NOT	no compositor");
		exit(1);
	}
	compositor = NULL;
	dmabuf = NULL;
	wl_registry_add_listener(wl_display_get_registry(display),
	                         &registry_listener, NULL);
	wl_display_roundtrip(display);
	wl_display_roundtrip(display);
	if (dmabuf && !gbm) {
		if (drmGetDeviceFromDevId(device, 0, &d) != 0 ||
		    !(d->available_nodes & 1 << DRM_NODE_RENDER)) {
			puts("NOT	the device cannot be found by its number");
			exit(1);
		}
		gbm = gbm_create_device(
		    open(d->nodes[DRM_NODE_RENDER], O_RDWR | O_CLOEXEC));
	}
}

static uint32_t
pixel(int x, int y, int n)
{
	if (x < 8 || y < 8 || x >= W - 8 || y >= H - 8) {
		return 0xff000000 | (x * 7 & 255) << 16 | (y * 5 & 255) << 8;
	}
	return 0xff000000 | ((x + n) * 3 & 255) << 16 | (y & 255) << 8 |
	       ((x ^ y) & 255);
}

static struct wl_buffer *
draw_shm(int w, int n)
{
	int fd = memfd_create("pattern", MFD_CLOEXEC), i;
	struct wl_shm_pool *pool;
	uint32_t *p;

	ftruncate(fd, w * H * 4);
	p = mmap(NULL, w * H * 4, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	for (i = 0; i < w * H; ++i) {
		p[i] = pixel(i % w, i / w, n);
	}
	pool = wl_shm_create_pool(shm, fd, w * H * 4);
	return wl_shm_pool_create_buffer(pool, 0, w, H, w * 4,
	                                 WL_SHM_FORMAT_XRGB8888);
}

static struct wl_buffer *
draw_dmabuf(uint64_t modifier, int n)
{
	struct zwp_linux_buffer_params_v1 *params =
	    zwp_linux_dmabuf_v1_create_params(dmabuf);
	struct gbm_bo *bo =
	    modifier == DRM_FORMAT_MOD_INVALID
	        ? gbm_bo_create(gbm, W, H, GBM_FORMAT_XRGB8888,
	                        GBM_BO_USE_RENDERING)
	        : gbm_bo_create_with_modifiers2(gbm, W, H, GBM_FORMAT_XRGB8888,
	                                        &modifier, 1, GBM_BO_USE_RENDERING);
	void *map = NULL;
	uint32_t stride, *p;
	int i, x, y;

	if (!bo || !(p = gbm_bo_map(bo, 0, 0, W, H, GBM_BO_TRANSFER_WRITE, &stride,
	                            &map))) {
		printf("NOT	no buffer with modifier %#jx: %s\n", (uintmax_t)modifier,
		       strerror(errno));
		exit(1);
	}
	for (y = 0; y < H; ++y) {
		for (x = 0; x < W; ++x) {
			p[y * stride / 4 + x] = pixel(x, y, n);
		}
	}
	gbm_bo_unmap(bo, map);
	for (i = 0; i < gbm_bo_get_plane_count(bo); ++i) {
		zwp_linux_buffer_params_v1_add(
		    params, gbm_bo_get_fd_for_plane(bo, i), i, gbm_bo_get_offset(bo, i),
		    gbm_bo_get_stride_for_plane(bo, i), modifier >> 32,
		    modifier & 0xffffffff);
	}
	return zwp_linux_buffer_params_v1_create_immed(params, W, H,
	                                               DRM_FORMAT_XRGB8888, 0);
}

static int
show(const char *how, int frames, const char *special)
{
	int width = strcmp(special, "wide") == 0 ? 20000 : W;
	struct wp_viewport *viewport;
	struct wl_surface *s;
	struct xdg_surface *xdg;
	struct xdg_toplevel *top;
	struct wl_buffer *b[4];
	bool busy[4] = {false};
	uint64_t modifier = strcmp(how, "any") == 0 ? DRM_FORMAT_MOD_INVALID
	                                            : strtoull(how, NULL, 0);
	int i, n, most = 0;

	meet();
	if (strcmp(how, "shm") != 0 && !dmabuf) {
		puts("NOT	no linux-dmabuf");
		return 1;
	}
	for (i = 0; i < 4; ++i) {
		b[i] = strcmp(how, "shm") == 0 ? draw_shm(width, i)
		                                : draw_dmabuf(modifier, i);
		wl_buffer_add_listener(b[i], &buffer_listener, &busy[i]);
	}
	s = wl_compositor_create_surface(compositor);
	if (strcmp(special, "crop") == 0) {
		viewport = wp_viewporter_get_viewport(viewporter, s);
		wp_viewport_set_source(viewport, wl_fixed_from_double(20.5),
		                       wl_fixed_from_int(30), wl_fixed_from_int(100),
		                       wl_fixed_from_double(77.25));
		wp_viewport_set_destination(viewport, 260, 190);
	}
	xdg = xdg_wm_base_get_xdg_surface(wm, s);
	xdg_surface_add_listener(xdg, &surface_listener, NULL);
	top = xdg_surface_get_toplevel(xdg);
	xdg_toplevel_add_listener(top, &toplevel_listener, NULL);
	xdg_toplevel_set_title(top, "gputest");
	wl_surface_commit(s);
	while (!configured && wl_display_dispatch(display) >= 0) {
	}
	for (n = 0; n < frames; ++n) {
		/* the last picture is always the same */
		for (i = n < frames - 1; i < 4 && busy[i]; ++i) {
		}
		if (i == 4) {
			puts("NOT	buffers do not come back");
			return 1;
		}
		most = i > most ? i : most;
		busy[i] = true;
		wl_surface_attach(s, b[i], 0, 0);
		wl_surface_damage_buffer(s, 0, 0, width, H);
		wl_callback_add_listener(wl_surface_frame(s), &frame_listener, NULL);
		wl_surface_commit(s);
		framed = false;
		while (!framed && wl_display_dispatch(display) >= 0) {
		}
	}
	printf("%d frames, %d buffers, %d released\n", frames, most, releases);
	fflush(stdout);
	while (wl_display_dispatch(display) >= 0) {
	}
	return wl_display_get_error(display) != 0;
}

static void
failed(void *data, struct zwp_linux_buffer_params_v1 *p)
{
	*(int *)data = -1;
}
static void
created(void *data, struct zwp_linux_buffer_params_v1 *p, struct wl_buffer *b)
{
	*(int *)data = 1;
}
static const struct zwp_linux_buffer_params_v1_listener params_listener = {
    created, failed};

static int
bad(void)
{
	struct {
		const char *what;
		int fd, plane;
		int32_t width, height;
		uint32_t format, offset, stride;
		uint64_t modifier;
		uint32_t flags;
		int error; /* -1: it fails, -2: that or an error */
	} t[] = {
#define P(e) ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_##e
	    {"more rows than there are", -1, 0, W, 4 * H, 0, 0, 0, 0, 0,
	     P(OUT_OF_BOUNDS)},
	    {"a great stride", -1, 0, W, H, 0, 0, 0xfffffffc, 0, 0,
	     P(OUT_OF_BOUNDS)},
	    {"a small stride", -1, 0, W, H, 0, 0, 64, 0, 0, P(OUT_OF_BOUNDS)},
	    {"no stride", -1, 0, W, H, 0, 0, 1, 0, 0, P(OUT_OF_BOUNDS)},
	    {"a great offset", -1, 0, W, H, 0, 0xfffff000, 0, 0, 0,
	     P(OUT_OF_BOUNDS)},
	    {"an odd offset", -1, 0, W, H / 2, 0, 3, 0, 0, 0, P(OUT_OF_BOUNDS)},
	    {"an odd stride", -1, 0, W, H / 2, 0, 0, W * 4 + 1, 0, 0,
	     P(OUT_OF_BOUNDS)},
	    {"no width", -1, 0, 0, H, 0, 0, 0, 0, 0, P(INVALID_DIMENSIONS)},
	    {"a negative height", -1, 0, W, -H, 0, 0, 0, 0, 0,
	     P(INVALID_DIMENSIONS)},
	    {"a great width", -1, 0, INT32_MAX, 1, 0, 0, 0, 0, 0,
	     P(OUT_OF_BOUNDS)},
	    {"an unknown modifier", -1, 0, W, H, 0, 0, 0, 0x7700000000000007, 0,
	     P(INVALID_FORMAT)},
	    {"an unknown format", -1, 0, W, H, 0x20202020, 0, 0, 0, 0,
	     P(INVALID_FORMAT)},
	    {"flags", -1, 0, W, H, 0, 0, 0, 0, 1, -1},
	    {"only the second plane", -1, 1, W, H, 0, 0, 0, 0, 0, P(INCOMPLETE)},
	    {"plane 9", -1, 9, W, H, 0, 0, 0, 0, 0, P(PLANE_IDX)},
	    {"a socket", 1, 0, W, H, 0, 0, 0, 0, 0, P(OUT_OF_BOUNDS)},
	    {"a file", 2, 0, W, H, 0, 0, 0, 0, 0, -1},
	    {"the device itself", 3, 0, W, H, 0, 0, 0, 0, 0, -2},
	};
	struct zwp_linux_buffer_params_v1 *params;
	const struct wl_interface *interface;
	struct gbm_bo *bo;
	uint64_t linear = DRM_FORMAT_MOD_LINEAR;
	uint32_t id;
	int fds[2], wrong = 0, fd, got, error;
	size_t i;

	meet();
	if (!gbm) {
		puts("NOT	no linux-dmabuf");
		return 1;
	}
	bo = gbm_bo_create_with_modifiers2(gbm, W, H, GBM_FORMAT_XRGB8888, &linear,
	                                   1, GBM_BO_USE_RENDERING);
	for (i = 0; bo && i < sizeof(t) / sizeof(*t); ++i) {
		meet();
		if (t[i].fd == 1) {
			socketpair(AF_UNIX, SOCK_STREAM, 0, fds);
			fd = fds[0];
		} else if (t[i].fd == 2) {
			fd = memfd_create("none", 0);
			ftruncate(fd, 1 << 20);
		} else {
			fd = t[i].fd == 3 ? dup(gbm_device_get_fd(gbm)) : gbm_bo_get_fd(bo);
		}
		got = error = 0;
		params = zwp_linux_dmabuf_v1_create_params(dmabuf);
		zwp_linux_buffer_params_v1_add_listener(params, &params_listener, &got);
		zwp_linux_buffer_params_v1_add(
		    params, fd, t[i].plane, t[i].offset,
		    t[i].stride ? t[i].stride : gbm_bo_get_stride(bo),
		    t[i].modifier >> 32, t[i].modifier & 0xffffffff);
		zwp_linux_buffer_params_v1_create(
		    params, t[i].width, t[i].height,
		    t[i].format ? t[i].format : DRM_FORMAT_XRGB8888, t[i].flags);
		if (wl_display_roundtrip(display) < 0) {
			error = wl_display_get_protocol_error(display, &interface, &id);
		}
		if (t[i].error == -1 ? got != -1 || error
		    : t[i].error == -2 ? got == 1
		                       : error != t[i].error || got) {
			printf("NOT	%s: event %d, error %d\n", t[i].what, got, error);
			wrong = 1;
		}
		wl_display_disconnect(display);
		close(fd);
	}
	meet();
	if (!wrong) {
		puts("ok	bad buffers cost only who sends them");
	}
	return wrong;
}

static int
same(char **a)
{
	cairo_surface_t *s[2] = {cairo_image_surface_create_from_png(a[0]),
	                         cairo_image_surface_create_from_png(a[1])};
	int most = atoi(a[2]), x = atoi(a[3]), y = atoi(a[4]), w = atoi(a[5]) * 4;
	int bottom = y + atoi(a[6]), i, d, worst = 0, n = 0;
	int stride = cairo_image_surface_get_stride(s[0]);

	if (cairo_surface_status(s[0]) || cairo_surface_status(s[1]) ||
	    cairo_image_surface_get_stride(s[1]) != stride ||
	    x * 4 + w > stride || cairo_image_surface_get_height(s[0]) < bottom ||
	    cairo_image_surface_get_height(s[1]) < bottom) {
		printf("%s and %s cannot be compared\n", a[0], a[1]);
		return 1;
	}
	for (; y < bottom; ++y) {
		unsigned char *p = cairo_image_surface_get_data(s[0]) + y * stride;
		unsigned char *q = cairo_image_surface_get_data(s[1]) + y * stride;

		for (i = x * 4; i < x * 4 + w; ++i) {
			d = i % 4 == 3 ? 0 : abs(p[i] - q[i]);
			worst = d > worst ? d : worst;
			n += d > most;
		}
	}
	printf("worst %d, %d over %d\n", worst, n, most);
	return n > 0;
}

int
main(int argc, char **argv)
{
	size_t i;

	if (argc == 9 && strcmp(argv[1], "same") == 0) {
		return same(argv + 2);
	}

	if (argc > 2 && strcmp(argv[1], "show") == 0) {
		return show(argv[2], argc > 3 ? atoi(argv[3]) : 1,
		            argc > 4 ? argv[4] : "");
	}
	if (argc > 1 && strcmp(argv[1], "bad") == 0) {
		return bad();
	}
	meet();
	for (i = 0; i < count; ++i) { /* the modifiers there are to try */
		if (formats[i].format == DRM_FORMAT_XRGB8888 &&
		    formats[i].modifier != DRM_FORMAT_MOD_INVALID) {
			printf("%#jx\n", (uintmax_t)formats[i].modifier);
		}
	}
	return !dmabuf;
}
