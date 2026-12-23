/* SPDX-License-Identifier: GPL-2.0-only
 * fx-chromeh6 part 2: host qualification of the whole VIA Chrome9 HD DRM
 * module (rxrbln/via-chrome9 f27a5925, src/kernel/drivers/video/unichrome/
 * chrome9) as a whole module of the shared Linux DRM layer, booted as the
 * actual VX900 function 1106:7122 against the independent register model
 * of chrome9_vx900_model.h. One scenario per process (argv[1]); the runner
 * is tests/host/test_chrome9_port.py.
 *
 * The harness is the layer's platform (tracking allocator, model clock,
 * DMA page runs the model reads by bus address, interrupt attachment) and
 * the display owner (chrome9_port_io: the BAR0/BAR1 accessor windows, the
 * legacy VGA ports, configuration space, the lease). Clients are layer
 * files (linuxdrm_open/ioctl/close) issuing the module's own UAPI
 * (third_party/via-chrome9-f27a5925/linux/include/uapi/drm/chrome9_drm.h). */
#define _GNU_SOURCE
#include "chrome9_vx900_model.h"
#include "chrome9_port.h"
#define __user
#include "chrome9_drm.h"
#include <errno.h>
#include <dlfcn.h>
#include <stdarg.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { fail_dump(); fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); \
    if (_a != _b) { fail_dump(); fprintf(stderr, "%s:%d: %s == %lld (%#llx), expected %s == %lld (%#llx)\n", __FILE__, __LINE__, \
                    #a, _a, (unsigned long long)_a, #b, _b, (unsigned long long)_b); exit(1); } } while (0)

#define VRAM_BYTES (128u << 20)          /* the target's UMA size (chrome9-hd-hardware.md) */
#define BAR0_BUS 0xfa000000u
#define BAR1_BUS 0xfb000000u
#define BAR2_BUS 0xe0000000u
#define IRQ_LINE 10u

static struct c9_model M;
static struct chrome9_port *port;
static unsigned baseline_blocks;
static bool attached = true, verbose, lease = true;
static unsigned irq_deliveries;

/* ---- the layer's log, bounded --------------------------------------------- */
#define LOG_LINES 1024
static char logbuf[LOG_LINES][520];   /* the layer's 512-byte record line */
static unsigned log_count;
static void t_log(void *ctx, const char *s)
{
    (void)ctx;
    snprintf(logbuf[log_count % LOG_LINES], sizeof(logbuf[0]), "%s", s);
    log_count++;
    if (verbose) printf("  [log] %s\n", s);
}
static const char *log_find(const char *needle)
{
    unsigned first = log_count > LOG_LINES ? log_count - LOG_LINES : 0;
    for (unsigned i = log_count; i-- > first; )
        if (strstr(logbuf[i % LOG_LINES], needle)) return logbuf[i % LOG_LINES];
    return NULL;
}
static void fail_dump(void)
{
    unsigned first = log_count > 40 ? log_count - 40 : 0;
    fprintf(stderr, "model: reader %d pos %#x target %#x pid %u triggers %u pauses %u stops %u fe33 %u cookies %u "
            "violations %u fault '%s'\n", M.reader, M.pos, M.target, M.pid, M.triggers, M.pauses, M.stops, M.fe33,
            M.cookies, M.violations, M.fault);
    for (unsigned i = first; i < log_count; i++) fprintf(stderr, "  [log] %s\n", logbuf[i % LOG_LINES]);
}

/* ---- tracking allocator (as tests/host/vmwgfx_port_test.c) ------------------ */
struct block { struct block *next; size_t bytes; void *pc[6]; };
static struct block *blocks;
static unsigned live_blocks;
static void *t_alloc(void *ctx, size_t n)
{
    (void)ctx;
    struct block *b = malloc(sizeof(*b) + n + 16);
    if (!b) return NULL;
    b->bytes = n; b->next = blocks; blocks = b; live_blocks++;
    memset(b->pc, 0, sizeof(b->pc));
    void **fp = __builtin_frame_address(0);
    for (unsigned i = 0; i < 6 && fp && !((uintptr_t)fp & (sizeof(void *) - 1)); i++) {
        b->pc[i] = fp[1];
        void **next = (void **)fp[0];
        if (next <= fp) break;
        fp = next;
    }
    return (char *)(b + 1) + 16;
}
static void t_free(void *ctx, void *p)
{
    (void)ctx;
    struct block *b = (struct block *)((char *)p - 16) - 1;
    for (struct block **at = &blocks; *at; at = &(*at)->next)
        if (*at == b) { *at = b->next; live_blocks--; free(b); return; }
    fprintf(stderr, "free of an unknown block\n");
    exit(1);
}
/* The layer's process-wide state that outlives a bind (radix-tree preloads,
 * the current task's struct pid; tests/host/vmwgfx_port_test.c). */
extern void linuxdrm__idr_preload(unsigned int gfp);
extern void linuxdrm__ldrm_set_pid(uint32_t pid);
static bool allocated_in(const struct block *b, const void *fn)
{
    uintptr_t start = (uintptr_t)fn;
    for (unsigned i = 0; i < 6; i++)
        if ((uintptr_t)b->pc[i] >= start && (uintptr_t)b->pc[i] - start < 512) return true;
    return false;
}
static bool preload_block(const struct block *b)
{
    return allocated_in(b, (const void *)&linuxdrm__idr_preload) || allocated_in(b, (const void *)&linuxdrm__ldrm_set_pid);
}
static unsigned module_blocks(void)
{
    unsigned n = 0;
    for (struct block *b = blocks; b; b = b->next) n += !preload_block(b);
    CHECK(n <= live_blocks);
    return n;
}
/* The owner's release of a retained device at the end of a scenario. */
static unsigned reclaim_all(void)
{
    unsigned n = 0;
    while (blocks) { struct block *b = blocks; blocks = b->next; free(b); n++; }
    live_blocks = 0;
    for (unsigned i = 0; i < M.ndma; i++)
        if (M.dma[i].live) {
            c9m_shadow_drop(&M, M.dma[i].bus, (uint32_t)(M.dma[i].bytes / 4096u));
            M.dma[i].live = false;
            n++;
        }
    return n;
}

/* ---- platform: clock, device time slices, DMA registry, interrupts --------------- */
static void deliver_irq(void)
{
    if (!attached || !port || !c9m_line(&M)) return;
    if (M.foreign_line) M.foreign_line--;
    irq_deliveries++;
    (void)linuxdrm_irq(chrome9_port_device(port));
}
static linuxdrm_u64 t_now(void *ctx) { (void)ctx; return M.clock_ns; }
static void t_delay(void *ctx, unsigned us)
{
    (void)ctx;
    M.clock_ns += (uint64_t)us * 1000u;
    c9m_run(&M, us * M.rate + 1u);
    deliver_irq();
}
static void t_step(void *ctx)
{
    (void)ctx;
    M.clock_ns += 1000u;
    c9m_run(&M, M.step_units);
    deliver_irq();
}
/* Guest memory: one sparse memfd (tests/host/gallium_svga_e2e_test.c), so a
 * multi-page kernel map (vmap) aliases the pages as the kernel's does; a
 * freed run's pages go back to the host (hole punch). The model finds a
 * bus address through the registry M.dma. */
#define DMA_PAGES 65536u                 /* 256 MiB of address space, sparse */
#define BUS_BASE 0x10000000ull
static int dma_fd = -1;
static uint8_t *kbase;
static uint8_t used[DMA_PAGES];
static void guest_init(void)
{
    dma_fd = memfd_create("chrome9-guest", MFD_CLOEXEC);
    CHECK(dma_fd >= 0);
    CHECK(!ftruncate(dma_fd, (off_t)DMA_PAGES * 4096));
    kbase = mmap(NULL, (size_t)DMA_PAGES * 4096, PROT_READ | PROT_WRITE, MAP_SHARED, dma_fd, 0);
    CHECK(kbase != MAP_FAILED);
}
static void *t_dma_alloc_run(void *ctx, uint32_t pages, uint32_t limit, uint32_t *bus)
{
    (void)ctx;
    size_t bytes = (size_t)pages * 4096u;
    if (!pages || BUS_BASE + (uint64_t)DMA_PAGES * 4096 - 1 > limit) return NULL;
    for (uint32_t first = 0, run = 0, i = 0; i < DMA_PAGES; i++) {
        if (used[i]) { run = 0; first = i + 1; continue; }
        if (++run < pages) continue;
        unsigned slot = M.ndma;
        for (unsigned k = 0; k < M.ndma; k++) if (!M.dma[k].live) { slot = k; break; }
        if (slot >= C9M_DMA) return NULL;
        memset(used + first, 1, pages);
        uint8_t *v = kbase + (uint64_t)first * 4096;
        memset(v, 0, bytes);             /* the layer's contract: zeroed pages */
        *bus = (uint32_t)(BUS_BASE + (uint64_t)first * 4096);
        M.dma[slot] = (struct c9m_dma){*bus, v, bytes, true};
        if (slot == M.ndma) M.ndma++;
        return v;
    }
    return NULL;
}
static void t_dma_free_run(void *ctx, void *v, uint32_t bus, uint32_t pages)
{
    (void)ctx;
    for (unsigned i = 0; i < M.ndma; i++)
        if (M.dma[i].live && M.dma[i].virt == v) {
            CHECK_EQ(M.dma[i].bus, bus);
            CHECK_EQ(M.dma[i].bytes, (size_t)pages * 4096u);
            M.dma[i].live = false;
            c9m_shadow_drop(&M, bus, pages);
            uint64_t first = (bus - BUS_BASE) / 4096;
            memset(used + first, 0, pages);
            CHECK(!fallocate(dma_fd, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, (off_t)first * 4096,
                             (off_t)pages * 4096));
            return;
        }
    fprintf(stderr, "dma_free of unknown memory\n");
    exit(1);
}
/* Kernel maps (vmap): aliases of the guest pages; their bus pages are kept
 * so a CLFLUSH through an alias reaches the model's line. */
#define VMAPS 512u
static struct { uint8_t *a; uint32_t pages; uint32_t *bus; } vmaps[VMAPS];
static unsigned vmaps_live;
static void *t_vmap(void *ctx, void *const *virt, const uint32_t *bus, uint32_t pages, int caching)
{
    (void)ctx; (void)virt; (void)caching;
    unsigned slot = 0;
    while (slot < VMAPS && vmaps[slot].a) slot++;
    if (slot == VMAPS) return NULL;
    uint32_t *copy = malloc((size_t)pages * sizeof(*copy));
    if (!copy) return NULL;
    uint8_t *a = mmap(NULL, (size_t)pages * 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (a == MAP_FAILED) { free(copy); return NULL; }
    for (unsigned i = 0; i < pages; i++)
        if (mmap(a + (size_t)i * 4096, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, dma_fd,
                 (off_t)(bus[i] - BUS_BASE)) == MAP_FAILED) { munmap(a, (size_t)pages * 4096); free(copy); return NULL; }
    memcpy(copy, bus, (size_t)pages * sizeof(*copy));
    vmaps[slot].a = a;
    vmaps[slot].pages = pages;
    vmaps[slot].bus = copy;
    vmaps_live++;
    return a;
}
static void t_vunmap(void *ctx, void *a, uint32_t pages)
{
    (void)ctx;
    for (unsigned i = 0; i < VMAPS; i++)
        if (vmaps[i].a == a) {
            CHECK_EQ(vmaps[i].pages, pages);
            free(vmaps[i].bus);
            vmaps[i].a = NULL;
            vmaps[i].bus = NULL;
        }
    munmap(a, (size_t)pages * 4096);
    vmaps_live--;
}
/* The bus address behind a CPU address of guest memory (0: none). */
static uint64_t cpu_to_bus(const uint8_t *c)
{
    if (c >= kbase && c < kbase + (size_t)DMA_PAGES * 4096) return BUS_BASE + (uint64_t)(c - kbase);
    for (unsigned i = 0; i < VMAPS; i++)
        if (vmaps[i].a && c >= vmaps[i].a && c < vmaps[i].a + (size_t)vmaps[i].pages * 4096) {
            size_t off = (size_t)(c - vmaps[i].a);
            return vmaps[i].bus[off / 4096] + (off & 4095u);
        }
    return 0;
}
static void *t_dma_alloc(void *ctx, uint32_t *bus) { return t_dma_alloc_run(ctx, 1, 0xffffffffu, bus); }
static void t_dma_free(void *ctx, void *v, uint32_t bus) { t_dma_free_run(ctx, v, bus, 1); }
static int t_irq_attach(void *ctx, uint32_t irq) { (void)ctx; CHECK_EQ(irq, IRQ_LINE); return attached ? 0 : -ENODEV; }
static int t_irq_detach(void *ctx, uint32_t irq) { (void)ctx; CHECK_EQ(irq, IRQ_LINE); return 0; }
static unsigned revocations;
/* fx-h6land: the address space each revocation names (the first
 * REVOKED_SPACES of them), so a harness can tell a client mapping's
 * revocation from the shared shmem service's own: linuxdrm/shmem.c calls
 * unmap_mapping_range on a backing file's own space before truncation
 * detaches its pages, and the layer forwards that range to the platform
 * whether or not anything maps it (Linux unmaps only a mapped folio,
 * mm/truncate.c truncate_cleanup_folio), a no-op for a file no client
 * mapped. */
#define REVOKED_SPACES 256
static const void *revoked_space[REVOKED_SPACES];
static void t_unmap(void *ctx, const void *mapping, linuxdrm_u64 offset, linuxdrm_u64 bytes)
{
    (void)ctx; (void)offset; (void)bytes;
    if (revocations < REVOKED_SPACES) revoked_space[revocations] = mapping;
    revocations++;
}
static linuxdrm_u64 t_ram(void *ctx) { (void)ctx; return 512ull << 20; }
/* fx-chromeh6 part 3: the platform's freeable ioremap of device memory (the
 * kernel's vmm_ioremap in its 64 MiB vmap region), used for BAR2 when the
 * owner gives no whole mapping (cfg.fb_map NULL: the kernel owner). A
 * budget of 0 is unlimited; ioremap_refused counts refusals. */
static uint64_t ioremap_budget, ioremap_live, ioremap_peak;
static unsigned ioremaps, ioremap_refused;
/* fx-chromeh6 part 4: BAR2 offsets [refuse_first, refuse_end) the platform
 * will not map (none when equal): a platform without room for the pool. */
static uint64_t ioremap_refuse_first, ioremap_refuse_end;
static void *t_ioremap(void *ctx, linuxdrm_u64 bus, uint32_t bytes, int caching, int *applied)
{
    (void)ctx;
    if (bus < BAR2_BUS || bus + bytes > BAR2_BUS + (uint64_t)VRAM_BYTES || !M.vram) return NULL;
    if (ioremap_budget && ioremap_live + bytes > ioremap_budget) { ioremap_refused++; return NULL; }
    if (bus - BAR2_BUS < ioremap_refuse_end && bus - BAR2_BUS + bytes > ioremap_refuse_first) {
        ioremap_refused++;
        return NULL;
    }
    ioremap_live += bytes;
    if (ioremap_live > ioremap_peak) ioremap_peak = ioremap_live;
    ioremaps++;
    *applied = caching;
    return M.vram + (bus - BAR2_BUS);
}
static void t_iounmap(void *ctx, void *mapping, uint32_t bytes)
{
    (void)ctx;
    CHECK((uint8_t *)mapping >= M.vram && (uint8_t *)mapping + bytes <= M.vram + VRAM_BYTES);
    CHECK(ioremap_live >= bytes);
    ioremap_live -= bytes;
}

static void layer_init(void)
{
    static const struct linuxdrm_platform platform = {
        .ctx = &M, .alloc = t_alloc, .free = t_free, .now_ns = t_now, .delay_us = t_delay, .step = t_step,
        .log = t_log, .dma_alloc = t_dma_alloc, .dma_free = t_dma_free, .unmap = t_unmap,
        .dma_alloc_run = t_dma_alloc_run, .dma_free_run = t_dma_free_run,
        .irq_attach = t_irq_attach, .irq_detach = t_irq_detach, .ram_bytes = t_ram,
        .vmap = t_vmap, .vunmap = t_vunmap, .ioremap = t_ioremap, .iounmap = t_iounmap,
    };
    CHECK_EQ(linuxdrm_init(&platform), 0);
    baseline_blocks = module_blocks();
}

/* ---- the display owner: accessors and lease ---------------------------------------- */
static uint32_t o_mmio_read(void *ctx, unsigned bar, uint32_t offset, unsigned bytes)
{ (void)ctx; CHECK(bar <= 1 && offset < C9M_REG_BYTES); return c9m_mmio_read(&M, bar, offset, bytes); }
static void o_mmio_write(void *ctx, unsigned bar, uint32_t offset, uint32_t value, unsigned bytes)
{ (void)ctx; CHECK(bar <= 1 && offset < C9M_REG_BYTES); c9m_mmio_write(&M, bar, offset, value, bytes); }
static int o_pci_read(void *ctx, unsigned devfn, unsigned where, uint32_t *value, unsigned bytes)
{ (void)ctx; return c9m_pci_read(&M, devfn, where, value, bytes); }
static int o_pci_write(void *ctx, unsigned devfn, unsigned where, uint32_t value, unsigned bytes)
{ (void)ctx; return c9m_pci_write(&M, devfn, where, value, bytes); }
static uint32_t o_port_read(void *ctx, uint16_t p, unsigned bytes) { (void)ctx; return c9m_port_read(&M, p, bytes); }
static void o_port_write(void *ctx, uint16_t p, uint32_t v, unsigned bytes)
{ (void)ctx; if (M.revoked) M.writes_after_revoke++; c9m_port_write(&M, p, v, bytes); }
static unsigned clflushes;
static unsigned long clflush_lines;
static bool drop_clflush;               /* the noflush negative control */
static void o_clflush(void *ctx, const void *a, unsigned long n)
{
    (void)ctx;
    clflushes++;
    if (drop_clflush) return;
    const uint8_t *first = (const uint8_t *)((uintptr_t)a & ~(uintptr_t)(C9M_LINE - 1));
    for (const uint8_t *c = first; c < (const uint8_t *)a + n; c += C9M_LINE) {
        uint64_t bus = cpu_to_bus(c);
        if (bus) { c9m_clflush_line(&M, bus); clflush_lines++; }
    }
}
static bool o_valid(void *ctx) { (void)ctx; return lease; }

static struct chrome9_port_io io(void)
{
    return (struct chrome9_port_io){ .ctx = &M, .mmio_read = o_mmio_read, .mmio_write = o_mmio_write,
        .pci_read = o_pci_read, .pci_write = o_pci_write, .port_read = o_port_read, .port_write = o_port_write,
        .clflush = o_clflush, .valid = o_valid };
}
static struct chrome9_port_config config(void)
{
    return (struct chrome9_port_config){
        .pci_device = CHROME9_PORT_DEVICE_VX900, .subsystem_vendor = 0x1106, .subsystem_device = 0x7122,
        .revision = 0x00, .slot = 1, .function = 0,
        .bar_bus = {BAR0_BUS, BAR1_BUS, BAR2_BUS}, .bar_bytes = {C9M_REG_BYTES, C9M_REG_BYTES, VRAM_BYTES},
        .fb_map = M.vram, .irq = IRQ_LINE, .vram_first = 0, .vram_bytes = 0, .ram_pages = 65536,
    };
}

static void model_boot(void)
{
    M.vram = calloc(1, VRAM_BYTES);
    CHECK(M.vram);
    c9m_init(&M, VRAM_BYTES, 0x00);
    c9m_shadow_window(&M, BUS_BASE, DMA_PAGES);
}
static void param(const char *name, const char *value) { CHECK_EQ(chrome9_port_param(name, value), 0); }
static int create(void)
{
    struct chrome9_port_io o = io();
    struct chrome9_port_config c = config();
    struct chrome9_port *p = NULL;
    int e = chrome9_port_create(&o, &c, &p);
    port = p;
    return e;
}
static void create_ok(void)
{
    int e = create();
    if (e) fprintf(stderr, "create: %d\n", e);
    CHECK_EQ(e, 0);
    CHECK(port);
}
static void stats(struct chrome9_port_stats *s) { chrome9_port_get_stats(port, s); }
static void lstats(struct linuxdrm_stats *s) { linuxdrm_get_stats(chrome9_port_device(port), s); }

static void no_leaks(void)
{
    if (module_blocks() != baseline_blocks && verbose)
        for (struct block *b = blocks; b; b = b->next) {
            if (preload_block(b)) continue;
            fprintf(stderr, "  live block %zu bytes\n", b->bytes);
            for (unsigned i = 0; i < 6; i++) {
                Dl_info di;
                if (b->pc[i] && dladdr(b->pc[i], &di) && di.dli_fname)
                    fprintf(stderr, "    %s+0x%lx\n", di.dli_fname, (unsigned long)((char *)b->pc[i] - (char *)di.dli_fbase));
            }
        }
    CHECK_EQ(module_blocks(), baseline_blocks);
    for (unsigned i = 0; i < M.ndma; i++) CHECK(!M.dma[i].live);
    CHECK_EQ(vmaps_live, 0);
}
static void destroy_ok(void)
{
    int e = chrome9_port_destroy(port);
    CHECK_EQ(e, 0);
    port = NULL;
    no_leaks();
}

/* ---- clients ----------------------------------------------------------------------- */
static int u_read(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes)
{ (void)ctx; if (!address) return -EFAULT; memcpy(dst, (const void *)(uintptr_t)address, bytes); return 0; }
static int u_write(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes)
{ (void)ctx; if (!address) return -EFAULT; memcpy((void *)(uintptr_t)address, src, bytes); return 0; }
static const struct linuxdrm_user USER = { NULL, u_read, u_write };
static int ioc(struct linuxdrm_file *f, uint32_t cmd, void *arg)
{
    uint32_t n = _IOC_SIZE(cmd);
    unsigned char copy[1024];
    CHECK(n <= sizeof(copy));
    memcpy(copy, arg, n);
    int e = linuxdrm_ioctl(f, cmd, copy, n, (linuxdrm_u64)(uintptr_t)arg, &USER);
    uint32_t out = linuxdrm_ioctl_out(linuxdrm_bound(), cmd, n);
    if (out) memcpy(arg, copy, out);
    return e;
}
static struct linuxdrm_file *open_client(uint32_t pid)
{
    struct linuxdrm_file *f = NULL;
    CHECK_EQ(linuxdrm_open(chrome9_port_device(port), pid, 0, &f), 0);
    return f;
}
static uint64_t get_param(struct linuxdrm_file *f, uint32_t which)
{
    struct drm_chrome9_get_param g = { .param = which };
    CHECK_EQ(ioc(f, DRM_IOCTL_CHROME9_GET_PARAM, &g), 0);
    return g.value;
}
static uint32_t bo_create(struct linuxdrm_file *f, uint64_t size)
{
    struct drm_chrome9_gem_create c = { .size = size };
    CHECK_EQ(ioc(f, DRM_IOCTL_CHROME9_GEM_CREATE, &c), 0);
    CHECK(c.handle);
    return c.handle;
}
static void bo_close(struct linuxdrm_file *f, uint32_t h)
{
    struct drm_gem_close c = { .handle = h };
    CHECK_EQ(ioc(f, DRM_IOCTL_GEM_CLOSE, &c), 0);
}
#define SURF_W 64u
#define SURF_H 64u
#define SURF_PITCH (SURF_W * 4u)
#define SURF_BYTES (4096u + SURF_PITCH * SURF_H + 4096u)
static int draw_triangle(struct linuxdrm_file *f, uint32_t h, uint32_t color)
{
    struct drm_chrome9_draw_triangle d = { .destination_handle = h, .width = SURF_W, .height = SURF_H,
                                           .pitch = SURF_PITCH };
    d.vertices[0] = (struct drm_chrome9_vertex){ 4 << 16, 4 << 16, color, 0 };
    d.vertices[1] = (struct drm_chrome9_vertex){ 60 << 16, 8 << 16, color, 0 };
    d.vertices[2] = (struct drm_chrome9_vertex){ 8 << 16, 60 << 16, color, 0 };
    return ioc(f, DRM_IOCTL_CHROME9_DRAW_TRIANGLE, &d);
}
/* The smallest fragment program: oC0 = v0 (MOV of the primary colour), the
 * Gouraud triangle of draw_triangle; it goes through the asynchronous queue
 * (async_retire, max_inflight > 1) with an FE33 fence. */
static int draw_fragment(struct linuxdrm_file *f, uint32_t h)
{
    static struct drm_chrome9_fragment_vertex v[3];
    static struct drm_chrome9_fragment_instruction ins[1];
    memset(v, 0, sizeof(v));
    memset(ins, 0, sizeof(ins));
    const int32_t xy[3][2] = {{4, 4}, {60, 8}, {8, 60}};
    for (unsigned i = 0; i < 3; i++) {
        v[i].x_16_16 = xy[i][0] << 16; v[i].y_16_16 = xy[i][1] << 16;
        v[i].rhw_float = 0x3f800000u; v[i].color = 0xff20c040u;
    }
    ins[0].op = DRM_CHROME9_FRAGMENT_OP_MOV;
    ins[0].dst = (struct drm_chrome9_fragment_destination){ DRM_CHROME9_FRAGMENT_DEST_COLOR, 0, 0xf, 0 };
    ins[0].src[0] = (struct drm_chrome9_fragment_source){ DRM_CHROME9_FRAGMENT_FILE_PRIMARY, 0, {0, 1, 2, 3}, 0, 0 };
    struct drm_chrome9_draw_fragment_program d = {
        .destination_handle = h, .triangle_count = 1, .width = SURF_W, .height = SURF_H,
        .destination_pitch = SURF_PITCH, .destination_format = DRM_CHROME9_DESTINATION_FORMAT_BGRX8888,
        .instruction_count = 1, .abi_version = DRM_CHROME9_FRAGMENT_ABI_VERSION,
        .vertices_ptr = (uintptr_t)v, .instructions_ptr = (uintptr_t)ins,
    };
    /* no FRAGMENT_BLEND: the blend block stays zero (chrome9_fragment_draw_prepare) */
    return ioc(f, DRM_IOCTL_CHROME9_DRAW_FRAGMENT_PROGRAM, &d);
}
static uint64_t fence_last(struct linuxdrm_file *f)
{
    struct drm_chrome9_fence q = { .op = DRM_CHROME9_FENCE_OP_LAST };
    CHECK_EQ(ioc(f, DRM_IOCTL_CHROME9_FENCE, &q), 0);
    return q.seqno;
}
static int fence_wait(struct linuxdrm_file *f, uint64_t seqno)
{
    struct drm_chrome9_fence q = { .op = DRM_CHROME9_FENCE_OP_WAIT, .seqno = seqno, .timeout_ns = 2000000000ull };
    return ioc(f, DRM_IOCTL_CHROME9_FENCE, &q);
}
static void busy(struct linuxdrm_file *f, uint32_t h, uint32_t *flags, uint64_t *write_seq)
{
    struct drm_chrome9_gem_busy b = { .handle = h };
    CHECK_EQ(ioc(f, DRM_IOCTL_CHROME9_GEM_BUSY, &b), 0);
    *flags = b.busy;
    *write_seq = b.write_seq;
}

/* A counter of the module's teardown summary line ("persistent SF engine
 * stopped: appends=... wraps=... sr6f_rerequests=..."), chrome9_engine_fini. */
static unsigned long long teardown_counter(const char *name)
{
    const char *line = log_find("persistent SF engine stopped:");
    CHECK(line);
    char key[64];
    snprintf(key, sizeof(key), " %s=", name);
    const char *at = strstr(line, key);
    CHECK(at);
    return strtoull(at + strlen(key), NULL, 10);
}

/* ---- checks of the hardware state ------------------------------------------------- */
static uint32_t gart_offset(void) { return VRAM_BYTES - C9M_GART_BYTES; }
static void check_engine_live(unsigned ring_pages)
{
    CHECK_EQ(M.violations, 0);
    CHECK_EQ(M.reader, C9M_PAUSED);
    CHECK_EQ(c9m_gart_base(&M), gart_offset());
    CHECK_EQ(M.sr[0x7b], (M.sr_boot[0x7b] & 0xf0) | 4);
    CHECK(M.sr[0x6c] & 0x80);                               /* re-protected after the flush */
    CHECK(M.flushes >= 1);
    for (unsigned i = 0; i < ring_pages; i++) CHECK(!(M.tlb[i] & 0x80000000u));
    CHECK_EQ(M.t10[0x60], 0x000001);                        /* start 0, SF location bit */
    CHECK_EQ(M.end, ring_pages * 4096u);
    CHECK(M.cfg[0][0x04] & 0x04);                           /* bus master */
    CHECK_EQ(M.bar0_engine_writes, 0);
}
static void check_restored(void)
{
    CHECK_EQ(M.violations, 0);
    CHECK(M.reader == C9M_STOPPED);
    CHECK_EQ(M.sr[0x6a], M.sr_boot[0x6a]);
    CHECK_EQ(M.sr[0x6b], M.sr_boot[0x6b]);
    CHECK_EQ(M.sr[0x6c], M.sr_boot[0x6c]);
    CHECK_EQ(M.sr[0x7b], M.sr_boot[0x7b]);
    CHECK_EQ(M.r2d[C9M_2D_DST_POS / 4], 0x00050005u);
    CHECK_EQ(M.gate, 0x00000800u);
    CHECK(!(M.cfg[0][0x04] & 0x04));
    for (uint32_t a = gart_offset(); a < VRAM_BYTES; a += 4) {
        uint32_t w;
        memcpy(&w, M.vram + a, 4);
        if (w != 0x80000000u) { fprintf(stderr, "GART word %#x = %08x after restore\n", a, w); CHECK(0); }
    }
}

/* ---- scenarios ---------------------------------------------------------------------- */
static void scenario_disabled(void)
{
    CHECK_EQ(create(), -ENODEV);
    CHECK(!port);
    CHECK_EQ(M.mmio_writes, 0);
    CHECK(log_find("driver disabled"));
    no_leaks();
    printf("disabled: chrome9_pci_probe refuses without enable=1 (-ENODEV), no register write, nothing left PASS\n");
}

static void scenario_scaffold(void)
{
    param("enable", "1");
    create_ok();
    struct chrome9_port_stats s;
    stats(&s);
    CHECK(s.probed && !s.engine_ready && !s.quarantined);
    CHECK_EQ(M.mmio_writes, 0);                 /* render-only probe without engine: no register write */
    CHECK(log_find("memory state: D0F3_A0="));
    struct linuxdrm_file *f = open_client(100);
    CHECK_EQ(get_param(f, DRM_CHROME9_PARAM_DEVICE_ID), 0x7122);
    CHECK_EQ(get_param(f, DRM_CHROME9_PARAM_BAR2_SIZE), VRAM_BYTES);
    uint32_t h = bo_create(f, SURF_BYTES);
    CHECK_EQ(draw_triangle(f, h, 0xff0000ffu), -EIO);       /* no engine: refused, nothing queued */
    struct drm_chrome9_fence q = { .op = DRM_CHROME9_FENCE_OP_LAST };
    CHECK_EQ(ioc(f, DRM_IOCTL_CHROME9_FENCE, &q), -EINVAL);
    bo_close(f, h);
    CHECK_EQ(linuxdrm_close(f), 0);
    destroy_ok();
    printf("scaffold: enable=1 probes 1106:7122 (D0F3 size, VGA SEQ via the owner), GET_PARAM/GEM through the layer "
           "file, no engine -> -EIO, clean unload PASS\n");
}

static void engine_params(void)
{
    param("enable", "1");
    param("engine", "1");
    param("fe33_fence", "1");
}

/* Sync submissions: FE33 marker with the actual ID at its fence slot, the CR
 * interrupt raised by the record's flag and acknowledged by the handler,
 * the completion cookie in DST_POS, PID00 pause per job, full restore. */
static void scenario_engine(void)
{
    engine_params();
    create_ok();
    struct chrome9_port_stats s;
    stats(&s);
    CHECK(s.engine_ready && !s.engine_wedged && !s.quarantined);
    CHECK_EQ(s.module_refs, 1);                 /* upstream's reboot-scoped hold of the live engine */
    check_engine_live(1024);
    CHECK_EQ(M.triggers, 1);
    CHECK_EQ(M.gate, 0x80000000u);              /* only the global gate (chrome9_fence_irq_setup) */
    struct linuxdrm_stats l;
    lstats(&l);
    CHECK_EQ(l.irq_mode, LINUXDRM_IRQ_INTERRUPT);
    CHECK(log_find("persistent SF engine ready"));
    CHECK(log_find("FE33 fences on interrupt 10"));

    struct linuxdrm_file *f = open_client(100);
    CHECK_EQ(get_param(f, DRM_CHROME9_PARAM_DEVICE_ID), 0x7122);
    uint32_t h = bo_create(f, SURF_BYTES);
    unsigned fe33_before = M.fe33, cookies_before = M.cookies;
    for (unsigned i = 1; i <= 3; i++) {
        int e = draw_triangle(f, h, 0xff102030u * i);
        if (e) fprintf(stderr, "draw %u: %d\n", i, e);
        CHECK_EQ(e, 0);
        CHECK_EQ(M.fe33, fe33_before + i);
        CHECK_EQ(M.last_fe33_id, i);            /* the actual FE33 ID sequence */
        CHECK_EQ(M.reader, C9M_PAUSED);
        CHECK(M.cookies > cookies_before);
        uint32_t n = M.last_cookie & 0xffff;
        CHECK_EQ(M.last_cookie, n | n << 16);   /* the n | n << 16 cookie of chrome9_cookie_after */
    }
    CHECK_EQ(M.fe33_irq, 3);
    CHECK(irq_deliveries >= 3);
    CHECK_EQ(M.irq_status & 0x20u, 0);          /* acknowledged (RW1C) by chrome9_fence_irq_handler */
    lstats(&l);
    CHECK(l.interrupts_handled >= 3);
    uint64_t seq = fence_last(f);
    CHECK_EQ(seq, 3);
    CHECK_EQ(fence_wait(f, seq), 0);
    uint32_t flags; uint64_t wseq;
    busy(f, h, &flags, &wseq);
    CHECK_EQ(flags, 0);
    CHECK_EQ(wseq, 3);
    bo_close(f, h);
    CHECK_EQ(linuxdrm_close(f), 0);
    CHECK_EQ(M.violations, 0);
    destroy_ok();
    check_restored();
    CHECK_EQ(teardown_counter("appends"), 3);
    CHECK_EQ(teardown_counter("wraps"), 0);
    CHECK(log_find("fence interrupts 3,"));
    CHECK(clflush_lines >= 1 && M.shadow_writebacks >= 1);
    CHECK_EQ(M.shadow_first_touch, 0);          /* every plain page the GPU read was flushed first */
    CHECK_EQ(M.shadow_stale_reads, 0);
    printf("engine: owner accessors: %u CLFLUSH ranges (%lu guest lines, %u written back to the plain-PTE ring), "
           "%u plain pages first reached unflushed, %u stale plain reads, %u mapping revocations\n", clflushes,
           clflush_lines, M.shadow_writebacks, M.shadow_first_touch, M.shadow_stale_reads, revocations);
    printf("engine: 1106:7122 brought up (GART at VRAM end, prime to PID00 PAUSE, IRQ gate), 3 sync draws: FE33 IDs "
           "1..3 written to their slots, 3 CR interrupts raised and acknowledged, cookies n|n<<16 in DST_POS, fence "
           "LAST/WAIT and GEM_BUSY; PID10 STOP, GART/SEQ/DST_POS/0x200/bus-master restored, no leak PASS\n");
}

/* Ring wrap: a 16-page ring forces PID10 STOP + re-prime (A68) repeatedly. */
static void scenario_wrap(void)
{
    engine_params();
    param("ring_pages", "16");
    create_ok();
    check_engine_live(16);
    struct linuxdrm_file *f = open_client(100);
    uint32_t h = bo_create(f, SURF_BYTES);
    for (unsigned i = 0; i < 160; i++) {
        int e = draw_triangle(f, h, 0x01010101u * i);
        if (e) fprintf(stderr, "draw %u: %d\n", i, e);
        CHECK_EQ(e, 0);
        CHECK_EQ(M.last_fe33_id, i + 1);
    }
    CHECK(M.triggers >= 3);
    CHECK_EQ(M.end_returns, 0);                 /* never ran into A62/A63 */
    CHECK_EQ(M.violations, 0);
    bo_close(f, h);
    CHECK_EQ(linuxdrm_close(f), 0);
    unsigned triggers = M.triggers;
    destroy_ok();
    check_restored();
    CHECK_EQ(teardown_counter("wraps"), triggers - 1);
    CHECK_EQ(teardown_counter("appends"), 160);
    printf("wrap: 160 draws on a 16-page ring, %u wraps (PID10 STOP, prime A68, read-ahead windows unchanged), no END "
           "return, no violation PASS\n", triggers - 1);
}

/* The asynchronous queue: fragment-program jobs retired by the worker on the
 * FE33 interrupt (max_inflight 8). */
static void scenario_async(bool polled, bool foreign)
{
    engine_params();
    param("trace_einval", "1");
    attached = !polled;
    create_ok();
    struct linuxdrm_stats l;
    lstats(&l);
    CHECK_EQ(l.irq_mode, polled ? LINUXDRM_IRQ_POLLED : LINUXDRM_IRQ_INTERRUPT);
    struct linuxdrm_file *f = open_client(100);
    uint32_t h = bo_create(f, SURF_BYTES);
    if (foreign) {
        /* a slow engine keeps jobs queued while another device's
         * interrupt shares the line */
        M.foreign_line = 200;
        M.rate = 1;
        M.step_units = 2;
    }
    const unsigned jobs = 12;
    for (unsigned i = 0; i < jobs; i++) {
        int e = draw_fragment(f, h);
        if (e) fprintf(stderr, "fragment draw %u: %d (%s)\n", i, e, log_find("EINVAL") ? log_find("EINVAL") : "-");
        CHECK_EQ(e, 0);
    }
    uint64_t seq = fence_last(f);
    CHECK_EQ(seq, jobs);
    CHECK_EQ(fence_wait(f, seq), 0);
    CHECK_EQ(M.last_fe33_id, jobs);
    CHECK_EQ(M.fe33, jobs);
    uint32_t flags; uint64_t wseq;
    busy(f, h, &flags, &wseq);
    CHECK_EQ(flags, 0);
    CHECK_EQ(wseq, jobs);
    lstats(&l);
    if (polled) CHECK(l.interrupts_polled >= 1);
    else if (!foreign) CHECK(l.interrupts_handled >= 1);
    if (foreign) {
        /* every delivery was another device's: none handled, the gate given
         * back after 64 and the queue retired by polling */
        CHECK(l.interrupts >= 65);
        CHECK(log_find("foreign interrupt (0x200 80000000, 0x204 00000000), polling fences"));
        CHECK(log_find("208..21c 00 00 00 00"));   /* %*ph: the recorded registers as bytes */
        CHECK_EQ(M.gate, 0x00000800u);
    }
    bo_close(f, h);
    CHECK_EQ(linuxdrm_close(f), 0);
    CHECK_EQ(M.violations, 0);
    destroy_ok();
    check_restored();
    printf("%s: %u fragment-program jobs through the async queue, retired %s; FE33 IDs 1..%u, fence WAIT, idle BO, "
           "restore, no leak PASS\n", foreign ? "foreign" : polled ? "polled" : "async", jobs,
           foreign ? "after 64 foreign interrupts gave the gate back (polling)" :
           polled ? "by the layer's polled handler" : "on the CR interrupt", jobs);
}

static void scenario_dp(void)
{
    engine_params();
    create_ok();
    struct linuxdrm_file *f = open_client(100);
    uint32_t h = bo_create(f, SURF_BYTES);
    M.dp_status = 0x2a00u;                      /* internal DP status: raises the line without an enable */
    CHECK_EQ(draw_triangle(f, h, 0xffffffffu), 0);
    CHECK_EQ(M.dp_status, 0);                   /* acknowledged by writing them back */
    bo_close(f, h);
    CHECK_EQ(linuxdrm_close(f), 0);
    destroy_ok();
    check_restored();
    CHECK(log_find("internal DP status interrupts"));
    printf("dp: 0x1280 bits 13/11/9 acknowledged by the handler, submission unaffected PASS\n");
}

/* A job that never completes: the FE33 wait times out, the job is
 * quarantined, the engine wedged and the module keeps itself (retained),
 * with its ring and pages. */
static void scenario_hang(void)
{
    engine_params();
    create_ok();
    struct linuxdrm_file *f = open_client(100);
    uint32_t h = bo_create(f, SURF_BYTES);
    CHECK_EQ(draw_triangle(f, h, 1), 0);
    M.hang_at_fe33 = 2;
    /* chrome9_wait_job's readl_poll_timeout result reaches the caller; the
     * job is quarantined with fence error -ETIME */
    CHECK_EQ(draw_triangle(f, h, 2), -ETIMEDOUT);
    CHECK(log_find("job timeout phase=fe33"));
    struct chrome9_port_stats s;
    stats(&s);
    CHECK(s.engine_wedged && !s.engine_ready);
    CHECK_EQ(draw_triangle(f, h, 3), -EIO);
    unsigned char seg[4096];
    long n = chrome9_port_timeout_segment(port, seg, 0, sizeof(seg));
    CHECK(n > 0);
    bo_close(f, h);
    CHECK_EQ(linuxdrm_close(f), 0);
    unsigned live_before = 0;
    for (unsigned i = 0; i < M.ndma; i++) live_before += M.dma[i].live;
    CHECK_EQ(chrome9_port_destroy(port), -EIO);
    stats(&s);
    CHECK(s.retained);
    CHECK(s.module_refs >= 1 && s.device_holds >= 1);
    unsigned live_after = 0;
    for (unsigned i = 0; i < M.ndma; i++) live_after += M.dma[i].live;
    CHECK(live_after >= 1 && live_after == live_before);  /* the ring and pages stay with the device */
    CHECK_EQ(M.violations, 0);
    printf("hang: FE33 wait timed out (phase fe33), job quarantined, engine wedged, later submissions -EIO, timeout "
           "segment %ld bytes, unload refused (retained, %u DMA runs kept) PASS\n", n, live_after);
    reclaim_all();
}

static void scenario_prime_hang(void)
{
    engine_params();
    M.hang_at_trigger = 1;
    create_ok();
    struct chrome9_port_stats s;
    stats(&s);
    CHECK(s.probed && !s.engine_ready && s.engine_wedged);
    CHECK(log_find("persistent CR prime timed out; retained for reboot"));
    struct linuxdrm_file *f = open_client(100);
    uint32_t h = bo_create(f, SURF_BYTES);
    CHECK_EQ(draw_triangle(f, h, 1), -EIO);
    bo_close(f, h);
    CHECK_EQ(linuxdrm_close(f), 0);
    CHECK_EQ(chrome9_port_destroy(port), -EIO);
    stats(&s);
    CHECK(s.retained);
    printf("prime-hang: the reader never reached the prime PAUSE: engine wedged at probe, no submission, retained "
           "for reboot PASS\n");
    reclaim_all();
}

/* The owner revokes the lease (stale generation): the next access is
 * refused before it reaches the device and the device is quarantined. */
static void scenario_lease(void)
{
    engine_params();
    create_ok();
    struct linuxdrm_file *f = open_client(100);
    uint32_t h = bo_create(f, SURF_BYTES);
    CHECK_EQ(draw_triangle(f, h, 1), 0);
    lease = false;
    M.revoked = true;
    unsigned writes = M.mmio_writes, reads = M.mmio_reads;
    struct linuxdrm_stats l0, l1;
    lstats(&l0);
    /* The submission in flight meets the revocation at its first device
     * access: nothing reaches the device, upstream sees all-ones reads and
     * fails, and the layer takes the device out of service. */
    int inflight = draw_triangle(f, h, 2);
    CHECK(inflight < 0);
    CHECK_EQ(M.writes_after_revoke, 0);
    CHECK_EQ(M.mmio_writes, writes);
    CHECK_EQ(M.mmio_reads, reads);
    struct chrome9_port_stats s;
    stats(&s);
    CHECK(s.lease_lost >= 1 && s.quarantined);
    /* the next entry is refused by the layer before any upstream code */
    CHECK_EQ(draw_triangle(f, h, 3), -EIO);
    lstats(&l1);
    CHECK(l1.owner_lost >= 1 && l1.owner_lost_refusals > l0.owner_lost_refusals);
    CHECK_EQ(M.mmio_reads, reads);
    bo_close(f, h);
    CHECK_EQ(linuxdrm_close(f), 0);
    CHECK_EQ(chrome9_port_destroy(port), -EIO);
    stats(&s);
    CHECK(s.retained);
    CHECK_EQ(M.writes_after_revoke, 0);
    printf("lease: after the owner's revocation no register access reached the device (in-flight submission %d, "
           "then -EIO from the layer), device out of service, unload retains it PASS\n", inflight);
    reclaim_all();
}

static void scenario_flush(enum c9m_flush mode)
{
    engine_params();
    if (mode != C9M_FLUSH_TRAFFIC) M.flush_mode = mode;
    create_ok();
    struct chrome9_port_stats s;
    stats(&s);
    if (mode == C9M_FLUSH_STUCK) {
        CHECK(s.probed && !s.engine_ready && s.engine_wedged);
        CHECK(log_find("GART restore timed out; retained for reboot"));
        CHECK_EQ(chrome9_port_destroy(port), -EIO);
        printf("flush-stuck: SR6F never cleared: bind and restore time out, engine wedged and retained PASS\n");
        reclaim_all();
        return;
    }
    CHECK(s.engine_ready);
    if (mode == C9M_FLUSH_TRAFFIC) M.flush_mode = mode;   /* from now on only reader traffic completes a flush */
    struct linuxdrm_file *f = open_client(100);
    uint32_t h = bo_create(f, SURF_BYTES);
    for (unsigned i = 0; i < 4; i++) CHECK_EQ(draw_fragment(f, h), 0);
    CHECK_EQ(fence_wait(f, fence_last(f)), 0);
    bo_close(f, h);
    CHECK_EQ(linuxdrm_close(f), 0);
    M.flush_mode = C9M_FLUSH_NORMAL;
    destroy_ok();
    check_restored();
    if (mode == C9M_FLUSH_DROP_FIRST) CHECK(teardown_counter("sr6f_rerequests") >= 1);
    else CHECK(teardown_counter("sr6f_kicks") >= 1 && M.flushes_by_traffic >= 1);
    CHECK_EQ(M.violations, 0);
    printf("%s: SR6F %s; the module %s PASS\n", mode == C9M_FLUSH_DROP_FIRST ? "flush-retry" : "flush-traffic",
           mode == C9M_FLUSH_DROP_FIRST ? "dropped the first request" : "completes only with engine traffic",
           mode == C9M_FLUSH_DROP_FIRST ? "re-requested it" : "kicked a cookie segment through the ring");
}

static void scenario_quiesce(void)
{
    engine_params();
    create_ok();
    struct linuxdrm_file *f = open_client(100);
    CHECK_EQ(chrome9_port_quiesce(port), -EBUSY);
    CHECK_EQ(linuxdrm_close(f), 0);
    CHECK_EQ(chrome9_port_quiesce(port), 0);
    check_restored();
    struct chrome9_port_stats s;
    stats(&s);
    CHECK(!s.engine_ready && s.module_refs == 0);
    destroy_ok();
    printf("quiesce: engine_quiesce refuses an open device (-EBUSY), then stops and restores the engine and drops "
           "the module hold; unload clean PASS\n");
}

static void scenario_snoop(void)
{
    engine_params();
    param("selftest_snoop", "1");
    create_ok();
    struct chrome9_port_stats s;
    stats(&s);
    CHECK(s.threads_run >= 1);
    /* the ladder through COPY_RECT jobs on the 2D engine: the plain PTE
     * shows the model's cached lines (the detector works), bit 25 is
     * coherent, one CPU skips the cross-core step */
    CHECK(log_find("snoop T1-P cpu-write/gpu-read plain") && log_find("detector ok"));
    CHECK(log_find("snoop T1-X skipped: one online CPU"));
    CHECK(log_find("snoop verdict: COHERENT (T1-S T2-S T3-S T4-S T5 pass)"));
    CHECK(!log_find("retained after abort"));
    CHECK(M.blits >= 8 && M.shadow_stale_reads >= 1 && M.shadow_invalidates >= 1);
    CHECK(s.engine_ready);
    CHECK_EQ(M.violations, 0);
    destroy_ok();
    check_restored();
    printf("snoop: the gated snoop ladder ran on the creator's CPU (%u thread%s): %u 2D copies, plain PTE stale lines "
           "seen (%u stale GPU reads, %u invalidations), bit 25 coherent, T5 soak, verdict COHERENT, engine intact PASS\n",
           s.threads_run, s.threads_run == 1 ? "" : "s", M.blits, M.shadow_stale_reads, M.shadow_invalidates);
}

/* kms=1 without fixed_iga1: upstream's KMS objects (DVI-I connector with
 * its DDC adapter on SR31, the simple display pipe, the opt-in cursor) on
 * the layer's mode-setting core; the scaffold's detect reports
 * disconnected (no mode is set); unload restores everything. */
static void scenario_kms(void)
{
    engine_params();
    param("kms", "1");
    create_ok();
    struct chrome9_port_stats s;
    stats(&s);
    CHECK(s.probed && s.engine_ready && !s.quarantined);
    CHECK(log_find("disconnected KMS scaffold"));
    struct linuxdrm_file *f = open_client(100);
    uint32_t conn[4] = {0}, crtc[4] = {0}, enc[4] = {0}, fbs[4] = {0};
    struct drm_mode_card_res r = {
        .connector_id_ptr = (uintptr_t)conn, .crtc_id_ptr = (uintptr_t)crtc,
        .encoder_id_ptr = (uintptr_t)enc, .fb_id_ptr = (uintptr_t)fbs,
        .count_connectors = 4, .count_crtcs = 4, .count_encoders = 4, .count_fbs = 4,
    };
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_GETRESOURCES, &r), 0);
    CHECK_EQ(r.count_connectors, 1);
    CHECK_EQ(r.count_crtcs, 1);
    CHECK(r.count_encoders >= 1);
    CHECK(r.max_width == 2048 && r.max_height == 2048);
    /* drm_mode_getconnector (6.1.100): count_modes 0 asks the master's
     * probe (fill_modes -> chrome9_connector_detect) */
    struct drm_mode_get_connector c = { .connector_id = conn[0] };
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_GETCONNECTOR, &c), 0);
    CHECK_EQ(c.connector_type, DRM_MODE_CONNECTOR_DVII);
    CHECK_EQ(c.connection, 2u);                 /* connector_status_disconnected: the scaffold */
    CHECK_EQ(c.count_modes, 0);
    CHECK_EQ(linuxdrm_close(f), 0);
    CHECK_EQ(M.violations, 0);
    destroy_ok();
    check_restored();
    printf("kms: kms=1 scaffold on 1106:7122: 1 DVI-I connector (its DDC adapter on SR31 registered), 1 CRTC, %u "
           "encoder(s), max 2048x2048 through the layer's mode ioctls; the probe reports disconnected, no mode set; "
           "clean unload PASS\n", r.count_encoders);
}

