/* See LICENSE for license details. */

#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>

/* macros */
#undef MIN
#undef MAX
#define MIN(a, b)		((a) < (b) ? (a) : (b))
#define MAX(a, b)		((a) < (b) ? (b) : (a))
#define LEN(a)			(sizeof(a) / sizeof(a)[0])
#define BETWEEN(x, a, b)	((a) <= (x) && (x) <= (b))
#define DEFAULT(a, b)		(a) = (a) ? (a) : (b)
#define LIMIT(x, a, b)		(x) = (x) < (a) ? (a) : (x) > (b) ? (b) : (x)
#define MODBIT(x, set, bit)	((set) ? ((x) |= (bit)) : ((x) &= ~(bit)))

#define TRUECOLOR(r,g,b)	(1 << 24 | (r) << 16 | (g) << 8 | (b))
#define IS_TRUECOL(x)		(1 << 24 & (x))

/* Arbitrary sizes */
#define UTF_SIZ       4
#define ESC_BUF_SIZ   (128*UTF_SIZ)
#define ESC_ARG_SIZ   16
#define STR_BUF_SIZ   ESC_BUF_SIZ
#define STR_BUF_MAX   (256*1024)
#define STR_ARG_SIZ   ESC_ARG_SIZ
#define HISTSIZE      10000   /* lines of scrollback; each costs ram once it is used */
#define OUT_MAX       (32*1024*1024)

enum glyph_attribute {
	ATTR_NULL       = 0,
	ATTR_BOLD       = 1 << 0,
	ATTR_FAINT      = 1 << 1,
	ATTR_ITALIC     = 1 << 2,
	ATTR_UNDERLINE  = 1 << 3,
	ATTR_BLINK      = 1 << 4,
	ATTR_REVERSE    = 1 << 5,
	ATTR_INVISIBLE  = 1 << 6,
	ATTR_STRUCK     = 1 << 7,
	ATTR_WRAP       = 1 << 8,
	ATTR_WIDE       = 1 << 9,
	ATTR_WDUMMY     = 1 << 10,
	ATTR_BOLD_FAINT = ATTR_BOLD | ATTR_FAINT,
};

enum selection_mode {
	SEL_IDLE = 0,
	SEL_EMPTY = 1,
	SEL_READY = 2
};

enum selection_type {
	SEL_REGULAR = 1,
	SEL_RECTANGULAR = 2
};

enum selection_snap {
	SNAP_WORD = 1,
	SNAP_LINE = 2
};

enum term_mode {
	MODE_WRAP        = 1 << 0,
	MODE_INSERT      = 1 << 1,
	MODE_ALTSCREEN   = 1 << 2,
	MODE_CRLF        = 1 << 3,
	MODE_ECHO        = 1 << 4,
	MODE_UTF8        = 1 << 6,
};

enum win_mode {
	MODE_APPKEYPAD   = 1 << 2,
	MODE_MOUSEBTN    = 1 << 3,
	MODE_MOUSEMOTION = 1 << 4,
	MODE_REVERSE     = 1 << 5,
	MODE_KBDLOCK     = 1 << 6,
	MODE_HIDE        = 1 << 7,
	MODE_APPCURSOR   = 1 << 8,
	MODE_MOUSESGR    = 1 << 9,
	MODE_FOCUS       = 1 << 13,
	MODE_MOUSEX10    = 1 << 14,
	MODE_MOUSEMANY   = 1 << 15,
	MODE_BRCKTPASTE  = 1 << 16,
	MODE_MOUSE       = MODE_MOUSEBTN|MODE_MOUSEMOTION|MODE_MOUSEX10\
	                  |MODE_MOUSEMANY,
};

/* after the 256 colours */
enum { defaultcs = 256, defaultrcs, defaultfg, defaultbg, NCOLOR };

typedef unsigned char uchar;
typedef unsigned int uint;

typedef uint_least32_t Rune;

typedef struct {
	Rune u;           /* character code */
	uint mode;        /* attribute flags */
	uint32_t fg;      /* foreground  */
	uint32_t bg;      /* background  */
} Glyph;

typedef Glyph *Line;

typedef struct {
	Glyph attr; /* current char attributes */
	int x;
	int y;
	char state;
} TCursor;

