/* Native server helpers for source consumers; shared by every DDX.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include <string.h>
#include "picturestr.h"
#include "xddx_events.h"

/* render/matrix.c delegates this to pixman_transform_point: homogeneous
 * 16.16 coordinates, failure for a zero divisor or out-of-range result.
 * Checked integer arithmetic keeps both kernel and host free of FP here. */
Bool PictureTransformPoint(PictTransformPtr transform, PictVectorPtr vector)
{
    if (!transform || !vector) return FALSE;
    int64_t sum[3] = {0};
    for (unsigned i = 0; i < 3; i++)
        for (unsigned j = 0; j < 3; j++) {
            int64_t product = (int64_t)transform->matrix[i][j] * vector->vector[j];
            if (__builtin_add_overflow(sum[i], product, &sum[i])) return FALSE;
        }
    if (!sum[2]) return FALSE;
    PictVector result = {{0, 0, 65536}};
    for (unsigned i = 0; i < 2; i++) {
        Bool negative = (sum[i] < 0) != (sum[2] < 0);
        uint64_t numerator = sum[i] < 0 ? 0ull - (uint64_t)sum[i] : (uint64_t)sum[i];
        uint64_t denominator = sum[2] < 0 ? 0ull - (uint64_t)sum[2] : (uint64_t)sum[2];
        uint64_t whole = numerator / denominator, rem = numerator % denominator;
        if (whole > 32768) return FALSE;
        uint32_t fraction = 0;
        for (unsigned bit = 0; bit < 16; bit++) {
            rem <<= 1; fraction <<= 1;
            if (rem >= denominator) { rem -= denominator; fraction |= 1; }
        }
        uint64_t fixed = whole * 65536 + fraction;
        if (fixed > (negative ? 2147483648ull : 2147483647ull)) return FALSE;
        result.vector[i] = negative ? (int32_t)(0u - (uint32_t)fixed) : (int32_t)fixed;
    }
    *vector = result; return TRUE;
}

Bool wfbScreenInit(ScreenPtr screen, pointer bits, int w, int h, int dx, int dy, int pitch, int bpp,
                    SetupWrapProcPtr setup, FinishWrapProcPtr finish)
{
    (void)screen; (void)bits; (void)w; (void)h; (void)dx; (void)dy; (void)pitch; (void)bpp;
    (void)setup; (void)finish;
    /* WFB swizzled CPU access is only requested on NV50+ by this DDX.
     * The bound nouveau module admits NV30/NV40/G7x. Never report an
     * installed WFB wrapper while using linear FB access instead. */
    return FALSE;
}
Bool wfbPictureInit(ScreenPtr screen, PictFormatPtr formats, int n)
{ (void)screen; (void)formats; (void)n; return FALSE; }

Bool PictureSetSubpixelOrder(ScreenPtr screen, int order)
{
    if (!xddx_current || !screen || order < 0 || order > SubPixelNone ||
        screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS) return FALSE;
    struct xddx_screen *s = &xddx_current->screens[screen->myNum];
    if (&s->screen != screen || !s->scrn || s->scrn->pScreen != screen) return FALSE;
    screen->subpixel_order = order;
    return TRUE;
}

int pci_device_cfg_read(struct pci_device *dev, void *data, pciaddr_t offset,
                        pciaddr_t bytes, pciaddr_t *read)
{
    if (read) *read = 0;
    if ((!data && bytes) || offset > 256 || bytes > 256 - offset) return 22;
    unsigned char *out = data;
    for (pciaddr_t done = 0; done < bytes;) {
        uint32_t value;
        int err = pci_device_cfg_read_u32(dev, &value, (offset + done) & ~(pciaddr_t)3);
        if (err) {
            if (xddx_current && !xddx_current->fault) xddx_current->fault = "config_read_failed";
            return err;
        }
        unsigned shift = (unsigned)((offset + done) & 3);
        do {
            out[done++] = (unsigned char)(value >> (8 * shift++));
            if (read) *read = done;
        } while (done < bytes && shift < 4);
    }
    return 0;
}
int pci_device_cfg_write(struct pci_device *dev, const void *data, pciaddr_t offset,
                         pciaddr_t bytes, pciaddr_t *written)
{
    if (written) *written = 0;
    if ((!data && bytes) || offset > 256 || bytes > 256 - offset) return 22;
    if (bytes && (!xddx_current || xddx_current->fault)) return 5;
    const unsigned char *in = data;
    for (pciaddr_t done = 0; done < bytes;) {
        uint32_t value = 0, mask = 0;
        unsigned shift = (unsigned)((offset + done) & 3), part = 0;
        do {
            value |= (uint32_t)in[done + part] << (8 * shift);
            mask |= 255u << (8 * shift++);
            part++;
        } while (done + part < bytes && shift < 4);
        int err = pci_device_cfg_write_bits(dev, mask, value, (offset + done) & ~(pciaddr_t)3);
        if (err) return err;
        done += part;
        if (written) *written = done;
    }
    return 0;
}
int xf86GetDepth(void)
{
    return xddx_current && xddx_current->current && xddx_current->current->scrn ?
        xddx_current->current->scrn->depth : -1;
}
#if !__STDC_HOSTED__
char *strcat(char *dst, const char *src)
{
    char *out = dst + strlen(dst);
    while ((*out++ = *src++)) {}
    return dst;
}
#endif
