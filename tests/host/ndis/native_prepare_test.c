/* fx-ndis round 25: ndis_native_prepare with export drivers, run against the
 * production address-space code (core/vmm.c's user address spaces, the
 * user staging of user_memory.c, the loader, the flag tables) over fake
 * physical RAM: the export drivers and the driver load into one host's
 * address space at their execution bases, the driver's imports bind to the
 * export drivers' exports, each image gets its own flag table, the dispatch
 * stacks are 12 KiB (lead decision 3), the unload walk's import graph and
 * DllUnload routines are recorded, and a failed load or a discard gives
 * every page, pin and task back. Authored synthetic images only.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/ndis/native.h"
#include "src/kernel/ndis/vxd_provider.h"
static bool provider_can_drain;
static unsigned provider_revoked;
static void provider_revoke(void *ctx,uint32_t generation)
{ assert(ctx==&provider_can_drain && generation==9);provider_revoked++; }
static bool provider_drained(void *ctx,uint32_t generation)
{ assert(ctx==&provider_can_drain && generation==9 && provider_revoked);return provider_can_drain; }
int ndis_isa_restore(const struct ndis_isa_identity *id) { (void)id;abort(); }
int ndis_isa_restore_resources(const struct ndis_isa_identity *id,const char *owner,struct ndis_cm_assignment *a)
{ (void)id;(void)owner;(void)a;abort(); }
int ndis_isa_restore_reserve(const struct ndis_isa_identity *id,const char *owner,const struct ndis_isa_claims *c,
                           struct ndis_cm_assignment *a,struct ndis_isa_restore_guard **g)
{ (void)id;(void)owner;(void)c;(void)a;(void)g;abort(); }
void ndis_isa_restore_quarantine(struct ndis_isa_restore_guard *g) { (void)g;abort(); }
int ndis_isa_restore_release(struct ndis_isa_restore_guard **g,registry_idle_proof_fn proof)
{ (void)g;(void)proof;abort(); }
int ndis_isa_release(struct ndis_isa_claims *c,registry_idle_proof_fn proof) { (void)c;(void)proof;abort(); }
void ndis_isa_stopped(const struct ndis_isa_identity *id) { (void)id;abort(); }
struct pcc_dev;
void pcc_irq_detach(struct pcc_dev *d,void *context) { (void)d;(void)context;abort(); }
void ndis_user_reaped(struct task *t) { (void)t;abort(); }
#include <ciuki/kernel.h>
#include <ciuki/clock.h>
#define CIUKI_CPU_H
#define KERNEL_VBASE 0xc0000000u
static uint8_t ram[8u*1024u*1024u] __attribute__((aligned(4096)));
#define P2V(p) ((void *)(ram+(p)))
#define V2P(p) ((uint32_t)((uint8_t *)(p)-ram))
static uint32_t tables_next,frame_next,frames_live,claims;
void ledger_snapshot(struct mm_ledger *out)
{ memset(out,0,sizeof(*out));out->zone[1].resident[MM_NET]=frames_live; }
static uint32_t kpd[1024],kpd_phys;
uint32_t g_user_mappings;
static uint32_t read_cr3(void) { return 0; }
static void write_cr3(uint32_t p) { (void)p; }
static void invlpg(uint32_t p) { (void)p; }
static uint32_t read_eflags(void) { return 0x200; }
static uint32_t irq_save(void) { return 0x200; }
static void irq_restore(uint32_t f) { (void)f; }
static void outb(uint16_t p,uint8_t v) { (void)p;(void)v;assert(0); }
static void cpu_outw(uint16_t p,uint16_t v) { (void)p;(void)v;assert(0); }
static void outl(uint16_t p,uint32_t v) { (void)p;(void)v;assert(0); }
static uint8_t inb(uint16_t p) { (void)p;assert(0);return 0; }
static uint16_t cpu_inw(uint16_t p) { (void)p;assert(0);return 0; }
static uint32_t inl(uint16_t p) { (void)p;assert(0);return 0; }
void kpreempt_point(void) { }
/* Page tables low, contiguous frames above them; frees are counted. */
uint32_t pmm_alloc(void) { uint32_t p=tables_next;tables_next+=4096;assert(tables_next<0x80000);return p; }
uint32_t pmm_alloc_contig(uint32_t n)
{ uint32_t p=frame_next;frame_next+=n*4096;assert(frame_next<=sizeof(ram));frames_live+=n;return p; }
void pmm_free(uint32_t p) { assert(p<sizeof(ram));if(p>=0x80000) { assert(frames_live);frames_live--; } }
/* mm_claim/mm_free (ledger.h, mm.h) reach these. */
void ledger_move(uint32_t p,uint32_t pages,enum mm_owner from,enum mm_owner to)
{
    assert((from==MM_KERNEL) != (to==MM_KERNEL) && p+pages*4096<=sizeof(ram));   /* page tables are MM_TABLE */
    if(to==MM_NET) claims+=pages; else if(from==MM_NET) { assert(claims>=pages);claims-=pages; }
}
void pmm_free_owned(uint32_t p,enum mm_owner o) { assert(o==MM_NET && p>=0x80000 && p<sizeof(ram) && frames_live);frames_live--; }
static uint32_t *table_va(uint32_t p) { assert(p<sizeof(ram));return P2V(p); }
/* Pins: a small table, every live pin found by ticket. */
static struct mm_pin pins[32];static bool pin_live[32];static unsigned next_ticket,pin_count;
int mm_pin(struct mm_pin *p)
{
    for(unsigned i=0;i<32;i++) if(!pin_live[i]) { p->ticket=++next_ticket;pins[i]=*p;pin_live[i]=true;pin_count++;return 0; }
    return -ENOSPC;
}
bool mm_pin_valid(const struct mm_pin *p,uint32_t gen)
{
    if(!p || p->generation!=gen) return false;
    for(unsigned i=0;i<32;i++) if(pin_live[i] && !memcmp(p,&pins[i],sizeof(*p))) return true;
    return false;
}
int mm_unpin(struct mm_pin *p,uint32_t gen)
{
    assert(mm_pin_valid(p,gen));
    for(unsigned i=0;i<32;i++) if(pin_live[i] && pins[i].ticket==p->ticket) { pin_live[i]=false;pin_count--;return 0; }
    return -ENOENT;
}
bool ledger_page_pinned(uint32_t pfn)
{
    for(unsigned i=0;i<32;i++) if(pin_live[i] && pfn>=pins[i].first_pfn && pfn-pins[i].first_pfn<pins[i].pages) return true;
    return false;
}
bool registry_valid(int claim,gen_t gen) { (void)claim;(void)gen;return false; }
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof) { (void)h;(void)g;(void)proof;abort(); }
int registry_release(int h,uint32_t g) { (void)h;(void)g;abort(); }
bool ndis_pci_disable(const struct pci_func *p,uint16_t *before,uint16_t *after)
{ (void)p;(void)before;(void)after;abort(); }
void ndis_hardware_retire(const struct pci_func *p,const struct ndis_hardware *h)
{ (void)p;(void)h;abort(); }
const struct resource *registry_get(unsigned claim) { (void)claim;assert(0);return 0; }
#include "vmm_user.inc"
#include "src/kernel/ndis/user_memory.c"
/* The host task: one user address space. */
static struct task host_task;static unsigned tasks_created,tasks_killed;
static uint32_t task_entry,task_esp;
struct task *g_current;
volatile bool g_need_resched;
volatile uint64_t g_ticks;
struct ciuki_boot_info g_boot;
struct task *task_create_user(const char *name,enum task_prio prio,uint32_t entry,uint32_t esp,uint32_t eax,uint32_t ebx,uint32_t ecx)
{
    (void)name;(void)eax;(void)ebx;(void)ecx;assert(prio==P_DEVICE && !tasks_created);
    memset(&host_task,0,sizeof(host_task));host_task.as=(struct aspace){.pd_phys=pmm_alloc(),.owner=MM_NET};
    host_task.state=T_BLOCKED;host_task.user=true;task_entry=entry;task_esp=esp;tasks_created=1;return &host_task;
}
void task_kill(struct task *t,int code) { assert(t==&host_task && code==-1);tasks_killed++; }
static bool admitted=true;
int ndis_package_admit(const char *path,const uint8_t hash[32],const struct pci_func *p,const uint8_t seal[32])
{ (void)path;(void)hash;(void)p;(void)seal;return admitted; }
static char last_log[200];
void klog(const char *fmt,...) { va_list ap;va_start(ap,fmt);vsnprintf(last_log,sizeof(last_log),fmt,ap);va_end(ap); }
int ksnprintf(char *out,size_t capacity,const char *format,...)
{ va_list ap;va_start(ap,format);int n=vsnprintf(out,capacity,format,ap);va_end(ap);return n; }
uint64_t ndis_execution_now(void) { return 0; }
void task_sleep_ms(uint32_t ms) { (void)ms; }   /* fx-ndis round 32 (agent G): the held-release wait */
/* Referenced by the bound host's interrupt path (kept by ASan builds); never reached here. */
bool irq_chain_pending(unsigned i,int h,gen_t g,uint32_t t) { (void)i;(void)h;(void)g;(void)t;assert(0);return false; }
bool irq_chain_resolve_pending(unsigned i,int h,gen_t g,uint32_t t,bool recognized)
{ (void)i;(void)h;(void)g;(void)t;(void)recognized;assert(!"prepare must not deliver interrupts");return false; }
int irq_chain_remove(unsigned i,irq_chain_handler_t fn,const char *o) { (void)i;(void)fn;(void)o;assert(0);return -1; }
/* The host's dispatcher is i386 assembly (userhost dispatch); 64 int3 bytes
 * stand in for it: prepare only copies it into the runtime's first page. */
