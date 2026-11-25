/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gap61 (G5): the hardware side of the Linux v4.4 DRI1 radeon module.
 * The original radeon_driver_load / firstopen / master_create / driver_open,
 * SETPARAM NEW_MEMMAP and radeon_cp_init (PCI GART forced as the DDX's
 * ForcePCIMode, microcode from linux-firmware) run on the existing owner's
 * MMIO with one private coherent GART allocation. Submissions replay the
 * verifier's completed staging ring with the original ring macros and wait
 * with the original radeon_do_cp_idle; the CP runs only for the duration of
 * a submission (radeon_do_cp_start/stop), because the shared 2D owner
 * requires CP_CSQ_CNTL zero for its own drawing. Teardown is the original
 * radeon_driver_lastclose path; registers Linux leaves changed and the
 * desktop relies on (AGP aperture, surfaces, bus master) are restored. */
#include "port.h"
#include "radeon_cp.c"

struct radeon_mesa_cp {
    struct radeon_mesa_io io;
    struct radeon_mesa_chip chip;
    struct ciuki_radeon_port port;
    struct drm_device dev;
    struct drm_master master;
    struct drm_file file;
    struct pci_dev pci;
    struct drm_device_dma dma;
    struct drm_sg_mem sg;
    struct page pages[CIUKI_RADEON_GART_PAGES];
    struct page *pagelist[CIUKI_RADEON_GART_PAGES];
    dma_addr_t busaddr[CIUKI_RADEON_GART_PAGES];
    unsigned char *gart;
    uint32_t gart_bus;
    /* Registers Linux changes and does not restore. */
    uint32_t saved_agp_location, saved_agp_command, saved_bus_cntl, saved_gen_int_cntl;
    uint32_t saved_surface[RADEON_MAX_SURFACES][3];
    int saved, loaded, mastered, opened, initialized, broken;
    /* fx-legacydrm round 3 (lead decision 6): between radeon_mesa_cp_suspend
     * and radeon_mesa_cp_resume; the CP is stopped and submissions wait. */
    int suspended;
    /* fx-legacydrm round 5: SCRATCH_REG0-3 the CP had reached at the
     * suspend's idle, written back after the resume's ring init. */
    uint32_t suspend_scratch[4];
};

/* fx-legacydrm: the hooks of Linux v4.4 radeon_drv.c's struct drm_driver
 * (.irq_preinstall/.irq_postinstall/.irq_uninstall/.irq_handler,
 * .enable_vblank/.disable_vblank/.get_vblank_counter) over the shared DRI1
 * core; ctx is the transport's struct drm_device. The original functions of
 * radeon_irq.c run unchanged. */
static void hook_irq_enabled(void *ctx, bool on) { ((struct drm_device *)ctx)->irq_enabled = on; }
static void hook_preinstall(void *ctx) { radeon_driver_irq_preinstall(ctx); }
static int hook_postinstall(void *ctx)
{
    struct drm_device *dev = ctx;
    int e = radeon_driver_irq_postinstall(dev);
    /* dev->max_vblank_count (0x001fffff: CRTC_CRNT_FRAME's 21 bits) is the
     * core's: Linux keeps it in the one struct drm_device. */
    dri1_set_max_vblank_count(dev->vbl, dev->max_vblank_count);
    return e;
}
static void hook_uninstall(void *ctx) { radeon_driver_irq_uninstall(ctx); }
/* Bounded failure (platform glue, not module logic): the owner's register
 * hooks read all ones once the 2D owner is no longer valid (mode change,
 * quarantine; also a device gone from the bus), when the module's acknowledge
 * could not be written. Such a pass is IRQ_NONE, so the shared chain's
 * unclaimed-pass detection masks a stuck level line instead of an endless
 * stream of "handled" passes. */
static bool hook_handler(void *ctx)
{
    struct drm_device *dev = ctx;
    drm_radeon_private_t *dev_priv = dev->dev_private;
    if (!dev_priv || RADEON_READ(RADEON_GEN_INT_STATUS) == 0xffffffffu) return false;
    return radeon_driver_irq_handler(0, ctx) == IRQ_HANDLED;
}
static int hook_enable(void *ctx, unsigned pipe) { return radeon_enable_vblank(ctx, pipe); }
static void hook_disable(void *ctx, unsigned pipe) { radeon_disable_vblank(ctx, pipe); }
static uint32_t hook_counter(void *ctx, unsigned pipe) { return radeon_get_vblank_counter(ctx, pipe); }

