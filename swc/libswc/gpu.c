/* The graphics card, through GBM, EGL and GLES 2 only. */
#include "gpu.h"
#include "drm.h"
#include "internal.h"
#include "shm.h"
#include "util.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <gbm.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wld/wld.h>
#include <xf86drm.h>

enum { GPU_OBJECT_IMPORT = WLD_USER_ID + 1 };

struct gpu_texture {
	GLuint name;
	uint32_t width, height;
	bool opaque; /* its alpha means nothing */
};

struct import {
	struct wld_exporter exporter;
	struct wld_destructor destructor;
	struct gpu_texture texture;
	void *memory;
	size_t size;
	bool stale; /* the memory is */
};

struct vertex {
	GLfloat x, y, u, v;
};

/* what quads that are drawn at once have in common */
struct pen {
	const struct gpu_texture *texture;
	GLfloat colour[4], bounds[4];
	GLint filter;
	bool blend;
};

static struct {
	int fd; /* ours, in memory */
	dev_t device;
	struct gbm_device *gbm;
	EGLDisplay display;
	EGLContext context;
	bool modifiers;
	GLint most; /* pixels, across or down */
	struct gpu_format *formats;
	size_t formats_count;

	GLint screen, texel, bounds, colour, opaque;
	struct pen pen;
	struct vertex quads[6 * 256];
	int count;
	pixman_region32_t clip;
} gpu = {.fd = -1};

static PFNEGLCREATEIMAGEKHRPROC create_image;
static PFNEGLDESTROYIMAGEKHRPROC destroy_image;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC image_texture;

static const struct {
	uint32_t format;
	bool alpha;
} known[] = {
    {DRM_FORMAT_ARGB8888, true},     {DRM_FORMAT_XRGB8888, false},
    {DRM_FORMAT_ABGR8888, true},     {DRM_FORMAT_XBGR8888, false},
    {DRM_FORMAT_ARGB2101010, true},  {DRM_FORMAT_XRGB2101010, false},
    {DRM_FORMAT_ABGR2101010, true},  {DRM_FORMAT_XBGR2101010, false},
};

static const char vertex_source[] =
    "attribute vec4 at;\n"
    "uniform vec2 screen, texel;\n"
    "varying vec2 uv;\n"
    "void main() {\n"
    "	gl_Position = vec4(at.xy * screen - 1.0, 0.0, 1.0);\n"
    "	uv = at.zw * texel;\n"
    "}\n";
static const char fragment_source[] =
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "precision highp float;\n"
    "#else\n"
    "precision mediump float;\n"
    "#endif\n"
    "uniform sampler2D texture;\n"
    "uniform vec4 bounds, colour;\n"
    "uniform float opaque;\n"
    "varying vec2 uv;\n"
    "void main() {\n"
    "	vec4 c = texture2D(texture, clamp(uv, bounds.xy, bounds.zw));\n"
    "	c.a = max(c.a, opaque);\n"
    "	gl_FragColor = c * colour;\n"
    "}\n";

static bool
has(const char *list, const char *name)
{
	size_t n = strlen(name);

	for (; list && (list = strstr(list, name)); list += n) {
		if (list[n] == ' ' || list[n] == '\0') {
			return true;
		}
	}
	return false;
}

/* Drawing {{{ */

static bool
start_drawing(void)
{
	const char *sources[] = {vertex_source, fragment_source};
	const GLenum kinds[] = {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER};
	GLuint program = glCreateProgram(), shader;
	GLint ok;
	int i;

	for (i = 0; i < 2; ++i) {
		shader = glCreateShader(kinds[i]);
		glShaderSource(shader, 1, &sources[i], NULL);
		glCompileShader(shader);
		glAttachShader(program, shader);
	}
	glBindAttribLocation(program, 0, "at");
	glLinkProgram(program);
	glGetProgramiv(program, GL_LINK_STATUS, &ok);
	if (!ok) {
		return false;
	}
	glUseProgram(program);
	gpu.screen = glGetUniformLocation(program, "screen");
	gpu.texel = glGetUniformLocation(program, "texel");
	gpu.bounds = glGetUniformLocation(program, "bounds");
	gpu.colour = glGetUniformLocation(program, "colour");
	gpu.opaque = glGetUniformLocation(program, "opaque");
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, gpu.quads);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glDisable(GL_DITHER);
	glPixelStorei(GL_PACK_ALIGNMENT, 4);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	pixman_region32_init(&gpu.clip);
	return glGetError() == GL_NO_ERROR;
}

