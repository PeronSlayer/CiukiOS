/* Native integration with fake registry/hardware/task operations, not a device
 * qualification. SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <errno.h>
#include <stdarg.h>
#include "src/kernel/ndis/native.h"
#include "src/kernel/ndis/bus.h"
#include <ciuki/clock.h>
#define CIUKI_CPU_H
static uint32_t config_selected;
static uint8_t config[256]={0x86,0x80,0x0e,0x10};
static unsigned config_writes;static uint8_t scb_mask,scb_cause;
static uint32_t read_eflags(void) { return 0x200; }
static void outb(uint16_t p,uint8_t v)
{ if(p==0x3003) { scb_mask=v;return; }assert(p>=0xcfc && p<=0xcff);config[(config_selected&0xfc)+(p-0xcfc)]=v;config_writes++; }
static void cpu_outw(uint16_t p,uint16_t v)
{ assert(p==0xcfc);memcpy(config+(config_selected&0xfc),&v,2);config_writes++; }
static void outl(uint16_t p,uint32_t v) { assert(p==0xcf8);config_selected=v; }
static uint8_t inb(uint16_t p) { assert(p==0x3003 || p==0x3001);return p==0x3003?scb_mask:scb_cause; }
static uint16_t cpu_inw(uint16_t p)
{ assert(p==0xcfc || p==0xcfe);uint16_t value;memcpy(&value,config+(config_selected&0xfc)+(p-0xcfc),2);return value; }
static uint32_t inl(uint16_t p)
{ assert(p==0xcfc);uint32_t value;memcpy(&value,config+(config_selected&0xfc),4);return value; }
static uint32_t irq_save(void) { return 0x200; }
static void irq_restore(uint32_t f) { assert(f==0x200); }
#define P2V(p) ((void *)(uintptr_t)(p))
#define V2P(p) ((uint32_t)(uintptr_t)(p))
static struct ndis_native n,n2,t;   /* t: round 32 team host */
static struct ndis_channel_shared shared __attribute__((aligned(4096)));
static struct task task,task2;
void ndis_user_reaped(struct task *t) { t->ndis_user_host=NULL; }
static unsigned killed;static bool mask_success=true;
static unsigned orderly_kills,isa_restores,isa_releases,isa_stopped;
static bool isa_restore_fails;
int ndis_isa_restore_resources(const struct ndis_isa_identity *id,const char *owner,struct ndis_cm_assignment *a)
{ assert(id==&n.isa_id && owner==n.owner);memset(a,0,sizeof(*a));return 0; }
int ndis_isa_restore_reserve(const struct ndis_isa_identity *id,const char *owner,const struct ndis_isa_claims *c,
                           struct ndis_cm_assignment *a,struct ndis_isa_restore_guard **g)
{ assert(c==&n.isa_claims && !*g);return ndis_isa_restore_resources(id,owner,a); }
void ndis_isa_restore_quarantine(struct ndis_isa_restore_guard *g) { assert(!g); }
int ndis_isa_restore_release(struct ndis_isa_restore_guard **g,registry_idle_proof_fn proof)
{ assert(g && !*g && proof);return 0; }
int ndis_isa_restore(const struct ndis_isa_identity *id)
{ assert(id==&n.isa_id && n.host.orderly && n.host.idle_proved && !n.isa_irq_attached);isa_restores++;return isa_restore_fails?-EIO:0; }
int ndis_isa_release(struct ndis_isa_claims *c,registry_idle_proof_fn proof)
{
    assert(c==&n.isa_claims && !n.task && !n.memory.physical && !n.host.image->loaded);
    for(unsigned i=0;i<c->count;i++) assert(proof(c->handle[i],c->generation[i]));
    isa_releases++;c->count=0;return 0;
}
void ndis_isa_stopped(const struct ndis_isa_identity *id) { assert(id==&n.isa_id);isa_stopped++; }
struct task *g_current;
volatile bool g_need_resched;
static unsigned masks,fences,wakes,worker_wakes,tx_done,detached,quarantines;
static bool qualified,claim_live=true,device_pending;
static bool installed=true;
int ndis_package_admit(const char *path,const uint8_t hash[32],const struct pci_func *p,const uint8_t seal[32])
{ (void)path; (void)hash; (void)p; (void)seal; return installed; }
static uint64_t now;
uint64_t deadline_after_ms(uint32_t ms) { return now/1000u+ms; }
bool deadline_passed(uint64_t deadline) { return now/1000u>=deadline; }
volatile uint64_t g_ticks;
static struct pci_func pci={.vendor=0x8086,.device=0x100e,.irq_line=11,.irq_pin=1};
static struct resource irq={.type=RES_IRQ,.start=11,.end=12,.generation=3,.state=RS_ACTIVE};
static const char owner[]="fixture-ndis";
static char copied_owner[]="fixture-ndis";
static irq_chain_handler_t irq_handler;
static bool masker(struct ndis_native *p,bool on) { assert(p==&n || p==&n2 || p==&t);(void)on;masks++;return mask_success; }
static int source(struct ndis_native *p) { assert(p==&n || p==&n2 || p==&t);return device_pending; }
static bool stop(struct ndis_native *p) { assert(p==&n || p==&n2 || p==&t);fences++;return false; }
static const struct ndis_hardware q={.name="synthetic",
    .shared_mask=true,.config_write={[2]=1},.bar_bytes={[1]=32},.mask=masker,.cause=source,.stop=stop};
const struct ndis_hardware *ndis_hardware_resources(const struct ntimage *i,const struct pci_func *p)
{ return qualified && i && p && !i->quarantined?&q:0; }
static unsigned hardware_retired;
void ndis_hardware_retire(const struct pci_func *p,const struct ndis_hardware *h)
{ assert(p==&n.pci && h==&q && !n.task && n.host.idle_proved && irq.state==RS_RELEASED);hardware_retired++; }
static struct pci_func bridge={.vendor=0x8086,.device=0x100e,.dev=0x1e,.header_type=0x81,.revision=0x81};
static unsigned pci_functions=1;
unsigned pci_count(void) { return pci_functions; }
const struct pci_func *pci_get(unsigned i) { assert(i<pci_functions);return i?&bridge:&pci; }
bool pci_irq_routed(const struct pci_func *p) { return p==&pci || p->dev>=4; }   /* round 32: team members at dev 4, 5 */
/* Round 32 (teams): a member's own line 12, claim 5 generation 6. */
static struct resource irq12={.type=RES_IRQ,.start=12,.end=13,.generation=6,.state=RS_ACTIVE};
static bool line12_live=true;static irq_chain_handler_t irq12_handler;static unsigned resolved12,quarantines12,member_fences;
static struct resource r15_port={.type=RES_PORT,.state=RS_ACTIVE,.start=0x200,.end=0x400,.generation=51,.owner="pcmcia socket"};
bool registry_valid(int h,gen_t g) { if(h==19) return g==r15_port.generation && r15_port.state==RS_ACTIVE;return (claim_live && h==2 && g==3) || (line12_live && h==5 && g==6); }
const struct resource *registry_get(unsigned i) { if(i==19) return &r15_port;assert(i==2 || i==5);return i==2?&irq:&irq12; }
static unsigned pci_quiesces,pci_releases;
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{
    struct resource *r=h==2?&irq:&irq12;
    assert((h==2 || h==5) && r->generation==g && r->state==RS_ACTIVE && proof);
    r->state=RS_QUIESCING;assert(proof(h,g));pci_quiesces++;return 0;
}
int registry_release(int h,uint32_t g)
{
    struct resource *r=h==2?&irq:&irq12;
    assert((h==2 || h==5) && r->generation==g && r->state==RS_QUIESCING);
    r->state=RS_RELEASED;pci_releases++;return 0;
}
int registry_quarantine(int h,gen_t g)
{
    if(h==5) { assert(g==6 && fences);line12_live=false;quarantines12++;return 0; }
    assert(h==2 && g==3 && fences);claim_live=false;quarantines++;return 0;
}
int irq_chain_add(unsigned i,irq_chain_handler_t fn,const char *o)
{ assert((i==11 || i==12) && o==owner);if(i==12) irq12_handler=fn;else irq_handler=fn;return 0; }
int irq_chain_remove(unsigned i,irq_chain_handler_t fn,const char *o)
{
    if(i==12) { assert(o==owner && fn==irq12_handler);irq12_handler=0;return 0; }
    assert(i==11 && o==owner && fn==irq_handler);detached++;irq_handler=0;return 0;
}
bool irq_chain_pending(unsigned i,int h,gen_t g,uint32_t t) { assert(((i==11 && h==2 && g==3) || (i==12 && h==5 && g==6)) && t && masks);return true; }
static unsigned resolved;static bool resolved_recognized;
bool irq_chain_resolve_pending(unsigned i,int h,gen_t g,uint32_t t,bool recognized)
{
    if(i==12) { assert(h==5 && g==6 && t);resolved12++;return true; }
    assert(i==11 && h==2 && g==3 && t);resolved++;resolved_recognized=recognized;return true;
}
bool ndis_pci_disable(const struct pci_func *p,uint16_t *a,uint16_t *b)
{ assert(p==&n.pci || p==&n2.pci || p==&t.pci || p->dev>=4);if(p->dev>=4) member_fences++;*a=7;*b=0x400;return true; }
bool ndis_user_image_owned(const struct ndis_user_memory *m) { return m && !m->retained; }
bool ndis_user_mapping_owned(void *c,const struct ndis_host_map *m) { (void)c;(void)m;return true; }
int ndis_user_mapping_apply(void *c,const struct ndis_host_map *m,bool on) { (void)c;(void)m;(void)on;return 0; }
uint32_t as_lookup(const struct aspace *a,uint32_t va,uint32_t *pte)
{ assert((a==&task.as || a==&task2.as) && va>=0x300000);*pte=3;return V2P(&shared)+(va-0x300000); }
bool ledger_page_pinned(uint32_t p) { (void)p;return true; }
int ndis_user_attach(struct task *t,struct ndis_user_host *h)
{ assert(t==&task && t->state==T_BLOCKED);t->ndis_user_host=h;return 1; }
void task_start(struct task *t)
{ assert((t==&task || t==&task2) && t->ndis_user_host);if(t->state==T_BLOCKED) { wakes++;t->state=T_READY; } }
bool task_alive(const struct task *t) { return t==&task || t==&task2; }
void task_kill(struct task *t,int code)
{
    if(t==&task && n.host.orderly) { assert(!t->ndis_user_host && code==-1);orderly_kills++;t->state=T_ZOMBIE;return; }
    assert(t==&task2 && !t->ndis_user_host && code==-1 && n2.retained && fences);t->state=T_ZOMBIE;killed++;
}
uint64_t ndis_execution_now(void) { return now; }
/* fx-ndis round 32 (agent G): ndis_native_modules_load is reached (a held
 * image refused before any image loads; the release wait sleeps). */
static bool shutdown_clock;
void task_sleep_ms(uint32_t ms) { if(shutdown_clock) now+=(uint64_t)ms*1000u; }
void ntimage_user_platform(struct ntimage_platform *p,struct ndis_user_memory *m) { (void)p;(void)m;abort(); }
bool as_range_ok(const struct aspace *a,uint32_t p,uint32_t b,bool write)
{ (void)a;(void)p;(void)b;(void)write;assert(0);return false; }
int copy_user(void *d,const void *s,uint32_t b) { (void)d;(void)s;(void)b;assert(0);return -1; }
void file_clock_snapshot(struct clock_seed *s) { *s=(struct clock_seed){0}; }
void kwait_init(struct kwait *q) { memset(q,0,sizeof(*q)); }
bool kwait_wait_until(struct kwait *q,kwait_cond_fn p,void *a,uint64_t d)
{ (void)q;(void)p;(void)a;(void)d;assert(0);return false; }
void kwait_wake_irq(struct kwait *q,bool io) { (void)q;(void)io; }
int udelay(uint32_t us) { (void)us;assert(0);return -1; }
static char last_log[160];
void klog(const char *fmt,...) { assert(fmt);va_list ap;va_start(ap,fmt);vsnprintf(last_log,sizeof(last_log),fmt,ap);va_end(ap); }
/* fx-ndis round 30: the physical adapter's protocol-visible device name is
 * formatted in ndis_native_miniport_init. */
int ksnprintf(char *out,size_t capacity,const char *format,...)
{ va_list ap;va_start(ap,format);int n=vsnprintf(out,capacity,format,ap);va_end(ap);return n; }
static void worker(void *ctx) { (void)ctx;worker_wakes++; }
static void tx(void *ctx,uint32_t token,int status) { (void)ctx;assert(token && status==-1);tx_done++; }
#include "src/kernel/ndis/native.c"
/* Round 10 kernel glue fixtures: firmware windows, power cache, files, clock. */
struct ciuki_boot_info g_boot;
static unsigned firmware_maps,firmware_revokes;
bool acpi_firmware_extent(const struct ciuki_e820 *m,unsigned c,uint32_t p,uint32_t l,bool tail)
{ (void)m;(void)c;assert(tail);return l && p>=0xe0000 && l<=0x100000-p; }
bool vmm_cache_alias_ok(uint32_t p,uint32_t b,uint32_t f) { (void)p;(void)b;return !f; }
bool pmm_is_reserved(uint32_t p) { return p>=0xe0000 && p<0x100000; }
/* Round 11: expansion pool pages live at a fixed low host mapping, so the
 * fixture's identity P2V is a real address (below ASan's low shadow). */
