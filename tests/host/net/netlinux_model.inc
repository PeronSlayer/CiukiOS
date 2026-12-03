/* Execute original Linux SiS900 and r8169 firmware code against native
 * service models. This is distinct from the translated-driver regressions.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/kernel/fs/vfs.h"
#include "../../../src/kernel/drivers/netlinux/internal.h"
#include "../../../src/kernel/drivers/netlinux/native.h"
#include "../../../src/kernel/drivers/net_sis900.h"
#include "../../../third_party/linux-r8169-6.12/upstream/r8169_firmware.h"
#undef kmalloc
#undef kfree

static unsigned checks,allocations;
#define T(x) do {checks++;if(!(x)){fprintf(stderr,"FAIL %u: %s\n",__LINE__,#x);abort();}} while(0)
static uint32_t flags=0x200;
struct task *g_current;
uint32_t netlinux_host_irq_save(void) {uint32_t old=flags;flags=0;return old;}
void netlinux_host_irq_restore(uint32_t f) {flags=f;}
void *kmalloc(size_t n) {void *p=malloc(n);if(p)allocations++;return p;}
void kfree(void *p) {if(p){T(allocations);allocations--;free(p);}}

struct model {
    uint8_t registers[256],config[256];
    uint16_t phy[32][32],eeprom[64],filter[32];
    unsigned pins,ee_bits,ee_command,ee_sample;
    unsigned md_phase,md_bits,md_word,md_sample,md_phy,md_reg;
    unsigned phy_writes[32],md_reads,reset_drop[32];
    unsigned config_address,tx_count;
    uint8_t frame[1514];
    uint32_t status,tx_cursor;
    uint64_t now;
    unsigned submillisecond_us;
    bool hold_stop,hold_tx;
};
static struct model model;
static struct pci_func inventory[2];
static unsigned inventory_count;
static u8 bridge_config[256];
unsigned pci_count(void) {return inventory_count;}
const struct pci_func *pci_get(unsigned index) {return index<inventory_count ? &inventory[index] : 0;}
u8 fs_cmos_read(u8 reg) {static const u8 mac[]={0x52,0x54,0,0x12,0x34,0x56};T(flags==0 && reg>=9 && reg<15);return mac[reg-9];}
static uint8_t dma[7*4096] __attribute__((aligned(4096)));
static struct netif device;
static struct nlc_linux context;
static u32 get(const uint8_t *p,unsigned size) {u32 v=0;memcpy(&v,p,size);return v;}
static void put(uint8_t *p,u32 value,unsigned size) {memcpy(p,&value,size);}
static void serial(struct model *h, unsigned v)
{
    if (!(v & 8)) h->ee_bits = h->ee_command = 0;
    else if ((v & 4) && !(h->pins & 4)) {
        if (h->ee_bits < 9) h->ee_command = (h->ee_command << 1) | (v & 1);
        else {
            T((h->ee_command & 0x1c0) == 0x180 && h->ee_bits < 25);
            h->ee_sample = (h->eeprom[h->ee_command & 63] >> (24 - h->ee_bits)) & 1;
        }
        h->ee_bits++;
    }
    /* MII command: preamble, idle one, 16-bit command (including TA), data.
     * Reads sample MDIO while MDC is low, writes change on rising MDC. */
    if (!(v & 0x20) && !(v & 0x40) && h->md_phase == 1) {
        uint16_t value = h->phy[h->md_phy][h->md_reg];
        if (h->md_reg == 1 && h->reset_drop[h->md_phy]) value &= ~4u;
        h->md_sample = (value >> (15 - h->md_bits)) & 1;
    }
    if ((v & 0x40) && !(h->pins & 0x40)) {
        unsigned bit = !!(v & 0x10);
        if (v & 0x20) {
            if (!h->md_phase) {
                if (h->md_bits || !bit) {
                    h->md_word = (h->md_word << 1) | bit; h->md_bits++;
                    if (h->md_bits == 16) {
                        T((h->md_word & 0xf000) == 0x6000 || (h->md_word & 0xf000) == 0x5000);
                        h->md_phy = (h->md_word >> 7) & 31; h->md_reg = (h->md_word >> 2) & 31;
                        h->md_phase = (h->md_word & 0xf000) == 0x6000 ? 1 : 2;
                        h->md_bits = h->md_word = 0;
                    }
                }
            } else if (h->md_phase == 2) {
                h->md_word = (h->md_word << 1) | bit;
                if (++h->md_bits == 16) {
                    if (h->phy[h->md_phy][1] != 0xffff) {
                        h->phy[h->md_phy][h->md_reg] = h->md_word; h->phy_writes[h->md_reg]++;
                        if (h->md_reg == 0 && (h->md_word & 0x8000)) {
                            h->phy[h->md_phy][0] = 0x1000; h->reset_drop[h->md_phy] = 1;
                        }
                        if (!h->md_reg) h->phy[h->md_phy][0] &= ~0x0200u;
                    }
                    h->md_phase = h->md_bits = h->md_word = 0;
                }
            }
        } else if (h->md_phase == 1 && ++h->md_bits == 16) {
            if (h->md_reg == 1 && h->reset_drop[h->md_phy]) h->reset_drop[h->md_phy]--;
            h->md_phase = h->md_bits = h->md_word = 0; h->md_reads++;
        }
    }
    h->pins = v;
}