/* radeon_cp_init_microcode's family to firmware mapping (R100/R200 rows). */
static int chip_class(const struct radeon_mesa_chip *chip)
{
    switch (chip->family) {
    case CHIP_R100: case CHIP_RV100: case CHIP_RV200: case CHIP_RS100: case CHIP_RS200:
        return 1;
    case CHIP_R200: case CHIP_RV250: case CHIP_RV280: case CHIP_RS300:
        return 2;
    default:
        return 0;
    }
}

static const char *firmware_name(const struct radeon_mesa_chip *chip)
{
    return chip_class(chip) == 1 ? FIRMWARE_R100 : chip_class(chip) == 2 ? FIRMWARE_R200 : NULL;
}

struct radeon_mesa_cp *radeon_mesa_cp_create(const struct radeon_mesa_io *io, const struct radeon_mesa_chip *chip,
                                             const void *firmware, size_t bytes)
{
    if (!io || !io->alloc || !io->free || !io->read || !io->write || !io->write8 || !io->delay_us ||
        !io->dma_alloc || !io->dma_free || !io->barrier || !chip || !firmware_name(chip) ||
        !firmware || !bytes || (bytes & 7u) || bytes > 65536 || (chip->flags & RADEON_FAMILY_MASK) ||
        (chip->flags & (RADEON_IS_IGPGART | RADEON_IS_PCIE | RADEON_IS_AGP)) ||
        (!!chip->r200) != (chip_class(chip) == 2)) return NULL;
    struct radeon_mesa_cp *c = io->alloc(io->ctx, sizeof(*c));
    if (!c) return NULL;
    memset(c, 0, sizeof(*c));
    c->io = *io;
    c->chip = *chip;
    c->port = (struct ciuki_radeon_port){.io = &c->io, .ctx = io->ctx, .alloc = io->alloc, .free = io->free,
        .firmware = {.size = bytes, .data = firmware}, .firmware_name = firmware_name(chip)};
    c->gart = io->dma_alloc(io->ctx, RADEON_MESA_GART_BYTES, &c->gart_bus);
    if (!c->gart || !c->gart_bus || (c->gart_bus & (PAGE_SIZE - 1)) ||
        c->gart_bus > 0xffffffffu - RADEON_MESA_GART_BYTES) {
        if (c->gart) io->dma_free(io->ctx, c->gart, RADEON_MESA_GART_BYTES, c->gart_bus);
        io->free(io->ctx, c);
        return NULL;
    }
    memset(c->gart, 0, RADEON_MESA_GART_BYTES);
    c->sg = (struct drm_sg_mem){.virtual = c->gart, .pages = (int)CIUKI_RADEON_GART_PAGES,
        .pagelist = c->pagelist, .busaddr = c->busaddr};
    for (unsigned i = 0; i < CIUKI_RADEON_GART_PAGES; i++) {
        c->pages[i].phys = c->gart_bus + i * PAGE_SIZE;
        c->pagelist[i] = &c->pages[i];
    }
    c->dev = (struct drm_device){.sg = &c->sg, .pdev = &c->pci, .dma = &c->dma, .master = &c->master, .port = &c->port};
    c->pci = (struct pci_dev){.vendor = 0x1002, .device = (unsigned short)chip->pci_id};
    c->file.master = &c->master;
    return c;
}

