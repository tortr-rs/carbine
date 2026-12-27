/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* What lpstat and lpinfo say, taken apart.  All text of theirs is anybody's:
 * it only ever goes on as one argument. */

struct printer {
	char	name[128], uri[256], state[16];
	int	def;
};
struct job {
	char	id[144], owner[32], size[24];
};
struct device {
	char	uri[512], info[128], make[128], id[512];
};

/* each returns how many it found; the text is used up */
int	cups_printers(char *p, char *d, char *v, struct printer *, int max);
int	cups_jobs(char *o, struct job *, int max);
int	cups_devices(char *lpinfo, struct device *, int max);	/* of lpinfo -l -v */
/* a queue name from what the device calls itself, not one of taken */
void	cups_name(const char *from, const struct printer *taken, int n, char out[128]);
int	cups_driverless(const char *uri);
