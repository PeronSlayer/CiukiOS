/* Native owner/blkdev glue for Linux v6.12 SATA controller adaptations.
 * All disk services above this boundary are the existing F1/f0-42 services.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/arch.h>
#include <ciuki/mm.h>
#include <ciuki/kpages.h>
#include <ciuki/hardware_check.h>
#include <ciuki/task.h>
#include <ciuki/ata.h>
#include "sata_controller.h"

struct sata_native_host;
struct sata_native_port {
    struct sata_port port;
    struct ata_channel *channel;
    struct sata_native_host *owner;
    struct mm_pin pins[2];
    uint8_t identify[2][512];
};
struct sata_native_host {
    struct sata_native_host *next;
    struct sata_host host;
    struct kmutex mutex;
    struct sata_native_port ports[4];
    volatile uint8_t *mapped[6];
    int claims[11];
    gen_t generations[11];
    const char *owner;
    unsigned claim_count, irq;
    uint32_t irq_lines,legacy_lines,attached_lines;
    bool failed, fenced, owned;
};
static struct sata_native_host *sata_hosts;
static struct sata_native_host *sata_legacy_hosts[2];
static unsigned port_irq_line(const struct sata_native_host *n,unsigned port)
{return n->host.id->kind==SATA_ICH && !(n->host.pci->prog_if&(1u<<(2*port))) ? 14+port : n->irq;}
bool sata_native_match(const struct pci_func *p) {return sata_match(p)!=NULL;}
unsigned sata_native_channels(const struct pci_func *p) {const struct sata_id *id=sata_match(p);return id ? id->ports : 0;}
const char *sata_native_driver(const struct ata_channel *c)
{return c && c->sata ? c->sata->owner->host.id->name : NULL;}

static uint32_t config_address(const struct pci_func *p,unsigned reg)
{return 0x80000000u|(uint32_t)p->bus<<16|(uint32_t)p->dev<<11|(uint32_t)p->fn<<8|(reg&0xfc);}
static uint32_t native_read(void *ctx,unsigned b,unsigned reg,unsigned width)
{
    struct sata_native_host *n=ctx;const struct pci_func *pci=n->host.pci;
    if(b==SATA_CONFIG) {
        uint32_t flags=irq_save();outl(0xcf8,config_address(pci,reg));
        uint32_t v=width==4 ? inl(0xcfc) : width==2 ? cpu_inw((uint16_t)(0xcfc+(reg&3))) : inb((uint16_t)(0xcfc+(reg&3)));
        irq_restore(flags);return v;
    }
    if(b<6 && n->mapped[b]) {
        if(reg>n->host.bar_bytes[b]-width)return UINT32_MAX;
        volatile uint8_t *p=n->mapped[b]+reg;
        return width==4 ? *(volatile uint32_t *)p : width==2 ? *(volatile uint16_t *)p : *p;
    }
    if(b<6 && (!n->host.required[b] || !(pci->bar[b]&1) || reg>n->host.bar_bytes[b]-width))return UINT32_MAX;
    uint16_t port=(uint16_t)(b==SATA_LEGACY ? reg : (pci->bar[b]&~3u)+reg);
    return width==4 ? inl(port) : width==2 ? cpu_inw(port) : inb(port);
}
static void native_write(void *ctx,unsigned b,unsigned reg,unsigned width,uint32_t v)
{
    struct sata_native_host *n=ctx;const struct pci_func *pci=n->host.pci;
    if(b==SATA_CONFIG) {
        uint32_t flags=irq_save();outl(0xcf8,config_address(pci,reg));
        /* Width-preserving accesses never replay PCI Status W1C bits. */
        if(width==4)outl(0xcfc,v);
        else if(width==2)cpu_outw((uint16_t)(0xcfc+(reg&3)),(uint16_t)v);
        else outb((uint16_t)(0xcfc+(reg&3)),(uint8_t)v);
        irq_restore(flags);return;
    }
    if(b<6 && n->mapped[b]) {
        if(reg>n->host.bar_bytes[b]-width)return;
        volatile uint8_t *p=n->mapped[b]+reg;
        if(width==4)*(volatile uint32_t *)p=v;
        else if(width==2)*(volatile uint16_t *)p=(uint16_t)v;
        else *p=(uint8_t)v;
        return;
    }
    if(b<6 && (!n->host.required[b] || !(pci->bar[b]&1) || reg>n->host.bar_bytes[b]-width))return;
    uint16_t port=(uint16_t)(b==SATA_LEGACY ? reg : (pci->bar[b]&~3u)+reg);
    if(width==4)outl(port,v);else if(width==2)cpu_outw(port,(uint16_t)v);else outb(port,(uint8_t)v);
}
static uint64_t native_now(void *ctx) {(void)ctx;return deadline_after_ms(0);}
static int native_delay(void *ctx,unsigned us)
{
    (void)ctx;
    if(us>=1000)task_sleep_ms((us+999)/1000);else if(udelay(us))return -FS_EIO;
    if(blk_request_interrupted && blk_request_interrupted())return -FS_EIO;
    if(hardware_check_io_cancelled && hardware_check_io_cancelled())return -FS_EIO;
    uint64_t deadline=hardware_check_io_deadline ? hardware_check_io_deadline() : 0;
    if(deadline && deadline_after_ms(0)>=deadline)return -FS_EIO;
    return 0;
}
static uint32_t native_guard(void *ctx) {(void)ctx;return irq_save();}
static void native_unguard(void *ctx,uint32_t flags) {(void)ctx;irq_restore(flags);}
static const struct sata_io native_io={native_read,native_write,native_now,native_delay,native_guard,native_unguard};

