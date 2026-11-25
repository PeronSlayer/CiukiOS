/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 rounds 1-2: host fixture of the Linux v6.1.100 i915 port
 * (src/kernel/drivers/video/intel2d/i915) on the gen2/gen3 model of
 * i915_gpu_model.h. Round 2: the port is the upstream GEM/request stack
 * behind the i915 ioctl table; the scenarios drive it as libdrm_intel
 * 2.4.33 does (GETPARAM, GEM_CREATE, PWRITE, EXECBUFFER2 with relocations,
 * GEM_WAIT, PREAD, GEM_CLOSE), with the calling process's memory read
 * through the layer's user copies.
 * Round 4: the port is a whole module of the shared Linux DRM layer; the
 * model is the layer's platform (i915_gpu_model.h PLATFORM), clients are
 * layer files (linuxdrm_open/linuxdrm_ioctl/linuxdrm_close on
 * i915_port_device), and each scenario runs in its own process
 * (test_i915_port.py): a quarantined device stays bound for the process,
 * as it stays bound for the boot. */
#include "i915_gpu_model.h"
#include <drm/i915_drm.h>   /* Linux v6.1.100 include/uapi (the libdrm 2.4.33 subset) */

/* ---- the client: libdrm_intel 2.4.33's ioctl sequences --------------------- */
/* The caller's memory is this process's (the kernel's user copies). */
static int u_read(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes)
{ if (!address) return -EFAULT; memcpy(dst, (const void *)(uintptr_t)address, bytes); return 0; }
static int u_write(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes)
{ if (!address) return -EFAULT; memcpy((void *)(uintptr_t)address, src, bytes); return 0; }
static const struct linuxdrm_user USER = { NULL, u_read, u_write };
/* drmIoctl: the transport copies _IOC_SIZE bytes in and the bytes
 * upstream drm_ioctl copied back out (linuxdrm_ioctl works on that copy). */
static int ioc(struct linuxdrm_file *f, uint32_t cmd, void *arg)
{
    uint32_t n = _IOC_SIZE(cmd);
    unsigned char copy[256];
    CHECK(n <= sizeof(copy));
    memcpy(copy, arg, n);
    int e = linuxdrm_ioctl(f, cmd, copy, n, (linuxdrm_u64)(uintptr_t)arg, &USER);
    uint32_t out = linuxdrm_ioctl_out(linuxdrm_bound(), cmd, n);
    if (out) memcpy(arg, copy, out);
    return e;
}
static int file_open(struct i915_port *p, uint32_t pid, struct linuxdrm_file **f)
{
    struct linuxdrm_device *d = i915_port_device(p);
    *f = NULL;
    return d ? linuxdrm_open(d, pid, 0, f) : -ENODEV;
}
static int getparam(struct linuxdrm_file *f, int param, int *value)
{
    struct drm_i915_getparam gp = { .param = param, .value = value };
    return ioc(f, DRM_IOCTL_I915_GETPARAM, &gp);
}
static uint32_t bo_create(struct linuxdrm_file *f, uint64_t size)
{
    struct drm_i915_gem_create c = { .size = size };
    int e = ioc(f, DRM_IOCTL_I915_GEM_CREATE, &c);
    if (e) fprintf(stderr, "GEM_CREATE %llu: %d %s\n", (unsigned long long)size, e, M.lastlog);
    CHECK(!e && c.handle && c.size >= size);
    return c.handle;
}
static int bo_pwrite(struct linuxdrm_file *f, uint32_t h, uint64_t offset, const void *data, uint64_t bytes)
{
    struct drm_i915_gem_pwrite w = { .handle = h, .offset = offset, .size = bytes, .data_ptr = (uintptr_t)data };
    return ioc(f, DRM_IOCTL_I915_GEM_PWRITE, &w);
}
static int bo_pread(struct linuxdrm_file *f, uint32_t h, uint64_t offset, void *data, uint64_t bytes)
{
    struct drm_i915_gem_pread r = { .handle = h, .offset = offset, .size = bytes, .data_ptr = (uintptr_t)data };
    return ioc(f, DRM_IOCTL_I915_GEM_PREAD, &r);
}
static int bo_wait(struct linuxdrm_file *f, uint32_t h, int64_t timeout_ns)
{
    struct drm_i915_gem_wait w = { .bo_handle = h, .timeout_ns = timeout_ns };
    return ioc(f, DRM_IOCTL_I915_GEM_WAIT, &w);
}
static void bo_close(struct linuxdrm_file *f, uint32_t h)
{
    struct drm_gem_close c = { .handle = h };
    CHECK(!ioc(f, DRM_IOCTL_GEM_CLOSE, &c));
}
/* A batch: a 16x1 COLOR_BLT (i830 class, Linux intel_gpu_commands.h
 * COLOR_BLT_CMD) into the target object at +0x100, then
 * MI_BATCH_BUFFER_END; dword 3 carries the relocation. */
static unsigned batch_words(uint32_t *b, uint32_t color)
{
    unsigned n = 0;
    b[n++] = (2u << 29) | (0x40u << 22) | (3u << 20) | 3u;
    b[n++] = (3u << 24) | (0xf0u << 16) | 64u;
    b[n++] = (1u << 16) | 64u;
    b[n++] = 0;                                         /* relocated: target + 0x100 */
    b[n++] = color;
    b[n++] = 0x0a << 23;                                /* MI_BATCH_BUFFER_END */
    if (n & 1) b[n++] = 0;                              /* MI_NOOP: qword-aligned length */
    return n;
}
/* One EXECBUFFER2 the way drm_intel_gem_bo_exec2 builds it: every object
 * with its relocations, the batch last, I915_EXEC_RENDER. */
static int exec_blit(struct linuxdrm_file *f, uint32_t target, uint32_t batch, uint32_t color, bool pinned)
{
    uint32_t words[8];
    unsigned n = batch_words(words, color);
    int pw = bo_pwrite(f, batch, 0, words, n * 4u);
    if (pw) { fprintf(stderr, "pwrite: %d %s\n", pw, M.lastlog); return pw; }
    struct drm_i915_gem_relocation_entry reloc = {
        .target_handle = target, .delta = 0x100, .offset = 12, .presumed_offset = (uint64_t)-1,
        .read_domains = I915_GEM_DOMAIN_RENDER, .write_domain = I915_GEM_DOMAIN_RENDER,
    };
    struct drm_i915_gem_exec_object2 objs[2] = {
        { .handle = target },
        { .handle = batch, .relocation_count = 1, .relocs_ptr = (uintptr_t)&reloc },
    };
    struct drm_i915_gem_execbuffer2 eb = {
        .buffers_ptr = (uintptr_t)objs, .buffer_count = 2, .batch_len = n * 4u,
        .flags = I915_EXEC_RENDER | (pinned ? I915_EXEC_IS_PINNED : 0),
    };
    return ioc(f, DRM_IOCTL_I915_GEM_EXECBUFFER2_WR, &eb);
}
/* GGTT address of an object, as the hardware sees it: the address of the
 * last executed batch (MI_BATCH_BUFFER_START) and the blits' targets. */
static uint32_t last_blit_target(void) { return M.nblits ? M.blits[M.nblits - 1].dst : 0; }

static void scenario_submit(uint16_t device, uint16_t bridge, bool i830_wa, const char *platform)
{
    model_reset(device, bridge, false);
    struct i915_port_config cfg = config(device, bridge, false);
    struct i915_port *p = NULL;
    int e = i915_port_create(&IO, &cfg, &p);
    if (e) fprintf(stderr, "create %04x: %d (%s) %s\n", device, e, M.error ? M.error : "", M.lastlog);
    CHECK(!e && p);
    struct i915_port_stats st;
    i915_port_stats(p, &st);
    CHECK(st.graphics_ver == 2 && st.hws_physical && st.i830_cs_workaround == i830_wa && st.engine);
    CHECK(!strcmp(st.platform, platform));
    CHECK(st.ring_bytes == 16384);
    CHECK(M.regs[R_CTL / 4] == ((16384u - 4096u) | 1u));                 /* RING_CTL_SIZE(16K) | RING_VALID */
    uint32_t ring = M.regs[R_START / 4];
    CHECK(ring >= WINDOW_FIRST * 4096u && ring < (WINDOW_FIRST + WINDOW_PAGES) * 4096u);
    uint32_t hws = M.regs[R_HWS_PGA / 4];
    CHECK(hws >= WINDOW_BUS && hws < WINDOW_BUS + WINDOW_PAGES * 4096u && !(hws & 4095u));
    CHECK(!M.error && !M.gtt_outside && !M.unpublished_tails);
    unsigned init_tails = M.tail_writes;                   /* intel_gt_init's own requests (record defaults) */
    struct linuxdrm_file *f = NULL;
    e = file_open(p, 7, &f);
    if (e) { i915_port_stats(p, &st); fprintf(stderr, "open: %d fault=%s log=%s\n", e, st.fault ? st.fault : "-", M.lastlog); }
    CHECK(!e);
    int value = 0;
    CHECK(!getparam(f, I915_PARAM_CHIPSET_ID, &value) && value == device);
    CHECK(!getparam(f, I915_PARAM_HAS_EXECBUF2, &value) && value == 1);
    struct drm_i915_gem_get_aperture ap = {0};
    CHECK(!ioc(f, DRM_IOCTL_I915_GEM_GET_APERTURE, &ap) && ap.aper_size && ap.aper_available_size <= ap.aper_size);
    uint32_t target = bo_create(f, 4096), batch = bo_create(f, 4096);
    for (unsigned round = 0; round < 67; round++) {
        bool pinned = round == 2;
        unsigned before_batches = M.batches, before_blits = M.nblits;
        uint32_t color = 0x5a5a0000u | round;
        e = exec_blit(f, target, batch, color, pinned);
        if (e) fprintf(stderr, "execbuffer %04x round %u: %d (%s) %s\n", device, round, e, M.error ? M.error : "", M.lastlog);
        CHECK(!e);
        e = bo_wait(f, target, 100000000);
        if (e) fprintf(stderr, "wait %04x: %d (%s)\n", device, e, M.error ? M.error : "");
        CHECK(!e && !M.error);
        CHECK(M.batches == before_batches + 1);
        uint32_t executed = M.batch_start[before_batches % 16];
        if (round < 3) {
            if (i830_wa && !pinned) {
                /* gen2_engine_cs.c i830_emit_bb_start: evict the TLB on the
                 * scratch (COLOR_BLT 2 rows x 4 bytes, 0xdeadbeef), copy the
                 * batch to the scratch (SRC_COPY_BLT, 4096-byte rows), run it there. */
                CHECK(M.nblits >= before_blits + 3);
                struct blit *evict = &M.blits[before_blits], *copy = &M.blits[before_blits + 1];
                CHECK(evict->op == 0x40 && evict->color == 0xdeadbeefu && evict->height == 2 && evict->width == 4 && evict->dpitch == 4096);
                CHECK(copy->op == 0x43 && copy->dst == evict->dst && copy->width == 4096 && copy->height == 1);
                CHECK(executed == evict->dst);
            } else if (i830_wa) {
                CHECK(M.blits[before_blits].op == 0x40 && M.blits[before_blits].color == 0xdeadbeefu);
                CHECK(executed != M.blits[before_blits].dst);   /* I915_DISPATCH_PINNED: the batch itself */
            }
            struct blit *own = &M.blits[M.nblits - 1];
            CHECK(own->op == 0x40 && own->color == color);
        }
        uint32_t got = 0;
        CHECK(!bo_pread(f, target, 0x100, &got, 4) && got == color);
    }
    CHECK((last_blit_target() & 4095u) == 0x100u || M.nblits == 32);
    i915_port_stats(p, &st);
    CHECK(st.faults == 0 && st.ioctls > 67 * 4);
    CHECK(M.tail_writes >= init_tails + 67 && M.unpublished_tails == 0);
    CHECK(M.user_irq >= 67);
    bo_close(f, batch);
    bo_close(f, target);
    CHECK(!linuxdrm_close(f));
    e = i915_port_destroy(p);
    if (e) fprintf(stderr, "destroy %04x: %d %s\n", device, e, M.lastlog);
    CHECK(!e);
    check_handback();
    printf("PASS i915 port %04x (%s): upstream probe and GT init, %s, 67 EXECBUFFER2 with relocations, ring wrap, hand-back\n",
           device, platform, i830_wa ? "i830_emit_bb_start CS-TLB copy and pinned path" : "gen3_emit_bb_start");
}

