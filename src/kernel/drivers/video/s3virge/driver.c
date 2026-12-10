/* S3 ViRGE / DX / GX / GX2 / MX / VX and Trio3D: CiukiOS display driver on
 * the X.Org xf86-video-s3virge 1.10.4 DDX (directive fx-s3virge).
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * Platform glue only: PCI identity, resource leases and mappings, the
 * activation marker, quarantine, and the mode-provider transaction of the
 * display service. Every register is programmed by the unmodified upstream
 * driver in third_party/xf86-video-s3virge-1.10.4 (see ddx.h for the event
 * mapping and docs/design/f7-family-s3-virge.md for the port).
 *
 * 3D: fx-gpuhist round 20 admits the recovered Mesa 6.5.3 client and its historical DRI DRM/DDX branches
 * through the DRM frontend (s3v_3d_drm.c) on the retained DRI1 owner, with the D5 verifier of
 * historical/s3v_verify.c; the ledger is docs/design/gpu-historical-ports.md. */
#include <ciuki/kpages.h>
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/display.h>
#include <ciuki/display_driver.h>
#include <ciuki/dos_video_modes.h>
#include <ciuki/mm.h>
#include <ciuki/registry.h>
#include <ciuki/swdib.h>
#include <ciuki/sync.h>
#include <ciuki/hw_delay.h>
#include <ciuki/timing.h>
#include <ciuki/vga_ports.h>
#include <ciuki/agp.h>
#include "../native.h"
#include "../render3d.h"
#include <ciuki/mtrr.h>
#include "../resident_heap.h"
#include "../aperture_trap.h"
#include "ddx.h"
#include "../pixel_diagnostic.h"
#include "../historical/dri_owner.h"
#include "../historical/dri_io.h"
#include "../historical/dri_idle.h"
#include "dri.h"
#include "../historical/s3v_dma.h"
#include "../historical/s3v_3d_owner.h"
#include "s3v_3d_drm.h"

enum { C_COLOUR, C_MONO, C_REGISTERS, C_CURSOR, C_VGA, NCLAIMS };
#define REGISTER_BYTES 0x10000u
#define VGA_BYTES 0x10000u
static struct virge {
    struct video_native native;
    struct gpuhist_dri_owner *dri; /* same immovable transaction through failed close: a NORMAL page run (fx-bootmap: 25 KiB, not image storage), freed only after close succeeded */
    void *dri_native; /* this CKM's reserved native record, also before attach */
    const struct pci_func *dri_adapter;
    struct virge_ddx ddx;
    struct virge_arena arena;
    struct xddx_pci pci;
    struct resident_heap resident;
    uint32_t vram;
    int claims[NCLAIMS];
    gen_t generations[NCLAIMS];
    void *windows[NCLAIMS];             /* reserved once: stable addresses */
    volatile uint8_t *mapped[NCLAIMS];
    bool acquired, cursor_page, vga_window;
    bool dri_restoring;
    int dri_restore_error; /* upstream void I/O/delay services latch failure */
    /* fx-gpuhist round 20: the DRM frontend's CPU view of the session's off-screen VRAM and its exclusive claim
     * (s3virge_3d_view_begin), the windowed-session flag the 2D entries read, and the claim bookkeeping. */
    int view_claim;
    gen_t view_generation;
    void *view_window;
    volatile uint8_t *view;
    uint32_t view_base;
    bool windowed3d;
} state = {
    .native = {.id = "s3virge", .name = "S3 ViRGE", .marker = "accel-s3virge.cfg",
               .reason = "pending", .cpu_safe = true},
    .claims = {-1, -1, -1, -1, -1},
    .view_claim = -1,
};
static inline unsigned dri_gen(void) { return state.dri ? state.dri->generation : 0; }
static inline bool dri_op(void) { return state.dri && state.dri->operating; }
static inline bool dri_cl(void) { return state.dri && state.dri->closing; }
extern const struct display_driver s3virge_driver;
static int view_end(void);
static bool extent(uint32_t base, uint32_t bytes);
static void quarantine(const char *why);

/* Private DRI entry under the existing display reservation. The frontend
 * supplies measured budget and full D5/alias providers; the physical driver
 * binds clock, delay, MMIO, full completion, VGA and upstream 2D restoration. */
int s3virge_dri_live(void *ctx, unsigned generation)
{
    (void)ctx;
    const struct pci_func *p = display_driver_owner();
    const struct fb_device *f = fbdev_get();
    if (!generation || generation != state.generations[C_REGISTERS] ||
        !state.acquired || state.claims[C_COLOUR] < 0 || state.claims[C_MONO] < 0 ||
        state.claims[C_REGISTERS] < 0 || !state.mapped[C_REGISTERS] || !state.ddx.port ||
        !state.ddx.screen || state.ddx.lease || s3v_port_fault(state.ddx.port) || !state.native.ready ||
        state.native.quarantined || !state.native.touched || state.native.pause || display_dos_fullscreen_active() ||
        !p || p != state.dri_adapter || p->vendor != state.pci.vendor ||
        p->device != state.pci.device || (p->command & 3u) != 3u ||
        (p->bar[0] & ~15u) != state.pci.bar0 ||
        !f || !f->mapped || f->handle != state.native.fb.handle ||
        f->generation != state.native.fb.generation || f->phys != state.native.fb.phys ||
        f->mapped != state.native.fb.mapped || f->size != state.native.fb.size ||
        f->width != state.native.fb.width || f->height != state.native.fb.height ||
        f->pitch != state.native.fb.pitch || f->bpp != state.native.fb.bpp ||
        !registry_valid(f->handle, f->generation)) return -EACCES;
    for (unsigned i = 0; i < NCLAIMS; ++i)
        if (state.claims[i] >= 0 && !registry_valid(state.claims[i], state.generations[i])) return -EACCES;
    return 0;
}
int s3virge_dri_describe(struct gpuhist_dri_physical *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (state.dri_native || dri_gen() || dri_op()) return -EBUSY;
    int e = s3virge_dri_live(NULL, state.generations[C_REGISTERS]);
    if (e) return e;
    const struct pci_func *p = state.dri_adapter;
    *out = (struct gpuhist_dri_physical){.port = state.ddx.port,
        .register_token = (void *)state.mapped[C_REGISTERS], .generation = state.generations[C_REGISTERS],
        .registers = state.pci.bar0 + 0x1000000u, .register_bytes = REGISTER_BYTES,
        .framebuffer = (uint32_t)state.pci.bar0, .framebuffer_bytes = state.vram,
        .visible_bytes = state.native.fb.size, .width = state.native.fb.width, .height = state.native.fb.height,
        .pitch = state.native.fb.pitch, .bpp = state.native.fb.bpp,
        .device = p->device, .bus = p->bus, .slot = p->dev, .function = p->fn};
    return 0;
}
/* Original module access uses the SAME retained physical mapping. During
 * cleanup admission is closed, but the outer owner still retains its UC map
 * and leases even after registry generation loss. No new work is admitted
 * by this cleanup authority. These callbacks never call outer stop/close. */
