/* SPDX-License-Identifier: LGPL-2.1-or-later
 * fx-bc-net7 (AX-8): the Serial Terminal (HyperTerminal) places and answers
 * modem calls through TAPI, as Windows 98 HyperTerminal does, instead of its
 * own Hayes strings. The sequence follows TAPI 2.1 for a data-modem call:
 * lineInitializeEx enumerates the line devices (the Unimodem modems of
 * Control Panel > Modems), lineOpen selects one, lineTranslateAddress applies
 * the user's Dialing Properties, lineMakeCall (or lineAnswer after
 * LINECALLSTATE_OFFERING) runs the modem's INF Init/Settings/Dial/Answer
 * commands and response table, and lineGetID("comm/datamodem") hands the
 * connected port to the terminal; lineDrop hangs up.
 *
 * A native program cannot load tapi32.dll, so this is the same freestanding
 * TAPI core that tapi32.dll and the Phone Dialer use (sdk/win32/tapi32/core_*.c:
 * Unimodem class keys, locations, translation, V.250 conversation), with the
 * registry reached through the w32srv RPC (serial_registry.c) and the port
 * through the terminal's serial_ops. The worker thread owns the port from
 * lineMakeCall until the call is connected or has failed. */
#ifndef CIUKI_SERIAL_TAPI_H
#define CIUKI_SERIAL_TAPI_H
#include "../../sdk/win32/tapi32/core.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
struct serial_term;
enum serial_tapi_state { SERIAL_TAPI_IDLE, SERIAL_TAPI_DIALING, SERIAL_TAPI_OFFERING, SERIAL_TAPI_DONE };
struct serial_tapi {
    struct tc_registry registry;
    struct tc_modem modem[TC_MODEMS]; unsigned count, device; int opened;
    char dialable[TC_ADDRESS], displayable[TC_ADDRESS];
    /* The call: one at a time. stage is the last TC_STAGE_* reached. */
    struct serial_term *term; int answering;
    pthread_t thread; int running;
    atomic_int cancel, stage, done, result;
    struct tc_connect connect;
    char line[128]; unsigned line_used;      /* the worker's read_line buffer */
    unsigned answer_wait_ms;                 /* lineAnswer waits this long for RING (0: until cancelled) */
};
/* lineInitializeEx + lineGetDevCaps: the installed modems. 0, or -ENODEV
 * when no modem is installed, or -EIO when the registry cannot be read. */
int serial_tapi_initialize(struct serial_tapi *, const struct tc_registry *);
const char *serial_tapi_device_name(const struct serial_tapi *, unsigned device);
int serial_tapi_open(struct serial_tapi *, unsigned device);   /* lineOpen */
/* lineTranslateAddress with the current location: 0 or -EINVAL. */
int serial_tapi_translate(struct serial_tapi *, const char *address, char *dialable, unsigned dialable_cap,
                          char *displayable, unsigned displayable_cap);
/* lineMakeCall / lineAnswer: start the worker; the terminal's port must be closed. */
int serial_tapi_make_call(struct serial_tapi *, struct serial_term *, const char *address);
int serial_tapi_answer(struct serial_tapi *, struct serial_term *);
/* 1 when the worker has finished (result is a TC_CALL_* code), 0 while it runs. */
int serial_tapi_finished(struct serial_tapi *, int *result);
/* lineDrop while the call is being set up: cancel and wait for the worker. */
void serial_tapi_drop(struct serial_tapi *);
unsigned serial_tapi_stage(const struct serial_tapi *);
#endif