static void scenario_faults(void)
{
    struct i915_port *p;
    struct linuxdrm_file *f;
    /* A chipset flush that never completes: no request starts (the TAIL
     * write is refused), the destroy keeps nothing running. */
    model_reset(0x3582, 0x3580, false);
    struct i915_port_config cfg = config(0x3582, 0x3580, false);
    CHECK(!i915_port_create(&IO, &cfg, &p));
    CHECK(!file_open(p, 1, &f));
    uint32_t target = bo_create(f, 4096), batch = bo_create(f, 4096);
    M.hic_stuck = true;
    unsigned tails = M.tail_writes, batches = M.batches;
    int e = exec_blit(f, target, batch, 1, false);
    CHECK(M.tail_writes == tails && M.batches == batches);
    struct i915_port_stats st; i915_port_stats(p, &st);
    CHECK(st.faults && !strcmp(st.fault, "chipset_flush_unproven"));
    (void)e;
    CHECK(exec_blit(f, target, batch, 2, false) == -EIO);
    M.hic_stuck = false;
    CHECK(!linuxdrm_close(f));
    e = i915_port_destroy(p);
    CHECK(e == -EIO);
    check_handback();
    printf("PASS i915 port fault: stuck HIC flush refused the TAIL write; the unsubmitted request cancelled by the wedge, hand-back, -EIO\n");
    /* A hung engine: the wait times out, the destroy refuses and keeps it. */
    model_reset(0x2562, 0x2560, false);
    cfg = config(0x2562, 0x2560, false);
    CHECK(!i915_port_create(&IO, &cfg, &p));
    CHECK(!file_open(p, 1, &f));
    target = bo_create(f, 4096); batch = bo_create(f, 4096);
    M.hang = true;
    CHECK(!exec_blit(f, target, batch, 3, false));
    CHECK(bo_wait(f, target, 5000000) == -ETIME);
    bo_close(f, batch); bo_close(f, target);
    CHECK(!linuxdrm_close(f));
    CHECK(i915_port_destroy(p) == -EBUSY);
    CHECK(M.regs[R_CTL / 4] & 1u);                       /* nothing was torn down beneath it */
    M.hang = false;
    CHECK(!i915_port_poll(p));
    CHECK(!i915_port_destroy(p));
    check_handback();
    printf("PASS i915 port fault: hung engine kept (destroy -EBUSY), recovered when it retired\n");
    /* A window entry already in use is refused before any write. */
    model_reset(0x3582, 0x3580, false);
    M.gtt[WINDOW_FIRST + 7] = WINDOW_BUS + 7 * 4096u + 1u;
    cfg = config(0x3582, 0x3580, false);
    CHECK(i915_port_create(&IO, &cfg, &p) == -EBUSY);
    CHECK(M.pte_writes == 0 && M.allocs == M.frees);
    /* Not a gen2/gen3 device of the upstream table. */
    model_reset(0x2a42, 0x2a40, false);
    cfg = config(0x2a42, 0x2a40, false);
    CHECK(i915_port_create(&IO, &cfg, &p) == -ENODEV);
    CHECK(M.pte_writes == 0 && M.allocs == M.frees);
    /* A window too small for the GT's objects (256 KiB i830 scratch). */
    model_reset(0x3577, 0x3575, false);
    cfg = config(0x3577, 0x3575, false); cfg.gtt_count = 32;
    e = i915_port_create(&IO, &cfg, &p);
    CHECK(e == -ENOSPC);
    /* Round 3: a page budget below the GT's pinned objects, likewise. */
    cfg = config(0x3577, 0x3575, false); cfg.ram_pages = 32;
    CHECK(i915_port_create(&IO, &cfg, &p) == -ENOSPC);
    /* Pages refused by the owner while the GT comes up: -ENOMEM, nothing kept. */
    cfg = config(0x3577, 0x3575, false); M.run_fail = true;
    e = i915_port_create(&IO, &cfg, &p);
    M.run_fail = false;
    CHECK(e < 0 && !M.runs_live && M.run_refusals);
    if (M.allocs != M.frees) {
        fprintf(stderr, "out of pages: allocs %u frees %u e %d %s\n", M.allocs, M.frees, e, M.lastlog);
        model_dump_live();
        exit(1);
    }
    for (unsigned i = 0; i < WINDOW_PAGES; i++) CHECK(M.gtt[WINDOW_FIRST + i] == 0);
    /* P3 probe: a chipset flush that never completes fails the probe (the
     * TAIL refused, -EIO) and the port faults: destroy reports it. */
    model_reset(0x2562, 0x2560, false);
    cfg = config(0x2562, 0x2560, false);
    CHECK(!i915_port_create(&IO, &cfg, &p));
    M.hic_stuck = true;
    e = i915_port_selftest(p, 3, 0x11223344u);
    CHECK(e < 0);
    M.hic_stuck = false;
    CHECK(i915_port_destroy(p) == -EIO);
    printf("PASS i915 port refusals: used window entry, non-gen2/3 device, small window, small page budget, layer out of pages, hardware probe failing on a stuck chipset flush\n");
}

/* The lease lost mid-flight (its own process: the device stays bound and
 * quarantined, gpu-platform-complete.md section 6): writes stop, the
 * client's wait reports it, destroy answers -ENODEV, abandon quarantines
 * the layer device without touching the hardware and everything the
 * module allocated stays retained (the hardware may still use it). */
static void scenario_lost(void)
{
    struct i915_port *p;
    struct linuxdrm_file *f;
    model_reset(0x3582, 0x3580, false);
    struct i915_port_config cfg = config(0x3582, 0x3580, false);
    CHECK(!i915_port_create(&IO, &cfg, &p));
    CHECK(!file_open(p, 1, &f));
    uint32_t target = bo_create(f, 4096), batch = bo_create(f, 4096);
    M.hang = true;
    CHECK(!exec_blit(f, target, batch, 4, false));
    M.lost = true;
    unsigned writes = M.pte_writes, runs = M.runs_live;
    int e = bo_wait(f, target, 100000000);
    CHECK(e == -EIO || e == -ETIME);
    CHECK(i915_port_destroy(p) == -ENODEV);
    CHECK(!i915_port_abandon(p));
    struct i915_port_stats st;
    i915_port_stats(p, &st);
    CHECK(st.quarantined && M.pte_writes == writes && M.runs_live == runs && runs);   /* nothing touched, all retained */
    CHECK(ioc(f, DRM_IOCTL_I915_GEM_BUSY, &(struct drm_i915_gem_busy){ .handle = target }) == -EIO);
    struct i915_port *again = NULL;
    CHECK(i915_port_create(&IO, &cfg, &again) == -EBUSY);   /* one bound device per boot, retained */
    printf("PASS i915 port lost lease: writes stopped, destroy -ENODEV, abandon quarantined the layer device, %u runs retained, later entries -EIO\n", runs);
}

/* One raw batch (no relocation) on the target's file: the verifier's
 * refusals. Every refusal leaves the port healthy (no fault). */
