/* See LICENSE for license details. */
/* st.c of st, one struct for each terminal, with a scrollback; what x.c did is in view.c */
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <libutil.h>
#include <limits.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>
#include <glib.h>

#include "st.h"

#define UTF_INVALID   0xFFFD

/* what config.h has in st */
static const char vtiden[] = "\033[?6c";
static const wchar_t worddelimiters[] = L" `'\"()[]{}<>|;,│";
static const char termname[] = "st-256color";
static const uint tabspaces = 8;

/* the terminal being worked on: each function in st.h sets it */
static Term *cur;
#define term		(*cur)
#define sel		(cur->sel)
#define csiescseq	(cur->csi)
#define strescseq	(cur->str)

/* macros */
#define IS_SET(flag)		((term.mode & (flag)) != 0)
#define ISCONTROLC0(c)		(BETWEEN(c, 0, 0x1f) || (c) == 0x7f)
#define ISCONTROLC1(c)		(BETWEEN(c, 0x80, 0x9f))
#define ISCONTROL(c)		(ISCONTROLC0(c) || ISCONTROLC1(c))
#define ISDELIM(u)		(u && wcschr(worddelimiters, u))
#define TLINE(y)		TLINEOF(cur, y)
#define CELL(y, x)		TCELL(TLINE(y), x)
#define TFIRST			(IS_SET(MODE_ALTSCREEN) ? 0 : -term.histn)

enum cursor_movement {
	CURSOR_SAVE,
	CURSOR_LOAD
};

enum cursor_state {
	CURSOR_DEFAULT  = 0,
	CURSOR_WRAPNEXT = 1,
	CURSOR_ORIGIN   = 2
};

enum charset {
	CS_GRAPHIC0,
	CS_GRAPHIC1,
	CS_UK,
	CS_USA,
	CS_MULTI,
	CS_GER,
	CS_FIN
};

enum escape_state {
	ESC_START      = 1,
	ESC_CSI        = 2,
	ESC_STR        = 4,  /* DCS, OSC, PM, APC */
	ESC_ALTCHARSET = 8,
	ESC_STR_END    = 16, /* a final string was encountered */
	ESC_TEST       = 32, /* Enter in test mode */
	ESC_UTF8       = 64,
};

static void csihandle(void);
static void csiparse(void);
static void csireset(void);
static void osc_color_response(int, int);
static int eschandle(uchar);
static void strhandle(void);
static void strparse(void);
static void strreset(void);

static void tclearregion(int, int, int, int);
static void tcursor(int);
static void tdeletechar(int);
static void tdeleteline(int);
static void tinsertblank(int);
static void tinsertblankline(int);
static void tmoveto(int, int);
static void tmoveato(int, int);
static void tnewline(int);
static void tputtab(int);
static void tputc(Rune);
static void treset(void);
static void tscrollup(int, int, int);
static void tscrolldown(int, int);
static void tsetattr(const int *, int);
static void tsetchar(Rune, const Glyph *, int, int);
static void tsetdirt(int, int);
static void tsetscroll(int, int);
static void tswapscreen(void);
static void tsetmode(int, int, const int *, int);
static void tfulldirt(void);
static void tcontrolcode(uchar );
static void tdectest(char );
static void tdefutf8(char);
static int32_t tdefcolor(const int *, int *, int);
static void tdeftran(char);
static void tstrsequence(uchar);
static void tsettitle(const char *);
static int tsetcolor(int, const char *);

static void selnormalize(void);
static void selscroll(int, int);
static void selsnap(int *, int *, int);

static Rune utf8decodebyte(char, size_t *);
static char utf8encodebyte(Rune, size_t);
static size_t utf8validate(Rune *, size_t);

static const uchar utfbyte[UTF_SIZ + 1] = {0x80,    0, 0xC0, 0xE0, 0xF0};
static const uchar utfmask[UTF_SIZ + 1] = {0xC0, 0x80, 0xE0, 0xF0, 0xF8};
static const Rune utfmin[UTF_SIZ + 1] = {       0,    0,  0x80,  0x800,  0x10000};
static const Rune utfmax[UTF_SIZ + 1] = {0x10FFFF, 0x7F, 0x7FF, 0xFFFF, 0x10FFFF};

static void *
xrealloc(void *p, size_t len)
{
	if ((p = realloc(p, len)) == NULL) {
		perror("realloc");
		exit(1);
	}

	return p;
}

const Glyph tblank = { ' ', 0, defaultfg, defaultbg };

#define USE(l, n)	(USED(l) = MAX(USED(l), (Rune)(n)))

static Line
newline(int col)
{
	Line l = xrealloc(NULL, (col + 1) * sizeof(Glyph));

	l++;
	USED(l) = ROOM(l) = col;
	return l;
}

/* what is in it, without the blank end */
static int
usedof(const Glyph *l)
{
	int n = USED(l);

	while (n > 0 && l[n-1].u == ' ' && l[n-1].mode == 0 && l[n-1].bg == defaultbg)
		n--;
	return n;
}

/* as long as what is in it, or n if that is more */
static Line
fitline(Line l, int n)
{
	int x, used = usedof(l);

	n = MAX(n, used);
	if (n != (int)ROOM(l))
		l = (Line)xrealloc(l - 1, (n + 1) * sizeof(Glyph)) + 1;
	for (x = used; x < n; x++)
		l[x] = tblank;
	USED(l) = used;
	ROOM(l) = n;
	return l;
}

/* one for the scrollback */
static Line
copyline(const Glyph *l)
{
	int used = usedof(l);
	Line c = newline(used);

	memcpy(c, l, used * sizeof(Glyph));
	return c;
}

static void
freeline(Line l)
{
	if (l)
		free(l - 1);
}

size_t
utf8decode(const char *c, Rune *u, size_t clen)
{
	size_t i, j, len, type;
	Rune udecoded;

	*u = UTF_INVALID;
	if (!clen)
		return 0;
	udecoded = utf8decodebyte(c[0], &len);
	if (!BETWEEN(len, 1, UTF_SIZ))
		return 1;
	for (i = 1, j = 1; i < clen && j < len; ++i, ++j) {
		udecoded = (udecoded << 6) | utf8decodebyte(c[i], &type);
		if (type != 0)
			return j;
	}
	if (j < len)
		return 0;
	*u = udecoded;
	utf8validate(u, len);

	return len;
}

Rune
utf8decodebyte(char c, size_t *i)
{
	for (*i = 0; *i < LEN(utfmask); ++(*i))
		if (((uchar)c & utfmask[*i]) == utfbyte[*i])
			return (uchar)c & ~utfmask[*i];

	return 0;
}

size_t
utf8encode(Rune u, char *c)
{
	size_t len, i;

	len = utf8validate(&u, 0);
	if (len > UTF_SIZ)
		return 0;

	for (i = len - 1; i != 0; --i) {
		c[i] = utf8encodebyte(u, 0);
		u >>= 6;
	}
	c[0] = utf8encodebyte(u, len);

	return len;
}

char
utf8encodebyte(Rune u, size_t i)
{
	return utfbyte[i] | (u & ~utfmask[i]);
}

size_t
utf8validate(Rune *u, size_t i)
{
	if (!BETWEEN(*u, utfmin[i], utfmax[i]) || BETWEEN(*u, 0xD800, 0xDFFF))
		*u = UTF_INVALID;
	for (i = 1; *u > utfmax[i]; ++i)
		;

	return i;
}

int
tlinelen(Term *t, int y)
{
	const Glyph *l = TLINEOF(t, y);
	int i = USED(l);

	if (i >= t->col && l[t->col - 1].mode & ATTR_WRAP)
		return t->col;

	while (i > 0 && l[i - 1].u == ' ')
		--i;

	return i;
}

void
selstart(Term *t, int col, int row, int snap)
{
	cur = t;
	selclear(cur);
	sel.mode = SEL_EMPTY;
	sel.type = SEL_REGULAR;
	sel.alt = IS_SET(MODE_ALTSCREEN);
	sel.snap = snap;
	sel.oe.x = sel.ob.x = col;
	sel.oe.y = sel.ob.y = row;
	selnormalize();

	if (sel.snap != 0)
		sel.mode = SEL_READY;
	tsetdirt(sel.nb.y, sel.ne.y);
}

void
selextend(Term *t, int col, int row, int type, int done)
{
	int oldey, oldex, oldsby, oldsey, oldtype;

	cur = t;
	if (sel.mode == SEL_IDLE)
		return;
	if (done && sel.mode == SEL_EMPTY) {
		selclear(cur);
		return;
	}

	oldey = sel.oe.y;
	oldex = sel.oe.x;
	oldsby = sel.nb.y;
	oldsey = sel.ne.y;
	oldtype = sel.type;

	sel.oe.x = col;
	sel.oe.y = row;
	selnormalize();
	sel.type = type;

	if (oldey != sel.oe.y || oldex != sel.oe.x || oldtype != sel.type || sel.mode == SEL_EMPTY)
		tsetdirt(MIN(sel.nb.y, oldsby), MAX(sel.ne.y, oldsey));

	sel.mode = done ? SEL_IDLE : SEL_READY;
}

void
selnormalize(void)
{
	int i;

	if (sel.type == SEL_REGULAR && sel.ob.y != sel.oe.y) {
		sel.nb.x = sel.ob.y < sel.oe.y ? sel.ob.x : sel.oe.x;
		sel.ne.x = sel.ob.y < sel.oe.y ? sel.oe.x : sel.ob.x;
	} else {
		sel.nb.x = MIN(sel.ob.x, sel.oe.x);
		sel.ne.x = MAX(sel.ob.x, sel.oe.x);
	}
	sel.nb.y = MIN(sel.ob.y, sel.oe.y);
	sel.ne.y = MAX(sel.ob.y, sel.oe.y);

	selsnap(&sel.nb.x, &sel.nb.y, -1);
	selsnap(&sel.ne.x, &sel.ne.y, +1);

	/* expand selection over line breaks */
	if (sel.type == SEL_RECTANGULAR)
		return;
	i = tlinelen(cur, sel.nb.y);
	if (i < sel.nb.x)
		sel.nb.x = i;
	if (tlinelen(cur, sel.ne.y) <= sel.ne.x)
		sel.ne.x = term.col - 1;
}

