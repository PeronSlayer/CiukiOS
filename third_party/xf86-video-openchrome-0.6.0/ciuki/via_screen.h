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
#endif