static void
flush(void)
{
	const struct pen *pen = &gpu.pen;

	if (!gpu.count) {
		return;
	}
	glBindTexture(GL_TEXTURE_2D, pen->texture->name);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, pen->filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, pen->filter);
	glUniform2f(gpu.texel, 1.f / pen->texture->width,
	            1.f / pen->texture->height);
	glUniform4fv(gpu.bounds, 1, pen->bounds);
	glUniform4fv(gpu.colour, 1, pen->colour);
	glUniform1f(gpu.opaque, pen->texture->opaque);
	(pen->blend ? glEnable : glDisable)(GL_BLEND);
	glDrawArrays(GL_TRIANGLES, 0, gpu.count);
	gpu.count = 0;
}

static void
set_target(GLuint framebuffer, uint32_t width, uint32_t height)
{
	flush();
	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
	glViewport(0, 0, width, height);
	glUniform2f(gpu.screen, 2.f / width, 2.f / height);
}

/* The part of the texture from u, v on, stretched by du, dv texels a pixel, to
 * what is inside the clip of the rectangle. */
static void
draw(const struct pen *pen, double u, double v, double du, double dv, int x,
     int y, int width, int height)
{
	const pixman_box32_t *clip;
	int n;

	if (memcmp(&gpu.pen, pen, sizeof(*pen)) != 0) {
		flush();
		gpu.pen = *pen;
	}
	clip = pixman_region32_rectangles(&gpu.clip, &n);
	for (; n--; ++clip) {
		int x1 = MAX(x, clip->x1), x2 = MIN(x + width, clip->x2);
		int y1 = MAX(y, clip->y1), y2 = MIN(y + height, clip->y2);
		struct vertex a = {x1, y1, u + (x1 - x) * du, v + (y1 - y) * dv};
		struct vertex b = {x2, y2, u + (x2 - x) * du, v + (y2 - y) * dv};

		if (x1 >= x2 || y1 >= y2) {
			continue;
		}
		if (gpu.count == ARRAY_LENGTH(gpu.quads)) {
			flush();
		}
		memcpy(&gpu.quads[gpu.count],
		       (struct vertex[6]){a,
		                          {b.x, a.y, b.u, a.v},
		                          {a.x, b.y, a.u, b.v},
		                          {a.x, b.y, a.u, b.v},
		                          {b.x, a.y, b.u, a.v},
		                          b},
		       6 * sizeof(struct vertex));
		gpu.count += 6;
	}
}

static void
set_bounds(struct pen *pen, double x, double y, double width, double height)
{
	double w = pen->texture->width, h = pen->texture->height;

	pen->bounds[0] = (x + MIN(width / 2, .5)) / w;
	pen->bounds[1] = (y + MIN(height / 2, .5)) / h;
	pen->bounds[2] = (x + MAX(width / 2, width - .5)) / w;
	pen->bounds[3] = (y + MAX(height / 2, height - .5)) / h;
}

/* }}} */

/* Buffers of programs {{{ */

static bool
import_export(struct wld_exporter *exporter, struct wld_buffer *buffer,
              uint32_t type, union wld_object *object)
{
	if (type != GPU_OBJECT_IMPORT) {
		return false;
	}
	object->ptr = wl_container_of(exporter, (struct import *)NULL, exporter);
	return true;
}

static struct import *
import_of(struct wld_buffer *buffer)
{
	union wld_object object;

	return buffer && wld_export(buffer, GPU_OBJECT_IMPORT, &object)
	           ? object.ptr
	           : NULL;
}

static void
import_free(struct import *import)
{
	if (gpu.context) {
		glDeleteTextures(1, &import->texture.name);
	}
	munmap(import->memory, import->size);
	free(import);
}

static void
import_destroy(struct wld_destructor *destructor)
{
	import_free(wl_container_of(destructor, (struct import *)NULL, destructor));
}

static bool
format_alpha(uint32_t format)
{
	size_t i;

	for (i = 0; i < ARRAY_LENGTH(known); ++i) {
		if (known[i].format == format) {
			return known[i].alpha;
		}
	}
	return false;
}

