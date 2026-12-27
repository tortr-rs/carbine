/* swc: primary_plane.c
 *
 * Copyright (c) 2013, 2014, 2016 Michael Forney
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

#include "primary_plane.h"
#include "event.h"
#include "internal.h"
#include "shm.h"
#include "util.h"

#include <errno.h>
#include <wld/drm.h>
#include <wld/wld.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

static bool
update(struct view *view)
{
	return true;
}

static int
attach(struct view *view, struct wld_buffer *buffer)
{
	return 0;
}

static bool
move(struct view *view, int32_t x, int32_t y)
{
	view_set_position(view, x, y);
	return true;
}

static const struct view_impl view_impl = {
    .update = update,
    .attach = attach,
    .move = move,
};

static void
send_frame(void *data)
{
	struct primary_plane *plane = data;

	if (plane->next) { /* or that was before another mode was set */
		if (plane->shown) {
			wld_surface_release(plane->surface, plane->shown);
		}
		plane->shown = plane->next;
		plane->next = NULL;
	}
	view_frame(&plane->view, get_time());
}

static void
handle_page_flip(struct drm_handler *handler, uint32_t time)
{
	struct primary_plane *plane = wl_container_of(handler, plane, drm_handler);

	send_frame(plane);
}

/* The buffer, copied to one that can be shown. */
static bool
copy(struct primary_plane *plane, struct wld_buffer *buffer,
     pixman_region32_t *damage)
{
	pixman_region32_t *total;

	if (!(total = wld_surface_damage(plane->surface, damage)) ||
	    !wld_set_target_surface(swc.shm->renderer, plane->surface)) {
		return false;
	}
	if (wld_dumb_lost(swc.shm->renderer->target)) {
		pixman_region32_union_rect(total, total, 0, 0, buffer->width,
		                           buffer->height);
	}
	wld_copy_region(swc.shm->renderer, buffer, 0, 0, total);
	wld_flush(swc.shm->renderer);
	plane->next = wld_surface_take(plane->surface);
	return true;
}

int
primary_plane_flip(struct primary_plane *plane, struct wld_buffer *buffer,
                   pixman_region32_t *damage)
{
	uint32_t fb = plane->gpu_frame;
	int ret;

	if (plane->gpu != (fb != 0)) { /* not every buffer may follow any other */
		plane->gpu = fb != 0;
		plane->need_modeset = true;
	}
	if (!fb) {
		if (!copy(plane, buffer, damage)) {
			return -ENOMEM;
		}
		fb = drm_get_framebuffer(plane->next);
	}
	if (plane->need_modeset) {
		ret = drmModeSetCrtc(swc.drm->fd, plane->crtc, fb, 0, 0,
		                     plane->connectors.data, plane->connectors.size / 4,
		                     &plane->mode.info);
		if (ret == 0) {
			wl_event_loop_add_idle(swc.event_loop, &send_frame, plane);
			plane->need_modeset = false;
		}
	} else {
		ret = drmModePageFlip(swc.drm->fd, plane->crtc, fb,
		                      DRM_MODE_PAGE_FLIP_EVENT, &plane->drm_handler);
	}
	if (ret != 0) {
		ret = -errno;
		ERROR("Could not show frame: %s\n", strerror(errno));
		if (plane->next) {
			wld_surface_release(plane->surface, plane->next);
			plane->next = NULL;
		}
	}
	return ret;
}

static void
handle_swc_event(struct wl_listener *listener, void *data)
{
	struct event *event = data;
	struct primary_plane *plane =
	    wl_container_of(listener, plane, swc_listener);

	if (event->type == SWC_EVENT_ACTIVATED) {
		plane->need_modeset = true;
		/* its flip was lost with the console */
		if (plane->next) {
			wld_surface_release(plane->surface, plane->next);
			plane->next = NULL;
		}
	}
}

bool
primary_plane_initialize(struct primary_plane *plane, uint32_t crtc,
                         struct mode *mode, uint32_t *connectors,
                         uint32_t num_connectors)
{
	uint32_t *ids;

	memset(plane, 0, sizeof(*plane));
	wl_array_init(&plane->connectors);
	if (crtc) {
		if (!(plane->original_crtc_state = drmModeGetCrtc(swc.drm->fd, crtc))) {
			ERROR("Failed to get CRTC state for CRTC %u: %s\n", crtc,
			      strerror(errno));
			return false;
		}
		ids = wl_array_add(&plane->connectors, num_connectors * sizeof(*ids));
		plane->surface =
		    wld_create_surface(swc.drm->context, mode->width, mode->height,
		                       WLD_FORMAT_XRGB8888, WLD_FLAG_MAP);
		if (!ids || !plane->surface) {
			ERROR("Failed to allocate the screen's buffers\n");
			wl_array_release(&plane->connectors);
			drmModeFreeCrtc(plane->original_crtc_state);
			return false;
		}
		memcpy(ids, connectors, num_connectors * sizeof(*ids));
		plane->need_modeset = true;
		plane->drm_handler.page_flip = &handle_page_flip;
	}
	plane->crtc = crtc;
	view_initialize(&plane->view, &view_impl);
	plane->view.geometry.width = mode->width;
	plane->view.geometry.height = mode->height;
	plane->mode = *mode;
	plane->swc_listener.notify = &handle_swc_event;
	wl_signal_add(&swc.event_signal, &plane->swc_listener);

	return true;
}

bool
primary_plane_set_mode(struct primary_plane *plane, const struct mode *mode)
{
	struct wld_surface *surface;

	if (plane->crtc) {
		surface =
		    wld_create_surface(swc.drm->context, mode->width, mode->height,
		                       WLD_FORMAT_XRGB8888, WLD_FLAG_MAP);
		if (!surface) {
			ERROR("Failed to allocate the screen's buffers\n");
			return false;
		}
		wld_destroy_surface(plane->surface);
		plane->surface = surface;
		plane->shown = plane->next = NULL;
		plane->need_modeset = true;
	}
	plane->mode = *mode;
	return true;
}

void
primary_plane_finalize(struct primary_plane *plane)
{
	drmModeCrtcPtr crtc = plane->original_crtc_state;

	wl_list_remove(&plane->swc_listener.link);
	wl_array_release(&plane->connectors);
	if (plane->timer) {
		wl_event_source_remove(plane->timer);
	}
	if (crtc) {
		drmModeSetCrtc(swc.drm->fd, crtc->crtc_id, crtc->buffer_id, crtc->x,
		               crtc->y, NULL, 0, &crtc->mode);
		drmModeFreeCrtc(crtc);
		wld_destroy_surface(plane->surface);
	}
}
