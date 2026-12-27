/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * How everything looks, for kit, the bar and the dock.  All of it is in
 * look.c: another look is another file with these names in it.
 */

#ifndef LOOK_H
#define LOOK_H

#include "kit.h"

enum {	/* state */
	LACTIVE = 1,		/* in the window in front */
	LHOVER = 2, LDOWN = 4, LON = 8, LOFF = 16, LFOCUS = 32,
	LMAIN = 64,		/* the button Return presses */
	LDROP = 128,		/* a drag is over it */
	LODD = 256,		/* every other row */
	LLEFT = 512, LRIGHT = 1024,	/* joined to the next button on that side */
	LDARK = 2048		/* the dock's menus */
};

#define KPX(n)	((n) << 12)	/* in a text style: n px high */

extern const struct look {
	const char *font, *mono;
	int	body, small, large;		/* px */
	int	toolbar, toolbarmid, foot;		/* mid: what its buttons are centred on */
	int	buttonh, buttonpad, buttonmin;
	int	toolw, toolh;			/* icon button */
	int	fieldh, fieldin, searchin, searchend;	/* text starts, ends */
	int	scroll, arrow, thumbmin;	/* bar width; one arrow, two at the end */
	int	row, siderow, head, sidehead, gridtext, sidein;	/* gridtext: below an icon, with its gap */
	int	rowtext, sidetext, gridstyle, menutext;		/* text styles */
	int	menurow, menuline, menuslider, menupad, menuin, menuend, menushadow;
	int	progress;
	int	checkh, checktext;		/* row of a check box; its text starts */
	int	sheet;				/* room for the shadow of a panel */
	int	paneltitle;			/* a panel's title bar */
	int	menubar, menubarstyle, menubarshade;	/* shade: below it */
	int	dockicon, dockbig, dockpad, dockgap, dockline, dockfoot, dockrise;	/* foot: below the icons; rise: shelf behind them */
} look;

void	look_type(PangoLayout *, int style);	/* font, size, spacing */

/* windows */
void	look_window(cairo_t *);
void	look_toolbar(cairo_t *, int w, int h, int state);
void	look_foot(cairo_t *, int w, int h, int state);		/* status bar at the bottom */
void	look_divider(cairo_t *, int x, int h);
void	look_sheet(cairo_t *, double x, double y, double w, double h);
void	look_panel(cairo_t *, const char *title, double x, double y, double w, double h, int closes);
int	look_closehit(double x, double y);			/* from the panel's corner */

/* widgets, drawn from 0 0; pulse goes from 0 to 1 and back */
void	look_button(cairo_t *, int w, int h, const char *text, int state, double pulse);
void	look_tool(cairo_t *, int w, int h, const char *symbol, int state);
void	look_field(cairo_t *, int w, int h, int state);
void	look_search(cairo_t *, int w, int h, int state, int clear);
void	look_rename(cairo_t *, int w, int h);
void	look_marked(cairo_t *, double x, double y, double w, double h, int state);	/* selected text */
void	look_caret(cairo_t *, double x, double y, double h);
void	look_scroll(cairo_t *, int vert, int len, double at, double thumb, int press, int state);	/* press: 1 back, 2 on */
void	look_progress(cairo_t *, int w, int h, int percent, double phase);	/* -1: busy */
void	look_frame(cairo_t *, int w, int h);			/* around a list in a panel */
void	look_check(cairo_t *, int h, const char *text, int radio, int on, int state);
void	look_hslider(cairo_t *, int w, int h, double at, int state);	/* at: 0 to 1 */
double	look_hslidervalue(double x, int w);			/* 0 to 1 */
void	look_popup(cairo_t *, int w, int h, const char *text, int state);

/* lists; view is KLIST, KSIDEBAR or KGRID */
void	look_list(cairo_t *, int view, int state);
void	look_row(cairo_t *, int view, int y, int w, int h, int state);
void	look_rowtext(cairo_t *, const char *, int view, int x, int y, int w, int h, int style, int state);
void	look_section(cairo_t *, const char *, int y, int w, int h);
void	look_symbol(cairo_t *, const char *, int x, int y, int state);
void	look_picked(cairo_t *, int x, int y, int w, int h, int state);	/* behind an icon */
void	look_name(cairo_t *, double x, double y, double w, double h, int state);	/* behind its name */
void	look_nameink(cairo_t *, int state);
void	look_head(cairo_t *, int y, int w);
void	look_headcell(cairo_t *, const char *, int x, int y, int w, int style, int sorted);	/* 1 up, -1 down */
void	look_band(cairo_t *, double x, double y, double w, double h);
void	look_drop(cairo_t *, int x, int y, int w, int h);

/* menus */
void	look_menu(cairo_t *, int w, int h, int hangs, int state);	/* hangs: from the bar */
void	look_menurow(cairo_t *, int y, int w);
void	look_menuline(cairo_t *, int y, int w, int state);
void	look_menuink(cairo_t *, int info, int state);
void	look_menuarrow(cairo_t *, int right, int y, int state);	/* of the menu, of the row */
void	look_slider(cairo_t *, const char *symbol, int y, int w, int value);
double	look_slidervalue(double x, int w);	/* 0 to 100 */

/* the bar */
void	look_menubar(cairo_t *, int w);
void	look_menubaropen(cairo_t *, int x, int w);
void	look_menubarink(cairo_t *, int open);
void	look_logo(cairo_t *, int x, int y, int open);
void	look_battery(cairo_t *, double x, double y, int percent, int plugged, int open);

/* the dock */
void	look_shelf(cairo_t *, double x, double w, double bottom, double icon);	/* x w: of the icons */
double	look_shelfside(double icon);		/* how far it reaches beyond them */
void	look_mirror(cairo_t *, double bottom, double icon);	/* what is drawn from here to look_mirrored() is mirrored */
void	look_mirrored(cairo_t *, double bottom);
void	look_shelfline(cairo_t *, double x, double bottom, double icon);
void	look_light(cairo_t *, double x, double bottom);
void	look_target(cairo_t *, double x, double y, double size);
void	look_mini(cairo_t *, double x, double y, double size);	/* a minimised window */
void	look_bubble(cairo_t *, const char *, double x, double y, int screen);	/* above x y */

#endif
