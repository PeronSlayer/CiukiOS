/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 1: the Linux v6.1.100 vmwgfx port (src/kernel/drivers/
 * video/vmwaresvga/vmwgfx), built for the host from the unmodified upstream
 * units and the CiukiOS glue, run against the independent SVGA II model of
 * vmwgfx_svga_model.h. One scenario per invocation (argv[1]); the runner is
 * tests/host/test_vmwgfx_port.py. Every allocation the port makes goes
 * through a tracking allocator: healthy scenarios end with none live.
 *
 * Round 4: the module is a whole module of the shared Linux DRM layer
 * (fx-gpuplat linuxdrm): the harness is the layer's platform (allocation,
 * clock, wait step with the device model, DMA page runs the model reads by
 * bus address, interrupt attachment, client-mapping revocation, log), the
 * clients are layer files (linuxdrm_open/ioctl/close) and the layer's
 * counters stand beside the port's (hstats). */
#define _GNU_SOURCE      /* dladdr (allocation sites in VMWGFX_VERBOSE runs) */
#include "vmwgfx_svga_model.h"
#include "vmw_port.h"
/* Linux 6.1.100 UAPI as vendored (include/uapi/drm): scripts/headers_install.sh
 * strips __user when installing it for user space; the test does the same. */
#define __user
#include "vmwgfx_drm.h"
#include <errno.h>
#include <dlfcn.h>
#include <stdarg.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); \
    if (_a != _b) { fprintf(stderr, "%s:%d: %s == %lld, expected %s == %lld\n", __FILE__, __LINE__, #a, _a, #b, _b); exit(1); } } while (0)

static struct svga_model M;
static struct vmw_port *port;
static unsigned baseline_blocks;   /* the layer's own allocations after linuxdrm_init */
static bool attached, verbose;
static unsigned interrupts_delivered, log_lines;
static char last_log[256];

/* ---- tracking allocator -------------------------------------------------- */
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
    {                                     /* who allocated it (frame-pointer walk; VMWGFX_VERBOSE prints them) */
        void **fp = __builtin_frame_address(0);
        for (unsigned i = 0; i < 6 && fp && !((uintptr_t)fp & 7); i++) {
            b->pc[i] = fp[1];
            void **next = (void **)fp[0];
            if (next <= fp) break;           /* the outermost frame */
            fp = next;
        }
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
/* The layer's process-wide state that outlives a bind, not the module's:
 * - upstream lib/radix-tree.c's per-CPU pool of preloaded nodes
 *   (radix_tree_preloads, filled by idr_preload up to
 *   RADIX_TREE_PRELOAD_SIZE and kept for the CPU's lifetime, freed only at
 *   CPU hot-unplug), filled by the layer's idr users (drm_minor_alloc,
 *   GEM handles, ttm_object) on their first idr_preload;
 * - the layer's current task's struct pid (ldrm_set_pid keeps the last
 *   client's, as a task keeps its own), at most one.
 * A block is one when the walk of its allocation passes through those
 * functions (the layer's renamed globals). */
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
    unsigned n = 0, pids = 0;
    for (struct block *b = blocks; b; b = b->next) {
        n += !preload_block(b);
        pids += allocated_in(b, (const void *)&linuxdrm__ldrm_set_pid);
    }
    CHECK(n <= live_blocks);
    CHECK(pids <= 1);
    return n;
}
/* Owner-side release of a quarantined adapter at the end of a test. */
static unsigned reclaim_all(void)
{
    unsigned n = 0;
    while (blocks) { struct block *b = blocks; blocks = b->next; free(b); n++; }
    live_blocks = 0;
    for (unsigned i = 0; i < M.ndma; i++) if (M.dma[i].live) { free(M.dma[i].virt); M.dma[i].live = false; n++; }
    return n;
}

/* ---- the layer's platform and the owner's port accessors -------------------- */
static uint32_t t_port_read(void *ctx, uint32_t p) { (void)ctx; return model_port_read_locked(&M, p); }
static void t_port_write(void *ctx, uint32_t p, uint32_t v) { (void)ctx; model_port_write_locked(&M, p, v); }
static linuxdrm_u64 t_now(void *ctx) { (void)ctx; return M.clock_ns; }
static void t_delay(void *ctx, unsigned us) { (void)ctx; M.clock_ns += (uint64_t)us * 1000; }
/* Bus addresses below 4 GiB, a guard page between allocations; slots of
 * freed allocations are reused (a freed bus range never is). The device
 * model reads guest memory through this registry (model_dma_ptr). */
static uint64_t next_bus = 0x10000000;
static void *t_dma_alloc_run(void *ctx, uint32_t pages, uint32_t limit, uint32_t *bus)
{
    (void)ctx;
    size_t bytes = (size_t)pages * 4096u;
    if (!pages) return NULL;
    void *v = aligned_alloc(4096, bytes);
    if (!v) return NULL;
    memset(v, 0, bytes);       /* the layer's contract: zeroed pages */
    model_lock(&M);
    unsigned slot = M.ndma;
    for (unsigned i = 0; i < M.ndma; i++) if (!M.dma[i].live) { slot = i; break; }
    if (slot >= MODEL_DMA || next_bus + bytes > 0xfffff000u || next_bus + bytes - 1 > limit) {
        model_unlock(&M); free(v); return NULL;
    }
    *bus = (uint32_t)next_bus;
    M.dma[slot] = (struct model_dma){next_bus, v, bytes, true};
    if (slot == M.ndma) M.ndma++;
    next_bus += bytes + 4096;
    model_unlock(&M);
    return v;
}
static void t_dma_free_run(void *ctx, void *v, uint32_t bus, uint32_t pages)
{
    (void)ctx;
    model_lock(&M);
    for (unsigned i = 0; i < M.ndma; i++)
        if (M.dma[i].live && M.dma[i].virt == v) {
            CHECK_EQ(M.dma[i].bus, bus); CHECK_EQ(M.dma[i].bytes, (size_t)pages * 4096u);
            M.dma[i].live = false;
            model_unlock(&M); free(v); return;
        }
    model_unlock(&M);
    fprintf(stderr, "dma_free of unknown memory\n");
    exit(1);
}
static void *t_dma_alloc(void *ctx, uint32_t *bus) { return t_dma_alloc_run(ctx, 1, 0xffffffffu, bus); }
static void t_dma_free(void *ctx, void *v, uint32_t bus) { t_dma_free_run(ctx, v, bus, 1); }
static int t_irq_attach(void *ctx, uint32_t irq) { (void)ctx; CHECK_EQ(irq, 11); return 0; }
static int t_irq_detach(void *ctx, uint32_t irq) { (void)ctx; CHECK_EQ(irq, 11); return 0; }
static void t_step(void *ctx)
{
    (void)ctx;
    model_step_locked(&M);
    /* With an attached line the interrupt arrives asynchronously: the
     * platform's chain member calls linuxdrm_irq (layer doc 12.5). */
    if (attached && M.line && port) {
        interrupts_delivered++;
        (void)linuxdrm_irq(vmw_port_device(port));
    }
}
static void t_log(void *ctx, const char *s)
{
    (void)ctx;
    log_lines++;
    snprintf(last_log, sizeof(last_log), "%s", s);
    if (verbose) printf("  [layer] %s\n", s);
}

static unsigned revocations;
static void t_unmap(void *ctx, const void *mapping, linuxdrm_u64 offset, linuxdrm_u64 bytes)
{
    (void)ctx; (void)mapping; (void)offset; (void)bytes;
    revocations++;
}
static int t_attach_maybe(void *ctx, uint32_t irq) { return attached ? t_irq_attach(ctx, irq) : -ENODEV; }

/* Once per process (one scenario per process), before any scenario. */
static void layer_init(void)
{
    static const struct linuxdrm_platform platform = {
        .ctx = &M, .alloc = t_alloc, .free = t_free, .now_ns = t_now, .delay_us = t_delay, .step = t_step,
        .log = t_log, .dma_alloc = t_dma_alloc, .dma_free = t_dma_free, .unmap = t_unmap,
        .dma_alloc_run = t_dma_alloc_run, .dma_free_run = t_dma_free_run,
        /* -ENODEV: the layer's polled mode (N9) unless the scenario attaches */
        .irq_attach = t_attach_maybe, .irq_detach = t_irq_detach,
    };
    CHECK_EQ(linuxdrm_init(&platform), 0);
    baseline_blocks = module_blocks();
}

static struct vmw_port_io io(void)
{
    return (struct vmw_port_io){ .ctx = &M, .port_read = t_port_read, .port_write = t_port_write };
}
static struct vmw_port_config config(void)
{
    return (struct vmw_port_config){
        .pci_device = 0x0405, .subsystem_vendor = 0x15ad, .subsystem_device = 0x0405,
        .io_base = M.io_base, .vram_base = 0xe0000000u, .vram_bytes = M.vram_bytes,
        .fifo_base = 0xfe000000u, .fifo_bytes = M.fifo_bytes, .fifo = M.fifo,
        .irq = 11, .ram_budget = 8u << 20, .scanout_in_vram = true,
        .vram = M.vram, .scanout_bytes = 1024u * 768u * 4u,
    };
}

/* The port's counters and the layer's, under the names the scenarios use. */
struct hstats {
    struct vmw_port_stats p;
    struct linuxdrm_stats l;
    bool lost, cmdbuf, has_fences, has_gmr, has_mob, scanout_reserved, irq_installed;
    uint32_t display_unit, sm_type, fifo_caps, presents, pending_calls;
    uint32_t irqs, warnings, files_open;
    uint64_t ioctls, dma_bytes, heap_bytes;
    const char *fault;
};
static void hstats_fill(const struct vmw_port *pt, struct hstats *s)
{
    memset(s, 0, sizeof(*s));
    vmw_port_get_stats(pt, &s->p);
    linuxdrm_get_stats(vmw_port_device(pt), &s->l);
    s->lost = s->p.lost; s->cmdbuf = s->p.cmdbuf; s->has_fences = s->p.has_fences; s->has_gmr = s->p.has_gmr;
    s->has_mob = s->p.has_mob; s->scanout_reserved = s->p.scanout_reserved; s->irq_installed = s->p.irq_installed;
    s->display_unit = s->p.display_unit; s->sm_type = s->p.sm_type; s->fifo_caps = s->p.fifo_caps;
    s->presents = s->p.presents; s->pending_calls = s->p.pending_calls;
    s->irqs = (uint32_t)s->l.interrupts_handled; s->warnings = s->l.warns; s->files_open = s->l.files_open;
    s->ioctls = s->l.ioctls; s->dma_bytes = (uint64_t)s->l.pages_live * 4096u; s->heap_bytes = s->l.bytes_live;
    s->fault = s->l.last_bug[0] ? s->l.last_bug : NULL;
}

/* The client side of a layer file (the CiukiOS adapter, linuxdrm_ciuki_driver,
 * makes the same calls for a CiukiOS client). */
static int port_open(struct vmw_port *pt, uint32_t pid, int render, struct linuxdrm_file **f)
{
    return linuxdrm_open(vmw_port_device(pt), pid, render, f);
}
static int port_close(struct linuxdrm_file *f) { return linuxdrm_close(f); }

/* ---- helpers ------------------------------------------------------------------- */
static void create_ready(void)
{
    struct vmw_port_io o = io();
    struct vmw_port_config c = config();
    int e = vmw_port_create(&o, &c, &port);
    if (e) fprintf(stderr, "create: %d, last log: %s\n", e, last_log);
    CHECK_EQ(e, 0);
    CHECK(port);
}
static void create_ok(enum model_profile p)
{
    model_init(&M, p);
    struct vmw_port_io o = io();
    struct vmw_port_config c = config();
    int e = vmw_port_create(&o, &c, &port);
    if (e) fprintf(stderr, "create: %d, last log: %s\n", e, last_log);
    CHECK_EQ(e, 0);
    CHECK(port);
}
static void destroy_ok(void)
{
    int e = vmw_port_destroy(port);
    if (e || module_blocks() != baseline_blocks) {
        struct hstats s;
        hstats_fill(port, &s);
        fprintf(stderr, "destroy %d: lost %d fault %s heap %llu dma %llu pending %u last log: %s\n", e, s.lost,
                s.fault ? s.fault : "-", (unsigned long long)s.heap_bytes, (unsigned long long)s.dma_bytes,
                s.pending_calls, last_log);
        for (struct block *b = blocks; b && verbose; b = b->next) {
            if (preload_block(b)) continue;
            fprintf(stderr, "  live block %zu bytes\n", b->bytes);
            for (unsigned i = 0; i < 6; i++) {
                Dl_info di;
                if (b->pc[i] && dladdr(b->pc[i], &di) && di.dli_fname)
                    fprintf(stderr, "    %s+0x%lx\n", di.dli_fname, (unsigned long)((char *)b->pc[i] - (char *)di.dli_fbase));
            }
        }
    }
    CHECK_EQ(e, 0);
    port = NULL;
    CHECK_EQ(module_blocks(), baseline_blocks);
    for (unsigned i = 0; i < M.ndma; i++) CHECK(!M.dma[i].live);
}
static void stats(struct hstats *s) { hstats_fill(port, s); }

static unsigned count_cmd(unsigned from, uint32_t id);
static unsigned expect_pos;
static void expect_reset(void) { expect_pos = 0; }
static void expect_log(uint32_t id, uint32_t arg)
{
    if (expect_pos + 2 > M.nlog || M.log[expect_pos] != id || M.log[expect_pos + 1] != arg) {
        fprintf(stderr, "command log mismatch at %u: want (%u, 0x%x), have (%u, 0x%x)\n", expect_pos / 2, id, arg,
                expect_pos < M.nlog ? M.log[expect_pos] : 0, expect_pos + 1 < M.nlog ? M.log[expect_pos + 1] : 0);
        exit(1);
    }
    expect_pos += 2;
}

static void submit_update(uint32_t x, bool flush)
{
    uint32_t c[5] = {SVGA_CMD_UPDATE, x, 0, 16, 16};
    CHECK_EQ(vmw_port_submit(port, c, sizeof(c), 0xffffffffu /* SVGA3D_INVALID_ID */, flush), 0);
}
/* A 3D command with `words` payload words, the first being tag. */
static void submit_3d(uint32_t tag, unsigned words, bool flush)
{
    uint32_t c[2 + 600];
    CHECK(words >= 1 && words <= 600);
    c[0] = SVGA_3D_CMD_CONTEXT_DEFINE; c[1] = words * 4; c[2] = tag;
    for (unsigned i = 1; i < words; i++) c[2 + i] = tag ^ i;
    CHECK_EQ(vmw_port_submit(port, c, (2 + words) * 4, 0xffffffffu, flush), 0);
}
static uint32_t fence_and_wait(void)
{
    uint32_t seq = 0;
    CHECK_EQ(vmw_port_fence(port, &seq), 0);
    CHECK(seq != 0);
    CHECK_EQ(vmw_port_wait(port, seq, 2000), 0);
    CHECK(vmw_port_seqno_passed(port, seq));
    return seq;
}
static void common_healthy(void)
{
    struct hstats s;
    stats(&s);
    CHECK(!s.lost);
    CHECK_EQ(s.pending_calls, 0);
    CHECK_EQ(M.bad_access, 0);
    CHECK_EQ(M.fifo_errors, 0);
}

/* ---- scenarios ----------------------------------------------------------------- */
/* Stock QEMU: the upstream module refuses ("Hardware has no pitchlock")
 * and the device sees nothing but two index selects and value reads. */
static void scenario_refusal(enum model_profile p, int want, const char *why)
{
    model_init(&M, p);
    struct vmw_port_io o = io();
    struct vmw_port_config c = config();
    struct vmw_port_caps caps;
    CHECK_EQ(vmw_port_preflight(&o, &c, &caps), want);
    CHECK(caps.refusal && !strcmp(caps.refusal, why));
    CHECK(!caps.svga3d);
    CHECK_EQ(caps.svga_id, SVGA_ID_2);
    CHECK_EQ(M.value_writes, 0);
    CHECK_EQ(M.status_reads + M.status_writes, 0);
    unsigned reads = M.value_reads;
    CHECK_EQ(vmw_port_create(&o, &c, &port), want);
    CHECK(!port);
    CHECK_EQ(M.value_writes, 0);
    CHECK_EQ(M.value_reads, 2 * reads);
    CHECK(!memcmp(M.fifo_initial, M.fifo, sizeof(M.fifo_initial) < M.fifo_bytes ? sizeof(M.fifo_initial) : M.fifo_bytes));
    CHECK_EQ(M.bad_access, 0);
    CHECK_EQ(module_blocks(), baseline_blocks);
    CHECK_EQ(M.ndma, 0);
    if (p == PROFILE_QEMU_V11) {
        CHECK_EQ(M.reads_by_reg[SVGA_REG_ID], 2);
        CHECK_EQ(M.reads_by_reg[SVGA_REG_CAPABILITIES], 2);
        CHECK_EQ(reads, 2);
        CHECK(!caps.extended_fifo && !caps.pitchlock);
    }
    if (p == PROFILE_OLD3D) CHECK_EQ(caps.hwversion, 0x00010000u);
    printf("PASS refusal %s: %s (%d), %u register reads, no register write, FIFO untouched\n",
           p == PROFILE_QEMU_V11 ? "qemu-v11" : p == PROFILE_NO3D ? "no3d" : "old3d", why, want, reads);
}

static void check_bringup_legacy(void)
{
    struct hstats s;
    stats(&s);
    CHECK_EQ(M.writes_by_reg[SVGA_REG_ID], 1);
    CHECK_EQ(M.enable_writes, 2);
    CHECK_EQ(M.enable_log[0], SVGA_REG_ENABLE_ENABLE | SVGA_REG_ENABLE_HIDE);   /* vmw_device_init */
    CHECK_EQ(M.enable_log[1], SVGA_REG_ENABLE_ENABLE);                          /* __vmw_svga_enable */
    CHECK_EQ(M.regs[SVGA_REG_TRACES], 0);      /* commands supported: no framebuffer traces */
    CHECK_EQ(M.regs[SVGA_REG_CONFIG_DONE], 1);
    CHECK_EQ(M.fifo[SVGA_FIFO_MIN], 4096);     /* max(MEM_REGS * 4, PAGE_SIZE) */
    CHECK_EQ(M.fifo[SVGA_FIFO_MAX], M.fifo_bytes);
    CHECK_EQ(s.fifo_caps, M.fifo_caps);
    CHECK(s.has_fences);
}

static void scenario_vbox(bool async)
{
    create_ok(PROFILE_VBOX_LEGACY);
    M.cb_sync = !async;
    check_bringup_legacy();
    struct hstats s;
    stats(&s);
    CHECK(s.irq_installed);
    CHECK(s.cmdbuf);
    CHECK(M.running[0]);                       /* vmw_cmdbuf_startstop(enable) */
    CHECK(M.regs[SVGA_REG_IRQMASK] & SVGA_IRQFLAG_ERROR);
    CHECK(s.dma_bytes >= (1u << 20));          /* 256 pages of command-buffer pool */
    CHECK(s.has_gmr && !s.has_mob);
    CHECK_EQ(s.display_unit, 2);               /* vmw_du_screen_object: GMRs + SCREEN_OBJECT_2 */
    CHECK(s.scanout_reserved);
    CHECK(vmw_port_supports_3d(port));         /* vmw_supports_3d: WS8_B1, not the legacy unit */
    CHECK_EQ(M.writes_by_reg[SVGA_REG_GUEST_DRIVER_ID], 0);
    uint32_t size = 0;
    CHECK_EQ(vmw_port_devcaps(port, false, NULL, 0, &size), 0);
    CHECK_EQ(size, (SVGA_FIFO_3D_CAPS_LAST - SVGA_FIFO_3D_CAPS + 1) * 4);
    uint32_t caps[256];
    CHECK_EQ(vmw_port_devcaps(port, false, caps, sizeof(caps), &size), 0);
    CHECK(!memcmp(caps, &M.fifo[SVGA_FIFO_3D_CAPS], size));
    CHECK_EQ(vmw_port_devcap(port, 0), 0);     /* vmw_devcap_get: guest-backed hosts only */

    unsigned n = async ? 1500 : 200;
    for (unsigned i = 0; i < n; i++) {
        submit_update(i, false);
        submit_3d(0x30000 + i, async ? 1 + (i * 37) % 250 : 3, (i % 16) == 15);
    }
    uint32_t seq = fence_and_wait();
    CHECK_EQ(vmw_port_idle(port, 2000), 0);
    expect_reset();
    for (unsigned i = 0; i < n; i++) { expect_log(SVGA_CMD_UPDATE, i); expect_log(SVGA_3D_CMD_CONTEXT_DEFINE, 0x30000 + i); }
    expect_log(SVGA_CMD_FENCE, seq);
    CHECK_EQ(expect_pos, M.nlog);
    stats(&s);
    CHECK(M.cbs_completed > 1);
    /* The thread half (vmw_thread_fn) runs as a layer work item after a
     * handled interrupt (layer doc 12.5); the layer counts the handled ones. */
    if (async) CHECK(s.irqs > 0);
    common_healthy();
    CHECK_EQ(s.warnings, 0);
    uint32_t cbs = M.cbs_completed;
    destroy_ok();
    CHECK(!M.running[0]);                      /* vmw_cmdbuf_startstop(disable) */
    CHECK_EQ(M.regs[SVGA_REG_ENABLE], SVGA_REG_ENABLE_ENABLE);   /* saved state restored */
    CHECK_EQ(M.regs[SVGA_REG_CONFIG_DONE], 0);
    CHECK_EQ(M.regs[SVGA_REG_TRACES], 0);
    CHECK_EQ(M.regs[SVGA_REG_IRQMASK], 0);
    CHECK_EQ(M.bad_access, 0);
    printf("PASS vbox%s: %u commands in %u command buffers in order, fence %u, irqs %u (%s), teardown restored ENABLE/CONFIG_DONE/TRACES, nothing live\n",
           async ? "-async" : "", 2 * n + 1, cbs, seq, s.irqs, s.l.irq_mode == 2 ? "polled" : "interrupt");
}

static void scenario_cberror(void)
{
    create_ok(PROFILE_VBOX_LEGACY);
    M.cb_sync = false;
    uint32_t cmds[] = {
        SVGA_3D_CMD_CONTEXT_DEFINE, 4, 0xa1,
        SVGA_3D_CMD_CONTEXT_DEFINE, 8, MODEL_POISON, 0,
        SVGA_3D_CMD_CONTEXT_DEFINE, 4, 0xb2,
        SVGA_CMD_UPDATE, 0xc3, 0, 1, 1,
    };
    CHECK_EQ(vmw_port_submit(port, cmds, sizeof(cmds), 0xffffffffu, true), 0);
    uint32_t seq = fence_and_wait();
    CHECK_EQ(vmw_port_idle(port, 2000), 0);
    expect_reset();
    expect_log(SVGA_3D_CMD_CONTEXT_DEFINE, 0xa1);
    expect_log(SVGA_3D_CMD_CONTEXT_DEFINE, 0xb2);   /* resumed right after the failing command */
    expect_log(SVGA_CMD_UPDATE, 0xc3);
    /* vmw_cmdbuf_work_func's own fence after a dropped buffer is not needed
     * here (the buffer was restarted); the waited fence ends the log. */
    expect_log(SVGA_CMD_FENCE, seq);
    CHECK_EQ(expect_pos, M.nlog);
    CHECK_EQ(M.cbs_failed, 1);
    bool preempt = false, restart = false;
    for (unsigned i = 0; i < M.ndc; i++) {
        if (M.dc_log[i] == SVGA_DC_CMD_PREEMPT) preempt = true;
        if (preempt && M.dc_log[i] == SVGA_DC_CMD_START_STOP_CONTEXT && i + 1 < M.ndc && M.dc_log[i + 1] == (1u << 8 | 0)) restart = true;
    }
    CHECK(preempt && restart);
    CHECK(M.running[0]);
    struct hstats s;
    stats(&s);
    CHECK_EQ(s.warnings, 1);                   /* WARN_ONCE("Command buffer error.") */
    /* vmw_cmdbuf_work_func ran as a layer work item: the PREEMPT and the
     * context restart above are its device commands. */
    common_healthy();
    destroy_ok();
    printf("PASS cberror: device COMMAND_ERROR at the poison command, upstream work item preempted and restarted context 0 and resumed after it (%u device commands)\n", M.dc_cmds);
}

static void scenario_fifo(enum model_profile p)
{
    create_ok(p);
    M.words_per_step = 97;                     /* a slow host: reservations wait and wrap */
    model_start_thread(&M);
    struct hstats s;
    stats(&s);
    CHECK(!s.cmdbuf);
    CHECK_EQ(s.irq_installed, p != PROFILE_FIFO_NOIRQ);
    check_bringup_legacy();
    unsigned n = 400;
    uint32_t seqs[8]; unsigned nseq = 0;
    for (unsigned i = 0; i < n; i++) {
        submit_update(i, false);
        submit_3d(0x50000 + i, 1 + (i * 53) % 590, false);
        if (i % 50 == 49) {
            uint32_t seq = 0;
            CHECK_EQ(vmw_port_fence(port, &seq), 0);
            seqs[nseq++] = seq;
        }
    }
    for (unsigned i = 0; i < nseq; i++) CHECK_EQ(vmw_port_wait(port, seqs[i], 5000), 0);
    CHECK_EQ(vmw_port_idle(port, 5000), 0);
    expect_reset();
    unsigned f = 0;
    for (unsigned i = 0; i < n; i++) {
        expect_log(SVGA_CMD_UPDATE, i);
        expect_log(SVGA_3D_CMD_CONTEXT_DEFINE, 0x50000 + i);
        if (i % 50 == 49) expect_log(SVGA_CMD_FENCE, seqs[f++]);
    }
    CHECK_EQ(expect_pos, M.nlog);
    CHECK(M.fifo_wraps > 0);
    stats(&s);
    if (p != PROFILE_FIFO_NOIRQ) CHECK(s.irqs > 0);
    common_healthy();
    destroy_ok();
    model_stop_thread(&M);
    if (p == PROFILE_FIFO_NOIRQ) CHECK(M.ignored_irq > 0);   /* upstream vmw_fence_wait's waiter writes */
    else CHECK_EQ(M.ignored_irq, 0);
    printf("PASS fifo-%s: %u commands through vmw_local_fifo_reserve/commit, %u wraps, %u fences, irqs %u, ignored IRQ accesses %u\n",
           p == PROFILE_FIFO_RESERVE ? "reserve" : p == PROFILE_FIFO_PLAIN ? "bounce" : "noirq", 2 * n + nseq, M.fifo_wraps, nseq, s.irqs, M.ignored_irq);
}

static void scenario_gb(void)
{
    create_ok(PROFILE_VBOX_VGPU10);
    M.cb_sync = false;
    CHECK_EQ(M.reads_by_reg[SVGA_REG_DEV_CAP], SVGA3D_DEVCAP_MAX + 2);
    CHECK_EQ(vmw_port_devcap(port, SVGA3D_DEVCAP_3D), 1);
    CHECK_EQ(vmw_port_devcap(port, SVGA3D_DEVCAP_DXCONTEXT), 1);
    CHECK_EQ(vmw_port_devcap(port, 7), 0x1007);
    uint32_t size = 0, caps[SVGA3D_DEVCAP_MAX];
    CHECK_EQ(vmw_port_devcaps(port, true, caps, sizeof(caps), &size), 0);
    CHECK_EQ(size, SVGA3D_DEVCAP_MAX * 4);
    CHECK(!memcmp(caps, M.devcaps, size));
    CHECK_EQ(M.writes_by_reg[SVGA_REG_GUEST_DRIVER_ID], 2);   /* LINUX, then SUBMIT */
    CHECK(vmw_port_supports_3d(port));         /* MOBs exist and SVGA3D_DEVCAP_3D is set */
    CHECK_EQ(vmw_port_idle(port, 2000), 0);    /* the load's object-table commands executed */
    CHECK_EQ(count_cmd(0, SVGA_3D_CMD_SET_OTABLE_BASE64), SVGA_OTABLE_DX_MAX);
    unsigned mark = M.nlog;
    submit_3d(0x777, 4, true);
    uint32_t seq = fence_and_wait();
    expect_pos = mark; expect_log(SVGA_3D_CMD_CONTEXT_DEFINE, 0x777); expect_log(SVGA_CMD_FENCE, seq);
    common_healthy();
    destroy_ok();
    printf("PASS gb: %u devcaps (Linux 6.1.100 SVGA3D_DEVCAP_MAX; Mesa 21.3.9 has 261) through SVGA_REG_DEV_CAP, guest driver id written, vmw_supports_3d true with MOBs\n", SVGA3D_DEVCAP_MAX);
}

static void scenario_attached(void)
{
    attached = true;
    create_ok(PROFILE_VBOX_LEGACY);
    M.cb_sync = false;
    for (unsigned i = 0; i < 300; i++) submit_3d(0x9000 + i, 1 + i % 100, (i % 8) == 7);
    uint32_t seq = fence_and_wait();
    struct hstats s;
    stats(&s);
    CHECK(interrupts_delivered > 0);
    CHECK(s.irqs > 0);
    CHECK_EQ(s.l.irq_mode, 1);                 /* LINUXDRM_IRQ_INTERRUPT: attached to line 11 */
    expect_reset();
    for (unsigned i = 0; i < 300; i++) expect_log(SVGA_3D_CMD_CONTEXT_DEFINE, 0x9000 + i);
    expect_log(SVGA_CMD_FENCE, seq);
    common_healthy();
    destroy_ok();
    attached = false;
    printf("PASS irq-attached: %u interrupts through linuxdrm_irq (the layer runs vmw_irq_handler, then vmw_thread_fn as a work item), %u handled\n", interrupts_delivered, s.irqs);
}

static void scenario_nodma(void)
{
    model_init(&M, PROFILE_VBOX_LEGACY);
    struct vmw_port_io o = io();
    struct vmw_port_config c = config();
    c.ram_budget = 64u << 10;                  /* the 1 MiB pool cannot be had */
    CHECK_EQ(vmw_port_create(&o, &c, &port), 0);
    struct hstats s;
    stats(&s);
    CHECK(!s.cmdbuf);                          /* upstream fell back to the FIFO */
    for (unsigned i = 0; i < 50; i++) submit_update(i, false);
    uint32_t seq = fence_and_wait();
    expect_reset(); for (unsigned i = 0; i < 50; i++) expect_log(SVGA_CMD_UPDATE, i);
    expect_log(SVGA_CMD_FENCE, seq);
    common_healthy();
    destroy_ok();
    printf("PASS nodma: no command-buffer pool, vmw_request_device_late fell back to the FIFO\n");
}

static void scenario_loadfail(void)
{
    model_init(&M, PROFILE_VBOX_LEGACY);
    struct vmw_port_io o = io();
    struct vmw_port_config c = config();
    c.fifo_bytes = 16u << 10;                  /* the owner mapped less than SVGA_REG_MEM_SIZE */
    CHECK_EQ(vmw_port_create(&o, &c, &port), -ENXIO);
    CHECK(!port);
    CHECK_EQ(M.enable_writes, 0);
    CHECK_EQ(M.regs[SVGA_REG_CONFIG_DONE], 0);
    CHECK_EQ(module_blocks(), baseline_blocks);
    CHECK_EQ(M.bad_access, 0);
    printf("PASS loadfail: SVGA_REG_MEM_SIZE larger than the owner's FIFO mapping refused by the preflight (fifo_mapping), no register written, nothing left\n");
}

static void scenario_wedged(void)
{
    create_ok(PROFILE_VBOX_LEGACY);
    M.cb_sync = false;
    submit_3d(1, 2, true);
    uint32_t seq = fence_and_wait();
    (void)seq;
    M.wedged = true;
    submit_3d(2, 2, true);
    uint32_t seq2 = 0;
    CHECK_EQ(vmw_port_fence(port, &seq2), 0);
    uint64_t t0 = M.clock_ns;
    CHECK_EQ(vmw_port_wait(port, seq2, 50), -EBUSY);
    CHECK(M.clock_ns - t0 < 200000000ull);
    t0 = M.clock_ns;
    CHECK_EQ(vmw_port_destroy(port), -EIO);    /* lost: kept by the owner */
    struct hstats s;
    hstats_fill(port, &s);
    CHECK(s.lost);
    CHECK(s.dma_bytes > 0);                    /* the layer retains every page of a quarantined device */
    CHECK(M.clock_ns - t0 < 60000000000ull);   /* bounded: under a minute of device time */
    CHECK_EQ(M.regs[SVGA_REG_IRQMASK], 0);
    CHECK_EQ(M.regs[SVGA_REG_ENABLE], SVGA_REG_ENABLE_ENABLE);
    unsigned n = reclaim_all();
    port = NULL;
    printf("PASS wedged: fence wait -EBUSY after 50 ms, teardown bounded (%llu ms device time), device lost (%s), %llu bytes of DMA retained (%u records reclaimed by the test)\n",
           (unsigned long long)((M.clock_ns - t0) / 1000000), s.fault ? s.fault : "-", (unsigned long long)s.dma_bytes, n);
}

static void scenario_bug(void)
{
    create_ok(PROFILE_VBOX_LEGACY);
    CHECK_EQ(vmw_port_test_bug(port), -EIO);
    struct hstats s;
    stats(&s);
    CHECK(s.lost);
    CHECK(s.fault && strstr(s.fault, "BUG device.c"));   /* the layer's record of the site */
    uint32_t c[5] = {SVGA_CMD_UPDATE, 1, 0, 1, 1};
    CHECK_EQ(vmw_port_submit(port, c, sizeof(c), 0xffffffffu, true), -EIO);
    char fault[96];
    snprintf(fault, sizeof(fault), "%s", s.fault);
    CHECK_EQ(vmw_port_destroy(port), -EIO);
    CHECK_EQ(M.regs[SVGA_REG_IRQMASK], 0);
    unsigned n = reclaim_all();
    port = NULL;
    printf("PASS bug: upstream BUG() contained (%s), later calls refused, teardown -EIO, %u records reclaimed\n", fault, n);
}

/* ---- round 2: clients through the module's own ioctl table ------------------ */
/* The ioctl numbers exactly as vmwgfx_drv.c:60-160 builds them (the module's
 * vmw_generic_ioctl compares the whole number, direction and size included). */
#define VMW_IOCTL_GET_PARAM DRM_IOWR(DRM_COMMAND_BASE + DRM_VMW_GET_PARAM, struct drm_vmw_getparam_arg)
#define VMW_IOCTL_ALLOC_DMABUF DRM_IOWR(DRM_COMMAND_BASE + DRM_VMW_ALLOC_DMABUF, union drm_vmw_alloc_dmabuf_arg)
#define VMW_IOCTL_CREATE_CONTEXT DRM_IOR(DRM_COMMAND_BASE + DRM_VMW_CREATE_CONTEXT, struct drm_vmw_context_arg)
#define VMW_IOCTL_UNREF_CONTEXT DRM_IOW(DRM_COMMAND_BASE + DRM_VMW_UNREF_CONTEXT, struct drm_vmw_context_arg)
#define VMW_IOCTL_CREATE_SURFACE DRM_IOWR(DRM_COMMAND_BASE + DRM_VMW_CREATE_SURFACE, union drm_vmw_surface_create_arg)
#define VMW_IOCTL_UNREF_SURFACE DRM_IOW(DRM_COMMAND_BASE + DRM_VMW_UNREF_SURFACE, struct drm_vmw_surface_arg)
#define VMW_IOCTL_EXECBUF DRM_IOW(DRM_COMMAND_BASE + DRM_VMW_EXECBUF, struct drm_vmw_execbuf_arg)
#define VMW_IOCTL_GET_3D_CAP DRM_IOW(DRM_COMMAND_BASE + DRM_VMW_GET_3D_CAP, struct drm_vmw_get_3d_cap_arg)
#define VMW_IOCTL_FENCE_WAIT DRM_IOWR(DRM_COMMAND_BASE + DRM_VMW_FENCE_WAIT, struct drm_vmw_fence_wait_arg)
#define VMW_IOCTL_FENCE_UNREF DRM_IOW(DRM_COMMAND_BASE + DRM_VMW_FENCE_UNREF, struct drm_vmw_fence_arg)
#define VMW_IOCTL_GB_SURFACE_CREATE DRM_IOWR(DRM_COMMAND_BASE + DRM_VMW_GB_SURFACE_CREATE, union drm_vmw_gb_surface_create_arg)
#define VMW_IOCTL_MSG DRM_IOWR(DRM_COMMAND_BASE + DRM_VMW_MSG, struct drm_vmw_msg_arg)

/* The client's memory: the test process's own; addresses below 64 KiB fault. */
static int t_user_read(void *ctx, void *dst, linuxdrm_u64 a, uint32_t n)
{
    (void)ctx;
    if (a < 65536) return -EFAULT;
    memcpy(dst, (const void *)(uintptr_t)a, n);
    return 0;
}
static int t_user_write(void *ctx, linuxdrm_u64 a, const void *src, uint32_t n)
{
    (void)ctx;
    if (a < 65536) return -EFAULT;
    memcpy((void *)(uintptr_t)a, src, n);
    return 0;
}
static const struct linuxdrm_user USER = {NULL, t_user_read, t_user_write};

/* One ioctl as the CiukiOS transport makes it (core/render3d_transport.c
 * direct_control): the argument copied into a kernel buffer, the bytes
 * upstream drm_ioctl copied back (linuxdrm_ioctl_out) written back after. */
static int vioctl(struct linuxdrm_file *f, uint32_t cmd, void *arg)
{
    uint32_t n = _IOC_SIZE(cmd);
    uint8_t k[256];
    CHECK(n <= sizeof(k));
    if (n) memcpy(k, arg, n);
    int r = linuxdrm_ioctl(f, cmd, n ? k : NULL, n, (linuxdrm_u64)(uintptr_t)arg, &USER);
    uint32_t out = port ? linuxdrm_ioctl_out(vmw_port_device(port), cmd, n) : 0;
    if (out) memcpy(arg, k, out);
    return r;
}
static uint64_t getparam(struct linuxdrm_file *f, uint32_t param)
{
    struct drm_vmw_getparam_arg a = {.param = param};
    CHECK_EQ(vioctl(f, VMW_IOCTL_GET_PARAM, &a), 0);
    return a.value;
}
static unsigned count_cmd(unsigned from, uint32_t id)
{
    unsigned n = 0;
    for (unsigned i = from; i + 1 < M.nlog; i += 2) if (M.log[i] == id) n++;
    return n;
}
static uint32_t first_arg(unsigned from, uint32_t id)
{
    for (unsigned i = from; i + 1 < M.nlog; i += 2) if (M.log[i] == id) return M.log[i + 1];
    fprintf(stderr, "command %u not in the device log\n", id);
    exit(1);
}
static void settle(void)
{
    for (unsigned i = 0; i < 64; i++) { CHECK_EQ(vmw_port_poll(port), 0); model_step_locked(&M); }
    CHECK_EQ(vmw_port_idle(port, 2000), 0);
}
static uint32_t alloc_bo(struct linuxdrm_file *f, uint32_t bytes, uint64_t *map_handle)
{
    union drm_vmw_alloc_dmabuf_arg bo = {.req = {.size = bytes}};
    CHECK_EQ(vioctl(f, VMW_IOCTL_ALLOC_DMABUF, &bo), 0);
    CHECK(bo.rep.handle != 0);
    *map_handle = bo.rep.map_handle;
    return bo.rep.handle;
}
static void gem_close(struct linuxdrm_file *f, uint32_t handle)
{
    struct drm_gem_close c = {.handle = handle};
    CHECK_EQ(vioctl(f, DRM_IOCTL_GEM_CLOSE, &c), 0);
}
static int execbuf(struct linuxdrm_file *f, const uint32_t *cmds, uint32_t bytes, struct drm_vmw_fence_rep *rep)
{
    struct drm_vmw_execbuf_arg eb = {
        .commands = (uintptr_t)cmds, .command_size = bytes, .fence_rep = (uintptr_t)rep,
        .version = DRM_VMW_EXECBUF_VERSION, .context_handle = SVGA3D_INVALID_ID, .imported_fence_fd = -1,
    };
    if (rep) { memset(rep, 0, sizeof(*rep)); rep->error = -EFAULT; }
    return vioctl(f, VMW_IOCTL_EXECBUF, &eb);
}
static void fence_wait_unref(struct linuxdrm_file *f, uint32_t handle)
{
    struct drm_vmw_fence_wait_arg w = {.handle = handle, .timeout_us = 2000000, .flags = DRM_VMW_FENCE_FLAG_EXEC};
    CHECK_EQ(vioctl(f, VMW_IOCTL_FENCE_WAIT, &w), 0);
    struct drm_vmw_fence_arg u = {.handle = handle};
    CHECK_EQ(vioctl(f, VMW_IOCTL_FENCE_UNREF, &u), 0);
}

/* VirtualBox VGPU10: guest-backed objects. Object tables and the command-
 * buffer pool live in MOBs; a client allocates, maps and fills a buffer
 * object, creates a context and a surface, renders through EXECBUF (the
 * upstream verifier translates its handles, the module defines and binds
 * the resources and their backing MOBs on the device), waits for the fence
 * and releases everything. */
static void scenario_gb_client(void)
{
    create_ok(PROFILE_VBOX_VGPU10);
    M.cb_sync = false;
    CHECK_EQ(vmw_port_idle(port, 2000), 0);
    struct hstats s;
    stats(&s);
    CHECK(s.has_mob && s.has_gmr && s.scanout_reserved);
    CHECK_EQ(s.display_unit, 3);               /* vmw_du_screen_target */
    CHECK(vmw_port_supports_3d(port));
    for (unsigned t = 0; t < SVGA_OTABLE_DX_MAX; t++) CHECK(M.otable[t].set);   /* vmw_otables_setup */
    /* VMW_PPN_SIZE is sizeof(unsigned long) (vmwgfx_mob.c): 32-bit page tables
     * on ILP32 (the i686 kernel, the --m32 host build), 64-bit ones on LP64. */
    uint32_t pt_wide = (1u << SVGA3D_MOBFMT_PT64_0) | (1u << SVGA3D_MOBFMT_PT64_1) | (1u << SVGA3D_MOBFMT_PT64_2);
    uint32_t pt_narrow = (1u << SVGA3D_MOBFMT_PT_0) | (1u << SVGA3D_MOBFMT_PT_1) | (1u << SVGA3D_MOBFMT_PT_2);
    if (sizeof(long) == 4) { CHECK(M.pt_formats & pt_narrow); CHECK(!(M.pt_formats & pt_wide)); }
    else { CHECK(M.pt_formats & pt_wide); CHECK(!(M.pt_formats & pt_narrow)); }
    CHECK(s.cmdbuf);                           /* DMA pool first; a MOB only if DMA fails (vmw_cmdbuf_set_pool_size) */
    unsigned boot_mobs = M.mob_live;

    struct linuxdrm_file *f = NULL, *g = NULL;
    CHECK_EQ(port_open(port, 100, 1, &f), 0);
    CHECK_EQ(getparam(f, DRM_VMW_PARAM_3D), 1);
    CHECK_EQ(getparam(f, DRM_VMW_PARAM_HW_CAPS), M.caps);
    CHECK_EQ(getparam(f, DRM_VMW_PARAM_DX), 1);
    CHECK_EQ(getparam(f, DRM_VMW_PARAM_SCREEN_TARGET), 1);
    /* A client that has not asked for MOB memory gets the legacy-compatible
     * caps record (vmwgfx_devcaps.c:109-123: header, pairs, one word); the
     * MAX_MOB_MEMORY query makes the file gb_aware (vmwgfx_ioctl.c:88-89). */
    CHECK_EQ(getparam(f, DRM_VMW_PARAM_3D_CAPS_SIZE), 8 + SVGA3D_DEVCAP_MAX * 8 + 4);
    CHECK_EQ(getparam(f, DRM_VMW_PARAM_MAX_MOB_MEMORY), (uint64_t)M.regs[SVGA_REG_GBOBJECT_MEM_SIZE_KB] * 1024);
    CHECK_EQ(getparam(f, DRM_VMW_PARAM_3D_CAPS_SIZE), SVGA3D_DEVCAP_MAX * 4);
    static uint32_t caps[SVGA3D_DEVCAP_MAX];
    struct drm_vmw_get_3d_cap_arg c3 = {.buffer = (uintptr_t)caps, .max_size = sizeof(caps)};
    CHECK_EQ(vioctl(f, VMW_IOCTL_GET_3D_CAP, &c3), 0);
    CHECK(!memcmp(caps, M.devcaps, sizeof(caps)));

    uint64_t map = 0;
    linuxdrm_u64 bus[8];
    uint32_t np = 0;
    bool iomem = true;
    uint32_t bo = alloc_bo(f, 3 * 4096, &map);
    CHECK_EQ(vmw_port_map(f, map, bus, 8, &np, &iomem), 0);
    CHECK_EQ(np, 3);
    CHECK(!iomem);                             /* vmw_sys_placement on guest-backed hosts */
    for (unsigned i = 0; i < 3; i++) {
        uint8_t *pg = model_dma_ptr(&M, bus[i], 4096);
        CHECK(pg);
        CHECK_EQ(pg[0], 0);                    /* zeroed pages */
        memset(pg, 0x40 + (int)i, 4096);
    }
    CHECK_EQ(port_open(port, 101, 1, &g), 0);
    CHECK_EQ(vmw_port_map(g, map, bus, 8, &np, &iomem), -EACCES);   /* no handle in that file */
    CHECK_EQ(port_close(g), 0);

    unsigned mark = M.nlog;
    struct drm_vmw_context_arg ctx = {0};
    CHECK_EQ(vioctl(f, VMW_IOCTL_CREATE_CONTEXT, &ctx), 0);
    union drm_vmw_gb_surface_create_arg srf = {.req = {
        .format = SVGA3D_A8R8G8B8, .mip_levels = 1, .buffer_handle = SVGA3D_INVALID_ID,
        .base_size = {64, 64, 1, 0}}};
    CHECK_EQ(vioctl(f, VMW_IOCTL_GB_SURFACE_CREATE, &srf), 0);
    uint32_t cmds[] = {
        SVGA_3D_CMD_SETRENDERTARGET, 20, (uint32_t)ctx.cid, SVGA3D_RT_COLOR0, srf.rep.handle, 0, 0,
        /* SVGA3dCmdClear (cid, clearFlag, color, depth, stencil) + one SVGA3dRect */
        SVGA_3D_CMD_CLEAR, 36, (uint32_t)ctx.cid, SVGA3D_CLEAR_COLOR, 0xff00ff00u, 0x3f800000u, 0, 0, 0, 64, 64,
    };
    struct drm_vmw_fence_rep rep;
    CHECK_EQ(execbuf(f, cmds, sizeof(cmds), &rep), 0);
    CHECK_EQ(rep.error, 0);
    CHECK(rep.handle != 0);
    fence_wait_unref(f, rep.handle);
    CHECK_EQ(count_cmd(mark, SVGA_3D_CMD_DEFINE_GB_CONTEXT), 1);
    CHECK_EQ(count_cmd(mark, SVGA_3D_CMD_BIND_GB_CONTEXT), 1);
    CHECK_EQ(count_cmd(mark, SVGA_3D_CMD_DEFINE_GB_SURFACE) + count_cmd(mark, SVGA_3D_CMD_DEFINE_GB_SURFACE_V2) +
             count_cmd(mark, SVGA_3D_CMD_DEFINE_GB_SURFACE_V4), 1);
    CHECK(count_cmd(mark, SVGA_3D_CMD_BIND_GB_SURFACE) >= 1);
    CHECK_EQ(count_cmd(mark, SVGA_3D_CMD_SETRENDERTARGET), 1);
    CHECK_EQ(count_cmd(mark, SVGA_3D_CMD_CLEAR), 1);
    /* The verifier replaced the client's handle by the id the module defined. */
    CHECK_EQ(first_arg(mark, SVGA_3D_CMD_SETRENDERTARGET), first_arg(mark, SVGA_3D_CMD_DEFINE_GB_CONTEXT));
    CHECK_EQ(first_arg(mark, SVGA_3D_CMD_CLEAR), first_arg(mark, SVGA_3D_CMD_DEFINE_GB_CONTEXT));
    CHECK(M.mob_live >= boot_mobs + 2);        /* context and surface backups bound as MOBs */
    unsigned mobs_used = M.mob_live;

    struct drm_vmw_surface_arg us = {.sid = (int32_t)srf.rep.handle};
    CHECK_EQ(vioctl(f, VMW_IOCTL_UNREF_SURFACE, &us), 0);
    CHECK_EQ(vioctl(f, VMW_IOCTL_UNREF_CONTEXT, &ctx), 0);
    gem_close(f, bo);
    CHECK_EQ(port_close(f), 0);
    settle();
    CHECK_EQ(count_cmd(mark, SVGA_3D_CMD_DESTROY_GB_CONTEXT), 1);
    CHECK_EQ(count_cmd(mark, SVGA_3D_CMD_DESTROY_GB_SURFACE), 1);
    stats(&s);
    CHECK_EQ(s.files_open, 0);
    common_healthy();
    unsigned checked = M.pages_checked, defines = M.mob_defines;
    destroy_ok();
    CHECK_EQ(M.mob_live, 0);                   /* every MOB destroyed on the device */
    for (unsigned t = 0; t < SVGA_OTABLE_DX_MAX; t++) CHECK(!M.otable[t].set);   /* SET_OTABLE_BASE, size 0 */
    CHECK_EQ(M.otable_clears, SVGA_OTABLE_DX_MAX);
    printf("PASS gb-client (%u-bit page tables): VGPU10 load with %u object tables on validated page tables, screen-target unit, "
           "SM type %u; client BO mapped (3 pages), context+surface defined and bound to MOBs (%u live at peak, "
           "%u MOB defines), SETRENDERTARGET/CLEAR with device ids, fence waited, all destroyed on release; "
           "%u guest pages checked by the device model, %u ioctls\n",
           (unsigned)(sizeof(long) * 8), (unsigned)SVGA_OTABLE_DX_MAX, s.sm_type, mobs_used, defines, checked,
           (unsigned)s.ioctls);
}

/* VirtualBox legacy (no guest-backed objects) with 4 MiB of VRAM, 3 MiB of
 * which is the owner's scanout: one buffer object fits in VRAM (the client
 * mapping is the aperture range, reported as iomem), the next does not and
 * stays in system memory; SURFACE_DMA from each reaches the device through
 * the framebuffer GMR and through a GMR2 the module defines and remaps. */
static void scenario_legacy_client(void)
{
    model_init(&M, PROFILE_VBOX_LEGACY);
    M.vram_bytes = 4u << 20;
    M.regs[SVGA_REG_VRAM_SIZE] = M.regs[SVGA_REG_FB_SIZE] = M.vram_bytes;
    M.regs[SVGA_REG_MEMORY_SIZE] = M.vram_bytes + (256u << 20);
    M.cb_sync = false;
    create_ready();
    struct hstats s;
    stats(&s);
    CHECK(s.has_gmr && !s.has_mob && s.scanout_reserved);
    CHECK_EQ(s.display_unit, 2);
    CHECK(vmw_port_supports_3d(port));
    struct linuxdrm_file *f = NULL;
    CHECK_EQ(port_open(port, 200, 1, &f), 0);
    CHECK_EQ(getparam(f, DRM_VMW_PARAM_3D), 1);
    CHECK_EQ(getparam(f, DRM_VMW_PARAM_DX), 0);
    CHECK_EQ(getparam(f, DRM_VMW_PARAM_FIFO_HW_VERSION), M.hwversion);

    unsigned mark = M.nlog;
    struct drm_vmw_context_arg ctx = {0};
    CHECK_EQ(vioctl(f, VMW_IOCTL_CREATE_CONTEXT, &ctx), 0);
    CHECK_EQ(vmw_port_idle(port, 2000), 0);
    CHECK_EQ(count_cmd(mark, SVGA_3D_CMD_CONTEXT_DEFINE), 1);  /* legacy: defined at creation (vmw_context_init) */
    static struct drm_vmw_size size = {64, 64, 1, 0};
    union drm_vmw_surface_create_arg srf = {.req = {
        .format = SVGA3D_A8R8G8B8, .mip_levels = {1}, .size_addr = (uintptr_t)&size}};
    CHECK_EQ(vioctl(f, VMW_IOCTL_CREATE_SURFACE, &srf), 0);

    uint64_t map1 = 0, map2 = 0;
    static linuxdrm_u64 bus[256];
    uint32_t np = 0;
    bool iomem = true;
    /* A new BO starts in system pages: ttm_bo_validate finds the initial
     * system resource compatible with vmw_vram_sys_placement's busy
     * placement (ttm_resource_compat, TTM 6.1), so nothing moves yet. */
    uint32_t bo1 = alloc_bo(f, 512u << 10, &map1);
    CHECK_EQ(vmw_port_map(f, map1, bus, 256, &np, &iomem), 0);
    CHECK(!iomem);
    CHECK_EQ(np, 128);
    for (unsigned i = 0; i < np; i++) memset(model_dma_ptr(&M, bus[i], 4096), 0x5a, 4096);
    uint32_t bo2 = alloc_bo(f, 768u << 10, &map2);
    CHECK_EQ(vmw_port_map(f, map2, bus, 256, &np, &iomem), 0);
    CHECK(!iomem);
    CHECK_EQ(np, 192);
    for (unsigned i = 0; i < np; i++) CHECK(model_dma_ptr(&M, bus[i], 4096));

    uint32_t dma[2][2 + 7 + 9 + 3];
    for (unsigned k = 0; k < 2; k++) {
        uint32_t *c = dma[k];
        c[0] = SVGA_3D_CMD_SURFACE_DMA; c[1] = (7 + 9 + 3) * 4;
        c[2] = k ? bo2 : bo1; c[3] = 0; c[4] = 256;               /* guest: BO handle, offset, pitch */
        c[5] = (uint32_t)srf.rep.sid; c[6] = 0; c[7] = 0;            /* host image */
        c[8] = SVGA3D_WRITE_HOST_VRAM;
        uint32_t box[9] = {0, 0, 0, 64, 64, 1, 0, 0, 0};
        memcpy(c + 9, box, sizeof(box));
        c[18] = 12; c[19] = k ? (768u << 10) : (512u << 10); c[20] = 0;   /* SVGA3dCmdSurfaceDMASuffix */
    }
    struct drm_vmw_fence_rep rep;
    unsigned before_revoke = revocations;
    CHECK_EQ(execbuf(f, &dma[0][0], sizeof(dma), &rep), 0);
    CHECK_EQ(rep.error, 0);
    fence_wait_unref(f, rep.handle);
    CHECK_EQ(count_cmd(mark, SVGA_3D_CMD_SURFACE_DEFINE), 1);
    CHECK_EQ(count_cmd(mark, SVGA_3D_CMD_SURFACE_DMA), 2);
    CHECK_EQ(first_arg(mark, SVGA_3D_CMD_SURFACE_DMA), SVGA_GMR_FRAMEBUFFER);
    CHECK(M.dma_to_vram >= 1 && M.dma_to_gmr >= 1);
    CHECK(M.gmr_defines >= 1 && M.gmr_remaps >= 1);
    if (sizeof(long) == 4) CHECK(M.remaps_ppn32 && !M.remaps_ppn64);   /* SVGA_REMAP_GMR2_PPN32 on ILP32 */
    else CHECK(M.remaps_ppn64 && !M.remaps_ppn32);
    /* Validation for SURFACE_DMA (vmw_vram_gmr_placement) moved BO1 into the
     * free MiB of VRAM (its bytes copied there) and bound BO2 as a GMR; each
     * move revoked the client mapping (ttm_bo_unmap_virtual). */
    CHECK(revocations >= before_revoke + 2);
    CHECK_EQ(vmw_port_map(f, map1, bus, 256, &np, &iomem), 0);
    CHECK(iomem);
    CHECK(bus[0] >= 0xe0000000u + (3u << 20) && bus[0] + (np * 4096ull) <= 0xe0000000u + M.vram_bytes);
    CHECK_EQ(M.vram[bus[0] - 0xe0000000u + 4095], 0x5a);   /* ttm_bo_move_memcpy carried the data */
    CHECK_EQ(vmw_port_map(f, map2, bus, 256, &np, &iomem), 0);
    CHECK(!iomem);                             /* GMR-bound: still the BO's own system pages */
    uint32_t gmrs = M.gmr_defines;

    struct drm_vmw_surface_arg us = {.sid = srf.rep.sid};
    CHECK_EQ(vioctl(f, VMW_IOCTL_UNREF_SURFACE, &us), 0);
    CHECK_EQ(vioctl(f, VMW_IOCTL_UNREF_CONTEXT, &ctx), 0);
    gem_close(f, bo1);
    gem_close(f, bo2);
    CHECK_EQ(port_close(f), 0);
    settle();
    CHECK_EQ(count_cmd(mark, SVGA_3D_CMD_SURFACE_DESTROY), 1);
    CHECK_EQ(count_cmd(mark, SVGA_3D_CMD_CONTEXT_DESTROY), 1);
    unsigned live_gmrs = 0;
    for (unsigned i = 0; i < MODEL_GMRS; i++) live_gmrs += M.gmr[i].live;
    CHECK_EQ(live_gmrs, 0);                    /* vmw_gmr_unbind: DEFINE_GMR2 with 0 pages */
    common_healthy();
    unsigned checked = M.pages_checked;
    destroy_ok();
    printf("PASS legacy-client: screen-object unit, scanout pinned at VRAM 0; two BOs created in system pages and "
           "client-mapped; SURFACE_DMA validation moved one into VRAM (data copied, remapped as aperture/iomem) and "
           "bound the other as a GMR2 (%u defines, %u remaps, %u guest pages checked), mappings revoked on each move, "
           "context/surface/GMRs destroyed on release\n",
           gmrs, M.gmr_remaps, checked);
}

/* The upstream command verifier and the DRM core: what a client cannot do
 * reaches neither the device nor another client. */
static void scenario_verifier(void)
{
    create_ok(PROFILE_VBOX_VGPU10);
    M.cb_sync = false;
    struct linuxdrm_file *f = NULL;
    CHECK_EQ(port_open(port, 300, 1, &f), 0);
    struct drm_vmw_context_arg ctx = {0};
    CHECK_EQ(vioctl(f, VMW_IOCTL_CREATE_CONTEXT, &ctx), 0);
    settle();
    unsigned mark = M.nlog;
    struct drm_vmw_fence_rep rep;
    unsigned refused = 0;
    /* 1. a surface handle the client does not hold */
    uint32_t bad_sid[] = {SVGA_3D_CMD_SETRENDERTARGET, 20, (uint32_t)ctx.cid, SVGA3D_RT_COLOR0, 0x7777, 0, 0};
    CHECK(execbuf(f, bad_sid, sizeof(bad_sid), &rep) < 0); refused++;
    /* 2. a context handle the client does not hold */
    uint32_t bad_cid[] = {SVGA_3D_CMD_CLEAR, 36, 0x6666, SVGA3D_CLEAR_COLOR, 0, 0, 0, 0, 0, 1, 1};
    CHECK(execbuf(f, bad_cid, sizeof(bad_cid), &rep) < 0); refused++;
    /* 3. a header claiming more bytes than the stream holds */
    uint32_t overrun[] = {SVGA_3D_CMD_CLEAR, 4096, (uint32_t)ctx.cid, SVGA3D_CLEAR_COLOR};
    CHECK(execbuf(f, overrun, sizeof(overrun), &rep) < 0); refused++;
    /* 4. a 2D command a client may not send (vmw_cmd_check_not_3d) */
    uint32_t not3d[] = {SVGA_CMD_RECT_COPY, 0, 0, 1, 1, 8, 8};
    CHECK(execbuf(f, not3d, sizeof(not3d), &rep) < 0); refused++;
    /* 5. a command stream at an address the client cannot read */
    struct drm_vmw_execbuf_arg eb = {.commands = 4096, .command_size = 64, .version = DRM_VMW_EXECBUF_VERSION,
                                     .context_handle = SVGA3D_INVALID_ID, .imported_fence_fd = -1};
    CHECK_EQ(vioctl(f, VMW_IOCTL_EXECBUF, &eb), -EFAULT); refused++;
    /* 6. an ioctl number whose size does not match the module's table */
    struct drm_vmw_context_arg wide[2] = {{0}};
    CHECK_EQ(linuxdrm_ioctl(f, DRM_IOWR(DRM_COMMAND_BASE + DRM_VMW_CREATE_CONTEXT, struct drm_vmw_context_arg[2]),
                            wide, sizeof(wide), (uintptr_t)wide, &USER), -EINVAL); refused++;
    /* 7. the hypervisor backdoor (decision S11.5) and PRIME export */
    struct drm_vmw_msg_arg msg = {.send = (uintptr_t)"log hello", .send_only = 1};
    CHECK_EQ(vioctl(f, VMW_IOCTL_MSG, &msg), -EINVAL); refused++;
    struct drm_prime_handle ph = {.handle = 1};
    CHECK_EQ(vioctl(f, DRM_IOCTL_PRIME_HANDLE_TO_FD, &ph), -EOPNOTSUPP); refused++;
    /* 8. a render client is not the master: DRM_MASTER ioctls refused */
    struct drm_vmw_update_layout_arg layout = {0};
    CHECK_EQ(vioctl(f, DRM_IOW(DRM_COMMAND_BASE + DRM_VMW_UPDATE_LAYOUT, struct drm_vmw_update_layout_arg), &layout),
             -EACCES); refused++;
    /* Round 3 (linuxdrm_open's render flag): the first primary client
     * becomes the master (drm_master_open) and passes the DRM_MASTER check
     * (the handler is a KMS one, not compiled: pending.c answers); a
     * second primary client holds the master but is not it. */
    struct linuxdrm_file *p1 = NULL, *p2 = NULL;
    CHECK_EQ(port_open(port, 301, 0, &p1), 0);
    CHECK_EQ(port_open(port, 302, 0, &p2), 0);
    CHECK_EQ(vioctl(p1, DRM_IOW(DRM_COMMAND_BASE + DRM_VMW_UPDATE_LAYOUT, struct drm_vmw_update_layout_arg), &layout),
             -ENOSYS);
    CHECK_EQ(vioctl(p2, DRM_IOW(DRM_COMMAND_BASE + DRM_VMW_UPDATE_LAYOUT, struct drm_vmw_update_layout_arg), &layout),
             -EACCES); refused++;
    CHECK_EQ(port_close(p2), 0);
    CHECK_EQ(port_close(p1), 0);
    CHECK_EQ(M.nlog, mark);                    /* nothing reached the device */
    /* The core table answers through upstream drm_version. */
    char name[16] = {0};
    struct drm_version v = {.name_len = sizeof(name) - 1, .name = name};
    CHECK_EQ(vioctl(f, DRM_IOCTL_VERSION, &v), 0);
    CHECK(!strcmp(name, "vmwgfx"));
    CHECK_EQ(v.version_major, 2);
    CHECK_EQ(vioctl(f, VMW_IOCTL_UNREF_CONTEXT, &ctx), 0);
    CHECK_EQ(port_close(f), 0);
    struct hstats s;
    stats(&s);
    CHECK(!s.lost);
    CHECK_EQ(M.bad_access, 0);
    CHECK_EQ(M.fifo_errors, 0);
    destroy_ok();
    printf("PASS verifier: %u malformed or unauthorised requests refused (bad surface/context handles, overrun, "
           "illegal 2D command, unreadable stream, wrong ioctl size, backdoor, PRIME, master-only), none reached "
           "the device; DRM_IOCTL_VERSION answers vmwgfx %u.%u.%u\n",
           refused, v.version_major, v.version_minor, v.version_patchlevel);
}

/* A client that exits without releasing anything: the file release
 * (drm_release -> vmw_postclose, GEM handles, TTM base objects) destroys
 * its resources on the device, and the port unloads with nothing left. */
static void scenario_client_exit(void)
{
    create_ok(PROFILE_VBOX_VGPU10);
    M.cb_sync = false;
    struct linuxdrm_file *f = NULL;
    CHECK_EQ(port_open(port, 400, 1, &f), 0);
    CHECK_EQ(vmw_port_destroy(port), -EBUSY);  /* a file is open */
    unsigned mark = M.nlog;
    struct drm_vmw_context_arg ctx = {0};
    CHECK_EQ(vioctl(f, VMW_IOCTL_CREATE_CONTEXT, &ctx), 0);
    union drm_vmw_gb_surface_create_arg srf = {.req = {
        .format = SVGA3D_X8R8G8B8, .mip_levels = 1, .buffer_handle = SVGA3D_INVALID_ID, .base_size = {128, 32, 1, 0}}};
    CHECK_EQ(vioctl(f, VMW_IOCTL_GB_SURFACE_CREATE, &srf), 0);
    uint64_t map;
    (void)alloc_bo(f, 5 * 4096, &map);
    uint32_t cmds[] = {SVGA_3D_CMD_SETRENDERTARGET, 20, (uint32_t)ctx.cid, SVGA3D_RT_COLOR0, srf.rep.handle, 0, 0};
    struct drm_vmw_fence_rep rep;
    CHECK_EQ(execbuf(f, cmds, sizeof(cmds), &rep), 0);   /* fence object left unreferenced by the client */
    CHECK_EQ(port_close(f), 0);
    settle();
    CHECK_EQ(count_cmd(mark, SVGA_3D_CMD_DESTROY_GB_CONTEXT), 1);
    CHECK_EQ(count_cmd(mark, SVGA_3D_CMD_DESTROY_GB_SURFACE), 1);
    common_healthy();
    destroy_ok();
    CHECK_EQ(M.mob_live, 0);
    printf("PASS client-exit: open file blocks unload (-EBUSY); a client exiting with a context, a surface, a BO "
           "and a fence held has all of them destroyed by the file release, then the port unloads clean\n");
}

/* Round 3: the module side of CG_DRM_IOCTL_PRESENT (vmw_port_present,
 * decision S11.2). VirtualBox legacy (screen objects, GMR2), 4 MiB VRAM of
 * which the owner's 1024x768x32 scanout takes 3 MiB: a small buffer object
 * lands in the free VRAM (GMRFB = the framebuffer), a large one in a GMR;
 * each is shown at an owner-given position of screen 0 by DEFINE_GMRFB +
 * BLIT_GMRFB_TO_SCREEN, and the model's screen bytes equal the client's.
 * Refusals: a pixel size other than the mode's, a rectangle outside the
 * screen or the object, a handle the file does not hold; a host without
 * screen objects answers -EOPNOTSUPP and sends nothing. */
static void fill_bo(struct linuxdrm_file *f, uint64_t map, uint32_t pages, uint8_t seed)
{
    linuxdrm_u64 bus[512];
    uint32_t np = 0;
    bool iomem = true;
    CHECK(pages <= 512);
    CHECK_EQ(vmw_port_map(f, map, bus, 512, &np, &iomem), 0);
    CHECK_EQ(np, pages);
    CHECK(!iomem);                             /* new objects start in system pages (TTM 6.1) */
    for (uint32_t i = 0; i < np; i++) {
        uint8_t *pg = model_dma_ptr(&M, bus[i], 4096);
        CHECK(pg);
        for (uint32_t b = 0; b < 4096; b++) pg[b] = (uint8_t)(seed + i * 13u + b * 5u + (b >> 8));
    }
}
static uint8_t bo_byte(uint32_t i, uint8_t seed) { uint32_t pg = i / 4096, b = i % 4096; return (uint8_t)(seed + pg * 13u + b * 5u + (b >> 8)); }
static unsigned screen_mismatches(int32_t x0, int32_t y0, uint32_t w, uint32_t h, uint32_t pitch, uint8_t seed)
{
    unsigned bad = 0;
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w * 4; x++)
            if (M.vram[(uint64_t)(y0 + (int32_t)y) * 4096u + (uint64_t)x0 * 4u + x] != bo_byte(y * pitch + x, seed)) bad++;
    return bad;
}
static void scenario_present(void)
{
    model_init(&M, PROFILE_VBOX_LEGACY);
    M.vram_bytes = 4u << 20;
    M.regs[SVGA_REG_VRAM_SIZE] = M.regs[SVGA_REG_FB_SIZE] = M.vram_bytes;
    M.regs[SVGA_REG_MEMORY_SIZE] = M.vram_bytes + (256u << 20);
    M.cb_sync = false;
    create_ready();
    struct linuxdrm_file *f = NULL, *g = NULL;
    CHECK_EQ(port_open(port, 500, 1, &f), 0);
    CHECK_EQ(port_open(port, 501, 1, &g), 0);

    /* A: 64x48, pitch 256, fits the free VRAM. */
    uint64_t map_a, map_b;
    uint32_t a = alloc_bo(f, 3 * 4096, &map_a);
    fill_bo(f, map_a, 3, 0x11);
    unsigned mark = M.nlog;
    struct vmw_port_present pa = {.handle = a, .offset = 0, .pitch = 256, .width = 64, .height = 48, .cpp = 4,
                                  .dst_x = 100, .dst_y = 50};
    CHECK_EQ(vmw_port_present(f, &pa), 0);
    CHECK_EQ(count_cmd(mark, SVGA_CMD_DEFINE_GMRFB), 1);
    CHECK_EQ(count_cmd(mark, SVGA_CMD_BLIT_GMRFB_TO_SCREEN), 1);
    CHECK_EQ(first_arg(mark, SVGA_CMD_DEFINE_GMRFB), SVGA_GMR_FRAMEBUFFER);   /* validated into VRAM */
    CHECK_EQ(first_arg(mark, SVGA_CMD_BLIT_GMRFB_TO_SCREEN), 0);              /* screen 0 */
    CHECK_EQ(M.blits, 1);
    CHECK_EQ(M.blit_rejects, 0);
    CHECK_EQ(screen_mismatches(100, 50, 64, 48, 256, 0x11), 0);
    CHECK_EQ(M.vram[50u * 4096u + 99u * 4u], 0);                              /* nothing left of the rectangle */

    /* B: 640x480, pitch 2560 (300 pages): more than the free VRAM -> a GMR. */
    uint32_t b = alloc_bo(f, 300 * 4096, &map_b);
    fill_bo(f, map_b, 300, 0x77);
    mark = M.nlog;
    unsigned gmrs = M.gmr_defines;
    struct vmw_port_present pb = {.handle = b, .offset = 0, .pitch = 2560, .width = 640, .height = 480, .cpp = 4,
                                  .dst_x = 0, .dst_y = 0};
    CHECK_EQ(vmw_port_present(f, &pb), 0);
    uint32_t gmr = first_arg(mark, SVGA_CMD_DEFINE_GMRFB);
    CHECK(gmr != SVGA_GMR_FRAMEBUFFER && gmr < MODEL_GMRS && M.gmr[gmr].live);
    CHECK(M.gmr_defines > gmrs);
    CHECK_EQ(M.blits, 2);
    CHECK_EQ(screen_mismatches(0, 0, 640, 480, 2560, 0x77), 0);
    /* A sub-rectangle from an offset inside the object. */
    struct vmw_port_present pc = pb;
    pc.offset = 2560u * 100u + 4u * 200u; pc.width = 128; pc.height = 64; pc.dst_x = 800; pc.dst_y = 600;
    CHECK_EQ(vmw_port_present(f, &pc), 0);
    unsigned bad = 0;
    for (uint32_t y = 0; y < 64; y++)
        for (uint32_t x = 0; x < 128 * 4; x++)
            if (M.vram[(600u + y) * 4096u + 800u * 4u + x] != bo_byte(pc.offset + y * 2560u + x, 0x77)) bad++;
    CHECK_EQ(bad, 0);

    /* fx-gpuhist round 24 (lead decision 4): a window's present
     * (vmw_port_present_rects): object B as a 640x480 client plane whose
     * window is at 100,50 on the 1024x768 screen, lower right part covered:
     * box 1 (100,50)-(420,530), box 2 (420,50)-(740,290). One DEFINE_GMRFB,
     * one BLIT per box with the box's source origin (vmw_sou_bo_clip), and
     * every screen pixel compared: the plane inside the boxes, untouched
     * (zero) everywhere else. */
    memset(M.vram, 0, 1024u * 768u * 4u);
    mark = M.nlog;
    struct vmw_port_present plane = {.handle = b, .offset = 0, .pitch = 2560, .width = 640, .height = 480, .cpp = 4};
    const struct vmw_port_rect boxes[2] = {{0, 0, 100, 50, 320, 480}, {320, 0, 420, 50, 320, 240}};
    /* fx-gpuhist round 25 (lead decision 2): the window's frame is the
     * object the adapter holds (linuxdrm_bo_hold), never the handle. */
    struct drm_gem_object *frame_b = NULL;
    CHECK_EQ(linuxdrm_bo_hold(f, 0x7777, &frame_b), -ENOENT);
    CHECK_EQ(linuxdrm_bo_hold(f, b, &frame_b), 0);
    CHECK(frame_b && linuxdrm_bo_size(frame_b) == 300u * 4096u);
    unsigned blits0 = M.blits;
    CHECK_EQ(vmw_port_present_rects(f, frame_b, &plane, boxes, 2), 0);
    CHECK_EQ(count_cmd(mark, SVGA_CMD_DEFINE_GMRFB), 1);
    CHECK_EQ(count_cmd(mark, SVGA_CMD_BLIT_GMRFB_TO_SCREEN), 2);
    CHECK_EQ(M.blits, blits0 + 2);
    CHECK_EQ(M.blit_rejects, 0);
    bad = 0;
    for (uint32_t y = 0; y < 768; y++)
        for (uint32_t x = 0; x < 1024; x++) {
            bool in = (x >= 100 && x < 420 && y >= 50 && y < 530) || (x >= 420 && x < 740 && y >= 50 && y < 290);
            for (uint32_t k = 0; k < 4; k++) {
                uint8_t want = in ? bo_byte((y - 50) * 2560u + (x - 100) * 4u + k, 0x77) : 0;
                if (M.vram[y * 4096u + x * 4u + k] != want) bad++;
            }
        }
    CHECK_EQ(bad, 0);
    /* Refused before anything is sent: a rectangle beyond the plane, beyond
     * the screen, empty, no rectangle at all. */
    mark = M.nlog;
    struct vmw_port_rect wrong[2] = {boxes[0], boxes[1]};
    wrong[1].src_x = 321;                                       /* 321 + 320 > 640 */
    CHECK_EQ(vmw_port_present_rects(f, frame_b, &plane, wrong, 2), -EINVAL);
    wrong[1] = boxes[1]; wrong[1].dst_x = 705;                  /* 705 + 320 > 1024 */
    CHECK_EQ(vmw_port_present_rects(f, frame_b, &plane, wrong, 2), -EINVAL);
    wrong[1] = boxes[1]; wrong[1].height = 0;
    CHECK_EQ(vmw_port_present_rects(f, frame_b, &plane, wrong, 2), -EINVAL);
    CHECK_EQ(vmw_port_present_rects(f, frame_b, &plane, boxes, 0), -EINVAL);
    CHECK_EQ(vmw_port_present_rects(f, NULL, &plane, boxes, 2), -EINVAL);   /* round 25: no held object */
    CHECK_EQ(count_cmd(mark, SVGA_CMD_DEFINE_GMRFB), 0);
    CHECK_EQ(count_cmd(mark, SVGA_CMD_BLIT_GMRFB_TO_SCREEN), 0);

    /* Refusals: nothing reaches the device. */
    mark = M.nlog;
    struct vmw_port_present r = pa;
    r.cpp = 2; r.pitch = 128;
    CHECK_EQ(vmw_port_present(f, &r), -EINVAL);                 /* the mode is 32 bpp */
    r = pa; r.dst_x = 1000;
    CHECK_EQ(vmw_port_present(f, &r), -EINVAL);                 /* 1000 + 64 > 1024 */
    r = pa; r.dst_y = -1;
    CHECK_EQ(vmw_port_present(f, &r), -EINVAL);
    r = pa; r.offset = 4096;
    CHECK_EQ(vmw_port_present(f, &r), -EINVAL);                 /* 4096 + 47*256 + 256 > 3 pages */
    r = pa; r.pitch = 200;
    CHECK_EQ(vmw_port_present(f, &r), -EINVAL);                 /* pitch below width * cpp */
    CHECK_EQ(vmw_port_present(g, &pa), -ESRCH);                 /* g holds no handle a */
    r = pa; r.handle = 0x7777;
    CHECK_EQ(vmw_port_present(f, &r), -ESRCH);
    CHECK_EQ(count_cmd(mark, SVGA_CMD_DEFINE_GMRFB), 0);
    CHECK_EQ(count_cmd(mark, SVGA_CMD_BLIT_GMRFB_TO_SCREEN), 0);
    struct hstats s;
    stats(&s);
    CHECK_EQ(s.presents, 4);                                    /* round 24: the window's present is one */
    gem_close(f, a);
    gem_close(f, b);
    /* Round 25: b's handle is closed, the held reference keeps the object:
     * the window's present still copies its pixels from the object (every
     * screen pixel compared); the put releases it. */
    memset(M.vram, 0, 1024u * 768u * 4u);
    CHECK_EQ(vmw_port_present_rects(f, frame_b, &plane, boxes, 2), 0);
    bad = 0;
    for (uint32_t y = 0; y < 768; y++)
        for (uint32_t x = 0; x < 1024; x++) {
            bool in = (x >= 100 && x < 420 && y >= 50 && y < 530) || (x >= 420 && x < 740 && y >= 50 && y < 290);
            for (uint32_t k = 0; k < 4; k++) {
                uint8_t want = in ? bo_byte((y - 50) * 2560u + (x - 100) * 4u + k, 0x77) : 0;
                if (M.vram[y * 4096u + x * 4u + k] != want) bad++;
            }
        }
    CHECK_EQ(bad, 0);
    linuxdrm_bo_put(f, frame_b);
    CHECK_EQ(port_close(g), 0);
    CHECK_EQ(port_close(f), 0);
    settle();
    common_healthy();
    destroy_ok();
    unsigned blits = M.blits;
    model_free(&M);

    /* A host without screen objects (no SVGA_CAP_SCREEN_OBJECT_2: upstream's
     * legacy display unit) answers -EOPNOTSUPP and sends nothing. */
    model_init(&M, PROFILE_VBOX_LEGACY);
    M.caps &= ~SVGA_CAP_SCREEN_OBJECT_2;
    M.regs[SVGA_REG_CAPABILITIES] = M.caps;
    M.cb_sync = false;
    create_ready();
    stats(&s);
    CHECK_EQ(s.display_unit, 1);                                /* vmw_du_legacy */
    CHECK_EQ(port_open(port, 502, 1, &f), 0);
    a = alloc_bo(f, 3 * 4096, &map_a);
    mark = M.nlog;
    CHECK_EQ(vmw_port_present(f, &(struct vmw_port_present){.handle = a, .pitch = 256, .width = 64, .height = 48,
                                                             .cpp = 4}), -EOPNOTSUPP);
    CHECK_EQ(count_cmd(mark, SVGA_CMD_DEFINE_GMRFB), 0);
    gem_close(f, a);
    CHECK_EQ(port_close(f), 0);
    settle();
    common_healthy();
    destroy_ok();
    printf("PASS present: %u BLIT_GMRFB_TO_SCREEN from a VRAM object, a GMR object and an offset sub-rectangle, "
           "screen 0 bytes equal the client's; 7 refusals send nothing; no screen objects -> -EOPNOTSUPP; round 25: "
           "the window's present from the held object, also after GEM_CLOSE of its handle\n", blits);
}

/* Round 3, decision S11.12: a client of a device that stops processing
 * (wedged host) must end with -EIO from the port, never an endless -EBUSY
 * (the Mesa winsys retries EXECBUF forever on -EBUSY/-ERESTART and aborts
 * on anything else, vmw_screen_ioctl.c:570-578). The client submits
 * EXECBUF after EXECBUF on a wedged VirtualBox legacy host until an answer
 * is not 0; the scenario records every answer and the device time. */
static void scenario_wedged_client(void)
{
    create_ok(PROFILE_VBOX_LEGACY);
    M.cb_sync = false;
    struct linuxdrm_file *f = NULL;
    CHECK_EQ(port_open(port, 600, 1, &f), 0);
    struct drm_vmw_context_arg ctx = {0};
    CHECK_EQ(vioctl(f, VMW_IOCTL_CREATE_CONTEXT, &ctx), 0);
    CHECK_EQ(vmw_port_idle(port, 2000), 0);
    M.wedged = true;
    uint64_t t0 = M.clock_ns;
    static uint32_t cmds[1024];
    unsigned words = 0;
    for (unsigned i = 0; i < 64; i++) {        /* 64 x SETRENDERSTATE-sized nops: SVGA_3D_CMD_SET_RENDER_STATE */
        cmds[words++] = SVGA_3D_CMD_SETRENDERSTATE; cmds[words++] = 12;
        cmds[words++] = (uint32_t)ctx.cid; cmds[words++] = 1u; cmds[words++] = i;
    }
    int r = 0, busy = 0;
    unsigned n = 0;
    struct drm_vmw_fence_rep rep;
    for (; n < 4096; n++) {
        r = execbuf(f, cmds, words * 4, &rep);
        if (r == -EBUSY) { busy++; if (busy > 8) break; continue; }
        if (r) break;
    }
    struct hstats s;
    stats(&s);
    printf("  wedged-client: %u EXECBUF accepted, then %d (busy answers %d), lost %d (%s), %llu ms device time\n", n, r,
           busy, s.lost, s.fault ? s.fault : "-", (unsigned long long)((M.clock_ns - t0) / 1000000));
    /* The layer's rule for a hung untimed wait (design S15, layer doc 4.5
     * and section 6): the request that found it answers -ETIMEDOUT, the
     * device is quarantined, every later entry answers -EIO, everything
     * stays allocated; never an endless -EBUSY, never a restart code. */
    CHECK_EQ(r, -ETIMEDOUT);
    CHECK(busy <= 8);
    CHECK(s.lost);
    CHECK(s.fault && strstr(s.fault, "hung wait"));
    CHECK_EQ(vioctl(f, VMW_IOCTL_CREATE_CONTEXT, &ctx), -EIO);   /* every later request: -EIO */
    CHECK_EQ(port_close(f), -EIO);             /* quarantined: the layer keeps the file and its objects */
    CHECK_EQ(vmw_port_destroy(port), -EIO);    /* lost: kept by the owner, DMA retained */
    CHECK_EQ(M.regs[SVGA_REG_IRQMASK], 0);     /* the owner's restores ran */
    reclaim_all();
    port = NULL;
    printf("PASS wedged-client: a wedged host ends the client's EXECBUF stream after %u accepted submissions with "
           "the layer's hung-wait answer -ETIMEDOUT, then -EIO; never an endless -EBUSY\n", n);
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: %s scenario\n", argv[0]); return 2; }
    verbose = getenv("VMWGFX_VERBOSE") != NULL;
    layer_init();
    const char *s = argv[1];
    if (!strcmp(s, "qemu")) scenario_refusal(PROFILE_QEMU_V11, -ENOSYS, "no_pitchlock");
    else if (!strcmp(s, "no3d")) scenario_refusal(PROFILE_NO3D, -ENODEV, "no_svga3d");
    else if (!strcmp(s, "old3d")) scenario_refusal(PROFILE_OLD3D, -ENODEV, "no_svga3d");
    else if (!strcmp(s, "vbox")) scenario_vbox(false);
    else if (!strcmp(s, "vbox-async")) scenario_vbox(true);
    else if (!strcmp(s, "cberror")) scenario_cberror();
    else if (!strcmp(s, "fifo-reserve")) scenario_fifo(PROFILE_FIFO_RESERVE);
    else if (!strcmp(s, "fifo-bounce")) scenario_fifo(PROFILE_FIFO_PLAIN);
    else if (!strcmp(s, "fifo-noirq")) scenario_fifo(PROFILE_FIFO_NOIRQ);
    else if (!strcmp(s, "gb")) scenario_gb();
    else if (!strcmp(s, "irq-attached")) scenario_attached();
    else if (!strcmp(s, "nodma")) scenario_nodma();
    else if (!strcmp(s, "loadfail")) scenario_loadfail();
    else if (!strcmp(s, "wedged")) scenario_wedged();
    else if (!strcmp(s, "bug")) scenario_bug();
    else if (!strcmp(s, "gb-client")) scenario_gb_client();
    else if (!strcmp(s, "legacy-client")) scenario_legacy_client();
    else if (!strcmp(s, "verifier")) scenario_verifier();
    else if (!strcmp(s, "client-exit")) scenario_client_exit();
    else if (!strcmp(s, "present")) scenario_present();
    else if (!strcmp(s, "wedged-client")) scenario_wedged_client();
    else { fprintf(stderr, "unknown scenario %s\n", s); return 2; }
    if (verbose) printf("  %u port log lines\n", log_lines);
    model_free(&M);
    return 0;
}