#include <sys/mman.h>
#define POOL_HOST 0x40000000u
#define POOL_VA (0x20000000u+NDIS_NT_POOL_WINDOW_OFFSET)
static uint32_t net_resident,pool_maps,pool_revokes,pins,unpins,frees,contig_pages,view_maps,view_flags;
static bool map_fails,unpin_fails;
void ledger_snapshot(struct mm_ledger *l) { memset(l,0,sizeof(*l));l->zone[1].resident[MM_NET]=net_resident; }
uint32_t pmm_alloc_contig(uint32_t pages) { if(pages>16) return 0;contig_pages=pages;return POOL_HOST; }
void pmm_free(uint32_t p) { assert(p>=POOL_HOST && p<POOL_HOST+65536);frees++; }
int mm_pin(struct mm_pin *p) { assert(p->first_pfn==POOL_HOST/4096 && p->generation==9);p->ticket=77;pins++;return 0; }
int mm_unpin(struct mm_pin *p,uint32_t g) { assert(p->ticket==77 && g==9);unpins++;return unpin_fails?-1:0; }
int as_map_borrowed(struct aspace *a,uint32_t va,uint32_t p,uint32_t f)
{
    assert(a==&task.as && (f&PTE_U));
    if(va>=POOL_VA && va<POOL_VA+NDIS_NT_POOL_WINDOW_LIMIT) {
        assert((f&PTE_W) && p>=POOL_HOST && !(p&4095));if(map_fails && pool_maps==1) return -1;pool_maps++;return 0;
    }
    if(va>=0xb0000000u && (f&PTE_W)) { view_maps++;view_flags=f;return 0; } /* round-11 pool/BAR views */
    assert(va>=0xb0000000u && !(f&PTE_W) && p>=0xe0000);firmware_maps++;return 0;
}
int as_revoke_borrowed(struct aspace *a,uint32_t va,uint32_t p)
{
    assert(a==&task.as && p);
    if(va>=POOL_VA && va<POOL_VA+NDIS_NT_POOL_WINDOW_LIMIT) { pool_revokes++;return 0; }
    assert(va>=0xb0000000u);firmware_revokes++;return 0;
}
int ndis_package_driver_file(const struct ndp_manifest *m,const char *r,uint32_t o,void *out,uint32_t b,uint32_t *size)
{ (void)m;(void)r;(void)o;(void)out;(void)b;(void)size;return -ENOENT; }
/* Round 20: NdisWriteConfiguration's store pages (native_ndis.c). */
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner) { (void)owner;return malloc(bytes); }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner) { (void)bytes;(void)owner;free(p); }
static bool power_acpi;
void power_source_snapshot(struct power_source_snapshot *s)
{ memset(s,0,sizeof(*s));s->active=true;s->provider=power_acpi?POWER_SOURCE_ACPI:POWER_SOURCE_APM;s->status.ac=1; }
void power_source_status(struct ciuki_power_status *s)
{ memset(s,0,sizeof(*s));s->lid_open=1;s->battery_count=1;s->batteries[0].present=1;s->batteries[0].unit=2;s->batteries[0].remaining=80; }
uint32_t power_source_standby_reason(void) { return CIUKI_POWER_STANDBY_AVAILABLE; }
bool power_source_can_hibernate(void) { return false; }
bool power_source_can_off(void) { return true; }
int file_clock_now(uint32_t c,const struct process *p,struct ciuki_timespec *o)
{ (void)p;assert(c==CLOCK_REALTIME);o->tv_sec=1;o->tv_nsec=500;return 0; }
static void round10_glue(void)
{
    struct ndis_native probe={.task=&task};
    assert(!nt_firmware(&probe,0xe0000,0x20000,0xb0000000u,true) && firmware_maps==32);
    assert(nt_firmware(&probe,0x100000,0x1000,0xb0020000u,true)==-EACCES && firmware_maps==32); /* RAM */
    assert(nt_firmware(&probe,0xe0100,0x1000,0xb0020000u,true)==-EINVAL);
    assert(!nt_firmware(&probe,0xe0000,0x20000,0xb0000000u,false) && firmware_revokes==32);
    struct ndis_nt_power_facts f;assert(nt_power(&probe,&f) && f.apm && !f.acpi && f.standby && f.soft_off && f.lid && f.ac==1);
    assert(f.batteries==1 && f.battery[0].unit==2 && f.battery[0].remaining==80);
    assert(nt_time_of_day(&probe)==(1+11644473600ull)*10000000+5);
    puts("PASS native round-10 glue: firmware views (policy, read-only, revoke), power facts, time of day");
}
static void round11_glue(void)
{
    void *host=mmap((void *)(uintptr_t)POOL_HOST,65536,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    assert(host==(void *)(uintptr_t)POOL_HOST);memset(host,0xa5,65536);
    struct ndis_native probe={.task=&task};probe.memory.generation=9;
    uint32_t physical=0;struct mm_pin pin={0};
    /* The F6 promise: 1020 MM_NET pages resident leaves room for four. */
    net_resident=1020;
    assert(nt_grow(&probe,POOL_VA,5,&physical,&pin)==-ENOMEM && !pins);
    assert(!nt_grow(&probe,POOL_VA,4,&physical,&pin) && physical==POOL_HOST && pin.pages==4 && pins==1 && pool_maps==4 && contig_pages==4);
    assert(((uint8_t *)host)[0]==0 && ((uint8_t *)host)[16383]==0 && ((uint8_t *)host)[16384]==0xa5); /* zeroed run */
    assert(!nt_shrink(&probe,POOL_VA,4,physical,&pin) && pool_revokes==4 && unpins==1 && frees==4);
    /* A failed PTE install unwinds the mapped pages, the pin and the pages. */
    net_resident=0;map_fails=true;pool_maps=0;
    assert(nt_grow(&probe,POOL_VA,3,&physical,&pin)==-ENOMEM && pool_revokes==5 && unpins==2 && frees==7);
    map_fails=false;
    /* An uncertain unpin keeps the pages (never freed). */
    assert(!nt_grow(&probe,POOL_VA,2,&physical,&pin));unpin_fails=true;
    assert(nt_shrink(&probe,POOL_VA,2,physical,&pin)==-EBUSY && frees==7);unpin_fails=false;
    /* Bookkeeping storage is charged to the same promise. */
    net_resident=1024;assert(!nt_store(&probe,NULL,0,4096));
    net_resident=1000;void *table=nt_store(&probe,NULL,0,8192);assert(table);(void)nt_store(&probe,table,8192,0);
    assert(ndis_net_resident_pages()==1000);
    munmap(host,65536);
    /* Views: the adapter's own memory BAR (grant cache attributes), its pool
     * pages, firmware read-only; everything else is NONE. */
    probe.memory.grant[2]=(struct ndis_user_grant){.view={.va=0x80000000u,.physical=0xfe000000u,.bytes=0x4000,
        .kind=NDIS_HOST_BAR,.uncached=true},.admitted=true};
    assert(nt_classify(&probe,0xfe001000u,0x2000)==NDIS_NT_VIEW_BAR && nt_classify(&probe,0xfe003000u,0x2000)==NDIS_NT_VIEW_NONE);
    assert(nt_classify(&probe,0xe0000,0x1000)==NDIS_NT_VIEW_FIRMWARE && nt_classify(&probe,0x100000,0x1000)==NDIS_NT_VIEW_NONE);
    assert(!nt_install(&probe,NDIS_NT_VIEW_BAR,0xfe001000u,0x2000,0xb0100000u,true,true) && view_maps==2 &&
           (view_flags&(PTE_PCD|PTE_PWT))==(PTE_PCD|PTE_PWT));
    assert(nt_install(&probe,NDIS_NT_VIEW_BAR,0xfe003000u,0x2000,0xb0100000u,true,true)==-EACCES);
    assert(!nt_install(&probe,NDIS_NT_VIEW_POOL,0x700000,0x1000,0xb0200000u,true,true) && view_maps==3 && !(view_flags&PTE_PCD));
    assert(nt_install(&probe,NDIS_NT_VIEW_FIRMWARE,0xe0000,0x1000,0xb0300000u,true,true)==-EACCES);
    assert(nt_install(&probe,NDIS_NT_VIEW_NONE,0x100000,0x1000,0xb0300000u,false,true)==-EACCES);
    struct ntimage named={.file="yk51x86.sys"};probe.host.image=&named;
    nt_refused(&probe,0x100000,0x1000,false); /* the log line names driver and range */
    assert(!strcmp(last_log,"[ndis] physical view refused driver=yk51x86.sys range=0x00100000-0x00100fff access=read"));
    puts("PASS native round-11 glue: expansion runs within the F6 promise, zeroed, writable, unwound, uncertain unpin kept, "
         "store charged; views of own BAR (uncached) and pool, firmware read-only, others refused");
}
/* fx-ndis round 21 (lead decision 1): NdisWriteConfiguration values persist
 * as the package's sealed record; restored at the next host start. */
#include "src/kernel/ndis/config_store.h"
static struct ndis_native reboot,reboot2;
static unsigned entries_seen;
static int count_entry(void *ctx,const struct ndis_config_entry *e) { (void)ctx;(void)e;entries_seen++;return 1; }
static unsigned speed_seen;
static int check_speed(void *ctx,const struct ndis_config_entry *e)
{
    (void)ctx;entries_seen++;
    if(!strcasecmp(e->name,"speed")) { assert(e->bytes==4 && e->data[0]==7);speed_seen++; }
    return 1;
}
static int one_entry(void *ctx,unsigned i,struct ndis_config_entry *e)
{ const struct ndis_config_entry *list=ctx;if(i>=2) return 0;*e=list[i];return 1; }
static int single_entry(void *ctx,unsigned i,struct ndis_config_entry *e)
{ const struct ndis_config_entry *list=ctx;if(i>=1) return 0;*e=list[0];return 1; }
static int three_entries(void *ctx,unsigned i,struct ndis_config_entry *e)
{ const struct ndis_config_entry *list=ctx;if(i>=3) return 0;*e=list[i];return 1; }
/* fx-ndis round 24 (lead decision 1): volatile keys are cleared at boot and
 * the unnamed default value is writable, as the Windows registry does. */
static struct ndis_native boot1,boot2;
static int copy_fill(void *ctx,uint8_t *out,uint32_t bytes) { memcpy(out,ctx,bytes);return 1; }
static char seen_name[NDIS_CONFIG_NAME];static bool seen_any;
static int name_entry(void *ctx,const struct ndis_config_entry *e) { (void)ctx;snprintf(seen_name,sizeof(seen_name),"%s",e->name);seen_any=true;entries_seen++;return 1; }
static void config_volatile_default(void)
{
    const uint8_t seal[32]={4,5,6};uint8_t record[2048];size_t bytes=0;
    assert(!ndis_native_config_key(&boot1,"service/Vol",NDIS_CONFIG_KEY_TRANSIENT));
    assert(!ndis_native_config_key(&boot1,"service/",NDIS_CONFIG_KEY_EXISTS));
    assert(ndis_native_config_key(&boot1,"service/Vol",NDIS_CONFIG_KEY_MARK) && boot1.config_write_bytes);
    assert(ndis_native_config_key(&boot1,"service/vol\\Child",NDIS_CONFIG_KEY_TRANSIENT));        /* below a volatile key */
    assert(!ndis_native_config_key(&boot1,"service/Volume",NDIS_CONFIG_KEY_TRANSIENT));           /* a sibling name */
    assert(ndis_native_config_key(&boot1,"service/",NDIS_CONFIG_KEY_EXISTS) &&
           ndis_native_config_key(&boot1,"service/VOL",NDIS_CONFIG_KEY_EXISTS) &&
           !ndis_native_config_key(&boot1,"service/Vol\\Child",NDIS_CONFIG_KEY_EXISTS));
    assert(ndis_native_config_write(&boot1,"service/Vol\\Child","T",NDP_DWORD,4,copy_fill,"\1\0\0\0")==0 && !boot1.config_sequence);
    assert(ndis_native_config_write(&boot1,"service/","",NDP_STRING,2,copy_fill,"d")==0 && boot1.config_sequence==1);
    struct ndp_value_view v;unsigned values=0;while(ndis_native_config_value(&boot1,values,&v)) values++;
    assert(values==2);                                                                           /* this boot reads both */
    assert(ndis_native_config_record(&boot1,seal,record,sizeof(record),&bytes));
    entries_seen=0;seen_any=false;seen_name[0]='x';assert(ndis_config_decode(record,bytes,seal,0,name_entry,0) && entries_seen==1 && seen_any && !seen_name[0]);
    /* The next boot: the default value comes back, the volatile key and its value do not. */
    assert(ndis_native_config_restore(&boot2,seal,record,bytes) && ndis_native_config_value(&boot2,0,&v) && !v.name[0] &&
           v.type==NDP_STRING && !ndis_native_config_value(&boot2,1,&v));
    assert(!ndis_native_config_key(&boot2,"service/Vol",NDIS_CONFIG_KEY_EXISTS));
    /* Version 2 admits the empty name; a version 1 record holding one is refused whole. */
    assert(record[4]==2);record[4]=1;sha256(record,bytes-32,record+bytes-32);
    assert(!ndis_config_decode(record,bytes,seal,0,0,0));
    const struct ndis_config_entry named[2]={{"adapter/","Speed",NDP_DWORD,4,(const uint8_t *)"\x64\0\0\0"}};
    assert(ndis_config_encode(record,sizeof(record),3,seal,single_entry,(void *)named,&bytes) && record[4]==2);
    record[4]=1;sha256(record,bytes-32,record+bytes-32);
    uint32_t sequence=0;entries_seen=0;assert(ndis_config_decode(record,bytes,seal,&sequence,count_entry,0) && sequence==3 && entries_seen==1);
    puts("PASS round 24 registry: volatile keys last the boot (outside the sealed record), the default value persists (record v2, v1 read)");
}
/* fx-ndis round 28 (lead decision 5): the bus driver's own values in the bus package's record. */
static struct ndis_native bus1,bus2,bus_alone,legacy,old_host,next_host;
static char part_keys[4][NDIS_CONFIG_KEY];static unsigned part_count;
static int part_entry(void *ctx,const struct ndis_config_entry *e)
{ (void)ctx;if(part_count<4) snprintf(part_keys[part_count],NDIS_CONFIG_KEY,"%s|%s",e->key,e->name);part_count++;return 1; }
static bool has_value(struct ndis_native *h,const char *key,const char *name)
{
    struct ndp_value_view v;
    for(unsigned i=0;ndis_native_config_value(h,i,&v);i++) if(!strcmp(v.key,key) && !strcmp(v.name,name)) return true;
    return false;
}
/* fx-ndis round 32 (agent H): a team member's own driver key ("@<bus>:<dev>.<fn>/adapter/")
 * travels in the package's record beside the first adapter's values and comes back unchanged. */
static struct ndis_native team_a,team_b;
static void config_member_keys(void)
{
    const uint8_t seal[32]={12};uint8_t own[1024];size_t own_bytes=0;
    char tag[16];static const struct pci_func f={.bus=0,.dev=0x0c,.fn=1};ndis_native_member_tag(&f,tag);
    assert(!strcmp(tag,"@00:0c.1"));
    assert(!ndis_native_config_write(&team_a,"adapter/","Speed",NDP_DWORD,4,copy_fill,"d\0\0\0"));
    assert(!ndis_native_config_write(&team_a,"@00:0c.1/adapter/","Speed",NDP_DWORD,4,copy_fill,"\n\0\0\0"));
    assert(!ndis_native_config_write(&team_a,"@00:0c.1/adapter/Ndi","Mode",NDP_DWORD,4,copy_fill,"\2\0\0\0"));
    assert(team_a.config_sequence==3 && !team_a.config_bus_sequence && !team_a.config_component_sequence[0]);
    assert(ndis_native_config_record_part(&team_a,NDIS_CONFIG_PART_OWN,seal,own,sizeof(own),&own_bytes));
    part_count=0;assert(ndis_config_decode(own,own_bytes,seal,0,part_entry,0) && part_count==3);
    assert(!strcmp(part_keys[1],"@00:0c.1/adapter/|Speed") && !strcmp(part_keys[2],"@00:0c.1/adapter/Ndi|Mode"));
    assert(ndis_native_config_restore_part(&team_b,NDIS_CONFIG_PART_OWN,seal,own,own_bytes));
    assert(has_value(&team_b,"adapter/","Speed") && has_value(&team_b,"@00:0c.1/adapter/","Speed") &&
           has_value(&team_b,"@00:0c.1/adapter/Ndi","Mode") && team_b.config_sequence==3 && team_b.config_persisted==3);
    puts("PASS round 32 member driver keys persist in the package record beside the first adapter's");
}
static void config_bus_part(void)
{
    const uint8_t child_seal[32]={7},bus_seal[32]={8};uint8_t own[1024],bus[1024];size_t own_bytes=0,bus_bytes=0;
    /* The child's and the bus driver's writes count apart. */
    assert(!ndis_native_config_write(&bus1,"bus/Parameters","Mode",NDP_DWORD,4,copy_fill,"\1\0\0\0"));
    assert(!ndis_native_config_write(&bus1,"adapter/","Speed",NDP_DWORD,4,copy_fill,"d\0\0\0"));
    assert(!ndis_native_config_write(&bus1,"bus/","Start",NDP_DWORD,4,copy_fill,"\3\0\0\0"));
    assert(bus1.config_sequence==1 && bus1.config_bus_sequence==2);
    /* The child record holds the child's value; the bus record the bus driver's, keyed as its own service view. */
    assert(ndis_native_config_record_part(&bus1,NDIS_CONFIG_PART_OWN,child_seal,own,sizeof(own),&own_bytes));
    assert(ndis_native_config_record_part(&bus1,NDIS_CONFIG_PART_BUS,bus_seal,bus,sizeof(bus),&bus_bytes));
    uint32_t sequence=0;part_count=0;
    assert(ndis_config_decode(own,own_bytes,child_seal,&sequence,part_entry,0) && sequence==1 && part_count==1 && !strcmp(part_keys[0],"adapter/|Speed"));
    part_count=0;
    assert(ndis_config_decode(bus,bus_bytes,bus_seal,&sequence,part_entry,0) && sequence==2 && part_count==2 &&
           !strcmp(part_keys[0],"service/Parameters|Mode") && !strcmp(part_keys[1],"service/|Start"));
    assert(!ndis_native_config_record_part(&bus1,NDIS_CONFIG_PARTS,bus_seal,bus,sizeof(bus),&bus_bytes));   /* round 31: parts 2.. are the components' */
    /* A reboot with the child bound: the bus record, then the child's. */
    assert(ndis_native_config_restore_part(&bus2,NDIS_CONFIG_PART_BUS,bus_seal,bus,bus_bytes) &&
           ndis_native_config_restore_part(&bus2,NDIS_CONFIG_PART_OWN,child_seal,own,own_bytes));
    assert(has_value(&bus2,"bus/Parameters","Mode") && has_value(&bus2,"bus/","Start") && has_value(&bus2,"adapter/","Speed"));
    assert(bus2.config_bus_sequence==2 && bus2.config_bus_persisted==2 && bus2.config_sequence==1 && bus2.config_persisted==1);
    assert(!ndis_native_config_restore_part(&bus2,NDIS_CONFIG_PART_BUS,child_seal,bus,bus_bytes));  /* another package's seal */
    /* The bus running alone reads the same record as its own service values. */
    assert(ndis_native_config_restore_part(&bus_alone,NDIS_CONFIG_PART_OWN,bus_seal,bus,bus_bytes) &&
           has_value(&bus_alone,"service/Parameters","Mode") && has_value(&bus_alone,"service/","Start") && bus_alone.config_sequence==2);
    /* A bus record's other entries are not the bus driver's service view below a child. */
    const struct ndis_config_entry other[2]={{"adapter/","Extra",NDP_STRING,2,(const uint8_t *)"x"}};
    uint8_t odd[512];size_t odd_bytes=0;
    assert(ndis_config_encode(odd,sizeof(odd),5,bus_seal,single_entry,(void *)other,&odd_bytes));
    assert(ndis_native_config_restore_part(&legacy,NDIS_CONFIG_PART_BUS,bus_seal,odd,odd_bytes) && !legacy.config_writes &&
           legacy.config_bus_sequence==5);
    /* A round-27 child record carrying the bus driver's values: read as they are, moved at the next store. */
    struct ndis_native *old=&old_host;
    assert(!ndis_native_config_write(old,"bus/","Legacy",NDP_DWORD,4,copy_fill,"\4\0\0\0"));
    const struct ndis_config_entry mixed[2]={{"bus/","Legacy",NDP_DWORD,4,(const uint8_t *)"\4\0\0\0"}};
    assert(ndis_config_encode(odd,sizeof(odd),3,child_seal,single_entry,(void *)mixed,&odd_bytes));
    struct ndis_native *next=&next_host;
    assert(ndis_native_config_restore_part(next,NDIS_CONFIG_PART_OWN,child_seal,odd,odd_bytes) && has_value(next,"bus/","Legacy"));
    assert(next->config_bus_sequence!=next->config_bus_persisted && next->config_sequence==3);
    assert(ndis_native_config_record_part(next,NDIS_CONFIG_PART_BUS,bus_seal,bus,sizeof(bus),&bus_bytes));
    part_count=0;assert(ndis_config_decode(bus,bus_bytes,bus_seal,0,part_entry,0) && part_count==1 && !strcmp(part_keys[0],"service/|Legacy"));
    puts("PASS round 28 bus driver values: its own record (re-keyed as its service view, its own sequence), the child's "
         "record without them, both read back after a reboot, the same record when the bus runs alone, a round-27 child "
         "record's values moved to the bus record");
}
/* fx-ndis round 31 (lead decision 5): each component protocol's written values in its own record. */
static struct ndis_native comp1,comp2,comp_old,comp_plain;
static void config_component_part(void)
{
    const uint8_t own_seal[32]={9},p0_seal[32]={10},p1_seal[32]={11};uint8_t own[1024],p0[1024],p1[1024];
    size_t own_bytes=0,p0_bytes=0,p1_bytes=0;
    assert(!ndis_native_config_write(&comp1,"#0/binding/{AAAA}","UpperBindings",NDP_STRING,13,copy_fill,"\\Device\\{V1}"));
    assert(!ndis_native_config_write(&comp1,"#1/service/","Mode",NDP_DWORD,4,copy_fill,"\2\0\0\0"));
    assert(!ndis_native_config_write(&comp1,"#0/instance/{V1}","VlanID",NDP_DWORD,4,copy_fill,"\5\0\0\0"));
    assert(!ndis_native_config_write(&comp1,"adapter/","Speed",NDP_DWORD,4,copy_fill,"d\0\0\0"));
    assert(comp1.config_sequence==1 && comp1.config_component_sequence[0]==2 && comp1.config_component_sequence[1]==1);
    assert(ndis_native_config_part_sequence(&comp1,NDIS_CONFIG_PART_COMPONENT(0),false)==2);
    assert(ndis_native_config_record_part(&comp1,NDIS_CONFIG_PART_OWN,own_seal,own,sizeof(own),&own_bytes));
    assert(ndis_native_config_record_part(&comp1,NDIS_CONFIG_PART_COMPONENT(0),p0_seal,p0,sizeof(p0),&p0_bytes));
    assert(ndis_native_config_record_part(&comp1,NDIS_CONFIG_PART_COMPONENT(1),p1_seal,p1,sizeof(p1),&p1_bytes));
    assert(!ndis_native_config_record_part(&comp1,NDIS_CONFIG_PARTS,p1_seal,p1,sizeof(p1),&p1_bytes));
    uint32_t sequence=0;part_count=0;
    assert(ndis_config_decode(own,own_bytes,own_seal,&sequence,part_entry,0) && part_count==1 && !strcmp(part_keys[0],"adapter/|Speed"));
    part_count=0;assert(ndis_config_decode(p0,p0_bytes,p0_seal,&sequence,part_entry,0) && sequence==2 && part_count==2);
    assert(!strcmp(part_keys[0],"binding/{AAAA}|UpperBindings") && !strcmp(part_keys[1],"instance/{V1}|VlanID"));
    part_count=0;assert(ndis_config_decode(p1,p1_bytes,p1_seal,&sequence,part_entry,0) && part_count==1 && !strcmp(part_keys[0],"service/|Mode"));
    /* After a reboot, each protocol's record restores its values under its component. */
    assert(ndis_native_config_restore_part(&comp2,NDIS_CONFIG_PART_COMPONENT(0),p0_seal,p0,p0_bytes) &&
           ndis_native_config_restore_part(&comp2,NDIS_CONFIG_PART_COMPONENT(1),p1_seal,p1,p1_bytes) &&
           ndis_native_config_restore_part(&comp2,NDIS_CONFIG_PART_OWN,own_seal,own,own_bytes));
    assert(has_value(&comp2,"#0/binding/{AAAA}","UpperBindings") && has_value(&comp2,"#0/instance/{V1}","VlanID") &&
           has_value(&comp2,"#1/service/","Mode") && has_value(&comp2,"adapter/","Speed"));
    assert(comp2.config_component_sequence[0]==2 && comp2.config_component_persisted[0]==2 && comp2.config_component_sequence[1]==1);
    /* The protocols' records: another seal refused; another view's entries are not the protocol's. */
    assert(!ndis_native_config_restore_part(&comp2,NDIS_CONFIG_PART_COMPONENT(0),p1_seal,p0,p0_bytes));
    const struct ndis_config_entry stray[1]={{"adapter/","Stray",NDP_DWORD,4,(const uint8_t *)"\1\0\0\0"}};
    uint8_t odd[512];size_t odd_bytes=0;
    assert(ndis_config_encode(odd,sizeof(odd),4,p1_seal,single_entry,(void *)stray,&odd_bytes));
    assert(ndis_native_config_restore_part(&comp_plain,NDIS_CONFIG_PART_COMPONENT(1),p1_seal,odd,odd_bytes) && !comp_plain.config_writes);
    /* A round-30 adapter record with a separate protocol's values ("protsvc/", "binding/"): moved to component 0. */
    static struct ndp_manifest separate;comp_old.ndis.component_count=1;comp_old.ndis.component[0].protocol=&separate;
    const struct ndis_config_entry legacy[3]={{"protsvc/Parameters","Team",NDP_DWORD,4,(const uint8_t *)"\1\0\0\0"},
                                               {"binding/{AAAA}","UpperBindings",NDP_STRING,13,(const uint8_t *)"\\Device\\{V9}"},
                                               {"adapter/","Speed",NDP_DWORD,4,(const uint8_t *)"d\0\0\0"}};
    assert(ndis_config_encode(odd,sizeof(odd),6,own_seal,three_entries,(void *)legacy,&odd_bytes));
    assert(ndis_native_config_restore_part(&comp_old,NDIS_CONFIG_PART_OWN,own_seal,odd,odd_bytes));
    assert(has_value(&comp_old,"#0/service/Parameters","Team") && has_value(&comp_old,"#0/binding/{AAAA}","UpperBindings") &&
           has_value(&comp_old,"adapter/","Speed") && !has_value(&comp_old,"protsvc/Parameters","Team"));
    assert(comp_old.config_sequence!=comp_old.config_persisted && comp_old.config_component_sequence[0]!=comp_old.config_component_persisted[0]);
    assert(ndis_native_config_record_part(&comp_old,NDIS_CONFIG_PART_OWN,own_seal,own,sizeof(own),&own_bytes));
    part_count=0;assert(ndis_config_decode(own,own_bytes,own_seal,0,part_entry,0) && part_count==1 && !strcmp(part_keys[0],"adapter/|Speed"));
    assert(ndis_native_config_record_part(&comp_old,NDIS_CONFIG_PART_COMPONENT(0),p0_seal,p0,sizeof(p0),&p0_bytes));
    part_count=0;assert(ndis_config_decode(p0,p0_bytes,p0_seal,0,part_entry,0) && part_count==2 &&
                        !strcmp(part_keys[0],"service/Parameters|Team") && !strcmp(part_keys[1],"binding/{AAAA}|UpperBindings"));
    /* Without a separate protocol package (a protocol in the adapter's own package) "binding/" stays the adapter's. */
    struct ndis_native *plain=&comp_plain;
    assert(ndis_native_config_restore_part(plain,NDIS_CONFIG_PART_OWN,own_seal,odd,odd_bytes));
    assert(has_value(plain,"binding/{AAAA}","UpperBindings") && has_value(plain,"#0/service/Parameters","Team"));
    puts("PASS round 31 component values: each protocol's \"#<c>/\" values in its own record (its own views, its own sequence), "
         "restored after a reboot, stray views ignored, a round-30 adapter record's protocol values moved to the protocol's record");
}
static void config_persistence(void)
{
    const uint8_t seal[32]={1,2,3},other[32]={9};
    const struct ndis_config_entry written[3]={{"adapter/","NetworkAddress",NDP_STRING,13,(const uint8_t *)"00a0c9112233"},
        {"adapter/","Speed",NDP_DWORD,4,(const uint8_t *)"\x64\0\0\0"},{"adapter/Sub","Blob",NDP_BINARY,5,(const uint8_t *)"\1\0\2\0\3"}};
    uint8_t record[4096];size_t bytes=0;uint32_t before=4;
    assert(ndis_config_encode(record,sizeof(record),before,seal,three_entries,(void *)written,&bytes) && bytes>NDIS_CONFIG_HEADER+32);
    assert(!ndis_config_encode(record,NDIS_CONFIG_HEADER+40,before,seal,three_entries,(void *)written,&bytes));   /* too small */
    assert(ndis_config_encode(record,sizeof(record),before,seal,three_entries,(void *)written,&bytes));
    uint32_t sequence=0;entries_seen=0;
    assert(ndis_config_decode(record,bytes,seal,&sequence,count_entry,0) && sequence==before && entries_seen==3);
    /* A simulated reboot: a fresh host reads the record back, in order, with its sequence. */
    assert(ndis_native_config_restore(&reboot,seal,record,bytes) && reboot.config_sequence==sequence && reboot.config_persisted==sequence);
    uint8_t again[4096];size_t again_bytes=0;
    assert(ndis_native_config_record(&reboot,seal,again,sizeof(again),&again_bytes) && again_bytes==bytes && !memcmp(again,record,bytes));
    /* Refusals change nothing: another package's seal, any flipped byte, truncation, trailing bytes. */
    assert(!ndis_native_config_restore(&reboot2,other,record,bytes) && !reboot2.config_writes);
    for(size_t i=0;i<bytes;i++) { record[i]^=0x40;assert(!ndis_native_config_restore(&reboot2,seal,record,bytes));record[i]^=0x40; }
    for(size_t cut=0;cut<bytes;cut++) assert(!ndis_native_config_restore(&reboot2,seal,record,cut));
    assert(!ndis_native_config_restore(&reboot2,seal,record,bytes+1) && !reboot2.config_writes && !reboot2.config_sequence);
    /* A value this boot already holds is kept: the restored record does not replace it. */
    const struct ndis_config_entry newer[2]={{"adapter/","SPEED",NDP_DWORD,4,(const uint8_t *)"\x07\0\0\0"},
                                             {"adapter/","Extra",NDP_STRING,2,(const uint8_t *)"x"}};
    uint8_t first[512];size_t first_bytes;
    assert(ndis_config_encode(first,sizeof(first),2,seal,one_entry,(void *)newer,&first_bytes));
    assert(ndis_native_config_restore(&reboot2,seal,first,first_bytes) && reboot2.config_sequence==2);
    assert(ndis_native_config_restore(&reboot2,seal,record,bytes) && reboot2.config_sequence==sequence);
    assert(ndis_native_config_record(&reboot2,seal,again,sizeof(again),&again_bytes));
    speed_seen=0;entries_seen=0;assert(ndis_config_decode(again,again_bytes,seal,0,check_speed,0));
    assert(speed_seen==1 && entries_seen==4);                      /* SPEED 7 kept, Extra, plus the record's other two */
    /* Encoding refuses entries Windows' registry cannot hold. */
    const struct ndis_config_entry bad[][2]={
        {{"adapter/","S",NDP_STRING,0,0}},                                          /* REG_SZ without its terminator */
        {{"adapter/","S",NDP_STRING,2,(const uint8_t *)"ab"}},                      /* unterminated string */
        {{"adapter/","S",NDP_DWORD,8,(const uint8_t *)"abcdefgh"}},                 /* DWORD of 8 bytes */
        {{0,"S",NDP_DWORD,4,(const uint8_t *)"abcd"}}};
    for(unsigned i=0;i<4;i++) assert(!ndis_config_encode(first,sizeof(first),1,seal,single_entry,(void *)bad[i],&first_bytes));
    char long_name[NDIS_CONFIG_NAME+1];memset(long_name,'n',sizeof(long_name)-1);long_name[NDIS_CONFIG_NAME]=0;
    const struct ndis_config_entry too_long[2]={{"adapter/",long_name,NDP_DWORD,4,(const uint8_t *)"abcd"}};
    assert(!ndis_config_encode(first,sizeof(first),1,seal,single_entry,(void *)too_long,&first_bytes));
    puts("PASS round 21 NdisWriteConfiguration persistence: sealed record of the written values with its sequence, "
         "restore after a simulated reboot byte-identical, seal/flip/truncation/trailing refusals change nothing, this boot's value kept, "
         "registry-invalid entries refused");
    config_volatile_default();
    config_bus_part();
    config_component_part();
    config_member_keys();
}
/* fx-ndis round 24 (lead decision 4): the PnP tree place of the function
 * (ReactOS IopGetParentIdPrefix, pcix PciQueryId). */
static void pnp_tree(void)
{
    char parent[160],instance[40];uint8_t level=0;
    struct pci_func saved=n.pci;n.pci=pci;n.pci.dev=3;
    assert(nt_pnp_instance(&n,parent,sizeof(parent),&level,instance,sizeof(instance)) &&
           !strcmp(parent,"PCI_HAL\\PNP0A03\\0") && level==2 && !strcmp(instance,"18"));       /* standard PC HAL */
    power_acpi=true;
    assert(nt_pnp_instance(&n,parent,sizeof(parent),&level,instance,sizeof(instance)) &&
           !strcmp(parent,"ACPI\\PNP0A03\\0") && level==3 && !strcmp(instance,"18"));          /* ACPI HAL */
    /* Behind the bridge 00:1e.0 (secondary bus 2): its devnode is the parent. */
    n.pci.bus=2;n.pci.dev=0;assert(!nt_pnp_instance(&n,parent,sizeof(parent),&level,instance,sizeof(instance))); /* no bridge */
    pci_functions=2;uint8_t kept=config[0x19];config[0x19]=2;
    assert(nt_pnp_instance(&n,parent,sizeof(parent),&level,instance,sizeof(instance)));
    assert(!strcmp(parent,"PCI\\VEN_8086&DEV_100E&SUBSYS_00000000&REV_81\\3&609b8881&F0") && level==4 && !strcmp(instance,"00F0"));
    assert(ndis_nt_pnp_crc32("ACPI\\PNP0A03\\0")==0x609b8881u && ndis_nt_pnp_crc32(parent)==0x2098e60cu);
    config[0x19]=kept;pci_functions=1;power_acpi=false;n.pci=saved;
    puts("PASS round 24 PnP instance ids: root PCI bus under the ACPI or standard HAL, bridge devnode parents, CRC-32 prefixes");
}
/* fx-ndis round 24 (lead decision 2): the host's routines chain on its line
 * as Windows chains interrupt objects (ReactOS KiChainedDispatch). */
static const uint32_t *unload_args(const struct ndis_host_event *);
static struct ndis_host_event chain_step(uint32_t address,enum ndis_host_kind kind,uint32_t result,uint32_t recognized,uint32_t queue)
{
    struct ndis_host_event e;assert(ndis_host_take(&n.host,0,&e) && e.kind==kind && e.address==address);
    shared.irq_result[0]=recognized;shared.irq_result[1]=queue;
    ndis_native_callback_result(&n,&e,result);assert(ndis_host_complete(&n.host,7,e.token,0));return e;
}
static void interrupt_chain(void)
{
    struct ndis_native_isr k={.isr=0x101020,.context=0x77,.object=0x5000,.service=true,.shared=true};
    unsigned attached=detached;
    struct ndis_native_isr bad=k;bad.latched=true;assert(!ndis_native_irq_connect(&n,&bad));        /* another Mode */
    bad=k;bad.shared=false;assert(!ndis_native_irq_connect(&n,&bad));                            /* not ShareVector */
    bad=k;bad.isr=0x7000;assert(!ndis_native_irq_connect(&n,&bad));                              /* outside the image */
    bad=k;bad.dpc=0x101010;assert(!ndis_native_irq_connect(&n,&bad));                            /* a KSERVICE has no DPC */
    bad=k;bad.service=false;assert(!ndis_native_irq_connect(&n,&bad));                           /* a second MiniportISR */
    assert(ndis_native_irq_connect(&n,&k) && !ndis_native_irq_connect(&n,&k) && n.irq_attached); /* the object once */
    /* Level-sensitive: MiniportISR declines, the KSERVICE routine recognises (AL); one resolution, recognised. */
    resolved=0;assert(!irq_handler(11,owner) && n.host.irq_pending);ndis_native_poll(&n);
    chain_step(0x101000,NDIS_HOST_ISR,0,0,0);assert(n.isr_callback && n.host.irq_pending && !resolved);
    struct ndis_host_event e;assert(ndis_host_take(&n.host,0,&e) && e.kind==NDIS_HOST_ISR && e.address==0x101020);
    ndis_native_callback_result(&n,&e,0xffffff01u);assert(ndis_host_complete(&n.host,7,e.token,0));
    assert(!n.host.irq_pending && resolved==1 && resolved_recognized);
    /* The first routine recognising ends the walk: its DPC runs, the KSERVICE routine is not called. */
    resolved=0;assert(!irq_handler(11,owner));ndis_native_poll(&n);
    chain_step(0x101000,NDIS_HOST_ISR,0,1,1);assert(n.dpc_callback && resolved==1 && resolved_recognized);
    chain_step(0x101010,NDIS_HOST_DPC,0,0,0);assert(!n.host.irq_pending && !n.host.count);
    /* Nobody recognises: the walk ends after the last routine, not recognised. */
    resolved=0;assert(!irq_handler(11,owner));ndis_native_poll(&n);
    chain_step(0x101000,NDIS_HOST_ISR,0,0,0);chain_step(0x101020,NDIS_HOST_ISR,0x100,0,0);  /* AL 0 */
    assert(!n.host.irq_pending && resolved==1 && !resolved_recognized);
    /* A KSERVICE routine cannot ask for a DPC; disconnection keeps the line while a routine remains. */
    assert(!ndis_native_irq_disconnect(&n,true,0x5001) && ndis_native_irq_disconnect(&n,true,0x5000));
    assert(n.irq_attached && detached==attached && irq_handler);
    /* Win9x full-MAC interrupt callbacks take one context argument. The
     * BOOLEAN result is AL, and recognition queues its one-argument DPC. */
    struct ndis_native_isr fm={.isr=0x101030,.dpc=0x101040,.context=0x99,
        .object=0x5200,.service=true,.fullmac=true,.shared=true};
    assert(ndis_native_irq_connect(&n,&fm));
    resolved=0;assert(!irq_handler(11,owner));ndis_native_poll(&n);
    chain_step(0x101000,NDIS_HOST_ISR,0,0,0);
    assert(ndis_host_take(&n.host,0,&e) && e.address==fm.isr && e.kind==NDIS_HOST_ISR);
    const uint32_t *args=unload_args(&e);assert(args[0]==1 && args[1]==fm.context);
    ndis_native_callback_result(&n,&e,0xffffff01u);assert(ndis_host_complete(&n.host,7,e.token,0));
    assert(resolved==1 && resolved_recognized && n.dpc_callback);
    assert(ndis_host_take(&n.host,0,&e) && e.address==fm.dpc && e.kind==NDIS_HOST_DPC);
    args=unload_args(&e);assert(args[0]==1 && args[1]==fm.context);
    ndis_native_callback_result(&n,&e,0);assert(ndis_host_complete(&n.host,7,e.token,0));
    assert(!n.host.irq_pending && !n.host.count && ndis_native_irq_disconnect(&n,true,fm.object));
    /* Latched: every routine runs, and the walk passes again while a pass recognised. */
    assert(ndis_native_irq_unbind(&n) && !n.irq_attached && detached==attached+1 && !irq_handler);
    struct ndis_native_isr l1={.isr=0x101020,.context=1,.object=0x5000,.service=true,.shared=true,.latched=true},l2=l1;
    l2.isr=0x101030;l2.context=2;l2.object=0x5100;
    assert(ndis_native_irq_connect(&n,&l1) && ndis_native_irq_connect(&n,&l2) && irq_handler);
    struct ndis_native_isr level={.isr=0x101000,.dpc=0x101010,.shared=true};assert(!ndis_native_irq_connect(&n,&level));
    resolved=0;assert(!irq_handler(11,owner));ndis_native_poll(&n);
    chain_step(0x101020,NDIS_HOST_ISR,1,0,0);chain_step(0x101030,NDIS_HOST_ISR,0,0,0);  /* pass 1: the first recognised */
    chain_step(0x101020,NDIS_HOST_ISR,0,0,0);assert(n.host.irq_pending);
    chain_step(0x101030,NDIS_HOST_ISR,0,0,0);                                          /* pass 2: nobody */
    assert(!n.host.irq_pending && resolved==1 && resolved_recognized);
    assert(ndis_native_irq_disconnect(&n,true,0x5000) && ndis_native_irq_disconnect(&n,true,0x5100) && !n.irq_attached);
    assert(ndis_native_irq_bind(&n,0x101000,0x101010) && n.irq_attached && irq_handler);
    puts("PASS round 24 interrupt chain: level stops at the first recognition, latched passes again, DPCs owed, sharing rule");
}
/* fx-ndis round 25: the orderly unload after MiniportHalt: the registered
 * unload handler with the DRIVER_OBJECT, then the export drivers' DllUnload
 * in MiDereferenceImports order (the driver imports A then B, A imports B),
 * each a PASSIVE lifecycle call in the host; a failure status keeps the
 * module and its imports loaded; a stop through the shutdown handler unloads
 * nothing. The hang case is the host's final stop in main(). */
static struct ndis_native_module unload_modules[2];
static const uint32_t *unload_args(const struct ndis_host_event *e)
{
    uint32_t slot=(e->argument-n.shared_address-(uint32_t)offsetof(struct ndis_channel_shared,callback))/(uint32_t)sizeof(shared.callback[0]);
    assert(slot<NDIS_RING_SLOTS);return shared.callback[slot];
}
static uint32_t unload_answer(uint32_t status,unsigned argc)
{
    struct ndis_host_event e;assert(ndis_host_take(&n.host,0,&e) && e.kind==NDIS_HOST_LIFECYCLE);
    const uint32_t *a=unload_args(&e);assert(a[0]==argc);uint32_t routine=e.address,object=argc?a[1]:0;
    ndis_native_callback_result(&n,&e,status);assert(ndis_host_complete(&n.host,7,e.token,0));
    return argc?object^routine:routine;
}
static void unload_graph(void)
{
    assert(ndis_unload_walk_init(&n.unload_walk,2) && ndis_unload_walk_import(&n.unload_walk,2,1) &&
           ndis_unload_walk_import(&n.unload_walk,2,0) && ndis_unload_walk_import(&n.unload_walk,1,0) &&
           ndis_unload_walk_import(&n.unload_walk,2,1));                    /* a repeated import counts once */
    assert(!ndis_unload_walk_import(&n.unload_walk,1,1) && !ndis_unload_walk_import(&n.unload_walk,3,0) &&
           !ndis_unload_walk_import(&n.unload_walk,0,2));                   /* self, no such image or module */
    assert(n.unload_walk.load_count[0]==2 && n.unload_walk.load_count[1]==1);
    strcpy(unload_modules[0].name,"B.SYS");strcpy(unload_modules[1].name,"A.SYS");
    n.modules[0]=&unload_modules[0];n.modules[1]=&unload_modules[1];n.module_count=2;
    n.module_unload[0]=0x101400;n.module_unload[1]=0x101300;   /* (queued routines must be the host's code) */n.unload_phase=0;
}
static void unload_sequence(void)
{
    struct ndis_miniport saved=n.miniport;
    n.miniport.state=NDIS_MP_STOPPED;n.miniport.halted=true;n.miniport.unload=0x101200;n.miniport.driver_object=0x55000;
    /* Handler, then A's DllUnload (the driver's first import reaches zero), then B's (A's import, then the driver's). */
    unload_graph();now=1000;
    assert(ndis_native_unload(&n,now)==-EAGAIN && n.host.count==1);
    assert(ndis_native_unload(&n,now)==-EAGAIN);                            /* still running */
    assert(unload_answer(0,1)==(0x55000u^0x101200u));
    assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0,0)==0x101300);
    assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0,0)==0x101400);
    assert(!ndis_native_unload(&n,now) && n.unload_walk.unloaded[0] && n.unload_walk.unloaded[1] && !n.host.count);
    assert(!ndis_native_unload(&n,now) && ndis_host_live(&n.host));        /* done stays done */
    /* A's DllUnload fails: A stays loaded with its reference on B, so B's
     * DllUnload is not called; not a fault. No handler registered. */
    unload_graph();n.miniport.unload=0;
    assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0xc0000001u,0)==0x101300);
    assert(!ndis_native_unload(&n,now) && n.unload_walk.kept[1] && !n.unload_walk.unloaded[0] && !n.unload_walk.kept[0]);
    assert(strstr(last_log,"A.SYS: DllUnload failed (c0000001)") && ndis_host_live(&n.host));
    /* B exports no DllUnload: it stays loaded (MiCallDllUnloadAndUnloadDll). */
    unload_graph();n.module_unload[0]=0;
    assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0,0)==0x101300);
    assert(!ndis_native_unload(&n,now) && n.unload_walk.unloaded[1] && n.unload_walk.kept[0] && !n.host.count);
    /* Round 26: with a bus driver, its removal follows the miniport's unload; a bus that never
     * enumerated (or failed already) has nothing to remove: done, host live. */
    {
        static struct ndis_bus_host bus;memset(&bus,0,sizeof(bus));bus.state=NDIS_BUS_HOST_FAILED;
        unload_graph();n.module_unload[0]=0;n.bus_host=&bus;
        assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0,0)==0x101300);
        assert(!ndis_native_unload(&n,now) && n.unload_phase==4 && ndis_host_live(&n.host));
        unload_graph();n.miniport.halted=false;assert(!ndis_native_unload(&n,now) && !n.host.count);  /* shutdown: the bus phase only */
        n.miniport.halted=true;n.bus_host=0;
        puts("PASS round 26 unload: the bus phase after the miniport's unload (and alone after a shutdown)");
    }
    /* fx-ndis round 31: a component driver's unload handler (its DRIVER_OBJECT) before the miniport's;
     * a component whose DriverEntry did not succeed is never unloaded. */
    unload_graph();n.miniport.unload=0x101200;n.module_unload[0]=n.module_unload[1]=0;
    n.ndis.component_count=2;n.ndis.component[0].entered=true;n.ndis.component[0].unload=0x101500;n.ndis.component[0].driver=0x56000;
    n.ndis.component[1].unload=0x101600;n.ndis.component[1].driver=0x57000;
    assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0,1)==(0x56000u^0x101500u));
    assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0,1)==(0x55000u^0x101200u));
    assert(!ndis_native_unload(&n,now) && !n.host.count && ndis_host_live(&n.host));
    memset(n.ndis.component,0,sizeof(n.ndis.component));n.ndis.component_count=0;
    puts("PASS round 31 component unload: the component's DriverUnload (NdisMRegisterUnloadHandler) with its DRIVER_OBJECT, "
         "then the miniport's, then DllUnload; none for a component whose DriverEntry failed");
    /* Stopped by the shutdown handler: no unload. Not stopped: refused. */
    unload_graph();n.miniport.halted=false;assert(!ndis_native_unload(&n,now) && !n.host.count);
    unload_graph();n.miniport.state=NDIS_MP_RUNNING;assert(ndis_native_unload(&n,now)==-EIO && ndis_host_live(&n.host));
    n.miniport=saved;
    puts("PASS round 25 unload: the unload handler with the DRIVER_OBJECT, then DllUnload in MiDereferenceImports order; "
         "a failure status or no DllUnload keeps the module and its imports; nothing at shutdown");
}
/* ---- fx-ndis round 32 (lead decision 4, hot binding) ----
 * A host-test binding engine (no host memory is touched by these paths),
 * protocol registrations entered directly, and a snapshot of the host so a
 * contained hang's stop can be undone for the next case. */
