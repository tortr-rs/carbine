/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * How loud and how bright.  In memory (SWC_HEADLESS) nothing real is changed:
 * CARBINE_LEVELS then names a file with "volume mute brightness".
 */

#include <sys/param.h>
#include <sys/backlight.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <math.h>
#include <mixer.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "kit.h"

static int
pretend(int v[3], int set)
{
	const char *file = getenv("CARBINE_LEVELS");
	FILE *f;
	int ok;

	if (!getenv("SWC_HEADLESS") || (!file && !set))
		return 0;
	if (!file || !(f = fopen(file, set ? "w" : "r")))
		return -1;
	ok = set ? fprintf(f, "%d %d %d\n", v[0], v[1], v[2]) > 0 :
	    fscanf(f, "%d %d %d", &v[0], &v[1], &v[2]) == 3;
	fclose(f);
	return ok ? 1 : -1;
}

static struct mixer *
mixer(void)
{
	struct mixer *m = mixer_open(NULL);

	if (m && (m->dev = mixer_get_dev_byname(m, "vol")) == NULL &&
	    (m->dev = mixer_get_dev_byname(m, "pcm")) == NULL) {
		mixer_close(m);
		m = NULL;
	}
	return m;
}

int
k_volume(int *mute)
{
	struct mixer *m;
	int v[3], r = pretend(v, 0);

	*mute = 0;
	if (r) {
		*mute = r > 0 && v[1];
		return r > 0 ? v[0] : -1;
	}
	if (!(m = mixer()))
		return -1;
	r = lroundf((m->dev->vol.left + m->dev->vol.right) * 50);
	*mute = MIX_ISMUTE(m, m->dev->devno) != 0;
	mixer_close(m);
	return r;
}

void
k_volume_set(int volume, int mute)
{
	mix_volume_t to = { volume / 100.f, volume / 100.f };
	struct mixer *m;
	int v[3];

	if (pretend(v, 0) > 0) {
		v[0] = volume;
		v[1] = mute;
	}
	if (pretend(v, 1) || !(m = mixer()))
		return;
	mixer_set_vol(m, to);
	mixer_set_mute(m, mute ? MIX_MUTE : MIX_UNMUTE);
	mixer_close(m);
}

/* the screen's: a keyboard may have one too */
static int
light(struct backlight_props *p)
{
	struct backlight_info info;
	char path[40];
	int i, fd;

	for (i = 0; i < 8; i++) {
		snprintf(path, sizeof path, "/dev/backlight/backlight%d", i);
		if ((fd = open(path, O_RDWR | O_CLOEXEC)) < 0)
			continue;
		if (ioctl(fd, BACKLIGHTGETINFO, &info) == 0 && info.type == BACKLIGHT_TYPE_PANEL &&
		    ioctl(fd, BACKLIGHTGETSTATUS, p) == 0)
			return fd;
		close(fd);
	}
	return -1;
}

int
k_brightness(void)
{
	struct backlight_props p;
	int v[3], fd, r = pretend(v, 0);

	if (r)
		return r > 0 ? v[2] : -1;
	if ((fd = light(&p)) < 0)
		return -1;
	close(fd);
	return MIN(p.brightness, 100);
}

/* never so dark that nobody finds the way back */
void
k_brightness_set(int n)
{
	struct backlight_props p;
	int v[3], fd;

	n = n < 5 ? 5 : n > 100 ? 100 : n;
	if (pretend(v, 0) > 0)
		v[2] = n;
	if (pretend(v, 1) || (fd = light(&p)) < 0)
		return;
	p.brightness = n;
	ioctl(fd, BACKLIGHTUPDATESTATUS, &p);
	close(fd);
}
