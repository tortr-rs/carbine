/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <sys/param.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/sockio.h>
#include <sys/sysctl.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <net/if_media.h>
#include <net/if_types.h>
#include <net80211/ieee80211_ioctl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "bar.h"

struct status st;

static int
num(const char *name, int none)
{
	int v;
	size_t n = sizeof v;

	return sysctlbyname(name, &v, &n, NULL, 0) < 0 ? none : v;
}

/* what the keys change; cheap enough to ask often */
int
status_levels(void)
{
	int mute, volume = k_volume(&mute), light = k_brightness();

	if (volume == st.volume && mute == st.mute && light == st.light)
		return 0;
	st.volume = volume;
	st.mute = mute;
	st.light = light;
	return 1;
}

static int
ssid(int fd, const char *name, char *buf)
{
	struct ieee80211req r = { .i_type = IEEE80211_IOC_SSID, .i_val = -1, .i_data = buf,
	    .i_len = IEEE80211_NWID_LEN };

	strlcpy(r.i_name, name, sizeof r.i_name);
	if (ioctl(fd, SIOCG80211, &r) < 0)
		return 0;
	buf[r.i_len] = 0;
	return 1;
}

static void
read_net(struct status *s)
{
	struct ifaddrs *all, *a;
	struct sockaddr_in *in;
	char ip[INET_ADDRSTRLEN], name[IEEE80211_NWID_LEN + 1];
	int fd, i, air;

	if (getifaddrs(&all) < 0)
		return;
	fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	for (a = all; a && s->nnets < 8; a = a->ifa_next) {
		struct ifmediareq m = {0};

		if (a->ifa_addr == NULL || a->ifa_addr->sa_family != AF_INET ||
		    a->ifa_flags & IFF_LOOPBACK || !(a->ifa_flags & IFF_UP))
			continue;
		strlcpy(m.ifm_name, a->ifa_name, sizeof m.ifm_name);
		if (ioctl(fd, SIOCGIFMEDIA, &m) == 0 && m.ifm_status & IFM_AVALID &&
		    !(m.ifm_status & IFM_ACTIVE))
			continue;
		in = (struct sockaddr_in *)a->ifa_addr;
		inet_ntop(AF_INET, &in->sin_addr, ip, sizeof ip);
		air = IFM_TYPE(m.ifm_active) == IFM_IEEE80211;
		i = air && ssid(fd, a->ifa_name, name) && name[0];
		snprintf(s->nets[s->nnets++], sizeof s->nets[0], "%s   %s", i ? name : a->ifa_name, ip);
		s->net = air ? 2 : s->net ? s->net : 1;
	}
	close(fd);
	freeifaddrs(all);
}

int
status_read(void)
{
	struct status s;

	memset(&s, 0, sizeof s);
	s.volume = k_volume(&s.mute);
	s.light = k_brightness();
	s.battery = num("hw.acpi.battery.units", 0) > 0 ? num("hw.acpi.battery.life", -1) : -1;
	s.plugged = num("hw.acpi.acline", 1);
	s.minutes = num("hw.acpi.battery.time", -1);
	read_net(&s);
	if (memcmp(&s, &st, sizeof s) == 0)
		return 0;
	st = s;
	return 1;
}