static void save_registers(struct radeon_mesa_cp *c)
{
    const struct radeon_mesa_io *io = &c->io;
    c->saved_agp_location = io->read(io->ctx, RADEON_MC_AGP_LOCATION);
    c->saved_agp_command = io->read(io->ctx, RADEON_AGP_COMMAND);
    c->saved_bus_cntl = io->read(io->ctx, RADEON_BUS_CNTL);
    c->saved_gen_int_cntl = io->read(io->ctx, RADEON_GEN_INT_CNTL);
    for (unsigned i = 0; i < RADEON_MAX_SURFACES; i++) {
        c->saved_surface[i][0] = io->read(io->ctx, RADEON_SURFACE0_INFO + 16 * i);
        c->saved_surface[i][1] = io->read(io->ctx, RADEON_SURFACE0_LOWER_BOUND + 16 * i);
        c->saved_surface[i][2] = io->read(io->ctx, RADEON_SURFACE0_UPPER_BOUND + 16 * i);
    }
    c->saved = 1;
}

static void restore_registers(struct radeon_mesa_cp *c)
{
    const struct radeon_mesa_io *io = &c->io;
    if (!c->saved) return;
    for (unsigned i = 0; i < RADEON_MAX_SURFACES; i++) {
        io->write(io->ctx, RADEON_SURFACE0_INFO + 16 * i, c->saved_surface[i][0]);
        io->write(io->ctx, RADEON_SURFACE0_LOWER_BOUND + 16 * i, c->saved_surface[i][1]);
        io->write(io->ctx, RADEON_SURFACE0_UPPER_BOUND + 16 * i, c->saved_surface[i][2]);
    }
    io->write(io->ctx, RADEON_MC_AGP_LOCATION, c->saved_agp_location);
    io->write(io->ctx, RADEON_AGP_COMMAND, c->saved_agp_command);
    io->write(io->ctx, RADEON_GEN_INT_CNTL, c->saved_gen_int_cntl);
    io->write(io->ctx, RADEON_BUS_CNTL, c->saved_bus_cntl);
    c->saved = 0;
}

int radeon_mesa_cp_begin(struct radeon_mesa_cp *c)
{
    if (!c || c->loaded || c->broken) return -EINVAL;
    struct drm_device *dev = &c->dev;
    uintptr_t ring = (uintptr_t)c->gart, rptr = (uintptr_t)(c->gart + RADEON_MESA_RPTR_OFFSET);
    uintptr_t buffers = (uintptr_t)(c->gart + RADEON_MESA_BUFFERS_OFFSET);
    int e = 0;
    ciuki_radeon_enter(&c->port);
    save_registers(c);
    if (!ciuki_radeon_map(&c->port, ring, RADEON_MESA_RING_BYTES, _DRM_SCATTER_GATHER, NULL) ||
        !ciuki_radeon_map(&c->port, rptr, PAGE_SIZE, _DRM_SCATTER_GATHER, NULL) ||
        !ciuki_radeon_map(&c->port, buffers, RADEON_MESA_BUFFERS * RADEON_MESA_BUFFER_BYTES,
                          _DRM_SCATTER_GATHER, NULL)) e = -ENOMEM;
    if (!e) { e = radeon_driver_load(dev, (c->chip.family & RADEON_FAMILY_MASK) | (c->chip.flags & RADEON_FLAGS_MASK)); c->loaded = !!dev->dev_private; }
    if (!e) e = radeon_driver_firstopen(dev);
    if (!e) { e = radeon_master_create(dev, &c->master); c->mastered = !e; }
    if (!e) { e = radeon_driver_open(dev, &c->file); c->opened = !e; }
    if (!e) {
        drm_radeon_setparam_t memmap = {.param = RADEON_SETPARAM_NEW_MEMMAP, .value = 1};
        e = ciuki_radeon_setparam(dev, &memmap, &c->file);
    }
    if (!e) {
        /* Buffers and pitches never reach hardware from this instance: the
         * verifier's instance emits every drawing command. */
        drm_radeon_init_t init = {.func = c->chip.r200 ? RADEON_INIT_R200_CP : RADEON_INIT_CP,
            .sarea_priv_offset = sizeof(struct drm_sarea), .is_pci = 1, .cp_mode = RADEON_CSQ_PRIBM_INDBM,
            .gart_size = RADEON_MESA_GART_BYTES, .ring_size = RADEON_MESA_RING_BYTES, .usec_timeout = 10000,
            .fb_bpp = 32, .depth_bpp = 32, .ring_offset = ring, .ring_rptr_offset = rptr,
            .buffers_offset = buffers, .gart_textures_offset = 0};
        e = radeon_cp_init(dev, &init, &c->file);
        c->initialized = !e;
    }
    if (!e) {
        /* fx-legacydrm round 5 (platform glue; two upstream gaps contained):
         * - radeon_do_init_cp runs radeon_test_writeback (radeon_cp.c 1552,
         *   865-877) after radeon_cp_init_ring_buffer zeroed the ages (1547,
         *   837-844): SCRATCH_REG1 = LAST_DISPATCH_REG is left 0xdeadbeef
         *   until the CP writes the first dispatch age, and while it reads
         *   so radeon_freelist_get takes every pending DMA buffer as done
         *   (age <= 0xdeadbeef), one the CP may still be reading;
         * - LAST_SWI_REG (SCRATCH_REG3) keeps what an earlier client or the
         *   BIOS left, while this client's verifier counts its IRQ_EMIT
         *   sequence from 0 (radeon_driver_irq_postinstall's swi_emitted).
         * The asynchronous transport answers the freelist, IRQ_WAIT and
         * Mesa's BO ages from these registers: all four start at 0, as the
         * verifier's SAREA and swi_emitted do. */
        drm_radeon_private_t *dev_priv = dev->dev_private;
        for (int i = 0; i < 4; i++) {
            radeon_write_ring_rptr(dev_priv, RADEON_SCRATCHOFF(i), 0);
            RADEON_WRITE(RADEON_SCRATCH_REG0 + 4 * i, 0);
        }
    }
    if (!e && c->port.fault) e = -EFAULT;
    ciuki_radeon_leave();
    if (e) c->broken = 1;
    return e;
}