__asm__(".section .rodata.ndis_dispatch,\"a\"\n.globl ndis_dispatch_start\nndis_dispatch_start: .fill 64,1,0xcc\n"
        ".globl ndis_dispatch_return\nndis_dispatch_return:\n.globl ndis_dispatch_end\nndis_dispatch_end:\n.previous");
#include "src/kernel/ndis/native.c"
#ifdef CIUKI_NDIS_PREPARE_SYSTEM_VM
static void sti(void) { }
static void cli(void) { }
static void *vm_record_alloc(size_t bytes,enum mm_owner owner)
{
    uint32_t pages=PAGE_ALIGN_UP(bytes)/4096u,physical=pmm_alloc_contig(pages);
    mm_claim(physical,pages,owner);memset(P2V(physical),0,pages*4096u);return P2V(physical);
}
static void vm_record_free(void *record,size_t bytes,enum mm_owner owner)
{ uint32_t physical=V2P(record);for(uint32_t at=0;at<PAGE_ALIGN_UP(bytes);at+=4096) mm_free(physical+at,owner); }
#undef kpages_alloc_owner
#undef kpages_free_owner
#define kpages_alloc_owner vm_record_alloc
#define kpages_free_owner vm_record_free
#include "src/kernel/ndis/system_vm_native.c"
#include "src/kernel/ndis/vxd.h"
#include "vxd_model.h"
#endif

