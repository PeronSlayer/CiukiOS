/* SiS APC uses the native RTC owner and the enumerated PCI bridge.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include "../../fs/fs_port.h"
#include "internal.h"
int nlc_linux_sis_apc(struct pci_dev *p,struct net_device *n)
{
    if(!p || !n || p->dev.context!=n->context)return 0;
    struct pci_dev *bridge=nlc_linux_pci_get(0x1039,0x0008,0);
    if(!bridge)bridge=nlc_linux_pci_get(0x1039,0x0018,0);
    if(!bridge)return 0;
    u32 flags=irq_save();u8 saved=0,check=0,address[6];
    int e=nlc_linux_config_read(bridge,0x48,1,&saved);
    if(!e && saved==0xff)e=-EIO;
    bool touched=!e;
    if(!e)e=nlc_linux_config_write(bridge,0x48,1,saved|0x40);
    if(!e)e=nlc_linux_config_read(bridge,0x48,1,&check);
    if(!e && check!=(u8)(saved|0x40))e=-EIO;
    if(!e)for(unsigned i=0;i<6;i++)address[i]=fs_cmos_read((u8)(9+i));
    if(touched) {
        int restore=nlc_linux_config_write(bridge,0x48,1,saved);
        if(!restore)restore=nlc_linux_config_read(bridge,0x48,1,&check);
        if(!restore && check!=saved)restore=-EIO;
        if(!e)e=restore;
    }
    irq_restore(flags);nlc_linux_pci_put(bridge);
    if(e) {nlc_linux_warn(true);return 0;}
    eth_hw_addr_set(n,address);return 1;
}
