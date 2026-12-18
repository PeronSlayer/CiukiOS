/* fx-commitwait: the one commit admission rule of the kernel.
 *
 * Windows 98's swap file is dynamic: it "can shrink or grow based on the
 * operations performed on the system and based on available disk space"
 * (Windows 98 Resource Kit, ch. 26 "Optimizing the Swap File"), and "can
 * grow to use all the available space on the hard disk if it is necessary"
 * (Microsoft KB Q128327, applies to Windows 95 and 98). Commitment within
 * RAM plus the swap file the disk can still hold succeeds; it waits for the
 * growth instead of failing.
 *
 * ledger_admit tries ledger_commit (RAM + published swap slots). When that
 * is refused and the caller may sleep, it waits for the pager to publish
 * more extents (pager_commit_wait: task context, no object/pager level, not
 * under preempt_holds; it refuses otherwise) and retries after each growth,
 * as uaddr.c's admission did since f0-49. A wait that grows nothing ends it.
 * Every admission (admitted or refused) lets the extent manager anticipate:
 * once headroom is below one extent it grows before the next admission
 * needs it. Without a ledger (host fixtures) the charge is a plain promise.
 *
 * Callers that cannot sleep pass may_wait=false, release their locks, call
 * ledger_admit_wait() and retry (sections.c's paged page-in does this).
 * fx-pagergrow: so do uaddr.c's VirtualAlloc/VirtualProtect/alias paths,
 * whose mutation pins every other thread of the process waits out: on the
 * T23 a growth under that pin stalled all four Half-Life threads.
 *
 * fx-commitwait round 2: ledger_commit refuses only for capacity once the
 * owner and the size are valid, so those are checked here first (an invalid
 * owner is a refusal no growth can fix). pager_commit_wait returns true
 * without sleeping when the headroom already covers the pages (another
 * admission may take it before the retry): the retries are bounded by
 * LEDGER_ADMIT_ROUNDS, each of which either grew the store or found the
 * headroom free a moment before.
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
/* The wait alone, for a caller that released its locks after a refused
 * ledger_admit(..., false): true when the store grew (retry the admission). */
static inline bool ledger_admit_wait(uint32_t pages)
{
    return pager_commit_wait && pager_commit_wait(pages);
}
#endif
