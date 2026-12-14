/* Native UMS resource lifetime, private to this DDX. SPDX-License-Identifier: MIT */
#ifndef CIUKI_VIA_SCREEN_H
#define CIUKI_VIA_SCREEN_H
Bool viaNativeResize(ScrnInfoPtr, int width, int height, int format);
Bool viaNativeScreenReady(ScrnInfoPtr);
Bool viaNativeBoClaim(ScrnInfoPtr, struct buffer_object *);
Bool viaNativeBoRelease(ScrnInfoPtr, struct buffer_object *);
Bool viaNativeBoIdle(ScrnInfoPtr);
Bool viaNativeDRIRetireReady(ScrnInfoPtr);
struct buffer_object *viaNativeFrontBo(ScrnInfoPtr, unsigned bytes);
int viaNativeHandoffIdle(ScrnInfoPtr);
int viaNativeAbortStart(ScrnInfoPtr);
Bool viaNativeVideoReady(VIAPtr);
Bool viaNativeVideoFail(VIAPtr, const char *reason);
Bool viaNativeVideoWait(VIAPtr, CARD32 offset, CARD32 mask, CARD32 done,
                       CARD32 retry_bits, unsigned attempts, Bool delay);
#ifdef HAVE_DRI
#include "via_xvmc_packets.h"
/* data is an already validated kernel transport buffer. No user pointer or
 * device mapping is accepted/returned by this private copied-storage seam. */
int viaNativeXvMCCopy(ScrnInfoPtr, ClientPtr, XID child, Bool subpicture, size_t offset,
                    void *data, size_t bytes, Bool to_device);
struct via_native_xvmc_slice {
    const void *data; size_t bytes;
    bool separate_code; unsigned char code;
};
/* Kernel staging only. Resolve all references under one native presenter
 * transaction; no client-supplied device address, callback or mapping. */
int viaNativeXvMCDecode(ScrnInfoPtr, ClientPtr, XID target, XID past, XID future,
                       const XvMCMpegControl *, const XvMCQMatrix *,
                       const struct via_native_xvmc_slice *, size_t count);
#endif
#endif