static int exec_raw(struct linuxdrm_file *f, uint32_t batch, const uint32_t *words, unsigned n)
{
    CHECK(!bo_pwrite(f, batch, 0, words, n * 4u));
    struct drm_i915_gem_exec_object2 obj = { .handle = batch };
    struct drm_i915_gem_execbuffer2 eb = { .buffers_ptr = (uintptr_t)&obj, .buffer_count = 1, .batch_len = n * 4u, .flags = I915_EXEC_RENDER };
    return ioc(f, DRM_IOCTL_I915_GEM_EXECBUFFER2_WR, &eb);
}
static void scenario_verifier(void)
{
    model_reset(0x3582, 0x3580, false);
    struct i915_port_config cfg = config(0x3582, 0x3580, false);
    struct i915_port *p;
    struct linuxdrm_file *f;
    CHECK(!i915_port_create(&IO, &cfg, &p));
    CHECK(!file_open(p, 5, &f));
    uint32_t target = bo_create(f, 4096), batch = bo_create(f, 4096);
    CHECK(!exec_blit(f, target, batch, 0x11111111u, false));   /* learns nothing; just a valid baseline */
    CHECK(!bo_wait(f, target, 100000000));
    uint32_t ring = M.regs[R_START / 4];
    /* The target stays bound in the GGTT after the baseline, but a batch
     * that does not list it may not name it (it is not pinned for the
     * request: verifier.c client_ranges). */
    uint32_t unlisted = last_blit_target();
    CHECK(unlisted);
    const uint32_t END = 0x0a << 23;
    struct { const char *what; uint32_t w[8]; unsigned n; } bad[] = {
        { "MI_STORE_DATA_IMM", { (0x20u << 23) | 2, 0, ring, 0xdead, END, 0 }, 6 },
        { "MI_BATCH_BUFFER_START (chaining)", { (0x31u << 23) | (2u << 6), ring, END, 0 }, 4 },
        { "MI_LOAD_REGISTER_IMM", { (0x22u << 23) | 1, 0x2030, 0, END }, 4 },
        { "MI_WAIT_FOR_EVENT", { 0x03u << 23, END }, 2 },
        { "COLOR_BLT onto the ring", { (2u << 29) | (0x40u << 22) | (3u << 20) | 3u, (3u << 24) | (0xf0u << 16) | 64u, (1u << 16) | 64u, ring, 0, END }, 6 },
        { "COLOR_BLT into a bound object the execbuffer does not list",
          { (2u << 29) | (0x40u << 22) | (3u << 20) | 3u, (3u << 24) | (0xf0u << 16) | 64u, (1u << 16) | 64u, unlisted, 0, END }, 6 },
        { "unknown 3D opcode", { (3u << 29) | (0x11u << 24), END }, 2 },
        { "3DPRIMITIVE without buffers", { (3u << 29) | (0x1fu << 24) | 1u, 0, 0, END }, 4 },
        { "no MI_BATCH_BUFFER_END", { 0, 0, 0, 0 }, 4 },
        { "truncated XY_COLOR_BLT", { (2u << 29) | (0x50u << 22) | 4u, 0 }, 2 },
        /* Round 6: exact lengths and flags. A table command one dword longer
         * than its upstream length (DEFAULT_Z: 2) would hide the next dword
         * from the verifier if the hardware read the upstream length. */
        { "DEFAULT_Z longer than its table length (hiding a store)",
          { (3u << 29) | (0x1du << 24) | (0x98u << 16) | 1u, 0, (0x20u << 23) | 2, END }, 4 },
        { "XY_COLOR_BLT with XY_DST_TILED (pitch in dwords)",
          { (2u << 29) | (0x50u << 22) | (3u << 20) | (1u << 11) | 4u, (3u << 24) | (0xf0u << 16) | 64u, 0, (1u << 16) | 16u,
            ring, 0, END, 0 }, 8 },
        { "LOAD_STATE_IMMEDIATE_2 reserved bit 15", { (3u << 29) | (0x1du << 24) | (0x03u << 16) | (1u << 15), 0, END, 0 }, 4 },
        { "DRAW_RECT with bits above its length field", { (3u << 29) | (0x1du << 24) | (0x80u << 16) | 0x10u | 3u, 0, 0, 0, 0, END }, 6 },
    };
    struct i915_port_stats st;
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        unsigned blits = M.nblits, stores = M.stores;
        int e = exec_raw(f, batch, bad[i].w, bad[i].n);
        i915_port_stats(p, &st);
        if (e != -EACCES || st.faults) { fprintf(stderr, "verifier: %s -> %d (faults %u) %s\n", bad[i].what, e, st.faults, M.lastlog); exit(1); }
        CHECK(!bo_wait(f, batch, 100000000));
        /* Nothing of the refused batch ran (no blit, no model error). The
         * HWS stores are breadcrumbs: the refused batch's error request and
         * the kernel-context requests the engine PM emits when it parks
         * after the retirement work (gt/intel_engine_pm.c __engine_park,
         * switch_to_kernel_context), each __gen2_emit_breadcrumb's 16 + 8
         * flush stores and the seqno (gen2_engine_cs.c 144-175): at most
         * four requests. */
        if (M.nblits != blits || M.stores > stores + 4 * 25 || M.error) {
            fprintf(stderr, "verifier: %s: blits %u -> %u, stores %u -> %u, error %s\n", bad[i].what, blits, M.nblits, stores,
                    M.stores, M.error ? M.error : "-");
            exit(1);
        }
    }
    i915_port_stats(p, &st);
    CHECK(st.refused_batches == sizeof(bad) / sizeof(bad[0]) && st.verified_batches >= 1);
    /* The port is still healthy: a valid batch runs. */
    CHECK(!exec_blit(f, target, batch, 0x22222222u, false));
    CHECK(!bo_wait(f, target, 100000000));
    uint32_t got = 0;
    CHECK(!bo_pread(f, target, 0x100, &got, 4) && got == 0x22222222u);
    bo_close(f, batch); bo_close(f, target);
    CHECK(!linuxdrm_close(f));
    CHECK(!i915_port_destroy(p));
    check_handback();
    printf("PASS i915 port verifier (D5): %u refused batches (stores, chaining, LRI, waits, blit onto the ring, blit into an "
           "unlisted object, unknown 3D, "
           "primitive without buffers, missing end, truncated; round 6: a table command longer than upstream's length, a tiled "
           "blit, reserved LOAD_STATE_IMMEDIATE_2 and DRAW_RECT bits), port healthy, batches run from the shadow\n", st.refused_batches);
}

/* A batch with relocations, built the way libdrm does: dword `at` of the
 * batch receives the GGTT address of `handle` plus `delta`. */
struct rel { unsigned at; uint32_t handle, delta; };
static int exec_rel(struct linuxdrm_file *f, uint32_t batch, const uint32_t *words, unsigned n, const struct rel *r, unsigned nr)
{
    CHECK(!bo_pwrite(f, batch, 0, words, n * 4u));
    struct drm_i915_gem_relocation_entry relocs[8];
    struct drm_i915_gem_exec_object2 objs[8];
    unsigned nobj = 0;
    CHECK(nr <= 8);
    for (unsigned i = 0; i < nr; i++) {
        relocs[i] = (struct drm_i915_gem_relocation_entry){ .target_handle = r[i].handle, .delta = r[i].delta,
            .offset = r[i].at * 4u, .presumed_offset = (uint64_t)-1, .read_domains = I915_GEM_DOMAIN_RENDER,
            .write_domain = I915_GEM_DOMAIN_RENDER };
        unsigned j = 0;
        while (j < nobj && objs[j].handle != r[i].handle) j++;
        if (j == nobj) objs[nobj++] = (struct drm_i915_gem_exec_object2){ .handle = r[i].handle };
    }
    objs[nobj++] = (struct drm_i915_gem_exec_object2){ .handle = batch, .relocation_count = nr, .relocs_ptr = (uintptr_t)relocs };
    struct drm_i915_gem_execbuffer2 eb = { .buffers_ptr = (uintptr_t)objs, .buffer_count = nobj, .batch_len = n * 4u,
                                           .flags = I915_EXEC_RENDER };
    return ioc(f, DRM_IOCTL_I915_GEM_EXECBUFFER2_WR, &eb);
}
/* A gen2 3D batch the way Mesa's i830 path emits one: buffers, drawing
 * rectangle, optionally one texture map (unit 0, 2D or cube), a flat
 * triangle. Encodings Mesa 7.11.2 i830_reg.h / intel_reg.h. */
/* TM0S3 of the map batch_3d loads (round 4: the deepest addressed level). */
static uint32_t batch_3d_s3;
static unsigned batch_3d(uint32_t *b, struct rel *r, unsigned *nr, uint32_t surf, uint32_t tex, uint32_t tex_s1, uint32_t tex_s2,
                         uint32_t cube_faces, bool vector_coords)
{
    unsigned n = 0;
    *nr = 0;
    b[n++] = (3u << 29) | (0x1du << 24) | (0x8eu << 16) | 1u;        /* BUF_INFO colour (id 3), pitch 256 */
    b[n++] = (3u << 24) | 256u;
    r[(*nr)++] = (struct rel){ n, surf, 0 }; b[n++] = 0;
    b[n++] = (3u << 29) | (0x1du << 24) | (0x8eu << 16) | 1u;        /* BUF_INFO depth (id 7) */
    b[n++] = (7u << 24) | 256u;
    r[(*nr)++] = (struct rel){ n, surf, 0x4000 }; b[n++] = 0;
    b[n++] = (3u << 29) | (0x1du << 24) | (0x85u << 16);              /* DST_BUF_VARS: 8888, 24-bit depth */
    b[n++] = (3u << 8) | (2u << 2);
    b[n++] = (3u << 29) | (0x1du << 24) | (0x80u << 16) | 3u;         /* DRAW_RECT 16x16 at 0,0 */
    b[n++] = 0; b[n++] = 0; b[n++] = (15u << 16) | 15u; b[n++] = 0;
    if (tex) {
        b[n++] = (3u << 29) | (0x1du << 24) | (0x03u << 16) | (1u << 11) | 4u;   /* LOAD_STATE_IMMEDIATE_2, map 0 */
        r[(*nr)++] = (struct rel){ n, tex, 0 }; b[n++] = 0;
        b[n++] = tex_s1; b[n++] = tex_s2; b[n++] = batch_3d_s3; b[n++] = 0;
        b[n++] = (3u << 29) | (0x1cu << 24) | (0x0au << 19) | cube_faces;          /* MAP_CUBE unit 0 */
        b[n++] = (3u << 29) | (0x1cu << 24) | (0x01u << 19) | (1u << 15) | (vector_coords ? 2u << 11 : 0);
    }
    b[n++] = (3u << 29) | (0x05u << 24) | (1u << 1);                  /* VFT0: XYZ */
    b[n++] = (3u << 29) | (0x1fu << 24) | 8u;                         /* 3DPRIMITIVE TRILIST, 9 dwords inline */
    const float v[9] = { 1, 1, 0, 8, 1, 0, 1, 8, 0 };
    memcpy(&b[n], v, sizeof(v)); n += 9;
    b[n++] = 0x0a << 23;
    if (n & 1) b[n++] = 0;
    return n;
}
/* Round 2 review of the verifier: signed blit pitches checked under both
 * readings, coordinates with bit 15 refused, texture maps checked at the
 * primitive with the mip chain or cube extent, tiling refused, and every
 * shadow starting with the texture-state prologue. */
