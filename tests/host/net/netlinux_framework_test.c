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
#include "netlinux_remaining_test.inc"
#include "netlinux_velocity_test.inc"
#include "netlinux_b44_test.inc"
#include "netlinux_skge_test.inc"
#include "netlinux_sky2_test.inc"
#include "netlinux_3c509_test.inc"
#include "netlinux_ne_isa_test.inc"
#undef inb
#undef outb
#undef udelay
#undef P2V
#define P2V(p) ((void *)(dma+((p)-device.dma_phys)))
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
static bool isa_low_unavailable;
static unsigned physical_pages,physical_released,irq_added,irq_removed,mmio_maps,mmio_unmaps;
static unsigned framework_family;
static struct pci_func realtek_alias;
u32 pmm_alloc_contig(u32 pages) {T(pages==7 && !physical_pages);physical_pages=pages;return isa_low_unavailable ? 0x2000000 : 0x100000;}
u32 pmm_alloc_dma_run(u32 pages,u32 alignment) {T(alignment==1);return isa_low_unavailable ? 0 : pmm_alloc_contig(pages);}
void pmm_free(u32 p) {T(physical_pages && p>=device.dma_phys && p<device.dma_phys+7*4096);physical_pages--;physical_released++;}
void *vmm_map_mmio(u32 p,u32 bytes,bool uncached)
{T(p==0xf0000000 && bytes==(framework_family>=8 ? 0x4000u : framework_family==7 ? 8192u : framework_family==1 ? 4096u : 256u) && uncached);mmio_maps++;return framework_family==9 ? sy.regs : framework_family==8 ? mv.regs : framework_family==7 ? bcm.regs[0] : framework_family>=3 ? more.regs : framework_family==1 ? (void *)nf_regs : rt_regs;}
void vmm_revoke_mmio(void *mapping,u32 bytes)
{T(mapping==(framework_family==9 ? (void *)sy.regs : framework_family==8 ? (void *)mv.regs : framework_family==7 ? (void *)bcm.regs[0] : framework_family>=3 ? (void *)more.regs : framework_family==1 ? (void *)nf_regs : rt_regs) && bytes==(framework_family>=8 ? 0x4000u : framework_family==7 ? 8192u : framework_family==1 ? 4096u : 256u));mmio_unmaps++;}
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
static unsigned additional_family;
static u32 additional_read(const volatile void *mapping,unsigned reg,unsigned width)
{T(mapping==more.regs);return additional_family==3 ? velocity_read_model(0,reg,width) : more_read(0,reg,width);}
static void additional_write(volatile void *mapping,unsigned reg,u32 value,unsigned width)
{T(mapping==more.regs);if(additional_family==3)velocity_write_model(0,reg,value,width);else more_write(0,reg,value,width);}
static u32 additional_mmio_read(void *cookie,volatile void *mapping,unsigned reg)
{(void)cookie;return additional_read(mapping,reg,4);}
static void additional_mmio_write(void *cookie,volatile void *mapping,unsigned reg,u32 value)
{(void)cookie;additional_write(mapping,reg,value,4);}
static u32 additional_io_read(void *cookie,u16 port,unsigned width)
{return port>=0x1000 && port<0x1100 ? more_read(0,port-0x1000,width) : io_read(cookie,port,width);}
static void additional_io_write(void *cookie,u16 port,u32 value,unsigned width)
{if(port>=0x1000 && port<0x1100)more_write(0,port-0x1000,value,width);else io_write(cookie,port,value,width);}
static void framework_additional_test(unsigned family)
{
    additional_family=family;
    if(family==3)velocity_setup_model();else more_setup(family);
    T(!nlc_native_stop(&device));framework_family=family+3;
    struct pci_func pci=device.pci;struct net_io io=device.io;
    pci.bar[0]=0x1001;pci.bar[1]=0xf0000000;pci.command=(u16)get(model.config+4,2);
    io.read=additional_io_read;io.write=additional_io_write;
    io.read_mmio=additional_mmio_read;io.write_mmio=additional_mmio_write;
    additional_narrow_read=additional_read;additional_narrow_write=additional_write;
    memset(&device,0,sizeof(device));memset(resources,0,sizeof(resources));
    resource_count=physical_pages=physical_released=irq_added=irq_removed=mmio_maps=mmio_unmaps=0;
    devices[0]=&device;device_count=1;g_boot.flags=0;worker=0;worker_wait_ready=false;
    int e=netif_attach(&device,&pci,&io);
    if(e)fprintf(stderr,"additional framework family %u attach %d reason %s\n",family,e,device.reason);
    T(!e && device.ready && device.running && device.irq_attached);
    u8 frame[60];memset(frame,0x42,sizeof(frame));memcpy(frame,device.address,6);
    for(unsigned repeat=0;repeat<16;repeat++) {
        T(!netif_transmit(&device,device.generation,frame,60));
        unsigned reg=family==0 ? 0xe4 : family==1 ? 0x30 : family==2 ? 0x84 : 0x38;
        u32 *r=bus_pointer(get(more.regs+reg,4)+(repeat%8)*16,16);
        memcpy(bus_pointer(family==2 ? r[1] : r[2],64),frame,60);
        if(!family)r[0]=(r[0]&0x40000000)|0x30000040;
        else if(family==1)r[1]=0x88000040;
        else if(family==2)r[0]=0x00400001;
        else r[0]=0x00408000;
        unsigned status=family==3 ? 0x24 : more_status(),width=family==0 ? 2 : 4;
        put(more.regs+status,get(more.regs+status,width)|(family==2 ? 0x10001 : 1),width);
        u32 f=irq_save();T(chained(11,chained_owner));irq_restore(f);
        T(netif_poll(&device));struct net_packet packet;T(netif_pop(&device,&packet));
        T(packet.length==60 && !memcmp(packet.data,frame,60));
    }
    T(device.stats.tx_completed==16 && device.stats.rx_packets==16);
    T(!netif_promiscuous(&device,device.generation,true));T(!netif_promiscuous(&device,device.generation,false));
    T(!net_power_suspend());T(!net_power_resume());T(device.running && device.driver_context);
    T(!netif_stop(&device));T(!physical_pages && !allocations && physical_released==7 && irq_removed==1);
    T(!chained && mmio_maps==mmio_unmaps);
    additional_narrow_read=0;additional_narrow_write=0;
}
static void framework_bcm_test(unsigned identity,unsigned revision,bool external)
{
    bcm_init_model(identity,revision,external);framework_family=7;
    if(identity==0x4402)put(model.config+0x80,0x18001000,4);
    device.pci.command=(u16)get(model.config+4,2);
    struct pci_func pci=device.pci;struct net_io io=device.io;
    memset(&device,0,sizeof(device));memset(resources,0,sizeof(resources));
    resource_count=physical_pages=physical_released=irq_added=irq_removed=mmio_maps=mmio_unmaps=0;
    devices[0]=&device;device_count=1;g_boot.flags=0;worker=0;worker_wait_ready=false;
    int e=netif_attach(&device,&pci,&io);
    if(e)fprintf(stderr,"b44 framework attach=%d reason=%s\n",e,device.reason);
    T(!e && device.running && device.ready && device.irq_attached && physical_pages==7);
    u8 frame[1514];memset(frame,0x5a,sizeof(frame));memcpy(frame,device.address,6);frame[12]=8;frame[13]=0;
    for(unsigned i=0;i<520;i++) {
        unsigned bytes=i&1 ? 1514 : 60;
        T(!netif_transmit(&device,device.generation,frame,bytes));bcm_rx(frame,bytes,0);
        u32 f=irq_save();T(chained(11,chained_owner));irq_restore(f);
        T(netif_poll(&device));struct net_packet packet;T(netif_pop(&device,&packet));
        T(packet.length==bytes && !memcmp(packet.data,frame,bytes));
    }
    T(device.stats.tx_completed==520 && device.stats.rx_packets==520);
    T(!netif_promiscuous(&device,device.generation,true));
    for(unsigned i=0;i<2;i++) {
        T(!net_power_suspend());T(!device.driver_context && !allocations && device.suspended);
        T(!net_power_resume());T(device.running && device.driver_context);
        T(((struct nlc_linux *)device.driver_context)->netdev->flags&IFF_PROMISC);
        T(!netif_transmit(&device,device.generation,frame,60));T(!netif_poll(&device));
    }
    T(!netif_stop(&device));T(!device.driver_context && !physical_pages && !allocations);
    T(physical_released==7 && irq_removed==1 && !chained && mmio_maps==mmio_unmaps);
    T(get(model.config+0x80,4)==(identity==0x4402 ? 0x18001000u : 0x18000000u));
    for(unsigned i=0;i<resource_count;i++)T(resources[i].state==RS_RELEASED);
    additional_narrow_read=0;additional_narrow_write=0;
}
static void framework_marvell_test(bool sky,unsigned chip,unsigned ports,bool mode)
{
    if(sky)sy_init_model(chip,ports,mode);else mv_init_model(chip,ports,mode);
    framework_family=sky ? 9 : 8;
    device.pci.command=(u16)get(model.config+4,2);
    struct pci_func pci=device.pci;struct net_io io=device.io;
    memset(&device,0,sizeof(device));memset(resources,0,sizeof(resources));
    resource_count=physical_pages=physical_released=irq_added=irq_removed=mmio_maps=mmio_unmaps=0;
    devices[0]=&device;devices[1]=&mv_endpoint;device_count=1;g_boot.flags=0;
    worker=0;worker_wait_ready=false;initialized=true;shutting_down=false;net_sleeping=false;
    int e=netif_attach(&device,&pci,&io);
    if(e)fprintf(stderr,"mv attach=%d reason=%s\n",e,device.reason);
    T(!e && device.running && device.irq_attached && physical_pages==7 && resource_count==3);
    nlc_native_publish_ports(&device);T(device_count==ports);
    struct netif *endpoints[]={&device,device.sibling};
    for(unsigned port=0;port<ports;port++)T(!netif_poll(endpoints[port]));
    u8 frame[1514];memset(frame,0x5a,sizeof(frame));frame[12]=8;frame[13]=0;
    for(unsigned repeat=0;repeat<32;repeat++) {
        unsigned bytes=repeat&1 ? sizeof(frame) : 60;
        for(unsigned port=0;port<ports;port++) {
            struct netif *d=endpoints[port];memcpy(frame,d->address,6);frame[6]=(u8)(0x50+port);
            T(!netif_transmit(d,d->generation,frame,bytes));
            if(sky)sy_receive(port,frame,bytes,0);else mv_receive(port,frame,bytes,0);
        }
        u32 flags=irq_save();T(chained(11,chained_owner));irq_restore(flags);
        for(unsigned port=ports;port-- >0;) {
            struct netif *d=endpoints[port];T(netif_poll(d));
            struct net_packet p;T(netif_pop(d,&p));
            T(p.length==bytes && p.data[6]==0x50+port && !memcmp(p.data,d->address,6));
            T(d->stats.tx_completed==repeat+1 && d->stats.rx_packets==repeat+1);
        }
    }
    for(unsigned port=0;port<ports;port++)T(!netif_promiscuous(endpoints[port],endpoints[port]->generation,true));
    for(unsigned repeat=0;repeat<2;repeat++) {
        T(!net_power_suspend());T(!device.driver_context && !allocations && physical_pages==7);
        T(!net_power_resume());T(device.running && device.driver_context);
        struct nlc_linux *c=device.driver_context;
        for(unsigned port=0;port<ports;port++) {
            struct netif *d=endpoints[port];T(d->running && d->ready && d->generation==device.generation);
            T(c->netdevs[port]->flags&IFF_PROMISC);
            memcpy(frame,d->address,6);T(!netif_transmit(d,d->generation,frame,60));T(!netif_poll(d));
        }
    }
    T(!netif_stop(&device));T(!device.driver_context && !allocations && !physical_pages);
    if(ports==2)T(!netif_stop(device.sibling));
    T(physical_released==7 && irq_removed==1 && !chained && mmio_maps==mmio_unmaps);
    for(unsigned i=0;i<resource_count;i++)T(resources[i].state==RS_RELEASED);
    devices[1]=0;device_count=1;initialized=false;
    additional_narrow_read=0;additional_narrow_write=0;
}
static void framework_marvell_bar_test(bool sky)
{
    if(sky)sy_init_model(0xb6,1,false);else mv_init_model(CHIP_ID_YUKON,1,false);
    framework_family=sky ? 9 : 8;
    struct pci_func pci=device.pci;pci.bar[0]=0x1001;pci.command=(u16)get(model.config+4,2);
    struct net_io io=device.io;
    memset(&device,0,sizeof(device));memset(resources,0,sizeof(resources));
    resource_count=physical_pages=physical_released=irq_added=irq_removed=mmio_maps=mmio_unmaps=0;
    devices[0]=&device;device_count=1;g_boot.flags=0;worker=0;worker_wait_ready=false;
    T(netif_attach(&device,&pci,&io)<0);
    T(!device.running && !device.driver_context && !physical_pages && !allocations && !irq_added && !mmio_maps);
    for(unsigned i=0;i<resource_count;i++)T(resources[i].state==RS_RELEASED);
    additional_narrow_read=0;additional_narrow_write=0;
}
static int el_activate_fixture(void *cookie) {T(cookie==&device);return 0;}
static int el_restore_fixture(void *cookie) {T(cookie==&device && !(el.diag&0xe00));return 0;}
static void framework_el_test(void)
{
    el_setup();T(!nlc_native_stop(&device));struct net_io io=device.io;
    memset(&device,0,sizeof(device));memset(resources,0,sizeof(resources));
    resource_count=physical_pages=physical_released=irq_added=irq_removed=mmio_maps=mmio_unmaps=0;
    devices[0]=&device;device_count=1;g_boot.flags=0;worker=0;worker_wait_ready=false;
    T(!netif_attach_isa(&device,&nlc_net_3c509,0x300,11,&io,&device,el_activate_fixture,el_restore_fixture));
    T(device.ready && device.running && device.irq_attached && device.isa);
    u8 frame[1514];for(unsigned i=0;i<sizeof(frame);i++)frame[i]=(u8)i;
    for(unsigned i=0;i<48;i++) {
        unsigned bytes=i&1 ? 1514 : 60;T(!netif_transmit(&device,device.generation,frame,bytes));
        el_receive(frame,bytes);T(chained(11,chained_owner));T(!el.mask);
        T(netif_poll(&device));struct net_packet p;T(netif_pop(&device,&p));
        T(p.length==bytes && !memcmp(p.data,frame,bytes));T(!el.status && el.mask);
    }
    T(device.stats.tx_completed==48 && device.stats.rx_packets==48);
    T(!netif_promiscuous(&device,device.generation,true));
    for(unsigned i=0;i<2;i++) {
        T(!net_power_suspend());T(!(el.diag&0xe00));
        T(!net_power_resume());T(el.filter==15 && el.mask && device.running);
    }
    T(!netif_stop(&device));T(!allocations && !physical_pages && irq_removed==1);
    for(unsigned i=0;i<resource_count;i++)T(resources[i].state==RS_RELEASED);
}
static int ni_activate_fixture(void *cookie) {T(cookie==&device);return 0;}
static int ni_restore_fixture(void *cookie) {T(cookie==&device && (ni.command&1));return 0;}
static void framework_ni_test(void)
{
    ni_setup();T(!nlc_native_stop(&device));struct net_io io=device.io;
    memset(&device,0,sizeof(device));memset(resources,0,sizeof(resources));
    resource_count=physical_pages=physical_released=irq_added=irq_removed=mmio_maps=mmio_unmaps=0;
    devices[0]=&device;device_count=1;g_boot.flags=0;worker=0;worker_wait_ready=false;
    T(!netif_attach_isa(&device,&nlc_net_ne_isa,0x300,11,&io,&device,ni_activate_fixture,ni_restore_fixture));
    T(device.ready && device.running && device.irq_attached && device.isa);
    u8 frame[1514];for(unsigned i=0;i<sizeof(frame);i++)frame[i]=(u8)i;
    for(unsigned i=0;i<48;i++) {
        unsigned bytes=i&1 ? 1514 : 61;T(!netif_transmit(&device,device.generation,frame,bytes));
        ni_receive(frame,bytes);T(chained(11,chained_owner));T(!ni.mask);
        T(netif_poll(&device));struct net_packet p;T(netif_pop(&device,&p));
        T(p.length==bytes && !memcmp(p.data,frame,bytes));T(!ni.status && ni.mask);
    }
    T(device.stats.tx_completed==48 && device.stats.rx_packets==48);
    T(!netif_promiscuous(&device,device.generation,true));
    for(unsigned i=0;i<2;i++) {
        T(!net_power_suspend());T(ni.command&1);
        T(!net_power_resume());T((ni.regs[0][12]&16) && ni.mask && device.running);
    }
    T(!netif_stop(&device));T(!allocations && !physical_pages && irq_removed==1);
    for(unsigned i=0;i<resource_count;i++)T(resources[i].state==RS_RELEASED);
}
#include "netlinux_3c515_test.inc"
#include "netlinux_pccard_test.inc"
#include <ciuki/ac97.h>
#include <ciuki/isapnp_inventory.h>
static const char *const isa_model_ids[]={"TCM5090","TCM5091","TCM5094","TCM5095","TCM5098","PNP80f7","PNP80f8","AXE2011","EDI0216","PNP80d6","TCM5051"};
static unsigned isa_model_index,isa_model_activated,isa_model_restored;
int audiomore_pnp_inventory_scan(const struct ac97_io *io)
{T(io && io->read==(isa_model_index<7 ? el_read : isa_model_index<10 ? ni_read : cs_read));return 0;}
int audiomore_pnp_inventory_select(unsigned index,unsigned span,struct ciuki_isapnp_device *a)
{
    if(index>=ARRAY_SIZE(isa_model_ids))return -ENODEV;
    T(index==isa_model_index);memset(a,0,sizeof(*a));a->index=index;a->base=0x300;a->irq=11;a->span=span;
    a->id_count=1;memcpy(a->ids[0],isa_model_ids[index],8);a->dma=index==10 ? 5 : 0;
    return span==(index<7 ? 16u : 32u) ? 0 : -EBUSY;
}
int audiomore_pnp_inventory_activate(const struct ciuki_isapnp_device *a,int ph,gen_t pg,int ih,gen_t ig,int dh,gen_t dg)
{
    T(a->index==isa_model_index && registry_valid(ph,pg) && registry_valid(ih,ig));
    T(resources[ph].start==a->base && resources[ph].end==a->base+a->span && resources[ih].start==11);
    if(a->dma)T(registry_valid(dh,dg) && resources[dh].type==RES_DMA && resources[dh].start==5);
    isa_model_activated++;return 0;
}
int audiomore_pnp_inventory_restore(unsigned index)
{T(index==isa_model_index && !device.running && !device.driver_context);
    /* Firmware's inactive PnP image removes decoding. Lease release must
     * use the already latched stop proof, not read the absent aperture. */
    if(index>=7 && index<10)ni.missing=true;else el.missing=true;
    isa_model_restored++;return 0;}
