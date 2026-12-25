/* Native ownership and blkdev adapter, with a separately tested controller
 * engine replaced by a command boundary. SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/ata.h>
#include <ciuki/hardware_check.h>
#include "../../src/kernel/drivers/sata_controller.h"
#define CIUKI_CPU_H
#define PAGE_SIZE 4096u
static unsigned failures,claims_count,activations,pins_count,stops,commands,reads,writes,flushes,recoveries,unmaps;
static bool route=true,stop_ok=true,read_fail,write_fail,flush_fail,raid_member,revoke_fail,pin_fail,compat_test,packet_test;
static bool master_fail;
/* fx-ataerr: the class a failing command reports (as execute() classifies
 * it), how many commands fail (UINT32_MAX: all), and the EH seams. */
enum {FAIL_HSM,FAIL_MEDIA,FAIL_TIMEOUT,FAIL_ABRT,FAIL_ATA_BUS};
static unsigned fail_kind,fail_times=UINT32_MAX,thaws,spd_downs,recover_fail,identify_changed;
static bool spd_ok,generic_test;
static unsigned generic_ports=6,capacity_logs;
static uint32_t generic_pi=63,capacity_ports,capacity_present;
static unsigned startup_logs;
static char startup_line[256];
/* fx-ataerr round 2: a bad sector (only commands that contain it fail; a
 * media error names it in the result taskfile), and the blk layer's
 * partial-completion and read-ahead seams as the request engine provides them. */
static bool bad_set,failfast_now,partial_called;static uint64_t bad_lba;static uint32_t partial_reported;
static bool request_cancelled,cancel_on_sleep,wait_cancel,eh_cancel,check_cutoff;
static unsigned identifies,mutex_waits,reset_attempt;
static bool recover_wait_deadline;
static uint64_t mutex_cancel_at,mutex_release_at;
bool blk_request_interrupted(void) {return request_cancelled;}
bool hardware_check_io_cancelled(void) {return check_cutoff;}
uint64_t hardware_check_io_deadline(void) {return 0;}
void blk_request_partial(uint32_t sectors) {partial_called=true;partial_reported=sectors;}
bool blk_request_failfast(void) {return failfast_now;}
static uint32_t cfgaddr,flags=0x200,generation_counter;static uint64_t ticks;
static uint8_t config[256],mapped[8192];
static struct resource resources[64];
static struct {void *ptr;uint32_t phys,pages;} runs[32];
static unsigned runs_count;
static struct task actor={.id=1};struct task *g_current=&actor;
static struct task other_actor={.id=2};
#define CHECK(c) do {if(!(c)){fprintf(stderr,"FAIL %u %s\n",__LINE__,#c);failures++;}}while(0)
static uint32_t irq_save(void) {uint32_t f=flags;flags=0;return f;}
static void irq_restore(uint32_t f) {flags=f;}
static void *host_p2v(uint32_t phys)
{
    for(unsigned i=0;i<runs_count;i++)if(runs[i].phys==phys)return runs[i].ptr;
    CHECK(false);return NULL;
}
#define P2V(p) host_p2v(p)
static void outl(uint16_t p,uint32_t v) {CHECK(p==0xcf8);cfgaddr=v;}
static uint32_t inl(uint16_t p) {CHECK(p==0xcfc);return fs_rd32(config+(cfgaddr&252));}
static uint16_t cpu_inw(uint16_t p) {CHECK(p>=0xcfc && p<=0xcfe);return fs_rd16(config+(cfgaddr&252)+(p-0xcfc));}
static void cpu_outw(uint16_t p,uint16_t v) {CHECK(p==0xcfc);if((!revoke_fail || (v&4)) && (!master_fail || !(v&4)))fs_wr16(config+(cfgaddr&252),v);}
static uint8_t inb(uint16_t p) {if(p>=0xc000 && p<0xc010)return (p&7)==2 ? 4 : 0;CHECK(p>=0xcfc && p<=0xcff);return config[(cfgaddr&252)+(p-0xcfc)];}
static void outb(uint16_t p,uint8_t v) {if(p>=0xc000 && p<0xc010)return;CHECK(p>=0xcfc && p<=0xcff);config[(cfgaddr&252)+(p-0xcfc)]=v;}
uint32_t pmm_alloc_contig(uint32_t pages)
{
    CHECK(runs_count<32);uint32_t phys=0x200000+runs_count*0x20000;
    void *p=calloc(pages,4096);CHECK(p!=NULL);
    runs[runs_count].ptr=p;runs[runs_count].phys=phys;runs[runs_count].pages=pages;runs_count++;return phys;
}
void pmm_free(uint32_t phys) {(void)phys;}
int mm_pin(struct mm_pin *p) {if(pin_fail)return -FS_ENOMEM;p->ticket=++pins_count;return 0;}
int mm_unpin(struct mm_pin *p,uint32_t generation) {CHECK(p->generation==generation);p->ticket=0;return 0;}
gen_t gen_alloc(void) {return ++generation_counter;}
void kmutex_init(struct kmutex *m) {memset(m,0,sizeof(*m));}
bool kmutex_lock_until(struct kmutex *m,uint64_t deadline)
{
    CHECK(flags==0x200 && m->owner!=g_current);
    if(m->owner) {
        CHECK(m->owner==&other_actor && deadline>ticks);mutex_waits++;
        bool released=mutex_release_at && mutex_release_at<=deadline;
        ticks=released ? mutex_release_at : deadline;
        if(mutex_cancel_at && ticks>=mutex_cancel_at)request_cancelled=true;
        if(!released)return false;
        m->owner=NULL;mutex_release_at=0;
    }
    m->owner=g_current;return true;
}
void kmutex_lock(struct kmutex *m) {while(!kmutex_lock_until(m,deadline_after_ms(10))) {}}
void kmutex_unlock(struct kmutex *m) {CHECK(m->owner==g_current);m->owner=NULL;}
void kwait_wake_all(struct kwait *w) {(void)w;}
uint64_t deadline_after_ms(uint32_t ms) {return ticks+ms;}
void task_sleep_ms(uint32_t ms) {CHECK(flags==0x200);ticks+=ms;if(cancel_on_sleep)request_cancelled=true;}
int udelay(uint32_t us) {(void)us;return 0;}
void klog(const char *fmt,...)
{
    char line[256];va_list ap;va_start(ap,fmt);vsnprintf(line,sizeof(line),fmt,ap);va_end(ap);
    if(strstr(line,"start_step=")) {startup_logs++;strcpy(startup_line,line);return;}
    if(!strstr(line,"reason=channel_capacity"))return;
    unsigned port=32,present=2;const char *field=strstr(line," port=");
    CHECK(field && sscanf(field," port=%u present=%u",&port,&present)==2 && port<32 && present<=1);
    if(port>=32)return;
    CHECK(!(capacity_ports&(1u<<port)));capacity_logs++;capacity_ports|=1u<<port;
    if(present)capacity_present|=1u<<port;
}
uint32_t pci_bar_bytes(const struct pci_func *pci,unsigned b) {(void)pci;return compat_test ? (b==4 ? 16 : 0) : (b==5 ? generic_ports>30 ? 8192 : 4096 : 0);}
bool pci_irq_routed(const struct pci_func *p) {(void)p;return route;}
int registry_claim(enum res_type type,uint32_t start,uint32_t end,const char *owner,bool share)
{
    CHECK(end>start && claims_count<64);
    unsigned n=claims_count++;resources[n]=(struct resource){type,start,end,owner,n+1,RS_CLAIMED,share};return (int)n;
}
const struct resource *registry_get(unsigned n) {CHECK(n<claims_count);return &resources[n];}
int registry_activate(int h,gen_t gen) {CHECK(resources[h].generation==gen);resources[h].state=RS_ACTIVE;activations++;return 0;}
int registry_quarantine(int h,gen_t gen) {CHECK(resources[h].generation==gen);resources[h].state=RS_QUARANTINED;return 0;}
bool registry_valid(int h,gen_t gen) {return h>=0 && (unsigned)h<claims_count && resources[h].generation==gen && resources[h].state==RS_ACTIVE;}
void *vmm_map_mmio(uint32_t p,uint32_t n,bool uncached) {CHECK(claims_count>=2 && p==0xf0000000 && n==(generic_ports>30 ? 8192u : 4096u) && uncached);return mapped;}
void vmm_revoke_mmio(void *p,uint32_t n) {CHECK(p==mapped && n==(generic_ports>30 ? 8192u : 4096u));unmaps++;}
int irq_chain_add(unsigned irq,irq_chain_handler_t handler,const char *owner)
{CHECK(irq==11 && handler && owner && activations==claims_count);return 0;}
int irq_chain_remove(unsigned irq,irq_chain_handler_t handler,const char *owner) {CHECK(irq==11 && handler && owner);return 0;}
const char *ata_channel_owner(unsigned c) {(void)c;return "ata2";}
int blkdev_read(struct blkdev *b,uint64_t l,uint32_t n,void *p) {return b->request_read(b,l,n,p);}
int blkdev_write(struct blkdev *b,uint64_t l,uint32_t n,const void *p) {return b->request_write(b,l,n,p);}
int blkdev_flush(struct blkdev *b) {return b->request_flush(b);}
int blk_queue_start(struct blk_queue *q) {(void)q;CHECK(false);return -1;} /* ata_init owns publication */
unsigned ata_raid_locations(uint64_t capacity,uint64_t *out,unsigned count) {CHECK(capacity==4096 && count>=1);out[0]=4095;return 1;}
const char *ata_raid_signature(const uint8_t data[512]) {(void)data;return raid_member ? "host_raid_member" : NULL;}