static char bind_fault_why[64];
static int b_rw(void *c,uint32_t at,void *o,uint32_t n) { (void)c;(void)at;(void)o;(void)n;return 0; }
static int b_w(void *c,uint32_t at,const void *i,uint32_t n) { (void)c;(void)at;(void)i;(void)n;return 0; }
static uint32_t b_alloc(void *c,uint32_t n) { (void)c;(void)n;return 0; }
static int b_free(void *c,uint32_t at) { (void)c;(void)at;return 1; }
static uint64_t b_now(void *c) { (void)c;return now; }
static bool b_exec(void *c,uint32_t f) { (void)c;(void)f;return true; }
static int b_enqueue(void *c,enum ndis_host_kind k,uint32_t f,unsigned n,const uint32_t *a,uint32_t *t) { (void)c;(void)k;(void)f;(void)n;(void)a;(void)t;return 0; }
static int b_result(void *c,uint32_t t,uint32_t *v) { (void)c;(void)t;(void)v;return 0; }
static void b_fault(void *c,const char *w) { (void)c;snprintf(bind_fault_why,sizeof(bind_fault_why),"%s",w); }
static uint32_t b_send(void *c,unsigned a,uint32_t p) { (void)c;(void)a;(void)p;return 0; }
static uint32_t b_request(void *c,unsigned a,bool s,uint32_t o,uint32_t b,uint32_t n,uint32_t *d,uint32_t *x)
{ (void)c;(void)a;(void)s;(void)o;(void)b;(void)n;(void)d;(void)x;return 0; }
static uint32_t b_reset(void *c,unsigned a) { (void)c;(void)a;return 0; }
static void b_returned(void *c,unsigned a,uint32_t p) { (void)c;(void)a;(void)p; }
static int b_start(void *c,unsigned i,uint32_t x,uint32_t y,uint32_t z) { (void)c;(void)i;(void)x;(void)y;(void)z;return 0; }
static int b_halt(void *c,unsigned i) { (void)c;(void)i;return 0; }
static const struct ndis_bind_ops test_bind_ops={0,b_rw,b_w,b_alloc,b_free,b_now,b_exec,b_enqueue,b_result,b_fault,0,
    b_send,b_request,b_reset,b_returned,b_start,b_halt,0x101f00,0x101f10,0x101f20,0x101f30,0x101f40};
