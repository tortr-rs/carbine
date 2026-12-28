/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <X11/Xcursor/Xcursor.h>
#include <errno.h>
#include <fcntl.h>
#include <libinput.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "kit.h"
#include "carbine.h"

struct wl_display *server;

/* The bar, the dock and, while locked, the lock: started again if they end. */
static struct part {
	const char *name;
	pid_t pid;
	struct wl_client *client;
	struct wl_listener gone;
	struct wl_event_source *timer;
	int fails;
} parts[] = { { "bar" }, { "dock" }, { "lock" }, { "install" } };
enum { LOCK = 2, INSTALL };
static int locked;
int alone;				/* -i: the installer and nothing else */
static int status;

char here[PATH_MAX];		/* where our own program is */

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
	if (p == &parts[LOCK] && locked)
		swc_set_lock(true, NULL);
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

/* installed, all in one directory, or as built in dir */
static int
find_part(const char *dir, const char *name, char *path, size_t size)
{
	static const char *const where[] = { "../libexec", ".", "" };
	size_t i;

	for (i = 0; i < nitems(where); i++) {
		snprintf(path, size, "%s/%s%s/carbine-%s", here, where[i],
		    i == 2 ? dir : "", name);
		if (access(path, X_OK) == 0)
			return 1;
	}
	return 0;
}

/* in the child */
static void
run(const char *name)
{
	char path[PATH_MAX + 64];

	if (find_part(name, name, path, sizeof(path)))
		execl(path, name, NULL);
	_exit(127);
}

/* Without a checker that can read the password nobody would get in again. */
int
can_lock(void)
{
	char path[PATH_MAX + 64];

	if (!find_part("lock", "lock", path, sizeof(path)) ||
	    !find_part("lock", "check", path, sizeof(path)))
		return 0;
#ifdef LOCK_TEST		/* a build of its own, for wm/test */
	return 1;
#else
	struct stat st;

	return stat(path, &st) == 0 && st.st_uid == 0 && (st.st_mode & S_ISUID);
#endif
}

void
start_part(const char *name)
{
	if (fork() == 0) {
		child();
		run(name);
	}
}

/* the bar knows the players */
void
start_media(const char *what)
{
	char path[PATH_MAX + 64];

	if (fork() == 0) {
		child();
		if (find_part("bar", "bar", path, sizeof(path)))
			execl(path, "bar", "-m", what, NULL);
		_exit(127);
	}
}

void
start_command(const char *cmd)
{
	if (fork() == 0) {
		child();
		execl("/bin/sh", "sh", "-c", cmd, NULL);
		_exit(127);
	}
}

/* The same, with what it prints to be read from the descriptor. */
int
start_reading(const char *cmd)
{
	int p[2];

	if (pipe2(p, O_CLOEXEC) < 0)
		return -1;
	if (fork() == 0) {
		child();
		dup2(p[1], 1);
		execl("/bin/sh", "sh", "-c", cmd, NULL);
		_exit(127);
	}
	close(p[1]);
	return p[0];
}

static pid_t finder;

void
launcher(void)
{
	if (finder > 0)
		kill(finder, SIGTERM);
	else if ((finder = fork()) == 0) {
		child();
		run("find");
	}
}

static int
start(void *data)
{
	struct part *p = data;
	char num[16];
	int sv[2];

	if (p == &parts[LOCK] && !locked)
		return 0;
	if (p->client)		/* the last one may not have hung up yet */
		wl_client_destroy(p->client);
	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) < 0)
		return 0;
	switch (p->pid = fork()) {
	case 0:
		child();
		fcntl(sv[1], F_SETFD, 0);
		snprintf(num, sizeof(num), "%d", sv[1]);
		setenv("WAYLAND_SOCKET", num, 1);
		run(p->name);
	case -1:
		close(sv[0]);
		break;
	default:
		if ((p->client = wl_client_create(server, sv[0]))) {
			p->gone.notify = part_gone;
			wl_client_add_destroy_listener(p->client, &p->gone);
			if (p == &parts[LOCK])
				swc_set_lock(true, p->client);
		} else
			close(sv[0]);
	}
	close(sv[1]);
	return 0;
}

void
lock(void)
{
	if (locked)
		return;
	if (!can_lock()) {
		fprintf(stderr, "carbine: no setuid carbine-check: not locking\n");
		return;
	}
	locked = 1;
	keys_reset();
	spread(0);
	shot_cancel();
	if (finder > 0)
		kill(finder, SIGTERM);
	win_lock();
	cursor(NULL);
	swc_set_lock(true, NULL);
	parts[LOCK].fails = 0;
	start(&parts[LOCK]);
}

