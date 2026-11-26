/* Whole Linux v6.12 sis900 driver: private native netif glue.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "netlinux/native.h"
static bool sis_match(const struct pci_func *p)
{
    return p->vendor == 0x1039 && (p->device == 0x0900 || p->device == 0x7016) &&
        p->class_code == 2 && !p->subclass;
}
const struct netif_driver net_sis900 = NLC_NATIVE_DRIVER("sis900",sis_match,256,0);
int net_sis900_multicast(struct netif *d,const uint8_t (*a)[6],unsigned count,bool all)
{return nlc_native_multicast(d,a,count,all);}