/* ---- fx-chromeh6 part 3: fixed_iga1 KMS on the display model -------------------- *
 * The firmware's 1024x768 DVI picture is up when the module loads
 * (c9m_display_boot). Clients drive upstream's KMS through the layer's mode
 * ioctls as the X.Org modesetting DDX does (GETRESOURCES/GETCONNECTOR,
 * CREATE_DUMB/ADDFB2, SETCRTC, DIRTYFB, CURSOR); the model decodes what the
 * monitor would receive and samples the picture through its own fetch. */
#define FOURCC_XR24 0x34325258u
#define FOURCC_AR24 0x34325241u
static const struct c9m_dtd DVI_SINK = { 108000, 1280, 1328, 1440, 1688, 1024, 1025, 1028, 1066, true, true };
static const struct c9m_dtd HDMI_SINK = { 74250, 1280, 1390, 1430, 1650, 720, 725, 730, 750, true, true };

struct kms_conn { uint32_t id, type, connection, count; struct drm_mode_modeinfo modes[64]; };
struct kms_res { uint32_t conn[4], crtc[4], enc[4], nconn, ncrtc, nenc; };

static void display_params(bool cursor)
{
    param("enable", "1");
    param("engine", "1");
    param("kms", "1");
    param("fixed_iga1", "1");
    if (cursor) param("cursor_sf", "1");
}
static void kms_resources(struct linuxdrm_file *f, struct kms_res *r)
{
    uint32_t fbs[4];
    struct drm_mode_card_res q = {
        .connector_id_ptr = (uintptr_t)r->conn, .crtc_id_ptr = (uintptr_t)r->crtc,
        .encoder_id_ptr = (uintptr_t)r->enc, .fb_id_ptr = (uintptr_t)fbs,
        .count_connectors = 4, .count_crtcs = 4, .count_encoders = 4, .count_fbs = 4,
    };
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_GETRESOURCES, &q), 0);
    r->nconn = q.count_connectors;
    r->ncrtc = q.count_crtcs;
    r->nenc = q.count_encoders;
}
/* drm_mode_getconnector: the probing call (count_modes 0), then the modes. */
static void kms_connector(struct linuxdrm_file *f, uint32_t id, struct kms_conn *c)
{
    struct drm_mode_get_connector q = { .connector_id = id };
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_GETCONNECTOR, &q), 0);
    CHECK(q.count_modes <= 64);
    c->id = id;
    c->type = q.connector_type;
    c->connection = q.connection;
    c->count = q.count_modes;
    struct drm_mode_get_connector m = { .connector_id = id, .count_modes = q.count_modes,
                                        .modes_ptr = (uintptr_t)c->modes };
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_GETCONNECTOR, &m), 0);
    CHECK_EQ(m.count_modes, c->count);
}
static const struct drm_mode_modeinfo *kms_mode(const struct kms_conn *c, unsigned w, unsigned h, unsigned hz)
{
    for (unsigned i = 0; i < c->count; i++)
        if (c->modes[i].hdisplay == w && c->modes[i].vdisplay == h && (!hz || c->modes[i].vrefresh == hz))
            return &c->modes[i];
    return NULL;
}
static const struct drm_mode_modeinfo *kms_preferred(const struct kms_conn *c)
{
    for (unsigned i = 0; i < c->count; i++) if (c->modes[i].type & DRM_MODE_TYPE_PREFERRED) return &c->modes[i];
    return NULL;
}
struct kms_fb { uint32_t handle, fb, pitch, width, height; uint64_t size; struct linuxdrm_bo_view view; };
static void kms_fb_create(struct linuxdrm_file *f, struct kms_fb *b, unsigned w, unsigned h, uint32_t fourcc)
{
    struct drm_mode_create_dumb d = { .width = w, .height = h, .bpp = 32 };
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_CREATE_DUMB, &d), 0);
    b->handle = d.handle;
    b->pitch = d.pitch;
    b->size = d.size;
    b->width = w;
    b->height = h;
    struct drm_mode_fb_cmd2 a = { .width = w, .height = h, .pixel_format = fourcc };
    a.handles[0] = d.handle;
    a.pitches[0] = d.pitch;
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_ADDFB2, &a), 0);
    b->fb = a.fb_id;
    CHECK_EQ(linuxdrm_bo_vmap(f, b->handle, &b->view), 0);
    CHECK(b->view.pixels && b->view.bytes >= (uint64_t)b->pitch * h);
}
static void kms_fb_destroy(struct linuxdrm_file *f, struct kms_fb *b)
{
    CHECK_EQ(linuxdrm_bo_vunmap(f, &b->view), 0);
    uint32_t id = b->fb;
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_RMFB, &id), 0);
    struct drm_mode_destroy_dumb d = { .handle = b->handle };
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_DESTROY_DUMB, &d), 0);
}
static uint32_t *kms_px(struct kms_fb *b, unsigned x, unsigned y)
{
    return (uint32_t *)((uint8_t *)(uintptr_t)b->view.pixels + (size_t)y * b->pitch) + x;
}
static uint32_t pattern(unsigned x, unsigned y, unsigned seed)
{
    return (uint32_t)((x * 7u + seed) & 0xff) << 16 | (uint32_t)((y * 3u + seed * 5u) & 0xff) << 8 |
           (uint32_t)((x ^ y ^ seed) & 0xff) | 0xff000000u;
}
static void kms_fill(struct kms_fb *b, unsigned x0, unsigned y0, unsigned w, unsigned h, unsigned seed)
{
    for (unsigned y = y0; y < y0 + h; y++)
        for (unsigned x = x0; x < x0 + w; x++) *kms_px(b, x, y) = pattern(x, y, seed);
}
static int kms_setcrtc(struct linuxdrm_file *f, uint32_t crtc, uint32_t fb, uint32_t conn,
                       const struct drm_mode_modeinfo *mode)
{
    struct drm_mode_crtc c = { .crtc_id = crtc, .fb_id = fb };
    if (mode) {
        c.set_connectors_ptr = (uintptr_t)&conn;
        c.count_connectors = 1;
        c.mode = *mode;
        c.mode_valid = 1;
    }
    return ioc(f, DRM_IOCTL_MODE_SETCRTC, &c);
}
/* The model's decode of what reaches the monitor equals the mode. */
static void check_timing(const struct drm_mode_modeinfo *mode, uint32_t pitch)
{
    struct c9m_timing t;
    c9m_timing(&M, &t);
    CHECK_EQ(t.hdisplay, mode->hdisplay);
    CHECK_EQ(t.hsync_start, mode->hsync_start & ~7u);
    CHECK_EQ(t.hsync_end, mode->hsync_end & ~7u);
    CHECK_EQ(t.htotal, mode->htotal & ~7u);
    CHECK_EQ(t.hblank_start, mode->hdisplay);
    CHECK_EQ(t.hblank_end, mode->htotal & ~7u);
    CHECK_EQ(t.vdisplay, mode->vdisplay);
    CHECK_EQ(t.vsync_start, mode->vsync_start);
    CHECK_EQ(t.vsync_end, mode->vsync_end);
    CHECK_EQ(t.vtotal, mode->vtotal);
    CHECK_EQ(t.vblank_start, mode->vdisplay);
    CHECK_EQ(t.vblank_end, mode->vtotal);
    CHECK_EQ(t.nhsync, !!(mode->flags & DRM_MODE_FLAG_NHSYNC));
    CHECK_EQ(t.nvsync, !!(mode->flags & DRM_MODE_FLAG_NVSYNC));
    long long err = (long long)t.clock_hz - (long long)mode->clock * 1000;
    CHECK(llabs(err) <= (long long)mode->clock * 5);         /* 0.5 %, the mode builder's own bound */
    CHECK_EQ(t.pitch, pitch);
    CHECK_EQ(t.bpp, 32);
    CHECK_EQ(t.fetch, mode->hdisplay / 4u + 4u);
    CHECK_EQ(M.disp.pll_unreset_writes, 0);
    CHECK_EQ(M.disp.cr_protected_writes, 0);
    CHECK(!(M.cr[0x79] & 1));                                 /* the VBIOS's LCD scaling bit cleared */
    CHECK(!(M.cr[0x32] & 1));                                 /* 0214 base updates by frame */
    for (unsigned i = 0; i < 256; i++)                        /* IGA1's identity ramp; IGA2's LUT untouched */
        for (unsigned c = 0; c < 3; c++) {
            CHECK_EQ(M.disp.lut[0][i][c], i);
            CHECK_EQ(M.disp.lut[1][i][c], M.disp.lut_boot[1][i][c]);
        }
    CHECK_EQ(M.disp.lut_writes[1], 0);
}
/* The picture: a grid of samples, every corner and the last line, through
 * the model's display fetch (GART, cache model, LUT). */
