/* Power control (call 73, execution-abi.md amendment 2026-10-12). Only the
 * desktop that PID 1 spawned may call it; other callers get EPERM.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_USER_POWER_H
#define CIUKI_USER_POWER_H
#include <ciuki/abi.h>
#define __CIUKI_POWER_VERSION__ 6
/* action: CIUKI_POWER_REBOOT, CIUKI_POWER_OFF, CIUKI_POWER_QUERY,
 * CIUKI_POWER_STANDBY or CIUKI_POWER_CANCEL_STANDBY.
 * QUERY returns CIUKI_POWER_CAN_* and CIUKI_POWER_STOPPED/UNCERTAIN bits.
 * Either progress bit means the session cannot resume. REBOOT does not return on
 * success. OFF flushes storage and powers off through the active provider
 * (ACPI S5 or APM Set Power State Off); it returns -1
 * with errno ENOTSUP (no soft-off method) or EIO (the machine stayed on)
 * after storage has stopped: show "It is now safe to turn off your
 * computer" only when QUERY also reports STOPPED. EBUSY with no progress
 * bit means open files prevented flushing; UNCERTAIN means a stop proof
 * failed after shutdown began: retain a terminal diagnostic and require reset.
 * fx-hlautorun: after a refused REBOOT/OFF, QUERY bits 8-15 name the
 * refusing component (CIUKI_POWER_COMPONENT_*) and bits 16-23 its instance
 * (the ATA channel of DISK); zero when nothing refused. Test bits, never
 * compare QUERY's whole value. */
/* G11B: CANCEL_STANDBY rejects a pending APM BIOS sleep request after an
 * application veto. Desktop only, idempotent, EBUSY once sleep starts. */
/* T23 c42f556e: FORCE_REBOOT / FORCE_OFF end a shutdown that cannot finish
 * (programs that do not end, a disk operation that does not return), only
 * after the user chose it: a bounded best-effort flush, then reset or
 * soft-off; data not yet written may be lost. Usable while an orderly
 * REBOOT/OFF call is still blocked on another thread. */
/* END_SESSION cancels optional background verification without waiting or
 * touching storage. CANCEL_END_SESSION restores pending maintenance after
 * a cancelled shutdown (EBUSY once shutdown runs or devices have stopped).
 * Both are idempotent, use the ordinary power authority, and return 0 on
 * acceptance. REBOOT/OFF still perform the full durable storage shutdown. */
int ciuki_power(uint32_t action);
/* Read-only cached firmware status of the one active power provider (ACPI,
 * or APM 1.2 when the OS does not own ACPI; see `provider`); initializes version/size
 * for the caller. Unknown values use CIUKI_POWER_UNKNOWN. No AML or BIOS
 * call runs during this query. */
int ciuki_power_status(struct ciuki_power_status *status);
/* G11 (version 2): cached boot-monotonic power events (APM standby/suspend
 * requests, battery low, critical, resumes, status changes), the first unmet
 * standby qualification and the programmed drive timer; initializes
 * version/size. Any native client; no firmware call. Version 5: `settings`
 * counts the saves of the machine's power.cfg (call 99 SETTING POWER), so a
 * desktop re-reads the machine's power buttons, lid and hibernation. */
int ciuki_power_events(struct ciuki_power_events *events);
/* Desktop only (EPERM otherwise): queues `disk_seconds` (0 = never, at most
 * 5 h 30 min) as the standby timer of every ATA fixed disk and returns at
 * once; the out fields report the last completed application. Stand by is
 * ciuki_power(CIUKI_POWER_STANDBY), ENOTSUP while QUERY lacks
 * CIUKI_POWER_CAN_STANDBY. */
int ciuki_power_policy(struct ciuki_power_policy *policy);
/* Version 6 (fx-ndis round 11): the same request with the settings the
 * desktop applies (active scheme for both power sources, alarms, machine
 * power button, lid and hibernation); the kernel describes them to drivers
 * as Windows' SYSTEM_POWER_POLICY. Initializes version/size; desktop only. */
int ciuki_power_policy2(struct ciuki_power_policy2 *policy);
/* fx-powerdisp (version 3): the panel backlight. ciuki_backlight_get reads
 * the cached record (any native client, no firmware call);
 * ciuki_backlight_set queues `level` (0..levels-1) for the method's worker
 * and returns at once with the record refreshed; -1 with errno ENOTSUP when
 * the method cannot set (CIUKI_BACKLIGHT_CAN_SET clear: none, or the read-only
 * ThinkPad NVRAM level), ERANGE outside the levels. Both initialize
 * version/size. */
int ciuki_backlight_get(struct ciuki_backlight *backlight);
int ciuki_backlight_set(struct ciuki_backlight *backlight, uint32_t level);
/* fx-sshfix round 2 (version 4): the system power manager's sleep request
 * (call 73 CIUKI_POWER_SYSTEM, abi.h): `request->op` REQUEST, STATUS,
 * CANCEL (an administrator of the SSH service's lineage) or CLAIM, DONE
 * (the console session's desktop). Sets version/size and clears `reserved`;
 * the record holds the request's state on return. -1 with errno EPERM,
 * EINVAL, ENOTSUP, EBUSY, ENOENT, or EINVAL from a kernel without the
 * operation. Version 5: `flags` CIUKI_POWER_SYSTEM_FORCE on REQUEST
 * (SHUTDOWN /H /F): programs are not asked, they get PBT_APMSUSPEND only;
 * CLAIM and STATUS report it. */
int ciuki_power_system(struct ciuki_power_system *request);
#endif