/* GPU address of the GART start: the verifier derives the same value from
 * the same memory-controller registers (radeon_do_init_cp, new memmap). */
static drm_radeon_private_t *private(struct radeon_mesa_cp *c)
{
    return c && c->initialized && !c->broken ? c->dev.dev_private : NULL;
}

int radeon_mesa_cp_gart_write(struct radeon_mesa_cp *c, uint32_t at, const void *data, uint32_t bytes)
{
    if (!private(c) || (bytes && !data) || at > RADEON_MESA_HEAP_BYTES || bytes > RADEON_MESA_HEAP_BYTES - at)
        return -EINVAL;
    /* Synchronous transport: the CP is stopped and idle between calls. */
    memcpy(c->gart + RADEON_MESA_HEAP_OFFSET + at, data, bytes);
    c->io.barrier(c->io.ctx);
    return 0;
}

/* fx-q3cpu round 6 (lead decision 2026-11-22 01:58 item 4): CONTROL_REF's
 * GART write, the caller's bytes read straight into the client heap (the one
 * copy; Linux's client writes its GART map itself, without the kernel). A
 * fault leaves a prefix of the client's own heap written, as a faulting
 * copy_from_user leaves its destination. */
int radeon_mesa_cp_gart_write_user(struct radeon_mesa_cp *c, uint32_t at, const struct radeon_mesa_user *user,
                                   uint32_t address, uint32_t bytes)
{
    if (!private(c) || !user || !user->read || at > RADEON_MESA_HEAP_BYTES || bytes > RADEON_MESA_HEAP_BYTES - at)
        return -EINVAL;
    int e = bytes && user->read(user->ctx, c->gart + RADEON_MESA_HEAP_OFFSET + at, address, bytes) ? -EFAULT : 0;
    c->io.barrier(c->io.ctx);
    return e;
}

int radeon_mesa_cp_idle(struct radeon_mesa_cp *c)
{
    drm_radeon_private_t *dev_priv = private(c);
    if (!dev_priv) return -ENODEV;
    if (c->suspended) return 0;   /* stopped and idle before the suspend */
    ciuki_radeon_enter(&c->port);
    /* fx-legacydrm round 5: a retained CP still fetches: the CP_IDLE ioctl's
     * radeon_do_cp_idle (flush, purge, wait-until-idle in the ring, then
     * the engine's idle). A stopped CP: the engine's idle, as before. */
    int e = dev_priv->cp_running ? radeon_do_cp_idle(dev_priv) : radeon_do_wait_for_idle(dev_priv);
    if (!e && c->port.fault) e = -EFAULT;
    ciuki_radeon_leave();
    if (e) c->broken = 1;
    return e;
}