static void scenario_verifier_state(void)
{
    model_reset(0x3582, 0x3580, false);
    struct i915_port_config cfg = config(0x3582, 0x3580, false);
    struct i915_port *p;
    struct linuxdrm_file *f;
    CHECK(!i915_port_create(&IO, &cfg, &p));
    CHECK(!file_open(p, 6, &f));
    uint32_t surf = bo_create(f, 65536), batch = bo_create(f, 4096), tex = bo_create(f, 4096);
    const uint32_t END = 0x0a << 23, XYCOPY = (2u << 29) | (0x53u << 22) | (3u << 20) | 6u;
    struct i915_port_stats st0, st;
    i915_port_stats(p, &st0);
    struct { const char *what; uint32_t w[10]; unsigned n; struct rel r[2]; int expect; } blits[] = {
        /* Lead decision 9 (verifier.c header): an XY operand covers its
         * rectangle at |pitch|. Mesa's flipped copy: source pitch -256 from
         * the object's start, rows 1..4: inside the object (round 2 refused
         * it under the linear reading). */
        { "XY negative source pitch from the object's start (Mesa flip)", { XYCOPY, (3u << 24) | (0xccu << 16) | 256u, 0, (4u << 16) | 4u, 0, 1u << 16,
          0xff00u, 0, END, 0 }, 10, { { 4, surf, 0x100 }, { 7, surf, 0 } }, 0 },
        /* The rectangle past the object's end (rows 255..258 of 256-byte rows of a 64 KiB object). */
        { "XY negative source pitch past the object's end", { XYCOPY, (3u << 24) | (0xccu << 16) | 256u, 0, (4u << 16) | 4u, 0, 255u << 16,
          0xff00u, 0, END, 0 }, 10, { { 4, surf, 0x100 }, { 7, surf, 0 } }, -EACCES },
        /* Negative destination pitch: the destination rectangle 200..300 rows lies past the end. */
        { "XY negative destination pitch past the object's end", { XYCOPY, (3u << 24) | (0xccu << 16) | 0xff00u, 200u << 16, (300u << 16) | 4u, 0, 0,
          256u, 0, END, 0 }, 10, { { 4, surf, 0 }, { 7, surf, 0 } }, -EACCES },
        /* Text blits: a negative XY_SETUP_BLT pitch is not allowed (BDW PRM Vol 10 p. 30). */
        { "XY_SETUP_BLT negative pitch", { (2u << 29) | (0x01u << 22) | (3u << 20) | 6u, (3u << 24) | (0xccu << 16) | 0xff00u,
          0, 0, 0, 0, 0, 0, END, 0 }, 10, { { 4, surf, 0x8000 }, { 4, surf, 0x8000 } }, -EACCES },
        /* Destination y1 with bit 15 set. */
        { "XY_COLOR_BLT negative y1", { (2u << 29) | (0x50u << 22) | (3u << 20) | 4u, (3u << 24) | (0xf0u << 16) | 256u,
          0xffffu << 16, (4u << 16) | 4u, 0, 0x5555u, END, 0 }, 8, { { 4, surf, 0x2000 }, { 4, surf, 0x2000 } }, -EACCES },
        /* COLOR_BLT (address register, i815 PRM 12.3.14): pitch -256 from the
         * start of the object, 2 rows: row 1 lies below the object. */
        { "COLOR_BLT negative pitch below the object", { (2u << 29) | (0x40u << 22) | (3u << 20) | 3u,
          (3u << 24) | (0xf0u << 16) | 0xff00u, (2u << 16) | 16u, 0, 0x7777u, END }, 6, { { 3, surf, 0 }, { 3, surf, 0 } }, -EACCES },
        /* The same from the object's second row: inside. */
        { "COLOR_BLT negative pitch inside the object", { (2u << 29) | (0x40u << 22) | (3u << 20) | 3u,
          (3u << 24) | (0xf0u << 16) | 0xff00u, (2u << 16) | 16u, 0, 0x7777u, END }, 6, { { 3, surf, 0x100 }, { 3, surf, 0x100 } }, 0 },
    };
    for (unsigned i = 0; i < sizeof(blits) / sizeof(blits[0]); i++) {
        int e = exec_rel(f, batch, blits[i].w, blits[i].n, blits[i].r, 2);
        if (e != blits[i].expect) { fprintf(stderr, "verifier state: %s -> %d %s\n", blits[i].what, e, M.lastlog); exit(1); }
        CHECK(!bo_wait(f, batch, 100000000) && !M.error);
    }
    /* Texture maps (unit 0, 32-bit, pitch 64): 16x16 addressing its whole
     * chain (TM0S3 maximum LOD 4) needs the 32-row mip chain (2048 bytes)
     * and fits the 4 KiB object; as a cube it needs 64 rows of a 128-byte
     * span (4160 bytes) and does not. Round 4: the chain ends at the
     * deepest level TM0S3 addresses (855GM: quarter levels at bit 3,
     * verifier.c map_top_level): a single-level 32x32 map (Mesa 7.11.2's
     * miptree of a level-0-only texture, 4096 bytes) is admitted, the same
     * map addressing level 5, or level 0.25 rounded up to 1, with mip
     * filtering is not; without mip filtering only level 0 is read. */
    const uint32_t S1_16 = (15u << 21) | (15u << 10) | (3u << 6), S2_64 = 15u << 21;
    const uint32_t S1_32 = (31u << 21) | (31u << 10) | (3u << 6), S2_128 = 31u << 21;
    const uint32_t MIP_NEAREST = 1u << 30;                  /* TM0S3 MIP_FILTER (i830_reg.h 591-595) */
    struct { const char *what; uint32_t s1, s2, faces; bool vector, tex; int expect; uint32_t s3; } maps[] = {
        { "no map (prologue scratch)", 0, 0, 0, false, false, 0, 0 },
        { "16x16 2D map", S1_16, S2_64, 0, false, true, 0, MIP_NEAREST | ((4u * 4u) << 3) },
        { "16x16 map as a cube (faces)", S1_16, S2_64, 0x3f, false, true, -EACCES, 0 },
        { "16x16 map as a cube (vector coordinates)", S1_16, S2_64, 0, true, true, -EACCES, 0 },
        /* Round 7: tiled maps (TM0S1_TILED_SURFACE) are admitted with the
         * tile rows they touch (gen2 tiles 128 x 16 bytes): a pitch that is
         * not a whole number of tiles is refused; a 16x16 chain in pitch 128
         * (32 rows = two tile rows, 4096 bytes) fits; a 10-row map in pitch
         * 384 fits untiled (9 * 384 + 64 bytes) but its tile row (16 rows,
         * 6144 bytes) does not. */
        { "tiled map, pitch 64 (half a tile)", S1_16 | 2u, S2_64, 0, false, true, -EACCES, 0 },
        { "tiled 16x16 map with its chain, pitch 128", S1_16 | 2u, S2_128, 0, false, true, 0,
          MIP_NEAREST | ((4u * 4u) << 3) },
        { "16x10 map, pitch 384, untiled", (9u << 21) | (15u << 10) | (3u << 6), 95u << 21, 0, false, true, 0, 0 },
        { "16x10 map, pitch 384, tiled (its tile row past the object)", (9u << 21) | (15u << 10) | (3u << 6) | 2u,
          95u << 21, 0, false, true, -EACCES, 0 },
        /* 256x1, pitch 256: a 9-level chain of 2 rows each (18 rows, 5376
         * bytes), beyond the object; twice the height (512) is not. */
        { "256x1 map (9-level chain)", (255u << 10) | (3u << 6), 63u << 21, 0, false, true, -EACCES, MIP_NEAREST | ((8u * 4u) << 3) },
        { "32x32 single-level map in a 4 KiB object", S1_32, S2_128, 0, false, true, 0, 0 },
        { "32x32 map addressing level 5", S1_32, S2_128, 0, false, true, -EACCES, MIP_NEAREST | ((5u * 4u) << 3) },
        { "32x32 map addressing level 0.25 (rounded up to 1)", S1_32, S2_128, 0, false, true, -EACCES, MIP_NEAREST | (1u << 3) },
        /* Mesa 7.11.2 with a GL_LINEAR minification filter: the maximum LOD
         * field carries the object's whole chain (5) with MIPFILTER_NONE,
         * and the miptree holds level 0 only (the WGL full-stack scene). */
        { "32x32 level-0 map, maximum LOD 5, MIPFILTER_NONE", S1_32, S2_128, 0, false, true, 0, 0x140000a0u },
    };
    uint32_t w[64];
    struct rel r[4];
    unsigned nr;
    for (unsigned i = 0; i < sizeof(maps) / sizeof(maps[0]); i++) {
        unsigned prims = M.g3d.prims;
        batch_3d_s3 = maps[i].s3;
        unsigned n = batch_3d(w, r, &nr, surf, maps[i].tex ? tex : 0, maps[i].s1, maps[i].s2, maps[i].faces, maps[i].vector);
        int e = exec_rel(f, batch, w, n, r, nr);
        if (e != maps[i].expect) { fprintf(stderr, "verifier state: %s -> %d %s\n", maps[i].what, e, M.lastlog); exit(1); }
        CHECK(!bo_wait(f, batch, 100000000) && !M.error);
        CHECK(M.g3d.prims == prims + (e == 0));
    }
    /* Round 7: a tiled colour buffer (pitch 256, two gen2 tiles) is
     * admitted and drawn in tiles; one whose pitch is not a whole number of
     * tiles, and a fenced one (BUF_3D_USE_FENCE), are refused. */
    unsigned n = batch_3d(w, r, &nr, surf, 0, 0, 0, 0, false);
    unsigned tiled_pixels = M.g3d.tiled_pixels;
    w[1] |= 1u << 22;
    CHECK(exec_rel(f, batch, w, n, r, nr) == 0);
    CHECK(!bo_wait(f, batch, 100000000) && !M.error && M.g3d.tiled_pixels > tiled_pixels);
    n = batch_3d(w, r, &nr, surf, 0, 0, 0, 0, false);
    w[1] = (w[1] & ~0x3ffcu) | 192u | (1u << 22);
    CHECK(exec_rel(f, batch, w, n, r, nr) == -EACCES);
    n = batch_3d(w, r, &nr, surf, 0, 0, 0, 0, false);
    w[1] |= (1u << 22) | (1u << 23);
    CHECK(exec_rel(f, batch, w, n, r, nr) == -EACCES);
    i915_port_stats(p, &st);
    CHECK(st.refused_batches == st0.refused_batches + 14 && !st.faults);
    /* The prologue is the first thing of every shadow: the last batch the
     * hardware ran starts with LOAD_STATE_IMMEDIATE_2 for map 0. */
    CHECK(M.batches && rd32(M.batch_start[(M.batches - 1) % 16]) == ((3u << 29) | (0x1du << 24) | (0x03u << 16) | (1u << 11) | 4u));
    bo_close(f, tex); bo_close(f, batch); bo_close(f, surf);
    CHECK(!linuxdrm_close(f));
    CHECK(!i915_port_destroy(p));
    check_handback();
    printf("PASS i915 port verifier (round 2 review, round 3 decision 9): signed pitches as the BLT PRMs define them (XY rectangle, address-register rows), Mesa flipped copy admitted, text-blit negative pitch refused, negative coordinates, mip-chain and "
           "cube map extents at the primitive, round 7: tiled maps and buffers with their tile rows (fenced and part-tile pitches refused), texture-state prologue first in every shadow (%u refused)\n",
           st.refused_batches - st0.refused_batches);
}

/* ---- gen3 (round 4, port plan P6) ------------------------------------------
 * Batches the way Mesa 21.3.9's Gallium i915 driver builds them
 * (i915_state_emit.c; encodings src/gallium/drivers/i915/i915_reg.h). */
#define G3_END (0x0au << 23)
static uint32_t f2u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
/* Colour buffer (pitch 256, ARGB8888), DEST_BUFFER_VARIABLES, S1/S2/S4/S5/S6. */
static unsigned g3_head(uint32_t *b, struct rel *r, unsigned *nr, uint32_t surf, uint32_t vwidth, uint32_t s2, uint32_t s5,
                        uint32_t s6)
{
    unsigned n = 0;
    b[n++] = (3u << 29) | (0x1du << 24) | (0x8eu << 16) | 1u;      /* BUFFER_INFO colour, pitch 256 */
    b[n++] = (3u << 24) | 256u;
    r[(*nr)++] = (struct rel){ n, surf, 0 }; b[n++] = 0;
    b[n++] = (3u << 29) | (0x1du << 24) | (0x85u << 16);            /* DEST_BUFFER_VARIABLES: ARGB8888, 24-bit depth */
    b[n++] = (3u << 8) | (2u << 2);
    b[n++] = (3u << 29) | (0x1du << 24) | (0x04u << 16) | (1u << 5) | (1u << 6) | (1u << 8) | (1u << 9) | (1u << 10) | 4u;
    b[n++] = (vwidth << 24) | (vwidth << 16);                       /* S1 */
    b[n++] = s2;                                                    /* S2 */
    b[n++] = 0x00902000u | (1u << 6);                               /* S4: XYZ, Mesa's point/line width */
    b[n++] = s5;
    b[n++] = s6;
    return n;
}
static unsigned g3_rect16(uint32_t *b, unsigned n)
{
    b[n++] = (3u << 29) | (0x1du << 24) | (0x80u << 16) | 3u;      /* DRAWING_RECTANGLE 16x16 at 0,0 */
    b[n++] = 0; b[n++] = 0; b[n++] = (15u << 16) | 15u; b[n++] = 0;
    return n;
}
/* A flat red triangle over the upper-left half of a 16x16 rectangle. */
static unsigned g3_flat(uint32_t *b, struct rel *r, unsigned *nr, uint32_t surf, uint32_t s6)
{
    *nr = 0;
    unsigned n = g3_head(b, r, nr, surf, 3, 0xffffffffu, 0, s6);
    b[n++] = (3u << 29) | (0x1du << 24) | (0x06u << 16) | 4u;      /* PIXEL_SHADER_CONSTANTS: C0 = red */
    b[n++] = 1u; b[n++] = f2u(1); b[n++] = f2u(0); b[n++] = f2u(0); b[n++] = f2u(1);
    b[n++] = (3u << 29) | (0x1du << 24) | (0x05u << 16) | 2u;      /* MOV oC, C0 */
    b[n++] = 0x02203d00u; b[n++] = 0x01230000u; b[n++] = 0;
    n = g3_rect16(b, n);
    b[n++] = (3u << 29) | (0x1fu << 24) | 8u;                       /* 3DPRIMITIVE TRILIST, 9 dwords inline */
    const float v[9] = { 0, 0, 0, 16, 0, 0, 0, 16, 0 };
    for (unsigned i = 0; i < 9; i++) b[n++] = f2u(v[i]);
    b[n++] = G3_END;
    if (n & 1) b[n++] = 0;
    return n;
}
/* Round 6: MS4 MAX_LOD and SS2 of g3_textured's map (0: none). */
static uint32_t g3_ms4_lod, g3_ss2;
/* An 8x8 texture (map 0 / sampler 0) over [0,8)x[0,8): RECTLIST with
 * T0.xy, DCL S0 of `type`, DCL T0, TEXLD oC, S0, T0. */
