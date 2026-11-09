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
struct power_end_limits { uint32_t app_ms, hung_ms, service_ms, kill_ms, drain_ms, budget_ms; };
/* The console requester (desktop, LOGON, Setup): under the desktop's 15 s
 * call timeout. The remote requester (the SSH lineage): XP defaults. */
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
/* Another flush attempt fits the stage budget with one preflight wait. */
bool power_end_may_retry(uint32_t preflight_ms);
/* A refused or failed REBOOT/OFF: reopens process creation, logs one
 * "[power] restart refused holder=..." record (component "storage" names
 * the last preflight holder) and asks PID 1 to restart the console session;
 * nothing when no stage ran. */
void power_end_release(int error, const char *component);
/* PID 1 (supervisor.c): true once after a release; it restarts the
 * bootstrap desktop that the stage ended (LOGON's screen stays). */
bool power_console_restart_take(void);
/* proc_prepare's gate: true while a REBOOT/OFF is ending programs. */
bool power_spawn_refused(void);
/* The caller may restart or turn off the machine: 0 or -EPERM (logged). */
int power_shutdown_right(struct process *caller);
#endif