/* fx-legacydrm round 5 (lead decisions 1 and R4-1; design L.8.1, L.9): the
 * asynchronous CP. The verifier's staged words and the DMA buffers it aged
 * reach the running CP; nothing waits for the engine but ring space. The DMA
 * buffers copied here are the ones the verifier's radeon_freelist_get handed
 * out after the hardware's LAST_DISPATCH passed their previous age, so the
 * CP no longer reads them. */
int radeon_mesa_cp_queue(struct radeon_mesa_cp *c, const uint32_t *words, unsigned n,
                         const struct radeon_mesa_dma *dma, unsigned ndma)
{
    drm_radeon_private_t *dev_priv = private(c);
    if (!dev_priv || (n && !words) || n > RADEON_MESA_STAGING_BYTES / 4 || ndma > RADEON_MESA_BUFFERS ||
        (ndma && !dma)) return -EINVAL;
    if (c->suspended) return -EAGAIN;
    for (unsigned i = 0; i < ndma; i++) {
        const struct radeon_mesa_dma *d = &dma[i];
        if (!d->data || d->offset < RADEON_MESA_BUFFERS_OFFSET || d->bytes > RADEON_MESA_BUFFER_BYTES ||
            d->offset - RADEON_MESA_BUFFERS_OFFSET > RADEON_MESA_BUFFERS * RADEON_MESA_BUFFER_BYTES - d->bytes)
            return -EINVAL;
    }
    for (unsigned i = 0; i < ndma; i++) memcpy(c->gart + dma[i].offset, dma[i].data, dma[i].bytes);
    c->io.barrier(c->io.ctx);
    ciuki_radeon_enter(&c->port);
    if (!dev_priv->cp_running) radeon_do_cp_start(dev_priv);
    int e = 0;
    unsigned chunk = (RADEON_MESA_RING_BYTES / 4) / 4;
    for (unsigned done = 0; done < n && !e;) {
        unsigned k = n - done < chunk ? n - done : chunk;
        /* BEGIN_RING's own test (radeon_drv.h 2071-2076: the request with
         * its RADEON_RING_ALIGN padding must be below the free space), waited
         * for here with the original radeon_wait_ring so that BEGIN_RING
         * never waits: its wait ignores radeon_wait_ring's timeout and would
         * write over unread commands. */
        int need = (int)((RADEON_RING_ALIGN - ((dev_priv->ring.tail + k) & (RADEON_RING_ALIGN - 1)) + k) * sizeof(u32));
        while (!e && dev_priv->ring.space <= need) {
            COMMIT_RING();
            if (!radeon_wait_ring(dev_priv, need)) break;
            if (!c->io.pause || c->io.pause(c->io.ctx)) e = -EBUSY;
        }
        if (e) break;
        RING_LOCALS;
        BEGIN_RING(k);
        OUT_RING_TABLE(words + done, k);
        ADVANCE_RING();
        COMMIT_RING();
        done += k;
    }
    if (!e && c->port.fault) e = -EFAULT;
    ciuki_radeon_leave();
    if (e) c->broken = 1;
    return e;
}

int radeon_mesa_cp_release(struct radeon_mesa_cp *c)
{
    drm_radeon_private_t *dev_priv = private(c);
    if (!dev_priv) return -ENODEV;
    if (c->suspended || !dev_priv->cp_running) return 0;
    ciuki_radeon_enter(&c->port);
    int e = radeon_do_cp_idle(dev_priv);
    if (!e && c->port.fault) e = -EFAULT;
    /* A CP that did not prove idle keeps running and owns its pages. */
    if (!e) radeon_do_cp_stop(dev_priv);
    ciuki_radeon_leave();
    if (e) c->broken = 1;
    return e;
}