static GLuint
import_texture(const struct gpu_plane *planes, int count, uint32_t width,
               uint32_t height, uint32_t format, uint64_t modifier)
{
	static const EGLint names[][5] = {
	    {EGL_DMA_BUF_PLANE0_FD_EXT, EGL_DMA_BUF_PLANE0_OFFSET_EXT,
	     EGL_DMA_BUF_PLANE0_PITCH_EXT, EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT,
	     EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT},
	    {EGL_DMA_BUF_PLANE1_FD_EXT, EGL_DMA_BUF_PLANE1_OFFSET_EXT,
	     EGL_DMA_BUF_PLANE1_PITCH_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT,
	     EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT},
	    {EGL_DMA_BUF_PLANE2_FD_EXT, EGL_DMA_BUF_PLANE2_OFFSET_EXT,
	     EGL_DMA_BUF_PLANE2_PITCH_EXT, EGL_DMA_BUF_PLANE2_MODIFIER_LO_EXT,
	     EGL_DMA_BUF_PLANE2_MODIFIER_HI_EXT},
	    {EGL_DMA_BUF_PLANE3_FD_EXT, EGL_DMA_BUF_PLANE3_OFFSET_EXT,
	     EGL_DMA_BUF_PLANE3_PITCH_EXT, EGL_DMA_BUF_PLANE3_MODIFIER_LO_EXT,
	     EGL_DMA_BUF_PLANE3_MODIFIER_HI_EXT},
	};
	EGLint list[8 + 10 * 4 + 1] = {
	    EGL_WIDTH,          width,  EGL_HEIGHT,
	    height,             EGL_LINUX_DRM_FOURCC_EXT,
	    format,             EGL_IMAGE_PRESERVED_KHR,
	    EGL_TRUE,
	};
	EGLImageKHR image;
	GLuint name;
	int i, n = 8;

	for (i = 0; i < count; ++i) {
		list[n++] = names[i][0];
		list[n++] = planes[i].fd;
		list[n++] = names[i][1];
		list[n++] = planes[i].offset;
		list[n++] = names[i][2];
		list[n++] = planes[i].stride;
		if (modifier != DRM_FORMAT_MOD_INVALID) {
			list[n++] = names[i][3];
			list[n++] = modifier & 0xffffffff;
			list[n++] = names[i][4];
			list[n++] = modifier >> 32;
		}
	}
	list[n] = EGL_NONE;
	image = create_image(gpu.display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT,
	                     NULL, list);
	if (image == EGL_NO_IMAGE_KHR) {
		return 0;
	}
	flush();
	while (glGetError() != GL_NO_ERROR) {
	}
	glGenTextures(1, &name);
	glBindTexture(GL_TEXTURE_2D, name);
	image_texture(GL_TEXTURE_2D, image);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	destroy_image(gpu.display, image); /* the texture keeps what it needs */
	if (glGetError() != GL_NO_ERROR) {
		glDeleteTextures(1, &name);
		return 0;
	}
	return name;
}

struct wld_buffer *
gpu_import(const struct gpu_plane *planes, int count, uint32_t width,
           uint32_t height, uint32_t format, uint64_t modifier)
{
	struct import *import;
	struct wld_buffer *buffer;
	union wld_object object;

	if (width > (uint32_t)gpu.most || height > (uint32_t)gpu.most ||
	    !(import = calloc(1, sizeof(*import)))) {
		return NULL;
	}
	/* only touched if it is read */
	import->size = (size_t)width * height * 4;
	import->memory = mmap(NULL, import->size, PROT_READ | PROT_WRITE,
	                      MAP_ANON | MAP_PRIVATE, -1, 0);
	if (import->memory == MAP_FAILED) {
		free(import);
		return NULL;
	}
	import->texture = (struct gpu_texture){
	    import_texture(planes, count, width, height, format, modifier), width,
	    height, !format_alpha(format)};
	import->stale = true;
	object.ptr = import->memory;
	if (!import->texture.name ||
	    !(buffer = wld_import_buffer(swc.shm->context, WLD_OBJECT_DATA, object,
	                                 width, height,
	                                 import->texture.opaque
	                                     ? WLD_FORMAT_XRGB8888
	                                     : WLD_FORMAT_ARGB8888,
	                                 width * 4))) {
		import_free(import);
		return NULL;
	}
	import->exporter.export = &import_export;
	wld_buffer_add_exporter(buffer, &import->exporter);
	import->destructor.destroy = &import_destroy;
	wld_buffer_add_destructor(buffer, &import->destructor);
	return buffer;
}

