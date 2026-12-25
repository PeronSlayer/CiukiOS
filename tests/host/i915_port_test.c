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
#include "i915_port_linux.h"   /* fx-h6vma: the Linux-side helper's record */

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

/* ---- round 8: the GTT mmap path (gem/i915_gem_mman.c on the layer's maps) --
 * The client side of libdrm's drm_intel_gem_bo_map_gtt at the layer's seam:
 * GEM_MMAP_GTT gives the object's mmap offset, linuxdrm_map is mmap(2) of
 * it (the module's i915_gem_mmap), linuxdrm_map_pages the page faults
 * (vm_fault_gtt: the object pinned mappable with its fence register, the
 * aperture frames inserted through remap_io_mapping), and a CPU access to a
 * frame is the model's aperture_rw (GTT entry, fence, swizzle), as the
 * hardware serves it. The raw bytes (PREAD) of what was written through
 * the map are checked against Linux's own model of the fenced view,
 * gem/selftests/i915_gem_mman.c tiled_offset (42-87) with setup_tile_size
 * (288-310): X and Y, the swizzles 9/9_10/9_11/9_10_11 on the object
 * offset (the bit-17 forms depend on each page's physical address: the
 * selftest skips them, 365-372, and so does this check). */
struct ref_tile { unsigned width, height, stride, size, tiling, swizzle; };
static uint64_t ref_swizzle_bit(unsigned bit, uint64_t offset) { return (offset & (1ull << bit)) >> (bit - 6); }
static uint64_t ref_tiled_offset(const struct ref_tile *t, uint64_t v)
{
    if (t->tiling == I915_TILING_NONE) return v;
    uint64_t y = v / t->stride, x = v % t->stride;
    v = (y / t->height) * t->stride * t->height;
    y %= t->height;
    if (t->tiling == I915_TILING_X) {
        v += y * t->width;
        v += (x / t->width) << t->size;
        v += x % t->width;
    } else {
        /* 945: span 16, column 512; 915: span 32, column 256 (the
         * selftest's constants); gen2's 128 x 16 Y tile: a column of 256
         * (i915_gpu_model.h y_tile_offset). */
        unsigned span = t->width == 128 ? 16u : 32u, column = span * t->height;
        v += y * span;
        v += (x / span) * column;
        v += x % span;
    }
    switch (t->swizzle) {
    case I915_BIT_6_SWIZZLE_9: v ^= ref_swizzle_bit(9, v); break;
    case I915_BIT_6_SWIZZLE_9_10: v ^= ref_swizzle_bit(9, v) ^ ref_swizzle_bit(10, v); break;
    case I915_BIT_6_SWIZZLE_9_11: v ^= ref_swizzle_bit(9, v) ^ ref_swizzle_bit(11, v); break;
    case I915_BIT_6_SWIZZLE_9_10_11: v ^= ref_swizzle_bit(9, v) ^ ref_swizzle_bit(10, v) ^ ref_swizzle_bit(11, v); break;
    }
    return v;
}
static void ref_tile_size(struct ref_tile *t, bool gen2, bool y128)
{
    if (gen2) { t->height = 16; t->width = 128; t->size = 11; }
    else if (t->tiling == I915_TILING_Y && y128) { t->height = 32; t->width = 128; t->size = 12; }
    else { t->height = 8; t->width = 512; t->size = 12; }
}
static int set_tiling(struct linuxdrm_file *f, uint32_t h, uint32_t tiling, uint32_t stride, uint32_t *swizzle)
{
    struct drm_i915_gem_set_tiling t = { .handle = h, .tiling_mode = tiling, .stride = stride };
    int e = ioc(f, DRM_IOCTL_I915_GEM_SET_TILING, &t);
    if (!e && swizzle) *swizzle = t.swizzle_mode;
    return e ? e : t.tiling_mode == tiling ? 0 : -EINVAL;
}
static uint64_t mmap_gtt(struct linuxdrm_file *f, uint32_t h)
{
    struct drm_i915_gem_mmap_gtt m = { .handle = h };
    int e = ioc(f, DRM_IOCTL_I915_GEM_MMAP_GTT, &m);
    if (e) fprintf(stderr, "MMAP_GTT: %d %s\n", e, M.lastlog);
    CHECK(!e && m.offset && !(m.offset & 4095u));
    return m.offset;
}
/* One mapping of `bytes` at `offset`, every page faulted (the adapter's
 * MAP does the same, MAP_POPULATE): the frames. */
static struct linuxdrm_mapping *map_all(struct linuxdrm_file *f, uint64_t offset, uint32_t bytes, int writable,
                                        struct linuxdrm_map_page *pg)
{
    struct linuxdrm_mapping *m = NULL;
    const void *space = NULL;
    int e = linuxdrm_map(f, offset, bytes, writable, &m, &space);
    if (e) fprintf(stderr, "map: %d %s\n", e, M.lastlog);
    CHECK(!e && m && space && linuxdrm_map_size(m) == bytes / 4096u);
    e = linuxdrm_map_pages(m, 0, bytes / 4096u, pg);
    if (e) fprintf(stderr, "map pages: %d %s (%s)\n", e, M.lastlog, M.error ? M.error : "-");
    CHECK(!e);
    return m;
}
/* The CPU's access to the mapping's page i (the aperture frame). */
static void cpu_rw(const struct linuxdrm_map_page *pg, uint32_t pages, uint8_t *buf, bool write)
{
    for (uint32_t i = 0; i < pages; i++) {
        CHECK(pg[i].valid && !pg[i].ram && pg[i].caching == LINUXDRM_CACHING_WC);
        CHECK(pg[i].frame >= GMADR_BUS && pg[i].frame + 4096u <= (uint64_t)GMADR_BUS + APERTURE);
        CHECK(!aperture_rw((uint32_t)(pg[i].frame - GMADR_BUS), buf + (size_t)i * 4096u, 4096u, write));
    }
}
static uint8_t gtt_pattern(uint32_t i, uint32_t salt) { return (uint8_t)((i * 131u + (i >> 9) * 7u + salt) ^ (i >> 13)); }
/* A whole tiled object written through its GTT map, its raw bytes against
 * the reference layout, read back through the map. */
/* exact 1: the raw bytes where the reference puts them; 0: not checked
 * (a page-dependent swizzle); -1: some raw bytes elsewhere (the memory
 * swizzled while Linux reports none). */
static void check_tiled_object(struct linuxdrm_file *f, uint32_t h, uint32_t bytes, struct ref_tile *t, int exact,
                               uint32_t salt, const char *what)
{
    static uint8_t lin[1u << 20], raw[1u << 20], back[1u << 20];
    static struct linuxdrm_map_page pg[256];
    CHECK(bytes <= sizeof(lin));
    for (uint32_t i = 0; i < bytes; i++) lin[i] = gtt_pattern(i, salt);
    struct linuxdrm_mapping *m = map_all(f, mmap_gtt(f, h), bytes, 1, pg);
    cpu_rw(pg, bytes / 4096u, lin, true);
    CHECK(!bo_pread(f, h, 0, raw, bytes));
    unsigned wrong = 0, first = UINT32_MAX;
    for (uint32_t v = 0; exact && v < bytes; v++) {
        uint64_t o = ref_tiled_offset(t, v);
        if (o >= bytes) continue;
        if (raw[o] != lin[v]) { wrong++; if (first == UINT32_MAX) first = v; }
    }
    if (exact < 0) CHECK(wrong);
    else if (wrong) {
        fprintf(stderr, "%s: %u of %u raw bytes not where Linux's tiled_offset puts them (first linear byte %u, tiling %u stride "
                "%u swizzle %u)\n", what, wrong, bytes, first, t->tiling, t->stride, t->swizzle);
        exit(1);
    }
    if (t->tiling != I915_TILING_NONE) CHECK(memcmp(raw, lin, bytes));   /* the fence moved the bytes */
    memset(back, 0, bytes);
    cpu_rw(pg, bytes / 4096u, back, false);
    CHECK(!memcmp(back, lin, bytes));
    CHECK(!linuxdrm_unmap(m));
}
static uint32_t fence_value(unsigned i) { return M.regs[(0x2000u + ((i & 8u) << 9) + (i & 7u) * 4u) / 4]; }
static unsigned fences_valid(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < 16; i++) n += fence_value(i) & 1u;
    return n;
}
static void gtt_mmap_run(uint16_t device, uint16_t bridge, bool gen3, const char *what, uint32_t dcc, bool unreadable)
{
    model_reset(device, bridge, gen3);
    M.regs[0x10200u / 4] = dcc;
    M.dcc_unreadable = unreadable;
    M.hw_dcc = dcc;
    if (gen3) M.ifpaddr = IFP_BUS | 1u;
    struct i915_port_config cfg = config(device, bridge, gen3);
    if (gen3) cfg.ifp_bus = 0;
    /* The chip's aperture above the window start (32 MiB), as production
     * leases it (contract 16.1): room for power-of-two fence regions. */
    cfg.gtt_count = ENTRIES - WINDOW_FIRST;
    cfg.ram_pages = RAM_PAGES - 1024;
    M.win_pages = cfg.gtt_count;
    struct i915_port *p = NULL;
    int e = i915_port_create(&IO, &cfg, &p);
    if (e) fprintf(stderr, "create %04x: %d (%s) %s\n", device, e, M.error ? M.error : "", M.lastlog);
    CHECK(!e);
    struct linuxdrm_file *f = NULL;
    CHECK(!file_open(p, 9, &f));
    int version = 0;
    CHECK(!getparam(f, I915_PARAM_MMAP_GTT_VERSION, &version) && version == 4);   /* i915_gem_mmap_gtt_version */
    bool gen2 = !gen3, y128 = gen3 && model_945();
    uint32_t region = gen2 ? 512u << 10 : 1u << 20;     /* i915_gem_fence_size: the smallest fence region */
    unsigned nfences = y128 ? 16u : 8u;
    /* (1) An untiled object: write-combined aperture frames, its bytes. */
    uint32_t lin_h = bo_create(f, 65536);
    struct ref_tile none = { .tiling = I915_TILING_NONE };
    check_tiled_object(f, lin_h, 65536, &none, true, 1, "untiled");
    CHECK(!fences_valid());
    /* (2) X tiles, (3) Y tiles: whole objects through the fence. */
    uint32_t swz = 0;
    uint32_t xh = bo_create(f, region);
    CHECK(!set_tiling(f, xh, I915_TILING_X, gen2 ? 1024 : 2048, &swz));
    struct ref_tile x = { .tiling = I915_TILING_X, .stride = gen2 ? 1024 : 2048, .swizzle = swz };
    ref_tile_size(&x, gen2, y128);
    /* The raw layout is checked exactly where Linux knows the swizzle and it
     * does not depend on the page (not 9/10/17: DCC dual-channel with the
     * bit-17 XOR, which GET_TILING reports as 9/10; not an unreadable
     * MCHBAR, reported as none while the memory swizzles). */
    bool bit17 = (dcc & 3u) == 2u && !(dcc & (1u << 10)) && (dcc & (1u << 9));
    int exact = unreadable ? -1 : !bit17;
    if (unreadable) CHECK(swz == I915_BIT_6_SWIZZLE_NONE);   /* Linux's report (detect_bit_6_swizzle 718-735) */
    unsigned revokes0 = model_revokes, cpu0 = M.cpu_fenced_spans;
    check_tiled_object(f, xh, region, &x, exact, 2, "X");
    CHECK(fences_valid() == 1 && M.cpu_fenced_spans > cpu0);
    uint32_t yh = bo_create(f, region);
    uint32_t ystride = gen2 ? 1024 : y128 ? 1024 : 2048;
    CHECK(!set_tiling(f, yh, I915_TILING_Y, ystride, &swz));
    if (unreadable) CHECK(swz == I915_BIT_6_SWIZZLE_NONE);
    struct ref_tile y = { .tiling = I915_TILING_Y, .stride = ystride, .swizzle = swz };
    ref_tile_size(&y, gen2, y128);
    unsigned yspans = M.cpu_y_spans;
    check_tiled_object(f, yh, region, &y, exact, 3, "Y");
    CHECK(M.cpu_y_spans > yspans && fences_valid() == 2);
    /* Y fence register: bit 12, pitch in 128-byte units on the 945 class
     * (i915_write_fence_reg 122-132). */
    bool yreg = false;
    for (unsigned i = 0; i < nfences; i++)
        if ((fence_value(i) & 1u) && (fence_value(i) & (1u << 12)))
            yreg = ((fence_value(i) >> 4) & 0xfu) == (unsigned)__builtin_ctz(ystride / (gen2 || y128 ? 128u : 512u));
    CHECK(yreg);
    /* (4) A tiling change revokes the object's GTT maps (set_tiling ->
     * i915_gem_object_release_mmap_gtt); the next fault maps it linear. */
    static struct linuxdrm_map_page pg[256];
    static uint8_t buf[1u << 20], again[1u << 20];
    struct linuxdrm_mapping *m = map_all(f, mmap_gtt(f, xh), region, 1, pg);
    revokes0 = model_revokes;
    CHECK(!set_tiling(f, xh, I915_TILING_NONE, 0, NULL));
    CHECK(model_revokes > revokes0);
    CHECK(!linuxdrm_map_pages(m, 0, region / 4096u, pg));
    cpu_rw(pg, region / 4096u, buf, false);
    CHECK(!bo_pread(f, xh, 0, again, region) && !memcmp(buf, again, region));   /* now the bytes themselves */
    CHECK(!linuxdrm_unmap(m));
    /* (5) More tiled objects than fence registers, each mapped (every
     * fault takes a fence; an idle fence is stolen, its object's map
     * revoked: fence_update -> i915_vma_revoke_mmap), then the first one
     * faulted again: a fence again, its bytes intact. */
    uint32_t th[17];
    struct linuxdrm_mapping *tm[17];
    static struct linuxdrm_map_page tpg[17][128];
    uint32_t tbytes = region, tstride = 512;             /* the smallest fence region; 512 is a pitch of both */
    static uint8_t first_lin[1u << 20];
    revokes0 = model_revokes;
    uint64_t revoked0 = model_revoked_bytes;
    for (unsigned k = 0; k <= nfences; k++) {
        th[k] = bo_create(f, tbytes);
        CHECK(!set_tiling(f, th[k], I915_TILING_X, tstride, NULL));
        tm[k] = map_all(f, mmap_gtt(f, th[k]), k ? 4096u : tbytes, 1, k ? tpg[k] : pg);
        if (!k) {
            for (uint32_t i = 0; i < tbytes; i++) first_lin[i] = gtt_pattern(i, 77);
            cpu_rw(pg, tbytes / 4096u, first_lin, true);
        }
    }
    CHECK(model_revokes > revokes0 && model_revoked_bytes - revoked0 >= tbytes);
    CHECK(!linuxdrm_map_pages(tm[0], 0, tbytes / 4096u, pg));
    memset(buf, 0, tbytes);
    cpu_rw(pg, tbytes / 4096u, buf, false);
    CHECK(!memcmp(buf, first_lin, tbytes));
    unsigned steals = model_revokes - revokes0;
    for (unsigned k = 0; k <= nfences; k++) { CHECK(!linuxdrm_unmap(tm[k])); bo_close(f, th[k]); }
    /* (6) A read-only map, and a CPU (write-back) mmap offset of the same
     * object: vm_fault_cpu inserts the object's own pages (layer pages). */
    {
        struct drm_i915_gem_mmap_offset mo = { .handle = lin_h, .flags = I915_MMAP_OFFSET_WB };
        CHECK(!ioc(f, DRM_IOCTL_I915_GEM_MMAP_OFFSET, &mo) && mo.offset);
        struct linuxdrm_mapping *cm = NULL;
        const void *space = NULL;
        CHECK(!linuxdrm_map(f, mo.offset, 65536, 0, &cm, &space));
        static struct linuxdrm_map_page cp[16];
        CHECK(!linuxdrm_map_pages(cm, 0, 16, cp));
        static uint8_t raw[65536];
        CHECK(!bo_pread(f, lin_h, 0, raw, sizeof(raw)));
        for (unsigned i = 0; i < 16; i++) {
            CHECK(cp[i].valid && cp[i].ram && cp[i].caching == LINUXDRM_CACHING_CACHED);
            uint8_t *pp = bus_ptr((uint32_t)cp[i].frame, 4096);
            CHECK(pp && !memcmp(pp, raw + i * 4096u, 4096));
        }
        CHECK(!linuxdrm_unmap(cm));
        /* Round 9: WC and UC need PAT (i915_gem_mmap_offset_ioctl 832-846);
         * the module's pat_enabled() is the layer's (the platform's PAT).
         * With PAT the WC offset maps the object's pages write-combined:
         * the layer changed their runs' type first (set_caching, every
         * alias one type) and the bytes are the object's; a UC offset of
         * the same pages keeps that one type. Without PAT: -ENODEV, as
         * Linux without PAT. */
        unsigned conv0 = M.caching_calls;
        mo = (struct drm_i915_gem_mmap_offset){ .handle = lin_h, .flags = I915_MMAP_OFFSET_WC };
        CHECK(!ioc(f, DRM_IOCTL_I915_GEM_MMAP_OFFSET, &mo) && mo.offset);
        CHECK(!linuxdrm_map(f, mo.offset, 65536, 1, &cm, &space));
        CHECK(!linuxdrm_map_pages(cm, 0, 16, cp));
        for (unsigned i = 0; i < 16; i++) {
            CHECK(cp[i].valid && cp[i].ram && cp[i].caching == LINUXDRM_CACHING_WC);
            CHECK(M.caching[((uint32_t)cp[i].frame - WINDOW_BUS) / 4096u] == LINUXDRM_CACHING_WC);
            uint8_t *pp = bus_ptr((uint32_t)cp[i].frame, 4096);
            CHECK(pp && !memcmp(pp, raw + i * 4096u, 4096));
        }
        CHECK(M.caching_calls > conv0);
        CHECK(!linuxdrm_unmap(cm));
        mo = (struct drm_i915_gem_mmap_offset){ .handle = lin_h, .flags = I915_MMAP_OFFSET_UC };
        CHECK(!ioc(f, DRM_IOCTL_I915_GEM_MMAP_OFFSET, &mo) && mo.offset);
        CHECK(!linuxdrm_map(f, mo.offset, 4096, 0, &cm, &space));
        CHECK(!linuxdrm_map_pages(cm, 0, 1, cp) && cp[0].caching == LINUXDRM_CACHING_WC);
        CHECK(!linuxdrm_unmap(cm));
        M.no_pat = true;
        mo = (struct drm_i915_gem_mmap_offset){ .handle = lin_h, .flags = I915_MMAP_OFFSET_WC };
        CHECK(ioc(f, DRM_IOCTL_I915_GEM_MMAP_OFFSET, &mo) == -ENODEV);
        mo = (struct drm_i915_gem_mmap_offset){ .handle = lin_h, .flags = I915_MMAP_OFFSET_UC };
        CHECK(ioc(f, DRM_IOCTL_I915_GEM_MMAP_OFFSET, &mo) == -ENODEV);
        M.no_pat = false;
    }
    /* (7) Ordinary process ioctls have no implicit VMA transport and may
     * never receive a kernel pointer. native-mmap tests the explicit one. */
    {
        struct drm_i915_gem_mmap mm = { .handle = lin_h, .size = 4096 };
        CHECK(ioc(f, DRM_IOCTL_I915_GEM_MMAP, &mm) == -ENODEV && !mm.addr_ptr);
    }
    bo_close(f, lin_h); bo_close(f, xh); bo_close(f, yh);
    CHECK(!M.error);
    CHECK(!linuxdrm_close(f));
    e = i915_port_destroy(p);
    if (e) fprintf(stderr, "destroy %04x: %d %s %s\n", device, e, M.error ? M.error : "", M.lastlog);
    CHECK(!e);
    for (unsigned i = WINDOW_FIRST; i < ENTRIES; i++) CHECK(M.gtt[i] == 0);
    M.win_pages = WINDOW_PAGES;
    check_handback();
    printf("PASS i915 GTT mmap %04x (%s): mmap GTT version 4; an untiled object, an X-tiled and a Y-tiled one written "
           "through their GTT maps (write-combined aperture frames, %u CPU spans through a fence, %u through a Y fence), "
           "the raw bytes where Linux's tiled_offset puts them%s; a tiling change revoked the map and the next fault mapped "
           "the bytes; %u tiled maps on %u fence registers: %u revokes (fence steals), the first object faulted again intact; "
           "a write-back CPU mmap offset maps the object's pages; with PAT a WC offset maps them write-combined (their runs changed first, one type per page) and UC keeps that type, WC/UC -ENODEV without PAT; ordinary GEM_MMAP -ENODEV without an explicit VMA transport; "
           "hand-back\n", device, what, M.cpu_fenced_spans, M.cpu_y_spans,
           exact > 0 ? "" : unreadable ? " (Linux reports no swizzle; the memory swizzled the raw bytes, which the fence "
           "hides: the round trip is exact)" : " (bit-17 swizzle: page-dependent, checked by the round trip only, as the selftest)",
           nfences + 1, nfences, steals);
}
static void scenario_gtt_mmap(void) { gtt_mmap_run(0x2582, 0x2580, true, "915G, single channel", 0, false); }
static void scenario_gtt_mmap_945(void)
{
    gtt_mmap_run(0x2772, 0x2770, true, "945G, 128-byte Y tiles, dual channel 9/10", 2u | (1u << 10), false);
    CHECK(M.swizzled_spans);
}
static void scenario_gtt_mmap_gen2(void) { gtt_mmap_run(0x3582, 0x3580, false, "855GM", 0, false); }
/* The directive's case: Linux cannot read the swizzle (MCHBAR reads
 * 0xffffffff: GEM_QUIRK_PIN_SWIZZLED_PAGES, swizzle reported NONE), the
 * hardware still swizzles 9/10/17; through the fence registers every access
 * is the hardware's. */
static void scenario_gtt_mmap_unknown(void)
{
    gtt_mmap_run(0x27a2, 0x27a0, true, "945GM, MCHBAR unreadable, memory swizzles 9/10/17", 2u | (1u << 9), true);
    CHECK(M.swizzled_spans);
}

/* ---- round 8: USERPTR (gem/i915_gem_userptr.c on the layer's notifiers) ---
 * As Linux v6.1.100 offers it on gen2/gen3 (has_snoop: i915_pci.c 187, 208,
 * 247): an object over the process's own pages (I915_GEM_USERPTR), pinned
 * at the submission that uses it (i915_gem_object_userptr_submit_init:
 * pin_user_pages_fast), written by the GPU (a COLOR_BLT through its
 * relocation, a snooped GTT entry: I915_CACHE_LLC), seen by the process in
 * its own memory; an invalidation of the range (the platform's
 * linuxdrm_user_invalidate: munmap, mprotect) advances the notifier's
 * sequence, and the next submission unbinds, unpins and pins again; the
 * refusals upstream makes on these chips (no READ_ONLY: no has_read_only
 * GTT; UNSYNCHRONIZED; misaligned; PREAD/PWRITE; mmap offsets: NO_MMAP). */
