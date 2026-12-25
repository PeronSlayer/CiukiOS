/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 4: the kernel's linuxdrm platform
 * (src/kernel/drivers/video/linuxdrm/kernel.c) on a fake PMM, ledger and
 * linear map: allocations by size class with the header that lets free tell
 * them apart, DMA runs below the mask, inside the linear map, write-back
 * only, charged to MM_DMA, pinned until freed and zeroed; refusals give
 * everything back; a pin the ledger keeps keeps its pages; ISA-DMA masks
 * take the constrained zone; interrupts are the polled mode (N9); the
 * layer is initialised once and a failed initialisation can be retried.
 * fx-gpuplat round 5 (the unified platform, doc 14.1): memory types through
 * the direct map, vmap with the pages' own type, a run freed while not
 * write-back is retained, unmap revokes client mappings, the routed-line
 * service of a display owner, and the client-mapping hooks over a fake
 * process address space. */
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/cpu.h>
#undef irq_save /* the test invokes the platform callback with a context */
#include <ciuki/ledger.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <ciuki/acpi_nodes.h>
#include <ciuki/registry.h>
#include <ciuki/backlight.h>
#include "src/kernel/drivers/video/linuxdrm/adapter.h"
#include "src/kernel/drivers/video/linuxdrm/kernel.h"
#include "src/kernel/drivers/video/historical/dma_pool.h"
#include <ciuki/power_source.h>
#include "src/kernel/drivers/video/linuxdrm/stolen_rule.h"
#include <ciuki/registry.h>
#include <ciuki/display_driver.h>   /* fx-gpunv review r1: display_stolen_memory (linuxdrm/stolen_kernel.c) */
#ifdef LDK_TEST_PCMCIA
/* The second (i686) build links the PC Card port's kernel platform
 * (drivers/pcmcia/kernel_platform.c) for its pcp_space_busy, the CardBus
 * window allocator's view of the system's memory space. */
#include "src/kernel/drivers/pcmcia/platform.h"
struct task;
struct task *g_current;   /* the port's only data reference the fixture does not define otherwise */
#endif

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* ---- the fixture's physical memory: 256 pages from 16 MiB, 32 ISA pages
 * from 1 MiB, one page past the linear map ---- */
#define POOL_BASE 0x01000000u
#define POOL_PAGES 256u
#define ISA_BASE 0x00100000u
#define ISA_PAGES 32u
#define HIGH_PAGE 0x40000000u
/* The real direct map preserves 64 KiB bus/CPU alignment for the historical
 * pool's subruns too. Model that property, not a linker-chosen byte address. */
_Alignas(65536) static unsigned char pool[POOL_PAGES * 4096];
_Alignas(65536) static unsigned char isa[ISA_PAGES * 4096];
_Alignas(4096) static unsigned char high[4096];
static bool used[POOL_PAGES], isa_used[ISA_PAGES], high_used;
static unsigned frees, owned_frees, claims_dma, releases_dma, pins, unpins, irq_depth;
static int pin_error, unpin_error, alias_refuse, high_next, contig_fail, init_error, inits;
static const struct linuxdrm_platform *installed;
volatile uint64_t g_ticks = 5;
uint64_t g_tsc_per_ms;
struct ciuki_boot_info g_boot;
static unsigned char dmi_bios[65536], dmi_high[8192];
static unsigned dmi_maps, dmi_unmaps;
static bool dmi_map_fail;

void *ldk_test_p2v(uint32_t p)
{
    if (p >= 0xf0000 && p < 0x100000) return dmi_bios + (p - 0xf0000);
    if (p >= POOL_BASE && p < POOL_BASE + sizeof(pool)) return pool + (p - POOL_BASE);
    if (p >= ISA_BASE && p < ISA_BASE + sizeof(isa)) return isa + (p - ISA_BASE);
    if (p == HIGH_PAGE) return high;
    CHECK(0);
    return NULL;
}
uint32_t ldk_test_irq_save(void) { return irq_depth++; }
void ldk_test_irq_restore(uint32_t f) { CHECK(irq_depth == f + 1); irq_depth = f; }

static uint32_t take(bool *map, unsigned count, uint32_t base, uint32_t pages, uint32_t alignment)
{
    for (unsigned i = 0; i + pages <= count; i++) {
        if (((base / 4096u + i) & (alignment - 1)) != 0) continue;
        bool free_run = true;
        for (unsigned j = 0; j < pages; j++) if (map[i + j]) free_run = false;
        if (!free_run) continue;
        for (unsigned j = 0; j < pages; j++) map[i + j] = true;
        return base + i * 4096u;
    }
    return 0;
}
uint32_t pmm_alloc_contig(uint32_t pages)
{
    return pmm_alloc_contig_aligned(pages, 1);
}
uint32_t pmm_alloc_contig_aligned(uint32_t pages, uint32_t alignment)
{
    if (contig_fail) return 0;
    if (high_next) { high_next = 0; CHECK(pages == 1 && !high_used); high_used = true; return HIGH_PAGE; }
    uint32_t p = take(used, POOL_PAGES, POOL_BASE, pages, alignment);
    if (p) memset(ldk_test_p2v(p), 0xa5, (size_t)pages * 4096u);   /* never zeroed by the PMM */
    return p;
}
uint32_t pmm_alloc_dma_run(uint32_t pages, uint32_t alignment)
{
    CHECK(alignment && !(alignment & (alignment - 1)));
    uint32_t p = take(isa_used, ISA_PAGES, ISA_BASE, pages, alignment);
    if (p) memset(ldk_test_p2v(p), 0x5a, (size_t)pages * 4096u);
    return p;
}
static void give(uint32_t p)
{
    if (p == HIGH_PAGE) { CHECK(high_used); high_used = false; return; }
    if (p >= ISA_BASE && p < ISA_BASE + sizeof(isa)) { CHECK(isa_used[(p - ISA_BASE) / 4096]); isa_used[(p - ISA_BASE) / 4096] = false; return; }
    CHECK(p >= POOL_BASE && p < POOL_BASE + sizeof(pool) && used[(p - POOL_BASE) / 4096]);
    used[(p - POOL_BASE) / 4096] = false;
}
void pmm_free(uint32_t p) { frees++; give(p); }
void pmm_free_owned(uint32_t p, enum mm_owner owner) { CHECK(owner == MM_DMA); owned_frees++; give(p); }
uint32_t pmm_total_usable(void) { return 4096; }
void ledger_move(uint32_t phys, uint32_t pages, enum mm_owner from, enum mm_owner to)
{
    (void)phys;
    if (from == MM_KERNEL && to == MM_DMA) claims_dma += pages;
    else if (from == MM_DMA && to == MM_KERNEL) releases_dma += pages;
    else CHECK(0);
}
/* fx-radeonops round after the final round: stolen_memory asks for an
 * uncached-only range; the DMA runs ask for write-back (0). */
static unsigned stolen_alias_calls; static bool stolen_alias_refuse;
bool vmm_cache_alias_ok(uint32_t physical, uint32_t bytes, uint32_t flags)
{
    if (flags == (PTE_PCD | PTE_PWT)) { stolen_alias_calls++; return !stolen_alias_refuse; }
    (void)bytes; CHECK(!flags); return !(alias_refuse && physical == (uint32_t)alias_refuse);
}
/* The boot map and the memory manager's page answer (pmm.c pmm_is_reserved). */
struct ciuki_boot_info g_boot;
static uint32_t pmm_lent_page = UINT32_MAX; static unsigned reserved_questions;
bool pmm_is_reserved(uint32_t phys) { reserved_questions++; return phys != pmm_lent_page; }
/* Review r2 finding 1: the resource registry (core/registry.c claim: an
 * overlap with a live claim of the same type is refused) and the PCI
 * inventory with its sized BARs, as stolen_memory and pcp_space_busy read
 * them. */
#define FAKE_RES 8
static struct resource fake_res[FAKE_RES];
static unsigned fake_nres;
int registry_claim(enum res_type type, uint32_t start, uint32_t end, const char *owner, bool share)
{
    CHECK(!share && end > start && owner);
    for (unsigned i = 0; i < fake_nres; i++)
        if (fake_res[i].type == type && fake_res[i].state != RS_RELEASED && start < fake_res[i].end &&
            fake_res[i].start < end) return -EINVAL;
    CHECK(fake_nres < FAKE_RES);
    fake_res[fake_nres] = (struct resource){.type = type, .start = start, .end = end, .owner = owner,
                                            .generation = 1, .state = RS_CLAIMED};
    return (int)fake_nres++;
}
unsigned registry_count(void) { return fake_nres; }
const struct resource *registry_get(unsigned i) { return i < fake_nres ? &fake_res[i] : NULL; }
static struct pci_func fake_pci[2];
static uint32_t fake_bar_bytes[2][6], fake_bar_flags[2][6];
static unsigned fake_npci;
static bool stolen_pci_inventory;
uint32_t pci_bar_bytes(const struct pci_func *f, unsigned bar)
{
    unsigned i = (unsigned)(f - fake_pci);
    CHECK(i < fake_npci && bar < PCI_BAR_SLOTS);
    return bar < 6 ? fake_bar_bytes[i][bar] : 0;
}
uint32_t pci_bar_flags(const struct pci_func *f, unsigned bar)
{
    unsigned i = (unsigned)(f - fake_pci);
    CHECK(i < fake_npci && bar < PCI_BAR_SLOTS);
    return bar < 6 ? fake_bar_flags[i][bar] : 0;
}
void display_test_stolen_reset(void);
static void stolen_reset(void)
{
    stolen_pci_inventory = true;
    display_test_stolen_reset();
    memset(fake_res, 0, sizeof(fake_res)); fake_nres = 0;
    memset(fake_pci, 0, sizeof(fake_pci)); memset(fake_bar_bytes, 0, sizeof(fake_bar_bytes));
    memset(fake_bar_flags, 0, sizeof(fake_bar_flags)); fake_npci = 0;
}
uint32_t vmm_kernel_pte(uint32_t va)
{
    uint32_t p = va - KERNEL_VBASE;
    return p >= 0xf0000 && p < 0x100000 ? p | PTE_P : 0;
}
const void *vmm_map_physical_ro(uint32_t physical, uint32_t bytes)
{
    CHECK(physical >= 0x90000000u && (uint64_t)physical + bytes <= 0x90002000ull);
    dmi_maps++;
    return dmi_map_fail ? NULL : dmi_high + (physical - 0x90000000u);
}
void vmm_revoke_mmio(void *p, uint32_t bytes)
{
    CHECK(p >= (void *)dmi_high && p < (void *)(dmi_high + sizeof(dmi_high)) && bytes);
    dmi_unmaps++;
}
/* fx-intelops final round: the MMIO region's write-back windows of
 * firmware memory (vmm_map_mmio, never given back) and the kernel ACPI
 * video's facts. */
_Alignas(4096) static unsigned char fw_window[4 * 4096];
static unsigned fw_window_maps;
static uint32_t fw_window_phys, fw_window_bytes;
void *vmm_map_mmio(uint32_t phys, uint32_t bytes, bool uncached)
{
    CHECK(!uncached && !(phys & 4095) && bytes && !(bytes & 4095) && bytes <= sizeof(fw_window));
    fw_window_maps++; fw_window_phys = phys; fw_window_bytes = bytes;
    return fw_window;
}
static unsigned video_caps;
unsigned fw_video_caps(void) { return video_caps; }
/* fx-intelops round 2: the kernel's ACPI device nodes (acpi/video.c) and
 * PCI list (core/registry.c) as fixtures, and the task's sleep. */
