/* Production netif + thin entry points + complete original driver units.
 * Host services model claims, physical pages and an IRQ chain, not drivers.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/task.h>
#include <ciuki/mm.h>
#include <ciuki/timing.h>
#define NLC_FRAMEWORK_TEST
#include "netlinux_model.inc"
#pragma clang diagnostic ignored "-Wunused-function"
static unsigned mapped(void)
{unsigned count=0;for(unsigned i=0;i<NLC_DMA_MAPS;i++)count+=context.core.maps[i].active;return count;}
#include "netlinux_forcedeth_test.inc"
#include "netlinux_realtek_test.inc"
#include "netlinux_file_test.inc"
#include "netlinux_native_test.inc"
#undef inb
#undef outb
#undef udelay
#undef P2V
#define P2V(p) ((void *)(dma+((p)-0x100000u)))
static uint8_t inb(uint16_t p) {(void)p;return 0xff;}
static uint32_t inl(uint16_t p) {(void)p;return UINT32_MAX;}
static void outb(uint16_t p,uint8_t v) {(void)p;(void)v;}
static void outl(uint16_t p,uint32_t v) {(void)p;(void)v;}
static u32 read_eflags(void) {return flags;}
static u64 read_tsc_serialized(void) {return model.now*1000;}
struct ciuki_boot_info g_boot;
volatile u64 g_ticks;
u64 g_tsc_per_ms=1000;
bool g_cpu_tsc=true;
u64 ktime_cycles(void) {return model.now*1000;}
u64 deadline_after_ms(u32 ms) {return model.now+ms;}
bool deadline_passed(u64 deadline) {return (int64_t)(model.now-deadline)>=0;}
int udelay(u32 us) {return delay_us(&model,us);}
void task_sleep_ms(u32 ms) {T(flags==0x200);model.now+=ms;}
void task_yield(void) {}
void klog(const char *fmt,...) {(void)fmt;}
gen_t gen_alloc(void) {static gen_t n=1;return n++;}
void kmutex_init(struct kmutex *m) {memset(m,0,sizeof(*m));}
void kmutex_lock(struct kmutex *m) {T(flags==0x200 && !m->owner);m->owner=(void *)1;}
void kmutex_unlock(struct kmutex *m) {T(m->owner);m->owner=0;}
bool kmutex_lock_until(struct kmutex *m,u64 deadline)
{if(deadline_passed(deadline))return false;kmutex_lock(m);return true;}
void kwait_init(struct kwait *q) {memset(q,0,sizeof(*q));}
void kwait_wake_irq(struct kwait *q,bool io) {T(q && io && !flags);}
void kwait_wake_all(struct kwait *q) {T(q && flags==0x200);}
bool kwait_wait_until(struct kwait *q,kwait_cond_fn fn,void *arg,u64 deadline)
{(void)q;if(fn(arg))return true;model.now=deadline;return fn(arg);}
static unsigned physical_pages,physical_released,irq_added,irq_removed,mmio_maps,mmio_unmaps;
static unsigned framework_family;
static struct pci_func realtek_alias;
u32 pmm_alloc_contig(u32 pages) {T(pages==7 && !physical_pages);physical_pages=pages;return 0x100000;}
void pmm_free(u32 p) {T(physical_pages && p>=0x100000 && p<0x107000);physical_pages--;physical_released++;}
void *vmm_map_mmio(u32 p,u32 bytes,bool uncached)
{T(p==0xf0000000 && bytes==(framework_family==1 ? 4096u : 256u) && uncached);mmio_maps++;return framework_family==1 ? (void *)nf_regs : rt_regs;}
void vmm_revoke_mmio(void *mapping,u32 bytes)
{T(mapping==(framework_family==1 ? (void *)nf_regs : rt_regs) && bytes==(framework_family==1 ? 4096u : 256u));mmio_unmaps++;}
bool system_device_allowed(u32 id,const char *name) {(void)id;T(name);return true;}
bool pci_irq_routed(const struct pci_func *p) {return p->irq_line==11;}
static struct resource resources[8];
static unsigned resource_count;
const struct resource *registry_get(unsigned h) {return h<resource_count ? &resources[h] : 0;}
bool registry_valid(int h,gen_t g)
{return h>=0 && (unsigned)h<resource_count && resources[h].generation==g && resources[h].state!=RS_RELEASED && resources[h].state!=RS_QUARANTINED;}
int registry_claim(enum res_type type,u32 begin,u32 end,const char *owner,bool share)
{
    T(begin<end && owner && resource_count<ARRAY_SIZE(resources));
    for(unsigned i=0;i<resource_count;i++)if(resources[i].state!=RS_RELEASED && resources[i].type==type &&
        begin<resources[i].end && end>resources[i].start && !(share && resources[i].shareable))return -EBUSY;
    unsigned i=resource_count++;resources[i]=(struct resource){type,begin,end,owner,gen_alloc(),RS_CLAIMED,share};return (int)i;
}
int registry_activate(int h,gen_t g) {T(registry_valid(h,g) && resources[h].state==RS_CLAIMED);resources[h].state=RS_ACTIVE;return 0;}
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{T(registry_valid(h,g) && resources[h].state==RS_ACTIVE && proof(h,g));resources[h].state=RS_QUIESCING;return 0;}
int registry_release(int h,gen_t g)
{T(registry_valid(h,g) && resources[h].state==RS_QUIESCING);resources[h].state=RS_RELEASED;return 0;}
int registry_quarantine(int h,gen_t g) {T(registry_valid(h,g));resources[h].state=RS_QUARANTINED;return 0;}
static irq_chain_handler_t chained;
static const char *chained_owner;
int irq_chain_add(unsigned irq,irq_chain_handler_t fn,const char *owner)
{T(irq==11 && fn && owner && !chained);chained=fn;chained_owner=owner;irq_added++;return 0;}
int irq_chain_remove(unsigned irq,irq_chain_handler_t fn,const char *owner)
{T(irq==11 && fn==chained && !strcmp(owner,chained_owner));chained=0;chained_owner=0;irq_removed++;return 0;}
static bool never(const struct pci_func *p) {(void)p;return false;}
#define UNUSED_DRIVER(symbol) const struct netif_driver symbol={.name=#symbol,.match=never}
UNUSED_DRIVER(net_e100);UNUSED_DRIVER(net_rtl8139);UNUSED_DRIVER(net_ne2000);UNUSED_DRIVER(net_e1000);
UNUSED_DRIVER(net_pcnet);UNUSED_DRIVER(net_tulip);UNUSED_DRIVER(net_3c90x);UNUSED_DRIVER(net_rhine);
int net_e100_media(struct netif *d,unsigned a,unsigned b) {(void)d;(void)a;(void)b;return -EOPNOTSUPP;}
int net_e1000_media(struct netif *d,unsigned a,unsigned b) {(void)d;(void)a;(void)b;return -EOPNOTSUPP;}
#include "../../../src/kernel/core/irq_budget.c"
#include "../../../src/kernel/drivers/net.c"
static u32 rt_mmio_read(void *cookie,volatile void *mapping,unsigned reg)
{(void)cookie;T(mapping==rt_regs);return rt_read(0,reg,4);}
static void rt_mmio_write(void *cookie,volatile void *mapping,unsigned reg,u32 value)
{(void)cookie;T(mapping==rt_regs);rt_write(0,reg,value,4);}
static void framework_attach(unsigned family,unsigned identity)
{
    native_setup(family,identity);T(!nlc_native_stop(&device));
    framework_family=family;
    struct pci_func pci=device.pci;struct net_io io=device.io;
    if(family==2 && realtek_alias.vendor) {
        pci.vendor=realtek_alias.vendor;pci.device=realtek_alias.device;
        pci.sub_vendor=realtek_alias.sub_vendor;pci.sub_device=realtek_alias.sub_device;
    }
    pci.class_code=2;pci.subclass=0;pci.bar[0]=family==1 ? 0xf0000000 : 0x1001;
    if(family==2) {pci.bar[1]=pci.bar[2]=pci.bar[3]=0;pci.bar[identity==0x300 ? 2 : 1]=0xf0000004;io.read_mmio=rt_mmio_read;io.write_mmio=rt_mmio_write;}
    pci.command=(u16)get(model.config+4,2);
    memset(&device,0,sizeof(device));memset(resources,0,sizeof(resources));
    resource_count=physical_pages=physical_released=irq_added=irq_removed=mmio_maps=mmio_unmaps=0;
    devices[0]=&device;device_count=1;g_boot.flags=0;worker=0;worker_wait_ready=false;
    int attached=netif_attach(&device,&pci,&io);
    if(attached)fprintf(stderr,"framework family=%u identity=%x attach=%d reason=%s fault=%u\n",
        family,identity,attached,device.reason,device.fault_pending);
    if(attached && device.driver_context) {
        struct nlc_linux *c=device.driver_context;unsigned maps=0;
        for(unsigned i=0;i<NLC_DMA_MAPS;i++)maps+=c->core.maps[i].active;
        fprintf(stderr,"probed=%u opened=%u corefault=%u registered=%u maps=%u phyreads=%u cmd=%x\n",
            c->probed,c->opened,c->core.fault,c->registered,maps,rt_mdio_reads,rt_regs[0x37]);
    }
    T(!attached);
    T(device.ready && device.running && device.irq_attached && !device.external_owner);
    T(device.driver_context && ((struct nlc_linux *)device.driver_context)->record_owned);
    if(family==2)T(nlc_netif_bar(&device)==(identity==0x300 ? 2u : 1u));
    T(physical_pages==7 && resource_count==3 && irq_added==1);
}
static void framework_test(unsigned family,unsigned identity)
{
    framework_attach(family,identity);
    u8 frame[60];memset(frame,0x42,sizeof(frame));frame[12]=8;frame[13]=0;
    for(unsigned repeat=0;repeat<16;repeat++) {
        T(!netif_transmit(&device,device.generation,frame,60));
        native_rx(frame);u32 f=irq_save();T(chained(11,chained_owner));irq_restore(f);
        T(!device.queue_count);T(netif_poll(&device));
        struct net_packet packet;T(netif_pop(&device,&packet));T(packet.length==60 && !memcmp(packet.data,frame,60));
    }
    T(device.stats.tx_submitted==16 && device.stats.tx_completed==16 && device.stats.rx_packets==16);
    T(!netif_promiscuous(&device,device.generation,true));T(device.promiscuous);
    T(!netif_promiscuous(&device,device.generation,false));T(!device.promiscuous);
    const u8 multicast[2][6]={{1,0,0x5e,0,0,1},{1,0,0x5e,0,0,2}};
    kmutex_lock(&device.mutex);
    T(!(family ? nlc_native_multicast(&device,multicast,2,false) : net_sis900_multicast(&device,multicast,2,false)));
    const u8 unicast[1][6]={{2,0,0,0,0,1}};
    T(nlc_native_multicast(&device,unicast,1,false)==-EINVAL);
    kmutex_unlock(&device.mutex);
    for(unsigned cycle=0;cycle<2;cycle++) {
        native_rx(frame);T(net_power_resume_ready());T(!net_power_suspend());
        T(device.suspended && !device.running && !device.driver_context && physical_pages==7 && irq_removed==0);
        T(!net_power_resume());T(!device.suspended && device.running && device.ready && device.driver_context);
        struct net_device *n=((struct nlc_linux *)device.driver_context)->netdev;
        T(n->multicast_count==2 && !(n->flags&IFF_ALLMULTI));
        for(unsigned i=0;i<2;i++)T(!memcmp(n->multicast[i].addr,multicast[i],6));
        T(!netif_poll(&device) && !device.queue_count);
        T(!netif_transmit(&device,device.generation,frame,60));T(!netif_poll(&device));
    }
    T(!netif_stop(&device));T(!device.driver_context && !device.dma && !physical_pages && !allocations);
    T(physical_released==7 && irq_removed==1 && !chained && mmio_maps==mmio_unmaps);
    for(unsigned i=0;i<resource_count;i++)T(resources[i].state==RS_RELEASED);
}
static void framework_bar_refusal_tests(void)
{
    framework_test(2,0x300);
    struct pci_func original=device.pci;struct net_io io=device.io;
    for(unsigned kind=0;kind<3;kind++) {
        struct pci_func pci=original;
        if(kind==0)pci.bar[2]=0; /* No MMIO resource. */
        if(kind==1)pci.bar[3]=1; /* 64-bit aperture above 4 GiB. */
        if(kind==2)pci.bar[2]=0xf0000002; /* Reserved memory type. */
        memset(&device,0,sizeof(device));resource_count=mmio_maps=0;
        T(netif_attach(&device,&pci,&io)==-NET_ENODEV);
        T(!strcmp(device.reason,"invalid_bar"));
        T(!resource_count && !mmio_maps && !physical_pages && !allocations);
    }
}
static void framework_fault_test(unsigned family,bool power_fault)
{
    framework_attach(family,family==1 ? 0x0056 : family==2 ? 0x008 : 0x900);
    u32 *word=0,saved=0;
    if(power_fault) {
        T(!netif_promiscuous(&device,device.generation,true));
        T(!net_power_suspend());
        word=(u32 *)(device.dma+PAGE_SIZE-NLC_FILTER_RESERVE);saved=*word;*word^=1;
        T(net_power_resume()<0);
    } else {
        if(family==1)word=nf_desc(false,0)+1;
        else if(family==2)word=(u32 *)&((struct rt_desc *)bus_pointer(get(rt_regs+0xe4,4),16))->bus;
        else word=&((struct descriptor *)bus_pointer(get(model.registers+0x30,4),12))->buffer;
        saved=*word;*word+=1;T(!netif_poll(&device));
    }
    T(device.quarantined && !device.ready && !device.running && !device.irq_attached);
    T(device.stats.quarantines==1 && device.driver_context && physical_pages==7 && !physical_released);
    for(unsigned i=0;i<resource_count;i++)T(resources[i].state==RS_QUARANTINED);
    T(netif_stop(&device)==-EIO);T(physical_pages==7 && !physical_released);
    /* Repair the modeled hardware only after checking quarantine retention.
     * There is no corresponding runtime fault-clear/release API. */
    *word=saved;struct nlc_linux *c=device.driver_context;
    c->core.fault=false;device.fault_pending=false;
    T(!nlc_native_stop(&device));T(!allocations && nlc_native_idle(&device));
    physical_pages=0;
}
int main(void)
{
    framework_test(0,0x900);framework_test(0,0x7016);
    static const unsigned ids[]={0x01c3,0x0066,0x00d6,0x0086,0x008c,0x00e6,0x00df,0x0056,0x0057,0x0037,0x0038};
    for(unsigned i=0;i<ARRAY_SIZE(ids);i++)framework_test(1,ids[i]);
    static const unsigned xids[]={0,0x008,0x040,0x100,0x180,0x980,0x300};
    for(unsigned i=0;i<ARRAY_SIZE(xids);i++)framework_test(2,xids[i]);
    native_tbi=true;framework_test(2,0);native_tbi=false;
    static const struct pci_func aliases[]={
        {.vendor=0x10ec,.device=0x8129},{.vendor=0x10ec,.device=0x8167},
        {.vendor=0x1186,.device=0x4300},{.vendor=0x1186,.device=0x4302},
        {.vendor=0x1259,.device=0xc107},{.vendor=0x16ec,.device=0x0116},
        {.vendor=0x1737,.device=0x1032,.sub_device=0x24},
        {.vendor=0x1186,.device=0x4300,.sub_vendor=0x1186,.sub_device=0x4b10},
        {.vendor=0x10ec,.device=0x8168},{.vendor=0x10ff,.device=0x8168},
        {.vendor=0x0001,.device=0x8168,.sub_device=0x2410}};
    for(unsigned i=0;i<ARRAY_SIZE(aliases);i++) {
        realtek_alias=aliases[i];struct pci_func identity=realtek_alias;identity.class_code=2;
        T(net_r8169.match(&identity));identity.class_code=1;T(!net_r8169.match(&identity));
        framework_test(2,identity.device==0x8168 ? 0x300 : 0x008);
    }
    realtek_alias=(struct pci_func){0};
    framework_bar_refusal_tests();
    for(unsigned family=0;family<3;family++) {framework_fault_test(family,false);framework_fault_test(family,true);}
    printf("netlinux production framework: %u checks passed\n",checks);return 0;
}
