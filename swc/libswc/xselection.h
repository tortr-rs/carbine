#ifndef SWC_XSELECTION_H
#define SWC_XSELECTION_H

#include "data.h"
#include "data_device.h"

#include <stdbool.h>
#include <xcb/xcb.h>
#include <xcb/xfixes.h>

/* window is ours, and never shown */
bool
xselection_initialize(xcb_connection_t *connection, xcb_window_t root,
                      xcb_window_t window);
void
xselection_finalize(void);
void
xselection_event(xcb_generic_event_t *event);
/* handles the replies that have come */
void
xselection_replies(void);

/* The rest is for xselection.c and xdnd.c. {{{ */

enum xatom {
	ATOM_CLIPBOARD,
	ATOM_INCR,
	ATOM_TARGETS,
	ATOM_TEXT,
	ATOM_TIMESTAMP,
	ATOM_UTF8_STRING,
	ATOM_DATA, /* the property we get things in */
	ATOM_XDND_SELECTION,
	ATOM_XDND_AWARE,
	ATOM_XDND_TYPE_LIST,
	ATOM_XDND_ENTER,
	ATOM_XDND_POSITION,
	ATOM_XDND_STATUS,
	ATOM_XDND_LEAVE,
	ATOM_XDND_DROP,
	ATOM_XDND_FINISHED,
	ATOM_XDND_COPY,
	ATOM_XDND_MOVE,
	ATOM_XDND_ASK,
	XATOMS,
};

/* those of data_device.h, and what is dragged */
enum { DND = SELECTIONS, XSELECTIONS };

struct xselection {
	xcb_atom_t atom;
	xcb_timestamp_t time;    /* when it last had a new owner */
	struct xdata *coming;    /* an X11 program's, its types not yet known */
	struct data *dragged;    /* DND: a Wayland program's */
	struct wl_array targets; /* atoms for the types of a Wayland program's */
};

/* What an X11 program has. */
struct xdata {
	struct data data;
	struct xselection *selection;
	void (*ready)(struct xdata *data); /* all types are known */
	struct wl_array targets;           /* atoms, like data.mime_types */
	xcb_atom_t text;                   /* the best plain text there is */
	unsigned unnamed;
};

extern struct xselection_state {
	xcb_connection_t *connection;
	xcb_window_t root, window;
	uint8_t xfixes;
	xcb_atom_t atoms[XATOMS];
	struct xselection selections[XSELECTIONS];
	struct wl_list replies, transfers;
	struct wl_listener selection_listener;
} xsel;

/* handle gets the reply, or NULL, unless owner is forgotten first */
bool
xselection_expect(unsigned sequence, void (*handle)(void *, unsigned, void *),
                  void *owner, unsigned index);
void
xselection_forget(void *owner);

struct xdata *
xdata_new(struct xselection *selection, const struct data_impl *impl,
          void (*ready)(struct xdata *));
void
xdata_name_targets(struct xdata *data, const xcb_atom_t *targets, unsigned n);
void
xdata_free(struct xdata *data);
void
xdata_send(struct data *data, const char *mime_type, int fd);

/* Take the selection for a Wayland program, or give it back. */
void
xselection_claim(struct xselection *selection);
/* something of it is still being read */
bool
xselection_busy(struct xselection *selection);

void
xdnd_initialize(void);
void
xdnd_finalize(void);
void
xdnd_owner(xcb_xfixes_selection_notify_event_t *event);
void
xdnd_message(xcb_client_message_event_t *event);
void
xdnd_destroyed(xcb_window_t window);

/* }}} */

#endif