int radeon_mesa_cp_ages(struct radeon_mesa_cp *c, uint32_t *scratch)
{
    drm_radeon_private_t *dev_priv = private(c);
    if (!dev_priv || !scratch) return -ENODEV;
    ciuki_radeon_enter(&c->port);
    /* GET_SCRATCH for the three ages radeon_cp_init_ring_buffer writes back
     * (SCRATCH_UMSK 0x7: registers 0-2 only); LAST_SWI_REG by MMIO, as the
     * original radeon_wait_irq reads it (its writeback slot never updates). */
    for (int i = 0; i < 3; i++) scratch[i] = GET_SCRATCH(dev_priv, i);
    scratch[3] = RADEON_READ(RADEON_LAST_SWI_REG);
    int e = c->port.fault ? -EFAULT : 0;
    ciuki_radeon_leave();
    return e;
}

/* The original IRQ_WAIT handler on the transport's device: radeon_wait_irq
 * reads the hardware's LAST_SWI_REG and sleeps on the swi_queue the
 * installed radeon_driver_irq_handler wakes (DRM_WAIT_ON, 3 s: -EBUSY). */
int radeon_mesa_cp_wait_irq(struct radeon_mesa_cp *c, uint32_t sequence)
{
    if (!private(c) || !c->dev.vbl || !c->dev.vbl->irq_enabled) return -EOPNOTSUPP;
    drm_radeon_irq_wait_t w = {.irq_seq = (int)sequence};
    ciuki_radeon_enter(&c->port);
    int e = radeon_irq_wait(&c->dev, &w, &c->file);
    if (!e && c->port.fault) e = -EFAULT;
    ciuki_radeon_leave();
    return e;
}

int radeon_mesa_cp_running(const struct radeon_mesa_cp *c)
{
    const drm_radeon_private_t *dev_priv = c && c->initialized && !c->broken ? c->dev.dev_private : NULL;
    return dev_priv && dev_priv->cp_running;
}

int radeon_mesa_cp_submit(struct radeon_mesa_cp *c, const uint32_t *words, unsigned n,
                          const struct radeon_mesa_dma *dma, unsigned ndma)
{
    drm_radeon_private_t *dev_priv = private(c);
    if (!dev_priv || (n && !words) || n > RADEON_MESA_STAGING_BYTES / 4 || ndma > RADEON_MESA_BUFFERS ||
        (ndma && !dma)) return -EINVAL;
    if (c->suspended) return -EAGAIN;   /* the DRI lock of the X server's LeaveVT */
    for (unsigned i = 0; i < ndma; i++) {
        const struct radeon_mesa_dma *d = &dma[i];
        if (!d->data || d->offset < RADEON_MESA_BUFFERS_OFFSET || d->bytes > RADEON_MESA_BUFFER_BYTES ||
            d->offset - RADEON_MESA_BUFFERS_OFFSET > RADEON_MESA_BUFFERS * RADEON_MESA_BUFFER_BYTES - d->bytes)
            return -EINVAL;
    }
    for (unsigned i = 0; i < ndma; i++) memcpy(c->gart + dma[i].offset, dma[i].data, dma[i].bytes);
    c->io.barrier(c->io.ctx);
    ciuki_radeon_enter(&c->port);
    radeon_do_cp_start(dev_priv);
    /* Replay in slices of a quarter ring; BEGIN_RING waits for the CP to
     * free space with the original radeon_wait_ring. */
    unsigned chunk = (RADEON_MESA_RING_BYTES / 4) / 4;
    for (unsigned done = 0; done < n;) {
        unsigned k = n - done < chunk ? n - done : chunk;
        RING_LOCALS;
        BEGIN_RING(k);
        OUT_RING_TABLE(words + done, k);
        ADVANCE_RING();
        COMMIT_RING();
        done += k;
    }
    int e = radeon_do_cp_idle(dev_priv);
    if (!e && c->port.fault) e = -EFAULT;
    /* A CP that did not prove idle keeps running and owns its pages: the
     * owner quarantines and nothing is freed (radeon_mesa_cp_destroy). */
    if (!e) radeon_do_cp_stop(dev_priv);
    ciuki_radeon_leave();
    if (e) c->broken = 1;
    return e;
}

