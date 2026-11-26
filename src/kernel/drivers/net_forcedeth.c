/* Whole Linux v6.12 forcedeth driver: private native netif glue.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "netlinux/native.h"
static bool nf_match(const struct pci_func *p)
{
    return p->vendor == 0x10de && (p->device == 0x01c3 || p->device == 0x0066 ||
           p->device == 0x00d6 || p->device == 0x0086 || p->device == 0x008c ||
           p->device == 0x00e6 || p->device == 0x00df || p->device == 0x0056 ||
           p->device == 0x0057 || p->device == 0x0037 || p->device == 0x0038) &&
           p->class_code == 2 && !p->subclass;
}
const struct netif_driver net_forcedeth = NLC_NATIVE_DRIVER("forcedeth",nf_match,4096,0);
