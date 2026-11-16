/* Syscall 91. Small kernel scratch, transactional permission-checked copy.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/process.h>
#include <ciuki/entropy.h>
#include <ciuki/entropy_pool.h>
#include <ciuki/security.h>
int32_t entropy_syscall(struct trap_frame *tf)
{
    bool bootstrap = tf->edx == CIUKI_ENTROPY_BOOTSTRAP;
    if (tf->ecx > 256 || tf->ebp) return -EINVAL;
    if (bootstrap) {
        if (tf->ecx != CIUKI_ENTROPY_BOOTSTRAP_BYTES || !(tf->esi | tf->edi)) return -EINVAL;
    } else if (tf->edx || tf->esi || tf->edi) return -EINVAL;
    if (!tf->ecx) return 0;
    struct process *p = proc_current();
    if (bootstrap) {
        const struct ciuki_credential *c = p ? security_credential(p) : NULL;
        if (!c || c->uid != CIUKI_UID_SYSTEM || c->session_id || security_role(p) != CIUKI_SECURITY_ROLE_ACCOUNT) return -EPERM;
    }
    if (!p || !tf->ebx || tf->ebx > UINT32_MAX - tf->ecx ||
        !ua_range(p->memory, tf->ebx, tf->ecx, PROT_WRITE)) return -EFAULT;
    uint8_t buffer[256];
    int e = bootstrap ? entropy_bootstrap(buffer, (uint64_t)tf->esi | (uint64_t)tf->edi << 32) : entropy_get(buffer, tf->ecx);
    if (!e && ua_user_write(p->memory, tf->ebx, buffer, tf->ecx)) e = -EFAULT;
    entropy_erase(buffer, sizeof(buffer));
    return e;
}