/* fx-legacydrm round 3 (lead decision 6, "follow upstream"): the 3D client
 * stays open across a suspend and the engine is restored with the upstream
 * resume path. Linux v4.4 radeon_drv.c 294-321 (CONFIG_DRM_RADEON_UMS; that
 * file is the Linux PCI/module registration this port does not compile, so
 * the two bodies are transcribed here, unchanged): radeon_suspend disables
 * all interrupts, radeon_resume writes irq_enable_reg back. The X.Org DDX
 * stops the CP at LeaveVT (xf86-video-ati 6.14.6 RADEONLeaveVT ->
 * RADEONDRIStop: DRM_RADEON_CP_STOP with flush and idle) and at EnterVT
 * after the kernel's resume calls RADEONDRIResume (radeon_dri.c 1831-1863):
 * DRM_RADEON_CP_RESUME -> the original radeon_cp_resume ->
 * radeon_do_resume_cp (radeon_cp.c 1617-1649: PCI GART on, microcode
 * reloaded, ring buffer re-initialised, engine reset, SW interrupt on). */
int radeon_mesa_cp_suspend(struct radeon_mesa_cp *c)
{
    drm_radeon_private_t *dev_priv = private(c);
    if (!dev_priv || c->suspended) return -EINVAL;
    ciuki_radeon_enter(&c->port);
    int e = 0;
    /* The synchronous transport stops the CP after every submission: only
     * a CP still running is idled and stopped (CP_STOP flush+idle). */
    if (dev_priv->cp_running) {
        e = radeon_do_cp_idle(dev_priv);
        if (!e) radeon_do_cp_stop(dev_priv);
    }
    /* fx-legacydrm round 5: the counters every queued request reached. */
    for (int i = 0; !e && i < 3; i++) c->suspend_scratch[i] = GET_SCRATCH(dev_priv, i);
    if (!e) c->suspend_scratch[3] = RADEON_READ(RADEON_LAST_SWI_REG);
    if (!e) {
        /* radeon_suspend: "Disable *all* interrupts" (R100-R300: no
         * R500_DxMODE_INT_MASK). */
        RADEON_WRITE(RADEON_GEN_INT_CNTL, 0);
    }
    if (!e && c->port.fault) e = -EFAULT;
    ciuki_radeon_leave();
    if (e) c->broken = 1;
    else c->suspended = 1;
    return e;
}

int radeon_mesa_cp_resume(struct radeon_mesa_cp *c)
{
    drm_radeon_private_t *dev_priv = private(c);
    if (!dev_priv || !c->suspended) return -EINVAL;
    ciuki_radeon_enter(&c->port);
    /* radeon_resume: "Restore interrupt registers". */
    RADEON_WRITE(RADEON_GEN_INT_CNTL, dev_priv->irq_enable_reg);
    /* RADEONDRIResume: DRM_RADEON_CP_RESUME. */
    int e = radeon_cp_resume(&c->dev, NULL, &c->file);
    if (!e) {
        /* fx-legacydrm round 5 (platform glue): radeon_cp_init_ring_buffer
         * zeroed LAST_FRAME/DISPATCH/CLEAR together with its SAREA copies
         * (radeon_cp.c 837-852), and a power loss clears LAST_SWI_REG; here
         * the SAREA and the buffer ages live in the client's verifier
         * instance and the client's copy, which the transport's reset does
         * not reach. Every request had completed at the suspend's idle: the
         * counters it reached are written back, so the hardware's ages stay
         * ordered with the verifier's (and Mesa's BO ages with LAST_SWI). */
        drm_radeon_private_t *dev_priv = c->dev.dev_private;
        for (int i = 0; i < 4; i++) {
            radeon_write_ring_rptr(dev_priv, RADEON_SCRATCHOFF(i), c->suspend_scratch[i]);
            RADEON_WRITE(RADEON_SCRATCH_REG0 + 4 * i, c->suspend_scratch[i]);
        }
    }
    if (!e && c->port.fault) e = -EFAULT;
    ciuki_radeon_leave();
    if (e) c->broken = 1;
    else c->suspended = 0;
    return e;
}

