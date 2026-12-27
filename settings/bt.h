/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* Bluetooth keyboards and mice, through the tools of the base system. */

enum { BT_KEYBOARD = 1, BT_MOUSE = 2 };

struct btdev {
	char	addr[18], name[128];
	int	kind;			/* of the two above; 0: something else */
};

/* the only form an address is taken in */
int	bt_addr(const char *);
/* what hccontrol inquiry printed; only keyboards and mice */
int	bt_inquiry(char *, struct btdev *, int max);
/* the Name line of hccontrol remote_name_request */
int	bt_name(char *, char *name, size_t n);
/* the addresses bthidd.conf knows */
int	bt_known(char *, struct btdev *, int max);

/*
 * Run by root with: address, PIN, hcsecd.conf, bthidd.conf.  The text is
 * fixed; what comes from outside is in the arguments, checked.
 */
extern const char bt_pair[], bt_forget[];

/* run by root to have CUPS on from now */
extern const char cups_start[];
