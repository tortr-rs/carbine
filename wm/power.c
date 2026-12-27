/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* On battery with nobody there the computer sleeps, and whatever made it sleep, it wakes up locked. */

#include <sys/sysctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "kit.h"
#include "carbine.h"
#include "idle-inhibit-unstable-v1-server-protocol.h"

static struct wl_event_source *timer;
static int awake;		/* how many windows show something: films, mostly */
static int test;		/* seconds, for wm/test */

static void
inhibitor_gone(struct wl_resource *r)
{
	awake--;
}

static void
destroy(struct wl_client *c, struct wl_resource *r)
{
	wl_resource_destroy(r);
}

static const struct zwp_idle_inhibitor_v1_interface inhibitor = { destroy };

static void
inhibit(struct wl_client *c, struct wl_resource *m, uint32_t id, struct wl_resource *surface)
{
	struct wl_resource *r = wl_resource_create(c, &zwp_idle_inhibitor_v1_interface, 1, id);

	if (!r) {
		wl_client_post_no_memory(c);
		return;
	}
	wl_resource_set_implementation(r, &inhibitor, NULL, inhibitor_gone);
	awake++;
}

static const struct zwp_idle_inhibit_manager_v1_interface manager = { destroy, inhibit };

static void
bind(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *r = wl_resource_create(c, &zwp_idle_inhibit_manager_v1_interface, 1, id);

	if (r)
		wl_resource_set_implementation(r, &manager, NULL, NULL);
	else
		wl_client_post_no_memory(c);
}

/* seconds without input after which to sleep now; 0 for not at all */
static int
patience(void)
{
	int plugged = 1;
	size_t n = sizeof(plugged);
	double load;

	if (awake > 0)
		return 0;
	if (test)
		return test;
	if (sysctlbyname("hw.acpi.acline", &plugged, &n, NULL, 0) != 0 || plugged ||
	    getloadavg(&load, 1) != 1 || load > 1)
		return 0;
	return k_confnum("power.sleep", 15, 0, 600) * 60;
}

static int
tick(void *data)
{
	static time_t last;
	time_t now = time(NULL);
	int max;

	if (last && now - last > 10) {	/* it slept: the lid, the menu, or us */
		lock();
		swc_input_time = now;
	}
	last = now;
	if (swc_input_time > now)	/* the clock was put back */
		swc_input_time = now;
	if ((max = patience()) > 0 && now - swc_input_time >= max) {
		swc_input_time = now;
		lock();
		start_command("sleep 1; PATH=$PATH:/usr/sbin; exec acpiconf -s 3");
	}
	wl_event_source_timer_update(timer, 1000);
	return 0;
}

void
power_init(void)
{
	const char *s = getenv("CARBINE_IDLE");

	wl_global_create(server, &zwp_idle_inhibit_manager_v1_interface, 1, NULL, bind);
	if (s)
		test = atoi(s);
	if (alone || (!test && getenv("SWC_HEADLESS")))	/* a test on somebody's running computer */
		return;
	swc_input_time = time(NULL);
	timer = wl_event_loop_add_timer(wl_display_get_event_loop(server), tick, NULL);
	tick(NULL);
}
