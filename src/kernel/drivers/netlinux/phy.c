/* Page/error semantics follow Linux v6.12 phy-core.c; access remains with
 * the serialized native device owner. SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
static int remember(struct phy_device *p,int e)
{
    if(p && e<0) {if(!p->error)p->error=e;nlc_linux_warn(true);}
    return e;
}
void nlc_phy_lock(struct phy_device *p)
{
    if(!p || !nlc_linux_active || p->dev.context!=nlc_linux_active || p->locks) {
        if(p)remember(p,-EBUSY);nlc_linux_warn(true);return;
    }
    p->locks=1;
}
void nlc_phy_unlock(struct phy_device *p)
{
    if(!p || p->locks!=1) {nlc_linux_warn(true);return;}
    p->locks=0;
}
int nlc_phy_read(struct phy_device *p,unsigned reg)
{
    if(!p || !p->read || reg>31 || p->dev.context!=nlc_linux_active)return remember(p,-EINVAL);
    int v=p->read(p->cookie,reg);
    return remember(p,v>0xffff ? -EIO : v);
}
int nlc_phy_write(struct phy_device *p,unsigned reg,u16 value)
{
    if(!p || !p->write || reg>31 || p->dev.context!=nlc_linux_active)return remember(p,-EINVAL);
    int e=p->write(p->cookie,reg,value);return remember(p,e>0 ? -EIO : e);
}
int nlc_phy_modify(struct phy_device *p,unsigned reg,u16 mask,u16 value)
{
    int old=nlc_phy_read(p,reg);if(old<0)return old;
    u16 next=((u16)old&~mask)|value;
    return next==(u16)old ? 0 : nlc_phy_write(p,reg,next);
}
int nlc_phy_select_page(struct phy_device *p,int page)
{
    nlc_phy_lock(p);
    if(!p || p->locks!=1)return -EINVAL;
    int old=nlc_phy_read(p,31);if(old<0)return old;
    if(old!=page) {
        int e=nlc_phy_write(p,31,(u16)page);if(e<0)return e;
    }
    return old;
}
int nlc_phy_restore_page(struct phy_device *p,int old,int result)
{
    /* Preserve the first error; restore after a failed data transaction. */
    if(old<0)result=old;
    else {
        int e=nlc_phy_write(p,31,(u16)old);
        if(result>=0 && e<0)result=e;
    }
    nlc_phy_unlock(p);return result;
}
int nlc_phy_read_paged(struct phy_device *p,int page,unsigned reg)
{
    int old=nlc_phy_select_page(p,page);
    return nlc_phy_restore_page(p,old,old<0 ? old : nlc_phy_read(p,reg));
}
int nlc_phy_write_paged(struct phy_device *p,int page,unsigned reg,u16 v)
{
    int old=nlc_phy_select_page(p,page);
    return nlc_phy_restore_page(p,old,old<0 ? old : nlc_phy_write(p,reg,v));
}
int nlc_phy_modify_paged(struct phy_device *p,int page,unsigned reg,u16 mask,u16 v)
{
    int old=nlc_phy_select_page(p,page);
    return nlc_phy_restore_page(p,old,old<0 ? old : nlc_phy_modify(p,reg,mask,v));
}
int nlc_phy_write_mmd(struct phy_device *p,int devad,u16 reg,u16 value)
{
    if(devad<0 || devad>31)return -EINVAL;
    nlc_phy_lock(p);
    int e=nlc_phy_write(p,MII_MMD_CTRL,(u16)devad);
    if(!e)e=nlc_phy_write(p,MII_MMD_DATA,reg);
    if(!e)e=nlc_phy_write(p,MII_MMD_CTRL,(u16)(devad|MII_MMD_CTRL_NOINCR));
    if(!e)e=nlc_phy_write(p,MII_MMD_DATA,value);
    nlc_phy_unlock(p);return e;
}
