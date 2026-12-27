/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Bluetooth: on and off, keyboards and mice.  CARBINE_BT names a directory with
 * stand-ins for hccontrol and doas, CARBINE_BTCONF one for /etc/bluetooth.
 */

#include <sys/sysctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bt.h"
#include "settings.h"

#define nitems(a)	(int)(sizeof(a) / sizeof((a)[0]))

static struct btdev known[16], near[16];
static int nknown, nnear, on, unit, naming, tried, fd = -1;
static struct kw *klist, *nlist, *status;
static char node[16], out[8192];
static size_t nout;

static const char *
cmd(const char *name)
{
	static char path[2][1024];
	static int n;
	const char *dir = getenv("CARBINE_BT");

	if (!dir)
		return name;
	n ^= 1;
	snprintf(path[n], sizeof *path, "%s/%s", dir, name);
	return path[n];
}

/* the first ubt there is, or -1 */
static int
adapter(void)
{
	char name[32], desc[128];
	size_t n;
	int i;

	if (getenv("CARBINE_BT"))
		return 0;
	for (i = 0; i < 4; i++) {
		snprintf(name, sizeof name, "dev.ubt.%d.%%desc", i);
		n = sizeof desc;
		if (sysctlbyname(name, desc, &n, NULL, 0) == 0)
			return i;
	}
	return -1;
}

/* without a password if doas allows it, else in a window that can ask */
static void
root(char *const argv[])
{
	char *v[16] = { (char *)cmd("doas"), "-n" };
	int i;

	for (i = 0; argv[i] && i + 3 < nitems(v); i++)
		v[i + 2] = argv[i];
	v[i + 2] = NULL;
	if (capture(v, NULL, 0))
		return;
	v[1] = (char *)cmd("doas");
	terminal(v + 1);
}

static void
script(const char *what, const char *addr, const char *pin)
{
	const char *dir = getenv("CARBINE_BTCONF");
	char h[1024], d[1024];

	if (!dir)
		dir = "/etc/bluetooth";
	snprintf(h, sizeof h, "%s/hcsecd.conf", dir);
	snprintf(d, sizeof d, "%s/bthidd.conf", dir);
	root((char *[]){ "/bin/sh", "-c", (char *)what, "bluetooth", (char *)addr, (char *)pin, h, d, NULL });
}

/* the names are ours to remember: the root's files get only addresses */
static const char *
named(const char *addr)
{
	char key[32];
	const char *s;

	snprintf(key, sizeof key, "bt.%s", addr);
	return (s = k_conf(key)) ? s : addr;
}

static void
dev_cell(struct kw *w, int row, int col, struct kcell *c)
{
	const struct btdev *d = w == klist ? &known[row] : &near[row];

	if (col == 0)
		snprintf(c->text, sizeof c->text, "%s", w == klist ? named(d->addr) :
		    d->name[0] ? d->name : d->addr);
	else
		snprintf(c->text, sizeof c->text, "%s", w == klist ? d->addr :
		    d->kind == BT_MOUSE ? "Mouse" : d->kind == BT_KEYBOARD ? "Keyboard" : "Keyboard, mouse");
}

static const struct kcol known_cols[] = { { "My devices", 300 }, { "Address" }, {0} };
static const struct kcol near_cols[] = { { "Near", 300 }, { "Kind" }, {0} };
static const struct klist known_ops = { .cols = known_cols, .cell = dev_cell };
static const struct klist near_ops = { .cols = near_cols, .cell = dev_cell };

static void
read_known(void)
{
	const char *dir = getenv("CARBINE_BTCONF");
	char path[1024], s[16384];
	size_t n = 0;
	FILE *f;

	snprintf(path, sizeof path, "%s/bthidd.conf", dir ? dir : "/etc/bluetooth");
	if ((f = fopen(path, "r"))) {
		n = fread(s, 1, sizeof s - 1, f);
		fclose(f);
	}
	s[n] = 0;
	nknown = bt_known(s, known, nitems(known));
}

/*
 * Searching takes a quarter of a minute: an inquiry, then a name for each one
 * found, each a program whose output is waited for in the loop.
 */
static void step(void);

static void
answer(int f, void *u)
{
	ssize_t r = read(f, out + nout, sizeof out - 1 - nout);

	if (r > 0 && (nout += r) < sizeof out - 1)
		return;
	k_unwatch(f);
	close(f);
	fd = -1;
	out[nout] = 0;
	if (naming < 0) {
		int done = strstr(out, "Inquiry complete") != NULL;

		/* raw HCI may be root's alone */
		if (!done && !tried++) {
			step();
			return;
		}
		nnear = bt_inquiry(out, near, nitems(near));
		if (!done) {
			if (status)
				k_label_set(status, "The search failed: hccontrol needs doas without a password here.");
			return;
		}
	} else
		bt_name(out, near[naming].name, sizeof near->name);
	naming++;
	if (nlist)
		k_list_rows(nlist, nnear);
	if (naming < nnear)
		step();
	else if (status)
		k_label_set(status, nnear ? "" : "No keyboard or mouse found.  Is it waiting to be paired?");
}