int
selected(Term *t, int x, int y)
{
	cur = t;
	if (sel.mode == SEL_EMPTY || sel.ob.x == -1 ||
			sel.alt != IS_SET(MODE_ALTSCREEN))
		return 0;

	if (sel.type == SEL_RECTANGULAR)
		return BETWEEN(y, sel.nb.y, sel.ne.y)
		    && BETWEEN(x, sel.nb.x, sel.ne.x);

	return BETWEEN(y, sel.nb.y, sel.ne.y)
	    && (y != sel.nb.y || x >= sel.nb.x)
	    && (y != sel.ne.y || x <= sel.ne.x);
}

void
selsnap(int *x, int *y, int direction)
{
	int newx, newy, xt, yt;
	int delim, prevdelim;
	const Glyph *gp, *prevgp;

	switch (sel.snap) {
	case SNAP_WORD:
		/*
		 * Snap around if the word wraps around at the end or
		 * beginning of a line.
		 */
		prevgp = CELL(*y, *x);
		prevdelim = ISDELIM(prevgp->u);
		for (;;) {
			newx = *x + direction;
			newy = *y;
			if (!BETWEEN(newx, 0, term.col - 1)) {
				newy += direction;
				newx = (newx + term.col) % term.col;
				if (!BETWEEN(newy, TFIRST, term.row - 1))
					break;

				if (direction > 0)
					yt = *y, xt = *x;
				else
					yt = newy, xt = newx;
				if (!(CELL(yt, xt)->mode & ATTR_WRAP))
					break;
			}

			if (newx >= tlinelen(cur, newy))
				break;

			gp = CELL(newy, newx);
			delim = ISDELIM(gp->u);
			if (!(gp->mode & ATTR_WDUMMY) && (delim != prevdelim
					|| (delim && gp->u != prevgp->u)))
				break;

			*x = newx;
			*y = newy;
			prevgp = gp;
			prevdelim = delim;
		}
		break;
	case SNAP_LINE:
		/*
		 * Snap around if the the previous line or the current one
		 * has set ATTR_WRAP at its end. Then the whole next or
		 * previous line will be selected.
		 */
		*x = (direction < 0) ? 0 : term.col - 1;
		if (direction < 0) {
			for (; *y > TFIRST; *y += direction) {
				if (!(CELL(*y-1, term.col-1)->mode
						& ATTR_WRAP)) {
					break;
				}
			}
		} else if (direction > 0) {
			for (; *y < term.row-1; *y += direction) {
				if (!(CELL(*y, term.col-1)->mode
						& ATTR_WRAP)) {
					break;
				}
			}
		}
		break;
	}
}

char *
getsel(Term *t)
{
	char *str, *ptr;
	int y, lastx, linelen, wraps;
	size_t bufsize;
	const Glyph *gp, *last;

	cur = t;
	if (sel.ob.x == -1 || sel.mode == SEL_EMPTY || sel.alt != IS_SET(MODE_ALTSCREEN))
		return NULL;

	bufsize = (size_t)(term.col+1) * (sel.ne.y-sel.nb.y+1) * UTF_SIZ + 1;
	ptr = str = xrealloc(NULL, bufsize);

	/* append every set & selected glyph to the selection */
	for (y = sel.nb.y; y <= sel.ne.y; y++) {
		if ((linelen = tlinelen(cur, y)) == 0) {
			*ptr++ = '\n';
			continue;
		}

		if (sel.type == SEL_RECTANGULAR) {
			gp = &TLINE(y)[sel.nb.x];
			lastx = sel.ne.x;
		} else {
			gp = &TLINE(y)[sel.nb.y == y ? sel.nb.x : 0];
			lastx = (sel.ne.y == y) ? sel.ne.x : term.col-1;
		}
		last = &TLINE(y)[MIN(lastx, linelen-1)];
		wraps = last->mode & ATTR_WRAP;	/* then a space at the end counts */
		while (!wraps && last >= gp && last->u == ' ')
			--last;

		for ( ; gp <= last; ++gp) {
			if (gp->mode & ATTR_WDUMMY)
				continue;

			ptr += utf8encode(gp->u, ptr);
		}

		/*
		 * Copy and pasting of line endings is inconsistent
		 * in the inconsistent terminal and GUI world.
		 * The best solution seems like to produce '\n' when
		 * something is copied from st and convert '\n' to
		 * '\r', when something to be pasted is received by
		 * st.
		 * FIXME: Fix the computer world.
		 */
		if ((y < sel.ne.y || lastx >= linelen) &&
		    (!wraps || sel.type == SEL_RECTANGULAR))
			*ptr++ = '\n';
	}
	*ptr = 0;
	return str;
}

void
selclear(Term *t)
{
	cur = t;
	if (sel.ob.x == -1)
		return;
	sel.mode = SEL_IDLE;
	sel.ob.x = -1;
	tsetdirt(sel.nb.y, sel.ne.y);
}

int
tattrset(Term *t, int attr)
{
	int i, j;

	cur = t;
	for (i = 0; i < term.row; i++) {
		for (j = 0; j < term.col; j++) {
			if (term.line[i][j].mode & attr)
				return 1;
		}
	}

	return 0;
}

void
tsetdirt(int top, int bot)
{
	int i;

	LIMIT(top, 0, term.row-1);
	LIMIT(bot, 0, term.row-1);

	for (i = top; i <= bot; i++)
		term.dirty[i] = 1;
}

void
tfulldirt(void)
{
	tsetdirt(0, term.row-1);
}

void
tcursor(int mode)
{
	int alt = IS_SET(MODE_ALTSCREEN);

	if (mode == CURSOR_SAVE) {
		term.saved[alt] = term.c;
	} else if (mode == CURSOR_LOAD) {
		term.c = term.saved[alt];
		tmoveto(term.c.x, term.c.y);
	}
}

void
treset(void)
{
	uint i;

	term.c = (TCursor){{
		.mode = ATTR_NULL,
		.fg = defaultfg,
		.bg = defaultbg
	}, .x = 0, .y = 0, .state = CURSOR_DEFAULT};

	memset(term.tabs, 0, term.col * sizeof(*term.tabs));
	for (i = tabspaces; i < term.col; i += tabspaces)
		term.tabs[i] = 1;
	term.top = 0;
	term.bot = term.row - 1;
	term.mode = MODE_WRAP|MODE_UTF8;
	memset(term.trantbl, CS_USA, sizeof(term.trantbl));
	term.charset = term.icharset = 0;
	term.win = 0;
	term.cursor = 0;
	memset(term.own, 0, sizeof(term.own));

	for (i = 0; i < 2; i++) {
		tmoveto(0, 0);
		tcursor(CURSOR_SAVE);
		tclearregion(0, 0, term.col-1, term.row-1);
		tswapscreen();
	}
}

Term *
tnew(int col, int row, const uint32_t *pal)
{
	Term *t = xrealloc(NULL, sizeof(*t));

	*t = (Term){ .c = { .attr = { .u = ' ', .fg = defaultfg, .bg = defaultbg } }, .cmdfd = -1, .pal = pal };
	t->hist = xrealloc(NULL, HISTSIZE * sizeof(Line));
	memset(t->hist, 0, HISTSIZE * sizeof(Line));
	cur = t;
	sel.ob.x = -1;
	tresize(t, col, row);
	treset();
	return t;
}

void
tfree(Term *t)
{
	int i;

	for (i = 0; i < t->row; i++) {
		freeline(t->line[i]);
		freeline(t->alt[i]);
	}
	for (i = 0; i < HISTSIZE; i++)
		freeline(t->hist[i]);
	free(t->line);
	free(t->alt);
	free(t->hist);
	free(t->dirty);
	free(t->tabs);
	free(t->str.buf);
	free(t->out);
	if (t->cmdfd != -1)
		close(t->cmdfd);	/* the shell gets its SIGHUP */
	free(t);
}

void
tswapscreen(void)
{
	Line *tmp = term.line;

	term.line = term.alt;
	term.alt = tmp;
	term.mode ^= MODE_ALTSCREEN;
	tfulldirt();
}

static void
blank(Line l)
{
	int x, n = term.c.attr.bg == defaultbg ? (int)USED(l) : term.col;
	Glyph g = { .u = ' ', .fg = defaultfg, .bg = term.c.attr.bg };

	for (x = 0; x < n; x++)
		l[x] = g;
	USED(l) = term.c.attr.bg == defaultbg ? 0 : term.col;
}

void
tscrolldown(int orig, int n)
{
	int i;
	Line temp;

	LIMIT(n, 0, term.bot-orig+1);

	selscroll(orig, n);
	tsetdirt(orig, term.bot);
	for (i = term.bot-n+1; i <= term.bot; i++)
		blank(term.line[i]);

	for (i = term.bot; i >= orig+n; i--) {
		temp = term.line[i];
		term.line[i] = term.line[i-n];
		term.line[i-n] = temp;
	}
}

void
tscrollup(int orig, int n, int copyhist)
{
	int i;
	Line temp;

	LIMIT(n, 0, term.bot-orig+1);

	if (copyhist && orig == 0 && !IS_SET(MODE_ALTSCREEN)) {
		for (i = 0; i < n; i++) {
			term.histi = (term.histi + 1) % HISTSIZE;
			freeline(term.hist[term.histi]);
			term.hist[term.histi] = copyline(term.line[i]);
		}
		term.histn = MIN(term.histn + n, HISTSIZE);
		term.pushed += n;
		selscroll(-term.histn, -n);
	} else
		selscroll(orig, -n);

	tsetdirt(orig, term.bot);
	for (i = orig; i < orig+n; i++)
		blank(term.line[i]);

	for (i = 0; i < n; i++) {
		temp = term.line[orig];
		memmove(term.line + orig, term.line + orig + 1, (term.bot - orig) * sizeof(Line));
		term.line[term.bot] = temp;
	}
}

