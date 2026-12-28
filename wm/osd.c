/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "carbine.h"

#define HOLD	1200		/* ms */
#define FADE	30		/* between steps */

static struct wl_event_source *reader, *timer;
static int fd = -1, kind, level, muted, alpha;
static char out[256];
static size_t len;

static const char *
symbol(void)
{
	static char number[2];

	if (kind == OSD_DESK) {
		number[0] = '1' + curdesk;
		return number;
	}
	if (kind == OSD_BRIGHT)
		return "brightness";
	if (kind == OSD_MIC)
		return muted ? "mic-off" : "mic";
	return muted || !level ? "sound-off" : level <= 8 ? "sound-low" : "sound";
}

static int
fade(void *data)
{
	if (--alpha <= 0) {
		osd_draw(NULL, 0, 0);
		return 0;
	}
	osd_draw(symbol(), muted ? 0 : level, alpha / 10.);
	wl_event_source_timer_update(timer, FADE);
	return 0;
}

static void
begin(void)
{
	alpha = 10;
	osd_draw(symbol(), muted ? 0 : level, 1);
	if (!timer)
		timer = wl_event_loop_add_timer(wl_display_get_event_loop(server), fade, NULL);
	wl_event_source_timer_update(timer, HOLD);
}

/* out: what mixer -o or backlight -q says after the change */
static void
show(void)
{
	const char *p = out;
	double v;

	if (kind != OSD_BRIGHT) {
		if (!(p = strstr(out, "volume=")))
			return;
		p += 7;
	} else if (!len)
		return;
	v = strtod(p, NULL) / (kind == OSD_BRIGHT ? 100 : 1);
	level = lround(MIN(MAX(v, 0), 1) * 16);
	muted = strstr(out, "mute=on") != NULL;
	begin();
}

static void
done(void)
{
	wl_event_source_remove(reader);
	close(fd);
	fd = -1;
}

static int
readable(int f, uint32_t mask, void *data)
{
	ssize_t n = read(f, out + len, sizeof(out) - 1 - len);

	if (n > 0) {
		out[len += n] = '\0';
		return 0;
	}
	if (n < 0 && errno == EINTR)
		return 0;
	done();
	show();
	return 0;
}

/* The number of the desktop, big. */
void
osd_desk(void)
{
	if (fd >= 0)
		done();
	kind = OSD_DESK;
	begin();
}

/* cmd changes something and then prints what it is now. */
void
osd_run(const char *cmd, int what)
{
	if (fd >= 0)		/* a newer key: only its answer counts */
		done();
	if ((fd = start_reading(cmd)) < 0)
		return;
	kind = what;
	len = 0;
	out[0] = '\0';
	reader = wl_event_loop_add_fd(wl_display_get_event_loop(server), fd,
	    WL_EVENT_READABLE, readable, NULL);
}
