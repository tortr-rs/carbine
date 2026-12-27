/* swc: drm.c
 *
 * Copyright (c) 2013-2020 Michael Forney
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "drm.h"
#include "compositor.h"
#include "event.h"
#include "internal.h"
#include "launch.h"
#include "output.h"
#include "plane.h"
#include "screen.h"
#include "util.h"

#include <dirent.h>
#include <drm.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <wayland-server.h>
#include <wld/drm.h>
#include <wld/wld.h>
#include <xf86drm.h>

struct swc_drm swc_drm;

static void
drm_finalize(void);
static bool
drm_create_screens(void);

#define DEVD "/var/run/devd.seqpacket.pipe"
#define SETTLE_MS 300 /* one plug makes several events */
#define POLL_MS 3000

static struct {
	struct wl_event_source *event_source, *devd_source, *timer;
	struct wl_listener swc_listener;
	struct wl_list planes;
	int devd;
	bool told; /* by devd, and not looked yet */
} drm = {.devd = -1};

static int
select_card(const struct dirent *entry)
{
	unsigned num;
	return sscanf(entry->d_name, "card%u", &num) == 1;
}

static bool
find_primary_drm_device(char *path, size_t size)
{
	struct dirent **cards, *card = NULL;
	int num_cards, ret;
	unsigned index;
	FILE *file;
	unsigned char boot_vga;

	num_cards = scandir("/dev/dri", &cards, &select_card, &alphasort);

	if (num_cards == -1) {
		return false;
	}

	for (index = 0; index < num_cards; ++index) {
		snprintf(path, size, "/sys/class/drm/%s/device/boot_vga",
		         cards[index]->d_name);

		if ((file = fopen(path, "r"))) {
			ret = fscanf(file, "%hhu", &boot_vga);
			fclose(file);

			if (ret == 1 && boot_vga) {
				free(card);
				card = cards[index];
				DEBUG("/dev/dri/%s is the primary GPU\n", card->d_name);
				break;
			}
		}

		if (!card) {
			card = cards[index];
		} else {
			free(cards[index]);
		}
	}

	free(cards);

	if (!card) {
		return false;
	}

	if (snprintf(path, size, "/dev/dri/%s", card->d_name) >= size) {
		return false;
	}

	free(card);
	return true;
}

static bool
find_available_crtc(drmModeRes *resources, drmModeConnector *connector,
                    uint32_t taken_crtcs, int *crtc_index)
{
	int i, j;
	uint32_t possible_crtcs;
	drmModeEncoder *encoder;

	for (i = 0; i < connector->count_encoders; ++i) {
		encoder = drmModeGetEncoder(swc.drm->fd, connector->encoders[i]);
		if (!encoder) {
			continue;
		}
		possible_crtcs = encoder->possible_crtcs;
		drmModeFreeEncoder(encoder);

		for (j = 0; j < resources->count_crtcs; ++j) {
			if ((possible_crtcs & (1 << j)) && !(taken_crtcs & (1 << j))) {
				*crtc_index = j;
				return true;
			}
		}
	}

	return false;
}

static void
handle_vblank(int fd, unsigned int sequence, unsigned int sec,
              unsigned int usec, void *data)
{
}

static void
handle_page_flip(int fd, unsigned int sequence, unsigned int sec,
                 unsigned int usec, unsigned int crtc_id, void *data)
{
	struct drm_handler *handler;
	struct screen *screen;

	/* the screen may have been unplugged since */
	wl_list_for_each(screen, &swc.screens, link)
	{
		handler = &screen->planes.primary.drm_handler;
		if (handler == data && screen->crtc == crtc_id) {
			handler->page_flip(handler, sec * 1000 + usec / 1000);
			break;
		}
	}
}

static drmEventContext event_context = {
    .version = DRM_EVENT_CONTEXT_VERSION,
    .vblank_handler = handle_vblank,
    .page_flip_handler2 = handle_page_flip,
};

static int
handle_data(int fd, uint32_t mask, void *data)
{
	drmHandleEvent(fd, &event_context);
	return 1;
}