/* the lines from top to term.bot move by n */
void
selscroll(int top, int n)
{
	int b, e;

	if (sel.ob.x == -1 || sel.alt != IS_SET(MODE_ALTSCREEN))
		return;

	b = BETWEEN(sel.nb.y, top, term.bot);
	e = BETWEEN(sel.ne.y, top, term.bot);
	if (b != e || (b && (sel.nb.y + n < top || sel.ne.y + n > term.bot))) {
		selclear(cur);
	} else if (b) {
		sel.ob.y += n;
		sel.oe.y += n;
		sel.nb.y += n;
		sel.ne.y += n;
	}
}

void
tnewline(int first_col)
{
	int y = term.c.y;

	if (y == term.bot) {
		tscrollup(term.top, 1, 1);
	} else {
		y++;
	}
	tmoveto(first_col ? 0 : term.c.x, y);
}

void
csiparse(void)
{
	char *p = csiescseq.buf, *np;
	long int v;
	int sep = ';'; /* colon or semi-colon, but not both */

	csiescseq.narg = 0;
	if (*p == '?') {
		csiescseq.priv = 1;
		p++;
	}

	csiescseq.buf[csiescseq.len] = '\0';
	while (p < csiescseq.buf+csiescseq.len) {
		np = NULL;
		v = strtol(p, &np, 10);
		if (np == p)
			v = 0;
		LIMIT(v, 0, 65535);	/* so that adding to it is safe */
		csiescseq.arg[csiescseq.narg++] = v;
		p = np;
		if (sep == ';' && *p == ':')
			sep = ':'; /* allow override to colon once */
		if (*p != sep || csiescseq.narg == ESC_ARG_SIZ)
			break;
		p++;
	}
	csiescseq.mode[0] = *p++;
	csiescseq.mode[1] = (p < csiescseq.buf+csiescseq.len) ? *p : '\0';
}

void
tmoveato(int x, int y)
{
	tmoveto(x, y + ((term.c.state & CURSOR_ORIGIN) ? term.top: 0));
}

void
tmoveto(int x, int y)
{
	int miny, maxy;

	if (term.c.state & CURSOR_ORIGIN) {
		miny = term.top;
		maxy = term.bot;
	} else {
		miny = 0;
		maxy = term.row - 1;
	}
	term.c.state &= ~CURSOR_WRAPNEXT;
	term.c.x = LIMIT(x, 0, term.col-1);
	term.c.y = LIMIT(y, miny, maxy);
}

void
tsetchar(Rune u, const Glyph *attr, int x, int y)
{
	static const char *vt100_0[62] = { /* 0x41 - 0x7e */
		"↑", "↓", "→", "←", "█", "▚", "☃", /* A - G */
		0, 0, 0, 0, 0, 0, 0, 0, /* H - O */
		0, 0, 0, 0, 0, 0, 0, 0, /* P - W */
		0, 0, 0, 0, 0, 0, 0, " ", /* X - _ */
		"◆", "▒", "␉", "␌", "␍", "␊", "°", "±", /* ` - g */
		"␤", "␋", "┘", "┐", "┌", "└", "┼", "⎺", /* h - o */
		"⎻", "─", "⎼", "⎽", "├", "┤", "┴", "┬", /* p - w */
		"│", "≤", "≥", "π", "≠", "£", "·", /* x - ~ */
	};

	/*
	 * The table is proudly stolen from rxvt.
	 */
	if (term.trantbl[term.charset] == CS_GRAPHIC0 &&
	   BETWEEN(u, 0x41, 0x7e) && vt100_0[u - 0x41])
		utf8decode(vt100_0[u - 0x41], &u, UTF_SIZ);

	if (term.line[y][x].mode & ATTR_WIDE) {
		if (x+1 < term.col) {
			term.line[y][x+1].u = ' ';
			term.line[y][x+1].mode &= ~ATTR_WDUMMY;
		}
	} else if (x > 0 && term.line[y][x].mode & ATTR_WDUMMY &&
	    term.line[y][x-1].mode & ATTR_WIDE) {
		term.line[y][x-1].u = ' ';
		term.line[y][x-1].mode &= ~ATTR_WIDE;
	}

	term.dirty[y] = 1;
	USE(term.line[y], x + 1);
	term.line[y][x] = *attr;
	term.line[y][x].u = u;
}

void
tclearregion(int x1, int y1, int x2, int y2)
{
	int x, y, temp;
	Glyph *gp;

	if (x1 > x2)
		temp = x1, x1 = x2, x2 = temp;
	if (y1 > y2)
		temp = y1, y1 = y2, y2 = temp;

	LIMIT(x1, 0, term.col-1);
	LIMIT(x2, 0, term.col-1);
	LIMIT(y1, 0, term.row-1);
	LIMIT(y2, 0, term.row-1);

	for (y = y1; y <= y2; y++) {
		term.dirty[y] = 1;
		if (term.c.attr.bg != defaultbg)
			USE(term.line[y], x2 + 1);
		for (x = x1; x <= x2; x++) {
			gp = &term.line[y][x];
			if (selected(cur, x, y))
				selclear(cur);
			gp->fg = defaultfg;
			gp->bg = term.c.attr.bg;
			gp->mode = 0;
			gp->u = ' ';
		}
	}
}

void
tdeletechar(int n)
{
	int dst, src, size;
	Glyph *line;

	LIMIT(n, 0, term.col - term.c.x);

	dst = term.c.x;
	src = term.c.x + n;
	size = term.col - src;
	line = term.line[term.c.y];

	USED(line) = term.col;
	memmove(&line[dst], &line[src], size * sizeof(Glyph));
	tclearregion(term.col-n, term.c.y, term.col-1, term.c.y);
}

void
tinsertblank(int n)
{
	int dst, src, size;
	Glyph *line;

	LIMIT(n, 0, term.col - term.c.x);

	dst = term.c.x + n;
	src = term.c.x;
	size = term.col - dst;
	line = term.line[term.c.y];

	USED(line) = term.col;
	memmove(&line[dst], &line[src], size * sizeof(Glyph));
	tclearregion(src, term.c.y, dst - 1, term.c.y);
}

void
tinsertblankline(int n)
{
	if (BETWEEN(term.c.y, term.top, term.bot))
		tscrolldown(term.c.y, n);
}

void
tdeleteline(int n)
{
	if (BETWEEN(term.c.y, term.top, term.bot))
		tscrollup(term.c.y, n, 0);
}

int32_t
tdefcolor(const int *attr, int *npar, int l)
{
	int32_t idx = -1;
	uint r, g, b;

	if (*npar + 1 >= l)
		return idx;
	switch (attr[*npar + 1]) {
	case 2: /* direct color in RGB space */
		if (*npar + 4 >= l)
			break;
		r = attr[*npar + 2];
		g = attr[*npar + 3];
		b = attr[*npar + 4];
		*npar += 4;
		if (!BETWEEN(r, 0, 255) || !BETWEEN(g, 0, 255) || !BETWEEN(b, 0, 255))
			break;
		idx = TRUECOLOR(r, g, b);
		break;
	case 5: /* indexed color */
		if (*npar + 2 >= l)
			break;
		*npar += 2;
		if (!BETWEEN(attr[*npar], 0, 255))
			break;
		idx = attr[*npar];
		break;
	case 0: /* implemented defined (only foreground) */
	case 1: /* transparent */
	case 3: /* direct color in CMY space */
	case 4: /* direct color in CMYK space */
	default:
		break;
	}

	return idx;
}

void
tsetattr(const int *attr, int l)
{
	int i;
	int32_t idx;

	for (i = 0; i < l; i++) {
		switch (attr[i]) {
		case 0:
			term.c.attr.mode &= ~(
				ATTR_BOLD       |
				ATTR_FAINT      |
				ATTR_ITALIC     |
				ATTR_UNDERLINE  |
				ATTR_BLINK      |
				ATTR_REVERSE    |
				ATTR_INVISIBLE  |
				ATTR_STRUCK     );
			term.c.attr.fg = defaultfg;
			term.c.attr.bg = defaultbg;
			break;
		case 1:
			term.c.attr.mode |= ATTR_BOLD;
			break;
		case 2:
			term.c.attr.mode |= ATTR_FAINT;
			break;
		case 3:
			term.c.attr.mode |= ATTR_ITALIC;
			break;
		case 4:
			term.c.attr.mode |= ATTR_UNDERLINE;
			break;
		case 5: /* slow blink */
			/* FALLTHROUGH */
		case 6: /* rapid blink */
			term.c.attr.mode |= ATTR_BLINK;
			break;
		case 7:
			term.c.attr.mode |= ATTR_REVERSE;
			break;
		case 8:
			term.c.attr.mode |= ATTR_INVISIBLE;
			break;
		case 9:
			term.c.attr.mode |= ATTR_STRUCK;
			break;
		case 22:
			term.c.attr.mode &= ~(ATTR_BOLD | ATTR_FAINT);
			break;
		case 23:
			term.c.attr.mode &= ~ATTR_ITALIC;
			break;
		case 24:
			term.c.attr.mode &= ~ATTR_UNDERLINE;
			break;
		case 25:
			term.c.attr.mode &= ~ATTR_BLINK;
			break;
		case 27:
			term.c.attr.mode &= ~ATTR_REVERSE;
			break;
		case 28:
			term.c.attr.mode &= ~ATTR_INVISIBLE;
			break;
		case 29:
			term.c.attr.mode &= ~ATTR_STRUCK;
			break;
		case 38:
			if ((idx = tdefcolor(attr, &i, l)) >= 0)
				term.c.attr.fg = idx;
			break;
		case 39: /* set foreground color to default */
			term.c.attr.fg = defaultfg;
			break;
		case 48:
			if ((idx = tdefcolor(attr, &i, l)) >= 0)
				term.c.attr.bg = idx;
			break;
		case 49: /* set background color to default */
			term.c.attr.bg = defaultbg;
			break;
		case 58:
			/* This starts a sequence to change the color of
			 * "underline" pixels. We don't support that and
			 * instead eat up a following "5;n" or "2;r;g;b". */
			tdefcolor(attr, &i, l);
			break;
		default:
			if (BETWEEN(attr[i], 30, 37)) {
				term.c.attr.fg = attr[i] - 30;
			} else if (BETWEEN(attr[i], 40, 47)) {
				term.c.attr.bg = attr[i] - 40;
			} else if (BETWEEN(attr[i], 90, 97)) {
				term.c.attr.fg = attr[i] - 90 + 8;
			} else if (BETWEEN(attr[i], 100, 107)) {
				term.c.attr.bg = attr[i] - 100 + 8;
			}
			break;
		}
	}
}

