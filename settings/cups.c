/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <ctype.h>
#include <stddef.h>
#include <strings.h>
#include <stdio.h>
#include <string.h>

#include "cups.h"

static void
copy(char *to, const char *from, size_t n)
{
	snprintf(to, n, "%s", from);
}

static struct printer *
find(struct printer *v, int n, const char *name)
{
	int i;

	for (i = 0; i < n; i++)
		if (strcmp(v[i].name, name) == 0)
			return &v[i];
	return NULL;
}

int
cups_printers(char *p, char *d, char *v, struct printer *out, int max)
{
	struct printer *pr;
	char *line, *s, *name;
	int n = 0;

	while ((line = strsep(&p, "\n")) && n < max) {
		if (strncmp(line, "printer ", 8))
			continue;
		s = line + 8;
		name = strsep(&s, " ");
		if (!s)
			continue;
		pr = &out[n++];
		memset(pr, 0, sizeof *pr);
		copy(pr->name, name, sizeof pr->name);
		copy(pr->state, strncmp(s, "disabled", 8) == 0 ? "Paused" :
		    strncmp(s, "now printing", 12) == 0 ? "Printing" : "Ready", sizeof pr->state);
	}
	if (strncmp(d, "system default destination: ", 28) == 0) {
		d += 28;
		d[strcspn(d, "\n")] = 0;
		if ((pr = find(out, n, d)))
			pr->def = 1;
	}
	while ((line = strsep(&v, "\n"))) {
		if (strncmp(line, "device for ", 11) || !(s = strstr(line + 11, ": ")))
			continue;
		*s = 0;
		if ((pr = find(out, n, line + 11)))
			copy(pr->uri, s + 2, sizeof pr->uri);
	}
	return n;
}

int
cups_jobs(char *o, struct job *out, int max)
{
	char *line;
	int n = 0;

	while ((line = strsep(&o, "\n")) && n < max) {
		long size;

		if (sscanf(line, "%143s %31s %ld", out[n].id, out[n].owner, &size) != 3)
			continue;
		snprintf(out[n].size, sizeof out[n].size, "%ld KB", (size + 1023) / 1024);
		n++;
	}
	return n;
}

int
cups_devices(char *s, struct device *out, int max)
{
	static const struct { const char *key; size_t at, size; } f[] = {
#define F(k, m) { k, offsetof(struct device, m), sizeof ((struct device *)0)->m }
		F("info = ", info), F("make-and-model = ", make), F("device-id = ", id),
#undef F
	};
	struct device d = {0};
	char *line;
	int n = 0, i;

	for (;;) {
		line = strsep(&s, "\n");
		if (line)
			line += strspn(line, " \t");
		if (!line || strncmp(line, "Device: uri = ", 14) == 0) {
			/* bare schemes are not things that were found */
			if (strstr(d.uri, "://") && n < max)
				out[n++] = d;
			if (!line)
				return n;
			memset(&d, 0, sizeof d);
			copy(d.uri, line + 14, sizeof d.uri);
			continue;
		}
		for (i = 0; i < 3; i++)
			if (strncmp(line, f[i].key, strlen(f[i].key)) == 0)
				copy((char *)&d + f[i].at, line + strlen(f[i].key), f[i].size);
	}
}

void
cups_name(const char *from, const struct printer *taken, int n, char out[128])
{
	char base[100];
	int len = 0, i, k = 1;

	for (; *from && len < (int)sizeof base - 1; from++)
		if (isascii((unsigned char)*from) && isalnum((unsigned char)*from))
			base[len++] = *from;
		else if (len && base[len - 1] != '_')
			base[len++] = '_';
	while (len && base[len - 1] == '_')
		len--;
	base[len] = 0;
	copy(out, len ? base : "Printer", 128);
	for (i = 0; i < n; i++)
		if (strcasecmp(taken[i].name, out) == 0) {
			snprintf(out, 128, "%s_%d", len ? base : "Printer", ++k);
			i = -1;
		}
}

/* IPP Everywhere: the printer says itself what it can */
int
cups_driverless(const char *uri)
{
	return strncmp(uri, "ipp://", 6) == 0 || strncmp(uri, "ipps://", 7) == 0 ||
	    (strncmp(uri, "dnssd://", 8) == 0 && (strstr(uri, "._ipp.") || strstr(uri, "._ipps.")));
}
