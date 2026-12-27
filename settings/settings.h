/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

#include "shell.h"

extern struct kwin *win;

void	set(const char *key, const char *value);	/* and everybody is told */
void	setnum(const char *key, int n);
void	terminal(char *const argv[]);		/* argv in a Barrel window; ends with NULL */
int	capture(char *const argv[], char *out, size_t n);	/* run; 1: it went well */
int	spawn_reading(char *const argv[]);	/* run; its output to read, or -1 */
void	tell(const char *title, const char *text);
void	refresh(int ms, void (*f)(void));	/* while the pane is there */
void	reshow(void);				/* the pane, made again */

struct kw *button(const char *, void (*f)(struct kw *), void *u);
struct kw *labelled(const char *label, struct kw *w);
struct kw *labelw(int width, const char *text, int style);

struct kw *desktop_pane(void);
struct kw *dock_pane(void);
struct kw *displays_pane(void);
struct kw *keyboard_pane(void);
struct kw *sound_pane(void);
struct kw *printers_pane(void);
struct kw *network_pane(void);
struct kw *bluetooth_pane(void);
struct kw *time_pane(void);
struct kw *users_pane(void);
struct kw *update_pane(void);
struct kw *about_pane(void);
