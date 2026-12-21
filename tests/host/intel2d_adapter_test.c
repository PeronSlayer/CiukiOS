/* Hardware/VFS boundary fixture for the real adapter, never privileged I/O.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#define CIUKI_CPU_H
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/timing.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#x); abort(); } } while (0)
static uint32_t pci_address;
static uint32_t irq_save(void) { return 0x200; }
static void irq_restore(uint32_t f) { CHECK(f==0x200); }
/* fx-i915 round 5: configuration writes (driver.c config_write: the
 * bridge's I915_IFPADDR, the GPU's GDRST byte), recorded and applied. */
static void config_written(unsigned byte_offset, uint32_t value, unsigned bytes);
static void outl(uint16_t port, uint32_t value)
{
    CHECK(port==0xcf8 || port==0xcfc);
    if (port==0xcf8) pci_address=value; else config_written(0,value,4);
}
static void cpu_outw(uint16_t port, uint16_t value) { CHECK(port==0xcfc || port==0xcfe); config_written(port-0xcfcu,value,2); }
static uint8_t vga_bytes[0x30];
static uint8_t inb(uint16_t port) { CHECK(port>=0x3b0 && port<0x3e0);return vga_bytes[port-0x3b0]; }
static void outb(uint16_t port, uint8_t value)
{
    if (port>=0x3b0 && port<0x3e0) { vga_bytes[port-0x3b0]=value;return; }
    CHECK(port>=0xcfc && port<=0xcff); config_written(port-0xcfcu,value,1);
}
static uint32_t inl(uint16_t);
static void cpuid(uint32_t, uint32_t *, uint32_t *, uint32_t *, uint32_t *);
static void cpu_write_drain(void) { }
static unsigned wbinvd_calls;
static void wbinvd(void) { wbinvd_calls++; }
static uint32_t dma_memory[4096*4096/4];
#define P2V(p) ((void *)((uint8_t *)dma_memory+(uint32_t)(p)-0x01000000u))
#define V2P(p) ((uint32_t)0x01000000)
#include "../../src/kernel/fs/vfs.h"
#include "../../src/kernel/drivers/video/intel2d/driver.c"
#include "../../src/kernel/drivers/video/intel2d/module.c"   /* fx-kmod K2: INTEL.CKM's records */
#include "kmod_family_fixture.h"
#include "folder_fixture.h" /* fx-folderids: layout fact + expected folder paths, both layouts */
/* fx-intelops round 2 (lead decision 4b): the ACPI runtime's IGD OpRegion
 * grant the display lease takes (src/kernel/acpi/regions.c, tested in
 * tests/host/acpi/events_test.c); this fixture lends no display. */
int acpi_igd_grant(unsigned bus, unsigned devfn, uint32_t opregion, uint32_t bytes)
{ (void)bus; (void)devfn; (void)opregion; (void)bytes; return 0; }
/* fx-intelops round 11 (review r4 finding 3): the i915 owner's unbind gate
 * (i915_platform.c, tested in tests/host/i915_uxa_owner_test.c "unbind" and
 * i915_admission_test.c); here only the providers' wiring is checked. */
int intel_i915_unbind_ready(void) { return 0; }
void acpi_igd_revoke(void) { }

void *(kmalloc)(size_t n) { return n<=KHEAP_MAX_REQUEST ? malloc(n) : 0; }
void kfree(void *p) { free(p); }
static void *pte_allocation;
static uint32_t pte_allocation_bytes;
static bool pte_alloc_fail;
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner)
{
    CHECK(bytes && owner==MM_IO_REQUEST && !pte_allocation);
    if (pte_alloc_fail) return 0;
    pte_allocation=malloc(bytes); CHECK(pte_allocation);
    pte_allocation_bytes=bytes; return pte_allocation;
}
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner)
{
    CHECK(p && p==pte_allocation && bytes==pte_allocation_bytes && owner==MM_IO_REQUEST);
    free(p); pte_allocation=0; pte_allocation_bytes=0;
}
uint32_t pmm_free_count(void) { return 16384; }
uint32_t pmm_total_usable(void) { return 32768; }
struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
uint64_t g_tsc_per_ms;
bool g_cpu_tsc;
static struct pci_func functions[4];
static unsigned count;
static struct fb_device fb;
static uint8_t pixels[1024*768*4];
static uint32_t mmio[MMIO_BYTES/4], table[GTT_BYTES/4], flush_page[1024];
static struct resource resources[8];
static unsigned claims, releases, allocations, frees, pins, unpins, maps, revokes, owner_pages;
static unsigned cfg_writes, files, commits, closes, probe_calls;
static bool no_clflush, pin_fail, marker_present, marker_fail, commit_fail, close_fail;
static bool exercise_publish;
static bool resident_fixture;static unsigned normal_allocations;
/* fx-i915 round 3, lead decision 2: the owner reserves only its own 25
 * pages at boot, also under 3d=probe (the i915 window is found at
 * hand-over and its pages are allocated while the 3D owner is loaded). */
static unsigned wanted_pages(void) { return 25u; }
static struct fat_volume volume;
static struct vfs filesystem;
static uint32_t host_ggc, gfx_msac, host_ifp, host_drb, host_tseg;
/* Round 5: GDRST writes and the BAR sizes of pci_bar_bytes (fx-gpuplat
 * rounds 5-6, ciuki/registry.h; 0 = not sized). Round 6: index
 * PCI_BAR_ROM is the expansion ROM, whose address the other functions'
 * configuration space answers (rom_value). */
static uint32_t gdrst_value, bar_bytes[4][PCI_BAR_SLOTS], rom_value[4];
static unsigned gdrst_writes;
uint32_t pci_bar_bytes(const struct pci_func *f, unsigned bar)
{
    for (unsigned i=0;i<4;i++) if (f==&functions[i] || (functions[i].dev==f->dev && functions[i].fn==f->fn && functions[i].bus==f->bus))
        return bar<PCI_BAR_SLOTS ? bar_bytes[i][bar] : 0;
    return 0;
}
static bool gen3_device(uint16_t d)
{ return d==0x2582 || d==0x258a || d==0x2592 || d==0x2772 || d==0x27a2 || d==0x27ae; }
static void config_written(unsigned byte_offset, uint32_t value, unsigned bytes)
{
    unsigned dev=(pci_address>>11)&31, reg=(pci_address&252)+byte_offset, fn=(pci_address>>8)&7;
    cfg_writes++;
    if (dev==0 && fn==0 && reg==0x60 && bytes==4) { host_ifp=value; return; }
    if (dev==2 && fn==0 && reg==0xc0 && bytes==1) { gdrst_value=value; gdrst_writes++; return; }
    fprintf(stderr,"unexpected configuration write %02x:%u.%u %02x = %x (%u)\n",dev,fn,reg>>0,reg,value,bytes);
    abort();
}