static void userptr_run(uint16_t device, uint16_t bridge, bool gen3, const char *what)
{
    model_reset(device, bridge, gen3);
    if (gen3) M.ifpaddr = IFP_BUS | 1u;
    struct i915_port_config cfg = config(device, bridge, gen3);
    if (gen3) cfg.ifp_bus = 0;
    struct i915_port *p = NULL;
    int e = i915_port_create(&IO, &cfg, &p);
    if (e) fprintf(stderr, "create %04x: %d (%s) %s\n", device, e, M.error ? M.error : "", M.lastlog);
    CHECK(!e);
    struct linuxdrm_file *f = NULL;
    CHECK(!file_open(p, 21, &f));
    uint8_t *user = model_user_memory(32);                 /* 128 KiB of the process */
    memset(user, 0x11, 32u * 4096u);
    struct drm_i915_gem_userptr up = { .user_ptr = (uintptr_t)user, .user_size = 65536 };
    e = ioc(f, DRM_IOCTL_I915_GEM_USERPTR, &up);
    if (e) fprintf(stderr, "USERPTR: %d %s\n", e, M.lastlog);
    CHECK(!e && up.handle);
    /* The refusals of i915_gem_userptr_ioctl 501-545 on these chips. */
    struct drm_i915_gem_userptr bad = { .user_ptr = (uintptr_t)user + 8, .user_size = 4096 };
    CHECK(ioc(f, DRM_IOCTL_I915_GEM_USERPTR, &bad) == -EINVAL);                       /* offset_in_page */
    bad = (struct drm_i915_gem_userptr){ .user_ptr = (uintptr_t)user, .user_size = 4096, .flags = I915_USERPTR_READ_ONLY };
    CHECK(ioc(f, DRM_IOCTL_I915_GEM_USERPTR, &bad) == -ENODEV);                       /* no has_read_only GTT */
    bad.flags = I915_USERPTR_UNSYNCHRONIZED;
    CHECK(ioc(f, DRM_IOCTL_I915_GEM_USERPTR, &bad) == -ENODEV);
    bad.flags = I915_USERPTR_PROBE;                                                   /* ordinary memory: created */
    CHECK(!ioc(f, DRM_IOCTL_I915_GEM_USERPTR, &bad) && bad.handle);
    bo_close(f, bad.handle);
    static uint8_t outside[8192] __attribute__((aligned(4096)));
    bad = (struct drm_i915_gem_userptr){ .user_ptr = (uintptr_t)outside, .user_size = 4096, .flags = I915_USERPTR_PROBE };
    CHECK(ioc(f, DRM_IOCTL_I915_GEM_USERPTR, &bad) == -EFAULT);                       /* probe_range: not plain */
    uint32_t word = 0;
    CHECK(bo_pread(f, up.handle, 0, &word, 4) == -EINVAL && bo_pwrite(f, up.handle, 0, &word, 4) == -EINVAL);
    struct drm_i915_gem_mmap_gtt mg = { .handle = up.handle };
    CHECK(ioc(f, DRM_IOCTL_I915_GEM_MMAP_GTT, &mg) == -ENODEV);                       /* I915_GEM_OBJECT_NO_MMAP */
    CHECK(!M.user_pins);                                                              /* nothing pinned before a submission */
    /* (1) The GPU writes the process's memory. */
    uint32_t batch = bo_create(f, 4096);
    e = exec_blit(f, up.handle, batch, 0xa1b2c3d4u, false);
    if (e) fprintf(stderr, "userptr blit: %d %s\n", e, M.lastlog);
    CHECK(!e && !bo_wait(f, up.handle, 100000000) && !M.error);
    CHECK(M.user_pins == 1 && M.user_pinned == 16);
    uint32_t got;
    memcpy(&got, user + 0x100, 4);
    CHECK(got == 0xa1b2c3d4u && user[0xff] == 0x11 && user[0x100 + 64] == 0x11);
    /* (2) Again without an invalidation: the pages stay pinned. */
    CHECK(!exec_blit(f, up.handle, batch, 0x01020304u, false) && !bo_wait(f, up.handle, 100000000));
    memcpy(&got, user + 0x100, 4);
    CHECK(got == 0x01020304u && M.user_pins == 1);
    /* (3) The range is invalidated (munmap/mprotect of the process): the
     * notifier waits for the GPU and advances its sequence; the next
     * submission unbinds and unpins, then pins again. */
    CHECK(!linuxdrm_user_invalidate(21, (uintptr_t)user, (uintptr_t)user + 4096));
    CHECK(M.user_unpins == 0);                    /* upstream unpins at the next submission, not in the notifier */
    CHECK(!exec_blit(f, up.handle, batch, 0x55667788u, false) && !bo_wait(f, up.handle, 100000000));
    memcpy(&got, user + 0x100, 4);
    CHECK(got == 0x55667788u && M.user_pins == 2 && M.user_unpins == 1 && M.user_pinned == 16);
    /* An invalidation of another process's or another range changes nothing. */
    CHECK(!linuxdrm_user_invalidate(22, (uintptr_t)user, (uintptr_t)user + 4096));
    CHECK(!linuxdrm_user_invalidate(21, (uintptr_t)user + 65536, (uintptr_t)user + 131072));
    CHECK(!exec_blit(f, up.handle, batch, 0x99aabbccu, false) && !bo_wait(f, up.handle, 100000000));
    CHECK(M.user_pins == 2 && M.user_unpins == 1);
    bo_close(f, batch);
    bo_close(f, up.handle);
    CHECK(!linuxdrm_close(f));
    e = i915_port_destroy(p);
    if (e) fprintf(stderr, "destroy %04x: %d %s %s\n", device, e, M.error ? M.error : "", M.lastlog);
    CHECK(!e);
    CHECK(M.user_pins == M.user_unpins && !M.user_pinned);    /* every pin given back */
    memset(M.run_used + M.user_first, 0, M.user_pages);
    check_handback();
    printf("PASS i915 USERPTR %04x (%s): an object over the process's pages, pinned at its first submission, written by "
           "a COLOR_BLT the process reads in its memory; kept pinned across submissions; an invalidation of its range "
           "re-pinned it at the next one (pins %u, unpins %u); READ_ONLY and UNSYNCHRONIZED -ENODEV, misaligned "
           "-EINVAL, PROBE of a device range -EFAULT, PREAD/PWRITE -EINVAL, MMAP_GTT -ENODEV; hand-back\n",
           device, what, M.user_pins, M.user_unpins);
}
/* Round 9 (port plan P4, contract 20): the present by the blitter. The
 * module takes the firmware scanout over in its probe (the initial plane
 * object: a stolen object at the plane's base, the owner lending the
 * scanout's stolen pages), and PRESENT is the X server's copy
 * (xf86-video-intel 2.21.15 I830DRI2CopyRegion + intel_uxa_copy): the
 * scan-line wait of the plane's pipe, then XY_SRC_COPY_BLT from the
 * client's colour object, X-tiled through its fence or linear, into the
 * front object, through the module's execbuffer and the verifier. The
 * scanout (the model's firmware scanout, GGTT 0 -> stolen) shows the
 * client's rows; the rest of the plane keeps its bytes; a client batch
 * with the scan-line commands stays refused; without stolen memory the
 * present answers -ENODEV (the platform then reads through the GTT). */
/* Round 10 (contract 21): the owner lends the whole stolen range (the
 * model's 2 MiB behind GGTT 0..0x1ff) and leases the scanout's entries:
 * the initial plane object is pinned at its own GGTT address (0), the bind
 * writes the leased values there, the ring and the scratch are stolen
 * objects whose CPU path is the owner's view of the aperture, and the
 * unbind puts the lease back. `gtt_in_stolen`: the GTT occupies the top
 * 128 KiB of stolen memory (PGTBL_CTL), which i915_adjust_stolen keeps out
 * of the usable range. */
static void present_blt_run(uint16_t device, uint16_t bridge, bool gen3, uint32_t pipe, const char *what,
                            bool gtt_in_stolen)
{
    model_reset(device, bridge, gen3);
    if (gen3) M.ifpaddr = IFP_BUS | 1u;
    if (gtt_in_stolen) M.regs[R_PGETBL / 4] = (SCAN_BUS + SCAN_BYTES - ENTRIES * 4u) | 1u;
    struct i915_port_config cfg = config(device, bridge, gen3);
    if (gen3) cfg.ifp_bus = 0;
    cfg.gtt_count = ENTRIES - WINDOW_FIRST;                /* room for power-of-two fence regions */
    cfg.ram_pages = RAM_PAGES - 1024;
    M.win_pages = cfg.gtt_count;
    const uint32_t W = 256, H = 64, PITCH = 1024, CPP = 4;
    cfg.stolen_bus = SCAN_BUS; cfg.stolen_bytes = SCAN_BYTES;
    cfg.scan_gtt = 0; cfg.scan_pitch = PITCH; cfg.scan_width = W; cfg.scan_height = H; cfg.scan_cpp = CPP;
    cfg.scan_pipe = pipe;
    M.lease_pages = PITCH * H / 4096u;
    memset(M.scan, 0x5a, SCAN_BYTES);                      /* the firmware's picture */
    struct i915_port *p = NULL;
    int e = i915_port_create(&IO, &cfg, &p);
    if (e) fprintf(stderr, "create %04x: %d (%s) %s\n", device, e, M.error ? M.error : "", M.lastlog);
    CHECK(!e);
    struct i915_port_stats st;
    i915_port_stats(p, &st);
    uint32_t usable = gtt_in_stolen ? (SCAN_BYTES - ENTRIES * 4u) / 4096u : SCAN_BYTES / 4096u;
    if (!st.front_fixed || !st.ring_stolen || !st.scratch_stolen || st.stolen_usable_pages != usable)
        fprintf(stderr, "takeover %04x: front %d fixed %d gtt %x ring %d scratch %d usable %u views %u/%u lease %u %s\n",
                device, st.front, st.front_fixed, st.front_gtt, st.ring_stolen, st.scratch_stolen, st.stolen_usable_pages,
                st.stolen_views, st.stolen_views_live, st.lease_writes, M.lastlog);
    /* i915_gem_init_stolen leaves the region at the adjusted range. */
    CHECK(st.front && st.front_offset == 0 && st.front_pages == PITCH * H / 4096u && st.stolen_pages == usable);
    /* Round 10: at its fixed GGTT address, bound there with the leased
     * values (no other write reached the lease: the model counts a
     * different value as a write outside the leases); the ring and the
     * scratch in stolen memory, the ring's CPU path the owner's view. */
    CHECK(st.front_fixed && st.front_gtt == 0 && st.stolen_usable_pages == usable);
    CHECK(st.lease_writes == PITCH * H / 4096u && M.lease_writes == PITCH * H / 4096u && !M.gtt_outside);
    CHECK(st.ring_stolen && st.scratch_stolen);
    CHECK(st.stolen_views >= 1 && st.stolen_views_live == 1 && M.alias_live == 1);
    for (unsigned i = 0; i < 0x200; i++) CHECK(M.gtt[i] == SCAN_BUS + i * 4096u + 1u);
    struct linuxdrm_file *f = NULL;
    CHECK(!file_open(p, 31, &f));
    /* The client's colour buffer: X-tiled (Mesa's window buffers), written
     * through its GTT map (the fence tiles it), as the renderer leaves it. */
    bool gen2 = !gen3;
    uint32_t region = gen2 ? 512u << 10 : 1u << 20;
    uint32_t xh = bo_create(f, region), swz = 0;
    CHECK(!set_tiling(f, xh, I915_TILING_X, PITCH, &swz));
    struct ref_tile xt = { .stride = PITCH, .tiling = I915_TILING_X, .swizzle = swz };
    ref_tile_size(&xt, gen2, false);
    check_tiled_object(f, xh, region, &xt, swz == I915_BIT_6_SWIZZLE_9_17 || swz == I915_BIT_6_SWIZZLE_9_10_17 ? 0 : 1,
                       7, "present source");
    static uint8_t lin[1u << 20];
    for (uint32_t i = 0; i < region; i++) lin[i] = gtt_pattern(i, 7);
    /* (1) A partial copy from (16, 2): 200 x 50 at (0, 0). */
    unsigned loads0 = M.scanline_loads, waits0 = M.scanline_waits;
    e = i915_port_present_blt(f, xh, 2u * PITCH + 16u * CPP, PITCH, 200, 50, CPP);
    if (e) fprintf(stderr, "present %04x: %d %s %s\n", device, e, M.error ? M.error : "", M.lastlog);
    CHECK(!e && !M.error);
    CHECK(M.scanline_loads == loads0 + 2 && M.scanline_waits == waits0 + 1);
    CHECK(M.scanline_window == ((0u << 16) | 49u) && M.scanline_pipe == pipe);
    CHECK(M.wait_event == (pipe ? (1u << 5) : (1u << 1)));
    for (uint32_t y = 0; y < H; y++)
        for (uint32_t x = 0; x < PITCH; x++) {
            uint8_t want = y < 50 && x < 200u * CPP ? lin[(y + 2) * PITCH + 16u * CPP + x] : 0x5a;
            if (M.scan[y * PITCH + x] != want) {
                fprintf(stderr, "scanout byte (%u, %u) = %02x, want %02x\n", x, y, M.scan[y * PITCH + x], want);
                exit(1);
            }
        }
    /* (2) A full-height copy of a linear buffer: the wait ends two lines
     * early (gen < 4), the plane's rows are the buffer's. */
    uint32_t lh = bo_create(f, PITCH * H);
    static uint8_t img[1024 * 64];
    for (uint32_t i = 0; i < sizeof(img); i++) img[i] = (uint8_t)(i * 29u + 3u);
    CHECK(!bo_pwrite(f, lh, 0, img, sizeof(img)));
    CHECK(!i915_port_present_blt(f, lh, 0, PITCH, W, H, CPP) && !M.error);
    CHECK(M.scanline_window == ((0u << 16) | (H - 3u)));
    CHECK(!memcmp(M.scan, img, sizeof(img)));
    /* fx-gpuhist round 24 (lead decision 4): a window's present
     * (i915_port_present_blt_rects), scaled to this 256x64 plane: the
     * client's 128x48 plane (rows of `lh` from (8, 4)) is a window at 40,10
     * whose lower right part is covered: box 1 (40,10)-(120,58), box 2
     * (120,10)-(168,34). One batch: the scan-line wait over the boxes'
     * extents (I830DRI2CopyRegion: rows 10..57), one XY_SRC_COPY_BLT per box;
     * every plane byte compared (the boxes show the plane, the rest keeps the
     * firmware's bytes). */
    memset(M.scan, 0x5a, PITCH * H);
    const uint32_t boxes[2][6] = { { 0, 0, 40, 10, 80, 48 }, { 80, 0, 120, 10, 48, 24 } };
    loads0 = M.scanline_loads; waits0 = M.scanline_waits;
    /* fx-gpuhist round 25 (lead decision 2): the source is the object the
     * adapter holds (linuxdrm_bo_hold), never a handle: here a copy of `img`
     * in its own object whose handle is closed before the present (the
     * held reference keeps it; the present client opens it from the object). */
    uint32_t wh = bo_create(f, PITCH * H);
    CHECK(!bo_pwrite(f, wh, 0, img, sizeof(img)));
    struct drm_gem_object *frame = NULL;
    CHECK(linuxdrm_bo_hold(f, 0x7777, &frame) == -ENOENT && !frame);
    CHECK(!linuxdrm_bo_hold(f, wh, &frame) && frame && linuxdrm_bo_size(frame) >= PITCH * H);
    bo_close(f, wh);
    e = i915_port_present_blt_rects(f, frame, 4u * PITCH + 8u * CPP, PITCH, 128, 48, CPP, boxes, 2);
    if (e) fprintf(stderr, "window present %04x: %d %s %s\n", device, e, M.error ? M.error : "", M.lastlog);
    CHECK(!e && !M.error);
    CHECK(M.scanline_loads == loads0 + 2 && M.scanline_waits == waits0 + 1 && M.scanline_window == ((10u << 16) | 57u));
    for (uint32_t y = 0; y < H; y++)
        for (uint32_t x = 0; x < W; x++) {
            bool in = (x >= 40 && x < 120 && y >= 10 && y < 58) || (x >= 120 && x < 168 && y >= 10 && y < 34);
            for (uint32_t k = 0; k < CPP; k++) {
                uint8_t want = in ? img[(y - 10u + 4u) * PITCH + (x - 40u + 8u) * CPP + k] : 0x5a;
                if (M.scan[y * PITCH + x * CPP + k] != want) {
                    fprintf(stderr, "window scanout byte (%u, %u, %u) = %02x, want %02x\n", x, y, k,
                            M.scan[y * PITCH + x * CPP + k], want);
                    exit(1);
                }
            }
        }
    /* Refused before anything is submitted: a box beyond the client's
     * plane or the scanout, an empty box, no box. */
    unsigned batches0 = M.batches;
    uint32_t wrong[2][6] = { { 0, 0, 40, 10, 80, 48 }, { 80, 0, 120, 10, 49, 24 } };   /* 80 + 49 > 128 */
    CHECK(i915_port_present_blt_rects(f, frame, 4u * PITCH + 8u * CPP, PITCH, 128, 48, CPP, (const uint32_t (*)[6])wrong, 2) == -EINVAL);
    wrong[1][4] = 48; wrong[1][2] = 209;                                                  /* 209 + 48 > 256 */
    CHECK(i915_port_present_blt_rects(f, frame, 4u * PITCH + 8u * CPP, PITCH, 128, 48, CPP, (const uint32_t (*)[6])wrong, 2) == -EINVAL);
    wrong[1][2] = 120; wrong[1][5] = 0;
    CHECK(i915_port_present_blt_rects(f, frame, 4u * PITCH + 8u * CPP, PITCH, 128, 48, CPP, (const uint32_t (*)[6])wrong, 2) == -EINVAL);
    CHECK(i915_port_present_blt_rects(f, frame, 4u * PITCH + 8u * CPP, PITCH, 128, 48, CPP, boxes, 0) == -EINVAL);
    CHECK(i915_port_present_blt_rects(f, NULL, 4u * PITCH + 8u * CPP, PITCH, 128, 48, CPP, boxes, 2) == -EINVAL);
    CHECK(M.batches == batches0 && !M.error);
    linuxdrm_bo_put(f, frame);
    /* Taller than the plane: clipped to it (intel_uxa_copy); a width past
     * the source's pitch is refused. */
    uint32_t tall = bo_create(f, PITCH * (H + 64));
    CHECK(!bo_pwrite(f, tall, 0, img, sizeof(img)));
    CHECK(!i915_port_present_blt(f, tall, 0, PITCH, W, H + 64, CPP) && !memcmp(M.scan, img, sizeof(img)));
    CHECK(M.scanline_window == ((0u << 16) | (H - 3u)));
    bo_close(f, tall);
    CHECK(i915_port_present_blt(f, lh, 0, PITCH, W + 64, H, CPP) == -EINVAL);
    /* Refusals: an unknown handle, a depth other than the plane's, an
     * unaligned offset. */
    CHECK(i915_port_present_blt(f, 0x7777, 0, PITCH, W, H, CPP) == -ENOENT);
    CHECK(i915_port_present_blt(f, lh, 0, PITCH, W, H, 2) == -EINVAL);
    CHECK(i915_port_present_blt(f, lh, 2, PITCH, W, H, CPP) == -EINVAL);
    i915_port_stats(p, &st);
    CHECK(st.blt_presents == 4 && st.scanline_waits == 4 && st.fenced_presents == 1);   /* round 24: the window's present */
    /* A client's own batch with the scan-line commands stays refused. */
    uint32_t batch = bo_create(f, 4096);
    const uint32_t scan[] = { (0x12u << 23), 10, (0x12u << 23), 10, (0x03u << 23) | (1u << 1), 0x0au << 23 };
    CHECK(exec_raw(f, batch, scan, 6) != 0);
    bo_close(f, batch); bo_close(f, lh); bo_close(f, xh);
    CHECK(!M.error);
    CHECK(!linuxdrm_close(f));
    i915_port_stats(p, &st);
    unsigned writes = st.lease_writes;
    e = i915_port_destroy(p);
    if (e) fprintf(stderr, "destroy %04x: %d %s %s\n", device, e, M.error ? M.error : "", M.lastlog);
    CHECK(!e);
    for (unsigned i = 0; i < 0x200; i++) CHECK(M.gtt[i] == SCAN_BUS + i * 4096u + 1u);   /* the firmware's entries */
    /* The unbind's clear of the lease wrote the leased values back (counted
     * as lease writes of the same values by the model), never scratch. */
    CHECK(M.lease_writes >= writes + PITCH * H / 4096u && !M.gtt_outside);
    M.win_pages = WINDOW_PAGES;
    check_handback();
    /* Without stolen memory (the round-8 lease): no initial plane object;
     * the lease stays ballooned, nothing writes it. */
    model_reset(device, bridge, gen3);
    if (gen3) M.ifpaddr = IFP_BUS | 1u;
    cfg = config(device, bridge, gen3);
    if (gen3) cfg.ifp_bus = 0;
    cfg.scan_pitch = PITCH; cfg.scan_width = W; cfg.scan_height = H; cfg.scan_cpp = CPP;
    CHECK(!i915_port_create(&IO, &cfg, &p));
    i915_port_stats(p, &st);
    CHECK(!st.front && !st.front_fixed && !st.ring_stolen && !st.scratch_stolen && !st.lease_writes && !M.lease_writes);
    CHECK(!file_open(p, 32, &f));
    lh = bo_create(f, 4096);
    CHECK(i915_port_present_blt(f, lh, 0, PITCH, 1, 1, CPP) == -ENODEV);
    bo_close(f, lh);
    CHECK(!linuxdrm_close(f));
    CHECK(!i915_port_destroy(p));
    check_handback();
    printf("PASS i915 present by the blitter %04x (%s, pipe %c%s): the whole stolen range lent (%u usable pages), the "
           "firmware scanout taken over as the initial plane object (stolen +0, %u pages) pinned at its fixed GGTT "
           "address 0 on the leased entries (bound with the leased values), ring and scratch in stolen memory (the ring "
           "through the owner's aperture view); the X server's copy (scan-line wait of the pipe, XY_SRC_COPY_BLT "
           "through the verifier) from an X-tiled buffer through its fence (200 x 50 from (16, 2)) and a linear one "
           "(full height, the wait two lines early), clipped to the plane; the rest of the plane kept; a client's "
           "scan-line commands refused; no stolen memory: -ENODEV; hand-back with the lease put back and the "
           "firmware's entries\n",
           device, what, pipe ? 'B' : 'A', gtt_in_stolen ? ", GTT inside stolen" : "", usable, PITCH * H / 4096u);
}
static void scenario_present_blt(void)
{
    present_blt_run(0x3582, 0x3580, false, 0, "855GM", false);
    present_blt_run(0x2582, 0x2580, true, 1, "915G", false);
    present_blt_run(0x2772, 0x2770, true, 0, "945G", false);
    present_blt_run(0x3577, 0x3575, false, 0, "830M", true);
}
static void scenario_userptr(void)
{
    userptr_run(0x2582, 0x2580, true, "915G");
    userptr_run(0x3582, 0x3580, false, "855GM");
}

/* ---- round 11 (port plan P4a; contract section 22): the display -------------
 * The owner lends the display (cfg.display, the whole GTT, the VGA ports
 * and the ROM): the module runs upstream's probe with the display stages on
 * what the firmware left (i915_display_model.h dm_firmware: 1024x768 16 bpp
 * at GGTT 0 in stolen memory, on the CRT through pipe A or on the panel
 * through pipe B). Functional gates (plan P4.12a): the mode objects of the
 * chip exist and are reachable through the DRM ioctls a client uses
 * (libdrm drmModeGetResources/GetCrtc/GetConnector/GetEncoder), the
 * firmware's mode and framebuffer are inherited on its pipe, connected
 * outputs report modes (EDID over GMBUS, the panel's fixed mode), the
 * polled interrupt service delivers vertical blanks, no path of another
 * generation is reached, and a clean removal turns every pipe off and puts
 * the firmware's GTT entries back. Register values are not compared. */
#include <drm/drm.h>
#include <drm/drm_mode.h>
#define MODE_CONNECTED 1u            /* drm_mode_get_connector.connection (libdrm's DRM_MODE_CONNECTED) */
struct display_chip {
    uint16_t device, bridge;
    bool gen3, lvds;
    unsigned pipes, connectors;
    const char *what;
};
/* An ioctl without an argument (drmSetMaster, drmDropMaster). */
static int ioc0(struct linuxdrm_file *f, uint32_t cmd) { int none = 0; return ioc(f, cmd, &none); }
static unsigned modes_of(struct linuxdrm_file *f, uint32_t connector, bool probe, struct drm_mode_get_connector *out,
                         struct drm_mode_modeinfo *modes, unsigned max)
{
    struct drm_mode_get_connector c = { .connector_id = connector };
    uint32_t encoders[8];
    if (probe) {
        /* drmModeGetConnector: a first call without arrays is the forced
         * probe (drm_mode_getconnector: count_modes 0 from the master). */
        CHECK(!ioc(f, DRM_IOCTL_MODE_GETCONNECTOR, &c));
    } else {
        /* drmModeGetConnectorCurrent: a mode array given, no probe. */
        c.count_modes = 1;
        c.modes_ptr = (uintptr_t)modes;
        CHECK(!ioc(f, DRM_IOCTL_MODE_GETCONNECTOR, &c));
    }
    unsigned n = c.count_modes < max ? c.count_modes : max;
    struct drm_mode_get_connector d = { .connector_id = connector, .count_modes = n, .modes_ptr = (uintptr_t)modes,
                                        .count_encoders = c.count_encoders < 8 ? c.count_encoders : 8,
                                        .encoders_ptr = (uintptr_t)encoders };
    if (!n) { d.count_modes = 1; }                          /* keep it a read-only call */
    CHECK(!ioc(f, DRM_IOCTL_MODE_GETCONNECTOR, &d));
    *out = d;
    return n;
}
/* What a DOS session's firmware leaves behind (plan P4.7a): a VGA mode on
 * pipe A (the VGA plane on, its own timings and PLL), the panel power
 * registers locked, the render ring and the status page address rewritten,
 * and stolen memory drawn over (the linear framebuffer of a VBE mode). */
static void dos_session(const struct display_chip *chip)
{
    M.regs[D_VGACNTRL / 4] = 0;                                   /* the VGA plane displays */
    dm_set_timings(0);
    M.regs[D_HTOTAL(0) / 4] = (640u - 1) | ((800u - 1) << 16);
    M.regs[D_VTOTAL(0) / 4] = (480u - 1) | ((525u - 1) << 16);
    M.regs[D_VBLANK(0) / 4] = (480u - 1) | ((525u - 1) << 16);
    M.regs[D_PIPESRC(0) / 4] = ((640u - 1) << 16) | (480u - 1);
    if (!chip->gen3) {
        M.regs[D_FP0(0) / 4] = (4u << 16) | (22u << 8) | 8u;
        M.regs[D_DPLL(0) / 4] = D_DPLL_VCO | (2u << 16) | (1u << 23);      /* VGA mode not disabled */
    } else {
        M.regs[D_FP0(0) / 4] = (2u << 16) | (13u << 8) | 4u;
        M.regs[D_DPLL(0) / 4] = D_DPLL_VCO | (1u << 26) | (4u << 16);
    }
    M.regs[D_PIPECONF(0) / 4] = D_PIPE_ENABLE;
    M.regs[D_ADPA / 4] = 1u << 31;
    M.regs[D_PP_CONTROL / 4] &= 0xffffu;                          /* the panel registers locked again */
    M.regs[R_CTL / 4] = 0; M.regs[R_HEAD / 4] = 0x1230; M.regs[R_TAIL / 4] = 0x1230; M.regs[R_START / 4] = 0x00345000u;
    M.regs[R_HWS_PGA / 4] = 0x00777000u;
    /* The page table left disabled: PGETBL_CTL's enable bit and, on gen2,
     * I830_GMCH_ENABLED in the bridge (what intel_gmch_enable_gtt puts
     * back at the return, i915_drm_resume 1312). */
    M.regs[R_PGETBL / 4] &= ~1u;
    if (!chip->gen3) M.gmch_ctrl &= ~4u;
    memset(M.scan, 0x33, SCAN_BYTES);
    dm_tick();
}
/* The harness is the console publisher: acknowledge only after inspecting
 * the transaction result. ASan also checks that the old view is still live. */
