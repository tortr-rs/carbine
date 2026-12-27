/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * The parser by itself: what it must do, then, with an argument, that many
 * megabytes of noise.  Build it with -fsanitize=address,undefined for that.
 */

#include <err.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <glib.h>

#include "st.h"

#define IS(x)	((x) ? (void)0 : errx(1, "test.c:%d: %s", __LINE__, #x))

static uint32_t pal[NCOLOR];

static void put(Term *t, const char *s) { IS(twrite(t, s, strlen(s), 0) == (int)strlen(s)); }

static int
line_is(Term *t, int y, const char *want)
{
	char s[1024];
	size_t n = 0;
	int x;

	for (x = 0; x < tlinelen(t, y); x++)
		if (!(TLINEOF(t, y)[x].mode & ATTR_WDUMMY))
			n += utf8encode(TLINEOF(t, y)[x].u, s + n);
	s[n] = 0;
	if (strcmp(s, want) != 0)
		warnx("line %d is \"%s\", not \"%s\"", y, s, want);
	return strcmp(s, want) == 0;
}

static void
basics(void)
{
	Term *t = tnew(20, 5, pal);
	char s[256], *p;
	int i, fd[2];
	Rune u[] = { 'o', 'n', 'e' };

	put(t, "one\r\ntwo\033[1;31mred\033[0m\033[4;1Hfour");
	IS(line_is(t, 0, "one") && line_is(t, 1, "twored") && line_is(t, 3, "four"));
	IS(t->line[1][3].fg == 1 && t->line[1][3].mode == ATTR_BOLD && t->line[1][2].fg == defaultfg);
	put(t, "\033[2J\033[H\033[38;2;1;2;3mx\033[48;5;200my\033[m");
	IS(tcolor(t, t->line[0][0].fg) == 0x010203 && t->line[0][1].bg == 200);
	put(t, "\033[2J\033[He\314\201 \346\227\245\346\234\254 \342\224\200");
	IS(line_is(t, 0, "\303\251 \346\227\245\346\234\254 \342\224\200") && t->c.x == 8);

	/* wrapped lines, wider and back */
	put(t, "\033c");
	put(t, "0123456789abcdefghijklmnopqrstuvwxyz\r\n");
	for (i = 0; i < 10; i++)
		put(t, "line\r\n");
	put(t, "end");
	IS(t->histn == 8 && line_is(t, -8, "0123456789abcdefghij") && line_is(t, 4, "end") && t->c.x == 3);
	tresize(t, 40, 5);
	IS(t->histn == 7 && line_is(t, -7, "0123456789abcdefghijklmnopqrstuvwxyz") && t->c.x == 3 && t->c.y == 4);
	tresize(t, 10, 5);
	IS(t->histn == 10 && line_is(t, -10, "0123456789") && line_is(t, -7, "uvwxyz") && line_is(t, 4, "end"));
	tresize(t, 20, 8);
	IS(t->histn == 5 && line_is(t, 7, "end") && t->c.y == 7);

	/* find, select, addresses */
	put(t, "\r\none two one");
	IS(tfind(t, u, 3, 1) && t->sel.nb.x == 8 && tfind(t, u, 3, 1) && t->sel.nb.x == 0);
	p = getsel(t);
	IS(p && strcmp(p, "one") == 0);
	free(p);
	put(t, "\r\n(https://chamesle.org/a), http://b.c/\r\n");
	IS(t->c.y == 7 && turl(t, 5, 5, s, sizeof s) && strcmp(s, "https://chamesle.org/a") == 0);
	IS(turl(t, 10, 6, s, sizeof s) && strcmp(s, "http://b.c/") == 0 && !turl(t, 5, 6, s, sizeof s));
	selstart(t, 0, 4, SNAP_WORD);
	put(t, "\r\n\r\n");
	p = getsel(t);
	IS(p && strcmp(p, "one") == 0);		/* it went up with its line */
	free(p);

	/* the other screen leaves this one alone */
	i = t->histn;
	put(t, "\033[?1049h\033[2J\033[Hvi\r\n\n\n\n\n\n\n\n\n\n");
	tresize(t, 12, 6);
	put(t, "\033[?1049l");
	IS(t->histn >= i && !(t->mode & MODE_ALTSCREEN));

	/* what comes from outside is data */
	put(t, "\033]0;ti\ntle\001\007");
	IS(strcmp(t->title, "ti tle ") == 0);
	put(t, "\033]2;");
	for (i = 0; i < 1000; i++)
		put(t, "\342\202\254");
	put(t, "\033\\");
	IS(strlen(t->title) < sizeof t->title && g_utf8_validate(t->title, -1, NULL));
	IS(pipe(fd) == 0);
	t->cmdfd = fd[1];
	put(t, "\033]52;c;aGVsbG8=\007\033]52;c;?\007\033[6n");
	i = read(fd[0], s, sizeof s);
	IS(i == 6 && s[0] == '\033' && s[5] == 'R');	/* the place of the cursor, and nothing for 52 */
	put(t, "\033]4;1;rgb:12/34/56\007\033]4;1;?\007");
	i = read(fd[0], s, sizeof s);
	IS(tcolor(t, 1) == 0x123456 && i > 0 && memmem(s, i, "1212/3434/5656", 14));
	close(fd[0]);

	tclear(t);
	IS(t->histn == 0 && t->c.y == 0);
	tfree(t);
}

