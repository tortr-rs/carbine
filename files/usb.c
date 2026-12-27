/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * USB sticks and cards.  A user may mount one with vfs.usermount=1 and the
 * right to the device; else it is asked of doas, without a password or not at
 * all.  Always nosuid, under ~/.media.
 */

#include <sys/param.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <ctype.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../kit/kit.h"
#include "usb.h"

struct stick sticks[NSTICK];
int nsticks;

static char ejected[256] = " ";		/* gone from the list until pulled out */

/* "0 DISK da0 ...", "1 PART da0s1 ... ty fat32", "2 LABEL msdosfs/MY STICK ..." */
struct line {
	int	depth;
	char	class[12], name[96], type[32];
	unsigned long long size;
};

static int
line_read(const char *s, size_t len, struct line *l)
{
	char buf[512], *p, *mark, *q;
	int n;

	snprintf(buf, sizeof buf, "%.*s", (int)len, s);
	if (sscanf(buf, "%d %11s %n", &l->depth, l->class, &n) != 2)
		return 0;
	p = buf + n;
	mark = strstr(p, strcmp(l->class, "DISK") == 0 ? " hd " :
	    strcmp(l->class, "MD") == 0 ? " u " : " i ");	/* memory disks, for trying */
	if (mark == NULL)
		return 0;
	l->type[0] = 0;
	if ((q = strstr(mark, " ty ")))
		sscanf(q + 4, "%31s", l->type);
	*mark = 0;
	/* the name may hold spaces; size and sector size follow it */
	for (n = 0; n < 2; n++) {
		if ((q = strrchr(p, ' ')) == NULL)
			return 0;
		*q = 0;
	}
	l->size = strtoull(p + strlen(p) + 1, NULL, 10);
	snprintf(l->name, sizeof l->name, "%s", p);
	return 1;
}

static int
in(const char *list, const char *name)
{
	char s[112];

	snprintf(s, sizeof s, " %s ", name);
	return strstr(list, s) != NULL;
}

/* kinds: the disks that can be pulled out, "da mmcsd" */
static int
pullable(const char *kinds, const char *disk)
{
	size_t n = strcspn(disk, "0123456789");
	char s[24];

	snprintf(s, sizeof s, "%.*s", (int)n, disk);
	return in(kinds, s) && disk[n] && disk[n + strspn(disk + n, "0123456789")] == 0;
}

static int
data_part(const char *type)
{
	static const char *const not[] = { "efi", "freebsd-boot", "freebsd-swap", "freebsd-zfs",
	    "ms-reserved", "bios-boot", "apple-boot", "linux-swap" };
	size_t i;

	for (i = 0; i < sizeof not / sizeof *not; i++)
		if (strcasecmp(type, not[i]) == 0)
			return 0;
	return 1;
}
/* GEOM writes a space in a label as %20 */
static void
decode(char *s)
{
	char *o = s, hex[3] = "";

	for (; *s; o++)
		if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
			memcpy(hex, s + 1, 2);
			*o = strtoul(hex, NULL, 16);
			s += 3;
		} else
			*o = *s++;
	*o = 0;
}