static int console_mode_test(struct i915_port *p, uint32_t width, uint32_t height, uint32_t refresh)
{
    struct i915_port_console old;
    int had = !i915_port_console(p, &old);
    int err = i915_port_console_mode(p, width, height, refresh);
    struct i915_port_mode_result result;
    i915_port_console_mode_result(p, &result);
    if (result.view_changed && had) {
        volatile uint8_t pixel = *(volatile uint8_t *)old.pixels;
        (void)pixel;
    }
    if (!err) CHECK(!i915_port_console_retire(p));
    return err;
}

static void display_run(const struct display_chip *chip, bool rom)
{
    const uint32_t W = 1024, H = 768, PITCH = 2048;          /* RGB565: 1.5 MiB of the 2 MiB of stolen memory */
    model_reset(chip->device, chip->bridge, chip->gen3);
    if (chip->gen3) M.ifpaddr = IFP_BUS | 1u;
    struct i915_port_config cfg = config(chip->device, chip->bridge, chip->gen3);
    if (chip->gen3) cfg.ifp_bus = 0;
    cfg.gtt_first = 0; cfg.gtt_count = ENTRIES;              /* the whole table comes with the display */
    cfg.ram_pages = RAM_PAGES - 1024;
    M.win_first = 0; M.win_pages = ENTRIES;
    cfg.stolen_bus = SCAN_BUS; cfg.stolen_bytes = SCAN_BYTES;
    cfg.display = 1;
    dm_firmware(chip->lvds, PITCH);
    M.regs[D_DSPCNTR(0) / 4] = (M.regs[D_DSPCNTR(0) / 4] & ~(0xfu << 26)) | (5u << 26);   /* BGRX565 */
    dm_make_edid(DM.edid[0], false);
    DM.has_edid[0] = true;                                   /* a monitor on the VGA connector */
    DM.crt_load = true;                                      /* which loads the DAC */
    if (chip->lvds) { dm_make_edid(DM.edid[1], true); DM.has_edid[1] = true; }
    if (rom) dm_make_rom(true, true);
    for (uint32_t i = 0; i < PITCH * H; i++) M.scan[i] = (uint8_t)(i * 7u + (i >> 11));   /* the firmware's picture */
    /* A whole-table lease must be the whole table. */
    struct i915_port *p = NULL;
    struct i915_port_config bad = cfg;
    bad.gtt_first = WINDOW_FIRST; bad.gtt_count = WINDOW_PAGES;
    CHECK(i915_port_create(&IO_DISPLAY, &bad, &p) == -EINVAL && !p);
    int e = i915_port_create(&IO_DISPLAY, &cfg, &p);
    if (e) fprintf(stderr, "display create %04x: %d (%s) %s\n", chip->device, e, M.error ? M.error : "", M.lastlog);
    CHECK(!e && p);
    struct i915_port_stats st;
    i915_port_stats(p, &st);
    if (st.fault || st.crtcs != chip->pipes || st.connectors != chip->connectors)
        fprintf(stderr, "display %04x: fault %s crtcs %u planes %u encoders %u connectors %u vbt %u %s\n", chip->device,
                st.fault ? st.fault : "-", st.crtcs, st.planes, st.encoders, st.connectors, st.vbt, M.lastlog);
    CHECK(!st.fault && !M.error);
    CHECK(st.display == 1 && st.engine);
    /* The chip's pipes (i915_pci.c pipe_mask), a primary and a cursor plane
     * each, and its outputs (intel_display.c intel_setup_outputs). */
    CHECK(st.crtcs == chip->pipes && st.planes == 2 * chip->pipes);
    CHECK(st.connectors == chip->connectors && st.encoders == chip->connectors);
    CHECK(rom ? (st.rom_bytes == DM.rom_bytes && st.vbt == 155 && DM.rom_maps == 1) : (!st.rom_bytes && !st.vbt));
    CHECK(st.backlights == (chip->lvds ? 1u : 0u));
    CHECK(!st.vga_port_refused);
    /* Polled: IER is never set on the hardware, upstream's handler ran. */
    CHECK(!DM.ier_nonzero && st.irq_upstream > 0 && DM.iir_reads > 0);
    /* The firmware's picture is still there (the plane was taken over, not
     * reallocated or cleared). */
    for (uint32_t i = 0; i < PITCH * H; i += 4099) CHECK(M.scan[i] == (uint8_t)(i * 7u + (i >> 11)));
    /* ---- plan P4b: the console is upstream's fbdev emulation ----
     * intel_fbdev reuses the firmware's framebuffer (every active pipe fits
     * in it) and registers its fb_info: the view is the scanout itself,
     * write-combined through the aperture, with the firmware's picture. */
    struct i915_port_console con;
    CHECK(!i915_port_console(p, &con) && st.console_registered == 1);
    CHECK(con.pixels && con.width == W && con.height == H && con.pitch == PITCH && con.bpp == 16 &&
          con.bytes >= PITCH * H && !con.suspended);
    CHECK(con.red_offset == 11 && con.red_length == 5 && con.green_offset == 5 && con.green_length == 6 &&
          con.blue_offset == 0 && con.blue_length == 5);
    CHECK((uint8_t *)con.pixels == M.scan);                  /* the firmware framebuffer, not a copy */
    ((uint8_t *)con.pixels)[PITCH * (H - 1) + 6] ^= 0xff;    /* the console draws */
    CHECK(M.scan[PITCH * (H - 1) + 6] == (uint8_t)(((PITCH * (H - 1) + 6) * 7u + ((PITCH * (H - 1) + 6) >> 11)) ^ 0xffu));
    ((uint8_t *)con.pixels)[PITCH * (H - 1) + 6] ^= 0xff;
    /* ---- plan P4c: the panel backlight, as Linux's backlight class sets it ----
     * (BLC_PWM_CTL: the duty cycle in bits 15:1 before gen4,
     * display/intel_backlight.c i9xx_set_backlight). */
    uint32_t level = 0, bl_max = 0, dimmed = 0;
    if (chip->lvds) {
        CHECK(!i915_port_backlight(p, &level, &bl_max) && bl_max > 16 && level && level <= bl_max);
        CHECK(level == ((M.regs[D_BLC_PWM_CTL / 4] & 0xfffeu) >> 1));
        dimmed = bl_max / 4;
        CHECK(!i915_port_backlight_set(p, dimmed));
        CHECK(!i915_port_backlight(p, &level, &bl_max) && level == dimmed);
        CHECK(((M.regs[D_BLC_PWM_CTL / 4] & 0xfffeu) >> 1) == dimmed);
        CHECK(i915_port_backlight_set(p, bl_max + 1) == -EINVAL);
        CHECK(!i915_port_backlight(p, &level, &bl_max) && level == dimmed);
        i915_port_stats(p, &st);
        CHECK(st.backlight_sets == 1);
    } else {
        CHECK(i915_port_backlight(p, &level, &bl_max) == -ENODEV && i915_port_backlight_set(p, 1) == -ENODEV);
    }
    /* DPMS through the fbdev's blank: every output off (the panel's power
     * and its backlight with it), then on again at the level set. */
    CHECK(!i915_port_console_blank(p, 1));
    CHECK(!(M.regs[D_ADPA / 4] & (1u << 31)));
    if (chip->lvds) CHECK(!(M.regs[D_LVDS / 4] & (1u << 31)) && !(M.regs[D_PP_CONTROL / 4] & 1u) &&
                          !(M.regs[D_BLC_PWM_CTL / 4] & 0xfffeu));
    CHECK(i915_port_present_blt(NULL, 0, 0, PITCH, W, 1, 2) == -EINVAL);
    CHECK(!i915_port_console_blank(p, 0));
    CHECK(M.regs[D_ADPA / 4] & (1u << 31));
    if (chip->lvds) {
        CHECK((M.regs[D_LVDS / 4] & (1u << 31)) && (M.regs[D_PP_CONTROL / 4] & 1u));
        CHECK(!i915_port_backlight(p, &level, &bl_max) && level == dimmed);
        CHECK(((M.regs[D_BLC_PWM_CTL / 4] & 0xfffeu) >> 1) == dimmed);
    }
    /* ---- plan P4.1a, P4.10a: a GL session presents on the committed scanout ----
     * Its file is a render-node file (never a master, as Mesa's on Linux).
     * The module's present client is internal: no character-device file is
     * open before this one, and none is the master. */
    struct linuxdrm_stats ls0;
    linuxdrm_get_stats(i915_port_device(p), &ls0);
    CHECK(ls0.files_open == 0);
    struct linuxdrm_file *r = NULL;
    CHECK(!linuxdrm_open(i915_port_device(p), 90, 1, &r));
    const uint32_t ROWS = 64;
    static uint8_t picture[2048 * 64];
    for (uint32_t i = 0; i < sizeof(picture); i++) picture[i] = (uint8_t)(i * 13u + 5u + (i >> 9));
    uint32_t src = bo_create(r, sizeof(picture));
    CHECK(src && !bo_pwrite(r, src, 0, picture, sizeof(picture)));
    unsigned waits0 = M.scanline_waits;
    e = i915_port_present_blt(r, src, 0, PITCH, W, ROWS, 2);
    if (e) fprintf(stderr, "present %04x: %d %s %s\n", chip->device, e, M.error ? M.error : "", M.lastlog);
    CHECK(!e && !M.error);
    for (uint32_t i = 0; i < PITCH * ROWS; i += 61) CHECK(M.scan[i] == picture[i]);
    for (uint32_t i = PITCH * ROWS; i < PITCH * H; i += 4099) CHECK(M.scan[i] == (uint8_t)(i * 7u + (i >> 11)));
    /* The scan-line wait names the pipe that scans the framebuffer out. */
    CHECK(M.scanline_waits == waits0 + 1 && M.scanline_pipe == 0);
    /* (the console lights every connected output: on the panel chips the VGA
     * monitor is a clone on pipe A, the first active CRTC) */
    i915_port_stats(p, &st);
    CHECK(st.kms_presents == 1 && st.kms_present_pipe == 0 && !st.kms_present_refused);
    CHECK(i915_port_present_blt(r, src, 0, PITCH, W / 2, ROWS, 4) == -EINVAL);   /* not the scanout's pixel size */
    /* ---- a client, as libdrm's mode API calls the device ---- */
    struct linuxdrm_file *f = NULL;
    CHECK(!file_open(p, 77, &f));
    /* The first primary file is the DRM master: it owns the display and
     * the desktop's PRESENT waits (drm_master_internal_acquire). */
    CHECK(i915_port_present_blt(r, src, 0, PITCH, W, ROWS, 2) == -EAGAIN);
    uint32_t crtcs[4], connectors[8], encoders[8];
    struct drm_mode_card_res res = { 0 };
    CHECK(!ioc(f, DRM_IOCTL_MODE_GETRESOURCES, &res));
    CHECK(res.count_crtcs == chip->pipes && res.count_connectors == chip->connectors &&
          res.count_encoders == chip->connectors);
    CHECK(res.max_width >= 2048 && res.max_height >= 1536);
    res.crtc_id_ptr = (uintptr_t)crtcs; res.connector_id_ptr = (uintptr_t)connectors;
    res.encoder_id_ptr = (uintptr_t)encoders; res.count_fbs = 0;
    CHECK(!ioc(f, DRM_IOCTL_MODE_GETRESOURCES, &res));
    /* The console's configuration: every connected output at its preferred
     * mode on a CRTC of its own (the panel on pipe B and the VGA monitor on
     * pipe A where both exist), one framebuffer, the firmware's. */
    const unsigned expected_active = chip->lvds ? 2 : 1;
    unsigned active = 0;
    uint32_t console_fb = 0;
    for (unsigned i = 0; i < res.count_crtcs; i++) {
        struct drm_mode_crtc c = { .crtc_id = crtcs[i] };
        CHECK(!ioc(f, DRM_IOCTL_MODE_GETCRTC, &c));
        if (!c.mode_valid) continue;
        active++;
        CHECK(c.mode.hdisplay == W && c.mode.vdisplay == H);
        CHECK(c.fb_id != 0 && (!console_fb || console_fb == c.fb_id));
        console_fb = c.fb_id;
        struct drm_mode_fb_cmd fb = { .fb_id = c.fb_id };
        CHECK(!ioc(f, DRM_IOCTL_MODE_GETFB, &fb));
        CHECK(fb.width == W && fb.height == H && fb.pitch == PITCH && fb.bpp == 16);
    }
    if (active != expected_active) fprintf(stderr, "console %04x: %u active CRTCs %s\n", chip->device, active, M.lastlog);
    CHECK(active == expected_active);
    /* Outputs: what is connected reports modes. */
    unsigned vga = 0, lvds = 0, tv = 0, connected = 0;
    for (unsigned i = 0; i < res.count_connectors; i++) {
        struct drm_mode_get_connector c;
        struct drm_mode_modeinfo modes[32];
        struct drm_mode_get_connector peek = { .connector_id = connectors[i], .count_modes = 1, .modes_ptr = (uintptr_t)modes };
        CHECK(!ioc(f, DRM_IOCTL_MODE_GETCONNECTOR, &peek));
        bool is_tv = peek.connector_type == DRM_MODE_CONNECTOR_SVIDEO || peek.connector_type == DRM_MODE_CONNECTOR_Composite ||
                     peek.connector_type == DRM_MODE_CONNECTOR_Component || peek.connector_type == DRM_MODE_CONNECTOR_Unknown;
        /* The TV connector's forced probe is a load detection, a mode set
         * on a free pipe (display/intel_tv.c intel_tv_detect 1699-1736):
         * with both pipes showing the console none is free and the status
         * stays unknown; the hotplug scenario runs it with a free pipe. */
        unsigned n = modes_of(f, connectors[i], true, &c, modes, 32);
        if (is_tv) CHECK(c.connection != MODE_CONNECTED);
        if (c.connector_type == DRM_MODE_CONNECTOR_VGA) {
            vga++;
            /* The 830M's DDC is bit-banged (intel_gmbus.c force_bit) and the
             * model's GPIO lines have no slave: not detected by DDC. */
            if (chip->device != 0x3577) {
                if (c.connection != MODE_CONNECTED || n < 3)
                    fprintf(stderr, "VGA %04x: connection %u modes %u gmbus reads %u naks %u gpio %u %s\n", chip->device,
                            c.connection, n, DM.gmbus_reads, DM.gmbus_naks, DM.gpio_reads, M.lastlog);
                CHECK(c.connection == MODE_CONNECTED && n >= 3);
                CHECK(modes[0].hdisplay == W && modes[0].vdisplay == H && (modes[0].type & DRM_MODE_TYPE_PREFERRED));
                connected++;
            }
        } else if (c.connector_type == DRM_MODE_CONNECTOR_LVDS) {
            lvds++;
            CHECK(c.connection == MODE_CONNECTED && n >= 1);
            CHECK(modes[0].hdisplay == W && modes[0].vdisplay == H);
            CHECK(c.encoder_id != 0);                         /* the panel is the active output */
            connected++;
        } else {
            tv++;
        }
    }
    CHECK(vga == 1 && lvds == (chip->lvds ? 1u : 0u) && vga + lvds + tv == chip->connectors);
    /* EDID over GMBUS; the 830M bit-bangs its buses (GPIO), and every gen2
     * chip bit-bangs the DVO transmitter probe (display/intel_dvo.c). */
    if (chip->device != 0x3577) CHECK(DM.gmbus_reads > 0);
    if (!chip->gen3) CHECK(DM.gpio_reads > 0);
    /* Plan P4.1a: the first primary open is the DRM master; it may drop and
     * take the display back (drmDropMaster/drmSetMaster, the DDX's
     * LeaveVT/EnterVT). A second primary open is not the master and, never
     * having been one and holding no CAP_SYS_ADMIN, may not become it
     * (drm_auth.c drm_master_check_perm 236-245), nor drop what it does
     * not hold. */
    struct linuxdrm_file *g = NULL;
    CHECK(!file_open(p, 78, &g));
    CHECK(ioc0(g, DRM_IOCTL_SET_MASTER) == -EACCES);
    CHECK(ioc0(g, DRM_IOCTL_DROP_MASTER) == -EACCES);
    CHECK(!ioc0(f, DRM_IOCTL_SET_MASTER));                   /* already the master: 0 */
    CHECK(!ioc0(f, DRM_IOCTL_DROP_MASTER));
    CHECK(ioc0(f, DRM_IOCTL_DROP_MASTER) == -EINVAL);        /* no longer the master */
    CHECK(!i915_port_present_blt(r, src, 0, PITCH, W, ROWS, 2));   /* LeaveVT: the desktop presents again */
    CHECK(ioc0(g, DRM_IOCTL_SET_MASTER) == -EACCES);
    CHECK(!ioc0(f, DRM_IOCTL_SET_MASTER));                   /* the former master takes it back */
    CHECK(i915_port_present_blt(r, src, 0, PITCH, W, ROWS, 2) == -EAGAIN);
    CHECK(!linuxdrm_close(g));
    /* Vertical blanks reach the DRM core through the polled handler
     * (drmWaitVBlank's relative wait on the active pipe). The handler runs
     * only at the layer's wait steps, so the core's count can be behind the
     * display when a wait starts and catch up at its first step: the first
     * wait synchronises, the second must then last real frames. */
    unsigned vp = chip->lvds ? 1 : 0;
    union drm_wait_vblank wv = { .request = { .type = _DRM_VBLANK_RELATIVE | (chip->lvds ? _DRM_VBLANK_SECONDARY : 0),
                                              .sequence = 1 } };
    e = ioc(f, DRM_IOCTL_WAIT_VBLANK, &wv);
    unsigned vbl0 = DM.vblanks[vp], seq0 = wv.reply.sequence;
    union drm_wait_vblank wv2 = { .request = { .type = _DRM_VBLANK_RELATIVE | (chip->lvds ? _DRM_VBLANK_SECONDARY : 0),
                                               .sequence = 3 } };
    if (!e) e = ioc(f, DRM_IOCTL_WAIT_VBLANK, &wv2);
    if (e || DM.vblanks[vp] < vbl0 + 2 || wv2.reply.sequence < seq0 + 3)
        fprintf(stderr, "wait vblank %04x: %d, model vblanks %u -> %u, sequences %u -> %u, iir reads %u: %s\n", chip->device,
                e, vbl0, DM.vblanks[vp], seq0, wv2.reply.sequence, DM.iir_reads, M.lastlog);
    CHECK(!e && DM.vblanks[vp] >= vbl0 + 2 && wv2.reply.sequence >= seq0 + 3);
    /* GEM still works beside the display: a blit through the engine. */
    uint32_t target = bo_create(f, 4096), batch = bo_create(f, 4096);
    CHECK(target && batch);
    CHECK(!exec_blit(f, target, batch, 0x11223344u, false));
    CHECK(!bo_wait(f, target, 1000000000ll));
    uint32_t px = 0;
    CHECK(!bo_pread(f, target, 0x100, &px, 4) && px == 0x11223344u);   /* the helper's blit lands at +0x100 */
    bo_close(f, target); bo_close(f, batch);
    /* The master (a DDX) changes the configuration, here: every CRTC off,
     * and exits without restoring it. Its close is the last close:
     * i915_driver_lastclose -> intel_fbdev_restore_mode commits the
     * console's configuration again. A console blank is refused while the
     * master owns the display. */
    CHECK(i915_port_console_blank(p, 1) == -EBUSY);
    CHECK(!linuxdrm_close(r));                               /* the GL session ends first: the master's is the last close */
    for (unsigned i = 0; i < res.count_crtcs; i++) {
        struct drm_mode_crtc off = { .crtc_id = crtcs[i] };
        e = ioc(f, DRM_IOCTL_MODE_SETCRTC, &off);
        if (e) fprintf(stderr, "SETCRTC off %04x: %d %s\n", chip->device, e, M.lastlog);
        CHECK(!e);
    }
    CHECK(!(M.regs[D_ADPA / 4] & (1u << 31)));
    if (chip->lvds) CHECK(!(M.regs[D_LVDS / 4] & (1u << 31)));
    CHECK(!linuxdrm_close(f));
    CHECK(M.regs[D_ADPA / 4] & (1u << 31));                  /* the console is back */
    if (chip->lvds) CHECK(M.regs[D_LVDS / 4] & (1u << 31));
    CHECK(!linuxdrm_open(i915_port_device(p), 90, 1, &r));
    src = bo_create(r, sizeof(picture));
    CHECK(src && !bo_pwrite(r, src, 0, picture, sizeof(picture)));
    /* The master's exit: the desktop presents again; GL sessions come and
     * go (each last close runs drm_lastclose) with the module bound, and
     * none of them is ever the master. */
    CHECK(!i915_port_present_blt(r, src, 0, PITCH, W, ROWS, 2));
    bo_close(r, src);
    CHECK(!linuxdrm_close(r));
    for (unsigned k = 0; k < 3; k++) {
        struct linuxdrm_file *s = NULL;
        CHECK(!linuxdrm_open(i915_port_device(p), 91 + k, 1, &s));
        uint32_t h = bo_create(s, sizeof(picture));
        CHECK(h && !bo_pwrite(s, h, 0, picture, sizeof(picture)));
        CHECK(ioc0(s, DRM_IOCTL_SET_MASTER) == -EACCES);     /* a render file: master ioctls are not its */
        CHECK(!i915_port_present_blt(s, h, 0, PITCH, W, ROWS, 2));
        bo_close(s, h);
        CHECK(!linuxdrm_close(s));
    }
    i915_port_stats(p, &st);
    CHECK(st.kms_presents == 6 && st.kms_present_refused == 2);
    linuxdrm_get_stats(i915_port_device(p), &ls0);
    CHECK(ls0.files_open == 0);                              /* only the internal client's file is left */
    /* ---- plan P4.7a: the DOS/firmware hand-over as one transaction, twice ---- */
    for (unsigned round = 0; round < 2; round++) {
        struct linuxdrm_file *s = NULL, *m = NULL, *x = NULL;
        CHECK(!linuxdrm_open(i915_port_device(p), 95, 1, &s));
        uint32_t h = bo_create(s, sizeof(picture)), tgt = bo_create(s, 4096), bat = bo_create(s, 4096);
        for (uint32_t i = 0; i < sizeof(picture); i++) picture[i] = (uint8_t)(i * 17u + 3u + round);
        CHECK(h && tgt && bat && !bo_pwrite(s, h, 0, picture, sizeof(picture)));
        struct drm_i915_gem_mmap_gtt hold_offset={.handle=h};
        struct linuxdrm_mapping *hold_map=NULL;
        struct linuxdrm_map_page hold_page;
        CHECK(!ioc(s,DRM_IOCTL_I915_GEM_MMAP_GTT,&hold_offset));
        CHECK(!linuxdrm_map(s,hold_offset.offset,4096,1,&hold_map,NULL));
        CHECK(!linuxdrm_map_pages(hold_map,0,1,&hold_page));
        /* GPU work still pending when the hand-over begins. */
        CHECK(!exec_blit(s, tgt, bat, 0x0bad0000u + round, false));
        /* A master (the DDX) owns the display: no hand-over until it left
         * (LeaveVT: drmDropMaster; its file stays open). */
        CHECK(!file_open(p, 60, &m));
        CHECK(i915_port_display_suspend(p) == -EBUSY);
        CHECK(!linuxdrm_device_held(i915_port_device(p)));
        CHECK(!ioc0(m, DRM_IOCTL_DROP_MASTER));
        e = i915_port_display_suspend(p);
        if (e) fprintf(stderr, "display suspend %04x round %u: %d %s\n", chip->device, round, e, M.lastlog);
        CHECK(!e && !M.error);
        /* The display is the firmware's: every CRTC off (the 830M's pipes
         * stay on), its GTT entries back, no present, no new file. */
        for (unsigned q = 0; q < chip->pipes; q++) {
            if (chip->device != 0x3577) CHECK(!(M.regs[D_PIPECONF(q) / 4] & D_PIPE_ENABLE));
            CHECK(!(M.regs[D_DSPCNTR(q) / 4] & (1u << 31)));
        }
        for (unsigned i = 0; i < 0x200; i++) CHECK(M.gtt[i] == SCAN_BUS + i * 4096u + 1u);
        CHECK(M.regs[D_VGACNTRL / 4] == (1u << 31));           /* as the firmware had it at the bind */
        CHECK(i915_port_present_blt(s, h, 0, PITCH, W, ROWS, 2) == -EAGAIN);
        CHECK(i915_port_display_suspend(p) == -EBUSY);
        CHECK(linuxdrm_open(i915_port_device(p), 96, 0, &x) == -EBUSY && !x);
        CHECK(linuxdrm_device_held(i915_port_device(p)));
        CHECK(i915_port_destroy(p)==-EBUSY && !linuxdrm_shrink(8));
        CHECK(linuxdrm_close(m)==-EBUSY);
        CHECK(linuxdrm_unmap(hold_map)==-EBUSY);
        CHECK(linuxdrm_map_pages(hold_map,0,1,&hold_page)==-EBUSY);
        CHECK(ioc(s,DRM_IOCTL_GEM_CLOSE,&(struct drm_gem_close){.handle=h})==-EBUSY);
        /* No request of a client runs under the firmware: the DDX cannot
         * take the master back (EnterVT) while DOS owns the display, and a
         * GL client's ioctl is refused whole; the console is suspended. */
        unsigned refused0;
        i915_port_stats(p, &st);
        refused0 = st.handover_refused;
        CHECK(ioc0(m, DRM_IOCTL_SET_MASTER) == -EBUSY);
        CHECK(ioc(s, DRM_IOCTL_I915_GEM_BUSY, &(struct drm_i915_gem_busy){ .handle = tgt }) == -EBUSY);
        CHECK(console_mode_test(p, 800, 600, 60) == -ENODEV && i915_port_console_blank(p, 1) == -ENODEV);
        CHECK(i915_port_backlight_set(p, 1) == -ENODEV);
        CHECK(!i915_port_console(p, &con) && con.suspended);
        /* The polled service reads and writes nothing meanwhile, however
         * long the session lasts. */
        unsigned irq0 = DM.iir_reads, enables0 = DM.pipe_enables;
        M.clock += 12ull * 1000000000ull;
        CHECK(!i915_port_poll(p));
        CHECK(DM.iir_reads == irq0 && DM.pipe_enables == enables0);
        i915_port_stats(p, &st);
        CHECK(st.display_suspended == 1 && st.display_suspends == round + 1 && !st.fault);
        CHECK(st.handover_refused == refused0); /* layer refuses before module entry */
        dos_session(chip);
        if (round == 1) {
            /* A firmware that left the page table un-enableable: the
             * return stops at intel_gmch_enable_gtt with nothing else
             * touched (the display still the firmware's), and may be called
             * again. */
            unsigned errs = model_error_logs;
            M.pgtbl_stuck = true;
            CHECK(i915_port_display_resume(p) == -EIO);
            CHECK(i915_port_display_resume(p) == -EIO);
            M.pgtbl_stuck = false;
            i915_port_stats(p, &st);
            CHECK(st.display_suspended == 1 && st.display_resume_failures == 2 && !st.fault && !st.quarantined);
            CHECK(model_error_logs >= errs + 2);                /* "failed to re-enable GGTT", twice */
            model_error_logs = errs;
            for (unsigned q = 0; q < chip->pipes; q++) CHECK(!(M.regs[D_DSPCNTR(q) / 4] & (1u << 31)));
            CHECK(i915_port_present_blt(s, h, 0, PITCH, W, ROWS, 2) == -EAGAIN);
            CHECK(ioc0(m, DRM_IOCTL_SET_MASTER) == -EBUSY);
        }
        e = i915_port_display_resume(p);
        if (e) fprintf(stderr, "display resume %04x round %u: %d %s\n", chip->device, round, e, M.lastlog);
        CHECK(!e && !M.error);
        CHECK(i915_port_display_resume(p) == -EINVAL);
        CHECK(!linuxdrm_device_held(i915_port_device(p)));
        CHECK(!linuxdrm_map_pages(hold_map,0,1,&hold_page));
        CHECK(!linuxdrm_unmap(hold_map));
        i915_port_stats(p, &st);
        CHECK(!st.display_suspended && st.display_resumes == round + 1 && st.display_resume_failures == (round ? 2u : 0u) &&
              !st.fault);
        /* The page table is enabled again (on gen2 through the owner's one
         * admitted configuration write). */
        CHECK(M.regs[R_PGETBL / 4] & 1u);
        if (!chip->gen3) CHECK((M.gmch_ctrl & 4u) && M.gmch_writes == round + 1 && st.gmch_enables == round + 1);
        else CHECK(!M.gmch_writes && !st.gmch_enables);
        /* Recovered: the saved mode on its pipe, the VGA plane off again,
         * the work that was pending done, rendering and PRESENT working;
         * the DDX takes the display back (EnterVT) and leaves again. */
        CHECK(M.regs[D_VGACNTRL / 4] & (1u << 31));
        CHECK(!ioc0(m, DRM_IOCTL_SET_MASTER));
        CHECK(i915_port_present_blt(s, h, 0, PITCH, W, ROWS, 2) == -EAGAIN);
        CHECK(!ioc0(m, DRM_IOCTL_DROP_MASTER));
        unsigned live = 0;
        for (unsigned i = 0; i < res.count_crtcs; i++) {
            struct drm_mode_crtc c = { .crtc_id = crtcs[i] };
            CHECK(!ioc(m, DRM_IOCTL_MODE_GETCRTC, &c));
            if (!c.mode_valid) continue;
            live++;
            CHECK(c.mode.hdisplay == W && c.mode.vdisplay == H && c.fb_id != 0);
        }
        CHECK(live == expected_active);
        CHECK(!linuxdrm_close(m));
        px = 0;
        CHECK(!bo_wait(s, tgt, 1000000000ll) && !bo_pread(s, tgt, 0x100, &px, 4) && px == 0x0bad0000u + round);
        CHECK(!exec_blit(s, tgt, bat, 0x600d0000u + round, false) && !bo_wait(s, tgt, 1000000000ll));
        CHECK(!bo_pread(s, tgt, 0x100, &px, 4) && px == 0x600d0000u + round);
        e = i915_port_present_blt(s, h, 0, PITCH, W, ROWS, 2);
        if (e) fprintf(stderr, "present after resume %04x: %d %s\n", chip->device, e, M.lastlog);
        CHECK(!e);
        for (uint32_t i = 0; i < PITCH * ROWS; i += 61) CHECK(M.scan[i] == picture[i]);
        bo_close(s, h); bo_close(s, tgt); bo_close(s, bat);
        CHECK(!linuxdrm_close(s));
    }
    /* ---- plan P4.8a: a removal with a client file open is refused whole ---- */
    {
        struct linuxdrm_file *s = NULL;
        CHECK(!linuxdrm_open(i915_port_device(p), 97, 1, &s));
        CHECK(i915_port_destroy(p) == -EBUSY);
        uint32_t h = bo_create(s, sizeof(picture));
        CHECK(h && !bo_pwrite(s, h, 0, picture, sizeof(picture)));
        CHECK(!i915_port_present_blt(s, h, 0, PITCH, W, ROWS, 2));      /* nothing was torn down */
        CHECK(M.regs[D_PIPECONF(chip->lvds ? 1 : 0) / 4] & D_PIPE_ENABLE);
        bo_close(s, h);
        CHECK(!linuxdrm_close(s));
    }
    /* ---- plan P4.6a (contract 22.9): Display Properties mode changes ---- */
    {
        struct linuxdrm_file *m = NULL, *s = NULL;
        unsigned regs0;
        i915_port_stats(p, &st);
        regs0 = st.console_registered;
        /* A master owns the modes: refused, nothing touched. */
        CHECK(!file_open(p, 62, &m));
        CHECK(console_mode_test(p, 800, 600, 60) == -EBUSY);
        CHECK(!linuxdrm_close(m));
        /* (1) A smaller mode in the same framebuffer: every output that
         * reaches it shows 800x600 (the panel scales it up). */
        e = console_mode_test(p, 800, 600, 60);
        if (e) fprintf(stderr, "mode 800x600 %04x: %d %s\n", chip->device, e, M.lastlog);
        CHECK(!e && !M.error);
        CHECK(!i915_port_console(p, &con) && con.width == 800 && con.height == 600 && con.pitch == PITCH &&
              con.bpp == 16 && (uint8_t *)con.pixels == M.scan);
        CHECK(!file_open(p, 63, &m));
        unsigned shown = 0;
        for (unsigned i = 0; i < res.count_crtcs; i++) {
            struct drm_mode_crtc c = { .crtc_id = crtcs[i] };
            CHECK(!ioc(m, DRM_IOCTL_MODE_GETCRTC, &c));
            if (!c.mode_valid) continue;
            shown++;
            if (c.mode.hdisplay != 800 || c.mode.vdisplay != 600)
                fprintf(stderr, "mode 800x600 %04x: CRTC %u shows %ux%u\n", chip->device, i, c.mode.hdisplay, c.mode.vdisplay);
            CHECK(c.mode.hdisplay == 800 && c.mode.vdisplay == 600);
        }
        CHECK(shown == expected_active);
        CHECK(!linuxdrm_close(m));
        CHECK(!linuxdrm_open(i915_port_device(p), 98, 1, &s));
        uint32_t h16 = bo_create(s, sizeof(picture));
        CHECK(h16 && !bo_pwrite(s, h16, 0, picture, sizeof(picture)));
        M.nblits = 0;                                                      /* the model logs its first 32 blits */
        CHECK(!i915_port_present_blt(s, h16, 0, PITCH, W, ROWS, 2));       /* clipped to the 800 visible columns */
        CHECK(M.nblits && M.blits[M.nblits - 1].width == 800 * 2u && M.blits[M.nblits - 1].height == ROWS);
        /* (2) A size beyond every connected output is refused before
         * anything changes: the same mode, the same framebuffer. */
        e = console_mode_test(p, 4000, 3000, 60);
        CHECK(e == -EINVAL);
        i915_port_stats(p, &st);
        CHECK(st.mode_sets == 1 && st.mode_refused == 1 && !st.mode_rollbacks && !st.fault);
        CHECK(!i915_port_console(p, &con) && con.width == 800 && con.height == 600 && (uint8_t *)con.pixels == M.scan);
        CHECK(!i915_port_present_blt(s, h16, 0, PITCH, W, ROWS, 2));
        /* (3) A framebuffer that must grow. First without the memory for
         * it: 1280x1024 needs 1280 pages (stolen memory is too small for
         * it, intelfb_alloc) while the owner lends 1000 more. The memory
         * is asked for before anything is reconfigured (the DDX's order):
         * refused, the same mode on the same framebuffer. */
        if (chip->device != 0x3577) {
            M.run_limit = M.run_pages + 1000;
            e = console_mode_test(p, 1280, 1024, 60);
            M.run_limit = 0;
            i915_port_stats(p, &st);
            if (e != -ENOMEM || st.mode_rollbacks)
                fprintf(stderr, "growth without memory %04x: %d rollbacks %u sets %u registered %u refusals %u: %s\n",
                        chip->device, e, st.mode_rollbacks, st.mode_sets, st.console_registered, M.run_refusals, M.lastlog);
            CHECK(e == -ENOMEM && M.run_refusals);
            CHECK(st.mode_sets == 1 && st.mode_refused == 2 && !st.mode_rollbacks && st.console_registered == regs0 &&
                  !st.console_regrown && !st.fault && !st.quarantined);
            CHECK(!i915_port_console(p, &con) && con.width == 800 && con.height == 600 && con.bpp == 16 &&
                  (uint8_t *)con.pixels == M.scan && !con.suspended);
            CHECK(!i915_port_present_blt(s, h16, 0, PITCH, W, ROWS, 2));
            CHECK(M.regs[D_PIPECONF(chip->lvds ? 1 : 0) / 4] & D_PIPE_ENABLE);   /* nothing went off */
            /* Round 12: allocation failure keeps the exact old view and
             * its picture alive; no destructive preflight or recreation. */
            struct i915_port_mode_result result;
            i915_port_console_mode_result(p, &result);
            CHECK(result.error == -ENOMEM && !result.rollback_error && result.view_valid && !result.view_changed);
            unsigned errors=model_error_logs;
            /* Fragment free RAM so the candidate needs the aperture map
             * instead of the contiguous direct-map shortcut. */
            for (unsigned i=1;i<RAM_PAGES;i+=2) if (!M.run_used[i]) M.run_used[i]=2;
            M.aperture_fail_once=true;
            CHECK(console_mode_test(p,1280,1024,60)<0 && !M.aperture_fail_once);
            for (unsigned i=1;i<RAM_PAGES;i+=2) if (M.run_used[i]==2) M.run_used[i]=0;
            CHECK(!i915_port_console(p,&con) && con.pixels==M.scan && con.width==800 && con.bpp==16);
            CHECK(model_error_logs==errors+1);
            model_error_logs=errors; /* expected "Failed to remap framebuffer" */
            M.atomic_alloc_failures=1;
            CHECK(console_mode_test(p,1280,1024,60)==-ENOMEM && !M.atomic_alloc_failures);
            i915_port_console_mode_result(p,&result);
            CHECK(result.error==-ENOMEM && !result.rollback_error && result.view_valid && !result.view_changed);
            CHECK(!i915_port_console(p,&con) && con.pixels==M.scan && con.width==800 && con.bpp==16);
            regs0 = st.console_registered;
        }
        /* (4) Growth beyond the firmware framebuffer: 1280x1024 on the
         * monitor (its EDID lists it); a new, larger console framebuffer
         * (intelfb_alloc), the panel keeps its own mode on the same one. */
        e = console_mode_test(p, 1280, 1024, 60);
        i915_port_stats(p, &st);
        if (e) fprintf(stderr, "mode 1280x1024 %04x: %d refused %u rollbacks %u regrown %u registered %u: %s\n", chip->device, e,
                       st.mode_refused, st.mode_rollbacks, st.console_regrown, st.console_registered, M.lastlog);
        if (chip->device == 0x3577) {
            /* The 830M's monitor has no DDC answer (bit-banged bus without a
             * slave): its mode list stops at 1024x768, so the change is
             * refused and rolled back. */
            CHECK(e == -EINVAL);
            CHECK(!i915_port_console(p, &con) && con.width == 800 && con.height == 600);
        } else {
            CHECK(!e && !M.error);
            i915_port_stats(p, &st);
            CHECK(st.console_registered == regs0 + 1 && st.console_regrown >= 1);
            e = i915_port_console(p, &con);
            if (e || con.surface_width != 1280 || con.bpp != 32)
                fprintf(stderr, "console after growth %04x: %d %ux%u bpp %u pitch %u pixels %p (scan %p) %s\n", chip->device, e,
                        con.width, con.height, con.bpp, con.pitch, con.pixels, (void *)M.scan, M.lastlog);
            /* The surface is 1280x1024; the console's own size is what
             * every output shows: the panel's 1024x768 where there is one. */
            CHECK(!e && con.surface_width == 1280 && con.surface_height == 1024 && con.bpp == 32 &&
                  con.pitch >= 1280 * 4 && con.pixels && (uint8_t *)con.pixels != M.scan);
            CHECK(con.width == (chip->lvds ? W : 1280u) && con.height == (chip->lvds ? H : 1024u));
            CHECK(!file_open(p, 64, &m));
            unsigned big = 0, any = 0;
            for (unsigned i = 0; i < res.count_crtcs; i++) {
                struct drm_mode_crtc c = { .crtc_id = crtcs[i] };
                CHECK(!ioc(m, DRM_IOCTL_MODE_GETCRTC, &c));
                if (!c.mode_valid) continue;
                any++;
                if (c.mode.hdisplay == 1280 && c.mode.vdisplay == 1024) big++;
                else CHECK(c.mode.hdisplay == W && c.mode.vdisplay == H);   /* the panel */
            }
            CHECK(big == 1 && any == expected_active);
            CHECK(!linuxdrm_close(m));
            /* PRESENT follows the new framebuffer: its pixel size and pitch. */
            CHECK(i915_port_present_blt(s, h16, 0, PITCH, W, ROWS, 2) == -EINVAL);
            static uint8_t picture32[1280 * 4 * 16];
            for (uint32_t i = 0; i < sizeof(picture32); i++) picture32[i] = (uint8_t)(i * 3u + 1u);
            uint32_t h32 = bo_create(s, sizeof(picture32));
            CHECK(h32 && !bo_pwrite(s, h32, 0, picture32, sizeof(picture32)));
            M.nblits = 0;
            e = i915_port_present_blt(s, h32, 0, 1280 * 4, 1280, 16, 4);
            if (e) fprintf(stderr, "present 1280 %04x: %d %s\n", chip->device, e, M.lastlog);
            CHECK(!e);
            CHECK(M.blits[M.nblits - 1].dpitch == con.pitch && M.blits[M.nblits - 1].width == 1280 * 4u &&
                  M.blits[M.nblits - 1].height == 16);
            bo_close(s, h32);
            /* (5) Back to 1024x768 in the larger framebuffer. */
            CHECK(!console_mode_test(p, W, H, 60));
            CHECK(!i915_port_console(p, &con) && con.width == W && con.height == H && con.bpp == 32);
        }
        bo_close(s, h16);
        CHECK(!linuxdrm_close(s));
        i915_port_stats(p, &st);
        CHECK(!st.fault && !st.quarantined);
    }
    i915_port_stats(p, &st);
    CHECK(!st.fault && !st.quarantined && !M.error);
    /* ---- clean removal (plan P4.8a): every pipe, plane and port off, the
     * firmware's GTT entries back ---- */
    e = i915_port_destroy(p);
    if (e) fprintf(stderr, "display destroy %04x: %d %s\n", chip->device, e, M.lastlog);
    CHECK(!e);
    for (unsigned q = 0; q < chip->pipes; q++) {
        /* The 830M keeps both pipes running (the "pipes" power well,
         * intel_display_power_well.c 1032-1051). */
        if (chip->device != 0x3577) CHECK(!(M.regs[D_PIPECONF(q) / 4] & D_PIPE_ENABLE));
        CHECK(!(M.regs[D_DSPCNTR(q) / 4] & (1u << 31)));
    }
    CHECK(!(M.regs[D_ADPA / 4] & (1u << 31)));
    if (chip->lvds) CHECK(!(M.regs[D_LVDS / 4] & (1u << 31)) && !(M.regs[D_PP_CONTROL / 4] & 1u));
    CHECK(!DM.ier_nonzero);
    /* No drm_err from the display units (a wait that timed out, a FIFO
     * underrun, a state mismatch at the modeset verification). */
    if (model_error_logs) fprintf(stderr, "display %04x: %u upstream error line(s), last log: %s\n", chip->device,
                                  model_error_logs, M.lastlog);
    CHECK(!model_error_logs);
    DM.on = false;                                           /* the lease is over */
    if (!chip->gen3) {
        /* Upstream leak, suppressed here and not patched (directive rule for
         * upstream leaks): display/intel_dvo.c intel_dvo_init (397-549)
         * allocates its connector with intel_connector_alloc, whose
         * intel_connector_init (intel_connector.c 40-59) allocates the
         * connector state, and when no DVO transmitter answers frees the
         * connector alone (548). One block of sizeof(struct
         * intel_digital_connector_state) per bind of a gen2 chip without a
         * transmitter; exactly one here. */
        if (M.allocs != M.frees + 1) model_dump_live();
        CHECK(M.allocs == M.frees + 1);
        M.frees++;
    }
    if (M.allocs != M.frees) model_dump_live();              /* diagnosis before check_handback's verdict */
    check_handback();
    printf("PASS i915 display %04x (%s%s): DRIVER_MODESET with %u CRTC(s), %u planes, %u connector(s) (VGA%s%s), "
           "VBT %s; upstream's fbdev console on the firmware's framebuffer (reused, its picture kept, drawn through "
           "the aperture view, blanked and unblanked%s, restored after a master turned every CRTC off and exited), "
           "first on pipe %c; %u connected output(s) report modes (EDID over GMBUS%s); Display Properties: 800x600 in "
           "the same framebuffer%s, a size no output reaches refused untouched, %s; "
           "PRESENT by the internal client on the committed scanout (the "
           "pipe's scan-line wait), refused while a file is the master, across master drop/set, the master's exit "
           "and three more GL sessions on the render node; two DOS/firmware hand-overs (refused with a master, begun after its "
           "DROPMASTER; pending GPU work finished first; every CRTC off, the firmware's GTT entries and VGA state back; "
           "meanwhile SETMASTER, a GL ioctl, a new file, the console requests and the polled service all refused or idle; "
           "after the firmware rewrote pipe A, the ring, the status page and stolen memory and disabled the page table: "
           "the GTT enabled again%s, the saved mode, rendering and PRESENT again, the former master back by SETMASTER; a "
           "return on a page table that will not enable answered -EIO twice with the display still handed over, then "
           "succeeded); "
           "a removal refused whole with a client file open; master drop/set between two primary files; vertical blanks "
           "through the polled upstream handler (IER never set); a blit beside the display; clean removal with every "
           "pipe, plane and port off and the firmware's GTT entries back\n", chip->device, chip->what,
           rom ? ", VBT in the ROM" : "", chip->pipes, 2 * chip->pipes, chip->connectors, chip->lvds ? ", LVDS" : "",
           tv ? ", TV" : "", rom ? "from the ROM image (BDB 155)" : "defaults",
           chip->lvds ? " with the panel's power and backlight, the backlight set through the class device and kept" : "",
           'A', connected,
           chip->lvds ? ", the panel's fixed mode" : "", chip->lvds ? " (the panel scales it)" : "",
           chip->device == 0x3577 ? "1280x1024 refused (its monitor answers no DDC)"
                                  : "growth to 1280x1024 without memory or an aperture mapping refused with the exact old "
                                    "view retained, a KMS commit allocation failure rolled back on that same framebuffer, "
                                    "then growth on a new 32 bpp framebuffer with PRESENT following it, and back",
           chip->gen3 ? "" : " (the bridge's I830_GMCH_ENABLED through the owner)");
}
static const struct display_chip display_gen2[] = {
    { 0x3577, 0x3575, false, false, 2, 1, "830M" },
    { 0x2562, 0x2560, false, false, 1, 1, "845G" },
    { 0x3582, 0x3580, false, true, 2, 2, "855GM, panel on pipe B" },
    { 0x2572, 0x2570, false, false, 1, 1, "865G" },
};
static const struct display_chip display_gen3[] = {
    { 0x2582, 0x2580, true, false, 2, 1, "915G" },
    { 0x258a, 0x2588, true, false, 2, 1, "E7221" },
    { 0x2592, 0x2590, true, true, 2, 3, "915GM, panel on pipe B" },
    { 0x2772, 0x2770, true, false, 2, 1, "945G" },
    { 0x27a2, 0x27a0, true, true, 2, 3, "945GM, panel on pipe B" },
    { 0x27ae, 0x27ac, true, true, 2, 3, "945GME, panel on pipe B" },
};
static void scenario_display_gen2(void)
{
    for (unsigned i = 0; i < sizeof(display_gen2) / sizeof(display_gen2[0]); i++) display_run(&display_gen2[i], i == 2);
}
static void scenario_display_gen3(void)
{
    for (unsigned i = 0; i < sizeof(display_gen3) / sizeof(display_gen3[0]); i++) display_run(&display_gen3[i], i == 0 || i == 4);
}