static bool sata_interrupt(unsigned irq,const char *owner)
{
    bool handled=false;
    for(struct sata_native_host *n=sata_hosts;n;n=n->next) {
        if(!(n->irq_lines&(1u<<irq)) || !owner || strncmp(n->owner,owner,32) || n->failed || n->fenced)continue;
        for(unsigned i=0;i<n->host.id->ports;i++) {
            struct sata_native_port *p=&n->ports[i];struct ata_channel *c=p->channel;
            if(port_irq_line(n,i)!=irq)continue;
            if(!p->port.host || !(n->host.implemented&(1u<<i)))continue;
            if(c && c->sata_sff) {
                if(c->quiescing || c->stopped || !registry_valid(c->claims[2],c->generations[2]))continue;
                unsigned bm=n->host.io->read(n,4,8*i+2,1);
                if(c->native_irq && !(bm&4))continue;
                ata_channel_irq(c);n->host.io->write(n,4,8*i+2,1,(bm&0x60)|4);handled=true;continue;
            }
            if(sata_port_irq(&p->port)) {
                handled=true;
                if(p->port.gone) {
                    sata_port_interrupts(&p->port,false);
                    /* Reset can generate PHY edges even with SiI SIEN
                     * masked. Probe/EH revalidates them before thaw. */
                    if(c && c->discovered && !p->port.frozen)
                        for(unsigned u=0;u<2;u++)c->devices[u].block.quarantined=true;
                }
                if(c)kwait_wake_all(&c->wait);
            }
        }
    }
    return handled;
}
static void sata_legacy_primary(struct trap_frame *frame)
{(void)frame;if(sata_legacy_hosts[0])(void)sata_interrupt(14,sata_legacy_hosts[0]->owner);}
static void sata_legacy_secondary(struct trap_frame *frame)
{(void)frame;if(sata_legacy_hosts[1])(void)sata_interrupt(15,sata_legacy_hosts[1]->owner);}
static bool command_bits(struct sata_native_host *,unsigned,unsigned);
static void quarantine(struct sata_native_host *n)
{
    n->failed=true;
    if(n->owned) {
        (void)command_bits(n,0x400,4);
        for(unsigned irq=14;irq<=15;irq++)if(n->legacy_lines&(1u<<irq))pic_mask(irq);
    }
    for(unsigned i=0;i<n->claim_count;i++)registry_quarantine(n->claims[i],n->generations[i]);
}
static int claim(struct sata_native_host *n,enum res_type type,unsigned start,unsigned bytes,bool shared)
{
    if(n->claim_count==ARRAY_SIZE(n->claims) || !bytes || start>UINT32_MAX-bytes)return -FS_EINVAL;
    int h=registry_claim(type,start,start+bytes,n->owner,shared);
    if(h<0)return h;
    unsigned i=n->claim_count++;n->claims[i]=h;n->generations[i]=registry_get((unsigned)h)->generation;
    return 0;
}
static bool command_bits(struct sata_native_host *n,unsigned set,unsigned clear)
{
    uint32_t cmd=native_read(n,SATA_CONFIG,4,2);
    if(cmd==0xffff)return false;
    uint32_t newcmd=(cmd|set)&~clear;
    native_write(n,SATA_CONFIG,4,2,newcmd);
    return native_read(n,SATA_CONFIG,4,2)==newcmd;
}
static struct sata_native_host *host_get(struct ata_channel *c,const struct pci_func *pci)
{
    for(struct sata_native_host *n=sata_hosts;n;n=n->next)if(n->host.pci==pci)return n;
    struct sata_native_host *n=kpages_alloc(sizeof(*n));if(!n)return NULL;
    memset(n,0,sizeof(*n));n->owner=ata_channel_owner(c->index);n->irq=pci->irq_line;
    uint32_t sizes[6];for(unsigned b=0;b<6;b++)sizes[b]=pci_bar_bytes(pci,b);
    int e=sata_host_plan(&n->host,pci,sizes,&native_io,n);
    n->next=sata_hosts;sata_hosts=n;kmutex_init(&n->mutex);
    if(e) {n->failed=true;return n;}
    bool needs_pci=n->host.id->kind!=SATA_ICH || (pci->prog_if&5)!=0;
    if(needs_pci && (!pci_irq_routed(pci) || !pci->irq_pin || pci->irq_pin>4 || n->irq<3 ||
        n->irq>15 || n->irq==8 || n->irq==13)) {n->failed=true;return n;}
    if(needs_pci)n->irq_lines=1u<<n->irq;
    if(n->host.id->kind==SATA_ICH)for(unsigned ch=0;ch<2;ch++)if(!(pci->prog_if&(1u<<(2*ch))))
        n->legacy_lines|=1u<<(14+ch);
    n->irq_lines|=n->legacy_lines;
    for(unsigned b=0;b<6 && !e;b++)if(n->host.required[b]) {
        bool io=pci->bar[b]&1;uint32_t start=pci->bar[b]&~(io ? 3u : 15u);
        e=claim(n,io ? RES_PORT : RES_MMIO,start,sizes[b],false);
    }
    if(n->host.id->kind==SATA_ICH)for(unsigned ch=0;ch<2 && !e;ch++)if(!(pci->prog_if&(1u<<(2*ch)))) {
        e=claim(n,RES_PORT,ch ? 0x170 : 0x1f0,8,false);
        if(!e)e=claim(n,RES_PORT,ch ? 0x376 : 0x3f6,1,false);
    }
    for(unsigned irq=3;irq<16 && !e;irq++)if(n->irq_lines&(1u<<irq))
        e=claim(n,RES_IRQ,irq,1,!(n->legacy_lines&(1u<<irq)));
    if(e) {quarantine(n);return n;}
    n->owned=true;
    for(unsigned b=0;b<6;b++)if(n->host.required[b] && !(pci->bar[b]&1)) {
        n->mapped[b]=vmm_map_mmio(pci->bar[b]&~15u,sizes[b],true);
        if(!n->mapped[b]) {quarantine(n);return n;}
    }
    e=sata_host_configure(&n->host);
    /* Stop every inherited DMA engine before enabling bus mastering for
     * the new pinned storage; one channel cannot start a firmware peer. */
    for(unsigned i=0;i<n->host.id->ports && !e;i++) {
        if(!(n->host.implemented&(1u<<i)))continue;
        struct sata_native_port *p=&n->ports[i];p->owner=n;
        int layout=sata_port_layout(&p->port,&n->host,i);
        if(layout==-FS_EOPNOTSUPP)continue;
        if(layout || !sata_port_stop(&p->port))e=-FS_EIO;
        else sata_port_interrupts(&p->port,false);
    }
    if(e) {(void)command_bits(n,0,4);quarantine(n);return n;}
    /* Resource activation precedes the one shared handler, before unmask. */
    for(unsigned i=0;i<n->claim_count && !e;i++)e=registry_activate(n->claims[i],n->generations[i]);
    for(unsigned irq=3;irq<16 && !e;irq++)if(n->irq_lines&(1u<<irq)) {
        if(n->legacy_lines&(1u<<irq)) {
            sata_legacy_hosts[irq-14]=n;
            irq_set_handler(irq,irq==14 ? sata_legacy_primary : sata_legacy_secondary);pic_unmask(irq);
        } else e=irq_chain_add(irq,sata_interrupt,n->owner);
        if(!e)n->attached_lines|=1u<<irq;
    }
    if(e) {quarantine(n);return n;}
    return n;
}
static int buffers(struct sata_native_port *p,gen_t generation)
{
    uint32_t table=pmm_alloc_contig(1),data=table ? pmm_alloc_contig(ATA_DMA_BYTES/PAGE_SIZE) : 0;
    if(!data) {if(table)pmm_free(table);return -FS_ENOMEM;}
    p->pins[0]=(struct mm_pin){.generation=generation,.first_pfn=table/PAGE_SIZE,.pages=1,
        .address_mask=UINT32_MAX,.alignment=1024,.direction=MM_PIN_BIDIRECTIONAL};
    p->pins[1]=(struct mm_pin){.generation=generation,.first_pfn=data/PAGE_SIZE,.pages=ATA_DMA_BYTES/PAGE_SIZE,
        .address_mask=UINT32_MAX,.alignment=2,.direction=MM_PIN_BIDIRECTIONAL};
    int e=mm_pin ? mm_pin(&p->pins[0]) : 0;
    if(!e && mm_pin)e=mm_pin(&p->pins[1]);
    if(e) {
        bool released=true;
        for(unsigned i=0;i<2;i++)if(p->pins[i].ticket && mm_unpin)
            if(mm_unpin(&p->pins[i],generation))released=false;
        if(!released)return -FS_EIO; /* retain a pin whose release was refused */
        pmm_free(table);for(unsigned i=0;i<ATA_DMA_BYTES/PAGE_SIZE;i++)pmm_free(data+i*PAGE_SIZE);
        return e;
    }
    mm_claim(table,1,MM_DMA);mm_claim(data,ATA_DMA_BYTES/PAGE_SIZE,MM_DMA);
    /* Attach pins live until a proven controller teardown/reboot, including
     * a refusal to stop. No uncertain device can DMA into recycled RAM. */
    return sata_port_start(&p->port,P2V(table),table,P2V(data),data);
}
static int native_transfer(struct blkdev *b,uint64_t lba,uint32_t count,void *buffer,bool write)
{
    int e=blkdev_range(b,lba,count);if(e)return e;
    struct ata_device *d=b->ctx;struct ata_channel *c=d->channel;
    struct sata_native_port *p=c->sata;struct sata_native_host *n=p->owner;
    kmutex_lock(&n->mutex);
    if(n->failed || n->fenced || c->stopped || c->quiescing || b->quarantined || p->port.gone) {kmutex_unlock(&n->mutex);return -FS_EQUARANTINED;}
    c->active=d;uint64_t start=native_now(n);
    uint8_t *at=buffer;
    while(count && !e) {
        unsigned take=count>p->port.max_sectors ? p->port.max_sectors : count;
        d->generation=gen_alloc();c->request_generation=d->generation;
        if(!d->generation) {e=-FS_EIO;break;}
        if(write)d->write_commands++;
        d->commands++;
        e=sata_rw(&p->port,d->unit,d->lba48,lba,take,at,write,d->dma_enabled);
        if(!e) {
            if(d->dma_enabled || n->host.id->kind==SATA_AHCI) {d->dma_requests++;d->dma_bytes+=take*512;d->block.stats.dma++;}
            else d->block.stats.pio++;
        }
        at+=take*512;lba+=take;count-=take;
    }
    d->status=p->port.status;d->error=p->port.error;d->command=p->port.command;d->elapsed_ms+=native_now(n)-start;
    if(e) {
        d->dma_errors++;
        /* Return the failed request exactly once. Recovery never replays
         * a write or turns an uncertain FLUSH into successful durability. */
        int recovery=p->port.gone ? -FS_EIO : sata_recover(&p->port,d->unit,p->identify[d->unit]);
        for(unsigned u=0;!recovery && u<2;u++) {
            struct ata_device *peer=&c->devices[u];
            if(u==d->unit || !peer->identified || peer->raid_member)continue;
            uint8_t id[512];recovery=sata_identify(&p->port,u,id);
            if(!recovery && (memcmp(id+20,p->identify[u]+20,20) || memcmp(id+54,p->identify[u]+54,40) ||
                memcmp(id+120,p->identify[u]+120,4) || memcmp(id+200,p->identify[u]+200,8)))recovery=-FS_EIO;
            if(!recovery) {int mode=sata_set_mode(&p->port,u,id);if(mode<0 && peer->dma_enabled)recovery=-FS_EIO;}
        }
        if(write || recovery) {b->quarantined=true;c->stopped=true;}
        if(c->stopped)for(unsigned u=0;u<2;u++)c->devices[u].block.quarantined=true;
        klog("[ata%u] transport=%s error=%d recovery=%d quarantined=%u",c->index,n->host.id->name,e,recovery,b->quarantined);
    }
    c->commands=p->port.commands;c->active=NULL;kmutex_unlock(&n->mutex);return e ? -FS_EIO : 0;
}
static int native_read_blocks(struct blkdev *b,uint64_t lba,uint32_t count,void *buffer)
{return native_transfer(b,lba,count,buffer,false);}
static int native_write_blocks(struct blkdev *b,uint64_t lba,uint32_t count,const void *buffer)
{return native_transfer(b,lba,count,(void *)buffer,true);}
int sata_native_flush(struct ata_device *d)
{
    if(!d || !d->channel || !d->channel->sata)return -FS_EINVAL;
    struct ata_channel *c=d->channel;struct sata_native_port *p=c->sata;struct sata_native_host *n=p->owner;
    kmutex_lock(&n->mutex);
    if(n->failed || n->fenced || c->stopped || c->quiescing || d->block.quarantined) {kmutex_unlock(&n->mutex);return -FS_EQUARANTINED;}
    c->active=d;d->write_commands++;d->commands++;d->generation=gen_alloc();c->request_generation=d->generation;
    int e=d->generation ? sata_flush(&p->port,d->unit,d->flush_ext) : -FS_EIO;
    if(e) {c->stopped=true;for(unsigned u=0;u<2;u++)c->devices[u].block.quarantined=true;}
    c->commands=p->port.commands;c->active=NULL;kmutex_unlock(&n->mutex);return e ? -FS_EIO : 0;
}
static int native_flush_blocks(struct blkdev *b) {return sata_native_flush(b->ctx);}
static void id_text(char *out,const uint8_t *id,unsigned start,unsigned length)
{
    unsigned at=0;for(unsigned i=0;i<length;i++) {
        uint8_t ch=id[2*start+(i^1)];out[at++]=ch>=32 && ch<=126 && ch!='=' ? (ch==' ' ? '_' : (char)ch) : '_';
    }
    while(at && out[at-1]=='_')at--;out[at]=0;
}
static int publish_identify(struct sata_native_port *p,unsigned unit)
{
    const uint8_t *id=p->identify[unit];struct ata_device *d=&p->channel->devices[unit];
    uint16_t w83=fs_rd16(id+166),w87=fs_rd16(id+174),w106=fs_rd16(id+212);
    bool valid=(w83&0xc000)==0x4000;
    d->lba48=valid && (w83&0x400);d->flush_ext=d->lba48 && (w83&0x2000);
    uint64_t capacity=d->lba48 ? fs_rd32(id+200)|(uint64_t)fs_rd32(id+204)<<32 : fs_rd32(id+120);
    if((fs_rd16(id)&0x8000) || !(fs_rd16(id+98)&0x200) || !capacity ||
        capacity>(d->lba48 ? (1ull<<48) : (1ull<<28)) || ((w106&0xc000)==0x4000 && (w106&0x1000)))return -FS_EOPNOTSUPP;
    d->block.capacity=capacity;d->block.sector_size=512;d->block.ctx=d;d->block.queue=&p->channel->requests;d->block.stats_unit=unit;
    d->block.write_cache_state=BLKDEV_CACHE_UNKNOWN;
    if(valid && !(fs_rd16(id+164)&0x20))d->block.write_cache_state=BLKDEV_CACHE_DISABLED;
    else if(valid && (w87&0xc000)==0x4000)d->block.write_cache_state=fs_rd16(id+170)&0x20 ? BLKDEV_CACHE_ENABLED : BLKDEV_CACHE_DISABLED;
    d->block.read=blkdev_read;d->block.request_read=native_read_blocks;
    d->block.write=blkdev_write;d->block.request_write=native_write_blocks;
    if(valid && ((w83&0x1000) || d->flush_ext)) {d->block.flush=blkdev_flush;d->block.request_flush=native_flush_blocks;}
    id_text(d->model,id,27,40);id_text(d->serial,id,10,20);id_text(d->firmware,id,23,8);
    d->generation=gen_alloc();if(!d->generation)return -FS_EIO;
    d->identified=d->present=true;
    return 0;
}
static int screen_raid(struct sata_native_port *p,struct ata_device *d)
{
    uint64_t locations[54];uint8_t sector[512];
    unsigned count=ata_raid_locations(d->block.capacity,locations,ARRAY_SIZE(locations));
    int e=count ? 0 : -FS_EIO;
    for(unsigned i=0;i<count && !e;i++) {
        e=sata_rw(&p->port,d->unit,d->lba48,locations[i],1,sector,false,false);
        if(!e)d->raid_reason=ata_raid_signature(sector);
        if(d->raid_reason) {d->raid_member=true;break;}
    }
    d->raid_checked=!e;
    if(e || d->raid_member) {
        d->block.quarantined=true;d->block.write=NULL;d->block.request_write=NULL;d->block.flush=NULL;d->block.request_flush=NULL;
        if(e)d->raid_reason="raid_metadata_unreadable";
    }
    return e;
}
static uint8_t handoff_bm_read(void *ctx,uint16_t port)
{struct sata_native_port *p=ctx;return (uint8_t)native_read(p->owner,4,port-(p->owner->host.pci->bar[4]&~3u),1);}
static void handoff_bm_write(void *ctx,uint16_t port,uint8_t value)
{struct sata_native_port *p=ctx;native_write(p->owner,4,port-(p->owner->host.pci->bar[4]&~3u),1,value);}
static void handoff_bm_write32(void *ctx,uint16_t port,uint32_t value)
{struct sata_native_port *p=ctx;native_write(p->owner,4,port-(p->owner->host.pci->bar[4]&~3u),4,value);}
static bool handoff_physical(void *ctx,const void *buffer,uint32_t bytes,bool write,uint32_t *physical)
{(void)ctx;(void)buffer;(void)bytes;(void)write;(void)physical;return false;}
static const struct ata_dma_ops handoff_bm={handoff_bm_read,handoff_bm_write,handoff_bm_write32,handoff_physical};
static int optical_handoff(struct sata_native_port *p)
{
    struct sata_native_host *n=p->owner;struct ata_channel *c=p->channel;
    unsigned base=p->port.tf[0].bar<6 ? n->host.pci->bar[p->port.tf[0].bar]&~3u : 0;
    c->base=(uint16_t)(p->port.tf[0].bar==SATA_LEGACY ? p->port.tf[0].offset : base+p->port.tf[0].offset);
    base=p->port.control.bar<6 ? n->host.pci->bar[p->port.control.bar]&~3u : 0;
    c->control=(uint16_t)(p->port.control.bar==SATA_LEGACY ? p->port.control.offset : base+p->port.control.offset);
    c->chipset.channel=p->port.number;
    for(unsigned k=0;k<n->claim_count;k++) {
        const struct resource *r=registry_get((unsigned)n->claims[k]);
        if(r->type==RES_PORT) {
            if(c->base>=r->start && c->base+8u<=r->end) {c->claims[0]=n->claims[k];c->generations[0]=n->generations[k];}
            if(c->control>=r->start && c->control<r->end) {c->claims[1]=n->claims[k];c->generations[1]=n->generations[k];}
        }
        if(r->type==RES_IRQ && r->start==c->irq) {c->claims[2]=n->claims[k];c->generations[2]=n->generations[k];}
    }
    if(c->native_irq) {
        int h=registry_claim(RES_IRQ,c->irq,c->irq+1,ata_channel_owner(c->index),true);
        if(h<0)return h;
        c->claims[2]=h;c->generations[2]=registry_get((unsigned)h)->generation;
        int e=registry_activate(h,c->generations[2]);
        if(e) {registry_quarantine(h,c->generations[2]);return e;}
    }
    for(unsigned k=0;k<3;k++)if(c->claims[k]<0)return -FS_EIO;
    c->dma=(struct ata_dma){.ops=&handoff_bm,.ctx=p,.base=(uint16_t)((n->host.pci->bar[4]&~3u)+8*p->port.number),
        .prd=(struct ata_prd *)p->port.table,.prd_phys=p->port.table_phys,
        .bounce=p->port.bounce,.bounce_phys=p->port.bounce_phys,.bounce_pin=&p->pins[1],.generation=p->pins[1].generation,
        .claim=-1,.pci_config=config_address(n->host.pci,4)};
    c->commands=p->port.commands;c->sata_sff=true;
    return ata_sata_pata_discover(c);
}
int sata_native_bind(struct ata_channel *c,const struct pci_func *pci,unsigned number)
{
    struct sata_native_host *n=host_get(c,pci);
    if(!n || n->failed || number>=n->host.id->ports)return -FS_EIO;
    struct sata_native_port *p=&n->ports[number];
    if(p->channel)return -FS_EBUSY;
    p->owner=n;p->channel=c;c->sata=p;c->pci=pci;c->native=true;c->irq=port_irq_line(n,number);
    c->native_irq=!(n->legacy_lines&(1u<<c->irq));
    int e=sata_port_layout(&p->port,&n->host,number);
    if(e==-FS_EOPNOTSUPP) {c->discovered=true;return 0;}
    if(e)return e;
    if(!(n->host.implemented&(1u<<number))) {c->discovered=true;return 0;}
    e=buffers(p,n->generations[0]);
    if(e || !command_bits(n,4,0x400)) {c->stopped=true;return e ? e : -FS_EIO;}
    c->chipset.reason=n->host.id->name;
    int found=0;
    /* IDENTIFY all shared units before SET FEATURES, because SRST covers
     * the entire channel. Nothing is mounted or offered to Setup yet. */
    for(unsigned unit=0;unit<2;unit++)if(p->port.units&(1u<<unit)) {
        e=sata_probe(&p->port,unit,p->identify[unit]);
        if(e==SATA_PACKET && p->port.pata && (n->host.id->kind==SATA_ICH || n->host.id->kind==SATA_SIS))
            return optical_handoff(p);
        if(e==SATA_PACKET)continue; /* SATA ATAPI is not enabled by this fixed-disk lane. */
        if(!e)e=publish_identify(p,unit);
        if(!e)found++;
        else if(e!=SATA_NO_DEVICE && e!=-FS_EOPNOTSUPP) {c->stopped=true;break;}
    }
    for(unsigned unit=0;!c->stopped && unit<2;unit++) {
        struct ata_device *d=&c->devices[unit];if(!d->identified)continue;
        if(screen_raid(p,d)) {c->stopped=true;break;}
        if(d->raid_member)continue;
        int mode=sata_set_mode(&p->port,unit,p->identify[unit]);
        if(mode<0 && mode!=-FS_EOPNOTSUPP) {c->stopped=true;break;}
        d->dma_enabled=mode>=0;d->udma_mode=mode>=0 ? (uint8_t)mode : 0;
        klog("[ata%u] transport=%s pci=%04x:%04x port=%u unit=%u capacity=%llu dma=%u raid=plain",
            c->index,n->host.id->name,pci->vendor,pci->device,number,unit,(unsigned long long)d->block.capacity,d->dma_enabled);
    }
    c->commands=p->port.commands;c->discovered=true;
    if(c->stopped) {sata_port_interrupts(&p->port,false);for(unsigned u=0;u<2;u++)c->devices[u].block.quarantined=true;return -FS_EIO;}
    sata_port_interrupts(&p->port,true);
    return found;
}
static bool native_fence(struct ata_channel *c,bool power)
{
    if(!c || !c->sata)return false;
    struct sata_native_port *p=c->sata;struct sata_native_host *n=p->owner;
    if(n->fenced)return true;
    if(!p->port.table) {c->quiescing=true;return !c->stopped;}
    c->quiescing=true;sata_port_interrupts(&p->port,false);
    bool fixed=false;
    for(unsigned u=0;u<2;u++)fixed|=c->devices[u].present && !c->devices[u].atapi;
    bool idle=!c->active && !c->mutex.owner && !n->mutex.owner && sata_port_stop(&p->port) &&
        (!c->stopped || (power && !fixed));
    if(!idle) {
        /* Failed stop retains all pins and claims. Revocation is verified,
         * never followed by a panic or by freeing uncertain DMA memory. */
        (void)command_bits(n,0x400,4);n->failed=true;
        for(unsigned irq=14;irq<=15;irq++)if(n->legacy_lines&(1u<<irq))pic_mask(irq);
        for(unsigned i=0;i<n->host.id->ports;i++)if(n->ports[i].channel) {
            struct ata_channel *peer=n->ports[i].channel;peer->stopped=true;
            for(unsigned u=0;u<2;u++)peer->devices[u].block.quarantined=true;
        }
        return false;
    }
    return true;
}
bool sata_native_fence(struct ata_channel *c) {return native_fence(c,false);}
bool sata_native_power_fence(struct ata_channel *c) {return native_fence(c,true);}
int sata_native_registry_idle(int handle,uint32_t generation)
{
    for(struct sata_native_host *n=sata_hosts;n;n=n->next)for(unsigned k=0;k<n->claim_count;k++) {
        if(n->claims[k]!=handle || n->generations[k]!=generation)continue;
        if(n->fenced)return 1;
        for(unsigned i=0;i<n->host.id->ports;i++)if(n->ports[i].channel && !sata_native_fence(n->ports[i].channel))return 0;
        for(unsigned irq=3;irq<16;irq++)if(n->attached_lines&(1u<<irq)) {
            if(n->legacy_lines&(1u<<irq)) {
                pic_mask(irq);irq_set_handler(irq,NULL);sata_legacy_hosts[irq-14]=NULL;
            } else if(irq_chain_remove(irq,sata_interrupt,n->owner))return 0;
            n->attached_lines&=~(1u<<irq);
        }
        for(unsigned b=0;b<6;b++)if(n->mapped[b]) {vmm_revoke_mmio((void *)n->mapped[b],n->host.bar_bytes[b]);n->mapped[b]=NULL;}
        n->fenced=true;return 1;
    }
    return -1;
}