/* one disk's lines, from its DISK line to the next */
static int
disk_parse(const char *from, const char *to, const char *used, struct stick *v, int max)
{
	struct line l, disk = {0};
	struct stick *s = NULL;
	const char *p, *e;
	int n = 0, parts = 0, depth = 0;
	char *slash;

	for (p = from; p < to; p = e + 1) {
		e = p + strcspn(p, "\n");
		if (!line_read(p, e - p, &l))
			continue;
		/* the system's: in use now, or what only a system has */
		if (in(used, l.name) || strcasecmp(l.type, "freebsd-zfs") == 0 ||
		    strcasecmp(l.type, "freebsd-swap") == 0)
			return 0;
		if (l.depth == 0)
			disk = l;
		parts |= strcmp(l.class, "PART") == 0;
		if (*e == 0)
			break;
	}
	if (disk.size == 0)		/* a card reader with no card */
		return 0;
	for (p = from; p < to; p = e + 1) {
		e = p + strcspn(p, "\n");
		if (!line_read(p, e - p, &l))
			continue;
		if (s && l.depth <= depth)
			s = NULL;
		if (strcmp(l.class, "PART") == 0 && s && l.depth > depth)
			s = NULL, n--;		/* it is split further: those count */
		if ((parts ? strcmp(l.class, "PART") == 0 : l.depth == 0) && n < max &&
		    (!parts || data_part(l.type))) {
			s = &v[n++];
			depth = l.depth;
			*s = (struct stick){0};
			snprintf(s->disk, sizeof s->disk, "%s", disk.name);
			snprintf(s->dev, sizeof s->dev, "%s", l.name);
			snprintf(s->name, sizeof s->name, "%.1f GB Volume", l.size / 1e9);
		} else if (s && strcmp(l.class, "LABEL") == 0 && (slash = strchr(l.name, '/'))) {
			*slash = 0;
			if (strcmp(l.name, "msdosfs") == 0 || strcmp(l.name, "ext2fs") == 0 ||
			    strcmp(l.name, "ntfs") == 0 || strcmp(l.name, "exfat") == 0 ||
			    strcmp(l.name, "ufs") == 0) {
				snprintf(s->fs, sizeof s->fs, "%s", l.name);
				snprintf(s->name, sizeof s->name, "%s", slash + 1);
				decode(s->name);
			}
		}
		if (*e == 0)
			break;
	}
	return n;
}

int
sticks_parse(const char *conf, const char *used, const char *kinds, struct stick *v, int max)
{
	const char *p = conf, *next;
	struct line l;
	int n = 0;

	for (; *p; p = next) {
		for (next = p + strcspn(p, "\n"); *next && strncmp(next + 1, "0 ", 2) != 0;
		    next += 1 + strcspn(next + 1, "\n"))
			;
		if (*next)
			next++;
		if (line_read(p, strcspn(p, "\n"), &l) && l.depth == 0 && pullable(kinds, l.name))
			n += disk_parse(p, next, used, v + n, max - n);
	}
	return n;
}

/* the running machine */

static void
media(char *s, size_t n)
{
	const char *h = getenv("HOME");

	snprintf(s, n, "%s/.media", h ? h : "/nonexistent");
}

/* the devices something runs from: mounted anywhere but where sticks go, or in a pool */
static void
used_read(char *used, size_t n, const struct statfs *m, int nm)
{
	char dir[PATH_MAX], line[512], *p;
	const char *at;
	FILE *f;
	int i;

	media(dir, sizeof dir);
	strlcpy(used, " ", n);
	for (i = 0; i < nm; i++) {
		at = m[i].f_mntonname;
		if (strncmp(m[i].f_mntfromname, "/dev/", 5) != 0 || strncmp(at, dir, strlen(dir)) == 0 ||
		    strncmp(at, "/media/", 7) == 0 || strncmp(at, "/mnt", 4) == 0)
			continue;
		strlcat(used, m[i].f_mntfromname + 5, n);
		strlcat(used, " ", n);
	}
	if ((f = popen("zpool list -vHP 2>/dev/null", "r")) == NULL)
		return;
	while (fgets(line, sizeof line, f))
		if ((p = strstr(line, "/dev/"))) {
			p[strcspn(p, " \t\n")] = 0;
			strlcat(used, p + 5, n);
			strlcat(used, " ", n);
		}
	pclose(f);
}