static uint32_t inl(uint16_t port)
{
    CHECK(port==0xcfc);
    if (exercise_publish && wbinvd_calls) mmio[0x70/4]&=~(1u<<31);
    unsigned dev=(pci_address>>11)&31, reg=pci_address&252, fn=(pci_address>>8)&7;
    CHECK(!((pci_address>>16)&255));
    if (dev==0) {
        if (fn==1) {
            CHECK(functions[2].device==0x3584);
            return !reg ? 0x35848086u : reg==0x40 ? host_drb : 0;
        }
        CHECK(!fn);
        if (reg==0x50) return host_ggc;
        /* Linux v6.1.100 early-quirks.c registers: DRB3 0x63 (830M, 845G),
         * ESMRAMC 0x61 (855GM), 0x91 (830M), 0x9e (845G, 865G), TOUD 0xc4. */
        if (reg==0x60) return gen3_device(functions[1].device) ? host_ifp :
            functions[1].device==0x2562 || functions[1].device==0x3577 ? host_drb : host_tseg;
        if (reg==0x90) return functions[1].device==0x3577 ? host_tseg : 0;
        if (reg==0x9c) return functions[1].device==0x3577 ? 0 : host_tseg;
        if (reg==0xc4) return functions[1].device==0x2572 ? host_drb : 0;
        return (uint32_t)functions[0].device<<16|0x8086u;
    }
    /* Round 6: the flush-page search reads the other functions' expansion
     * ROM (30h) and bridge windows; they answer from functions[] here. */
    if (dev!=2) {
        for (unsigned i=2;i<count;i++) if (functions[i].dev==dev && functions[i].fn==fn)
            return reg==0x30 ? rom_value[i] : 0;
        CHECK(!"configuration read of an absent function");
    }
    CHECK(!fn);
    if (!reg) return (uint32_t)functions[1].device<<16|0x8086;
    if (reg==4) return functions[1].command;
    if (reg>=0x10 && reg<=0x24) return functions[1].bar[(reg-0x10)/4];
    if (reg==0x5c) return 0x08000000;
    if (reg==0x60) return gfx_msac;
    return 0;
}
static void cpuid(uint32_t leaf, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d)
{ CHECK(leaf==1); *a=*c=0; *b=8u<<8; *d=no_clflush ? 0 : 1u<<19; }
unsigned pci_count(void) { return count; }
const struct pci_func *pci_get(unsigned i) { return i<count ? functions+i : 0; }
bool display_accel_disabled(const char **why)
{ if (g_boot.flags&CBI_F_SAFE_MODE) { *why="safe_mode"; return true; } return false; }
const struct fb_device *fbdev_get(void) { return &fb; }
const struct resource *registry_get(unsigned i) { return i<8 ? &resources[i] : 0; }
unsigned registry_count(void) { return 8; }
bool registry_valid(int i, gen_t generation)
{ return i>=0 && i<8 && resources[i].generation==generation && resources[i].state==RS_ACTIVE; }
int registry_claim(enum res_type type, uint32_t start, uint32_t end, const char *name, bool share)
{
    CHECK(type==RES_MMIO && !share && ((!strcmp(name,"intel2d") && claims<4) || (!strcmp(name,"intel2d-resident") && resident_fixture && claims<7)));
    unsigned i=++claims;
    resources[i]=(struct resource){type,start,end,name,100+i,RS_CLAIMED,false};
    return (int)i;
}
static bool reject_activation;
void registry_inventory(struct registry_inventory_copy *out)
{memset(out,0,sizeof(*out));out->resource_count=8;memcpy(out->resources,resources,sizeof(resources));}
int registry_activate(int i, gen_t generation)
{ CHECK(resources[i].generation==generation); if (reject_activation) return -EIO; resources[i].state=RS_ACTIVE; return 0; }
int registry_quiesce(int i, gen_t generation, registry_idle_proof_fn proof)
{
    CHECK(registry_valid(i,generation)); CHECK(proof(i,generation));
    resources[i].state=RS_QUIESCING; return 0;
}
int registry_release(int i, gen_t generation)
{
    CHECK(resources[i].generation==generation && (resources[i].state==RS_QUIESCING || resources[i].state==RS_CLAIMED));
    resources[i].state=RS_RELEASED; releases++; return 0;
}
void *vmm_map_mmio(uint32_t phys, uint32_t bytes, bool uc)
{
    CHECK(uc); maps++;
    if (phys==0xf0000000 && (bytes==MMIO_BYTES || bytes==0x10000u)) return mmio;
    if (phys==0xf1000000 && bytes==GTT_BYTES) return table;
    if (phys==0xf0010000 && (bytes==0x10000u || bytes==0x20000u)) return table;
    if (phys==0xf0070000 && bytes==0x2000u) return mmio+0x70000/4;
    CHECK((phys==0xf2000000 || phys==(host_ifp&~4095u)) && bytes==4096); return flush_page;
}
void *vmm_reserve_mmio(uint32_t bytes){(void)bytes;return NULL;}
void *vmm_alias_write_combined(void *window,uint32_t capacity,uint32_t phys,uint32_t bytes)
{(void)window;(void)capacity;(void)phys;(void)bytes;return NULL;}
void vmm_revoke_mmio(void *p, uint32_t bytes)
{
    CHECK((p==mmio && (bytes==MMIO_BYTES || bytes==0x10000u)) ||
        (p==table && (bytes==GTT_BYTES || bytes==0x10000u || bytes==0x20000u)) ||
        (p==mmio+0x70000/4 && bytes==0x2000u) || (p==flush_page && bytes==4096));
    revokes++;
}
/* fx-kmod K2 (KM10.5): release_all gives each mapped lease's kernel MMIO window back with the lease. */
static unsigned window_releases;
void vmm_release_mmio(void *p, uint32_t bytes)
{
    CHECK((p==mmio && (bytes==MMIO_BYTES || bytes==0x10000u)) ||
        (p==table && (bytes==GTT_BYTES || bytes==0x10000u || bytes==0x20000u)) ||
        (p==mmio+0x70000/4 && bytes==0x2000u) || (p==flush_page && bytes==4096));
    window_releases++;
}
/* fx-i915 round 8: the i915 present's write-combined view of the aperture
 * (driver.c intel2d_i915_aperture_map: vmm_ioremap). */