/* A step's name in the verbose log (I915_PORT_VERBOSE), for diagnosis. */
static void mark(const char *what) { if (getenv("I915_PORT_VERBOSE")) fprintf(stderr, "---- %s\n", what); }
/* ---- round 11: the display lent, shared set-up of the scenarios below -------- */
static struct i915_port_config display_config(const struct display_chip *chip, bool monitor, uint32_t pitch)
{
    model_reset(chip->device, chip->bridge, chip->gen3);
    if (chip->gen3) M.ifpaddr = IFP_BUS | 1u;
    struct i915_port_config cfg = config(chip->device, chip->bridge, chip->gen3);
    if (chip->gen3) cfg.ifp_bus = 0;
    cfg.gtt_first = 0; cfg.gtt_count = ENTRIES;
    cfg.ram_pages = RAM_PAGES - 1024;
    M.win_first = 0; M.win_pages = ENTRIES;
    cfg.stolen_bus = SCAN_BUS; cfg.stolen_bytes = SCAN_BYTES;
    cfg.display = 1;
    dm_firmware(chip->lvds, pitch);
    M.regs[D_DSPCNTR(0) / 4] = (M.regs[D_DSPCNTR(0) / 4] & ~(0xfu << 26)) | (5u << 26);   /* BGRX565 */
    if (monitor) { dm_make_edid(DM.edid[0], false); DM.has_edid[0] = true; DM.crt_load = true; }
    if (chip->lvds) { dm_make_edid(DM.edid[1], true); DM.has_edid[1] = true; }
    for (uint32_t i = 0; i < pitch * 768u; i++) M.scan[i] = (uint8_t)(i * 7u + (i >> 11));
    return cfg;
}
/* Real original intel_lvds.c DMI quirk, with firmware bytes supplied by the
 * platform rather than a replacement match function in the Intel module. */