/* Only the lock that we started may, over the connection we gave it. */
void
unlock(const struct wl_client *c)
{
	if (!locked || c != parts[LOCK].client)
		return;
	locked = 0;
	parts[LOCK].pid = 0;
	wl_event_source_timer_update(parts[LOCK].timer, 0);
	swc_set_lock(false, NULL);
	win_unlock();
}

static int
reap(int sig, void *data)
{
	pid_t pid;
	int st;
	size_t i;

	while ((pid = waitpid(-1, &st, WNOHANG)) > 0) {
		if (pid == finder)
			finder = 0;
		for (i = 0; i < nitems(parts); i++) {
			struct part *p = &parts[i];

			if (p->pid != pid)
				continue;
			p->pid = 0;
			if (i == LOCK && !locked)
				continue;
			/* it says how it wants to go on, or does not work here */
			if (i == INSTALL && ((WIFEXITED(st) && WEXITSTATUS(st) >= 10) || p->fails == 3)) {
				status = WIFEXITED(st) && WEXITSTATUS(st) >= 10 ? WEXITSTATUS(st) : 1;
				wl_display_terminate(server);
				return 0;
			}
			if (WIFEXITED(st) && WEXITSTATUS(st) == 127) {
				fprintf(stderr, "carbine: no %s\n", p->name);
				if (i != LOCK)	/* the screen waits for it */
					continue;
			}
			fprintf(stderr, "carbine: the %s ended, starting it again\n",
			    p->name);
			/* 0.2 s, and longer if it keeps failing */
			wl_event_source_timer_update(p->timer, 200 << MIN(p->fails, i == LOCK ? 3 : 6));
			p->fails++;
		}
	}
	return 0;
}

static int
quit(int sig, void *data)
{
	wl_display_terminate(server);
	return 0;
}

static int
load_at(const char *name, int scale, struct swc_cursor *c)
{
	const char *size = getenv("XCURSOR_SIZE"), *theme = getenv("XCURSOR_THEME");
	int want = (size ? atoi(size) : 24) * scale;
	XcursorImage *im = XcursorLibraryLoadImage(name, theme ? theme : "Adwaita", want);

	if (!im)
		return 0;
	/* a theme gives the nearest that it has */
	if (im->width > 64 || im->height > 64 || (scale > 1 && (int)im->size != want)) {
		XcursorImageDestroy(im);
		return 0;
	}
	*c = (struct swc_cursor){ { im->width, im->height, im->width * 4, im->pixels, scale },
	    im->xhot, im->yhot };
	return 1;
}

