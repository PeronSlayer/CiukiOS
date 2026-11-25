/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 rounds 1-2: host fixture of the Linux v6.1.100 i915 port
 * (src/kernel/drivers/video/intel2d/i915) on the gen2/gen3 model of
 * i915_gpu_model.h. Round 2: the port is the upstream GEM/request stack
 * behind the i915 ioctl table; the scenarios drive it as libdrm_intel
 * 2.4.33 does (GETPARAM, GEM_CREATE, PWRITE, EXECBUFFER2 with relocations,
 * GEM_WAIT, PREAD, GEM_CLOSE), with the calling process's memory read
 * through i915_port_user. */
#include "i915_gpu_model.h"
#include <drm/i915_drm.h>   /* Linux v6.1.100 include/uapi (the libdrm 2.4.33 subset) */

/* ---- the client: libdrm_intel 2.4.33's ioctl sequences --------------------- */
/* The caller's memory is this process's (the kernel's user copies). */
static int u_read(void *ctx, void *dst, uint64_t address, uint32_t bytes)
{ if (!address) return -EFAULT; memcpy(dst, (const void *)(uintptr_t)address, bytes); return 0; }
static int u_write(void *ctx, uint64_t address, const void *src, uint32_t bytes)
{ if (!address) return -EFAULT; memcpy((void *)(uintptr_t)address, src, bytes); return 0; }
static const struct i915_port_user USER = { NULL, u_read, u_write };
/* drmIoctl: the transport copies _IOC_SIZE bytes in and the table's out
 * bytes back (i915_port_ioctl works on that copy in place). */
static int ioc(struct i915_port_file *f, uint32_t cmd, void *arg)
{
    uint32_t n = _IOC_SIZE(cmd);
    unsigned char copy[256];
    CHECK(n <= sizeof(copy));
    memcpy(copy, arg, n);
    int e = i915_port_ioctl(f, cmd, copy, n, &USER);
    uint32_t out = i915_port_ioctl_out(cmd, n);
    if (out) memcpy(arg, copy, out);
    return e;
}
static int getparam(struct i915_port_file *f, int param, int *value)
{
    struct drm_i915_getparam gp = { .param = param, .value = value };
    return ioc(f, DRM_IOCTL_I915_GETPARAM, &gp);
}
static uint32_t bo_create(struct i915_port_file *f, uint64_t size)
{
    struct drm_i915_gem_create c = { .size = size };
    int e = ioc(f, DRM_IOCTL_I915_GEM_CREATE, &c);
    if (e) fprintf(stderr, "GEM_CREATE %llu: %d %s\n", (unsigned long long)size, e, M.lastlog);
    CHECK(!e && c.handle && c.size >= size);
    return c.handle;
}
static int bo_pwrite(struct i915_port_file *f, uint32_t h, uint64_t offset, const void *data, uint64_t bytes)
{
    struct drm_i915_gem_pwrite w = { .handle = h, .offset = offset, .size = bytes, .data_ptr = (uintptr_t)data };
    return ioc(f, DRM_IOCTL_I915_GEM_PWRITE, &w);
}
static int bo_pread(struct i915_port_file *f, uint32_t h, uint64_t offset, void *data, uint64_t bytes)
{
    struct drm_i915_gem_pread r = { .handle = h, .offset = offset, .size = bytes, .data_ptr = (uintptr_t)data };
    return ioc(f, DRM_IOCTL_I915_GEM_PREAD, &r);
}
static int bo_wait(struct i915_port_file *f, uint32_t h, int64_t timeout_ns)
{
    struct drm_i915_gem_wait w = { .bo_handle = h, .timeout_ns = timeout_ns };
    return ioc(f, DRM_IOCTL_I915_GEM_WAIT, &w);
}
static void bo_close(struct i915_port_file *f, uint32_t h)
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
static int exec_blit(struct i915_port_file *f, uint32_t target, uint32_t batch, uint32_t color, bool pinned)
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
    struct i915_port_file *f = NULL;
    e = i915_port_open(p, 7, &f);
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
    CHECK(!i915_port_close(f));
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
    struct i915_port_file *f;
    /* A chipset flush that never completes: no request starts (the TAIL
     * write is refused), the destroy keeps nothing running. */
    model_reset(0x3582, 0x3580, false);
    struct i915_port_config cfg = config(0x3582, 0x3580, false);
    CHECK(!i915_port_create(&IO, &cfg, &p));
    CHECK(!i915_port_open(p, 1, &f));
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
    CHECK(!i915_port_close(f));
    e = i915_port_destroy(p);
    CHECK(e == -EIO);
    check_handback();
    printf("PASS i915 port fault: stuck HIC flush refused the TAIL write; the unsubmitted request cancelled by the wedge, hand-back, -EIO\n");
    /* A hung engine: the wait times out, the destroy refuses and keeps it. */
    model_reset(0x2562, 0x2560, false);
    cfg = config(0x2562, 0x2560, false);
    CHECK(!i915_port_create(&IO, &cfg, &p));
    CHECK(!i915_port_open(p, 1, &f));
    target = bo_create(f, 4096); batch = bo_create(f, 4096);
    M.hang = true;
    CHECK(!exec_blit(f, target, batch, 3, false));
    CHECK(bo_wait(f, target, 5000000) == -ETIME);
    bo_close(f, batch); bo_close(f, target);
    CHECK(!i915_port_close(f));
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
    CHECK(M.allocs == M.frees);
    for (unsigned i = 0; i < WINDOW_PAGES; i++) CHECK(M.gtt[WINDOW_FIRST + i] == 0);
    /* The lease lost mid-flight: writes stop, ioctls report it, abandon
     * frees everything without touching the hardware. */
    model_reset(0x3582, 0x3580, false);
    cfg = config(0x3582, 0x3580, false);
    CHECK(!i915_port_create(&IO, &cfg, &p));
    CHECK(!i915_port_open(p, 1, &f));
    target = bo_create(f, 4096); batch = bo_create(f, 4096);
    M.hang = true;
    CHECK(!exec_blit(f, target, batch, 4, false));
    M.lost = true;
    unsigned writes = M.pte_writes;
    CHECK(bo_wait(f, target, 100000000) == -EIO);
    CHECK(i915_port_destroy(p) == -ENODEV);
    CHECK(!i915_port_abandon(p));
    CHECK(M.pte_writes == writes && M.allocs == M.frees);  /* nothing touched, everything freed */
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
    printf("PASS i915 port refusals: used window entry, non-gen2/3 device, small window, small page budget, owner out of pages, lost lease (abandon), hardware probe failing on a stuck chipset flush\n");
}

