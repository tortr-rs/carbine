/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * What is worth telling once.
 */

#include <stdio.h>
#include <string.h>

#include "bar.h"

int
battery_warn(int life, int plugged)
{
	static int told = 100;

	if (plugged || life < 0 || life > 12) {	/* a gauge that wavers says it once */
		told = 100;
		return 0;
	}
	if (life <= 5 && told > 5)
		return told = 5;
	if (life <= 10 && told > 10)
		return told = 10;
	return 0;
}

/* now: the network's name, "" for none.  Gone only when it stays away: roaming is not news. */
int
net_news(const char *now, char *was, size_t n, int sure)
{
	static int started, away;
	int r = 0;

	if (!started) {
		started = 1;
		snprintf(was, n, "%s", now);
		return 0;
	}
	if (now[0]) {
		away = 0;
		if (strcmp(now, was)) {
			snprintf(was, n, "%s", now);
			r = 1;
		}
	} else if (was[0] && ++away >= sure)
		r = -1;
	return r;
}
