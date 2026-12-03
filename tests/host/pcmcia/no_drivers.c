/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus host tests: the port's core test (pcmcia_test.c) binds every
 * card to its own generic driver (probe.c); the real 16-bit drivers
 * (pccard_drivers.c) run in drivers_test.c. */
int pccard_drivers_register(void);
int pccard_drivers_register(void) { return 0; }
