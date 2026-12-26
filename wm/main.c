/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <X11/Xcursor/Xcursor.h>
#include <cairo.h>
#include <errno.h>
#include <fcntl.h>
#include <libinput.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "carbine.h"

struct wl_display *server;
struct swc_screen *screen;

/* The bar and the dock: started again whenever they end. */
static struct part {
	const char *name;
	pid_t pid;
	struct wl_client *client;
	struct wl_listener gone;
	struct wl_event_source *timer;
	int fails;
} parts[] = { { "bar" }, { "dock" } };

static char here[PATH_MAX];		/* where our own program is */

int
is_shell(const struct wl_client *c)
{
	size_t i;

	for (i = 0; i < nitems(parts); i++)
		if (parts[i].client == c)
			return 1;
	return 0;
}

static void
part_gone(struct wl_listener *l, void *data)
{
	struct part *p = wl_container_of(l, p, gone);

	p->client = NULL;
}

static void
child(void)
{
	sigset_t none;

	setsid();
	sigemptyset(&none);
	sigprocmask(SIG_SETMASK, &none, NULL);
	signal(SIGPIPE, SIG_DFL);
}

static int
start(void *data)
{
	static const char *const where[] = { "../libexec", ".", "" };
	struct part *p = data;
	char path[PATH_MAX + 64], num[16];
	int sv[2];
	size_t i;

	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) < 0)
		return 0;
	switch (p->pid = fork()) {
	case 0:
		child();
		fcntl(sv[1], F_SETFD, 0);
		snprintf(num, sizeof(num), "%d", sv[1]);
		setenv("WAYLAND_SOCKET", num, 1);
		/* installed, all in one directory, or as built */
		for (i = 0; i < nitems(where); i++) {
			snprintf(path, sizeof(path), "%s/%s%s/carbine-%s", here, where[i],
			    i == 2 ? p->name : "", p->name);
			execl(path, p->name, NULL);
		}
		_exit(127);
	case -1:
		close(sv[0]);
		break;
	default:
		if ((p->client = wl_client_create(server, sv[0]))) {
			p->gone.notify = part_gone;
			wl_client_add_destroy_listener(p->client, &p->gone);
		} else
			close(sv[0]);
	}
	close(sv[1]);
	return 0;
}

static int
reap(int sig, void *data)
{
	pid_t pid;
	int st;
	size_t i;

	while ((pid = waitpid(-1, &st, WNOHANG)) > 0)
		for (i = 0; i < nitems(parts); i++) {
			struct part *p = &parts[i];

			if (p->pid != pid)
				continue;
			p->pid = 0;
			if (WIFEXITED(st) && WEXITSTATUS(st) == 127) {
				fprintf(stderr, "carbine: no %s\n", p->name);
				continue;
			}
			fprintf(stderr, "carbine: the %s ended, starting it again\n",
			    p->name);
			/* 0.2 s, and longer if it keeps failing */
			wl_event_source_timer_update(p->timer, 200 << MIN(p->fails++, 6));
		}
	return 0;
}

static int
quit(int sig, void *data)
{
	wl_display_terminate(server);
	return 0;
}

/* From the theme that clients use, too. */
static struct swc_cursor *
load(const char *name)
{
	static struct {
		const char *name;
		struct swc_cursor c;
	} loaded[48];
	const char *size = getenv("XCURSOR_SIZE"), *theme = getenv("XCURSOR_THEME");
	XcursorImage *im;
	size_t i;

	for (i = 0; i < nitems(loaded) && loaded[i].name; i++)
		if (strcmp(loaded[i].name, name) == 0)
			return &loaded[i].c;
	if (i == nitems(loaded) ||
	    !(im = XcursorLibraryLoadImage(name, theme ? theme : "Adwaita",
	    size ? atoi(size) : 24)))
		return NULL;
	if (im->width > 64 || im->height > 64) {
		XcursorImageDestroy(im);
		return NULL;
	}
	loaded[i].name = name;
	loaded[i].c = (struct swc_cursor){ { im->width, im->height,
	    im->width * 4, im->pixels }, im->xhot, im->yhot };
	return &loaded[i].c;
}

/* For while the pointer is ours; NULL to give it back. */
void
cursor(const char *name)
{
	static const char *ours;

	if (name == ours)
		return;
	ours = name;
	swc_set_cursor(name ? load(name) : NULL);
}

static void
client_cursor(const char *name)
{
	swc_set_cursor(load(name));
}

