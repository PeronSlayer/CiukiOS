/* Whole Linux v6.12 r8169 driver: private native netif glue.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "netlinux/native.h"
static bool r69_match(const struct pci_func *p)
{
    if (p->class_code != 2 || p->subclass) return false;
    return (p->vendor == 0x10ec && (p->device == 0x8169 || p->device == 0x8167 || p->device == 0x8129 || p->device == 0x8168)) ||
        (p->vendor == 0x10ff && p->device == 0x8168) ||
        (p->vendor == 0x0001 && p->device == 0x8168 && p->sub_device == 0x2410) ||
        (p->vendor == 0x1186 && (p->device == 0x4300 || p->device == 0x4302)) ||
        (p->vendor == 0x1259 && p->device == 0xc107) ||
        (p->vendor == 0x16ec && p->device == 0x0116) ||
        (p->vendor == 0x1737 && p->device == 0x1032 && p->sub_device == 0x0024);
}
const struct netif_driver net_r8169 = NLC_NATIVE_DRIVER("r8169",r69_match,256,1);