/* fx-ataerr round 2: the transport's reset outcomes and result LBA; against
 * round-1 sources (no such codes or fields) the round-2 cases fail. */
#ifndef SATA_CHANGED
#define SATA_RESET_FAILED (-1000)
#define SATA_CHANGED (-1001)
#define SATA_ROUND1_SOURCES 1
#endif
#if __has_include("../../src/kernel/drivers/ata_eh.c")
#include "../../src/kernel/drivers/ata_eh.c"
#endif
#include "../../src/kernel/drivers/sata_native.c"

static const struct sata_id chip={0x1095,0x3112,SATA_SIL,2,"sata_sil"};
static const struct sata_id ich={0x8086,0x24d1,SATA_ICH,2,"ata_piix-sata"};
static const struct sata_id generic={0,0,SATA_AHCI,32,"ahci"};
static irq_handler_t legacy_handlers[2];
void irq_set_handler(unsigned irq,irq_handler_t handler) {CHECK(irq==14 || irq==15);legacy_handlers[irq-14]=handler;}
void pic_unmask(unsigned irq) {CHECK(irq==14 || irq==15);}
void pic_mask(unsigned irq) {CHECK(irq==14 || irq==15);}
const struct sata_id *sata_match(const struct pci_func *p)
{return p && p->class_code==1 && p->subclass==6 && p->prog_if==1 ? &generic : p && p->vendor==0x1095 ? &chip : NULL;}
int sata_host_plan(struct sata_host *h,const struct pci_func *p,const uint32_t sizes[6],const struct sata_io *io,void *ctx)
{*h=(struct sata_host){.pci=p,.id=generic_test ? &generic : compat_test ? &ich : &chip,.io=io,.ctx=ctx,.implemented=generic_test ? generic_pi : 3u,.ports=generic_test ? 32u : 2u};memcpy(h->bar_bytes,sizes,sizeof(h->bar_bytes));h->required[compat_test ? 4 : 5]=compat_test ? 16 : 4096;return 0;}
int sata_host_configure(struct sata_host *h) {CHECK(claims_count==(compat_test ? 7u : 2u) && !commands);if(generic_test)h->ports=generic_ports;h->configured=true;return 0;}
/* Command-boundary stub; real first-failure gating is exercised by the
 * controller model, while this fixture checks the production logger. */