static uint32_t seed = 1;

static uint32_t
rnd(uint32_t n)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed % n;
}

static void
noise(size_t mb)
{
	static const char *const bits[] = { "\033[", "\033]", "\033P", "\033[?", "\033#8", "\033(0", "\033(B", "\033M", "\033D",
	    "\0337", "\0338", "\033c", "\033%@", "\033%G", "\016", "\017", "\007", "\033\\", "\r\n", "\033[?1049h", "\033[?1049l",
	    "\033[?6h", "\033[4h", "\033[4l", "\033[12l", "\033[20h", "38;2;", "38;5;", "48;", "65535", "2147483647", "-1", "99999999999999",
	    ";;;;;;;;;;;;;;;;38", "\346\227\245", "\360\237\230\200", "\314\201", "\033]4;1;", "\033]104", "\033]0;", "rgb:f/f/f" };
	static const char finals[] = "@ABCDEFGHIJKLMPSTXZ`abcdefghlmnrstu q";
	static char buf[65536];
	Term *t = tnew(80, 24, pal);
	size_t done, n, k;
	Rune u[2];
	char s[300];
	int rest, used;

	for (done = 0; done < mb << 20; done += n) {
		for (n = 0; n < sizeof buf - 64; )
			if (rnd(4) == 0) {
				const char *b = bits[rnd(LEN(bits))];
				k = strlen(b);
				memcpy(buf + n, b, k);
				n += k;
			} else if (rnd(3) == 0)
				buf[n++] = finals[rnd(sizeof finals - 1)];
			else if (rnd(3) == 0)
				n += snprintf(buf + n, 8, "%u;", rnd(300));
			else
				buf[n++] = rnd(8) ? ' ' + rnd(95) : rnd(256);
		for (used = 0; used < (int)n; used += k) {
			k = rnd(4096) + 8;	/* the macros count twice */
			rest = twrite(t, buf + used, MIN(k, n - used), 0);
			k = MAX(rest, 1);
			if (rnd(4) == 0)
				tresize(t, 1 + rnd(rnd(8) ? 200 : 4), 1 + rnd(rnd(8) ? 70 : 3));
			if (rnd(4) == 0) {
				selstart(t, rnd(t->col), (int)rnd(t->row + (t->mode & MODE_ALTSCREEN ? 0 : t->histn)) -
				    (t->mode & MODE_ALTSCREEN ? 0 : t->histn), rnd(3));
				selextend(t, rnd(t->col), rnd(t->row), 1 + rnd(2), 0);
				if (rnd(64) == 0)
					free(getsel(t));
			}
			if (rnd(256) == 0) {
				u[0] = 'a' + rnd(26);
				u[1] = 'a' + rnd(26);
				tfind(t, u, 1 + rnd(2), rnd(2));
			}
			if (rnd(16) == 0)
				turl(t, rnd(t->col), rnd(t->row), s, sizeof s);
			if (rnd(4096) == 0)
				tclear(t);
		}
		IS(t->c.x >= 0 && t->c.x < t->col && t->c.y >= 0 && t->c.y < t->row);
	}
	tfree(t);
	printf("%zu MB of noise: ok\n", mb);
}

int
main(int argc, char **argv)
{
	if (setlocale(LC_CTYPE, "C.UTF-8") == NULL)
		errx(1, "no C.UTF-8");
	basics();
	puts("terminal: ok");
	if (argc > 1)
		noise(atoi(argv[1]));
	return 0;
}
