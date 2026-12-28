/* Screens in memory, driven through a socket: for tests. See wm/README. */
#include "backend.h"
#include "compositor.h"
#include "drm.h"
#include "gpu.h"
#include "internal.h"
#include "keyboard.h"
#include "pointer.h"
#include "screen.h"
#include "seat.h"
#include "touch.h"
#include "util.h"

#include <cairo.h>
#include <dev/evdev/input.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <wld/pixman.h>
#include <wld/wld.h>
#include <xkbcommon/xkbcommon.h>

static struct {
	int fd;
	struct wl_event_source *source;
	char path[104];
	int refuse; /* so many frames */
} mem;

struct conversation {
	int fd;
	struct wl_event_source *source;
	size_t length;
	char line[1024];
};

static uint32_t
key_code(const char *name)
{
	xkb_keysym_t sym = xkb_keysym_from_name(name, XKB_KEYSYM_CASE_INSENSITIVE);
	struct xkb_keymap *map = swc.seat->keyboard->xkb.keymap.map;
	const xkb_keysym_t *syms;
	xkb_keycode_t code;

	for (code = xkb_keymap_min_keycode(map);
	     sym && code <= xkb_keymap_max_keycode(map); ++code) {
		if (xkb_keymap_key_get_syms_by_level(map, code, 0, 0, &syms) == 1 &&
		    syms[0] == sym) {
			return code - 8;
		}
	}
	return 0;
}

/* The first one if there is no name. */
static struct screen *
find_screen(const char *name)
{
	struct screen *screen;

	wl_list_for_each(screen, &swc.screens, link)
	{
		if (!*name || strcmp(screen->base.name, name) == 0) {
			return screen;
		}
	}
	return NULL;
}

/* [NAME=]WxH[@HZ],...[:MMxMM] */
static const char *
plug(const char *s)
{
	char name[32] = "memory";
	struct mode modes[32] = {0};
	uint32_t w, h, hz, mm_width = 0, mm_height = 0;
	size_t i = 0;
	int n;

	if (strchr(s, '=')) {
		if (sscanf(s, "%31[^=]%n", name, &n) != 1 || s[n] != '=') {
			return "bad name";
		}
		s += n + 1;
	}
	do {
		if (i == ARRAY_LENGTH(modes) ||
		    sscanf(s, "%ux%u%n", &w, &h, &n) != 2 || !w || !h || w > 8192 ||
		    h > 8192) {
			return "not WIDTHxHEIGHT";
		}
		s += n;
		hz = 60;
		if (*s == '@' && sscanf(s, "@%u%n", &hz, &n) == 1) {
			s += n;
		}
		mode_initialize_simple(&modes[i], w, h, hz * 1000);
		modes[i].preferred = i == 0;
		++i;
	} while (*s++ == ',');
	if (s[-1] == ':') {
		sscanf(s, "%ux%u", &mm_width, &mm_height);
	}
	if (!wl_list_empty(&swc.screens) && find_screen(name)) {
		return "there is one";
	}
	return backend_create_screen(modes, i, mm_width, mm_height, name)
	           ? NULL
	           : "no memory";
}

static const char *
unplug(const char *name)
{
	struct screen *screen = find_screen(name);

	if (!screen) {
		return "no such screen";
	}
	if (swc.screens.next == swc.screens.prev) {
		return "that is the only one";
	}
	screen_remove(screen);
	return NULL;
}

static void
list_screens(char *buf, size_t size)
{
	struct screen *screen;
	size_t n = 0;

	wl_list_for_each(screen, &swc.screens, link)
	{
		struct swc_rectangle *g = &screen->base.geometry;
		struct mode *m = &screen->planes.primary.mode;

		if (n < size) {
			n += snprintf(buf + n, size - n, "%s %ux%u@%u %d %d %u %u %d%s; ",
			              screen->base.name, m->width, m->height,
			              m->refresh / 1000, g->x, g->y, g->width, g->height,
			              screen->base.scale, screen->mirror ? " mirror" : "");
		}
	}
}

static const char *
shot(const char *file, const char *name)
{
	struct screen *screen = find_screen(name);
	struct wld_buffer *b;
	cairo_surface_t *s;
	cairo_status_t status;

	if (!screen) {
		return "no such screen";
	}
	compositor_flush();
	b = compositor_get_buffer(screen);
	s = cairo_image_surface_create_for_data(b->map, CAIRO_FORMAT_RGB24, b->width,
	                                        b->height, b->pitch);
	status = cairo_surface_write_to_png(s, file);
	cairo_surface_destroy(s);
	return status ? cairo_status_to_string(status) : NULL;
}

