/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "impl.h"
#include "look.h"

enum { PLAIN, SEARCH, BARE, SECRET };
enum { SECMAX = 512 };	/* a secret stays in one buffer of this size */

struct undo { char *text; int cur; struct undo *next; };
struct field {
	struct kw w;
	char	*text, *hint;
	int	cur, mark;		/* bytes; the selection is between them */
	int	kind, blink, typing;
	double	off;
	struct undo *undo, *redo;
	struct ktimer *t;
	void	(*change)(struct kw *);
	void	(*enter)(struct kw *);
	void	(*blur)(struct kw *);
};

static PangoLayout *
layout(struct field *f)
{
	PangoLayout *l = k_layout(0);

	pango_layout_set_ellipsize(l, PANGO_ELLIPSIZE_NONE);
	if (f->kind == SECRET) {	/* Pango gets dots, never the text */
		GString *s = g_string_new(NULL);

		for (int i = g_utf8_strlen(f->text, -1); i > 0; i--)
			g_string_append(s, "\xe2\x80\xa2");
		pango_layout_set_text(l, s->str, -1);
		g_string_free(s, TRUE);
	} else
		pango_layout_set_text(l, f->text, -1);
	return l;
}

static int left(struct field *f) { return f->kind == SEARCH ? look.searchin : f->kind == BARE ? 4 : look.fieldin; }
static int right(struct field *f) { return f->kind == SEARCH ? look.searchend : f->kind == BARE ? 4 : look.fieldin; }

static double
xof(struct field *f, PangoLayout *l, int i)
{
	int x;

	pango_layout_line_index_to_x(pango_layout_get_line_readonly(l, 0), i, 0, &x);
	return (double)x / PANGO_SCALE;
}

static int
indexof(struct field *f, double x)
{
	PangoLayout *l = layout(f);
	int i, tr;

	pango_layout_line_x_to_index(pango_layout_get_line_readonly(l, 0),
	    (x - left(f) + f->off) * PANGO_SCALE, &i, &tr);
	g_object_unref(l);
	while (tr-- > 0)
		i = g_utf8_next_char(f->text + i) - f->text;
	return i;
}

static void
clear(struct undo **u)
{
	struct undo *n;

	while ((n = *u)) {
		*u = n->next;
		free(n->text);
		free(n);
	}
}

static void
push(struct undo **u, struct field *f)
{
	struct undo *n = xmalloc(sizeof *n);

	n->text = xstrdup(f->text);
	n->cur = f->cur;
	n->next = *u;
	*u = n;
}

static void
pop(struct field *f, struct undo **from, struct undo **to)
{
	struct undo *n = *from;

	if (n == NULL)
		return;
	push(to, f);
	free(f->text);
	f->text = n->text;
	f->cur = f->mark = n->cur;
	*from = n->next;
	free(n);
}

static int
blink(void *u)
{
	struct field *f = u;

	f->blink = !f->blink;
	k_dirty(&f->w);
	return 1;
}

static void
show(struct field *f)
{
	PangoLayout *l = layout(f);
	int end = pango_layout_get_character_count(l) * 3;	/* of the dots */
	double x = xof(f, l, f->kind == SECRET ? end : f->cur), room = f->w.w - left(f) - right(f),
	    all = xof(f, l, f->kind == SECRET ? end : (int)strlen(f->text));

	g_object_unref(l);
	if (x - f->off > room - 1)
		f->off = x - room + 1;
	if (x < f->off)
		f->off = x;
	f->off = room > 0 ? CLAMP(f->off, 0, MAX(all - room + 1, 0)) : 0;	/* 0: not placed yet */
	f->blink = 0;
	if (f->t) {
		k_untimer(f->t);
		f->t = k_timer(550, blink, f);
	}
	k_dirty(&f->w);
}