static unsigned ioremaps, iounmaps;
static uint32_t ioremap_phys, ioremap_bytes;
static char aperture_view[4096];
void *vmm_ioremap(uint32_t phys, uint32_t bytes, int mode, int *applied)
{
    CHECK(mode==VMM_CACHE_WC && applied); ioremaps++; ioremap_phys=phys; ioremap_bytes=bytes;
    *applied=VMM_CACHE_WC; return aperture_view;
}
void vmm_iounmap(void *mapping, uint32_t bytes) { CHECK(mapping==aperture_view && bytes==ioremap_bytes); iounmaps++; }
unsigned pmm_reservations(const struct pmm_reservation **out) { *out=0; return 0; }
uint32_t pmm_alloc_normal_run(uint32_t pages)
{CHECK(resident_fixture && pages && pages<=4096);normal_allocations++;return 0x01200000u;}
uint32_t pmm_alloc_contig(uint32_t pages)
{ CHECK(pages==wanted_pages()); allocations++; return 0x01000000; }
void pmm_free(uint32_t phys) { CHECK(phys>=0x01000000 && phys<0x01000000+sizeof(dma_memory)); frees++; }
void pmm_free_owned(uint32_t phys, enum mm_owner owner)
{ CHECK(owner==MM_DMA && owner_pages); owner_pages--; pmm_free(phys); }
void ledger_move(uint32_t phys, uint32_t pages, enum mm_owner from, enum mm_owner to)
{ CHECK(((phys==0x01000000 && pages==wanted_pages()) || (resident_fixture && phys==0x01200000u)) && from==MM_KERNEL && to==MM_DMA); owner_pages+=pages; }
int mm_pin(struct mm_pin *p)
{
    CHECK(((owner_pages==dma_pages && p->pages==dma_pages && p->first_pfn==0x1000) ||
        (resident_fixture && p->first_pfn==0x1200 && owner_pages==dma_pages+p->pages)) && p->generation==42 &&
        p->direction==MM_PIN_BIDIRECTIONAL);
    if (pin_fail) return -ENOMEM;
    pins++; p->ticket=p->first_pfn==0x1000?77:88; return 0;
}
int mm_unpin(struct mm_pin *p, uint32_t generation)
{ CHECK((p->ticket==77 || (resident_fixture && p->ticket==88)) && generation==42); p->ticket=0; unpins++; return 0; }
void framebuffer_write_drain(void) { }
uint64_t ktime_cycles(void) { return 0; }
int fbdev_accel_exclusive(const struct fb_device *d, int (*callback)(void *), void *ctx)
{ (void)d;(void)callback;(void)ctx;return -EBUSY; }
int fbdev_accel_probe(const struct fb_device *d, int (*callback)(void *), void *ctx)
{
    CHECK(d==&fb && callback==activation && ctx==&engine);
    CHECK(pins==1 && owner_pages==dma_pages && claims==4 && engine.cpu_safe && !engine.mapped);
    CHECK(live(0));
    if (chip->gen2) {
        uint32_t saved=host_drb;
        host_drb^=1u<<24; CHECK(!live(0)); host_drb=saved;
        saved=host_tseg;
        host_tseg^=1u<<tseg_shift(); CHECK(!live(0)); host_tseg=saved;
        CHECK(live(0));
        if (exercise_publish) {
            mmio[0x70/4]=0x1234u;
            struct intel_wait wait={.deadline=INTEL_WAIT_US};
            CHECK(!publish(0,dma_memory,64,&wait));
            CHECK(wbinvd_calls==1 && mmio[0x70/4]==0x1234u && !flush_page[0]);
        }
    }
    probe_calls++;if(resident_fixture){engine.active=true;return 0;}return -EBUSY; /* presenter refused the exclusive claim */
}
void klog(const char *fmt, ...) { (void)fmt; }
int ksnprintf(char *buf, size_t n, const char *fmt, ...)
{ va_list ap; va_start(ap,fmt); int r=vsnprintf(buf,n,fmt,ap); va_end(ap); return r; }
static void check_marker(const char *path)
{
    char expected[64];
    snprintf(expected,sizeof(expected),"%s",fixture_settings(""));
    snprintf(expected+strlen(expected),sizeof(expected)-strlen(expected),"intel2d-%04x.cfg",functions[1].device);
    CHECK(!strcmp(path,expected));
}
int vfs_table_init(struct vfs *vfs, struct vfs_table *t, unsigned drive)
{ CHECK(vfs==&filesystem && t==marker_table && drive==2); files++; return 0; }
void vfs_table_destroy(struct vfs_table *t) { CHECK(t==marker_table); }
int vfs_stat(struct vfs_table *t, const char *path, struct fat_entry *entry)
{ check_marker(path); CHECK(t==marker_table); entry->size=marker_present ? 12 : 0; return marker_present ? 0 : -FS_ENOENT; }
int vfs_open(struct vfs_table *t, const char *path, unsigned flags, enum vfs_share share, uint8_t attr)
{ check_marker(path); CHECK(t==marker_table && flags==(VFS_WRITE|VFS_CREATE) && share==VFS_DENY_ALL && !attr); return marker_fail ? -FS_EIO : 1; }
int vfs_write(struct vfs_table *t, int fd, const void *data, size_t n, size_t *done)
{
    char expected[32]; snprintf(expected,sizeof(expected),"pci=8086:%04x",functions[1].device);
    CHECK(t==marker_table && fd==1 && strstr(data,expected));
    *done=n; marker_present=true; return 0;
}
int vfs_truncate(struct vfs_table *t, int fd, uint64_t n)
{ CHECK(t==marker_table && fd==1 && !n); marker_present=false; return 0; }
int vfs_commit(struct vfs_table *t, int fd)
{ CHECK(t==marker_table && fd==1); commits++; return commit_fail ? -FS_EIO : 0; }
int vfs_close(struct vfs_table *t, int fd)
{ CHECK(t==marker_table && fd==1); closes++; return close_fail ? -FS_EIO : 0; }
static void reset(void)
{
    resident_fixture=false;normal_allocations=0;
    resident=(struct resident_heap){0};resident_phys=resident_count=0;resident_saved=NULL;
    resident_pin=(struct mm_pin){0};resident_bound=false;resident_error=0;
    display_lent=display_revoked=ports_released=false;display_mmio=0;
    for (unsigned i=0;i<2;i++) display_gaps[i]=(struct lease){.handle=-1};
    for (unsigned i=0;i<3;i++) vga_leases[i]=(struct lease){.handle=-1};
    CHECK(!pte_allocation && !pte_allocation_bytes);
    pte_alloc_fail=false; window_releases=0;
    memset(&engine,0,sizeof(engine)); engine.cpu_safe=true;
    memset(&g_boot,0,sizeof(g_boot));
    g_boot.e820_count=1; g_boot.e820[0]=(struct ciuki_e820){0x100000,0x07f00000,CBI_E820_RAM,0};
    g_boot.kernel_start=0x200000; g_boot.kernel_end=0x400000;
    memset(functions,0,sizeof(functions));
    functions[0]=(struct pci_func){.vendor=0x8086,.device=0x2580};
    functions[1]=(struct pci_func){.dev=2,.vendor=0x8086,.device=0x2582,.class_code=3,.command=6,
        .bar={0xf0000000,0,0xc0000008,0xf1000000}};
    count=2;
    fb=(struct fb_device){.width=32,.height=20,.pitch=128,.size=2560,.phys=0xc0000000,
        .mapped=pixels,.bpp=32,.red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8,
        .present=true,.handle=0,.generation=42};
    resources[0]=(struct resource){RES_MMIO,fb.phys,fb.phys+fb.size,"fbdev",42,RS_ACTIVE,false};
    memset(mmio,0,sizeof(mmio)); memset(table,0,sizeof(table));
    mmio[0x70180/4]=(1u<<31)|(6u<<26); mmio[0x70188/4]=128;
    mmio[0x2020/4]=0x087c0001; mmio[0x209c/4]=INTEL_IDLE;
    mmio[0x2098/4]=65535; /* firmware already masks asynchronous HWS ISR reports */
    table[0]=0x08000001;
    for (unsigned i=0;i<4;i++) leases[i]=(struct lease){.handle=-1};
    host_ggc=3u<<20; gfx_msac=2u<<16; host_ifp=0xf2000001;
    dma_pages=25; dma_phys=0; dma_pin=(struct mm_pin){0}; reason="pending"; marker_written=blocked=false;
    claims=releases=allocations=frees=pins=unpins=maps=revokes=owner_pages=0;
    files=commits=closes=probe_calls=0;
    no_clflush=pin_fail=marker_present=marker_fail=commit_fail=close_fail=false;
    exercise_publish=false; memset(flush_page,0,sizeof(flush_page));
    wbinvd_calls=0; host_drb=host_tseg=0;
    gdrst_value=0; gdrst_writes=0; memset(bar_bytes,0,sizeof(bar_bytes)); memset(rom_value,0,sizeof(rom_value));
    ifp_page=0; ifp_owned=false; firmware_ifp=0;
    volume.mounted=true; volume.readonly=false; filesystem.volumes[2]=&volume;
}
static void gen2_reset(uint16_t device, bool small_aperture)
{
    reset();
    functions[0].device=device==0x2562 ? 0x2560 : device==0x3577 ? 0x3575 : device==0x2572 ? 0x2570 : 0x3580;
    functions[1].device=device;
    functions[1].bar[0]=0xc0000008; functions[1].bar[1]=0xf0000000;
    functions[1].bar[2]=1; functions[1].bar[3]=0;
    if (device==0x3582) {
        functions[2]=(struct pci_func){.vendor=0x8086,.device=0x3584,.fn=1}; count=3;
    }
    /* TOM 160 MiB; TSEG 1 MiB; UMA 8 MiB -> stolen [151,159) MiB. The 865G
     * has no TOM decode: TOUD 150 MiB + TSEG 1 MiB is the same base
     * (early-quirks.c 317-324). ESMRAMC: TSEG enabled, 1 MiB. */
    host_drb=device==0x2572 ? (150u<<20)/(64u<<10) : 5u<<24;
    host_tseg=device==0x2562 || device==0x2572 ? 7u<<16 : device==0x3577 ? 3u<<8 : 1u<<8;
    host_ggc=((device==0x2562 || device==0x3577 ? 4u : 3u)<<20)|(4u<<16)|(small_aperture ? 1u<<16 : 0);
    mmio[0x2020/4]=0x09ee0001u; /* table in reserved UMA, outside scanout */
    mmio[0x209c/4]=0; mmio[0x2090/4]=0x01ffffc0u;
    table[0]=0x09700001u;
}
/* Lead decision 7 (fx-i915 round 3): the 830M and the 865G are admitted
 * with Linux v6.1.100's stolen-memory decode (early-quirks.c 245-402):
 * the per-chip TSEG sizes and bases, checked here directly. */