void
tsetscroll(int t, int b)
{
	int temp;

	LIMIT(t, 0, term.row-1);
	LIMIT(b, 0, term.row-1);
	if (t > b) {
		temp = t;
		t = b;
		b = temp;
	}
	term.top = t;
	term.bot = b;
}

void
tsetmode(int priv, int set, const int *args, int narg)
{
	int alt; const int *lim;

	for (lim = args + narg; args < lim; ++args) {
		if (priv) {
			switch (*args) {
			case 1: /* DECCKM -- Cursor key */
				MODBIT(term.win, set, MODE_APPCURSOR);
				break;
			case 5: /* DECSCNM -- Reverse video */
				MODBIT(term.win, set, MODE_REVERSE);
				break;
			case 6: /* DECOM -- Origin */
				MODBIT(term.c.state, set, CURSOR_ORIGIN);
				tmoveato(0, 0);
				break;
			case 7: /* DECAWM -- Auto wrap */
				MODBIT(term.mode, set, MODE_WRAP);
				break;
			case 0:  /* Error (IGNORED) */
			case 2:  /* DECANM -- ANSI/VT52 (IGNORED) */
			case 3:  /* DECCOLM -- Column  (IGNORED) */
			case 4:  /* DECSCLM -- Scroll (IGNORED) */
			case 8:  /* DECARM -- Auto repeat (IGNORED) */
			case 18: /* DECPFF -- Printer feed (IGNORED) */
			case 19: /* DECPEX -- Printer extent (IGNORED) */
			case 42: /* DECNRCM -- National characters (IGNORED) */
			case 12: /* att610 -- Start blinking cursor (IGNORED) */
				break;
			case 25: /* DECTCEM -- Text Cursor Enable Mode */
				MODBIT(term.win, !set, MODE_HIDE);
				break;
			case 9:    /* X10 mouse compatibility mode */
				term.win &= ~MODE_MOUSE;
				MODBIT(term.win, set, MODE_MOUSEX10);
				break;
			case 1000: /* 1000: report button press */
				term.win &= ~MODE_MOUSE;
				MODBIT(term.win, set, MODE_MOUSEBTN);
				break;
			case 1002: /* 1002: report motion on button press */
				term.win &= ~MODE_MOUSE;
				MODBIT(term.win, set, MODE_MOUSEMOTION);
				break;
			case 1003: /* 1003: enable all mouse motions */
				term.win &= ~MODE_MOUSE;
				MODBIT(term.win, set, MODE_MOUSEMANY);
				break;
			case 1004: /* 1004: send focus events to tty */
				MODBIT(term.win, set, MODE_FOCUS);
				break;
			case 1006: /* 1006: extended reporting mode */
				MODBIT(term.win, set, MODE_MOUSESGR);
				break;
			case 1049: /* swap screen & set/restore cursor as xterm */
				tcursor((set) ? CURSOR_SAVE : CURSOR_LOAD);
				/* FALLTHROUGH */
			case 47: /* swap screen buffer */
			case 1047: /* swap screen buffer */
				alt = IS_SET(MODE_ALTSCREEN);
				if (alt) {
					tclearregion(0, 0, term.col-1,
							term.row-1);
				}
				if (set ^ alt) /* set is always 1 or 0 */
					tswapscreen();
				if (*args != 1049)
					break;
				/* FALLTHROUGH */
			case 1048: /* save/restore cursor (like DECSC/DECRC) */
				tcursor((set) ? CURSOR_SAVE : CURSOR_LOAD);
				break;
			case 2004: /* 2004: bracketed paste mode */
				MODBIT(term.win, set, MODE_BRCKTPASTE);
				break;
			/* Not implemented mouse modes. See comments there. */
			case 1034: /* 8-bit mode for keyboard input */
			case 1001: /* mouse highlight mode; can hang the
				      terminal by design when implemented. */
			case 1005: /* UTF-8 mouse mode; will confuse
				      applications not supporting UTF-8
				      and luit. */
			case 1015: /* urxvt mangled mouse mode; incompatible
				      and can be mistaken for other control
				      codes. */
				break;
			default:
				break;
			}
		} else {
			switch (*args) {
			case 0:  /* Error (IGNORED) */
				break;
			case 2:
				MODBIT(term.win, set, MODE_KBDLOCK);
				break;
			case 4:  /* IRM -- Insertion-replacement */
				MODBIT(term.mode, set, MODE_INSERT);
				break;
			case 12: /* SRM -- Send/Receive */
				MODBIT(term.mode, !set, MODE_ECHO);
				break;
			case 20: /* LNM -- Linefeed/new line */
				MODBIT(term.mode, set, MODE_CRLF);
				break;
			default:
				break;
			}
		}
	}
}

void
csihandle(void)
{
	char buf[40];
	int len;

	switch (csiescseq.mode[0]) {
	default:
	unknown:
		break;
	case '@': /* ICH -- Insert <n> blank char */
		DEFAULT(csiescseq.arg[0], 1);
		tinsertblank(csiescseq.arg[0]);
		break;
	case 'A': /* CUU -- Cursor <n> Up */
		DEFAULT(csiescseq.arg[0], 1);
		tmoveto(term.c.x, term.c.y-csiescseq.arg[0]);
		break;
	case 'B': /* CUD -- Cursor <n> Down */
	case 'e': /* VPR --Cursor <n> Down */
		DEFAULT(csiescseq.arg[0], 1);
		tmoveto(term.c.x, term.c.y+csiescseq.arg[0]);
		break;
	case 'c': /* DA -- Device Attributes */
		if (csiescseq.arg[0] == 0)
			ttywrite(cur, vtiden, strlen(vtiden), 0);
		break;
	case 'b': /* REP -- if last char is printable print it <n> more times */
		LIMIT(csiescseq.arg[0], 1, 65535);
		if (term.lastc)
			while (csiescseq.arg[0]-- > 0)
				tputc(term.lastc);
		break;
	case 'C': /* CUF -- Cursor <n> Forward */
	case 'a': /* HPR -- Cursor <n> Forward */
		DEFAULT(csiescseq.arg[0], 1);
		tmoveto(term.c.x+csiescseq.arg[0], term.c.y);
		break;
	case 'D': /* CUB -- Cursor <n> Backward */
		DEFAULT(csiescseq.arg[0], 1);
		tmoveto(term.c.x-csiescseq.arg[0], term.c.y);
		break;
	case 'E': /* CNL -- Cursor <n> Down and first col */
		DEFAULT(csiescseq.arg[0], 1);
		tmoveto(0, term.c.y+csiescseq.arg[0]);
		break;
	case 'F': /* CPL -- Cursor <n> Up and first col */
		DEFAULT(csiescseq.arg[0], 1);
		tmoveto(0, term.c.y-csiescseq.arg[0]);
		break;
	case 'g': /* TBC -- Tabulation clear */
		switch (csiescseq.arg[0]) {
		case 0: /* clear current tab stop */
			term.tabs[term.c.x] = 0;
			break;
		case 3: /* clear all the tabs */
			memset(term.tabs, 0, term.col * sizeof(*term.tabs));
			break;
		default:
			goto unknown;
		}
		break;
	case 'G': /* CHA -- Move to <col> */
	case '`': /* HPA */
		DEFAULT(csiescseq.arg[0], 1);
		tmoveto(csiescseq.arg[0]-1, term.c.y);
		break;
	case 'H': /* CUP -- Move to <row> <col> */
	case 'f': /* HVP */
		DEFAULT(csiescseq.arg[0], 1);
		DEFAULT(csiescseq.arg[1], 1);
		tmoveato(csiescseq.arg[1]-1, csiescseq.arg[0]-1);
		break;
	case 'I': /* CHT -- Cursor Forward Tabulation <n> tab stops */
		DEFAULT(csiescseq.arg[0], 1);
		tputtab(csiescseq.arg[0]);
		break;
	case 'J': /* ED -- Clear screen */
		switch (csiescseq.arg[0]) {
		case 0: /* below */
			tclearregion(term.c.x, term.c.y, term.col-1, term.c.y);
			if (term.c.y < term.row-1) {
				tclearregion(0, term.c.y+1, term.col-1,
						term.row-1);
			}
			break;
		case 1: /* above */
			if (term.c.y > 0)
				tclearregion(0, 0, term.col-1, term.c.y-1);
			tclearregion(0, term.c.y, term.c.x, term.c.y);
			break;
		case 2: /* all */
			tclearregion(0, 0, term.col-1, term.row-1);
			break;
		case 3: /* the scrollback */
			selclear(cur);
			term.histn = 0;
			tfulldirt();
			break;
		default:
			goto unknown;
		}
		break;
	case 'K': /* EL -- Clear line */
		switch (csiescseq.arg[0]) {
		case 0: /* right */
			tclearregion(term.c.x, term.c.y, term.col-1,
					term.c.y);
			break;
		case 1: /* left */
			tclearregion(0, term.c.y, term.c.x, term.c.y);
			break;
		case 2: /* all */
			tclearregion(0, term.c.y, term.col-1, term.c.y);
			break;
		}
		break;
	case 'S': /* SU -- Scroll <n> line up */
		if (csiescseq.priv) break;
		DEFAULT(csiescseq.arg[0], 1);
		tscrollup(term.top, csiescseq.arg[0], 0);
		break;
	case 'T': /* SD -- Scroll <n> line down */
		DEFAULT(csiescseq.arg[0], 1);
		tscrolldown(term.top, csiescseq.arg[0]);
		break;
	case 'L': /* IL -- Insert <n> blank lines */
		DEFAULT(csiescseq.arg[0], 1);
		tinsertblankline(csiescseq.arg[0]);
		break;
	case 'l': /* RM -- Reset Mode */
		tsetmode(csiescseq.priv, 0, csiescseq.arg, csiescseq.narg);
		break;
	case 'M': /* DL -- Delete <n> lines */
		DEFAULT(csiescseq.arg[0], 1);
		tdeleteline(csiescseq.arg[0]);
		break;
	case 'X': /* ECH -- Erase <n> char */
		DEFAULT(csiescseq.arg[0], 1);
		tclearregion(term.c.x, term.c.y,
				term.c.x + csiescseq.arg[0] - 1, term.c.y);
		break;
	case 'P': /* DCH -- Delete <n> char */
		DEFAULT(csiescseq.arg[0], 1);
		tdeletechar(csiescseq.arg[0]);
		break;
	case 'Z': /* CBT -- Cursor Backward Tabulation <n> tab stops */
		DEFAULT(csiescseq.arg[0], 1);
		tputtab(-csiescseq.arg[0]);
		break;
	case 'd': /* VPA -- Move to <row> */
		DEFAULT(csiescseq.arg[0], 1);
		tmoveato(term.c.x, csiescseq.arg[0]-1);
		break;
	case 'h': /* SM -- Set terminal mode */
		tsetmode(csiescseq.priv, 1, csiescseq.arg, csiescseq.narg);
		break;
	case 'm': /* SGR -- Terminal attribute (color) */
		tsetattr(csiescseq.arg, csiescseq.narg);
		break;
	case 'n': /* DSR -- Device Status Report */
		switch (csiescseq.arg[0]) {
		case 5: /* Status Report "OK" `0n` */
			ttywrite(cur, "\033[0n", sizeof("\033[0n") - 1, 0);
			break;
		case 6: /* Report Cursor Position (CPR) "<row>;<column>R" */
			len = snprintf(buf, sizeof(buf), "\033[%i;%iR",
			               term.c.y+1, term.c.x+1);
			ttywrite(cur, buf, len, 0);
			break;
		default:
			goto unknown;
		}
		break;
	case 'r': /* DECSTBM -- Set Scrolling Region */
		if (csiescseq.priv) {
			goto unknown;
		} else {
			DEFAULT(csiescseq.arg[0], 1);
			DEFAULT(csiescseq.arg[1], term.row);
			tsetscroll(csiescseq.arg[0]-1, csiescseq.arg[1]-1);
			tmoveato(0, 0);
		}
		break;
	case 's': /* DECSC -- Save cursor position (ANSI.SYS) */
		tcursor(CURSOR_SAVE);
		break;
	case 'u': /* DECRC -- Restore cursor position (ANSI.SYS) */
		if (csiescseq.priv) {
			goto unknown;
		} else {
			tcursor(CURSOR_LOAD);
		}
		break;
	case ' ':
		switch (csiescseq.mode[1]) {
		case 'q': /* DECSCUSR -- Set Cursor Style */
			if (csiescseq.arg[0] <= 6)
				term.cursor = csiescseq.arg[0];
			break;
		default:
			goto unknown;
		}
		break;
	}
}

