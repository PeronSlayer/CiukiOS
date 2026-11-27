/* Native server helpers for source consumers; shared by every DDX.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include <string.h>
#include "picturestr.h"

CARD32 xorgGetVersion(void) { return XORG_VERSION_CURRENT; }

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
