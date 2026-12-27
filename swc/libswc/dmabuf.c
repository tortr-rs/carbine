/* zwp_linux_dmabuf_v1: buffers that programs draw with the GPU. */
#include "dmabuf.h"
#include "gpu.h"
#include "internal.h"
#include "util.h"
#include "wayland_buffer.h"

#include <drm_fourcc.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <unistd.h>
#include <wayland-server.h>
#include <wld/wld.h>

#include "linux-dmabuf-v1-server-protocol.h"

struct params {
	struct gpu_plane planes[4];
	uint64_t modifiers[4];
	bool used;
};

static struct {
	const struct gpu_format *formats;
	size_t count;
	dev_t device;
	int table; /* the formats in a file */
} dmabuf;

static void
params_destroy(struct wl_resource *resource)
{
	struct params *params = wl_resource_get_user_data(resource);
	int i;

	for (i = 0; i < 4; ++i) {
		if (params->planes[i].fd >= 0) {
			close(params->planes[i].fd);
		}
	}
	free(params);
}

static void
add(struct wl_client *client, struct wl_resource *resource, int32_t fd,
    uint32_t i, uint32_t offset, uint32_t stride, uint32_t modifier_hi,
    uint32_t modifier_lo)
{
	struct params *params = wl_resource_get_user_data(resource);

	if (params->used) {
		wl_resource_post_error(resource,
		                       ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_ALREADY_USED,
		                       "these made a buffer already");
	} else if (i >= 4) {
		wl_resource_post_error(resource,
		                       ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_IDX,
		                       "no buffer has a plane %u", i);
	} else if (params->planes[i].fd >= 0) {
		wl_resource_post_error(resource,
		                       ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_SET,
		                       "plane %u was added before", i);
	} else {
		params->planes[i] = (struct gpu_plane){fd, offset, stride};
		params->modifiers[i] = (uint64_t)modifier_hi << 32 | modifier_lo;
		return;
	}
	close(fd);
}

/* An error that ends the client, or 0. */
static int
check(const struct params *params, int count, int32_t width, int32_t height,
      uint32_t format)
{
	size_t k;
	int i;

	if (count == 0) {
		return ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INCOMPLETE;
	}
	for (i = 0; i < 4; ++i) {
		if (i >= count && params->planes[i].fd >= 0) {
			return ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INCOMPLETE;
		}
		if (i < count && params->modifiers[i] != params->modifiers[0]) {
			return ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_FORMAT;
		}
	}
	for (k = 0; dmabuf.formats[k].format != format ||
	            dmabuf.formats[k].modifier != params->modifiers[0];) {
		if (++k == dmabuf.count) {
			return ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_FORMAT;
		}
	}
	if (width <= 0 || height <= 0) {
		return ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_DIMENSIONS;
	}
	/* Mesa's iris takes any size for true, so this is what keeps the GPU
	 * inside the buffer; all formats have 4 bytes a pixel */
	for (i = 0; i < count; ++i) {
		const struct gpu_plane *p = &params->planes[i];
		bool linear = params->modifiers[0] == DRM_FORMAT_MOD_LINEAR;
		off_t size = lseek(p->fd, 0, SEEK_END);
		/* the other planes are about the first: how large depends */
		uint64_t end = p->offset + (uint64_t)p->stride * (i ? 1 : height);

		if (size < 0 || !p->stride || p->stride & 3 ||
		    end > (uint64_t)size || p->offset & (linear ? 3 : 4095) ||
		    (linear && p->stride < (uint64_t)width * 4)) {
			return ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_OUT_OF_BOUNDS;
		}
	}
	return 0;
}

static void
create(struct wl_client *client, struct wl_resource *resource, uint32_t id,
       int32_t width, int32_t height, uint32_t format, uint32_t flags)
{
	struct params *params = wl_resource_get_user_data(resource);
	struct wld_buffer *buffer = NULL;
	struct wl_resource *made;
	int count, error;

	if (params->used) {
		wl_resource_post_error(resource,
		                       ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_ALREADY_USED,
		                       "these made a buffer already");
		return;
	}
	params->used = true;
	for (count = 0; count < 4 && params->planes[count].fd >= 0; ++count) {
	}
	if ((error = check(params, count, width, height, format))) {
		wl_resource_post_error(resource, error, "%dx%d %.4s is not a buffer",
		                       width, height, (const char *)&format);
		return;
	}
	/* no program asks for the flags */
	if (!flags) {
		buffer = gpu_import(params->planes, count, width, height, format,
		                    params->modifiers[0]);
	}
	if (!buffer) {
		if (id) {
			wl_resource_post_error(
			    resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_WL_BUFFER,
			    "the GPU cannot use this buffer");
		} else {
			zwp_linux_buffer_params_v1_send_failed(resource);
		}
		return;
	}
	if (!(made = wayland_buffer_create_resource(client, 1, id, buffer))) {
		wld_buffer_unreference(buffer);
		wl_resource_post_no_memory(resource);
	} else if (!id) {
		zwp_linux_buffer_params_v1_send_created(resource, made);
	}
}

static void
create_later(struct wl_client *client, struct wl_resource *resource,
             int32_t width, int32_t height, uint32_t format, uint32_t flags)
{
	create(client, resource, 0, width, height, format, flags);
}

