/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "impl.h"

#define HEAD 26

struct list {
	struct kw w;
	const struct klist *o;
	int	view, icon, n, cur, anchor;
	int	sortcol, down;
	int	drop;			/* row under a drag, -1: all, -2: none */
	int	press, slow, moved;	/* row the button went down on; it was selected alone */
	double	px, py;
	int	band, bx, by;		/* rubber band, from px py to bx by */
	unsigned char *sel, *old;
	struct kw *edit;
	int	editrow;
	struct ktimer *t;
	char	typed[64];
	uint32_t typedat;
};

static const struct kcol onecol[] = { { "", 0, 0 }, { 0 } };

static int
rowh(struct list *l)
{
	return l->view == KSIDEBAR ? 28 : l->view == KGRID ? l->icon + 48 : 24;
}

static int
across(struct list *l)
{
	return l->view == KGRID ? MAX((l->w.w - 16) / MAX(l->icon + 46, 104), 1) : 1;
}

static int
head(struct list *l)
{
	return l->view == KLIST && l->o->cols && l->o->cols[0].title && l->o->cols[0].title[0] ? HEAD :
	    l->view == KSIDEBAR ? 6 : l->view == KGRID ? 10 : 4;
}

static struct box
rowbox(struct list *l, int i)
{
	int a = across(l), w = l->view == KGRID ? (l->w.w - 16) / a : l->w.w;
	int x = l->view == KGRID ? 8 + i % a * w : 0, y = head(l) + i / a * rowh(l);

	return (struct box){ x, y, x + w, y + rowh(l) };
}

static int
rowat(struct list *l, double x, double y)
{
	int i, a = across(l), vx, vy, vw, vh;
	struct box b;

	k_visible(&l->w, &vx, &vy, &vw, &vh);
	if (y < head(l) || (head(l) == HEAD && y < vy + HEAD))
		return -1;
	i = (int)(y - head(l)) / rowh(l) * a;
	if (l->view == KGRID) {
		b = rowbox(l, 0);
		if (x < 8 || (i += MIN((int)(x - 8) / (b.x1 - b.x0), a - 1)) >= l->n)
			return -1;
		b = rowbox(l, i);
		if (x < (b.x0 + b.x1 - l->icon) / 2 - 12 || x > (b.x0 + b.x1 + l->icon) / 2 + 12 || y > b.y1 - 6)
			return -1;
	}
	return i < l->n ? i : -1;
}

static int
get(struct list *l, int row, int col, struct kcell *c)
{
	*c = (struct kcell){0};
	l->o->cell(&l->w, row, col, c);
	return !c->head;
}

/* drawing */

static void
draw_image(cairo_t *cr, struct kcell *c, int x, int y, int size)
{
	double k;
	int w, h;

	if (c->image == NULL) {
		if (c->icon)
			k_icon(cr, c->icon, x, y, size);
		return;
	}
	w = cairo_image_surface_get_width(c->image);
	h = cairo_image_surface_get_height(c->image);
	k = (double)size / MAX(w, h);
	cairo_save(cr);
	cairo_translate(cr, x + (size - w * k) / 2, y + (size - h * k) / 2);
	cairo_scale(cr, k, k);
	cairo_set_source_surface(cr, c->image, 0, 0);
	cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
	cairo_paint(cr);
	cairo_restore(cr);
}

