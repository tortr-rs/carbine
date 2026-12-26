/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 The Chamesle Project
 *
 * What runs in a terminal.  By itself: <sys/user.h> and kit.h both have a klist.
 */

#include <sys/param.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include "st.h"

static int
sys_proc(int what, pid_t pid, void *p, size_t size)
{
	int mib[] = { CTL_KERN, KERN_PROC, what, pid };

	return sysctl(mib, 4, p, &size, NULL, 0) == 0 && size > 0;
}

/* the process group in front, or the shell */
pid_t
proc_group(Term *t)
{
	pid_t p = t->cmdfd == -1 ? -1 : tcgetpgrp(t->cmdfd);

	return p > 0 ? p : t->pid;
}

void
proc_name(Term *t, char *s, size_t size)
{
	struct kinfo_proc p;

	*s = 0;
	if (proc_group(t) > 0 && sys_proc(KERN_PROC_PID, proc_group(t), &p, sizeof p))
		strlcpy(s, p.ki_comm, size);
}

/* NULL if it is not known */
const char *
proc_dir(Term *t)
{
	static struct kinfo_file f;

	if (t->pid > 0 && (sys_proc(KERN_PROC_CWD, proc_group(t), &f, sizeof f) ||
	    sys_proc(KERN_PROC_CWD, t->pid, &f, sizeof f)) && f.kf_path[0] == '/')
		return f.kf_path;
	return NULL;
}