typedef struct {
	int mode;
	int type;
	int snap;
	/*
	 * Selection variables:
	 * nb – normalized coordinates of the beginning of the selection
	 * ne – normalized coordinates of the end of the selection
	 * ob – original coordinates of the beginning of the selection
	 * oe – original coordinates of the end of the selection
	 * y counts from the top of the screen: the scrollback is below 0
	 */
	struct {
		int x, y;
	} nb, ne, ob, oe;

	int alt;
} Selection;

/* CSI Escape sequence structs */
/* ESC '[' [[ [<priv>] <arg> [;]] <mode> [<mode>]] */
typedef struct {
	char buf[ESC_BUF_SIZ]; /* raw string */
	size_t len;            /* raw string length */
	char priv;
	int arg[ESC_ARG_SIZ];
	int narg;              /* nb of args */
	char mode[2];
} CSIEscape;

/* STR Escape sequence structs */
/* ESC type [[ [<priv>] <arg> [;]] <mode>] ESC '\' */
typedef struct {
	char type;             /* ESC type ... */
	char *buf;             /* allocated raw string */
	size_t siz;            /* allocation size */
	size_t len;            /* raw string length */
	char *args[STR_ARG_SIZ];
	int narg;              /* nb of args */
} STREscape;

/* A terminal: the screen, and all st had in globals */
typedef struct {
	int row;      /* nb row */
	int col;      /* nb col */
	Line *line;   /* screen */
	Line *alt;    /* alternate screen */
	Line *hist;   /* history buffer, a ring of HISTSIZE; NULL where not used yet */
	int histi;    /* index of the newest line in it */
	int histn;    /* lines in it */
	uint pushed;  /* lines that ever went there */
	int *dirty;   /* dirtyness of lines */
	TCursor c;    /* cursor */
	TCursor saved[2];
	int top;      /* top    scroll limit */
	int bot;      /* bottom scroll limit */
	int mode;     /* terminal mode flags */
	int win;      /* those of the window */
	int esc;      /* escape state flags */
	char trantbl[4]; /* charset table translation */
	int charset;  /* current charset */
	int icharset; /* selected charset for sequence */
	int *tabs;
	Rune lastc;   /* last printed char outside of sequence, 0 if control */

	Selection sel;
	CSIEscape csi;
	STREscape str;

	int cmdfd;    /* the pty, or -1 */
	pid_t pid;
	char rest[UTF_SIZ];	/* the start of a character, for the next read */
	int nrest;
	char *out;    /* not yet taken by the pty */
	size_t outn;

	char title[256];
	int cursor;   /* shape, as DECSCUSR has it */
	int bell;     /* it rang */
	const uint32_t *pal;	/* NCOLOR colours, 0xrrggbb */
	uint32_t own[NCOLOR];	/* TRUECOLOR, or 0: that of pal */
} Term;

/* y from -t->histn to t->row - 1 */
#define TLINEOF(t, y)	((y) < 0 ? (t)->hist[((t)->histi + 1 + (y) + HISTSIZE) % HISTSIZE] : (t)->line[y])
/* Before each line is how much of it was ever written to; from there on it is blank.
 * One in the scrollback is no longer than that. */
#define USED(l)		((l)[-1].u)
#define ROOM(l)		((l)[-1].fg)
#define TCELL(l, x)	((Rune)(x) < USED(l) ? &(l)[x] : &tblank)
extern const Glyph tblank;

Term *tnew(int, int, const uint32_t *);
void tfree(Term *);
void tresize(Term *, int, int);
void tclear(Term *);
int tattrset(Term *, int);
int tlinelen(Term *, int);
int twrite(Term *, const char *, int, int);
uint32_t tcolor(Term *, uint32_t);

int ttynew(Term *, const char *, char **);
int ttyread(Term *);
void ttyresize(Term *, int, int);
void ttywrite(Term *, const char *, size_t, int);
void ttyflush(Term *);

void selclear(Term *);
void selstart(Term *, int, int, int);
void selextend(Term *, int, int, int, int);
int selected(Term *, int, int);
int tfind(Term *, const Rune *, int, int);
char *getsel(Term *);

size_t utf8encode(Rune, char *);
size_t utf8decode(const char *, Rune *, size_t);
int turl(Term *, int, int, char *, size_t);

/* proc.c */
pid_t proc_group(Term *);
void proc_name(Term *, char *, size_t);
const char *proc_dir(Term *);
