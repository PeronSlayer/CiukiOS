/* Native owner/blkdev glue for Linux v6.12 SATA controller adaptations.
 * All disk services above this boundary are the existing F1/f0-42 services.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../shared/ata_identity.h"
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
    struct sata_native_port ports[32]; /* AHCI physical port numbers. */
    uint8_t channel_ports[ATA_CHANNELS];
    unsigned channel_count;
    volatile uint8_t *mapped[6];
    int claims[11];
    gen_t generations[11];
    const char *owner;
    unsigned claim_count, irq, first_channel;
    uint32_t irq_lines,legacy_lines,attached_lines;
    bool failed, fenced, owned, channel_map_ready;
};
static struct sata_native_host *sata_hosts;
static struct sata_native_host *sata_legacy_hosts[2];
static unsigned port_irq_line(const struct sata_native_host *n,unsigned port)
{return n->host.id->kind==SATA_ICH && !(n->host.pci->prog_if&(1u<<(2*port))) ? 14+port : n->irq;}
bool sata_native_match(const struct pci_func *p) {return sata_match(p)!=NULL;}
unsigned sata_native_channels(const struct pci_func *p)
{
    const struct sata_id *id=sata_match(p);
    if(!id)return 0;
    for(struct sata_native_host *n=sata_hosts;n;n=n->next)
        if(n->host.pci==p && n->channel_map_ready)return n->channel_count;
    return id->ports;
}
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
    /* f1-92, as ata.c expired(): a caller cannot withdraw issued ATA I/O.
     * Its expired budget must not abort EH's stop/reset delays either.
     * native_command checks interruption at command boundaries instead. */
    if(hardware_check_io_cancelled && hardware_check_io_cancelled())return -FS_EIO;
    uint64_t deadline=hardware_check_io_deadline ? hardware_check_io_deadline() : 0;
    if(deadline && deadline_after_ms(0)>=deadline)return -FS_EIO;
    return 0;
}
static uint32_t native_guard(void *ctx) {(void)ctx;return irq_save();}
static void native_unguard(void *ctx,uint32_t flags) {(void)ctx;irq_restore(flags);}
static void native_start_failed(void *ctx,unsigned port,const char *step,int error,uint64_t waited)
{
    struct sata_native_host *n=ctx;unsigned b=0x100+0x80*port;
    const unsigned offsets[]={4,0,0x0c,b+0x18,b+0x20,b+0x28,b+0x30,b+0x10,b+0x24,b+0x38};
    uint32_t v[ARRAY_SIZE(offsets)];
    for(unsigned i=0;i<ARRAY_SIZE(v);i++)v[i]=n->owned && n->mapped[5] ? native_read(n,5,offsets[i],4) : UINT32_MAX;
    const struct ata_channel *c=n->ports[port].channel;
    klog("[ata%u] transport=ahci pci=%04x:%04x port=%u start_step=%s error=%d waited_ms=%llu ghc=%08x cap=%08x pi=%08x cmd=%08x tfd=%08x ssts=%08x serr=%08x is=%08x sig=%08x ci=%08x",
        c ? c->index : n->first_channel,n->host.pci->vendor,n->host.pci->device,port,step,error,
        (unsigned long long)waited,v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7],v[8],v[9]);
}
static const struct sata_io native_io={native_read,native_write,native_now,native_delay,native_guard,native_unguard,native_start_failed};

