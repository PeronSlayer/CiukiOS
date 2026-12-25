/* SPDX-License-Identifier: MIT */
#include <ciuki/runtime.h>
#include <ciuki/power.h>
#include <errno.h>
int ciuki_power(uint32_t action)
{
    uint32_t result = CU_CALL(POWER, action, 0, 0, 0, 0, 0);
    int error = ciuki_error(result);
    if (error) { __getreent()->_errno = error; return -1; }
    return (int)result;
}
int ciuki_power_status(struct ciuki_power_status *status)
{
    if (!status) { __getreent()->_errno = EINVAL; return -1; }
    status->version = CIUKI_POWER_VERSION; status->size = sizeof(*status); status->reserved = 0;
    uint32_t result = CU_CALL(POWER, CIUKI_POWER_STATUS, CU_PTR(status), sizeof(*status), 0, 0, 0);
    int error = ciuki_error(result);
    if (error) { __getreent()->_errno = error; return -1; }
    return 0;
}
/* G11 (docs/design/power-policy.md): the cached EVENTS counters and the
 * desktop's drive standby timer. */
int ciuki_power_events(struct ciuki_power_events *events)
{
    if (!events) { __getreent()->_errno = EINVAL; return -1; }
    events->version = CIUKI_POWER_EVENTS_VERSION; events->size = sizeof(*events); events->settings = 0;
    uint32_t result = CU_CALL(POWER, CIUKI_POWER_EVENTS, CU_PTR(events), sizeof(*events), 0, 0, 0);
    int error = ciuki_error(result);
    if (error) { __getreent()->_errno = error; return -1; }
    return 0;
}
int ciuki_power_policy(struct ciuki_power_policy *policy)
{
    if (!policy) { __getreent()->_errno = EINVAL; return -1; }
    policy->version = CIUKI_POWER_POLICY_VERSION; policy->size = sizeof(*policy); policy->reserved = 0;
    uint32_t result = CU_CALL(POWER, CIUKI_POWER_POLICY, CU_PTR(policy), sizeof(*policy), 0, 0, 0);
    int error = ciuki_error(result);
    if (error) { __getreent()->_errno = error; return -1; }
    return 0;
}
int ciuki_power_policy2(struct ciuki_power_policy2 *policy)
{
    if (!policy) { __getreent()->_errno = EINVAL; return -1; }
    policy->policy.version = CIUKI_POWER_POLICY_VERSION2; policy->policy.size = sizeof(*policy);
    policy->policy.reserved = 0; policy->reserved = 0;
    uint32_t result = CU_CALL(POWER, CIUKI_POWER_POLICY, CU_PTR(policy), sizeof(*policy), 0, 0, 0);
    int error = ciuki_error(result);
    if (error) { __getreent()->_errno = error; return -1; }
    return 0;
}
/* fx-powerdisp (docs/design/power-display.md): the panel backlight. */
static int backlight_call(uint32_t action, struct ciuki_backlight *backlight, uint32_t level)
{
    if (!backlight) { __getreent()->_errno = EINVAL; return -1; }
    backlight->version = CIUKI_BACKLIGHT_VERSION; backlight->size = sizeof(*backlight);
    backlight->requested = level; backlight->reserved = 0;
    uint32_t result = CU_CALL(POWER, action, CU_PTR(backlight), sizeof(*backlight), 0, 0, 0);
    int error = ciuki_error(result);
    if (error) { __getreent()->_errno = error; return -1; }
    return 0;
}
int ciuki_backlight_get(struct ciuki_backlight *backlight)
{ return backlight_call(CIUKI_POWER_BRIGHTNESS, backlight, CIUKI_POWER_UNKNOWN); }
int ciuki_backlight_set(struct ciuki_backlight *backlight, uint32_t level)
{ return backlight_call(CIUKI_POWER_BRIGHTNESS_SET, backlight, level); }
/* fx-sshfix round 2 (docs/design/ssh-admin.md 5.9): the system power
 * manager's sleep request. */
int ciuki_power_system(struct ciuki_power_system *request)
{
    if (!request) { __getreent()->_errno = EINVAL; return -1; }
    request->version = CIUKI_POWER_SYSTEM_VERSION; request->size = sizeof(*request);
    request->reserved[0] = request->reserved[1] = 0;   /* `flags` is the caller's (fx-sshfix round 3) */
    uint32_t result = CU_CALL(POWER, CIUKI_POWER_SYSTEM, CU_PTR(request), sizeof(*request), 0, 0, 0);
    int error = ciuki_error(result);
    if (error) { __getreent()->_errno = error; return -1; }
    return 0;
}
