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
void viaNativeRecoverEngines(ScrnInfoPtr);
void viaNativeRecoverVideo(ScrnInfoPtr);
Bool viaNativeVideoReady(VIAPtr);
Bool viaNativeVideoFail(VIAPtr, const char *reason);
Bool viaNativeVideoWait(VIAPtr, CARD32 offset, CARD32 mask, CARD32 done,
                       CARD32 retry_bits, unsigned attempts, Bool delay);
#ifdef HAVE_DRI
#include "via_xvmc_packets.h"
Bool viaNativeXvMCQuiesce(ScrnInfoPtr);
Bool viaNativeXvMCRecover(ScrnInfoPtr);
/* data is an already validated kernel transport buffer. No user pointer or
 * device mapping is accepted/returned by this private copied-storage seam. */
int viaNativeXvMCCopy(ScrnInfoPtr, ClientPtr, XID child, Bool subpicture, size_t offset,
                    void *data, size_t bytes, Bool to_device);
/* A staged one-plane IA44/AI44 image, never an Xlib or application pointer.
 * Dimensions follow the protocol's 16-bit range; extent includes row gaps. */
struct via_native_xvmc_image {
    const void *data;
    size_t bytes;
    size_t offset;
    size_t pitch;
    unsigned width;
    unsigned height;
    int format;
};
int viaNativeXvMCComposite(ScrnInfoPtr, ClientPtr, XID subpicture,
                          const struct via_native_xvmc_image *, int16_t src_x, int16_t src_y,
                          uint16_t width, uint16_t height, int16_t dst_x, int16_t dst_y);
int viaNativeXvMCClear(ScrnInfoPtr, ClientPtr, XID subpicture, int16_t x, int16_t y,
                      uint16_t width, uint16_t height, unsigned color);
/* Copied YUV triples (16 entries, 48 bytes), never an application pointer. */
int viaNativeXvMCPalette(ScrnInfoPtr, ClientPtr, XID subpicture, const void *, size_t bytes);
int viaNativeXvMCStatus(ScrnInfoPtr, ClientPtr, XID child, Bool subpicture, int *status);
/* Kernel-owned screen pixmap and clip, held by the native presenter. The
 * application bridge must resolve its drawable before calling this seam. */
struct via_native_xvmc_present {
    int16_t src_x, src_y, dst_x, dst_y;
    uint16_t src_width, src_height, dst_width, dst_height;
    unsigned flags;
};
int viaNativeXvMCPresent(ScrnInfoPtr, ClientPtr, XID surface, XID subpicture,
                        PixmapPtr destination, RegionPtr, const struct via_native_xvmc_present *);
int viaNativeXvMCHide(ScrnInfoPtr, ClientPtr, XID surface, XID subpicture);
struct via_native_xvmc_attribute {
    Atom atom;
    int flags, minimum, maximum;
    char name[64];
};
int viaNativeXvMCAttributes(ScrnInfoPtr, ClientPtr, XID context,
                           struct via_native_xvmc_attribute *, unsigned capacity, unsigned *count);
int viaNativeXvMCSetAttribute(ScrnInfoPtr, ClientPtr, XID context, Atom, int value);
int viaNativeXvMCGetAttribute(ScrnInfoPtr, ClientPtr, XID context, Atom, int *value);
/* Original subpicture disable before BO retirement or XVideo handoff.
 * expected==NULL is the original global port handoff; otherwise touch only
 * the BO actually selected by hardware. Caller holds native owner exclusion. */
int viaNativeXvMCVideoOff(ScrnInfoPtr, const uint32_t *expected);
struct via_native_xvmc_blend {
    int16_t sub_x, sub_y, surface_x, surface_y;
    uint16_t sub_width, sub_height, surface_width, surface_height;
};
/* source==0 uses BlendSubpicture's deferred association. Otherwise the whole
 * BlendSubpicture2 copies its original YV12/NV12 planes before associating.
 * subpicture==0 removes the association. All children need one actual parent. */
int viaNativeXvMCBlend(ScrnInfoPtr, ClientPtr, XID source, XID target, XID subpicture,
                      const struct via_native_xvmc_blend *);
struct via_native_xvmc_slice {
    const void *data; size_t bytes;
    bool separate_code; unsigned char code;
};
/* Kernel staging only. Resolve all references under one native presenter
 * transaction; no client-supplied device address, callback or mapping. */
int viaNativeXvMCDecode(ScrnInfoPtr, ClientPtr, XID target, XID past, XID future,
                       const XvMCMpegControl *, const XvMCQMatrix *,
                       const struct via_native_xvmc_slice *, size_t count);
/* Staged kernel-owned matrix input, applied to this client's typed context.
 * CPU-only update; subsequent frames use it until another selective load. */
int viaNativeXvMCLoadQMatrix(ScrnInfoPtr, ClientPtr, XID context, const XvMCQMatrix *);
#endif
#endif