static uint8_t dmi_test_bios[65536], dmi_test_table[64];
static int display_dmi_read(void *ctx, linuxdrm_u64 bus, void *out, size_t bytes)
{
    (void)ctx;
    if (bus == 0xf0000 && bytes == sizeof(dmi_test_bios)) memcpy(out, dmi_test_bios, bytes);
    else if (bus == 0x200000 && bytes == sizeof(dmi_test_table)) memcpy(out, dmi_test_table, bytes);
    else return -EFAULT;
    return 0;
}
static void scenario_display_dmi(void)
{
    /* AOpen's board-table entry is upstream and applies before LVDS probe.
     * The synthetic firmware otherwise exposes a real connected panel. */
    for (unsigned round = 0; round < 2; round++) {
        memset(dmi_test_bios, 0, sizeof(dmi_test_bios));
        memset(dmi_test_table, 0, sizeof(dmi_test_table));
        uint8_t *e = dmi_test_bios + 16;
        memcpy(e, "_DMI_", 5); e[6] = sizeof(dmi_test_table); e[10] = 0x20; e[12] = 1; e[14] = 0x24;
        unsigned sum = 0; for (unsigned i = 0; i < 15; i++) sum += e[i]; e[5] = -sum;
        dmi_test_table[0] = 2; dmi_test_table[1] = 6; dmi_test_table[4] = 1; dmi_test_table[5] = 2;
        memcpy(dmi_test_table + 6, round ? "Other\0i915GMm-HFS\0" : "AOpen\0i915GMm-HFS\0", 18);
        const struct display_chip *chip = &display_gen3[2]; /* 915GM */
        struct i915_port_config cfg = display_config(chip, true, 2048);
        struct i915_port *p = NULL;
        CHECK(!i915_port_create(&IO_DISPLAY, &cfg, &p));
        struct i915_port_stats st; i915_port_stats(p, &st);
        CHECK(st.connectors == chip->connectors - (round ? 0u : 1u));
        CHECK(!i915_port_display_suspend(p) && !i915_port_display_resume(p));
        CHECK(!i915_port_destroy(p));
        CHECK(!M.error && M.allocs == M.frees && !M.runs_live);
    }
    puts("PASS i915 DMI: original AOpen no-LVDS quirk matches SMBIOS, nonmatching board retains panel; suspend/resume and repeated binding");
}
/* fx-intelops final round: the ACPI IGD OpRegion (Intel "IGD OpRegion
 * Specification" 1.0/2.0; Linux v6.1.100 display/intel_opregion.c whole)
 * on a 915GM: the firmware's 8 KiB in ACPI NVS at ASLS (FCh), mapped by
 * memremap through the platform's firmware_map; the header, mailbox 1
 * (ACPI: DRDY, CSTS, CEVT, DIDL, CADL, CHPD), mailbox 2 (SWSCI: SCIC, PARM,
 * DSLP), mailbox 3 (ASLE: ARDY, ASLC, TCHE, BCLP, CBLV) and the VBT in
 * mailbox 4 (offsets of the upstream structs opregion_header/_acpi/_swsci/
 * _asle). */
static void display_settle(struct i915_port *p, uint64_t ns);
#define OPR_BUS 0x3f6f0000u
#define OPR_DRDY 0x100u
#define OPR_CSTS 0x104u
#define OPR_CEVT 0x108u
#define OPR_DIDL 0x120u
#define OPR_CADL 0x160u
#define OPR_CHPD 0x1a8u
#define OPR_SCIC 0x200u
#define OPR_ARDY 0x300u
#define OPR_ASLC 0x304u
#define OPR_TCHE 0x308u
#define OPR_BCLP 0x310u
#define OPR_CBLV 0x318u
static uint8_t opregion[8192] __attribute__((aligned(4096)));
static unsigned opr_maps, opr_unmaps;
static bool opr_refuse;
static void *opr_map(void *ctx, linuxdrm_u64 bus, size_t bytes)
{
    (void)ctx;
    if (opr_refuse || bus < OPR_BUS || bus + bytes > OPR_BUS + sizeof(opregion)) return NULL;
    opr_maps++;
    return opregion + (bus - OPR_BUS);
}
static void opr_unmap(void *ctx, void *view, size_t bytes)
{
    (void)ctx;
    CHECK(view == opregion && bytes == sizeof(opregion) && opr_unmaps < opr_maps);
    opr_unmaps++;
}
static uint32_t opr32(unsigned off) { uint32_t v; memcpy(&v, opregion + off, 4); return v; }
static void opr_set32(unsigned off, uint32_t v) { memcpy(opregion + off, &v, 4); }
/* Version 2.0 with mailboxes 1-3 and, in mailbox 4, a VBT without the TV
 * encoder (the model's ROM VBT, int_tv_support clear); the ROM then has no
 * image, so a TV connector would only come from intel_bios defaults. */
static void opregion_fixture(const char *signature)
{
    memset(opregion, 0, sizeof(opregion));
    memcpy(opregion, signature, 16);
    opr_set32(0x10, 8);                                   /* size (KiB) */
    opregion[0x17] = 2;                                   /* over.major 2, minor 0 */
    opr_set32(0x58, 7);                                   /* MBOX_ACPI | MBOX_SWSCI | MBOX_ASLE */
    dm_make_rom(false, true);
    memcpy(opregion + 0x400, DM.rom + 0x40, 0x50);
    memset(DM.rom, 0, sizeof(DM.rom)); DM.rom_bytes = 0;
    M.asls = OPR_BUS;
}
/* fx-intelops round 2 (item 5): the kernel's ACPI device nodes of a 915GM
 * notebook, as the layer's Linux ACPI glue serves them to video_detect.c's
 * find_video walk and intel_acpi.c (ACPI_COMPANION, connector fwnodes,
 * the GFX0 _DSM): the root bridge, GFX0 at _ADR 0x20000 (00:02.0) with
 * _DOD/_DOS/_DSM, the panel LCD0 (_ADR 0x400) and the CRT (_ADR 0x100).
 * display-opregion-video gives LCD0 _BCL and _BCM (a backlight-capable
 * ACPI video output: video_detect.c answers acpi_video); display-opregion
 * does not (native). video_detect.c decides once per boot, hence one
 * process each. */
enum { OPR_PCI0, OPR_GFX0, OPR_LCD0, OPR_CRT0, OPR_NODES };
static bool opr_acpi_backlight;
static const char opr_pci0_cid[][32] = {"PNP0A03"};
static int opr_nodes(void *ctx, unsigned *nodes, unsigned *wmi)
{ (void)ctx; *nodes = OPR_NODES; *wmi = 0; return 0; }
static int opr_node(void *ctx, unsigned index, struct linuxdrm_acpi_node *out)
{
    (void)ctx;
    const unsigned on = LINUXDRM_ACPI_NODE_DEVICE | LINUXDRM_ACPI_NODE_PRESENT | LINUXDRM_ACPI_NODE_ENABLED;
    const unsigned adr = on | LINUXDRM_ACPI_NODE_ADR;
    switch (index) {
    case OPR_PCI0: *out = (struct linuxdrm_acpi_node){"\\_SB_.PCI0", "PNP0A08", opr_pci0_cid, 1, 0,
                                                       on | LINUXDRM_ACPI_NODE_ROOT_BRIDGE, 0, 0, 0}; return 0;
    case OPR_GFX0: *out = (struct linuxdrm_acpi_node){"\\_SB_.PCI0.GFX0", NULL, NULL, 0, OPR_PCI0 + 1, adr,
                                                       LINUXDRM_ACPI_M_DOD | LINUXDRM_ACPI_M_DOS | LINUXDRM_ACPI_M_DSM,
                                                       0x20000, 0}; return 0;
    case OPR_LCD0: *out = (struct linuxdrm_acpi_node){"\\_SB_.PCI0.GFX0.LCD0", NULL, NULL, 0, OPR_GFX0 + 1, adr,
                                                       opr_acpi_backlight ? LINUXDRM_ACPI_M_BCL | LINUXDRM_ACPI_M_BCM : 0,
                                                       0x400, 0}; return 0;
    case OPR_CRT0: *out = (struct linuxdrm_acpi_node){"\\_SB_.PCI0.GFX0.CRT0", NULL, NULL, 0, OPR_GFX0 + 1, adr, 0,
                                                       0x100, 0}; return 0;
    }
    return -EINVAL;
}
static const struct linuxdrm_pci_function opr_functions[] = {
    {0x8086, 0x2590, 0, 0x00, 0, 0, 0x060000},     /* 00:00.0 host bridge */
    {0x8086, 0x2592, 0, 0x10, 0, 0, 0x030000},     /* 00:02.0 the 915GM: GFX0 */
};
static int opr_pci_function(void *ctx, unsigned index, struct linuxdrm_pci_function *out)
{
    (void)ctx;
    if (index >= sizeof(opr_functions) / sizeof(opr_functions[0])) return -ENOENT;
    *out = opr_functions[index];
    return 0;
}
/* The GFX0 _DSMs (intel_acpi.c 16-28): intel_dsm_detect's acpi_check_dsm
 * query (function 0) of intel_dsm_guid 7ed873d3-c2d0-4e4f-a854-
 * 0f1317b01c2c at the module's load (display.c intel_register_dsm_handler)
 * and intel_opregion_resume's intel_dsm_get_bios_data_funcs_supported
 * (intel_dsm_guid2 3e5b41c6-eb1d-4260-9d15-c71fbadae414, function 0),
 * both revision 1 (INTEL_DSM_REVISION_ID); the firmware returns nothing,
 * so the query finds no mux functions. ACPICA's external objects as the
 * layer packs them (a buffer: type, length, pointer; an integer: type,
 * value). */
static unsigned opr_dsm_query, opr_dsm_bios, opr_dsm_bad;
struct opr_acpi_buffer { uint32_t type, length; const uint8_t *pointer; };
struct opr_acpi_integer { uint32_t type; uint64_t value; };
static int opr_evaluate(void *ctx, unsigned node, const char method[4], const void *args, size_t args_bytes,
                        unsigned nargs, size_t object_size, void *out, size_t out_bytes, size_t *used, uint32_t *status)
{
    (void)ctx; (void)out; (void)out_bytes;
    static const uint8_t guid[16] = {0xd3, 0x73, 0xd8, 0x7e, 0xd0, 0xc2, 0x4f, 0x4e,
                                     0xa8, 0x54, 0x0f, 0x13, 0x17, 0xb0, 0x1c, 0x2c};
    static const uint8_t guid2[16] = {0xc6, 0x41, 0x5b, 0x3e, 0x1d, 0xeb, 0x60, 0x42,
                                      0x9d, 0x15, 0xc7, 0x1f, 0xba, 0xda, 0xe4, 0x14};
    *used = 0; *status = 0;
    struct opr_acpi_buffer b; struct opr_acpi_integer rev, fn;
    if (memcmp(method, "_DSM", 4) || node != OPR_GFX0 || nargs != 4 || object_size < sizeof(b) ||
        args_bytes < 4 * object_size) {
        opr_dsm_bad++;
        return 0;
    }
    memcpy(&b, args, sizeof(b));
    memcpy(&rev, (const uint8_t *)args + object_size, sizeof(rev));
    memcpy(&fn, (const uint8_t *)args + 2 * object_size, sizeof(fn));
    bool inside = (uintptr_t)b.pointer >= (uintptr_t)args && b.length == 16 &&
                  (uintptr_t)b.pointer + 16 <= (uintptr_t)args + args_bytes;
    if (b.type != 3 || !inside || rev.type != 1 || rev.value != 1 || fn.type != 1 || fn.value != 0) opr_dsm_bad++;
    else if (!memcmp(b.pointer, guid, 16)) opr_dsm_query++;
    else if (!memcmp(b.pointer, guid2, 16)) opr_dsm_bios++;
    else opr_dsm_bad++;
    return 0;
}
/* The kernel side of the layer's backlight class (fx-intelops round 2,
 * addendum 2): what the platform was handed. */
static struct { unsigned publishes, reports, withdraws; uint32_t max, brightness, type, value, tag; int error; } opr_bl;
static int opr_bl_publish(void *ctx, uint32_t max, uint32_t brightness, uint32_t type)
{
    (void)ctx;
    opr_bl.publishes++; opr_bl.max = max; opr_bl.brightness = brightness; opr_bl.type = type;
    return 0;
}
static void opr_bl_report(void *ctx, uint32_t value, uint32_t tag, int error)
{ (void)ctx; opr_bl.reports++; opr_bl.value = value; opr_bl.tag = tag; opr_bl.error = error; }
static void opr_bl_withdraw(void *ctx) { (void)ctx; opr_bl.withdraws++; }
/* The firmware's SWSCI handler (the _Lxx method the GSSCIE SCI runs, in
 * the native scenario): answers GBDA "supported calls" with bit 0 (the
 * requested-callbacks call) and every other function with no bits, exit
 * status success, the indicator cleared (IGD OpRegion 2.0, mailbox 2). */
#define OPR_PARM 0x204u
static unsigned opr_sci_calls;
static void opr_swsci_handler(void)
{
    uint32_t scic = opr32(OPR_SCIC);
    if (!(scic & 1u)) return;
    opr_sci_calls++;
    opr_set32(OPR_PARM, (scic & 0xfffeu) == 0x8u ? 1u : 0u);
    opr_set32(OPR_SCIC, (scic & 0xff00u) | (1u << 5));
}
static void scenario_display_opregion(bool video)
{
    const struct display_chip *chip = &display_gen3[2];   /* 915GM: mobile, the panel on pipe B */
    /* Native (no ACPI video backlight): video_detect answers native, the
     * class device is registered and published as the kernel's NATIVE
     * method, a request reaches the panel at the next poll, and an ASLE
     * request is acknowledged and ignored (asle_set_backlight 470-474);
     * the firmware answers SWSCI. ACPI video (LCD0 with _BCL/_BCM): the
     * class device is skipped (intel_backlight.c 958) and the ASLE request
     * sets the panel through intel_backlight_set_acpi, in combination mode
     * with the LBPC byte; the firmware does not answer SWSCI. */
    mark(video ? "opregion: ACPI video backlight" : "opregion: native backlight");
    struct i915_port_config cfg = display_config(chip, true, 2048);
    opregion_fixture("IntelGraphicsMem");
    if (video) { M.regs[D_BLC_PWM_CTL / 4] |= 1u << 16; M.lbpc = 0xff; }   /* BLM_LEGACY_MODE */
    else M.swsci_sci = opr_swsci_handler;
    unsigned maps = opr_maps;
    struct i915_port *p = NULL;
    CHECK(!i915_port_create(&IO_DISPLAY, &cfg, &p));
    struct i915_port_stats st; i915_port_stats(p, &st);
    CHECK(opr_maps == maps + 1 && opr_unmaps == maps);
    CHECK(st.opregion_version == 0x020000u && st.opregion_mboxes == 7u && st.opregion_vbt == 1u && st.opregion_live);
    CHECK(st.connectors == chip->connectors - 1u);    /* the OpRegion's VBT, not the defaults */
    CHECK(opr_dsm_query == 1u && opr_dsm_bios == 1u && !opr_dsm_bad);   /* the GFX0 _DSMs through the companion */
    /* swsci_setup (lead decision 4b): the SWSCI word written as the owner
     * admits it (SCISEL, then GSSCIE: the SCI). Native: the firmware
     * answers all three setup calls (GBDA supported calls, its requested
     * callbacks, SBCB supported callbacks), each its own SCI (the driver
     * clears GSSCIE before raising it again). ACPI video: no answer: the
     * first request waits its DSLP and keeps its indicator, the second is
     * not supported (-EINVAL), the third answers -EBUSY at once. */
    if (video) CHECK(opr32(OPR_SCIC) == 0x9u && M.swsci_scis == 1u && M.swsci_writes == 2u);
    else CHECK(opr_sci_calls == 3u && M.swsci_scis == 3u && M.swsci_writes == 6u && !(opr32(OPR_SCIC) & 1u));
    CHECK(M.swsci == 0x8001u && st.swsci_writes == M.swsci_writes && st.refused_writes == 1u);   /* IER without a routed line */
    /* intel_opregion_register -> resume: the driver is ready. */
    CHECK(opr32(OPR_CHPD) == 1u && opr32(OPR_DRDY) == 1u && !opr32(OPR_CSTS));
    CHECK(opr32(OPR_ARDY) == 1u && opr32(OPR_TCHE) == 2u);
    uint32_t d0 = opr32(OPR_DIDL), d1 = opr32(OPR_DIDL + 4);
    CHECK(((d0 == 0x400u && d1 == 0x100u) || (d0 == 0x100u && d1 == 0x400u)) && !opr32(OPR_DIDL + 8));
    CHECK(opr32(OPR_CADL) == d0 && opr32(OPR_CADL + 4) == d1 && !opr32(OPR_CADL + 8));
    uint32_t level, max;
    int bl = i915_port_backlight(p, &level, &max);
    CHECK(video ? bl == -ENODEV : !bl);
    if (video) CHECK(!opr_bl.publishes && linuxdrm_backlight_request(1, 1) == -ENODEV);
    else {
        /* The class device published (BACKLIGHT_RAW, its range and level);
         * a SET's value applied at the owner's next poll and reported. */
        CHECK(opr_bl.publishes == 1 && opr_bl.type == 1u && opr_bl.max == max && opr_bl.brightness == level);
        uint32_t target = max / 3u ? max / 3u : 1u;
        CHECK(target != level && !linuxdrm_backlight_request(target, 1));
        display_settle(p, 1000000);
        uint32_t now = 0;
        CHECK(!i915_port_backlight(p, &now, &max) && now == target);
        CHECK(opr_bl.reports >= 1 && opr_bl.value == target && opr_bl.tag == 1u && !opr_bl.error);
        /* Past max_brightness: backlight_device_set_brightness's -EINVAL,
         * reported with the device's unchanged value. */
        CHECK(!linuxdrm_backlight_request(max + 1u, 1));
        display_settle(p, 1000000);
        CHECK(!i915_port_backlight(p, &now, &max) && now == target);
        CHECK(opr_bl.value == target && opr_bl.tag == 1u && opr_bl.error == -EINVAL);
        level = now;
    }
    uint32_t pwm = M.regs[D_BLC_PWM_CTL / 4];
    unsigned lbpc_writes = M.lbpc_writes;
    i915_port_stats(p, &st);
    CHECK(lbpc_writes == st.lbpc_writes);
    /* The firmware's request: BCLP 128/255 valid, ASLC_SET_BACKLIGHT,
     * then the ASLE interrupt (IIR I915_ASLE_INTERRUPT). */
    opr_set32(OPR_BCLP, 0x80000000u | 128u);
    opr_set32(OPR_ASLC, 1u << 1);
    dm_raise(1u << 0);
    display_settle(p, 2000000);
    CHECK(!opr32(OPR_ASLC));                          /* answered, no failure bit */
    if (video) {
        CHECK(opr32(OPR_CBLV) == (0x80000000u | 51u)); /* DIV_ROUND_UP(128 * 100, 255) */
        CHECK(M.regs[D_BLC_PWM_CTL / 4] != pwm && M.lbpc_writes > lbpc_writes);
        i915_port_stats(p, &st);
        CHECK(st.lbpc_writes == M.lbpc_writes);
    } else CHECK(M.regs[D_BLC_PWM_CTL / 4] == pwm && !opr32(OPR_CBLV) && M.lbpc_writes == lbpc_writes);
    /* The ACPI video notifier (intel_opregion_video_event): another
     * class leaves CSTS; a video event clears it. */
    opr_set32(OPR_CSTS, 3);
    CHECK(!linuxdrm_acpi_event("battery", "BAT0", 0x80, 0));
    display_settle(p, 1000000);
    CHECK(opr32(OPR_CSTS) == 3u);
    opr_set32(OPR_CEVT, video);
    CHECK(!linuxdrm_acpi_event("video", "VID_", 0x80, 0));
    display_settle(p, 1000000);
    CHECK(!opr32(OPR_CSTS));
    /* The hand-over to the firmware: ARDY and DRDY clear while it owns
     * the display, set again at the return. */
    CHECK(!i915_port_display_suspend(p));
    i915_port_stats(p, &st);
    CHECK(!opr32(OPR_ARDY) && !opr32(OPR_DRDY) && !st.opregion_live);
    CHECK(!i915_port_display_resume(p));
    i915_port_stats(p, &st);
    CHECK(opr32(OPR_ARDY) == 1u && opr32(OPR_DRDY) == 1u && st.opregion_live);
    CHECK(!i915_port_destroy(p));
    CHECK(opr_unmaps == opr_maps && !opr32(OPR_ARDY) && !opr32(OPR_DRDY));
    CHECK(linuxdrm_acpi_event("video", "VID_", 0x80, 0) == -ENODEV);   /* the notifier left with the module */
    /* The class device left with the module: withdrawn once. */
    CHECK(opr_bl.withdraws == (video ? 0u : 1u) && linuxdrm_backlight_request(1, 1) == -ENODEV);
    /* One allocation stays: the layer's PCI device of GFX0's companion
     * (acpi_get_pci_dev, find_video's walk), kept for the boot as Linux's
     * ACPI devices are. */
    CHECK(!M.error && M.allocs == M.frees + 1u && !M.runs_live);
    if (video) {
        puts("PASS i915 OpRegion (ACPI video): LCD0 _BCL/_BCM in the kernel's nodes, video_detect.c acpi_video, class "
             "device skipped, ASLE backlight served (CBLV, LBPC), SWSCI written as the owner admits it (unanswered: DSLP, "
             "-EINVAL, -EBUSY), GFX0 _DSM, DIDL/CADL, ARDY/DRDY across the hand-over, the video notifier clears CSTS");
        return;
    }
    /* No OpRegion (ASLS 0), a wrong signature, a refused mapping: the
     * module runs without one (intel_opregion_setup's answer is optional),
     * with the defaults' TV encoder, and gives back what it mapped. */
    for (unsigned failure = 0; failure < 3; failure++) {
        cfg = display_config(chip, true, 2048);
        opregion_fixture(failure == 1 ? "IntelGraphicsMeM" : "IntelGraphicsMem");
        if (!failure) M.asls = 0;
        opr_refuse = failure == 2;
        maps = opr_maps;
        p = NULL;
        CHECK(!i915_port_create(&IO_DISPLAY, &cfg, &p));
        i915_port_stats(p, &st);
        CHECK(opr_maps == maps + (failure == 1 ? 1u : 0u) && opr_unmaps == opr_maps);
        CHECK(!st.opregion_version && !st.opregion_live && st.refused_writes == 1u && st.connectors == chip->connectors);
        CHECK(!opr32(OPR_ARDY) && !opr32(OPR_DRDY));
        CHECK(linuxdrm_acpi_event("video", "VID_", 0x80, 0) == -ENODEV);
        CHECK(!i915_port_display_suspend(p) && !i915_port_display_resume(p));
        CHECK(!i915_port_destroy(p));
        CHECK(!M.error && M.allocs == M.frees && !M.runs_live);   /* counted from model_reset: the companion device is older */
        opr_refuse = false;
    }
    CHECK(opr_bl.publishes == 4u && opr_bl.withdraws == 4u);   /* each binding's class device, then gone */
    puts("PASS i915 OpRegion (native): no ACPI video backlight in the kernel's nodes, video_detect.c native, the class "
         "device published as the kernel's NATIVE method and a request applied at the next poll, ASLE backlight ignored, "
         "SWSCI answered by the firmware (three setup calls), GFX0 _DSM, DIDL/CADL, ARDY/DRDY across the hand-over, the "
         "video notifier clears CSTS, unmapped at the unbind; no/invalid/unmappable OpRegion");
}
/* The pipes that show a picture now, as a mask (bit 0 pipe A, bit 1 pipe
 * B): the pipe enabled with a primary plane enabled on it. The hardware
 * state is the functional answer (GETRESOURCES is not a render-node
 * request, and a primary file opened to ask would be the DRM master). */
static unsigned crtcs_showing(void)
{
    unsigned mask = 0;
    for (unsigned pipe = 0; pipe < 2; pipe++)
        if ((M.regs[D_PIPECONF(pipe) / 4] & D_PIPE_ENABLE) &&
            ((M.regs[D_DSPCNTR(0) / 4] & (1u << 31) && ((M.regs[D_DSPCNTR(0) / 4] >> 24) & 1u) == pipe) ||
             (M.regs[D_DSPCNTR(1) / 4] & (1u << 31) && ((M.regs[D_DSPCNTR(1) / 4] >> 24) & 1u) == pipe)))
            mask |= 1u << pipe;
    return mask;
}
/* Model time passes and the layer's polled service runs (timers, work
 * items, the interrupt handler), as the kernel's idle loop gives it. */
static void display_settle(struct i915_port *p, uint64_t ns)
{
    for (unsigned i = 0; i < 6; i++) {
        M.clock += ns / 6u;
        CHECK(!i915_port_poll(p));
    }
}
/* One present of 8 rows by a GL session; the pipe its scan-line wait named. */
static int display_present(struct i915_port *p, uint32_t pid, uint32_t pitch, uint32_t width, unsigned *pipe)
{
    static uint8_t rows[2048 * 8];
    struct linuxdrm_file *s = NULL;
    CHECK(!linuxdrm_open(i915_port_device(p), pid, 1, &s));
    uint32_t h = bo_create(s, sizeof(rows));
    for (uint32_t i = 0; i < sizeof(rows); i++) rows[i] = (uint8_t)(i * 11u + pid);
    CHECK(h && !bo_pwrite(s, h, 0, rows, sizeof(rows)));
    int e = i915_port_present_blt(s, h, 0, pitch, width, 8, 2);
    if (!e) {
        struct i915_port_stats st;
        i915_port_stats(p, &st);
        *pipe = st.kms_present_pipe;
        CHECK(M.scanline_pipe == st.kms_present_pipe);
    }
    bo_close(s, h);
    CHECK(!linuxdrm_close(s));
    return e;
}

/* ---- round 11 (plan P4.10a, P4.7a; review items 3 and 4): hotplug -------------
 * A panel chip boots without a monitor on the VGA connector: the console is
 * the panel alone, on pipe B, and PRESENT waits on pipe B. The monitor is
 * plugged in: the 945GM finds it by the CRT hotplug interrupt through the
 * polled handler (has_hotplug, i915_pci.c 295; i915_irq.c
 * i9xx_hpd_irq_handler -> display/intel_hotplug.c i915_hotplug_work_func);
 * the 855GM has no CRT hotplug and upstream does not poll its VGA connector
 * (connector->polled reaches the DRM core only for connectors with a
 * hotplug pin, display/intel_hotplug.c 623-632), so it is found by the
 * outputs' forced probe (i915_port_output), whose status change fires
 * upstream's delayed hotplug event (drm_probe_helper.c 556-573).
 * Upstream's fbdev emulation then lights the monitor as a clone on pipe A
 * and PRESENT follows the committed state: its wait names pipe A. On the
 * 945GM the monitor is pulled again right before a DOS hand-over begins: the
 * queued event commits nothing under the firmware, the saved state comes
 * back at the return, and the event is processed afterwards (the console is
 * the panel alone again, PRESENT on pipe B). Its TV connector's forced
 * probe (a load detection: a mode set on the free pipe A, intel_tv.c
 * intel_tv_detect 1699-1736) runs while pipe A is free. */