static void r32_protocol(unsigned slot,unsigned owner,unsigned bytes,uint32_t unload)
{
    struct ndis_bind_protocol *q=&n.binding.protocol[slot];
    *q=(struct ndis_bind_protocol){.live=true,.owner=(uint8_t)owner,.chars_bytes=bytes,.im_driver=-1};
    q->chars.major=bytes>=108?5:bytes>=76?4:3;q->chars.unload=unload;snprintf(q->name,sizeof(q->name),"P%u",slot);
}
static uint32_t driver_object_unload;
static int object_read(void *c,uint32_t at,void *out,uint32_t bytes)
{ (void)c;assert(at==0x57000+0x34 && bytes==4);memcpy(out,&driver_object_unload,4);return 1; }
static struct ndis_native r32_saved;static struct ndis_channel_shared r32_shared;static irq_chain_handler_t r32_irq;
static void r32_snapshot(void) { r32_saved=n;memcpy(&r32_shared,&shared,sizeof(shared));r32_irq=irq_handler; }
static void r32_restore(void)
{
    assert(!ndis_host_live(&n.host));
    n=r32_saved;memcpy(&shared,&r32_shared,sizeof(shared));irq_handler=r32_irq;claim_live=true;
    n.host.image->quarantined=false;
    for(unsigned i=0;i<n.module_count;i++) if(n.modules[i]) n.modules[i]->memory.retained=false;
    assert(ndis_host_live(&n.host));
}
/* The P image (module 2) imports A (1), which imports B (0); the driver imports B. */
static void r32_graph(void)
{
    assert(ndis_unload_walk_init(&n.unload_walk,3) && ndis_unload_walk_import(&n.unload_walk,3,0) &&
           ndis_unload_walk_import(&n.unload_walk,2,1) && ndis_unload_walk_import(&n.unload_walk,1,0));
    static struct ndis_native_module protocol_module;memset(&protocol_module,0,sizeof(protocol_module));
    memset(unload_modules,0,sizeof(unload_modules));
    strcpy(unload_modules[0].name,"B.SYS");strcpy(unload_modules[1].name,"A.SYS");strcpy(protocol_module.name,"P.SYS");
    unload_modules[0].image.loaded=unload_modules[1].image.loaded=protocol_module.image.loaded=true;
    n.modules[0]=&unload_modules[0];n.modules[1]=&unload_modules[1];n.modules[2]=&protocol_module;n.module_count=3;
    n.module_unload[0]=0x101400;n.module_unload[1]=0x101300;n.module_unload[2]=0;n.unload_phase=0;
    memset(&n.binding,0,sizeof(n.binding));assert(ndis_bind_init(&n.binding,&test_bind_ops));
    memset(n.ndis.component,0,sizeof(n.ndis.component));n.ndis.component_count=1;
    n.ndis.component[0]=(struct ndis_component){.entered=true,.unload=0x101500,.driver=0x56000};
    for(unsigned c=0;c<NDIS_BIND_PROTOCOLS;c++) n.component_module[c]=-1;
    n.component_module[0]=2;memset(&n.hot,0,sizeof(n.hot));
}
static void round32_unload(void)
{
    struct ndis_miniport saved=n.miniport;const enum task_state state=task.state;
    /* Hot removal of component 0: ProtocolUnload, its DriverUnload, its leftover
     * registration dropped, DllUnload of what only it imported (A), both images out. */
    r32_graph();now=5000;
    r32_protocol(0,1,108,0x101700);r32_protocol(1,0,108,0x101800);r32_protocol(2,1,56,0);
    assert(ndis_native_component_remove(&n,1,now)==-EIO);                  /* no such component */
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && n.binding.protocol[0].unloading && !n.binding.protocol[1].unloading);
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && unload_answer(0,0)==0x101700);      /* ProtocolUnload, no arguments */
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && unload_answer(0,1)==(0x56000u^0x101500u));
    assert(ndis_native_unload(&n,now)==-EIO || n.miniport.state!=NDIS_MP_STOPPED);  /* (a running miniport is not unloaded) */
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && !n.binding.protocol[0].live && !n.binding.protocol[2].live);
    assert(n.binding.protocol[1].live && strstr(last_log,"left 2 registration(s)") && unload_answer(0,0)==0x101300);
    /* The images leave only between two host calls (the host task blocked). */
    task.state=T_READY;assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && n.modules[2]);
    task.state=T_BLOCKED;assert(!ndis_native_component_remove(&n,0,now) && strstr(last_log,"component 0 unloaded"));
    assert(!n.modules[2] && !n.modules[1] && n.modules[0] && n.unload_walk.load_count[0]==1 && n.component_module[0]==-1);
    assert(!n.ndis.component[0].entered && !n.ndis.component[0].driver && !n.hot.phase && !n.unload_walk.started);
    /* Then the host's own unload: its own protocol's ProtocolUnload, the miniport's handler, B's DllUnload. */
    n.miniport.state=NDIS_MP_STOPPED;n.miniport.halted=true;n.miniport.unload=0x101200;n.miniport.driver_object=0x55000;
    assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0,0)==0x101800);
    assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0,1)==(0x55000u^0x101200u));
    assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0,0)==0x101400);
    assert(!ndis_native_unload(&n,now) && n.unload_walk.unloaded[0] && !n.host.count);
    /* The orderly unload of a component: ProtocolUnload of its protocols before its
     * DriverUnload, which comes from its DRIVER_OBJECT when it registered no
     * NdisMRegisterUnloadHandler routine; an NDIS 3.0 protocol has none. */
    r32_graph();n.miniport.unload=0;n.module_unload[0]=n.module_unload[1]=0;
    n.ndis.component[0]=(struct ndis_component){.entered=true,.driver=0x57000};
    r32_protocol(0,1,76,0x101700);r32_protocol(1,1,56,0x101900);
    driver_object_unload=0x101600;n.nt.ops.read=object_read;
    assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0,0)==0x101700);
    assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0,1)==(0x57000u^0x101600u));
    assert(!ndis_native_unload(&n,now) && !n.host.count);
    /* Its bindings still going: the unload waits for them, bounded. */
    r32_graph();r32_protocol(0,1,108,0x101700);n.miniport.state=NDIS_MP_STOPPED;n.miniport.halted=true;n.miniport.unload=0;
    n.binding.open[0]=(struct ndis_bind_open){.state=NDIS_OPEN_CLOSING,.protocol=0,.adapter=0};
    assert(ndis_native_unload(&n,now)==-EAGAIN && !n.host.count && n.unload_waiting);
    n.binding.open[0]=(struct ndis_bind_open){0};
    assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0,0)==0x101700 && !n.unload_waiting);
    assert(ndis_native_unload(&n,now)==-EAGAIN && unload_answer(0,1)==(0x56000u^0x101500u) && !ndis_native_unload(&n,now));
    r32_graph();r32_protocol(0,1,108,0x101700);n.miniport.state=NDIS_MP_STOPPED;n.miniport.halted=true;
    n.binding.open[0]=(struct ndis_bind_open){.state=NDIS_OPEN_OPEN,.protocol=0,.adapter=0};
    r32_snapshot();
    assert(ndis_native_unload(&n,now)==-EAGAIN);now+=NDIS_BIND_PENDING_US+NDIS_BIND_CALL_US;
    assert(ndis_native_unload(&n,now)==-EIO && strstr(last_log,"reason=component-unbind-hang"));
    r32_restore();
    /* A removal in progress holds the driver's unload back. */
    r32_graph();n.hot.phase=1;assert(ndis_native_unload(&n,now)==-EAGAIN && !n.host.count);n.hot.phase=0;
    /* Containment, each stop undone for the next case: a ProtocolUnload that does not
     * return (hot removal and orderly unload), bindings that never go. */
    r32_graph();r32_protocol(0,1,108,0x101700);n.miniport.state=NDIS_MP_RUNNING;
    r32_snapshot();
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && ndis_native_component_remove(&n,0,now)==-EAGAIN && n.host.count==1);
    now+=NDIS_UNLOAD_BOUND_US-1;assert(ndis_native_component_remove(&n,0,now)==-EAGAIN);
    now++;assert(ndis_native_component_remove(&n,0,now)==-EIO && !ndis_host_live(&n.host) && strstr(last_log,"reason=protocol-unload-hang"));
    r32_restore();
    r32_graph();r32_protocol(0,1,108,0x101700);n.miniport.state=NDIS_MP_STOPPED;n.miniport.halted=true;
    r32_snapshot();
    assert(ndis_native_unload(&n,now)==-EAGAIN && n.host.count==1);now+=NDIS_UNLOAD_BOUND_US;
    assert(ndis_native_unload(&n,now)==-EIO && strstr(last_log,"reason=protocol-unload-hang"));
    r32_restore();
    r32_graph();r32_protocol(0,1,108,0x101700);n.miniport.state=NDIS_MP_RUNNING;
    n.binding.open[0]=(struct ndis_bind_open){.state=NDIS_OPEN_OPEN,.protocol=0,.adapter=0,.unbinding=true};
    n.binding.work[0]=(struct ndis_bind_work){.state=NDIS_BW_PENDED,.unbind=true,.protocol=0,.open=0};
    r32_snapshot();
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && !n.host.count);
    now+=NDIS_BIND_PENDING_US+NDIS_BIND_CALL_US-1;assert(ndis_native_component_remove(&n,0,now)==-EAGAIN);
    now++;assert(ndis_native_component_remove(&n,0,now)==-EIO && strstr(last_log,"reason=component-unbind-hang"));
    r32_restore();
    /* A component whose DriverEntry failed: neither ProtocolUnload nor DriverUnload
     * (what it registered goes with its code), its image's imports are released
     * (A's DllUnload) and the images go, as MmUnloadSystemImage after a failed load. */
    task.state=T_BLOCKED;r32_graph();n.ndis.component[0].entered=false;r32_protocol(0,1,108,0x101700);
    assert(ndis_native_component_remove(&n,0,now)==-EAGAIN && unload_answer(0,0)==0x101300);
    task.state=T_BLOCKED;                                                   /* the host task blocked again after the call */
    assert(!ndis_native_component_remove(&n,0,now) && !n.host.count && !n.modules[2] && !n.modules[1] && !n.binding.protocol[0].live);
    n.nt.ops.read=0;memset(&n.binding,0,sizeof(n.binding));memset(n.ndis.component,0,sizeof(n.ndis.component));n.ndis.component_count=0;
    memset(n.modules,0,sizeof(n.modules));n.module_count=0;memset(n.module_unload,0,sizeof(n.module_unload));
    memset(&n.unload_walk,0,sizeof(n.unload_walk));n.unload_phase=0;memset(&n.hot,0,sizeof(n.hot));n.miniport=saved;task.state=state;
    puts("PASS round 32 ProtocolUnload and component removal: unbinds, ProtocolUnload (NDIS 4.0+), DriverUnload (handler or "
         "DRIVER_OBJECT), leftovers dropped, DllUnload walk from its image, images unloaded; the host's own protocols "
         "before the miniport's handler; protocol-unload and unbind hangs stop the host");
}
/* fx-ndis round 25: the bus model's host operations: a driver routine as a
 * PASSIVE lifecycle call with its arguments, its result by token, liveness,
 * and the fault stop. */