static unsigned check_frame(struct kms_fb *b, const struct drm_mode_modeinfo *mode)
{
    unsigned samples = 0;
    for (unsigned y = 0; y < mode->vdisplay; y += (y + 1 < mode->vdisplay && y + 7 >= mode->vdisplay) ? 1 : 7)
        for (unsigned x = 0; x < mode->hdisplay; x += (x + 1 < mode->hdisplay && x + 5 >= mode->hdisplay) ? 1 : 5) {
            uint32_t rgb = 0;
            if (!c9m_scanout(&M, x, y, &rgb)) { fprintf(stderr, "no pixel at %u,%u: %s\n", x, y, M.fault); CHECK(0); }
            if (rgb != (*kms_px(b, x, y) & 0xffffffu)) {
                fprintf(stderr, "pixel %u,%u displayed %06x, framebuffer %08x\n", x, y, rgb, *kms_px(b, x, y));
                CHECK(0);
            }
            samples++;
        }
    CHECK_EQ(M.violations, 0);
    CHECK_EQ(M.shadow_stale_reads, 0);
    return samples;
}
/* Every register the firmware's picture depends on is back: the whole SEQ
 * and CRTC files (but the engine's GART/SR7B, which check_restored covers,
 * and the HDMI route's drive strength SR65, see scenario_hdmi), the
 * attribute and graphics controllers, both LUTs, the DAC mask, Misc, the
 * hardware icon; the generator runs the firmware mode again. */