static void
draw_grid(struct list *l, cairo_t *cr, int i, struct box b)
{
	struct kcell c;
	PangoLayout *p;
	PangoRectangle r;
	int w = b.x1 - b.x0, mid = (b.x0 + b.x1) / 2, on = l->sel[i];

	get(l, i, 0, &c);
	if (on || l->drop == i) {
		cairo_set_source_rgba(cr, 0, 0, 0.05, l->drop == i ? 0.16 : 0.08);
		k_rrect(cr, mid - l->icon / 2 - 5, b.y0, l->icon + 10, l->icon + 8, 7);
		cairo_fill(cr);
	}
	draw_image(cr, &c, mid - l->icon / 2, b.y0 + 4, l->icon);
	if (l->edit && l->editrow == i)
		return;
	p = k_layout(KCENTER | KWRAP);
	pango_layout_set_width(p, (w - 14) * PANGO_SCALE);
	pango_layout_set_height(p, -2);
	pango_layout_set_ellipsize(p, PANGO_ELLIPSIZE_MIDDLE);
	pango_layout_set_text(p, c.text, -1);
	pango_layout_get_pixel_extents(p, NULL, &r);
	if (on) {
		k_color(cr, l->w.focus ? KC_SEL : KC_SELOFF);
		k_rrect(cr, b.x0 + 7 + r.x - 6, b.y0 + l->icon + 11, r.width + 12, r.height + 1, 5);
		cairo_fill(cr);
	}
	k_color(cr, on && l->w.focus ? KC_SELTEXT : c.dim ? KC_DIM : KC_TEXT);
	cairo_move_to(cr, b.x0 + 7, b.y0 + l->icon + 11);
	pango_cairo_show_layout(cr, p);
	g_object_unref(p);
}

static int
colw(struct list *l, const struct kcol *cols, int j)
{
	int i, left = l->w.w - 20, nfree = 0;

	for (i = 0; cols[i].title; i++) {
		left -= cols[i].width;
		nfree += cols[i].width == 0;
	}
	return cols[j].width ? cols[j].width : MAX(left / MAX(nfree, 1), 60);
}

static void
draw_row(struct list *l, cairo_t *cr, int i, struct box b)
{
	const struct kcol *cols = l->view == KLIST && l->o->cols ? l->o->cols : onecol;
	struct kcell c;
	int j, x = 10, w, tx, on = l->sel[i], h = b.y1 - b.y0, side = l->view == KSIDEBAR;

	if (!side && i % 2 && head(l) == HEAD) {
		cairo_set_source_rgb(cr, 0.965, 0.967, 0.974);
		k_rrect(cr, 6, b.y0, l->w.w - 12, h, 5);
		cairo_fill(cr);
	}
	if (on || l->drop == i) {
		if (side || l->drop == i)
			cairo_set_source_rgba(cr, 0, 0, 0.05, l->drop == i ? 0.18 : 0.10);
		else
			k_color(cr, l->w.focus ? KC_SEL : KC_SELOFF);
		k_rrect(cr, side ? 8 : 6, b.y0, l->w.w - (side ? 16 : 12), h, side ? 6 : 5);
		cairo_fill(cr);
	}
	for (j = 0; cols[j].title; j++, x += w) {
		w = colw(l, cols, j);
		get(l, i, j, &c);
		if (c.head) {
			k_text(cr, c.text, 16, b.y0 + 10, l->w.w - 30, KSMALL | KBOLD | KDIM);
			return;
		}
		tx = x + (side ? 7 : 4);
		if (c.icon || c.image) {
			if (side) {
				k_color(cr, KC_ACCENT);
				k_symbol(cr, c.icon, tx, b.y0 + (h - 16) / 2, 16);
			} else
				draw_image(cr, &c, tx, b.y0 + (h - 16) / 2, 16);
			tx += 23;
		}
		if (l->edit && l->editrow == i && j == 0)
			continue;
		k_color(cr, on && l->w.focus && !side ? KC_SELTEXT :
		    c.dim || cols[j].style & KDIM ? KC_DIM : KC_TEXT);
		k_text(cr, c.text, tx, b.y0 + (h - 17) / 2, x + w - tx - 8, cols[j].style & ~KDIM);
	}
}