static void bus_ops(void)
{
    struct ndis_bus_ops ops;ndis_native_bus_ops(&n,&ops);
    assert(ops.context==&n && ops.live(ops.context));
    uint32_t args[2]={0x55000,0x66000},token=0,status=7;
    assert(ops.call(ops.context,0x101200,2,args,&token) && token && !ops.result(ops.context,token,&status) && status==7);
    struct ndis_host_event e;assert(ndis_host_take(&n.host,0,&e) && e.kind==NDIS_HOST_LIFECYCLE && e.address==0x101200 && e.token==token);
    const uint32_t *a=unload_args(&e);assert(a[0]==2 && a[1]==0x55000 && a[2]==0x66000);
    ndis_native_callback_result(&n,&e,0xc0000182u);assert(ndis_host_complete(&n.host,7,e.token,0));
    assert(ops.result(ops.context,token,&status) && status==0xc0000182u && !ops.result(ops.context,token,&status));
    assert(!ops.call(ops.context,0x7000,0,0,&token));                                 /* not the host's code */
    puts("PASS round 25 bus operations: driver routines as PASSIVE lifecycle calls, results by token");
}
/* fx-ndis round 32 (teams, round 31 lead decision 1). */
#include "tests/host/ndis/r32_team_native.inc"
/* fx-ndis round 32 (agent G): images held by their device objects. */
#include "tests/host/ndis/r32_held_images.inc"
/* fx-ndis round 33 (lead decision 4, agent C): per-device records, member drivers' unload. */
#include "tests/host/ndis/r33c_native.inc"
/* fx-ndis round 33 (agent B): the host stop during a devnode removal in place. */
#include "tests/host/ndis/r33b_native.inc"
/* Round 34: the production ISA host, including its containment callback. */
static unsigned isa_masks,isa_unmasks,isa_mask_bits;
void pic_mask(unsigned line) { assert(line==11 || line==12);isa_masks++;isa_mask_bits|=1u<<line; }
void pic_unmask(unsigned line) { assert(line==11 || line==12);isa_unmasks++; }
static void round34_isa(const struct ntimage *base)
{
    static struct ndis_native saved; saved=n;
    struct ndis_native *saved_adapters[NDIS_HOST_MAX];
    memcpy(saved_adapters,adapters,sizeof(saved_adapters));memset(adapters,0,sizeof(adapters));
    struct ntimage image=*base;image.quarantined=false;image.entered=false;
    n=(struct ndis_native){.nonpci=true,.pci={.irq_line=11},.shared_address=0x300000,
        .wake_worker=worker,.complete_tx=tx};
    n.memory.generation=7;
    assert(!ndis_native_isa_setup(&n)); /* a polling-only tuple must never mask IRQ0 */
    n.isa=(struct ndis_cm_assignment){.count=2,.item={{.type=NDIS_CM_IRQ,.start=11,.length=1},
        {.type=NDIS_CM_IRQ,.start=12,.length=1}}};
    n.isa_claims=(struct ndis_isa_claims){.handle={2,5},.generation={3,6},.count=2};
    line12_live=true;irq12.owner=owner;
    task.state=T_BLOCKED;task.ndis_user_host=NULL;claim_live=true;irq.owner=owner;irq_handler=NULL;adapters[0]=NULL;
    assert(!ndis_native_bind(&n,&task,&image,999,2,3,owner,7,0x200000,0x290000,4096,&shared,true));
    assert(ndis_native_bind(&n,&task,&image,999,2,3,owner,7,0x200000,0x290000,4096,&shared,false));
    assert(isa_masks && n.hardware==&n.isa_hardware && ndis_host_live(&n.host));
    const struct pci_func zero_bdf={0};assert(!ndis_package_busy(&zero_bdf));
    assert(n.hardware->mask(&n,false) && n.hardware->mask(&n,true));
    assert(n.host.dirql==16 && ndis_native_irq_bind(&n,0x101000,0x101010) && n.isrs[0].latched);
    assert(isa_unmasks);
    assert(ndis_native_irq_unbind(&n));n.isa.item[0].flags=NDIS_CM_IRQ_LEVEL;
    assert(ndis_native_irq_bind(&n,0x101000,0x101010) && !n.isrs[0].latched);
    struct ndis_native_isr secondary={.isr=0x101020,.context=0x77,.object=0x5000,.service=true,.line=12,.dirql=16};
    assert(ndis_native_irq_connect(&n,&secondary) && irq12_handler && n.isa_irq_attached==0x1800);
    unsigned before12=resolved12,before11=resolved;
    assert(!irq12_handler(12,owner));ndis_native_poll(&n);
    chain_step(0x101020,NDIS_HOST_ISR,1,0,0);
    assert(!n.host.irq_pending && !n.isa_irq_pending && resolved12==before12+1 && resolved==before11);
    /* Two arrivals before the worker gets the CPU retain separate claims
     * and run only that line's routines, with its synchronization DIRQL. */
    assert(!irq_handler(11,owner) && !irq12_handler(12,owner));ndis_native_poll(&n);
    assert(n.host.dirql==16);chain_step(0x101000,NDIS_HOST_ISR,0,1,1);
    assert(n.host.dirql==16);chain_step(0x101020,NDIS_HOST_ISR,1,0,0);
    chain_step(0x101010,NDIS_HOST_DPC,0,0,0);
    assert(!n.host.irq_pending && resolved12==before12+2 && resolved==before11+1);
    assert(ndis_native_irq_disconnect(&n,true,0x5000) && !irq12_handler && n.irq_attached && n.isa_irq_attached==0x800);
    assert(ndis_native_irq_unbind(&n));n.isa.item[0].flags=0;
    assert(ndis_native_irq_bind(&n,0,0x101010));
    assert(!irq_handler(11,owner));ndis_native_poll(&n);
    assert(!n.isr_callback && n.dpc_callback && n.host.irq_deadline>5000);
    chain_step(0x101010,NDIS_HOST_DPC,0,0,0);
    assert(!n.host.irq_pending); /* exclusive RequestIsr=FALSE, exactly one DPC */
    assert(ndis_native_irq_connect(&n,&secondary)); /* containment must remove both lines */
    uint8_t bytes[4]={1,2,3,4};unsigned config_before=config_selected;
    assert(!ndis_native_pci_read(&n,0,bytes,4) && !ndis_native_pci_write(&n,0x40,bytes,4));
    assert(config_selected==config_before && bytes[0]==1 && bytes[3]==4);
    assert(ndis_native_isa_range(&n,NDIS_CM_IRQ,11,1) && !ndis_native_isa_range(&n,NDIS_CM_IRQ,13,1));
    n.isa.item[2]=(struct ndis_cm_item){.type=NDIS_CM_IO,.start=0x300,.length=32};n.isa.count=3;
    assert(ndis_native_isa_range(&n,NDIS_CM_IO,0x31f,1) && !ndis_native_isa_range(&n,NDIS_CM_IO,0x31f,2));
    assert(!ndis_native_isa_range(&n,NDIS_CM_IO,UINT32_MAX,2));n.isa.count=2;
    unsigned pci_fences=fences,mask_before=isa_masks;
    ndis_host_stop(&n.host,"isa-model-fault",14,0x101000,0);
    assert(isa_masks>mask_before && (isa_mask_bits&0x1800u)==0x1800u && fences==pci_fences && n.retained && !claim_live && !line12_live && !ndis_host_live(&n.host));
    /* A proved clean stop restores the enumerator before releasing any
     * range, reaps no active syscall, and retires its adapter-table slot. */
    image=(struct ntimage){.loaded=true,.entered=true};
    n=(struct ndis_native){.nonpci=true,.pci={.irq_line=11},.task=&task,.owner=owner,.irq_claim=2,.irq_generation=3};
    n.isa=(struct ndis_cm_assignment){.count=2,.item={{.type=NDIS_CM_IRQ,.start=11,.length=1},
        {.type=NDIS_CM_IRQ,.start=12,.length=1}}};
    n.isa_claims=(struct ndis_isa_claims){.handle={2,5},.generation={3,6},.count=2};
    n.memory.generation=7;claim_live=line12_live=true;
    n.host=(struct ndis_user_host){.state=NDIS_HOST_LIVE,.generation=7,.image=&image};
    n.host.ops=(struct ndis_host_ops){&n,owned,mapping,map,mask,cause,notify,fence,detach,retain,cancel,record};
    assert(ndis_native_isa_setup(&n));adapters[0]=&n;task.state=T_BLOCKED;task.ndis_user_host=&n.host;
    n.host.syscall_active=true;assert(ndis_native_stop(&n,"test")==-EAGAIN && !isa_restores);n.host.syscall_active=false;
    assert(!ndis_native_stop(&n,"test") && n.host.state==NDIS_HOST_STOPPED && !n.retained && !n.task);
    assert(orderly_kills==1 && isa_restores==1 && isa_releases==1 && isa_stopped==1 && !adapters[0]);
    /* A firmware restore failure is uncertain hardware: retain backing and
     * all assignment claims, rather than authorizing a clean restart. */
    image=(struct ntimage){.loaded=true,.entered=true};
    n.task=&task;n.host.state=NDIS_HOST_LIVE;n.host.generation=7;n.host.image=&image;
    n.host.orderly=false;n.host.syscall_active=false;n.host.depth=0;n.retained=n.memory.retained=false;
    n.isa_claims=(struct ndis_isa_claims){.handle={2,5},.generation={3,6},.count=2};
    task.state=T_BLOCKED;task.ndis_user_host=&n.host;claim_live=line12_live=true;adapters[0]=&n;
    isa_restore_fails=true;
    assert(ndis_native_stop(&n,"test")==-EIO && n.retained && n.host.state==NDIS_HOST_QUARANTINED);
    assert(isa_restores==2 && isa_releases==1 && isa_stopped==1 && !claim_live && !line12_live);
    isa_restore_fails=false;
    n=saved;memcpy(adapters,saved_adapters,sizeof(saved_adapters));
    puts("PASS round 34 orderly ISA retirement, syscall exclusion and restore-failure containment");
    puts("PASS round 34 ISA host: no PCI access, CM ranges, PIC mask, claim quarantine and backing retained");
}
static bool retirement_drained,retirement_revoked;
static bool retirement_cleanup_ready;
static int retirement_cleanup_error;
static unsigned retirement_cleanups,retirement_releases;
static void retirement_revoke(void *ctx,uint32_t generation)
{ assert(ctx==&retirement_drained && generation==7);retirement_revoked=true; }
static bool retirement_drain(void *ctx,uint32_t generation)
{ assert(ctx==&retirement_drained && generation==7 && retirement_revoked);return retirement_drained; }
static int retirement_cleanup(void *ctx,uint32_t generation)
{
    assert(ctx==&retirement_drained && generation==7 && retirement_revoked && n.host.idle_proved);
    assert(!n.host.depth && !n.host.syscall_active && !irq_handler && n.task && n.task->state==T_BLOCKED);
    assert(n.host.state==NDIS_HOST_FENCING && n.host.orderly);
    retirement_cleanups++;
    if(retirement_cleanup_error) return retirement_cleanup_error;
    if(retirement_cleanup_ready) retirement_drained=true;
    return retirement_cleanup_ready?0:-EAGAIN;
}
static bool retirement_release(void *ctx,uint32_t generation)
{
    assert(ctx==&retirement_drained && generation==7 && retirement_revoked && retirement_drained);
    assert(!n.task && !n.runtime_physical && !n.host.image->loaded && !n.module_count);
    retirement_releases++;return true;
}
static void round34_pci_retirement(void)
{
    struct ndis_native saved=n,*saved_adapters[NDIS_HOST_MAX];
    bool was_qualified=qualified;qualified=true;
    struct resource saved_irq=irq;
    memcpy(saved_adapters,adapters,sizeof(adapters));memset(adapters,0,sizeof(adapters));
    struct ntimage image={.loaded=true,.entered=true};
    n=(struct ndis_native){.pci=pci,.task=&task,.owner=owner,.irq_claim=2,.irq_generation=3,.hardware=&q};
    n.memory.generation=7;claim_live=true;irq.state=RS_ACTIVE;irq.owner=owner;
    const struct ndis_vxd_provider provider={.context=&retirement_drained,.generation=7,.revoke=retirement_revoke,
        .drained=retirement_drain,.cleanup=retirement_cleanup,.release=retirement_release};
    n.memory.vxd_provider=&provider;
    n.host=(struct ndis_user_host){.state=NDIS_HOST_LIVE,.generation=7,.image=&image};
    n.host.ops=(struct ndis_host_ops){&n,owned,mapping,map,mask,cause,notify,fence,detach,retain,cancel,record};
    n.miniport.state=NDIS_MP_STOPPED;n.miniport.halted=true;
    adapters[0]=&n;task.state=T_BLOCKED;task.ndis_user_host=&n.host;
    n.irq_attached=true;irq_handler=interrupt;
    unsigned q0=quarantines,r0=pci_releases,k0=orderly_kills,hw0=hardware_retired;
    n.host.syscall_active=true;
    assert(ndis_native_stop(&n,"test")==-EAGAIN && n.host.state==NDIS_HOST_LIVE && !pci_quiesces);
    n.host.syscall_active=false;n.host.depth=1;
    assert(ndis_native_stop(&n,"test")==-EAGAIN && n.host.state==NDIS_HOST_LIVE);
    n.host.depth=0;
    assert(ndis_native_stop(&n,"test")==-EAGAIN && n.host.state==NDIS_HOST_FENCING && n.host.orderly);
    assert(n.task && image.loaded && image.entered && !n.retained && !irq_handler && !pci_quiesces && retirement_revoked);
    assert(retirement_cleanups==1 && !retirement_releases && !retirement_drained);
    assert(ndis_native_stop(&n,"test")==-EAGAIN && retirement_cleanups==2 && !retirement_releases);
    retirement_cleanup_ready=true;
    assert(!ndis_native_stop(&n,"test") && n.host.state==NDIS_HOST_STOPPED && !n.retained && !n.task && !irq_handler);
    assert(!adapters[0] && quarantines==q0 && pci_quiesces==1 && pci_releases==r0+1 && orderly_kills==k0+1);
    assert(!image.loaded && !image.entered && irq.state==RS_RELEASED);
    assert(hardware_retired==hw0+1);
    assert(retirement_cleanups==4 && retirement_releases==1 && !n.memory.vxd_provider);
    assert(!ndis_native_stop(&n,"test") && pci_releases==r0+1);
    n=saved;irq=saved_irq;qualified=was_qualified;memcpy(adapters,saved_adapters,sizeof(saved_adapters));
    puts("PASS round 34 PCI orderly retirement: returned Halt/Unload, syscall/callback exclusion, detach before quiesce/release, no fault quarantine, idempotent stop");
}
static void round34_card_cleanup_failure(void)
{
    struct ndis_native saved=n,*saved_adapters[NDIS_HOST_MAX];
    const struct resource saved_irq=irq;
    const bool saved_qualified=qualified,saved_claim=claim_live;
    memcpy(saved_adapters,adapters,sizeof(adapters));
    for(unsigned retry=0;retry<2;retry++) {
        memset(adapters,0,sizeof(adapters));qualified=claim_live=true;irq.state=RS_ACTIVE;irq.owner=owner;
        struct ntimage image={.loaded=true,.entered=true};
        n=(struct ndis_native){.pci=pci,.task=&task,.owner=owner,.irq_claim=2,.irq_generation=3,.hardware=&q};
        n.memory.generation=7;
        const struct ndis_vxd_provider provider={.context=&retirement_drained,.generation=7,.revoke=retirement_revoke,
            .drained=retirement_drain,.cleanup=retirement_cleanup,.release=retirement_release};
        n.memory.vxd_provider=&provider;
        n.host=(struct ndis_user_host){.state=NDIS_HOST_LIVE,.generation=7,.image=&image};
        n.host.ops=(struct ndis_host_ops){&n,owned,mapping,map,mask,cause,notify,fence,detach,retain,cancel,record};
        n.miniport.state=NDIS_MP_STOPPED;n.miniport.halted=true;
        task.state=T_BLOCKED;task.ndis_user_host=&n.host;adapters[0]=&n;
        n.irq_attached=true;irq_handler=interrupt;
        unsigned releases=retirement_releases;
        retirement_drained=retirement_cleanup_ready=false;retirement_cleanup_error=retry?0:-EIO;
        if(retry) {
            assert(ndis_native_stop(&n,"cleanup")==-EAGAIN && n.host.state==NDIS_HOST_FENCING);
            retirement_cleanup_error=-EIO;
        }
        assert(ndis_native_stop(&n,"cleanup")==-EIO && n.retained && n.memory.retained && image.quarantined);
        assert(image.loaded && image.entered && n.task && n.memory.vxd_provider==&provider && retirement_releases==releases);
        assert(!ndis_native_discard(&n));
    }
    retirement_cleanup_error=0;n=saved;irq=saved_irq;qualified=saved_qualified;claim_live=saved_claim;
    memcpy(adapters,saved_adapters,sizeof(saved_adapters));
    puts("PASS native socket cleanup error: initial and retried controller failure contain the host and retain backing/provider leases");
}
static uint32_t register_stack[3];
static int register_stack_write(void *ctx,uint32_t at,const void *data,uint32_t bytes)
{
    assert(ctx==&n && at==0x290000-sizeof(register_stack) && bytes==sizeof(register_stack));
    memcpy(register_stack,data,bytes);return 1;
}
static void round34_register_transport(const struct ntimage *base)
{
    struct ndis_native saved=n;struct resource saved_irq=irq;bool was_qualified=qualified;
    qualified=true;claim_live=true;irq.state=RS_ACTIVE;irq.owner=owner;
    struct ntimage image=*base;image.quarantined=false;
    n=(struct ndis_native){.pci=pci,.task=&task,.owner=owner,.irq_claim=2,.irq_generation=3,.hardware=&q};
    n.memory.generation=7;n.shared_address=0x300000;n.channel.shared=&shared;
    n.host=(struct ndis_user_host){.state=NDIS_HOST_LIVE,.generation=7,.image=&image,.native=&n,
        .dispatcher=0x200000,.dispatcher_return=0x200020,.stack_bytes=4096,.dispatch_stack={0x290000}};
    n.host.ops=(struct ndis_host_ops){&n,owned,mapping,map,mask,cause,notify,fence,detach,retain,cancel,record};
    n.host.nt=&n.nt;n.nt.host=&n.host;n.nt.ops.context=&n;n.nt.ops.write=register_stack_write;
    struct ndis_register_callback regs={.eax=0x40,.ecx=2,.edx=3,.edi=0x5678,.esi=0x12345000};
    uint32_t token=0;assert(ndis_native_enqueue_registers(&n,0x101100,&regs,0,&token));
    struct trap_frame tf={.cs=0x1b,.user_ss=0x23,.eip=0x200000,.user_esp=0x280000,.eflags=0x202};
    struct trap_frame before=tf;
    assert(ndis_host_deliver(&n.host,&tf,0) && tf.eip==0x101100 && tf.user_esp==0x290000-12);
    assert(tf.eax==0x40 && tf.ecx==2 && tf.edx==3 && tf.edi==0x5678 && tf.esi==0x12345000 && !tf.ebp && !tf.ebx);
    assert(register_stack[0]==0x200020 && register_stack[1]==token && register_stack[2]==7);
    struct ndis_host_event event=n.host.active[0];
    assert(ndis_host_return_event(&n.host,&tf,7,token,1) && !memcmp(&tf,&before,sizeof(tf)));
    ndis_native_callback_result(&n,&event,0x1f);uint32_t status=0;
    assert(ndis_native_take_result(&n,7,token,&status) && status==0x1f && !n.register_callback[0]);
    assert(!ndis_native_take_result(&n,7,token,&status));
    /* Reused callback slots return to the ordinary stdcall dispatcher. */
    assert(ndis_native_enqueue(&n,NDIS_HOST_LIFECYCLE,0x101100,0,NULL,1,&token));
    assert(ndis_host_deliver(&n.host,&tf,1) && tf.eip==0x200000 && tf.user_esp==0x290000);
    n=saved;irq=saved_irq;qualified=was_qualified;
    puts("PASS round 34 register callback transport: exact Win9x registers, checked RET/token/generation stack, continuation restore and one result, ordinary slot reuse");
}
static void round34_configuration_retirement(void)
{
    static struct ndis_native retired;
    assert(!ndis_native_config_write(&retired,"adapter/","Mode",NDP_DWORD,4,copy_fill,"\1\0\0\0"));
    assert(ndis_native_config_key(&retired,"service/Volatile",NDIS_CONFIG_KEY_MARK));
    assert(retired.config_writes && retired.config_volatile && retired.config_write_bytes);
    assert(!ndis_native_config_forget(&retired) && retired.config_writes);
    retired.host.state=NDIS_HOST_STOPPED;retired.task=&task;
    assert(!ndis_native_config_forget(&retired));retired.task=NULL;retired.retained=true;
    assert(!ndis_native_config_forget(&retired));retired.retained=false;
    assert(ndis_native_config_forget(&retired) && !retired.config_writes && !retired.config_volatile &&
        !retired.config_write_bytes && !retired.config_sequence && !retired.config_persisted);
    assert(ndis_native_config_forget(&retired));
    retired.member_count=1;retired.member[0].pci=(struct pci_func){.bus=2,.dev=9};
    char tag[16],key[96],volatile_key[96];ndis_native_member_tag(&retired.member[0].pci,tag);
    snprintf(key,sizeof(key),"%s/adapter/",tag);snprintf(volatile_key,sizeof(volatile_key),"%s/service/Volatile",tag);
    assert(!ndis_native_config_write(&retired,"adapter/","Mode",NDP_DWORD,4,copy_fill,"\1\0\0\0"));
    assert(ndis_native_config_key(&retired,"service/Volatile",NDIS_CONFIG_KEY_MARK));
    const uint32_t own_bytes=retired.config_write_bytes;
    assert(!ndis_native_config_write(&retired,key,"Mode",NDP_DWORD,4,copy_fill,"\2\0\0\0"));
    assert(ndis_native_config_key(&retired,volatile_key,NDIS_CONFIG_KEY_MARK));
    assert(retired.config_member_sequence[0]!=retired.config_member_persisted[0]);
    static struct ndis_native peer;
    peer.pci=retired.member[0].pci;
    assert(!ndis_native_config_write(&peer,"adapter/","Mode",NDP_DWORD,4,copy_fill,"\1\0\0\0"));
    peer.config_persisted=peer.config_sequence;
    assert(!ndis_native_config_member_split(&retired,0,&peer) && retired.config_write_bytes>own_bytes);
    retired.config_member_persisted[0]=retired.config_member_sequence[0];retired.host.state=NDIS_HOST_LIVE;
    assert(!ndis_native_config_member_split(&retired,0,&peer));retired.host.state=NDIS_HOST_STOPPED;
    peer.task=&task;assert(!ndis_native_config_member_split(&retired,0,&peer));peer.task=NULL;
    uint32_t peer_bytes=peer.config_write_bytes;peer.config_write_bytes=NDIS_CONFIG_WRITE_LIMIT;
    assert(!ndis_native_config_member_split(&retired,0,&peer));peer.config_write_bytes=peer_bytes;
    assert(ndis_native_config_member_split(&retired,0,&peer));
    struct ndp_value_view value;
    assert(retired.config_write_bytes==own_bytes && !retired.config_member_sequence[0] &&
           ndis_native_config_value(&retired,0,&value) && !strcmp(value.key,"adapter/") && value.data[0]==1 &&
           !ndis_native_config_value(&retired,1,&value));
    assert(ndis_native_config_value(&peer,0,&value) && !strcmp(value.key,"adapter/") && value.data[0]==2 &&
           !ndis_native_config_value(&peer,1,&value) && peer.config_sequence!=peer.config_persisted);
    assert(ndis_native_config_key(&peer,"service/Volatile",NDIS_CONFIG_KEY_TRANSIENT));
    assert(!ndis_native_config_key(&retired,volatile_key,NDIS_CONFIG_KEY_EXISTS));
    assert(ndis_native_config_member_split(&retired,0,&peer)); /* retry after another member was busy */
    assert(ndis_native_config_forget(&retired));peer.host.state=NDIS_HOST_STOPPED;
    assert(ndis_native_config_forget(&peer));
    puts("PASS round 34 configuration retirement: only a clean stopped host forgets values/volatile keys before a different card reuses the address");
}
static struct ndis_native shutdown_host;
static struct ndis_miniport shutdown_member,shutdown_im;
static unsigned shutdown_calls,shutdown_faults;static bool shutdown_hold;
static int shutdown_enqueue(void *ctx,enum ndis_host_kind kind,uint32_t fn,unsigned argc,const uint32_t *args,uint32_t *token)
{
    struct ndis_miniport *m=ctx;assert(kind==NDIS_HOST_LIFECYCLE && argc==1);
    assert(fn==m->shutdown && args[0]==m->shutdown_context && !m->shutdown_issued);
    *token=++shutdown_calls;return 1;
}
static int shutdown_result(void *ctx,uint32_t token,uint32_t *value)
{ (void)ctx;assert(token && token<=shutdown_calls);if(shutdown_hold)return 0;*value=0;return 1; }
static uint64_t shutdown_now(void *ctx) { (void)ctx;return now*10u; }
static bool shutdown_mask(void *ctx,bool on) { (void)ctx;assert(on);return true; }
static bool shutdown_fence(void *ctx) { (void)ctx;return false; }
static bool shutdown_owned(void *ctx,uint32_t generation) { (void)ctx;return generation==19; }
static void shutdown_detach(void *ctx,uint32_t generation) { (void)ctx;assert(generation==19); }
static void shutdown_noop(void *ctx) { (void)ctx; }
static void shutdown_record(void *ctx,const char *why,uint32_t vector,uint32_t offset)
{ (void)ctx;(void)offset;assert(!vector && !strcmp(why,"system-shutdown-timeout"));shutdown_faults++; }
static void round34_shutdown(void)
{
    struct ndis_native *saved[NDIS_HOST_MAX];memcpy(saved,adapters,sizeof(saved));memset(adapters,0,sizeof(adapters));
    memset(&shutdown_host,0,sizeof(shutdown_host));memset(&shutdown_member,0,sizeof(shutdown_member));memset(&shutdown_im,0,sizeof(shutdown_im));
    struct ntimage shutdown_image={0};shutdown_host.host.image=&shutdown_image;shutdown_host.host.state=NDIS_HOST_LIVE;shutdown_host.host.generation=19;
    shutdown_host.host.ops=(struct ndis_host_ops){.owned=shutdown_owned,.mask=shutdown_mask,.fence=shutdown_fence,.detach=shutdown_detach,
        .retain=shutdown_noop,.cancel=shutdown_noop,.record=shutdown_record};
    shutdown_host.nt.host=&shutdown_host.host;shutdown_host.nt.ops.now=shutdown_now;
    struct ndis_miniport *m[3]={&shutdown_host.miniport,&shutdown_member,&shutdown_im};
    for(unsigned i=0;i<3;i++) {
        m[i]->nt=&shutdown_host.nt;m[i]->generation=19;m[i]->state=NDIS_MP_RUNNING;
        m[i]->shutdown=0x101600+i*16u;m[i]->shutdown_context=0x100u+i;
        m[i]->ops.context=m[i];m[i]->ops.enqueue=shutdown_enqueue;m[i]->ops.result=shutdown_result;
    }
    shutdown_host.upper.member_count=1;shutdown_host.upper.member[0].miniport=&shutdown_member;
    shutdown_host.upper.instance[0]=&shutdown_im;adapters[0]=&shutdown_host;shutdown_clock=true;
    ndis_native_system_shutdown();assert(shutdown_calls==3 && !shutdown_faults && shutdown_host.system_shutdown_complete);
    for(unsigned i=0;i<3;i++) assert(m[i]->shutdown_issued && m[i]->shutdown_complete && m[i]->state==NDIS_MP_STOPPED && !m[i]->halted);
    ndis_native_system_shutdown();assert(shutdown_calls==3);
    /* A callback that never returns is fenced and quarantined within the
     * shared terminal deadline. A second notification cannot re-enter it. */
    shutdown_host.system_shutdown_issued=shutdown_host.system_shutdown_complete=false;
    m[0]->shutdown_issued=m[0]->shutdown_complete=false;m[0]->state=NDIS_MP_RUNNING;
    shutdown_hold=true;uint64_t before=now;ndis_native_system_shutdown();
    assert(shutdown_calls==4 && shutdown_faults==1 && shutdown_host.host.state==NDIS_HOST_QUARANTINED && now-before<=NDIS_UNLOAD_BOUND_US+1000u);
    ndis_native_system_shutdown();assert(shutdown_calls==4 && shutdown_faults==1);
    shutdown_hold=shutdown_clock=false;memcpy(adapters,saved,sizeof(saved));
    puts("PASS round 34 terminal shutdown: physical/member/IM callbacks once, no Halt/Unload, bounded hang quarantine");
}
/* fx-cardbus round 2: the installed-package service (wt/ndis installed.c),
 * defined after native.c's weak declarations as the kernel links it. */