void
csireset(void)
{
	memset(&csiescseq, 0, sizeof(csiescseq));
}

/* a colour of the palette, or one a program has chosen */
uint32_t
tcolor(Term *t, uint32_t c)
{
	if (IS_TRUECOL(c))
		return c & 0xffffff;
	return t->own[c] ? t->own[c] & 0xffffff : t->pal[c];
}

/* #rgb, #rrggbb, rgb:r/g/b with 1 to 4 digits each, or NULL for that of the palette */
static int
tsetcolor(int i, const char *s)
{
	uint v[3], n;
	int k, d;

	if (!BETWEEN(i, 0, NCOLOR - 1))
		return 1;
	if (s == NULL) {
		term.own[i] = 0;
		tfulldirt();
		return 0;
	}
	if (*s == '#') {
		n = strlen(++s) / 3;
		if (strlen(s) != n * 3)
			return 1;
	} else if (strncmp(s, "rgb:", 4) == 0) {
		s += 4;
		n = 0;
	} else
		return 1;
	for (k = 0; k < 3; k++) {
		for (d = 0, v[k] = 0; isxdigit((uchar)*s) && d < (n ? n : 4); d++, s++)
			v[k] = v[k] * 16 + g_ascii_xdigit_value(*s);
		if (d == 0 || (n && d < n) || d > 4 || (!n && k < 2 && *s++ != '/'))
			return 1;
		v[k] = v[k] * 255 / ((1 << 4 * d) - 1);
	}
	if (*s)
		return 1;
	term.own[i] = TRUECOLOR(v[0], v[1], v[2]);
	tfulldirt();
	return 0;
}

/* data, not to be trusted: valid, short, without control characters */
static void
tsettitle(const char *s)
{
	char *v = g_utf8_make_valid(s, strnlen(s, sizeof(term.title) - 1)), *p;

	g_strlcpy(term.title, v, sizeof(term.title));
	g_free(v);
	/* what was made valid may be longer, and was cut again */
	g_utf8_validate(term.title, -1, (const char **)&p);
	*p = '\0';
	for (p = term.title; *p; p++)
		if (ISCONTROLC0((uchar)*p))
			*p = ' ';
}

void
osc_color_response(int num, int index)
{
	char buf[48];
	uint32_t c;
	int n;

	if (!BETWEEN(index, 0, NCOLOR - 1))
		return;
	c = tcolor(cur, index);
	n = snprintf(buf, sizeof buf, "\033]%s%d;rgb:%02x%02x/%02x%02x/%02x%02x\007",
	    num == index ? "4;" : "", num, c >> 16, c >> 16, c >> 8 & 255, c >> 8 & 255, c & 255, c & 255);
	ttywrite(cur, buf, n, 1);
}

void
strhandle(void)
{
	static const int dynamic[] = { defaultfg, defaultbg, defaultcs };
	int j, narg, par;

	term.esc &= ~(ESC_STR_END|ESC_STR);
	strparse();
	par = (narg = strescseq.narg) ? atoi(strescseq.args[0]) : 0;

	switch (strescseq.type) {
	case ']': /* OSC -- Operating System Command; 52, the clipboard, is off */
		switch (par) {
		case 0:
		case 2:
			if (narg > 1)
				tsettitle(strescseq.args[1]);
			return;
		case 10: /* set dynamic VT100 text foreground color */
		case 11: /* set dynamic VT100 text background color */
		case 12: /* set dynamic text cursor color */
			if (narg < 2)
				return;
			if (!strcmp(strescseq.args[1], "?"))
				osc_color_response(par, dynamic[par - 10]);
			else
				tsetcolor(dynamic[par - 10], strescseq.args[1]);
			return;
		case 4: /* color set */
			if (narg < 3)
				return;
			j = atoi(strescseq.args[1]);
			if (!BETWEEN(j, 0, 255))
				return;
			if (!strcmp(strescseq.args[2], "?"))
				osc_color_response(j, j);
			else
				tsetcolor(j, strescseq.args[2]);
			return;
		case 104: /* color reset */
			if (narg > 1)
				tsetcolor(atoi(strescseq.args[1]), NULL);
			else
				for (j = 0; j < NCOLOR; j++)
					tsetcolor(j, NULL);
			return;
		case 110: /* reset dynamic VT100 text foreground color */
		case 111: /* reset dynamic VT100 text background color */
		case 112: /* reset dynamic text cursor color */
			tsetcolor(dynamic[par - 110], NULL);
			return;
		}
		break;
	case 'k': /* old title set compatibility */
		if (narg)
			tsettitle(strescseq.args[0]);
		return;
	case 'P': /* DCS -- Device Control String */
	case '_': /* APC -- Application Program Command */
	case '^': /* PM -- Privacy Message */
		return;
	}
}

void
strparse(void)
{
	int c;
	char *p = strescseq.buf;

	strescseq.narg = 0;
	strescseq.buf[strescseq.len] = '\0';

	if (*p == '\0')
		return;

	while (strescseq.narg < STR_ARG_SIZ) {
		strescseq.args[strescseq.narg++] = p;
		while ((c = *p) != ';' && c != '\0')
			++p;
		if (c == '\0')
			return;
		*p++ = '\0';
	}
}

void
strreset(void)
{
	strescseq = (STREscape){
		.buf = xrealloc(strescseq.buf, STR_BUF_SIZ),
		.siz = STR_BUF_SIZ,
	};
}

void
tputtab(int n)
{
	uint x = term.c.x;

	if (n > 0) {
		while (x < term.col && n--)
			for (++x; x < term.col && !term.tabs[x]; ++x)
				/* nothing */ ;
	} else if (n < 0) {
		while (x > 0 && n++)
			for (--x; x > 0 && !term.tabs[x]; --x)
				/* nothing */ ;
	}
	term.c.x = LIMIT(x, 0, term.col-1);
}

void
tdefutf8(char ascii)
{
	if (ascii == 'G')
		term.mode |= MODE_UTF8;
	else if (ascii == '@')
		term.mode &= ~MODE_UTF8;
}

void
tdeftran(char ascii)
{
	static char cs[] = "0B";
	static int vcs[] = {CS_GRAPHIC0, CS_USA};
	char *p;

	if (ascii && (p = strchr(cs, ascii)) != NULL)
		term.trantbl[term.icharset] = vcs[p - cs];
}

void
tdectest(char c)
{
	int x, y;

	if (c == '8') { /* DEC screen alignment test. */
		for (x = 0; x < term.col; ++x) {
			for (y = 0; y < term.row; ++y)
				tsetchar('E', &term.c.attr, x, y);
		}
	}
}

