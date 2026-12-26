#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-server.h>

#include "swc.h"

static struct wl_display *dpy;

static void
new_screen(struct swc_screen *s)
{
}

static void
new_window(struct swc_window *w)
{
	static int n;

	swc_window_set_position(w, 60 + n % 8 * 40, 60 + n % 8 * 40);
	n++;
	swc_window_show(w);
	swc_window_focus(w);
}

static const struct swc_manager manager = {
	.new_screen = new_screen,
	.new_window = new_window,
};

static int
quit(int sig, void *data)
{
	wl_display_terminate(dpy);
	return 0;
}

int
main(int argc, char *argv[])
{
	struct wl_event_loop *loop;
	const char *sock;

	dpy = wl_display_create();
	loop = wl_display_get_event_loop(dpy);
	wl_event_loop_add_signal(loop, SIGTERM, quit, NULL);
	wl_event_loop_add_signal(loop, SIGINT, quit, NULL);
	if (!(sock = wl_display_add_socket_auto(dpy)) ||
	    !swc_initialize(dpy, NULL, &manager))
		return 1;
	setenv("WAYLAND_DISPLAY", sock, 1);
	if (argc > 1 && fork() == 0) {
		execvp(argv[1], argv + 1);
		_exit(127);
	}
	wl_display_run(dpy);
	wl_display_destroy_clients(dpy);
	swc_finalize();
	wl_display_destroy(dpy);
	return 0;
}
