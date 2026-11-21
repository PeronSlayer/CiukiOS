/* Host Win32 model controls for the tapi32 tests.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef TAPI_WIN32_FAKE_H
#define TAPI_WIN32_FAKE_H
struct memreg; struct fake_modem;
void fake_setup(struct memreg *, const char *directory);
void fake_attach_modem(unsigned port, struct fake_modem *);
unsigned fake_pump(unsigned ms);
const char *fake_launched(unsigned *count);
void fake_set_alive(unsigned pid);
int fake_port_open(unsigned port);
void fake_slow_events(unsigned ms);   /* widen the lineInitialize race window */
void fake_ui_counts(unsigned *dialogs, unsigned *sheets);   /* modal dialogs and property sheets opened */
#endif