int radeon_mesa_cp_irq_init(struct radeon_mesa_cp *c, struct dri1_device *vbl, const struct dri1_platform *platform,
                            unsigned slot)
{
    if (!private(c) || !vbl || !platform || c->dev.vbl) return -EINVAL;
    const struct dri1_driver hooks = {.ctx = &c->dev, .name = "radeon", .irq_enabled = hook_irq_enabled,
        .irq_preinstall = hook_preinstall, .irq_postinstall = hook_postinstall, .irq_uninstall = hook_uninstall,
        .irq_handler = hook_handler, .enable_vblank = hook_enable, .disable_vblank = hook_disable,
        .get_vblank_counter = hook_counter};
    /* drm_vblank_init(dev, 2) of radeon_driver_load set the CRTC count. */
    int e = dri1_init(vbl, &hooks, platform, slot, c->port.vblank_crtcs ? c->port.vblank_crtcs : 1u);
    if (e) return e;
    c->dev.vbl = vbl;
    c->port.vbl = vbl;
    return 0;
}

int radeon_mesa_cp_irq_install(struct radeon_mesa_cp *c, unsigned irq)
{
    if (!private(c) || !c->dev.vbl || !irq) return -EINVAL;
    /* drm_legacy_irq_control(DRM_INST_HANDLER) with pdev->irq. */
    c->pci.irq = (int)irq;
    ciuki_radeon_enter(&c->port);
    int e = dri1_irq_install(c->dev.vbl, irq);
    ciuki_radeon_leave();
    if (!e) return 0;
    c->pci.irq = 0;
    if (c->dev.vbl->irq) { c->broken = 1; return -EBUSY; }   /* free_irq refused: keep everything */
    c->dev.vbl = NULL;
    c->port.vbl = NULL;
    return e;
}

int radeon_mesa_cp_wait_vblank(struct radeon_mesa_cp *c, struct dri1_wait_vblank *w)
{
    /* drm_wait_vblank_ioctl: -EOPNOTSUPP without dev->irq_enabled. */
    if (!private(c) || !c->dev.vbl) return -EOPNOTSUPP;
    return dri1_wait_vblank(c->dev.vbl, w);
}

unsigned radeon_mesa_cp_irq(const struct radeon_mesa_cp *c)
{
    return c && c->dev.vbl && c->dev.vbl->irq_enabled ? c->dev.vbl->irq : 0u;
}

int radeon_mesa_cp_destroy(struct radeon_mesa_cp *c)
{
    if (!c) return 0;
    if (c->broken && c->initialized) return -EIO;
    struct drm_device *dev = &c->dev;
    ciuki_radeon_enter(&c->port);
    if (c->opened) {
        radeon_driver_preclose(dev, &c->file);
        radeon_driver_postclose(dev, &c->file);
        c->opened = 0;
    }
    if (c->initialized) {
        drm_radeon_private_t *dev_priv = dev->dev_private;
        if (dev_priv->cp_running) {
            int e = radeon_do_cp_idle(dev_priv);
            if (e) { ciuki_radeon_leave(); c->broken = 1; return e; }
        }
        /* Original lastclose: stop, engine reset, interrupts and surfaces
         * off, heap takedown, PCI GART off and its table freed;
         * fx-legacydrm: radeon_do_cleanup_cp's drm_irq_uninstall now
         * uninstalls the shared core's interrupt. */
        radeon_driver_lastclose(dev);
        c->initialized = 0;
        /* A refused free_irq left a gated member that never enters this
         * device again (dri1_irq.h); the platform retries its removal. */
        c->dev.vbl = NULL;
        c->port.vbl = NULL;
    }
    if (c->mastered) { radeon_master_destroy(dev, &c->master); c->mastered = 0; }
    if (c->loaded) { radeon_driver_unload(dev); c->loaded = 0; }
    for (unsigned i = 0; i < c->port.nmaps; i++)
        if (c->port.maps[i].type == _DRM_SHM && c->port.maps[i].handle) {
            ciuki_radeon_kfree(c->port.maps[i].handle);
            c->port.maps[i].handle = NULL;
        }
    restore_registers(c);
    ciuki_radeon_leave();
    c->io.dma_free(c->io.ctx, c->gart, RADEON_MESA_GART_BYTES, c->gart_bus);
    c->io.free(c->io.ctx, c);
    return 0;
}
