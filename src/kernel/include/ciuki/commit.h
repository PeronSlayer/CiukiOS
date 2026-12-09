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
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_COMMIT_H
#define CIUKI_COMMIT_H
#include <stdbool.h>
#include <stdint.h>
#include <ciuki/ledger.h>
#include <ciuki/pager.h>

static inline bool ledger_admit(enum mm_owner owner, uint32_t pages, bool may_wait)
{
    if (!pages)
        return true;
    if (pages > INT32_MAX)
        return false;
    if (!ledger_commit) {
        if (ledger_promise)
            ledger_promise(owner, 0, (int32_t)pages);
        return true;
    }
    bool ok = ledger_commit(owner, pages);
    while (!ok && may_wait && pager_commit_wait && pager_commit_wait(pages))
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