static void
replace(struct field *f, int a, int b, const char *s, int typing)
{
	int n = strlen(s), len = strlen(f->text);
	char *t;

	if (a == b && n == 0)
		return;
	if (!typing || !f->typing || a != b)
		push(&f->undo, f);
	f->typing = typing;
	clear(&f->redo);
	t = xmalloc(len - (b - a) + n + 1);
	memcpy(t, f->text, a);
	memcpy(t + a, s, n);
	strcpy(t + a + n, f->text + b);
	for (char *p = t + a; p < t + a + n; p++)
		if ((unsigned char)*p < ' ')
			*p = ' ';
	free(f->text);
	f->text = t;
	f->cur = f->mark = a + n;
	show(f);
	if (f->change)
		f->change(&f->w);
}

static int
move(struct field *f, int dir, int word)
{
	const char *p = f->text + f->cur, *end = f->text + strlen(f->text);

	if (dir < 0) {
		if (p > f->text)
			p = g_utf8_prev_char(p);
		while (word && p > f->text &&
		    (!g_unichar_isalnum(g_utf8_get_char(p)) ||
		    g_unichar_isalnum(g_utf8_get_char(g_utf8_prev_char(p)))))
			p = g_utf8_prev_char(p);
	} else {
		if (p < end)
			p = g_utf8_next_char(p);
		while (word && p < end &&
		    (g_unichar_isalnum(g_utf8_get_char(p)) ||
		    !g_unichar_isalnum(g_utf8_get_char(g_utf8_prev_char(p)))))
			p = g_utf8_next_char(p);
	}
	return p - f->text;
}

static void
field_draw(struct kw *w, cairo_t *cr)
{
	struct field *f = (struct field *)w;
	PangoLayout *l;
	int h, st = w->focus ? LFOCUS : 0, a = MIN(f->cur, f->mark), b = MAX(f->cur, f->mark);
	double x, y;

	if (f->kind == BARE)
		look_rename(cr, w->w, w->h);
	else if (f->kind == SEARCH)
		look_search(cr, w->w, w->h, st, f->text[0]);
	else
		look_field(cr, w->w, w->h, st);
	cairo_rectangle(cr, left(f), 0, w->w - left(f) - right(f) + 1, w->h);
	cairo_clip(cr);
	l = layout(f);
	pango_layout_get_pixel_size(l, NULL, &h);
	y = (w->h - h) / 2;
	x = left(f) - f->off;
	if (f->text[0] == 0 && f->hint)
		k_text(cr, f->hint, left(f), y, w->w - left(f) - right(f), KDIM);
	if (a != b)
		look_marked(cr, x + xof(f, l, a), y, xof(f, l, b) - xof(f, l, a), h, st);
	k_color(cr, w->off ? KC_DIM : KC_TEXT);
	cairo_move_to(cr, x, y);
	pango_cairo_show_layout(cr, l);
	if (w->focus && !f->blink && a == b)
		look_caret(cr, x + xof(f, l, f->kind == SECRET ?
		    pango_layout_get_character_count(l) * 3 : f->cur), y, h);
	g_object_unref(l);
}

static void
paste(const char *s, void *u)
{
	struct field *f = u;

	if (s)
		replace(f, MIN(f->cur, f->mark), MAX(f->cur, f->mark), s, 0);
}

/* for the middle button, here or elsewhere */
static void
picked(struct field *f)
{
	int a = MIN(f->cur, f->mark), b = MAX(f->cur, f->mark);
	char *s;

	if (a == b)
		return;
	s = strndup(f->text + a, b - a);
	k_select(s);
	free(s);
}

static int
command(struct field *f, int cmd)
{
	int a = MIN(f->cur, f->mark), b = MAX(f->cur, f->mark);
	char *s;

	switch (cmd) {
	case KUNDO:
		pop(f, &f->undo, &f->redo);
		break;
	case KREDO:
		pop(f, &f->redo, &f->undo);
		break;
	case KCUT:
	case KCOPY:
		if (a == b)
			return 1;
		s = strndup(f->text + a, b - a);
		k_copy(s, NULL);
		free(s);
		if (cmd == KCUT)
			replace(f, a, b, "", 0);
		return 1;
	case KPASTE:
		k_paste(paste, f);
		return 1;
	case KDELETE:
		replace(f, a, b, "", 0);
		return 1;
	case KSELALL:
		f->mark = 0;
		f->cur = strlen(f->text);
		show(f);
		return 1;
	default:
		return 0;
	}
	f->typing = 0;
	show(f);
	if (f->change)
		f->change(&f->w);
	return 1;
}

