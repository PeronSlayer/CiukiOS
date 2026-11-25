/* C22 service regressions, independent register encodings.
 * SPDX-License-Identifier: GPL-2.0-only */
static unsigned phy_adjustments,phy_reset_delay;
static u64 phy_reset_until;
static u16 phy_last_reset;
static int lifecycle_read(void *cookie,unsigned reg)
{
    T(cookie==&model);
    if(!reg && (model.phy[1][0]&BMCR_RESET) && model.now>=phy_reset_until)
        model.phy[1][0]&=~(BMCR_RESET|BMCR_ANRESTART);
    return model.phy[1][reg];
}
static int lifecycle_write(void *cookie,unsigned reg,u16 value)
{
    T(cookie==&model);model.phy[1][reg]=value;
    if(!reg && (value&BMCR_RESET)) {phy_last_reset=value;phy_reset_until=model.now+phy_reset_delay;}
    return 0;
}
static void lifecycle_adjust(struct net_device *n)
{T(n->phydev && n->carrier==n->phydev->link);phy_adjustments++;}
static void phy_lifecycle_tests(void)
{
    init();struct net_device n={.context=&context};
    struct phy_device p={.dev={.context=&context},.cookie=&model,.read=lifecycle_read,.write=lifecycle_write,
        .drv=&model,.autoneg=1,.started=true,.max_speed=100};
    T(!nlc_phy_connect(&n,&p,lifecycle_adjust,PHY_INTERFACE_MODE_MII));
    for(unsigned local=0;local<4;local++)for(unsigned peer=0;peer<4;peer++) {
        model.phy[1][4]=(u16)(0x1e1|((local&1)?0x400:0)|((local&2)?0x800:0));
        model.phy[1][5]=(u16)(0x1e1|((peer&1)?0x400:0)|((peer&2)?0x800:0));
        nlc_phy_link(&p);T(p.link && p.speed==100 && p.duplex==DUPLEX_FULL);
        bool both=(local&peer&1)!=0;
        bool asym=(local&peer&2)!=0;
        T(p.pause_rx==(both || (asym && (local&1))));
        T(p.pause_tx==(both || (asym && (peer&1))));
    }
    model.phy[1][0]|=BMCR_ANRESTART;nlc_phy_link(&p);T(!p.link && p.speed==SPEED_UNKNOWN);
    model.phy[1][0]&=~BMCR_ANRESTART;model.phy[1][1]&=~BMSR_ANEGCOMPLETE;
    nlc_phy_link(&p);T(!p.link && p.duplex==DUPLEX_UNKNOWN);
    model.phy[1][1]|=BMSR_ANEGCOMPLETE;model.phy[1][4]=model.phy[1][5]=0x61|0x80;
    nlc_phy_link(&p);T(p.link && p.speed==100 && p.duplex==DUPLEX_HALF && !p.pause_rx && !p.pause_tx);
    model.phy[1][0]=BMCR_SPEED100|BMCR_FULLDPLX;model.phy[1][5]=0;
    nlc_phy_link(&p);T(p.link && p.speed==100 && p.duplex==DUPLEX_FULL);
    model.phy[1][1]=0xffff;nlc_phy_link(&p);
    T(!p.link && p.error==-EIO && context.core.fault && device.fault_pending);
    nlc_phy_stop(&p);nlc_phy_disconnect(&p);T(!n.phydev);
    nlc_linux_release(&context);nlc_linux_leave(&context);
    for(unsigned round=0;round<3;round++) {
        init();p=(struct phy_device){.dev={.context=&context},.cookie=&model,.read=lifecycle_read,
            .write=lifecycle_write,.drv=&model,.autoneg=1};
        phy_reset_delay=round==0 ? 0 : round==1 ? 590 : 650;
        u64 begin=model.now;int e=nlc_phy_reset(&p);
        T((phy_last_reset&(BMCR_RESET|BMCR_ANRESTART))==(BMCR_RESET|BMCR_ANRESTART));
        if(round<2)T(!e && model.now-begin==(round==0?51:601) && !context.core.fault);
        else T(e==-ETIME && model.now-begin==600 && context.core.fault);
        nlc_linux_release(&context);T(!allocations);nlc_linux_leave(&context);
    }
}