static uint32_t decoded(uint16_t device, uint32_t ggc_gms, uint32_t esmramc, uint32_t drb)
{
    gen2_reset(device,false);
    gpu=&functions[1]; bridge=&functions[0]; chip=intel_chip_lookup(device);
    original_ggc=(ggc_gms<<20)|(4u<<16);
    original_tseg=esmramc<<tseg_shift();
    original_drb=drb;
    stolen_start=stolen_end=0;
    return stolen_valid() ? stolen_start : 0;
}
static void stolen_decode(void)
{
    /* 830M: i830_tseg_size (ESMRAMC 0x91: bit 1 = 1 MiB, else 512 KiB),
     * i830_stolen_size (GMS 2/3/4 = 512 KiB/1 MiB/8 MiB, 1 = local memory:
     * refused), TOM - TSEG - stolen. */
    CHECK(decoded(0x3577,4,3,5u<<24)==(160u<<20)-(1u<<20)-(8u<<20) && stolen_end==159u<<20);
    CHECK(decoded(0x3577,2,1,5u<<24)==(160u<<20)-(512u<<10)-(512u<<10));
    CHECK(decoded(0x3577,3,0,5u<<24)==(160u<<20)-(1u<<20));
    CHECK(!decoded(0x3577,1,0,5u<<24) && !decoded(0x3577,5,0,5u<<24));
    /* 865G: gen3_stolen_size GMS (1/4/8/16/32 MiB), i845_tseg_size
     * (ESMRAMC 0x9e bits 2:1 = 2: 512 KiB, 3: 1 MiB, else unknown),
     * i865_stolen_base = TOUD * 64 KiB + TSEG. */
    CHECK(decoded(0x2572,3,7,2400)==(150u<<20)+(1u<<20) && stolen_end==159u<<20);
    CHECK(decoded(0x2572,5,5,2400)==(150u<<20)+(512u<<10) && stolen_end==(150u<<20)+(512u<<10)+(32u<<20));
    CHECK(decoded(0x2572,1,0,2400)==150u<<20);
    CHECK(!decoded(0x2572,3,3,2400) && !decoded(0x2572,0,0,2400) && !decoded(0x2572,3,0,0));
    /* 845G and 855GM unchanged. */
    CHECK(decoded(0x2562,4,7,5u<<24)==(151u<<20) && decoded(0x3582,3,1,5u<<24)==(151u<<20));
}
/* fx-i915 round 5: the gen3 production wiring of the owner. */
static void gen3_sizes(void)
{
    bar_bytes[1][0]=512u<<10; bar_bytes[1][2]=128u<<20; bar_bytes[1][3]=256u<<10;
}
static void gen3_round5(void)
{
    /* Every gen3 chip of the upstream table with its host bridge. */
    static const uint16_t ids[][2]={{0x258a,0x2588},{0x2592,0x2590},{0x2772,0x2770},{0x27a2,0x27a0},{0x27ae,0x27ac}};
    for (unsigned i=0;i<ARRAY_SIZE(ids);i++) {
        reset(); functions[0].device=ids[i][1]; functions[1].device=ids[i][0];
        CHECK(probe(&functions[1]) && eligible(&fb));
        bool listed=false;
        for (unsigned m=0;m<intel2d_gen3_driver.match_count;m++) listed|=intel2d_gen3_driver.matches[m].device==ids[i][0];
        CHECK(listed);
        /* Without measured BAR sizes only the 915G keeps the MSAC reading. */
        CHECK(!attempt_begin(&filesystem));
        CHECK(!start(&fb,0) && !claims && !strcmp(reason,"aperture_unsized"));
        reset(); functions[0].device=ids[i][1]; functions[1].device=ids[i][0]; gen3_sizes();
        CHECK(!attempt_begin(&filesystem));
        CHECK(!start(&fb,0) && probe_calls==1 && aperture==128u<<20 && frees==25 && unpins==1 && releases==4);
    }
    /* The aperture is the BAR's length when measured (intel-gtt.c 543-546). */
    reset(); gen3_sizes(); bar_bytes[1][2]=256u<<20; gfx_msac=2u<<16; CHECK(!attempt_begin(&filesystem));
    CHECK(!start(&fb,0) && probe_calls==1 && aperture==256u<<20);
    reset(); gen3_sizes(); bar_bytes[1][2]=64u<<20; CHECK(!attempt_begin(&filesystem));
    CHECK(!start(&fb,0) && !claims && !strcmp(reason,"aperture_unsized"));
    /* The firmware left I915_IFPADDR disabled: without BAR sizes no page is
     * provably free (refused before any claim)... */
    reset(); host_ifp=0; CHECK(!attempt_begin(&filesystem));
    CHECK(!start(&fb,0) && !claims && !cfg_writes && !strcmp(reason,"flush_page_unavailable"));
    /* ...with them, the lowest free page from the e820 gap (above RAM's end,
     * 0x08000000 here), past the stolen memory there ([0x08000000,
     * 0x08800000)) and another function's BAR after it: enabled for the
     * owner's lease, restored at release; the same page for the whole boot. */
    reset(); host_ifp=0; gen3_sizes();
    functions[2]=(struct pci_func){.dev=3,.vendor=0x10ec,.device=0x8139,.class_code=2,.bar={0x08800000u}}; count=3;
    bar_bytes[2][0]=1u<<20;
    CHECK(!attempt_begin(&filesystem));
    CHECK(!start(&fb,0) && probe_calls==1 && cfg_writes==2 && !host_ifp && ifp_page==0x08900000u && !ifp_owned);
    CHECK(releases==4 && revokes==3 && window_releases==3);   /* K2: every mapped lease's window went back */
    marker_written=true; reason="pending"; cfg_writes=0;
    claims=releases=allocations=frees=pins=unpins=maps=revokes=owner_pages=probe_calls=0;
    CHECK(!start(&fb,0) && probe_calls==1 && cfg_writes==2 && ifp_page==0x08900000u && !host_ifp);
    /* The gap starts after the highest e820 entry below 4 GiB (a reserved
     * entry here); a registry claim there is skipped; an unsized memory BAR
     * stops the search. */
    reset(); host_ifp=0; gen3_sizes();
    g_boot.e820_count=2; g_boot.e820[1]=(struct ciuki_e820){0x09000000u,0x2000u,CBI_E820_RAM+1,0};
    resources[5]=(struct resource){RES_MMIO,0x09002000u,0x09004000u,"other",9,RS_ACTIVE,false};
    CHECK(ifp_bus_page()==0x09004000u);
    resources[5]=(struct resource){0};
    reset(); host_ifp=0; gen3_sizes();
    functions[2]=(struct pci_func){.dev=4,.vendor=0x1002,.device=0x5159,.class_code=3,.bar={0xe8000008u}}; count=3;
    CHECK(!ifp_bus_page());
    /* Round 6 (the layer's pci_bar_bytes): an expansion ROM with an address
     * is held as Linux claims it (arch/x86/pci/i386.c 321-340): the page
     * moves past it; a 64-bit BAR above 4 GiB (upper dword set; the
     * registry leaves it unsized) holds nothing below 4 GiB. */
    reset(); host_ifp=0; gen3_sizes();
    functions[2]=(struct pci_func){.dev=3,.vendor=0x10ec,.device=0x8139,.class_code=2,.bar={0x08800000u}}; count=3;
    bar_bytes[2][0]=1u<<20; rom_value[2]=0x08900000u; bar_bytes[2][PCI_BAR_ROM]=64u<<10;
    CHECK(ifp_bus_page()==0x08910000u);
    reset(); host_ifp=0; gen3_sizes();
    functions[2]=(struct pci_func){.dev=3,.vendor=0x10de,.device=0x0110,.class_code=3,.bar={0x0000000cu,1u}}; count=3;
    CHECK(ifp_bus_page()==0x08800000u);
    /* The platform view, lease bounds and admitted writes on gen3. */
    reset(); gen3_sizes(); CHECK(!attempt_begin(&filesystem));
    gpu=&functions[1]; bridge=&functions[0]; chip=intel_chip_lookup(0x2582);
    leases[0].mapping=mmio; leases[2].mapping=flush_page; original_ifp=host_ifp;
    CHECK(intel2d_i915_mmio_ok(0x2030,4,true) && intel2d_i915_mmio_ok(0x70180,4,false));
    CHECK(!intel2d_i915_mmio_ok(0x70180,4,true) && !intel2d_i915_mmio_ok(0x10000,4,false));
    CHECK(intel2d_i915_mmio_ok(0x10200,4,false) && !intel2d_i915_mmio_ok(0x10200,4,true));   /* DCC */
    mmio[0x70188/4]=0x1234; CHECK(intel2d_i915_mmio_read(0x70188,4)==0x1234);              /* lease 0 on gen3 */
    intel2d_i915_ifp_write(0,1); CHECK(flush_page[0]==1);
    CHECK(!intel2d_i915_config_write(0,0xc0,1,1) && gdrst_value==1 && !intel2d_i915_config_write(0,0xc0,0,1));
    CHECK(!intel2d_i915_config_write(1,0x60,host_ifp,4) && gdrst_writes==2);
    CHECK(intel2d_i915_config_write(1,0x60,0xf3000001u,4)==-EPERM && intel2d_i915_config_write(0,0xc0,2,1)==-EPERM);
    CHECK(intel2d_i915_config_write(0,0x04,0,2)==-EPERM && host_ifp==0xf2000001u);
    /* fx-i915 round 8: the present's view of the aperture, write-combined,
     * inside the aperture only, given back after the read. */
    {
        uint32_t saved_phys=display.phys, saved_aperture=aperture;
        display.phys=0xd0000000u; aperture=128u<<20;
        CHECK(intel2d_i915_aperture_map(96u<<20,8192)==aperture_view && ioremap_phys==0xd6000000u && ioremap_bytes==8192);
        intel2d_i915_aperture_unmap(aperture_view,8192); CHECK(iounmaps==1);
        CHECK(!intel2d_i915_aperture_map(128u<<20,4096) && !intel2d_i915_aperture_map((128u<<20)-4096,8192) &&
              !intel2d_i915_aperture_map(0,0) && ioremaps==1);
        display.phys=saved_phys; aperture=saved_aperture;
    }
    leases[0].mapping=0; leases[2].mapping=0;
    gen2_reset(0x3582,false); gpu=&functions[1]; bridge=&functions[0]; chip=intel_chip_lookup(0x3582);
    CHECK(intel2d_i915_config_write(0,0xc0,1,1)==-EPERM && !gdrst_writes);
    printf("intel2d adapter round 5: gen3 chips E7221/915GM/945G/945GM/945GME owned, aperture from the BAR length, "
           "flush page from the PCI gap (0x08900000 past the stolen memory and a BAR, reused, restored at release), gen3 lease bounds "
           "and admitted configuration writes PASS\n");
    printf("intel2d adapter round 6: the layer's pci_bar_bytes; flush page past a claimed expansion ROM, a 64-bit BAR above "
           "4 GiB not blocking the search PASS\n");
}
static void kms_authority_tests(void)
{
    reset();
    CHECK(eligible(&fb));
    display=fb;display_lent=true;display_mmio=mmio;engine.handed=true;
    original_ggc=config(bridge,0x50);
    original_bsm=config(gpu,0x5c);original_msac=config(gpu,0x60);original_ifp=config(bridge,0x60);
    for (unsigned i=0;i<4;i++) {
        leases[i]=(struct lease){.handle=(int)i+1,.generation=100+i};
        resources[i+1]=(struct resource){.generation=100+i,.state=RS_ACTIVE};
    }
    leases[0].mapping=mmio;leases[1].mapping=table;gtt_bytes=GTT_BYTES;
    for (unsigned i=0;i<3;i++) {
        vga_leases[i]=(struct lease){.handle=(int)i+5,.generation=200+i};
        resources[i+5]=(struct resource){.generation=200+i,.state=RS_ACTIVE};
    }
    CHECK(intel2d_i915_live());
    fb=(struct fb_device){.phys=0xc0100000,.pitch=3200,.width=800,.height=600,.bpp=32,
        .handle=-1,.generation=999,.present=false};
    mmio[0x70008/4]=0x12345678;
    CHECK(intel2d_i915_live() && intel2d_i915_mmio_read(0x70008,4)==0x12345678);
    intel2d_i915_pte_write(100,0x08001001);CHECK(table[100]==0x08001001);
    intel2d_i915_port_write(0x3c4,0x55);CHECK(intel2d_i915_port_read(0x3c4)==0x55);
    resources[1].state=RS_RELEASED;CHECK(!intel2d_i915_live());resources[1].state=RS_ACTIVE;
    resources[5].generation++;CHECK(!intel2d_i915_live());resources[5].generation--;
    host_ggc^=1u<<20;CHECK(!intel2d_i915_live());host_ggc^=1u<<20;
    intel2d_i915_revoke();CHECK(!intel2d_i915_live() && !engine.cpu_safe);
    reset();
    puts("intel2d KMS authority: MMIO/PTE leases survive console geometry/handle/generation withdrawal; device/VGA lease loss refuses access; containment never reuses the 2D idle proof PASS");
}
/* fx-kmod K2: INTEL.CKM's exit gives back the i740 and i810 records (intel_legacy_video_test.c's
 * module case); the gen2/gen3 provider keeps nothing across stop, so the exit never touches it. */