int
sticks_read(void)
{
	static char *last;
	const char *kinds = getenv("CARBINE_STICKS");	/* "md", to try it on memory disks */
	struct stick v[NSTICK] = {0};
	struct statfs *m;
	char *conf = NULL, *state = NULL, used[2048], list[64];
	size_t len = 0;
	int i, j, n, nm;

	if (sysctlbyname("kern.geom.conftxt", NULL, &len, NULL, 0) == 0 &&
	    (conf = calloc(1, len + 1024)) != NULL) {
		len += 1023;
		if (sysctlbyname("kern.geom.conftxt", conf, &len, NULL, 0) != 0)
			conf[0] = 0;
	}
	nm = getmntinfo(&m, MNT_NOWAIT);
	/* cheap, and all that matters: what is there and what is mounted */
	asprintf(&state, "%s|%d|%s", conf ? conf : "", nm, ejected);
	for (i = 0; i < nm; i++) {
		char *s;

		asprintf(&s, "%s|%s", state, m[i].f_mntonname);
		free(state);
		state = s;
	}
	if (last && strcmp(last, state) == 0) {
		free(state);
		free(conf);
		return 0;
	}
	free(last);
	last = state;
	snprintf(list, sizeof list, " %s ", kinds ? kinds : "da mmcsd");
	used_read(used, sizeof used, m, nm);
	n = conf ? sticks_parse(conf, used, list, v, NSTICK) : 0;
	free(conf);
	/* a mounted one may have lost its label: keep its name */
	for (i = 0; i < n; i++)
		for (j = 0; j < nm; j++)
			if (strncmp(m[j].f_mntfromname, "/dev/", 5) == 0 &&
			    strcmp(m[j].f_mntfromname + 5, v[i].dev) == 0) {
				strlcpy(v[i].dir, m[j].f_mntonname, sizeof v[i].dir);
				snprintf(v[i].name, sizeof v[i].name, "%s", strrchr(v[i].dir, '/') + 1);
			}
	/* forget the ejected that are gone */
	{
		char keep[sizeof ejected] = " ";

		for (i = 0; i < n; i++)
			if (in(ejected, v[i].disk) && !in(keep, v[i].disk)) {
				strlcat(keep, v[i].disk, sizeof keep);
				strlcat(keep, " ", sizeof keep);
			}
		strlcpy(ejected, keep, sizeof ejected);
	}
	for (i = 0, nsticks = 0; i < n; i++)
		if (!in(ejected, v[i].disk) || v[i].dir[0])
			sticks[nsticks++] = v[i];
	return 1;
}
/* mounted by us from a disk that has been pulled out */
int
stick_gone(char *disk, size_t n)
{
	char base[PATH_MAX];
	struct statfs *m;
	int i, nm = getmntinfo(&m, MNT_NOWAIT);

	media(base, sizeof base);
	for (i = 0; i < nm; i++)
		if (strncmp(m[i].f_mntonname, base, strlen(base)) == 0 &&
		    strncmp(m[i].f_mntfromname, "/dev/", 5) == 0 &&
		    access(m[i].f_mntfromname, F_OK) != 0) {
			const char *d = m[i].f_mntfromname + 5;
			size_t l = strcspn(d, "0123456789");

			snprintf(disk, n, "%.*s", (int)(l + strspn(d + l, "0123456789")), d);
			return 1;
		}
	return 0;
}


/* mounting, in a process of its own: it may take a while */

static char said[512];

static int
run(char *const argv[])
{
	extern char **environ;
	posix_spawn_file_actions_t a;
	char buf[sizeof said];
	size_t len = 0;
	ssize_t r;
	int p[2], e, st = 0;
	pid_t pid;

	if (pipe(p) < 0)
		return -1;
	posix_spawn_file_actions_init(&a);
	posix_spawn_file_actions_addopen(&a, 0, "/dev/null", O_RDONLY, 0);
	posix_spawn_file_actions_adddup2(&a, p[1], 1);
	posix_spawn_file_actions_adddup2(&a, p[1], 2);
	posix_spawn_file_actions_addclose(&a, p[0]);
	e = posix_spawnp(&pid, argv[0], &a, NULL, argv, environ);
	posix_spawn_file_actions_destroy(&a);
	close(p[1]);
	while (e == 0 && len < sizeof buf - 1 && (r = read(p[0], buf + len, sizeof buf - 1 - len)) > 0)
		len += r;
	close(p[0]);
	buf[len] = 0;
	snprintf(said, sizeof said, "%s", e ? strerror(e) : buf);
	if (e || waitpid(pid, &st, 0) != pid)
		return -1;
	return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -1;
}