static unsigned g3_textured(uint32_t *b, struct rel *r, unsigned *nr, uint32_t surf, uint32_t tex, uint32_t w, uint32_t h,
                            uint32_t pitch, uint32_t ms3_extra, uint32_t sample_type, bool declare)
{
    *nr = 0;
    unsigned n = g3_head(b, r, nr, surf, 5, 0xfffffff0u, 0, 1u << 2);
    b[n++] = (3u << 29) | (0x1du << 24) | (0x00u << 16) | 3u;      /* MAP_STATE, map 0 */
    b[n++] = 1u;
    r[(*nr)++] = (struct rel){ n, tex, 0 }; b[n++] = 0;             /* MS2 */
    b[n++] = ((h - 1) << 21) | ((w - 1) << 10) | (3u << 7) | ms3_extra;   /* MS3: MAPSURF_32BIT, MT_32BIT_ARGB8888 */
    b[n++] = ((pitch / 4 - 1) << 21) | g3_ms4_lod;                  /* MS4: LOD 0 (round 6: g3_ms4_lod) */
    b[n++] = (3u << 29) | (0x1du << 24) | (0x01u << 16) | 3u;      /* SAMPLER_STATE, sampler 0 -> map 0 */
    b[n++] = 1u; b[n++] = g3_ss2; b[n++] = 1u << 5; b[n++] = 0;      /* SS2 (round 6: g3_ss2) */
    b[n++] = (3u << 29) | (0x1du << 24) | (0x05u << 16) | (declare ? 8u : 5u);
    if (declare) { b[n++] = 0x19180000u | (sample_type << 22); b[n++] = 0; b[n++] = 0; }   /* DCL S0 */
    b[n++] = 0x19083c00u; b[n++] = 0; b[n++] = 0;                   /* DCL T0.xyzw */
    b[n++] = 0x15200000u; b[n++] = 0x01000000u; b[n++] = 0;         /* TEXLD oC, S0, T0 */
    n = g3_rect16(b, n);
    b[n++] = (3u << 29) | (0x1fu << 24) | (7u << 18) | 14u;        /* RECTLIST, 3 vertices of 5 dwords */
    const float v[15] = { 8, 8, 0, 1, 1,  0, 8, 0, 0, 1,  0, 0, 0, 0, 0 };
    for (unsigned i = 0; i < 15; i++) b[n++] = f2u(v[i]);
    b[n++] = G3_END;
    if (n & 1) b[n++] = 0;
    return n;
}
static uint32_t g3_texel(uint32_t x, uint32_t y) { return 0xff000055u | ((x * 30u) << 16) | ((y * 30u) << 8); }
/* One gen3 chip: blits read back, a flat and a textured 3D batch rendered
 * by the model and read back, the gen3 verifier's refusals. */
static void gen3_run(uint16_t device, uint16_t bridge, const char *platform)
{
    struct i915_port_config cfg = config(device, bridge, true);
    if (M.ifpaddr) cfg.ifp_bus = 0;                                 /* the firmware enabled the flush page */
    struct i915_port *p = NULL;
    int e = i915_port_create(&IO, &cfg, &p);
    if (e) fprintf(stderr, "create %04x: %d (%s) %s\n", device, e, M.error ? M.error : "", M.lastlog);
    CHECK(!e);
    struct i915_port_stats st; i915_port_stats(p, &st);
    CHECK(st.graphics_ver == 3 && st.hws_physical && st.engine && !strcmp(st.platform, platform));
    CHECK((M.ifpaddr & ~1u) == IFP_BUS && (M.ifpaddr & 1u));        /* I915_IFPADDR enabled on the flush page */
    struct linuxdrm_file *f = NULL;
    CHECK(!file_open(p, 4, &f));
    int value = 0;
    struct drm_i915_getparam gp = { .param = I915_PARAM_CHIPSET_ID, .value = &value };
    CHECK(!ioc(f, DRM_IOCTL_I915_GETPARAM, &gp) && value == device);
    uint32_t target = bo_create(f, 4096), batch = bo_create(f, 8192), surf = bo_create(f, 16384), tex = bo_create(f, 4096);
    /* Blits (XY_COLOR_BLT through the relocation, as the 2D path of the scene). */
    for (unsigned i = 0; i < 4; i++) {
        unsigned ifp = M.ifp_writes;
        CHECK(!exec_blit(f, target, batch, 0x33000000u | i, false));
        CHECK(!bo_wait(f, target, 100000000) && !M.error);
        uint32_t got = 0;
        CHECK(!bo_pread(f, target, 0x100, &got, 4) && got == (0x33000000u | i));
        CHECK(M.ifp_writes > ifp);                                  /* every request was published through the flush page */
    }
    /* A flat triangle. */
    uint32_t w[160];
    struct rel r[4];
    unsigned nr, n = g3_flat(w, r, &nr, surf, 1u << 2);
    e = exec_rel(f, batch, w, n, r, nr);
    if (e) { fprintf(stderr, "gen3 flat: %d %s\n", e, M.lastlog); exit(1); }
    CHECK(!bo_wait(f, surf, 100000000));
    if (M.error) { fprintf(stderr, "gen3 flat: model %s\n", M.error); exit(1); }
    uint32_t px[16];
    CHECK(!bo_pread(f, surf, 1 * 256, px, sizeof(px)));
    if (px[1] != 0xffff0000u || px[15] != 0) {
        fprintf(stderr, "gen3 flat: px[1] %08x px[15] %08x tris %u pixels %u prims %u s6 %08x dst %08x cbuf %08x pitch %u rect %d,%d\n",
                px[1], px[15], M.g3.tris, M.g3.pixels, M.g3.prims, M.g3.s[6], M.g3.dst_vars, M.g3.color_base, M.g3.color_pitch,
                M.g3.dr_xmax, M.g3.dr_ymax);
        exit(1);
    }                                                               /* (1,1) inside, (15,1) outside x + y <= 16 */
    CHECK(!bo_pread(f, surf, 14 * 256, px, sizeof(px)) && px[14] == 0 && px[0] == 0xffff0000u);
    unsigned tris = M.g3.tris;
    /* A textured rectangle: the model samples the client's texture. */
    uint32_t texels[64];
    for (uint32_t y = 0; y < 8; y++) for (uint32_t x = 0; x < 8; x++) texels[y * 8 + x] = g3_texel(x, y);
    struct drm_i915_gem_pwrite tw = { .handle = tex, .size = sizeof(texels), .data_ptr = (uintptr_t)texels };
    CHECK(!ioc(f, DRM_IOCTL_I915_GEM_PWRITE, &tw));
    n = g3_textured(w, r, &nr, surf, tex, 8, 8, 32, 0, 0, true);
    e = exec_rel(f, batch, w, n, r, nr);
    if (e) { fprintf(stderr, "gen3 textured: %d %s\n", e, M.lastlog); exit(1); }
    CHECK(!bo_wait(f, surf, 100000000));
    if (M.error) { fprintf(stderr, "gen3 textured: model %s\n", M.error); exit(1); }
    for (uint32_t y = 0; y < 8; y++) {
        CHECK(!bo_pread(f, surf, y * 256, px, sizeof(px)));
        for (uint32_t x = 0; x < 8; x++)
            if (px[x] != g3_texel(x, y)) { fprintf(stderr, "gen3 texel (%u,%u): %08x, expected %08x\n", x, y, px[x], g3_texel(x, y)); exit(1); }
    }
    CHECK(M.g3.tris == tris + 2 && M.g3.texels >= 64);
    /* The prologue is the first thing of every shadow: MAP_STATE of all 16 maps. */
    CHECK(M.batches && rd32(M.batch_start[(M.batches - 1) % 16]) == ((3u << 29) | (0x1du << 24) | 0x30u));
    /* Refusals (every one -EACCES, the port healthy). */
    i915_port_stats(p, &st);
    unsigned refused0 = st.refused_batches;
    const uint32_t lri[] = { (0x22u << 23) | 1, 0x2030, 0, G3_END };
    const uint32_t store[] = { (0x20u << 23) | 2, 0, 0x1000, 0xdead, G3_END, 0 };
    const uint32_t chain[] = { (0x31u << 23) | (2u << 6), 0x1000, G3_END, 0 };
    const uint32_t unknown3d[] = { (3u << 29) | (0x11u << 24), G3_END };
    const uint32_t nobuf[] = { (3u << 29) | (0x1fu << 24) | 8u, 0, 0, 0, 0, 0, 0, 0, 0, 0, G3_END, 0 };
    const uint32_t indirect_state[] = { (3u << 29) | (0x1du << 24) | (0x07u << 16) | 0x0800u | 2u, 0, 0, G3_END };
    const uint32_t i830_only[] = { (3u << 29) | (0x1cu << 24) | (0x01u << 19), G3_END };
    struct { const char *what; const uint32_t *w; unsigned n; } raw[] = {
        { "MI_LOAD_REGISTER_IMM", lri, 4 }, { "MI_STORE_DATA_IMM", store, 6 }, { "MI_BATCH_BUFFER_START (chaining)", chain, 4 },
        { "unknown 3D opcode", unknown3d, 2 }, { "3DPRIMITIVE without buffers", nobuf, 12 },
        { "LOAD_INDIRECT of a map state block", indirect_state, 4 }, { "i830-only MAP_COORD_SET", i830_only, 2 },
    };
    for (unsigned i = 0; i < sizeof(raw) / sizeof(raw[0]); i++) {
        e = exec_raw(f, batch, raw[i].w, raw[i].n);
        i915_port_stats(p, &st);
        if (e != -EACCES || st.faults) { fprintf(stderr, "gen3 verifier: %s -> %d (faults %u) %s\n", raw[i].what, e, st.faults, M.lastlog); exit(1); }
        CHECK(!bo_wait(f, batch, 100000000) && !M.error);
    }
    struct { const char *what; int kind; } rel3[] = {
        { "64x64 map beyond the 4 KiB object", 0 }, { "32x32 map declared CUBE (4x the rows)", 1 },
        { "TEXLD on an undeclared sampler", 2 }, { "tiled map, pitch 32 (part of a 512-byte tile)", 3 },
        { "depth test without a depth buffer", 4 }, { "indirect 3DPRIMITIVE", 5 },
        { "fenced map (MS3_USE_FENCE_REGS)", 6 },
    };
    for (unsigned i = 0; i < sizeof(rel3) / sizeof(rel3[0]); i++) {
        switch (rel3[i].kind) {
        case 0: n = g3_textured(w, r, &nr, surf, tex, 64, 64, 256, 0, 0, true); break;
        case 1: n = g3_textured(w, r, &nr, surf, tex, 32, 32, 128, 0, 1, true); break;
        case 2: n = g3_textured(w, r, &nr, surf, tex, 8, 8, 32, 0, 0, false); break;
        case 3: n = g3_textured(w, r, &nr, surf, tex, 8, 8, 32, 2u, 0, true); break;
        case 4: n = g3_flat(w, r, &nr, surf, (1u << 2) | (1u << 19)); break;
        case 6: n = g3_textured(w, r, &nr, surf, tex, 8, 8, 32, 4u, 0, true); break;
        default:
            n = g3_flat(w, r, &nr, surf, 1u << 2);
            for (unsigned k = 0; k < n; k++) if (w[k] == ((3u << 29) | (0x1fu << 24) | 8u)) { w[k] |= 1u << 23; break; }
            break;
        }
        e = exec_rel(f, batch, w, n, r, nr);
        i915_port_stats(p, &st);
        if (e != -EACCES || st.faults) { fprintf(stderr, "gen3 verifier: %s -> %d (faults %u) %s\n", rel3[i].what, e, st.faults, M.lastlog); exit(1); }
        CHECK(!bo_wait(f, batch, 100000000) && !M.error);
    }
    /* The same 32x32 map as a 2D map is inside the object: admitted. */
    n = g3_textured(w, r, &nr, surf, tex, 32, 32, 128, 0, 0, true);
    e = exec_rel(f, batch, w, n, r, nr);
    if (e) { fprintf(stderr, "gen3 32x32 2D map: %d %s\n", e, M.lastlog); exit(1); }
    CHECK(!bo_wait(f, surf, 100000000) && !M.error);
    /* Round 7: an X-tiled map (MS3_TILED_SURFACE, pitch 1024: two 512 x 8
     * gen3 tiles across) in an 8 KiB object is admitted, and the model
     * samples it in tiles: texel (x, y) lies at y * 512 + 4x of tile 0, not
     * at y * 1024 + 4x. */
    uint32_t tex8 = bo_create(f, 8192);
    static uint8_t tiled[8192];
    memset(tiled, 0, sizeof(tiled));
    for (uint32_t y = 0; y < 8; y++) for (uint32_t x = 0; x < 8; x++) { uint32_t v = g3_texel(x, y); memcpy(tiled + y * 512 + x * 4, &v, 4); }
    struct drm_i915_gem_pwrite tw8 = { .handle = tex8, .size = sizeof(tiled), .data_ptr = (uintptr_t)tiled };
    CHECK(!ioc(f, DRM_IOCTL_I915_GEM_PWRITE, &tw8));
    unsigned tiled_texels = M.g3.tiled_texels;
    n = g3_textured(w, r, &nr, surf, tex8, 8, 8, 1024, 2u, 0, true);
    e = exec_rel(f, batch, w, n, r, nr);
    if (e) { fprintf(stderr, "gen3 tiled map: %d %s\n", e, M.lastlog); exit(1); }
    CHECK(!bo_wait(f, surf, 100000000) && !M.error && M.g3.tiled_texels >= tiled_texels + 64);
    for (uint32_t y = 0; y < 8; y++) {
        CHECK(!bo_pread(f, surf, y * 256, px, sizeof(px)));
        for (uint32_t x = 0; x < 8; x++)
            if (px[x] != g3_texel(x, y)) { fprintf(stderr, "gen3 tiled texel (%u,%u): %08x, expected %08x\n", x, y, px[x], g3_texel(x, y)); exit(1); }
    }
    bo_close(f, tex8);
    i915_port_stats(p, &st);
    unsigned refused = st.refused_batches - refused0;
    CHECK(refused == 14 && !st.faults && !M.unpublished_tails && !M.gtt_outside);
    bo_close(f, tex); bo_close(f, surf); bo_close(f, batch); bo_close(f, target);
    CHECK(!linuxdrm_close(f));
    e = i915_port_destroy(p);
    if (e) fprintf(stderr, "destroy %04x: %d %s %s\n", device, e, M.error ? M.error : "", M.lastlog);
    CHECK(!e);
    check_handback();
    printf("PASS i915 port %04x (%s): flush page %s at %08x, engine up, 4 blits read back with a flush-page write per request, "
           "flat and textured 3D batches rendered by the model and read back (round 7: an X-tiled map sampled in tiles), %u gen3 "
           "verifier refusals, prologue first, hand-back\n",
           device, platform, cfg.ifp_bus ? "assigned by the platform" : "enabled by the firmware", IFP_BUS, refused);
}
static void scenario_gen3(void)
{
    /* 915G: the firmware left I915_IFPADDR disabled; upstream
     * intel_i915_setup_chipset_flush takes the page the platform reserved
     * (pci_bus_alloc_resource) and enables it (lead decision 5). */
    model_reset(0x2582, 0x2580, true);
    gen3_run(0x2582, 0x2580, "I915G");
}
static void scenario_gen3_945(void)
{
    /* 945G: the firmware enabled the flush page; upstream reads it back
     * (I915_IFPADDR bit 0) and the port writes no configuration register. */
    model_reset(0x2772, 0x2770, true);
    M.ifpaddr = IFP_BUS | 1u;
    gen3_run(0x2772, 0x2770, "I945G");
}
/* Round 5 (admission follows upstream): E7221 (INTEL_I915G_IDS, the 915G's
 * device info) and 945GME (INTEL_I945GM_IDS) bind as the module's own
 * table lists them, with the same submission, flush and verifier paths. */
