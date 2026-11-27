/* Shared policy for a 3D owner's charge of the 2D engine. No hardware access.
 * The family still owns its idle/hide/stop/release and production activation.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_ACCEL_RECOVERY_H
#define CIUKI_ACCEL_RECOVERY_H
#include <ciuki/kernel.h>

static inline bool accel_recovery_allowed(bool quarantined, const char *reason,
    const char *owner_reason, bool blocked, unsigned attempts, const char **why)
{
    *why=0;
    if (!quarantined) return false;
    *why=!reason || strncmp(reason,owner_reason,strlen(owner_reason)+1) ? "engine_fault" :
        blocked ? "attempt_blocked" : attempts>=2 ? "budget" : 0;
    return !*why;
}
#endif
