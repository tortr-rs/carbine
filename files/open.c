/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Copyright (c) 2026 The Chamesle Project
 */

/* what kind a file is and what opens it */

#include <sys/stat.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <stdio.h>
#include <unistd.h>

#include "../dock/dock.h"
#include "files.h"

struct glob { char *mime, *pat; int weight, cs; };

static struct glob *globs;
static int nglobs;

static void
globs_read(void)
{
	char line[512], *s, *w, *mime, *pat;
	FILE *f = fopen("/usr/local/share/mime/globs2", "r");

	if (f == NULL)
		return;
	while (fgets(line, sizeof line, f)) {
		line[strcspn(line, "\n")] = 0;
		s = line;
		if (line[0] == '#' || (w = strsep(&s, ":")) == NULL || (mime = strsep(&s, ":")) == NULL ||
		    (pat = strsep(&s, ":")) == NULL)
			continue;
		if ((globs = reallocarray(globs, nglobs + 1, sizeof *globs)) == NULL)
			abort();
		globs[nglobs++] = (struct glob){ strdup(mime), strdup(pat), atoi(w), s && strstr(s, "cs") };
	}
	fclose(f);
}

/* by name; then, if it may be read, by whether it is text */
const char *
mime_of(const char *path, mode_t mode, int look)
{
	const char *name = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
	struct glob *g, *best = NULL;
	char buf[4096];
	ssize_t n;
	int fd, pass;

	if (S_ISDIR(mode))
		return "inode/directory";
	if (globs == NULL)
		globs_read();
	/* as written first: *.C is not *.c */
	for (pass = 0; pass < 2 && !best; pass++)
		for (g = globs; g < globs + nglobs; g++)
			if ((!pass || !g->cs) && (!best || g->weight > best->weight ||
			    (g->weight == best->weight && strlen(g->pat) > strlen(best->pat))) &&
			    fnmatch(g->pat, name, pass ? FNM_CASEFOLD : 0) == 0)
				best = g;
	if (best)
		return best->mime;
	if (!look || !S_ISREG(mode) || (fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC)) < 0)
		return "application/octet-stream";
	n = read(fd, buf, sizeof buf);
	close(fd);
	return n >= 0 && memchr(buf, 0, n) == NULL ? "text/plain" : "application/octet-stream";
}

const char *
extension(const char *name)
{
	static const char *const e[] = { ".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".tar", ".tgz", ".tbz",
	    ".txz", ".tzst", ".zip", ".7z", ".rar" };
	size_t i, n = strlen(name), l;

	for (i = 0; i < sizeof e / sizeof *e; i++)
		if (n > (l = strlen(e[i])) && strcasecmp(name + n - l, e[i]) == 0)
			return name + n - l;
	return NULL;
}

static int
starts(const char *s, const char *pre)
{
	return strncmp(s, pre, strlen(pre)) == 0;
}

const char *
mime_icon(const char *m)
{
	if (starts(m, "image/"))
		return "image-x-generic";
	if (starts(m, "audio/"))
		return "audio-x-generic";
	if (starts(m, "video/"))
		return "video-x-generic";
	if (strstr(m, "zip") || strstr(m, "tar") || strstr(m, "compressed") || strstr(m, "-archive"))
		return "package-x-generic";
	if (strcmp(m, "text/html") == 0)
		return "text-html";
	if (strstr(m, "pdf") || strstr(m, "officedocument") || strstr(m, "opendocument") || strstr(m, "msword"))
		return "x-office-document";
	return "text-x-generic";
}

