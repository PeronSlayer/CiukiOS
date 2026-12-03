/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gap61 (G5): kernel platform of the tdfx Mesa port over the existing,
 * qualified tdfx owner (tdfx3d_owner.c). It never maps another PCI or MMIO
 * window: registers through the 2D owner's mapping, VRAM through the 3D
 * owner's claimed heap. The command FIFO lives only inside one submission
 * (mesa_transport.c); between submissions the 2D owner's direct register
 * path is unchanged. */
#include <ciuki/kernel.h>
#include "tdfx3d.h"
#include "registers.h"
#include "mesa_owner.h"
#include "mesa_transport.h"
static struct {
    struct tdfx_mesa_owner owner;
    struct tdfx_engine *engine;
    volatile uint8_t *linear;
    uint32_t first, bytes;
    uint32_t reset_epoch;
    bool lost;
    struct tdfx_fifo_stats stats;
} platform;

static bool valid(void)
{
    return platform.engine && platform.engine->active && !platform.engine->quarantined && !platform.lost &&
        platform.engine->reset_epoch == platform.reset_epoch &&
        platform.engine->fb.generation == platform.owner.generation;
}
static uint32_t reg_read(void *ctx, uint32_t r)
{
    (void)ctx;
    if (!valid() || r >= TDFX_MMIO_BYTES || (r & 3u)) return UINT32_MAX;
    return platform.engine->io.read(platform.engine->io.ctx, r);
}
static void reg_write(void *ctx, uint32_t r, uint32_t v)
{
    (void)ctx;
    if (!valid() || r >= TDFX_MMIO_BYTES || (r & 3u)) { platform.lost = true; return; }
    platform.engine->io.write(platform.engine->io.ctx, r, v);
}
static bool inside(uint32_t at, uint32_t n)
{
    return at >= platform.first && n <= platform.bytes && at - platform.first <= platform.bytes - n;
}
static void vram_write(void *ctx, uint32_t at, uint32_t v)
{
    (void)ctx;
    if (!valid() || !inside(at, 4) || (at & 3u)) { platform.lost = true; return; }
    *(volatile uint32_t *)(platform.linear + (at - platform.first)) = v;
}
static uint32_t vram_read(void *ctx, uint32_t at)
{
    (void)ctx;
    if (!valid() || !inside(at, 4) || (at & 3u)) return UINT32_MAX;
    return *(volatile uint32_t *)(platform.linear + (at - platform.first));
}
static uint64_t now(void *ctx) { (void)ctx; return platform.engine->io.now(platform.engine->io.ctx); }
static void barrier(void *ctx) { (void)ctx; platform.engine->io.drain(platform.engine->io.ctx); }
static const struct tdfx_fifo_io fifo_io = {0, reg_read, reg_write, vram_write, vram_read, now, barrier};

static void lost(void *ctx)
{
    (void)ctx;
    if (platform.lost) return;
    klog("[3d] tdfx-mesa lost read_pointer=%08x status=%08x chunks=%llu",
        platform.stats.last_read_pointer, platform.stats.last_status, platform.stats.chunks);
    platform.lost = true;
    platform.owner.ready = 0;
    if (platform.engine && platform.engine->reset_epoch == platform.reset_epoch) {
        platform.engine->cpu_safe = false;
        tdfx_engine_quarantine(platform.engine, "mesa_fifo_failure");
    }
}
/* fx-gap61 tdfxddx: the 2D owner (the X.Org DDX) keeps command FIFO 0
 * installed between 2D requests; it is drained and shut down for each
 * submission or copy below and installed again afterwards.
 *
 * Serialisation (tdfxddx merge, docs/validation/fx-gap61-tdfxddx.md): the
 * DDX's FIFO, its port state and the 2D registers the transport saves and
 * restores are also used by the desktop's 2D requests and cursor, by
 * stop/LeaveVT and by the DOS mode provider, all of which run under the fbdev
 * presenter. A Mesa DRM control runs in the calling thread (fx-q3cpu round
 * 4; the other operations on the display worker's poll), under the render3d
 * service reservation but without it (display_present_drm_control releases
 * lease_lock before dispatching). So
 * each submission or copy is one presenter 3D section
 * (fbdev_render3d_enter: presenter mutex, drawing claim, 2D engine
 * synchronised), as the Savage owner brackets its BCI stream
 * (savage3d_owner.c enter around savage3d_mesa_submit/transfer) and as the
 * tdfx 3D owner brackets its register sections (tdfx3d_owner.c enter); the
 * FIFO is lent inside the section and given back before it ends. A refused
 * section (mode change, generation, busy presenter) touched nothing and is
 * returned as is, without loss. */
