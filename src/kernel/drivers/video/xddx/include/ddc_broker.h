/* Native VBE/DDC marshalling through the leased firmware broker.
 * Private kernel interface. SPDX-License-Identifier: MIT */
#ifndef XDDX_DDC_BROKER_H
#define XDDX_DDC_BROKER_H
#include "bios.h"
#if __STDC_HOSTED__
#include <string.h>
#endif
/* page validates the allocated low-memory extent. call is the canonical
 * normalized broker: 4F00 includes its scrubbed info and mode list. */
static inline int xddx_ddc_broker(void *ctx, struct xddx_regs *x,
    int (*call)(void *, struct xddx_regs *, void *, unsigned),
    void *(*page)(void *, uint32_t linear, unsigned bytes))
{
    if (!x || x->num != 0x10 || x->cx ||
        (x->ax != 0x4f00 && !(x->ax == 0x4f15 && (x->bx == 0 || (x->bx == 1 && !x->dx))))) return -22;
    unsigned bytes = x->ax == 0x4f00 ? XDDX_VBE_INFO_BYTES : x->bx == 1 ? 128 : 0;
    unsigned copy = x->ax == 0x4f00 ? 512 : bytes;
    uint32_t linear = (uint32_t)x->es * 16 + (uint16_t)x->di;
    void *destination = copy ? page(ctx, linear, copy) : NULL;
    if (copy && !destination) return -22;
    uint8_t data[XDDX_VBE_INFO_BYTES];
    struct xddx_regs r = *x;
    int e = call(ctx, &r, bytes ? data : NULL, bytes);
    if (!e) {
        if (copy && r.ax == 0x004f) memcpy(destination, data, copy);
        r.es = x->es; r.di = x->di; *x = r;
    }
    return e;
}
#endif