const char *
mime_kind(const char *m)
{
	static const struct { const char *mime, *kind; } k[] = {
		{ "inode/directory", "Folder" }, { "application/pdf", "PDF Document" },
		{ "text/plain", "Plain Text" }, { "text/html", "HTML Document" },
		{ "application/zip", "ZIP Archive" }, { "image/png", "PNG Image" }, { "image/jpeg", "JPEG Image" },
		{ "text/x-csrc", "C Source" }, { "text/x-chdr", "C Header" }, { "application/x-shellscript", "Shell Script" },
		{ "text/markdown", "Markdown Text" },
	};
	const char *i = mime_icon(m);
	size_t n;

	for (n = 0; n < sizeof k / sizeof *k; n++)
		if (strcmp(m, k[n].mime) == 0)
			return k[n].kind;
	return starts(i, "image") ? "Image" : starts(i, "audio") ? "Audio" : starts(i, "video") ? "Movie" :
	    starts(i, "package") ? "Archive" : starts(m, "text/") ? "Text" : "Document";
}

/* the applications, read again when they were last read a while ago */
static struct entry *
apps(void)
{
	static struct entry *v;
	static uint32_t when;
	struct entry *e;

	if (v && k_now() - when < 10000)
		return v;
	while ((e = v)) {
		v = e->next;
		free(e->id);
		free(e->name);
		free(e->generic);
		free(e->icon);
		free(e->exec);
		free(e->class);
		free(e->mime);
		free(e);
	}
	when = k_now();
	return v = entry_all();
}

/* by the file's name in the folder of applications */
const struct entry *
app_of(const char *name)
{
	size_t n = strlen(name);
	struct entry *e;

	if (n < 9 || strcmp(name + n - 8, ".desktop"))
		return NULL;
	for (e = apps(); e; e = e->next)
		if (strlen(e->id) == n - 8 && strncmp(e->id, name, n - 8) == 0)
			return e;
	return NULL;
}

static int
handles(const struct entry *e, const char *mime)
{
	const char *p;
	size_t n = strlen(mime);

	for (p = e->mime; p && (p = strstr(p, mime)); p += n)
		if ((p == e->mime || p[-1] == ';') && (p[n] == ';' || p[n] == 0))
			return 1;
	return 0;
}

static struct entry *
chosen_app(const char *mime, int sys)
{
	const char *conf = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
	char path[PATH_MAX], line[1024], *s, *id;
	struct entry *e, *found = NULL;
	size_t n = strlen(mime);
	int in = 0;
	FILE *f;

	if (sys)
		snprintf(path, sizeof path, "%s", APPDIR "/carbine-mimeapps.list");
	else if (conf && conf[0] == '/')
		snprintf(path, sizeof path, "%s/mimeapps.list", conf);
	else
		snprintf(path, sizeof path, "%s/.config/mimeapps.list", home ? home : "");
	if ((f = fopen(path, "r")) == NULL)
		return NULL;
	while (!found && fgets(line, sizeof line, f)) {
		line[strcspn(line, "\r\n")] = 0;
		if (line[0] == '[')
			in = strcmp(line, "[Default Applications]") == 0;
		else if (in && strncmp(line, mime, n) == 0 && line[n] == '=')
			for (s = line + n + 1; !found && (id = strsep(&s, ";")); )
				if ((e = (struct entry *)app_of(id)))
					found = e;
	}
	fclose(f);
	return found;
}

static struct entry *
default_app(const char *mime)
{
	struct entry *e, *hidden = NULL;

	if ((e = chosen_app(mime, 0)) || (e = chosen_app(mime, 1)))
		return e;
	for (e = apps(); e; e = e->next)
		if (handles(e, mime)) {
			/* Draw takes a PDF to pieces: a reader is wanted, hidden or not */
			if (!e->hide && strcmp(e->id, "libreoffice-draw"))
				return e;
			if (!hidden || strcmp(e->id, "libreoffice-draw"))
				hidden = e;
		}
	if (hidden)
		return hidden;
	return starts(mime, "text/") && strcmp(mime, "text/plain") ? default_app("text/plain") : NULL;
}

static void
run(const struct entry *e, const char *path)
{
	char *v[] = { (char *)path, NULL };

	entry_run((struct entry *)e, path ? v : NULL);
}