static void *bus_pointer(u32 bus,unsigned size)
{
    T(bus>=device.dma_phys && bus-device.dma_phys<=sizeof(dma));
    T(size<=sizeof(dma)-(bus-device.dma_phys));return dma+(bus-device.dma_phys);
}
struct descriptor {u32 link,status,buffer;};
static u32 io_read(void *cookie,u16 port,unsigned size)
{
    struct model *h=cookie;
    if(port>=0xcfc && port<=0xcff)return get((((h->config_address>>11)&31) ? bridge_config : h->config)+(h->config_address&0xfc)+(port-0xcfc),size);
    T(port>=0x1000 && port<=0x1100-size);unsigned reg=port-0x1000;
    if(reg==0x10) {u32 status=h->status;h->status=0;return status;}
    if(reg==8)return (h->pins&~(2u|16u))|(h->ee_sample ? 2u : 0u)|(h->md_sample ? 16u : 0u);
    if(reg==0x4c)return h->filter[(get(h->registers+0x48,4)>>16)&31];
    return get(h->registers+reg,size);
}
static void io_write(void *cookie,u16 port,u32 value,unsigned size)
{
    struct model *h=cookie;
    if(port==0xcf8) {h->config_address=value;return;}
    if(port>=0xcfc && port<=0xcff) {put((((h->config_address>>11)&31) ? bridge_config : h->config)+(h->config_address&0xfc)+(port-0xcfc),value,size);return;}
    T(port>=0x1000 && port<=0x1100-size);unsigned reg=port-0x1000;
    if(reg==8) {serial(h,value);return;}
    if(reg==0x4c) {h->filter[(get(h->registers+0x48,4)>>16)&31]=(u16)value;return;}
    if(!reg) {
        if(value&0x100) {h->status|=0x03000000;value=0;}
        else if(!h->hold_stop) {if(value&8)value&=~12u;if(value&2)value&=~3u;}
    }
    put(h->registers+reg,value,size);
    if(reg==0x20)h->tx_cursor=value;
    if(!reg && (value&1) && !h->hold_tx)for(unsigned i=0;i<4;i++) {
        struct descriptor *t=bus_pointer(h->tx_cursor,sizeof(*t));
        if(!(t->status&0x80000000))break;
        unsigned length=t->status&0xfff;T(length>=60 && length<=1514);
        memcpy(h->frame,bus_pointer(t->buffer,length),length);h->tx_count++;
        t->status=0x08000000|length;h->status|=0x80;h->tx_cursor=t->link;
    }
}
#ifndef NLC_FRAMEWORK_TEST
u32 net_read(struct netif *d,unsigned reg,unsigned width)
{if(d->mmio) {T(width==4);return d->io.read_mmio(d->io.cookie,d->mmio,reg);}return d->io.read(d->io.cookie,(u16)(d->base+reg),width);}
void net_write(struct netif *d,unsigned reg,u32 value,unsigned width)
{if(d->mmio) {T(width==4);d->io.write_mmio(d->io.cookie,d->mmio,reg,value);}else d->io.write(d->io.cookie,(u16)(d->base+reg),value,width);}
#endif
static uint64_t now(void *cookie) {return ((struct model *)cookie)->now;}
static void sleep_ms(void *cookie,u32 ms) {T(flags==0x200);((struct model *)cookie)->now+=ms;}
static int delay_us(void *cookie,u32 us)
{struct model *m=cookie;m->now+=us/1000;m->submillisecond_us+=us%1000;
m->now+=m->submillisecond_us/1000;m->submillisecond_us%=1000;return 0;}
#ifndef NLC_FRAMEWORK_TEST
void kmutex_lock(struct kmutex *m) {T(flags==0x200 && !m->owner);m->owner=(void *)1;}
void kmutex_unlock(struct kmutex *m) {T(m->owner);m->owner=0;}
unsigned net_take_pending(struct netif *d)
{u32 f=irq_save();unsigned pending=d->pending;d->pending=0;irq_restore(f);return pending;}
bool net_expired(struct netif *d,u64 deadline)
{return (int64_t)(d->io.now(d->io.cookie)-deadline)>=0;}
#endif
static void init(void)
{
    memset(&model,0,sizeof(model));memset(&device,0,sizeof(device));memset(dma,0,sizeof(dma));
    device.driver=&net_sis900;device.base=0x1000;device.dma=dma;device.dma_phys=0x100000;
    device.claims[0]=0;device.pci=(struct pci_func){.vendor=0x1039,.device=0x0900,.revision=3,.irq_line=11,.command=1};
    device.io=(struct net_io){.cookie=&model,.read=io_read,.write=io_write,.now=now,.sleep=sleep_ms,.delay=delay_us};
    memcpy(device.owner,"netlinux-test",13);put(model.config+4,1,2);
    memset(model.phy,0xff,sizeof(model.phy));memset(model.phy[1],0,sizeof(model.phy[1]));
    model.phy[1][0]=0x1000;model.phy[1][1]=0x782c;model.phy[1][2]=0x0016;model.phy[1][3]=0xf830;
    model.phy[1][4]=model.phy[1][5]=0x1e1;model.eeprom[0]=0x900;
    model.eeprom[8]=0x5452;model.eeprom[9]=0x1200;model.eeprom[10]=0x5634;
    T(!nlc_linux_init(&context,&device));T(!nlc_linux_enter(&context));
}
/* fx-cardbus round 2: the PC Card port model the netlinux PC Card units link against */
#include "netlinux_pccard_port.inc"
