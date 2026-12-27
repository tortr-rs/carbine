/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Printers, through the programs of CUPS.  CARBINE_CUPS names a directory with
 * stand-ins for them.
 */

#include <sys/wait.h>
#include <cairo-pdf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bt.h"
#include "cups.h"
#include "settings.h"

#define nitems(a)	(int)(sizeof(a) / sizeof((a)[0]))

static struct printer printers[32];
static struct job jobs[64];
static struct device devices[32];
static int nprinters, njobs, ndevices, adding, running, installed;
static struct kw *plist, *jlist, *dlist, *status;

static char *
cmd(const char *name)
{
	static char path[4][1024];
	static int n;
	const char *dir = getenv("CARBINE_CUPS");

	if (!dir)
		return (char *)name;
	n = (n + 1) % 4;
	snprintf(path[n], sizeof *path, "%s/%s", dir, name);
	return path[n];
}

/* as we are; if CUPS will not have it, as root in a window that can ask */
static void
admin(char *const argv[])
{
	char *v[16] = { "doas" };
	int i;

	if (capture(argv, NULL, 0))
		return;
	for (i = 0; argv[i] && i + 2 < nitems(v); i++)
		v[i + 1] = argv[i];
	v[i + 1] = NULL;
	terminal(v);
}

/* the list and the jobs */

static void
printer_cell(struct kw *w, int row, int col, struct kcell *c)
{
	struct printer *p = &printers[row];

	if (col == 0)
		snprintf(c->text, sizeof c->text, "%s%s", p->name, p->def ? "  (default)" : "");
	else
		snprintf(c->text, sizeof c->text, "%s", col == 1 ? p->state : p->uri);
}

static void
job_cell(struct kw *w, int row, int col, struct kcell *c)
{
	snprintf(c->text, sizeof c->text, "%s",
	    col == 0 ? jobs[row].id : col == 1 ? jobs[row].owner : jobs[row].size);
}

static const struct kcol printer_cols[] = { { "Printer", 220 }, { "State", 80 }, { "Address" }, {0} };
static const struct kcol job_cols[] = { { "Job", 260 }, { "Owner", 140 }, { "Size" }, {0} };
static const struct klist printer_ops = { .cols = printer_cols, .cell = printer_cell };
static const struct klist job_ops = { .cols = job_cols, .cell = job_cell };

/* new rows, the same ones still chosen */
static void
read_cups(void)
{
	static char a[8192], b[1024], c[8192];
	struct printer was[32];
	struct job wasjobs[64];
	char name[128] = "", id[144] = "";
	int n = nprinters, nj = njobs, i;

	if ((i = k_list_next(plist, -1)) >= 0 && i < nprinters)
		strcpy(name, printers[i].name);
	if ((i = k_list_next(jlist, -1)) >= 0 && i < njobs)
		strcpy(id, jobs[i].id);
	memcpy(was, printers, sizeof was);
	memcpy(wasjobs, jobs, sizeof wasjobs);
	memset(printers, 0, sizeof printers);
	memset(jobs, 0, sizeof jobs);
	capture((char *[]){ cmd("lpstat"), "-p", NULL }, a, sizeof a);
	capture((char *[]){ cmd("lpstat"), "-d", NULL }, b, sizeof b);
	capture((char *[]){ cmd("lpstat"), "-v", NULL }, c, sizeof c);
	nprinters = cups_printers(a, b, c, printers, nitems(printers));
	capture((char *[]){ cmd("lpstat"), "-o", NULL }, a, sizeof a);
	njobs = cups_jobs(a, jobs, nitems(jobs));
	if (n != nprinters || memcmp(was, printers, sizeof was)) {
		k_list_rows(plist, nprinters);
		for (i = 0; i < nprinters; i++)
			if (strcmp(printers[i].name, name) == 0)
				k_list_go(plist, i);
		k_label_set(status, nprinters ? "" : "No printers yet.");
	}
	if (nj != njobs || memcmp(wasjobs, jobs, sizeof wasjobs)) {
		k_list_rows(jlist, njobs);
		for (i = 0; i < njobs; i++)
			if (strcmp(jobs[i].id, id) == 0)
				k_list_go(jlist, i);
	}
}

static struct printer *
chosen(void)
{
	int i = k_list_next(plist, -1);

	return i >= 0 && i < nprinters ? &printers[i] : NULL;
}