void sata_start_failed(struct sata_host *h,unsigned port,const char *step,int error,uint64_t started)
{
    if(!h || !h->id || h->id->kind!=SATA_AHCI || port>=32 || (h->start_reported&(1u<<port)))return;
    h->start_reported|=1u<<port;
    h->io->start_failed(h->ctx,port,step,error,h->io->now(h->ctx)-started);
}
int sata_port_layout(struct sata_port *p,struct sata_host *h,unsigned n) {
    *p=(struct sata_port){.host=h,.number=n,.units=1,.max_sectors=15,.pata=packet_test};
    if(compat_test) {p->tf[0]=(struct sata_reg){SATA_LEGACY,n ? 0x170 : 0x1f0};p->control=(struct sata_reg){SATA_LEGACY,n ? 0x376 : 0x3f6};}
    return 0;
}
bool sata_port_stop(struct sata_port *p) {(void)p;stops++;return stop_ok;}
void sata_port_interrupts(struct sata_port *p,bool enabled) {(void)p;(void)enabled;}
int sata_port_start(struct sata_port *p,void *table,uint32_t tp,void *bounce,uint32_t bp)
{CHECK(pins_count>=2 && stops>=2);if(p->host->id->kind==SATA_AHCI)CHECK(fs_rd16(config+4)&4);
 p->table=table;p->table_phys=tp;p->bounce=bounce;p->bounce_phys=bp;return 0;}