void
tstrsequence(uchar c)
{
	switch (c) {
	case 0x90:   /* DCS -- Device Control String */
		c = 'P';
		break;
	case 0x9f:   /* APC -- Application Program Command */
		c = '_';
		break;
	case 0x9e:   /* PM -- Privacy Message */
		c = '^';
		break;
	case 0x9d:   /* OSC -- Operating System Command */
		c = ']';
		break;
	}
	strreset();
	strescseq.type = c;
	term.esc |= ESC_STR;
}

void
tcontrolcode(uchar ascii)
{
	switch (ascii) {
	case '\t':   /* HT */
		tputtab(1);
		return;
	case '\b':   /* BS */
		tmoveto(term.c.x-1, term.c.y);
		return;
	case '\r':   /* CR */
		tmoveto(0, term.c.y);
		return;
	case '\f':   /* LF */
	case '\v':   /* VT */
	case '\n':   /* LF */
		/* go to first col if the mode is set */
		tnewline(IS_SET(MODE_CRLF));
		return;
	case '\a':   /* BEL */
		if (term.esc & ESC_STR_END) {
			/* backwards compatibility to xterm */
			strhandle();
		} else {
			term.bell = 1;
		}
		break;
	case '\033': /* ESC */
		csireset();
		term.esc &= ~(ESC_CSI|ESC_ALTCHARSET|ESC_TEST);
		term.esc |= ESC_START;
		return;
	case '\016': /* SO (LS1 -- Locking shift 1) */
	case '\017': /* SI (LS0 -- Locking shift 0) */
		term.charset = 1 - (ascii - '\016');
		return;
	case '\032': /* SUB */
		tsetchar('?', &term.c.attr, term.c.x, term.c.y);
		/* FALLTHROUGH */
	case '\030': /* CAN */
		csireset();
		break;
	case '\005': /* ENQ (IGNORED) */
	case '\000': /* NUL (IGNORED) */
	case '\021': /* XON (IGNORED) */
	case '\023': /* XOFF (IGNORED) */
	case 0177:   /* DEL (IGNORED) */
		return;
	case 0x80:   /* TODO: PAD */
	case 0x81:   /* TODO: HOP */
	case 0x82:   /* TODO: BPH */
	case 0x83:   /* TODO: NBH */
	case 0x84:   /* TODO: IND */
		break;
	case 0x85:   /* NEL -- Next line */
		tnewline(1); /* always go to first col */
		break;
	case 0x86:   /* TODO: SSA */
	case 0x87:   /* TODO: ESA */
		break;
	case 0x88:   /* HTS -- Horizontal tab stop */
		term.tabs[term.c.x] = 1;
		break;
	case 0x89:   /* TODO: HTJ */
	case 0x8a:   /* TODO: VTS */
	case 0x8b:   /* TODO: PLD */
	case 0x8c:   /* TODO: PLU */
	case 0x8d:   /* TODO: RI */
	case 0x8e:   /* TODO: SS2 */
	case 0x8f:   /* TODO: SS3 */
	case 0x91:   /* TODO: PU1 */
	case 0x92:   /* TODO: PU2 */
	case 0x93:   /* TODO: STS */
	case 0x94:   /* TODO: CCH */
	case 0x95:   /* TODO: MW */
	case 0x96:   /* TODO: SPA */
	case 0x97:   /* TODO: EPA */
	case 0x98:   /* TODO: SOS */
	case 0x99:   /* TODO: SGCI */
		break;
	case 0x9a:   /* DECID -- Identify Terminal */
		ttywrite(cur, vtiden, strlen(vtiden), 0);
		break;
	case 0x9b:   /* TODO: CSI */
	case 0x9c:   /* TODO: ST */
		break;
	case 0x90:   /* DCS -- Device Control String */
	case 0x9d:   /* OSC -- Operating System Command */
	case 0x9e:   /* PM -- Privacy Message */
	case 0x9f:   /* APC -- Application Program Command */
		tstrsequence(ascii);
		return;
	}
	/* only CAN, SUB, \a and C1 chars interrupt a sequence */
	term.esc &= ~(ESC_STR_END|ESC_STR);
}

int
eschandle(uchar ascii)
{
	switch (ascii) {
	case '[':
		term.esc |= ESC_CSI;
		return 0;
	case '#':
		term.esc |= ESC_TEST;
		return 0;
	case '%':
		term.esc |= ESC_UTF8;
		return 0;
	case 'P': /* DCS -- Device Control String */
	case '_': /* APC -- Application Program Command */
	case '^': /* PM -- Privacy Message */
	case ']': /* OSC -- Operating System Command */
	case 'k': /* old title set compatibility */
		tstrsequence(ascii);
		return 0;
	case 'n': /* LS2 -- Locking shift 2 */
	case 'o': /* LS3 -- Locking shift 3 */
		term.charset = 2 + (ascii - 'n');
		break;
	case '(': /* GZD4 -- set primary charset G0 */
	case ')': /* G1D4 -- set secondary charset G1 */
	case '*': /* G2D4 -- set tertiary charset G2 */
	case '+': /* G3D4 -- set quaternary charset G3 */
		term.icharset = ascii - '(';
		term.esc |= ESC_ALTCHARSET;
		return 0;
	case 'D': /* IND -- Linefeed */
		if (term.c.y == term.bot) {
			tscrollup(term.top, 1, 1);
		} else {
			tmoveto(term.c.x, term.c.y+1);
		}
		break;
	case 'E': /* NEL -- Next line */
		tnewline(1); /* always go to first col */
		break;
	case 'H': /* HTS -- Horizontal tab stop */
		term.tabs[term.c.x] = 1;
		break;
	case 'M': /* RI -- Reverse index */
		if (term.c.y == term.top) {
			tscrolldown(term.top, 1);
		} else {
			tmoveto(term.c.x, term.c.y-1);
		}
		break;
	case 'Z': /* DECID -- Identify Terminal */
		ttywrite(cur, vtiden, strlen(vtiden), 0);
		break;
	case 'c': /* RIS -- Reset to initial state */
		treset();
		term.title[0] = '\0';
		break;
	case '=': /* DECPAM -- Application keypad */
		term.win |= MODE_APPKEYPAD;
		break;
	case '>': /* DECPNM -- Normal keypad */
		term.win &= ~MODE_APPKEYPAD;
		break;
	case '7': /* DECSC -- Save Cursor */
		tcursor(CURSOR_SAVE);
		break;
	case '8': /* DECRC -- Restore Cursor */
		tcursor(CURSOR_LOAD);
		break;
	case '\\': /* ST -- String Terminator */
		if (term.esc & ESC_STR_END)
			strhandle();
		break;
	default:
		break;
	}
	return 1;
}

void
tputc(Rune u)
{
	char c[UTF_SIZ];
	int control;
	int width = 1, len;
	Glyph *gp;

	control = ISCONTROL(u);
	if (u < 127 || !IS_SET(MODE_UTF8)) {
		c[0] = u;
		width = len = 1;
	} else {
		len = utf8encode(u, c);
		if (!control && (width = wcwidth(u)) == -1)
			width = 1;
	}

	/*
	 * STR sequence must be checked before anything else
	 * because it uses all following characters until it
	 * receives a ESC, a SUB, a ST or any other C1 control
	 * character.
	 */
	if (term.esc & ESC_STR) {
		if (u == '\a' || u == 030 || u == 032 || u == 033 ||
		   ISCONTROLC1(u)) {
			term.esc &= ~(ESC_START|ESC_STR);
			term.esc |= ESC_STR_END;
			goto check_control_code;
		}

		if (strescseq.len+len >= strescseq.siz) {
			/* the rest of one without an end is not kept */
			if (strescseq.siz >= STR_BUF_MAX)
				return;
			strescseq.siz *= 2;
			strescseq.buf = xrealloc(strescseq.buf, strescseq.siz);
		}

		memmove(&strescseq.buf[strescseq.len], c, len);
		strescseq.len += len;
		return;
	}

check_control_code:
	/*
	 * Actions of control codes must be performed as soon they arrive
	 * because they can be embedded inside a control sequence, and
	 * they must not cause conflicts with sequences.
	 */
	if (control) {
		/* in UTF-8 mode ignore handling C1 control characters */
		if (IS_SET(MODE_UTF8) && ISCONTROLC1(u))
			return;
		tcontrolcode(u);
		/*
		 * control codes are not shown ever
		 */
		if (!term.esc)
			term.lastc = 0;
		return;
	} else if (term.esc & ESC_START) {
		if (term.esc & ESC_CSI) {
			csiescseq.buf[csiescseq.len++] = u;
			if (BETWEEN(u, 0x40, 0x7E)
					|| csiescseq.len >= \
					sizeof(csiescseq.buf)-1) {
				term.esc = 0;
				csiparse();
				csihandle();
			}
			return;
		} else if (term.esc & ESC_UTF8) {
			tdefutf8(u);
		} else if (term.esc & ESC_ALTCHARSET) {
			tdeftran(u);
		} else if (term.esc & ESC_TEST) {
			tdectest(u);
		} else {
			if (!eschandle(u))
				return;
			/* sequence already finished */
		}
		term.esc = 0;
		/*
		 * All characters which form part of a sequence are not
		 * printed
		 */
		return;
	}
	/* an accent is put on the letter before it, if there is one character for both */
	if (width == 0) {
		gunichar both;

		gp = &term.line[term.c.y][MAX(term.c.x - !(term.c.state & CURSOR_WRAPNEXT), 0)];
		if (gp->u > ' ' && g_unichar_compose(gp->u, u, &both)) {
			gp->u = both;
			term.dirty[term.c.y] = 1;
		}
		return;
	}
	if (selected(cur, term.c.x, term.c.y))
		selclear(cur);

	gp = &term.line[term.c.y][term.c.x];
	if (IS_SET(MODE_WRAP) && (term.c.state & CURSOR_WRAPNEXT)) {
		gp->mode |= ATTR_WRAP;
		tnewline(1);
		gp = &term.line[term.c.y][term.c.x];
	}

	if (IS_SET(MODE_INSERT) && term.c.x+width < term.col) {
		USED(term.line[term.c.y]) = term.col;
		memmove(gp+width, gp, (term.col - term.c.x - width) * sizeof(Glyph));
		gp->mode &= ~ATTR_WIDE;
	}

	if (term.c.x+width > term.col) {
		if (IS_SET(MODE_WRAP)) {
			/* a wide one that did not fit: the hole is no text */
			if (term.c.x == term.col - 1) {
				tsetchar(' ', &term.c.attr, term.c.x, term.c.y);
				gp->mode |= ATTR_WRAP | ATTR_WDUMMY;
			}
			tnewline(1);
		} else
			tmoveto(term.col - width, term.c.y);
		gp = &term.line[term.c.y][term.c.x];
	}

	tsetchar(u, &term.c.attr, term.c.x, term.c.y);
	term.lastc = u;

	if (width == 2) {
		gp->mode |= ATTR_WIDE;
		if (term.c.x+1 < term.col) {
			if (gp[1].mode & ATTR_WIDE && term.c.x+2 < term.col) {
				gp[2].u = ' ';
				gp[2].mode &= ~ATTR_WDUMMY;
			}
			USE(term.line[term.c.y], term.c.x + 2);
			gp[1].u = '\0';
			gp[1].mode = ATTR_WDUMMY;
		}
	}
	if (term.c.x+width < term.col) {
		tmoveto(term.c.x+width, term.c.y);
	} else {
		term.c.state |= CURSOR_WRAPNEXT;
	}
}

