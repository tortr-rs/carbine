/* swc: data.c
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

#include "data.h"
#include "compositor.h"
#include "util.h"

#include "primary-selection-unstable-v1-server-protocol.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void
data_initialize(struct data *data, const struct data_impl *impl)
{
	data->impl = impl;
	wl_array_init(&data->mime_types);
	wl_list_init(&data->offers);
	wl_signal_init(&data->destroy_signal);
}

void
data_finalize(struct data *data)
{
	struct wl_resource *offer, *tmp;
	char **mime_type;

	wl_signal_emit_mutable(&data->destroy_signal, data);
	wl_array_for_each(mime_type, &data->mime_types) free(*mime_type);
	wl_array_release(&data->mime_types);

	/* The offers are the clients' to destroy. Until then they do nothing. */
	wl_resource_for_each_safe(offer, tmp, &data->offers)
	{
		wl_resource_set_user_data(offer, NULL);
		wl_resource_set_destructor(offer, NULL);
	}
}

bool
data_add_mime_type(struct data *data, const char *mime_type)
{
	char *s, **dst;

	if (!(s = strdup(mime_type))) {
		return false;
	}
	if (!(dst = wl_array_add(&data->mime_types, sizeof(*dst)))) {
		free(s);
		return false;
	}
	*dst = s;
	return true;
}

/* Offers {{{ */

/* The two sides' actions decide on one. */
void
data_set_actions(struct data *data, struct wl_resource *offer, uint32_t wanted,
                 uint32_t preferred)
{
	uint32_t both = data->actions & wanted, action;

	data->wanted = wanted;
	data->preferred = preferred;
	action = both & preferred ? preferred : both & -both;
	if (action == data->action) {
		return;
	}
	data->action = action;
	if (offer && wl_resource_get_version(offer) >=
	                 WL_DATA_OFFER_ACTION_SINCE_VERSION) {
		wl_data_offer_send_action(offer, action);
	}
	data->impl->action(data, action);
}

void
data_change_actions(struct data *data, uint32_t actions)
{
	data->actions = actions;
	if (data->offer && wl_resource_get_version(data->offer) >=
	                       WL_DATA_OFFER_SOURCE_ACTIONS_SINCE_VERSION) {
		wl_data_offer_send_source_actions(data->offer, actions);
	}
	data_set_actions(data, data->offer, data->wanted, data->preferred);
}

/* Offers outlive their source, and a drag has been over other surfaces. */
static bool
is_current(struct data *data, struct wl_resource *offer)
{
	return data && data->offer == offer;
}

static void
offer_accept(struct wl_client *client, struct wl_resource *offer,
             uint32_t serial, const char *mime_type)
{
	struct data *data = wl_resource_get_user_data(offer);

	if (is_current(data, offer)) {
		data->accepted = mime_type != NULL;
		data->impl->target(data, mime_type);
	}
}

static void
offer_receive(struct wl_client *client, struct wl_resource *offer,
              const char *mime_type, int fd)
{
	struct data *data = wl_resource_get_user_data(offer);

	if (data && !compositor_locked()) {
		data->impl->send(data, mime_type, fd);
	}
	close(fd);
}

void
data_finish(struct data *data, bool ok)
{
	if (!data->dropped) {
		return;
	}
	data->dropped = false;
	if (ok) {
		data->impl->finished(data);
	} else {
		data->impl->cancelled(data);
	}
}

static void
offer_finish(struct wl_client *client, struct wl_resource *offer)
{
	struct data *data = wl_resource_get_user_data(offer);

	if (is_current(data, offer)) {
		data_finish(data, true);
	}
}

static void
offer_set_actions(struct wl_client *client, struct wl_resource *offer, uint32_t dnd_actions, uint32_t preferred_action)
{
	struct data *data = wl_resource_get_user_data(offer);

	if (is_current(data, offer)) {
		data_set_actions(data, offer, dnd_actions, preferred_action);
	}
}

static const struct wl_data_offer_interface data_offer_impl = {
	.accept = offer_accept,
	.receive = offer_receive,
	.destroy = destroy_resource,
	.finish = offer_finish,
	.set_actions = offer_set_actions,
};

static const struct zwp_primary_selection_offer_v1_interface
    primary_offer_impl = {
        .receive = offer_receive,
        .destroy = destroy_resource,
};

static void
offer_destroy(struct wl_resource *offer)
{
	struct data *data = wl_resource_get_user_data(offer);

	remove_resource(offer);
	if (is_current(data, offer)) {
		data->offer = NULL;
		/* before version 3 this is how it is finished */
		data_finish(data, wl_resource_get_version(offer) <
		                      WL_DATA_OFFER_FINISH_SINCE_VERSION);
	}
}

static struct wl_resource *
offer_new(struct wl_resource *device, struct data *data,
          const struct wl_interface *interface, const void *impl)
{
	struct wl_resource *offer;

	if (!data) {
		return NULL;
	}
	offer = wl_resource_create(wl_resource_get_client(device), interface,
	                           wl_resource_get_version(device), 0);
	if (!offer) {
		return NULL;
	}
	wl_resource_set_implementation(offer, impl, data, &offer_destroy);
	wl_list_insert(&data->offers, wl_resource_get_link(offer));

	return offer;
}