static void check_display_restored(bool hdmi_touched)
{
    for (unsigned i = 0; i < 256; i++) {
        if ((i >= 0x6a && i <= 0x6f) || i == 0x7b || (hdmi_touched && i == 0x65)) continue;
        /* SR31 bit 0 (the DDC bus enable) is set by the connector probe
         * (chrome9_ddc_setscl/setsda) before upstream's snapshot at the
         * first modeset, so its restore keeps it set: upstream behaviour,
         * reported, the bus lines themselves are released (bits 5:4) */
        uint8_t mask = i == 0x31 ? 0xfe : 0xff;
        if ((M.sr[i] ^ M.sr_boot[i]) & mask) { fprintf(stderr, "SR%02x %02x, boot %02x\n", i, M.sr[i], M.sr_boot[i]); CHECK(0); }
        if (M.cr[i] != M.disp.cr_boot[i]) { fprintf(stderr, "CR%02x %02x, boot %02x\n", i, M.cr[i], M.disp.cr_boot[i]); CHECK(0); }
    }
    CHECK_EQ(M.misc, M.disp.misc_boot);
    CHECK(!memcmp(M.disp.attr, M.disp.attr_boot, 0x14));
    CHECK(M.disp.attr_pas);
    CHECK(!memcmp(M.disp.gfx, M.disp.gfx_boot, 9));
    CHECK(!memcmp(M.disp.lut, M.disp.lut_boot, sizeof(M.disp.lut)));
    CHECK_EQ(M.disp.dac_mask, M.disp.dac_mask_boot);
    CHECK(!memcmp(M.disp.cursor, M.disp.cursor_boot, sizeof(M.disp.cursor)));
    struct c9m_timing t;
    c9m_timing(&M, &t);
    CHECK(M.disp.running);
    CHECK(t.hdisplay == 1024 && t.vdisplay == 768 && t.htotal == 1344 && t.vtotal == 806);
    CHECK(t.location == 0 && t.base == 0 && t.pitch == 4096);
    CHECK_EQ(c9m_dvi_signal(&M), NULL);
    CHECK_EQ(M.disp.cr_protected_writes, 0);
}
/* Wait (model time) until the generator has run a few frames: a picture
 * that only exists between two register writes is not a picture. */