/* $CARBINE_BACKGROUND, a PNG, to cover the screen; or a soft grey. */
static void
background(void)
{
	static struct swc_picture p;
	const char *file = getenv("CARBINE_BACKGROUND");
	int w = screen->geometry.width, h = screen->geometry.height;
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h), *im;
	cairo_t *cr = cairo_create(s);
	cairo_pattern_t *g;
	double iw, ih, k;

	g = cairo_pattern_create_linear(0, 0, 0, h);
	cairo_pattern_add_color_stop_rgb(g, 0, .45, .49, .55);
	cairo_pattern_add_color_stop_rgb(g, 1, .72, .75, .79);
	cairo_set_source(cr, g);
	cairo_paint(cr);
	cairo_pattern_destroy(g);
	if (file) {
		im = cairo_image_surface_create_from_png(file);
		if (cairo_surface_status(im) == CAIRO_STATUS_SUCCESS) {
			iw = cairo_image_surface_get_width(im);
			ih = cairo_image_surface_get_height(im);
			k = MAX(w / iw, h / ih);
			cairo_translate(cr, (w - iw * k) / 2, (h - ih * k) / 2);
			cairo_scale(cr, k, k);
			cairo_set_source_surface(cr, im, 0, 0);
			cairo_paint(cr);
		} else
			fprintf(stderr, "carbine: %s: not a PNG\n", file);
		cairo_surface_destroy(im);
	}
	cairo_destroy(cr);
	cairo_surface_flush(s);
	p = (struct swc_picture){ w, h, cairo_image_surface_get_stride(s),
	    (uint32_t *)cairo_image_surface_get_data(s) };
	swc_set_background(&p);
}

static void
new_screen(struct swc_screen *s)
{
	static const struct swc_screen_handler h = {
		.usable_geometry_changed = usable_changed,
	};

	if (!screen)			/* shortcut: windows, bar and dock use the
					   first screen only, until there are two */
		screen = s;
	swc_screen_set_handler(s, &h, NULL);
}

static void
new_device(struct libinput_device *d)
{
	if (libinput_device_config_tap_get_finger_count(d) > 0) {
		libinput_device_config_tap_set_enabled(d, LIBINPUT_CONFIG_TAP_ENABLED);
		libinput_device_config_scroll_set_natural_scroll_enabled(d, 1);
	}
}

static void
swipe(int direction)
{
	spread(direction > 0);
}

static const struct swc_manager manager = {
	.new_screen = new_screen,
	.new_window = win_new,
	.new_device = new_device,
	.motion = motion,
	.button = button,
	.key = key,
	.sees_logo = sees_cmd,
	.frame = frame,
	.swipe = swipe,
	.cursor = client_cursor,
};

int
main(int argc, char *argv[])
{
	int mib[] = { CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1 };
	struct wl_event_loop *loop;
	size_t i, n = sizeof(here);
	const char *sock;

	if (sysctl(mib, 4, here, &n, NULL, 0) == 0 && strrchr(here, '/'))
		*strrchr(here, '/') = '\0';
	signal(SIGPIPE, SIG_IGN);
	if (!getenv("XDG_RUNTIME_DIR")) {
		fprintf(stderr, "carbine: XDG_RUNTIME_DIR is not set\n");
		return 1;
	}
	server = wl_display_create();
	loop = wl_display_get_event_loop(server);
	wl_list_init(&apps);
	wl_list_init(&wins);
	wl_event_loop_add_signal(loop, SIGTERM, quit, NULL);
	wl_event_loop_add_signal(loop, SIGINT, quit, NULL);
	wl_event_loop_add_signal(loop, SIGHUP, quit, NULL);
	wl_event_loop_add_signal(loop, SIGCHLD, reap, NULL);
	if (!(sock = wl_display_add_socket_auto(server)) ||
	    !swc_initialize(server, NULL, &manager))
		return 1;
	shell_init();
	setenv("WAYLAND_DISPLAY", sock, 1);
	setenv("XDG_CURRENT_DESKTOP", "Carbine", 1);
	/* there are no GPU buffers: keep GTK 4 from trying Vulkan */
	setenv("GSK_RENDERER", "cairo", 0);
	setenv("MOZ_DISABLE_WAYLAND_PROXY", "1", 0);
	fprintf(stderr, "carbine: WAYLAND_DISPLAY=%s DISPLAY=%s\n", sock,
	    getenv("DISPLAY") ? getenv("DISPLAY") : "");
	swc_set_default_cursor(load("default"));
	background();
	for (i = 0; i < nitems(parts); i++) {
		parts[i].timer = wl_event_loop_add_timer(loop, start, &parts[i]);
		start(&parts[i]);
	}
	if (argc > 1 && fork() == 0) {
		child();
		execvp(argv[1], argv + 1);
		perror(argv[1]);
		_exit(127);
	}
	wl_display_run(server);
	wl_display_destroy_clients(server);
	swc_finalize();
	wl_display_destroy(server);
	return 0;
}