void
gpu_changed(struct wld_buffer *buffer)
{
	struct import *import = import_of(buffer);

	if (import) {
		import->stale = true;
	}
}

void
gpu_sync(struct wld_buffer *buffer)
{
	struct import *import = import_of(buffer);
	struct pen pen = {.colour = {1, 1, 1, 1}, .filter = GL_NEAREST};
	GLuint copy, framebuffer;

	if (!import || !import->stale || !gpu.context) {
		return;
	}
	import->stale = false;
	/* not every format can be read, but any can be drawn */
	flush();
	glGenTextures(1, &copy);
	glBindTexture(GL_TEXTURE_2D, copy);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_BGRA_EXT, buffer->width, buffer->height,
	             0, GL_BGRA_EXT, GL_UNSIGNED_BYTE, NULL);
	glGenFramebuffers(1, &framebuffer);
	set_target(framebuffer, buffer->width, buffer->height);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
	                       copy, 0);
	pixman_region32_fini(&gpu.clip);
	pixman_region32_init_rect(&gpu.clip, 0, 0, buffer->width, buffer->height);
	pen.texture = &import->texture;
	set_bounds(&pen, 0, 0, buffer->width, buffer->height);
	draw(&pen, 0, 0, 1, 1, 0, 0, buffer->width, buffer->height);
	flush();
	glReadPixels(0, 0, buffer->width, buffer->height, GL_BGRA_EXT,
	             GL_UNSIGNED_BYTE, import->memory);
	glDeleteFramebuffers(1, &framebuffer);
	glDeleteTextures(1, &copy);
}

/* }}} */

/* Start and end {{{ */

const struct gpu_format *
gpu_formats(size_t *count, dev_t *device)
{
	*count = gpu.formats_count;
	*device = gpu.device;
	return gpu.context && gpu.formats_count ? gpu.formats : NULL;
}

static void
add_format(uint32_t format, uint64_t modifier)
{
	struct gpu_format *f = realloc(
	    gpu.formats, (gpu.formats_count + 1) * sizeof(*gpu.formats));

	if (f && gpu.formats_count < UINT16_MAX) {
		f[gpu.formats_count++] = (struct gpu_format){format, 0, modifier};
	}
	gpu.formats = f ? f : gpu.formats;
}

static void
find_formats(void)
{
	PFNEGLQUERYDMABUFFORMATSEXTPROC query_formats =
	    (void *)eglGetProcAddress("eglQueryDmaBufFormatsEXT");
	PFNEGLQUERYDMABUFMODIFIERSEXTPROC query_modifiers =
	    (void *)eglGetProcAddress("eglQueryDmaBufModifiersEXT");
	EGLint formats[256], n = 0, count, i;
	EGLuint64KHR modifiers[256];
	EGLBoolean external[256];
	size_t k;

	if (gpu.modifiers && query_formats && query_modifiers) {
		query_formats(gpu.display, ARRAY_LENGTH(formats), formats, &n);
	}
	for (k = 0; k < ARRAY_LENGTH(known); ++k) {
		for (i = 0; i < n && (uint32_t)formats[i] != known[k].format; ++i) {
		}
		if (i == n) {
			if (!n && k < 2) { /* all that can be known */
				add_format(known[k].format, DRM_FORMAT_MOD_INVALID);
			}
			continue;
		}
		count = 0;
		query_modifiers(gpu.display, known[k].format, ARRAY_LENGTH(modifiers),
		                modifiers, external, &count);
		for (i = 0; i < count; ++i) {
			if (!external[i]) {
				add_format(known[k].format, modifiers[i]);
			}
		}
		add_format(known[k].format, DRM_FORMAT_MOD_INVALID);
	}
}

/* The node that programs may open; they find it by its number. */
static bool
render_node(int fd, char *path, size_t size)
{
	drmDevicePtr device;
	struct stat st;
	int kind;

	if (drmGetDevice2(fd, 0, &device) != 0) {
		return false;
	}
	kind = device->available_nodes & 1 << DRM_NODE_RENDER ? DRM_NODE_RENDER
	                                                      : DRM_NODE_PRIMARY;
	snprintf(path, size, "%s", device->nodes[kind]);
	drmFreeDevice(&device);
	if (stat(path, &st) != 0) {
		return false;
	}
	gpu.device = st.st_rdev;
	return true;
}

