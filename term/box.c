/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * Lines and blocks, U+2500 to U+259F, that meet those of the next cell.
 */

#include "barrel.h"

static const char lines[] =	/* left right up down for each from U+2500; 1 light 2 heavy 3 double */
	"1100220000110022110022000011002211002200001100220101020101020202"
	"1001200110022002011002100120022010102010102020200111021101210112"
	"0122022102120222101120111021101210222021201220221101210112012201"
	"1102210212022202111021101210221011202120122022201111211112112211"
	"1121111211222121122121121212222122122122122222221100220000110022"
	"3300003303010103030330011003300303100130033030101030303003110133"
	"0333301110333033330111033303331011303330331111333333010110011010"
	"0110000000000000100000100100000120000020020000021200001221000021";

static void
rect(cairo_t *cr, int x, int y, int w, int h)
{
	cairo_rectangle(cr, x, y, w, h);
	cairo_fill(cr);
}

/*
 * One arm, from s beyond the middle line to the edge of the cell, off beside
 * the middle and t thick.  dir: left right up down.
 */
static void
arm(cairo_t *cr, int dir, int s, int off, int t, int lt, int x, int y, int cw, int ch)
{
	int mx = x + (cw - lt) / 2, my = y + (ch - lt) / 2, o = off - (t - lt) / 2;

	switch (dir) {
	case 0:	rect(cr, x, my + o, mx + lt - s - x, t); break;
	case 1:	rect(cr, mx + s, my + o, x + cw - mx - s, t); break;
	case 2:	rect(cr, mx + o, y, t, my + lt - s - y); break;
	case 3:	rect(cr, mx + o, my + s, t, y + ch - my - s); break;
	}
}

static void
dashes(cairo_t *cr, int n, int across, int t, int x, int y, int cw, int ch)
{
	int i, a, b, len = across ? cw : ch, gap = MAX(len / n / 3, 1);

	for (i = 0; i < n; i++) {
		a = i * len / n;
		b = (i + 1) * len / n - gap;
		if (across)
			rect(cr, x + a, y + (ch - t) / 2, MAX(b - a, 1), t);
		else
			rect(cr, x + (cw - t) / 2, y + a, t, MAX(b - a, 1));
	}
}

static void
arc(cairo_t *cr, int i, int lt, int x, int y, int cw, int ch)
{
	double mx = x + (cw - lt) / 2 + lt / 2.0, my = y + (ch - lt) / 2 + lt / 2.0, r = MIN(cw, ch) / 2.0;
	int right = i == 0 || i == 3, down = i < 2;
	double ex = right ? x + cw : x, ey = down ? y + ch : y, sx = right ? 1 : -1, sy = down ? 1 : -1;

	cairo_set_line_width(cr, lt);
	cairo_move_to(cr, mx, ey);
	cairo_line_to(cr, mx, my + sy * r);
	cairo_curve_to(cr, mx, my + sy * r * 0.45, mx + sx * r * 0.45, my, mx + sx * r, my);
	cairo_line_to(cr, ex, my);
	cairo_stroke(cr);
}

static void
block(cairo_t *cr, int i, int x, int y, int cw, int ch)
{
	static const uint8_t quad[] = { 4, 8, 1, 13, 9, 7, 11, 2, 6, 14 };	/* 1 2 over 4 8 */
	cairo_pattern_t *p;
	double r, g, b, a;
	int h, w = cw / 2;

	if (i == 0)
		rect(cr, x, y, cw, ch / 2);
	else if (i <= 8) {
		h = (ch * i + 4) / 8;
		rect(cr, x, y + ch - h, cw, h);
	} else if (i < 16)
		rect(cr, x, y, MAX((cw * (16 - i) + 4) / 8, 1), ch);
	else if (i == 16)
		rect(cr, x + w, y, cw - w, ch);
	else if (i <= 19) {
		p = cairo_get_source(cr);
		cairo_pattern_get_rgba(p, &r, &g, &b, &a);
		cairo_set_source_rgba(cr, r, g, b, (i - 16) / 4.0);
		rect(cr, x, y, cw, ch);
	} else if (i == 20)
		rect(cr, x, y, cw, MAX(ch / 8, 1));
	else if (i == 21)
		rect(cr, x + cw - MAX(cw / 8, 1), y, MAX(cw / 8, 1), ch);
	else {
		i = quad[i - 22];
		h = ch / 2;
		if (i & 1)
			rect(cr, x, y, w, h);
		if (i & 2)
			rect(cr, x + w, y, cw - w, h);
		if (i & 4)
			rect(cr, x, y + h, w, ch - h);
		if (i & 8)
			rect(cr, x + w, y + h, cw - w, ch - h);
	}
}

/* in the colour that is set, on whole pixels; the source may be another one after it */
void
box(cairo_t *cr, uint32_t u, int x, int y, int cw, int ch)
{
	int lt = MAX(ch / 14, 1), i = u - 0x2500, dir, off, a, b, back, s;
	const char *l;

	if (i >= 0x80) {
		block(cr, i - 0x80, x, y, cw, ch);
		return;
	}
	if ((i >= 4 && i < 12) || (i >= 0x4c && i < 0x50)) {
		dashes(cr, i >= 0x4c ? 2 : i < 8 ? 3 : 4, !(i & 2), i & 1 ? 3 * lt : lt, x, y, cw, ch);
		return;
	}
	if (i >= 0x6d && i <= 0x70) {
		arc(cr, i - 0x6d, lt, x, y, cw, ch);
		return;
	}
	if (i >= 0x71 && i <= 0x73) {
		cairo_set_line_width(cr, lt);
		if (i != 0x72) {
			cairo_move_to(cr, x + cw, y);
			cairo_line_to(cr, x, y + ch);
		}
		if (i != 0x71) {
			cairo_move_to(cr, x, y);
			cairo_line_to(cr, x + cw, y + ch);
		}
		cairo_stroke(cr);
		return;
	}
	l = lines + 4 * i;
	for (dir = 0; dir < 4; dir++) {
		a = l[dir < 2 ? 2 : 0] - '0';	/* the arms across, before and after the middle */
		b = l[dir < 2 ? 3 : 1] - '0';
		back = l[dir ^ 1] != '0';
		switch (l[dir]) {
		case '1':
		case '2':
			if (a == 3 || b == 3)
				s = back ? 0 : a == b ? lt : -lt;
			else
				s = a == 2 || b == 2 ? -lt : 0;
			arm(cr, dir, s, 0, l[dir] == '2' ? 3 * lt : lt, lt, x, y, cw, ch);
			break;
		case '3':
			for (off = -lt; off <= lt; off += 2 * lt) {
				s = (off < 0 ? a : b) == 3 ? lt : (off < 0 ? a : b) ? 0 : (off < 0 ? b : a) == 3 ? -lt : 0;
				arm(cr, dir, s, off, lt, lt, x, y, cw, ch);
			}
			break;
		}
	}
}
