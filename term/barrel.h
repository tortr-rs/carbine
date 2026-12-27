/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#include "kit.h"
#include "st.h"

struct font;

/* one terminal, inside a k_scroll() */
struct view {
	struct kw w;
	Term	*t;
	struct font *font;
	char	*dir, **args;	/* until it is started */
	int	asks;		/* closing it is asked for whatever runs */
	int	started, frozen, follow, off, wide;	/* frozen: it moves by itself; off: the blinking is dark */
	int	pw, ph;		/* the size of the scroll view, and of the terminal in it */
	int	base;		/* lines above the screen, as last shown */
	uint	pushed;
	int	cy;		/* row with the cursor, as last shown */
	int	button;		/* held, and given to the program */
	int	mx, my;		/* the cell last told to it, or selected to */
	int	seltype, selecting;
	double	px, py, wheel;
	struct ktimer *blink, *flash, *drag, *out;
};

extern void (*view_changed)(struct view *);	/* it has written something */
extern void (*view_ended)(struct view *);
extern int view_look;

#define NLOOK	3
extern const char *const view_looks[NLOOK];

/* U+2500 to U+259F */
void	box(cairo_t *, uint32_t, int x, int y, int cw, int ch);

struct view *view_new(const char *dir, char **args, int px);
void	view_font(struct view *, int px);
int	view_px(struct view *);		/* the text size */
void	view_redo(struct view *);	/* the look has changed */
void	view_size(int px, int cols, int rows, int *w, int *h);	/* of the scroll view */
void	view_round(int px, int *w, int *h);	/* down to whole cells */
void	view_copy(struct view *);
void	view_paste(struct view *);
void	view_all(struct view *);
void	view_clear(struct view *);
int	view_find(struct view *, const char *, int up);