static void
make_default(struct kw *w)
{
	struct printer *p = chosen();

	/* one's own default: nothing to ask root */
	if (p && !capture((char *[]){ cmd("lpoptions"), "-d", p->name, NULL }, NULL, 0))
		tell("It did not become the default", p->name);
	if (p)
		read_cups();
}

static void
remove_printer(struct kw *w)
{
	struct printer *p = chosen();

	if (!p)
		return;
	admin((char *[]){ cmd("lpadmin"), "-x", p->name, NULL });
	read_cups();
}

static void
cancel_job(struct kw *w)
{
	int i = k_list_next(jlist, -1);

	if (i < 0 || i >= njobs)
		return;
	admin((char *[]){ cmd("cancel"), jobs[i].id, NULL });
	read_cups();
}

/* CUPS brings no test page of its own any more */
static void
test_page(struct kw *w)
{
	static const double colour[][3] = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, .7, 0 }, { 0, 0, 1 },
	    { 0, .8, .8 }, { .8, 0, .8 }, { 1, .9, 0 } };
	struct printer *p = chosen();
	const char *run = getenv("XDG_RUNTIME_DIR");
	char file[1024];
	cairo_surface_t *s;
	cairo_t *cr;
	int i;

	if (!p)
		return;
	snprintf(file, sizeof file, "%s/carbine-test-page.pdf", run ? run : "/tmp");
	s = cairo_pdf_surface_create(file, 595, 842);		/* A4 */
	cr = cairo_create(s);
	cairo_set_font_size(cr, 24);
	cairo_move_to(cr, 72, 100);
	cairo_show_text(cr, "Chamesle test page");
	cairo_set_font_size(cr, 12);
	cairo_move_to(cr, 72, 130);
	cairo_show_text(cr, p->name);
	for (i = 0; i < nitems(colour); i++) {
		cairo_set_source_rgb(cr, colour[i][0], colour[i][1], colour[i][2]);
		cairo_rectangle(cr, 72 + i * 64, 170, 64, 64);
		cairo_fill(cr);
	}
	for (i = 0; i < 64; i++) {
		cairo_set_source_rgb(cr, i / 63., i / 63., i / 63.);
		cairo_rectangle(cr, 72 + i * 7, 250, 7, 32);
		cairo_fill(cr);
	}
	cairo_destroy(cr);
	cairo_surface_destroy(s);
	if (!capture((char *[]){ cmd("lp"), "-d", p->name, file, NULL }, NULL, 0))
		tell("The test page was not sent", p->name);
	unlink(file);		/* lp has its copy */
	read_cups();
}

/* finding one: lpinfo takes seconds, so it is not waited for */

static char found[32768];
static size_t nfound;
static int looking = -1;

static void
device_cell(struct kw *w, int row, int col, struct kcell *c)
{
	struct device *d = &devices[row];

	snprintf(c->text, sizeof c->text, "%s", col ? d->uri : d->info[0] ? d->info : d->make);
}

static const struct kcol device_cols[] = { { "Printer", 260 }, { "Address" }, {0} };
static const struct klist device_ops = { .cols = device_cols, .cell = device_cell };

static void
looked(int fd, void *u)
{
	ssize_t r = read(fd, found + nfound, sizeof found - 1 - nfound);

	if (r > 0 && (nfound += r) < sizeof found - 1)
		return;
	k_unwatch(fd);
	close(fd);
	looking = -1;
	found[nfound] = 0;
	ndevices = cups_devices(found, devices, nitems(devices));
	if (adding && dlist) {
		k_list_rows(dlist, ndevices);
		k_label_set(status, ndevices ? "Choose a printer." :
		    "None was found.  Is it switched on and plugged in, or on this network?");
	}
}

static void
look(void)
{
	char *v[] = { cmd("lpinfo"), "--timeout", "8", "-l", "-v", NULL };

	if (looking >= 0)
		return;
	nfound = 0;
	if ((looking = spawn_reading(v)) >= 0)
		k_watch(looking, looked, NULL);
}

/* the first model that lpinfo offers for these words */
static int
model(const char *how, const char *what, char *out, size_t n)
{
	char s[4096];

	if (!*what || strcmp(what, "Unknown") == 0 ||
	    !capture((char *[]){ cmd("lpinfo"), (char *)how, (char *)what, "-m", NULL }, s, sizeof s))
		return 0;
	s[strcspn(s, " \n")] = 0;
	snprintf(out, n, "%s", s);
	return *out != 0;
}