static void
step(void)
{
	char *v[10];
	int n = 0;

	if (naming < 0 && tried) {
		v[n++] = (char *)cmd("doas");
		v[n++] = "-n";
	}
	v[n++] = (char *)cmd("hccontrol");
	v[n++] = "-N";
	v[n++] = "-n";
	v[n++] = node;
	v[n++] = naming < 0 ? "inquiry" : "remote_name_request";
	if (naming >= 0)
		v[n++] = near[naming].addr;
	v[n] = NULL;
	nout = 0;
	if ((fd = spawn_reading(v)) >= 0)
		k_watch(fd, answer, NULL);
}

static void
search(struct kw *w)
{
	if (fd >= 0)
		return;
	naming = -1;
	tried = 0;
	nnear = 0;
	k_list_rows(nlist, 0);
	k_label_set(status, "Searching…");
	step();
}

static void
paired(int n, void *u)
{
	struct btdev *d = u;
	const char *pin = strchr(d->name, '\n');
	char key[32];

	if (n != 0 || !pin)
		return;
	snprintf(key, sizeof key, "bt.%s", d->addr);
	d->name[pin - d->name] = 0;
	if (d->name[0])
		k_confset(key, d->name);
	script(bt_pair, d->addr, pin + 1);
	reshow();
}

static void
pair(struct kw *w)
{
	static const char *const b[] = { "Pair", "Cancel", NULL };
	static struct btdev d;		/* name and, after a newline, the PIN */
	char text[256], pin[8] = "0000";
	int i = k_list_next(nlist, -1);

	if (i < 0 || i >= nnear || !bt_addr(near[i].addr))
		return;
	d = near[i];
	if (d.kind & BT_KEYBOARD) {
		snprintf(pin, sizeof pin, "%06u", arc4random_uniform(1000000));
		snprintf(text, sizeof text, "Press Pair, then type %s on the keyboard and press Return.", pin);
	} else
		snprintf(text, sizeof text, "Leave the mouse waiting to be paired.");
	snprintf(d.name + strlen(d.name), sizeof d.name - strlen(d.name), "\n%s", pin);
	k_alert(win, "Pair this device?", text, b, paired, &d);
}

static void
forget(struct kw *w)
{
	int i = k_list_next(klist, -1);
	char key[32];

	if (i < 0 || i >= nknown)
		return;
	snprintf(key, sizeof key, "bt.%s", known[i].addr);
	k_confset(key, NULL);
	script(bt_forget, known[i].addr, "");
	reshow();
}

static int
powered(void)
{
	return capture((char *[]){ (char *)cmd("hccontrol"), "-n", node, "read_bd_addr", NULL }, NULL, 0);
}

static void
power(struct kw *w)
{
	char ubt[8];

	snprintf(ubt, sizeof ubt, "ubt%d", unit);
	root((char *[]){ "/etc/rc.d/bluetooth", k_checked(w) ? "onestart" : "onestop", ubt, NULL });
	reshow();
}

static void
watch(void)
{
	if (adapter() != unit || (unit >= 0 && powered() != on))
		reshow();
}

/* the widgets are gone; a search that runs goes on, with nothing to show */
static void left(struct kw *w) { klist = nlist = status = NULL; }

struct kw *
bluetooth_pane(void)
{
	struct kw *col = k_col(8, 12), *row = k_row(8, 0), *end;

	refresh(3000, watch);
	if ((unit = adapter()) < 0) {
		k_add(col, k_label("No Bluetooth adapter was found.", 0), 0);
		return col;
	}
	snprintf(node, sizeof node, "ubt%dhci", unit);
	on = powered();
	k_add(col, k_check("Bluetooth is on", on, power, NULL), 0);
	if (!on)
		return col;
	end = k_add(col, k_new(sizeof *end), 0);
	end->free = left;
	klist = k_list(&known_ops, KLIST, NULL);
	k_add(col, k_scroll(klist), 1);
	k_add(row, k_space(0), 1);
	k_add(row, button("Forget", forget, NULL), 0);
	k_add(col, row, 0);
	nlist = k_list(&near_ops, KLIST, NULL);
	k_add(col, k_scroll(nlist), 1);
	row = k_row(8, 0);
	status = k_add(row, k_label(fd >= 0 ? "Searching…" : "Keyboards and mice.", KDIM), 1);
	k_add(row, button("Search", search, NULL), 0);
	k_add(row, button("Pair…", pair, NULL), 0);
	k_add(col, row, 0);
	read_known();
	k_list_rows(klist, nknown);
	k_list_rows(nlist, fd >= 0 && naming < 0 ? 0 : nnear);
	return col;
}