static unsigned legacy_releases;
void i740_module_release(void) { legacy_releases++; }
void i810_module_release(void) { legacy_releases++; }
/* fx-kmod K2: the exit joins the 3D owner's qualification worker first, unconditionally (lane unbind). */
static unsigned joins3d;
int i8103d_probe_join(void) { joins3d++; return 0; }
static const struct kfam_meta metas[]={KFAM_META(i740_driver),KFAM_META(i810_driver),
    KFAM_META(intel2d_gen2_driver),KFAM_META(intel2d_gen3_driver)};
static void module_records(void)
{
    /* the gen2 and gen3 providers (one id, two BARs) equal their records, in INTEL.CKM's order */
    kfam_declarations(&ckm_module,2,&metas[2]); kfam_declarations(&ckm_module,3,&metas[3]);
    CHECK(ckm_module.provider_count==4 && ckm_module.providers[2].ops==&intel2d_gen2_driver &&
          ckm_module.providers[3].ops==&intel2d_gen3_driver && ckm_module.exit && !ckm_module.init);
    reset(); CHECK(!attempt_begin(&filesystem));
    /* the fixture refuses the activation probe: release_all, the stop path, keeps nothing */
    CHECK(!start(&fb,0) && probe_calls==1 && releases==4 && window_releases==3 && !dma_phys);
    unsigned released=window_releases;
    ckm_module.exit(); CHECK(joins3d==1 && legacy_releases==2 && window_releases==released && !dma_phys && leases[0].handle<0);
    puts("intel2d: INTEL.CKM gen2/gen3 records equal the drivers; the exit leaves the gen2/gen3 owner alone PASS");
}
static bool resident_vblank_fail;
static unsigned resident_vblank_calls;
static int resident_vblank_fixture(void *ctx)
{
    struct intel_engine *s=ctx;resident_vblank_calls++;
    CHECK(resident_bound && resident_phys && resident_pin.ticket==88 && !unpins);
    if(resident_vblank_fail)return -ETIMEDOUT;
    write_reg(NULL,0x70184,s->scanout_row*s->fb.pitch);s->scanout_pending=false;return 0;
}
static int resident_idle_fixture(void *ctx){struct intel_engine *s=ctx;s->cpu_safe=true;return 0;}
static int resident_flip_fixture(void *ctx,uint32_t row,bool wait)
{(void)wait;struct intel_engine *s=ctx;s->scanout_row=row;write_reg(NULL,0x70184,row*s->fb.pitch);return 0;}
static void resident_lifecycle(void)
{
    reset();resident_fixture=true;CHECK(!attempt_begin(&filesystem));
    const struct accel_ops *ops=start(&fb,NULL);CHECK(ops==&engine.ops && engine.active);
    engine.ops.sync=resident_idle_fixture;engine.ops.flip=resident_flip_fixture;
    engine.ops.wait_vblank=resident_vblank_fixture;resident_vblank_calls=0;resident_vblank_fail=false;
    table[1]=0x12345000u;table[2]=0xabab0000u;table[3]=0xcccc0000u;
    uint32_t saved[3];memcpy(saved,table+1,sizeof(saved));
    uint32_t first=0,last=ops->offscreen(&engine,&first);
    CHECK(first==32 && last==128 && resident_bound && normal_allocations==1 && resident_pin.ticket==88);
    CHECK(owner_pages==dma_pages+3 && resident_count==3 && engine.resident_pages==3);
    for(unsigned i=0;i<3;i++)CHECK(table[1+i]==((0x01200000u+i*4096u)|1u));
    struct fb_rect back={2,33,4,3};uint32_t pixels[12];for(unsigned i=0;i<12;i++)pixels[i]=0x123456u+i;
    CHECK(!ops->write_rect(&engine,&back,&back,pixels,4*4));
    for(unsigned y=0;y<3;y++)CHECK(!memcmp((uint8_t *)P2V(0x01200000u)+(1+y)*128+2*4,pixels+y*4,4*4));
    struct fb_rect gap={0,22,2,2};CHECK(ops->write_rect(&engine,&gap,&gap,pixels,16)==-EOPNOTSUPP);
    CHECK(!ops->flip(&engine,32,false) && mmio[0x70184/4]==4096);
    /* Register-only home can leave the old plane origin latched until
     * vblank. A failed latch wait must retain its live GGTT backing. */
    engine.scanout_previous_row=32;engine.scanout_row=0;engine.scanout_pending=true;
    resident_vblank_fail=true;int heap_claim=resident.claim;
    CHECK(ops->resident_release(&engine)==-ETIMEDOUT && resident_bound && !unpins);
    CHECK(mmio[0x70184/4]==4096 && engine.scanout_pending && resources[heap_claim].state!=RS_RELEASED);
    resident_vblank_fail=false;CHECK(!ops->resident_release(&engine) && resident_vblank_calls==2);
    CHECK(!memcmp(saved,table+1,sizeof(saved)) && !resident_bound && !resident_phys && !resident_saved);
    CHECK(!engine.resident_pages && !engine.resident_end && !engine.scanout_row && !mmio[0x70184/4]);
    CHECK(resources[heap_claim].state==RS_RELEASED && owner_pages==dma_pages && pins==2 && unpins==1);
    /* A pin refusal frees backing and the aperture claim before reporting
     * no rows. No PTE, even invalid software bits, changes. */
    pin_fail=true;first=99;CHECK(!ops->offscreen(&engine,&first) && !first);
    CHECK(!memcmp(saved,table+1,sizeof(saved)) && owner_pages==dma_pages && !resident_phys && !resident_bound);
    pin_fail=false;CHECK(!runtime_stop(&engine) && owner_pages==0 && pins==unpins);
    CHECK(!attempt_end(&filesystem));resident_fixture=false;
    puts("Intel resident GGTT: NORMAL/pin lifecycle, exact invalid PTE restore, glyph pixels, home, refusal cleanup PASS");
}
/* fx-writeproof (class audit of fx-hlmenu4, T23 upd13r boot 151): each
 * activation proves its own off-screen rows, and a failed proof stays
 * failed. (1) A 3D owner takes the rows (fbdev_render3d_prepare's
 * resident_release), binds its own GGTT pages there, the 2D owner stops
 * and a new activation starts in another layout once the 3D pages are
 * gone: the new lease gets its own rows, planned on its own frame, not the
 * extent answered while the 3D pages were bound. (2) A GGTT readback that
 * fails while the rows go back quarantines the engine and the aperture
 * claim and keeps every page: no later query publishes rows, and no write
 * lands outside the pinned pages (before: rows zeroed, resident_bound and
 * the claim kept, resident_write at clip->y-0 rows into the run). */