static void scenario_gen3_upstream_ids(void)
{
    model_reset(0x258a, 0x2588, true);
    gen3_run(0x258a, 0x2588, "I915G");
    model_reset(0x27ae, 0x27ac, true);
    M.ifpaddr = IFP_BUS | 1u;
    gen3_run(0x27ae, 0x27ac, "I945GM");
}
static void scenario_gen3_noflush(void)
{
    /* 915GM without a flush page (firmware disabled, none reserved): the
     * IFPADDR enable is refused, upstream runs without chipset flushing,
     * the port brings up the GGTT, regions and GEM but no engine (no
     * request could be published), and hands everything back. */
    model_reset(0x2592, 0x2590, true);
    struct i915_port_config cfg = config(0x2592, 0x2590, true);
    cfg.ifp_bus = 0;
    struct i915_port *p = NULL;
    int e = i915_port_create(&IO, &cfg, &p);
    if (e) fprintf(stderr, "create 2592: %d (%s) %s\n", e, M.error ? M.error : "", M.lastlog);
    CHECK(!e);
    struct i915_port_stats st; i915_port_stats(p, &st);
    CHECK(st.graphics_ver == 3 && !st.engine && !strcmp(st.platform, "I915GM") && st.refused_writes >= 1);
    CHECK(!(M.regs[R_CTL / 4] & 1u) && !M.tail_writes && !M.ifpaddr && !M.ifp_writes);
    struct linuxdrm_file *f = NULL;
    if (!file_open(p, 3, &f)) {
        uint32_t t = bo_create(f, 4096), b = bo_create(f, 4096);
        CHECK(exec_blit(f, t, b, 1, false) < 0 && !M.tail_writes);   /* no engine: EXECBUFFER2 fails */
        bo_close(f, b); bo_close(f, t);
        CHECK(!linuxdrm_close(f));
    }
    e = i915_port_destroy(p);
    if (e) fprintf(stderr, "destroy 2592: %d %s %s\n", e, M.error ? M.error : "", M.lastlog);
    CHECK(!e);
    check_handback();
    printf("PASS i915 port 2592 (I915GM) without a flush page: IFPADDR enable refused, GEM without an engine, no request, hand-back\n");
}

/* Round 6 (lead decision: E7221 3D through Mesa 7.11.2's classic i915
 * context): the gen3 verifier tables its batches need. A flat triangle
 * drawn the way intel_tris.c intel_flush_prim (243-276) draws: LOAD_STATE_
 * IMMEDIATE_1 S0 (the vertex buffer's relocation) and S1 (vertex width and
 * pitch), then 3DPRIMITIVE PRIM_INDIRECT | PRIM_INDIRECT_SEQUENTIAL with the
 * vertex count and the start vertex. */