struct wl_resource *
data_offer_new(struct wl_resource *device, struct data *data)
{
	struct wl_resource *offer;
	char **mime_type;

	offer = offer_new(device, data, &wl_data_offer_interface, &data_offer_impl);
	if (offer) {
		wl_data_device_send_data_offer(device, offer);
		wl_array_for_each(mime_type, &data->mime_types)
		    wl_data_offer_send_offer(offer, *mime_type);
	}
	return offer;
}

struct wl_resource *
primary_offer_new(struct wl_resource *device, struct data *data)
{
	struct wl_resource *offer;
	char **mime_type;

	offer = offer_new(device, data, &zwp_primary_selection_offer_v1_interface,
	                  &primary_offer_impl);
	if (offer) {
		zwp_primary_selection_device_v1_send_data_offer(device, offer);
		wl_array_for_each(mime_type, &data->mime_types)
		    zwp_primary_selection_offer_v1_send_offer(offer, *mime_type);
	}
	return offer;
}

/* }}} */

/* Sources {{{ */

static bool
source_since(struct data *data, int version)
{
	return wl_resource_get_version(data->source) >= version;
}

static void
source_send(struct data *data, const char *mime_type, int fd)
{
	wl_data_source_send_send(data->source, mime_type, fd);
}

static void
source_cancelled(struct data *data)
{
	wl_data_source_send_cancelled(data->source);
}

static void
source_target(struct data *data, const char *mime_type)
{
	wl_data_source_send_target(data->source, mime_type);
}

static void
source_action(struct data *data, uint32_t action)
{
	if (source_since(data, WL_DATA_SOURCE_ACTION_SINCE_VERSION)) {
		wl_data_source_send_action(data->source, action);
	}
}

static void
source_dropped(struct data *data)
{
	if (source_since(data, WL_DATA_SOURCE_DND_DROP_PERFORMED_SINCE_VERSION)) {
		wl_data_source_send_dnd_drop_performed(data->source);
	}
}

static void
source_finished(struct data *data)
{
	if (source_since(data, WL_DATA_SOURCE_DND_FINISHED_SINCE_VERSION)) {
		wl_data_source_send_dnd_finished(data->source);
	}
}

static const struct data_impl source_impl = {
    .send = source_send,
    .cancelled = source_cancelled,
    .target = source_target,
    .action = source_action,
    .dropped = source_dropped,
    .finished = source_finished,
};

static void
primary_send(struct data *data, const char *mime_type, int fd)
{
	zwp_primary_selection_source_v1_send_send(data->source, mime_type, fd);
}

static void
primary_cancelled(struct data *data)
{
	zwp_primary_selection_source_v1_send_cancelled(data->source);
}

static const struct data_impl primary_impl = {
    .send = primary_send,
    .cancelled = primary_cancelled,
};

static void
source_offer(struct wl_client *client, struct wl_resource *source,
             const char *mime_type)
{
	if (!data_add_mime_type(wl_resource_get_user_data(source), mime_type)) {
		wl_resource_post_no_memory(source);
	}
}

static void
source_set_actions(struct wl_client *client, struct wl_resource *resource, uint32_t dnd_actions)
{
	struct data *data = wl_resource_get_user_data(resource);

	data->actions = dnd_actions;
}

static const struct wl_data_source_interface data_source_impl = {
	.offer = source_offer,
	.destroy = destroy_resource,
	.set_actions = source_set_actions,
};

static const struct zwp_primary_selection_source_v1_interface
    primary_source_impl = {
        .offer = source_offer,
        .destroy = destroy_resource,
};

static void
source_destroy(struct wl_resource *source)
{
	struct data *data = wl_resource_get_user_data(source);

	data_finalize(data);
	free(data);
}

static struct wl_resource *
source_new(struct wl_client *client, uint32_t version, uint32_t id,
           const struct wl_interface *interface, const void *impl,
           const struct data_impl *data_impl)
{
	struct data *data;

	data = calloc(1, sizeof(*data));
	if (!data) {
		return NULL;
	}
	data->source = wl_resource_create(client, interface, version, id);
	if (!data->source) {
		free(data);
		return NULL;
	}
	data_initialize(data, data_impl);
	wl_resource_set_implementation(data->source, impl, data, &source_destroy);

	return data->source;
}

struct wl_resource *
data_source_new(struct wl_client *client, uint32_t version, uint32_t id)
{
	return source_new(client, version, id, &wl_data_source_interface,
	                  &data_source_impl, &source_impl);
}

struct wl_resource *
primary_source_new(struct wl_client *client, uint32_t version, uint32_t id)
{
	return source_new(client, version, id,
	                  &zwp_primary_selection_source_v1_interface,
	                  &primary_source_impl, &primary_impl);
}

/* }}} */

void
data_enter(struct data *data, struct wl_resource *offer)
{
	data->offer = offer;
	data->accepted = false;
	data->wanted = data->preferred = data->action = 0;
	if (offer) {
		if (wl_resource_get_version(offer) >=
		    WL_DATA_OFFER_SOURCE_ACTIONS_SINCE_VERSION) {
			wl_data_offer_send_source_actions(offer, data->actions);
		} else {
			data->wanted = WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY;
		}
	}
}

bool
data_drop(struct data *data)
{
	bool actions = !data->source ||
	               source_since(data, WL_DATA_SOURCE_ACTION_SINCE_VERSION);

	if (!data->accepted || (actions && !(data->actions & data->wanted))) {
		return false;
	}
	data->impl->dropped(data);
	data->dropped = true;
	return true;
}