/* as we are, then through doas if it was only permission that lacked */
static int
asroot(char *const argv[])
{
	char *v[24] = { "doas", "-n" };
	int i;

	if (run(argv) == 0)
		return 0;
	if (getuid() == 0 || (!strstr(said, "not permitted") && !strstr(said, "ermission denied")))
		return -1;
	for (i = 0; argv[i] && i < 20; i++)
		v[i + 2] = argv[i];
	return run(v);
}

static int
mount_as(const char *fs, char *dev, char *dir)
{
	char uid[16], gid[16], opts[64];

	snprintf(uid, sizeof uid, "%d", getuid());
	snprintf(gid, sizeof gid, "%d", getgid());
	snprintf(opts, sizeof opts, "nosuid,uid=%s,gid=%s", uid, gid);
	if (strcmp(fs, "msdosfs") == 0)
		return asroot((char *[]){ "/sbin/mount_msdosfs", "-o", "nosuid", "-u", uid, "-g", gid,
		    "-m", "644", "-M", "755", dev, dir, NULL });
	if (strcmp(fs, "ntfs") == 0 || strcmp(fs, "exfat") == 0) {
		asroot((char *[]){ "/sbin/kldload", "-n", "fusefs", NULL });
		return asroot((char *[]){ fs[0] == 'n' ? "ntfs-3g" : "mount.exfat-fuse", "-o", opts,
		    dev, dir, NULL });
	}
	return asroot((char *[]){ "/sbin/mount", "-t", (char *)fs, "-o", "nosuid", dev, dir, NULL });
}

static const char *
mount_it(const struct stick *s, char *dir, size_t dn)
{
	static const char *const all[] = { "msdosfs", "ext2fs", "ufs", "ntfs", "exfat" };
	static char why[640];
	char base[PATH_MAX], dev[64], name[64], *c;
	int i, denied = 0;

	snprintf(dev, sizeof dev, "/dev/%s", s->dev);
	media(base, sizeof base);
	mkdir(base, 0700);
	/* a label is anybody's words: no path out of the directory */
	snprintf(name, sizeof name, "%s", s->fs[0] ? s->name : s->dev);
	for (c = name; *c; c++)
		if (*c == '/' || iscntrl((unsigned char)*c))
			*c = '_';
	if (name[0] == '.' || name[0] == 0)
		snprintf(name, sizeof name, "%s", s->dev);
	snprintf(dir, dn, "%s/%s", base, name);
	if (mkdir(dir, 0700) < 0) {	/* two of a name */
		snprintf(dir, dn, "%s/%s %s", base, name, s->dev);
		if (mkdir(dir, 0700) < 0 && errno != EEXIST)
			return "No folder could be made for it.";
	}
	for (i = -1; i < (int)(sizeof all / sizeof *all); i++) {
		const char *fs = i < 0 ? s->fs : all[i];

		if (fs[0] == 0 || (i >= 0 && strcmp(fs, s->fs) == 0))
			continue;
		if (mount_as(fs, dev, dir) == 0)
			return NULL;
		denied |= strstr(said, "not permitted") || strstr(said, "ermission denied") ||
		    strncmp(said, "doas:", 5) == 0;
		if (i < 0)	/* what the label says is what went wrong */
			snprintf(why, sizeof why, "%s", said);
	}
	rmdir(dir);
	if (denied)
		return "You may not mount it. An administrator can allow it: vfs.usermount=1 and "
		    "access to the device.";
	if (strcmp(s->fs, "ntfs") == 0 || strcmp(s->fs, "exfat") == 0) {
		snprintf(why, sizeof why, "Reading it needs %s, from the app store.",
		    s->fs[0] == 'n' ? "fusefs-ntfs" : "fusefs-exfat");
		return why;
	}
	if (s->fs[0] == 0)
		return "It holds nothing this computer can read.";
	return why;
}