int sata_probe(struct sata_port *p,unsigned unit,uint8_t id[512])
{
    CHECK(p->table && pins_count>=2 && unit==0);memset(id,0,512);
    if(packet_test)return SATA_PACKET;
    const char *model="  A_B=C  D";
    for(unsigned i=0;i<40;i++)id[54+(i^1u)]=i<strlen(model)?(uint8_t)model[i]:' ';
    fs_wr16(id+98,0x300);fs_wr16(id+166,0x7400);fs_wr16(id+174,0x4000);fs_wr32(id+200,4096);fs_wr32(id+120,4096);
    return 0;
}
static unsigned set_modes;
int sata_set_mode(struct sata_port *p,unsigned unit,const uint8_t id[512])
{
    (void)id;(void)p;(void)unit;set_modes++;
#ifdef CIUKI_ATA_EH_H
    for(int m=5;m>=0;m--)if(!(p->udma_off[unit&1]&(1u<<m)))return m;
    return -FS_EOPNOTSUPP;
#else
    return 5;
#endif
}
int sata_identify(struct sata_port *p,unsigned unit,uint8_t id[512])
{
    CHECK(!p->frozen);identifies++;
    int e=sata_probe(p,unit,id);
    if(!e && identify_changed)id[20]='X';
    return e;
}
/* The failing command leaves its class as execute() records it. */
static int fail_now(struct sata_port *p,bool fail)
{
    if(!fail || !fail_times)return 0;
    if(fail_times!=UINT32_MAX)fail_times--;
    static const uint8_t errors[]={0,0x40,0,0x04,0x84};
#ifdef CIUKI_ATA_EH_H
    static const uint32_t masks[]={ATA_AC_HSM,0,ATA_AC_TIMEOUT,0,ATA_AC_ATA_BUS};
    p->err_mask=masks[fail_kind];p->eh_reset=fail_kind==FAIL_HSM || fail_kind==FAIL_TIMEOUT || fail_kind==FAIL_ATA_BUS;
#endif
    p->status=fail_kind==FAIL_MEDIA || fail_kind==FAIL_ABRT || fail_kind==FAIL_ATA_BUS ? 0x51 : 0x80;
    p->error=errors[fail_kind];p->frozen=true;
    return fail_kind==FAIL_TIMEOUT ? SATA_TIMEOUT : -FS_EIO;
}
int sata_rw(struct sata_port *p,unsigned unit,bool ext,uint64_t lba,uint32_t n,void *buf,bool write,bool dma)
{
    CHECK(p->table && pins_count>=2 && unit==0 && ext && n<=15 && lba<4096 && !p->frozen);
    CHECK((fs_rd16(config+4)&4)!=0);commands++;p->commands++;
    if(wait_cancel) {
        cancel_on_sleep=true;CHECK(!native_delay(p->host->ctx,1000));cancel_on_sleep=false;
    }
#ifndef SATA_ROUND1_SOURCES
    p->lba_valid=false;p->lba=0;p->moved=0;
#endif
    bool hit=!bad_set || (bad_lba>=lba && bad_lba-lba<n);
    int e;
    if(write) {writes++;e=fail_now(p,write_fail && hit);}
    else {
        reads++;if(dma)CHECK(p->host->ctx && ((struct sata_native_host *)p->host->ctx)->mutex.owner==g_current);
        memset(buf,0x5a,n*512);e=fail_now(p,read_fail && hit);
    }
    if(e && eh_cancel)request_cancelled=true;
    /* As execute(): ERR/DF names the first bad sector; a DMA command moved all. */
#ifndef SATA_ROUND1_SOURCES
    if(e==-FS_EIO && (p->status&0x21)) {p->lba_valid=true;p->lba=bad_set ? bad_lba : lba;p->moved=n;}
#endif
    return e;
}
int sata_flush(struct sata_port *p,unsigned unit,bool ext)
{
    CHECK(unit==0 && ext && !p->frozen);commands++;flushes++;
    if(wait_cancel) {
        cancel_on_sleep=true;CHECK(!native_delay(p->host->ctx,1000));cancel_on_sleep=false;
    }
    return fail_now(p,flush_fail);
}
int sata_recover(struct sata_port *p,unsigned unit,const uint8_t id[512],uint64_t deadline)
{
    (void)unit;(void)id;recoveries++;
    CHECK(deadline==ticks+ata_eh_reset_timeout(reset_attempt));
    if(recover_wait_deadline)ticks=deadline;
    if(eh_cancel)CHECK(!native_delay(p->host->ctx,1000));
    if(recover_fail) {
        reset_attempt=(reset_attempt+1)%ATA_EH_RESET_TRIES;
        if(recover_fail!=UINT32_MAX)recover_fail--;p->frozen=true;return SATA_RESET_FAILED;
    }
    reset_attempt=0;
    p->frozen=false;
    /* As the real sata_recover: the reset unit must answer as the same disk
     * (fx-ataerr round 2: another disk is SATA_CHANGED, a failed IDENTIFY -FS_EIO). */
    uint8_t got[512];
    if(sata_identify(p,0,got)) {p->frozen=true;return -FS_EIO;}
    if(memcmp(got+20,id+20,20)) {p->frozen=true;return SATA_CHANGED;}
    int mode=sata_set_mode(p,0,id);return mode<0 && !p->pata ? -FS_EIO : 0;
}
int sata_thaw(struct sata_port *p) {thaws++;p->frozen=false;return 0;}
int sata_down_spd_limit(struct sata_port *p,unsigned unit) {(void)p;(void)unit;spd_downs++;return spd_ok ? 0 : -FS_EOPNOTSUPP;}
bool sata_port_irq(struct sata_port *p) {return p->gone;}
static unsigned handoffs,pata_irqs;
int ata_sata_pata_discover(struct ata_channel *c)
{
    CHECK(c->sata_sff && c->base==0x1f0 && c->control==0x3f6 && c->dma.bounce && c->dma.prd);
    CHECK(c->claims[0]>=0 && c->claims[1]>=0 && registry_valid(c->claims[2],c->generations[2]));
    c->discovered=true;c->devices[0].identified=c->devices[0].atapi=true;handoffs++;return 1;
}
void ata_channel_irq(struct ata_channel *c) {CHECK(c->sata_sff);pata_irqs++;}
static void clear_test(void)
{
    struct sata_native_host *h=sata_hosts;
    while(h) {struct sata_native_host *next=h->next;free(h);h=next;}
    sata_hosts=NULL;
    sata_legacy_hosts[0]=sata_legacy_hosts[1]=NULL;legacy_handlers[0]=legacy_handlers[1]=NULL;
    for(unsigned i=0;i<runs_count;i++)free(runs[i].ptr);
    runs_count=claims_count=activations=pins_count=stops=commands=reads=writes=flushes=recoveries=unmaps=0;
    generic_ports=6;generic_pi=63;capacity_logs=0;capacity_ports=capacity_present=0;
    startup_logs=0;startup_line[0]=0;
    master_fail=false;
    memset(mapped,0,sizeof(mapped));
    route=stop_ok=true;read_fail=write_fail=flush_fail=raid_member=revoke_fail=pin_fail=compat_test=packet_test=generic_test=false;fs_wr16(config+4,7);handoffs=pata_irqs=0;
    fail_kind=FAIL_HSM;fail_times=UINT32_MAX;thaws=spd_downs=recover_fail=identify_changed=set_modes=0;spd_ok=false;
    bad_set=failfast_now=partial_called=false;bad_lba=0;partial_reported=0;
    request_cancelled=cancel_on_sleep=wait_cancel=eh_cancel=check_cutoff=false;
    identifies=mutex_waits=reset_attempt=0;mutex_cancel_at=mutex_release_at=0;recover_wait_deadline=false;
}
static int bind_test(struct ata_channel *c,struct pci_func *pci)
{
    memset(c,0,sizeof(*c));c->index=2;
    for(unsigned u=0;u<2;u++){c->devices[u].channel=c;c->devices[u].unit=u;}
    *pci=(struct pci_func){.vendor=0x1095,.device=0x3112,.command=7,.irq_pin=1,.irq_line=11,.bar={0,0,0,0,0,0xf0000000}};
    if(compat_test)*pci=(struct pci_func){.vendor=0x8086,.device=0x24d1,.class_code=1,.prog_if=0x80,.command=5,.irq_line=255,.bar={0,0,0,0,0xc001,0}};
    return sata_native_bind(c,pci,0);
}
/* fx-ataerr: one case per libata class on the native port. */
static void sata_eh_cases(void)
{
    struct ata_channel c;struct pci_func pci;uint8_t data[16*512];unsigned before=failures;
    /* UNC on read and on write: media error, request fails once, no reset,
     * no retry; the engine is restarted (sata_thaw) and the unit revalidated. */
    for(unsigned write=0;write<2;write++) {
        clear_test();CHECK(bind_test(&c,&pci)==1);struct ata_device *d=&c.devices[0];
        fail_kind=FAIL_MEDIA;fail_times=1;if(write)write_fail=true;else read_fail=true;
        unsigned issued=commands;
        CHECK((write ? d->block.write(&d->block,0,1,data) : d->block.read(&d->block,0,1,data))==-FS_EIO);
        CHECK(commands==issued+1 && !recoveries && thaws==1 && !d->block.quarantined && !c.stopped);
#ifdef CIUKI_ATA_EH_H
        CHECK((d->eh.err_mask&ATA_AC_MEDIA) && d->eh.sense_key==ATA_SK_MEDIUM_ERROR && d->eh.revalidations==1);
#endif
        CHECK(!d->block.read(&d->block,0,1,data) && !d->block.write(&d->block,0,1,data) && !d->block.flush(&d->block));
    }
    /* ABRT on a write: retried after a revalidation; a transient one succeeds. */
    clear_test();CHECK(bind_test(&c,&pci)==1);struct ata_device *d=&c.devices[0];
    fail_kind=FAIL_ABRT;fail_times=2;write_fail=true;
    CHECK(!d->block.write(&d->block,0,1,data) && writes==3 && !recoveries && thaws==2 && !d->block.quarantined);
    /* Timeout: the port is frozen, reset (sata_recover) and the read retried. */
    clear_test();CHECK(bind_test(&c,&pci)==1);d=&c.devices[0];
    fail_kind=FAIL_TIMEOUT;fail_times=1;read_fail=true;
    CHECK(!d->block.read(&d->block,0,1,data) && reads==3 && recoveries==1 && !d->block.quarantined);
    /* A different device after the reset: ENODEV, two tries, then the unit
     * is disabled; with no unit left the port stops. fx-ataerr round 2:
     * ata_eh_handle_dev_fail gives ENODEV "just one more chance": two resets. */
    clear_test();CHECK(bind_test(&c,&pci)==1);d=&c.devices[0];
    fail_kind=FAIL_HSM;fail_times=1;read_fail=true;recover_fail=0;identify_changed=1;
    CHECK(d->block.read(&d->block,0,1,data)==-FS_EIO && d->block.quarantined && c.stopped && recoveries==2);
#ifdef CIUKI_ATA_EH_H
    CHECK(d->eh.disabled && d->eh.sense_key==ATA_SK_NOT_READY && d->eh.asc==0x04 && d->eh.ascq==0x21);
#endif
    /* FLUSH timeout: reset, retried inside EH (ata_eh_maybe_retry_flush), then by the midlayer. */
    clear_test();CHECK(bind_test(&c,&pci)==1);d=&c.devices[0];
    fail_kind=FAIL_TIMEOUT;fail_times=1;flush_fail=true;
    CHECK(!d->block.flush(&d->block) && flushes==3 && recoveries==1 && !d->block.quarantined);
    /* Repeated interface (ICRC) errors after a verified transfer: libata's
     * speed-down lowers the SATA link first (sata_down_spd_limit), then,
     * with no lower link speed, the UDMA mode (UDMA5 -> UDMA4). */
    clear_test();CHECK(bind_test(&c,&pci)==1);d=&c.devices[0];
    CHECK(!d->block.read(&d->block,0,1,data) && d->udma_mode==5);
    fail_kind=FAIL_ATA_BUS;fail_times=4;read_fail=true;spd_ok=true;
    CHECK(!d->block.read(&d->block,0,1,data) && spd_downs==1 && d->udma_mode==5 && recoveries==4);
    fail_times=4;spd_ok=false;
    CHECK(!d->block.read(&d->block,0,1,data) && spd_downs==2 && d->udma_mode==4 && d->dma_enabled && recoveries==8);
#ifdef CIUKI_ATA_EH_H
    CHECK(c.sata->port.udma_off[0]==(uint8_t)(~0x1fu&0x7f));
#endif
    CHECK(!d->block.quarantined);
    printf("%s fx-ataerr native SATA: media error once without reset (engine restart, revalidation), ABRT/timeout/FLUSH retried, changed device disabled, link then UDMA speed-down\n",
           failures==before ? "PASS" : "FAIL");
}
/* fx-ataerr round 2 on the native port: the failing LBA from the result
 * taskfile, partial completion, read-ahead failfast, and a failed reset
 * told from a swapped drive (libata ata_eh_reset / ata_dev_revalidate). */