static uint64_t sv_now(void *ctx);
static void sv_log(void *ctx, const char *format, va_list args);
static int dri_io_ready(void)
{
    if (!dri_gen() || !state.acquired || !state.mapped[C_REGISTERS] ||
        dri_gen() != state.generations[C_REGISTERS]) return -EACCES;
    return dri_cl() ? 0 : s3virge_dri_live(NULL, dri_gen());
}
static int dri_restore_check(void)
{
    if (state.dri_restore_error) return state.dri_restore_error;
    int e = dri_io_ready();
    if (e) state.dri_restore_error = e;
    return e;
}
static int dri_delay(void *ctx, unsigned us)
{
    (void)ctx;
    if (us > DRI1_DMA_WAIT_US) return -EINVAL;
    return hw_delay_us(us, HW_DELAY_STEP_US, dri_io_ready);
}
static bool dri_register(unsigned offset, bool write)
{
    /* The original 5631 DRM unit uses only subsystem/command-DMA controls.
     * Client triangle/state packets go through verified DMA, never this
     * CPU register entry. No GX2/MX/Trio3D grammar is implied. */
    if (state.pci.device != 0x5631) return false;
    if (offset == 0x8588) return !write; /* video DMA completion, never a client control */
    switch (offset) {
    case 0x8504: case 0x850c: case 0x8590: case 0x8594: case 0x8598: case 0x859c:
        return true;
    default: (void)write; return false;
    }
}
static int dri_read32(void *ctx, unsigned offset, uint32_t *value)
{
    (void)ctx;
    if (!value || !dri_register(offset, false)) return -EINVAL;
    int e = dri_io_ready();
    return e ? e : gpuhist_dri_io_read32(state.mapped[C_REGISTERS], REGISTER_BYTES, offset, value);
}
static int dri_write32(void *ctx, unsigned offset, uint32_t value)
{
    (void)ctx;
    if (!dri_register(offset, true)) return -EINVAL;
    int e = dri_io_ready();
    return e ? e : gpuhist_dri_io_write32(state.mapped[C_REGISTERS], REGISTER_BYTES, offset, value);
}
static int dri_idle_sample(void *ctx, bool *complete)
{
    /* DB019-B 15.6.2, 22-1/5, 23-3/5: pointer equality alone only proves
     * command fetch completion. Both FIFOs AND the engine must drain too.
     * Device reads also complete preceding posted writes. No reset/ack. */
    uint32_t video, wp, rp, command, engine;
    int e = dri_read32(ctx, 0x8588, &video);
    if (!e) e = dri_read32(ctx, 0x8594, &wp);
    if (!e) e = dri_read32(ctx, 0x8598, &rp);
    if (!e) e = dri_read32(ctx, 0x850c, &command);
    if (!e) e = dri_read32(ctx, 0x8504, &engine);
    if (!e) e = dri_io_ready();
    if (!e) *complete = !(video & 1u) && (wp & 0xfffcu) == (rp & 0xfffcu) &&
        (command & 0x3c0u) == 0x200u && (engine & 0x3f00u) == 0x3000u;
    return e;
}
static int dri_idle(void *ctx)
{
    return gpuhist_dri_idle_wait(ctx, dri_idle_sample, sv_now, dri_delay);
}
static int dri_port_read8(void *ctx, uint16_t port, uint8_t *value)
{
    (void)ctx;
    if (!value || state.pci.device != 0x5631 || (port != 0x3d4 && port != 0x3d5)) return -EINVAL;
    int e = dri_io_ready();
    if (e) return e;
    *value = inb(port);
    return 0;
}
static int dri_port_write8(void *ctx, uint16_t port, uint8_t value)
{
    (void)ctx;
    if (state.pci.device != 0x5631 || (port != 0x3d4 && port != 0x3d5) ||
        (port == 0x3d4 && value != 0x66)) return -EINVAL;
    int e = dri_io_ready();
    if (e) return e;
    outb(port, value);
    return 0;
}
static int dri_bus_master(void *ctx)
{
    (void)ctx;
    if (dri_cl()) return -EACCES;
    int e = dri_io_ready();
    if (e) return e;
    if (!ciuki_agp_pci_master) return -ENODEV;
    const struct pci_func *p = state.dri_adapter;
    struct ciuki_agp_pci requester = {.bus=p->bus, .dev=p->dev, .fn=p->fn,
        .header_type=p->header_type, .vendor=p->vendor, .device=p->device,
        .sub_vendor=p->sub_vendor, .sub_device=p->sub_device, .class_code=p->class_code,
        .subclass=p->subclass, .prog_if=p->prog_if, .revision=p->revision};
    for (unsigned i = 0; i < 6; ++i) requester.bar[i] = p->bar[i];
    e = ciuki_agp_pci_master(&requester);
    return e ? (e < 0 ? e : -EIO) : dri_io_ready();
}
static int dri_restore2d(void *ctx)
{
    (void)ctx;
    /* Only the retained transaction's last cleanup phase may restore the
     * SAME native screen. All client/native/DRM admission is already gone;
     * the physical mapping and pool remain pinned until both idle proofs. */
    if (!dri_cl() || !dri_op() || !state.dri->restore_pending ||
        state.dri->native_pending || state.dri->server.device || state.dri->device.platform ||
        !state.ddx.screen || state.ddx.lease || !state.ddx.port) return -EBUSY;
    int e = dri_io_ready();
    if (e) return e;
    if (!state.dri->hardware.idle) return -EINVAL;
    e = state.dri->hardware.idle(state.dri->hardware.ctx);
    if (!e) e = dri_io_ready();
    if (!e) {
        state.dri_restore_error = 0;
        state.dri_restoring = true;
        e = s3v_port_restore2d(state.ddx.port);
        state.dri_restoring = false;
        if (state.dri_restore_error) e = state.dri_restore_error;
    }
    if (!e) e = dri_io_ready();
    if (!e) e = state.dri->hardware.idle(state.dri->hardware.ctx);
    if (!e) e = dri_io_ready();
    return e > 0 ? -EIO : e;
}

static int dri_open(const struct gpuhist_dri_owner_config *input)
{
    if (!input) return -EINVAL;
    if (dri_gen() || dri_op()) return -EBUSY;
    struct gpuhist_dri_owner_config c = *input;
    int e = s3virge_dri_live(NULL, c.dma.generation);
    if (e) return e;
    const struct pci_func *p = state.dri_adapter;
    if (p->device != 0x5631) return -EOPNOTSUPP;
    if (!state.native.cpu_safe || c.storage || !c.budget ||
        !c.hardware.pin_resources || !c.hardware.unpin_resources ||
        c.hardware.live != s3virge_dri_live || c.server.generation != c.dma.generation ||
        c.dma.register_token != (void *)state.mapped[C_REGISTERS] ||
        c.dma.register_bytes != REGISTER_BYTES || c.server.register_bytes != REGISTER_BYTES ||
        c.server.registers != state.pci.bar0 + 0x1000000u ||
        c.server.framebuffer != state.pci.bar0 || c.server.framebuffer_bytes != state.vram ||
        c.native.attach != gpuhist_s3v_native_attach || c.native.detach != gpuhist_s3v_native_detach ||
        !gpuhist_s3v_native_matches(c.native.ctx, state.ddx.port, p->device, p->bus, p->dev, p->fn))
        return -EINVAL;
    /* Trusted resource/revoke callbacks retain their original ctx;
     * physical I/O/time/logging always use this driver's retained services. */
    c.hardware.now_us = sv_now;
    c.hardware.delay_us = dri_delay;
    c.hardware.read32 = dri_read32;
    c.hardware.write32 = dri_write32;
    c.hardware.idle = dri_idle;
    c.hardware.log = sv_log;
    c.hardware.port_read8 = dri_port_read8;
    c.hardware.port_write8 = dri_port_write8;
    c.server.bus_master = dri_bus_master;
    c.native.restore2d = dri_restore2d;
    c.family = gpuhist_s3v_owner_family; /* no caller-selected DMA implementation */
    state.native.cpu_safe = false; /* before the first provider/hardware entry */
    if (!state.dri) {
        state.dri = kpages_alloc(sizeof(*state.dri));
        if (!state.dri) { state.native.cpu_safe = true; return -ENOMEM; }
    }
    e = gpuhist_dri_owner_open(state.dri, &c);
    if (!dri_gen()) { /* successful rollback: the record was cleared and unlinked */
        state.native.cpu_safe = true;
        kpages_free(state.dri, sizeof(*state.dri));
        state.dri = NULL;
    }
    return e;
}
int s3virge_dri_open(const struct gpuhist_dri_owner_config *input)
{
    return state.dri_native ? -EBUSY : dri_open(input);
}
int s3virge_dri_open_native(const struct gpuhist_dri_owner_config *input, const struct gpuhist_s3v_layout *layout)
{
    if (!input) return -EINVAL;
    if (state.dri_native || dri_gen() || dri_op()) return -EBUSY;
    /* Snapshot transient inputs before any provider can reuse them. The
     * native preparer has no allocation/provider or hardware side effects. */
    struct gpuhist_dri_owner_config c = *input;
    if (!c.hardware.verify || !c.hardware.revoke ||
        !c.hardware.pin_resources || !c.hardware.unpin_resources) return -EINVAL;
    struct gpuhist_dri_physical p;
    int e = s3virge_dri_describe(&p);
    if (e) return e;
    e = gpuhist_s3v_native_prepare(&p, layout, &state.dri_native);
    if (e) return e < 0 ? e : -EIO;
    c.native = (struct gpuhist_dri_native){.ctx=state.dri_native,
        .attach=gpuhist_s3v_native_attach, .detach=gpuhist_s3v_native_detach};
    e = dri_open(&c);
    if (e && !dri_gen()) {
        int released = gpuhist_s3v_native_release(state.dri_native);
        if (!released) state.dri_native = NULL;
        else state.native.cpu_safe = false; /* retry through named close */
    }
    return e;
}
int s3virge_dri_close(void)
{
    bool retained = dri_gen() != 0 || state.dri_native != NULL;
    int e = state.dri ? gpuhist_dri_owner_close(state.dri) : 0;
    if (!e && state.dri) { kpages_free(state.dri, sizeof(*state.dri)); state.dri = NULL; }
    if (!e && state.dri_native) {
        e = gpuhist_s3v_native_release(state.dri_native);
        if (!e) state.dri_native = NULL;
        else e = e < 0 ? e : -EIO;
    }
    if (!e && retained) {
        state.native.cpu_safe = true; /* restore2d AND native retirement completed */
        state.windowed3d = false;
        e = view_end(); /* round 20: the frontend's CPU view and claim go with the session */
    }
    return e;
}
struct gpuhist_dri_owner *s3virge_dri_current(void)
{
    return dri_gen() && !dri_op() && !dri_cl() &&
        !s3virge_dri_live(NULL, dri_gen()) ? state.dri : NULL;
}
/* ---- fx-gpuhist round 20: the platform entries of the DRM frontend (dri.h, s3v_3d_drm.c) ---- */
#define VIEW_WINDOW_BYTES (4u << 20)
static bool view_idle_proof(int handle, gen_t generation)
{ (void)handle; (void)generation; return !state.dri_native && !dri_gen() && !dri_op(); }
/* Ends the kernel's view of the off-screen planes: the alias first, then the claim once the owner proved idle
 * (called from s3virge_dri_close after the retained owner closed, or by a failed begin). */
