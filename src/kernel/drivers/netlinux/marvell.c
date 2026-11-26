/* Private Marvell platform services. SPDX-License-Identifier: GPL-2.0-only */
#include "marvell.h"
void nlc_linux_copy_io(void *memory,volatile void *io,size_t bytes,bool to_io)
{
    u8 *p=memory;volatile u8 *q=io;
    for(size_t i=0;i<bytes;i++) {
        if(to_io)nlc_linux_write(p[i],q+i,1);
        else p[i]=(u8)nlc_linux_read(q+i,1);
    }
}
void nlc_linux_dev_close(struct net_device *n)
{
    if(!n || !n->running)return;
    if(n->netdev_ops->ndo_stop(n))nlc_linux_warn(true);
    else {n->running=false;n->flags&=~IFF_UP;}
}
int nlc_linux_find_capability(struct pci_dev *p,unsigned id)
{
    u16 status;u8 next;
    if(!p || pci_read_config_word(p,PCI_STATUS,&status) || !(status&0x10) ||
       pci_read_config_byte(p,0x34,&next))return 0;
    u64 seen=0;
    for(unsigned count=0;next && count<48;count++) {
        next&=0xfc;
        if(next<0x40 || (seen&(1ull<<(next/4))))break;
        seen|=1ull<<(next/4);
        u8 cap;
        if(pci_read_config_byte(p,next,&cap))break;
        if(cap==id)return next;
        if(pci_read_config_byte(p,next+1,&next))break;
    }
    return 0;
}
bool nlc_linux_vpd_wait(struct pci_dev *p,unsigned cap,bool ready)
{
    for(unsigned i=0;i<1000;i++) {
        u16 value;
        if(pci_read_config_word(p,cap+PCI_VPD_ADDR,&value) || value==0xffff)break;
        if(!!(value&PCI_VPD_ADDR_F)==ready)return true;
        nlc_linux_delay(1);
    }
    nlc_linux_warn(true);return false;
}
void nlc_linux_napi_sync(struct napi_struct *n)
{
    if(!n || !n->dev || n->dev->context!=nlc_linux_active || n->core.running)nlc_linux_warn(true);
}
void nlc_linux_timer_shutdown(struct timer_list *t)
{if(t) {t->shutdown=true;nlc_linux_timer_del(t);}}
int nlc_linux_vpd_read(struct pci_dev *p,unsigned offset,unsigned length,void *buffer)
{
    unsigned cap=(unsigned)nlc_linux_find_capability(p,PCI_CAP_ID_VPD);
    if(!cap)return -ENODEV;
    if(!buffer || offset>=0x8000 || length>0x8000-offset)return -EINVAL;
    u8 *out=buffer;
    for(unsigned i=0;i<length;) {
        unsigned at=(offset+i)&~3u;u32 value;
        if(pci_write_config_word(p,cap+PCI_VPD_ADDR,(u16)at) ||
           !nlc_linux_vpd_wait(p,cap,true) || pci_read_config_dword(p,cap+PCI_VPD_DATA,&value))return -EIO;
        do {out[i]=(u8)(value>>(8*((offset+i)&3)));i++;}while(i<length && ((offset+i)&3));
    }
    return (int)length;
}
int nlc_linux_vpd_write(struct pci_dev *p,unsigned offset,unsigned length,const void *buffer)
{
    unsigned cap=(unsigned)nlc_linux_find_capability(p,PCI_CAP_ID_VPD);
    if(!cap)return -ENODEV;
    if(!buffer || (offset&3) || (length&3) || offset>=0x8000 || length>0x8000-offset)return -EINVAL;
    const u8 *bytes=buffer;
    for(unsigned i=0;i<length;i+=4) {
        u32 value=bytes[i]|(u32)bytes[i+1]<<8|(u32)bytes[i+2]<<16|(u32)bytes[i+3]<<24;
        if(pci_write_config_dword(p,cap+PCI_VPD_DATA,value) ||
           pci_write_config_word(p,cap+PCI_VPD_ADDR,(u16)(offset+i)|PCI_VPD_ADDR_F) ||
           !nlc_linux_vpd_wait(p,cap,false))return -EIO;
    }
    return (int)length;
}