/* From the theme that clients use, too. */
static struct swc_cursor *
load(const char *name)
{
	static struct {
		const char *name;
		struct swc_cursor c, sharp;
	} loaded[48];
	size_t i;

	for (i = 0; i < nitems(loaded) && loaded[i].name; i++)
		if (strcmp(loaded[i].name, name) == 0)
			return &loaded[i].c;
	if (i == nitems(loaded) || !load_at(name, 1, &loaded[i].c))
		return NULL;
	loaded[i].name = name;
	if (load_at(name, 2, &loaded[i].sharp))
		loaded[i].c.sharp = &loaded[i].sharp;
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

/* every input device, to apply the settings again */
static struct libinput_device **devices;
static size_t ndevices;

static void
configure(struct libinput_device *d)
{
	if (libinput_device_config_accel_is_available(d))
		libinput_device_config_accel_set_speed(d,
		    k_confnum("pointer.speed", 0, -100, 100) / 100.0);
	if (libinput_device_config_tap_get_finger_count(d) > 0) {
		libinput_device_config_tap_set_enabled(d, k_confnum("touch.tap", 1, 0, 1) ?
		    LIBINPUT_CONFIG_TAP_ENABLED : LIBINPUT_CONFIG_TAP_DISABLED);
		libinput_device_config_scroll_set_natural_scroll_enabled(d,
		    k_confnum("touch.natural", 1, 0, 1));
	}
}

static void
new_device(struct libinput_device *d)
{
	struct libinput_device **v = realloc(devices, (ndevices + 1) * sizeof(*v));

	if (v) {
		devices = v;
		devices[ndevices++] = libinput_device_ref(d);
	}
	configure(d);
}

static void
remove_device(struct libinput_device *d)
{
	size_t i;

	for (i = 0; i < ndevices; i++)
		if (devices[i] == d) {
			libinput_device_unref(d);
			devices[i] = devices[--ndevices];
			return;
		}
}

/* The keyboard: what xkb does not know stays as it was. */
static void
keyboard(void)
{
	const char *layout = k_conf("kbd.layout"), *variant = k_conf("kbd.variant");

	if (layout && (strlen(layout) > 16 ||
	    layout[strspn(layout, "abcdefghijklmnopqrstuvwxyz0123456789_,")]))
		layout = NULL;
	if (variant && (strlen(variant) > 32 ||
	    variant[strspn(variant, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-,")]))
		variant = NULL;
	swc_set_keyboard(layout, variant, k_confnum("kbd.rate", 40, 1, 80),
	    k_confnum("kbd.delay", 500, 150, 2000));
}

void
settings_reload(void)
{
	size_t i;

	k_confload();
	keyboard();
	for (i = 0; i < ndevices; i++)
		configure(devices[i]);
	screens_reload();
	shell_reload();
}

static void
swipe(int dx, int dy)
{
	if (alone)
		return;
	if (dy)
		spread(dy < 0);
	else
		desk_go(MAX(MIN(curdesk - dx, DESKS - 1), 0));
}

static const struct swc_manager manager = {
	.new_screen = screen_come,
	.new_window = win_new,
	.new_device = new_device,
	.remove_device = remove_device,
	.motion = motion,
	.button = button,
	.key = key,
	.sees_logo = sees_cmd,
	.frame = frame,
	.swipe = swipe,
	.cursor = client_cursor,
};

/* What the bus starts must find us too.  $1 is our directory. */
static const char notifier[] =
    "dbus-update-activation-environment WAYLAND_DISPLAY DISPLAY XDG_CURRENT_DESKTOP\n"
    "[ -e \"${XDG_CONFIG_HOME:-$HOME/.config}/mako/config\" ] && exec mako\n"
    "for f in \"$1/../share/carbine/mako\" \"$1/../art/mako/config\"; do\n"
    "	[ -e \"$f\" ] && exec mako -c \"$f\"\n"
    "done\n";

/* Settings of its own, and the breeze behind it. */
static void
install_only(void)
{
	static const char *const files[] = { "../share/carbine/breeze.svg", "../install/breeze.svg" };
	char path[PATH_MAX + 64];
	size_t i;

	alone = 1;
	setenv("XDG_CONFIG_HOME", getenv("XDG_RUNTIME_DIR"), 1);
	for (i = 0; i < nitems(files); i++) {
		snprintf(path, sizeof(path), "%s/%s", here, files[i]);
		if (access(path, R_OK) == 0) {
			setenv("CARBINE_BACKGROUND", path, 1);
			break;
		}
	}
}

int
main(int argc, char *argv[])
{
	int mib[] = { CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1 };
	struct wl_event_loop *loop;
	size_t i, n = sizeof(here);
	const char *sock;
	int lockit;

	if (sysctl(mib, 4, here, &n, NULL, 0) == 0 && strrchr(here, '/'))
		*strrchr(here, '/') = '\0';
	signal(SIGPIPE, SIG_IGN);
	if ((lockit = argc > 1 && strcmp(argv[1], "-l") == 0))
		argc--, argv++;
	if (!getenv("XDG_RUNTIME_DIR")) {
		fprintf(stderr, "carbine: XDG_RUNTIME_DIR is not set\n");
		return 1;
	}
	if (argc > 1 && strcmp(argv[1], "-i") == 0) {
		install_only();
		argc = 1;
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
	power_init();
	keyboard();
	setenv("WAYLAND_DISPLAY", sock, 1);
	setenv("XDG_CURRENT_DESKTOP", "Carbine", 1);
	/* there are no GPU buffers: keep GTK 4 from trying Vulkan */
	setenv("GSK_RENDERER", "cairo", 0);
	setenv("MOZ_DISABLE_WAYLAND_PROXY", "1", 0);
	fprintf(stderr, "carbine: WAYLAND_DISPLAY=%s DISPLAY=%s\n", sock,
	    getenv("DISPLAY") ? getenv("DISPLAY") : "");
	swc_set_default_cursor(load("default"));
	look_init();
	screens_reload();
	for (i = 0; i < nitems(parts); i++) {
		parts[i].timer = wl_event_loop_add_timer(loop, start, &parts[i]);
		if (alone == (i == INSTALL))
			start(&parts[i]);
	}
	if (lockit)
		lock();
	if (!alone && getenv("DBUS_SESSION_BUS_ADDRESS") && fork() == 0) {
		child();
		execl("/bin/sh", "sh", "-c", notifier, "sh", here, NULL);
		_exit(127);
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
	return status;
}