static int view_end(void)
{
    if (state.view) {
        vmm_revoke_mmio((void *)state.view, VIEW_WINDOW_BYTES);
        state.view = 0;
    }
    if (state.view_claim >= 0) {
        const struct resource *r = registry_get(state.view_claim);
        int c = r && r->generation == state.view_generation && r->state == RS_CLAIMED ? 0 :
            registry_quiesce(state.view_claim, state.view_generation, view_idle_proof);
        if (!c) c = registry_release(state.view_claim, state.view_generation);
        if (c) return c < 0 ? c : -EIO;
        state.view_claim = -1;
    }
    return 0;
}
int s3virge_3d_view_begin(void)
{
    const struct gpuhist_s3v_3d *s = s3virge_3d_session();
    if (!s || !dri_gen() || dri_cl()) return -ESTALE;
    if (state.view || state.view_claim >= 0) return -EBUSY;
    const struct gpuhist_s3v_layout *l = &s->layout;
    uint32_t bar = (uint32_t)state.pci.bar0;
    uint32_t end = l->texture + l->texture_bytes;
    uint32_t visible = (state.native.fb.size + PAGE_SIZE - 1u) & ~(PAGE_SIZE - 1u);
    uint32_t first = l->back > visible ? l->back : visible; /* below the display's own lease nothing is claimed twice */
    if (end <= l->back || end - l->back > VIEW_WINDOW_BYTES || end > state.vram - PAGE_SIZE || first >= end ||
        !extent(bar + first, end - first)) return -EINVAL;
    int h = registry_claim(RES_MMIO, bar + first, bar + end, "s3virge-3d-vram", false);
    if (h < 0) return h;
    state.view_claim = h;
    state.view_generation = registry_get((unsigned)h)->generation;
    int e = registry_activate(h, state.view_generation);
    if (!e) {
        if (!state.view_window) state.view_window = vmm_reserve_mmio(VIEW_WINDOW_BYTES);
        e = state.view_window ? 0 : -ENOMEM;
    }
    if (!e) {
        /* write combining for the pixel stores of the planes, else one uniform uncached alias when no mixed-type
         * alias of those pages exists; otherwise refused (hardware item in the ledger, as the Riva 128's) */
        uint32_t span = (end - l->back + PAGE_SIZE - 1u) & ~(PAGE_SIZE - 1u);
        void *p = vmm_alias_write_combined(state.view_window, VIEW_WINDOW_BYTES, bar + l->back, span);
        if (!p && vmm_cache_alias_ok(bar + l->back, span, PTE_PCD | PTE_PWT))
            p = vmm_replace_mmio(state.view_window, VIEW_WINDOW_BYTES, bar + l->back, span);
        if (p) { state.view = p; state.view_base = l->back; }
        else e = -EOPNOTSUPP;
    }
    if (e) (void)view_end();
    return e;
}
int s3virge_3d_transfer(unsigned region, unsigned offset, void *buffer, unsigned bytes, bool write)
{
    const struct gpuhist_s3v_3d *s = s3virge_3d_session();
    if (!s || !dri_gen() || dri_cl() || !state.view) return -ESTALE;
    if (state.native.quarantined || state.ddx.lease) return -EIO;
    const struct gpuhist_s3v_layout *l = &s->layout;
    unsigned plane = s->physical.pitch * s->physical.height, base, extent_bytes;
    volatile uint8_t *view;
    switch (region) {
    case 1: base = l->texture; extent_bytes = l->texture_bytes; break;                 /* CIUKI_DRM_TEXTURE */
    case 2: base = 0; extent_bytes = plane; break;                                      /* CIUKI_DRM_FRONT */
    case 3: base = l->back; extent_bytes = plane; break;                                /* CIUKI_DRM_BACK */
    case 4: base = l->depth; extent_bytes = plane; break;                               /* CIUKI_DRM_DEPTH */
    default: return -EINVAL;
    }
    /* a windowed session never reads or writes the screen plane through the CPU: those pixels are the desktop's
     * and other windows' */
    if (region == 2 && s->clip.active) return -EPERM;
    if (!buffer || !bytes || offset > extent_bytes || bytes > extent_bytes - offset) return -EINVAL;
    if (region == 2) {
        if (!state.native.fb.mapped || plane > state.native.fb.size) return -EIO;
        view = state.native.fb.mapped;
    } else {
        if (base < state.view_base || base - state.view_base > VIEW_WINDOW_BYTES ||
            extent_bytes > VIEW_WINDOW_BYTES - (base - state.view_base)) return -EIO;
        view = state.view + (base - state.view_base);
    }
    view += offset;
    uint8_t *data = buffer;
    if (write) { for (unsigned i = 0; i < bytes; i++) view[i] = data[i]; framebuffer_write_drain(); }
    else for (unsigned i = 0; i < bytes; i++) data[i] = view[i];
    return 0;
}
bool s3virge_3d_available(unsigned generation)
{
    const struct video_native *n = &state.native;
    return generation && generation == n->fb.generation && n->ready && n->touched && !n->quarantined && !n->pause &&
        !state.ddx.lease && !display_dos_fullscreen_active() && n->fb.bpp == 16 && state.dri_adapter &&
        state.dri_adapter->device == 0x5631;
}
int s3virge_3d_enter(unsigned generation)
{
    int e = fbdev_render3d_enter(generation);
    if (!e && state.windowed3d && dri_gen()) state.native.cpu_safe = false; /* the engine is the 3D owner's for this request */
    return e;
}
void s3virge_3d_leave(void) { fbdev_render3d_leave(); }
void s3virge_3d_set_windowed(bool on) { state.windowed3d = on; }
/* A windowed request is over: idle, the upstream 2D state back (the retained owner's own restore2d), and the 2D
 * accelerator is the desktop's again until the next request. */
int s3virge_3d_handback2d(void)
{
    if (!state.dri || !dri_gen() || dri_cl() || dri_op()) return -ESTALE;
    int e = dri_restore2d(NULL);
    if (!e) state.native.cpu_safe = true;
    return e;
}
void s3virge_3d_fault(int error) { (void)video_fault(&state.native, "gl3d_stream_failed", error < 0 ? error : -EIO); }

/* A windowed session survives the desktop's own 2D operations (round 20); a full-screen lease does not. */
static int yield_3d(void) { return state.windowed3d ? 0 : s3virge_dri_close(); }
static bool cpu_ready(void *ctx)
{
    if (state.windowed3d && dri_gen() && !dri_op()) return video_cpu_ready(ctx);
    return !state.dri_native && !dri_gen() && !dri_op() && video_cpu_ready(ctx);
}
static int sync_2d(void *ctx)
{
    int e = yield_3d();
    return e ? e : video_sync(ctx);
}

