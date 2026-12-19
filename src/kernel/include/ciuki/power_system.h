/* fx-sshfix round 2 (docs/design/ssh-admin.md 5.9): the system power
 * manager's sleep request, call 73 CIUKI_POWER_SYSTEM (abi.h,
 * proc/power_system.c). Kernel internal, not an SDK header.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_POWER_SYSTEM_H
#define CIUKI_POWER_SYSTEM_H
#include <stdbool.h>
#include <stdint.h>
struct process;
struct ciuki_power_system;
/* The console session as the system power manager sees it (security.c):
 * session 0, uid CIUKI_UID_INVALID and state 0 when nobody is logged on;
 * `desktop` its live role desktop (power_system.c adds the interim desktop
 * of a `bootstrap` session and treats a session without a desktop as
 * starting); `changing` while a console session is ending (CLOSING). */
struct power_console {
    uint32_t session;
    uint32_t uid;
    uint32_t state;
    struct process *desktop;
    bool bootstrap;
    bool changing;
};
void security_power_console(struct power_console *out);
/* core/power.c: QUERY's CAN_STANDBY/CAN_HIBERNATE bits, and the kernel's own
 * sleep (the body of call 73 STANDBY/HIBERNATE: the busy guard, then the
 * provider) for a request that nobody is logged on to prepare. Weak: host
 * harnesses link power_system.c without core/power.c. */
uint32_t power_sleep_capabilities(void) __attribute__((weak));
int32_t power_sleep_now(uint32_t action) __attribute__((weak));
/* proc/power_system.c, called by core/power.c when a desktop's own call 73
 * STANDBY/HIBERNATE returned: records the sleep of the request that desktop
 * claimed. Weak: core/power.c host harnesses have no power_system.c. */
void power_system_slept(const struct process *caller, uint32_t action, int32_t result) __attribute__((weak));
/* fx-sshfix round 3: core/power.c, called by the SYSTEM setting service
 * (fs/sysvc_jobs.c) after it saved C:\SYSTEM\SETTINGS\power.cfg: moves
 * call 73 EVENTS.settings and the /dev/session power serial, so the running
 * console desktop re-reads the machine's power settings (buttons, lid,
 * hibernation). Weak: host harnesses of the service have no power.c. */
void power_settings_changed(void) __attribute__((weak));
/* fx-ndis round 11 (core/power.c): the power settings the console desktop
 * last reported with POLICY version 2; false until one arrived. Weak: host
 * harnesses without core/power.c use the CiukiOS defaults. */
struct ciuki_power_policy2;
bool power_settings_snapshot(struct ciuki_power_policy2 *out) __attribute__((weak));
int power_settings_check(const struct ciuki_power_policy2 *p);
void power_settings_store(const struct ciuki_power_policy2 *p);
/* Call 73 B=SYSTEM (core/syscall.c): C=record, D=sizeof. */
int32_t power_system_call(uint32_t address, uint32_t bytes) __attribute__((weak));
/* The operation on a validated record, for `caller` (host tests). */
int power_system_op(struct process *caller, struct ciuki_power_system *r);
#endif