/* printable ASCII up to the end of the line, at once */
static int
tputs(const char *s, int n)
{
	Glyph g = term.c.attr, *gp = &term.line[term.c.y][term.c.x];
	int i;

	n = MIN(n, term.col - term.c.x);
	for (i = 0; i < n && BETWEEN(s[i], ' ', '~'); i++)
		;
	if ((n = i) == 0)
		return 0;
	/* tsetchar() at both ends takes care of wide ones cut in two */
	tsetchar(s[n-1], &g, term.c.x + n - 1, term.c.y);
	tsetchar(s[0], &g, term.c.x, term.c.y);
	for (i = 1; i < n - 1; i++) {
		gp[i] = g;
		gp[i].u = s[i];
	}
	term.lastc = s[n-1];
	if (term.c.x + n < term.col)
		term.c.x += n;
	else {
		term.c.x = term.col - 1;
		term.c.state |= CURSOR_WRAPNEXT;
	}
	return n;
}

int
twrite(Term *t, const char *buf, int buflen, int show_ctrl)
{
	int charsize;
	Rune u;
	int n;

	cur = t;
	for (n = 0; n < buflen; n += charsize) {
		if (!term.esc && !IS_SET(MODE_INSERT) && sel.ob.x == -1 &&
		    !(term.c.state & CURSOR_WRAPNEXT) && term.trantbl[term.charset] == CS_USA &&
		    (charsize = tputs(buf + n, buflen - n)) > 0)
			continue;
		if (IS_SET(MODE_UTF8)) {
			/* process a complete utf8 char */
			charsize = utf8decode(buf + n, &u, buflen - n);
			if (charsize == 0)
				break;
		} else {
			u = buf[n] & 0xFF;
			charsize = 1;
		}
		if (show_ctrl && ISCONTROL(u)) {
			if (u & 0x80) {
				u &= 0x7f;
				tputc('^');
				tputc('[');
			} else if (u != '\n' && u != '\r' && u != '\t') {
				u ^= 0x40;
				tputc('^');
			}
		}
		tputc(u);
	}
	return n;
}

/* the lines being made by tresize(), a ring of the last HISTSIZE + row */
struct flow {
	Line *v;
	int siz, n;	/* n: ever made */
	int col, x;
	int cx, cy;	/* where the cursor came to be */
	Glyph fill;
};

static Line
flowline(struct flow *f)
{
	Line l = newline(f->col), *p = &f->v[f->n++ % f->siz];
	int x;

	for (x = 0; x < f->col; x++)
		l[x] = f->fill;
	freeline(*p);
	*p = l;
	f->x = 0;
	return l;
}

/*
 * The scrollback and the main screen again, col wide and row high. What was
 * wrapped is one line, and is wrapped where it must be now.
 */
static void
reflow(int col, int row)
{
	struct flow f = { .siz = HISTSIZE + row, .col = col };
	int y, x, len, last, top = 0, wide, wrapped = 0, full, n, next;
	Line l, o = NULL, *lines;

	for (last = term.row - 1; last > term.c.y && tlinelen(cur, last) == 0; last--)
		;
	full = last == term.row - 1;
	next = (term.c.state & CURSOR_WRAPNEXT) != 0;
	f.v = xrealloc(NULL, f.siz * sizeof(Line));
	memset(f.v, 0, f.siz * sizeof(Line));

	for (y = -term.histn; y <= last; y++) {
		l = TLINE(y);
		if (col == term.col) {	/* as it is */
			if (y == 0)
				top = f.n;
			if (y == term.c.y) {
				f.cy = f.n;
				f.cx = term.c.x;
			}
			freeline(f.v[f.n % f.siz]);
			f.v[f.n++ % f.siz] = l;
			if (y < 0)
				term.hist[(term.histi + 1 + y + HISTSIZE) % HISTSIZE] = NULL;
			else
				term.line[y] = NULL;
			continue;
		}
		l = fitline(l, term.col);
		/* what the last cell can fill in again is no text */
		for (len = term.col; len > 0 && l[len-1].u == ' ' && !(l[len-1].mode & ATTR_WRAP) &&
		    l[len-1].bg == l[term.col-1].bg && l[len-1].mode == l[term.col-1].mode; len--)
			;
		if (!wrapped) {
			f.fill = l[term.col-1];
			f.fill.u = ' ';
			f.fill.mode &= ~(ATTR_WRAP | ATTR_WIDE | ATTR_WDUMMY);
			o = flowline(&f);
		}
		if (y == 0)
			top = f.n - 1;
		wrapped = y < last && l[term.col-1].mode & ATTR_WRAP;
		for (x = 0; x < len; x++) {
			if (l[x].mode & ATTR_WDUMMY) {
				if (y == term.c.y && x == term.c.x) {
					f.cy = f.n - 1;
					f.cx = MAX(f.x - 1, 0);
				}
				continue;
			}
			wide = l[x].mode & ATTR_WIDE && col > 1;
			if (f.x + 1 + wide > col) {
				if (f.x < col)
					o[f.x].mode |= ATTR_WDUMMY;
				o[col-1].mode |= ATTR_WRAP;
				o = flowline(&f);
			}
			if (y == term.c.y && x == term.c.x) {
				f.cy = f.n - 1;
				f.cx = f.x;
			}
			o[f.x] = l[x];
			o[f.x++].mode &= ~ATTR_WRAP;
			if (wide)
				o[f.x++] = (Glyph){ 0, ATTR_WDUMMY, l[x].fg, l[x].bg };
		}
		if (y == term.c.y && term.c.x >= len) {
			f.cy = f.n - 1;
			f.cx = f.x + term.c.x - len;
		}
		freeline(l);
		if (y < 0)
			term.hist[(term.histi + 1 + y + HISTSIZE) % HISTSIZE] = NULL;
		else
			term.line[y] = NULL;
	}

	/* the screen: the end of it if it was full, else it begins where it did */
	if (full || f.n - top > row)
		top = f.n - row;
	top = MAX(MIN(top, f.cy), f.cy - row + 1);
	LIMIT(top, MAX(f.n - f.siz, 0), f.n);

	for (y = 0; y < term.row; y++)
		freeline(term.line[y]);
	for (y = 0; y < HISTSIZE; y++) {
		freeline(term.hist[y]);
		term.hist[y] = NULL;
	}
	n = MIN(top - MAX(f.n - f.siz, 0), HISTSIZE);
	for (y = 0; y < n; y++) {
		term.hist[y] = fitline(f.v[(top - n + y) % f.siz], 0);
		f.v[(top - n + y) % f.siz] = NULL;
	}
	term.histn = n;
	term.histi = MAX(n - 1, 0);
	lines = xrealloc(NULL, row * sizeof(Line));
	f.fill = (Glyph){ ' ', 0, defaultfg, defaultbg };
	for (y = 0; y < row; y++) {
		lines[y] = NULL;
		if (top + y < f.n) {
			lines[y] = fitline(f.v[(top + y) % f.siz], col);
			f.v[(top + y) % f.siz] = NULL;
		}
		if (lines[y] == NULL) {
			lines[y] = newline(col);
			for (x = 0; x < col; x++)
				lines[y][x] = f.fill;
		}
	}
	free(term.line);
	term.line = lines;
	for (y = 0; y < f.siz; y++)
		freeline(f.v[y]);
	free(f.v);

	term.c.y = MIN(MAX(f.cy - top, 0), row - 1);
	term.c.x = f.cx;
	term.c.state &= ~CURSOR_WRAPNEXT;
	if (next && f.cx + 1 < col)
		term.c.x++;
	else if (next && f.cx + 1 == col)
		term.c.state |= CURSOR_WRAPNEXT;
	LIMIT(term.c.x, 0, col - 1);
}

/* cut or filled up; what is gone at the top keeps the cursor on the screen */
static void
resizealt(int col, int row, int y0)
{
	Line *l = xrealloc(NULL, row * sizeof(Line));
	int y, x;

	for (y = 0; y < row; y++) {
		l[y] = newline(col);
		for (x = 0; x < col; x++)
			l[y][x] = y + y0 < term.row && x < term.col ? term.alt[y+y0][x] :
			    (Glyph){ ' ', 0, defaultfg, defaultbg };
		if (l[y][col-1].mode & ATTR_WIDE)
			l[y][col-1] = (Glyph){ ' ', 0, l[y][col-1].fg, l[y][col-1].bg };
	}
	for (y = 0; y < term.row; y++)
		freeline(term.alt[y]);
	free(term.alt);
	term.alt = l;
}

