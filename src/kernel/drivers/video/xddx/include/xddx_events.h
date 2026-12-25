/* The native wait boundary of the pinned X server (block/wakeup handlers,
 * general sockets, one dispatch pass) and the wrapped-FB declarations its
 * KMS DDX drivers use. SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_EVENTS_H
#define CIUKI_XDDX_EVENTS_H
#include "xddx.h"
#include "fb.h"
/* BlockHandlerProcPtr, WakeupHandlerProcPtr and their registry: xddx_dix.h. */
extern CallbackListPtr FlushCallback;
typedef void (*SetupWrapProcPtr)(ReadMemoryProcPtr *, WriteMemoryProcPtr *, DrawablePtr);
typedef void (*FinishWrapProcPtr)(DrawablePtr);
Bool wfbScreenInit(ScreenPtr, pointer, int, int, int, int, int, int,
                    SetupWrapProcPtr, FinishWrapProcPtr);
GCPtr GetScratchGC(unsigned, ScreenPtr);
void FreeScratchGC(GCPtr);
void ValidateGC(DrawablePtr, GCPtr);
extern ClientPtr serverClient;
/* pixmap.h 1.7.7 line 65 and dixaccess.h line 25 (dix.h restates the
 * same values for the Intel UXA port; dixLookupDrawable ignores the type). */
#ifndef M_ANY
#define M_ANY (-1)
#endif
#ifndef DixWriteAccess
#define DixWriteAccess (1 << 1)
#endif
int dixLookupDrawable(DrawablePtr *, XID, ClientPtr, Mask, Mask);
/* The wakeup handlers' read mask: native descriptor tokens, not POSIX
 * select bit positions (a provider's DRM file token may be any int). Both
 * KMS DDX drivers read it through xddx_fd_isset: ATI's drmmode through its
 * generated adaptation, nouveau's through its native_drmmode.c wrapper
 * (fd_set and FD_ISSET name this record there). */
#define XDDX_EVENT_FDS 128u
struct xddx_fd_set {
    unsigned count;
    int fd[XDDX_EVENT_FDS];
};
static inline Bool xddx_fd_isset(int fd, const struct xddx_fd_set *set)
{
    if (set) for (unsigned i = 0; i < set->count && i < XDDX_EVENT_FDS; i++)
        if (set->fd[i] == fd) return TRUE;
    return FALSE;
}
/* Release every handler and general socket registered under `owner` (the
 * allocation owner at registration: screen index + 1; ~0ul: all). A
 * release during a dispatch pass is refused with a fault. */
void xddx_events_release(unsigned long owner);
/* One block (registration order) or wakeup (reverse order) pass over the
 * handler list, as dixutils.c BlockHandler/WakeupHandler, for a historical
 * server's dispatch; FALSE (nothing run) inside another pass. */
Bool xddx_events_run(Bool wakeup, struct timeval **timeout, int result, pointer mask);
unsigned xddx_events_references(uint32_t lo, uint32_t hi);
#endif