static int nodes_pending;               /* -EAGAIN answers before the inventory settles; < 0: never */
static bool still_pending(int *count) { if (*count < 0) return true; if (!*count) return false; --*count; return true; }
static unsigned settle_polls, sleeps, slept_ms;
void task_sleep_ms(uint32_t ms) { sleeps++; slept_ms += ms; }
int acpi_nodes_count(unsigned *nodes, unsigned *wmi)
{
    settle_polls++;
    if (still_pending(&nodes_pending)) return -EAGAIN;
    *nodes = 2; *wmi = 1;
    return 0;
}
static const char root_cids[][32] = {"PNP0A03"};
int acpi_node_get(unsigned i, struct acpi_node *n)
{
    if (i >= 2) return -EINVAL;
    *n = i ? (struct acpi_node){.path = "\\_SB_.PCI0.GFX0", .parent = 1, .methods = ACPI_NODE_M_DSM, .adr = 0x20000,
                                .flags = ACPI_NODE_DEVICE | ACPI_NODE_ADR | ACPI_NODE_PRESENT | ACPI_NODE_ENABLED}
           : (struct acpi_node){.path = "\\_SB_.PCI0", .hid = "PNP0A08", .cid = root_cids, .cid_count = 1, .bbn = 3,
                                .flags = ACPI_NODE_DEVICE | ACPI_NODE_ROOT_BRIDGE | ACPI_NODE_PRESENT | ACPI_NODE_ENABLED};
    return 0;
}
int acpi_wmi_block_get(unsigned i, struct acpi_wmi_block *b)
{
    if (i) return -EINVAL;
    *b = (struct acpi_wmi_block){.node = 0, .object_id = {'A', 'B'}, .instance_count = 2, .flags = 2};
    for (unsigned k = 0; k < 16; k++) b->guid[k] = (uint8_t)(k + 1);
    return 0;
}
static int request_busy, result_pending;   /* answers before the slot frees / the worker answers; < 0: never */
static unsigned requests, results, cancels;
static uint32_t cancelled;
int acpi_node_request(unsigned index, const char method[4], const void *args, size_t bytes, unsigned nargs,
                      size_t object_size, uint32_t *ticket)
{
    requests++;
    if (still_pending(&request_busy)) return -EBUSY;
    if (index > 1) return -EINVAL;
    CHECK(!memcmp(method, "_DSM", 4) && args && bytes == 64 && nargs == 2 && object_size == 24);
    *ticket = 77;
    return 0;
}
int acpi_node_result(uint32_t ticket, uint32_t *status, void *out, size_t bytes, size_t *used)
{
    results++;
    CHECK(ticket == 77);
    if (still_pending(&result_pending)) return -EINPROGRESS;
    *status = 0x3003;
    *used = 4;
    if (bytes < 4) return -ENOSPC;
    memcpy(out, "done", 4);
    return 0;
}
void acpi_node_cancel(uint32_t ticket) { cancels++; cancelled = ticket; }
static struct pci_func pci_list[2] = {
    {.bus = 0, .dev = 2, .fn = 1, .vendor = 0x8086, .device = 0x3582, .class_code = 3, .subclass = 0x80, .prog_if = 1},
    {.bus = 0, .dev = 0x1e, .fn = 0, .vendor = 0x8086, .device = 0x2448, .class_code = 6, .subclass = 4, .header_type = 0x81},
};
static int bridge_secondary = 2;
unsigned pci_count(void) { return stolen_pci_inventory ? fake_npci : 2; }
const struct pci_func *pci_get(unsigned i)
{
    if (stolen_pci_inventory) return i < fake_npci ? &fake_pci[i] : NULL;
    return i < 2 ? &pci_list[i] : NULL;
}
int pci_bridge_secondary(unsigned i) { CHECK(i == 1); return bridge_secondary; }
int mm_pin(struct mm_pin *pin)
{
    CHECK(pin->generation == 1 && pin->pages && pin->alignment >= pin->pages * 4096 &&
          !(pin->alignment & (pin->alignment - 1)) &&
          !((pin->first_pfn * 4096) & (pin->alignment - 1)) && pin->direction == MM_PIN_BIDIRECTIONAL);
    if (pin_error) return pin_error;
    pins++; pin->ticket = pins; return 0;
}
int mm_unpin(struct mm_pin *pin, uint32_t generation)
{
    CHECK(generation == 1 && pin->ticket);
    if (unpin_error) return unpin_error;
    unpins++; return 0;
}
/* the small heap and its failures */
static unsigned heap_live;
void *(kmalloc)(size_t n) { CHECK(n <= KHEAP_MAX_REQUEST); heap_live++; return malloc(n); }
void *(kzalloc)(size_t n) { CHECK(n <= KHEAP_MAX_REQUEST); heap_live++; return calloc(1, n); }

/* ---- fx-gpuplat round 5: the direct map's memory types (core/vmm.c) ---- */
static uint32_t pool_type[POOL_PAGES], isa_type[ISA_PAGES];
static unsigned caching_calls, vmaps, vunmaps;
static int caching_error;
static uint32_t *type_slot(uint32_t p)
{
    if (p >= POOL_BASE && p < POOL_BASE + sizeof(pool)) return &pool_type[(p - POOL_BASE) / 4096];
    if (p >= ISA_BASE && p < ISA_BASE + sizeof(isa)) return &isa_type[(p - ISA_BASE) / 4096];
    CHECK(0);
    return NULL;
}
uint32_t ldk_test_direct_type(uint32_t p) { return *type_slot(p); }
/* Round 6 (N7): whether PAT index 1 is write-combining (mtrr.c); the
 * fixture's CPU has PAT unless a case clears it. */
static bool cpu_pat = true;
bool mtrr_pat_write_combining(void) { return cpu_pat; }
/* fx-patwc round 2: an Intel family 6 model < 15 part (mtrr.c), where
 * mtrr_pat_write_combining is false too. */
static bool cpu_erratum;
bool mtrr_pat_wc_erratum(void) { return cpu_erratum; }
/* fx-patwc: core/mtrr.c mtrr_phys_wc_add/del (Linux arch_phys_wc_add/del),
 * as the kernel answers: 0 with PAT WC, a handle >= 1000 or a refusal. */
static int phys_wc_answer;
static unsigned phys_wc_adds, phys_wc_dels;
static uint32_t phys_wc_base, phys_wc_bytes;
static int phys_wc_deleted;
int mtrr_phys_wc_add(uint32_t phys, uint32_t bytes)
{ phys_wc_adds++; phys_wc_base = phys; phys_wc_bytes = bytes; return cpu_pat ? 0 : phys_wc_answer; }
/* Round 2 (F5): true when the handle named a live use. */
static bool phys_wc_del_answer = true;
bool mtrr_phys_wc_del(int handle) { phys_wc_dels++; phys_wc_deleted = handle; return phys_wc_del_answer; }
/* PAT index 1 is WC (mtrr.c): PWT; without PAT WC: PCD (UC-); UC: PCD|PWT;
 * WB: 0 (vmm_cache_pte). */
uint32_t vmm_cache_pte(int mode)
{ return mode == 2 ? PTE_PCD | PTE_PWT : mode == 1 ? (cpu_pat ? PTE_PWT : PTE_PCD) : 0; }
int vmm_direct_caching(uint32_t phys, uint32_t pages, uint32_t cache)
{
    caching_calls++;
    if (caching_error) return caching_error;
    for (uint32_t i = 0; i < pages; i++) *type_slot(phys + i * 4096u) = cache;
    return 0;
}
static unsigned char vmap_area[8 * 4096];
void *vmm_vmap(const uint32_t *frames, uint32_t count, uint32_t cache)
{
    for (uint32_t i = 0; i < count; i++) if (*type_slot(frames[i]) != cache) return NULL;   /* no mixed alias */
    vmaps++;
    return vmap_area;
}
void vmm_vunmap(void *mapping, uint32_t count) { CHECK(mapping == vmap_area && count); vunmaps++; }
/* fx-r300 round 8 (D24): core/vmm.c's device-memory ioremap, faked: one
 * area, its last request kept; an uncached alias at 0xe0100000 makes a
 * write-combining request uncached, as the kernel's memtype rule does. */
static unsigned char ioremap_area[4 * 4096];
static struct { uint32_t phys, bytes; int mode, live; unsigned maps, unmaps; } kio;
void *vmm_ioremap(uint32_t phys, uint32_t bytes, int mode, int *applied)
{
    CHECK(mode == 1 || mode == 2);
    if (kio.live || bytes > sizeof(ioremap_area) - (phys & 4095u)) return NULL;
    kio.phys = phys; kio.bytes = bytes; kio.mode = mode; kio.live = 1; kio.maps++;
    *applied = phys >= 0xe0100000u && phys < 0xe0101000u ? 2 : mode;
    return ioremap_area + (phys & 4095u);
}
void vmm_iounmap(void *mapping, uint32_t bytes)
{
    CHECK(kio.live && mapping == ioremap_area + (kio.phys & 4095u) && bytes == kio.bytes);
    kio.live = 0; kio.unmaps++;
}

/* ---- the adapter's side of client mappings (adapter.c), faked ---- */
static const void *revoked_space;
static uint64_t revoked_offset, revoked_bytes;
void linuxdrm_ciuki_revoke(const void *space, uint64_t offset, uint64_t bytes)
{ revoked_space = space; revoked_offset = offset; revoked_bytes = bytes; }
static struct { int dummy; } adapter_map;
static uint32_t map_frames[4];
static unsigned map_released, faults_locked;
static bool locked;
uint32_t linuxdrm_ciuki_map_frame(const struct linuxdrm_ciuki_map *m, uint32_t index)
{ CHECK(m == (void *)&adapter_map && index < 4); return map_frames[index]; }
int linuxdrm_ciuki_fault(struct linuxdrm_ciuki_map *m, uint32_t index, uint32_t *frame)
{
    CHECK(m == (void *)&adapter_map && locked);
    faults_locked++;
    if (index >= 4) return -EFAULT;
    map_frames[index] = (0x2000000u + index * 4096u) | 1u | LINUXDRM_CIUKI_FRAME_VALID;
    *frame = map_frames[index];
    return 0;
}
void linuxdrm_ciuki_map_released(struct linuxdrm_ciuki_map *m) { CHECK(m == (void *)&adapter_map && locked); map_released++; }
int w32_render3d_locked(int (*fn)(void *), void *arg)
{
    CHECK(!locked);
    locked = true;
    int e = fn(arg);
    locked = false;
    return e;
}
/* ---- the process and its address space (proc/uaddr.c), faked ---- */
static struct { int dummy; } ua_a, ua_b;
#define space_a ((struct uaddr *)&ua_a)
#define space_b ((struct uaddr *)&ua_b)
static struct process proc_a, proc_b, *current_proc;
struct process *proc_current(void) { return current_proc; }
static struct ua_shared area;
static unsigned area_refs, area_maps, area_unmaps, area_revokes;
static uint32_t area_prot, area_max, last_revoke_base, last_revoke_bytes;
static int map_shared_error;
int32_t ua_map_shared(struct uaddr *u, uint32_t bytes, uint32_t prot, uint32_t maximum, const struct ua_shared *shared)
{
    CHECK(u == space_a && bytes && !(bytes & 4095) && shared->fault && shared->page);
    if (map_shared_error) return map_shared_error;
    area = *shared;
    area_prot = prot; area_max = maximum;
    area.retain(area.object);          /* the extent's reference */
    area_refs++;
    area_maps++;
    return 0x50000000;
}
int ua_revoke_shared(struct uaddr *u, uint32_t base, uint32_t bytes, const void *object)
{
    CHECK(u == space_a && object == area.object);
    area_revokes++;
    last_revoke_base = base; last_revoke_bytes = bytes;
    return 0;
}
int ua_munmap(struct uaddr *u, uint32_t base, uint32_t bytes)
{
    CHECK(u == space_a && base == 0x50000000u && bytes == 2 * 4096u && area_refs);
    area_unmaps++;
    area_refs--;
    area.release(area.object);         /* the last reference: map_released under the reservation */
    return 0;
}
void kfree(void *p) { if (p) { heap_live--; free(p); } }
/* ---- fx-i915 round 9: user memory (proc/uaddr.c long-lived pins) and the
 * layer's notifications, faked ---- */