static int lend(void)
{
    int e = fbdev_render3d_enter(platform.owner.generation);
    if (e) return e;
    struct tdfx_engine *x = platform.engine;
    if (!valid()) { fbdev_render3d_leave(); return -EACCES; }
    if (x->fifo_release && x->fifo_release(x)) { lost(0); fbdev_render3d_leave(); return -EIO; }
    return 0;
}
/* Ends the section lend() opened. */
static int give_back(void)
{
    struct tdfx_engine *x = platform.engine;
    int e = x->fifo_reclaim ? x->fifo_reclaim(x) : 0;
    if (e) lost(0);
    fbdev_render3d_leave();
    return e ? -EIO : 0;
}
static int submit(void *ctx, const struct tdfx_mesa_config *c, const uint32_t *w, uint32_t n)
{
    if (!valid()) return -EACCES;
    int e = lend();
    if (e) return e;
    platform.engine->cpu_safe = false;
    e = tdfx_fifo_submit(&fifo_io, c, w, n, &platform.stats);
    if (e || platform.lost) {
        /* The chip may still own the ring: the FIFO stays with the lost
         * section's owner record (quarantined), the presenter is released. */
        lost(ctx);
        fbdev_render3d_leave();
        return e && e != -EBUSY ? e : -EIO;
    }
    platform.engine->cpu_safe = true;
    return give_back();
}
static int memory(void *ctx, uint32_t at, void *data, uint32_t bytes, int write)
{
    if (!valid() || !inside(at, bytes)) return -EINVAL;
    int e = lend();
    if (e) return e;
    if (tdfx_fifo_busy(&fifo_io)) { lost(ctx); fbdev_render3d_leave(); return -EIO; }
    volatile uint8_t *p = platform.linear + (at - platform.first);
    uint8_t *d = data;
    if (write) for (uint32_t i = 0; i < bytes; i++) p[i] = d[i];
    else for (uint32_t i = 0; i < bytes; i++) d[i] = p[i];
    platform.engine->io.drain(platform.engine->io.ctx);
    return give_back();
}
struct tdfx_mesa_owner *tdfx3d_mesa_owner(void *device)
{
    const struct tdfx3d_experiment *d = device;
    /* OPEN samples the same scanout and heap that PRESENT will use. A
     * side-effect-free read still needs the presenter: LeaveVT or a DOS
     * mode transaction may revoke its mapping or change that address. */
    if (!d || fbdev_render3d_enter(d->generation)) return 0;
    const struct pci_func *pci = display_driver_owner();
    struct tdfx_engine *e = 0;
    uint32_t first = 0, bytes = 0;
    volatile uint8_t *linear = d && pci ? tdfx3d_owner_linear(d, d->generation, &first, &bytes, &e) : 0;
    if (!linear || !e || pci->vendor != 0x121a) { fbdev_render3d_leave(); return 0; }
    uint32_t start = e->io.read(e->io.ctx, VIDEO_DESKTOP_START_ADDR);
    if (start == UINT32_MAX) { fbdev_render3d_leave(); return 0; }
    if (platform.owner.generation != d->generation || platform.engine != e || platform.reset_epoch != e->reset_epoch) {
        platform.lost = false;
        platform.stats = (struct tdfx_fifo_stats){0};
    }
    platform.engine = e;
    platform.reset_epoch = e->reset_epoch;
    platform.linear = linear;
    platform.first = first;
    platform.bytes = bytes;
    /* The leased desktop: vidDesktopStartAddr (h3regs.h SstIORegs) and the
     * owner's pitch. */
    platform.owner = (struct tdfx_mesa_owner){.ready = !platform.lost, .generation = d->generation,
        .device = pci->device, .scanout = start & 0xffffffu,
        .scanout_pitch = e->fb.pitch, .ctx = &platform, .submit = submit,
        .memory = memory, .lost = lost};
    fbdev_render3d_leave();
    return &platform.owner;
}