static void
draw_head(struct list *l, cairo_t *cr, int y)
{
	const struct kcol *cols = l->o->cols;
	int j, x = 10, w, tw;

	cairo_set_source_rgba(cr, 1, 1, 1, 0.96);
	cairo_rectangle(cr, 0, y, l->w.w, HEAD);
	cairo_fill(cr);
	k_color(cr, KC_LINE);
	cairo_rectangle(cr, 0, y + HEAD - 1, l->w.w, 1);
	cairo_fill(cr);
	for (j = 0; cols[j].title; j++, x += w) {
		w = colw(l, cols, j);
		if (j) {
			k_color(cr, KC_LINE);
			cairo_rectangle(cr, x - 4, y + 6, 1, HEAD - 13);
			cairo_fill(cr);
		}
		k_color(cr, l->sortcol == j ? KC_TEXT : KC_DIM);
		tw = k_text(cr, cols[j].title, x + 4, y + 6, w - 22,
		    KSMALL | (l->sortcol == j ? KBOLD : KMEDIUM) | (cols[j].style & KRIGHT));
		if (l->sortcol == j)
			k_symbol(cr, l->down ? "down" : "up",
			    cols[j].style & KRIGHT ? x + w - 16 : x + 8 + MIN(tw, w - 22), y + 8, 10);
	}
}

static void
list_draw(struct kw *w, cairo_t *cr)
{
	struct list *l = (struct list *)w;
	double x0, y0, x1, y1;
	int i, a = across(l), vx, vy, vw, vh;

	k_color(cr, l->view == KSIDEBAR ? KC_SIDE : KC_BASE);
	cairo_paint(cr);
	cairo_clip_extents(cr, &x0, &y0, &x1, &y1);
	i = MAX((int)(y0 - head(l)) / rowh(l), 0) * a;
	for (; i < l->n && rowbox(l, i).y0 < y1; i++)
		if (l->view == KGRID)
			draw_grid(l, cr, i, rowbox(l, i));
		else
			draw_row(l, cr, i, rowbox(l, i));
	k_visible(w, &vx, &vy, &vw, &vh);
	if (head(l) == HEAD)
		draw_head(l, cr, vy);
	if (l->band) {
		x0 = MIN(l->px, l->bx);
		y0 = MIN(l->py, l->by);
		x1 = MAX(l->px, l->bx);
		y1 = MAX(l->py, l->by);
		cairo_rectangle(cr, x0 + 0.5, y0 + 0.5, x1 - x0, y1 - y0);
		cairo_set_source_rgba(cr, 0.23, 0.36, 1, 0.12);
		cairo_fill_preserve(cr);
		cairo_set_source_rgba(cr, 0.23, 0.36, 1, 0.5);
		cairo_set_line_width(cr, 1);
		cairo_stroke(cr);
	}
	if (l->drop == -1) {
		cairo_set_source_rgba(cr, 0.23, 0.36, 1, 0.7);
		cairo_set_line_width(cr, 3);
		cairo_rectangle(cr, vx + 1.5, vy + 1.5, vw - 3, vh - 3);
		cairo_stroke(cr);
	}
}

/* selection */

static void
changed(struct list *l)
{
	k_dirty(&l->w);
	if (l->o->select)
		l->o->select(&l->w);
}

static void
only(struct list *l, int row)
{
	memset(l->sel, 0, l->n);
	if (row >= 0)
		l->sel[row] = 1;
	l->cur = l->anchor = row;
	changed(l);
}

static void
upto(struct list *l, int row)
{
	int i, a = l->anchor < 0 ? row : l->anchor;

	memset(l->sel, 0, l->n);
	for (i = MIN(a, row); i <= MAX(a, row); i++)
		l->sel[i] = 1;
	l->anchor = a;
	l->cur = row;
	changed(l);
}

static void
reveal(struct list *l, int i)
{
	struct box b = rowbox(l, i);
	int pad = head(l);

	k_reveal(&l->w, 0, b.y0 - pad, 1, b.y1 - b.y0 + pad);
}

int
k_list_next(struct kw *w, int row)
{
	struct list *l = (struct list *)w;

	for (row++; row < l->n; row++)
		if (l->sel[row])
			return row;
	return -1;
}

int
k_list_isset(struct kw *w, int row)
{
	struct list *l = (struct list *)w;

	return row >= 0 && row < l->n && l->sel[row];
}

void
k_list_set(struct kw *w, int row, int on)
{
	struct list *l = (struct list *)w;

	if (row < 0)
		memset(l->sel, !!on, l->n);
	else if (row < l->n) {
		l->sel[row] = !!on;
		l->cur = l->anchor = row;
	}
	changed(l);
}