/* ---- synthetic PE images (loader_test.c's layout) ---- */
#define O 0x98u
#define T (O+224u)
#define FILE_BYTES 0x2400u
struct pe_spec {
    uint32_t base;
    const char *exports[3];          /* sorted names; functions at .text+0x10*i */
    const char *import_module[3];    /* each imports one name */
    const char *import_name[3];
};
static void put(uint8_t *raw,uint32_t at,uint32_t v) { pe_put32(raw+at,v); }
static uint32_t fat(uint32_t rva) { return rva-0x2000+0x400; }
static uint8_t *build(const struct pe_spec *s)
{
    uint8_t *raw=calloc(1,FILE_BYTES);assert(raw);
    raw[0]='M';raw[1]='Z';put(raw,60,0x80);put(raw,0x80,0x4550);
    pe_put16(raw+0x84,0x14c);pe_put16(raw+0x86,2);pe_put16(raw+0x94,224);pe_put16(raw+0x96,0x102);
    pe_put16(raw+O,0x10b);put(raw,O+16,0x1000);put(raw,O+28,s->base);put(raw,O+32,4096);put(raw,O+36,512);
    put(raw,O+56,0x4000);put(raw,O+60,512);pe_put16(raw+O+68,1);put(raw,O+92,16);
    put(raw,T+8,512);put(raw,T+12,0x1000);put(raw,T+16,512);put(raw,T+20,512);put(raw,T+36,0x60000020);
    put(raw,T+48,8192);put(raw,T+52,0x2000);put(raw,T+56,8192);put(raw,T+60,1024);put(raw,T+76,0xc0000040);
    memset(raw+512,0x90,512);
    for(unsigned i=0;i<16;i++) raw[512+i*16]=0xc3;       /* ret at .text+0x10*i */
    unsigned exports=0;while(exports<3 && s->exports[exports]) exports++;
    if(exports) {
        put(raw,O+96,0x2800);put(raw,O+100,0x100);
        put(raw,fat(0x2800+12),0x28f0);put(raw,fat(0x2800+16),1);put(raw,fat(0x2800+20),exports);put(raw,fat(0x2800+24),exports);
        put(raw,fat(0x2800+28),0x2840);put(raw,fat(0x2800+32),0x2860);put(raw,fat(0x2800+36),0x2880);
        for(unsigned i=0;i<exports;i++) {
            put(raw,fat(0x2840+4*i),0x1000+0x10*(i+1));put(raw,fat(0x2860+4*i),0x28a0+0x18*i);
            pe_put16(raw+fat(0x2880+2*i),(uint16_t)i);strcpy((char *)raw+fat(0x28a0+0x18*i),s->exports[i]);
        }
        strcpy((char *)raw+fat(0x28f0),"SELF.SYS");
    }
    unsigned imports=0;while(imports<3 && s->import_module[imports]) imports++;
    if(imports) {
        put(raw,O+104,0x2000);put(raw,O+108,20*(imports+1));
        for(unsigned k=0;k<imports;k++) {
            uint32_t d=0x2000+20*k;
            put(raw,fat(d),0x2100+0x20*k);put(raw,fat(d+12),0x2500+0x20*k);put(raw,fat(d+16),0x2200+0x20*k);
            put(raw,fat(0x2100+0x20*k),0x2300+0x40*k);put(raw,fat(0x2200+0x20*k),0x2300+0x40*k);
            strcpy((char *)raw+fat(0x2302+0x40*k),s->import_name[k]);strcpy((char *)raw+fat(0x2500+0x20*k),s->import_module[k]);
        }
    }
    return raw;
}
static void *ws_allocate(void *c,uint32_t b) { (void)c;return malloc(b); }
static void ws_release(void *c,void *p,uint32_t b) { (void)c;(void)b;free(p); }
static struct ndis_native n;
static struct ntimage driver;
static struct ndis_flag_table driver_flags;
static struct ndis_flag_workspace workspace;
static struct ndis_native_module modules[2];
#define IMAGE_BASE 0x10000000u
#define RUNTIME_BASE 0x20000000u
static void fresh(void)
{
    memset(ram,0,sizeof(ram));memset(kpd,0,sizeof(kpd));memset(pin_live,0,sizeof(pin_live));
    tables_next=0x3000;frame_next=0x80000;frames_live=claims=pin_count=0;g_user_mappings=0;
    tasks_created=0;tasks_killed=0;admitted=true;
    memset(&n,0,sizeof(n));memset(&driver,0,sizeof(driver));memset(&driver_flags,0,sizeof(driver_flags));
    memset(modules,0,sizeof(modules));memset(&workspace,0,sizeof(workspace));
    workspace.allocate=ws_allocate;workspace.release=ws_release;
    n.memory.flag_table=&driver_flags;n.memory.flag_workspace=&workspace;
}
static uint32_t user_word(uint32_t va)
{
    uint32_t pte=0,p=as_lookup(&host_task.as,va,&pte);
    assert(p && (pte&PTE_U));uint32_t v;memcpy(&v,ram+p,4);return v;
}
static bool exported_any(void *c,unsigned m) { const struct ndis_native *x=c;return x->module_unload[m]!=0; }
/* fx-ndis round 32 (hot binding): images loaded into and unloaded from the
 * running host in the same production address space. C.SYS (DllUnload,
 * Helper2) and P.SYS (a protocol image importing C!Helper2, B!Helper and
 * NDIS.SYS) join the host at slots 2 and 3; P leaves alone (the walk from
 * P releases C, whose DllUnload is due), and both give back every page,
 * pin, slot and the reservation; a failed load and an exhausted budget
 * change nothing; an emptied slot is reused at its own base; a running
 * host task loads nothing. */