static void sata_eh_round2(void)
{
    struct ata_channel c;struct pci_func pci;uint8_t data[32*512];unsigned before=failures;
    /* A media error at LBA 20 of a 32-sector read (commands of 15): the
     * first command completes, the second fails after its 5 good sectors:
     * the request reports 20 completed sectors, the sense names LBA 20. */
    for(unsigned write=0;write<2;write++) {
        clear_test();CHECK(bind_test(&c,&pci)==1);struct ata_device *d=&c.devices[0];
        fail_kind=FAIL_MEDIA;fail_times=UINT32_MAX;bad_set=true;bad_lba=20;
        if(write)write_fail=true;else read_fail=true;
        unsigned issued=commands;
        CHECK((write ? d->block.write(&d->block,0,32,data) : d->block.read(&d->block,0,32,data))==-FS_EIO);
        CHECK(commands==issued+2 && partial_called && partial_reported==20 && !recoveries && !d->block.quarantined);
#ifdef CIUKI_ATA_EH_H
        CHECK(d->eh.lba_valid && d->eh.lba==20 && d->eh.sense_key==ATA_SK_MEDIUM_ERROR && d->eh.asc==0x11);
#endif
        /* A one-sector request has no prefix (sd: bufflen <= sector size). */
        partial_called=false;
        CHECK((write ? d->block.write(&d->block,20,1,data) : d->block.read(&d->block,20,1,data))==-FS_EIO && !partial_called);
        /* An error that is not MEDIUM/HARDWARE ERROR completes nothing. */
        fail_kind=FAIL_ABRT;partial_called=false;
        CHECK((write ? d->block.write(&d->block,15,8,data) : d->block.read(&d->block,15,8,data))==-FS_EIO && !partial_called);
    }
    /* Read-ahead: an ABRT and a timeout still go through EH (revalidation,
     * reset) but the request is not retried (REQ_FAILFAST_DEV). */
    clear_test();CHECK(bind_test(&c,&pci)==1);struct ata_device *d=&c.devices[0];
    failfast_now=true;fail_kind=FAIL_ABRT;fail_times=UINT32_MAX;read_fail=true;
    unsigned issued=reads;
    CHECK(d->block.read(&d->block,0,8,data)==-FS_EIO && reads==issued+1 && thaws==1 && !d->block.quarantined);
    fail_kind=FAIL_TIMEOUT;issued=reads;
    CHECK(d->block.read(&d->block,0,8,data)==-FS_EIO && reads==issued+1 && recoveries==1 && !d->block.quarantined);
    failfast_now=false;fail_times=1;issued=reads;
    CHECK(!d->block.read(&d->block,0,8,data) && reads==issued+2 && recoveries==2);
    /* A reset that fails once is tried again after its 10 s deadline and the
     * read is retried; three failures lower the link speed before the last
     * try (try == max_tries - 1). */
    clear_test();CHECK(bind_test(&c,&pci)==1);d=&c.devices[0];
    fail_kind=FAIL_TIMEOUT;fail_times=1;read_fail=true;recover_fail=1;
    uint64_t start=ticks;
    CHECK(!d->block.read(&d->block,0,1,data) && recoveries==2 && !spd_downs && ticks-start>=10000);
    fail_times=1;recover_fail=3;spd_ok=true;start=ticks;
    CHECK(!d->block.read(&d->block,0,1,data) && recoveries==6 && spd_downs==1 && ticks-start>=55000);
    CHECK(!d->block.quarantined && !c.stopped);
    /* Four failed resets: "reset failed, giving up", every device of the
     * port disabled at once (no ATA_EH_DEV_TRIES rounds), port contained. */
    clear_test();CHECK(bind_test(&c,&pci)==1);d=&c.devices[0];
    fail_kind=FAIL_TIMEOUT;fail_times=1;read_fail=true;recover_fail=UINT32_MAX;recover_wait_deadline=true;
    start=ticks;
    CHECK(d->block.read(&d->block,0,1,data)==-FS_EIO && recoveries==4 && c.stopped && d->block.quarantined);
    CHECK(ticks==start+60000); /* 10/10/35/5, no fresh controller wait */
    issued=commands;CHECK(d->block.read(&d->block,0,1,data)==-FS_EQUARANTINED && commands==issued);
    printf("%s fx-ataerr round 2 native SATA: result-taskfile LBA in the sense, partial completion across commands, read-ahead not retried, failed reset (4 tries, link speed down, give up) told from a swapped drive (ENODEV, one more chance)\n",
           failures==before ? "PASS" : "FAIL");
}
static void ahci_caller_budget_cases(void)
{
    unsigned before=failures;
    struct ata_channel c;struct pci_func pci;uint8_t data[512];
    /* Production native_delay, not the controller stub: an expired caller
     * must neither manufacture HSM on clean status nor abort COMRESET. */
    clear_test();CHECK(bind_test(&c,&pci)==1);struct ata_device *d=&c.devices[0];
    wait_cancel=true;
    CHECK(!d->block.read(&d->block,0,1,data) && request_cancelled);
    CHECK(!recoveries && !d->eh.failures && !d->block.quarantined);
    request_cancelled=false;
    CHECK(!d->block.flush(&d->block) && request_cancelled && flushes==1 && !recoveries);
    unsigned issued=commands;wait_cancel=false;
    d->block.identity_guard=true;
    CHECK(d->block.read(&d->block,0,1,data)==-FS_EAGAIN);
    CHECK(d->block.write(&d->block,0,1,data)==-FS_EAGAIN);
    CHECK(d->block.flush(&d->block)==-FS_EAGAIN && commands==issued && !recoveries && !thaws);
    request_cancelled=false;
    CHECK(!d->block.read(&d->block,0,1,data));
    /* A real timeout still requires EH even when the caller has expired.
     * Stop/reset/IDENTIFY/setmode complete, then the cancelled read stops
     * before retrying. It never quarantines a healthy controller. */
    clear_test();CHECK(bind_test(&c,&pci)==1);d=&c.devices[0];
    read_fail=true;fail_kind=FAIL_TIMEOUT;fail_times=1;eh_cancel=true;issued=reads;
    CHECK(d->block.read(&d->block,0,1,data)==-FS_EAGAIN && recoveries==1 && reads==issued+1);
    CHECK(!d->block.quarantined && !c.stopped);
    request_cancelled=false;eh_cancel=false;
    CHECK(!d->block.read(&d->block,0,1,data));
    check_cutoff=true;CHECK(native_delay(c.sata->owner,1000)==-FS_EIO);
    check_cutoff=false;
    /* A real owner holds the host mutex. Cancellation must return while
     * that owner still holds it, or immediately after ownership is granted,
     * without issuing a guarded IDENTIFY, data command or FLUSH. Also prove
     * ordinary contention without cancellation eventually makes progress. */
    for(unsigned op=0;op<3;op++)for(unsigned scenario=0;scenario<3;scenario++) {
        clear_test();CHECK(bind_test(&c,&pci)==1);d=&c.devices[0];
        d->block.identity_guard=true;struct kmutex *m=&c.sata->owner->mutex;
        m->owner=&other_actor;
        uint64_t start=ticks;mutex_release_at=start+(scenario==0 ? 1000 : 15);
        if(scenario<2)mutex_cancel_at=start+15;
        unsigned ids=identifies;issued=commands;
        int e=op==0 ? d->block.read(&d->block,0,1,data) :
            op==1 ? d->block.write(&d->block,0,1,data) : d->block.flush(&d->block);
        CHECK(mutex_waits==2 && !c.active && !d->block.quarantined && !c.stopped);
        if(scenario<2) {
            CHECK(e==-FS_EAGAIN && commands==issued && identifies==ids && !recoveries && !thaws);
            if(scenario==0)CHECK(m->owner==&other_actor && ticks==start+20 && ticks<mutex_release_at);
            else CHECK(!m->owner && ticks==start+15);
        } else {
            CHECK(!e && !m->owner && commands==issued+1 && !request_cancelled);
            CHECK(identifies==ids+(op!=0));
        }
        m->owner=NULL;
    }
    printf("%s fx-ahcieh native caller budgets: issued read/FLUSH completes, cancelled boundaries issue nothing, EH survives expired caller, hardware-check cutoff retained\n",
           failures==before ? "PASS" : "FAIL");
}
static void ahci_inventory_cases(void)
{
    const uint32_t attached[]={1u<<29,(1u<<2)|(1u<<7)|(1u<<10)|(1u<<15)|(1u<<22)|(1u<<29),
        1u|(1u<<2)|(1u<<7)|(1u<<10)|(1u<<15)|(1u<<22)|(1u<<29)};
    const unsigned expected[][6]={{29,0,1,2,3,4},{2,7,10,15,22,29},{0,2,7,10,15,22}};
    unsigned before=failures;
    for(unsigned test=0;test<3;test++) {
        clear_test();generic_test=true;generic_ports=30;generic_pi=(1u<<30)-1;
        struct pci_func pci={.vendor=0x15ad,.device=0x07e0,.class_code=1,.subclass=6,.prog_if=1,
            .command=7,.irq_pin=1,.irq_line=11,.bar={0,0,0,0,0,0xf0000000}};
        for(unsigned p=0;p<30;p++)if(attached[test]&(1u<<p))fs_wr32(mapped+0x128+0x80*p,0x123);
        /* DET=1 and DET=4 must not displace a present high-numbered disk. */
        if(test==0) {fs_wr32(mapped+0x128,0x121);fs_wr32(mapped+0x1a8,0x124);}
        sata_native_prepare(&pci,2);
        CHECK(sata_native_channels(&pci)==6 && stops==30 && !pins_count && !commands);
        uint32_t assigned=0;
        for(unsigned i=0;i<6;i++)assigned|=1u<<expected[test][i];
        CHECK(capacity_logs==24 && capacity_ports==(generic_pi&~assigned));
        CHECK(capacity_present==(attached[test]&~assigned));
        /* The discovery snapshot stays fixed, even if a link changes before
         * channel binding or prepare is called again. */
        memset(mapped,0,sizeof(mapped));sata_native_prepare(&pci,2);
        CHECK(stops==30 && capacity_logs==24 && sata_native_channels(&pci)==6);
        struct ata_channel c[6];uint8_t data[512]={0};
        for(unsigned i=0;i<6;i++) {
            memset(&c[i],0,sizeof(c[i]));c[i].index=2+i;
            for(unsigned u=0;u<2;u++){c[i].devices[u].channel=&c[i];c[i].devices[u].unit=u;}
            CHECK(sata_native_bind(&c[i],&pci,i)==1);
            CHECK(c[i].chipset.channel==expected[test][i] && c[i].sata==&sata_hosts->ports[expected[test][i]]);
            CHECK(c[i].devices[0].identified && c[i].devices[0].block.capacity==4096);
            CHECK(!c[i].devices[0].block.write(&c[i].devices[0].block,0,1,data));
            CHECK(!c[i].devices[0].block.flush(&c[i].devices[0].block));
        }
        struct ata_channel extra={.index=7};
        CHECK(sata_native_bind(&extra,&pci,6)==-FS_EINVAL && !extra.sata);
        CHECK(!sata_hosts->failed);
    }
    /* No free channels still produces one diagnostic per implemented port,
     * with no DMA buffers or device commands. */
    clear_test();generic_test=true;generic_ports=30;generic_pi=(1u<<30)-1;
    struct pci_func pci={.vendor=0x15ad,.device=0x07e0,.class_code=1,.subclass=6,.prog_if=1,
        .command=7,.irq_pin=1,.irq_line=11,.bar={0,0,0,0,0,0xf0000000}};
    sata_native_prepare(&pci,ATA_CHANNELS);
    CHECK(!sata_native_channels(&pci) && capacity_logs==30 && capacity_ports==generic_pi);
    CHECK(stops==30 && !commands && !pins_count && !sata_hosts->failed);
    /* A sparse PI uses only implemented ports, including port 31. */
    clear_test();generic_test=true;generic_ports=32;generic_pi=(1u<<1)|(1u<<20)|(1u<<31);
    fs_wr32(mapped+0x128+0x80*31,3);sata_native_prepare(&pci,2);
    CHECK(sata_native_channels(&pci)==3 && stops==3 && !capacity_logs);
    const unsigned sparse[]={31,1,20};struct ata_channel sparse_channels[3];
    for(unsigned i=0;i<3;i++) {
        struct ata_channel *c=&sparse_channels[i];memset(c,0,sizeof(*c));c->index=2+i;
        for(unsigned u=0;u<2;u++){c->devices[u].channel=c;c->devices[u].unit=u;}
        CHECK(sata_native_bind(c,&pci,i)==1 && c->chipset.channel==sparse[i]);
    }
    printf("%s AHCI inventory: VMware 30 ports, one/six/seven disks, stable present-first mapping, every omitted port logged, sparse PI\n",
        failures==before ? "PASS" : "FAIL");
}
static void ahci_startup_log_case(void)
{
    clear_test();generic_test=true;
    struct pci_func pci={.vendor=0x8086,.device=0x2922,.class_code=1,.subclass=6,.prog_if=1,
        .command=7,.irq_pin=1,.irq_line=11,.bar={0,0,0,0,0,0xf0000000}};
    sata_native_prepare(&pci,2);
    struct sata_native_host *n=sata_hosts;CHECK(n && !n->failed);if(!n)return;
    /* Physical port 5 has an assigned channel index distinct from its
     * controller owner. Every logged field is a distinct register value. */
    struct ata_channel c={.index=4};n->ports[5].channel=&c;
    const unsigned offsets[]={4,0,0x0c,0x398,0x3a0,0x3a8,0x3b0,0x390,0x3a4,0x3b8};
    for(unsigned i=0;i<ARRAY_SIZE(offsets);i++)fs_wr32(mapped+offsets[i],0xa0000000+i);
    ticks=2000;native_io.start_failed(n,5,"identify",-FS_EIO,37);
    const char expected[]="[ata4] transport=ahci pci=8086:2922 port=5 start_step=identify error=-5 waited_ms=37 ghc=a0000000 cap=a0000001 pi=a0000002 cmd=a0000003 tfd=a0000004 ssts=a0000005 serr=a0000006 is=a0000007 sig=a0000008 ci=a0000009";
    CHECK(startup_logs==1 && !strcmp(startup_line,expected));
    n->ports[5].channel=NULL;
    /* Failure before MMIO ownership is labelled, without unclaimed reads. */
    n->owned=false;native_io.start_failed(n,0,"host-ownership",-FS_EIO,0);
    CHECK(startup_logs==2 && strstr(startup_line,"[ata2]") && strstr(startup_line,"ghc=ffffffff") && strstr(startup_line,"ci=ffffffff"));
    native_io.start_failed(n,31,"enable-ae-after-reset",SATA_CHANGED,UINT64_MAX);
    CHECK(startup_logs==3 && strlen(startup_line)<254 && strstr(startup_line,"waited_ms=18446744073709551615") && strstr(startup_line,"ci=ffffffff"));
    clear_test();generic_test=true;master_fail=true;fs_wr16(config+4,3);
    sata_native_prepare(&pci,2);
    memset(&c,0,sizeof(c));c.index=2;
    CHECK(sata_native_bind(&c,&pci,0)==-FS_EIO && c.stopped && !commands && pins_count==2);
    CHECK(c.sata && !c.sata->port.table && startup_logs==1 && strstr(startup_line,"start_step=pci-bus-master"));
    clear_test();puts("PASS AHCI startup logger: channel/port, wait, all registers, bounded record, no unowned MMIO; refused PCI master retains pins and never starts DMA");
}
int main(void)
{
    ahci_startup_log_case();
    struct ata_channel c;struct pci_func pci;uint8_t data[32*512];
    clear_test();generic_test=true;
    pci=(struct pci_func){.vendor=0x8086,.device=0x2922,.class_code=1,.subclass=6,.prog_if=1,
        .command=7,.irq_pin=1,.irq_line=11,.bar={0,0,0,0,0,0xf0000000}};
    fs_wr32(mapped+0x128+0x80*5,3);
    fs_wr16(config+4,3); /* Firmware left PCI bus mastering disabled. */
    CHECK(sata_native_channels(&pci)==32);sata_native_prepare(&pci,2);
    CHECK(sata_native_channels(&pci)==6 && stops==6 && !commands && !pins_count);
    CHECK(!capacity_logs);
    memset(&c,0,sizeof(c));c.index=2;
    for(unsigned u=0;u<2;u++){c.devices[u].channel=&c;c.devices[u].unit=u;}
    CHECK(sata_native_bind(&c,&pci,0)==1 && c.chipset.channel==5 && c.devices[0].identified);
    CHECK(!c.devices[0].block.write(&c.devices[0].block,0,1,data) && !c.devices[0].block.flush(&c.devices[0].block));
    puts("PASS q35 AHCI native owner: PI discovery before channel assignment, all six ports stopped, physical port 5 read/write/flush");
    ahci_inventory_cases();
    clear_test();CHECK(bind_test(&c,&pci)==1);struct ata_device *d=&c.devices[0];
    CHECK(!strcmp(d->model,"  A_B=C  D"));
    CHECK(d->identified && d->raid_checked && !d->raid_member && !d->write_commands && !writes && !flushes);
    CHECK(d->block.queue==&c.requests && d->dma_enabled && d->block.capacity==4096 && blkdev_durable(&d->block));
    CHECK(!d->block.read(&d->block,0,32,data) && reads==4); /* one metadata read plus 15+15+2 */
    CHECK(!d->block.write(&d->block,0,32,data) && writes==3 && d->write_commands==3);
    CHECK(!d->block.flush(&d->block) && flushes==1 && d->write_commands==4);
    /* fx-ataerr: an HSM failure on every attempt: reset and retry, at most
     * SD_MAX_RETRIES times, then the request fails; the unit stays. */
    read_fail=true;CHECK(d->block.read(&d->block,0,1,data)==-FS_EIO && recoveries==6 && !d->block.quarantined);
    read_fail=false;CHECK(!d->block.read(&d->block,0,1,data));
    /* A write is retried too (libata ATA_QCFLAG_IO); a recovery that keeps
     * failing disables the unit (ATA_EH_DEV_TRIES) and with it the port. */
    write_fail=true;recover_fail=UINT32_MAX;
    CHECK(d->block.write(&d->block,0,1,data)==-FS_EIO && c.stopped && d->block.quarantined && recoveries==6+4);
    unsigned issued=commands;CHECK(d->block.read(&d->block,0,1,data)==-FS_EQUARANTINED && commands==issued);
    clear_test();raid_member=true;CHECK(bind_test(&c,&pci)==1 && c.devices[0].raid_member && c.devices[0].block.quarantined && !c.devices[0].block.write && !writes);
    clear_test();route=false;CHECK(bind_test(&c,&pci)<0 && !claims_count && !pins_count && !commands);
    clear_test();stop_ok=false;revoke_fail=true;CHECK(bind_test(&c,&pci)<0 && !pins_count && !commands && sata_hosts->failed);
    clear_test();pin_fail=true;CHECK(bind_test(&c,&pci)<0 && !pins_count && !commands);
    /* fx-ataerr: a FLUSH the device refused (ERR/ABRT) is reported once:
     * no retry, no reset, the unit stays (ata_eh_worth_retry, !IO). */
    clear_test();CHECK(bind_test(&c,&pci)==1);flush_fail=true;fail_kind=FAIL_ABRT;
    CHECK(c.devices[0].block.flush(&c.devices[0].block)==-FS_EIO && !c.devices[0].block.quarantined && flushes==1 && !recoveries && thaws==1);
    flush_fail=false;CHECK(!c.devices[0].block.flush(&c.devices[0].block) && flushes==2);
    /* Setup's guard issues IDENTIFY while holding the same transport owner
     * as the write. A replacement must receive no WRITE command. */
    clear_test();CHECK(bind_test(&c,&pci)==1);d=&c.devices[0];d->block.identity_guard=true;
    CHECK(!d->block.write(&d->block,0,1,data) && writes==1);
    identify_changed=1;
    CHECK(d->block.write(&d->block,1,1,data)==-FS_EIO && writes==1 && d->block.quarantined);
    puts("PASS fx-isosata native SATA: guarded write accepts original IDENTIFY, replacement receives no write");
    clear_test();CHECK(bind_test(&c,&pci)==1);d=&c.devices[0];d->block.identity_guard=true;
    CHECK(!d->block.write(&d->block,0,1,data) && !d->block.flush(&d->block) && flushes==1);
    identify_changed=1;
    CHECK(d->block.flush(&d->block)==-FS_EIO && flushes==1 && d->block.quarantined);
    puts("PASS fx-isosata native SATA: replacement between write and flush receives no FLUSH");
    sata_eh_cases();
    sata_eh_round2();
    ahci_caller_budget_cases();
    clear_test();CHECK(bind_test(&c,&pci)==1);struct sata_native_host *h=sata_hosts;
    CHECK(sata_native_registry_idle(h->claims[0],h->generations[0])==1 && unmaps==1);
    CHECK(sata_native_registry_idle(h->claims[1],h->generations[1])==1 && unmaps==1);
    clear_test();CHECK(bind_test(&c,&pci)==1);c.sata->port.gone=true;
    char copied_owner[]="ata2";CHECK(sata_interrupt(11,copied_owner) && c.devices[0].block.quarantined);
    clear_test();CHECK(bind_test(&c,&pci)==1);sata_hosts->ports[1].port.gone=true;
    CHECK(sata_interrupt(11,sata_hosts->owner) && !c.devices[0].block.quarantined); /* unbound peer source */
    clear_test();CHECK(bind_test(&c,&pci)==1);stop_ok=false;revoke_fail=true;
    CHECK(!sata_native_fence(&c) && c.stopped && c.devices[0].block.quarantined && pins_count==2 && sata_hosts->failed);
    clear_test();compat_test=true;route=false;CHECK(bind_test(&c,&pci)==1 && c.irq==14 && !c.native_irq);
    CHECK(legacy_handlers[0] && legacy_handlers[1] && sata_hosts->legacy_lines==((1u<<14)|(1u<<15)));
    c.sata->port.gone=true;legacy_handlers[0](NULL);CHECK(c.devices[0].block.quarantined);
    clear_test();compat_test=packet_test=true;route=false;CHECK(bind_test(&c,&pci)==1 && handoffs==1 && c.sata_sff && c.devices[0].atapi);
    legacy_handlers[0](NULL);CHECK(pata_irqs==1);
    c.stopped=true;
    CHECK(sata_native_power_fence(&c) && !sata_hosts->failed); /* contained, read-only optical fault */
    clear_test();printf("sata native owner/blkdev: %s (%u failures)\n",failures ? "FAIL" : "PASS",failures);return failures ? 1 : 0;
}