/* ---- resource leases ---- */
static int resident_release(void *);
static bool extent(uint32_t base, uint32_t bytes)
{
    uint64_t end = (uint64_t)base + bytes;
    if (!bytes || end > UINT32_MAX || (base < bootinfo_get()->kernel_end && end > bootinfo_get()->kernel_start)) return false;
    for (unsigned n = 0; n < bootinfo_get()->e820_count; n++) {
        const struct ciuki_e820 *e = &bootinfo_get()->e820[n];
        if (e->type == CBI_E820_RAM && base < e->base + e->length && end > e->base) return false;
    }
    return true;
}
static bool lease_idle(int handle, gen_t generation)
{
    if (state.dri_native || dri_gen() || dri_op()) return false;
    (void)handle; (void)generation;
    /* The SAME retained DRI transaction must already be closed. Only the
     * synchronous 2D aliases remain to be revoked below. */
    for (unsigned i = 0; i < NCLAIMS; i++) if (state.mapped[i]) return false;
    return true;
}
static int release(void)
{
    int closed = s3virge_dri_close();
    if (closed) return closed; /* retain every alias/lease on failed DRI cleanup */
    int resident_error=resident_heap_release(&state.resident,state.native.cpu_safe);
    if(resident_error)return resident_error;
    static const uint32_t sizes[NCLAIMS] = {0, 0, REGISTER_BYTES, PAGE_SIZE, VGA_BYTES};
    int e = 0;
    for (unsigned i = 0; i < NCLAIMS; i++) {
        if (state.mapped[i]) vmm_revoke_mmio((void *)state.mapped[i], sizes[i]);
        state.mapped[i] = 0;
    }
    for (unsigned i = 0; i < NCLAIMS; i++) {
        if (state.claims[i] < 0) continue;
        int r = registry_quiesce(state.claims[i], state.generations[i], lease_idle);
        if (!r) r = registry_release(state.claims[i], state.generations[i]);
        if (r) { (void)registry_quarantine(state.claims[i], state.generations[i]); e = -EIO; }
        state.claims[i] = -1;
    }
    state.acquired = false;
    return e;
}
static int claim(unsigned which, enum res_type type, uint32_t base, uint32_t bytes)
{
    int h = registry_claim(type, base, base + bytes, state.native.id, false);
    if (h < 0) return h;
    state.claims[which] = h;
    state.generations[which] = registry_get((unsigned)h)->generation;
    return registry_activate(h, state.generations[which]);
}
static int window(unsigned which, uint32_t base, uint32_t bytes)
{
    if (state.dri_native || dri_gen() || dri_op()) return -EBUSY;
    if (!state.windows[which]) state.windows[which] = vmm_reserve_mmio(bytes);
    void *at = state.windows[which] ? vmm_replace_mmio(state.windows[which], bytes, base, bytes) : 0;
    if (!at) return -ENOMEM;
    /* The port keeps the addresses across LeaveVT/EnterVT (s3v_port.h). */
    if (at != state.windows[which] && state.ddx.port) virge_ddx_close(&state.ddx);
    state.mapped[which] = at;
    return 0;
}
/* VGA ports as Windows assigns them (3BCh-3BFh is a parallel port), the
 * 64 KiB new-MMIO window at BAR0 + 16 MiB, the last page of video memory
 * (hardware cursor image) when it lies outside the frame, and the legacy
 * A0000h window for the X server's font-plane save and restore. */
static int acquire(const struct fb_device *f, uint32_t frame_bytes)
{
    if (state.acquired) return 0;
    uint32_t bar = (uint32_t)state.pci.bar0;
    int e = claim(C_COLOUR, RES_PORT, CIUKI_VGA_COLOR_FIRST, CIUKI_VGA_COLOR_END - CIUKI_VGA_COLOR_FIRST);
    if (!e) e = claim(C_MONO, RES_PORT, CIUKI_VGA_MONO_FIRST, CIUKI_VGA_MONO_END - CIUKI_VGA_MONO_FIRST);
    if (!e && !extent(bar + 0x1000000u, REGISTER_BYTES)) e = -ENODEV;
    if (!e) e = claim(C_REGISTERS, RES_MMIO, bar + 0x1000000u, REGISTER_BYTES);
    if (!e) e = window(C_REGISTERS, bar + 0x1000000u, REGISTER_BYTES);
    state.cursor_page = false;
    uint32_t page = state.vram - PAGE_SIZE;
    if (!e && state.vram >= PAGE_SIZE && frame_bytes <= page && extent(bar + page, PAGE_SIZE) &&
        !claim(C_CURSOR, RES_MMIO, bar + page, PAGE_SIZE) && !window(C_CURSOR, bar + page, PAGE_SIZE)) state.cursor_page = true;
    else if (!e && state.claims[C_CURSOR] >= 0) e = -EBUSY; /* claimed but not mapped */
    state.vga_window = false;
    if (!e && !claim(C_VGA, RES_MMIO, 0xA0000, VGA_BYTES) && !window(C_VGA, 0xA0000, VGA_BYTES)) state.vga_window = true;
    else if (!e && state.claims[C_VGA] >= 0) e = -EBUSY;
    (void)f;
    if (e) { (void)release(); return e; }
    state.acquired = true;
    return 0;
}

/* ---- platform services of the port ---- */
/* fx-e500cursor round 2: the aperture base of a port that has no mapped
 * page (Option "SWCursor"): reserved, never mapped (aperture_trap.h), so a
 * stray store faults in this module instead of landing in `state`. */
static struct aperture_trap trap;
static int sv_map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{
    (void)ctx;
    if (!state.acquired) return -EIO;
    if (kind == XDDX_MAP_REGISTERS && physical == state.pci.bar0 + 0x1000000u && bytes == REGISTER_BYTES) {
        *out = (void *)state.mapped[C_REGISTERS];
        return 0;
    }
    if (kind == XDDX_MAP_VGA && physical == 0xA0000 && bytes == VGA_BYTES && state.vga_window) {
        *out = (void *)state.mapped[C_VGA];
        return 0;
    }
    if (kind == XDDX_MAP_FRAMEBUFFER && physical == state.pci.bar0) {
        /* The driver dereferences this mapping only for the cursor image in
         * the last 1024 bytes of video memory; that page alone is mapped.
         * The size it probed (CR36) must be the size the leases cover. */
        if (!state.cursor_page) { *out = aperture_trap_base(&trap, bytes); return *out ? 0 : -ENOMEM; } /* Option "SWCursor": never dereferenced */
        if (bytes != state.vram) return -ENODEV;
        *out = (void *)((uintptr_t)state.mapped[C_CURSOR] - (bytes - PAGE_SIZE));
        return 0;
    }
    return -EINVAL;
}
static void sv_unmap(void *ctx, enum xddx_map_kind kind, void *address, uint32_t bytes)
{ (void)ctx; (void)kind; (void)address; (void)bytes; /* leases end in release() */ }
static uint32_t sv_read(void *ctx, uint32_t offset, unsigned width)
{
    (void)ctx;
    if (state.dri_restoring) {
        uint32_t value = UINT32_MAX;
        if (!dri_restore_check())
            state.dri_restore_error = gpuhist_dri_io_native_read(state.mapped[C_REGISTERS],
                REGISTER_BYTES, offset, width, &value);
        return value;
    }
    volatile uint8_t *p = state.mapped[C_REGISTERS];
    if (!p || offset > REGISTER_BYTES - width / 8) return UINT32_MAX;
    return width == 8 ? *(p + offset) : width == 16 ? *(volatile uint16_t *)(p + offset) : *(volatile uint32_t *)(p + offset);
}
static void sv_write(void *ctx, uint32_t offset, unsigned width, uint32_t value)
{
    (void)ctx;
    if (state.dri_restoring) {
        if (!dri_restore_check())
            state.dri_restore_error = gpuhist_dri_io_native_write(state.mapped[C_REGISTERS],
                REGISTER_BYTES, offset, width, value);
        return;
    }
    volatile uint8_t *p = state.mapped[C_REGISTERS];
    if (!p || offset > REGISTER_BYTES - width / 8) return;
    if (width == 8) *(p + offset) = (uint8_t)value;
    else if (width == 16) *(volatile uint16_t *)(p + offset) = (uint16_t)value;
    else *(volatile uint32_t *)(p + offset) = value;
}
static bool port_owned(uint16_t port)
{
    if (state.dri_restoring) {
        if (dri_restore_check()) return false;
        if ((port >= CIUKI_VGA_COLOR_FIRST && port < CIUKI_VGA_COLOR_END) ||
            (port >= CIUKI_VGA_MONO_FIRST && port < CIUKI_VGA_MONO_END)) return true;
        state.dri_restore_error = -EINVAL;
        return false;
    }
    return state.acquired && ((port >= CIUKI_VGA_COLOR_FIRST && port < CIUKI_VGA_COLOR_END) ||
                              (port >= CIUKI_VGA_MONO_FIRST && port < CIUKI_VGA_MONO_END));
}
static uint8_t sv_in(void *ctx, uint16_t port) { (void)ctx; return port_owned(port) ? inb(port) : 0xff; }
static void sv_out(void *ctx, uint16_t port, uint8_t value) { (void)ctx; if (port_owned(port)) outb(port, value); }
/* fx-q3front (class of the Savage LeaveVT -22): upstream usleep(10000) in
 * s3v_accel.c/s3v_driver.c exceeds udelay's 1000 us busy-wait bound, which
 * answers -EINVAL without waiting. Wait the whole interval in steps. */
