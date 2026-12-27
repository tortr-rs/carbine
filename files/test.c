/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* test DIR: copies, moves, clashes, renaming and the trash, in scratch directories */

#include <sys/stat.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../kit/kit.h"
#include "ops.h"
#include "usb.h"

static int answer;

static int clash(struct job *j, const char *dst) { return answer; }
static void cancel(struct job *j, const char *p) { j->stop = 1; }

static const char *
at(const char *dir, const char *name)
{
	static char v[8][PATH_MAX];
	static int i;

	i = (i + 1) % 8;
	snprintf(v[i], sizeof v[i], "%s/%s", dir, name);
	return v[i];
}

static void
put(const char *path, const char *text)
{
	FILE *f = fopen(path, "w");

	assert(f);
	fputs(text, f);
	fclose(f);
}

static int
holds(const char *path, const char *text)
{
	char buf[64] = "";
	FILE *f = fopen(path, "r");

	if (f == NULL)
		return 0;
	fread(buf, 1, sizeof buf - 1, f);
	fclose(f);
	return strcmp(buf, text) == 0;
}

static int gone(const char *path) { struct stat st; return lstat(path, &st) < 0 && errno == ENOENT; }

static int
run(const char *src, const char *dst, int how)
{
	struct job j = { .clash = clash };
	int r = op_put(&j, src, dst, how);

	if (r < 0 && j.err[0])
		printf("  (%s)\n", j.err);
	return r;
}

static void
tests(const char *a, const char *b)
{
	struct timespec old[2] = { { 1000000, 0 }, { 1000000, 0 } };
	struct job j = { .clash = clash };
	char buf[PATH_MAX];
	struct stat st;
	ssize_t n;

	mkdir(at(a, "d"), 0755);
	mkdir(at(a, "d/sub"), 0755);
	put(at(a, "d/f"), "one");
	put(at(a, "d/sub/g"), "two");
	chmod(at(a, "d/f"), 0751);
	utimensat(AT_FDCWD, at(a, "d/f"), old, 0);
	assert(symlink("nowhere", at(a, "d/l")) == 0);
	chmod(at(a, "d/sub"), 0555);

	/* modes, times and links are kept */
	assert(run(at(a, "d"), at(b, "d"), OP_COPY) == 0);
	assert(holds(at(b, "d/sub/g"), "two"));
	assert(stat(at(b, "d/f"), &st) == 0 && (st.st_mode & 07777) == 0751 && st.st_mtime == 1000000);
	assert(stat(at(b, "d/sub"), &st) == 0 && (st.st_mode & 07777) == 0555);
	n = readlink(at(b, "d/l"), buf, sizeof buf);
	assert(n == 7 && memcmp(buf, "nowhere", 7) == 0);

	/* clashes */
	put(at(a, "x"), "new");
	put(at(b, "x"), "old");
	answer = CL_STOP;
	assert(run(at(a, "x"), at(b, "x"), OP_COPY) < 0 && holds(at(b, "x"), "old"));
	answer = CL_KEEP;
	assert(run(at(a, "x"), at(b, "x"), OP_COPY) == 0 && holds(at(b, "x"), "old") && holds(at(b, "x 2"), "new"));
	answer = CL_REPLACE;
	assert(run(at(a, "x"), at(b, "x"), OP_COPY) == 0 && holds(at(b, "x"), "new") && holds(at(a, "x"), "new"));

	/* onto itself */
	assert(run(at(a, "x"), at(a, "x"), OP_DRAG) == 0 && holds(at(a, "x"), "new"));
	assert(run(at(a, "x"), at(a, "x"), OP_COPY) == 0 && holds(at(a, "x copy"), "new"));

	/* a folder does not go into itself, nor replace what it is in */
	assert(run(at(a, "d"), at(a, "d/sub/d"), OP_COPY) < 0);
	assert(run(at(a, "d"), at(a, "d/d"), OP_MOVE) < 0);
	mkdir(at(a, "n"), 0755);
	mkdir(at(a, "n/n"), 0755);
	put(at(a, "n/n/k"), "k");
	assert(run(at(a, "n/n"), at(a, "n"), OP_MOVE) < 0 && holds(at(a, "n/n/k"), "k"));

	/* a cancelled copy leaves nothing, and the source */
	j.tick = cancel;
	assert(op_put(&j, at(a, "d"), at(b, "c"), OP_MOVE) <= 0);
	if (j.stop && !gone(at(a, "d")))
		assert(gone(at(b, "c")));

	/* moving, to the other place and back */
	assert(run(at(a, "n"), at(b, "n"), OP_MOVE) == 0 && gone(at(a, "n")) && holds(at(b, "n/n/k"), "k"));

	/* what cannot be read stays, and nothing half is left */
	mkdir(at(a, "u"), 0755);
	put(at(a, "u/1"), "1");
	put(at(a, "u/2"), "2");
	chmod(at(a, "u/2"), 0);
	if (getuid() != 0) {
		assert(run(at(a, "u"), at(b, "u"), OP_COPY) < 0 && gone(at(b, "u")) && holds(at(a, "u/1"), "1"));
	}

	/* renaming never writes over another */
	assert(op_rename(at(a, "x"), "x copy") < 0 && errno == EEXIST);
	assert(op_rename(at(a, "x"), "../y") < 0 && op_rename(at(a, "x"), "..") < 0);
	assert(op_rename(at(a, "x"), "y") == 0 && holds(at(a, "y"), "new"));

	/* the trash and back */
	put(at(a, "t %1"), "t");
	assert(k_trash(at(a, "t %1")) == 0 || errno == EXDEV);
	snprintf(buf, sizeof buf, "%s/files/t %%1", k_trashdir());
	if (!gone(buf)) {
		char from[PATH_MAX];

		assert(op_intrash(buf) && op_origin(buf, from, sizeof from) == 0);
		assert(strcmp(from, at(a, "t %1")) == 0);
		assert(run(buf, from, OP_MOVE) == 0 && holds(from, "t") && gone(buf));
		assert(k_trashcount() == 0 && op_origin(buf, from, sizeof from) < 0);
	}

	/* removing follows no link */
	mkdir(at(a, "r"), 0755);
	assert(symlink(at(b, "n"), at(a, "r/n")) == 0);
	assert(op_remove(at(a, "r")) == 0 && gone(at(a, "r")) && holds(at(b, "n/n/k"), "k"));
}