static void display_settle(void)
{
    for (unsigned i = 0; i < 4000; i++) t_delay(NULL, 10);
}

/* fixed_iga1=1 on DVI: upstream's KMS with a DVI sink answering EDID on
 * SR31. The DVI-I connector reports the sink's modes (1280x1024 preferred,
 * 1024x768 established), HDMI without a sink is disconnected; a client
 * sets 1280x1024, then 1024x768 (a full modeset each), updates a damage
 * rectangle with DIRTYFB, turns the CRTC off; the unload gives the
 * firmware's picture back. */
static void scenario_iga1(void)
{
    c9m_display_boot(&M);
    c9m_edid(M.disp.dvi_edid, &DVI_SINK, "CIUKI DVI");
    M.disp.dvi_sink = true;
    display_params(false);
    create_ok();
    CHECK(log_find("native IGA1 modesetting armed with direct SF scanout"));
    CHECK_EQ(c9m_dvi_signal(&M), NULL);                       /* the firmware's picture, untouched by the probe */
    CHECK(M.disp.running && M.disp.timing_starts == 0);
    struct linuxdrm_file *f = open_client(100);
    CHECK_EQ(linuxdrm_file_is_master(f), 1);
    struct kms_res r;
    kms_resources(f, &r);
    CHECK_EQ(r.ncrtc, 1);
    CHECK_EQ(r.nconn, 2);
    CHECK_EQ(r.nenc, 2);
    struct kms_conn dvi = {0}, hdmi = {0};
    for (unsigned i = 0; i < r.nconn; i++) {
        struct kms_conn c;
        kms_connector(f, r.conn[i], &c);
        if (c.type == DRM_MODE_CONNECTOR_DVII) dvi = c;
        if (c.type == DRM_MODE_CONNECTOR_HDMIA) hdmi = c;
    }
    CHECK_EQ(dvi.connection, 1u);                             /* connected */
    CHECK_EQ(hdmi.connection, 2u);                            /* no HDMI sink: the DDC master read fails */
    CHECK(M.disp.i2c.acks >= 2 && M.disp.i2c.bytes_out >= 128 && M.disp.i2c.starts >= 2);
    CHECK(M.disp.ddc.starts >= 1 && M.disp.ddc.bytes_out == 0);
    CHECK_EQ(C9M_HDMI(&M, C9M_HDMI_CLOCK), M.disp.hdmi_boot[(C9M_HDMI_CLOCK - C9M_HDMI_FIRST) / 4]);
    CHECK_EQ(C9M_HDMI(&M, C9M_HDMI_BIAS), M.disp.hdmi_boot[(C9M_HDMI_BIAS - C9M_HDMI_FIRST) / 4]);
    CHECK_EQ(C9M_HDMI(&M, C9M_HDMI_DDC_ENABLE) & 1, 0);
    const struct drm_mode_modeinfo *big = kms_preferred(&dvi), *xga = kms_mode(&dvi, 1024, 768, 60);
    CHECK(big && big->hdisplay == 1280 && big->vdisplay == 1024 && big->clock == 108000);
    CHECK(xga && xga->clock == 65000);
    CHECK_EQ(c9m_dvi_signal(&M), NULL);                       /* probing changed nothing visible */

    struct kms_fb a, b;
    kms_fb_create(f, &a, 1280, 1024, FOURCC_XR24);
    kms_fill(&a, 0, 0, 1280, 1024, 1);
    CHECK_EQ(kms_setcrtc(f, r.crtc[0], a.fb, dvi.id, big), 0);
    CHECK(log_find("IGA1 1280x1024@108000 kHz output enabled at SF"));
    display_settle();
    check_timing(big, a.pitch);
    struct c9m_timing t;
    c9m_timing(&M, &t);
    CHECK_EQ(t.location, 1);                                  /* translated SF */
    const char *why = c9m_dvi_signal(&M);
    if (why) { fprintf(stderr, "DVI: %s\n", why); CHECK(0); }
    unsigned samples = check_frame(&a, big);
    CHECK(c9m_raster(&M, &(uint32_t){0}, NULL, M.clock_ns));
    /* front-buffer damage, as the modesetting DDX publishes it */
    kms_fill(&a, 100, 200, 300, 40, 9);
    struct drm_clip_rect clip = { 100, 200, 400, 240 };
    struct drm_mode_fb_dirty_cmd dirty = { .fb_id = a.fb, .num_clips = 1, .clips_ptr = (uintptr_t)&clip };
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_DIRTYFB, &dirty), 0);
    check_frame(&a, big);
    /* a second mode on a second framebuffer: a full modeset */
    kms_fb_create(f, &b, 1024, 768, FOURCC_XR24);
    kms_fill(&b, 0, 0, 1024, 768, 2);
    unsigned resets = M.disp.timing_resets;
    CHECK_EQ(kms_setcrtc(f, r.crtc[0], b.fb, dvi.id, xga), 0);
    CHECK(M.disp.timing_resets > resets);
    display_settle();
    check_timing(xga, b.pitch);
    CHECK_EQ(c9m_dvi_signal(&M), NULL);
    check_frame(&b, xga);
    /* off: the generator in reset, the screen blanked, the pads off */
    CHECK_EQ(kms_setcrtc(f, r.crtc[0], 0, 0, NULL), 0);
    CHECK(!M.disp.running && (M.sr[0x01] & 0x20) && !(M.sr[0x1e] & 0x30));
    CHECK(c9m_dvi_signal(&M) != NULL);
    kms_fb_destroy(f, &a);
    kms_fb_destroy(f, &b);
    CHECK_EQ(linuxdrm_close(f), 0);
    destroy_ok();
    check_restored();
    check_display_restored(false);
    display_settle();
    CHECK_EQ(c9m_dvi_signal(&M), NULL);
    printf("iga1: fixed_iga1=1 DVI-I + HDMI-A on 1 CRTC; EDID over the SR31 bus (%u bytes, preferred 1280x1024), HDMI "
           "disconnected without a sink (DDC master PLL brought up and given back); 1280x1024@60 and 1024x768@60 from "
           "SF framebuffers: timing/PLL/pitch/fetch/LUT/DVP1 decoded equal, %u samples of the picture equal through "
           "the GART, DIRTYFB damage shown; CRTC off holds the generator in reset; unload restores every SR/CR/AR/GR/"
           "LUT/Misc/icon register and the firmware picture PASS\n", M.disp.i2c.bytes_out, samples);
}