void
tresize(Term *t, int col, int row)
{
	int i, alt, cut = 0;
	TCursor c;

	cur = t;
	if (col < 1 || row < 1 || (col == term.col && row == term.row))
		return;
	selclear(cur);
	alt = IS_SET(MODE_ALTSCREEN);
	c = term.c;
	if (alt) {	/* the main screen has the cursor it was left with */
		cut = MAX(c.y - row + 1, 0);
		term.c = term.saved[0];
		LIMIT(term.c.x, 0, term.col-1);
		LIMIT(term.c.y, 0, term.row-1);
		tswapscreen();
	}
	if (term.row)
		reflow(col, row);
	else {
		term.line = xrealloc(NULL, row * sizeof(Line));
		for (i = 0; i < row; i++) {
			term.line[i] = newline(col);
			term.line[i][0] = term.c.attr;
			for (int x = 1; x < col; x++)
				term.line[i][x] = term.line[i][0];
		}
	}
	resizealt(col, row, cut);

	term.dirty = xrealloc(term.dirty, row * sizeof(*term.dirty));
	term.tabs = xrealloc(term.tabs, col * sizeof(*term.tabs));
	for (i = term.col; i < col; i++)
		term.tabs[i] = i > 0 && i % tabspaces == 0;
	term.col = col;
	term.row = row;
	tsetscroll(0, row-1);
	if (alt) {
		term.saved[0] = term.c;
		tswapscreen();
		term.c = c;
		term.c.y -= cut;
		term.c.state &= ~CURSOR_WRAPNEXT;
	}
	LIMIT(term.c.x, 0, col-1);
	LIMIT(term.c.y, 0, row-1);
	tfulldirt();
}

/* all but the line with the cursor */
void
tclear(Term *t)
{
	Line l;
	int y;

	cur = t;
	selclear(cur);
	term.histn = 0;
	if (!IS_SET(MODE_ALTSCREEN)) {
		l = term.line[0];
		term.line[0] = term.line[term.c.y];
		term.line[term.c.y] = l;
		for (y = 1; y < term.row; y++)
			blank(term.line[y]);
		term.c.y = 0;
	}
	tfulldirt();
}

/*
 * The next one from the selection, up or down, and round; it is selected.
 * Without regard to case. s is in lower case.
 */
int
tfind(Term *t, const Rune *s, int n, int up)
{
	int first, all, at, i, k, y, x, p, step = up ? -1 : 1;
	const Glyph *g;

	cur = t;
	first = TFIRST;
	all = (term.row - first) * term.col;
	if (n == 0)
		return 0;
	at = sel.ob.x != -1 && sel.alt == IS_SET(MODE_ALTSCREEN) ?
	    (sel.nb.y - first) * term.col + sel.nb.x : up ? all : -1;
	for (i = 0; i < all; i++) {
		at = (at + step + all) % all;
		for (p = at, k = 0; p < all; p++) {
			y = p / term.col + first;
			x = p % term.col;
			g = CELL(y, x);
			if (x == 0 && p > at && !(CELL(y-1, term.col-1)->mode & ATTR_WRAP))
				break;
			if (g->mode & ATTR_WDUMMY && k > 0)
				continue;
			if ((g->u < 128 ? (Rune)tolower(g->u) : (Rune)towlower(g->u)) != s[k])
				break;
			if (++k == n) {
				selstart(cur, at % term.col, at / term.col + first, 0);
				selextend(cur, x, y, SEL_REGULAR, 0);
				sel.mode = SEL_READY;
				sel.ne.x = x;
				return 1;
			}
		}
	}
	return 0;
}

/* the pty */

static void
child(const char *dir, char **args, const struct passwd *pw)
{
	static const int sigs[] = { SIGCHLD, SIGHUP, SIGINT, SIGQUIT, SIGTERM, SIGALRM, SIGPIPE };
	char *sh = getenv("SHELL"), *shell[2] = { sh && *sh ? sh : pw->pw_shell[0] ? pw->pw_shell : "/bin/sh" };
	sigset_t none;
	size_t i;

	closefrom(3);
	if ((dir == NULL || chdir(dir) < 0) && chdir(pw->pw_dir) < 0)
		chdir("/");
	unsetenv("COLUMNS");
	unsetenv("LINES");
	unsetenv("TERMCAP");
	setenv("LOGNAME", pw->pw_name, 1);
	setenv("USER", pw->pw_name, 1);
	setenv("SHELL", shell[0], 1);
	setenv("TERM", termname, 1);
	setenv("COLORTERM", "truecolor", 1);
	if (!getenv("LANG") && !getenv("LC_ALL") && !getenv("LC_CTYPE"))
		setenv("LC_CTYPE", "C.UTF-8", 1);
	for (i = 0; i < LEN(sigs); i++)
		signal(sigs[i], SIG_DFL);
	sigemptyset(&none);
	sigprocmask(SIG_SETMASK, &none, NULL);
	if (args == NULL)
		args = shell;
	execvp(args[0], args);
	fprintf(stderr, "%s: %s\nPress Return to close.", args[0], strerror(errno));
	read(0, &i, 1);
	_exit(127);
}

/* the shell in dir, or a program; 0, or -1 and errno */
int
ttynew(Term *t, const char *dir, char **args)
{
	struct winsize w = { .ws_row = t->row, .ws_col = t->col };
	const struct passwd *pw;
	int m;

	errno = ENOENT;
	if ((pw = getpwuid(getuid())) == NULL)
		return -1;
	switch (t->pid = forkpty(&m, NULL, NULL, &w)) {
	case -1:
		return -1;
	case 0:
		child(dir, args, pw);
	}
	fcntl(m, F_SETFD, FD_CLOEXEC);
	fcntl(m, F_SETFL, O_NONBLOCK);
	t->cmdfd = m;
	return 0;
}

/* 1: there may be more, 0: that was all for now, -1: it has ended */
int
ttyread(Term *t)
{
	static char buf[65536];
	ssize_t n;
	int done;

	memcpy(buf, t->rest, t->nrest);
	n = read(t->cmdfd, buf + t->nrest, sizeof(buf) - t->nrest);
	if (n < 0 && (errno == EAGAIN || errno == EINTR))
		return 0;
	if (n <= 0)
		return -1;
	n += t->nrest;
	done = twrite(t, buf, n, 0);
	/* keep any incomplete UTF-8 byte sequence for the next call */
	t->nrest = n - done;
	memcpy(t->rest, buf + done, t->nrest);
	return 1;
}

/* the pty takes little at a time, and nothing while the program does not read */
void
ttyflush(Term *t)
{
	size_t off = 0;
	ssize_t n;

	while (off < t->outn && (n = write(t->cmdfd, t->out + off, t->outn - off)) > 0)
		off += n;
	if (off)
		memmove(t->out, t->out + off, t->outn -= off);
}

static void
ttywriteraw(const char *s, size_t n)
{
	if (term.cmdfd == -1 || n > OUT_MAX - term.outn)
		return;
	term.out = xrealloc(term.out, term.outn + n);
	memcpy(term.out + term.outn, s, n);
	term.outn += n;
	ttyflush(cur);
}

void
ttywrite(Term *t, const char *s, size_t n, int may_echo)
{
	const char *next;

	cur = t;
	if (may_echo && IS_SET(MODE_ECHO))
		twrite(t, s, n, 1);

	if (!IS_SET(MODE_CRLF)) {
		ttywriteraw(s, n);
		return;
	}

	/* This is similar to how the kernel handles ONLCR for ttys */
	while (n > 0) {
		if (*s == '\r') {
			next = s + 1;
			ttywriteraw("\r\n", 2);
		} else {
			next = memchr(s, '\r', n);
			DEFAULT(next, s + n);
			ttywriteraw(s, next - s);
		}
		n -= next - s;
		s = next;
	}
}

void
ttyresize(Term *t, int tw, int th)
{
	struct winsize w = { t->row, t->col, tw, th };

	if (t->cmdfd != -1)
		ioctl(t->cmdfd, TIOCSWINSZ, &w);
}

static int
isurl(Rune u)
{
	return u < 128 ? u > ' ' && u != 0x7f && !strchr("\"<>`{}|\\^", u) : iswalnum(u);
}

/* the http address at x, y, over the ends of wrapped lines */
int
turl(Term *t, int x, int y, char *s, size_t size)
{
	int first, all, at, a, b, p;
	size_t n = 0, open = 0, here = 0, i, from = 0;
	const Glyph *g;

	cur = t;
	first = TFIRST;
	all = (term.row - first) * term.col;
	at = (y - first) * term.col + x;
#define AT(p)		CELL((p) / term.col + first, (p) % term.col)
#define JOINED(p)	((p) % term.col != term.col - 1 || AT(p)->mode & ATTR_WRAP)
	if (!BETWEEN(at, 0, all - 1) || !isurl(AT(at)->u))
		return 0;
	for (a = at; a > 0 && at - a < 2048 && JOINED(a - 1) && isurl(AT(a - 1)->u); a--)
		;
	for (b = at; b < all - 1 && b - at < 2048 && JOINED(b) && isurl(AT(b + 1)->u); b++)
		;
	for (p = a; p <= b && n + UTF_SIZ < size; p++) {
		g = AT(p);
		if (p == at)
			here = n;
		if (!(g->mode & ATTR_WDUMMY))
			n += utf8encode(g->u, s + n);
	}
	s[n] = '\0';
	for (i = 0; i <= here; i++)
		if (!strncmp(s + i, "http://", 7) || !strncmp(s + i, "https://", 8))
			from = i + 1;
	if (from == 0)
		return 0;
	memmove(s, s + from - 1, n -= from - 1);
	for (i = 0; i < n; i++)
		open += s[i] == '(';
	while (n && (strchr(".,;:!?'*]", s[n-1]) || (s[n-1] == ')' && !open)))
		n--;
	s[n] = '\0';
	return n > strlen("https://");
}