static const char *
pixel(const char *at, const char *name, char *reply, size_t size)
{
	struct screen *screen = find_screen(name);
	struct wld_buffer *b;
	uint32_t x, y;

	if (!screen) {
		return "no such screen";
	}
	compositor_flush();
	b = compositor_get_buffer(screen);
	if (sscanf(at, "%u,%u", &x, &y) != 2 || x >= b->width || y >= b->height) {
		return "not X,Y on the screen";
	}
	snprintf(reply, size, "%06x",
	         ((uint32_t *)((char *)b->map + y * b->pitch))[x] & 0xffffff);
	return NULL;
}

static const char *
compare(char *reply, size_t size)
{
	/* pixman stretches with weights of 7 bits, which is 2 across and 2 down */
	enum { MOST = 5 };
	pixman_region32_t where;
	pixman_box32_t *box;
	int worst;

	pixman_region32_init(&where);
	worst = compositor_compare(
	    wl_container_of(swc.screens.next, (struct screen *)NULL, link), &where,
	    MOST);
	box = pixman_region32_extents(&where);
	snprintf(reply, size, worst > MOST ? "%d, from %d %d to %d %d" : "%d", worst,
	         box->x1, box->y1, box->x2, box->y2);
	pixman_region32_fini(&where);
	return worst < 0 ? "the GPU does not paint" : NULL;
}

/* An error message, or NULL. */
static const char *
command(char *line, char *reply, size_t size)
{
	struct pointer *pointer = swc.seat->pointer;
	struct swc_frame_stats stats;
	uint32_t time = get_time(), n;
	char a[16] = "", b[1000] = "", c[32] = "", d[32] = "", e[32] = "";
	bool down, up;

	sscanf(line, "%15s %999s %31s %31s %31s", a, b, c, d, e);
	down = strcmp(b, "up") != 0;
	up = strcmp(b, "down") != 0;

	if (strcmp(a, "move") == 0) {
		pointer_set_touched(pointer, false);
		pointer_handle_absolute_motion(pointer, time, wl_fixed_from_int(atoi(b)),
		                               wl_fixed_from_int(atoi(c)));
	} else if (strcmp(a, "button") == 0) {
		n = strcmp(c, "right") == 0    ? BTN_RIGHT
		    : strcmp(c, "middle") == 0 ? BTN_MIDDLE
		                               : BTN_LEFT;
		if (down) {
			pointer_handle_button(pointer, time, n, 1);
		}
		if (up) {
			pointer_handle_button(pointer, time, n, 0);
		}
	} else if (strcmp(a, "touch") == 0) {
		if (strcmp(b, "down") == 0) {
			touch_down(time, atoi(c), wl_fixed_from_int(atoi(d)),
			           wl_fixed_from_int(atoi(e)));
		} else if (strcmp(b, "move") == 0) {
			touch_motion(time, atoi(c), wl_fixed_from_int(atoi(d)),
			             wl_fixed_from_int(atoi(e)));
		} else if (strcmp(b, "up") == 0) {
			touch_up(time, atoi(c));
		} else if (strcmp(b, "cancel") == 0) {
			touch_cancel();
		} else {
			return "touch what";
		}
		touch_frame();
		return NULL;
	} else if (strcmp(a, "scroll") == 0) {
		pointer_handle_axis(pointer, time, WL_POINTER_AXIS_VERTICAL_SCROLL,
		                    WL_POINTER_AXIS_SOURCE_WHEEL,
		                    wl_fixed_from_int(10 * atoi(b)), 120 * atoi(b));
	} else if (strcmp(a, "key") == 0) {
		if (!(n = key_code(c))) {
			return "no such key";
		}
		if (down) {
			keyboard_handle_key(swc.seat->keyboard, time, n, 1);
		}
		if (up) {
			keyboard_handle_key(swc.seat->keyboard, time, n, 0);
		}
		return NULL;
	} else if (strcmp(a, "swipe") == 0) {
		if (swc.manager->swipe) {
			swc.manager->swipe((strcmp(b, "right") == 0) - (strcmp(b, "left") == 0),
			                   (strcmp(b, "down") == 0) - (strcmp(b, "up") == 0));
		}
		return NULL;
	} else if (strcmp(a, "shot") == 0) {
		return shot(b, c);
	} else if (strcmp(a, "pixel") == 0) {
		return pixel(b, c, reply, size);
	} else if (strcmp(a, "compare") == 0) {
		return compare(reply, size);
	} else if (strcmp(a, "break") == 0) {
		gpu_break();
		return NULL;
	} else if (strcmp(a, "refuse") == 0) {
		mem.refuse = atoi(b);
		return NULL;
	} else if (strcmp(a, "stats") == 0) {
		swc_get_frame_stats(&stats);
		snprintf(reply, size, "%u frames, %u us each, %u us at most; "
		         "%u sizes, %u ms each, %u ms at most",
		         stats.frames, stats.frames ? stats.total_us / stats.frames : 0,
		         stats.max_us, stats.sizes,
		         stats.sizes ? stats.sizes_ms / stats.sizes : 0,
		         stats.max_size_ms);
		return NULL;
	} else if (strcmp(a, "windows") == 0) {
		compositor_list(reply, size);
		return NULL;
	} else if (strcmp(a, "plug") == 0) {
		return plug(b);
	} else if (strcmp(a, "unplug") == 0) {
		return unplug(b);
	} else if (strcmp(a, "screens") == 0) {
		list_screens(reply, size);
		return NULL;
	} else if (strcmp(a, "quit") == 0) {
		wl_display_terminate(swc.display);
		return NULL;
	} else {
		return "unknown command";
	}
	pointer_handle_frame(pointer);
	return NULL;
}