/* cursor_sf=1: the IGA1 hardware icon with its images in two SL nodes;
 * the legacy cursor ioctls (as the modesetting DDX's drmModeSetCursor and
 * drmModeMoveCursor) upload, move, clip at the top-left edge and hide it. */
static void scenario_cursor(void)
{
    c9m_display_boot(&M);
    display_params(true);
    create_ok();
    CHECK(log_find("IGA1 hardware cursor enabled at SL"));
    struct linuxdrm_file *f = open_client(100);
    struct kms_res r;
    kms_resources(f, &r);
    struct kms_conn dvi = {0};
    for (unsigned i = 0; i < r.nconn; i++) {
        struct kms_conn c;
        kms_connector(f, r.conn[i], &c);
        if (c.type == DRM_MODE_CONNECTOR_DVII) dvi = c;
    }
    const struct drm_mode_modeinfo *xga = kms_preferred(&dvi);       /* no sink: drm_add_modes_noedid's 1024x768@60 */
    CHECK(xga && xga->hdisplay == 1024 && xga->vdisplay == 768 && xga->vrefresh == 60);
    CHECK_EQ(M.disp.i2c.acks, 0);
    struct kms_fb a, c;
    kms_fb_create(f, &a, 1024, 768, FOURCC_XR24);
    kms_fill(&a, 0, 0, 1024, 768, 3);
    CHECK_EQ(kms_setcrtc(f, r.crtc[0], a.fb, dvi.id, xga), 0);
    display_settle();
    check_timing(xga, a.pitch);
    CHECK_EQ(c9m_dvi_signal(&M), NULL);
    CHECK_EQ(M.disp.cursor[C9M_CUR_MODE], 0x0d000d0fu);
    CHECK_EQ(M.disp.cursor[C9M_CUR_MASK], 0x00ffffffu);
    /* a 48x40 ARGB image */
    struct drm_mode_create_dumb d = { .width = 64, .height = 64, .bpp = 32 };
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_CREATE_DUMB, &d), 0);
    c.handle = d.handle;
    c.pitch = d.pitch;
    CHECK_EQ(linuxdrm_bo_vmap(f, c.handle, &c.view), 0);
    for (unsigned y = 0; y < 64; y++)
        for (unsigned x = 0; x < 64; x++) *kms_px(&c, x, y) = (x < 48 && y < 40) ? (0x80000000u | pattern(x, y, 4)) : 0;
    struct drm_mode_cursor2 k = { .flags = DRM_MODE_CURSOR_BO | DRM_MODE_CURSOR_MOVE, .crtc_id = r.crtc[0],
                                  .x = 300, .y = 200, .width = 64, .height = 64, .handle = c.handle };
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_CURSOR2, &k), 0);
    CHECK_EQ(M.disp.cursor[C9M_CUR_CONTROL], 0x36000005u);
    CHECK(!(M.disp.cursor[C9M_CUR_BASE] & (1u << 29)));      /* a plain VRAM offset */
    CHECK(M.disp.cursor[C9M_CUR_BASE] >= (16u << 20));        /* in the SL pool above 16 MiB */
    CHECK_EQ(M.disp.cursor[C9M_CUR_POSITION], 300u << 16 | 200u);
    CHECK_EQ(M.disp.cursor_base_while_on, 0);
    uint32_t base0 = M.disp.cursor[C9M_CUR_BASE];
    for (unsigned y = 0; y < 64; y++)
        for (unsigned x = 0; x < 64; x++) {
            uint32_t texel = 0;
            CHECK(c9m_cursor_texel(&M, 300 + x, 200 + y, &texel));
            CHECK_EQ(texel, *kms_px(&c, x, y));
        }
    /* move: no new image */
    struct drm_mode_cursor2 mv = { .flags = DRM_MODE_CURSOR_MOVE, .crtc_id = r.crtc[0], .x = 900, .y = 700 };
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_CURSOR2, &mv), 0);
    CHECK_EQ(M.disp.cursor[C9M_CUR_BASE], base0);
    CHECK_EQ(M.disp.cursor[C9M_CUR_POSITION], 900u << 16 | 700u);
    /* clipped at the top-left: position 0, origin inside the image */
    mv.x = -10;
    mv.y = -20;
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_CURSOR2, &mv), 0);
    CHECK_EQ(M.disp.cursor[C9M_CUR_POSITION], 0);
    CHECK_EQ(M.disp.cursor[C9M_CUR_ORIGIN], 10u << 16 | 20u);
    uint32_t texel = 0;
    CHECK(c9m_cursor_texel(&M, 0, 0, &texel));
    CHECK_EQ(texel, *kms_px(&c, 10, 20));
    /* a new image goes to the other node while the icon is off */
    for (unsigned y = 0; y < 40; y++)
        for (unsigned x = 0; x < 48; x++) *kms_px(&c, x, y) = 0xff000000u | pattern(x, y, 5);
    struct drm_mode_cursor2 img = k;
    img.x = 64;
    img.y = 64;
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_CURSOR2, &img), 0);
    uint32_t base1 = M.disp.cursor[C9M_CUR_BASE];
    CHECK(base1 != base0 && base1 >= (16u << 20) && !(base1 & (1u << 29)));
    CHECK_EQ(M.disp.cursor_base_while_on, 0);
    CHECK(c9m_cursor_texel(&M, 64 + 47, 64 + 39, &texel));
    CHECK_EQ(texel, *kms_px(&c, 47, 39));
    /* hide */
    struct drm_mode_cursor2 off = { .flags = DRM_MODE_CURSOR_BO, .crtc_id = r.crtc[0] };
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_CURSOR2, &off), 0);
    CHECK_EQ(M.disp.cursor[C9M_CUR_CONTROL] & 5u, 0);
    CHECK(!c9m_cursor_texel(&M, 64, 64, &texel));
    check_frame(&a, xga);
    CHECK_EQ(linuxdrm_bo_vunmap(f, &c.view), 0);
    struct drm_mode_destroy_dumb dd = { .handle = c.handle };
    CHECK_EQ(ioc(f, DRM_IOCTL_MODE_DESTROY_DUMB, &dd), 0);
    kms_fb_destroy(f, &a);
    CHECK_EQ(linuxdrm_close(f), 0);
    destroy_ok();
    check_restored();
    check_display_restored(false);
    CHECK_EQ(M.disp.cursor_sf_fetches, 0);
    printf("cursor: cursor_sf=1 icon in two SL nodes (bases %#x/%#x, plain VRAM offsets): CURSOR2 upload shows the "
           "64x64 ARGB image texel-equal at its position, MOVE keeps the image, top-left clip sets the origin, a new "
           "image switches nodes with the icon off, hide clears both enable bits; the icon registers come back at "
           "unload PASS\n", base0, base1);
}