static void
add_printer(struct kw *w)
{
	int i = k_list_next(dlist, -1);
	struct device *d;
	char name[128], m[512];

	if (i < 0 || i >= ndevices)
		return;
	d = &devices[i];
	if (cups_driverless(d->uri))
		strcpy(m, "everywhere");
	else if (!model("--device-id", d->id, m, sizeof m) &&
	    !model("--make-and-model", d->make, m, sizeof m)) {
		tell("There is no driver for this printer", "mag may have one: look for its maker.");
		return;
	}
	cups_name(d->info[0] ? d->info : d->make, printers, nprinters, name);
	admin((char *[]){ cmd("lpadmin"), "-p", name, "-E", "-v", d->uri, "-m", m, NULL });
	adding = 0;
	reshow();
}

/* the list is gone, while lpinfo may still be at it */
static void left(struct kw *w) { dlist = NULL; }

static void go_add(struct kw *w) { adding = 1; reshow(); }
static void go_back(struct kw *w) { adding = 0; reshow(); }

static int
have_cups(void)
{
	/* cupsd is root's to run, so only that it is there */
	return access(getenv("CARBINE_CUPS") ? cmd("cupsd") : "/usr/local/sbin/cupsd", F_OK) == 0;
}

/* mag asks before it does; cups-filters turns pages into what printers take */
static void
install(struct kw *w)
{
	const char *mag = getenv("CARBINE_MAG");

	terminal((char *[]){ "doas", (char *)(mag ? mag : "mag"), "install", "cups", "cups-filters", NULL });
}

static void
start(struct kw *w)
{
	terminal((char *[]){ "doas", "sh", "-c", (char *)cups_start, NULL });
}

static void
watch(void)
{
	char s[64];

	if (have_cups() != installed)
		reshow();
	else if (!capture((char *[]){ cmd("lpstat"), "-r", NULL }, s, sizeof s) || strstr(s, "not running")) {
		if (running)
			reshow();
	} else if (!running)
		reshow();
	else if (!adding)
		read_cups();
}

struct kw *
printers_pane(void)
{
	struct kw *col = k_col(8, 12), *row = k_row(8, 0);
	char s[64];

	plist = jlist = dlist = NULL;
	running = capture((char *[]){ cmd("lpstat"), "-r", NULL }, s, sizeof s) && !strstr(s, "not running");
	refresh(3000, watch);
	if (!(installed = have_cups())) {
		k_add(col, k_label("Printing needs CUPS, which is not installed.", 0), 0);
		k_add(row, button("Install CUPS…", install, NULL), 0);
		k_add(col, row, 0);
		return col;
	}
	if (!running) {
		k_add(col, k_label("The printing service of CUPS is not running.", 0), 0);
		k_add(row, button("Start Printing…", start, NULL), 0);
		k_add(col, row, 0);
		return col;
	}
	status = k_label("", 0);
	if (adding) {
		k_add(col, status, 0);
		struct kw *end = k_add(col, k_new(sizeof *end), 0);

		end->free = left;
		dlist = k_list(&device_ops, KLIST, NULL);
		k_add(col, k_scroll(dlist), 1);
		k_add(row, button("Back", go_back, NULL), 0);
		k_add(row, k_space(0), 1);
		k_add(row, button("Add", add_printer, NULL), 0);
		k_add(col, row, 0);
		k_label_set(status, "Looking for printers…");
		ndevices = 0;
		look();
		return col;
	}
	k_add(col, status, 0);
	plist = k_list(&printer_ops, KLIST, NULL);
	k_add(col, k_scroll(plist), 2);
	k_add(row, button("Add Printer…", go_add, NULL), 0);
	k_add(row, button("Remove", remove_printer, NULL), 0);
	k_add(row, k_space(0), 1);
	k_add(row, button("Make Default", make_default, NULL), 0);
	k_add(row, button("Print Test Page", test_page, NULL), 0);
	k_add(col, row, 0);
	jlist = k_list(&job_ops, KLIST, NULL);
	k_add(col, k_scroll(jlist), 1);
	row = k_row(8, 0);
	k_add(row, k_space(0), 1);
	k_add(row, button("Cancel Job", cancel_job, NULL), 0);
	k_add(col, row, 0);
	nprinters = njobs = -1;
	read_cups();
	return col;
}