static const char *
eject_it(const char *disk)
{
	static char why[640];
	char base[PATH_MAX];
	struct statfs *m;
	int i, nm = getmntinfo(&m, MNT_NOWAIT);
	size_t n = strlen(disk);

	media(base, sizeof base);
	sync();
	for (i = 0; i < nm; i++) {
		const char *from = m[i].f_mntfromname;

		/* da1, da1s1, da1p2: not da10 */
		if (strncmp(from, "/dev/", 5) != 0 || strncmp(from + 5, disk, n) != 0 ||
		    isdigit((unsigned char)from[5 + n]))
			continue;
		if ((access(from, F_OK) != 0 ?
		    asroot((char *[]){ "/sbin/umount", "-f", m[i].f_mntonname, NULL }) :
		    asroot((char *[]){ "/sbin/umount", m[i].f_mntonname, NULL })) != 0) {
			if (strstr(said, "busy"))
				return "Something is still using it. Close what is open on it "
				    "and try again.";
			snprintf(why, sizeof why, "%s", said);
			return why;
		}
		if (strncmp(m[i].f_mntonname, base, strlen(base)) == 0)
			rmdir(m[i].f_mntonname);
	}
	return NULL;
}

struct work {
	int	fd, mounting;
	char	arg[24];
	void	(*done)(const char *, const char *, void *);
	void	*u;
};

static void
heard(int fd, void *u)
{
	struct work *w = u;
	char buf[PATH_MAX + 700], *dir;
	ssize_t n = read(fd, buf, sizeof buf - 1);

	k_unwatch(fd);
	close(fd);
	buf[n > 0 ? n : 0] = 0;
	/* what went wrong, then where it is */
	dir = strchr(buf, '\1');
	if (dir)
		*dir++ = 0;
	if (!w->mounting && dir && !buf[0]) {
		strlcat(ejected, w->arg, sizeof ejected);
		strlcat(ejected, " ", sizeof ejected);
	}
	w->done(dir == NULL ? "It did not work." : buf[0] ? buf : NULL,
	    w->mounting && dir ? dir : w->arg, w->u);
	free(w);
}

static void
start(struct work *w, const struct stick *s)
{
	int p[2];
	pid_t pid;

	if (pipe(p) < 0 || (pid = fork()) < 0) {
		w->done("It did not work.", w->arg, w->u);
		free(w);
		return;
	}
	if (pid == 0) {
		struct sigaction dfl = { .sa_handler = SIG_DFL };
		char dir[PATH_MAX] = "";
		const char *why;

		close(p[0]);
		sigaction(SIGCHLD, &dfl, NULL);		/* kit does not wait; we do */
		why = w->mounting ? mount_it(s, dir, sizeof dir) : eject_it(w->arg);
		dprintf(p[1], "%s\1%s", why ? why : "", dir);
		_exit(0);
	}
	close(p[1]);
	w->fd = p[0];
	k_watch(w->fd, heard, w);
}

static struct work *
work(int mounting, const char *arg, void (*done)(const char *, const char *, void *), void *u)
{
	struct work *w = calloc(1, sizeof *w);

	if (w == NULL)
		err(1, NULL);
	w->mounting = mounting;
	snprintf(w->arg, sizeof w->arg, "%s", arg);
	w->done = done;
	w->u = u;
	return w;
}

void
stick_mount(const struct stick *s, void (*done)(const char *, const char *, void *), void *u)
{
	start(work(1, s->dev, done, u), s);
}

void
stick_eject(const char *disk, void (*done)(const char *, const char *, void *), void *u)
{
	start(work(0, disk, done, u), NULL);
}