static void writeproof_restart(void)
{
    reset();resident_fixture=true;CHECK(!attempt_begin(&filesystem));
    const struct accel_ops *ops=start(&fb,NULL);CHECK(ops==&engine.ops && engine.active);
    engine.ops.sync=resident_idle_fixture;engine.ops.flip=resident_flip_fixture;
    engine.ops.wait_vblank=resident_vblank_fixture;resident_vblank_fail=false;
    uint32_t first=0,last=ops->offscreen(&engine,&first);
    CHECK(first==32 && last==128 && resident_bound);
    /* The 3D owner's turn: the 2D rows go back, then its pages are bound there. */
    CHECK(!ops->resident_release(&engine) && !resident_bound && !engine.resident_end);
    for(unsigned i=1;i<=3;i++)table[i]=(0x02000000u+i*4096u)|1u;
    first=0;last=ops->offscreen(&engine,&first);
    printf("TRACE fx-writeproof intel2d rows while the 3D pages are bound: first=%u end=%u\n",first,last);
    CHECK(first==128 && last==224);   /* the next invalid run, around the 3D pages */
    /* The 2D owner stops (a lease's mode set); the 3D owner unbinds its pages. */
    CHECK(!runtime_stop(&engine) && !resident_bound && !resident_phys && pins==unpins);
    for(unsigned i=1;i<=3;i++)table[i]=0;
    CHECK(!attempt_end(&filesystem));
    claims=pins=unpins=0;   /* the fixture counts claims and pins per activation; every earlier one is released */
    for(unsigned i=1;i<8;i++)CHECK(resources[i].state==RS_RELEASED || !resources[i].owner);
    /* The new layout: a taller frame whose second page is scanout (stolen, contiguous). */
    fb.height=40;fb.size=fb.pitch*fb.height;resources[0].end=fb.phys+fb.size;table[1]=0x08001001u;
    CHECK(!attempt_begin(&filesystem));
    ops=start(&fb,NULL);CHECK(ops==&engine.ops && engine.active && !engine.resident_end);
    engine.ops.sync=resident_idle_fixture;engine.ops.flip=resident_flip_fixture;
    engine.ops.wait_vblank=resident_vblank_fixture;
    first=0;last=ops->offscreen(&engine,&first);
    printf("TRACE fx-writeproof intel2d next activation rows: first=%u end=%u\n",first,last);
    /* Its own frame (5120 bytes: page 2 up) and its own wanted run (5 pages). */
    CHECK(first==64 && last==224 && resident_count==5);
    CHECK(!runtime_stop(&engine) && pins==unpins && owner_pages==0);
    CHECK(!attempt_end(&filesystem));
    /* (2) The failed readback. */
    reset();resident_fixture=true;CHECK(!attempt_begin(&filesystem));
    ops=start(&fb,NULL);CHECK(ops==&engine.ops && engine.active);
    engine.ops.sync=resident_idle_fixture;engine.ops.flip=resident_flip_fixture;
    engine.ops.wait_vblank=resident_vblank_fixture;
    first=0;last=ops->offscreen(&engine,&first);CHECK(first==32 && last==128 && resident_bound);
    int heap_claim=resident.claim;
    table[2]=0x0badf001u;   /* the run's GGTT entry is no longer the owner's page */
    CHECK(ops->resident_release(&engine)==-EIO);
    CHECK(engine.quarantined && resident_error && resident_bound && resident_phys && resident_saved && !unpins);
    CHECK(resources[heap_claim].state==RS_QUARANTINED && table[2]==0x0badf001u);
    first=99;CHECK(!ops->offscreen(&engine,&first) && !first && !resident_cpu(&engine,&first,&last,NULL));
    /* Row 120 of the heap: (120-0)*128 bytes from the run, past its 3 pages
     * where resident_first was zeroed and the band kept. */
    memset(P2V(0x01200000u),0x5a,4*4096u);
    struct fb_rect back={0,120,4,2};uint32_t pixels[8]={0};
    CHECK(ops->write_rect(&engine,&back,&back,pixels,16)==-EOPNOTSUPP);
    for(unsigned i=0;i<4*4096u;i++)CHECK(((uint8_t *)P2V(0x01200000u))[i]==0x5a);
    CHECK(ops->resident_release(&engine)==-EIO && resident_bound && !unpins);   /* kept failed */
    kpages_free(resident_saved,resident.bytes/4096u*sizeof(uint32_t));resident_saved=NULL;
    resident_fixture=false;
    puts("PASS fx-writeproof intel2d: a restart after a 3D owner held the GGTT run plans the next activation's own "
         "rows on its own frame; a failed GGTT readback while the rows go back quarantines and keeps them failed "
         "(no rows published again, no write past the pinned pages)");
}
int main(void)
{
    kms_authority_tests();
    module_records();
    reset(); reject_activation=true;
    CHECK(acquire(0,0xf0000000,MMIO_BYTES)==-EIO && !maps);
    CHECK(!release_all() && releases==1 && leases[0].handle<0);
    reject_activation=false;
    stolen_decode();
    reset(); CHECK(probe(&functions[1]) && eligible(&fb));
    CHECK(!claims && !files && !maps && !cfg_writes);
    const unsigned ids[]={0x3577,0x2562,0x3582,0x2572};
    for (unsigned i=0;i<4;i++) {
        reset(); functions[1].device=ids[i]; CHECK(probe(&functions[1]));
        CHECK(!eligible(&fb) && !strcmp(reason,"host_bridge_mismatch"));
    }
    reset(); functions[1].device=0x2782; CHECK(!probe(&functions[1]));
    reset(); functions[2]=functions[1]; functions[2].fn=1; count=3; CHECK(!eligible(&fb));
    reset(); functions[0].device=0x2590; CHECK(!eligible(&fb));
    reset(); functions[1].command=2; CHECK(!probe(&functions[1]));
    reset(); no_clflush=true; CHECK(!eligible(&fb));
    reset(); g_boot.flags=CBI_F_SAFE_MODE; CHECK(attempt_begin(&filesystem)==-ENODEV && !files && !claims);
    reset(); fb.generation++; CHECK(!eligible(&fb));
    reset(); marker_present=true; CHECK(attempt_begin(&filesystem) && blocked && !claims && !commits);
    reset(); marker_fail=true; CHECK(attempt_begin(&filesystem) && !marker_written && !claims);
    reset(); commit_fail=true; CHECK(attempt_begin(&filesystem) && !marker_written && closes==1);
    reset(); close_fail=true; CHECK(attempt_begin(&filesystem) && !marker_written && commits==1);
    reset(); CHECK(!attempt_begin(&filesystem) && marker_written && marker_present && commits==1);
    CHECK(!attempt_end(&filesystem) && !marker_written && !marker_present && commits==2);
    reset(); CHECK(!attempt_begin(&filesystem)); host_ifp=0;
    CHECK(!start(&fb,0) && !claims && !allocations);
    reset(); CHECK(!attempt_begin(&filesystem)); table[32767]=0x08010001;
    CHECK(!start(&fb,0) && !probe_calls && allocations==1 && frees==25 && pins==1 && unpins==1);
    CHECK(releases==4 && revokes==3 && !owner_pages);
    reset(); CHECK(!attempt_begin(&filesystem)); pin_fail=true;
    CHECK(!start(&fb,0) && !probe_calls && allocations==1 && frees==25 && !pins && releases==3);
    reset(); CHECK(!attempt_begin(&filesystem)); mmio[0x70184/4]=4096;
    CHECK(!start(&fb,0) && !allocations && !probe_calls && releases==3);
    reset(); CHECK(!attempt_begin(&filesystem));
    CHECK(!start(&fb,0) && probe_calls==1 && frees==25 && unpins==1 && releases==4 && !dma_phys);
    CHECK(!mmio[0x203c/4] && !table[32767] && !fallback());
    quarantine("test"); CHECK(!eligible(&fb) && attempt_begin(&filesystem));
    reset(); CHECK(!attempt_begin(&filesystem)); mmio[0x2098/4]=0;
    CHECK(!start(&fb,0) && !probe_calls && !mmio[0x203c/4] && frees==25 && unpins==1);
    reset();
    CHECK(intel2d_gen2_driver.framebuffer_bar==0 && intel2d_gen3_driver.framebuffer_bar==2);
    CHECK(intel2d_gen2_driver.unbind_ready==intel_i915_unbind_ready &&
        intel2d_gen3_driver.unbind_ready==intel_i915_unbind_ready);     /* fx-intelops round 11 */
    CHECK(!strcmp(intel2d_gen3_driver.id,"intel2d") &&
        !strcmp(intel2d_gen3_driver.name,"Intel integrated graphics"));
    bool ready, used; const char *why;
    CHECK(summary(&ready,&used,&why) && !ready && !used);
    engine.active=true; engine.operations=1;
    CHECK(summary(&ready,&used,&why) && ready && used);
    intel_engine_quarantine(&engine,"completion_timeout");
    CHECK(summary(&ready,&used,&why) && !ready && !strcmp(why,"completion_timeout"));
    engine.mapped=true; engine.cpu_safe=false;
    CHECK(release_all()==-EIO && !frees && !unpins && !releases && !revokes);
    CHECK(!cfg_writes);
    for (unsigned which=0;which<4;which++) for (unsigned small=0;small<2;small++) {
        static const uint16_t gen2_ids[]={0x2562,0x3582,0x3577,0x2572};
        uint16_t id=gen2_ids[which];
        gen2_reset(id,small!=0);
        CHECK(probe(&functions[1]) && eligible(&fb) && !maps && !files && !claims);
        CHECK(!attempt_begin(&filesystem) && marker_written);
        CHECK(!start(&fb,0) && probe_calls==1 && frees==25 && unpins==1 && releases==4);
        CHECK(aperture==(small ? 64u<<20 : 128u<<20) && gtt_bytes==(small ? 0x10000u : 0x20000u));
        CHECK(stolen_start==0x09700000u && stolen_end==0x09f00000u && !wbinvd_calls);
        CHECK(!mmio[0x203c/4] && !cfg_writes && !owner_pages);
        CHECK(!attempt_end(&filesystem) && !marker_present);
        gen2_reset(id,small!=0); CHECK(!attempt_begin(&filesystem));
        host_ggc|=15u<<20;
        CHECK(!start(&fb,0) && !claims && !allocations);
        gen2_reset(id,small!=0); CHECK(!attempt_begin(&filesystem));
        table[(small ? 16384u : 32768u)-1]|=1u;
        CHECK(!start(&fb,0) && !probe_calls && pins==1 && unpins==1 && releases==4);
        gen2_reset(id,small!=0); CHECK(!attempt_begin(&filesystem));
        mmio[0x210c/4]=1; /* foreign secondary ring must remain untouched */
        CHECK(!start(&fb,0) && !probe_calls && !cfg_writes && !mmio[0x203c/4]);
    }
    gen2_reset(0x3582,false); count=2; CHECK(!eligible(&fb));
    gen2_reset(0x2562,false); CHECK(!attempt_begin(&filesystem)); host_tseg=1u<<16;
    CHECK(!start(&fb,0) && !claims);
    gen2_reset(0x3582,false); CHECK(!attempt_begin(&filesystem)); host_drb=128u<<24;
    CHECK(!start(&fb,0) && !claims);
    gen2_reset(0x2562,false); exercise_publish=true; CHECK(!attempt_begin(&filesystem));
    CHECK(!start(&fb,0) && probe_calls==1 && wbinvd_calls==1 && unpins==1 && releases==4);
    gen2_reset(0x3582,false); exercise_publish=true; CHECK(!attempt_begin(&filesystem));
    CHECK(!start(&fb,0) && probe_calls==1 && wbinvd_calls==1 && unpins==1 && releases==4);
    /* 3d=probe no longer reserves a boot-time window (decision 2): the same
     * 25 pages, the same start as an ordinary boot, every gen2 chip. */
    static const uint16_t probe_ids[]={0x3582,0x2562,0x3577,0x2572};
    for (unsigned i=0;i<ARRAY_SIZE(probe_ids);i++) {
        gen2_reset(probe_ids[i],false); strcpy(g_boot.options,"3d=probe");
        CHECK(!attempt_begin(&filesystem));
        CHECK(!start(&fb,0) && probe_calls==1 && allocations==1 && frees==25 && unpins==1 && releases==4);
        CHECK(!pte_allocation && !mmio[0x203c/4] && !cfg_writes);
    }
    resident_lifecycle();writeproof_restart();gen3_round5();
    printf("intel2d adapter: PASS (probe, ownership, marker, rollback, UI identity, pinned unsafe guard, 830M/865G stolen decode, no boot-time 3D window; round 5: gen3 chips, aperture from the BAR, the bus page for the flush page, gen3 platform view and lease bounds)\n");
    return 0;
}
