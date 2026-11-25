/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 1: the Linux v6.1.100 vmwgfx port (src/kernel/drivers/
 * video/vmwaresvga/vmwgfx), built for the host from the unmodified upstream
 * units and the CiukiOS glue, run against the independent SVGA II model of
 * vmwgfx_svga_model.h. One scenario per invocation (argv[1]); the runner is
 * tests/host/test_vmwgfx_port.py. Every allocation the port makes goes
 * through a tracking allocator: healthy scenarios end with none live. */
#include "vmwgfx_svga_model.h"
#include "vmw_port.h"
#include <errno.h>
#include <stdarg.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); \
    if (_a != _b) { fprintf(stderr, "%s:%d: %s == %lld, expected %s == %lld\n", __FILE__, __LINE__, #a, _a, #b, _b); exit(1); } } while (0)

static struct svga_model M;
static struct vmw_port *port;
static bool attached, verbose;
static unsigned interrupts_delivered, log_lines;
static char last_log[256];

/* ---- tracking allocator -------------------------------------------------- */
struct block { struct block *next; size_t bytes; };
static struct block *blocks;
static unsigned live_blocks;
static void *t_alloc(void *ctx, size_t n)
{
    (void)ctx;
    struct block *b = malloc(sizeof(*b) + n + 16);
    if (!b) return NULL;
    b->bytes = n; b->next = blocks; blocks = b; live_blocks++;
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
/* Owner-side release of a quarantined adapter at the end of a test. */
static unsigned reclaim_all(void)
{
    unsigned n = 0;
    while (blocks) { struct block *b = blocks; blocks = b->next; free(b); n++; }
    live_blocks = 0;
    for (unsigned i = 0; i < M.ndma; i++) if (M.dma[i].live) { free(M.dma[i].virt); M.dma[i].live = false; n++; }
    return n;
}

/* ---- owner services --------------------------------------------------------- */
static uint32_t t_port_read(void *ctx, uint32_t p) { (void)ctx; return model_port_read_locked(&M, p); }
static void t_port_write(void *ctx, uint32_t p, uint32_t v) { (void)ctx; model_port_write_locked(&M, p, v); }
static uint64_t t_now(void *ctx) { (void)ctx; return M.clock_ns; }
static void t_delay(void *ctx, unsigned us) { (void)ctx; M.clock_ns += (uint64_t)us * 1000; }
static uint64_t next_bus = 0x10000000;
static void *t_dma_alloc(void *ctx, size_t bytes, uint64_t *bus)
{
    (void)ctx;
    void *v = aligned_alloc(4096, bytes);
    if (!v) return NULL;
    memset(v, 0xa5, bytes);    /* the port must zero it (dma_alloc_coherent) */
    model_lock(&M);
    if (M.ndma >= MODEL_DMA) { model_unlock(&M); free(v); return NULL; }
    *bus = next_bus;
    M.dma[M.ndma++] = (struct model_dma){next_bus, v, bytes, true};
    next_bus += (bytes + 0xfffff) & ~(uint64_t)0xfffff;
    model_unlock(&M);
    return v;
}
static void t_dma_free(void *ctx, void *v, size_t bytes, uint64_t bus)
{
    (void)ctx;
    model_lock(&M);
    for (unsigned i = 0; i < M.ndma; i++)
        if (M.dma[i].live && M.dma[i].virt == v) {
            CHECK_EQ(M.dma[i].bus, bus); CHECK_EQ(M.dma[i].bytes, bytes);
            M.dma[i].live = false; model_unlock(&M); free(v); return;
        }
    model_unlock(&M);
    fprintf(stderr, "dma_free of unknown memory\n");
    exit(1);
}
static int t_irq_attach(void *ctx, uint32_t irq) { (void)ctx; CHECK_EQ(irq, 11); return 0; }
static void t_irq_detach(void *ctx, uint32_t irq) { (void)ctx; CHECK_EQ(irq, 11); }
static void t_step(void *ctx)
{
    (void)ctx;
    model_step_locked(&M);
    /* With an attached line the interrupt arrives asynchronously. */
    if (attached && M.line && port) { interrupts_delivered++; (void)vmw_port_interrupt(port); }
}
static void t_log(void *ctx, const char *s)
{
    (void)ctx;
    log_lines++;
    snprintf(last_log, sizeof(last_log), "%s", s);
    if (verbose) printf("  [port] %s\n", s);
}

static struct vmw_port_io io(void)
{
    struct vmw_port_io o = {
        .ctx = &M, .alloc = t_alloc, .free = t_free, .port_read = t_port_read, .port_write = t_port_write,
        .now_ns = t_now, .delay_us = t_delay, .dma_alloc = t_dma_alloc, .dma_free = t_dma_free,
        .step = t_step, .log = t_log,
    };
    if (attached) { o.irq_attach = t_irq_attach; o.irq_detach = t_irq_detach; }
    return o;
}
static struct vmw_port_config config(void)
{
    return (struct vmw_port_config){
        .pci_device = 0x0405, .subsystem_vendor = 0x15ad, .subsystem_device = 0x0405,
        .io_base = M.io_base, .vram_base = 0xe0000000u, .vram_bytes = M.vram_bytes,
        .fifo_base = 0xfe000000u, .fifo_bytes = M.fifo_bytes, .fifo = M.fifo,
        .irq = 11, .ram_budget = 8u << 20, .scanout_in_vram = true,
    };
}

/* ---- helpers ------------------------------------------------------------------- */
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
    CHECK_EQ(vmw_port_destroy(port), 0);
    port = NULL;
    CHECK_EQ(live_blocks, 0);
    for (unsigned i = 0; i < M.ndma; i++) CHECK(!M.dma[i].live);
}
static void stats(struct vmw_port_stats *s) { vmw_port_get_stats(port, s); }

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
    struct vmw_port_stats s;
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
    CHECK_EQ(live_blocks, 0);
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
    struct vmw_port_stats s;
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
    struct vmw_port_stats s;
    stats(&s);
    CHECK(s.irq_installed);
    CHECK(s.cmdbuf);
    CHECK(M.running[0]);                       /* vmw_cmdbuf_startstop(enable) */
    CHECK(M.regs[SVGA_REG_IRQMASK] & SVGA_IRQFLAG_ERROR);
    CHECK(s.dma_bytes >= (1u << 20));          /* 256 pages of command-buffer pool */
    CHECK(!vmw_port_supports_3d(port));        /* legacy display unit until GMRs exist */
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
    if (async) { CHECK(s.irqs > 0); CHECK(s.irq_threads > 0); }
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
    printf("PASS vbox%s: %u commands in %u command buffers in order, fence %u, irqs %u, threads %u, teardown restored ENABLE/CONFIG_DONE/TRACES, nothing live\n",
           async ? "-async" : "", 2 * n + 1, cbs, seq, s.irqs, s.irq_threads);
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
    struct vmw_port_stats s;
    stats(&s);
    CHECK_EQ(s.warnings, 1);                   /* WARN_ONCE("Command buffer error.") */
    CHECK(s.works >= 1);                       /* vmw_cmdbuf_work_func ran */
    common_healthy();
    destroy_ok();
    printf("PASS cberror: device COMMAND_ERROR at the poison command, upstream work item preempted and restarted context 0 and resumed after it (%u device commands)\n", M.dc_cmds);
}

static void scenario_fifo(enum model_profile p)
{
    create_ok(p);
    M.words_per_step = 97;                     /* a slow host: reservations wait and wrap */
    model_start_thread(&M);
    struct vmw_port_stats s;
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
    CHECK(!vmw_port_supports_3d(port));        /* guest-backed hosts need MOBs (has_mob) */
    submit_3d(0x777, 4, true);
    uint32_t seq = fence_and_wait();
    expect_reset(); expect_log(SVGA_3D_CMD_CONTEXT_DEFINE, 0x777); expect_log(SVGA_CMD_FENCE, seq);
    common_healthy();
    destroy_ok();
    printf("PASS gb: %u devcaps (Linux 6.1.100 SVGA3D_DEVCAP_MAX; Mesa 21.3.9 has 261) through SVGA_REG_DEV_CAP, guest driver id written, 3D refused until MOBs exist\n", SVGA3D_DEVCAP_MAX);
}

static void scenario_attached(void)
{
    attached = true;
    create_ok(PROFILE_VBOX_LEGACY);
    M.cb_sync = false;
    for (unsigned i = 0; i < 300; i++) submit_3d(0x9000 + i, 1 + i % 100, (i % 8) == 7);
    uint32_t seq = fence_and_wait();
    struct vmw_port_stats s;
    stats(&s);
    CHECK(interrupts_delivered > 0);
    CHECK(s.irq_threads > 0);
    expect_reset();
    for (unsigned i = 0; i < 300; i++) expect_log(SVGA_3D_CMD_CONTEXT_DEFINE, 0x9000 + i);
    expect_log(SVGA_CMD_FENCE, seq);
    common_healthy();
    destroy_ok();
    attached = false;
    printf("PASS irq-attached: %u interrupts through vmw_port_interrupt (top half) and %u thread runs\n", interrupts_delivered, s.irq_threads);
}

static void scenario_nodma(void)
{
    model_init(&M, PROFILE_VBOX_LEGACY);
    struct vmw_port_io o = io();
    struct vmw_port_config c = config();
    c.ram_budget = 64u << 10;                  /* the 1 MiB pool cannot be had */
    CHECK_EQ(vmw_port_create(&o, &c, &port), 0);
    struct vmw_port_stats s;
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
    CHECK_EQ(live_blocks, 0);
    CHECK_EQ(M.bad_access, 0);
    printf("PASS loadfail: FIFO larger than the mapping refused before vmw_device_init, nothing left\n");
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
    struct vmw_port_stats s;
    vmw_port_get_stats(port, &s);
    CHECK(s.lost);
    CHECK(s.dma_retained > 0);
    CHECK(M.clock_ns - t0 < 60000000000ull);   /* bounded: under a minute of device time */
    CHECK_EQ(M.regs[SVGA_REG_IRQMASK], 0);
    CHECK_EQ(M.regs[SVGA_REG_ENABLE], SVGA_REG_ENABLE_ENABLE);
    unsigned n = reclaim_all();
    port = NULL;
    printf("PASS wedged: fence wait -EBUSY after 50 ms, teardown bounded (%llu ms device time), device lost, %llu bytes of DMA retained (%u records reclaimed by the test)\n",
           (unsigned long long)((M.clock_ns - t0) / 1000000), (unsigned long long)s.dma_retained, n);
}

static void scenario_bug(void)
{
    create_ok(PROFILE_VBOX_LEGACY);
    CHECK_EQ(vmw_port_test_bug(port), -EIO);
    struct vmw_port_stats s;
    stats(&s);
    CHECK(s.lost);
    CHECK(s.fault && strstr(s.fault, "BUG at device.c"));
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

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: %s scenario\n", argv[0]); return 2; }
    verbose = getenv("VMWGFX_VERBOSE") != NULL;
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
    else { fprintf(stderr, "unknown scenario %s\n", s); return 2; }
    if (verbose) printf("  %u port log lines\n", log_lines);
    model_free(&M);
    return 0;
}