int nlc_isa_attach(struct netif *,const struct net_io *);
static void framework_isa_enumeration_test(void)
{
    for(isa_model_index=0;isa_model_index<ARRAY_SIZE(isa_model_ids);isa_model_index++) {
        unsigned kind=isa_model_index<7 ? 0 : isa_model_index<10 ? 1 : 2;
        if(kind==0)el_setup();else if(kind==1)ni_setup();else {T(!cs_setup_fixture(0));T(!netif_stop(&device));}
        if(kind!=2)T(!nlc_native_stop(&device));
        struct net_io io=device.io;memset(&device,0,sizeof(device));memset(resources,0,sizeof(resources));
        resource_count=physical_pages=physical_released=irq_added=irq_removed=mmio_maps=mmio_unmaps=0;
        devices[0]=&device;device_count=1;g_boot.flags=0;worker=0;worker_wait_ready=false;
        T(!nlc_isa_attach(&device,&io));
        T(device.driver==(kind==0 ? &nlc_net_3c509 : kind==1 ? &nlc_net_ne_isa : &nlc_net_3c515));
        T(device.running && device.ready && device.irq_attached);
        T(!netif_stop(&device));T(!allocations && !physical_pages);
        T(isa_model_activated==isa_model_index+1 && isa_model_restored==isa_model_index+1);
        for(unsigned i=0;i<resource_count;i++)T(resources[i].state==RS_RELEASED);
    }
    T(nlc_isa_attach(&device,&device.io)==-ENODEV);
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
    for(unsigned family=0;family<4;family++)framework_additional_test(family);
    framework_bcm_test(0x4401,3,false);framework_bcm_test(0x4402,7,false);framework_bcm_test(0x170c,7,true);
    framework_marvell_test(false,CHIP_ID_YUKON,1,false);framework_marvell_test(false,CHIP_ID_YUKON_LITE,2,false);
    framework_marvell_test(false,CHIP_ID_YUKON_LP,1,true);
    framework_marvell_test(true,0xb3,1,true);framework_marvell_test(true,0xb6,2,false);
    framework_el_test();framework_ni_test();framework_cs_test();framework_cs_fault_tests();
    cs_bus_mode=1;framework_cs_test();cs_bus_mode=2;framework_cs_test();
    isa_low_unavailable=true;framework_cs_test();isa_low_unavailable=false;
    framework_cs_dma_faults();cs_bus_mode=0;
    framework_marvell_bar_test(false);framework_marvell_bar_test(true);
    framework_isa_enumeration_test();
    framework_pccard_pcnet_test();framework_pccard_3c589_test();framework_pccard_vacancy_test();   /* fx-cardbus round 2 */
    puts("netlinux PC Card: pcnet_cs and 3c589_cs (upstream id tables, deferred attach, configuration through the bridge, "
         "frames through the port's interrupt member, standby, Stop, vacant slot reuse, surprise removal without "
         "quarantine, refused card; a hot-removed PCI NIC's slot vacant, standby allowed) PASS");
    printf("netlinux production framework: %u checks passed\n",checks);return 0;
}
