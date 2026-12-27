/* swc: data.h
 *
 * Copyright (c) 2013 Michael Forney
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#ifndef SWC_DATA_H
#define SWC_DATA_H

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server.h>

struct data;

/* target and what follows is for drags only */
struct data_impl {
	/* fd stays the caller's */
	void (*send)(struct data *data, const char *mime_type, int fd);
	/* may free data */
	void (*cancelled)(struct data *data);
	void (*target)(struct data *data, const char *mime_type);
	void (*action)(struct data *data, uint32_t action);
	void (*dropped)(struct data *data);
	void (*finished)(struct data *data);
};

/* What can be pasted or dropped: a client's source, or an X11 selection. */
struct data {
	const struct data_impl *impl;
	struct wl_array mime_types;
	struct wl_resource *source; /* NULL: of an X11 program */
	struct wl_list offers;
	struct wl_signal destroy_signal;

	/* for drags */
	struct wl_resource *offer; /* of the surface it is over */
	uint32_t actions, wanted, preferred, action;
	bool accepted, dropped;
};

void
data_initialize(struct data *data, const struct data_impl *impl);
void
data_finalize(struct data *data);
bool
data_add_mime_type(struct data *data, const char *mime_type);

struct wl_resource *
data_source_new(struct wl_client *client, uint32_t version, uint32_t id);
struct wl_resource *
primary_source_new(struct wl_client *client, uint32_t version, uint32_t id);

/* Announced on device with its types. NULL if data is. */
struct wl_resource *
data_offer_new(struct wl_resource *device, struct data *data);
struct wl_resource *
primary_offer_new(struct wl_resource *device, struct data *data);

/* the drag of data is over a new surface, which got this offer; NULL: X11's */
void
data_enter(struct data *data, struct wl_resource *offer);
/* what the surface under the drag would do; offer as above */
void
data_set_actions(struct data *data, struct wl_resource *offer, uint32_t wanted,
                 uint32_t preferred);
/* the source allows others now */
void
data_change_actions(struct data *data, uint32_t actions);
/* false if the target did not want it */
bool
data_drop(struct data *data);
/* the target has what was dropped, or will never have it */
void
data_finish(struct data *data, bool ok);

#endif