static int
handle_line(int fd, uint32_t mask, void *data)
{
	struct conversation *c = data;
	char reply[2000], out[2048], *end;
	const char *error;
	ssize_t n;

	n = read(fd, c->line + c->length, sizeof(c->line) - 1 - c->length);
	if (n <= 0) {
		wl_event_source_remove(c->source);
		close(fd);
		free(c);
		return 0;
	}
	c->length += n;
	c->line[c->length] = '\0';
	while ((end = strchr(c->line, '\n'))) {
		*end++ = '\0';
		reply[0] = '\0';
		error = command(c->line, reply, sizeof(reply));
		n = snprintf(out, sizeof(out), "%s%s%s\n", error ? "error " : "ok",
		             error || !reply[0] ? "" : " ", error ? error : reply);
		send(fd, out, n, MSG_NOSIGNAL);
		c->length -= end - c->line;
		memmove(c->line, end, c->length + 1);
	}
	if (c->length == sizeof(c->line) - 1) {
		c->length = 0;
	}
	return 0;
}

static int
handle_connection(int fd, uint32_t mask, void *data)
{
	struct conversation *c = calloc(1, sizeof(*c));

	if (!c || (c->fd = accept4(fd, NULL, NULL, SOCK_CLOEXEC)) < 0) {
		free(c);
		return 0;
	}
	c->source = wl_event_loop_add_fd(swc.event_loop, c->fd, WL_EVENT_READABLE,
	                                 &handle_line, c);
	return 0;
}

static bool
create_screens(void)
{
	char *all = strdup(getenv("SWC_HEADLESS")), *rest = all, *s;
	const char *error = all ? NULL : "no memory";

	while (!error && (s = strsep(&rest, " "))) {
		if (*s && (error = plug(s))) {
			ERROR("SWC_HEADLESS: %s: %s\n", s, error);
		}
	}
	free(all);
	return !error;
}

static int
present(struct primary_plane *plane, struct wld_buffer *buffer,
        pixman_region32_t *damage)
{
	if (mem.refuse) {
		--mem.refuse;
		return -EINVAL;
	}
	if (plane->waits) { /* as KMS has it */
		ERROR("Could not show frame: one is under way\n");
		return -EBUSY;
	}
	backend_frame_later(plane);
	return 0;
}

static void
finalize(void)
{
	wl_event_source_remove(mem.source);
	close(mem.fd);
	unlink(mem.path);
}

static struct swc_backend backend = {
    .cursor_width = 64,
    .cursor_height = 64,
    .create_screens = &create_screens,
    .present = &present,
    .finalize = &finalize,
};

bool
mem_initialize(void)
{
	struct sockaddr_un addr = {.sun_family = AF_LOCAL};
	const char *path = getenv("SWC_SOCKET"), *dir = getenv("XDG_RUNTIME_DIR");

	if (path) {
		snprintf(mem.path, sizeof(mem.path), "%s", path);
	} else {
		snprintf(mem.path, sizeof(mem.path), "%s/swc-test", dir ? dir : "/tmp");
	}
	strcpy(addr.sun_path, mem.path);
	unlink(mem.path);
	mem.fd = socket(PF_LOCAL, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (mem.fd < 0 || bind(mem.fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
	    listen(mem.fd, 4) < 0) {
		ERROR("%s: %s\n", mem.path, strerror(errno));
		return false;
	}
	mem.source = wl_event_loop_add_fd(swc.event_loop, mem.fd, WL_EVENT_READABLE,
	                                  &handle_connection, NULL);
	backend.cursor_context = wld_pixman_create_context();
	swc.backend = &backend;
	swc.active = true;
	return true;
}