bool
drm_initialize(void)
{
	uint64_t val;
	char primary[PATH_MAX];

	if (!find_primary_drm_device(primary, sizeof(primary))) {
		ERROR("Could not find DRM device\n");
		goto error0;
	}

	swc.drm->fd = launch_open_device(primary, O_RDWR | O_CLOEXEC);
	if (swc.drm->fd == -1) {
		ERROR("Could not open DRM device at %s\n", primary);
		goto error0;
	}
	if (drmSetClientCap(swc.drm->fd, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1) < 0) {
		ERROR("Could not enable DRM universal planes\n");
		goto error1;
	}
	if (drmGetCap(swc.drm->fd, DRM_CAP_CURSOR_WIDTH, &val) < 0) {
		val = 64;
	}
	swc.drm->cursor_w = val;
	if (drmGetCap(swc.drm->fd, DRM_CAP_CURSOR_HEIGHT, &val) < 0) {
		val = 64;
	}
	swc.drm->cursor_h = val;
	if (!(swc.drm->context = wld_drm_create_context(swc.drm->fd))) {
		ERROR("Could not create WLD DRM context\n");
		goto error1;
	}
	swc.drm->backend = (struct swc_backend){
	    .cursor_context = swc.drm->context,
	    .cursor_width = swc.drm->cursor_w,
	    .cursor_height = swc.drm->cursor_h,
	    .input = true,
	    .create_screens = &drm_create_screens,
	    .present = &primary_plane_flip,
	    .finalize = &drm_finalize,
	};
	swc.backend = &swc.drm->backend;

	drm.event_source = wl_event_loop_add_fd(
	    swc.event_loop, swc.drm->fd, WL_EVENT_READABLE, &handle_data, NULL);
	if (!drm.event_source) {
		ERROR("Could not create DRM event source\n");
		goto error2;
	}

	return true;

error2:
	wld_destroy_context(swc.drm->context);
	return false;
error1:
	close(swc.drm->fd);
error0:
	return false;
}

static void
drm_finalize(void)
{
	if (drm.timer) {
		wl_event_source_remove(drm.timer);
	}
	if (drm.devd_source) {
		wl_event_source_remove(drm.devd_source);
		close(drm.devd);
	}
	wl_event_source_remove(drm.event_source);
	wld_destroy_context(swc.drm->context); /* closes the fd */
}

static struct screen *
screen_of(uint32_t connector, struct output **output)
{
	struct screen *screen;

	wl_list_for_each(screen, &swc.screens, link)
	{
		*output = screen_output(screen);
		if ((*output)->connector == connector) {
			return screen;
		}
	}
	return NULL;
}

/* Another monitor may hang on the same connector. */
static bool
same_monitor(struct output *output, drmModeConnector *connector)
{
	struct mode mode;
	struct mode *modes = output->modes.data;

	if (!connector->count_modes) {
		return false;
	}
	mode_initialize(&mode, &connector->modes[0]);
	return output->physical_width == connector->mmWidth &&
	       output->physical_height == connector->mmHeight &&
	       mode_equal(&mode, &modes[0]);
}

static void
plug(drmModeRes *resources, drmModeConnector *connector)
{
	struct plane *plane, *cursor_plane = NULL;
	struct output *output;
	struct screen *screen;
	uint32_t taken_crtcs = 0;
	int i, crtc_index;

	wl_list_for_each(screen, &swc.screens, link)
	{
		for (i = 0; i < resources->count_crtcs; ++i) {
			if (resources->crtcs[i] == screen->crtc) {
				taken_crtcs |= 1 << i;
			}
		}
	}
	if (!find_available_crtc(resources, connector, taken_crtcs,
	                         &crtc_index)) {
		WARNING("Could not find CRTC for connector %u\n",
		        connector->connector_id);
		return;
	}
	wl_list_for_each(plane, &drm.planes, link)
	{
		if (plane->type == DRM_PLANE_TYPE_CURSOR && !plane->screen &&
		    plane->possible_crtcs & 1 << crtc_index) {
			cursor_plane = plane;
			break;
		}
	}
	if (!cursor_plane) {
		WARNING("Could not find cursor plane for CRTC %d\n", crtc_index);
	}
	if ((output = output_new(connector)) &&
	    !screen_new(resources->crtcs[crtc_index], output, cursor_plane)) {
		output_destroy(output);
	}
}

