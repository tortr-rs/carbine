/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

/* cups.c on text as lpstat and lpinfo print it */
#include <stdio.h>
#include <string.h>

#include "cups.h"

static int bad;

static void
is(const char *what, int ok)
{
	printf("%s\t%s\n", ok ? "ok" : "NOT", what);
	bad |= !ok;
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
	return bad;
}