/* One raw batch (no relocation) on the target's file: the verifier's
 * refusals. Every refusal leaves the port healthy (no fault). */
static int exec_raw(struct i915_port_file *f, uint32_t batch, const uint32_t *words, unsigned n)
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
    struct i915_port_file *f;
    CHECK(!i915_port_create(&IO, &cfg, &p));
    CHECK(!i915_port_open(p, 5, &f));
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
    };
    struct i915_port_stats st;
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        unsigned blits = M.nblits, stores = M.stores;
        int e = exec_raw(f, batch, bad[i].w, bad[i].n);
        i915_port_stats(p, &st);
        if (e != -EACCES || st.faults) { fprintf(stderr, "verifier: %s -> %d (faults %u) %s\n", bad[i].what, e, st.faults, M.lastlog); exit(1); }
        CHECK(!bo_wait(f, batch, 100000000));
        CHECK(M.nblits == blits && M.stores <= stores + 64 && !M.error);
    }
    i915_port_stats(p, &st);
    CHECK(st.refused_batches == sizeof(bad) / sizeof(bad[0]) && st.verified_batches >= 1);
    /* The port is still healthy: a valid batch runs. */
    CHECK(!exec_blit(f, target, batch, 0x22222222u, false));
    CHECK(!bo_wait(f, target, 100000000));
    uint32_t got = 0;
    CHECK(!bo_pread(f, target, 0x100, &got, 4) && got == 0x22222222u);
    bo_close(f, batch); bo_close(f, target);
    CHECK(!i915_port_close(f));
    CHECK(!i915_port_destroy(p));
    check_handback();
    printf("PASS i915 port verifier (D5): %u refused batches (stores, chaining, LRI, waits, blit onto the ring, blit into an "
           "unlisted object, unknown 3D, "
           "primitive without buffers, missing end, truncated), port healthy, batches run from the shadow\n", st.refused_batches);
}

/* A batch with relocations, built the way libdrm does: dword `at` of the
 * batch receives the GGTT address of `handle` plus `delta`. */