static bool sata_interrupt(unsigned irq,const char *owner)
{
    bool handled=false;
    for(struct sata_native_host *n=sata_hosts;n;n=n->next) {
        if(!(n->irq_lines&(1u<<irq)) || !owner || strncmp(n->owner,owner,32) || n->failed || n->fenced)continue;
        for(unsigned i=0;i<n->host.ports;i++) {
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
static struct sata_native_host *host_get(unsigned first,const struct pci_func *pci)
{
    for(struct sata_native_host *n=sata_hosts;n;n=n->next)if(n->host.pci==pci)return n;
    struct sata_native_host *n=kpages_alloc(sizeof(*n));if(!n)return NULL;
    memset(n,0,sizeof(*n));n->owner=ata_channel_owner(first);n->irq=pci->irq_line;n->first_channel=first;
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
    for(unsigned i=0;i<n->host.ports && !e;i++) {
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
/* Own/configure AHCI before assigning channels. Lead decision 3: present
 * implemented ports first, then empty implemented ports, in physical order.
 * Keep this probe-time map stable through subsequent link changes. */
void sata_native_prepare(const struct pci_func *pci,unsigned first)
{
    const struct sata_id *id=sata_match(pci);
    if(!id || id->kind!=SATA_AHCI)return;
    struct sata_native_host *n=host_get(first,pci);
    if(!n || n->channel_map_ready)return;
    n->channel_map_ready=true;
    if(n->failed)return;
    uint32_t present=0;
    for(unsigned i=0;i<n->host.ports;i++)if(n->host.implemented&(1u<<i)) {
        unsigned ssts=native_read(n,5,0x128+0x80*i,4);
        if((ssts&15)==3)present|=1u<<i;
    }
    unsigned available=first<ATA_CHANNELS ? ATA_CHANNELS-first : 0;
    for(unsigned pass=0;pass<2;pass++)for(unsigned i=0;i<n->host.ports;i++) {
        if(!(n->host.implemented&(1u<<i)) || !!(present&(1u<<i))!=(pass==0))continue;
        if(n->channel_count<available)n->channel_ports[n->channel_count++]=(uint8_t)i;
        else klog("[ata] pci=%04x:%04x bus=%u device=%u function=%u port=%u present=%u reason=channel_capacity limit=%u",
            pci->vendor,pci->device,pci->bus,pci->dev,pci->fn,i,!!(present&(1u<<i)),ATA_CHANNELS);
    }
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
    /* Linux v6.12 ahci.c ahci_init_one sets PCI master before port start.
     * host_get already stopped every inherited engine, and both buffers
     * are now pinned; FIS reception must be able to DMA when FRE is set. */
    if(p->owner->host.id->kind==SATA_AHCI && !command_bits(p->owner,4,0x400)) {
        sata_start_failed(&p->owner->host,p->port.number,"pci-bus-master",-FS_EIO,native_now(p->owner));
        return -FS_EIO;
    }
    return sata_port_start(&p->port,P2V(table),table,P2V(data),data);
}
/* fx-ataerr: libata EH on the native one-slot port (ata_eh.h; donors in
 * docs/design/ata-error-handling.md). execute() records the failed
 * command's class as the donor interrupt handler does (port.err_mask,
 * port.eh_reset); this layer runs ata_eh_autopsy, the recovery and the
 * midlayer's retry budget. A device error is revalidated after the libahci
 * engine restart (sata_thaw) without a reset; a frozen port goes through
 * sata_recover (stop, hardreset with the link speed limit, softreset,
 * IDENTIFY, transfer mode). A lost device and a master that cannot be
 * stopped keep the containment. */
/* Bounded records: the first four, then each power of two (as ata.c). */
static bool record_due(uint32_t count) {return count<=4 || !(count&(count-1));}
static bool native_same(const uint8_t *id,const uint8_t *expected)
{
    return !memcmp(id+20,expected+20,20) && !memcmp(id+54,expected+54,40) &&
        !memcmp(id+120,expected+120,4) && !memcmp(id+200,expected+200,8);
}
static int native_link_down(void *ctx)
{struct ata_device *d=ctx;return sata_down_spd_limit(&d->channel->sata->port,d->unit);}
static void native_eh_init(struct ata_device *d,struct sata_native_port *p)
{
    memset(&d->eh,0,sizeof(d->eh));
    d->eh.xfer.pio_mask=0x1f;
    d->eh.xfer.udma_mask=d->dma_enabled ? (uint8_t)((2u<<d->udma_mode)-1u) : 0;
    d->eh.xfer.dma=d->dma_enabled;
    d->eh.xfer.sata=!p->port.pata;
    d->eh.xfer.pio_fixed=true;
    d->eh.dubious_xfer=true;
    p->port.udma_off[d->unit&1]=0;
}
/* The UDMA mode EH allows (ata_down_xfermask_limit), never above the one
 * negotiated at boot; sata_set_mode picks exactly it from the same mask. */
static int native_target(const struct ata_device *d)
{
    for(int m=7;m>=0;m--)if(d->eh.xfer.udma_mask&(1u<<m))return m>d->udma_mode ? d->udma_mode : m;
    return -1;
}
static void native_mode_done(struct ata_device *d,bool was_dma,uint8_t was)
{
    struct ata_channel *c=d->channel;
    if(d->dma_enabled!=was_dma || d->udma_mode!=was)
        klog("[ata%u] eh unit=%u mode=%s%u was=udma%u reason=speed_down",c->index,d->unit,
             d->dma_enabled ? "udma" : "pio",d->dma_enabled ? d->udma_mode : 0,was);
    d->eh.xfer.dma=d->dma_enabled;
    ata_eh_mode_changed(&d->eh,d->dma_enabled!=was_dma || d->udma_mode!=was);
}
/* ata_dev_revalidate + ata_set_mode after an unfrozen device error. */
static int native_revalidate(struct ata_device *d,struct sata_native_port *p)
{
    if(sata_thaw(&p->port))return ATA_EH_DEV_EIO;
    uint8_t id[512];
    if(sata_identify(&p->port,d->unit,id))return ATA_EH_DEV_EIO;
    if(!native_same(id,p->identify[d->unit]))return ATA_EH_DEV_ENODEV;
    if(d->eh.revalidations!=UINT32_MAX)d->eh.revalidations++;
    ata_eh_mode_changing(&d->eh);
    bool was_dma=d->dma_enabled;uint8_t was=d->udma_mode;
    int target=native_target(d);
    p->port.udma_off[d->unit&1]=(uint8_t)(~d->eh.xfer.udma_mask&0x7f);
    if(d->dma_enabled && target<0)d->dma_enabled=false;
    else if(d->dma_enabled) {
        int mode=sata_set_mode(&p->port,d->unit,id);
        if(mode<0) {native_mode_done(d,was_dma,was);return ATA_EH_DEV_EIO;}
        d->udma_mode=(uint8_t)target;
    }
    native_mode_done(d,was_dma,was);
    return 0;
}
/* The freeze/reset path: sata_recover with the allowed modes, then the
 * other identified units of the port (one SRST covers them).
 * fx-ataerr round 2: libata-eh.c ata_eh_reset's tries: a reset that fails
 * is tried again after its ata_eh_reset_timeouts deadline (10/10/35/5 s),
 * the link speed limit is lowered before the last try ("try == max_tries -
 * 1": sata_down_spd_limit), and after the fourth NATIVE_RESET_FAILED is
 * returned ("reset failed, giving up"). A good reset that finds another
 * device is ata_dev_revalidate's -ENODEV; a failed IDENTIFY or transfer
 * mode is -EIO (ata_eh_handle_dev_fail tells them apart). */
#define NATIVE_RESET_FAILED (-1)
static int native_reset(struct ata_device *d,struct sata_native_port *p)
{
    struct ata_channel *c=d->channel;struct sata_native_host *n=p->owner;
    ata_eh_mode_changing(&d->eh);
    bool was_dma=d->dma_enabled;uint8_t was=d->udma_mode;
    int target=native_target(d);
    p->port.udma_off[d->unit&1]=(uint8_t)(~d->eh.xfer.udma_mask&0x7f);
    int e=0;
    for(unsigned attempt=0;attempt<ATA_EH_RESET_TRIES;attempt++) {
        uint64_t deadline=native_now(n)+ata_eh_reset_timeout(attempt);
        if(d->eh.resets!=UINT32_MAX)d->eh.resets++;
        e=sata_recover(&p->port,d->unit,p->identify[d->unit],deadline);
        if(e || record_due(d->eh.resets))klog("[ata%u] eh reset=port unit=%u attempt=%u result=%d count=%u",c->index,d->unit,attempt+1,e,d->eh.resets);
        if(e!=SATA_RESET_FAILED || p->port.gone || p->port.stopped || n->failed || n->fenced || c->quiescing)break;
        if(attempt+1==ATA_EH_RESET_TRIES)break;
        while(native_now(n)<deadline)task_sleep_ms(10);
        if(attempt+2==ATA_EH_RESET_TRIES)(void)sata_down_spd_limit(&p->port,d->unit);
    }
    if(e==SATA_RESET_FAILED)return NATIVE_RESET_FAILED;
    if(e==SATA_CHANGED)return ATA_EH_DEV_ENODEV;
    if(e)return ATA_EH_DEV_EIO;
    if(d->dma_enabled && target<0)d->dma_enabled=false;
    else if(d->dma_enabled)d->udma_mode=(uint8_t)target;
    native_mode_done(d,was_dma,was);
    for(unsigned u=0;u<2;u++) {
        struct ata_device *peer=&c->devices[u];
        if(u==d->unit || !peer->identified || peer->raid_member || peer->eh.disabled)continue;
        uint8_t id[512];
        if(sata_identify(&p->port,u,id) || !native_same(id,p->identify[u]))return ATA_EH_DEV_EIO;
        int mode=sata_set_mode(&p->port,u,id);if(mode<0 && peer->dma_enabled)return ATA_EH_DEV_EIO;
    }
    return 0;
}
static void native_disable(struct ata_device *d,int kind)
{
    struct ata_channel *c=d->channel;
    d->eh.disabled=true;d->block.quarantined=true;
    ata_ering_clear(&d->eh.ering);
    if(d->eh.disables!=UINT32_MAX)d->eh.disables++;
    d->eh.sense_key=ATA_SK_NOT_READY;d->eh.asc=0x04;d->eh.ascq=0x21;
    bool any=false;
    for(unsigned u=0;u<2;u++)any|=c->devices[u].identified && !c->devices[u].block.quarantined;
    if(!any)c->stopped=true;
    klog("[ata%u] eh unit=%u disabled reason=%s stopped=%u",c->index,d->unit,
         kind==ATA_EH_DEV_ENODEV ? "device_changed" : "recovery_failed",c->stopped);
}
/* libata-eh.c ata_eh_recover for this unit (ATA_EH_DEV_TRIES, reset
 * cool-down) with ata_eh_maybe_retry_flush. -FS_EIO: contain the port;
 * 1: the reset failed all its tries (ata_do_eh disables every device of
 * the port: the caller contains it). */
static int native_recover(struct ata_device *d,struct sata_native_port *p,uint32_t action,
                          bool flush_retry,bool *flush_device_error)
{
    struct sata_native_host *n=p->owner;
    d->eh.tries=ATA_EH_DEV_TRIES;
    bool did_reset=false;uint64_t last=0;
    for(;;) {
        int kind=0;
        if(p->port.gone || p->port.stopped || n->failed || n->fenced || d->channel->quiescing)return -FS_EIO;
        if(action&ATA_EH_ACT_RESET) {
            while(did_reset && native_now(n)<last+ATA_EH_RESET_COOL_DOWN_MS)task_sleep_ms(10);
            did_reset=true;last=native_now(n);
            kind=native_reset(d,p);
            if(kind==NATIVE_RESET_FAILED)return 1;
            if(!kind)action&=~(ATA_EH_ACT_RESET|ATA_EH_ACT_REVALIDATE);
        } else if(action&ATA_EH_ACT_REVALIDATE) {
            kind=native_revalidate(d,p);
            if(!kind)action&=~ATA_EH_ACT_REVALIDATE;
        } else if(p->port.frozen && sata_thaw(&p->port))kind=ATA_EH_DEV_EIO;
        if(!kind && flush_retry) {
            d->write_commands++;d->commands++;
            int e=sata_flush(&p->port,d->unit,d->flush_ext);
            if(!e)flush_retry=false;
            else {
                uint32_t mask=p->port.err_mask;
                (void)ata_eh_analyze_tf(p->port.status,p->port.error,false,&mask);
                if(!(mask&ATA_AC_DEV))kind=ATA_EH_DEV_EIO;
                else {
                    *flush_device_error=true;flush_retry=false;
                    d->eh.status=p->port.status;d->eh.error=p->port.error;
                    if(p->port.eh_reset)kind=ATA_EH_DEV_EIO;
                    else if(sata_thaw(&p->port))kind=ATA_EH_DEV_EIO;
                }
            }
        }
        if(!kind)return 0;
        if(p->port.gone || p->port.stopped)return -FS_EIO;
        if(ata_eh_dev_fail(&d->eh,kind,native_link_down,d)) {native_disable(d,kind);return 0;}
        action|=ATA_EH_ACT_RESET;
    }
}
static void native_contain(struct ata_device *,struct sata_native_port *,int);
/* ata_do_eh: autopsy, the upper layer's sense, recovery, finish. */
static bool native_eh(struct ata_device *d,struct sata_native_port *p,bool flush)
{
    struct ata_channel *c=d->channel;struct sata_native_host *n=p->owner;
    /* fx-ataerr round 2: the result taskfile's LBA as execute() read it
     * (ahci_qc_fill_rtf / ata_sff_tf_read), the information field of
     * ata_gen_ata_sense. */
    struct ata_eh_qc qc={.err_mask=p->port.err_mask,.status=p->port.status,.error=p->port.error,
        .io=!flush,.flush=flush,.frozen=p->port.eh_reset,.lba_valid=p->port.lba_valid,.lba=p->port.lba};
    struct ata_eh_verdict v;
    ata_eh_autopsy(&d->eh,&qc,native_now(n),native_link_down,d,&v);
    struct ata_eh_device *eh=&d->eh;
    eh->err_mask=v.err_mask;eh->status=qc.status;eh->error=qc.error;eh->lba_valid=qc.lba_valid;eh->lba=qc.lba;
    ata_eh_sense(qc.status,qc.error,&eh->sense_key,&eh->asc,&eh->ascq);
    if(eh->failures!=UINT32_MAX)eh->failures++;
    if((v.err_mask&ATA_AC_MEDIA) && eh->media_errors!=UINT32_MAX)eh->media_errors++;
    if(record_due(eh->failures))
        klog("[ata%u] eh unit=%u transport=%s command=%02x issued=%u irq=%08x status=%02x error=%02x class=%s lba=%llu sense=%x/%02x/%02x action=%s retry=%u count=%u",
         c->index,d->unit,n->host.id->name,p->port.command,p->port.issued,p->port.irq_status,qc.status,qc.error,ata_eh_class(v.err_mask),
         qc.lba_valid ? (unsigned long long)qc.lba : 0ull,
         eh->sense_key,eh->asc,eh->ascq,v.action&ATA_EH_ACT_RESET ? "reset" : v.action ? "revalidate" : "none",
         v.retry,eh->failures);
    if(p->port.gone) return false;
    bool flush_device_error=false;
    int rc=native_recover(d,p,v.action,flush && !(v.err_mask&ATA_AC_DEV),&flush_device_error);
    if(rc>0) {
        /* ata_eh_recover "reset failed, giving up", then ata_do_eh disables
         * every device of the port: the port containment. */
        klog("[ata%u] eh unit=%u reset=failed giving_up=1 tries=%u",c->index,d->unit,ATA_EH_RESET_TRIES);
        native_contain(d,p,-FS_EIO);
        return false;
    }
    if(rc) return false;
    if(flush_device_error) {eh->err_mask|=ATA_AC_DEV;return false;}
    return v.retry && !eh->disabled;
}
/* Contain: a lost device, a master that cannot be stopped, a failed
 * recovery of the port itself (as before fx-ataerr). */
static void native_contain(struct ata_device *d,struct sata_native_port *p,int e)
{
    struct ata_channel *c=d->channel;struct sata_native_host *n=p->owner;
    d->block.quarantined=true;c->stopped=true;
    for(unsigned u=0;u<2;u++)c->devices[u].block.quarantined=true;
    klog("[ata%u] transport=%s error=%d recovery=failed quarantined=1",c->index,n->host.id->name,e);
}
/* *good (may be NULL): the sectors of a failed READ/WRITE that completed
 * before its bad sector (fx-ataerr round 2, ata_eh_good_sectors: sd's
 * sd_completed_bytes for the final MEDIUM/HARDWARE ERROR sense). A
 * read-ahead request is never retried (REQ_RAHEAD -> REQ_FAILFAST_MASK,
 * scsi_noretry_cmd), whatever EH made of it. */
static int native_command(struct ata_device *d,struct sata_native_port *p,uint64_t lba,unsigned take,
                          uint8_t *at,bool write,bool flush,uint32_t *good)
{
    struct ata_channel *c=d->channel;struct sata_native_host *n=p->owner;
    if(good)*good=0;
    for(unsigned retries=0;;) {
        if(blk_request_interrupted && blk_request_interrupted())return -FS_EAGAIN;
        d->generation=gen_alloc();c->request_generation=d->generation;
        if(!d->generation)return -FS_EIO;
        if(write || flush)d->write_commands++;
        d->commands++;
        bool dma=d->dma_enabled || n->host.id->kind==SATA_AHCI;
        int e=flush ? sata_flush(&p->port,d->unit,d->flush_ext) :
            sata_rw(&p->port,d->unit,d->lba48,lba,take,at,write,d->dma_enabled);
        if(!e) {
            if(!flush) {
                if(dma) {d->dma_requests++;d->dma_bytes+=take*512;d->block.stats.dma++;}
                else d->block.stats.pio++;
                if(d->eh.dubious_xfer)ata_eh_verify_xfer(&d->eh,dma);
            }
            if(good)*good=take;
            return 0;
        }
        uint8_t command=p->port.command;
        uint32_t moved=p->port.moved;               /* EH's own commands reuse the port */
        d->status=p->port.status;d->error=p->port.error;d->command=command;d->dma_errors++;
        if(e==-FS_EINVAL)return e;
        bool retry=native_eh(d,p,flush);
        if(p->port.gone || p->port.stopped || n->failed) {native_contain(d,p,e);return -FS_EIO;}
        if(retry && !flush && blk_request_failfast && blk_request_failfast())retry=false;
        if(!retry || c->stopped || d->block.quarantined || ++retries>ATA_EH_SD_MAX_RETRIES) {
            if(good && !flush && !c->stopped)*good=ata_eh_good_sectors(&d->eh,lba,take,moved);
            return -FS_EIO;
        }
        if(blk_request_interrupted && blk_request_interrupted())return -FS_EAGAIN;
        if(d->eh.retries!=UINT32_MAX)d->eh.retries++;
        if(record_due(d->eh.retries))klog("[ata%u] eh unit=%u retry=%u command=%02x count=%u",c->index,d->unit,retries,command,d->eh.retries);
    }
}
/* Cancellation belongs before ownership/command issue, never in the wait
 * callback for issued I/O or EH. Bounded mutex waits let an expired caller
 * leave while another request still owns the controller. */
static bool native_request_lock(struct sata_native_host *n)
{
    for(;;) {
        if(blk_request_interrupted && blk_request_interrupted())return false;
        if(!kmutex_lock_until(&n->mutex,deadline_after_ms(10)))continue;
        if(blk_request_interrupted && blk_request_interrupted()) {
            kmutex_unlock(&n->mutex);return false;
        }
        return true;
    }
}
static int native_transfer(struct blkdev *b,uint64_t lba,uint32_t count,void *buffer,bool write)
{
    int e=blkdev_range(b,lba,count);if(e)return e;
    struct ata_device *d=b->ctx;struct ata_channel *c=d->channel;
    if(blk_request_interrupted && blk_request_interrupted())return -FS_EAGAIN;
    struct sata_native_port *p=c->sata;struct sata_native_host *n=p->owner;
    if(!native_request_lock(n))return -FS_EAGAIN;
    if(n->failed || n->fenced || c->stopped || c->quiescing || b->quarantined || p->port.gone) {kmutex_unlock(&n->mutex);return -FS_EQUARANTINED;}
    c->active=d;uint64_t start=native_now(n);
    if(write && b->identity_guard) {
        uint8_t id[512];
        if(sata_identify(&p->port,d->unit,id) || !native_same(id,p->identify[d->unit])) {
            native_contain(d,p,-FS_EIO);c->active=NULL;kmutex_unlock(&n->mutex);return -FS_EIO;
        }
    }
    uint8_t *at=buffer;uint32_t completed=0;
    while(count && !e) {
        unsigned take=count>p->port.max_sectors ? p->port.max_sectors : count;
        uint32_t good=0;
        e=native_command(d,p,lba,take,at,write,false,&good);
        completed+=good;
        at+=take*512;lba+=take;count-=take;
    }
    d->elapsed_ms+=native_now(n)-start;
    c->commands=p->port.commands;c->active=NULL;kmutex_unlock(&n->mutex);
    if(e && e!=-FS_EAGAIN)e=-FS_EIO;
    /* fx-ataerr round 2: the earlier commands and the failed one's prefix
     * completed (scsi_io_completion's good_bytes). */
    if(e==-FS_EIO && completed && !b->quarantined && blk_request_partial)blk_request_partial(completed);
    return e;
}
static int native_read_blocks(struct blkdev *b,uint64_t lba,uint32_t count,void *buffer)
{return native_transfer(b,lba,count,buffer,false);}
static int native_write_blocks(struct blkdev *b,uint64_t lba,uint32_t count,const void *buffer)
{return native_transfer(b,lba,count,(void *)buffer,true);}
int sata_native_flush(struct ata_device *d)
{
    if(!d || !d->channel || !d->channel->sata)return -FS_EINVAL;
    if(blk_request_interrupted && blk_request_interrupted())return -FS_EAGAIN;
    struct ata_channel *c=d->channel;struct sata_native_port *p=c->sata;struct sata_native_host *n=p->owner;
    if(!native_request_lock(n))return -FS_EAGAIN;
    if(n->failed || n->fenced || c->stopped || c->quiescing || d->block.quarantined) {kmutex_unlock(&n->mutex);return -FS_EQUARANTINED;}
    c->active=d;
    int e=0;
    if(d->block.identity_guard) {
        uint8_t id[512];
        if(sata_identify(&p->port,d->unit,id) || !native_same(id,p->identify[d->unit])) {
            native_contain(d,p,-FS_EIO);e=-FS_EIO;
        }
    }
    if(!e)e=native_command(d,p,0,0,NULL,false,true,NULL);
    c->commands=p->port.commands;c->active=NULL;kmutex_unlock(&n->mutex);return e==-FS_EAGAIN ? e : e ? -FS_EIO : 0;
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
    ata_identity_decode(d->model,id,27,40);id_text(d->serial,id,10,20);id_text(d->firmware,id,23,8);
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
    struct sata_native_host *n=host_get(c->index,pci);
    if(!n || n->failed) {
        if(n)sata_start_failed(&n->host,number,"host-ownership",-FS_EIO,native_now(n));
        return -FS_EIO;
    }
    if(n->host.id->kind==SATA_AHCI) {
        if(!n->channel_map_ready || number>=n->channel_count)return -FS_EINVAL;
        number=n->channel_ports[number];
    }
    if(number>=n->host.ports)return -FS_EINVAL;
    struct sata_native_port *p=&n->ports[number];
    if(p->channel)return -FS_EBUSY;
    p->owner=n;p->channel=c;c->sata=p;c->pci=pci;c->native=true;c->chipset.channel=number;c->irq=port_irq_line(n,number);
    c->native_irq=!(n->legacy_lines&(1u<<c->irq));
    int e=sata_port_layout(&p->port,&n->host,number);
    if(e==-FS_EOPNOTSUPP) {c->discovered=true;return 0;}
    if(e)return e;
    if(!(n->host.implemented&(1u<<number))) {c->discovered=true;return 0;}
    uint64_t started=native_now(n);
    e=buffers(p,n->generations[0]);
    if(e || !command_bits(n,4,0x400)) {
        sata_start_failed(&n->host,number,e ? "dma-buffers" : "pci-bus-master",e ? e : -FS_EIO,started);
        c->stopped=true;return e ? e : -FS_EIO;
    }
    c->chipset.reason=n->host.id->name;
    int found=0;
    /* IDENTIFY all shared units before SET FEATURES, because SRST covers
     * the entire channel. Nothing is mounted or offered to Setup yet. */
    for(unsigned unit=0;unit<2;unit++)if(p->port.units&(1u<<unit)) {
        started=native_now(n);e=sata_probe(&p->port,unit,p->identify[unit]);
        if(e==SATA_PACKET && p->port.pata && (n->host.id->kind==SATA_ICH || n->host.id->kind==SATA_SIS))
            return optical_handoff(p);
        if(e==SATA_PACKET)continue; /* SATA ATAPI is not enabled by this fixed-disk lane. */
        if(!e)e=publish_identify(p,unit);
        if(!e)found++;
        else if(e!=SATA_NO_DEVICE && e!=-FS_EOPNOTSUPP) {
            sata_start_failed(&n->host,number,"probe-publish",e,started);c->stopped=true;break;
        }
    }
    for(unsigned unit=0;!c->stopped && unit<2;unit++) {
        struct ata_device *d=&c->devices[unit];if(!d->identified)continue;
        started=native_now(n);
        if(screen_raid(p,d)) {sata_start_failed(&n->host,number,"raid-screen",-FS_EIO,started);c->stopped=true;break;}
        if(d->raid_member)continue;
        started=native_now(n);int mode=sata_set_mode(&p->port,unit,p->identify[unit]);
        if(mode<0 && mode!=-FS_EOPNOTSUPP) {sata_start_failed(&n->host,number,"set-mode",mode,started);c->stopped=true;break;}
        d->dma_enabled=mode>=0;d->udma_mode=mode>=0 ? (uint8_t)mode : 0;
        native_eh_init(d,p);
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
        for(unsigned i=0;i<n->host.ports;i++)if(n->ports[i].channel) {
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
        for(unsigned i=0;i<n->host.ports;i++)if(n->ports[i].channel && !sata_native_fence(n->ports[i].channel))return 0;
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
