/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12 round 2: kernel binding of the Voodoo Graphics (121a:0001) /
 * Voodoo2 (121a:0002) owner (voodoo_owner.h). docs/design/f7-family-3dfx-
 * voodoo.md "fx-voodoo12", round 2.
 *
 *   - Boot (voodoo_boot, init.c platform devices): identity only, as Linux
 *     sstfb_id_tbl matches the two IDs; the first function in bus order is
 *     used. Part 8 also reserves the first same-chip peer before detection;
 *     original hardware straps decide whether that owned pair is SLI.
 *     Other functions are reported once and left alone.
 *     No register or configuration access at boot (round 2 point 8: the
 *     full bring-up runs at the first session, as Glide's grSstWinOpen).
 *     Round 3: the first CM_VOODOO_QUERY runs Glide's detection path
 *     (grGlideInit: sst1InitRegisters with sst1InitFillDeviceInfo;
 *     voodoo_owner_detect) and later QUERYs answer from its kept result.
 *     Round 5 (point 1, correcting round 4's point 8): the board is shut
 *     down and back in pass-through when the program is done with it, as
 *     Glide's grSstWinClose and grGlideShutdown (run by DllMain's
 *     DLL_PROCESS_DETACH) shut it down on Windows 9x: after the QUERY's
 *     detection, at CLOSE, at the owning process's exit, after a refused
 *     OPEN; the next program's OPEN brings it up again. The terminal power
 *     sequence ends a session whose process is still there
 *     (voodoo_power_down). Standby does nothing to the board, as the 3dfx
 *     Windows 9x driver has no APM suspend/resume handling.
 *   - The claim: BAR0's 16 MiB in the resource registry, mapped as Glide's
 *     sst1InitCaching splits it (cvg sst1init.c:1136-1215): the register
 *     range uncached; the command FIFO window, the LFB and texture space
 *     write-combined where the CPU's PAT gives WC (vmm_ioremap). Round 3:
 *     on a CPU without PAT WC (Pentium II class) the variable MTRRs Glide
 *     programs (mtrr_device_write_combining: sst1InitCachingOn's 16 MiB WC
 *     on Voodoo Graphics; sst1InitCaching's 8 MiB WC + 4 KiB UC on
 *     Voodoo2), under which the UC- alias vmm_ioremap then gives is WC; the
 *     register alias stays UC (PCD|PWT; SDM Table 12-7). Linux sstfb maps
 *     with plain ioremap and programs none (v6.1 sstfb.c:1371-1378).
 *   - PCI configuration: only the registers the upstream sequences write
 *     (initEnable 40h, busSnoop 44h/48h, siProcess 54h, VCLK C0h/E0h);
 *     SST-1's original SLI sequence may also switch the reserved peer's
 *     BAR0 between the two claimed bases. Other writes are refused.
 *   - Clients: CIUKI_DRM_VOODOO_TOKEN render3d calls (abi.h) in the calling
 *     thread, one session per board, owned by the opening process.
 *   - Hooks: process exit ends the owner's session (relay back to VGA,
 *     then the board's shutdown; round 5); the desktop presenter grants the relay (no other
 *     program's full-screen lease, no DOS full screen) and revokes it on a
 *     mode change, a lease change and the secure attention sequence. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/cpu.h>
#include <ciuki/display.h>
#include <ciuki/display_addin.h>
#include <ciuki/kpages.h>
#include <ciuki/boot_buffers.h>
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>
#include <ciuki/process.h>
#include <ciuki/power_stage.h>
#include <ciuki/registry.h>
#include <ciuki/sync.h>
#include <ciuki/timing.h>
#include <ciuki/uaddr.h>
#include <ciuki/user_trap.h>
#include "voodoo_owner.h"
#include "voodoo_regs.h"
#include "voodoo_binding.h"

/* The functions this binding owns: Linux v6.1 sstfb.c sstfb_id_tbl
 * (:1486-1492), PCI_DEVICE(PCI_VENDOR_ID_3DFX, PCI_DEVICE_ID_3DFX_VOODOO /
 * _VOODOO2); the hardware ledger reads this table. */
static const struct display_match matches[] = {
    {0x121a, 0x0001, 0, 0}, {0x121a, 0x0002, 0, 0},
};

#define BAR0_BYTES (16u << 20)
#define UC_BYTES (2u << 20)                /* FBI/TMU registers and their aliases */
#define READ_BAND_BYTES 16384u            /* window copy rows per pass */

static struct voodoo_owner *owner_storage;
int voodoo_buffers_reserve(void)
{
    if (!owner_storage) owner_storage=kpages_alloc(sizeof(*owner_storage));
    return owner_storage ? 0 : -ENOMEM;
}
static struct kmutex lock;
/* Part 13: the task executing a trapped instruction under `lock` (the
 * fault and step hooks); the kernel-copy path refuses it (the mutex is
 * not recursive). */
static struct task *trap_thread;
/* Part 13 (review r1 finding 5): the session process's space and pid of the
 * registered trapped window (ua_trap_set), under `lock`; compared only. */
static const struct uaddr *trap_space;
static uint32_t trap_pid;
struct voodoo_endpoint {
    struct pci_func pci;
    int handle;
    gen_t generation;
    volatile uint8_t *mapped_uc, *mapped_wc;
    int cache_mode, mtrr_state;
    uint32_t cache_phys, cache_bytes;
    bool shared_decode;
};
static struct voodoo_endpoint endpoints[2] = {{.handle=-1}, {.handle=-1}};
static unsigned endpoint_count;
static bool present;
static uint32_t others;
static bool lost_logged;

/* Called by the presenter (display worker, a lease grant, DOS full screen):
 * never waits behind a long board request. When the lock is busy the
 * revocation is left pending and its holder applies it before unlocking
 * (relay_unlock), so the monitor comes back within one request. */
static const char *volatile pending_reason;
static void apply_revoke(const char *reason)
{
    if (!owner_storage->fullscreen) return;
    voodoo_owner_revoke(owner_storage, reason, false);
    klog("[voodoo] relay revoked pid=%u reason=%s", owner_storage->session, reason ? reason : "-");
}
static void relay_unlock(void)
{
    const char *reason = __atomic_exchange_n(&pending_reason, (const char *)0, __ATOMIC_ACQ_REL);
    if (reason) apply_revoke(reason);
    kmutex_unlock(&lock);
}
/* ---- hardware access (struct voodoo_io) ---- */
#ifdef VOODOO_BINDING_HOST
/* tests/host/voodoo_binding_test.c: the chip model behind the same calls
 * (configuration space and BAR0 offsets), as tdfx/driver.c's TDFX_HOST. */
uint32_t voodoo_host_cfg_read(unsigned endpoint, uint32_t offset);
void voodoo_host_cfg_write(unsigned endpoint, uint32_t offset, uint32_t value);
uint32_t voodoo_host_read(unsigned endpoint, uint32_t offset);
uint32_t voodoo_host_lfb(unsigned endpoint, uint32_t offset, uint32_t bytes, uint32_t store, uint32_t value);
void voodoo_host_write(unsigned endpoint, uint32_t offset, uint32_t value);
void voodoo_host_write16(unsigned endpoint, uint32_t offset, uint32_t value);
void voodoo_host_drain(void);
#define wc_drain voodoo_host_drain
#else
#define wc_drain cpu_write_drain
#endif
static uint32_t cfg_address(const struct voodoo_endpoint *p, uint32_t offset)
{
    return 0x80000000u | (uint32_t)p->pci.bus << 16 | (uint32_t)p->pci.dev << 11 | (uint32_t)p->pci.fn << 8 | (offset & 0xfcu);
}
static uint32_t io_cfg_read(void *ctx, uint32_t offset)
{
    struct voodoo_endpoint *p = ctx;
#ifdef VOODOO_BINDING_HOST
    if (cfg_address(p, offset)) return voodoo_host_cfg_read((unsigned)(p-endpoints), offset);
#endif
    uint32_t f = irq_save();
    outl(0xcf8, cfg_address(p, offset));
    uint32_t v = inl(0xcfc);
    irq_restore(f);
    return v;
}
bool voodoo_config_write_allowed(uint32_t offset)
{
    return offset == VD_PCI_INIT_ENABLE || offset == VD_PCI_BUS_SNOOP0 || offset == VD_PCI_BUS_SNOOP1 ||
           offset == VD_PCI_SIPROCESS || offset == VD_PCI_VCLK_ENABLE || offset == VD_PCI_VCLK_DISABLE;
}
static void io_cfg_write(void *ctx, uint32_t offset, uint32_t value)
{
    struct voodoo_endpoint *p = ctx;
    static bool refused_logged;
    /* Only the owned SST-1 peer may move, and only between the two ranges
     * held by this binding. No process supplies an address. */
    bool paired_bar = offset == 0x10u && endpoint_count == 2u && p == &endpoints[1] && p->pci.device == 1u &&
        (value == (endpoints[0].pci.bar[0] & ~15u) || value == (p->pci.bar[0] & ~15u));
    if (!voodoo_config_write_allowed(offset) && !paired_bar) {
        if (!refused_logged) klog("[voodoo] config write refused offset=%02x", offset);
        refused_logged = true;
        return;
    }
#ifdef VOODOO_BINDING_HOST
    if (cfg_address(p, offset)) voodoo_host_cfg_write((unsigned)(p-endpoints), offset, value);
#else
    uint32_t f = irq_save();
    outl(0xcf8, cfg_address(p, offset));
    outl(0xcfc, value);
    irq_restore(f);
#endif
    if (paired_bar) {
        if ((io_cfg_read(ctx, offset) & ~15u) != value) {
            owner_storage->board.fault = owner_storage->peer_board.fault = -EIO;
            owner_storage->board.reason = owner_storage->peer_board.reason = "bar_readback";
            return;
        }
        p->shared_decode = value == (endpoints[0].pci.bar[0] & ~15u);
    }
}
static struct voodoo_endpoint *decode_endpoint(struct voodoo_endpoint *p)
{
    return p->shared_decode ? &endpoints[0] : p;
}
static volatile uint32_t *word(struct voodoo_endpoint *p, uint32_t offset)
{
    return offset < UC_BYTES ? (volatile uint32_t *)(p->mapped_uc + offset) : (volatile uint32_t *)(p->mapped_wc + (offset - UC_BYTES));
}
static uint32_t io_read(void *ctx, uint32_t offset)
{
    struct voodoo_endpoint *p = ctx;
    p = decode_endpoint(p);
    if (offset >= BAR0_BYTES) return 0xffffffffu;
    if (offset >= UC_BYTES) wc_drain();            /* WC stores land before an LFB read (PAT or MTRR WC) */
#ifdef VOODOO_BINDING_HOST
    return voodoo_host_read((unsigned)(p-endpoints), offset & ~3u);
#endif
    return *word(p, offset & ~3u);
}
/* fx-tdfxfin Part 11 (voodoo_io.lfb): the application's operand repeated
 * with its own width and byte address on the same WC/UC alias. x86 permits
 * the unaligned forms; the processor splits them into the same bus cycles
 * (Intel SDM Vol. 3A 9.1.1, 12.3.1). The packed types make the access well
 * defined for the compiler without changing its width. */
typedef uint16_t __attribute__((aligned(1), may_alias)) voodoo_u16_bus;
typedef uint32_t __attribute__((aligned(1), may_alias)) voodoo_u32_bus;
static uint32_t io_lfb(void *ctx, uint32_t offset, uint32_t bytes, uint32_t store, uint32_t value)
{
    struct voodoo_endpoint *p = ctx;
    p = decode_endpoint(p);
    uint32_t none = bytes >= 4u ? 0xffffffffu : (1u << (8u * bytes)) - 1u;
    if ((bytes != 1u && bytes != 2u && bytes != 4u) || offset < VD_LFB_ADDR || offset > VD_TEX_ADDR - bytes)
        return store ? 0u : none;
    if (!store) wc_drain();                       /* earlier WC stores land before the load */
#ifdef VOODOO_BINDING_HOST
    return voodoo_host_lfb((unsigned)(p-endpoints), offset, bytes, store, value);
#else
    volatile uint8_t *at = p->mapped_wc + (offset - UC_BYTES);
    if (store) {
        if (bytes == 1u) *at = (uint8_t)value;
        else if (bytes == 2u) *(volatile voodoo_u16_bus *)(volatile void *)at = (uint16_t)value;
        else *(volatile voodoo_u32_bus *)(volatile void *)at = value;
        return 0;
    }
    if (bytes == 1u) return *at;
    if (bytes == 2u) return *(volatile voodoo_u16_bus *)(volatile void *)at;
    return *(volatile voodoo_u32_bus *)(volatile void *)at;
#endif
}
static void io_write(void *ctx, uint32_t offset, uint32_t value)
{
    struct voodoo_endpoint *p = ctx;
    p = decode_endpoint(p);
    if (offset >= BAR0_BYTES) return;
#ifdef VOODOO_BINDING_HOST
    voodoo_host_write((unsigned)(p-endpoints), offset & ~3u, value); return;
#endif
    *word(p, offset & ~3u) = value;
}
static void io_write16(void *ctx, uint32_t offset, uint32_t value)
{
    struct voodoo_endpoint *p = ctx;
    p = decode_endpoint(p);
    if (offset < UC_BYTES || offset >= BAR0_BYTES) return;     /* LFB only */
#ifdef VOODOO_BINDING_HOST
    voodoo_host_write16((unsigned)(p-endpoints), offset, value); return;
#endif
    *(volatile uint16_t *)(p->mapped_wc + (offset - UC_BYTES)) = (uint16_t)value;
}
static uint64_t io_now(void *ctx)
{
    (void)ctx;
    uint64_t per_ms=ktime_tsc_per_ms();
    if (!cpu_tsc_available() || !per_ms) return ktime_ticks() * 1000u;
    uint64_t c = ktime_cycles();
    return c / per_ms * 1000u + c % per_ms * 1000u / per_ms;
}
static void io_delay(void *ctx, uint32_t us)
{
    uint64_t start = io_now(ctx);
    while (us) {
        uint32_t part = us > 1000u ? 1000u : us;
        if (udelay(part)) { while (io_now(ctx) - start < us) __asm__ volatile("pause"); return; }
        us -= part;
    }
}

/* ---- presenter (struct voodoo_display) ---- */
static int display_acquire(void *ctx)
{
    (void)ctx;
    /* Owner decision 3: the board takes the monitor through the relay while
     * the desktop keeps running on the primary adapter. Refused while DOS
     * owns the screen or another program holds a full-screen lease (or a
     * lease is changing hands): the session then stays windowed (point 9). */
    if (display_dos_fullscreen_active()) return -EBUSY;
    if (display_present_active() && !display_present_holder(owner_storage->session)) return -EBUSY;
    klog("[voodoo] relay 3d pid=%u", owner_storage->session);
    return 0;
}
static void display_release(void *ctx)
{
    (void)ctx;
    klog("[voodoo] relay vga pid=%u monitor=%d", owner_storage->session, owner_storage->board.monitor);
}

/* ---- boot: identity ---- */
static int endpoint_reserve(struct voodoo_endpoint *p)
{
    uint32_t phys = p->pci.bar[0] & ~15u, size = pci_bar_bytes(&p->pci, 0);
    if ((p->pci.bar[0] & 7u) || !phys || (phys & (BAR0_BYTES-1u)) ||
        phys > UINT32_MAX-BAR0_BYTES || size < BAR0_BYTES) {
        klog("[voodoo] board refused pci=121a:%04x at=%02x:%02x.%u bar0=%08x size=%u reason=bar", p->pci.device,
             p->pci.bus, p->pci.dev, p->pci.fn, p->pci.bar[0], size);
        return -ENODEV;
    }
    p->handle = registry_claim(RES_MMIO, phys, phys + BAR0_BYTES, "voodoo", false);
    if (p->handle < 0) {
        klog("[voodoo] board refused pci=121a:%04x reason=claim error=%d", p->pci.device, p->handle);
        return p->handle;
    }
    p->generation = registry_get((unsigned)p->handle)->generation;
    if (!mtrr_pat_write_combining()) {
        bool cvg = p->pci.device == 2u;
        p->mtrr_state = mtrr_device_write_combining(phys, cvg ? 8u << 20 : BAR0_BYTES, cvg ? 4096u : 0u) ? 1 : -1;
        if (p->mtrr_state > 0) { p->cache_phys = phys; p->cache_bytes = cvg ? 8u << 20 : BAR0_BYTES; }
    }
    p->mapped_uc = vmm_map_mmio(phys, UC_BYTES, true);
    p->mapped_wc = vmm_ioremap(phys + UC_BYTES, BAR0_BYTES - UC_BYTES, VMM_CACHE_WC, &p->cache_mode);
    if (!p->mapped_uc || !p->mapped_wc || registry_activate(p->handle, p->generation) < 0) {
        klog("[voodoo] board refused pci=121a:%04x reason=map", p->pci.device);
        return -EIO;
    }
    return 0;
}
static int voodoo_bind(const struct pci_func *candidate)
{
    if (!owner_storage) return -ENOMEM;
    if (present) return -EBUSY;
    struct voodoo_pci_id ids[32];
    const struct pci_func *fns[32];
    unsigned n = 0;
    for (unsigned i = 0; i < pci_count() && n < 32u; i++) {
        const struct pci_func *f = pci_get(i);
        bool listed = false;
        for (unsigned k = 0; f && k < sizeof(matches) / sizeof(*matches); k++)
            listed = listed || (f->vendor == matches[k].vendor && f->device == matches[k].device);
        if (!listed) continue;
        ids[n] = (struct voodoo_pci_id){f->vendor, f->device};
        fns[n++] = f;
    }
    int pick = voodoo_pick_board(ids, n, &others);
    if (pick < 0) return -ENODEV;
    if (candidate && (candidate->bus!=fns[pick]->bus || candidate->dev!=fns[pick]->dev ||
                      candidate->fn!=fns[pick]->fn)) return -ENODEV;
    endpoint_count = 1;
    endpoints[0].pci = *fns[pick];
    /* Original SLI detection needs a real second same-chip card. Reserve
     * its complete aperture before any original init access. A different
     * family card remains an independently reported add-in. */
    for (unsigned i = (unsigned)pick + 1u; i < n; i++) {
        if (fns[i]->device != endpoints[0].pci.device) continue;
        endpoints[1].pci = *fns[i];
        endpoint_count = 2;
        if (others) others--;
        break;
    }
    for (unsigned i = 0; i < endpoint_count; i++) {
        int e = endpoint_reserve(&endpoints[i]);
        if (e) return e; /* module exit releases every already reserved domain */
    }
    kmutex_init_named(&lock, "voodoo");
    const struct voodoo_io io = {&endpoints[0], io_cfg_read, io_cfg_write, io_read, io_write, io_write16, io_now, io_delay,
        io_lfb};
    const struct voodoo_display display = {0, display_acquire, display_release};
    int e=voodoo_owner_claim(owner_storage, &io, endpoints[0].pci.device, endpoints[0].pci.revision, &display);
    if (!e && endpoint_count == 2u) {
        struct voodoo_io peer_io = io;
        peer_io.ctx = &endpoints[1];
        const uint32_t bases[2] = {endpoints[0].pci.bar[0] & ~15u, endpoints[1].pci.bar[0] & ~15u};
        e = voodoo_owner_claim_peer(owner_storage, &peer_io, endpoints[1].pci.revision, bases);
    }
    if (e) return e;  /* the rejected binding's module exit withdraws its resources */
    present = true;
    klog("[voodoo] board pci=121a:%04x rev=%u at=%02x:%02x.%u bar0=%08x cache=%s others=%u detect=first-query bringup=per-program shutdown=per-program",
         endpoints[0].pci.device, endpoints[0].pci.revision, endpoints[0].pci.bus, endpoints[0].pci.dev, endpoints[0].pci.fn, endpoints[0].pci.bar[0] & ~15u,
         /* fx-patwc: the MTRR method first (vmm_ioremap now reports WC under
          * the device pair too); "uc+wc" is the PAT method. */
         endpoints[0].mtrr_state > 0 ? (endpoints[0].pci.device == 0x0002u ? "uc+mtrr-wc8" : "uc+mtrr-wc16") : endpoints[0].cache_mode == VMM_CACHE_WC ? "uc+wc"
                                             : "uc", others);
    return 0;
}
/* Direct family harness entry; the kernel uses the manifest's bind method. */
void voodoo_boot(void) { (void)voodoo_bind(NULL); }

/* ---- clients: CIUKI_DRM_VOODOO_TOKEN ---- */
static uint32_t max_bytes(unsigned command)
{
    switch (command) {
    case CM_VOODOO_IDENTITY:
    case CM_VOODOO_PAIR_READY:
    case CM_VOODOO_QUERY:
    case CM_VOODOO_OPEN: return sizeof(struct cm_voodoo_info);
    case CM_VOODOO_ALLOC_BUFFERS: return sizeof(struct cm_voodoo_buffers);
    case CM_VOODOO_RECORDS:
    case CM_VOODOO_PACKETS: return 8u + VOODOO_MAX_WORDS * 4u;
    case CM_VOODOO_RELAY: return sizeof(struct cm_voodoo_relay);
    case CM_VOODOO_READ: return sizeof(struct cm_voodoo_read) + 1024u * 768u * 2u;
    case CM_VOODOO_READ_BUFFER: return sizeof(struct cm_voodoo_read_buffer) + 1024u * 768u * 2u;
    case CM_VOODOO_GAMMA: return sizeof(struct cm_voodoo_gamma);
    case CM_VOODOO_LFB_ACCESS: return sizeof(struct cm_voodoo_lfb_access);
    case CM_VOODOO_LFB_TRAP: return sizeof(struct cm_voodoo_lfb_trap);
    case CM_VOODOO_GAMMA_VALUE: return sizeof(struct cm_voodoo_gamma_value) + CM_VOODOO_INI_MAX_TEXT;
    case CM_VOODOO_PAIR_VIDEO:
    case CM_VOODOO_QUERY_VIDEO:
    case CM_VOODOO_OPEN_VIDEO: return sizeof(struct cm_voodoo_video) + CM_VOODOO_INI_MAX_TEXT;
    case CM_VOODOO_QUERY_INI:
    case CM_VOODOO_OPEN_INI: return sizeof(struct cm_voodoo_ini) + CM_VOODOO_INI_MAX_TEXT;
    default: return 0;
    }
}
struct ini_memory_page { struct ini_memory_page *next; size_t bytes, used, live; };
struct ini_memory { struct ini_memory_page *pages; size_t bytes; };
/* Small original parser nodes share pages; charging one page per node
 * would turn a legal 1 MiB input into hundreds of MiB on the baseline. */
static struct ini_memory ini_memory;
union ini_memory_header { max_align_t alignment; struct ini_memory_page *page; };
static void *ini_allocate(void *ctx, size_t bytes)
{
    struct ini_memory *arena = ctx;
    size_t alignment = _Alignof(max_align_t);
    if (bytes > CG_INI_MAX_MEMORY - sizeof(union ini_memory_header) - alignment) return NULL;
    size_t need = (bytes + sizeof(union ini_memory_header) + alignment - 1u) & ~(alignment - 1u);
    struct ini_memory_page *page = arena->pages;
    if (!page || need > page->bytes - page->used) {
        size_t header = (sizeof(*page) + alignment - 1u) & ~(alignment - 1u);
        size_t total = PAGE_ALIGN_UP(header + need);
        if (total > CG_INI_MAX_MEMORY - arena->bytes) return NULL;
        page = kpages_alloc(total);
        if (!page) return NULL;
        *page = (struct ini_memory_page){arena->pages, total, header, 0};
        arena->pages = page; arena->bytes += total;
    }
    union ini_memory_header *p = (void *)((uint8_t *)page + page->used);
    p->page = page; page->used += need; page->live++;
    return p + 1;
}
static void ini_release(void *ctx, void *memory)
{
    struct ini_memory *arena = ctx;
    union ini_memory_header *p = (union ini_memory_header *)memory - 1;
    struct ini_memory_page *page = p->page;
    if (--page->live) return;
    struct ini_memory_page **link = &arena->pages;
    while (*link && *link != page) link = &(*link)->next;
    if (*link) *link = page->next;
    arena->bytes -= page->bytes;
    kpages_free(page, page->bytes);
}
static void log_open(int e, uint32_t pid, const struct cm_voodoo_info *i)
{
    const struct voodoo_board *b = &owner_storage->board;
    if (e) { klog("[voodoo] open pid=%u result=%d reason=%s", pid, e, b->reason ? b->reason : "-"); return; }
    klog("[voodoo] start pci=121a:%04x dac=%u fbi=%uMB tmus=%u tmu=%u/%uMB grx=%uMHz mode=%ux%u@%u video=%ubpp "
         "vclk=m%u/n%u/p%u/l%u/ib%u nand=%u nor=%u ft=%u tf=%u/%u fullscreen=%u monitor=%d texclear=%u pid=%u master=%u peer_monitor=%d",
         owner_storage->device, i->dac, i->fbi_mb, i->tmus, i->tmu_mb[0], i->tmu_mb[1], b->grx_mhz, i->width, i->height,
         i->refresh, b->video16 ? 16u : 24u, b->vid_pll.m, b->vid_pll.n, b->vid_pll.p, b->vid_pll.l, b->vid_pll.ib,
         b->nand_tree, b->nor_tree, b->ft_clkdel, b->tf_clkdel[0], b->tf_clkdel[1], i->fullscreen, b->monitor,
         b->texture_cleared, pid, i->master_index, i->peer_monitor);
}
/* Round 3: Glide's detection at the first QUERY (voodoo_owner_detect). */
static void log_detect(int e, uint32_t pid)
{
    const struct voodoo_found *f = &owner_storage->found;
    if (e) { klog("[voodoo] detect pid=%u result=%d reason=%s", pid, e, owner_storage->board.reason ? owner_storage->board.reason : "-"); return; }
    klog("[voodoo] detect pci=121a:%04x dac=%u fbi=%uMB tmus=%u tmu=%u/%uMB pid=%u", owner_storage->device, f->dac, f->fbi_mb,
         f->tmus, f->tmu_mb[0], f->tmu_mb[1], pid);
}
/* READ and READ_BUFFER in bands: the record is x, y, width, height (and
 * the buffer), the 16-bit pixels follow it. The owner runs one band of rows
 * at a time on a kernel page buffer (same record, band rows), which is then
 * copied into the caller's pixels; no allocation scales with the frame. */
static int read_banded(uint32_t pid, struct process *p, unsigned command, uint32_t address, uint32_t bytes)
{
    uint32_t head = command == CM_VOODOO_READ ? (uint32_t)sizeof(struct cm_voodoo_read)
                                              : (uint32_t)sizeof(struct cm_voodoo_read_buffer);
    uint32_t r[5] = {0};                         /* x, y, width, height [, buffer] */
    if (bytes < head) return -EINVAL;
    if (ua_read(p->memory, r, address, head)) return -EFAULT;
    if (!r[2] || r[2] > 1024u || !r[3] || (uint64_t)r[2] * r[3] * 2u > bytes - head) return -EINVAL;
    uint8_t *band = kpages_alloc(READ_BAND_BYTES + 32u);
    if (!band) return -ENOMEM;
    uint32_t rows = READ_BAND_BYTES / (r[2] * 2u), at = address + head;
    int e = 0;
    for (uint32_t y = 0; y < r[3] && !e; y += rows) {
        uint32_t part[5] = {r[0], r[1] + y, r[2], r[3] - y < rows ? r[3] - y : rows, r[4]};
        uint32_t pixels = part[2] * part[3] * 2u;
        for (uint32_t i = 0; i < head; i++) band[i] = ((const uint8_t *)part)[i];
        kmutex_lock(&lock);
        e = voodoo_owner_control(owner_storage, pid, command, band, head + pixels);
        relay_unlock();
        if (!e && ua_write(p->memory, at, band + head, pixels)) e = -EFAULT;
        at += pixels;
    }
    kpages_free(band, READ_BAND_BYTES + 32u);
    return e;
}
/* fx-tdfxfin Part 11: a registered trapped range lies in the caller's user
 * space (ua transfer bounds), so only the process's own faults reach it. */
static bool trap_range_user(const struct process *p, const void *record, uint32_t bytes)
{
    const struct cm_voodoo_lfb_trap *t = record;
    if (bytes != sizeof(*t) || !t->enable) return true;
    uint32_t low = p->memory && p->memory->win32 ? CIUKI_W32_LOW : CIUKI_IMAGE_BASE;
    return t->address >= low && t->address < CIUKI_MAIN_STACK_LIMIT &&
        t->bytes <= CIUKI_MAIN_STACK_LIMIT - t->address;
}
/* The faulting thread's instruction on its session's trapped range: one
 * exact LFB operand per window operand (voodoo_owner_lfb_operand), under the
 * board mutex, in the emulator's processor order. */
struct trap_target { struct voodoo_owner *o; uint32_t session; };
/* Part 13 (review r1 finding 4): policy refusals, unsupported operands and a
 * lost session retire the operand (voodoo_owner_trap_operand). */
static int trap_operand(void *ctx, uint32_t offset, unsigned bytes, bool store, uint32_t *value)
{
    struct trap_target *t = ctx;
    return voodoo_owner_trap_operand(t->o, t->session, offset, bytes, store, value);
}
/* Once per session each (review r1 finding 18): the first instruction the
 * executor gave back to the fault path, the first retired operand. */
static void trap_log(uint32_t pid, const struct trap_frame *tf, uint32_t address, const struct user_trap_result *r,
                     bool delivered)
{
    struct voodoo_owner *o = owner_storage;
    if (delivered && !o->trap_logged) {
        klog("[voodoo] lfb trap pid=%u eip=%08x address=%08x status=%d error=%d", pid, tf->eip, address,
             r ? r->status : 0, r ? r->error : 0);
        o->trap_logged = true;
    }
    if (o->trap_retired && !o->retire_logged) {
        klog("[voodoo] lfb retired pid=%u error=%d retired=%llu", pid, o->trap_retired,
             (unsigned long long)o->stats.lfb_retired);
        o->retire_logged = true;
    }
}
static bool voodoo_user_fault(struct proc_thread *t, struct trap_frame *tf, uint32_t *cr2, struct user_trap_page *resolve)
{
    if (!present || !t || !t->process || !owner_storage || !cr2 || tf->vector != 14) return false;
    uint32_t pid = t->process->pid, base = 0, address = *cr2;
    if (__atomic_load_n(&owner_storage->session, __ATOMIC_RELAXED) != pid) return false;
    kmutex_lock(&lock);
    bool done = false;
    if (voodoo_owner_trap_window(owner_storage, pid, address, &base)) {
        struct trap_target target = {owner_storage, pid};
        const struct user_trap_window w = {base, CM_VOODOO_LFB_TRAP_BYTES, &target, trap_operand};
        struct user_trap_result r;
        trap_thread = task_current();
        done = user_trap_execute(t->process->memory, tf, address, &w, &r);
        trap_thread = 0;
        owner_storage->stats.lfb_traps++;
        /* Part 14: a page the kernel resolves and retries is no delivered fault */
        trap_log(pid, tf, address, &r, !done && tf->vector == 14 && !r.resolve.address);
        if (!done && tf->vector == 14) {
            *cr2 = r.cr2;                                 /* Part 13: the access that faulted */
            if (resolve) *resolve = r.resolve;            /* Part 14: a page to resolve without the lock */
        }
    }
    relay_unlock();
    return done;
}
/* fx-tdfxfin Part 12: the single-step #DB of a copy this session's window
 * armed (vm/user_trap.c): its stores reach the board through the same
 * operand callback. Part 15 (review r3 finding 1): a page the completion
 * needed and found not resident under `lock` is passed out for arch/trap.c
 * to resolve without it (the copy was undone; the instruction runs again). */
static int voodoo_user_step(struct proc_thread *t, struct trap_frame *tf, uint32_t *cr2, struct user_trap_page *resolve)
{
    uint32_t window = user_trap_step_window();
    if (!present || !t || !t->process || !owner_storage || !window || tf->vector != 1) return 0;
    uint32_t pid = t->process->pid, base = 0;
    if (__atomic_load_n(&owner_storage->session, __ATOMIC_RELAXED) != pid) return 0;
    kmutex_lock(&lock);
    int result = 0;
    if (voodoo_owner_trap_window(owner_storage, pid, window, &base)) {
        struct trap_target target = {owner_storage, pid};
        const struct user_trap_window w = {base, CM_VOODOO_LFB_TRAP_BYTES, &target, trap_operand};
        struct user_trap_result r;
        trap_thread = task_current();
        result = user_trap_step_finish(t->process->memory, tf, &w, &r, cr2) ? 1 : 2;
        trap_thread = 0;
        if (result == 2 && tf->vector == 14 && resolve) *resolve = r.resolve;
        trap_log(pid, tf, window, NULL, false);
    }
    relay_unlock();
    return result;
}
/* Part 13 (review r1 finding 5): a kernel copy of a syscall buffer (read,
 * write, ReadFile, WriteFile on the grLfbLock pointer) that reaches the
 * session's trapped window: aligned doubleword operands, a byte or a word
 * at an unaligned edge, each through trap_operand (the Windows 98 rule of
 * finding 4: a refused operand is retired), at most USER_TRAP_ELEMENTS
 * operands per hold of `lock` (ciuki/user_trap.h: about 1 ms of PCI
 * cycles) with a preemption point between holds, never inside one. The
 * trap path's own thread is refused: it already holds the lock. Part 14
 * (review r2 finding 1): the copying thread holds no other lock (ciuki/
 * display_addin.h user_access), so each point takes effect: read(2) copies
 * out after the namespace lock (proc/syscalls_file.c), ReadFile/WriteFile
 * drop it around each chunk's copy (proc/win32/files.c), and proc/uaddr.c
 * refuses a longer run from a caller under a hold. */
static int voodoo_user_access(struct uaddr *u, uint32_t va, void *buffer, uint32_t bytes, bool write, uint32_t *done)
{
    if (done) *done = 0;
    if (!present || !owner_storage || !u || !buffer) return -EFAULT;
    if (trap_thread && trap_thread == task_current()) return -EDEADLK;
    uint8_t *b = buffer;
    uint32_t moved = 0;
    int e = 0;
    while (!e && moved < bytes) {
        kmutex_lock(&lock);
        uint32_t base = 0, pid = trap_pid, at = va + moved;
        if (u != trap_space || !pid || !voodoo_owner_trap_window(owner_storage, pid, at, &base) ||
            bytes - moved > CM_VOODOO_LFB_TRAP_BYTES - (at - base)) {
            relay_unlock();
            e = moved ? -ENODEV : -EFAULT;           /* gone mid-copy, or not this board's window */
            break;
        }
        struct trap_target target = {owner_storage, pid};
        for (uint32_t n = 0; !e && moved < bytes && n < USER_TRAP_ELEMENTS; n++) {
            uint32_t offset = va + moved - base, v = 0, k = user_trap_piece(offset, bytes - moved);
            if (write) for (uint32_t i = 0; i < k; i++) v |= (uint32_t)b[moved + i] << (8u * i);
            e = trap_operand(&target, offset, k, write, &v);
            if (e) break;
            if (!write) for (uint32_t i = 0; i < k; i++) b[moved + i] = (uint8_t)(v >> (8u * i));
            moved += k;
        }
        owner_storage->stats.lfb_copies++;
        trap_log(pid, NULL, va, NULL, false);
        relay_unlock();
        if (!e && moved < bytes) kpreempt_point();
    }
    if (done) *done = moved;
    return e;
}
uint32_t voodoo_render3d_call(struct proc_thread *t, struct ciuki_w32_render3d_args *a)
{
    struct process *p = t->process;
    uint32_t pid = p->pid, command = a->resource, bytes = a->bytes;
    int e = 0;
    bool bare = command == CM_VOODOO_IDLE || command == CM_VOODOO_CLOSE || command == CM_VOODOO_LFB_CHECK; /* no record */
    if (!present) e = -ENODEV;
    else if (a->kind != CIUKI_DRM_CONTROL || (bare ? bytes != 0 : !bytes || bytes > max_bytes(command))) e = -EINVAL;
    else if (command == CM_VOODOO_READ || command == CM_VOODOO_READ_BUFFER) e = read_banded(pid, p, command, a->address, bytes);
    else if (bare) {
        kmutex_lock(&lock);
        e = voodoo_owner_control(owner_storage, pid, command, 0, 0);
        if (command == CM_VOODOO_CLOSE && !e && trap_pid == pid) {
            (void)ua_trap_set(p->memory, 0, 0);        /* Part 13: the window is gone */
            trap_space = 0;
            trap_pid = 0;
        }
        relay_unlock();
    } else {
        void *k = kpages_alloc(bytes);
        if (!k) e = -ENOMEM;
        else if (ua_read(p->memory, k, a->address, bytes)) e = -EFAULT;
        else {
            kmutex_lock(&lock);
            uint64_t detects = owner_storage->stats.detects;
            if (command == CM_VOODOO_QUERY_INI || command == CM_VOODOO_OPEN_INI) {
                const struct cg_ini_memory memory = {&ini_memory, ini_allocate, ini_release};
                e = voodoo_owner_control_ini(owner_storage, pid, command, k, bytes, &memory);
            } else if (command == CM_VOODOO_OPEN_VIDEO || command == CM_VOODOO_QUERY_VIDEO) {
                const struct cg_ini_memory memory = {&ini_memory, ini_allocate, ini_release};
                e = command == CM_VOODOO_OPEN_VIDEO ? voodoo_owner_control_video(owner_storage, pid, k, bytes, &memory) :
                    voodoo_owner_query_video(owner_storage, pid, k, bytes, &memory);
            } else if (command == CM_VOODOO_PAIR_VIDEO) e = voodoo_owner_pair_video(owner_storage, pid, k, bytes);
            else if (command == CM_VOODOO_LFB_TRAP && !trap_range_user(p, k, bytes)) e = -EINVAL;
            else e = voodoo_owner_control(owner_storage, pid, command, k, bytes);
            if (command == CM_VOODOO_LFB_TRAP && !e) {
                /* Part 13 (review r1 finding 5): kernel copies of syscall
                 * buffers reach the window through voodoo_user_access */
                const struct cm_voodoo_lfb_trap *trap = k;
                trap_space = trap->enable ? p->memory : 0;
                trap_pid = trap->enable ? pid : 0;
                (void)ua_trap_set(p->memory, trap->enable ? trap->address : 0, trap->enable ? trap->bytes : 0);
            }
            if (command == CM_VOODOO_OPEN || command == CM_VOODOO_OPEN_INI || command == CM_VOODOO_OPEN_VIDEO)
                log_open(e, pid, k);
            if (owner_storage->stats.detects != detects) log_detect(e, pid);
            if (owner_storage->state == VOODOO_LOST && owner_storage->session == pid && !lost_logged) {
                klog("[voodoo] lost pid=%u reason=%s", pid, owner_storage->lost_reason ? owner_storage->lost_reason : "-");
                lost_logged = true;
            }
            if (owner_storage->state != VOODOO_LOST) lost_logged = false;
            relay_unlock();
            /* The record goes back after every request, also after an
             * error (abi.h CIUKI_DRM_VOODOO_TOKEN). */
            if (ua_write(p->memory, a->address, k, bytes)) e = e ? e : -EFAULT;
        }
        if (k) kpages_free(k, bytes);
    }
    a->result = !e;
    a->error = e < 0 ? (uint32_t)-e : 0;
    return 0;
}

/* ---- hooks ---- */
void voodoo_process_exit(struct process *p)
{
    if (!present || !p) return;
    kmutex_lock(&lock);
    /* Exit or crash: the relay goes back to the VGA first, then the board
     * is shut down as Glide's DllMain DLL_PROCESS_DETACH -> grGlideShutdown
     * does (round 5 point 1) or, faulted, only made safe. */
    if ((owner_storage->state == VOODOO_SESSION || owner_storage->state == VOODOO_LOST) && owner_storage->session == p->pid) {
        int e = voodoo_owner_close(owner_storage, p->pid);
        klog("[voodoo] close pid=%u reason=exit result=%d", p->pid, e);
    }
    if (trap_pid == p->pid) { trap_space = 0; trap_pid = 0; }       /* Part 13: the space goes with it */
    relay_unlock();
}
void voodoo_display_event(uint32_t pid, const char *reason)
{
    if (!present) return;
    /* A lease granted to the board's own program is no reason to give the
     * monitor back; anything else that changes the screen is. */
    if (pid && pid == owner_storage->session && reason && reason[0] == 'g') return;
    if (!kmutex_lock_until(&lock, deadline_after_ms(1))) {
        __atomic_store_n(&pending_reason, reason ? reason : "display", __ATOMIC_RELEASE);
        return;
    }
    apply_revoke(reason);
    relay_unlock();
}

/* fx-voodoo12 round 4, round 5 (point 1): voodoo_binding.h. Called by the
 * terminal power sequences (after the DOS display owner returned); not at
 * standby. The lock is taken with a deadline: every board request is
 * bounded (VOODOO_WAIT_US), so a request in progress ends first; past the
 * deadline the relay is still given back without the lock (the
 * presenter's own revocation path), and the shutdown is skipped. */
#define POWER_LOCK_MS 2000u
extern void power_shutdown_stage(const char *) __attribute__((weak));     /* core/power.c */
void voodoo_power_down(void)
{
    if (!present) return;
    if (power_shutdown_stage) power_shutdown_stage("voodoo");
    if (!kmutex_lock_until(&lock, deadline_after_ms(POWER_LOCK_MS))) {
        __atomic_store_n(&pending_reason, "shutdown", __ATOMIC_RELEASE);
        klog("[voodoo] power shutdown result=busy");
        return;
    }
    uint32_t pid = owner_storage->session;
    uint64_t shutdowns = owner_storage->stats.shutdowns;
    int e = voodoo_owner_power_down(owner_storage);
    klog("[voodoo] power shutdown pid=%u shutdown=%u result=%d", pid, (unsigned)(owner_storage->stats.shutdowns - shutdowns), e);
    relay_unlock();
}

/* fx-integfix6 (display-driver-model.md DM12): the binding's descriptor,
 * listed by drivers/video/addin.c; the kernel's lifecycle events reach the
 * board only through it. Standby is not among them (round 5 point 1): the
 * 3dfx Windows 9x driver does nothing on APM suspend/resume (FXMEMMAP.VXD's
 * control procedure answers only Sys_Dynamic_Device_Init/Exit and
 * W32_DeviceIoControl; Glide has no power handling): a running session
 * continues, and a board that lost its state ends it through its bounded
 * waits (lost, monitor back to the VGA). */
static bool resource_idle(int handle, gen_t generation) { (void)handle; (void)generation; return true; }
static int voodoo_query(const char **reason)
{
    if (!present) return 0;
    if (!kmutex_lock_until(&lock, deadline_after_ms(1))) { *reason="busy_request"; return 1; }
    bool busy=owner_storage->session!=0;
    kmutex_unlock(&lock);
    if (busy) *reason="busy_3d";
    return busy;
}
static int voodoo_stop(void)
{
    if (present) {
        /* Core has fenced and drained every callback. Refuse before touching
         * an owned session; the reversible class fence normally catches it. */
        if (owner_storage->session) return -EBUSY;
        int e=voodoo_owner_power_down(owner_storage);
        if (e) return e;
    }
    /* The owner returned the pass-through relay before withdrawing aliases.
     * A failed claim release retains the module in quarantine. */
    for (unsigned i = endpoint_count; i > 0; i--) {
        struct voodoo_endpoint *p = &endpoints[i-1u];
        if (p->mapped_uc) vmm_release_mmio((void *)p->mapped_uc, UC_BYTES);
        if (p->mapped_wc) vmm_iounmap((void *)p->mapped_wc, BAR0_BYTES-UC_BYTES);
        p->mapped_uc = p->mapped_wc = NULL;
        if (p->mtrr_state > 0) (void)mtrr_device_release(p->cache_phys, p->cache_bytes);
        p->mtrr_state = 0; p->cache_phys = p->cache_bytes = 0;
        if (p->handle >= 0) {
            const struct resource *r = registry_get((unsigned)p->handle);
            if (!r || r->generation != p->generation) return -EIO;
            int e = r->state == RS_ACTIVE ? registry_quiesce(p->handle,p->generation,resource_idle) : 0;
            if (!e) e = registry_release(p->handle,p->generation);
            if (e) return e;
            p->handle = -1;
        }
    }
    endpoint_count = 0;
    present=false;
    pending_reason=NULL;
    return 0;
}
void voodoo_module_exit(void)
{
    if (voodoo_stop()) return;
    if (owner_storage) kpages_free(owner_storage,sizeof(*owner_storage));
    owner_storage=NULL;
}
const struct display_addin voodoo_addin = {
    .id = "voodoo",
    .name = "3dfx Voodoo Graphics / Voodoo2",
    .matches = matches, .match_count = ARRAY_SIZE(matches),
    .token = CIUKI_DRM_VOODOO_TOKEN,
    .bind = voodoo_bind,
    .query = voodoo_query,
    .stop = voodoo_stop,
    .call = voodoo_render3d_call,
    .process_exit = voodoo_process_exit,
    .display_event = voodoo_display_event,
    .power_down = voodoo_power_down,
    .user_fault = voodoo_user_fault,
    .user_step = voodoo_user_step,
    .user_access = voodoo_user_access,
};
