/* Simulated Hayes/V.250 modem behind a virtual COM port, for the
 * telephony host tests. Thread-safe: the TAPI worker writes commands while
 * the test thread inspects the transcript or rings the line.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef TAPI_MODEM_FIXTURE_H
#define TAPI_MODEM_FIXTURE_H
#include <stdint.h>
#include <stddef.h>
enum { FM_OUTCOME_CONNECT, FM_OUTCOME_BUSY, FM_OUTCOME_NOANSWER, FM_OUTCOME_NODIALTONE, FM_OUTCOME_NOCARRIER, FM_OUTCOME_SILENT };
struct fake_modem;
struct fake_modem *fm_new(void);
void fm_free(struct fake_modem *);
void fm_outcome(struct fake_modem *, int outcome, const char *connect_text);
void fm_numeric(struct fake_modem *, int numeric);    /* start in V0 */
void fm_reject(struct fake_modem *, const char *command_prefix); /* answer ERROR */
void fm_mute(struct fake_modem *, int mute);   /* a hung modem: no output at all */
void fm_write(struct fake_modem *, const void *, size_t);
/* Bytes waiting for the host; waits up to timeout_ms (real time). */
size_t fm_read(struct fake_modem *, void *, size_t, unsigned timeout_ms);
void fm_dtr(struct fake_modem *, int on);
void fm_ring(struct fake_modem *);
void fm_remote_hangup(struct fake_modem *);
int fm_online(struct fake_modem *);
int fm_offhook(struct fake_modem *);
unsigned fm_commands(struct fake_modem *, char *out, size_t cap); /* newline-joined transcript */
int fm_saw(struct fake_modem *, const char *command);
const char *fm_last_dial(struct fake_modem *);
unsigned fm_dtr_drops(struct fake_modem *);
#endif
