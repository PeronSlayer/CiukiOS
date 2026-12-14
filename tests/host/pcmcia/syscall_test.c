/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus round 2: call 107 CIUKI_SYS_PCCARD (src/kernel/drivers/pcmcia/
 * kernel_syscall.c pccard_syscall) on the production credential predicates
 * (security_device.h, tests/host/security/subject_fixture.c):
 *   - the record's exact size, a readable and writable user range, the
 *     version and size fields, a known operation (-EINVAL / -EFAULT);
 *   - QUERY for any caller, a standard user, a Guest and a service alike;
 *   - STOP for the interactive session's user or SYSTEM only, as USB safe
 *     removal; a non-interactive service of an ordinary user is refused
 *     with -EACCES and the socket is never touched;
 *   - each call works on its own record: a STOP that sleeps is not
 *     overwritten by a QUERY made meanwhile. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ciuki/kernel.h>
#include "../security/subject_fixture.h"
#include <ciuki/abi.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <ciuki/security_device.h>
#include "../../../src/kernel/drivers/pcmcia/kernel_platform.h"

static struct process caller;
static struct ciuki_pccard_control user;          /* the caller's memory at USER */
#define USER 0x10000u
static unsigned stops, queries, nested;
static int stop_result;
struct process *proc_current(void) { return &caller; }
bool ua_range(const struct uaddr *u, uint32_t address, uint32_t bytes, uint32_t prot)
{
    (void)u; assert(prot == (PROT_READ | PROT_WRITE));
    return address >= USER && bytes <= sizeof(user) && address - USER <= sizeof(user) - bytes;
}
int copy_from_user(void *dst, uint32_t src, uint32_t bytes)
{ if (src < USER || bytes > sizeof(user)) return -EFAULT; memcpy(dst, (uint8_t *)&user + (src - USER), bytes); return 0; }
int copy_to_user(uint32_t dst, const void *src, uint32_t bytes)
{ if (dst < USER || bytes > sizeof(user)) return -EFAULT; memcpy((uint8_t *)&user + (dst - USER), src, bytes); return 0; }
int pccard_kernel_query(struct ciuki_pccard_info *out)
{
    queries++;
    memset(out, 0, sizeof(*out));
    out->version = CIUKI_PCCARD_VERSION; out->size = sizeof(*out); out->socket_count = 1;
    out->sockets[0].number = 1; out->generation = 40 + queries;
    return 0;
}
int pccard_syscall(uint32_t address, uint32_t bytes);
static struct ciuki_pccard_control during;
int pccard_kernel_stop(unsigned socket)
{
    stops++;
    assert(socket == 1);
    if (nested) {
        /* another process's QUERY while this STOP waits for its card */
        nested = 0;
        struct ciuki_pccard_control saved = user;
        memset(&user, 0, sizeof(user));
        user.version = CIUKI_PCCARD_VERSION; user.size = sizeof(user); user.operation = CIUKI_PCCARD_QUERY;
        assert(pccard_syscall(USER, sizeof(user)) == 0 && user.result == 0);
        during = user;
        user = saved;
    }
    return stop_result;
}
static int call(unsigned operation, unsigned socket)
{
    memset(&user, 0, sizeof(user));
    user.version = CIUKI_PCCARD_VERSION; user.size = sizeof(user); user.operation = operation; user.socket = socket;
    user.result = 12345;
    return pccard_syscall(USER, sizeof(user));
}
int main(void)
{
    caller.pid = 7;
    /* the interactive session's standard user */
    security_fixture_identity(&caller, 1000, 1, false, 0);
    assert(pccard_syscall(USER, sizeof(user) - 1) == -EINVAL);
    assert(pccard_syscall(USER + 8, sizeof(user)) == -EFAULT);
    assert(pccard_syscall(0xfffffff0u, sizeof(user)) == -EFAULT);
    memset(&user, 0, sizeof(user)); user.version = 2; user.size = sizeof(user);
    assert(pccard_syscall(USER, sizeof(user)) == -EINVAL);
    assert(call(7, 0) == -EINVAL && !stops);
    assert(call(CIUKI_PCCARD_QUERY, 0) == 0 && user.result == 0 && user.info.socket_count == 1 && user.info.size == sizeof(user.info));
    stop_result = 0;
    assert(call(CIUKI_PCCARD_STOP, 1) == 0 && user.result == 0 && stops == 1);
    stop_result = -EALREADY;
    assert(call(CIUKI_PCCARD_STOP, 1) == 0 && user.result == -EALREADY && stops == 2);
    /* a non-interactive service of an ordinary user, and of an administrator:
     * QUERY yes, STOP no (the socket untouched) */
    security_fixture_identity(&caller, 1001, 0, false, 0);
    assert(call(CIUKI_PCCARD_QUERY, 0) == 0 && user.result == 0);
    assert(call(CIUKI_PCCARD_STOP, 1) == -EACCES && user.result == 12345 && stops == 2);
    security_fixture_identity(&caller, 1002, 0, true, 0);
    assert(call(CIUKI_PCCARD_STOP, 1) == -EACCES && stops == 2);
    /* a Guest in the interactive session; SYSTEM */
    security_fixture_identity(&caller, 501, 1, false, 0);
    stop_result = 0;
    assert(call(CIUKI_PCCARD_STOP, 1) == 0 && stops == 3);
    security_fixture_identity(&caller, 0, 0, false, 0);
    assert(call(CIUKI_PCCARD_STOP, 1) == 0 && stops == 4);
    /* a QUERY made while a STOP sleeps has its own record */
    security_fixture_identity(&caller, 1000, 1, false, 0);
    nested = 1; stop_result = 0;
    unsigned before = queries;
    assert(call(CIUKI_PCCARD_STOP, 1) == 0 && user.operation == CIUKI_PCCARD_STOP && user.result == 0 &&
           user.info.generation == 40 + queries && during.operation == CIUKI_PCCARD_QUERY && queries == before + 2);
    puts("PASS call 107: sizes/range/version/operation, QUERY for any caller, STOP for the interactive session or SYSTEM only, one record per call");
    return 0;
}