static const struct zwp_linux_buffer_params_v1_interface params_impl = {
    .destroy = destroy_resource,
    .add = add,
    .create = create_later,
    .create_immed = create,
};

static void
create_params(struct wl_client *client, struct wl_resource *resource,
              uint32_t id)
{
	struct params *params = calloc(1, sizeof(*params));
	struct wl_resource *made =
	    params ? wl_resource_create(client,
	                                &zwp_linux_buffer_params_v1_interface,
	                                wl_resource_get_version(resource), id)
	           : NULL;
	int i;

	if (!made) {
		free(params);
		wl_resource_post_no_memory(resource);
		return;
	}
	for (i = 0; i < 4; ++i) {
		params->planes[i].fd = -1;
	}
	wl_resource_set_implementation(made, &params_impl, params,
	                               &params_destroy);
}

static const struct zwp_linux_dmabuf_feedback_v1_interface feedback_impl = {
    .destroy = destroy_resource,
};

/* Linux programs know the device by the number that the kernel makes up for
 * them: major 226, and the minor from the name, drm/128. */
static dev_t
device_for(struct wl_client *client)
{
	int mib[] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, 0};
	struct kinfo_proc p;
	size_t size = sizeof(p);
	const char *name = strrchr(devname(dmabuf.device, S_IFCHR), '/');

	wl_client_get_credentials(client, &mib[3], NULL, NULL);
	if (!name || sysctl(mib, 4, &p, &size, NULL, 0) != 0 || !size ||
	    strncmp(p.ki_emul, "Linux", 5) != 0) {
		return dmabuf.device;
	}
	return 226 << 8 | (atoi(name + 1) & 255);
}

/* The same for every surface, and it never changes. */
static void
get_feedback(struct wl_client *client, struct wl_resource *resource,
             uint32_t id)
{
	dev_t number = device_for(client);
	struct wl_array device = {sizeof(number), 0, &number}, indices;
	struct wl_resource *f;
	uint16_t *index;
	size_t i;

	f = wl_resource_create(client, &zwp_linux_dmabuf_feedback_v1_interface,
	                       wl_resource_get_version(resource), id);
	wl_array_init(&indices);
	if (!f || !(index = wl_array_add(&indices,
	                                 dmabuf.count * sizeof(*index)))) {
		wl_resource_post_no_memory(resource);
		return;
	}
	for (i = 0; i < dmabuf.count; ++i) {
		index[i] = i;
	}
	wl_resource_set_implementation(f, &feedback_impl, NULL, NULL);
	zwp_linux_dmabuf_feedback_v1_send_format_table(
	    f, dmabuf.table, dmabuf.count * sizeof(*dmabuf.formats));
	zwp_linux_dmabuf_feedback_v1_send_main_device(f, &device);
	zwp_linux_dmabuf_feedback_v1_send_tranche_target_device(f, &device);
	zwp_linux_dmabuf_feedback_v1_send_tranche_flags(f, 0);
	zwp_linux_dmabuf_feedback_v1_send_tranche_formats(f, &indices);
	zwp_linux_dmabuf_feedback_v1_send_tranche_done(f);
	zwp_linux_dmabuf_feedback_v1_send_done(f);
	wl_array_release(&indices);
}

static void
get_surface_feedback(struct wl_client *client, struct wl_resource *resource,
                     uint32_t id, struct wl_resource *surface)
{
	get_feedback(client, resource, id);
}

static const struct zwp_linux_dmabuf_v1_interface dmabuf_impl = {
    .destroy = destroy_resource,
    .create_params = create_params,
    .get_default_feedback = get_feedback,
    .get_surface_feedback = get_surface_feedback,
};

static void
bind_dmabuf(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	const struct gpu_format *f = dmabuf.formats;
	struct wl_resource *resource;
	size_t i;

	resource = wl_resource_create(client, &zwp_linux_dmabuf_v1_interface,
	                              version, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &dmabuf_impl, NULL, NULL);
	for (i = 0; version < 4 && i < dmabuf.count; ++i) {
		if (version == 3) {
			zwp_linux_dmabuf_v1_send_modifier(
			    resource, f[i].format, f[i].modifier >> 32,
			    f[i].modifier & 0xffffffff);
		} else if (f[i].modifier == DRM_FORMAT_MOD_INVALID) {
			zwp_linux_dmabuf_v1_send_format(resource, f[i].format);
		}
	}
}

struct wl_global *
dmabuf_create(struct wl_display *display)
{
	size_t size;

	if (!(dmabuf.formats = gpu_formats(&dmabuf.count, &dmabuf.device))) {
		return NULL;
	}
	size = dmabuf.count * sizeof(*dmabuf.formats);
	/* all clients get the same file, so none may write to it */
	dmabuf.table = memfd_create("formats", MFD_CLOEXEC | MFD_ALLOW_SEALING);
	if (dmabuf.table < 0 ||
	    write(dmabuf.table, dmabuf.formats, size) != (ssize_t)size ||
	    fcntl(dmabuf.table, F_ADD_SEALS,
	          F_SEAL_SEAL | F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE) != 0) {
		WARNING("No GPU for programs: the formats cannot be shared\n");
		return NULL;
	}
	return wl_global_create(display, &zwp_linux_dmabuf_v1_interface, 4, NULL,
	                        &bind_dmabuf);
}
