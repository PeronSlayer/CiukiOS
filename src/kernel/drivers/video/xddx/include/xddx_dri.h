/* The vocabulary of the X server's DRI1 module: xorg-server 1.7.7
 * hw/xfree86/dri/dri.c, xf86dri.c and drimodule.c, compiled whole
 * (fx-intelops round 5; their #include lines are the generator's I1
 * comments, xddx/generate.py). The native headers below declare what the
 * originals' includes did: the libc subset (<errno.h>, <sys/time.h>,
 * <stdlib.h>, <string.h>), the server's DIX (window tree walk, window
 * lookup, client resources), libdrm, the DRI records and the
 * XFree86-DRI protocol.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_DRI_H
#define XDDX_DRI_H
#include "xddx.h"
#include "xf86drm.h"
#include "GL/glxint.h"
#define _XF86DRI_SERVER_
#include "dri.h"
#include "sarea.h"
#include "dristruct.h"
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <sys/time.h>
#include "resource.h"
#include "xddx_legacy.h"
#include "xddx_protocol.h"
#include "xddx_drm.h"
int *xddx_errno_location(void);
/* include/globals.h 1.7.7 line 101; defined in xddx/dri.c (os/utils.c 173). */
extern Bool noXFree86DRIExtension;
/* hw/xfree86/common/xf86VGAarbiter.h 1.7.7 line 46; xddx/dri.c. */
Bool xf86VGAarbiterAllowDRI(ScreenPtr pScreen);
/* hw/xfree86/common/xf86.h 1.7.7 (os-support/shared/sigio.c: xddx/events.c). */
int xf86InstallSIGIOHandler(int fd, void (*f)(int, void *), void *closure);
int xf86RemoveSIGIOHandler(int fd);

/* ---- xf86dri.c and drimodule.c (xddx/dri_ext.c) ---- */
/* xf86driproto 2.1.0: the XFree86-DRI request and reply records and the
 * protocol's names (xf86dri.h, which it includes), byte for byte. */
#include <X11/dri/xf86driproto.h>
/* The loader's module and extension records, ABI classes, MODULESETUPPROTO
 * and INITARGS: the pristine xorg-server 1.7.7 xf86Module.h. */
#include "xf86Module.h"
/* xproto 7.0.16 Xmd.h 87-91 (ANSI form) and Xproto.h: the record sizes
 * SIZEOF names. */
#ifndef SIZEOF
#define _SIZEOF(x) sz_##x
#define SIZEOF(x) _SIZEOF(x)
#endif
#define sz_xGenericReply 32
/* include/dixstruct.h 1.7.7 line 146. */
#define DISPATCH_PROC(func) int func(ClientPtr /* client */)
/* include/misc.h 1.7.7 lines 194-212. */
static inline int bytes_to_int32(const int bytes) { return ((bytes) + 3) / 4; }
static inline int pad_to_int32(const int bytes) { return (((bytes) + 3) & ~3); }
/* include/dixaccess.h 1.7.7 line 24 and dix.h (dixutils.c; xddx/dri2.c
 * resolves the server's drawables). */
#ifndef DixReadAccess
#define DixReadAccess (1 << 0)
#endif
int dixLookupDrawable(DrawablePtr *result, XID id, ClientPtr client, Mask type_mask, Mask access_mode);
/* include/protocol-versions.h 1.7.7 lines 119-122. */
#define SERVER_XF86DRI_MAJOR_VERSION 4
#define SERVER_XF86DRI_MINOR_VERSION 1
#define SERVER_XF86DRI_PATCH_VERSION 20040604
/* os/access.c 1.7.7 LocalClient (xddx/dri_ext.c). */
Bool LocalClient(ClientPtr client);
/* hw/xfree86/dri/drimodule.c: the module's data, which the native loader
 * hands to the module's setup (xddx/dri_ext.c xddx_dri_module_load). */
extern XF86ModuleData driModuleData;
int xddx_dri1_available(void);
void xddx_dri1_reset(void);
int xddx_dri1_busy(void);
/* DRIExtensionInit once per server generation (xf86dri.c XFree86DRIExtensionInit). */
Bool xddx_dri1_extension_init(void);
/* An XF86DRI context resource of this name is still listed. */
Bool xddx_dri1_context_listed(XID id);
/* Native synchronous request passes use the whole upstream block/wakeup
 * callbacks to lend/reacquire the server hardware lock between requests. */
/* fx-vialand: not xddx_dri1_resume, which is the kernel's dri1.h entry. */
int xddx_dri1_lent_resume(struct xddx *);
int xddx_dri1_lent_pause(struct xddx *);
int xddx_dri1_recover_lock(struct xddx *);
int xddx_dri1_recover_unlock_ready(struct xddx *);
int xddx_dri1_recover_unlock(struct xddx *);
/* fx-chromerec Part 7 (review r4 finding 5): the nesting before a recovery
 * lock, and the rollback that releases only what that lock added. */
int xddx_dri1_lock_depth(struct xddx *);
int xddx_dri1_recover_rollback(struct xddx *, int depth);
void xddx_dri1_recover_abort_unlock(struct xddx *);
int xddx_dri1_return_begin(struct xddx *);
int xddx_dri1_return_lock(struct xddx *);
int xddx_dri1_return_commit(struct xddx *);
int xddx_dri1_return_abort(struct xddx *);
#endif