static void hotplug_run(const struct display_chip *chip)
{
    const uint32_t W = 1024, PITCH = 2048;
    struct i915_port_config cfg = display_config(chip, false, PITCH);
    struct i915_port *p = NULL;
    struct i915_port_stats st;
    struct i915_port_console con;
    unsigned pipe = 9;
    int e = i915_port_create(&IO_DISPLAY, &cfg, &p);
    if (e) fprintf(stderr, "hotplug create %04x: %d %s\n", chip->device, e, M.lastlog);
    CHECK(!e && p && chip->lvds);
    /* No monitor: the panel alone, pipe B (the firmware's own state). */
    CHECK(crtcs_showing() == 2u);
    CHECK(!i915_port_console(p, &con) && con.width == W && (uint8_t *)con.pixels == M.scan);
    CHECK(!display_present(p, 71, PITCH, W, &pipe) && pipe == 1);
    CHECK(!(M.regs[D_ADPA / 4] & (1u << 31)));
    mark("tv probe");
    unsigned tv_probes = 0;
    if (chip->connectors == 3) {
        /* The TV connector's forced probe with pipe A free: the load
         * detection's mode set and its undoing; no TV set loads the DACs. */
        struct linuxdrm_file *f = NULL;
        uint32_t connectors[8];
        CHECK(!file_open(p, 72, &f));
        struct drm_mode_card_res res = { .count_connectors = 8, .connector_id_ptr = (uintptr_t)connectors };
        CHECK(!ioc(f, DRM_IOCTL_MODE_GETRESOURCES, &res) && res.count_connectors == 3);
        unsigned enables0 = DM.pipe_enables;
        for (unsigned i = 0; i < res.count_connectors; i++) {
            struct drm_mode_modeinfo modes[32];
            struct drm_mode_get_connector c;
            struct drm_mode_get_connector peek = { .connector_id = connectors[i], .count_modes = 1, .modes_ptr = (uintptr_t)modes };
            CHECK(!ioc(f, DRM_IOCTL_MODE_GETCONNECTOR, &peek));
            if (peek.connector_type == DRM_MODE_CONNECTOR_VGA || peek.connector_type == DRM_MODE_CONNECTOR_LVDS) continue;
            (void)modes_of(f, connectors[i], true, &c, modes, 32);
            CHECK(c.connection == 2u);                        /* DRM_MODE_DISCONNECTED: sensed, nothing attached */
            tv_probes++;
        }
        CHECK(tv_probes == 1 && DM.pipe_enables > enables0);  /* pipe A ran for the detection */
        CHECK(!linuxdrm_close(f));                            /* lastclose: the console's configuration again */
        CHECK(crtcs_showing() == 2u);
        CHECK(!display_present(p, 74, PITCH, W, &pipe) && pipe == 1);
    }
    mark("plug");
    /* The monitor is plugged in. */
    i915_port_stats(p, &st);
    dm_crt_plug(true);
    CHECK(DM.hotplug_irqs == (chip->device == 0x27a2 ? 1u : 0u));
    display_settle(p, 12ull * 1000000000ull);
    unsigned rescanned = 0;
    if (chip->device != 0x27a2) {
        /* No CRT hotplug on this chip, and upstream polls only connectors
         * with a hotplug pin (display/intel_hotplug.c 623-632): the monitor
         * is found by the next forced probe, Display Properties' rescan
         * (i915_port_output, a client's drmModeGetConnector on Linux). */
        CHECK(crtcs_showing() == 2u);
        for (unsigned i = 0;; i++) {
            struct linuxdrm_kms_output o;
            struct linuxdrm_kms_mode modes[16];
            e = i915_port_output(p, i, &o, modes, 16);
            if (e == -ENOENT) break;
            CHECK(!e);
            rescanned++;
            if (o.connector_type == DRM_MODE_CONNECTOR_VGA) {
                CHECK(o.status == 1u && o.modes >= 3 && modes[0].hdisplay == W && modes[0].vdisplay == 768);
                unsigned big = 0;
                for (unsigned m = 0; m < o.modes && m < 16; m++) if (modes[m].hdisplay == 1280 && modes[m].vdisplay == 1024) big++;
                CHECK(big);                                   /* the monitor's EDID lists it */
            } else {
                CHECK(o.connector_type == DRM_MODE_CONNECTOR_LVDS && o.status == 1u && o.modes >= 1 &&
                      modes[0].hdisplay == W);
            }
        }
        CHECK(rescanned == chip->connectors);
        display_settle(p, 1000000000ull);
    }
    if (crtcs_showing() != 3u)
        fprintf(stderr, "plug %04x: CRTCs %x ADPA %08x hotplug irqs %u stat %08x: %s\n", chip->device, crtcs_showing(),
                M.regs[D_ADPA / 4], DM.hotplug_irqs, DM.hotplug_stat, M.lastlog);
    CHECK(crtcs_showing() == 3u && (M.regs[D_ADPA / 4] & (1u << 31)));
    CHECK(!i915_port_console(p, &con) && con.width == W && (uint8_t *)con.pixels == M.scan && !con.suspended);
    CHECK(!display_present(p, 76, PITCH, W, &pipe) && pipe == 0);   /* the first active CRTC is pipe A now */
    unsigned queued = 0;
    if (chip->device == 0x27a2) {
    mark("unplug + suspend");
        /* Pulled again, and the DOS hand-over begins before anything
         * processed the event. */
        dm_crt_plug(false);
        queued = DM.hotplug_irqs;
        CHECK(queued == 2);
        e = i915_port_display_suspend(p);
        if (e) fprintf(stderr, "hotplug suspend %04x: %d %s\n", chip->device, e, M.lastlog);
        CHECK(!e);
        unsigned enables0 = DM.pipe_enables, reads0 = DM.iir_reads;
        for (unsigned q = 0; q < chip->pipes; q++)
            CHECK(!(M.regs[D_PIPECONF(q) / 4] & D_PIPE_ENABLE) && !(M.regs[D_DSPCNTR(q) / 4] & (1u << 31)));
        display_settle(p, 30ull * 1000000000ull);             /* three poll periods under the firmware */
        CHECK(DM.pipe_enables == enables0 && DM.iir_reads == reads0);
        for (unsigned q = 0; q < chip->pipes; q++)
            CHECK(!(M.regs[D_PIPECONF(q) / 4] & D_PIPE_ENABLE) && !(M.regs[D_DSPCNTR(q) / 4] & (1u << 31)));
    mark("resume");
        dos_session(chip);
        e = i915_port_display_resume(p);
        if (e) fprintf(stderr, "hotplug resume %04x: %d %s\n", chip->device, e, M.lastlog);
        CHECK(!e && !M.error);
    mark("settle after resume");
        /* The event is processed after the return: the panel alone. */
        display_settle(p, 12ull * 1000000000ull);
        if (crtcs_showing() != 2u)
            fprintf(stderr, "unplug %04x: CRTCs %x ADPA %08x: %s\n", chip->device, crtcs_showing(), M.regs[D_ADPA / 4],
                    M.lastlog);
        CHECK(crtcs_showing() == 2u && !(M.regs[D_ADPA / 4] & (1u << 31)));
        CHECK(!display_present(p, 78, PITCH, W, &pipe) && pipe == 1);
    }
    mark("destroy");
    i915_port_stats(p, &st);
    CHECK(!st.fault && !st.quarantined && !M.error);
    e = i915_port_destroy(p);
    if (e) fprintf(stderr, "hotplug destroy %04x: %d %s\n", chip->device, e, M.lastlog);
    CHECK(!e);
    if (model_error_logs) fprintf(stderr, "hotplug %04x: %u upstream error line(s): %s\n", chip->device, model_error_logs, M.lastlog);
    CHECK(!model_error_logs);
    DM.on = false;
    if (!chip->gen3) { CHECK(M.allocs == M.frees + 1); M.frees++; }   /* intel_dvo_init's leak (display_run) */
    if (M.allocs != M.frees) model_dump_live();
    check_handback();
    printf("PASS i915 display hotplug %04x (%s): no monitor at the bind: the console on the panel alone, PRESENT's "
           "scan-line wait on pipe B%s; the monitor plugged in (%s): upstream's fbdev lights it as a clone on pipe A, "
           "the same framebuffer, PRESENT's wait on pipe A%s\n", chip->device, chip->what,
           tv_probes ? "; the TV connector's forced probe (load detection on the free pipe A) answers disconnected and "
                       "the console's configuration returns at the last close" : "",
           chip->device == 0x27a2 ? "the CRT hotplug interrupt through the polled handler"
                                  : "no hotplug pin, never polled by upstream: found by the outputs' forced probe",
           queued ? "; pulled again right before a DOS hand-over: nothing committed or read under the firmware for 30 s, "
                    "the saved state back at the return, then the event processed (the panel alone, PRESENT on pipe B)" : "");
}
static void scenario_display_hotplug(void)
{
    hotplug_run(&display_gen2[2]);          /* 855GM: output polling */
    hotplug_run(&display_gen3[4]);          /* 945GM: the hotplug interrupt, TV */
}

/* ---- round 11 (plan P4.10a; review item 4): the firmware framebuffer rejected --
 * The firmware left 800x600 on a monitor whose EDID prefers 1024x768.
 * intel_fbdev_init_bios takes the firmware framebuffer (the active pipe
 * fits in it) and its depth (display/intel_fbdev.c 486: preferred_bpp), and
 * intelfb_create then releases it because the console's configuration
 * needs more (219-230: "BIOS fb too small ... releasing it") and allocates
 * its own at that depth (intelfb_alloc). PRESENT therefore meets a scanout
 * that is not the firmware's memory from the first frame. */
static void scenario_display_biosfb(void)
{
    const struct display_chip *chip = &display_gen3[3];          /* 945G */
    const uint32_t PITCH = 2048;
    struct i915_port_config cfg = display_config(chip, true, PITCH);
    /* VESA DMT 800x600@60: 40 MHz, 1056 x 628 total; the DAC's PLL at
     * 96 MHz * 100 / 4 / 60 (n 2, m1 17, m2 3, p1 6, p2 10). */
    M.regs[D_HTOTAL(0) / 4] = (800u - 1) | ((1056u - 1) << 16);
    M.regs[D_HBLANK(0) / 4] = (800u - 1) | ((1056u - 1) << 16);
    M.regs[D_HSYNC(0) / 4] = (840u - 1) | ((968u - 1) << 16);
    M.regs[D_VTOTAL(0) / 4] = (600u - 1) | ((628u - 1) << 16);
    M.regs[D_VBLANK(0) / 4] = (600u - 1) | ((628u - 1) << 16);
    M.regs[D_VSYNC(0) / 4] = (601u - 1) | ((605u - 1) << 16);
    M.regs[D_PIPESRC(0) / 4] = ((800u - 1) << 16) | (600u - 1);
    M.regs[D_DSPSIZE(0) / 4] = ((600u - 1) << 16) | (800u - 1);
    M.regs[D_FP0(0) / 4] = M.regs[D_FP1(0) / 4] = (2u << 16) | (17u << 8) | 3u;
    M.regs[D_DPLL(0) / 4] = D_DPLL_VCO | (1u << 28) | (1u << 26) | (32u << 16);
    dm_tick();
    struct i915_port *p = NULL;
    struct i915_port_stats st;
    struct i915_port_console con;
    int e = i915_port_create(&IO_DISPLAY, &cfg, &p);
    if (e) fprintf(stderr, "biosfb create: %d %s\n", e, M.lastlog);
    CHECK(!e && p);
    i915_port_stats(p, &st);
    CHECK(st.display == 1 && st.console_registered == 1 && !st.fault);
    e = i915_port_console(p, &con);
    if (e || con.width != 1024 || con.bpp != 16)
        fprintf(stderr, "biosfb console: %d %ux%u bpp %u pitch %u pixels %p (firmware %p): %s\n", e, con.width, con.height,
                con.bpp, con.pitch, con.pixels, (void *)M.scan, M.lastlog);
    CHECK(!e && con.width == 1024 && con.height == 768 && con.bpp == 16 && con.pitch >= 1024 * 2 && con.pixels &&
          (uint8_t *)con.pixels != M.scan && !con.suspended);
    CHECK(((M.regs[D_PIPESRC(0) / 4] >> 16) & 0xfffu) == 1024u - 1);     /* the monitor's preferred mode is shown */
    /* A present lands in the console's framebuffer, not in the firmware's
     * memory; another pixel size than the console's is refused. */
    struct linuxdrm_file *s = NULL;
    static uint8_t rows16[2048 * 8], rows32[1024 * 4 * 8];
    CHECK(!linuxdrm_open(i915_port_device(p), 85, 1, &s));
    uint32_t h16 = bo_create(s, sizeof(rows16)), h32 = bo_create(s, sizeof(rows32));
    for (uint32_t i = 0; i < sizeof(rows16); i++) rows16[i] = (uint8_t)(i * 9u + 7u);
    CHECK(h16 && h32 && !bo_pwrite(s, h16, 0, rows16, sizeof(rows16)) && !bo_pwrite(s, h32, 0, rows32, sizeof(rows32)));
    CHECK(i915_port_present_blt(s, h32, 0, 1024 * 4, 1024, 8, 4) == -EINVAL);
    uint8_t firmware_row[64];
    memcpy(firmware_row, M.scan, sizeof(firmware_row));
    M.nblits = 0;
    e = i915_port_present_blt(s, h16, 0, PITCH, 1024, 8, 2);
    if (e) fprintf(stderr, "biosfb present: %d %s\n", e, M.lastlog);
    CHECK(!e && M.nblits && M.blits[M.nblits - 1].dpitch == con.pitch && M.blits[M.nblits - 1].width == 1024 * 2u);
    for (uint32_t i = 0; i < 1024 * 2; i += 7) CHECK(((const uint8_t *)con.pixels)[i] == rows16[i]);
    /* A persistent unfenced view is an alias in both directions. The new
     * shmem framebuffer can span noncontiguous physical page runs. */
    uint32_t cpu_pixel = 0x1234abcd;
    memcpy((uint8_t *)con.pixels + 4, &cpu_pixel, sizeof(cpu_pixel));
    CHECK(rd32(M.regs[D_DSPADDR(0) / 4] + 4) == cpu_pixel);
    CHECK(!memcmp(firmware_row, M.scan, sizeof(firmware_row)));
    /* The firmware's size again, in the console's framebuffer. */
    CHECK(!console_mode_test(p, 800, 600, 60));
    CHECK(!i915_port_console(p, &con) && con.width == 800 && con.height == 600 && con.bpp == 16 &&
          (uint8_t *)con.pixels != M.scan);
    CHECK(!i915_port_present_blt(s, h16, 0, PITCH, 800, 8, 2));
    bo_close(s, h16); bo_close(s, h32);
    CHECK(!linuxdrm_close(s));
    i915_port_stats(p, &st);
    CHECK(st.console_registered == 1 && !st.console_regrown && st.mode_sets == 1 && !st.fault && !M.error);
    e = i915_port_destroy(p);
    if (e) fprintf(stderr, "biosfb destroy: %d %s\n", e, M.lastlog);
    CHECK(!e && !model_error_logs);
    DM.on = false;
    check_handback();
    printf("PASS i915 display firmware framebuffer rejected %04x (%s): the firmware's 800x600 framebuffer is too small for "
           "the monitor's preferred 1024x768: released by upstream's fbdev, the console on a framebuffer of its own at the "
           "firmware's depth from the bind; PRESENT lands in it and leaves the firmware's memory alone, another pixel size "
           "refused; 800x600 again in that framebuffer; clean removal\n", chip->device, chip->what);
}

/* ---- round 11 (plan P4.8a; review item 5): partial probe, failed return -------
 * (1) A bind whose GT cannot get its pages fails after the display stages
 * ran: everything is unwound in upstream's order, the firmware's GTT
 * entries and picture are intact, nothing is retained, and the next bind
 * succeeds. (2) A return from the firmware that cannot enable the page
 * table answers -EIO with the display still the firmware's; the owner gives
 * the device up (its lease revoked, i915_port_abandon): quarantined, every
 * page retained, no register or GTT access afterwards, every later entry
 * refused. Last scenario of its process (the device stays quarantined). */
static void scenario_display_fail(void)
{
    const struct display_chip *chips[] = { &display_gen2[2], &display_gen3[2] };   /* 855GM, 915GM */
    const uint32_t W = 1024, PITCH = 2048;
    struct i915_port_stats st;
    struct i915_port_console con;
    struct i915_port *p = NULL;
    for (unsigned k = 0; k < 2; k++) {
        const struct display_chip *chip = chips[k];
        struct i915_port_config cfg = display_config(chip, true, PITCH);
        unsigned plane_pipe = chip->lvds ? 1 : 0;
        /* One page (the GMCH scratch page), then none: the first page the
         * GT asks for after the display stages is refused. */
        M.run_limit = 1;
        int e = i915_port_create(&IO_DISPLAY, &cfg, &p);
        M.run_limit = 0;
        if (e >= 0 || p || M.error || !DM.vga_port_writes)
            fprintf(stderr, "partial probe %04x: %d port %p refusals %u VGA port writes %u %s %s\n", chip->device, e, (void *)p,
                    M.run_refusals, DM.vga_port_writes, M.error ? M.error : "", M.lastlog);
        CHECK(e < 0 && !p && M.run_refusals && !M.error);
        CHECK(DM.vga_port_writes);                            /* intel_modeset_init_nogem ran (intel_vga_disable) */
        CHECK(!M.runs_live && !M.run_pages);
        /* The firmware's display as it was: its pipe and plane on, its
         * picture and its GTT entries (the generic driver goes on). */
        CHECK((M.regs[D_PIPECONF(plane_pipe) / 4] & D_PIPE_ENABLE) && (M.regs[D_DSPCNTR(0) / 4] & (1u << 31)));
        for (uint32_t i = 0; i < PITCH * 768u; i += 4099) CHECK(M.scan[i] == (uint8_t)(i * 7u + (i >> 11)));
        for (unsigned i = 0; i < 0x200; i++) CHECK(M.gtt[i] == SCAN_BUS + i * 4096u + 1u);
        if (!chip->gen3 && M.allocs == M.frees + 1) M.frees++;      /* intel_dvo_init's leak, when the stage ran */
        if (M.allocs != M.frees) { fprintf(stderr, "partial probe %04x: allocs %u frees %u\n", chip->device, M.allocs, M.frees); model_dump_live(); }
        CHECK(M.allocs == M.frees && !DM.ier_nonzero);
        model_error_logs = 0;                                 /* the failed bind's own error lines */
        if (M.warns) fprintf(stderr, "partial probe %04x: upstream WARN in the unwinding: %s\n", chip->device, M.lastlog);
        CHECK(!M.warns);
        /* The next bind (a later mode generation) works on what is there. */
        e = i915_port_create(&IO_DISPLAY, &cfg, &p);
        if (e) fprintf(stderr, "bind after a partial probe %04x: %d %s\n", chip->device, e, M.lastlog);
        CHECK(!e && p);
        i915_port_stats(p, &st);
        CHECK(st.display == 1 && st.engine && st.crtcs == chip->pipes && !st.fault);
        CHECK(!i915_port_console(p, &con) && con.width == W && (uint8_t *)con.pixels == M.scan);
        if (k == 0) {
            /* A hand-over that begins while the engine hangs: upstream's
             * i915_gem_suspend waits its bound and wedges the GT (the
             * request is cancelled), the display goes to the firmware, and
             * the return brings the saved mode and a working engine back. */
            struct linuxdrm_file *g = NULL;
            CHECK(!linuxdrm_open(i915_port_device(p), 83, 1, &g));
            uint32_t tg = bo_create(g, 4096), bt = bo_create(g, 4096);
            M.hang = true;
            CHECK(!exec_blit(g, tg, bt, 6, false));
            mark("suspend with a hung engine");
            e = i915_port_display_suspend(p);
            if (e) fprintf(stderr, "suspend with a hung engine %04x: %d %s\n", chip->device, e, M.lastlog);
            CHECK(!e);
            M.hang = false;
            dos_session(chip);
            mark("resume after a hung engine");
            e = i915_port_display_resume(p);
            if (e) fprintf(stderr, "resume after a hung engine %04x: %d %s\n", chip->device, e, M.lastlog);
            CHECK(!e);
            i915_port_stats(p, &st);
            CHECK(!st.fault && !st.quarantined && st.display_suspends == 1 && st.display_resumes == 1 && !M.warns);
            CHECK(M.regs[D_PIPECONF(plane_pipe) / 4] & D_PIPE_ENABLE);
            CHECK(!exec_blit(g, tg, bt, 0x00c0ffee, false) && !bo_wait(g, tg, 1000000000ll));
            uint32_t got = 0;
            CHECK(!bo_pread(g, tg, 0x100, &got, 4) && got == 0x00c0ffeeu);
            bo_close(g, tg); bo_close(g, bt);
            CHECK(!linuxdrm_close(g));
            /* A removal while the engine is not proven idle is refused
             * whole: the display and the console stay as they are. */
            struct linuxdrm_file *f = NULL;
            CHECK(!linuxdrm_open(i915_port_device(p), 82, 1, &f));
            uint32_t target = bo_create(f, 4096), batch = bo_create(f, 4096);
            M.hang = true;
            CHECK(!exec_blit(f, target, batch, 5, false));
            CHECK(bo_wait(f, target, 5000000) == -ETIME);
            bo_close(f, batch); bo_close(f, target);
            CHECK(!linuxdrm_close(f));
            CHECK(i915_port_destroy(p) == -EBUSY);
            CHECK((M.regs[R_CTL / 4] & 1u) && (M.regs[D_PIPECONF(plane_pipe) / 4] & D_PIPE_ENABLE) &&
                  (M.regs[D_DSPCNTR(0) / 4] & (1u << 31)));
            CHECK(!i915_port_console(p, &con) && con.width == W && !con.suspended);
            M.hang = false;
            CHECK(!i915_port_poll(p));
            e = i915_port_destroy(p);
            if (e) fprintf(stderr, "destroy after a partial probe %04x: %d %s\n", chip->device, e, M.lastlog);
            CHECK(!e && !model_error_logs);
            DM.on = false;
            if (!chip->gen3) { CHECK(M.allocs == M.frees + 1); M.frees++; }
            check_handback();
            printf("PASS i915 display partial probe %04x (%s): a bind refused its pages after the display stages is "
                   "unwound whole (the firmware's pipe, plane, picture and GTT entries intact, nothing retained); the "
                   "next bind works; a DOS hand-over begun with the engine hung (upstream's bounded idle wait, then the GT "
                   "wedged) returns to the saved mode and a working engine; a removal with the engine not proven idle is "
                   "refused whole (pipe, plane and console kept) and succeeds once it retired\n", chip->device, chip->what);
            p = NULL;
        }
    }
    /* (2) on the 915GM, still bound. */
    const struct display_chip *chip = chips[1];
    struct linuxdrm_file *s = NULL;
    unsigned pipe = 9;
    CHECK(!display_present(p, 80, PITCH, W, &pipe));
    CHECK(!linuxdrm_open(i915_port_device(p), 81, 1, &s));
    uint32_t h = bo_create(s, 8192);
    CHECK(h);
    CHECK(!i915_port_display_suspend(p));
    dos_session(chip);
    M.pgtbl_stuck = true;
    CHECK(i915_port_display_resume(p) == -EIO);
    i915_port_stats(p, &st);
    CHECK(st.display_suspended == 1 && st.display_resume_failures == 1 && !st.quarantined);
    /* The owner gives up: the lease is revoked, the device abandoned. The
     * display stays as the firmware set it. */
    M.lost = true;
    unsigned ptes = M.pte_writes, runs = M.runs_live, vga = DM.vga_port_writes;
    uint32_t pipeconf = M.regs[D_PIPECONF(0) / 4], vgacntrl = M.regs[D_VGACNTRL / 4], pgtbl = M.regs[R_PGETBL / 4];
    CHECK(i915_port_destroy(p) == -ENODEV);
    CHECK(!i915_port_abandon(p));
    i915_port_stats(p, &st);
    CHECK(st.quarantined && runs && M.runs_live == runs && M.pte_writes == ptes && DM.vga_port_writes == vga);
    CHECK(M.regs[D_PIPECONF(0) / 4] == pipeconf && M.regs[D_VGACNTRL / 4] == vgacntrl && M.regs[R_PGETBL / 4] == pgtbl);
    CHECK(i915_port_display_resume(p) < 0 && i915_port_display_suspend(p) < 0);
    CHECK(i915_port_console(p, &con) < 0 && console_mode_test(p, 800, 600, 60) < 0 && i915_port_console_blank(p, 0) < 0);
    uint32_t level, max;
    CHECK(i915_port_backlight(p, &level, &max) < 0 && i915_port_backlight_set(p, 1) < 0);
    CHECK(i915_port_present_blt(s, h, 0, PITCH, W, 8, 2) < 0);
    CHECK(ioc(s, DRM_IOCTL_I915_GEM_BUSY, &(struct drm_i915_gem_busy){ .handle = h }) == -EIO);
    CHECK(M.runs_live == runs && M.pte_writes == ptes && M.regs[D_PIPECONF(0) / 4] == pipeconf);
    struct i915_port *again = NULL;
    struct i915_port_config cfg2 = config(chip->device, chip->bridge, chip->gen3);
    CHECK(i915_port_create(&IO, &cfg2, &again) == -EBUSY);
    printf("PASS i915 display containment %04x (%s): a return from the firmware on a page table that will not enable "
           "answers -EIO with the display still the firmware's; the owner revokes the lease and abandons: quarantined, "
           "%u runs retained, no register, VGA port or GTT write afterwards, every later entry refused\n", chip->device,
           chip->what, runs);
}