struct ua_user_pin { uint32_t pages; struct uaddr *u; };
static struct ua_user_pin upin;
static unsigned upins, uunpins, uplain_calls, invalidations, releases;
static int upin_error;
static uint32_t watched, inv_pid, inv_base, inv_end;
static ua_user_notifier notifier;
struct process *proc_find(uint32_t pid)
{
    if (proc_a.pid && pid == proc_a.pid) return &proc_a;
    if (proc_b.pid && pid == proc_b.pid) return &proc_b;
    return NULL;
}
int ua_user_pin(struct uaddr *u, uint32_t base, uint32_t pages, bool write, uint32_t *phys, struct ua_user_pin **out)
{
    CHECK(u == space_a && base == 0x60000000u && write && pages == 2);
    if (upin_error) return upin_error;
    for (uint32_t i = 0; i < pages; i++) phys[i] = POOL_BASE + (8 + i) * 4096u;
    upin = (struct ua_user_pin){ pages, u };
    upins++;
    *out = &upin;
    return 0;
}
void ua_user_unpin(struct ua_user_pin *pin) { CHECK(pin == &upin && upin.pages == 2); uunpins++; }
int ua_user_plain(struct uaddr *u, uint32_t base, uint32_t bytes)
{
    uplain_calls++;
    return u == space_a && base == 0x60000000u && bytes == 8192u;
}
void ua_set_user_notifier(ua_user_notifier fn) { notifier = fn; }
uint32_t linuxdrm_user_watched(void) { return watched; }
int linuxdrm_user_invalidate(uint32_t pid, linuxdrm_u64 start, linuxdrm_u64 end)
{
    CHECK(locked);
    invalidations++; inv_pid = pid; inv_base = (uint32_t)start; inv_end = (uint32_t)end;
    return 0;
}
int linuxdrm_user_release(uint32_t pid) { CHECK(locked); releases++; inv_pid = pid; return 0; }
static char last_log[200];
static unsigned klogs;
#define klog_last last_log
void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vsnprintf(last_log, sizeof(last_log), fmt, ap); va_end(ap);
    klogs++;
}
int udelay(uint32_t us) { (void)us; return 0; }
/* fx-intelops round 2, addendum 2: the kernel service (core/backlight.c)
 * and the layer seam the published class device goes through. */
static struct backlight_method bl_method;
static unsigned bl_registers, bl_reports, bl_unregisters, bl_wakes, bl_requests;
static uint32_t bl_value, bl_req_value, bl_req_tag, bl_unregistered;
static bool bl_requested;
static int bl_error, bl_register_answer, bl_request_answer;
int backlight_register(const struct backlight_method *m) { bl_registers++; bl_method = *m; return bl_register_answer; }
void backlight_report(uint32_t which, uint32_t value, bool requested, int error)
{
    CHECK(which == CIUKI_BACKLIGHT_NATIVE);
    bl_reports++; bl_value = value; bl_requested = requested; bl_error = error;
}
void backlight_unregister(uint32_t which) { bl_unregisters++; bl_unregistered = which; }
void display_worker_wake(void) { bl_wakes++; }
int linuxdrm_backlight_request(uint32_t brightness, uint32_t tag)
{
    bl_requests++; bl_req_value = brightness; bl_req_tag = tag;
    return bl_request_answer;
}
void kpreempt_point(void) { }
/* fx-radeonops final round: the kernel's power-source record
 * (core/power_source.c power_source_snapshot, a cache copy). */
static struct power_source_snapshot power_record;
void power_source_snapshot(struct power_source_snapshot *out) { *out = power_record; }
int linuxdrm_init(const struct linuxdrm_platform *p)
{
    inits++;
    if (init_error) return init_error;
    installed = p;
    return 0;
}

/* ---- the routed-line service (irq_kernel.c's role), faked ---- */
static struct route { unsigned attaches, detaches; int attach_answer, detach_answer; uint32_t line; } rt;
static int route_attach(void *ctx, uint32_t irq)
{
    CHECK(ctx == &rt);
    rt.attaches++;
    if (!rt.attach_answer) rt.line = irq;
    return rt.attach_answer;
}
static int route_detach(void *ctx, uint32_t irq)
{
    CHECK(ctx == &rt && irq == rt.line);
    rt.detaches++;
    if (!rt.detach_answer) rt.line = 0;
    return rt.detach_answer;
}

/* Round 6: firmware_kernel.c (its own test, linuxdrm_firmware_kernel_test.c):
 * the platform names it; the fixture answers no file. */
int linuxdrm_kernel_firmware(void *ctx, const char *name, const void **data, size_t *bytes, void **cookie)
{
    (void)ctx; (void)name; *data = NULL; *bytes = 0; *cookie = NULL;
    return -ENOENT;
}
void linuxdrm_kernel_firmware_release(void *ctx, void *cookie) { (void)ctx; (void)cookie; }
/* fx-r300 round 8: the AGP seam (agp_kernel.c, its own test), by identity. */
const struct linuxdrm_agp linuxdrm_kernel_agp = {0};
static uint32_t agp_holder;
unsigned linuxdrm_kernel_agp_references(uint32_t lo,uint32_t hi) { return agp_holder && agp_holder>=lo && agp_holder<hi; }

/* Round 6: irq_kernel.c's default route (the active device's owner
 * function through the DRI1 core), faked: NULL unless a test installs one. */
static const struct linuxdrm_platform *default_route;
static unsigned default_asks;
static uint32_t default_irq;
const struct linuxdrm_platform *linuxdrm_kernel_irq_default(uint32_t irq)
{
    default_asks++;
    default_irq = irq;
    return default_route;
}

static void reset(void)
{
    memset(used, 0, sizeof(used)); memset(isa_used, 0, sizeof(isa_used)); high_used = false;
    frees = owned_frees = claims_dma = releases_dma = pins = unpins = 0;
    pin_error = unpin_error = alias_refuse = high_next = contig_fail = 0;
}
static unsigned pool_used(void) { unsigned n = 0; for (unsigned i = 0; i < POOL_PAGES; i++) n += used[i]; return n; }

/* fx-radeonops round after the final round (lead decision 2026-12-19,
 * row 4): the integrated frame buffer rule (stolen_rule.h) on E820 maps of
 * the kind IGP laptops report, then the kernel hook over g_boot. */
