/* The graphics card, through GBM, EGL and GLES 2 only. */
#include "gpu.h"
#include "drm.h"
#include "internal.h"
#include "paint.h"
#include "shm.h"
#include "swc.h"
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
#include <xf86drmMode.h>

/* here they are pixman's own */
#undef pixman_image_composite32
#undef pixman_image_fill_boxes
#undef pixman_image_set_clip_region32
#undef pixman_image_set_source_clipping
#undef pixman_image_set_transform
#undef pixman_image_set_repeat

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

struct gpu_contents {
	struct gpu_texture texture;
	pixman_region32_t damage;
	bool all;
};

/* what is known of an image that is painted from */
struct picture {
	struct gpu_texture texture; /* if it is not a surface's */
	struct gpu_contents **contents;
	struct wld_buffer *buffer;
	double x, y, dx, dy;
	bool turned, repeats, clips;
	pixman_region32_t clip;
};

struct frame {
	struct gbm_bo *bo;
	struct gpu_texture texture;
	GLuint framebuffer;
	uint32_t id;             /* for KMS */
	pixman_region32_t lacks; /* what the others were given since */
};

struct gpu_screen {
	struct wl_list link;
	pixman_image_t *image;
	struct frame frames[3], *drawn, *next, *shown;
	int failures;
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
	bool paints; /* the screens too */
	bool lost;
	GLint most; /* pixels, across or down */
	struct gpu_format *formats;
	size_t formats_count;

	GLint size, texel, bounds, colour, opaque;
	struct pen pen;
	struct vertex quads[6 * 256];
	int count;
	pixman_region32_t clip;

	struct wl_list screens;
	struct gpu_screen *screen; /* that is painted now */
	struct gpu_texture white;
} gpu = {.fd = -1};