static void scenario_display_rollback_fail(void)
{
    struct i915_port_config cfg=display_config(&display_gen3[4],true,2048);
    struct i915_port *p=NULL;
    CHECK(!i915_port_create(&IO_DISPLAY,&cfg,&p));
    struct i915_port_console old,after;
    CHECK(!i915_port_console(p,&old));
    M.atomic_alloc_failures=2;
    CHECK(i915_port_console_mode(p,1280,1024,60)==-ENOMEM && !M.atomic_alloc_failures);
    struct i915_port_mode_result result;
    i915_port_console_mode_result(p,&result);
    CHECK(result.error==-ENOMEM && result.rollback_error==-ENOMEM && !result.view_valid && !result.view_changed);
    CHECK(!i915_port_console(p,&after) && after.pixels==old.pixels);
    unsigned runs=M.runs_live;
    CHECK(i915_port_console_retire(p)==-EIO && M.runs_live==runs);
    M.lost=true;
    CHECK(!i915_port_abandon(p) && M.runs_live==runs);
    puts("PASS i915 failed KMS commit and rollback: explicit invalid view/rollback errno, old and candidate retained, retirement refused, containment");
}

static void display_reset_chip(const struct display_chip *chip, bool fail_reset)
{
    bool gen3 = chip->gen3;
    struct i915_port_config cfg = display_config(chip, true, 2048);
    if (fail_reset) cfg.irq = 11;
    struct i915_port *p;
    CHECK(!i915_port_create(&IO_DISPLAY, &cfg, &p));
    struct i915_port_console before, after;
    CHECK(!i915_port_console(p, &before));
    unsigned showing = crtcs_showing();
    CHECK(showing);
    uint32_t pipeconf[2], dpll[2], stride[2];
    for (unsigned pipe = 0; pipe < 2; pipe++) {
        pipeconf[pipe] = M.regs[D_PIPECONF(pipe) / 4];
        dpll[pipe] = M.regs[D_DPLL(pipe) / 4];
        stride[pipe] = M.regs[D_DSPSTRIDE(pipe) / 4];
    }
    struct linuxdrm_file *f;
    CHECK(!file_open(p, 77, &f));
    uint32_t target = bo_create(f, 4096), batch = bo_create(f, 4096);
    M.hang = true;
    CHECK(!exec_blit(f, target, batch, 0x12345678, gen3));
    CHECK(bo_wait(f, target, 5000000) == -ETIME);
    M.reset_clobber = true;
    M.reset_stuck = fail_reset;
    unsigned irq_enables = DM.ier_nonzero;
    int error = i915_port_gpu_error(p);
    struct i915_port_stats st;
    i915_port_stats(p, &st);
    bool recovered = gen3 && !fail_reset;
    if (error != (recovered ? 0 : -EIO)) fprintf(stderr, "reset: %d %s %s\n", error, M.error ? M.error : "", M.lastlog);
    CHECK(error == (recovered ? 0 : -EIO));
    CHECK(!st.quarantined && !st.fault && !st.layer_bugs && !st.layer_hangs);
    CHECK(st.gpu_errors == 1 && st.gpu_resets == 1 && st.gpu_recovered == (recovered ? 1u : 0u));
    CHECK(st.wedged == !recovered && !!M.resets == gen3);
    CHECK(M.gpu_event_count == (recovered ? 3u : 2u));
    CHECK(!strcmp(M.gpu_events[0], "ERROR=1") && !strcmp(M.gpu_events[1], "RESET=1"));
    if (recovered) CHECK(!strcmp(M.gpu_events[2], "ERROR=0"));
    CHECK(!M.reset_with_display_on && crtcs_showing() == showing);
    if (fail_reset) {
        /* intel_gt_reset: do_reset failure jumps over interrupt enable;
         * intel_display_finish_reset has no extra interrupt enable. */
        CHECK(!M.regs[D_IER / 4] && DM.ier_nonzero == irq_enables);
    }
    for (unsigned pipe = 0; pipe < 2; pipe++) {
        CHECK(M.regs[D_PIPECONF(pipe) / 4] == pipeconf[pipe]);
        CHECK(M.regs[D_DPLL(pipe) / 4] == dpll[pipe]);
        CHECK(M.regs[D_DSPSTRIDE(pipe) / 4] == stride[pipe]);
    }
    CHECK(!i915_port_console(p, &after));
    CHECK(after.pixels == before.pixels && after.width == before.width && after.height == before.height &&
          after.pitch == before.pitch && after.bpp == before.bpp && !after.suspended);
    ((uint32_t *)after.pixels)[0] = 0xdeadbeef;
    CHECK(*(uint32_t *)M.scan == 0xdeadbeef);
    if (recovered) {
        CHECK(!exec_blit(f, target, batch, 0xabcdef01, true));
        CHECK(!bo_wait(f, target, 100000000));
    } else {
        unsigned tails = M.tail_writes;
        CHECK(exec_blit(f, target, batch, 0xabcdef01, gen3) == -EIO);
        CHECK(i915_port_gpu_error(p) == -EIO && M.tail_writes == tails);
        /* Software completion of an errored fence is not a hardware idle
         * proof. Keep the port until the modeled writer really retires. */
        CHECK(i915_port_destroy(p) == -EBUSY);
        M.hang = false;
        M.reset_stuck = false;
    }
    bo_close(f, batch); bo_close(f, target);
    CHECK(!linuxdrm_close(f));
    CHECK(!i915_port_poll(p));
    if (fail_reset) {
        unsigned runs=M.runs_live;
        CHECK(i915_port_destroy(p)==-EBUSY && M.runs_live==runs);
        CHECK(!i915_port_console(p, &after));
        ((uint32_t *)after.pixels)[1] = 0xff123456;
        CHECK(((uint32_t *)M.scan)[1] == 0xff123456);
        puts("PASS i915 failed reset: rendering wedged, native events and same CPU console; disabled display interrupts retain module and backing after engine retirement");
        return;
    }
    if (!gen3) {
        /* Firmware/DOS is not a D3-cold power cycle: even if upstream's
         * resume sanitizes its wedge bit, new client submissions fail. */
        CHECK(!i915_port_display_suspend(p));
        CHECK(!i915_port_display_resume(p));
        CHECK(!file_open(p, 78, &f));
        target = bo_create(f, 4096); batch = bo_create(f, 4096);
        CHECK(exec_blit(f, target, batch, 0xabcdef01, false) == -EIO);
        i915_port_stats(p, &st);
        CHECK(st.render_wedged);
        bo_close(f, target); bo_close(f, batch); CHECK(!linuxdrm_close(f));
    }
    CHECK(!i915_port_destroy(p));
    /* Existing pinned intel_dvo_init no-transmitter leak, also accounted
     * for by display_run: the connector's unregistered atomic state. */
    unsigned known_dvo_leak = gen3 ? 0u : 1u;
    if (M.error || M.allocs != M.frees + known_dvo_leak || M.runs_live) {
        fprintf(stderr, "reset cleanup: %s allocs=%u frees=%u runs=%u\n", M.error ? M.error : "-", M.allocs, M.frees, M.runs_live);
        model_dump_live();
    }
    CHECK(!M.error && M.allocs == M.frees + known_dvo_leak && !M.runs_live);
    printf("PASS i915 display %s: upstream error/reset bracket, same console/mode, native events, %s\n",
           chip->what, recovered ? "reset then rendering again" : "submissions wedged, CPU console retained");
}
static void scenario_display_reset(bool gen3)
{
    const struct display_chip *chips = gen3 ? display_gen3 : display_gen2;
    unsigned n = gen3 ? sizeof(display_gen3) / sizeof(*display_gen3) : sizeof(display_gen2) / sizeof(*display_gen2);
    for (unsigned i = 0; i < n; i++) display_reset_chip(&chips[i], false);
}

static void display_cursor_chip(const struct display_chip *chip)
{
    struct i915_port_config cfg = display_config(chip, true, 2048);
    struct i915_port *p;
    CHECK(!i915_port_create(&IO_DISPLAY, &cfg, &p));
    struct linuxdrm_file *f, *render;
    CHECK(!linuxdrm_open(i915_port_device(p), 80, 0, &f));
    CHECK(!linuxdrm_open(i915_port_device(p), 81, 1, &render));
    uint32_t ids[2];
    struct drm_mode_card_res res = {.crtc_id_ptr = (uintptr_t)ids, .count_crtcs = 2};
    CHECK(!ioc(f, DRM_IOCTL_MODE_GETRESOURCES, &res));
    bool physical = chip->device != 0x2562 && chip->device != 0x2572;
    uint32_t h = bo_create(f, 64 * 64 * 4);
    uint32_t pixels[64 * 64], readback[64 * 64];
    for (unsigned i = 0; i < 64 * 64; i++) pixels[i] = 0xff000000u | (i * 331u);
    CHECK(!bo_pwrite(f, h, 0, pixels, sizeof(pixels)));
    for (unsigned pipe = 0; pipe < res.count_crtcs; pipe++) {
        struct drm_mode_crtc crtc = {.crtc_id = ids[pipe]};
        CHECK(!ioc(f, DRM_IOCTL_MODE_GETCRTC, &crtc));
        if (!crtc.mode_valid) continue;
        struct drm_mode_cursor cursor = {.flags = DRM_MODE_CURSOR_BO | DRM_MODE_CURSOR_MOVE,
            .crtc_id = ids[pipe], .x = 17, .y = 23, .width = 64, .height = 64, .handle = h};
        CHECK(ioc(render, DRM_IOCTL_MODE_CURSOR, &cursor) == -EACCES);
        if (physical && pipe == 0) {
            M.run_fail = true;
            CHECK(ioc(f, DRM_IOCTL_MODE_CURSOR, &cursor) == -ENOMEM);
            M.run_fail = false;
        }
        int err = ioc(f, DRM_IOCTL_MODE_CURSOR, &cursor);
        if (err) fprintf(stderr, "cursor %04x pipe %u: %d %s %s\n", chip->device, pipe, err,
                         M.error ? M.error : "", M.lastlog);
        CHECK(!err);
        unsigned reg = 0x70080u + (pipe ? 0x40u : 0u);
        uint32_t ctl = M.regs[reg / 4], base = M.regs[(reg + 4) / 4];
        CHECK(!physical || !(base & (sizeof(pixels) - 1)));
        CHECK(physical ? (ctl & 0x27u) == 0x27u : !!(ctl & (1u << 31)));
        CHECK(M.regs[(reg + 8) / 4] == ((23u << 16) | 17u));
        uint8_t *image = physical ? bus_ptr(base, sizeof(pixels)) : gpu_ptr(base, sizeof(pixels));
        CHECK(image && !memcmp(image, pixels, sizeof(pixels)));
        if (physical && pipe == 0) {
            uint32_t replacement = bo_create(f, sizeof(pixels));
            struct drm_mode_cursor failed = cursor;
            failed.handle = replacement;
            /* Allocate the coherent four-page image and one cache page,
             * then refuse the next cache page during the upstream copy. */
            M.run_limit = M.run_pages + 5;
            CHECK(ioc(f, DRM_IOCTL_MODE_CURSOR, &failed) == -ENOMEM);
            M.run_limit = 0;
            CHECK(M.regs[reg / 4] == ctl && M.regs[(reg + 4) / 4] == base);
            CHECK(!bo_pwrite(f, replacement, 0, pixels, sizeof(pixels)));
            bo_close(f, replacement);
        }
        cursor.flags = DRM_MODE_CURSOR_MOVE; cursor.x = -7; cursor.y = -9;
        CHECK(!ioc(f, DRM_IOCTL_MODE_CURSOR, &cursor));
        CHECK(M.regs[(reg + 8) / 4] == ((1u << 31) | (9u << 16) | (1u << 15) | 7u));
        CHECK(M.regs[(reg + 4) / 4] == base);
        pixels[0] ^= 0x1234;
        CHECK(!bo_pwrite(f, h, 0, pixels, sizeof(pixels)));
        CHECK(!bo_pread(f, h, 0, readback, sizeof(readback)) && !memcmp(pixels, readback, sizeof(pixels)));
        CHECK(!memcmp(image, pixels, sizeof(pixels)));
        cursor.flags = DRM_MODE_CURSOR_BO; cursor.handle = 0;
        CHECK(!ioc(f, DRM_IOCTL_MODE_CURSOR, &cursor));
        CHECK(physical ? !(M.regs[reg / 4] & 0x27u) : !(M.regs[reg / 4] & (1u << 31)));
    }
    bo_close(f, h);
    CHECK(!linuxdrm_close(render) && !linuxdrm_close(f));
    CHECK(!i915_port_destroy(p));
    unsigned known_dvo_leak = chip->gen3 ? 0u : 1u;
    CHECK(!M.error && M.allocs == M.frees + known_dvo_leak && !M.runs_live);
    printf("PASS cursor %s: upstream %s object, image/move/disable, permissions, write/read and cleanup\n",
           chip->what, physical ? "shmem-to-physical" : "GGTT");
}

static void scenario_display_cursor(bool gen3)
{
    const struct display_chip *chips = gen3 ? display_gen3 : display_gen2;
    unsigned n = gen3 ? sizeof(display_gen3) / sizeof(*display_gen3) : sizeof(display_gen2) / sizeof(*display_gen2);
    for (unsigned i = 0; i < n; i++) display_cursor_chip(&chips[i]);
}

struct native_alias {
    struct linuxdrm_mapping *mapping;
    const void *space;
    void *address;
    unsigned pages, revokes;
};
static struct native_alias native_aliases[8];
static int native_map_error, native_release_error;
static int native_file_map(void *ctx, struct linuxdrm_mapping *mapping, const void *space,
                            linuxdrm_u64 offset, uint32_t pages, int writable, unsigned long *address)
{
    (void)ctx; (void)offset;
    CHECK(writable);
    if (native_map_error) return native_map_error;
    for (unsigned i = 0; i < 8; i++) if (!native_aliases[i].mapping) {
        struct native_alias *v = &native_aliases[i];
        v->address = mmap(NULL, (size_t)pages * 4096u, MODEL_PROT_NONE,
                           MODEL_MAP_PRIVATE | MODEL_MAP_ANONYMOUS, -1, 0);
        CHECK(v->address != (void *)(intptr_t)-1);
        v->mapping = mapping; v->space = space; v->pages = pages;
        *address = (unsigned long)v->address;
        return 0;
    }
    return -ENOMEM;
}
static void native_file_revoke(void *ctx, struct linuxdrm_mapping *mapping, uint32_t first, uint32_t pages)
{
    (void)ctx;
    for (unsigned i = 0; i < 8; i++) if (native_aliases[i].mapping == mapping) {
        struct native_alias *v = &native_aliases[i];
        CHECK(first < v->pages && pages <= v->pages - first);
        CHECK(!mprotect((char *)v->address + (size_t)first * 4096u, (size_t)pages * 4096u, MODEL_PROT_NONE));
        v->revokes++;
        return;
    }
    CHECK(false);
}
static int native_file_release(void *ctx, struct linuxdrm_mapping *mapping)
{
    (void)ctx;
    if (native_release_error) return native_release_error;
    for (unsigned i = 0; i < 8; i++) if (native_aliases[i].mapping == mapping) {
        struct native_alias *v = &native_aliases[i];
        CHECK(!munmap(v->address, (size_t)v->pages * 4096u));
        memset(v, 0, sizeof(*v));
        return 0;
    }
    return -EINVAL;
}
static const struct linuxdrm_file_mapper NATIVE_MAPPER = {
    .map = native_file_map, .revoke = native_file_revoke, .release = native_file_release
};
static struct native_alias *native_alias_at(unsigned long address)
{
    for (unsigned i = 0; i < 8; i++)
        if (native_aliases[i].mapping && (unsigned long)native_aliases[i].address == address) return &native_aliases[i];
    CHECK(false); return NULL;
}
/* fx-h6vma: the Linux-side helper (i915_port_linux.c) runs the layer's
 * invalidate_mapping_pages on the shmem file behind a live alias, as one
 * layer operation. Only test_i915_port.py links it; the harnesses that
 * include this file (i915_native_vm_test.c, i915_native_bufmgr_test.c,
 * i915_owner_test.c) never run native-mmap, so the reference is weak and
 * native-mmap fails if the helper is missing. */
int i915t_shmem_invalidate_op(void *arg) __attribute__((weak));
static void shmem_invalidate(struct i915t_shmem_invalidate *t)
{
    CHECK(i915t_shmem_invalidate_op != NULL);
    int e = linuxdrm_call(i915t_shmem_invalidate_op, t);
    if (e) fprintf(stderr, "i915t_shmem_invalidate_op: %d at i915_port_linux.c:%d\n", e, t->line);
    CHECK(!e && !t->line);
}
static int native_fault_alias(struct native_alias *v, int expected_caching)
{
    for (unsigned i = 0; i < v->pages; i++) {
        struct linuxdrm_map_page pg;
        int e = linuxdrm_map_pages(v->mapping, i, 1, &pg);
        if (e) return e;
        CHECK(pg.valid && pg.ram && pg.caching == expected_caching && pg.frame >= WINDOW_BUS);
        void *address = (char *)v->address + (size_t)i * 4096u;
        CHECK(mmap(address, 4096, MODEL_PROT_READ | MODEL_PROT_WRITE, MODEL_MAP_SHARED | MODEL_MAP_FIXED,
                    model_ram_fd, (off_t)(pg.frame - WINDOW_BUS)) == address);
    }
    return 0;
}
static void scenario_native_mmap(void)
{
    model_reset(0x2582, 0x2580, true);
    struct i915_port_config cfg = config(0x2582, 0x2580, true);
    struct i915_port *p;
    CHECK(!i915_port_create(&IO, &cfg, &p));
    struct linuxdrm_device *dev = i915_port_device(p);
    struct linuxdrm_file *f;
    CHECK(!linuxdrm_open(dev, 84, 0, &f));
    uint32_t h = bo_create(f, 3 * 4096);
    struct drm_i915_gem_mmap mm = {.handle = h, .offset = 4096, .size = 2 * 4096};
    CHECK(ioc(f, DRM_IOCTL_I915_GEM_MMAP, &mm) == -ENODEV && !mm.addr_ptr);
    CHECK(linuxdrm_ioctl_mapped(f, DRM_IOCTL_I915_GEM_MMAP, &mm, sizeof(mm),
          (uintptr_t)&mm, &USER, NULL) == -EINVAL);
    struct drm_i915_gem_mmap invalid = {.handle = h, .offset = 1, .size = 4096};
    CHECK(linuxdrm_ioctl_mapped(f, DRM_IOCTL_I915_GEM_MMAP, &invalid, sizeof(invalid),
          (uintptr_t)&invalid, &USER, &NATIVE_MAPPER) == -EINVAL && !invalid.addr_ptr);
    invalid = (struct drm_i915_gem_mmap){.handle = h, .size = 0};
    CHECK(linuxdrm_ioctl_mapped(f, DRM_IOCTL_I915_GEM_MMAP, &invalid, sizeof(invalid),
          (uintptr_t)&invalid, &USER, &NATIVE_MAPPER) == -EINVAL && !invalid.addr_ptr);
    native_map_error = -ENOMEM;
    CHECK(linuxdrm_ioctl_mapped(f, DRM_IOCTL_I915_GEM_MMAP, &mm, sizeof(mm),
          (uintptr_t)&mm, &USER, &NATIVE_MAPPER) == -ENOMEM && !mm.addr_ptr);
    native_map_error = 0;
    CHECK(!linuxdrm_ioctl_mapped(f, DRM_IOCTL_I915_GEM_MMAP, &mm, sizeof(mm),
          (uintptr_t)&mm, &USER, &NATIVE_MAPPER));
    struct native_alias *a = native_alias_at((unsigned long)mm.addr_ptr);
    CHECK(!native_fault_alias(a, LINUXDRM_CACHING_CACHED));
    unsigned char *pixels = a->address;
    for (unsigned i = 0; i < 8192; i++) CHECK(!pixels[i]);
    pixels[0] = 0x83; pixels[8191] = 0x19;
    unsigned char value = 0;
    CHECK(!bo_pread(f, h, 4096, &value, 1) && value == 0x83);
    CHECK(!bo_pread(f, h, 3 * 4096 - 1, &value, 1) && value == 0x19);
    value = 0x62; CHECK(!bo_pwrite(f, h, 4096 + 17, &value, 1) && pixels[17] == value);
    struct drm_i915_gem_mmap other = {.handle = h, .offset = 4096, .size = 4096};
    CHECK(!linuxdrm_ioctl_mapped(f, DRM_IOCTL_I915_GEM_MMAP, &other, sizeof(other),
          (uintptr_t)&other, &USER, &NATIVE_MAPPER));
    struct native_alias *b = native_alias_at((unsigned long)other.addr_ptr);
    CHECK(a != b && a->address != b->address && !native_fault_alias(b, LINUXDRM_CACHING_CACHED));
    CHECK(*(unsigned char *)b->address == 0x83);
    CHECK(!linuxdrm_device_hold(dev) && a->revokes && b->revokes);
    CHECK(native_fault_alias(a, LINUXDRM_CACHING_CACHED) == -EBUSY);
    CHECK(linuxdrm_ioctl_mapped(f, DRM_IOCTL_I915_GEM_MMAP, &mm, sizeof(mm),
          (uintptr_t)&mm, &USER, &NATIVE_MAPPER) == -EBUSY);
    CHECK(linuxdrm_unmap_address(f, (unsigned long)a->address, 8192) == -EBUSY);
    CHECK(!linuxdrm_device_release(dev) && !native_fault_alias(a, LINUXDRM_CACHING_CACHED));
    CHECK(pixels[17] == 0x62);
    native_release_error = -EBUSY;
    CHECK(linuxdrm_unmap_address(f, (unsigned long)other.addr_ptr, 4096) == -EBUSY);
    CHECK(linuxdrm_close(f) == -EBUSY);
    native_release_error = 0;
    CHECK(!linuxdrm_unmap_address(f, (unsigned long)other.addr_ptr, 4096));
    /* fx-h6vma: a second alias, of page 1 alone, outlives the alias of
     * pages 1-2 below. */
    struct drm_i915_gem_mmap page1 = {.handle = h, .offset = 4096, .size = 4096};
    CHECK(!linuxdrm_ioctl_mapped(f, DRM_IOCTL_I915_GEM_MMAP, &page1, sizeof(page1),
          (uintptr_t)&page1, &USER, &NATIVE_MAPPER));
    struct native_alias *c = native_alias_at((unsigned long)page1.addr_ptr);
    CHECK(c != a && c->space == a->space && c->pages == 1 && !native_fault_alias(c, LINUXDRM_CACHING_CACHED));
    bo_close(f, h); /* the real shmem file reference belongs to the VMA */
    CHECK(!native_fault_alias(a, LINUXDRM_CACHING_CACHED) && pixels[0] == 0x83 && pixels[8191] == 0x19);
    /* fx-h6vma (fx-h6land review r1, finding Low 1): mm/truncate.c
     * invalidate_mapping_pages (v6.1.100 563-568 via mapping_evict_folio
     * 269-282) drops only clean, unused, unmapped pages. Pages 1-2 are now
     * cached, unpinned by the closed object and, once cleaned, clean; the
     * alias of pages 1-2 (with the page-1 alias) still maps both, every
     * PTE faulted in, so Linux's refcount test (273-276) keeps both and so
     * must the layer's map.c ldrm_file_range_mapped. */
    struct i915t_shmem_invalidate inv = {.space = a->space, .first = 1, .last = 2};
    shmem_invalidate(&inv);
    CHECK(inv.evicted == 0);
    CHECK(inv.kept == 3u && inv.same == 3u && inv.mapped == 3u);
    CHECK(pixels[0] == 0x83 && pixels[8191] == 0x19 && *(unsigned char *)c->address == 0x83);
    CHECK(!linuxdrm_unmap_address(f, (unsigned long)mm.addr_ptr, 8192));
    CHECK(linuxdrm_unmap_address(f, (unsigned long)mm.addr_ptr, 8192) == -EINVAL);
    /* Only the page-1 alias is left: clean pages 1 and 2 over [1,2] give 1,
     * page 2 (cached, no VMA) leaves and page 1 (mapped) stays. */
    inv = (struct i915t_shmem_invalidate){.space = c->space, .first = 1, .last = 2};
    shmem_invalidate(&inv);
    CHECK(inv.evicted == 1);
    CHECK(inv.kept == 1u && inv.same == 1u && inv.mapped == 1u);
    CHECK(*(unsigned char *)c->address == 0x83 && ((unsigned char *)c->address)[17] == 0x62);
    CHECK(!linuxdrm_unmap_address(f, (unsigned long)page1.addr_ptr, 4096));   /* the shmem file's last reference */
    h = bo_create(f, 4096);
    other = (struct drm_i915_gem_mmap){.handle = h, .size = 4096};
    CHECK(!linuxdrm_ioctl_mapped(f, DRM_IOCTL_I915_GEM_MMAP, &other, sizeof(other),
          (uintptr_t)&other, &USER, &NATIVE_MAPPER));
    b = native_alias_at((unsigned long)other.addr_ptr);
    CHECK(!native_fault_alias(b, LINUXDRM_CACHING_CACHED));
    *(unsigned char *)b->address = 0x41;
    mm = (struct drm_i915_gem_mmap){.handle = h, .size = 4096, .flags = I915_MMAP_WC};
    CHECK(!linuxdrm_ioctl_mapped(f, DRM_IOCTL_I915_GEM_MMAP, &mm, sizeof(mm),
          (uintptr_t)&mm, &USER, &NATIVE_MAPPER));
    a = native_alias_at((unsigned long)mm.addr_ptr);
    CHECK(!native_fault_alias(a, LINUXDRM_CACHING_WC) && b->revokes);
    CHECK(!native_fault_alias(b, LINUXDRM_CACHING_WC) && *(unsigned char *)b->address == 0x41);
    *(unsigned char *)a->address = 0x31;
    CHECK(!bo_pread(f, h, 0, &value, 1) && value == 0x31 && *(unsigned char *)b->address == 0x31);
    CHECK(!linuxdrm_unmap_address(f, (unsigned long)mm.addr_ptr, 4096));
    CHECK(!linuxdrm_unmap_address(f, (unsigned long)other.addr_ptr, 4096));
    M.no_pat = true;
    mm.addr_ptr = 0;
    CHECK(linuxdrm_ioctl_mapped(f, DRM_IOCTL_I915_GEM_MMAP, &mm, sizeof(mm),
          (uintptr_t)&mm, &USER, &NATIVE_MAPPER) == -ENODEV && !mm.addr_ptr);
    M.no_pat = false;
    bo_close(f, h);
    /* A CPU-file map alone does not pin the i915 object's pages. Original
     * MADVISE therefore truncates it immediately: every installed alias
     * must be revoked before its old cached page can be recycled. */
    h = bo_create(f, 4096);
    mm = (struct drm_i915_gem_mmap){.handle = h, .size = 4096};
    CHECK(!linuxdrm_ioctl_mapped(f, DRM_IOCTL_I915_GEM_MMAP, &mm, sizeof(mm),
          (uintptr_t)&mm, &USER, &NATIVE_MAPPER));
    a = native_alias_at((unsigned long)mm.addr_ptr);
    CHECK(!native_fault_alias(a, LINUXDRM_CACHING_CACHED));
    *(unsigned char *)a->address = 0x79;
    struct drm_i915_gem_madvise advice = {.handle = h, .madv = I915_MADV_DONTNEED};
    CHECK(!ioc(f, DRM_IOCTL_I915_GEM_MADVISE, &advice) && !advice.retained && a->revokes);
    CHECK(!native_fault_alias(a, LINUXDRM_CACHING_CACHED) && !*(unsigned char *)a->address);
    CHECK(!linuxdrm_unmap_address(f, (unsigned long)mm.addr_ptr, 4096));
    bo_close(f, h);
    CHECK(!linuxdrm_close(f) && !i915_port_destroy(p));
    CHECK(!M.error && !M.run_pages && !M.runs_live && M.allocs == M.frees);
    puts("PASS original GEM_MMAP: real shmem VMA, subrange and distinct shared aliases, bidirectional bytes, callback/argument failure, WB/WC/no-PAT, hold/revoke/refault, MADVISE truncation, refused release retry, handle-close lifetime, invalidate_mapping_pages keeping mapped clean pages and dropping the unmapped one, and balanced cleanup");
}