/* fx-q3audio: a kernel safe point after every step, as upstream usleep()
 * gives the CPU away (ciuki/hw_delay.h, f0-42 R1). */
static void sv_delay(void *ctx, unsigned us)
{
    (void)ctx;
    if (state.dri_restoring) {
        if (!dri_restore_check()) state.dri_restore_error = us > DRI1_DMA_WAIT_US ? -EINVAL :
            hw_delay_us(us, HW_DELAY_STEP_US, dri_restore_check);
        return;
    }
    (void)hw_delay_us(us, HW_DELAY_STEP_US, 0);
}
static uint64_t sv_now(void *ctx)
{
    (void)ctx;
    if (!cpu_tsc_available() || !ktime_tsc_per_ms()) return ktime_ticks() * 1000;
    uint64_t c = ktime_cycles();
    return c / ktime_tsc_per_ms() * 1000 + c % ktime_tsc_per_ms() * 1000 / ktime_tsc_per_ms();
}
static void *sv_alloc(void *ctx, size_t bytes) { (void)ctx; return virge_arena_alloc(&state.arena, bytes); }
static void sv_free(void *ctx, void *p, size_t bytes) { (void)ctx; (void)bytes; virge_arena_free(&state.arena, p); }
static void sv_log(void *ctx, const char *format, va_list args)
{
    (void)ctx; char text[160];
    kvsnprintf(text, sizeof(text), format, args);
    klog("[s3virge] ddx %s", text);
}
/* No video BIOS image service: the driver then skips its BIOS-string
 * heuristics (the MELCO WGP-VG memory clock default; the MX reference clock
 * is guessed from the memory clock PLL either way). */
static const struct xddx_services services = {
    .map=sv_map, .unmap=sv_unmap, .reg_read=sv_read, .reg_write=sv_write,
    .port_in=sv_in, .port_out=sv_out, .delay_us=sv_delay, .now_us=sv_now,
    .alloc=sv_alloc, .free=sv_free, .log=sv_log
};

/* ---- identity ---- */
static const struct display_match matches[] = {
    {0x5333, 0x5631, 3, 255}, {0x5333, 0x883d, 3, 255}, {0x5333, 0x8a01, 3, 255}, {0x5333, 0x8a10, 3, 255},
    {0x5333, 0x8c01, 3, 255}, {0x5333, 0x8c03, 3, 255}, {0x5333, 0x8904, 3, 255}, {0x5333, 0x8a13, 3, 255},
};
static bool probe(const struct pci_func *p)
{
    return p && p->class_code == 3 && virge_ddx_device(p->vendor, p->device) && (p->command & 3) == 3 &&
        !(p->bar[0] & 7) && (p->bar[0] & ~15u);
}
static bool adopt(const struct pci_func *p, const struct fb_device *f)
{
    uint32_t vram = bootinfo_get()->display.vram_bytes;
    if (!probe(p) || (p->bar[0] & ~15u) != f->phys || !vram || vram > 0x1000000 || (vram & (PAGE_SIZE - 1))) return false;
    state.pci = (struct xddx_pci){.vendor = p->vendor, .device = p->device, .revision = p->revision,
        .bar0 = p->bar[0] & ~15u, .primary = true};
    state.vram = vram;
    state.dri_adapter = p;
    state.ddx.services = &services;
    return true;
}
static bool eligible(const struct fb_device *f)
{
    struct video_native *s = &state.native;
    const char *why;
    struct xddx_layout l;
    struct xddx_mode m;
    const struct pci_func *p = display_driver_owner();
    if (display_accel_disabled(&why)) { s->reason = why; return false; }
    if (s->quarantined || s->attempted || !f || !f->mapped || !probe(p)) return false;
    if (!virge_ddx_describe(p->device, f, bootinfo_get()->display.vram_bytes, &l, &m)) { s->reason = "unsupported_format"; return false; }
    return true;
}

/* ---- 2D and cursor ---- */
static int outcome(struct video_native *s, int e, const char *what)
{
    if (!e) { s->operations++; return 0; }
    if (e == -EOPNOTSUPP || e == -EINVAL) return -EOPNOTSUPP; /* nothing was submitted */
    return video_fault(s, what, e);
}
static uint32_t offscreen(void *ctx,uint32_t *first)
{
    struct video_native *s=ctx;
    if(!s->ready || s->quarantined || !state.ddx.port)return 0;
    const bool published=resident_heap_live(&state.resident);
    uint32_t end=resident_heap_rows(&state.resident,first);
    if(end && s3v_port_resident_rows(state.ddx.port,end)) {
        /* fx-gpuedges E2: a heap the DDX accepted at an earlier query may hold the scanout (flip): it goes
         * back only through resident_release (sync, display homed to row 0, retrace, then the release), as
         * upstream homes the frame before off-screen memory returns (xorg-server 1.7.7 xf86DGA.c
         * xf86SetDGAMode: SetMode(NULL) -> AdjustFrame before EnableDisableFBAccess(TRUE)); a give-back
         * that cannot be proved quarantines the claim (never offered or reused). A heap claimed by this
         * query and refused at once was never published: released as before. */
        if(!published)(void)resident_heap_release(&state.resident,s->cpu_safe);
        else if(resident_release(ctx))(void)resident_heap_release(&state.resident,false);
        if(first)*first=0;
        return 0;
    }
    return end;
}
static bool resident_rect(const struct video_native *s,const struct fb_rect *r)
{
    return r && r->x>=0 && r->y>=0 && r->width>0 && r->height>0 &&
        (uint64_t)(uint32_t)r->x+(uint32_t)r->width<=s->fb.width &&
        resident_heap_band(&state.resident,r->y,r->height,s->fb.height);
}
static uint8_t *offscreen_cpu(void *ctx,uint32_t *first,uint32_t *end,uint32_t *pitch)
{
    if(!offscreen(ctx,first))return NULL;
    return resident_heap_cpu(&state.resident,first,end,pitch);
}
static int write_rect(void *ctx,const struct fb_rect *dst,const struct fb_rect *clip,const void *rows,uint32_t stride)
{
    struct video_native *s=ctx;
    if(!s->ready || s->quarantined)return -EIO;
    if(!rows || !resident_rect(s,dst) || !resident_rect(s,clip) ||
        clip->x<dst->x || clip->y<dst->y ||
        (uint64_t)(uint32_t)clip->x+(uint32_t)clip->width>(uint32_t)dst->x+(uint32_t)dst->width ||
        (uint64_t)(uint32_t)clip->y+(uint32_t)clip->height>(uint32_t)dst->y+(uint32_t)dst->height ||
        stride<(uint64_t)(uint32_t)dst->width*(s->fb.bpp/8))return -EOPNOTSUPP;
    const uint8_t *source=(const uint8_t *)rows+(size_t)(clip->y-dst->y)*stride+(size_t)(clip->x-dst->x)*(s->fb.bpp/8);
    return outcome(s,s3v_port_image(state.ddx.port,clip->x,clip->y,clip->width,clip->height,source,stride,3),"engine_timeout");
}
static int wait_vblank(void *ctx)
{
    struct video_native *s=ctx;
    return s->ready && !s->quarantined ? s3v_port_wait_vblank(state.ddx.port):-EOPNOTSUPP;
}
static void panic_home(void *ctx)
{ (void)ctx; s3v_port_home(state.ddx.port); }
static int flip(void *ctx,uint32_t row,bool wait)
{
    struct video_native *s=ctx;
    if(!s->ready || s->quarantined)return -EIO;
    if(row && (!resident_heap_band(&state.resident,(int32_t)row,(int32_t)s->fb.height,0) ||
        ((uint64_t)row*s->fb.pitch&7u)))return -EINVAL;
    int e=s3v_port_adjust_frame(state.ddx.port,row);
    return !e && wait ? wait_vblank(ctx):e;
}
static int resident_release(void *ctx)
{
    struct video_native *s=ctx;
    if(!resident_heap_live(&state.resident))return 0;
    int e=video_sync(s);
    if(!e)e=s3v_port_adjust_frame(state.ddx.port,0);
    if(!e)e=wait_vblank(ctx);
    if(!e)e=s3v_port_resident_rows(state.ddx.port,0);
    return e ? e:resident_heap_release(&state.resident,s->cpu_safe);
}
static int fill(void *ctx, const struct fb_rect *r, uint32_t colour)
{
    int closed = yield_3d();
    if (closed) return closed;

    struct video_native *s = ctx;
    if (!s->ready || s->quarantined) return -EIO;
    if(!resident_rect(s,r))return -EOPNOTSUPP;
    return outcome(s, s3v_port_fill(state.ddx.port,r->x,r->y,r->width,r->height,colour), "engine_timeout");
}
static int copy(void *ctx, const struct fb_rect *r, int32_t x, int32_t y)
{
    int closed = yield_3d();
    if (closed) return closed;

    struct video_native *s = ctx;
    if (!s->ready || s->quarantined) return -EIO;
    struct fb_rect dst={x,y,r?r->width:0,r?r->height:0};
    if(!resident_rect(s,r) || !resident_rect(s,&dst))return -EOPNOTSUPP;
    return outcome(s, s3v_port_copy(state.ddx.port,r->x,r->y,x,y,r->width,r->height), "engine_timeout");
}
static int pattern(void *ctx, const struct fb_rect *r, const uint8_t bits[8], uint32_t fg, uint32_t bg)
{
    int closed = yield_3d();
    if (closed) return closed;

    struct video_native *s = ctx;
    if (!s->ready || s->quarantined) return -EIO;
    return outcome(s, virge_ddx_pattern(&state.ddx, r, bits, fg, bg), "engine_timeout");
}
static int cursor_set(void *ctx, const struct accel_cursor *c)
{
    int closed = yield_3d();
    if (closed) return closed;

    struct video_native *s = ctx;
    if (!s->cursor_available) return -EOPNOTSUPP;
    if (!s->ready || s->quarantined) return -EIO;
    int e = virge_ddx_cursor_set(&state.ddx, c);
    s->shape = !e;
    return e;
}
static int cursor_move(void *ctx, int32_t x, int32_t y)
{
    int closed = yield_3d();
    if (closed) return closed;

    struct video_native *s = ctx;
    if (!s->cursor_available) return -EOPNOTSUPP;
    if (!s->ready || s->quarantined) return -EIO;
    return virge_ddx_cursor_move(&state.ddx, x, y);
}
static int cursor_show(void *ctx, bool show)
{
    int closed = yield_3d();
    if (closed) return closed;

    struct video_native *s = ctx;
    if (!s->cursor_available) return -EOPNOTSUPP;
    if (show && (!s->ready || s->quarantined)) return -EIO;
    return virge_ddx_cursor_show(&state.ddx, show);
}
static int dpms(void *ctx, int mode)
{
    int closed = yield_3d();
    if (closed) return closed;

    struct video_native *s = ctx;
    if (!s->ready || s->quarantined) return -EOPNOTSUPP;
    return virge_ddx_dpms(&state.ddx, mode);
}
static unsigned capabilities(void *ctx)
{
    struct video_native *s = ctx;
    return s->ready && !s->quarantined ? virge_ddx_capabilities(&state.ddx) : 0;
}
static int idle(struct video_native *s)
{
    int closed = yield_3d();
    if (closed) return closed;

    (void)s;
    if (!state.ddx.screen) return virge_ddx_quiet(&state.ddx) || state.ddx.lease ? 0 : -EIO;
    return virge_ddx_sync(&state.ddx) ? -EIO : 0;
}
static int hide(struct video_native *s)
{
    int closed = yield_3d();
    if (closed) return closed;
    (void)s;
    return virge_ddx_cursor_show(&state.ddx, false);
}
/* video_stop, after the idle proof and the hidden cursor: LeaveVT gives the
 * firmware's mode back before any other owner touches the adapter. */