static PFNEGLCREATEIMAGEKHRPROC create_image;
static PFNEGLDESTROYIMAGEKHRPROC destroy_image;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC image_texture;
static PFNGLGETGRAPHICSRESETSTATUSEXTPROC reset_status;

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
	gpu.size = glGetUniformLocation(program, "screen");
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
	wl_list_init(&gpu.screens);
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
	glUniform2f(gpu.size, 2.f / width, 2.f / height);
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

	if (gpu.lost || width > (uint32_t)gpu.most ||
	    height > (uint32_t)gpu.most || !(import = calloc(1, sizeof(*import)))) {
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

	if (!import || !import->stale || !gpu.context || gpu.lost) {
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

/* Textures from memory {{{ */

static void
texture_free(struct gpu_texture *texture)
{
	if (texture->name && gpu.context) {
		flush(); /* it may be painted from yet */
		glDeleteTextures(1, &texture->name);
	}
	texture->name = 0;
}

static void
texture_new(struct gpu_texture *texture, uint32_t width, uint32_t height,
            bool opaque)
{
	texture_free(texture);
	*texture = (struct gpu_texture){0, width, height, opaque};
	glGenTextures(1, &texture->name);
	glBindTexture(GL_TEXTURE_2D, texture->name);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_BGRA_EXT, width, height, 0, GL_BGRA_EXT,
	             GL_UNSIGNED_BYTE, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

/* pitch is in bytes, and whole pixels */
static void
texture_write(struct gpu_texture *texture, const void *data, uint32_t pitch,
              const pixman_box32_t *box)
{
	const uint8_t *p = data;

	flush(); /* that may be of the old one */
	glBindTexture(GL_TEXTURE_2D, texture->name);
	glPixelStorei(GL_UNPACK_ROW_LENGTH_EXT, pitch / 4);
	glTexSubImage2D(GL_TEXTURE_2D, 0, box->x1, box->y1, box->x2 - box->x1,
	                box->y2 - box->y1, GL_BGRA_EXT, GL_UNSIGNED_BYTE,
	                p + (size_t)box->y1 * pitch + (size_t)box->x1 * 4);
}

static void
picture_free(pixman_image_t *image, void *data)
{
	struct picture *picture = data;

	texture_free(&picture->texture);
	pixman_region32_fini(&picture->clip);
	free(picture);
}

/* NULL without a GPU, which nobody minds */
static struct picture *
picture_of(pixman_image_t *image)
{
	struct picture *picture = pixman_image_get_destroy_data(image);

	if (!picture && gpu.context && (picture = calloc(1, sizeof(*picture)))) {
		pixman_region32_init(&picture->clip);
		pixman_image_set_destroy_function(image, &picture_free, picture);
	}
	return picture;
}

void
gpu_contents_damage(struct gpu_contents **contents,
                    const pixman_region32_t *damage)
{
	struct gpu_contents *c = *contents;

	if (!c) { /* it is all new when it is painted */
		return;
	}
	if (damage) {
		pixman_region32_union(&c->damage, &c->damage, damage);
	} else {
		c->all = true;
	}
}

void
gpu_contents_use(struct gpu_contents **contents, struct wld_buffer *buffer,
                 pixman_image_t *image)
{
	struct picture *picture = picture_of(image);

	if (picture) {
		picture->contents = contents;
		picture->buffer = buffer;
	}
}

void
gpu_contents_free(struct gpu_contents **contents)
{
	if (*contents) {
		texture_free(&(*contents)->texture);
		pixman_region32_fini(&(*contents)->damage);
		free(*contents);
		*contents = NULL;
	}
}

static const struct gpu_texture *
contents_texture(struct gpu_contents **contents, struct wld_buffer *b)
{
	struct import *import = import_of(b);
	struct gpu_contents *c = *contents;
	bool opaque = b->format != WLD_FORMAT_ARGB8888;
	const pixman_box32_t *box;
	int n;

	if (import) {
		gpu_contents_free(contents);
		return &import->texture;
	}
	if (!c) {
		if (!(c = *contents = calloc(1, sizeof(*c)))) {
			return NULL;
		}
		pixman_region32_init(&c->damage);
	}
	if (!c->texture.name || c->texture.width != b->width ||
	    c->texture.height != b->height) {
		texture_new(&c->texture, b->width, b->height, opaque);
		c->all = true;
	}
	c->texture.opaque = opaque;
	if (c->all) {
		pixman_region32_reset(&c->damage, &(pixman_box32_t){0, 0, b->width,
		                                                    b->height});
	}
	pixman_region32_intersect_rect(&c->damage, &c->damage, 0, 0, b->width,
	                               b->height);
	box = pixman_region32_rectangles(&c->damage, &n);
	if (n > 16) {
		box = pixman_region32_extents(&c->damage);
		n = 1;
	}
	for (; n--; ++box) {
		texture_write(&c->texture, b->map, b->pitch, box);
	}
	pixman_region32_clear(&c->damage);
	c->all = false;
	return &c->texture;
}

/* All of an image that does not change any more. Masks become white. */
static bool
picture_upload(struct picture *picture, pixman_image_t *image)
{
	pixman_format_code_t format = pixman_image_get_format(image);
	int w = pixman_image_get_width(image), h = pixman_image_get_height(image);
	pixman_image_t *white = NULL, *copy = NULL;

	if (PIXMAN_FORMAT_BPP(format) != 32) {
		white = pixman_image_create_solid_fill(
		    &(pixman_color_t){0xffff, 0xffff, 0xffff, 0xffff});
		copy = pixman_image_create_bits(PIXMAN_a8r8g8b8, w, h, NULL, 0);
		if (white && copy) {
			pixman_image_composite32(PIXMAN_OP_SRC, white, image, copy, 0, 0, 0,
			                         0, 0, 0, w, h);
			image = copy;
		}
	}
	if (PIXMAN_FORMAT_BPP(pixman_image_get_format(image)) == 32) {
		texture_new(&picture->texture, w, h, format == PIXMAN_x8r8g8b8);
		texture_write(&picture->texture, pixman_image_get_data(image),
		              pixman_image_get_stride(image),
		              &(pixman_box32_t){0, 0, w, h});
	}
	if (white) {
		pixman_image_unref(white);
	}
	if (copy) {
		pixman_image_unref(copy);
	}
	return picture->texture.name;
}

/* The texture that has the image at x, y. */
static const struct gpu_texture *
texture_of(pixman_image_t *image, double *x, double *y)
{
	struct picture *picture;
	struct gpu_screen *screen;
	ptrdiff_t at;

	*x = *y = 0;
	wl_list_for_each(screen, &gpu.screens, link)
	{
		if (screen->image == image) {
			return screen->drawn ? &screen->drawn->texture : NULL;
		}
	}
	if (!(picture = picture_of(image))) {
		return NULL;
	}
	if (picture->contents) {
		if (picture->buffer->width > (uint32_t)gpu.most ||
		    picture->buffer->height > (uint32_t)gpu.most) {
			return NULL;
		}
		at = (uint8_t *)pixman_image_get_data(image) -
		     (uint8_t *)picture->buffer->map;
		*x = at % picture->buffer->pitch / 4;
		*y = at / picture->buffer->pitch;
		return contents_texture(picture->contents, picture->buffer);
	}
	if (!picture->texture.name &&
	    (pixman_image_get_width(image) > gpu.most ||
	     pixman_image_get_height(image) > gpu.most ||
	     !picture_upload(picture, image))) {
		return NULL;
	}
	return &picture->texture;
}

/* }}} */

/* Pixman's calls {{{ */

static bool
painting(pixman_image_t *dst)
{
	return gpu.screen && gpu.screen->image == dst;
}

/* the colour of an image that is nothing else */
static uint32_t
solid(pixman_image_t *image)
{
	uint32_t argb = 0;
	pixman_image_t *one =
	    pixman_image_create_bits_no_clear(PIXMAN_a8r8g8b8, 1, 1, &argb, 4);

	if (one) {
		pixman_image_composite32(PIXMAN_OP_SRC, image, NULL, one, 0, 0, 0, 0, 0,
		                         0, 1, 1);
		pixman_image_unref(one);
	}
	return argb;
}

static void
set_colour(struct pen *pen, uint32_t argb)
{
	pen->colour[0] = (argb >> 16 & 0xff) / 255.f;
	pen->colour[1] = (argb >> 8 & 0xff) / 255.f;
	pen->colour[2] = (argb & 0xff) / 255.f;
	pen->colour[3] = (argb >> 24) / 255.f;
}

static void
fill(uint32_t argb, bool blend, int x, int y, int width, int height)
{
	struct pen pen = {
	    .texture = &gpu.white, .filter = GL_NEAREST, .blend = blend};

	set_colour(&pen, argb);
	set_bounds(&pen, 0, 0, 1, 1);
	draw(&pen, 0, 0, 0, 0, x, y, width, height);
}

/* What the GPU cannot hold comes from pixman, as big as it is on the screen. */
static void
composite_large(pixman_op_t op, pixman_image_t *src, pixman_image_t *mask,
                int32_t src_x, int32_t src_y, int32_t mask_x, int32_t mask_y,
                int32_t x, int32_t y, int32_t width, int32_t height)
{
	pixman_image_t *dst = gpu.screen->image, *part;
	int x1 = MAX(x, 0), x2 = MIN(x + width, pixman_image_get_width(dst));
	int y1 = MAX(y, 0), y2 = MIN(y + height, pixman_image_get_height(dst));

	if (x1 >= x2 || y1 >= y2 ||
	    !(part = pixman_image_create_bits(PIXMAN_a8r8g8b8, x2 - x1, y2 - y1,
	                                      NULL, 0))) {
		return;
	}
	x -= x1;
	y -= y1;
	pixman_image_composite32(PIXMAN_OP_SRC, src, mask, part, src_x - x,
	                         src_y - y, mask_x - x, mask_y - y, 0, 0, x2 - x1,
	                         y2 - y1);
	paint_composite(op, part, NULL, dst, 0, 0, 0, 0, x1, y1, x2 - x1, y2 - y1);
	pixman_image_unref(part);
}

void
paint_composite(pixman_op_t op, pixman_image_t *src, pixman_image_t *mask,
                pixman_image_t *dst, int32_t src_x, int32_t src_y,
                int32_t mask_x, int32_t mask_y, int32_t x, int32_t y,
                int32_t width, int32_t height)
{
	struct pen pen = {.colour = {1, 1, 1, 1},
	                  .filter = GL_NEAREST,
	                  .blend = op != PIXMAN_OP_SRC};
	struct picture *picture = pixman_image_get_destroy_data(src);
	pixman_image_t *image = src;
	pixman_region32_t clip;
	double u, v, dx = 1, dy = 1, at_x, at_y;
	int w, h;

	if (!painting(dst)) {
		if (picture) {
			gpu_sync(picture->buffer);
		}
		pixman_image_composite32(op, src, mask, dst, src_x, src_y, mask_x,
		                         mask_y, x, y, width, height);
		return;
	}
	if (!pixman_image_get_data(src)) { /* a colour through a mask */
		set_colour(&pen, solid(src));
		if (!(image = mask)) {
			fill(solid(src), pen.blend, x, y, width, height);
			return;
		}
		picture = pixman_image_get_destroy_data(image);
		src_x = mask_x;
		src_y = mask_y;
	} else if (mask) { /* it is an alpha for all */
		set_colour(&pen, (solid(mask) >> 24) * 0x01010101u);
	}
	if (!(pen.texture = texture_of(image, &at_x, &at_y))) {
		composite_large(op, src, mask, src_x, src_y, mask_x, mask_y, x, y,
		                width, height);
		return;
	}
	w = pixman_image_get_width(image);
	h = pixman_image_get_height(image);
	set_bounds(&pen, at_x, at_y, w, h);
	u = src_x;
	v = src_y;
	if (picture && picture->turned) {
		dx = picture->dx;
		dy = picture->dy;
		u = u * dx + picture->x;
		v = v * dy + picture->y;
		pen.filter = GL_LINEAR;
	} else if (!picture || !picture->repeats) {
		if (op == PIXMAN_OP_SRC && (width > w - src_x || height > h - src_y)) {
			fill(0xff000000, false, x, y, width, height);
		}
		width = MIN(width, w - src_x);
		height = MIN(height, h - src_y);
	}
	if (picture && picture->clips) {
		pixman_region32_init(&clip);
		pixman_region32_copy(&clip, &gpu.clip);
		pixman_region32_translate(&picture->clip, x - src_x, y - src_y);
		pixman_region32_intersect(&gpu.clip, &gpu.clip, &picture->clip);
		pixman_region32_translate(&picture->clip, src_x - x, src_y - y);
	}
	draw(&pen, at_x + u, at_y + v, dx, dy, x, y, width, height);
	if (picture && picture->clips) {
		pixman_region32_copy(&gpu.clip, &clip);
		pixman_region32_fini(&clip);
	}
}

pixman_bool_t
paint_boxes(pixman_op_t op, pixman_image_t *dst, const pixman_color_t *color,
            int count, const pixman_box32_t *boxes)
{
	uint32_t argb = (uint32_t)(color->alpha >> 8) << 24 |
	                (color->red >> 8) << 16 | (color->green >> 8) << 8 |
	                color->blue >> 8;

	if (!painting(dst)) {
		return pixman_image_fill_boxes(op, dst, color, count, boxes);
	}
	for (; count--; ++boxes) {
		fill(argb, op != PIXMAN_OP_SRC, boxes->x1, boxes->y1,
		     boxes->x2 - boxes->x1, boxes->y2 - boxes->y1);
	}
	return true;
}

pixman_bool_t
paint_set_clip(pixman_image_t *image, const pixman_region32_t *clip)
{
	pixman_box32_t all = {0, 0, pixman_image_get_width(image),
	                      pixman_image_get_height(image)};
	struct picture *picture;

	if (painting(image)) {
		pixman_region32_reset(&gpu.clip, &all);
		return !clip || pixman_region32_intersect(&gpu.clip, &gpu.clip, clip);
	}
	if (clip && (picture = picture_of(image))) {
		pixman_region32_copy(&picture->clip, clip);
	}
	return pixman_image_set_clip_region32(image, clip);
}

void
paint_set_source_clipping(pixman_image_t *image, pixman_bool_t on)
{
	struct picture *picture = picture_of(image);

	if (picture) {
		picture->clips = on;
	}
	pixman_image_set_source_clipping(image, on);
}

/* It may move and stretch, nothing else. */
pixman_bool_t
paint_set_transform(pixman_image_t *image, const pixman_transform_t *t)
{
	struct picture *picture = picture_of(image);

	if (picture && (picture->turned = t != NULL)) {
		picture->dx = pixman_fixed_to_double(t->matrix[0][0]);
		picture->dy = pixman_fixed_to_double(t->matrix[1][1]);
		picture->x = pixman_fixed_to_double(t->matrix[0][2]);
		picture->y = pixman_fixed_to_double(t->matrix[1][2]);
	}
	return pixman_image_set_transform(image, t);
}

void
paint_set_repeat(pixman_image_t *image, pixman_repeat_t repeat)
{
	struct picture *picture = picture_of(image);

	if (picture) {
		picture->repeats = repeat != PIXMAN_REPEAT_NONE;
	}
	pixman_image_set_repeat(image, repeat);
}

/* }}} */

/* Screens {{{ */

static void
frame_free(struct frame *frame)
{
	if (frame->id) {
		drmModeRmFB(swc.drm->fd, frame->id);
	}
	if (frame->framebuffer && gpu.context) {
		glDeleteFramebuffers(1, &frame->framebuffer);
	}
	texture_free(&frame->texture);
	if (frame->bo) {
		gbm_bo_destroy(frame->bo);
		pixman_region32_fini(&frame->lacks);
	}
	memset(frame, 0, sizeof(*frame));
}

static bool
frame_new(struct frame *frame, uint32_t width, uint32_t height)
{
	bool kms = gpu.fd < 0;
	struct gpu_plane planes[4];
	uint32_t handles[4] = {0}, strides[4] = {0}, offsets[4] = {0};
	uint64_t modifiers[4] = {0}, modifier, can = 0;
	int count, i;

	frame->bo = gbm_bo_create(gpu.gbm, width, height, GBM_FORMAT_XRGB8888,
	                          GBM_BO_USE_RENDERING |
	                              (kms ? GBM_BO_USE_SCANOUT : 0));
	if (!frame->bo) {
		return false;
	}
	pixman_region32_init(&frame->lacks);
	count = MIN(gbm_bo_get_plane_count(frame->bo), 4);
	modifier = gbm_bo_get_modifier(frame->bo);
	for (i = 0; i < count; ++i) {
		offsets[i] = gbm_bo_get_offset(frame->bo, i);
		strides[i] = gbm_bo_get_stride_for_plane(frame->bo, i);
		planes[i] = (struct gpu_plane){gbm_bo_get_fd_for_plane(frame->bo, i),
		                               offsets[i], strides[i]};
		handles[i] = gbm_bo_get_handle_for_plane(frame->bo, i).u32;
		modifiers[i] = modifier;
	}
	frame->texture = (struct gpu_texture){
	    import_texture(planes, count, width, height, DRM_FORMAT_XRGB8888,
	                   gpu.modifiers ? modifier : DRM_FORMAT_MOD_INVALID),
	    width, height, true};
	for (i = 0; i < count; ++i) {
		if (planes[i].fd >= 0) {
			close(planes[i].fd);
		}
	}
	if (!frame->texture.name) {
		return false;
	}
	glGenFramebuffers(1, &frame->framebuffer);
	set_target(frame->framebuffer, width, height);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
	                       frame->texture.name, 0);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		return false;
	}
	if (!kms) {
		return true;
	}
	drmGetCap(swc.drm->fd, DRM_CAP_ADDFB2_MODIFIERS, &can);
	if (can && modifier != DRM_FORMAT_MOD_INVALID &&
	    drmModeAddFB2WithModifiers(swc.drm->fd, width, height,
	                               DRM_FORMAT_XRGB8888, handles, strides,
	                               offsets, modifiers, &frame->id,
	                               DRM_MODE_FB_MODIFIERS) == 0) {
		return true;
	}
	/* the kernel knows the tiling, or there is none */
	return drmModeAddFB2(swc.drm->fd, width, height, DRM_FORMAT_XRGB8888,
	                     handles, strides, offsets, &frame->id, 0) == 0;
}

static void
frames_free(struct gpu_screen *screen)
{
	size_t i;

	for (i = 0; i < ARRAY_LENGTH(screen->frames); ++i) {
		frame_free(&screen->frames[i]);
	}
	screen->drawn = screen->next = screen->shown = NULL;
}

static void
stop_painting(const char *why)
{
	WARNING("The GPU does not paint any more: %s\n", why);
	gpu.paints = false;
	gpu.screen = NULL;
	gpu.count = 0;
}

void
gpu_begin(struct gpu_screen **where, pixman_image_t *image,
          pixman_region32_t *damage, const struct swc_rectangle *whole)
{
	uint32_t width = pixman_image_get_width(image);
	uint32_t height = pixman_image_get_height(image);
	struct gpu_screen *screen = *where;
	struct frame *frame;
	size_t i;

	if (screen && (!gpu.paints || screen->image != image ||
	               (screen->drawn && (screen->drawn->texture.width != width ||
	                                  screen->drawn->texture.height != height)))) {
		gpu_screen_free(screen);
		screen = *where = NULL;
		pixman_region32_union_rect(damage, damage, whole->x, whole->y,
		                           whole->width, whole->height);
	}
	if (!gpu.paints) {
		return;
	}
	if (!screen) {
		if (!(screen = *where = calloc(1, sizeof(*screen)))) {
			return;
		}
		screen->image = image;
		wl_list_insert(&gpu.screens, &screen->link);
	}
	for (frame = screen->frames;
	     frame == screen->shown || frame == screen->next; ++frame) {
	}
	if (!frame->bo) {
		if (width > (uint32_t)gpu.most || height > (uint32_t)gpu.most ||
		    !frame_new(frame, width, height)) {
			stop_painting("no buffers for the screen");
			gpu_screen_free(screen);
			*where = NULL;
			pixman_region32_union_rect(damage, damage, whole->x, whole->y,
			                           whole->width, whole->height);
			return;
		}
		pixman_region32_union_rect(&frame->lacks, &frame->lacks, whole->x,
		                           whole->y, whole->width, whole->height);
	}
	for (i = 0; i < ARRAY_LENGTH(screen->frames); ++i) {
		if (screen->frames[i].bo) {
			pixman_region32_union(&screen->frames[i].lacks,
			                      &screen->frames[i].lacks, damage);
		}
	}
	pixman_region32_copy(damage, &frame->lacks);
	pixman_region32_clear(&frame->lacks);
	screen->drawn = frame;
	gpu.screen = screen;
	set_target(frame->framebuffer, width, height);
}

bool
gpu_end(struct gpu_screen *screen, uint32_t *framebuffer)
{
	*framebuffer = 0;
	if (!screen) {
		return true;
	}
	flush();
	glFlush();
	gpu.screen = NULL;
	if (glGetError() != GL_NO_ERROR) {
		stop_painting("an error");
		return false;
	}
	if (reset_status && reset_status() != GL_NO_ERROR) {
		/* shortcut: programs' buffers stay as they are, until they are started
		 * again; a new context and imports if this ever happens */
		stop_painting("it was reset");
		gpu.lost = true;
		return false;
	}
	*framebuffer = screen->drawn->id;
	return true;
}

void
gpu_shows(struct gpu_screen *screen)
{
	if (screen) {
		screen->next = screen->drawn;
	}
}

void
gpu_shown(struct gpu_screen *screen)
{
	if (screen && screen->next) {
		screen->shown = screen->next;
		screen->next = NULL;
		screen->failures = 0;
	}
}

void
gpu_not_shown(struct gpu_screen *screen)
{
	if (screen) {
		screen->next = NULL;
		if (++screen->failures == 3) {
			stop_painting("its frames cannot be shown");
		}
	}
}

bool
gpu_read(struct gpu_screen *screen)
{
	const struct gpu_texture *t;

	if (!screen || !screen->drawn) {
		return false;
	}
	t = &screen->drawn->texture;
	set_target(screen->drawn->framebuffer, t->width, t->height);
	glReadPixels(0, 0, t->width, t->height, GL_BGRA_EXT, GL_UNSIGNED_BYTE,
	             pixman_image_get_data(screen->image));
	return true;
}

void
gpu_break(void)
{
	if (gpu.context) {
		glEnable(GL_INVALID_ENUM);
	}
}

void
gpu_screen_free(struct gpu_screen *screen)
{
	if (screen) {
		frames_free(screen);
		wl_list_remove(&screen->link);
		free(screen);
	}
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
start(int fd, bool any, bool programs)
{
	const char *extensions, *renderer;
	EGLint attributes[] = {EGL_CONTEXT_MAJOR_VERSION, 2, EGL_NONE, 0, EGL_NONE};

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
	if (has(extensions, "EGL_EXT_create_context_robustness")) {
		attributes[2] = EGL_CONTEXT_OPENGL_RESET_NOTIFICATION_STRATEGY_EXT;
		attributes[3] = EGL_LOSE_CONTEXT_ON_RESET_EXT;
	}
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
	if (has(extensions, "GL_EXT_robustness")) {
		reset_status = (void *)eglGetProcAddress("glGetGraphicsResetStatusEXT");
	}
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &gpu.most);
	texture_new(&gpu.white, 1, 1, true);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_BGRA_EXT, 1, 1, 0, GL_BGRA_EXT,
	             GL_UNSIGNED_BYTE, "\xff\xff\xff\xff");
	gpu.paints = !programs && has(extensions, "GL_EXT_unpack_subimage");
	find_formats();
	fprintf(stderr, "GPU: %s%s\n", renderer,
	        gpu.paints ? "" : ", for programs");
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
	                                                   : start(fd, forced,
	                                                         strcmp(wish ? wish : "",
	                                                                "programs") == 0);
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