void
k_list_go(struct kw *w, int row)
{
	struct list *l = (struct list *)w;

	if (row >= l->n)
		return;
	only(l, row);
	if (row >= 0)
		reveal(l, row);
}

static int
alone(struct list *l)
{
	return k_list_next(&l->w, k_list_next(&l->w, -1)) < 0;
}

/* rename in place */

static void
edit_place(struct list *l)
{
	struct box b = rowbox(l, l->editrow);

	if (l->view == KGRID)
		place(l->edit, l->w.x + b.x0 + 4, l->w.y + b.y0 + l->icon + 9, b.x1 - b.x0 - 8, 22);
	else
		place(l->edit, l->w.x + 34, l->w.y + b.y0 + 1,
		    MIN(colw(l, l->o->cols ? l->o->cols : onecol, 0) - 36, 320), rowh(l) - 2);
}

static void
edit_end(struct list *l, int keep)
{
	struct kw *e = l->edit;
	char *s;

	if (e == NULL)
		return;
	l->edit = NULL;
	s = xstrdup(k_field_text(e));
	k_remove(e);
	k_dirty(&l->w);
	if (keep && s[0])
		l->o->rename(&l->w, l->editrow, s);
	free(s);
}

static void
edit_enter(struct kw *w)
{
	struct list *l = w->u;

	edit_end(l, 1);
	k_focus(&l->w);
}

static void edit_blur(struct kw *w) { edit_end(w->u, 1); }

void
k_list_edit(struct kw *w, int row)
{
	struct list *l = (struct list *)w;
	struct kcell c;
	char *dot;

	if (l->o->rename == NULL || row < 0 || row >= l->n || !get(l, row, 0, &c))
		return;
	edit_end(l, 1);
	reveal(l, row);
	l->editrow = row;
	l->edit = field_new(edit_enter, edit_blur, l);
	k_add(w, l->edit, 0);
	edit_place(l);
	k_focus(l->edit);
	k_field_set(l->edit, c.text);
	dot = strrchr(c.text, '.');
	k_field_select(l->edit, 0, dot && dot != c.text ? (int)(dot - c.text) : -1);
	k_dirty(w);
}

static int
edit_later(void *u)
{
	struct list *l = u;

	l->t = NULL;
	k_list_edit(&l->w, l->cur);
	return 0;
}

static void
unlater(struct list *l)
{
	k_untimer(l->t);
	l->t = NULL;
}

/* events */

static void
band(struct list *l, int x, int y)
{
	int i, x0 = MIN(l->px, x), x1 = MAX(l->px, x), y0 = MIN(l->py, y), y1 = MAX(l->py, y);
	struct box b;

	l->bx = x;
	l->by = y;
	for (i = 0; i < l->n; i++) {
		b = rowbox(l, i);
		if (l->view == KGRID) {
			b.x0 += 20;
			b.x1 -= 20;
			b.y1 -= 14;
		}
		l->sel[i] = l->old[i] ^ (b.x0 < x1 && b.x1 > x0 && b.y0 < y1 && b.y1 > y0);
	}
	changed(l);
	k_reveal(&l->w, 0, y - 8, 1, 16);
}