struct rel { unsigned at; uint32_t handle, delta; };
static int exec_rel(struct i915_port_file *f, uint32_t batch, const uint32_t *words, unsigned n, const struct rel *r, unsigned nr)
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
        b[n++] = tex_s1; b[n++] = tex_s2; b[n++] = 0; b[n++] = 0;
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
    struct i915_port_file *f;
    CHECK(!i915_port_create(&IO, &cfg, &p));
    CHECK(!i915_port_open(p, 6, &f));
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
    /* Texture maps (unit 0, 32-bit, pitch 64): 16x16 needs the 32-row mip
     * chain (2048 bytes) and fits the 4 KiB object; as a cube it needs
     * 64 rows of a 128-byte span (4160 bytes) and does not. */
    const uint32_t S1_16 = (15u << 21) | (15u << 10) | (3u << 6), S2_64 = 15u << 21;
    struct { const char *what; uint32_t s1, s2, faces; bool vector, tex; int expect; } maps[] = {
        { "no map (prologue scratch)", 0, 0, 0, false, false, 0 },
        { "16x16 2D map", S1_16, S2_64, 0, false, true, 0 },
        { "16x16 map as a cube (faces)", S1_16, S2_64, 0x3f, false, true, -EACCES },
        { "16x16 map as a cube (vector coordinates)", S1_16, S2_64, 0, true, true, -EACCES },
        { "tiled map", S1_16 | 2u, S2_64, 0, false, true, -EACCES },
        /* 256x1, pitch 256: a 9-level chain of 2 rows each (18 rows, 5376
         * bytes), beyond the object; twice the height (512) is not. */
        { "256x1 map (9-level chain)", (255u << 10) | (3u << 6), 63u << 21, 0, false, true, -EACCES },
    };
    uint32_t w[64];
    struct rel r[4];
    unsigned nr;
    for (unsigned i = 0; i < sizeof(maps) / sizeof(maps[0]); i++) {
        unsigned prims = M.g3d.prims;
        unsigned n = batch_3d(w, r, &nr, surf, maps[i].tex ? tex : 0, maps[i].s1, maps[i].s2, maps[i].faces, maps[i].vector);
        int e = exec_rel(f, batch, w, n, r, nr);
        if (e != maps[i].expect) { fprintf(stderr, "verifier state: %s -> %d %s\n", maps[i].what, e, M.lastlog); exit(1); }
        CHECK(!bo_wait(f, batch, 100000000) && !M.error);
        CHECK(M.g3d.prims == prims + (e == 0));
    }
    /* A tiled colour buffer. */
    unsigned n = batch_3d(w, r, &nr, surf, 0, 0, 0, 0, false);
    w[1] |= 1u << 22;
    CHECK(exec_rel(f, batch, w, n, r, nr) == -EACCES);
    i915_port_stats(p, &st);
    CHECK(st.refused_batches == st0.refused_batches + 10 && !st.faults);
    /* The prologue is the first thing of every shadow: the last batch the
     * hardware ran starts with LOAD_STATE_IMMEDIATE_2 for map 0. */
    CHECK(M.batches && rd32(M.batch_start[(M.batches - 1) % 16]) == ((3u << 29) | (0x1du << 24) | (0x03u << 16) | (1u << 11) | 4u));
    bo_close(f, tex); bo_close(f, batch); bo_close(f, surf);
    CHECK(!i915_port_close(f));
    CHECK(!i915_port_destroy(p));
    check_handback();
    printf("PASS i915 port verifier (round 2 review, round 3 decision 9): signed pitches as the BLT PRMs define them (XY rectangle, address-register rows), Mesa flipped copy admitted, text-blit negative pitch refused, negative coordinates, mip-chain and "
           "cube map extents at the primitive, tiling refused, texture-state prologue first in every shadow (%u refused)\n",
           st.refused_batches - st0.refused_batches);
}

static void scenario_gen3(void)
{
    model_reset(0x2582, 0x2580, true);
    struct i915_port_config cfg = config(0x2582, 0x2580, true);
    struct i915_port *p = NULL;
    int e = i915_port_create(&IO, &cfg, &p);
    if (e) fprintf(stderr, "create 2582: %d (%s) %s\n", e, M.error ? M.error : "", M.lastlog);
    CHECK(!e);
    struct i915_port_stats st; i915_port_stats(p, &st);
    CHECK(st.graphics_ver == 3 && st.hws_physical && !st.engine && !strcmp(st.platform, "I915G"));
    CHECK(!(M.regs[R_CTL / 4] & 1u) && !M.tail_writes);  /* no request: the IFP flush is not leased */
    struct i915_port_file *f = NULL;
    CHECK(i915_port_open(p, 3, &f) == -ENODEV && !f);      /* no client before the render engine exists */
    e = i915_port_destroy(p);
    if (e) { fprintf(stderr, "destroy 2582: %d %s %s\n", e, M.error ? M.error : "", M.lastlog); }
    CHECK(!e);
    check_handback();
    printf("PASS i915 port 2582 (I915G): upstream probe up to the GGTT, regions and i915_init_ggtt; no engine or client until the IFP lease, hand-back\n");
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
    CHECK(!intel_reserve(&engine, &d, &owner_io, (uint32_t *)(M.window + WINDOW_PAGES * 4096u),
                         WINDOW_BUS + WINDOW_PAGES * 4096u, ENTRIES, 0x3582));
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
    struct i915_port_file *f;
    CHECK(!i915_port_open(p, 9, &f));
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
    CHECK(!i915_port_close(f));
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

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    M.window = aligned_alloc(4096, (WINDOW_PAGES + OWNER_PAGES) * 4096u);
    M.scan = aligned_alloc(4096, SCAN_BYTES);
    uint8_t *w = M.window, *scan = M.scan;
    scenario_submit(0x3577, 0x3575, true, "I830");
    scenario_submit(0x2562, 0x2560, true, "I845G");
    scenario_submit(0x3582, 0x3580, false, "I85X");
    scenario_submit(0x2572, 0x2570, false, "I865G");
    scenario_faults();
    scenario_verifier();
    scenario_verifier_state();
    scenario_gen3();
    scenario_handover();
    free(w); free(scan);
    printf("PASS i915 port: all scenarios\n");
    return 0;
}
