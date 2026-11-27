/* Shared native claim/original-unit resource selection.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETLINUX_RESOURCE_H
#define CIUKI_NETLINUX_RESOURCE_H
#include <ciuki/net.h>
static inline unsigned nlc_netif_bar(const struct netif *d)
{
    /* Original r8169 selects its first MMIO resource: PCI BAR1 and
     * PCIe BAR2 are both valid. Never treat a 64-bit upper half as a BAR. */
    if(d->driver!=&net_r8169 || d->driver->bar!=1)return d->driver->bar;
    for(unsigned i=0;i<6;i++) {
        uint32_t bar=d->pci.bar[i];
        if(bar && !(bar&1))return i;
    }
    return 6;
}
#endif