static int
key(struct field *f, struct kev *e)
{
	int a = MIN(f->cur, f->mark), b = MAX(f->cur, f->mark), to = -1;
	int word = e->mods & (KALT | KCTRL);

	switch (e->sym) {
	case XKB_KEY_Left:
		to = e->mods & KSUPER ? 0 : a != b && !(e->mods & KSHIFT) ? a : move(f, -1, word);
		break;
	case XKB_KEY_Right:
		to = e->mods & KSUPER ? (int)strlen(f->text) :
		    a != b && !(e->mods & KSHIFT) ? b : move(f, 1, word);
		break;
	case XKB_KEY_Home:
	case XKB_KEY_Up:
		to = 0;
		break;
	case XKB_KEY_End:
	case XKB_KEY_Down:
		to = strlen(f->text);
		break;
	case XKB_KEY_BackSpace:
		if (a == b)
			a = e->mods & KSUPER ? 0 : move(f, -1, word);
		replace(f, a, b, "", 1);
		return 1;
	case XKB_KEY_Delete:
		if (a == b)
			b = move(f, 1, word);
		replace(f, a, b, "", 1);
		return 1;
	case XKB_KEY_Return:
	case XKB_KEY_KP_Enter:
		if (f->enter == NULL)
			return 0;
		f->enter(&f->w);
		return 1;
	case XKB_KEY_Escape:
		if (f->kind != SEARCH || f->text[0] == 0)
			return 0;
		replace(f, 0, strlen(f->text), "", 0);
		return 1;
	default:
		if (e->text[0] == 0)
			return 0;
		replace(f, a, b, e->text, 1);
		return 1;
	}
	f->cur = to;
	f->typing = 0;
	if (!(e->mods & KSHIFT))
		f->mark = to;
	picked(f);
	show(f);
	return 1;
}

/* Only typing, pasting and rubbing out: no cursor, selection, copy or undo. */
static void
secret_add(struct field *f, const char *s)
{
	size_t n = strlen(f->text);

	while (*s && n < SECMAX - 1) {
		if ((unsigned char)*s >= ' ' && *s != 127)
			f->text[n++] = *s;
		s++;
	}
	show(f);
}

static void
secret_paste(const char *s, void *u)
{
	struct field *f = u;

	if (!s)
		return;
	secret_add(f, s);
	if (f->change)
		f->change(&f->w);
}

static int
secret_event(struct field *f, struct kev *e)
{
	char *p;

	if (e->type == KCMD) {
		if (e->cmd == KPASTE)
			k_paste(secret_paste, f);
		return 1;
	}
	if (e->type != KKEY)
		return e->type == KDOWN || e->type == KMOVE;
	switch (e->sym) {
	case XKB_KEY_Return:
	case XKB_KEY_KP_Enter:
		if (f->enter)
			f->enter(&f->w);
		return 1;
	case XKB_KEY_Escape:
		explicit_bzero(f->text, SECMAX);
		break;
	case XKB_KEY_BackSpace:
		if (e->mods & (KSUPER | KCTRL | KALT))
			explicit_bzero(f->text, SECMAX);
		else if (*f->text) {
			p = g_utf8_prev_char(f->text + strlen(f->text));
			explicit_bzero(p, strlen(p));
		}
		break;
	default:
		if (e->text[0] == 0 || e->mods & (KSUPER | KCTRL))
			return 0;
		secret_add(f, e->text);
	}
	show(f);
	if (f->change)
		f->change(&f->w);
	return 1;
}

