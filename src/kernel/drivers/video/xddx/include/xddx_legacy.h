/* Private historical DIX services on the shared native server. MIT. */
#ifndef CIUKI_XDDX_LEGACY_H
#define CIUKI_XDDX_LEGACY_H
#include "xddx.h"
int AllocateScreenPrivateIndex(void);
int AllocateWindowPrivateIndex(void);
Bool AllocateWindowPrivate(ScreenPtr, int, unsigned);
/* Caller owns the window, tree and clip. ID and pScreen stay immutable
 * between init/fini. Init/fini borrow it until fini;
 * these do not synthesize visibility, grant a lease or free client memory. */
Bool xddx_legacy_window_init(WindowPtr);
void xddx_legacy_window_fini(WindowPtr);
WindowPtr xddx_legacy_lookup(XID, ClientPtr);
Bool xddx_legacy_id_exists(XID);
void xddx_legacy_release(unsigned long owner);
void xddx_legacy_reset(void);
/* WT_STOPWALKING/WT_WALKCHILDREN/WT_DONTWALKCHILDREN/WT_NOMATCH: xddx_dix.h,
 * with window.h 1.7.7's values (63-66). */
int TraverseTree(WindowPtr, int (*)(WindowPtr, pointer), pointer);
/* One block/wakeup handler list per server. The DIX registration
 * (RegisterBlockAndWakeupHandlers/RemoveBlockAndWakeupHandlers, xddx_dix.h)
 * is events.c's; xddx_legacy_block/wakeup run that list for the historical
 * servers (events.c xddx_events_run); the historical names alias the DIX
 * types. */
typedef BlockHandlerProcPtr XddxBlockProc;
typedef WakeupHandlerProcPtr XddxWakeupProc;
void xddx_legacy_block(OSTimePtr, pointer);
void xddx_legacy_wakeup(int, pointer);
Bool xddx_legacy_busy(void);
#endif