/* fixed_iga1=1 with an HDMI sink (and none on DVI): the HDMI connector is
 * detected through the hardware DDC master (its PLL brought up for the
 * read and given back), 1280x720@60 (TMDS range 1) and then 1024x768@60
 * (range 2) are set on it: the PLL is stopped around each range change and
 * calibrated, IGA1 is the TMDS source with the mode's polarity; the
 * transmitter is off after the CRTC is turned off. */
static void scenario_hdmi(void)
{
    c9m_display_boot(&M);
    c9m_edid(M.disp.hdmi_edid, &HDMI_SINK, "CIUKI HDMI");
    M.disp.hdmi_sink = true;
    display_params(false);
    create_ok();
    struct linuxdrm_file *f = open_client(100);
    struct kms_res r;
    kms_resources(f, &r);
    struct kms_conn dvi = {0}, hdmi = {0};
    for (unsigned i = 0; i < r.nconn; i++) {
        struct kms_conn c;
        kms_connector(f, r.conn[i], &c);
        if (c.type == DRM_MODE_CONNECTOR_DVII) dvi = c;
        if (c.type == DRM_MODE_CONNECTOR_HDMIA) hdmi = c;
    }
    CHECK_EQ(dvi.connection, 1u);                             /* fixed: connected, noedid modes */
    CHECK_EQ(hdmi.connection, 1u);
    CHECK(M.disp.ddc.bytes_out >= 128 && M.disp.ddc.stalled_commands == 0);
    CHECK_EQ(C9M_HDMI(&M, C9M_HDMI_CLOCK), M.disp.hdmi_boot[(C9M_HDMI_CLOCK - C9M_HDMI_FIRST) / 4]);
    CHECK_EQ(C9M_HDMI(&M, C9M_HDMI_BIAS), M.disp.hdmi_boot[(C9M_HDMI_BIAS - C9M_HDMI_FIRST) / 4]);
    const struct drm_mode_modeinfo *hd = kms_preferred(&hdmi), *xga = kms_mode(&hdmi, 1024, 768, 60);
    CHECK(hd && hd->hdisplay == 1280 && hd->vdisplay == 720 && hd->clock == 74250);
    CHECK(xga);
    struct kms_fb a;
    kms_fb_create(f, &a, 1280, 768, FOURCC_XR24);
    kms_fill(&a, 0, 0, 1280, 768, 6);
    CHECK_EQ(kms_setcrtc(f, r.crtc[0], a.fb, hdmi.id, hd), 0);
    CHECK(log_find("HDMI 1280x720@74250 kHz on"));
    display_settle();
    check_timing(hd, a.pitch);
    const char *why = c9m_hdmi_signal(&M);
    if (why) { fprintf(stderr, "HDMI: %s\n", why); CHECK(0); }
    CHECK_EQ(C9M_HDMI(&M, C9M_HDMI_CLOCK) >> 30, 1);
    CHECK(M.disp.hdmi_calibrations >= 1 && M.disp.hdmi_pll_restarts >= 1);
    CHECK_EQ(M.disp.hdmi_range_while_running, 0);
    check_frame(&a, hd);
    unsigned calibrations = M.disp.hdmi_calibrations;
    CHECK_EQ(kms_setcrtc(f, r.crtc[0], a.fb, hdmi.id, xga), 0);
    display_settle();
    check_timing(xga, a.pitch);
    why = c9m_hdmi_signal(&M);
    if (why) { fprintf(stderr, "HDMI: %s\n", why); CHECK(0); }
    CHECK_EQ(C9M_HDMI(&M, C9M_HDMI_CLOCK) >> 30, 2);
    CHECK(M.disp.hdmi_calibrations > calibrations);
    CHECK_EQ(M.disp.hdmi_range_while_running, 0);
    check_frame(&a, xga);
    CHECK_EQ(kms_setcrtc(f, r.crtc[0], 0, 0, NULL), 0);
    CHECK(!(C9M_HDMI(&M, C9M_HDMI_OUTPUT) & 0x40u) && !(C9M_HDMI(&M, C9M_HDMI_CONTROL) & 0x42u));
    CHECK(c9m_hdmi_signal(&M) != NULL);
    kms_fb_destroy(f, &a);
    CHECK_EQ(linuxdrm_close(f), 0);
    destroy_ok();
    check_restored();
    check_display_restored(true);
    printf("hdmi: HDMI-A connected through the DDC master (%u EDID bytes, PLL given back), 1280x720@60 then 1024x768@60 "
           "on TMDS ranges 1 and 2: PLL stopped around each range change (%u restarts, %u calibrations), IGA1 TMDS "
           "source and polarity, picture equal through the GART; CRTC off turns the transmitter off; unload restores "
           "the firmware picture; SR65 stays at the route's 0x%02x (upstream does not save it) PASS\n",
           M.disp.ddc.bytes_out, M.disp.hdmi_pll_restarts, M.disp.hdmi_calibrations, M.sr[0x65]);
}