static int
press(struct list *l, struct kev *e)
{
	struct kcell c;
	int row = rowat(l, e->x, e->y), vx, vy, vw, vh, x, j;

	unlater(l);
	k_visible(&l->w, &vx, &vy, &vw, &vh);
	l->press = -2;
	if (head(l) == HEAD && e->y < vy + HEAD) {
		for (j = 0, x = 10; l->o->sort && l->o->cols[j].title; j++) {
			x += colw(l, l->o->cols, j);
			if (e->x < x) {
				l->o->sort(&l->w, j);
				break;
			}
		}
		return 1;
	}
	if (row >= 0 && !get(l, row, 0, &c))
		return 1;
	l->px = e->x;
	l->py = e->y;
	l->moved = l->slow = 0;
	if (e->button == 3) {
		if (row < 0 || !l->sel[row])
			only(l, row);
		if (l->o->menu)
			l->o->menu(&l->w, row, e->x, e->y);
		return 1;
	}
	if (e->button != 1)
		return 0;
	l->press = row;
	if (row < 0) {
		if (!(e->mods & (KSHIFT | KSUPER)) && l->view != KSIDEBAR)
			only(l, -1);
		memcpy(l->old, l->sel, l->n);
		return 1;
	}
	if (e->mods & KSUPER) {
		l->sel[row] = !l->sel[row];
		l->cur = l->anchor = row;
		l->press = -2;
		changed(l);
	} else if (e->mods & KSHIFT)
		upto(l, row);
	else if (!l->sel[row])
		only(l, row);
	else
		l->slow = e->clicks == 1 && alone(l);
	if (e->clicks == 2 && l->o->open && !(e->mods & (KSHIFT | KSUPER))) {
		l->press = -2;
		l->o->open(&l->w, row);
	}
	return 1;
}

static void
motion(struct list *l, struct kev *e)
{
	char **paths;
	struct kcell c;

	if (seat.down != &l->w || l->press == -2)
		return;
	if (!l->moved && (e->x - l->px) * (e->x - l->px) + (e->y - l->py) * (e->y - l->py) < 25)
		return;
	if (l->press < 0) {
		if (l->view != KSIDEBAR) {
			l->moved = l->band = 1;
			band(l, e->x, e->y);
		}
		return;
	}
	if (l->moved)
		return;
	l->moved = 1;
	if (l->o->drag == NULL || (paths = l->o->drag(&l->w)) == NULL)
		return;
	get(l, l->press, 0, &c);
	k_drag(&l->w, paths, c.icon);
	k_freepaths(paths);
}

static void
type(struct list *l, struct kev *e)
{
	struct kcell c;
	uint32_t now = k_now();
	int i;

	if (now - l->typedat > 800)
		l->typed[0] = 0;
	l->typedat = now;
	strlcat(l->typed, e->text, sizeof l->typed);
	for (i = 0; i < l->n; i++)
		if (get(l, i, 0, &c) && strncasecmp(c.text, l->typed, strlen(l->typed)) == 0) {
			k_list_go(&l->w, i);
			return;
		}
}

static int
key(struct list *l, struct kev *e)
{
	struct kcell c;
	int a = across(l), step, to, vx, vy, vw, vh;

	if (l->edit) {
		if (e->sym != XKB_KEY_Escape)
			return 0;
		edit_end(l, 0);
		k_focus(&l->w);
		return 1;
	}
	if (l->o->key && l->o->key(&l->w, e))
		return 1;
	k_visible(&l->w, &vx, &vy, &vw, &vh);
	switch (e->sym) {
	case XKB_KEY_Up:	step = -a; break;
	case XKB_KEY_Down:	step = a; break;
	case XKB_KEY_Left:	step = -1; break;
	case XKB_KEY_Right:	step = 1; break;
	case XKB_KEY_Home:	step = -l->n; break;
	case XKB_KEY_End:	step = l->n; break;
	case XKB_KEY_Prior:	step = -MAX(vh / rowh(l), 1) * a; break;
	case XKB_KEY_Next:	step = MAX(vh / rowh(l), 1) * a; break;
	case XKB_KEY_Return:
		if (l->cur < 0 || !l->sel[l->cur])
			return 0;
		if (l->o->rename)
			k_list_edit(&l->w, l->cur);
		else if (l->o->open)
			l->o->open(&l->w, l->cur);
		return 1;
	default:
		if (e->text[0] == 0 || (e->text[0] == ' ' && (l->typed[0] == 0 || k_now() - l->typedat > 800)))
			return 0;
		type(l, e);
		return 1;
	}
	if (e->mods & (KSUPER | KCTRL | KALT) || l->n == 0)
		return 0;
	if (a == 1 && abs(step) == 1 && (e->sym == XKB_KEY_Left || e->sym == XKB_KEY_Right))
		return 0;
	if (l->cur < 0)
		to = step > 0 ? 0 : l->n - 1;
	else if ((to = l->cur + step) < 0 || to >= l->n)
		to = abs(step) == a && a > 1 ? l->cur : CLAMP(to, 0, l->n - 1);
	while (to > 0 && to < l->n - 1 && !get(l, to, 0, &c))
		to += step > 0 ? 1 : -1;
	if (!get(l, to, 0, &c))
		return 1;
	if (e->mods & KSHIFT)
		upto(l, to);
	else
		only(l, to);
	reveal(l, to);
	return 1;
}