static int restore(struct video_native *s)
{
    int closed = s3virge_dri_close();
    if (closed) return closed;
    (void)s;
    return virge_ddx_stop(&state.ddx);
}
static int stop(void *ctx)
{
    int stopped = s3virge_3d_drm_stop(); /* round 20: the DRM client and its service end first */
    if (stopped) { quarantine("gl3d_drm_stop_failed"); return stopped; }
    int closed = s3virge_dri_close();
    if (closed) return closed;

    struct video_native *s = ctx;
    int e = resident_release(s);
    if(e)return e;
    e = video_stop(s);
    if (e) return e;
    if (!state.ddx.lease) e = release();
    /* A healthy stop (mode change, exclusive lease) may be followed by a new
     * activation with its own marker; a quarantine may not. */
    if (!e && !s->quarantined) s->attempted = s->armed = false;
    return e;
}
/* Activation reference: every offered primitive against swdib on a saved
 * 16x16 block, then the cursor register path. Trio3D fills exercise the
 * port's hardware image seed and copy composition here too. */
static int probe_pixels(void *ctx)
{
    struct video_native *s = ctx;
    const unsigned bytes = s->fb.bpp / 8, pitch = 16 * bytes;
    uint8_t saved[16 * 16 * 3], reference[sizeof(saved)];
    struct fb_device ref = s->fb;
    ref.width = ref.height = 16; ref.pitch = pitch; ref.size = 16 * pitch; ref.mapped = reference;
    int e = video_sync(s);
    if (e) return e;
    for (unsigned y = 0; y < 16; y++) memcpy(saved + y * pitch, s->fb.mapped + y * s->fb.pitch, pitch);
    memcpy(reference, saved, ref.size);
    unsigned passed = 0;
    for (unsigned op = 0; op < 5 && !e; op++) {
        struct fb_rect r = {0, 0, 16, 16};
        if (op < 2) {
            if (op) r = (struct fb_rect){0, 0, 6, 6};
            uint32_t c = swdib_pack(&s->fb, op ? 0xce7312 : 0x39a6e7);
            e = s->ops.fill_rect(s, &r, c);
            if (!e) swdib_fill(&ref, &r, c);
        } else if (op < 4) {
            r = (struct fb_rect){op == 2 ? 0 : 4, op == 2 ? 0 : 4, 12, 12};
            int dst = op == 2 ? 4 : 0;
            e = s->ops.copy_rect(s, &r, dst, dst);
            if (!e) swdib_copy(&ref, &r, dst, dst);
        } else {
            const uint8_t bits[8] = {0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81};
            uint32_t fg = swdib_pack(&s->fb, 0x57ad23), bg = swdib_pack(&s->fb, 0xcc318a);
            e = s->ops.pattern_rect(s, &r, bits, fg, bg);
            if (!e) swdib_pattern(&ref, &r, bits, fg, bg);
        }
        if (e == -EOPNOTSUPP) { e = 0; continue; }
        if (!e) e = video_sync(s);
        if (!e) for (unsigned y = 0; y < 16; y++)
            if (memcmp(reference + y * pitch, s->fb.mapped + y * s->fb.pitch, pitch)) { video_pixel_mismatch(); break; }
        if (!e) passed++;
    }
    if (!e && !passed) e = -EOPNOTSUPP;
    if (!e && s->cursor_available) e = video_cursor_test(&s->ops, ktime_ticks() + 100, NULL, NULL);
    int quiet = video_sync(s);
    if (!quiet && s->cpu_safe) {
        for (unsigned y = 0; y < 16; y++) memcpy(s->fb.mapped + y * s->fb.pitch, saved + y * pitch, pitch);
        s->io.drain(s->io.ctx);
    }
    if (e || quiet) return video_fault(s, "native_comparison_failed", e ? e : quiet);
    s->operations = 0;
    s->pending_record = true; s->reason = "active";
    return 0;
}
static const struct accel_ops *start(const struct fb_device *f, struct vfs *vfs)
{
    (void)vfs;
    struct video_native *s = &state.native;
    const struct pci_func *p = display_driver_owner(), *proved = 0;
    const struct display_driver *table[] = {&s3virge_driver};
    const char *why;
    struct xddx_layout l;
    struct xddx_mode m;
    if (state.dri_native || dri_gen() || dri_op() || display_accel_disabled(&why) || s->quarantined || !s->armed || !f || f != fbdev_get() || !f->mapped || !probe(p) ||
        !virge_ddx_describe(p->device, f, bootinfo_get()->display.vram_bytes, &l, &m) ||
        display_driver_select(f, table, 1, &proved) != &s3virge_driver || p != proved || !adopt(p, f)) return 0;
    s->fb = *f; s->cpu_safe = true; s->reason = "transport_refused"; s->pending_record = true;
    /* lowmem2: the X server records live in NORMAL pages taken now, before
     * any lease or register access; without them the firmware path stays. */
    if (virge_arena_reserve(&state.arena)) {
        s->reason = "arena_no_memory";
        klog("[s3virge] start result=%d reason=arena_no_memory fallback=firmware", -ENOMEM);
        return 0;
    }
    if (acquire(f, f->size)) { virge_arena_trim(&state.arena); return 0; }
    state.pci.primary = state.vga_window; /* without the A0000h window: mode-only save, as for a secondary head */
    video_hardware_io(s, (void *)state.mapped[C_REGISTERS]);
    s->idle = idle; s->hide = hide; s->restore = restore;
    s->ops = (struct accel_ops){.ctx = s, .sync = sync_2d, .copy_rect = copy, .fill_rect = fill, .pattern_rect = pattern,
        .cursor_set = cursor_set, .cursor_move = cursor_move, .cursor_show = cursor_show, .stop = stop,
        .capabilities = capabilities, .cpu_ready = cpu_ready, .set_pause = video_pause, .dpms = dpms,
        .offscreen=offscreen,.offscreen_cpu=offscreen_cpu,.write_rect=write_rect,.flip=flip,.wait_vblank=wait_vblank,
        .panic_home=panic_home,.resident_release=resident_release};
    aperture_trap_clear_refusal(&trap);
    int e = virge_ddx_start(&state.ddx, &state.pci, f, state.vram, state.cursor_page);
    /* fx-followups7 (e500cursor L2): a refused trap reservation is named. */
    const char *start_reason = e ? aperture_trap_reason(&trap, state.ddx.reason ? state.ddx.reason : "none")
                                 : state.ddx.reason ? state.ddx.reason : "none";
    klog("[s3virge] start result=%d reason=%s mode=%ux%ux%u pitch=%u cursor_page=%u vga_window=%u arena_peak=%u trap_refused=%u",
         e, start_reason, f->width, f->height, f->bpp, f->pitch,
         (unsigned)state.cursor_page, (unsigned)state.vga_window, state.arena.peak, aperture_trap_refused(&trap));
    if (e) {
        /* The port left the adapter in the firmware's mode (a refused mode
         * never reached it; a failed ScreenInit was undone by LeaveVT). Only
         * an engine that stopped answering leaves an unproved state. */
        if (e == -ETIMEDOUT) { s->touched = true; (void)video_fault(s, "engine_timeout", e); return 0; }
        s->reason = aperture_trap_reason(&trap, state.ddx.reason ? state.ddx.reason : "mode_refused");
        (void)release();
        virge_arena_trim(&state.arena); /* lowmem2: no live port block, no backing */
        s->attempted = s->armed = false;
        return 0;
    }
    resident_heap_init(&state.resident,f,state.vram-PAGE_SIZE,2048,s->id);
    unsigned caps = virge_ddx_capabilities(&state.ddx);
    s->cursor_available = caps & 2;
    s->touched = true; s->ready = true;
    if (!(caps & 1) || fbdev_accel_probe(f, probe_pixels, s)) {
        /* Not quarantined: no usable primitive. Give the firmware mode back. */
        if (!s->quarantined && !stop(s)) s->reason = "no_primitive";
        return 0;
    }
    return &s->ops;
}
static const struct accel_ops *fallback(void)
{
    struct video_native *s = &state.native;
    if (!s->touched) return 0;
    (void)video_sync(s);
    return &s->ops;
}
static int begin(struct vfs *v) { return video_marker_begin(&state.native, v); }
static int end(struct vfs *v) { return video_marker_end(&state.native, v); }
static int failed(struct vfs *v) { return video_marker_failed(&state.native, v); }
static void record(void)
{
    struct video_native *s = &state.native;
    if (s->pending_record) {
        s->pending_record = false;
        struct s3v_info info;
        s3v_port_info(state.ddx.port, &info);
        klog("[accel] driver=%s ready=%u quarantined=%u cpu_ready=%u reason=%s ops=%llu engine_timeouts=%u retrace_timeouts=%u",
             s->id, s->ready, s->quarantined, s->cpu_safe, s->reason, s->operations, info.engine_timeouts, info.retrace_timeouts);
    }
}
static void quarantine(const char *why) { (void)video_fault(&state.native, why, -EIO); }
static bool summary(bool *r, bool *u, const char **why) { return video_summary(&state.native, r, u, why); }
static void snapshot(struct ciuki_accel_info *out) { video_snapshot(&state.native, out); out->capabilities = capabilities(&state.native); }

