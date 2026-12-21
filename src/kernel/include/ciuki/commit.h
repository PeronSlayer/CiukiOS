/* fx-commitwait: the one commit admission rule of the kernel.
 *
 * fx-hlperf4: ledger_commit charges RAM + published slots + the growable
 * part of the Windows 98 dynamic swap file. Admission never requests disk
 * work. Keep the bounded retry interface for callers that drop locks or
 * mutation pins after a refusal. The pager only rechecks current capacity.
 * Host fixtures without a ledger still record a plain promise.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_COMMIT_H
#define CIUKI_COMMIT_H
#include <stdbool.h>
#include <stdint.h>
#include <ciuki/ledger.h>
#include <ciuki/pager.h>

#define LEDGER_ADMIT_ROUNDS 64u

static inline bool ledger_admit(enum mm_owner owner, uint32_t pages, bool may_wait)
{
    if (!pages)
        return true;
    if (pages > INT32_MAX || (unsigned)owner >= MM_OWNERS)
        return false;
    if (!ledger_commit) {
        if (ledger_promise)
            ledger_promise(owner, 0, (int32_t)pages);
        return true;
    }
    bool ok = ledger_commit(owner, pages);
    for (unsigned round = 0; !ok && may_wait && round < LEDGER_ADMIT_ROUNDS && pager_commit_wait &&
                             pager_commit_wait(pages); round++)
        ok = ledger_commit(owner, pages);
    if (pager_anticipate)
        pager_anticipate();
    return ok;
}
/* Recheck after releasing locks. A true result permits a fresh admission. */
static inline bool ledger_admit_wait(uint32_t pages)
{
    return pager_commit_wait && pager_commit_wait(pages);
}
#endif