static int
list_event(struct kw *w, struct kev *e)
{
	struct list *l = (struct list *)w;
	int row, ok, move = e->move;

	switch (e->type) {
	case KDOWN:
		return press(l, e);
	case KMOVE:
		motion(l, e);
		return 1;
	case KUP:
		if (l->band) {
			l->band = 0;
			k_dirty(w);
		} else if (!l->moved && l->press >= 0 && l->press < l->n && !e->mods && e->button == 1 &&
		    l->sel[l->press]) {
			if (!alone(l))
				only(l, l->press);
			else if (l->slow && l->o->rename)
				l->t = k_timer(550, edit_later, l);
		}
		l->press = -2;
		return 1;
	case KKEY:
		unlater(l);
		return key(l, e);
	case KFOCUS:
	case KBLUR:
		k_dirty(w);
		return 1;
	case KCMD:
		if (e->cmd != KSELALL)
			return 0;
		k_list_set(w, -1, 1);
		return 1;
	case KDRAGOVER:
	case KDROP:
		row = rowat(l, e->x, e->y);
		ok = l->o->drop && (l->o->drop(w, row, NULL, move) ||
		    (row >= 0 && l->o->drop(w, row = -1, NULL, move)));
		if (l->drop != (ok ? row : -2)) {
			l->drop = ok ? row : -2;
			k_dirty(w);
		}
		if (e->type == KDROP) {
			l->drop = -2;
			k_dirty(w);
			if (ok)
				l->o->drop(w, row, e->paths, move);
		}
		return ok;
	case KDRAGLEAVE:
		l->drop = -2;
		k_dirty(w);
		return 1;
	}
	return 0;
}

static void
list_layout(struct kw *w)
{
	struct list *l = (struct list *)w;
	int a = across(l);

	w->minh = head(l) + (l->n + a - 1) / a * rowh(l) + 6;
	if (l->edit)
		edit_place(l);
}

static void
list_free(struct kw *w)
{
	struct list *l = (struct list *)w;

	unlater(l);
	free(l->sel);
	free(l->old);
}

struct kw *
k_list(const struct klist *o, int view, void *u)
{
	struct list *l = k_new(sizeof *l);

	l->o = o;
	l->view = view;
	l->icon = 64;
	l->cur = l->anchor = l->sortcol = -1;
	l->drop = l->press = -2;
	l->sel = xmalloc(1);
	l->old = xmalloc(1);
	l->w.u = u;
	l->w.canfocus = 1;
	l->w.draw = list_draw;
	l->w.event = list_event;
	l->w.layout = list_layout;
	l->w.free = list_free;
	return &l->w;
}

void
k_list_rows(struct kw *w, int n)
{
	struct list *l = (struct list *)w;

	edit_end(l, 0);
	unlater(l);
	free(l->sel);
	free(l->old);
	l->sel = xmalloc(n + 1);
	l->old = xmalloc(n + 1);
	l->n = n;
	l->cur = l->anchor = -1;
	l->press = l->drop = -2;
	l->band = 0;
	list_layout(w);
	k_relayout(w);
	k_dirty(w);
}

void
k_list_view(struct kw *w, int view, int icon)
{
	struct list *l = (struct list *)w;

	edit_end(l, 1);
	l->view = view;
	l->icon = icon;
	list_layout(w);
	k_relayout(w);
	k_dirty(w);
	if (l->cur >= 0)
		reveal(l, l->cur);
}

void
k_list_sorted(struct kw *w, int col, int down)
{
	struct list *l = (struct list *)w;

	l->sortcol = col;
	l->down = down;
	k_dirty(w);
}