/* ---- application modes: the display service's mode-provider transaction ----
 * The shell screen's engine is stopped (LeaveVT) before begin; the service restores
 * and repaints the shell screen after end. The four legacy VBE tuples (640x480 and
 * 800x600 at 8 and 16 bpp) are VESA DMT modes of the driver's default list. */
#define NATIVE_STRIKES 3u
static unsigned strikes;
static const struct pci_func *adapter;
static void *linear_window;
static volatile uint8_t *linear;
static uint32_t linear_phys;
static uint16_t linear_mode;
static int frame_handle;
static gen_t frame_generation;
static bool published, restore_failed;

static const struct pci_func *single_adapter(void)
{
    const struct pci_func *found = 0;
    unsigned displays = 0;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (p && p->class_code == 3) { displays++; found = p; }
    }
    return displays == 1 && probe(found) ? found : 0;
}
static bool mode_adapter(const struct pci_func *p) { return probe(p); }
static bool supported(const struct fb_device *f, uint16_t mode)
{
    const struct dos_video_mode *m = dos_video_mode(mode);
    const struct pci_func *p = single_adapter();
    struct xddx_layout l;
    struct xddx_mode want;
    uint32_t vram = bootinfo_get()->display.vram_bytes;
    return strikes < NATIVE_STRIKES && !state.native.quarantined && dos_video_native_legacy(mode) && m && p &&
        f && f->present && (p->bar[0] & ~15u) == f->phys && f->size >= DOS_VBE_LEGACY_BYTES && vram && vram <= 0x1000000 &&
        !(vram & (PAGE_SIZE - 1)) && virge_ddx_app_mode(p->device, m->width, m->height, m->bpp, m->pitch, vram, &l, &want);
}
static int prepare(const struct fb_device *f, uint16_t mode)
{
    int stopped = s3virge_3d_drm_stop(); /* round 20: the DRM client and its service end first */
    if (stopped) { quarantine("gl3d_drm_stop_failed"); return stopped; }
    int closed = s3virge_dri_close();
    if (closed) return closed;
    if (!supported(f, mode)) return -EOPNOTSUPP;
    if (state.ddx.lease || linear) return -EBUSY;
    adapter = single_adapter();
    linear_phys = f->phys;
    frame_handle = f->handle; frame_generation = f->generation;
    if (!linear_window) linear_window = vmm_reserve_mmio(DOS_VBE_LEGACY_BYTES);
    return linear_window ? 0 : -ENOMEM;
}
static bool frame_leased(void)
{
    /* fbdev_change_begin stopped the engine, revoked the screen aliases and
     * proved this lease idle; it is borrowed for the transaction only. */
    const struct resource *r = registry_get(frame_handle);
    return r && r->generation == frame_generation && r->state == RS_QUIESCING && r->type == RES_MMIO &&
        r->start == linear_phys && r->end - linear_phys >= DOS_VBE_LEGACY_BYTES;
}
static int enter(uint16_t mode)
{
    int stopped = s3virge_3d_drm_stop(); /* round 20: the DRM client and its service end first */
    if (stopped) { quarantine("gl3d_drm_stop_failed"); return stopped; }
    int closed = s3virge_dri_close();
    if (closed) return closed;
    const struct dos_video_mode *m = dos_video_mode(mode);
    if (!m || !adapter) return -EOPNOTSUPP;
    state.pci = (struct xddx_pci){.vendor = adapter->vendor, .device = adapter->device, .revision = adapter->revision,
        .bar0 = adapter->bar[0] & ~15u, .primary = true};
    state.vram = bootinfo_get()->display.vram_bytes;
    state.ddx.services = &services;
    if (virge_arena_reserve(&state.arena)) {
        klog("[display] native_s3virge phase=enter mode=%x result=%d reason=arena_no_memory", mode, -ENOMEM);
        return -ENOMEM;
    }
    int e = acquire(0, DOS_VBE_LEGACY_BYTES);
    if (e) {
        virge_arena_trim(&state.arena);
        return e == -EINVAL ? -EOPNOTSUPP : e; /* an overlapping owner: the firmware path decides */
    }
    state.pci.primary = state.vga_window;
    e = virge_ddx_lease_begin(&state.ddx, &state.pci, m->width, m->height, m->bpp, m->pitch, state.vram, state.cursor_page);
    if (e) virge_arena_trim(&state.arena);
    klog("[display] native_s3virge phase=enter mode=%x result=%d", mode, e);
    return e;
}
static int provider_begin(uint16_t mode)
{
    int closed = s3virge_dri_close();
    if (closed) return closed;
    linear_mode = 0; published = false; restore_failed = false;
    if (strikes >= NATIVE_STRIKES) return -EOPNOTSUPP;
    if (!adapter || !linear_window || state.ddx.lease || state.ddx.screen) return -EBUSY;
    int e = display_fullscreen_checkpoint("native-claim", 0);
    if (e) return e;
    if (!frame_leased()) return -EIO;
    e = enter(mode);
    if (e) {
        if (e != -EOPNOTSUPP) strikes++;
        return e; /* display_fullscreen_end owns the rollback (provider end) */
    }
    linear = vmm_replace_framebuffer(linear_window, DOS_VBE_LEGACY_BYTES, linear_phys, DOS_VBE_LEGACY_BYTES);
    if (!linear) return -ENOMEM;
    linear_mode = mode;
    return 0;
}
static int provider_set_mode(uint16_t mode)
{
    if (published) {
        /* fx-modeseam round 2: adopt only the presenter's next change lease of the frame fbdev
         * committed after this publication (fbdev_change_begin: not presented, quiescing, a new
         * claim); any other call is refused with no side effect. */
        const struct fb_device *f=fbdev_get();
        if (!f || f->present || f->phys!=linear_phys || (f->handle==frame_handle && f->generation==frame_generation))
            return -EIO;
        int kept_handle=frame_handle; gen_t kept_generation=frame_generation;
        frame_handle=f->handle; frame_generation=f->generation;
        if (!frame_leased()) { frame_handle=kept_handle; frame_generation=kept_generation; return -EIO; }
        published=false;
    }
    if (!state.ddx.lease || published) return -EIO;
    if (!dos_video_native_legacy(mode)) return -EOPNOTSUPP;
    if (!frame_leased()) return -EIO;
    linear_mode = 0;
    int e = enter(mode); /* SwitchMode inside one layout, else CloseScreen + ScreenInit */
    if (e) { if (e != -EOPNOTSUPP) strikes++; return e; }
    if (!linear) linear=vmm_replace_framebuffer(linear_window,DOS_VBE_LEGACY_BYTES,linear_phys,DOS_VBE_LEGACY_BYTES);
    if (!linear) return -ENOMEM;
    linear_mode = mode;
    return 0;
}
static int provider_end(void)
{
    int closed = s3virge_dri_close();
    if (closed) return closed;
    linear_mode = 0;
    if (linear) vmm_revoke_mmio((void *)linear, DOS_VBE_LEGACY_BYTES);
    linear = 0;
    if (!state.ddx.lease && !state.acquired) return 0; /* begin never reached the adapter */
    int e = 0;
    if (state.ddx.lease) {
        /* After a published mode the engine's stop released the leases. */
        e = acquire(0, DOS_VBE_LEGACY_BYTES);
        if (!e) e = virge_ddx_lease_end(&state.ddx); /* LeaveVT: the shell screen's firmware mode */
    }
    klog("[display] native_s3virge phase=restore result=%d", e);
    restore_failed = e != 0;
    int released = release();
    return e ? e : released;
}
static void provider_complete(bool recovered)
{
    if (restore_failed && !recovered) strikes++;
    if (!recovered) return;
    restore_failed = false; published = false;
}
static int provider_write(uint32_t offset, const void *data, uint32_t bytes)
{
    if (!linear || offset > DOS_VBE_LEGACY_BYTES || bytes > DOS_VBE_LEGACY_BYTES - offset) return -EIO;
    const uint8_t *p = data;
    for (unsigned i = 0; i < bytes; i++) linear[offset + i] = p[i];
    return 0;
}
static int provider_lfb(struct display_lfb *out)
{
    const struct dos_video_mode *m = dos_video_mode(linear_mode);
    if (!out || !m || !linear || !frame_leased() || (linear_phys & (PAGE_SIZE - 1))) return -EOPNOTSUPP;
    uint32_t cache = 0;
    if (!vmm_cache_alias_ok(linear_phys, DOS_VBE_LEGACY_BYTES, cache)) {
        cache = PTE_PCD | PTE_PWT;
        if (!vmm_cache_alias_ok(linear_phys, DOS_VBE_LEGACY_BYTES, cache)) return -EOPNOTSUPP;
    }
    *out = (struct display_lfb){.physical = linear_phys, .bytes = DOS_VBE_LEGACY_BYTES, .pitch = m->pitch,
        .width = m->width, .height = m->height, .bpp = m->bpp, .cache_flags = cache, .mapped = linear};
    return 0;
}
static int provider_publish(struct fb_device *out)
{
    int closed = s3virge_dri_close();
    if (closed) return closed;
    const struct dos_video_mode *m = dos_video_mode(linear_mode);
    struct display_lfb lfb;
    if (!out || !m || m->bpp != 16 || provider_lfb(&lfb)) return -EOPNOTSUPP;
    *out = (struct fb_device){.phys = lfb.physical, .size = m->pitch * m->height, .pitch = m->pitch,
        .width = m->width, .height = m->height, .bpp = m->bpp, .red_size = 5, .red_pos = 11,
        .green_size = 6, .green_pos = 5, .blue_size = 5, .mode_id = m->number};
    vmm_revoke_mmio((void *)linear, DOS_VBE_LEGACY_BYTES);
    linear = 0;
    published = true;
    /* fbdev claims the layout next; the engine's start takes the leases again. */
    return release();
}
static const struct display_mode_provider modes = {
    .supported=supported, .prepare=prepare, .begin=provider_begin,
    .write=provider_write, .end=provider_end, .complete=provider_complete,
    .lfb=provider_lfb, .publish=provider_publish,
    .indexed_dac_bits=6, /* S3VScreenInit: xf86HandleColormaps(pScreen, 256, 6, ...) */
    .set_mode=provider_set_mode
};