#define MIB (1024u * 1024u)
static const struct ciuki_e820 igp_reserved[] = {   /* 256 MiB, 32 MiB UMA listed reserved */
    {0, 0x9fc00, 1, 1}, {0x9fc00, 0x400, 2, 1}, {0xe0000, 0x20000, 2, 1},
    {0x100000, 0x0dff0000 - 0x100000, 1, 1}, {0x0dff0000, 0xf000, 3, 1}, {0x0dfff000, 0x1000, 4, 1},
    {0x0e000000, 32 * MIB, 2, 1}, {0xfec00000, 0x1000, 2, 1}, {0xfee00000, 0x1000, 2, 1}, {0xffb80000, 0x480000, 2, 1},
};
static const struct ciuki_e820 igp_unlisted[] = {   /* the same machine, the UMA range left out */
    {0, 0x9fc00, 1, 1}, {0x9fc00, 0x400, 2, 1}, {0xe0000, 0x20000, 2, 1},
    {0x100000, 0x0dff0000 - 0x100000, 1, 1}, {0x0dff0000, 0xf000, 3, 1}, {0x0dfff000, 0x1000, 4, 1},
    {0xfec00000, 0x1000, 2, 1}, {0xffb80000, 0x480000, 2, 1},
};
static const struct ciuki_e820 igp_partial[] = {    /* 16 MiB reserved, the rest beyond the top */
    {0x100000, 0x0dff0000 - 0x100000, 1, 1}, {0x0dff0000, 0x10000, 3, 1}, {0x0e000000, 16 * MIB, 2, 1},
};
static const struct ciuki_e820 igp_overlap[] = {    /* RAM listed over the UMA, a reserved entry on top */
    {0x100000, 0x10000000 - 0x100000, 1, 1}, {0x0e000000, 32 * MIB, 2, 1},
};
static const struct ciuki_e820 igp_hole[] = {       /* an unlisted hole below other RAM */
    {0x100000, 0x0c000000 - 0x100000, 1, 1}, {0x0e000000, 32 * MIB, 1, 1},
};
static const struct ciuki_e820 igp_island[] = {     /* a reserved island below more RAM (review r2 finding 2) */
    {0x100000, 0x08000000 - 0x100000, 1, 1}, {0x08000000, 0x100000, 2, 1}, {0x08100000, 0x07f00000, 1, 1},
};
static const struct ciuki_e820 igp_high[] = {       /* 1 GiB, 32 MiB UMA above the PMM's 768 MiB */
    {0x100000, 0x3e000000 - 0x100000, 1, 1}, {0x3e000000, 32 * MIB, 2, 1},
};
static void expect_rule(const struct ciuki_e820 *map, uint32_t count, uint64_t base, uint64_t bytes, int answer,
                        const char *reason)
{
    const char *why = NULL;
    CHECK(linuxdrm_stolen_rule(map, count, base, bytes, &why) == answer);
    CHECK(why && !strcmp(why, reason));
}
#define N(m) ((uint32_t)(sizeof(m) / sizeof((m)[0])))
static void test_stolen_memory(const struct linuxdrm_platform *p)
{
    expect_rule(igp_reserved, N(igp_reserved), 0x0e000000u, 32 * MIB, 0, "e820_reserved");
    expect_rule(igp_unlisted, N(igp_unlisted), 0x0e000000u, 32 * MIB, 0, "top_of_memory");
    expect_rule(igp_partial, N(igp_partial), 0x0e000000u, 32 * MIB, 0, "reserved_to_top");
    expect_rule(igp_overlap, N(igp_overlap), 0x0e000000u, 32 * MIB, 0, "e820_reserved");
    expect_rule(igp_high, N(igp_high), 0x3e000000u, 32 * MIB, 0, "e820_reserved");
    /* ACPI 6.5 section 15: undefined types (9-11, 13-0xEFFFFFFF) count as
     * AddressRangeReserved; disabled, persistent, 8 and the OEM-defined 12
     * and 0xF0000000-0xFFFFFFFF do not. Entry 6 of igp_reserved is the UMA. */
    static const uint32_t as_reserved[] = {9, 11, 13, 0xefffffffu};
    static const uint32_t not_reserved[] = {5, 6, 7, 8, 12, 0xf0000000u, 0xffffffffu};
    struct ciuki_e820 typed[N(igp_reserved)];
    memcpy(typed, igp_reserved, sizeof(typed));
    for (unsigned i = 0; i < N(as_reserved); i++) {
        typed[6].type = as_reserved[i];
        expect_rule(typed, N(typed), 0x0e000000u, 32 * MIB, 0, "e820_reserved");
    }
    for (unsigned i = 0; i < N(not_reserved); i++) {
        typed[6].type = not_reserved[i];
        expect_rule(typed, N(typed), 0x0e000000u, 32 * MIB, -1, "e820_firmware");
    }
    /* Non-matching maps and ranges: the NB_TOM range over RAM, over ACPI
     * data/NVS, over a hole, partly over RAM next to its reserved part. */
    expect_rule(igp_reserved, N(igp_reserved), 0x0a000000u, 32 * MIB, -1, "e820_ram");
    expect_rule(igp_reserved, N(igp_reserved), 0x0c000000u, 32 * MIB, -1, "e820_firmware");
    expect_rule(igp_unlisted, N(igp_unlisted), 0x0dff0000u, 32 * MIB, -1, "e820_firmware");
    expect_rule(igp_reserved, N(igp_reserved), 0x0dfff000u, 0x1000u + 32 * MIB, -1, "e820_firmware");
    expect_rule(igp_hole, N(igp_hole), 0x0c000000u, 32 * MIB, -1, "below_memory_top");
    expect_rule(igp_hole, N(igp_hole), 0x0c000000u, 48 * MIB, -1, "e820_hole");
    expect_rule(igp_overlap, N(igp_overlap), 0x0d000000u, 48 * MIB, -1, "e820_ram");
    /* Above the top of memory only right after it: the PCI window is not RAM. */
    expect_rule(igp_reserved, N(igp_reserved), 0xfec00000u, 0x2000u, -1, "detached_from_memory");
    expect_rule(igp_unlisted, N(igp_unlisted), 0x0f000000u, 16 * MIB, -1, "detached_from_memory");
    expect_rule(igp_reserved, N(igp_reserved), 0x10000000u, 16 * MIB, 0, "top_of_memory");
    /* Review r2 finding 2: a stolen range is the top of memory, reserved or
     * not: an IOAPIC page, the BIOS ROM (a bogus NB_TOM) and a reserved
     * island below more RAM are refused; reserved ranges that chain from
     * the top of memory stay accepted. */
    expect_rule(igp_reserved, N(igp_reserved), 0xfec00000u, 0x1000u, -1, "detached_from_memory");
    expect_rule(igp_reserved, N(igp_reserved), 0xfff80000u, 0x80000u, -1, "detached_from_memory");
    expect_rule(igp_island, N(igp_island), 0x08000000u, 0x100000u, -1, "below_memory_top");
    expect_rule(igp_reserved, N(igp_reserved), 0x0f000000u, 16 * MIB, 0, "e820_reserved");
    expect_rule(igp_reserved, N(igp_reserved), 0x0e000800u, 32 * MIB, -1, "unaligned");
    expect_rule(igp_reserved, N(igp_reserved), 0x0e000000u, 0, -1, "unaligned");
    expect_rule(igp_reserved, N(igp_reserved), 0x9f000u, 0x1000u, -1, "below_1mib");
    expect_rule(igp_reserved, N(igp_reserved), 0xfffff000u, 0x2000u, -1, "above_4gib");
    expect_rule(igp_reserved, 0, 0x0e000000u, 32 * MIB, -1, "no_e820");
    expect_rule(NULL, 5, 0x0e000000u, 32 * MIB, -1, "no_e820");
    /* The kernel hook: the boot map, then every managed page, then the
     * alias, then the PCI BARs, then the registry claim. */
    CHECK(p->stolen_memory);
    stolen_reset();
    memcpy(g_boot.e820, igp_reserved, sizeof(igp_reserved)); g_boot.e820_count = N(igp_reserved);
    const char *why = NULL;
    reserved_questions = stolen_alias_calls = 0;
    CHECK(p->stolen_memory(p->ctx, 0x0e000000u, 32 * MIB, &why) == 0 && !strcmp(why, "e820_reserved"));
    CHECK(reserved_questions == 32 * MIB / 4096u && stolen_alias_calls == 1);
    /* Review r2 finding 1: the accepted range is the registry's for the boot. */
    CHECK(fake_nres == 1 && fake_res[0].type == RES_MMIO && fake_res[0].start == 0x0e000000u &&
          fake_res[0].end == 0x10000000u && fake_res[0].state == RS_CLAIMED &&
          !strcmp(fake_res[0].owner, "stolen-memory"));
    CHECK(p->stolen_memory(p->ctx, 0x0a000000u, 32 * MIB, &why) == -EACCES && !strcmp(why, "e820_ram"));
    CHECK(reserved_questions == 32 * MIB / 4096u && stolen_alias_calls == 1);   /* the map refused first */
    pmm_lent_page = 0x0e7ff000u;
    CHECK(p->stolen_memory(p->ctx, 0x0e000000u, 32 * MIB, &why) == -EACCES && !strcmp(why, "pmm_owned"));
    CHECK(stolen_alias_calls == 1);
    pmm_lent_page = UINT32_MAX; stolen_alias_refuse = true;
    CHECK(p->stolen_memory(p->ctx, 0x0e000000u, 32 * MIB, &why) == -EACCES && !strcmp(why, "cached_alias"));
    stolen_alias_refuse = false;
    CHECK(p->stolen_memory(p->ctx, 0x0e000000u, 32 * MIB, &why) == 0 && fake_nres == 1);   /* a reload reuses it */
    /* Another range in the same boot is refused while the first is held. */
    memcpy(g_boot.e820, igp_high, sizeof(igp_high)); g_boot.e820_count = N(igp_high);
    CHECK(p->stolen_memory(p->ctx, 0x3e000000u, 32 * MIB, &why) == -EBUSY && !strcmp(why, "other_range_claimed"));
    CHECK(fake_nres == 1);
    /* Above PMM_MAX_PAGES the memory manager manages nothing to ask about. */
    stolen_reset();
    reserved_questions = 0;
    CHECK(p->stolen_memory(p->ctx, 0x3e000000u, 32 * MIB, &why) == 0 && reserved_questions == 0);
    /* A count beyond the table's capacity reads the table only. */
    g_boot.e820_count = 1000;
    CHECK(p->stolen_memory(p->ctx, 0x3e000000u, 32 * MIB, &why) == 0);
    g_boot.e820_count = 0;
    CHECK(p->stolen_memory(p->ctx, 0x0e000000u, 32 * MIB, &why) == -EACCES && !strcmp(why, "no_e820"));
    /* Review r2 finding 1: a live claim of another owner inside the range
     * (a CardBus window allocated before the load) refuses it, and so does
     * an assigned PCI memory BAR inside it; BARs elsewhere do not. */
    stolen_reset();
    memcpy(g_boot.e820, igp_unlisted, sizeof(igp_unlisted)); g_boot.e820_count = N(igp_unlisted);
    CHECK(registry_claim(RES_MMIO, 0x0f000000u, 0x0f001000u, "pccard", false) == 0);
    CHECK(p->stolen_memory(p->ctx, 0x0e000000u, 32 * MIB, &why) == -EBUSY && !strcmp(why, "claimed"));
    CHECK(fake_nres == 1);
    stolen_reset();
    fake_npci = 2;
    fake_pci[0] = (struct pci_func){.vendor = 0x1002, .device = 0x4137, .bar = {0xe8000008u, 0, 0xf4000000u}};
    fake_bar_bytes[0][0] = 128 * MIB; fake_bar_flags[0][0] = PCI_RES_MEM | PCI_RES_PREFETCH;
    fake_bar_bytes[0][2] = 0x10000; fake_bar_flags[0][2] = PCI_RES_MEM;
    fake_pci[1] = (struct pci_func){.vendor = 0x104c, .device = 0xac56, .bar = {0x0f800004u, 0}};
    fake_bar_bytes[1][0] = 0x1000; fake_bar_flags[1][0] = PCI_RES_MEM | PCI_RES_MEM_64;
    CHECK(p->stolen_memory(p->ctx, 0x0e000000u, 32 * MIB, &why) == -EACCES && !strcmp(why, "pci_bar"));
    CHECK(fake_nres == 0);
    fake_bar_flags[1][0] |= PCI_RES_UNSET;
    CHECK(p->stolen_memory(p->ctx, 0x0e000000u, 32 * MIB, &why) == 0 && !strcmp(why, "top_of_memory"));
    CHECK(fake_nres == 1 && fake_res[0].start == 0x0e000000u && fake_res[0].end == 0x10000000u);
#ifdef LDK_TEST_PCMCIA
    /* The PC Card port's allocator: the unlisted gap above the top of
     * memory is free address space until the claim, busy after it (the
     * CardBus minimum PCIBIOS_MIN_MEM is that gap's start). */
    fake_npci = 0;
    g_boot.kernel_start = 0x100000u; g_boot.kernel_end = 0x400000u;
    uint64_t next = 0;
    CHECK(pcp_space_busy(PCP_SPACE_MEM, 0x0e000000u, 0x0e000000u, &next) && next == 0x10000000u);
    CHECK(pcp_space_busy(PCP_SPACE_MEM, 0x0f000000u, 0x0f000fffu, &next) && next == 0x10000000u);
    stolen_reset();
    CHECK(!pcp_space_busy(PCP_SPACE_MEM, 0x0e000000u, 0x0e000000u, &next));
    CHECK(!pcp_space_busy(PCP_SPACE_MEM, 0x0f000000u, 0x0f000fffu, &next));
    printf("linuxdrm kernel platform (review r2 finding 1, i686 with drivers/pcmcia/kernel_platform.c): an accepted "
           "top-of-memory stolen range is busy for pcp_space_busy, free without the claim PASS\n");
    /* fx-gpunv review r1 finding 1 (the review's PC Card allocator case):
     * an nForce2 board with 512 MiB whose firmware gives the CPU 448 MiB
     * (RAM, then ACPI data and NVS at its top) and leaves the IGP's 32 MiB
     * unlisted above it, the range nv2d/adapter.c derives (top of memory)
     * and hands to display_stolen_memory. The CardBus window minimum
     * (pcp_min_mem, Linux's PCIBIOS_MIN_MEM: the start of the largest E820
     * gap) is exactly the UMA base; once the shared answer accepted and
     * claimed the range, the allocator sees it busy to its end, and a
     * second claim inside it (a CardBus window) is refused. */
    static const struct ciuki_e820 nforce2[] = {
        {.base = 0, .length = 0x9fc00, .type = CBI_E820_RAM}, {.base = 0x9fc00, .length = 0x400, .type = 2},
        {.base = 0xf0000, .length = 0x10000, .type = 2},
        {.base = 0x100000, .length = 0x1bef0000, .type = CBI_E820_RAM},
        {.base = 0x1bff0000, .length = 0x8000, .type = 3}, {.base = 0x1bff8000, .length = 0x8000, .type = 4},
        {.base = 0xfec00000, .length = 0x1000, .type = 2}, {.base = 0xfee00000, .length = 0x1000, .type = 2},
        {.base = 0xffff0000, .length = 0x10000, .type = 2},
    };
    stolen_reset();
    memset(&g_boot, 0, sizeof(g_boot));
    memcpy(g_boot.e820, nforce2, sizeof(nforce2)); g_boot.e820_count = N(nforce2);
    g_boot.kernel_start = 0x100000u; g_boot.kernel_end = 0x400000u;
    CHECK(pcp_min_mem() == 0x1c000000u);
    CHECK(!pcp_space_busy(PCP_SPACE_MEM, 0x1c000000u, 0x1c000fffu, &next));   /* before: the window lands on the UMA */
    CHECK(display_stolen_memory(0x1c000000u, 32 * MIB, &why) == 0 && !strcmp(why, "top_of_memory"));
    CHECK(fake_nres == 1 && fake_res[0].start == 0x1c000000u && fake_res[0].end == 0x1e000000u &&
          !strcmp(fake_res[0].owner, "stolen-memory"));
    CHECK(pcp_space_busy(PCP_SPACE_MEM, 0x1c000000u, 0x1c000fffu, &next) && next == 0x1e000000u);
    CHECK(pcp_space_busy(PCP_SPACE_MEM, 0x1dfff000u, 0x1dffffffu, &next) && next == 0x1e000000u);
    CHECK(registry_claim(RES_MMIO, 0x1d000000u, 0x1d001000u, "pccard", false) < 0);
    CHECK(display_stolen_memory(0x1c000000u, 32 * MIB, &why) == 0 && fake_nres == 1);   /* the 2D owner's reload */
    CHECK(display_stolen_memory(0x1c000000u, 16 * MIB, &why) == -EBUSY && !strcmp(why, "other_range_claimed"));
    printf("linuxdrm kernel platform (fx-gpunv review r1 finding 1, i686 with drivers/pcmcia/kernel_platform.c): "
           "the nForce2 top-of-memory UMA at the CardBus minimum (pcp_min_mem 0x1c000000) is claimed by "
           "display_stolen_memory, busy for pcp_space_busy, a window inside refused, the reload reuses the claim, "
           "another range refused PASS\n");
#endif
    stolen_reset();
    stolen_pci_inventory = false;
    memset(&g_boot, 0, sizeof(g_boot));
    printf("linuxdrm kernel platform (fx-radeonops row 4): stolen_memory over the boot E820 map (reserved, top of "
           "memory, reserved to top, reserved over RAM; RAM, ACPI, hole, detached from memory, unaligned, below 1 MiB, "
           "above 4 GiB, no map refused; ACPI-undefined types 9-11/13-0xEFFFFFFF as reserved, 5-8, OEM 12 and "
           "0xF0000000+ refused; top of memory required: IOAPIC page, BIOS ROM, reserved island below RAM "
           "refused), every managed page asked of the PMM, an uncached-only alias required, an assigned PCI BAR "
           "inside refused, the range claimed in the registry for the boot (reload reuses it, another range and "
           "a live claim inside refused) PASS\n");
}
int main(int argc, char **argv)
{
    struct linuxdrm_kernel_stats st;
    if (argc > 1 && !strcmp(argv[1], "acpi-unsettled")) {
        /* fx-intelops round 2 (4c): an inventory that never settles: the
         * wait ends at LDK_ACPI_SETTLE_MS with its record, the first probe
         * goes on (the modules see no namespace), and nobody waits again. */
        nodes_pending = -1;
        CHECK(!linuxdrm_kernel_init() && installed);
        linuxdrm_kernel_get_stats(&st);
        CHECK(st.acpi_wait_ms == 15000 && sleeps == 1500 && slept_ms == 15000 && settle_polls == 1501);
        const struct linuxdrm_platform *q = installed;
        unsigned n = 0, w = 0;
        CHECK(q->acpi_nodes(q->ctx, &n, &w) == -EAGAIN && settle_polls == 1502 && sleeps == 1500);
        installed = NULL;
        CHECK(!linuxdrm_kernel_init() && settle_polls == 1502);
        puts("ACPI nodes never settled: bounded 15000 ms wait before the first probe, recorded, not repeated PASS");
        return 0;
    }
    /* Initialisation: a refused linuxdrm_init installs nothing and may be
     * retried; once installed, later calls are no-ops. fx-intelops round
     * 2 (4c): the first call waits for the ACPI nodes (three -EAGAIN
     * answers: 30 ms in 10 ms task sleeps), once. */
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.init_result == 1);
    init_error = -ENOMEM;
    nodes_pending = 3;
    CHECK(linuxdrm_kernel_init() == -ENOMEM && inits == 1 && !installed && strstr(last_log, "error=-12"));
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.acpi_wait_ms == 30 && settle_polls == 4 && sleeps == 3 && slept_ms == 30);
    init_error = 0;
    CHECK(!linuxdrm_kernel_init() && inits == 2 && installed == linuxdrm_kernel_platform());
    CHECK(!linuxdrm_kernel_init() && inits == 2 && settle_polls == 4);
    const struct linuxdrm_platform *p = installed;
    CHECK(p->dmi_read);
    {
        unsigned char copied[8];
        memcpy(dmi_bios + 7, "DMIbios!", 8);
        CHECK(!p->dmi_read(p->ctx, 0xf0007, copied, 8) && !memcmp(copied, "DMIbios!", 8) && !dmi_maps);
        CHECK(p->dmi_read(p->ctx, 0x100000000ull, copied, 8) == -EINVAL);
        CHECK(p->dmi_read(p->ctx, 0xfffffffeull, copied, 8) == -EINVAL);
        CHECK(p->dmi_read(p->ctx, 0xf0000, NULL, 8) == -EINVAL);
        CHECK(p->dmi_read(p->ctx, 0xf0000, copied, 0) == -EINVAL);
        CHECK(p->dmi_read(p->ctx, 0x90000007, copied, 8) == -EFAULT && !dmi_maps);
        g_boot.e820_count = 1;
        g_boot.e820[0] = (struct ciuki_e820){ .base = 0x90000000, .length = 8192, .type = 1 };
        CHECK(p->dmi_read(p->ctx, 0x90000007, copied, 8) == -EFAULT);
        g_boot.e820[0].type = 2;
        memcpy(dmi_high + 7, "DMIhigh!", 8);
        CHECK(!p->dmi_read(p->ctx, 0x90000007, copied, 8) && !memcmp(copied, "DMIhigh!", 8));
        CHECK(dmi_maps == 1 && dmi_unmaps == 1);
        dmi_map_fail = true;
        CHECK(p->dmi_read(p->ctx, 0x90000007, copied, 8) == -ENOMEM && dmi_maps == 2 && dmi_unmaps == 1);
        dmi_map_fail = false;
        g_boot.e820[0].base++; g_boot.e820[0].length--;
        CHECK(p->dmi_read(p->ctx, 0x90000007, copied, 8) == -EFAULT && dmi_maps == 2);
        memset(&g_boot, 0, sizeof(g_boot));
        puts("DMI firmware copy: existing direct map, reserved read-only alias, overflow/hole/map failure and revoke PASS");
    }
    /* fx-intelops final round: memremap(MEMREMAP_WB) of firmware memory. */
    {
        CHECK(p->firmware_map && p->firmware_unmap && p->acpi_video);
        CHECK(!p->firmware_map(p->ctx, 0x3f000010, 0x2000));                  /* no E820 range */
        g_boot.e820_count = 2;
        g_boot.e820[0] = (struct ciuki_e820){ .base = 0x00100000, .length = 0x3ef00000, .type = 1 };
        g_boot.e820[1] = (struct ciuki_e820){ .base = 0x3f000000, .length = 0x3000, .type = 4 };   /* ACPI NVS */
        unsigned char *a = p->firmware_map(p->ctx, 0x3f000010, 0x2000);
        CHECK(a == fw_window + 0x10 && fw_window_maps == 1 && fw_window_phys == 0x3f000000 && fw_window_bytes == 0x3000);
        unsigned char *b = p->firmware_map(p->ctx, 0x3f001000, 0x100);        /* inside the window: no new map */
        CHECK(b == fw_window + 0x1000 && fw_window_maps == 1);
        p->firmware_unmap(p->ctx, a, 0x2000);
        p->firmware_unmap(p->ctx, b, 0x100);
        CHECK(p->firmware_map(p->ctx, 0x3f000010, 0x2000) == a && fw_window_maps == 1);   /* kept for the boot */
        p->firmware_unmap(p->ctx, a, 0x2000);
        CHECK(!p->firmware_map(p->ctx, 0x3f002800, 0x1000));                 /* runs past the NVS range */
        CHECK(!p->firmware_map(p->ctx, 0x3f000000, 0));
        CHECK(!p->firmware_map(p->ctx, 0x100000000ull, 16) && !p->firmware_map(p->ctx, 0xfffff000u, 0x2000));
        CHECK(!p->firmware_map(p->ctx, 0x3f000000, 1024 * 1024 + 1));        /* LDK_FIRMWARE_MAX */
        g_boot.e820[1].type = 2;                                              /* reserved: admitted, no new map */
        CHECK(p->firmware_map(p->ctx, 0x3f000000, 0x1000) == fw_window && fw_window_maps == 1);
        p->firmware_unmap(p->ctx, fw_window, 0x1000);
        g_boot.e820[0].length = 0x3ef01000;                                   /* RAM touches the first page */
        g_boot.e820[2] = (struct ciuki_e820){ .base = 0x3e000000, .length = 0x1000, .type = 3 };
        g_boot.e820_count = 3;
        CHECK(!p->firmware_map(p->ctx, 0x3f000000, 0x1000));
        alias_refuse = 0x3e000000;                                             /* another memory type over it */
        CHECK(!p->firmware_map(p->ctx, 0x3e000000, 0x1000) && fw_window_maps == 1);
        alias_refuse = 0;
        /* The direct map's view, without a second alias (the BIOS area here). */
        g_boot.e820[0] = (struct ciuki_e820){ .base = 0xf0000, .length = 0x10000, .type = 2 };
        g_boot.e820_count = 1;
        CHECK(p->firmware_map(p->ctx, 0xf0007, 8) == dmi_bios + 7 && fw_window_maps == 1);
        p->firmware_unmap(p->ctx, dmi_bios + 7, 8);
        memset(&g_boot, 0, sizeof(g_boot));
        video_caps = 2;
        CHECK(p->acpi_video(p->ctx) == 2);
        video_caps = 0;
        puts("firmware memremap: NVS/reserved only, no RAM page, alias check, window kept and reused, direct view; ACPI video facts PASS");
    }
    /* fx-intelops round 2: the ACPI device nodes, WMI blocks, evaluation
     * and PCI functions the layer's Linux ACPI glue reads. */
    {
        CHECK(p->acpi_nodes && p->acpi_node && p->acpi_wmi && p->acpi_evaluate && p->pci_function);
        unsigned n = 0, w = 0;
        CHECK(!p->acpi_nodes(p->ctx, &n, &w) && n == 2 && w == 1);
        struct linuxdrm_acpi_node node;
        CHECK(!p->acpi_node(p->ctx, 0, &node) && !strcmp(node.path, "\\_SB_.PCI0") && !strcmp(node.hid, "PNP0A08") &&
              node.cid_count == 1 && !strcmp(node.cid[0], "PNP0A03") && node.bbn == 3 && !node.parent &&
              node.flags == (LINUXDRM_ACPI_NODE_DEVICE | LINUXDRM_ACPI_NODE_ROOT_BRIDGE | LINUXDRM_ACPI_NODE_PRESENT |
                             LINUXDRM_ACPI_NODE_ENABLED));
        CHECK(!p->acpi_node(p->ctx, 1, &node) && node.parent == 1 && node.adr == 0x20000 &&
              node.methods == LINUXDRM_ACPI_M_DSM && !node.hid);
        CHECK(p->acpi_node(p->ctx, 2, &node) == -EINVAL);
        struct linuxdrm_acpi_wmi block;
        CHECK(!p->acpi_wmi(p->ctx, 0, &block) && !block.node && block.guid[0] == 1 && block.guid[15] == 16 &&
              block.object_id[0] == 'A' && block.object_id[1] == 'B' && block.instance_count == 2 && block.flags == 2);
        CHECK(p->acpi_wmi(p->ctx, 1, &block) == -EINVAL);
        /* Evaluation: the request retried while the slot is busy, the
         * answer collected in 10 ms task sleeps; the AML status passed on. */
        unsigned char args[64] = {0}, out[16];
        size_t used = 0;
        uint32_t status = 0;
        request_busy = 2; result_pending = 3; sleeps = slept_ms = 0;
        CHECK(!p->acpi_evaluate(p->ctx, 1, "_DSM", args, sizeof(args), 2, 24, out, sizeof(out), &used, &status));
        CHECK(requests == 3 && results == 4 && sleeps == 5 && slept_ms == 50 && used == 4 && status == 0x3003 &&
              !memcmp(out, "done", 4) && !cancels);
        CHECK(p->acpi_evaluate(p->ctx, 1, "_DSM", args, sizeof(args), 2, 24, out, 2, &used, &status) == -ENOSPC &&
              used == 4);
        CHECK(p->acpi_evaluate(p->ctx, 5, "_DSM", args, sizeof(args), 2, 24, out, sizeof(out), &used, &status) == -EINVAL);
        /* Bounds: a slot that never frees answers -EBUSY, a worker that
         * never answers -ETIMEDOUT with the request cancelled and recorded,
         * each after LDK_ACPI_EVAL_MS (5000 ms). */
        request_busy = -1; sleeps = slept_ms = 0;
        CHECK(p->acpi_evaluate(p->ctx, 1, "_DSM", args, sizeof(args), 2, 24, out, sizeof(out), &used, &status) == -EBUSY &&
              slept_ms == 5000 && !cancels);
        request_busy = 0; result_pending = -1; sleeps = slept_ms = 0;
        CHECK(p->acpi_evaluate(p->ctx, 1, "_DSM", args, sizeof(args), 2, 24, out, sizeof(out), &used, &status) ==
              -ETIMEDOUT && slept_ms == 5000 && cancels == 1 && cancelled == 77 && strstr(last_log, "_DSM of node 1") &&
              strstr(last_log, "request cancelled"));
        result_pending = 0;
        /* PCI functions: devfn, class, a bridge's secondary bus. */
        struct linuxdrm_pci_function fn;
        CHECK(!p->pci_function(p->ctx, 0, &fn) && fn.vendor == 0x8086 && fn.device == 0x3582 && fn.bus == 0 &&
              fn.devfn == 0x11 && fn.class_code == 0x038001 && !fn.bridge && !fn.secondary);
        CHECK(!p->pci_function(p->ctx, 1, &fn) && fn.devfn == 0xf0 && fn.bridge && fn.secondary == 2 &&
              fn.class_code == 0x060400);
        bridge_secondary = -1;                  /* not readable: a bridge without a secondary bus */
        CHECK(!p->pci_function(p->ctx, 1, &fn) && fn.bridge && !fn.secondary);
        bridge_secondary = 2;
        CHECK(p->pci_function(p->ctx, 2, &fn) == -ENOENT);
        puts("ACPI nodes: settle wait before the first probe (bounded, once), node/WMI copies, evaluation retry/collect "
             "in task sleeps with -EBUSY/-ETIMEDOUT bounds and cancel, PCI functions and bridges PASS");
    }
    {
        /* fx-intelops round 2, addendum 2: the layer's published backlight
         * class device as the kernel's NATIVE method. intel_backlight.c's
         * 0..65535 (a PWM cycle): 16 steps max*(i+1)/16, never 0. */
        CHECK(p->backlight_publish && p->backlight_report && p->backlight_withdraw);
        CHECK(p->backlight_publish(p->ctx, 0, 0, 1) == -EINVAL && p->backlight_publish(p->ctx, 10, 11, 1) == -EINVAL);
        CHECK(!bl_registers);
        p->backlight_report(p->ctx, 5, 1, 0);           /* nothing published: nothing reported */
        p->backlight_withdraw(p->ctx);
        CHECK(!bl_reports && !bl_unregisters);
        CHECK(!p->backlight_publish(p->ctx, 65535, 32768, 1));
        CHECK(bl_registers == 1 && bl_method.method == CIUKI_BACKLIGHT_NATIVE &&
              bl_method.flags == (CIUKI_BACKLIGHT_CAN_SET | CIUKI_BACKLIGHT_HOTKEYS) && bl_method.request &&
              bl_method.hotkey && bl_method.levels.count == 16 && bl_method.levels.level[0] == 4095 &&
              bl_method.levels.level[7] == 32767 && bl_method.levels.level[15] == 65535 &&
              bl_method.levels.max == 65535 && bl_method.levels.ac == 65535 && bl_method.levels.battery == 65535 &&
              bl_method.levels.no_ac_battery && !bl_method.levels.reversed);
        for (unsigned i = 1; i < 16; i++) CHECK(bl_method.levels.level[i] > bl_method.levels.level[i - 1]);
        CHECK(bl_reports == 1 && bl_value == 32768 && !bl_requested && !bl_error);   /* the initial value */
        CHECK(strstr(klog_last, "backlight native type=1 max=65535 brightness=32768 steps=16 result=0"));
        /* A SET (call 73) by index: the step's value to the layer, tag SET,
         * the display worker woken; a key: tag KEY. */
        CHECK(!bl_method.request(bl_method.ctx, 7) && bl_requests == 1 && bl_req_value == 32767 && bl_req_tag == 1 &&
              bl_wakes == 1);
        CHECK(!bl_method.hotkey(bl_method.ctx, 15) && bl_req_value == 65535 && bl_req_tag == 2 && bl_wakes == 2);
        CHECK(bl_method.request(bl_method.ctx, 16) == -ERANGE && bl_requests == 2);
        bl_request_answer = -EIO;                        /* a quarantined device: no wake */
        CHECK(bl_method.request(bl_method.ctx, 0) == -EIO && bl_requests == 3 && bl_wakes == 2);
        bl_request_answer = 0;
        /* The layer's reports: tag SET answers the request, others are the
         * device's own changes. */
        p->backlight_report(p->ctx, 32767, 1, 0);
        CHECK(bl_reports == 2 && bl_value == 32767 && bl_requested && !bl_error);
        p->backlight_report(p->ctx, 65535, 2, 0);
        CHECK(bl_reports == 3 && !bl_requested);
        p->backlight_report(p->ctx, 4000, 1, -EINVAL);
        CHECK(bl_reports == 4 && bl_requested && bl_error == -EINVAL);
        p->backlight_withdraw(p->ctx);
        CHECK(bl_unregisters == 1 && bl_unregistered == CIUKI_BACKLIGHT_NATIVE);
        p->backlight_withdraw(p->ctx);
        p->backlight_report(p->ctx, 1, 1, 0);
        CHECK(bl_unregisters == 1 && bl_reports == 4);
        /* A small scale: every value 1..max; a 0/1 switch keeps both. */
        CHECK(!p->backlight_publish(p->ctx, 7, 7, 2) && bl_method.levels.count == 7 &&
              bl_method.levels.level[0] == 1 && bl_method.levels.level[6] == 7);
        p->backlight_withdraw(p->ctx);
        CHECK(!p->backlight_publish(p->ctx, 1, 0, 1) && bl_method.levels.count == 2 &&
              bl_method.levels.level[0] == 0 && bl_method.levels.level[1] == 1 && bl_value == 0);
        p->backlight_withdraw(p->ctx);
        /* The service refuses (another method holds it): not published. */
        bl_register_answer = -EBUSY;
        unsigned reports = bl_reports;
        CHECK(p->backlight_publish(p->ctx, 100, 50, 1) == -EBUSY && bl_reports == reports);
        CHECK(strstr(klog_last, "result=-16"));
        p->backlight_withdraw(p->ctx);
        CHECK(bl_unregisters == 3);
        bl_register_answer = 0;
        puts("backlight (fx-intelops round 2, addendum 2): the layer's class device as the NATIVE method, 16 even "
             "steps never 0 (every value on a small scale), SET/key requests to the layer with the worker woken, "
             "reports, withdraw once, refused publication PASS");
    }
    /* The 12.1 table: what the kernel provides and what it refuses. */
    CHECK(p->alloc && p->free && p->now_ns && p->delay_us && p->step && p->log && p->dma_alloc && p->dma_free &&
          p->dma_alloc_run && p->dma_free_run && p->ram_bytes && p->irq_attach && p->irq_detach && p->irq_save &&
          p->irq_restore);
    CHECK(p->vmap && p->vunmap && p->set_caching && p->unmap);
    CHECK(p->firmware == linuxdrm_kernel_firmware && p->firmware_release == linuxdrm_kernel_firmware_release);   /* round 6, N6 */
    CHECK(p->agp == &linuxdrm_kernel_agp && p->ioremap && p->iounmap);   /* fx-r300 round 8 */
    CHECK(!p->wake && !p->hotplug);   /* fx-r300 round 8: agp is the seam above */
    CHECK(p->ram_bytes(p->ctx) == 4096ull * 4096u);
    /* Clock: PIT ticks before the TSC is calibrated, monotonic after. */
    CHECK(p->now_ns(p->ctx) == 5000000ull);
    g_tsc_per_ms = 1000000;
    uint64_t a = p->now_ns(p->ctx), b = p->now_ns(p->ctx);
    CHECK(a && b >= a);
    p->delay_us(p->ctx, 2500);
    p->step(p->ctx);
    p->log(p->ctx, "record");
    CHECK(!strcmp(last_log, "[linuxdrm] record"));
    /* Allocations: the small heap up to KHEAP_MAX_REQUEST with the header,
     * a page run above, 8-byte aligned, told apart by free. */
    void *small = p->alloc(p->ctx, 64), *edge = p->alloc(p->ctx, KHEAP_MAX_REQUEST - 16),
         *large = p->alloc(p->ctx, KHEAP_MAX_REQUEST - 15);
    CHECK(small && edge && large && !((uintptr_t)small & 7) && !((uintptr_t)large & 7));
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.heap_blocks == 2 && st.page_blocks == 1 && heap_live == 2);
    memset(large, 1, KHEAP_MAX_REQUEST - 15);
    CHECK(!p->alloc(p->ctx, 0) && !p->alloc(p->ctx, 16u * 1024u * 1024u));
    unsigned char foreign[32] = {0};
    p->free(p->ctx, foreign + 16);    /* not ours: kept, counted */
    p->free(p->ctx, small); p->free(p->ctx, edge); p->free(p->ctx, large); p->free(p->ctx, NULL);
    linuxdrm_kernel_get_stats(&st);
    CHECK(!st.heap_blocks && !st.page_blocks && st.bad_frees == 1 && st.alloc_refused == 2 && !heap_live);
    /* Historical storage uses the ACTUAL kernel page/heap service. Offset
     * its run by a page so page alignment cannot hide the 64 KiB problem. */
    {
        struct gpuhist_dma_pool historical = {0};
        uint32_t guard_bus, aligned_bus = 0;
        void *guard = p->dma_alloc_run(p->ctx, 1, UINT32_MAX, &guard_bus);
        CHECK(guard && !gpuhist_dma_pool_bind(&historical, 256u * 1024u));
        void *aligned = gpuhist_dma_pool_alloc(&historical, 65536, 65536, true, &aligned_bus);
        void *shm = gpuhist_dma_pool_alloc(&historical, 8192, 4096, false, NULL);
        CHECK(aligned && shm && !(aligned_bus & 65535u) && !((uintptr_t)aligned & 65535u) &&
              aligned == ldk_test_p2v(aligned_bus) && !((uintptr_t)shm & 4095u));
        linuxdrm_kernel_get_stats(&st);
        CHECK(pins == 2 && claims_dma == 32 && pool_used() == 32 && st.page_blocks == 1);
        CHECK(!gpuhist_dma_pool_publish(&historical, aligned, aligned_bus, 65536));
        memset(aligned, 0x36, 65536);
        unsigned held = pool_used();
        gpuhist_dma_pool_free(&historical, aligned, 4096, true);
        CHECK(pool_used() == held && !unpins && historical.count == 2 && historical.bad_frees == 1);
        CHECK(gpuhist_dma_pool_unbind(&historical) == -EBUSY);
        gpuhist_dma_pool_free(&historical, aligned, 65536, true);
        gpuhist_dma_pool_free(&historical, shm, 8192, false);
        CHECK(!gpuhist_dma_pool_unbind(&historical) && unpins == 1 && pool_used() == 1);
        p->dma_free_run(p->ctx, guard, guard_bus, 1);
        CHECK(!pool_used() && !heap_live && unpins == 2 && owned_frees == 32);
        printf("Historical DMA pool on actual LinuxDRM kernel service: MM_DMA/pins, 64 KiB aligned subrun, "
               "heap/SAREA alignment, publication and exact raw-run retirement PASS\n");
    }
    /* DMA runs: contiguous, zeroed, MM_DMA, pinned, on the run list. */
    reset();
    uint32_t guard_bus = 0;
    void *guard_page = p->dma_alloc(p->ctx, &guard_bus);
    CHECK(guard_page);
    uint32_t aligned_bus = 0;
    void *aligned_run = p->dma_alloc_run(p->ctx, 4, UINT32_MAX, &aligned_bus);
    CHECK(aligned_run && !(aligned_bus & 16383u) && !((uintptr_t)aligned_run & 16383u) && aligned_bus > guard_bus);
    p->dma_free_run(p->ctx, aligned_run, aligned_bus, 4);
    p->dma_free(p->ctx, guard_page, guard_bus);
    CHECK(!pool_used() && !heap_live);
    reset();
    uint32_t bus = 0;
    unsigned char *run = p->dma_alloc_run(p->ctx, 4, 0xffffffffu, &bus);
    CHECK(run && bus >= POOL_BASE && run == ldk_test_p2v(bus) && claims_dma == 4 && pins == 1 && pool_used() == 4);
    for (unsigned i = 0; i < 4 * 4096; i++) CHECK(!run[i]);
    uint32_t one = 0;
    void *page = p->dma_alloc(p->ctx, &one);
    CHECK(page && one && pins == 2 && irq_depth == 0);
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.runs_live == 2 && st.run_pages_live == 5);
    /* A free that names no run (wrong size, wrong address) changes nothing. */
    p->dma_free_run(p->ctx, run, bus, 3);
    p->dma_free_run(p->ctx, run + 4096, bus + 4096, 1);
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.runs_live == 2 && st.bad_frees == 3 && !unpins);
    p->dma_free_run(p->ctx, run, bus, 4);
    p->dma_free(p->ctx, page, one);
    linuxdrm_kernel_get_stats(&st);
    CHECK(!st.runs_live && !st.run_pages_live && unpins == 2 && owned_frees == 5 && !pool_used() && !heap_live);
    /* Refusals: above the device's mask, past the linear map, a cache alias,
     * a refused pin, no run at all: the pages and the record go back. */
    reset();
    CHECK(!p->dma_alloc_run(p->ctx, 2, POOL_BASE + 4096, &bus) && frees == 2 && !claims_dma && !pool_used());
    high_next = 1;
    CHECK(!p->dma_alloc_run(p->ctx, 1, 0xffffffffu, &bus) && !high_used);
    alias_refuse = POOL_BASE;
    CHECK(!p->dma_alloc_run(p->ctx, 1, 0xffffffffu, &bus) && !pool_used());
    alias_refuse = 0; pin_error = -EBUSY;
    CHECK(!p->dma_alloc_run(p->ctx, 1, 0xffffffffu, &bus) && claims_dma == 1 && releases_dma == 1 && !pool_used());
    pin_error = 0; contig_fail = 1;
    CHECK(!p->dma_alloc_run(p->ctx, 1, 0xffffffffu, &bus));
    contig_fail = 0;
    CHECK(!p->dma_alloc_run(p->ctx, 0, 0xffffffffu, &bus) && !p->dma_alloc_run(p->ctx, 1, 0xffffffffu, NULL));
    CHECK(!heap_live);
    /* An ISA-DMA mask (GFP_DMA, 24 bits) takes the constrained zone. */
    reset();
    unsigned char *low = p->dma_alloc_run(p->ctx, 2, 0x00ffffffu, &bus);
    CHECK(low && bus >= ISA_BASE && bus < ISA_BASE + sizeof(isa) && !low[0] && !low[8191] && !pool_used());
    /* A pin the ledger keeps (stale token, retired range) keeps its pages. */
    unpin_error = -EIO;
    p->dma_free_run(p->ctx, low, bus, 2);
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.runs_retained == 1 && !st.runs_live && !owned_frees && isa_used[(bus - ISA_BASE) / 4096]);
    /* Interrupts: no routed-line service, polled (N9); masking nests. */
    CHECK(p->irq_attach(p->ctx, 11) == -ENODEV && !p->irq_detach(p->ctx, 11));
    unsigned long f0 = p->irq_save(p->ctx), f1 = p->irq_save(p->ctx);
    CHECK(irq_depth == 2);
    p->irq_restore(p->ctx, f1); p->irq_restore(p->ctx, f0);
    CHECK(!irq_depth);
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.irq_polled == 1 && st.init_result == 0);

    /* ---- round 5: memory types, vmap, retained non-WB runs, unmap ---- */
    reset();
    unsigned char *wc = p->dma_alloc_run(p->ctx, 2, 0xffffffffu, &bus);
    CHECK(wc && !ldk_test_direct_type(bus));
    CHECK(!p->set_caching(p->ctx, wc, bus, 2, 1) && ldk_test_direct_type(bus) == PTE_PWT &&
          ldk_test_direct_type(bus + 4096) == PTE_PWT);
    /* vmap: the pages' own type whatever the caller asks; mixed types refused. */
    uint32_t frames[2] = { bus, bus + 4096 };
    void *view = p->vmap(p->ctx, NULL, frames, 2, 0);
    CHECK(view == vmap_area && vmaps == 1);
    p->vunmap(p->ctx, view, 2);
    CHECK(vunmaps == 1);
    CHECK(!p->set_caching(p->ctx, wc + 4096, bus + 4096, 1, 0));
    CHECK(!p->vmap(p->ctx, NULL, frames, 2, 1) && !p->vmap(p->ctx, NULL, frames, 0, 0) && vmaps == 1);
    caching_error = -ENOMEM;
    unsigned c0 = caching_calls;
    CHECK(p->set_caching(p->ctx, wc, bus, 1, 2) == -ENOMEM && caching_calls == c0 + 1);
    caching_error = 0;
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.caching_refused == 1 && st.vmap_refused == 1);
    /* fx-r300 round 8 (D24): the platform's ioremap is the kernel's
     * freeable device-memory mapping: WC and UC as asked (the address of the
     * byte asked, its page offset kept), the applied type reported, cached
     * and 64-bit requests refused, iounmap gives it back. */
    int applied = -1;
    char *io = p->ioremap(p->ctx, 0xe0000010ull, 8000, LINUXDRM_CACHING_WC, &applied);
    CHECK(io == (char *)ioremap_area + 0x10 && kio.phys == 0xe0000010u && kio.bytes == 8000 && kio.mode == 1 &&
          applied == LINUXDRM_CACHING_WC);
    p->iounmap(p->ctx, io, 8000);
    io = p->ioremap(p->ctx, 0xe0100000ull, 4096, LINUXDRM_CACHING_WC, &applied);
    CHECK(io && applied == LINUXDRM_CACHING_UC);
    p->iounmap(p->ctx, io, 4096);
    io = p->ioremap(p->ctx, 0xe0200000ull, 4096, LINUXDRM_CACHING_UC, &applied);
    CHECK(io && kio.mode == 2 && applied == LINUXDRM_CACHING_UC);
    p->iounmap(p->ctx, io, 4096);
    CHECK(!p->ioremap(p->ctx, 0xe0000000ull, 4096, LINUXDRM_CACHING_CACHED, &applied) &&
          !p->ioremap(p->ctx, 0x100000000ull, 4096, LINUXDRM_CACHING_WC, &applied));
    linuxdrm_kernel_get_stats(&st);
    CHECK(kio.maps == 3 && kio.unmaps == 3 && !kio.live && st.ioremaps == 3 && st.ioremap_refused == 2);
    /* Round 6 (N7): a CPU without PAT keeps write-combining requests
     * write-back (no direct-map change, never UC-); UC and WB still apply. */
    cpu_pat = false;
    c0 = caching_calls;
    uint32_t type0 = ldk_test_direct_type(bus);
    CHECK(p->set_caching(p->ctx, wc, bus, 1, LINUXDRM_CACHING_WC) == LINUXDRM_CACHING_KEPT_WB && caching_calls == c0);
    CHECK(ldk_test_direct_type(bus) == type0);                 /* the direct map is not touched */
    CHECK(!p->set_caching(p->ctx, wc, bus, 1, LINUXDRM_CACHING_UC) && caching_calls == c0 + 1 &&
          ldk_test_direct_type(bus) == (PTE_PCD | PTE_PWT));
    CHECK(!p->set_caching(p->ctx, wc, bus, 1, LINUXDRM_CACHING_CACHED) && ldk_test_direct_type(bus) == 0);
    /* fx-patwc round 2 (lead decision 1, review F1): on a PAT-erratum part
     * (Pentium III-M 6b1) a WC request follows Linux without PAT: the
     * direct map becomes UC- (PCD), the request answers 0 (nothing kept
     * write-back, so no per-request cache write-back), recorded once. */
    cpu_erratum = true;
    c0 = caching_calls;
    unsigned logs0 = klogs;
    CHECK(!p->set_caching(p->ctx, wc, bus, 1, LINUXDRM_CACHING_WC) && caching_calls == c0 + 1 &&
          ldk_test_direct_type(bus) == PTE_PCD);
    CHECK(klogs == logs0 + 1 && strstr(klog_last, "pages uncached (UC-), as Linux without PAT"));
    CHECK(!p->set_caching(p->ctx, wc, bus, 1, LINUXDRM_CACHING_CACHED) && ldk_test_direct_type(bus) == 0);
    CHECK(!p->set_caching(p->ctx, wc, bus, 1, LINUXDRM_CACHING_WC) && ldk_test_direct_type(bus) == PTE_PCD &&
          klogs == logs0 + 1);                                  /* the record once */
    caching_error = -ENOMEM;                                    /* a refused change is not counted as UC- */
    CHECK(p->set_caching(p->ctx, wc, bus, 1, LINUXDRM_CACHING_CACHED) == -ENOMEM);
    caching_error = 0;
    CHECK(!p->set_caching(p->ctx, wc, bus, 1, LINUXDRM_CACHING_CACHED) && ldk_test_direct_type(bus) == 0);
    cpu_erratum = false;
    cpu_pat = true;
    CHECK(type0 == PTE_PWT && !p->set_caching(p->ctx, wc, bus, 1, LINUXDRM_CACHING_WC) &&
          ldk_test_direct_type(bus) == type0);                 /* back to the WC page the next case frees */
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.caching_kept_wb == 1 && st.caching_refused == 2 && st.caching_uc_minus == 2);
    /* A run still not write-back at its free (a refused restore) is kept:
     * never handed to the PMM with another type. */
    p->dma_free_run(p->ctx, wc, bus, 2);
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.runs_retained == 2 && !owned_frees && pool_used() == 2 && unpins == 1);
    /* Restored first (mem.c's order): freed. */
    unsigned char *wb = p->dma_alloc_run(p->ctx, 1, 0xffffffffu, &bus);
    CHECK(wb && !p->set_caching(p->ctx, wb, bus, 1, 2) && !p->set_caching(p->ctx, wb, bus, 1, 0));
    p->dma_free_run(p->ctx, wb, bus, 1);
    CHECK(owned_frees == 1 && pool_used() == 2);
    /* unmap: the adapter's revoke of every client mapping of the range. */
    static const int space_key = 1;
    p->unmap(p->ctx, &space_key, 0x10000u, 8192u);
    CHECK(revoked_space == &space_key && revoked_offset == 0x10000u && revoked_bytes == 8192u);

    /* ---- round 5: the routed-line service of the display owner ---- */
    struct linuxdrm_platform half = { .irq_attach = route_attach };
    CHECK(linuxdrm_kernel_irq_route(&half) == -EINVAL);
    struct linuxdrm_platform route = { .ctx = &rt, .irq_attach = route_attach, .irq_detach = route_detach };
    CHECK(!linuxdrm_kernel_irq_route(&route));
    CHECK(!p->irq_attach(p->ctx, 11) && rt.attaches == 1 && rt.line == 11);
    CHECK(linuxdrm_kernel_irq_route(NULL) == -EBUSY);        /* a line is attached through it */
    CHECK(!p->irq_detach(p->ctx, 5) && rt.detaches == 0);      /* not the attached line */
    rt.detach_answer = -EBUSY;                                 /* a callback in flight: the layer retries */
    CHECK(p->irq_detach(p->ctx, 11) == -EBUSY && rt.detaches == 1);
    rt.detach_answer = 0;
    CHECK(!p->irq_detach(p->ctx, 11) && rt.detaches == 2 && !rt.line);
    rt.attach_answer = -ENODEV;                                /* no proven route: polled */
    CHECK(p->irq_attach(p->ctx, 11) == -ENODEV);
    rt.attach_answer = -EBUSY;                                 /* the slot is another owner's */
    CHECK(p->irq_attach(p->ctx, 11) == -EBUSY);
    rt.attach_answer = 0;
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.irq_polled == 2);
    CHECK(!linuxdrm_kernel_irq_route(NULL) && p->irq_attach(p->ctx, 11) == -ENODEV && rt.attaches == 3);

    /* ---- round 6: the default route when no owner installed one ---- */
    unsigned asks = default_asks;
    CHECK(default_irq == 11 && asks >= 1);                     /* the polled attach above asked it (NULL) */
    struct linuxdrm_platform byfunc = { .ctx = &rt, .irq_attach = route_attach, .irq_detach = route_detach };
    default_route = &byfunc;
    CHECK(!p->irq_attach(p->ctx, 9) && rt.line == 9 && default_asks == asks + 1 && default_irq == 9);
    CHECK(linuxdrm_kernel_irq_route(&route) == -EBUSY);        /* a line is attached through the default */
    default_route = NULL;                                      /* detach goes through the route that attached */
    CHECK(!p->irq_detach(p->ctx, 9) && !rt.line);
    CHECK(!linuxdrm_kernel_irq_route(&route));                 /* an installed route is asked first */
    CHECK(!p->irq_attach(p->ctx, 7) && rt.line == 7 && default_asks == asks + 1);
    CHECK(!p->irq_detach(p->ctx, 7) && !rt.line && !linuxdrm_kernel_irq_route(NULL));
    /* fx-kmod K2 (docs/design/kernel-modules.md KM10.7 rule 2, KM10.7.1): a
     * route record is the display owner's storage (a module's, now that the
     * layer's CiukiOS side is built in and exported once). The scanner counts
     * the installed route and the route a line is attached through; the
     * binding end forgets an unattached route, never an attached one. */
    {
        uint32_t lo = (uint32_t)(uintptr_t)&route, hi = lo + (uint32_t)sizeof(route);
        CHECK(!linuxdrm_kernel_references(lo, hi));
        agp_holder = lo;
        CHECK(linuxdrm_kernel_references(lo, hi) == 1 && !linuxdrm_kernel_references(hi, hi+1));
        linuxdrm_kernel_unbind_clear();
        CHECK(linuxdrm_kernel_references(lo, hi) == 1); /* class clear never erases a live AGP acquisition */
        agp_holder = 0;
        CHECK(!linuxdrm_kernel_irq_route(&route) && linuxdrm_kernel_references(lo, hi) == 1);
        CHECK(!p->irq_attach(p->ctx, 7) && rt.line == 7 && linuxdrm_kernel_references(lo, hi) == 2);
        CHECK(!linuxdrm_kernel_references(hi, hi + 64));          /* only the module's range counts */
        linuxdrm_kernel_unbind_clear();                           /* attached: kept, still counted */
        CHECK(linuxdrm_kernel_references(lo, hi) == 2);
        CHECK(!p->irq_detach(p->ctx, 7) && !rt.line && linuxdrm_kernel_references(lo, hi) == 1);
        linuxdrm_kernel_unbind_clear();
        CHECK(!linuxdrm_kernel_references(lo, hi));
        CHECK(!linuxdrm_kernel_irq_route(&route) && !linuxdrm_kernel_irq_route(NULL));   /* a reload installs again */
        puts("PASS fx-kmod K2 route records: scanned in the module range, an unattached route forgotten at the binding end, an attached one kept");
    }
    default_route = &byfunc;
    rt.attach_answer = -ENODEV;                                /* the default's claim has no proven route */
    linuxdrm_kernel_get_stats(&st);
    uint32_t polled = st.irq_polled;
    CHECK(p->irq_attach(p->ctx, 9) == -ENODEV);
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.irq_polled == polled + 1);
    rt.attach_answer = 0;
    default_route = NULL;

    /* ---- round 5: the client-mapping hooks (doc 13.1, D2) ---- */
    struct linuxdrm_ciuki_owner o = {0};
    linuxdrm_kernel_owner_hooks(&o);
    CHECK(o.map_client && o.revoke_client && o.unmap_client);
    proc_a.memory = space_a; proc_b.memory = space_b;
    struct linuxdrm_ciuki_map *m = (struct linuxdrm_ciuki_map *)&adapter_map;
    uint32_t address = 0;
    void *cookie = NULL;
    unsigned heap0 = heap_live;
    current_proc = NULL;
    CHECK(o.map_client(NULL, m, 2, 3, &address, &cookie) == -EINVAL);
    current_proc = &proc_a;
    CHECK(o.map_client(NULL, m, 0, 3, &address, &cookie) == -EINVAL);
    CHECK(o.map_client(NULL, m, (64u << 20) / 4096u + 1, 3, &address, &cookie) == -EINVAL);
    map_shared_error = -ENOMEM;                                /* no address space: nothing kept */
    CHECK(o.map_client(NULL, m, 2, 3, &address, &cookie) == -ENOMEM && heap_live == heap0);
    map_shared_error = 0;
    map_frames[0] = 0x2000000u | 1u | LINUXDRM_CIUKI_FRAME_VALID;    /* WC */
    map_frames[1] = 0x2001000u | 2u | LINUXDRM_CIUKI_FRAME_VALID;    /* UC */
    CHECK(!o.map_client(NULL, m, 2, 3, &address, &cookie) && address == 0x50000000u && cookie);
    CHECK(area_maps == 1 && area_prot == 3 && area_max == 3);  /* maximum = the MAP's: never executable */
    /* Pages carry the frame's memory type in the PTE bits. */
    CHECK(area.page(area.object, 0) == (0x2000000u | PTE_PWT) && area.page(area.object, 1) == (0x2001000u | PTE_PCD | PTE_PWT));
    /* A revoke makes pages absent; the fault takes the reservation and asks the adapter again. */
    o.revoke_client(NULL, cookie, 1, 1);
    CHECK(area_revokes == 1 && last_revoke_base == 0x50001000u && last_revoke_bytes == 4096u);
    map_frames[1] = 0;
    CHECK(!area.page(area.object, 1));
    uint32_t frame = 0;
    CHECK(!area.fault(area.object, 1, &frame) && frame == (0x2001000u | PTE_PWT) && faults_locked == 1 && !locked);
    CHECK(area.fault(area.object, 7, &frame) == -EFAULT && !frame);
    /* A fault in flight holds a reference: the area's release waits for it. */
    area.retain(area.object);
    /* UNMAP from another process is refused; from the mapping's own, the
     * area goes and the last reference releases the adapter's record. */
    current_proc = &proc_b;
    CHECK(o.unmap_client(NULL, cookie) == -EINVAL && !area_unmaps);
    current_proc = &proc_a;
    CHECK(!o.unmap_client(NULL, cookie) && area_unmaps == 1 && !map_released);
    area.release(area.object);
    CHECK(map_released == 1 && heap_live == heap0 && !locked);
    /* fx-i915 round 9: user memory and PAT. user_pin names a live process
     * (its space, P2V of every frame, the record as the token); a process
     * that is not live, an address past 4 GiB or the memory core's refusal
     * answer -EFAULT/the error; user_plain asks the core. The memory core's
     * notifier (installed at init) reaches the layer under the reservation
     * only while some process has interval notifiers; the destroy is the
     * release. pat_enabled is the kernel's PAT state. */
    CHECK(notifier && p->user_pin && p->user_unpin && p->user_plain && p->pat_enabled);
    proc_a.pid = 41; proc_b.pid = 42; proc_a.state = PROC_LIVE; proc_b.state = PROC_STOPPING;
    {
        uint32_t ubus[2] = { 0 };
        void *uvirt[2] = { 0 }, *token = NULL;
        CHECK(!p->user_pin(p->ctx, 41, 0x60000000u, 2, 1, ubus, uvirt, &token) && upins == 1 && token == &upin);
        CHECK(ubus[0] == POOL_BASE + 8 * 4096u && uvirt[1] == pool + 9 * 4096u);
        p->user_unpin(p->ctx, token);
        CHECK(uunpins == 1);
        CHECK(p->user_pin(p->ctx, 42, 0x60000000u, 2, 1, ubus, uvirt, &token) == -EFAULT);    /* not live */
        CHECK(p->user_pin(p->ctx, 43, 0x60000000u, 2, 1, ubus, uvirt, &token) == -EFAULT);    /* no process */
        CHECK(p->user_pin(p->ctx, 41, 0x100000000ull, 2, 1, ubus, uvirt, &token) == -EFAULT);
        upin_error = -ENOMEM;
        CHECK(p->user_pin(p->ctx, 41, 0x60000000u, 2, 1, ubus, uvirt, &token) == -ENOMEM && upins == 1);
        upin_error = 0;
        CHECK(p->user_plain(p->ctx, 41, 0x60000000u, 8192u) == 1 && !p->user_plain(p->ctx, 41, 0x60000000u, 4096u));
        CHECK(!p->user_plain(p->ctx, 42, 0x60000000u, 8192u) && uplain_calls == 2);
        struct linuxdrm_kernel_stats ust;
        notifier(&proc_a, 0x60000000u, 0x60002000u, false);                   /* nobody watches */
        CHECK(!invalidations && !locked);
        watched = 1;
        notifier(&proc_a, 0x60000000u, 0x60002000u, false);
        CHECK(invalidations == 1 && inv_pid == 41 && inv_base == 0x60000000u && inv_end == 0x60002000u && !locked);
        notifier(&proc_a, 0x10000u, 0xbfff0000u, true);
        CHECK(releases == 1 && invalidations == 1 && !locked);
        notifier(NULL, 0x60000000u, 0x60002000u, false);
        linuxdrm_kernel_get_stats(&ust);
        CHECK(ust.user_notifications == 2);
        watched = 0;
        cpu_pat = true;
        CHECK(p->pat_enabled(p->ctx) == 1);
        cpu_pat = false;
        CHECK(p->pat_enabled(p->ctx) == 0);
        cpu_pat = true;
        /* fx-patwc: arch_phys_wc_add/del through the platform (the layer's
         * linuxdrm_phys_wc_add): nothing with PAT WC; without it (no PAT,
         * or the PAT-erratum CPUs) the kernel's device pair, its handle
         * given back at del; a refusal counted, never deleted; ranges past
         * 4 GiB or empty refused before the kernel is asked. */
        CHECK(p->phys_wc_add && p->phys_wc_del);
        CHECK(p->phys_wc_add(p->ctx, 0xd0000000u, 128u << 20) == 0 && phys_wc_adds == 1);
        CHECK(phys_wc_base == 0xd0000000u && phys_wc_bytes == 128u << 20);
        cpu_pat = false; phys_wc_answer = 1003;
        CHECK(p->phys_wc_add(p->ctx, 0xa0000000u, 64u << 20) == 1003 && phys_wc_adds == 2);
        struct linuxdrm_kernel_stats wst;
        linuxdrm_kernel_get_stats(&wst);
        CHECK(wst.phys_wc_pairs == 1 && wst.phys_wc_refused == 0);
        /* Round 2 (F5): a del the kernel says named no live use (a stale
         * handle) leaves the count alone. */
        phys_wc_del_answer = false;
        p->phys_wc_del(p->ctx, 1003);
        linuxdrm_kernel_get_stats(&wst);
        CHECK(phys_wc_dels == 1 && wst.phys_wc_pairs == 1);
        phys_wc_del_answer = true; phys_wc_dels = 0;
        p->phys_wc_del(p->ctx, 1003);
        CHECK(phys_wc_dels == 1 && phys_wc_deleted == 1003);
        linuxdrm_kernel_get_stats(&wst);
        CHECK(wst.phys_wc_pairs == 0);
        phys_wc_answer = -28;
        CHECK(p->phys_wc_add(p->ctx, 0xa0000000u, 64u << 20) == -28);
        p->phys_wc_del(p->ctx, -28); p->phys_wc_del(p->ctx, 0);
        CHECK(phys_wc_dels == 1);
        CHECK(p->phys_wc_add(p->ctx, 0x100000000ull, 4096) == -EINVAL && p->phys_wc_add(p->ctx, 0xfffff000u, 8192) == -EINVAL);
        CHECK(p->phys_wc_add(p->ctx, 0xa0000000u, 0) == -EINVAL && phys_wc_adds == 3);
        linuxdrm_kernel_get_stats(&wst);
        CHECK(wst.phys_wc_pairs == 0 && wst.phys_wc_refused == 1);
        cpu_pat = true; phys_wc_answer = 0;
    }
    /* fx-radeonops final round: power_supply_is_system_supplied (Linux 6.1
     * power_supply_core.c) from the power-source record: no active provider
     * or an unknown line is Linux's no-supply answer (1); ACPI or APM AC
     * off-line 0, on-line 1; APM's backup line counts as supplied (1). */
    CHECK(p->power_supplied);
    power_record = (struct power_source_snapshot){0};
    CHECK(p->power_supplied(p->ctx) == 1);
    power_record.active = true; power_record.provider = POWER_SOURCE_ACPI;
    power_record.status.ac = 0; CHECK(p->power_supplied(p->ctx) == 0);
    power_record.status.ac = 1; CHECK(p->power_supplied(p->ctx) == 1);
    power_record.status.ac = POWER_SOURCE_UNKNOWN; CHECK(p->power_supplied(p->ctx) == 1);
    power_record.provider = POWER_SOURCE_APM;
    power_record.status.ac = 0; CHECK(p->power_supplied(p->ctx) == 0);
    power_record.status.ac = 2; CHECK(p->power_supplied(p->ctx) == 1);
    power_record.active = false; power_record.status.ac = 0; CHECK(p->power_supplied(p->ctx) == 1);
    power_record = (struct power_source_snapshot){0};
    test_stolen_memory(p);
    printf("linuxdrm kernel platform (fx-radeonops): power_supplied from the power-source record (no provider or "
           "unknown 1, AC off-line 0, on-line 1, APM backup 1) PASS\n");
    printf("linuxdrm kernel platform (fx-i915 round 9): user_pin/user_unpin/user_plain on the live process's long-lived "
           "pins (not live, no process, past 4 GiB, the core's error), the memory core's notifier forwarded under the "
           "reservation only while watched (invalidate, release at destroy), pat_enabled from the kernel's PAT, "
           "fx-patwc arch_phys_wc_add/del (handles, refusals, bounds) PASS\n");
    printf("linuxdrm kernel platform (fx-r300 round 8, D24): ioremap/iounmap through the kernel's freeable "
           "device-memory mappings (WC/UC, applied type, cached and 64-bit refused) PASS\n");
    printf("linuxdrm kernel platform (round 5): memory types, vmap with the pages' own type, non-WB runs retained, "
           "unmap revokes, IRQ route (attach/detach/busy/polled), client-mapping hooks (types, revoke, locked fault, "
           "foreign UNMAP, deferred release) PASS\n");
    printf("linuxdrm kernel platform: alloc classes, DMA runs (mask, linear map, alias, pin, zero, ISA zone, retained pins), "
           "polled IRQ, masking, clock, one initialisation PASS\n");
    return 0;
}
