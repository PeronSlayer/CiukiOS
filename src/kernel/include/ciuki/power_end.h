/* fx-reboot-busy: the orderly REBOOT/OFF's "end every program" stage and
 * the shutdown right (proc/power_end.c), the Windows 98/XP ExitWindowsEx
 * model: every application, remote session and service is asked to end
 * (SIGTERM, the CiukiOS WM_ENDSESSION) before the final storage flush, is
 * ended when still running after a bounded grace ("not responding"), and
 * a process that is about to be ended never refuses a restart.
 * docs/validation/fx-reboot-busy.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_POWER_END_H
#define CIUKI_POWER_END_H
#include <stdbool.h>
#include <stdint.h>
struct process;
/* Milliseconds: the SIGTERM grace of programs (WaitToKillAppTimeout) and of
 * services (WaitToKillServiceTimeout), the extra time of a program asked
 * late (HungAppTimeout), the wait after SIGKILL, the DOS VM drain, and the
 * whole stage across every attempt. */
struct power_end_limits { uint32_t app_ms, hung_ms, service_ms, kill_ms, drain_ms, budget_ms, reserve_ms; };
/* One end-to-end deadline per request (budget_ms): the console requester
 * (desktop, LOGON, Setup) 12 s, under the desktop's 15 s call timeout; the
 * remote requester (the SSH lineage) 60 s with the XP defaults inside. The
 * end stage stops reserve_ms before it; the storage flushes get the rest. */
extern const struct power_end_limits power_end_console, power_end_remote;
extern const struct power_end_limits *power_end_limits_override; /* host tests */
/* Ends, in order, the programs (every non-SYSTEM process: a session's
 * desktop first, which ends its own programs; then what is left of the
 * session, remote shells and what they run, ciuki-update), the SYSTEM
 * services, then the SSH service, never the requester or the process chain
 * it runs under, nor the console's LOGON screen; ends the other sessions and
 * waits (bounded) for PID 1 to drain their DOS VMs. From attempt 2, a kept
 * process that the last refused preflight named as the holder is ended (the
 * SSH service last); the requester itself never. New processes are refused
 * from the first call until power_end_release(). Returns the processes and
 * sessions still not ended at their deadlines. */
unsigned power_end_applications(struct process *caller, unsigned attempt);
/* Starts the request's deadline (and closes process creation). */
void power_end_begin(struct process *caller);
/* What is left of the request's deadline, milliseconds (0: none). */
uint32_t power_end_remaining_ms(void);
/* core/power.c's storage step: the end stage before every flush attempt
 * (at most three), each flush(remaining_ms) bounded by the deadline. */
int power_end_quiesce_storage(struct process *caller, int (*flush)(uint32_t remaining_ms));
/* A refused or failed REBOOT/OFF: reopens process creation, logs one
 * "[power] restart refused holder=..." record (component "storage" names
 * the last preflight holder) and asks PID 1 to restart the console session;
 * nothing when no stage ran. */
void power_end_release(int error, const char *component);
/* PID 1 (supervisor.c): a bootstrap desktop death belongs to the power
 * sequence (while it ends programs, or within the window after a refusal,
 * a desktop still exiting from its SIGTERM): true, and it is restarted by
 * power_console_restart_due once it is gone (desktop_present false).
 * LOGON images keep their logon screen. */
bool power_console_desktop_gone(uint32_t pid);
bool power_console_restart_due(bool desktop_present);
/* proc_prepare's gate: true while a REBOOT/OFF is ending programs. */
bool power_spawn_refused(void);
/* The caller may restart or turn off the machine: 0 or -EPERM (logged).
 * session: the logged-off session whose request LOGON carries (its user's
 * right is checked), 0 for the caller's own right. */
int power_shutdown_right(struct process *caller, uint32_t session);
#endif