static void
unplug(struct screen *screen)
{
	uint32_t crtc = screen->crtc;

	if (swc.screens.next == swc.screens.prev) {
		/* the windows need some place: it stays until there is another */
		screen_output(screen)->lost = true;
		return;
	}
	screen_remove(screen);
	drmModeSetCrtc(swc.drm->fd, crtc, 0, 0, 0, NULL, 0, NULL);
}

/* Compare the connectors with our screens.  probe: ask the monitors, which
 * takes a while; else only where the kernel says that something changed. */
static bool
scan(bool probe)
{
	drmModeRes *resources = drmModeGetResources(swc.drm->fd);
	drmModeConnector *connector, *come[32];
	struct screen *screen, *gone[32];
	struct output *output;
	int i, ncome = 0, ngone = 0;

	if (!resources) {
		ERROR("Could not get DRM resources\n");
		return false;
	}
	for (i = 0; i < MIN(resources->count_connectors, 32); ++i) {
		screen = screen_of(resources->connectors[i], &output);
		if (!probe) {
			connector = drmModeGetConnectorCurrent(swc.drm->fd,
			                                       resources->connectors[i]);
			if (!connector) {
				continue;
			}
			bool on = connector->connection == DRM_MODE_CONNECTED;

			drmModeFreeConnector(connector);
			if (on == (screen && !output->lost)) {
				continue;
			}
		}
		connector = drmModeGetConnector(swc.drm->fd, resources->connectors[i]);
		if (!connector) {
			continue;
		}
		if (connector->connection != DRM_MODE_CONNECTED) {
			if (screen) {
				gone[ngone++] = screen;
			}
		} else if (screen && (!connector->count_modes ||
		                      same_monitor(output, connector))) {
			if (output->lost) {
				output->lost = false;
				screen->planes.primary.need_modeset = true;
				compositor_place_screens();
			}
		} else if (connector->count_modes) { /* or it is not awake yet */
			if (screen) {
				gone[ngone++] = screen;
			}
			come[ncome++] = connector;
			continue;
		}
		drmModeFreeConnector(connector);
	}
	/* first those that go, for their CRTCs; the last one after others came */
	while (ngone > 1 || (ngone && swc.screens.next != swc.screens.prev)) {
		unplug(gone[--ngone]);
	}
	for (i = 0; i < ncome; ++i) {
		plug(resources, come[i]);
		drmModeFreeConnector(come[i]);
	}
	if (ngone) {
		unplug(gone[0]);
	}
	drmModeFreeResources(resources);
	return true;
}

/* Hotplug: devd passes the kernel's word on.  Without it we look ourselves. */

static int
handle_devd(int fd, uint32_t mask, void *data)
{
	char event[1024];
	ssize_t n;

	while ((n = recv(fd, event, sizeof(event) - 1, MSG_DONTWAIT)) > 0) {
		event[n] = '\0';
		if (strstr(event, "system=DRM") && strstr(event, "type=HOTPLUG")) {
			drm.told = true;
			wl_event_source_timer_update(drm.timer, SETTLE_MS);
		}
	}
	if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
		wl_event_source_remove(drm.devd_source);
		drm.devd_source = NULL;
		close(drm.devd);
		drm.devd = -1;
		wl_event_source_timer_update(drm.timer, POLL_MS);
	}
	return 0;
}

static void
connect_devd(void)
{
	struct sockaddr_un addr = {.sun_family = AF_LOCAL, .sun_path = DEVD};
	int fd = socket(PF_LOCAL, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);

	if (fd < 0) {
		return;
	}
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
	    !(drm.devd_source =
	          wl_event_loop_add_fd(swc.event_loop, fd, WL_EVENT_READABLE,
	                               &handle_devd, NULL))) {
		close(fd);
		return;
	}
	drm.devd = fd;
}