/* fx-kmod K2 (KM3, KM10.5, section 11): S3.CKM's exit (s3legacy_module_exit) returns the
 * ViRGE's kernel MMIO windows reserved once per load: registers, cursor page and
 * VGA window of window(), and the DOS full-screen window of prepare(). The settled
 * stop revoked the aliases; an unsettled one stays QUARANTINED and never reaches exit. */
void s3virge_module_release(void)
{
    static const uint32_t sizes[NCLAIMS] = {0, 0, REGISTER_BYTES, PAGE_SIZE, VGA_BYTES};
    if (state.dri_native || dri_gen() || dri_op() || state.acquired || state.ddx.lease || state.ddx.screen || linear) return;
    resident_heap_destroy(&state.resident);
    for (unsigned i = 0; i < NCLAIMS; i++) {
        if (state.windows[i] && sizes[i]) vmm_release_mmio(state.windows[i], sizes[i]);
        state.windows[i] = 0;
    }
    if (linear_window) vmm_release_mmio(linear_window, DOS_VBE_LEGACY_BYTES);
    linear_window = 0;
    aperture_trap_release(&trap);
}
/* fx-gpuhist round 20: the ViRGE's hardware 3D is the Mesa 6.5.3 client on the historical DRI1 owner, behind the
 * shared DRM transport (s3v_3d_drm.c: backend, drm_driver 20, client authentication by the display lease,
 * copied streams and transfers, verified swap). */
static const struct render3d_family render_family = {
    .status = R3D_UNQUALIFIED, .potential_units = 1, .potential_texture_size = 256,
    .backend = s3virge_3d_backend
};
const struct display_driver s3virge_driver = {
    .id = "s3virge", .name = "S3 ViRGE",
    .attempt_files = {"accel.cfg", "accel-s3virge.cfg"},
    .matches = matches, .match_count = ARRAY_SIZE(matches), .framebuffer_bar = 0,
    .probe = probe, .eligible = eligible, .start = start, .fallback = fallback,
    .attempt_begin = begin, .attempt_end = end, .attempt_failed = failed, .record = record,
    .quarantine = quarantine, .summary = summary, .snapshot = snapshot,
    .modes = &modes, .mode_adapter = mode_adapter, .cursor_test = video_cursor_test,
    .render3d = &render_family,
};