static void scenario_shmem_failure(void)
{
    model_reset(0x2582, 0x2580, true);
    M.ifpaddr = IFP_BUS | 1u;
    struct i915_port_config cfg = config(0x2582, 0x2580, true);
    struct i915_port *p;
    CHECK(!i915_port_create(&IO, &cfg, &p));
    struct linuxdrm_file *f;
    CHECK(!file_open(p, 99, &f));
    uint32_t target = bo_create(f, 4 * 4096), batch = bo_create(f, 4096);
    uint32_t words[8];
    unsigned n = batch_words(words, 0x12345678);
    CHECK(!bo_pwrite(f, batch, 0, words, n * 4));
    M.run_limit = M.run_pages + 2;  /* fail with a partially pinned SG segment */
    CHECK(exec_blit(f, target, batch, 0x12345678, true) == -ENOMEM);
    M.run_limit = 0;
    bo_close(f, target); bo_close(f, batch);
    CHECK(!linuxdrm_close(f));
    CHECK(!i915_port_destroy(p));
    if (M.run_pages || M.allocs != M.frees) model_dump_live();
    CHECK(!M.error && !M.run_pages && !M.runs_live && M.allocs == M.frees);
    puts("PASS upstream shmem: partial SG population ENOMEM releases every pin/cache page at close");
}

static void display_overlay_chip(const struct display_chip *chip)
{
    bool gen3=chip->gen3;
    struct i915_port_config cfg = display_config(chip, true, 2048);
    struct i915_port *p;
    CHECK(!i915_port_create(&IO_DISPLAY, &cfg, &p));
    struct linuxdrm_file *f, *render;
    CHECK(!linuxdrm_open(i915_port_device(p), 80, 0, &f));
    CHECK(!linuxdrm_open(i915_port_device(p), 81, 1, &render));
    struct drm_intel_overlay_attrs attrs = {0};
    CHECK(ioc(render, DRM_IOCTL_I915_OVERLAY_ATTRS, &attrs) == -EACCES);
    CHECK(!ioc(f, DRM_IOCTL_I915_OVERLAY_ATTRS, &attrs));
    CHECK(attrs.brightness == -19 && attrs.contrast == 75 && attrs.saturation == 146 && attrs.color_key == 0x0101fe);
    attrs.flags = I915_OVERLAY_UPDATE_ATTRS;
    attrs.brightness = -128; attrs.contrast = 255; attrs.saturation = 1023; attrs.color_key = 0x123456;
    CHECK(!ioc(f, DRM_IOCTL_I915_OVERLAY_ATTRS, &attrs));
    attrs.brightness = 128;
    CHECK(ioc(f, DRM_IOCTL_I915_OVERLAY_ATTRS, &attrs) == -EINVAL);
    attrs = (struct drm_intel_overlay_attrs){0};
    CHECK(!ioc(f, DRM_IOCTL_I915_OVERLAY_ATTRS, &attrs) && attrs.brightness == -128);
    uint32_t crtcs[4] = {0};
    struct drm_mode_card_res res = {.crtc_id_ptr = (uint64_t)(uintptr_t)crtcs, .count_crtcs = 4};
    CHECK(!ioc(f, DRM_IOCTL_MODE_GETRESOURCES, &res));
    uint32_t handle = bo_create(f, 32768);
    struct drm_intel_overlay_put_image image = {
        .flags = I915_OVERLAY_ENABLE | I915_OVERLAY_YUV_PACKED | I915_OVERLAY_YUV422,
        .bo_handle = handle, .stride_Y = 256, .src_width = 64, .src_height = 64,
        .src_scan_width = 64, .src_scan_height = 64,
        .crtc_id = crtcs[0], .dst_x = 20, .dst_y = 30, .dst_width = 128, .dst_height = 128,
    };
    CHECK(!ioc(f, DRM_IOCTL_I915_OVERLAY_PUT_IMAGE, &image));
    CHECK(!i915_port_poll(p) && !M.error);
    CHECK(M.overlay_on == 1 && M.overlay_updates == 1 && M.overlay_waits == 1);
    CHECK(M.overlay_registers[11] == (30u << 16 | 20u)); /* DWINPOS, original register BO */
    CHECK(M.overlay_registers[12] == (128u << 16 | 128u));
    CHECK(M.overlay_registers[6] == 256 && (M.overlay_registers[26] & 1u));
    if (chip->device==0x3577) CHECK(M.bridge_clock_gate == 4);
    /* A second frame uses the existing overlay; malformed geometry is
     * rejected by upstream before a new command can be emitted. */
    image.dst_x = 40;
    CHECK(!ioc(f, DRM_IOCTL_I915_OVERLAY_PUT_IMAGE, &image));
    CHECK(!i915_port_poll(p));
    unsigned updates = M.overlay_updates;
    image.src_width = 1;
    CHECK(ioc(f, DRM_IOCTL_I915_OVERLAY_PUT_IMAGE, &image) == -EINVAL);
    CHECK(M.overlay_updates == updates);
    image.src_width = 64;
    image.offset_Y = 0xffffc000u; /* the 32-bit offset + 64 * 256 wraps to 0 */
    CHECK(ioc(f, DRM_IOCTL_I915_OVERLAY_PUT_IMAGE, &image) == -EINVAL);
    CHECK(M.overlay_updates == updates);
    image.flags = I915_OVERLAY_ENABLE | I915_OVERLAY_YUV_PLANAR | I915_OVERLAY_YUV420;
    image.offset_Y = 0; image.stride_UV = 256;
    image.offset_U = 0xffffe000u; image.offset_V = 16384;
    CHECK(ioc(f, DRM_IOCTL_I915_OVERLAY_PUT_IMAGE, &image) == -EINVAL);
    image.offset_U = 16384; image.offset_V = 0xffffe000u;
    CHECK(ioc(f, DRM_IOCTL_I915_OVERLAY_PUT_IMAGE, &image) == -EINVAL);
    CHECK(M.overlay_updates == updates);
    /* A complete planar frame, including both chroma planes, ends
     * exactly at the BO boundary. Preserve the upstream format path. */
    image.offset_V = 24576;
    CHECK(!ioc(f, DRM_IOCTL_I915_OVERLAY_PUT_IMAGE, &image));
    CHECK(!i915_port_poll(p) && M.overlay_updates==updates+1);
    CHECK((M.overlay_registers[26] & (15u<<10))==(12u<<10));
    image.flags = 0;
    CHECK(!ioc(f, DRM_IOCTL_I915_OVERLAY_PUT_IMAGE, &image));
    CHECK(M.overlay_off == 1 && !(M.overlay_registers[26] & 1u));
    if (!gen3) CHECK(!M.bridge_clock_gate);
    bo_close(f, handle);
    CHECK(!linuxdrm_close(render) && !linuxdrm_close(f));
    CHECK(!i915_port_destroy(p));
    CHECK(!M.error && !M.runs_live && M.allocs == M.frees + (gen3 ? 0u : 1u));
    printf("PASS i915 %s: complete upstream overlay setup, primary/master permission, attributes, flips, scale/position register BO, refusal and off/cleanup\n", chip->what);
}
static void scenario_display_overlay(bool gen3)
{
    const struct display_chip *chips=gen3 ? display_gen3 : display_gen2;
    unsigned n=gen3 ? sizeof(display_gen3)/sizeof(*display_gen3) : sizeof(display_gen2)/sizeof(*display_gen2);
    for (unsigned i=0;i<n;i++) display_overlay_chip(&chips[i]);
}

static int model_irq_attach(void *ctx, uint32_t irq)
{
    (void)ctx;
    CHECK(irq == 11 && !M.irq_attached);
    M.irq_attached = true; M.irq_attaches++;
    return 0;
}
static int model_irq_detach(void *ctx, uint32_t irq)
{
    (void)ctx;
    CHECK(irq == 11 && M.irq_attached && !M.regs[0x20a0u / 4]);
    M.irq_attached = false; M.irq_detaches++;
    return 0;
}
static void scenario_display_irq(bool routed)
{
    struct i915_port_config cfg = display_config(&display_gen3[0], true, 2048);
    cfg.irq = 11;
    struct i915_port *p;
    CHECK(!i915_port_create(&IO_DISPLAY, &cfg, &p));
    struct i915_port_stats st;
    i915_port_stats(p, &st);
    CHECK(st.irq_mode == (routed ? LINUXDRM_IRQ_INTERRUPT : LINUXDRM_IRQ_POLLED));
    CHECK(!!M.regs[0x20a0u / 4] == routed);
    struct linuxdrm_file *f;
    CHECK(!file_open(p, 91, &f));
    uint32_t target = bo_create(f, 4096), batch = bo_create(f, 4096);
    CHECK(!exec_blit(f, target, batch, 0x11223344, true));
    CHECK(!bo_wait(f, target, 100000000));
    CHECK(!M.error && (routed ? M.irq_delivered > 0 : !M.irq_delivered));
    bo_close(f, target); bo_close(f, batch); CHECK(!linuxdrm_close(f));
    CHECK(!i915_port_display_suspend(p));
    CHECK(!M.regs[0x20a0u / 4]);
    CHECK(!i915_port_display_resume(p));
    CHECK(!!M.regs[0x20a0u / 4] == routed);
    CHECK(!i915_port_destroy(p));
    CHECK(!M.irq_attached && M.irq_attaches == M.irq_detaches && M.irq_attaches == (routed ? 1u : 0u));
    CHECK(!M.error && M.allocs == M.frees && !M.runs_live);
    printf("PASS i915 display IRQ: PCI line 11, %s, submissions, suspend/resume and detach\n",
           routed ? "proven attachment enables upstream IER and dispatches interrupts" : "missing route keeps IER clear and polls upstream");
}

/* fx-intelops round 2: the ioctl table's entries that answered -EINVAL ("no
 * function" in drm_ioctl) have upstream's handlers (i915_driver.c 1883-1891):
 * REG_READ (i915_ioctl.c), the PERF ioctls (i915_perf.c) and QUERY
 * (i915_query.c with gt/intel_sseu.c), each DRM_RENDER_ALLOW. Their
 * gen2/gen3 answers, on a primary and a render file: */
static void ioctl_table_file(struct linuxdrm_file *c, const char *what)
{
    /* REG_READ: the whitelist (i915_ioctl.c 29-37) starts at graphics
     * version 4: RING_TIMESTAMP(RENDER_RING_BASE) 0x2358 is -EINVAL. */
    struct drm_i915_reg_read rr = { .offset = 0x2358 };
    CHECK(ioc(c, DRM_IOCTL_I915_REG_READ, &rr) == -EINVAL && rr.val == 0);
    rr.offset = 0x2358 | I915_REG_READ_8B_WA;
    CHECK(ioc(c, DRM_IOCTL_I915_REG_READ, &rr) == -EINVAL && rr.val == 0);
    /* PERF: i915_perf_init sets no OA operation below Haswell, perf->i915
     * stays NULL and every PERF ioctl is -ENOTSUPP (include/linux/errno.h
     * 524), not drm_ioctl's -EINVAL; the revision is i915_perf.c's own. */
    struct drm_i915_perf_open_param po = { .flags = 0 };
    CHECK(ioc(c, DRM_IOCTL_I915_PERF_OPEN, &po) == -524);
    struct drm_i915_perf_oa_config oc = { .n_mux_regs = 0 };
    CHECK(ioc(c, DRM_IOCTL_I915_PERF_ADD_CONFIG, &oc) == -524);
    uint64_t config_id = 1;
    CHECK(ioc(c, DRM_IOCTL_I915_PERF_REMOVE_CONFIG, &config_id) == -524);
    int revision = 0;
    CHECK(!getparam(c, I915_PARAM_PERF_REVISION, &revision) && revision == 5);
    /* QUERY, first call: the lengths (i915_query.c copy_query_item). */
    struct drm_i915_query_item items[7] = {
        { .query_id = DRM_I915_QUERY_ENGINE_INFO },
        { .query_id = DRM_I915_QUERY_MEMORY_REGIONS },
        { .query_id = DRM_I915_QUERY_TOPOLOGY_INFO },       /* no slices below gen7.5: -ENODEV */
        { .query_id = DRM_I915_QUERY_PERF_CONFIG, .flags = DRM_I915_QUERY_PERF_CONFIG_LIST },   /* no OA: -ENODEV */
        { .query_id = DRM_I915_QUERY_HWCONFIG_BLOB },       /* no GuC table: -ENODEV */
        { .query_id = DRM_I915_QUERY_GEOMETRY_SUBSLICES },  /* before 12.50: -ENODEV */
        { .query_id = 99 },                                 /* unknown id: -EINVAL in the item */
    };
    struct drm_i915_query q = { .num_items = 7, .items_ptr = (uintptr_t)items };
    CHECK(!ioc(c, DRM_IOCTL_I915_QUERY, &q));
    const int32_t engine_len = (int32_t)(sizeof(struct drm_i915_query_engine_info) + sizeof(struct drm_i915_engine_info));
    const int32_t region_len = (int32_t)(sizeof(struct drm_i915_query_memory_regions) + sizeof(struct drm_i915_memory_region_info));
    if (items[0].length != engine_len || items[1].length != region_len)
        fprintf(stderr, "%s query lengths: engines %d (expected %d), regions %d (expected %d)\n", what,
                items[0].length, engine_len, items[1].length, region_len);
    CHECK(items[0].length == engine_len);   /* one uAPI engine: RCS0 */
    CHECK(items[1].length == region_len);   /* system memory; stolen is private (gem/i915_gem_stolen.c 883) */
    CHECK(items[2].length == -ENODEV && items[3].length == -ENODEV && items[4].length == -ENODEV);
    CHECK(items[5].length == -ENODEV && items[6].length == -EINVAL);
    /* Second calls: the data. */
    union { struct drm_i915_query_engine_info info; unsigned char bytes[256]; } engines;
    memset(&engines, 0, sizeof(engines));
    struct drm_i915_query_item item = { .query_id = DRM_I915_QUERY_ENGINE_INFO, .length = engine_len,
                                        .data_ptr = (uintptr_t)&engines };
    q = (struct drm_i915_query){ .num_items = 1, .items_ptr = (uintptr_t)&item };
    CHECK(!ioc(c, DRM_IOCTL_I915_QUERY, &q) && item.length == engine_len);
    CHECK(engines.info.num_engines == 1);
    CHECK(engines.info.engines[0].engine.engine_class == I915_ENGINE_CLASS_RENDER);
    CHECK(engines.info.engines[0].engine.engine_instance == 0);
    CHECK(engines.info.engines[0].flags == I915_ENGINE_INFO_HAS_LOGICAL_INSTANCE);
    CHECK(engines.info.engines[0].logical_instance == 0);
    union { struct drm_i915_query_memory_regions info; unsigned char bytes[256]; } regions;
    memset(&regions, 0, sizeof(regions));
    item = (struct drm_i915_query_item){ .query_id = DRM_I915_QUERY_MEMORY_REGIONS, .length = region_len,
                                         .data_ptr = (uintptr_t)&regions };
    CHECK(!ioc(c, DRM_IOCTL_I915_QUERY, &q) && item.length == region_len);
    const struct drm_i915_memory_region_info *r = &regions.info.regions[0];
    CHECK(regions.info.num_regions == 1);
    CHECK(r->region.memory_class == I915_MEMORY_CLASS_SYSTEM && r->region.memory_instance == 0);
    CHECK(r->probed_size > 0 && r->probed_cpu_visible_size == r->probed_size);
    CHECK(r->unallocated_size == r->probed_size);       /* !perfmon_capable(): the probed size (i915_query.c) */
    /* Upstream's refusals: a short buffer, nonzero output fields, query
     * flags, query id 0. */
    memset(&engines, 0, sizeof(engines));
    item = (struct drm_i915_query_item){ .query_id = DRM_I915_QUERY_ENGINE_INFO, .length = engine_len - 1,
                                         .data_ptr = (uintptr_t)&engines };
    CHECK(!ioc(c, DRM_IOCTL_I915_QUERY, &q) && item.length == -EINVAL);
    engines.info.num_engines = 1;
    item = (struct drm_i915_query_item){ .query_id = DRM_I915_QUERY_ENGINE_INFO, .length = engine_len,
                                         .data_ptr = (uintptr_t)&engines };
    CHECK(!ioc(c, DRM_IOCTL_I915_QUERY, &q) && item.length == -EINVAL);
    q.flags = 1;
    CHECK(ioc(c, DRM_IOCTL_I915_QUERY, &q) == -EINVAL);
    q.flags = 0;
    item = (struct drm_i915_query_item){ .query_id = 0 };
    CHECK(ioc(c, DRM_IOCTL_I915_QUERY, &q) == -EINVAL);
}
static void ioctl_table_chip(uint16_t device, uint16_t bridge, bool gen3, const char *platform)
{
    model_reset(device, bridge, gen3);
    struct i915_port_config cfg = config(device, bridge, gen3);
    struct i915_port *p = NULL;
    int e = i915_port_create(&IO, &cfg, &p);
    if (e) fprintf(stderr, "create %04x: %d (%s) %s\n", device, e, M.error ? M.error : "", M.lastlog);
    CHECK(!e && p);
    struct i915_port_stats st;
    i915_port_stats(p, &st);
    CHECK(st.graphics_ver == (gen3 ? 3 : 2) && st.engine && !strcmp(st.platform, platform));
    struct linuxdrm_file *f, *render;
    CHECK(!file_open(p, 61, &f));
    CHECK(!linuxdrm_open(i915_port_device(p), 62, 1, &render));
    ioctl_table_file(f, "primary");
    ioctl_table_file(render, "render");
    i915_port_stats(p, &st);
    CHECK(!st.faults && !M.error);
    CHECK(!linuxdrm_close(render) && !linuxdrm_close(f));
    e = i915_port_destroy(p);
    if (e) fprintf(stderr, "destroy %04x: %d %s\n", device, e, M.lastlog);
    CHECK(!e);
    check_handback();
    printf("PASS i915 port %04x (%s): REG_READ -EINVAL (whitelist from gen4), PERF_OPEN/ADD_CONFIG/REMOVE_CONFIG "
           "-ENOTSUPP, PERF_REVISION 5, QUERY engine info (RCS0) and memory regions with data, topology/perf/"
           "hwconfig/geometry -ENODEV, upstream refusals, on primary and render files\n", device, platform);
}
static void scenario_ioctl_table(void)
{
    ioctl_table_chip(0x3582, 0x3580, false, "I85X");     /* gen2: 855GM */
    ioctl_table_chip(0x2592, 0x2590, true, "I915GM");    /* gen3: 915GM */
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    model_memory_alloc();
    const char *only = argc > 1 ? argv[1] : NULL;
    struct linuxdrm_platform platform = PLATFORM;
    if (only && !strcmp(only, "display-dmi")) {
        platform.dmi_read = display_dmi_read;
        CHECK(!linuxdrm_init(&platform));
    } else if (only && (!strcmp(only, "display-opregion") || !strcmp(only, "display-opregion-video"))) {
        platform.firmware_map = opr_map; platform.firmware_unmap = opr_unmap;
        platform.acpi_nodes = opr_nodes; platform.acpi_node = opr_node; platform.acpi_evaluate = opr_evaluate;
        platform.pci_function = opr_pci_function;
        platform.backlight_publish = opr_bl_publish; platform.backlight_report = opr_bl_report;
        platform.backlight_withdraw = opr_bl_withdraw;
        opr_acpi_backlight = !strcmp(only, "display-opregion-video");
        CHECK(!linuxdrm_init(&platform));
    } else if (only && (!strcmp(only, "display-irq") || !strcmp(only, "display-reset-failure-irq"))) {
        platform.irq_attach = model_irq_attach; platform.irq_detach = model_irq_detach;
        CHECK(!linuxdrm_init(&platform));
    } else model_platform_init();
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
    RUN("gtt-mmap", scenario_gtt_mmap());
    RUN("gtt-mmap-945", scenario_gtt_mmap_945());
    RUN("gtt-mmap-gen2", scenario_gtt_mmap_gen2());
    RUN("gtt-mmap-unknown", scenario_gtt_mmap_unknown());
    RUN("userptr", scenario_userptr());
    RUN("present-blt", scenario_present_blt());
    RUN("display-gen2", scenario_display_gen2());
    RUN("display-gen3", scenario_display_gen3());
    RUN("display-dmi", scenario_display_dmi());
    if (only && !strcmp(only, "display-opregion")) scenario_display_opregion(false);         /* its own platform */
    if (only && !strcmp(only, "display-opregion-video")) scenario_display_opregion(true);    /* its own process */
    RUN("display-hotplug", scenario_display_hotplug());
    RUN("display-biosfb", scenario_display_biosfb());
    RUN("display-reset-gen2", scenario_display_reset(false));
    RUN("display-reset-gen3", scenario_display_reset(true));
    RUN("display-reset-failure", display_reset_chip(&display_gen3[0], true));
    RUN("display-reset-failure-irq", display_reset_chip(&display_gen3[0], true));
    RUN("display-reset-failure-945", display_reset_chip(&display_gen3[4], true));
    RUN("display-cursor-gen2", scenario_display_cursor(false));
    RUN("display-cursor-gen3", scenario_display_cursor(true));
    RUN("shmem-failure", scenario_shmem_failure());
    RUN("native-mmap", scenario_native_mmap());
    RUN("display-overlay-gen2", scenario_display_overlay(false));
    RUN("display-overlay-gen3", scenario_display_overlay(true));
    RUN("display-irq", scenario_display_irq(true));
    RUN("display-irq-fallback", scenario_display_irq(false));
    RUN("ioctl-table", scenario_ioctl_table());   /* fx-intelops round 2 */
    if (only && !strcmp(only, "display-fail")) scenario_display_fail();   /* leaves the device quarantined */
    if (only && !strcmp(only, "display-rollback-fail")) scenario_display_rollback_fail();
    if (only && !strcmp(only, "lost")) scenario_lost();   /* last: leaves the device quarantined */
#undef RUN
    model_memory_free();
    printf("PASS i915 port: %s\n", only ? only : "all scenarios but lost");
    return 0;
}
