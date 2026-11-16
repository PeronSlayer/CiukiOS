/* SPDX-License-Identifier: MIT
 * Host-only two-process desktop fixture, also reusable by private UI tests. */
#ifndef CIUKI_POPUP_PROCESS_TEST_H
#define CIUKI_POPUP_PROCESS_TEST_H
#include <stdint.h>
extern int popup_send_error;
enum popup_action { POPUP_PUMP, POPUP_TRAY, POPUP_SELECT, POPUP_OUTSIDE, POPUP_ESC, POPUP_IDLE, POPUP_DISCONNECT };
struct popup_status { uint64_t now; unsigned popups; int owner; };
struct popup_status popup_step(int control, enum popup_action, int argument);
int popup_process_run(int (*client)(int channel, int control), const char *scratch);
#endif