/* ELF or #!; a FAT stick calls every file executable */
static int
program(const char *path, mode_t mode)
{
	char m[4] = "";
	int fd;

	if (!(mode & 0111) || (fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC)) < 0)
		return 0;
	read(fd, m, sizeof m);
	close(fd);
	return memcmp(m, "\177ELF", 4) == 0 ? 1 : m[0] == '#' && m[1] == '!' ? 2 : 0;
}

static void
open_as(struct fwin *w, const char *path, const char *mime)
{
	const char *name = strrchr(path, '/') + 1, *ext = extension(name);
	/* an archive is unpacked unless an application was chosen for it: many claim zip for their own ends */
	struct entry *e = ext ? chosen_app(mime, 0) : default_app(mime);
	char msg[NAME_MAX + 64], to[PATH_MAX];

	if (e)
		run(e, path);
	else if (ext) {
		snprintf(to, sizeof to, "%.*s", (int)(strlen(path) - strlen(ext)), path);
		job_start(w, J_EXTRACT, (char *[]){ (char *)path, NULL }, (char *[]){ to, NULL }, 0);
	} else {
		snprintf(msg, sizeof msg, "Nothing here opens “%s”.", name);
		win_message(w, msg, "Right click it and choose Open With, or install an application for it.");
	}
}

static void
asked(int n, void *u)
{
	struct fwin *w = u;
	char *path = w->pending[0];
	struct stat st;
	int p;

	w->busy = 0;
	if (stat(path, &st) == 0) {
		p = program(path, st.st_mode);
		if (n == 2 && p == 2)
			k_spawn((char *[]){ "barrel", "-e", path, NULL });
		else if (n == 2)
			k_spawn((char *[]){ path, NULL });
		else if (n == 0 && p == 2)
			open_as(w, path, "text/plain");
		else if (n == 0)
			info(path);
	}
	k_freepaths(w->pending);
	w->pending = NULL;
}

/* ask: a program is asked about, else passed over */
void
open_file(struct fwin *w, const char *path, int ask)
{
	static const char *const script[] = { "Open", "Cancel", "Run", NULL };
	static const char *const binary[] = { "Get Info", "Cancel", "Run", NULL };
	char msg[NAME_MAX + 64];
	struct stat st;
	int p;

	if (stat(path, &st) < 0 || !S_ISREG(st.st_mode)) {
		win_message(w, "That cannot be opened.", path);
		return;
	}
	if ((p = program(path, st.st_mode))) {
		if (!ask)
			return;
		w->pending = calloc(2, sizeof *w->pending);
		w->pending[0] = strdup(path);
		snprintf(msg, sizeof msg, "“%s” is a program.", strrchr(path, '/') + 1);
		win_ask(w, msg, "Run it only if you know where it came from.", p == 2 ? script : binary, asked);
		return;
	}
	open_as(w, path, mime_of(path, st.st_mode, 1));
}

static void
with(struct kitem *i)
{
	struct entry *e = apps();

	for (; e; e = e->next)
		if (strcmp(e->id, i->u) == 0) {
			char **v = front ? win_selected(front) : NULL;

			if (v)
				entry_run(e, v);
			k_freepaths(v);
			return;
		}
}

/* a menu of what can open it; NULL if nothing */
struct kitem *
open_with(const char *path)
{
	static struct kitem m[21];
	static char title[20][128], id[20][128];
	const char *mime;
	struct entry *e;
	struct stat st;
	int n = 0;

	if (stat(path, &st) < 0)
		return NULL;
	mime = mime_of(path, st.st_mode, 1);
	for (e = apps(); e && n < 20; e = e->next)
		if (handles(e, mime) || (starts(mime, "text/") && handles(e, "text/plain"))) {
			strlcpy(title[n], e->name, sizeof title[n]);
			strlcpy(id[n], e->id, sizeof id[n]);
			m[n] = (struct kitem){ title[n], NULL, with, id[n] };
			n++;
		}
	m[n] = (struct kitem){0};
	return n ? m : NULL;
}
