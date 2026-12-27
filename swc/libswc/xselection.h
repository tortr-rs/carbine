#ifndef SWC_XSELECTION_H
#define SWC_XSELECTION_H

#include <stdbool.h>
#include <xcb/xcb.h>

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

#endif
