/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* small pictures, made on a thread of their own, the last asked for first */

#include <sys/stat.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

#include "files.h"

#define SLOTS	1024
#define SIDE	128

enum { FREE, WANTED, BUSY, DONE };
static struct slot {
	char	*path;
	time_t	mtime;
	cairo_surface_t *s;
	int	state;
	unsigned seq;
} slot[SLOTS];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t more = PTHREAD_COND_INITIALIZER;
static unsigned seq, hand;
static int wake[2] = { -1, -1 };

static cairo_surface_t *
make(const char *path)
{
	cairo_surface_t *full = k_picture(path), *s;
	cairo_t *cr;
	double k;
	int w, h;

	if (full == NULL)
		return NULL;
	w = cairo_image_surface_get_width(full);
	h = cairo_image_surface_get_height(full);
	k = w > SIDE || h > SIDE ? (double)SIDE / MAX(w, h) : 1;
	s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, MAX(w * k, 1), MAX(h * k, 1));
	cr = cairo_create(s);
	cairo_scale(cr, k, k);
	cairo_set_source_surface(cr, full, 0, 0);
	cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
	cairo_paint(cr);
	cairo_destroy(cr);
	cairo_surface_destroy(full);
	return s;
}

static void *
work(void *u)
{
	struct slot *t;
	cairo_surface_t *s;
	int i;

	pthread_mutex_lock(&lock);
	for (;;) {
		for (t = NULL, i = 0; i < SLOTS; i++)
			if (slot[i].state == WANTED && (t == NULL || slot[i].seq > t->seq))
				t = &slot[i];
		if (t == NULL) {
			pthread_cond_wait(&more, &lock);
			continue;
		}
		t->state = BUSY;	/* a busy slot is left alone */
		pthread_mutex_unlock(&lock);
		s = make(t->path);
		pthread_mutex_lock(&lock);
		t->s = s;
		t->state = DONE;
		write(wake[1], "", 1);
	}
	return NULL;
}

static void
made(int fd, void *u)
{
	char buf[64];
	struct fwin *w;

	while (read(fd, buf, sizeof buf) > 0)
		;
	for (w = wins; w; w = w->up)
		k_dirty(w->list);
}

cairo_surface_t *
thumb(const char *path, time_t mtime, off_t size)
{
	cairo_surface_t *s = NULL;
	struct slot *t;
	pthread_t id;
	int i;

	if (size > 64 << 20)
		return NULL;
	if (wake[0] < 0) {
		if (pipe2(wake, O_CLOEXEC | O_NONBLOCK) < 0 || pthread_create(&id, NULL, work, NULL))
			return NULL;
		k_watch(wake[0], made, NULL);
	}
	pthread_mutex_lock(&lock);
	for (i = 0; i < SLOTS; i++)
		if (slot[i].path && slot[i].mtime == mtime && strcmp(slot[i].path, path) == 0) {
			if (slot[i].state == DONE)
				s = slot[i].s;
			else
				slot[i].seq = ++seq;
			goto out;
		}
	do
		t = &slot[hand++ % SLOTS];
	while (t->state == BUSY);
	free(t->path);
	if (t->s)
		cairo_surface_destroy(t->s);
	*t = (struct slot){ strdup(path), mtime, NULL, WANTED, ++seq };
	pthread_cond_signal(&more);
out:
	pthread_mutex_unlock(&lock);
	return s;
}