/* Negative control of the cache model: with the owner's CLFLUSH dropped
 * after the first job, the reader fetches what memory still holds of the
 * plain-PTE ring (the 0xcc fill), never meets the job's FE33 or cookie, and
 * the job times out; the model counts the stale reads. */
static void scenario_noflush(void)
{
    engine_params();
    create_ok();
    struct linuxdrm_file *f = open_client(100);
    uint32_t h = bo_create(f, SURF_BYTES);
    CHECK_EQ(draw_triangle(f, h, 1), 0);
    CHECK_EQ(M.shadow_stale_reads, 0);
    unsigned fe33 = M.fe33;
    drop_clflush = true;
    int e = draw_triangle(f, h, 2);
    CHECK_EQ(e, -ETIMEDOUT);
    CHECK(M.shadow_stale_reads >= 1);
    CHECK_EQ(M.fe33, fe33);                     /* the stale ring never carried the second FE33 */
    CHECK(log_find("job timeout phase="));
    bo_close(f, h);
    CHECK_EQ(linuxdrm_close(f), 0);
    CHECK_EQ(chrome9_port_destroy(port), -EIO);
    printf("noflush: with CLFLUSH dropped the reader fetched %u stale plain-PTE ring words, the job timed out (%d) "
           "and the engine was retained: the cache model sees a missing flush PASS\n", M.shadow_stale_reads, e);
    drop_clflush = false;
    reclaim_all();
}

static void scenario_params(void)
{
    char buf[64];
    CHECK_EQ(chrome9_port_param("no_such_parameter", "1"), -ENOENT);
    CHECK_EQ(chrome9_port_param("enable", "maybe"), -EINVAL);
    CHECK_EQ(chrome9_port_param("max_inflight", "-1"), -EINVAL);
    param("max_inflight", "0x4");
    CHECK_EQ(chrome9_port_param_get("max_inflight", buf, sizeof(buf)), 1);     /* param_get_*: the length */
    CHECK(!strcmp(buf, "4"));
    CHECK_EQ(chrome9_port_param_get("ring_pages", buf, sizeof(buf)), 4);
    CHECK(!strcmp(buf, "1024"));
    CHECK_EQ(chrome9_port_param_get("fence_irq", buf, sizeof(buf)), 1);    /* uint: 0 off, 1 FE33 IRQ */
    CHECK(!strcmp(buf, "1"));
    engine_params();
    create_ok();
    CHECK_EQ(chrome9_port_param("engine", "0"), -EPERM);        /* 0400 after load */
    param("trace_einval", "1");                                 /* 0600: its sysfs file */
    CHECK_EQ(chrome9_port_param_get("trace_einval", buf, sizeof(buf)), 1);
    CHECK(!strcmp(buf, "Y"));
    destroy_ok();
    printf("params: kernel/params.c set/get semantics (-ENOENT, -EINVAL, base 0, Y/N), 0400 read-only after load, "
           "0600 writable PASS\n");
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: %s scenario\n", argv[0]); return 2; }
    verbose = getenv("CHROME9_VERBOSE") != NULL;
    model_boot();
    guest_init();
    layer_init();
    const char *s = argv[1];
    if (!strcmp(s, "disabled")) scenario_disabled();
    else if (!strcmp(s, "scaffold")) scenario_scaffold();
    else if (!strcmp(s, "engine")) scenario_engine();
    else if (!strcmp(s, "wrap")) scenario_wrap();
    else if (!strcmp(s, "async")) scenario_async(false, false);
    else if (!strcmp(s, "polled")) scenario_async(true, false);
    else if (!strcmp(s, "foreign")) scenario_async(false, true);
    else if (!strcmp(s, "dp")) scenario_dp();
    else if (!strcmp(s, "hang")) scenario_hang();
    else if (!strcmp(s, "prime-hang")) scenario_prime_hang();
    else if (!strcmp(s, "lease")) scenario_lease();
    else if (!strcmp(s, "flush-retry")) scenario_flush(C9M_FLUSH_DROP_FIRST);
    else if (!strcmp(s, "flush-traffic")) scenario_flush(C9M_FLUSH_TRAFFIC);
    else if (!strcmp(s, "flush-stuck")) scenario_flush(C9M_FLUSH_STUCK);
    else if (!strcmp(s, "quiesce")) scenario_quiesce();
    else if (!strcmp(s, "snoop")) scenario_snoop();
    else if (!strcmp(s, "noflush")) scenario_noflush();
    else if (!strcmp(s, "kms")) scenario_kms();
    else if (!strcmp(s, "iga1")) scenario_iga1();
    else if (!strcmp(s, "cursor")) scenario_cursor();
    else if (!strcmp(s, "hdmi")) scenario_hdmi();
    else if (!strcmp(s, "params")) scenario_params();
    else { fprintf(stderr, "unknown scenario %s\n", s); return 2; }
    CHECK_EQ(M.shadow_live, 0);                 /* every modelled page went back with its run */
    /* cfg.fb_map (the whole BAR2 mapping) serves every BAR2 range: the
     * platform's ioremap is the kernel owner's path (chrome9_owner_test.c) */
    CHECK_EQ(ioremaps + ioremap_refused, 0);
    CHECK_EQ(ioremap_live, 0);
    free(M.shadow);
    free(M.vram);
    return 0;
}