static int
handle_timer(void *data)
{
	if (!swc.active) {
		return 0; /* it comes again when we are */
	}
	if (drm.devd < 0) {
		connect_devd();
		if (drm.devd < 0) {
			wl_event_source_timer_update(drm.timer, POLL_MS);
		}
	}
	scan(drm.told);
	drm.told = false;
	return 0;
}

static void
handle_swc_event(struct wl_listener *listener, void *data)
{
	struct event *event = data;

	if (event->type == SWC_EVENT_ACTIVATED) {
		wl_event_source_timer_update(drm.timer, SETTLE_MS);
	}
}

static bool
drm_create_screens(void)
{
	drmModePlaneRes *plane_ids;
	struct plane *plane;
	uint32_t i;

	plane_ids = drmModeGetPlaneResources(swc.drm->fd);
	if (!plane_ids) {
		ERROR("Could not get DRM plane resources\n");
		return false;
	}
	wl_list_init(&drm.planes);
	for (i = 0; i < plane_ids->count_planes; ++i) {
		plane = plane_new(plane_ids->planes[i]);
		if (plane) {
			wl_list_insert(&drm.planes, &plane->link);
		}
	}
	drmModeFreePlaneResources(plane_ids);

	drm.timer = wl_event_loop_add_timer(swc.event_loop, &handle_timer, NULL);
	if (!drm.timer || !scan(true)) {
		return false;
	}
	drm.swc_listener.notify = &handle_swc_event;
	wl_signal_add(&swc.event_signal, &drm.swc_listener);
	connect_devd();
	if (drm.devd < 0) {
		wl_event_source_timer_update(drm.timer, POLL_MS);
	}
	return true;
}

enum { WLD_USER_OBJECT_FRAMEBUFFER = WLD_USER_ID };

struct framebuffer {
	struct wld_exporter exporter;
	struct wld_destructor destructor;
	uint32_t id;
};

static bool
framebuffer_export(struct wld_exporter *exporter, struct wld_buffer *buffer,
                   uint32_t type, union wld_object *object)
{
	struct framebuffer *framebuffer =
	    wl_container_of(exporter, framebuffer, exporter);

	switch (type) {
	case WLD_USER_OBJECT_FRAMEBUFFER:
		object->u32 = framebuffer->id;
		break;
	default:
		return false;
	}

	return true;
}

static void
framebuffer_destroy(struct wld_destructor *destructor)
{
	struct framebuffer *framebuffer =
	    wl_container_of(destructor, framebuffer, destructor);

	drmModeRmFB(swc.drm->fd, framebuffer->id);
	free(framebuffer);
}

uint32_t
drm_get_framebuffer(struct wld_buffer *buffer)
{
	struct framebuffer *framebuffer;
	union wld_object object;
	int ret;

	if (!buffer) {
		return 0;
	}

	if (wld_export(buffer, WLD_USER_OBJECT_FRAMEBUFFER, &object)) {
		return object.u32;
	}

	if (!wld_export(buffer, WLD_DRM_OBJECT_HANDLE, &object)) {
		ERROR("Could not get buffer handle\n");
		return 0;
	}

	if (!(framebuffer = malloc(sizeof(*framebuffer)))) {
		return 0;
	}

	ret = drmModeAddFB2(swc.drm->fd, buffer->width, buffer->height,
	                    buffer->format, (uint32_t[4]){object.u32},
	                    (uint32_t[4]){buffer->pitch}, (uint32_t[4]){0},
	                    &framebuffer->id, 0);
	if (ret < 0) {
		free(framebuffer);
		return 0;
	}

	framebuffer->exporter.export = &framebuffer_export;
	wld_buffer_add_exporter(buffer, &framebuffer->exporter);
	framebuffer->destructor.destroy = &framebuffer_destroy;
	wld_buffer_add_destructor(buffer, &framebuffer->destructor);

	return framebuffer->id;
}