/* which disks are offered, from what the kernel says of them */
static void
disks(void)
{
	static const char conf[] =
	    "0 DISK nda0 256060514304 512 hd 0 sc 0\n"
	    "1 PART nda0p3 253911629824 512 i 3 o 2148532224 ty freebsd-zfs xs GPT xt 516e\n"
	    "0 DISK da0 0 512 hd 0 sc 0\n"
	    "0 DISK da1 16000000000 512 hd 255 sc 63\n"
	    "1 PART da1s1 15999000000 512 i 1 o 1048576 ty fat32lba xs MBR xt 12\n"
	    "2 LABEL msdosfs/MY%20STICK 15999000000 512 i 0 o 0\n"
	    "0 DISK da2 8000000000 512 hd 255 sc 63\n"		/* no table */
	    "1 LABEL ntfs/Work 8000000000 512 i 0 o 0\n"
	    "0 DISK da3 500000000000 512 hd 255 sc 63\n"	/* the system is on it */
	    "1 PART da3p1 272629760 512 i 1 o 0 ty efi xs GPT xt c12a\n"
	    "1 PART da3p2 4000000000 512 i 2 o 0 ty freebsd-ufs xs GPT xt 516e\n"
	    "2 LABEL ufs/root 4000000000 512 i 0 o 0\n"
	    "0 DISK da4 500000000000 512 hd 255 sc 63\n"	/* a pool */
	    "1 PART da4p1 4000000000 512 i 1 o 0 ty freebsd-zfs xs GPT xt 516e\n"
	    "0 DISK da5 64000000000 512 hd 255 sc 63\n"
	    "1 PART da5p1 200000000 512 i 1 o 0 ty efi xs GPT xt c12a\n"
	    "1 PART da5p2 63000000000 512 i 2 o 0 ty ms-basic-data xs GPT xt ebd0\n";
	struct stick s[NSTICK];
	int n;

	n = sticks_parse(conf, " ufs/root ", " da mmcsd ", s, NSTICK);
	assert(n == 3);
	assert(!strcmp(s[0].dev, "da1s1") && !strcmp(s[0].disk, "da1") &&
	    !strcmp(s[0].name, "MY STICK") && !strcmp(s[0].fs, "msdosfs"));
	assert(!strcmp(s[1].dev, "da2") && !strcmp(s[1].fs, "ntfs") && !strcmp(s[1].name, "Work"));
	assert(!strcmp(s[2].dev, "da5p2") && !strcmp(s[2].name, "63.0 GB Volume") && !s[2].fs[0]);
	assert(sticks_parse(conf, " da1s1 da3p2 ", " da ", s, NSTICK) == 2);
	assert(sticks_parse(conf, " ", " md ", s, NSTICK) == 0);
	assert(sticks_parse("0 MD md0 67108864 512 u 0 s 512 f 0 fs 0 l 67108864 t swap label \n"
	    "1 LABEL ext2fs/PENGUIN 67108864 512 i 0 o 0\n", " ", " md ", s, NSTICK) == 1 &&
	    !strcmp(s[0].dev, "md0") && !strcmp(s[0].name, "PENGUIN"));
	assert(sticks_parse("", " ", " da ", s, NSTICK) == 0);
	puts("disks: ok");
}

int
main(int argc, char **argv)
{
	char a[PATH_MAX], b[PATH_MAX], c[PATH_MAX], data[PATH_MAX];
	struct stat x, y;

	assert(argc == 2 && realpath(argv[1], c));
	strlcat(c, "/test.XXXXXX", sizeof c);
	strlcpy(a, "/tmp/files.XXXXXX", sizeof a);
	assert(mkdtemp(a) && mkdtemp(c));
	snprintf(data, sizeof data, "%s/data", a);
	setenv("XDG_DATA_HOME", data, 1);
	snprintf(b, sizeof b, "%s/b", a);
	assert(mkdir(b, 0755) == 0);
	disks();
	puts("one disk");
	tests(a, b);
	assert(op_remove(a) == 0 && mkdir(a, 0700) == 0);
	if (stat(a, &x) == 0 && stat(c, &y) == 0 && x.st_dev != y.st_dev) {
		puts("two disks");
		tests(a, c);
	} else
		puts("two disks: not tried, only one here");
	op_remove(a);
	op_remove(c);
	puts("ok");
	return 0;
}
