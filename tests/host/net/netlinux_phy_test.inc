/* Execute the complete PHY configuration donor on an owning MDIO fixture.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki_r8169/r8169.h>
struct phy_fixture {
    u16 page,regs[4][32];
    unsigned count,fail_at;
    struct {u16 page,reg,value;} writes[256];
};
static int phy_model_read(void *cookie,unsigned reg)
{
    struct phy_fixture *m=cookie;
    if(reg==31)return m->page;
    T(m->page<4);return m->regs[m->page][reg];
}
static int phy_model_write(void *cookie,unsigned reg,u16 value)
{
    struct phy_fixture *m=cookie;T(m->count<ARRAY_SIZE(m->writes));
    m->writes[m->count].page=m->page;m->writes[m->count].reg=(u16)reg;
    m->writes[m->count++].value=value;
    if(m->fail_at && m->count==m->fail_at)return -EIO;
    if(reg==31)m->page=value;
    else {T(m->page<4);m->regs[m->page][reg]=value;}
    return 0;
}
static void phy_tests(void)
{
    init();
    struct phy_fixture m={0};
    struct phy_device p={.dev={.context=&context},.cookie=&m,.read=phy_model_read,.write=phy_model_write};
    /* Exact S-family batch is run by both PCI original MAC variants. */
    const enum mac_version versions[]={RTL_GIGA_MAC_VER_02,RTL_GIGA_MAC_VER_03,
        RTL_GIGA_MAC_VER_04,RTL_GIGA_MAC_VER_05,RTL_GIGA_MAC_VER_06};
    for(unsigned i=0;i<ARRAY_SIZE(versions);i++) {
        memset(&m,0,sizeof(m));r8169_hw_phy_config(0,&p,versions[i]);
        T(!p.error && !p.locks && !m.page && m.count);
        if(i<2) {
            T(m.count==51);T(m.writes[0].reg==31 && m.writes[0].value==1);
            T(m.regs[1][6]==0x006e && m.regs[1][8]==0x0708 && m.regs[1][0x18]==0x65c7);
            T(m.regs[0][0]==0x9200 && !m.regs[0][0xb]);
        } else if(i==2) {
            T(m.count==3 && m.regs[2][1]==0x90d0);
        } else {
            T(m.regs[1][0x17]==0x0cc0 && m.count>25);
            T(m.regs[1][0x18]==(i==3 ? 0xf5c7 : 0x67c7));
        }
    }
    memset(&m,0,sizeof(m));m.page=2;m.regs[1][4]=0xf0;
    T(!phy_modify_paged(&p,1,4,0xf0,3));T(m.page==2 && m.regs[1][4]==3 && !p.locks);
    /* Failed data write still restores the previous page and retains its
     * first error even when the caller ignores the donor's void result. */
    memset(&m,0,sizeof(m));m.page=2;m.fail_at=2;p.error=0;
    T(phy_write_paged(&p,1,4,9)==-EIO);T(m.page==2 && !p.locks && p.error==-EIO);
    memset(&m,0,sizeof(m));m.page=2;m.fail_at=3;p.error=0;
    T(phy_write_paged(&p,1,4,9)==-EIO);T(!p.locks && p.error==-EIO);
    memset(&m,0,sizeof(m));m.page=2;m.fail_at=1;p.error=0;
    T(phy_write_paged(&p,1,4,9)==-EIO);T(m.page==2 && !p.locks && p.error==-EIO);
    T(context.core.fault && device.fault_pending);nlc_linux_release(&context);T(!allocations);nlc_linux_leave(&context);
}
