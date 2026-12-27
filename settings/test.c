/*-
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* cups.c on text as lpstat and lpinfo print it */
#include <stdio.h>
#include <string.h>

#include <stdlib.h>
#include <unistd.h>

#include "bt.h"
#include "cups.h"

static int bad;

static void
is(const char *what, int ok)
{
	printf("%s\t%s\n", ok ? "ok" : "NOT", what);
	bad |= !ok;
}

/* what root is to run, on files of our own, with stand-ins for the system's */
static void
bluetooth(void)
{
	char inq[] = "Inquiry result, num_responses=2\nInquiry result #0\n\tBD_ADDR: 00:11:22:33:44:55\n"
	    "\tClass: 00:25:40\nInquiry result #1\n\tBD_ADDR: 66:77:88:99:aa:bb\n\tClass: 24:04:04\n"
	    "Inquiry complete. Status: No error [00]\n";
	char nm[] = "BD_ADDR: 00:11:22:33:44:55\nName: Keys\033[2J\n";
	char dir[] = "/tmp/bt.XXXXXX", line[2048], name[64];
	char conf[] = "device {\n\tbdaddr\t00:11:22:33:44:55;\n}\nbdaddr junk;\n";
	struct btdev v[4];

	is("only keyboards and mice", bt_inquiry(inq, v, 4) == 1 && v[0].kind == BT_KEYBOARD);
	is("its name, made harmless", bt_name(nm, name, sizeof name) && !strcmp(name, "Keys?[2J"));
	is("what is known", bt_known(conf, v, 4) == 1 && !strcmp(v[0].addr, "00:11:22:33:44:55"));
	is("addresses", bt_addr("aa:BB:00:11:22:33") && !bt_addr("aa:BB:00:11:22:3;") &&
	    !bt_addr("aa:BB:00:11:22:33 "));
	if (!mkdtemp(dir))
		return;
	setenv("T", dir, 1);
	setenv("S", bt_pair, 1);
	setenv("F", bt_forget, 1);
	snprintf(line, sizeof line, "cd $T || exit; for c in service sysrc bthidcontrol; do "
	    "printf '#!/bin/sh\\necho \"device { bdaddr $2; }\"\\n' >$c; chmod +x $c; done; "
	    "echo keep >h; PATH=$T:$PATH; a=00:11:22:33:44:55; "
	    "sh -c \"$S\" x $a 1234 h d >/dev/null && sh -c \"$S\" x $a 9999 h d >/dev/null && "
	    "[ $(grep -c bdaddr h) = 1 ] && grep -q 9999 h && grep -q keep h && grep -q $a d && "
	    "sh -c \"$F\" x $a '' h d >/dev/null && [ \"$(cat h)\" = keep ] && [ ! -s d ]");
	is("pairing writes one entry, forgetting takes it away", system(line) == 0);
	/* with sysrc and without: stand-ins only, on a PATH where the real ones are not */
	setenv("C", cups_start, 1);
	snprintf(line, sizeof line, "cd $T || exit; rm sysrc; for c in service svc; do "
	    "printf '#!/bin/sh\\necho ${0##*/} $* >>log\\n' >$c; chmod +x $c; done; "
	    "PATH=$T:/bin:/usr/bin; sh -c \"$C\" && sh -c \"$S\" x 00:11:22:33:44:55 1234 h d >/dev/null; "
	    "grep -qx 'svc enable cupsd' log && grep -qx 'service cupsd start' log && "
	    "grep -qx 'svc enable hcsecd bthidd' log && rm log && "
	    "cp svc sysrc && sh -c \"$C\" && grep -qx 'sysrc cupsd_enable=YES' log && ! grep -q ^svc log");
	is("services, with sysrc and with svc", system(line) == 0);
	snprintf(line, sizeof line, "rm -r %s", dir);
	system(line);
}

int
main(void)
{
	char p[] = "printer Home is idle.  enabled since Sun\nprinter Office disabled since Sun -\n\tPaused\n"
	    "printer Laser now printing Laser-3.  enabled since Sun\n";
	char d[] = "system default destination: Office\n";
	char v[] = "device for Home: usb://HP/x\ndevice for Office: ipp://10.0.0.9/ipp/print\n";
	char o[] = "Laser-3                 me            2048   Sun Dec 27 04:00:00 2026\n\n";
	char info[] = "Device: uri = ipp\n        class = network\n        info = Internet\n"
	    "Device: uri = usb://Acme/P1?serial=1\n        class = direct\n        info = Acme P1; $(reboot)\n"
	    "        make-and-model = Acme P1\n        device-id = MFG:Acme;MDL:P1;\n";
	struct printer pr[4];
	struct job j[4];
	struct device dev[4];
	char name[128];
	int n;

	n = cups_printers(p, d, v, pr, 4);
	is("printers", n == 3 && !strcmp(pr[0].state, "Ready") && !strcmp(pr[1].state, "Paused") &&
	    !strcmp(pr[2].state, "Printing"));
	is("default and address", pr[1].def && !pr[0].def && !strcmp(pr[0].uri, "usb://HP/x"));
	is("jobs", cups_jobs(o, j, 4) == 1 && !strcmp(j[0].id, "Laser-3") && !strcmp(j[0].size, "2 KB"));
	n = cups_devices(info, dev, 4);
	is("devices, not bare schemes", n == 1 && !strcmp(dev[0].id, "MFG:Acme;MDL:P1;") &&
	    !strcmp(dev[0].make, "Acme P1"));
	cups_name(dev[0].info, pr, 3, name);
	is("a queue name", !strcmp(name, "Acme_P1_reboot"));
	cups_name("home", pr, 3, name);
	is("not one that is taken", !strcmp(name, "home_2"));
	cups_name("-x", pr, 3, name);
	is("never an option", name[0] != '-');
	is("driverless", cups_driverless("ipps://a/b") && cups_driverless("dnssd://X._ipp._tcp.local/") &&
	    !cups_driverless("usb://a/b") && !cups_driverless("dnssd://X._pdl-datastream._tcp.local/"));
	bluetooth();
	return bad;
}