static unsigned g3_vb(uint32_t *b, struct rel *r, unsigned *nr, uint32_t surf, uint32_t vb, uint32_t delta, uint32_t s1,
                      uint32_t count, uint32_t start, uint32_t prim_flags, bool load_s0, uint32_t rect_oy)
{
    *nr = 0;
    unsigned n = g3_head(b, r, nr, surf, 3, 0xffffffffu, 0, 1u << 2);
    b[n++] = (3u << 29) | (0x1du << 24) | (0x06u << 16) | 4u;      /* PIXEL_SHADER_CONSTANTS: C0 = red */
    b[n++] = 1u; b[n++] = f2u(1); b[n++] = f2u(0); b[n++] = f2u(0); b[n++] = f2u(1);
    b[n++] = (3u << 29) | (0x1du << 24) | (0x05u << 16) | 2u;      /* MOV oC, C0 */
    b[n++] = 0x02203d00u; b[n++] = 0x01230000u; b[n++] = 0;
    b[n++] = (3u << 29) | (0x1du << 24) | (0x80u << 16) | 3u;      /* DRAWING_RECTANGLE: min, max, origin (buffer rows) */
    b[n++] = 0; b[n++] = rect_oy << 16; b[n++] = ((rect_oy + 15u) << 16) | 15u; b[n++] = rect_oy << 16;
    if (load_s0) {
        b[n++] = (3u << 29) | (0x1du << 24) | (0x04u << 16) | (1u << 4) | (1u << 5) | 1u;   /* S0, S1 */
        r[(*nr)++] = (struct rel){ n, vb, delta }; b[n++] = 0;
        b[n++] = s1;
    }
    b[n++] = (3u << 29) | (0x1fu << 24) | (1u << 23) | prim_flags | count;   /* TRILIST, sequential indirect */
    b[n++] = start;
    b[n++] = G3_END;
    if (n & 1) b[n++] = 0;
    return n;
}
static void scenario_gen3_classic(void)
{
    model_reset(0x258a, 0x2588, true);
    struct i915_port_config cfg = config(0x258a, 0x2588, true);
    struct i915_port *p = NULL;
    int e = i915_port_create(&IO, &cfg, &p);
    if (e) fprintf(stderr, "create 258a: %d (%s) %s\n", e, M.error ? M.error : "", M.lastlog);
    CHECK(!e);
    struct linuxdrm_file *f = NULL;
    CHECK(!file_open(p, 8, &f));
    uint32_t batch = bo_create(f, 8192), surf = bo_create(f, 16384), vb = bo_create(f, 4096), tex = bo_create(f, 4096);
    /* The triangle (0,0) (16,0) (0,16) as Mesa's vertex buffer holds it
     * (XYZ floats, S1 width = pitch = 3 dwords). */
    const float tri[9] = { 0, 0, 0, 16, 0, 0, 0, 16, 0 };
    CHECK(!bo_pwrite(f, vb, 0, tri, sizeof(tri)));
    uint32_t w[160];
    struct rel r[4];
    unsigned nr;
    const uint32_t S1 = (3u << 24) | (3u << 16);
    struct i915_port_stats st;
    /* Admitted and drawn: the model fetches the vertices from the buffer. */
    unsigned n = g3_vb(w, r, &nr, surf, vb, 0, S1, 3, 0, 0, true, 0);
    e = exec_rel(f, batch, w, n, r, nr);
    if (e) { fprintf(stderr, "gen3 classic: indirect triangle %d %s\n", e, M.lastlog); exit(1); }
    CHECK(!bo_wait(f, surf, 100000000) && !M.error && M.g3.indirect == 1);
    uint32_t px[16];
    CHECK(!bo_pread(f, surf, 1 * 256, px, sizeof(px)) && px[1] == 0xffff0000u && px[15] == 0);
    /* The last whole vertex of the 4 KiB buffer (start 338 + 3 vertices of
     * 12 bytes end at 4092): admitted. The drawing rectangle at rows 48-63
     * with its origin there (buffer coordinates: max = origin + 15, as Mesa
     * programs a mip level or cube face; the round-2..5 reading narrowed it
     * to nothing): admitted and drawn at row 49. */
    n = g3_vb(w, r, &nr, surf, vb, 0, S1, 3, 338, 0, true, 0);
    CHECK(!exec_rel(f, batch, w, n, r, nr) && !bo_wait(f, surf, 100000000) && !M.error);
    unsigned clamped0 = (i915_port_stats(p, &st), st.clamped_rects);
    n = g3_vb(w, r, &nr, surf, vb, 0, S1, 3, 0, 0, true, 48);
    e = exec_rel(f, batch, w, n, r, nr);
    if (e) { fprintf(stderr, "gen3 classic: drawing offset %d %s\n", e, M.lastlog); exit(1); }
    CHECK(!bo_wait(f, surf, 100000000) && !M.error);
    CHECK(!bo_pread(f, surf, 49 * 256, px, sizeof(px)) && px[1] == 0xffff0000u && px[15] == 0);
    i915_port_stats(p, &st);
    CHECK(st.clamped_rects == clamped0);                           /* max = 63: the buffer's last row, not narrowed */
    /* Texture maps of the classic driver: a 32x8 map with its whole chain
     * (MS4 MAX_LOD 20 quarter levels, SS2 MIPFILTER_LINEAR) in Mesa's 915
     * layout, 8 + 4 + 2 + 2 + 2 + 2 = 20 rows of 128 bytes (the round-4
     * extent, level 1 below 32 rows, exceeded the object); a 64x16 map whose
     * MAX_LOD carries six levels but whose sampler has no mip filter (Mesa's
     * GL_NEAREST: the miptree holds level 0 only, 16 rows of 256 bytes = the
     * whole 4 KiB object). */
    g3_ms4_lod = 20u << 9; g3_ss2 = 3u << 20;
    n = g3_textured(w, r, &nr, surf, tex, 32, 8, 128, 0, 0, true);
    e = exec_rel(f, batch, w, n, r, nr);
    if (e) { fprintf(stderr, "gen3 classic: wide mip-mapped map %d %s\n", e, M.lastlog); exit(1); }
    CHECK(!bo_wait(f, surf, 100000000) && !M.error);
    g3_ms4_lod = 24u << 9; g3_ss2 = 0;
    n = g3_textured(w, r, &nr, surf, tex, 64, 16, 256, 0, 0, true);
    e = exec_rel(f, batch, w, n, r, nr);
    if (e) { fprintf(stderr, "gen3 classic: map without mip filtering %d %s\n", e, M.lastlog); exit(1); }
    CHECK(!bo_wait(f, surf, 100000000) && !M.error);
    i915_port_stats(p, &st);
    unsigned refused0 = st.refused_batches;
    /* ...the same map with mip filtering reads past the object: refused. */
    g3_ss2 = 1u << 20;
    n = g3_textured(w, r, &nr, surf, tex, 64, 16, 256, 0, 0, true);
    e = exec_rel(f, batch, w, n, r, nr);
    CHECK(e == -EACCES && !bo_wait(f, batch, 100000000) && !M.error);
    g3_ms4_lod = 0; g3_ss2 = 0;
    /* Indirect primitives the verifier refuses. */
    struct { const char *what; uint32_t delta, s1, count, start, flags; bool s0; } vbad[] = {
        { "vertex past the buffer (start 339)", 0, S1, 3, 339, 0, true },
        { "S1 width 1 under an XYZ format (the format's 3 dwords counted)", 0, (1u << 24) | (1u << 16), 1, 1023, 0, true },
        { "no S0 in this batch", 0, S1, 3, 0, 0, false },
        { "indexed (PRIM_INDIRECT_ELTS)", 0, S1, 3, 0, 1u << 17, true },
        { "reserved bit 16", 0, S1, 3, 0, 1u << 16, true },
        { "start vertex beyond 16 bits", 0, S1, 3, 0x10000, 0, true },
        { "S1 bits outside width and pitch", 0, S1 | 1u, 3, 0, 0, true },
        { "S0 address bit 1", 2, S1, 3, 0, 0, true },
        { "S0 bits 31:28", 0x10000000u, S1, 3, 0, 0, true },
    };
    for (unsigned i = 0; i < sizeof(vbad) / sizeof(vbad[0]); i++) {
        n = g3_vb(w, r, &nr, surf, vb, vbad[i].delta, vbad[i].s1, vbad[i].count, vbad[i].start, vbad[i].flags, vbad[i].s0, 0);
        e = exec_rel(f, batch, w, n, r, nr);
        i915_port_stats(p, &st);
        if (e != -EACCES || st.faults) { fprintf(stderr, "gen3 classic: %s -> %d (faults %u) %s\n", vbad[i].what, e, st.faults, M.lastlog); exit(1); }
        CHECK(!bo_wait(f, batch, 100000000) && !M.error);
    }
    /* Exact lengths and reserved bits (raw batches). */
    const uint32_t dfltz[] = { (3u << 29) | (0x1du << 24) | (0x98u << 16) | 1u, 0, (0x20u << 23) | 2, G3_END };
    const uint32_t ps9[] = { (3u << 29) | (0x1du << 24) | (0x05u << 16) | 0x200u | 2u, 0x02203d00u, 0x01230000u, 0, G3_END, 0 };
    const uint32_t lsi12[] = { (3u << 29) | (0x1du << 24) | (0x04u << 16) | (1u << 12), 0, G3_END, 0 };
    const uint32_t map6[] = { (3u << 29) | (0x1du << 24) | (0x00u << 16) | 0x40u, 0, G3_END, 0 };
    const uint32_t consts[] = { (3u << 29) | (0x1du << 24) | (0x06u << 16) | 4u, 3u, 0, 0, 0, 0, G3_END, 0 };
    const uint32_t clear2[] = { (3u << 29) | (0x1du << 24) | (0x9cu << 16), 0, G3_END, 0 };
    const uint32_t indirect15[] = { (3u << 29) | (0x1du << 24) | (0x07u << 16) | 0x8000u, G3_END };
    const uint32_t bufinfo[] = { (3u << 29) | (0x1du << 24) | (0x8eu << 16) | 0x10u | 1u, 3u << 24, 0, G3_END };
    const uint32_t tiled_blt[] = { (2u << 29) | (0x53u << 22) | (3u << 20) | (1u << 15) | 6u, (3u << 24) | (0xccu << 16) | 64u, 0,
                                   (1u << 16) | 16u, 0, 0, 64u, 0, G3_END, 0 };
    struct { const char *what; const uint32_t *w; unsigned n; } raw[] = {
        { "DEFAULT_Z longer than its table length (hiding a store)", dfltz, 4 },
        { "PIXEL_SHADER_PROGRAM with bit 9 (outside the 9-bit length)", ps9, 6 },
        { "LOAD_STATE_IMMEDIATE_1 reserved bit 12", lsi12, 4 }, { "MAP_STATE reserved bit 6", map6, 4 },
        { "PIXEL_SHADER_CONSTANTS length against its mask", consts, 8 }, { "CLEAR_PARAMETERS of 2 dwords", clear2, 4 },
        { "LOAD_INDIRECT bit 15", indirect15, 2 }, { "BUFFER_INFO with bits above its length", bufinfo, 4 },
        { "XY_SRC_COPY_BLT with XY_SRC_TILED", tiled_blt, 10 },
    };
    for (unsigned i = 0; i < sizeof(raw) / sizeof(raw[0]); i++) {
        e = exec_raw(f, batch, raw[i].w, raw[i].n);
        i915_port_stats(p, &st);
        if (e != -EACCES || st.faults) { fprintf(stderr, "gen3 classic: %s -> %d (faults %u) %s\n", raw[i].what, e, st.faults, M.lastlog); exit(1); }
        CHECK(!bo_wait(f, batch, 100000000) && !M.error);
    }
    i915_port_stats(p, &st);
    unsigned refused = st.refused_batches - refused0;
    CHECK(refused == 1 + sizeof(vbad) / sizeof(vbad[0]) + sizeof(raw) / sizeof(raw[0]));
    CHECK(st.indirect_prims == 3 && !st.faults && !M.unpublished_tails && !M.gtt_outside);
    bo_close(f, tex); bo_close(f, vb); bo_close(f, surf); bo_close(f, batch);
    CHECK(!linuxdrm_close(f));
    e = i915_port_destroy(p);
    if (e) fprintf(stderr, "destroy 258a: %d %s %s\n", e, M.error ? M.error : "", M.lastlog);
    CHECK(!e);
    check_handback();
    printf("PASS i915 port 258a (E7221, the classic i915 context's batches): sequential indirect triangle drawn from a vertex "
           "buffer, the buffer's last vertex admitted, a drawing offset in buffer coordinates drawn unnarrowed, Mesa's 915 "
           "layout of a wide mip-mapped map and a map without mip filtering admitted; %u refusals (vertex fetch past the "
           "buffer or the format, no S0, indices, reserved bits, start, S0/S1 bits, mip filtering past the object, table "
           "lengths, program length bits, constants, clear parameters, LOAD_INDIRECT, tiled blit)\n", refused);
}

/* The 2D owner's lease callbacks on the same model (drivers/video/intel2d
 * driver.c read_reg/write_reg/read_pte/write_pte/publish/status/now). */