static unsigned schedules, retired;
void ndis_installed_schedule(void) { schedules++; }
void ndis_installed_removed(const struct pci_func *p) { assert(p); retired++; }
/* The PC Card provider owns a socket source, never the shared PIC line. */
struct pcc_dev { uint32_t generation;bool live,detected,removing,masked; };
static bool (*r15_irq)(unsigned,void *);static void *r15_irq_context;
static unsigned r15_socket_masks,r15_socket_releases;
static unsigned r16_attribute_calls;
unsigned pcc_attribute_transfer(struct pcc_dev *d,uint32_t g,bool write,uint32_t offset,void *buffer,unsigned bytes)
{
    assert(d && d->generation==g && g==51 && offset==0x7f8 && bytes==6 && buffer);
    r16_attribute_calls++;if(!write) memset(buffer,0x5a,bytes);return bytes;
}
bool pcc_owned(struct pcc_dev *d,uint32_t g) { return d && d->generation==g && d->live && d->detected; }
int pcc_cleanup_snapshot(struct pcc_dev *d,uint32_t g,struct pcc_state *s)
{ if(!d || d->generation!=g || (!d->live && !d->removing)) return -ENODEV;memset(s,0,sizeof(*s));return 0; }
bool pcc_irq_gate(struct pcc_dev *d,uint32_t g,bool mask)
{ if(!d || d->generation!=g || (!d->live && !d->removing) || (!mask && !d->live)) return false;d->masked=mask;r15_socket_masks++;return true; }
int pcc_irq_attach(struct pcc_dev *d,bool (*fn)(unsigned,void *),void *ctx,const char *o)
{ assert(d->live && fn && ctx && o && !r15_irq);r15_irq=fn;r15_irq_context=ctx;return 0; }
void pcc_irq_detach(struct pcc_dev *d,void *ctx) { assert(d && ctx==r15_irq_context);r15_irq=NULL;r15_irq_context=NULL; }
int pcc_resource_lease(struct pcc_dev *d,uint32_t g,unsigned i,int *h,uint32_t *cg)
{ if(!d || g!=d->generation || (!d->live && !d->removing) || i) return -ENODEV;*h=19;*cg=g;return 0; }
int ndis_pccard_cleanup(struct ndis_pccard *c) { assert(c && !c->retained);c->configured=c->io=false;r15_socket_releases++;return 0; }
#include "src/kernel/ndis/pccard_native.c"
static void round34_pccard_native(const struct ntimage *base)
{
    static struct ndis_native saved;saved=n;
    struct ndis_native *saved_adapters[NDIS_HOST_MAX];memcpy(saved_adapters,adapters,sizeof(adapters));memset(adapters,0,sizeof(adapters));
    struct pcc_dev d={.generation=51,.live=true,.detected=true};struct ndis_pccard c={.device=&d,.generation=51,.present=true,.configured=true,.installed=&n};
    struct ntimage image=*base;image.entered=image.quarantined=false;
    n=(struct ndis_native){.nonpci=true,.pccard=&c,.pci={.irq_line=11},.shared_address=0x300000,.wake_worker=worker,.complete_tx=tx};
    n.memory.generation=7;n.isa=(struct ndis_cm_assignment){.count=1,.item={{.type=NDIS_CM_IRQ,.flags=NDIS_CM_IRQ_SHARE|NDIS_CM_IRQ_LEVEL,.start=11,.length=1}}};
    n.isa.item[n.isa.count++]=(struct ndis_cm_item){.type=NDIS_CM_IO,.start=0x300,.length=32};
    n.host.port_count=1;n.host.ports[0]=(struct arch_io_range){0x300,0x320};n.port_claim[0]=19;n.port_generation[0]=51;
    task.state=T_BLOCKED;task.ndis_user_host=NULL;
    unsigned pic_masks=isa_masks,pic_unmasks=isa_unmasks,quarantine_before=quarantines;
    assert(ndis_native_isa_setup(&n));
    assert(ndis_native_bind(&n,&task,&image,999,-1,0,owner,7,0x200000,0x290000,4096,&shared,false));
    assert(r15_socket_masks && d.masked && isa_masks==pic_masks && isa_unmasks==pic_unmasks);
    assert(ndis_native_irq_bind(&n,0x101000,0x101010) && r15_irq && !d.masked);
    assert(r15_irq(11,r15_irq_context) && d.masked && n.host.irq_pending && n.irq_accounted);
    assert(!r15_irq(10,r15_irq_context));
    assert(owned(&n,7));r15_port.generation++;assert(!owned(&n,7));r15_port.generation--;
    uint8_t attributes[6]={0};
    assert(!ndis_pccard_attribute(&n,false,0x7f8,attributes,6));
    g_current=&task;n.host.syscall_active=true;
    assert(ndis_pccard_attribute(&n,false,0x7f8,attributes,6)==6 && attributes[0]==0x5a);
    assert(ndis_pccard_attribute(&n,true,0x7f8,attributes,6)==6 && r16_attribute_calls==2);
    n.host.generation=8;assert(!ndis_pccard_attribute(&n,false,0x7f8,attributes,6));n.host.generation=7;
    n.host.syscall_active=false;g_current=NULL;
    assert(!ndis_pccard_claim(&n,19,50) && !ndis_pccard_claim(&n,2,3));
    d.detected=false;assert(!pcc_owned(&d,51) && owned(&n,7) && ndis_host_live(&n.host));
    unsigned socket_masks=r15_socket_masks;
    assert(n.hardware->mask(&n,false) && d.masked && r15_socket_masks==socket_masks);
    assert(!ndis_native_bind(&n,&task,&image,999,-1,0,owner,7,0x200000,0x290000,4096,&shared,false));
    assert(owned(&n,7));d.live=false;c.present=false;d.removing=true;
    assert(owned(&n,7)); /* only this insertion's bound removal */
    d.removing=false;assert(!owned(&n,7));d.removing=true;
    ndis_host_stop(&n.host,"socket-model-fault",13,0,0);
    assert(!r15_irq && isa_masks==pic_masks && isa_unmasks==pic_unmasks && quarantines==quarantine_before);
    assert(n.retained && !r15_socket_releases);
    /* Returned Halt/Unload followed by the actual native retirement path.
     * The socket, not the miniport, keeps its registry aperture. */
    image=(struct ntimage){.loaded=true,.entered=true};
    n=(struct ndis_native){.nonpci=true,.pccard=&c,.pci={.irq_line=11},.task=&task,.owner=owner,.irq_claim=-1};
    n.memory.generation=7;n.isa=(struct ndis_cm_assignment){.count=1,.item={{.type=NDIS_CM_IRQ,.start=11,.length=1}}};
    n.host=(struct ndis_user_host){.state=NDIS_HOST_LIVE,.generation=7,.image=&image};
    n.host.ops=(struct ndis_host_ops){&n,owned,mapping,map,mask,cause,notify,fence,detach,retain,cancel,record};
    n.irq_attached=true;n.isa_irq_attached=1u<<11;r15_irq=card_interrupt;r15_irq_context=&n;
    assert(ndis_native_isa_setup(&n));adapters[0]=&n;task.state=T_BLOCKED;task.ndis_user_host=&n.host;
    unsigned restores=isa_restores,releases=isa_releases,kills=orderly_kills;
    assert(!ndis_native_stop(&n,"socket-stop") && n.host.state==NDIS_HOST_STOPPED && !n.retained && !n.task && !image.loaded);
    assert(!r15_irq && !adapters[0] && r15_socket_releases==1 && orderly_kills==kills+1);
    assert(isa_restores==restores && isa_releases==releases && isa_masks==pic_masks && r15_port.state==RS_ACTIVE);
    n=saved;memcpy(adapters,saved_adapters,sizeof(adapters));task.ndis_user_host=NULL;
    puts("PASS PC Card native bind, socket IRQ gate, shared PIC preservation, exact removal interval, fault containment and orderly retirement");
}
int main(void)
{
    round10_glue();
    round11_glue();
    task.state=task2.state=T_BLOCKED;task.user=task2.user=true;
    struct ndis_flag_table sites={.sealed=true};
    struct ntimage image={.loaded=true,.platform={.user_host=true,.flag_table=&sites},.pe={.base=0x100000,
        .size=8192,.section_count=1,.sections={{.rva=4096,.span=4096,.flags=0x60000000}}}};
    assert((const char *)copied_owner!=owner);
    irq.owner=copied_owner;n.memory.generation=7;n.shared_address=0x300000;n.isr=0x101000;n.dpc=0x101010;
    n.wake_worker=worker;n.complete_tx=tx;
    assert(!ndis_native_bind(&n,&task,&image,0,2,3,owner,7,0x200000,0x290000,4096,&shared,true) && !masks);
    qualified=true; installed=false;
    assert(!ndis_native_bind(&n,&task,&image,0,2,3,owner,7,0x200000,0x290000,4096,&shared,true) && !masks);
    installed=true;irq.owner="another-owner";
    assert(!ndis_native_bind(&n,&task,&image,0,2,3,owner,7,0x200000,0x290000,4096,&shared,true));
    irq.owner=copied_owner;assert(ndis_native_bind(&n,&task,&image,0,2,3,owner,7,0x200000,0x290000,4096,&shared,true));
    config_persistence();
    pnp_tree();
    assert(n.host.state==NDIS_HOST_LIVE && n.irq_attached && irq_handler && masks);
    task.state=T_READY;assert(!ndis_native_init_hold(&n,true));
    task.state=T_BLOCKED;assert(ndis_native_init_hold(&n,true) && n.host.init_retiring);
    assert(!ndis_native_init_hold(&n,true));
    assert(ndis_native_init_hold(&n,false) && !n.host.init_retiring && task.state==T_READY);
    uint8_t bytes[8];assert(ndis_native_pci_read(&n,1,bytes,7)==7 && !memcmp(bytes,config+1,7));
    assert(ndis_native_pci_intx_mask(&n,true) && (config[5]&4));
    config[6]=8;assert(ndis_native_pci_intx_cause(&n)==1 && config[6]==8);
    assert(ndis_native_pci_intx_mask(&n,false) && !(config[5]&4) && config[6]==8);
    assert(!ndis_native_no_idle_proof(&n));config_writes=0;
    n.pci.device=0x1229;n.pci.bar[1]=0x3001;n.port_count=1;n.port_claim[0]=2;n.port_generation[0]=3;
    irq.type=RES_PORT;irq.start=0x3000;irq.end=0x3020;scb_mask=0xa0;scb_cause=0x40;
    assert(ndis_native_e100_mask(&n,true) && scb_mask==0xa1);
    assert(ndis_native_e100_cause(&n)==1 && scb_cause==0x40);
    assert(ndis_native_e100_mask(&n,false) && scb_mask==0xa0 && scb_cause==0x40);
    n.pci.device=0x100e;n.pci.bar[1]=0;n.port_count=0;irq.type=RES_IRQ;irq.start=11;irq.end=12;
    uint8_t value=0x55;assert(!ndis_native_pci_write(&n,4,&value,1) && !config_writes);
    assert(ndis_native_pci_write(&n,0x40,&value,1)==1 && config_writes==1 && config[0x40]==value);
    assert(!ndis_native_pci_write(&n,0x41,&value,1) && config_writes==1);
    uint32_t args[2]={11,22},entry_token,result;struct ndis_host_event entry;
    assert(ndis_native_enqueue(&n,NDIS_HOST_LIFECYCLE,0x101100,2,args,0,&entry_token));
    assert(ndis_host_take(&n.host,0,&entry));ndis_native_callback_result(&n,&entry,0x1234);
    assert(ndis_host_complete(&n.host,7,entry_token,0));
    assert(ndis_native_take_result(&n,7,entry_token,&result) && result==0x1234);
    assert(!ndis_native_take_result(&n,7,entry_token,&result));
    uint32_t mac_args[10]={1,2,3,4,5,6,7,8,9,10};
    assert(!ndis_native_enqueue(&n,NDIS_HOST_LIFECYCLE,0x101100,10,mac_args,0,&entry_token));
    assert(ndis_native_enqueue(&n,NDIS_HOST_LIFECYCLE,0x101100,9,mac_args,0,&entry_token));
    assert(ndis_host_take(&n.host,0,&entry));
    const uint32_t *mac_vector=unload_args(&entry);
    assert(mac_vector[0]==9 && !memcmp(mac_vector+1,mac_args,9*sizeof(uint32_t)));
    ndis_native_callback_result(&n,&entry,0);assert(ndis_host_complete(&n.host,7,entry_token,0));
    assert(ndis_native_take_result(&n,7,entry_token,&result) && !result);
    assert(!irq_handler(11,copied_owner) && n.host.irq_pending && n.irq_delivery);
    ndis_native_poll(&n);assert(n.isr_callback && n.host.count==1);
    struct ndis_host_event event;assert(ndis_host_take(&n.host,0,&event) && event.kind==NDIS_HOST_ISR);
    shared.irq_result[0]=shared.irq_result[1]=1;
    ndis_native_callback_result(&n,&event,0);assert(n.dpc_callback && n.host.count==1);
    assert(ndis_host_complete(&n.host,7,event.token,0));
    assert(ndis_host_take(&n.host,0,&event) && event.kind==NDIS_HOST_DPC);
    ndis_native_callback_result(&n,&event,0);assert(!n.host.irq_pending);
    assert(ndis_host_complete(&n.host,7,event.token,0));
    interrupt_chain();
    unload_sequence();
    round32_unload();
    round33b_unload_guard();                                              /* round 33 (agent B) */
    round32_held_images();
    bus_ops();
    round33_member_records();round33_member_driver_unload();round33_member_busy();round33_member_driver_release();   /* round 33 (agent C) */
    uint8_t frame[60]={0};uint32_t token;assert(ndis_channel_send(&n.channel,frame,60,&token)==1);
    /* Round 25: the network stack's stop of a halted adapter (netif.c) runs
     * the unload; an unload handler that never returns within 2 s stops the
     * host as a fault and the stop fails. */
    unload_graph();n.miniport.state=NDIS_MP_STOPPED;n.miniport.halted=true;n.miniport.unload=0x101200;n.miniport.driver_object=0x55000;
    struct netif ndis_if={.driver_context=&n};
    assert(net_ndis.stop(&ndis_if)==-EAGAIN && n.unload_phase);now+=NDIS_UNLOAD_BOUND_US-1;assert(net_ndis.stop(&ndis_if)==-EAGAIN);
    now++;assert(net_ndis.stop(&ndis_if)==-5 && !ndis_host_live(&n.host) && strstr(last_log,"reason=driver-unload-hang"));
    ndis_host_stop(&n.host,"synthetic",14,0x101000,0);
    assert(n.retained && n.memory.retained && detached && quarantines && fences && tx_done==1 && worker_wakes && wakes);
    assert(!ndis_host_live(&n.host) && !irq_handler && image.quarantined && !n.channel.live);
    ndis_native_poll(&n);ndis_host_stop(&n.host,"again",0,0,0);assert(tx_done==1);
    struct ntimage image2=image;image2.quarantined=false;image2.entered=false;claim_live=true;mask_success=false;
    n2.memory.generation=7;n2.shared_address=0x300000;n2.wake_worker=worker;n2.complete_tx=tx;
    unsigned before_wakes=wakes;
    assert(!ndis_native_bind(&n2,&task2,&image2,0,2,3,owner,7,0x200000,0x290000,4096,&shared,true));
    assert(n2.retained && killed==1 && wakes==before_wakes); /* no raw pre-attach wake, even for initial credits */
    assert(task2.state==T_ZOMBIE && !task2.ndis_user_host && adapters[1]==&n2);
    round32_team_hardware(&image);
    round34_isa(&image);round34_pccard_native(&image);
    round34_shutdown();
    /* Boot and hotplug use identical ID-based admission, including bus
     * packages on a function whose class is not network. */
    struct pci_func nic={.bus=1,.dev=0,.fn=0,.class_code=2,.subclass=0},
        wireless={.bus=1,.class_code=2,.subclass=0x80},modem={.bus=1,.class_code=7,.subclass=3};
    ndis_native_pci_hotplug(&nic,true);ndis_native_pci_hotplug(&wireless,true);
    ndis_native_pci_hotplug(&modem,true);ndis_native_pci_hotplug(NULL,true);
    assert(schedules==3 && !retired);
    ndis_native_pci_hotplug(&nic,false);assert(retired==1 && schedules==3);
    round34_pci_retirement();
    round34_card_cleanup_failure();
    round34_register_transport(&image);
    round34_configuration_retirement();
    puts("PASS native admission gate, registry IRQ->ISR->DPC->rearm, fence, TX cancellation and quarantine; hot-insert schedules the package scan, removal retires");fflush(stdout);return 0;
}