static struct ndis_native_module hot[3];
static uint32_t pages_now(void) { return frames_live; }
static void round32_hot(uint32_t b_helper,uint32_t reserved)
{
    (void)reserved;
    const uint32_t slot2=IMAGE_BASE+NDIS_MODULE_OFFSET+2*NDIS_MODULE_STRIDE,slot3=IMAGE_BASE+NDIS_MODULE_OFFSET+3*NDIS_MODULE_STRIDE;
    const struct pe_spec c_spec={.base=slot2,.exports={"DllUnload","Helper2"}};
    const struct pe_spec p_spec={.base=slot3,.import_module={"C.SYS","B.SYS","NDIS.SYS"},.import_name={"Helper2","Helper","NdisInitializeWrapper"}};
    const struct pe_spec bad_spec={.base=slot3,.import_module={"C.SYS"},.import_name={"Missing"}};
    uint8_t *c=build(&c_spec),*pp=build(&p_spec),*bad=build(&bad_spec);
    const uint32_t frames=pages_now(),pins_before=pin_count,left=n.memory.reserved_bytes;
    unsigned index[2]={9,9};
    /* A running host task: nothing loads. */
    struct ndis_native_module_source sources[2]={{"C.SYS",c,FILE_BYTES,&hot[0]},{"P.SYS",pp,FILE_BYTES,&hot[1]}};
    host_task.state=T_READY;assert(!ndis_native_modules_load(&n,sources,2,UINT32_MAX,index) && pages_now()==frames);
    host_task.state=T_BLOCKED;
    /* Both load, dependencies first, at their slots' bases, against the host's modules and exports. */
    assert(ndis_native_modules_load(&n,sources,2,UINT32_MAX,index) && index[0]==2 && index[1]==3);
    assert(n.module_count==4 && n.modules[2]==&hot[0] && n.modules[3]==&hot[1] && n.module_set.count==4);
    assert(hot[0].image.loaded && hot[0].image.pe.base==slot2 && hot[1].image.loaded && hot[1].image.pe.base==slot3);
    const uint32_t c_helper=slot2+0x1020;
    assert(user_word(slot3+0x2200)==c_helper && user_word(slot3+0x2220)==b_helper);
    uint32_t veneer=user_word(slot3+0x2240);assert(veneer>=RUNTIME_BASE+256 && veneer<RUNTIME_BASE+NDIS_VENEER_END);
    assert(ndis_host_image_at(&n.host,c_helper)==&hot[0].image && ndis_host_image_at(&n.host,slot3+0x1000)==&hot[1].image);
    assert(ntimage_executable(&driver,slot3+0x1000) && hot[1].image.platform.flag_table==&hot[1].flags && hot[1].flags.base==slot3);
    uint32_t pte=0;assert(as_lookup(&host_task.as,slot3+0x1000,&pte) && (pte&PTE_U) && !(pte&PTE_W));
    assert(n.memory.reserved_bytes==left-2*0x4000 && pages_now()==frames+8 && n.module_unload[2]==slot2+0x1010 && !n.module_unload[3]);
    /* The graph grew: the driver is image 4 now (A then B), P imports C and B. */
    assert(n.unload_walk.count==4 && n.unload_walk.imports[4]==2 && n.unload_walk.import[4][0]==1 && n.unload_walk.import[4][1]==0);
    assert(n.unload_walk.imports[3]==2 && n.unload_walk.import[3][0]==2 && n.unload_walk.import[3][1]==0);
    assert(n.unload_walk.load_count[0]==3 && n.unload_walk.load_count[2]==1 && !n.unload_walk.load_count[3]);
    /* P leaves: the walk from P reaches C's DllUnload; B keeps the driver's and A's references. */
    assert(!ndis_native_module_unload(&n,2));                                   /* C is still imported */
    assert(ndis_unload_walk_from(&n.unload_walk,3) && !ndis_native_module_unload(&n,3));   /* not during the walk */
    assert(ndis_unload_walk_next(&n.unload_walk,exported_any,&n)==2 && ndis_unload_walk_result(&n.unload_walk,true));
    assert(ndis_unload_walk_next(&n.unload_walk,exported_any,&n)==-1 && !n.unload_walk.started && n.unload_walk.load_count[0]==2);
    assert(ndis_native_module_unload(&n,3) && ndis_native_module_unload(&n,2));
    assert(!n.modules[2] && !n.modules[3] && n.module_count==4 && n.module_set.count==2 && !hot[0].image.loaded && !hot[1].image.loaded);
    assert(pages_now()==frames && pin_count==pins_before && n.memory.reserved_bytes==left && n.unload_walk.load_count[0]==2);
    assert(!ndis_host_image_at(&n.host,c_helper) && !ndis_native_module_unload(&n,3));
    /* A failed load rolls back what it loaded: C loads, the bad image does not. */
    sources[1].file=bad;
    assert(!ndis_native_modules_load(&n,sources,2,UINT32_MAX,index) && pages_now()==frames && pin_count==pins_before);
    assert(!n.modules[2] && !n.modules[3] && n.module_set.count==2 && n.memory.reserved_bytes==left && n.unload_walk.load_count[0]==2);
    /* The budget covers one image only. */
    sources[1].file=pp;
    assert(!ndis_native_modules_load(&n,sources,2,0x4000,index) && pages_now()==frames && n.module_set.count==2);
    /* An emptied slot is reused at its own base. */
    struct ndis_native_module_source again={"C.SYS",c,FILE_BYTES,&hot[2]};unsigned slot=9;
    assert(ndis_native_modules_load(&n,&again,1,UINT32_MAX,&slot) && slot==2 && n.modules[2]==&hot[2] && hot[2].image.pe.base==slot2);
    assert(n.unload_walk.count==4 && pages_now()==frames+4);
    assert(ndis_native_module_unload(&n,2) && pages_now()==frames);
    free(c);free(pp);free(bad);
    puts("PASS round 32 hot images: loaded into the running host at their slots (imports bound to its modules and exports, "
         "own flag tables, sealed code, the graph grown), the walk from a leaving image, unloaded with every page, pin "
         "and reservation back; rollback, budget, slot reuse, a running task refused");
}
int main(void)
{
    /* B.SYS: DllInitialize, DllUnload, Helper; no imports. A.SYS: DllUnload,
     * Worker; imports B.SYS!Helper. The driver imports A.SYS!Worker, then
     * B.SYS!Helper, then NDIS.SYS!NdisInitializeWrapper (the host's own). */
    const struct pe_spec b_spec={.base=IMAGE_BASE+NDIS_MODULE_OFFSET,.exports={"DllInitialize","DllUnload","Helper"}};
    const struct pe_spec a_spec={.base=IMAGE_BASE+NDIS_MODULE_OFFSET+NDIS_MODULE_STRIDE,.exports={"DllUnload","Worker"},
        .import_module={"B.SYS"},.import_name={"Helper"}};
    const struct pe_spec d_spec={.base=IMAGE_BASE,.import_module={"A.SYS","b.sys","NDIS.SYS"},
        .import_name={"Worker","Helper","NdisInitializeWrapper"}};
    uint8_t *b=build(&b_spec),*a=build(&a_spec),*d=build(&d_spec);
    struct ndis_native_module_source sources[2]={{"B.SYS",b,FILE_BYTES,&modules[0]},{"C:\\WINDOWS\\SYSTEM32\\DRIVERS\\a.sys",a,FILE_BYTES,&modules[1]}};
    const uint32_t reserved=4u*1024u*1024u;

    fresh();
    if(!ndis_native_prepare(&n,&driver,d,FILE_BYTES,"DRIVER.SYS",9,reserved,IMAGE_BASE,RUNTIME_BASE,sources,2)) {
        fprintf(stderr,"prepare failed: B=%s A=%s driver=%s\n",modules[0].image.error.reason?modules[0].image.error.reason:"-",
                modules[1].image.error.reason?modules[1].image.error.reason:"-",driver.error.reason?driver.error.reason:"-");
        return 1;
    }
    /* Both export drivers and the driver are loaded in the host's address space. */
    assert(n.task==&host_task && n.module_count==2 && n.modules[0]==&modules[0] && n.modules[1]==&modules[1]);
    assert(!strcmp(modules[0].name,"B.SYS") && !strcmp(modules[1].name,"A.SYS") && n.module_set.count==2);
    assert(modules[0].image.loaded && modules[0].image.pe.base==IMAGE_BASE+NDIS_MODULE_OFFSET);
    assert(modules[1].image.loaded && modules[1].image.pe.base==IMAGE_BASE+NDIS_MODULE_OFFSET+NDIS_MODULE_STRIDE);
    assert(driver.loaded && driver.pe.base==IMAGE_BASE && driver.platform.modules==&n.module_set);
    assert(modules[0].memory.as==&host_task.as && modules[1].memory.as==&host_task.as && n.memory.as==&host_task.as);
    /* Imports: the driver's IAT holds A!Worker and B!Helper at their
     * execution addresses, A's holds B!Helper; NDIS.SYS binds to a host veneer. */
    const uint32_t b_helper=IMAGE_BASE+NDIS_MODULE_OFFSET+0x1030,a_worker=IMAGE_BASE+NDIS_MODULE_OFFSET+NDIS_MODULE_STRIDE+0x1020;
    assert(user_word(IMAGE_BASE+0x2200)==a_worker && user_word(IMAGE_BASE+0x2220)==b_helper);
    assert(user_word(IMAGE_BASE+NDIS_MODULE_OFFSET+NDIS_MODULE_STRIDE+0x2200)==b_helper);
    uint32_t veneer=user_word(IMAGE_BASE+0x2240);assert(veneer>=RUNTIME_BASE+256 && veneer<RUNTIME_BASE+NDIS_VENEER_END);
    /* Each image has its own sealed flag table, and the host finds the image by address. */
    assert(driver.platform.flag_table==&driver_flags && modules[0].image.platform.flag_table==&modules[0].flags &&
           modules[1].image.platform.flag_table==&modules[1].flags);
    assert(driver_flags.base==IMAGE_BASE && modules[0].flags.base==b_spec.base && modules[1].flags.base==a_spec.base);
    assert(ndis_host_image_at(&n.host,IMAGE_BASE+0x1000)==&driver && ndis_host_image_at(&n.host,b_helper)==&modules[0].image &&
           ndis_host_image_at(&n.host,a_worker)==&modules[1].image && !ndis_host_image_at(&n.host,RUNTIME_BASE));
    /* The code pages are user, present and no longer writable. */
    uint32_t pte=0;
    assert(as_lookup(&host_task.as,a_worker,&pte) && (pte&PTE_U) && !(pte&PTE_W));
    assert(as_lookup(&host_task.as,IMAGE_BASE+0x1000,&pte) && (pte&PTE_U) && !(pte&PTE_W));
    /* The driver's budget is what the export drivers leave. */
    assert(modules[0].memory.bytes==0x4000 && modules[1].memory.bytes==0x4000 && driver.pe.size==0x4000);
    const uint32_t runtime=NDIS_RUNTIME_FIXED+NDIS_DISPATCH_STACKS+PAGE_ALIGN_UP(sizeof(struct ndis_channel_shared))+NT_POOL_BYTES;
    const uint32_t metadata=PAGE_ALIGN_UP(sizeof(n)+sizeof(struct ndis_flag_table)+sizeof(struct ndis_flag_workspace));
    assert(n.memory.reserved_bytes==reserved-runtime-metadata-2*0x4000);
    /* Dispatch stacks: NDIS_HOST_DEPTH of KERNEL_STACK_SIZE, resident and writable, the task's ESP at the top. */
    assert(n.host.stack_bytes==12288 && task_esp==RUNTIME_BASE+NDIS_RUNTIME_FIXED+NDIS_DISPATCH_STACKS && task_entry==RUNTIME_BASE);
    for(unsigned i=0;i<NDIS_HOST_DEPTH;i++) {
        assert(n.host.dispatch_stack[i]==RUNTIME_BASE+NDIS_RUNTIME_FIXED+(i+1)*12288u);
        for(uint32_t at=n.host.dispatch_stack[i]-12288u;at<n.host.dispatch_stack[i];at+=4096)
            assert(as_lookup(&host_task.as,at,&pte) && (pte&(PTE_U|PTE_W))==(PTE_U|PTE_W) && ledger_page_pinned(as_lookup(&host_task.as,at,&pte)/4096));
    }
    assert(n.shared_address==RUNTIME_BASE+NDIS_RUNTIME_FIXED+NDIS_DISPATCH_STACKS);
    /* The unload walk's graph: the driver (image 2) imports A (1) then B (0); A imports B. */
    assert(n.unload_walk.count==2 && n.unload_walk.imports[2]==2 && n.unload_walk.import[2][0]==1 && n.unload_walk.import[2][1]==0);
    assert(n.unload_walk.imports[1]==1 && n.unload_walk.import[1][0]==0 && !n.unload_walk.imports[0]);
    assert(n.unload_walk.load_count[0]==2 && n.unload_walk.load_count[1]==1);
    assert(n.module_unload[0]==b_spec.base+0x1020 && n.module_unload[1]==a_spec.base+0x1010);
    assert(ntimage_dll_initialize(&modules[0].image)==b_spec.base+0x1010 && !ntimage_dll_initialize(&modules[1].image));
    struct ndis_unload_walk w=n.unload_walk;
    assert(ndis_unload_walk_next(&w,exported_any,&n)==1 && ndis_unload_walk_result(&w,true));   /* A first */
    assert(ndis_unload_walk_next(&w,exported_any,&n)==0 && ndis_unload_walk_result(&w,true));   /* then B */
    assert(ndis_unload_walk_next(&w,exported_any,&n)==-1 && w.unloaded[0] && w.unloaded[1]);
    round32_hot(b_helper,reserved);
    /* Discard: every image unloaded, every frame, pin and the task given back. */
    const struct ndis_vxd_provider provider={.context=&provider_can_drain,.generation=9,
        .revoke=provider_revoke,.drained=provider_drained};
    n.memory.vxd_provider=&provider;
    assert(!ndis_native_discard(&n) && n.task && driver.loaded && frames_live && pin_count && !tasks_killed);
    provider_can_drain=true;
    assert(ndis_native_discard(&n) && !n.module_count && !n.task && tasks_killed==1 && !driver.loaded && !modules[0].image.loaded);
    assert(!frames_live && !pin_count);

    /* A missing export in an export driver fails the start before the driver
     * loads, and gives everything back. */
    const struct pe_spec bad_spec={.base=a_spec.base,.exports={"DllUnload","Worker"},.import_module={"B.SYS"},.import_name={"Absent"}};
    uint8_t *bad=build(&bad_spec);sources[1].file=bad;
    fresh();assert(!ndis_native_prepare(&n,&driver,d,FILE_BYTES,"DRIVER.SYS",9,reserved,IMAGE_BASE,RUNTIME_BASE,sources,2));
    assert(!n.task && !n.module_count && tasks_killed==1 && !driver.loaded && !modules[0].image.loaded && !frames_live && !pin_count);
    /* The driver's import of an export driver the host did not load fails it. */
    sources[1].file=a;
    fresh();assert(!ndis_native_prepare(&n,&driver,d,FILE_BYTES,"DRIVER.SYS",9,reserved,IMAGE_BASE,RUNTIME_BASE,sources,1));
    assert(!n.task && !frames_live && !pin_count && tasks_killed==1);
    /* Too little reservation for the runtime and the images. */
    fresh();assert(!ndis_native_prepare(&n,&driver,d,FILE_BYTES,"DRIVER.SYS",9,runtime+metadata+0x8000,IMAGE_BASE,RUNTIME_BASE,sources,2));
    assert(!n.task && !frames_live && !pin_count);
    /* An image the package does not admit never creates the task. */
    fresh();admitted=false;
    assert(!ndis_native_prepare(&n,&driver,d,FILE_BYTES,"DRIVER.SYS",9,reserved,IMAGE_BASE,RUNTIME_BASE,sources,2) && !tasks_killed && !n.task);
#ifdef CIUKI_NDIS_PREPARE_SYSTEM_VM
    fresh();static uint8_t le_file[8192];uint32_t le_bytes=vxd_model_build(le_file,0);
    assert(ndis_native_prepare(&n,&driver,le_file,le_bytes,"MODEL.VXD",9,reserved,IMAGE_BASE,RUNTIME_BASE,NULL,0));
    assert(n.system_vm && n.system_vm->lease.pinned && n.memory.vxd_provider && n.memory.vxd_provider->vm_client);
    assert(ndis_vxd_provider_available(n.memory.vxd_provider,1,0x44));
    assert(user_word(VM_HANDLE+4)==VM_LOW && user_word(VM_HANDLE+8)==VM_CLIENT);
    uint32_t entry=0,exit=0;assert(vxd_routines(driver.pe.image,driver.pe.size,&entry,&exit));
    uint32_t seeded;memcpy(&seeded,driver.pe.image+entry+26,4);assert(seeded==VM_HANDLE);
    memcpy(&seeded,driver.pe.image+entry+31,4);assert(seeded==VM_CLIENT);
    assert(n.memory.reserved_bytes==reserved-runtime-metadata-VM_BYTES-PAGE_ALIGN_UP(sizeof(*n.system_vm)));
    assert(ndis_native_discard(&n) && !n.task && !n.system_vm && !n.memory.vxd_provider && !host_task.as.pages);
    assert(frames_live==VM_BYTES/4096u && pin_count==1); /* System VM is the permanent boot owner */
    puts("PASS round 34 native_prepare LE/System VM join: actual AS aliases and owner lease, seeded init/exit, reservation charged, host aliases drained; only boot VM backing retained");
#endif
    free(a);free(b);free(d);free(bad);
    puts("PASS round 25 ndis_native_prepare in the production address space: two export drivers and the driver at their bases, "
         "imports bound across them, per-image flag tables and lookup, 12 KiB dispatch stacks, the unload graph and DllUnload routines, "
         "discard and four failed starts give every frame, pin and the task back");
    return 0;
}
