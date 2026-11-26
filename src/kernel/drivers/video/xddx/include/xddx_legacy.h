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
#define WT_WALKCHILDREN 0
#define WT_DONTWALKCHILDREN 1
#define WT_STOPWALKING 2
int TraverseTree(WindowPtr, int (*)(WindowPtr, pointer), pointer);
typedef void (*XddxBlockProc)(pointer, OSTimePtr, pointer);
typedef void (*XddxWakeupProc)(pointer, int, pointer);
Bool RegisterBlockAndWakeupHandlers(XddxBlockProc, XddxWakeupProc, pointer);
void RemoveBlockAndWakeupHandlers(XddxBlockProc, XddxWakeupProc, pointer);
void xddx_legacy_block(OSTimePtr, pointer);
void xddx_legacy_wakeup(int, pointer);
Bool xddx_legacy_busy(void);
#endif