static void scenario_handover(void)
{
    model_reset(0x3582, 0x3580, false);
    M.regs[R_HWS_PGA / 4] = 0x07000000u;                 /* firmware values the owner saves */
    static struct intel_engine engine;
    memset(&engine, 0, sizeof(engine));
    struct fb_device d = {.width = 64, .height = 16, .pitch = 256, .size = 4096, .phys = GMADR_BUS, .mapped = M.scan,
        .bpp = 32, .present = true, .handle = 1, .generation = 42, .red_size = 8, .red_pos = 16, .green_size = 8,
        .green_pos = 8, .blue_size = 8};
    owner_io = (struct intel_io){0, o_read, o_write, o_pte, o_set_pte, o_publish, o_status, o_now, o_relax, o_valid};
    CHECK(!intel_reserve(&engine, &d, &owner_io, (uint32_t *)(M.window + RAM_PAGES * 4096u),
                         WINDOW_BUS + RAM_PAGES * 4096u, ENTRIES, 0x3582));
    /* A foreign valid entry in the middle of the aperture: the window is
     * the longest run of invalid entries below the owner's own (decision 2). */
    M.gtt[0x4000] = 0x01234001u;
    CHECK(!intel_engine_start(&engine));
    CHECK(!intel_engine_selfcheck(&engine, o_now(0) + INTEL_WAIT_US));
    struct fb_rect r = {0, 0, 8, 4};
    CHECK(!engine.ops.fill_rect(&engine, &r, 0x00ff00ffu));
    uint32_t px; memcpy(&px, M.scan, 4); CHECK(px == 0x00ff00ffu);
    /* Hand-over: the 2D ring stops, everything it changed is put back. */
    struct intel_handover h;
    CHECK(!intel_engine_handover(&engine, &h));
    CHECK(h.window_first == 0x4001u && h.window_pages == engine.first - 0x4001u && h.hws == 0x07000000u);
    CHECK(!(M.regs[R_CTL / 4] & 1u) && M.regs[R_HWS_PGA / 4] == 0x07000000u);
    struct i915_port_config cfg = config(0x3582, 0x3580, false);
    cfg.gtt_first = h.window_first; cfg.gtt_count = h.window_pages; cfg.hws_pga = h.hws; cfg.hwstam = h.hwstam;
    M.win_first = h.window_first; M.win_pages = h.window_pages;
    unsigned outside = M.gtt_outside;
    struct i915_port *p = NULL;
    CHECK(!i915_port_create(&IO, &cfg, &p));
    CHECK(engine.ops.fill_rect(&engine, &r, 0) != 0);     /* the 2D path refuses while handed */
    /* P3: the platform's hardware probe on the port (two verified blits read back). */
    unsigned batches = M.batches;
    CHECK(!i915_port_selftest(p, 2, 0x5a5a1234u) && M.batches == batches + 2 && !M.error);
    struct linuxdrm_file *f;
    CHECK(!file_open(p, 9, &f));
    uint32_t target = bo_create(f, 4096), batch = bo_create(f, 4096);
    for (unsigned i = 0; i < 8; i++) {
        CHECK(!exec_blit(f, target, batch, 0x77000000u | i, false));
        CHECK(!bo_wait(f, target, 100000000));
        uint32_t got = 0;
        CHECK(!bo_pread(f, target, 0x100, &got, 4) && got == (0x77000000u | i));
    }
    CHECK(!M.error && !M.unpublished_tails && M.gtt_outside == outside);   /* the port wrote only its window */
    struct i915_port_stats st;
    i915_port_stats(p, &st);
    CHECK(st.window_pages == h.window_pages && st.ram_pages == WINDOW_PAGES && st.runs && st.pages_used == M.run_pages);
    bo_close(f, batch); bo_close(f, target);
    CHECK(!linuxdrm_close(f));
    CHECK(!i915_port_destroy(p));
    CHECK(!M.runs_live);                                  /* every run back with the port */
    /* Take-back: the window, HWS_PGA and HWSTAM are as the owner left them;
     * the 2D ring starts again and passes its self-check. */
    CHECK(!intel_engine_takeback(&engine, o_now(0) + INTEL_WAIT_US));
    CHECK(engine.active && !engine.quarantined && !engine.handed);
    CHECK(!engine.ops.fill_rect(&engine, &r, 0x0000ff00u));
    memcpy(&px, M.scan, 4); CHECK(px == 0x0000ff00u);
    CHECK(!intel_engine_stop(&engine));
    for (unsigned i = 0; i < h.window_pages; i++) CHECK(M.gtt[h.window_first + i] == 0);
    for (unsigned i = 0; i < OWNER_PAGES; i++) CHECK(M.gtt[engine.first + i] == 0);
    CHECK(M.gtt[0x4000] == 0x01234001u);
    CHECK(M.regs[R_HWS_PGA / 4] == 0x07000000u && !(M.regs[R_CTL / 4] & 1u));
    CHECK(!M.error && M.allocs == M.frees);
    printf("PASS i915 port hand-over: intel2d ring -> stop/restore -> window = the free aperture below the owner (%u entries, decision 2) -> port create, 8 EXECBUFFER2 on page runs, destroy -> take-back, 2D self-check and fill\n", h.window_pages);
}

/* Round 5: the gen3 hand-over by the real 2D owner (intel2d/engine.c): a
 * 945GM whose flush page the owner enabled at its start (driver.c), the 2D
 * ring publishing through it, stopped and restored, the module bound on the
 * free run below the owner's entries, batches, unbind, take-back with the
 * 32-bit HWSTAM put back, the 2D self-check and a fill. */
static int o_publish3(void *c, const void *p, unsigned bytes, struct intel_wait *w)
{ (void)c; (void)p; (void)bytes; (void)w; M.ifp_writes++; return 0; }
static void scenario_handover_gen3(void)
{
    model_reset(0x27a2, 0x27a0, true);
    M.ifpaddr = IFP_BUS | 1u;
    M.regs[R_HWS_PGA / 4] = 0x07000000u;
    M.regs[R_HWSTAM / 4] = 0xfffffffeu;                  /* gen3: a 32-bit mask */
    static struct intel_engine engine;
    memset(&engine, 0, sizeof(engine));
    struct fb_device d = {.width = 64, .height = 16, .pitch = 256, .size = 4096, .phys = GMADR_BUS, .mapped = M.scan,
        .bpp = 32, .present = true, .handle = 1, .generation = 42, .red_size = 8, .red_pos = 16, .green_size = 8,
        .green_pos = 8, .blue_size = 8};
    owner_io = (struct intel_io){0, o_read, o_write, o_pte, o_set_pte, o_publish3, o_status, o_now, o_relax, o_valid};
    CHECK(!intel_reserve(&engine, &d, &owner_io, (uint32_t *)(M.window + RAM_PAGES * 4096u),
                         WINDOW_BUS + RAM_PAGES * 4096u, ENTRIES, 0x27a2));
    CHECK(!intel_engine_start(&engine));
    CHECK(!intel_engine_selfcheck(&engine, o_now(0) + INTEL_WAIT_US));
    struct fb_rect r = {0, 0, 8, 4};
    CHECK(!engine.ops.fill_rect(&engine, &r, 0x00ff00ffu));
    uint32_t px; memcpy(&px, M.scan, 4); CHECK(px == 0x00ff00ffu);
    CHECK(!M.unpublished_tails);                          /* every 2D TAIL followed a flush-page write */
    struct intel_handover h;
    CHECK(!intel_engine_handover(&engine, &h));
    CHECK(h.window_first == 0x200u && h.window_pages == engine.first - 0x200u && h.hws == 0x07000000u &&
          h.hwstam == 0xfffffffeu);
    struct i915_port_config cfg = config(0x27a2, 0x27a0, true);
    cfg.gtt_first = h.window_first; cfg.gtt_count = h.window_pages; cfg.hws_pga = h.hws; cfg.hwstam = h.hwstam;
    M.win_first = h.window_first; M.win_pages = h.window_pages;
    unsigned outside = M.gtt_outside;
    struct i915_port *p = NULL;
    int e = i915_port_create(&IO, &cfg, &p);
    if (e) { fprintf(stderr, "create 27a2 on the hand-over: %d %s\n", e, M.lastlog); exit(1); }
    CHECK(engine.ops.fill_rect(&engine, &r, 0) != 0);     /* the 2D path refuses while handed */
    unsigned batches = M.batches;
    CHECK(!i915_port_selftest(p, 2, 0x5a5a1234u) && M.batches == batches + 2 && !M.error);
    CHECK(!M.error && !M.unpublished_tails && M.gtt_outside == outside);
    CHECK(!i915_port_destroy(p));
    CHECK(!M.runs_live);
    CHECK((M.regs[R_HWSTAM / 4]) == 0xfffffffeu && M.regs[R_HWS_PGA / 4] == 0x07000000u);
    CHECK(!intel_engine_takeback(&engine, o_now(0) + INTEL_WAIT_US));
    CHECK(engine.active && !engine.quarantined && !engine.handed);
    CHECK(!engine.ops.fill_rect(&engine, &r, 0x0000ff00u));
    memcpy(&px, M.scan, 4); CHECK(px == 0x0000ff00u);
    CHECK(!intel_engine_stop(&engine));
    for (unsigned i = 0; i < h.window_pages; i++) CHECK(M.gtt[h.window_first + i] == 0);
    CHECK(!M.error && !M.unpublished_tails && M.allocs == M.frees && !M.outside_lease);
    printf("PASS i915 port gen3 hand-over (945GM): intel2d gen3 ring publishing through the flush page -> stop/restore "
           "-> window %u entries -> module bound, hardware probe, unbind -> take-back (32-bit HWSTAM restored), 2D "
           "self-check and fill\n", h.window_pages);
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    M.window = aligned_alloc(4096, (size_t)(RAM_PAGES + OWNER_PAGES) * 4096u);
    M.scan = aligned_alloc(4096, SCAN_BYTES);
    uint8_t *w = M.window, *scan = M.scan;
    model_platform_init();
    const char *only = argc > 1 ? argv[1] : NULL;
#define RUN(name, call) do { if (!only || !strcmp(only, name)) { call; } } while (0)
    RUN("submit-830", scenario_submit(0x3577, 0x3575, true, "I830"));
    RUN("submit-845", scenario_submit(0x2562, 0x2560, true, "I845G"));
    RUN("submit-855", scenario_submit(0x3582, 0x3580, false, "I85X"));
    RUN("submit-865", scenario_submit(0x2572, 0x2570, false, "I865G"));
    RUN("faults", scenario_faults());
    RUN("verifier", scenario_verifier());
    RUN("verifier-state", scenario_verifier_state());
    RUN("gen3", scenario_gen3());
    RUN("gen3-945", scenario_gen3_945());
    RUN("gen3-noflush", scenario_gen3_noflush());
    RUN("gen3-upstream-ids", scenario_gen3_upstream_ids());
    RUN("gen3-classic", scenario_gen3_classic());
    RUN("handover-gen3", scenario_handover_gen3());
    RUN("handover", scenario_handover());
    if (only && !strcmp(only, "lost")) scenario_lost();   /* last: leaves the device quarantined */
#undef RUN
    free(w); free(scan);
    printf("PASS i915 port: %s\n", only ? only : "all scenarios but lost");
    return 0;
}
