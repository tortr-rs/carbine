#ifndef SWC_XDND_H
#define SWC_XDND_H

#include <stdint.h>

struct compositor_view;
struct data;

/* A Wayland program's drag is over a view of an X11 program. */
void
xdnd_enter(struct compositor_view *view, struct data *data);
void
xdnd_motion(int32_t x, int32_t y);
void
xdnd_leave(void);
void
xdnd_drop(void);
/* it was not dropped on one */
void
xdnd_cancel(void);

#endif