static int
field_event(struct kw *w, struct kev *e)
{
	struct field *f = (struct field *)w;

	if (f->kind == SECRET && e->type != KFOCUS && e->type != KBLUR)
		return secret_event(f, e);
	switch (e->type) {
	case KFOCUS:
		if (f->t == NULL)
			f->t = k_timer(550, blink, f);
		if (f->kind == PLAIN && seat.down != w)
			command(f, KSELALL);
		show(f);
		return 1;
	case KBLUR:
		k_untimer(f->t);
		f->t = NULL;
		k_dirty(w);
		if (f->blur && w->win->focus != w)
			f->blur(w);
		return 1;
	case KDOWN:
		if (e->button == 2) {
			k_focus(w);
			f->cur = f->mark = indexof(f, e->x);
			k_pasteselected(paste, f);
		}
		if (e->button != 1)
			return 1;
		if (f->kind == SEARCH && f->text[0] && e->x > w->w - 24) {
			replace(f, 0, strlen(f->text), "", 0);
			return 1;
		}
		f->cur = indexof(f, e->x);
		if (!(e->mods & KSHIFT))
			f->mark = f->cur;
		if (e->clicks == 2) {
			f->mark = move(f, -1, 1);
			f->cur = move(f, 1, 1);
		} else if (e->clicks > 2) {
			f->mark = 0;
			f->cur = strlen(f->text);
		}
		f->typing = 0;
		show(f);
		return 1;
	case KMOVE:
		if (seat.down == w && e->clicks < 2) {
			f->cur = indexof(f, e->x);
			show(f);
		}
		return 1;
	case KUP:
		picked(f);
		return 1;
	case KCMD:
		if (command(f, e->cmd) == 0)
			return 0;
		if (e->cmd == KSELALL)
			picked(f);
		return 1;
	case KKEY:
		return key(f, e);
	}
	return 0;
}

static void
field_free(struct kw *w)
{
	struct field *f = (struct field *)w;

	k_untimer(f->t);
	clear(&f->undo);
	clear(&f->redo);
	if (f->kind == SECRET)
		explicit_bzero(f->text, SECMAX);
	free(f->text);
	free(f->hint);
}

static struct field *
field(int kind, const char *hint, void (*change)(struct kw *), void (*enter)(struct kw *), void *u)
{
	struct field *f = k_new(sizeof *f);

	f->kind = kind;
	f->text = xstrdup("");
	f->hint = xstrdup(hint);
	f->change = change;
	f->enter = enter;
	f->w.u = u;
	f->w.canfocus = 1;
	f->w.cursor = KIBEAM;
	f->w.minw = 160;
	f->w.minh = kind == BARE ? 20 : look.fieldh;
	f->w.draw = field_draw;
	f->w.event = field_event;
	f->w.free = field_free;
	return f;
}

struct kw *
k_field(const char *hint, void (*change)(struct kw *), void (*enter)(struct kw *), void *u)
{
	return &field(PLAIN, hint, change, enter, u)->w;
}

struct kw *
k_search(const char *hint, void (*change)(struct kw *), void *u)
{
	return &field(SEARCH, hint, change, NULL, u)->w;
}

/* A new, empty field becomes one for a password. */
void
k_field_secret(struct kw *w)
{
	struct field *f = (struct field *)w;

	f->kind = SECRET;
	free(f->text);
	f->text = xmalloc(SECMAX);
	memset(f->text, 0, SECMAX);
}

/* the list's, for a name edited in place */
struct kw *
field_new(void (*enter)(struct kw *), void (*blur)(struct kw *), void *u)
{
	struct field *f = field(BARE, NULL, NULL, enter, u);

	f->blur = blur;
	return &f->w;
}

const char *k_field_text(struct kw *w) { return ((struct field *)w)->text; }

void
k_field_set(struct kw *w, const char *s)
{
	struct field *f = (struct field *)w;

	if (f->kind == SECRET) {
		explicit_bzero(f->text, SECMAX);
		secret_add(f, s);
		return;
	}
	free(f->text);
	f->text = g_utf8_make_valid(s, -1);
	f->cur = f->mark = strlen(f->text);
	f->off = 0;
	clear(&f->undo);
	clear(&f->redo);
	show(f);
}

void
k_field_select(struct kw *w, int from, int to)
{
	struct field *f = (struct field *)w;
	int n = strlen(f->text);

	f->mark = CLAMP(from, 0, n);
	f->cur = to < 0 ? n : MIN(to, n);
	show(f);
}