static const char *
start(int fd, bool any)
{
	const char *extensions, *renderer;
	EGLint attributes[] = {EGL_CONTEXT_MAJOR_VERSION, 2, EGL_NONE};

	if (!(gpu.gbm = gbm_create_device(fd))) {
		return "no GBM";
	}
	gpu.display = eglGetPlatformDisplay(EGL_PLATFORM_GBM_KHR, gpu.gbm, NULL);
	if (gpu.display == EGL_NO_DISPLAY ||
	    !eglInitialize(gpu.display, NULL, NULL)) {
		gpu.display = EGL_NO_DISPLAY;
		return "no EGL";
	}
	extensions = eglQueryString(gpu.display, EGL_EXTENSIONS);
	if (!has(extensions, "EGL_EXT_image_dma_buf_import") ||
	    !has(extensions, "EGL_KHR_image_base") ||
	    !has(extensions, "EGL_KHR_no_config_context") ||
	    !has(extensions, "EGL_KHR_surfaceless_context")) {
		return "EGL cannot share buffers";
	}
	gpu.modifiers = has(extensions, "EGL_EXT_image_dma_buf_import_modifiers");
	eglBindAPI(EGL_OPENGL_ES_API);
	gpu.context = eglCreateContext(gpu.display, EGL_NO_CONFIG_KHR,
	                               EGL_NO_CONTEXT, attributes);
	if (gpu.context == EGL_NO_CONTEXT ||
	    !eglMakeCurrent(gpu.display, EGL_NO_SURFACE, EGL_NO_SURFACE,
	                    gpu.context)) {
		return "no GLES 2 context";
	}
	renderer = (const char *)glGetString(GL_RENDERER);
	if (!any && (!renderer || strstr(renderer, "llvmpipe") ||
	             strstr(renderer, "softpipe"))) {
		return "it is software";
	}
	extensions = (const char *)glGetString(GL_EXTENSIONS);
	create_image = (void *)eglGetProcAddress("eglCreateImageKHR");
	destroy_image = (void *)eglGetProcAddress("eglDestroyImageKHR");
	image_texture = (void *)eglGetProcAddress("glEGLImageTargetTexture2DOES");
	if (!has(extensions, "GL_OES_EGL_image") ||
	    !has(extensions, "GL_EXT_texture_format_BGRA8888") ||
	    !has(extensions, "GL_EXT_read_format_bgra") || !create_image ||
	    !destroy_image || !image_texture || !start_drawing()) {
		return "GLES 2 lacks something";
	}
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &gpu.most);
	find_formats();
	fprintf(stderr, "GPU: %s\n", renderer);
	return NULL;
}

void
gpu_initialize(void)
{
	const char *wish = getenv("SWC_GPU"), *error;
	char path[64];
	bool forced = wish && *wish && strcmp(wish, "0") != 0;
	int fd = swc.backend == &swc.drm->backend ? swc.drm->fd : -1;

	/* a test or the console's framebuffer has it only if it asks */
	if ((wish && !forced) || (fd < 0 && !forced)) {
		return;
	}
	if (fd < 0) {
		fd = gpu.fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
	}
	error = fd < 0                                     ? "no device"
	        : !render_node(fd, path, sizeof(path))     ? "an odd device"
	                                                   : start(fd, forced);
	if (error) {
		WARNING("The GPU is not used: %s\n", error);
		gpu_finalize();
	}
}

void
gpu_finalize(void)
{
	if (gpu.display != EGL_NO_DISPLAY) {
		eglMakeCurrent(gpu.display, EGL_NO_SURFACE, EGL_NO_SURFACE,
		               EGL_NO_CONTEXT);
		eglTerminate(gpu.display);
	}
	if (gpu.gbm) {
		gbm_device_destroy(gpu.gbm);
	}
	if (gpu.fd >= 0) {
		close(gpu.fd);
	}
	free(gpu.formats);
	memset(&gpu, 0, sizeof(gpu));
	gpu.fd = -1;
}

/* }}} */
