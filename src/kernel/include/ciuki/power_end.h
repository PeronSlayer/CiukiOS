/* fx-reboot-busy: the orderly REBOOT/OFF's "end every program" stage
 * (proc/power_end.c), the Windows 98 shutdown model: every application,
 * remote session and service ends before the final storage flush, within a
 * bounded wait, so a process that is about to be ended never refuses a
 * restart. docs/validation/fx-reboot-busy.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_POWER_END_H
#define CIUKI_POWER_END_H
#include <stdbool.h>
#include <stdint.h>
struct process;
/* Ends, in order, the programs (every non-SYSTEM process: session
 * applications, remote shells and what they run), the SYSTEM services, then
 * the SSH service, never the requester or the process chain it runs under
 * (the remote shell's SSH connection and service, the desktop's LOGON), and
 * waits at most power_end_wait_ms in all for their descriptors and working
 * directories to be released. From attempt 2, a lineage process that the
 * last refused preflight named as the holder is ended too (nearest first,
 * the SSH service last); the requester itself is never ended and its own
 * open file is logged as a legitimate refusal. New processes are refused
 * from the first call until power_end_release(). Returns the number of
 * targeted processes still alive at the deadline. */
unsigned power_end_applications(struct process *caller, unsigned attempt);
void power_end_release(void);
/* proc_prepare's gate: true while a REBOOT/OFF is ending programs. */
bool power_spawn_refused(void);
/* Total wait per call, milliseconds (host tests write it). */
extern uint32_t power_end_wait_ms;
#endif
