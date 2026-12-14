/* Trident Blade/CyberBlade platform glue for xf86-video-trident 1.4.0.
 * The DDX owns all mode/engine/cursor/DPMS sequences. This layer owns
 * resource generations, mappings, activation, fallback and DOS handoff.
 * SPDX-License-Identifier: GPL-2.0-only */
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
#include "../native.h"
#include "../resident_heap.h"
#include "../aperture_trap.h"
#include "ddx.h"
#include "../pixel_diagnostic.h"
#include "../historical/dri_owner.h"
#include "../historical/dri_io.h"
#include "../historical/dri_idle.h"
#include "dri.h"
#include "../historical/trident_submit.h"
#include <ciuki/fbdev.h>
#include <ciuki/mtrr.h>
#include <ciuki/task.h>
#include "../render3d.h"
#include <ciuki/agp.h>
#include <ciuki/system_settings.h>
#include "../../../fs/vfs.h"
#include "../../../fs/vfs_table_pages.h"
#include "../historical/trident_3d_owner.h"
#include "../historical/trident_xp_dma.h"
#include "trident_3d_drm.h"

enum { C_COLOUR, C_MONO, C_REGISTERS, C_CURSOR, C_VGA, C_VRAM, NCLAIMS };
#define REGISTER_BYTES 0x20000u
#define VGA_BYTES 0x10000u
static struct trident {
    struct video_native native;
    struct gpuhist_dri_owner *dri; /* same immovable transaction through failed close: a NORMAL page run (fx-bootmap: 25 KiB, not image storage), freed only after close succeeded */
    void *dri_native; /* this CKM's reserved native record, also before attach */
    const struct pci_func *dri_adapter;
    struct trident_ddx ddx;
    struct trident_arena arena;
    struct xddx_pci pci;
    struct resident_heap resident;
    uint32_t vram;
    int claims[NCLAIMS];
    gen_t generations[NCLAIMS];
    void *windows[NCLAIMS];
    volatile uint8_t *mapped[NCLAIMS];
    bool acquired, cursor_page, vga_window;
    /* fx-e500cursor round 2: the aperture offset of the mapped cursor page
     * (the CursorOffset trident_dac.c computes), and a cursor refused because
     * the port's own image was found outside that page. */
    uint32_t cursor_page_offset;
    bool cursor_refused;
    unsigned cursor_refusals;
    bool dri_restoring;
    int dri_restore_error; /* upstream void I/O/delay services latch failure */
    /* fx-tridentxp round 3: the DRM frontend's CPU view of the session's off-screen VRAM (texture heap, back and
     * depth planes) and its exclusive claim (trident_3d_view_begin), and the windowed-session flag. */
    int view_claim;            /* valid while view_claimed */
    gen_t view_generation;
    void *view_window;
    volatile uint8_t *view;
    uint32_t view_base, view_bytes;
    bool windowed3d, view_claimed;
} state = {
    .native = {.id = "trident", .name = "Trident Blade / CyberBlade", .marker = "trident.cfg",
               .reason = "pending", .cpu_safe = true},
    .claims = {-1, -1, -1, -1, -1, -1},
};
static inline unsigned dri_gen(void) { return state.dri ? state.dri->generation : 0; }
static inline bool dri_op(void) { return state.dri && state.dri->operating; }
static inline bool dri_cl(void) { return state.dri && state.dri->closing; }
extern const struct display_driver trident_blade_driver;

/* Private DRI entry under the existing display reservation. The frontend
 * supplies measured budget and full D5/alias providers (plus full idle on
 * XP); the physical driver binds i1 completion, I/O and 2D restoration. */
int trident_dri_live(void *ctx, unsigned generation)
{
    (void)ctx;
    const struct pci_func *p = display_driver_owner();
    const struct fb_device *f = fbdev_get();
    if (!generation || generation != state.generations[C_REGISTERS] ||
        !state.acquired || state.claims[C_COLOUR] < 0 || state.claims[C_MONO] < 0 ||
        state.claims[C_REGISTERS] < 0 || !state.mapped[C_REGISTERS] || !state.ddx.port ||
        !state.ddx.screen || state.ddx.lease || trident_port_fault(state.ddx.port) || !state.native.ready ||
        state.native.quarantined || !state.native.touched || state.native.pause || display_dos_fullscreen_active() ||
        !p || p != state.dri_adapter || p->vendor != state.pci.vendor ||
        p->device != state.pci.device || (p->command & 3u) != 3u ||
        (p->bar[0] & ~15u) != state.pci.bar0 || (p->bar[1] & ~15u) != state.pci.bar[1] ||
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
int trident_dri_describe(struct gpuhist_dri_physical *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (state.dri_native || dri_gen() || dri_op()) return -EBUSY;
    int e = trident_dri_live(NULL, state.generations[C_REGISTERS]);
    if (e) return e;
    const struct pci_func *p = state.dri_adapter;
    *out = (struct gpuhist_dri_physical){.port = state.ddx.port,
        .register_token = (void *)state.mapped[C_REGISTERS], .generation = state.generations[C_REGISTERS],
        .registers = state.pci.bar[1], .register_bytes = REGISTER_BYTES,
        .framebuffer = (uint32_t)state.pci.bar0, .framebuffer_bytes = state.vram,
        .visible_bytes = state.native.fb.size, .width = state.native.fb.width, .height = state.native.fb.height,
        .pitch = state.native.fb.pitch, .bpp = state.native.fb.bpp,
        .device = p->device, .bus = p->bus, .slot = p->dev, .function = p->fn, .revision = p->revision};
    return 0;
}
unsigned trident_dri_green_bits(void) { return state.native.fb.green_size; }
/* Original module access uses the SAME retained physical mapping. During
 * cleanup admission is closed, but the outer owner still retains its UC map
 * and leases even after registry generation loss. No new work is admitted
 * by this cleanup authority. These callbacks never call outer stop/close. */
static uint64_t sv_now(void *ctx);
static void sv_log(void *ctx, const char *format, va_list args);
static void quarantine(const char *why);
static int claim(unsigned which, enum res_type type, uint32_t base, uint32_t bytes);
static int dri_io_ready(void)
{
    if (!dri_gen() || !state.acquired || !state.mapped[C_REGISTERS] ||
        dri_gen() != state.generations[C_REGISTERS]) return -EACCES;
    return dri_cl() ? 0 : trident_dri_live(NULL, dri_gen());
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
    /* Exact packet registers from the independent D5 decoders; status is
     * read-only. Blade-engine IDs share the i1 grammar (fx-tridentxp round 2);
     * the XP engine (9910, 8820) runs its command-DMA grammar from a granted
     * bus-master buffer (round 3): only the vendor's kick and idle registers
     * (tridxp.dll D:0x86510, D:0x862f0) plus the recovered MMIO record of the
     * 9910. XP4/XP5 have no admitted grammar. */
    const bool blade = gpuhist_trident_blade_engine(state.pci.device);
    const bool xp = gpuhist_trident_xp_engine(state.pci.device);
    if (!blade && !xp) return false;
    if (!write) {
        if (xp) return offset == 0x2370 || offset == 0x2800;
        if (offset == 0x2120) return true;
        /* VT8601A i1 only (northbridge command list/AGP channels). Read-only
         * completion/mode observations; none of these registers is exposed
         * as a submission control. */
        return state.pci.device == 0x8500 && (offset == 0x2300 || offset == 0x2368 ||
            offset == 0x236c || offset == 0x2370 || offset == 0x23b0);
    }
    if (blade) {
        /* The sequential vertex window (0x2140 up, three vertices of at most
         * seven words) plus exactly the scene-grammar state registers of the
         * independent decoder (trident_verify.c): setup attribute/type,
         * destination, Z, texture control/colour/boundary and level bases. */
        if (offset >= 0x2140 && offset <= 0x2194 && !(offset & 3u)) return true;
        if (offset >= 0x21dc && offset <= 0x21fc && !(offset & 3u)) return true;
        /* fx-tridentxp round 4: the fill's corners (0x2108/0x210c, X.Org blade_xaa.c) for glClear; the
         * foreground 0x2160 and the style 0x216c lie inside the window above. */
        return offset == 0x21b8 || offset == 0x2130 || offset == 0x213c ||
               offset == 0x21d8 || offset == 0x21a0 || offset == 0x21a4 || offset == 0x21ac ||
               offset == 0x2108 || offset == 0x210c;
    }
    switch (offset) {
    case 0x236c: case 0x234c: case 0x2350: case 0x2354: case 0x2368:   /* the vendor's DMA kick */
        return true;
    case 0x2c00: case 0x2c04: case 0x2c24: case 0x2c28:
    case 0x2c50: case 0x2c54: case 0x2c80: case 0x2c84: case 0x2c94:
    case 0x2818: case 0x281c: case 0x2820: case 0x2824: case 0x2828: case 0x282c:
        return state.pci.device == 0x9910;
    default: return false;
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
    /* VT8601A pp.59,62-64,113. Direct CPU submission supports no command
     * lists/AGP channel. Never disable/reset an enabled queue to fake idle.
     * Include block-write busy (bit 26), absent from upstream BLADEBUSY. */
    if (gpuhist_trident_xp_engine(state.pci.device)) return -EOPNOTSUPP; /* XP: dri_idle, vendor sequence */
    if (!gpuhist_trident_blade_engine(state.pci.device)) return -EOPNOTSUPP;
    uint32_t list, channels, channel2, pci, agp, engine;
    if (state.pci.device != 0x8500) {
        /* The other Blade-engine chips carry no VT8601A northbridge queue.
         * Idle is Trident's own test (trid3d.dll 0x51bd0, fx-tridentxp
         * round 2): engine status bits 31-27 and 23 clear. */
        int e = dri_read32(ctx, 0x2120, &engine);
        if (!e) e = dri_io_ready();
        if (!e) *complete = !(engine & 0xf8800000u);
        return e;
    }
    int e = dri_read32(ctx, 0x23b0, &list);
    if (!e) e = dri_read32(ctx, 0x2368, &channels);
    if (!e) e = dri_read32(ctx, 0x236c, &channel2);
    if (e) return e;
    if ((list & 0xc0000000u) || (channels & 0x00090001u) || (channel2 & 0x18u))
        return -EOPNOTSUPP;
    e = dri_read32(ctx, 0x2300, &pci);
    if (!e) e = dri_read32(ctx, 0x2370, &agp);
    if (!e) e = dri_read32(ctx, 0x2120, &engine);
    if (!e) e = dri_io_ready();
    if (!e) *complete = !(pci & 6u) && !(agp & 0x00010101u) && !(engine & 0xfe800000u);
    return e;
}
static int xp_read(void *ctx, unsigned offset, uint32_t *value)
{
    int e = dri_read32(ctx, offset, value);
    return e ? e : dri_io_ready();
}
static uint64_t xp_now(void *ctx) { return sv_now(ctx); }
static int dri_idle(void *ctx)
{
    if (gpuhist_trident_xp_engine(state.pci.device)) {
        /* tridxp.dll D:0x862f0/0x863c0 (fx-tridentxp round 3): DMA engine not busy and five idle engine
         * reads, then the FIFO drained; bounded by the DRI wait. */
        const struct gpuhist_trident_xp_io io = {.ctx = ctx, .read32 = xp_read, .now_us = xp_now};
        int e = gpuhist_trident_xp_idle(&io, DRI1_DMA_WAIT_US);
        return e == -ETIMEDOUT ? -EBUSY : e;
    }
    return gpuhist_dri_idle_wait(ctx, dri_idle_sample, sv_now, dri_delay);
}
/* XP command DMA (round 3): the engine reads the granted DRI1 buffers as a PCI bus master. The shared AGP/PCI
 * service enables bus mastering on the requester, as the S3 ViRGE owner does. */
static int dri_bus_master(void *ctx)
{
    (void)ctx;
    if (dri_cl()) return -EACCES;
    int e = dri_io_ready();
    if (e) return e;
    if (!gpuhist_trident_xp_engine(state.pci.device)) return -EOPNOTSUPP;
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
        e = trident_port_restore2d(state.ddx.port);
        state.dri_restoring = false;
        if (state.dri_restore_error) e = state.dri_restore_error;
    }
    if (!e) e = dri_io_ready();
    if (!e) e = state.dri->hardware.idle(state.dri->hardware.ctx);
    if (!e) e = dri_io_ready();
    return e > 0 ? -EIO : e;
}

/* ---- fx-tridentxp round 3: the platform entries of the DRM frontend (dri.h, trident_3d_drm.c) -----------------
 * One Trident owner for every 3D chip: the retained DRI1 transaction of fx-gpuhist round 18 (dri_session.c,
 * historical/trident_3d_owner.c). The frontend runs its requests inside the presenter section; these entries
 * give it the kernel's CPU view of the off-screen planes (the client has no mapping of the VRAM), the swap
 * (a bounded CPU copy of the back plane into the screen or the window's boxes), the 2D hand-back of a windowed
 * request and the fault. The separate i1 session of round 1 (i1_3d.c) is retired. */
#define VIEW_WINDOW_BYTES (8u << 20)
static bool extent(uint32_t base, uint32_t bytes);
static bool view_idle_proof(int handle, gen_t generation)
{ (void)handle; (void)generation; return !state.dri_native && !dri_gen() && !dri_op(); }
static int view_end(void)
{
    if (state.view) {
        vmm_revoke_mmio((void *)state.view, VIEW_WINDOW_BYTES);
        state.view = 0;
        state.view_bytes = 0;
    }
    if (state.view_claimed) {
        const struct resource *r = registry_get(state.view_claim);
        int c = r && r->generation == state.view_generation && r->state == RS_CLAIMED ? 0 :
            registry_quiesce(state.view_claim, state.view_generation, view_idle_proof);
        if (!c) c = registry_release(state.view_claim, state.view_generation);
        if (c) return c < 0 ? c : -EIO;
        state.view_claimed = false;
    }
    return 0;
}
int trident_3d_view_begin(void)
{
    const struct gpuhist_trident_3d *s = trident_3d_session();
    if (!s || !dri_gen() || dri_cl()) return -ESTALE;
    if (state.view || state.view_claimed) return -EBUSY;
    const struct gpuhist_trident_layout *l = &s->layout;
    const uint32_t bar = (uint32_t)state.pci.bar0;
    const uint32_t visible = (state.native.fb.size + PAGE_SIZE - 1u) & ~(PAGE_SIZE - 1u);
    const uint32_t start = l->texture_bytes ? l->texture : (l->back & ~(PAGE_SIZE - 1u));
    const uint32_t end = l->depth + l->buffer_bytes;   /* = range - 4096: the last page is never lent */
    const uint32_t first = start > visible ? start : visible;
    if (end <= start || end - start > VIEW_WINDOW_BYTES || end > state.vram - PAGE_SIZE || first >= end ||
        !extent(bar + first, end - first)) return -EINVAL;
    int h = registry_claim(RES_MMIO, bar + first, bar + end, "trident-3d-vram", false);
    if (h < 0) return h;
    state.view_claim = h;
    state.view_claimed = true;
    state.view_generation = registry_get((unsigned)h)->generation;
    int e = registry_activate(h, state.view_generation);
    if (!e) {
        if (!state.view_window) state.view_window = vmm_reserve_mmio(VIEW_WINDOW_BYTES);
        e = state.view_window ? 0 : -ENOMEM;
    }
    if (!e) {
        /* write-combined like the scanout alias, else one uniform uncached alias when no mixed-type alias of
         * those pages exists; otherwise refused (hardware item in the ledger, as the Riva 128's) */
        uint32_t span = (end - start + PAGE_SIZE - 1u) & ~(PAGE_SIZE - 1u);
        void *p = vmm_alias_write_combined(state.view_window, VIEW_WINDOW_BYTES, bar + start, span);
        if (!p && vmm_cache_alias_ok(bar + start, span, PTE_PCD | PTE_PWT))
            p = vmm_replace_mmio(state.view_window, VIEW_WINDOW_BYTES, bar + start, span);
        if (p) { state.view = p; state.view_base = start; state.view_bytes = end - start; }
        else e = -EOPNOTSUPP;
    }
    if (e) (void)view_end();
    return e;
}
/* The kernel's CPU access to a region of the session: 1 texture heap, 2 front (the display's own mapping),
 * 3 back, 4 depth (CIUKI_DRM_*); offsets relative to the region, bounded copies. */
static volatile uint8_t *region_view(const struct gpuhist_trident_3d *s, unsigned region, unsigned *bytes)
{
    const struct gpuhist_trident_layout *l = &s->layout;
    unsigned base;
    switch (region) {
    case 1: base = l->texture; *bytes = l->texture_bytes; break;
    case 2:
        *bytes = s->physical.pitch * s->physical.height;
        return state.native.fb.mapped && *bytes <= state.native.fb.size ? state.native.fb.mapped : 0;
    case 3: base = l->back; *bytes = l->buffer_bytes; break;
    case 4: base = l->depth; *bytes = l->buffer_bytes; break;
    default: return 0;
    }
    if (!*bytes || !state.view || base < state.view_base || base - state.view_base > state.view_bytes ||
        *bytes > state.view_bytes - (base - state.view_base)) return 0;
    return state.view + (base - state.view_base);
}
int trident_3d_transfer(unsigned region, unsigned offset, void *buffer, unsigned bytes, bool write)
{
    const struct gpuhist_trident_3d *s = trident_3d_session();
    if (!s || !dri_gen() || dri_cl() || !state.view) return -ESTALE;
    if (state.native.quarantined || state.ddx.lease) return -EIO;
    /* a windowed session never reads or writes the screen plane through the CPU: those pixels are the
     * desktop's and other windows' */
    if (region == 2 && s->clip.active) return -EPERM;
    unsigned extent_bytes = 0;
    volatile uint8_t *view = region_view(s, region, &extent_bytes);
    if (!view) return region >= 1 && region <= 4 ? -EIO : -EINVAL;
    if (!buffer || !bytes || offset > extent_bytes || bytes > extent_bytes - offset) return -EINVAL;
    view += offset;
    uint8_t *data = buffer;
    /* fx-gpumerge round 2: 32-bit accesses where both sides and the length are aligned, as trident_3d_swap copies
     * (the converted swap reads every back-plane row through here, trident_3d_drm.c swap_converted) */
    if (!(((uintptr_t)view | (uintptr_t)data | bytes) & 3u)) {
        if (write) {
            for (unsigned i = 0; i < bytes; i += 4) { uint32_t v; memcpy(&v, data + i, 4); *(volatile uint32_t *)(view + i) = v; }
            framebuffer_write_drain();
        } else
            for (unsigned i = 0; i < bytes; i += 4) { uint32_t v = *(volatile const uint32_t *)(view + i); memcpy(data + i, &v, 4); }
        return 0;
    }
    if (write) { for (unsigned i = 0; i < bytes; i++) view[i] = data[i]; framebuffer_write_drain(); }
    else for (unsigned i = 0; i < bytes; i++) data[i] = view[i];
    return 0;
}
/* The swap: the back plane's pixels into the screen, through the kernel's two views, after the engine drained
 * (the caller proved idle). Full screen: the whole plane (count 0). A window: each visible box, the back plane
 * holding the drawable at its origin (ox, oy are the window's screen position). Rows are copied as 32-bit words
 * where aligned. The screen is the display owner's own mapping; nothing outside the boxes is written. */
int trident_3d_swap(const int32_t (*boxes)[4], unsigned count, int32_t ox, int32_t oy)
{
    const struct gpuhist_trident_3d *s = trident_3d_session();
    if (!s || !dri_gen() || dri_cl() || !state.view) return -ESTALE;
    if (state.native.quarantined || state.ddx.lease) return -EIO;
    unsigned front_bytes = 0, back_bytes = 0;
    volatile uint8_t *front = region_view(s, 2, &front_bytes), *back = region_view(s, 3, &back_bytes);
    if (!front || !back) return -EIO;
    const unsigned pitch = s->layout.pitch, cpp = s->layout.cpp, w = s->physical.width, h = s->physical.height;
    const int32_t whole[1][4] = {{0, 0, (int32_t)w, (int32_t)h}};
    if (!boxes) { boxes = whole; count = 1; ox = oy = 0; }
    for (unsigned i = 0; i < count; ++i) {
        int32_t x1 = boxes[i][0], y1 = boxes[i][1], x2 = boxes[i][2], y2 = boxes[i][3];
        if (x1 < 0 || y1 < 0 || x2 > (int32_t)w || y2 > (int32_t)h || x1 >= x2 || y1 >= y2 ||
            x1 < ox || y1 < oy) return -EINVAL;
        for (int32_t y = y1; y < y2; ++y) {
            volatile uint8_t *dst = front + (size_t)y * pitch + (size_t)x1 * cpp;
            volatile uint8_t *src = back + (size_t)(y - oy) * pitch + (size_t)(x1 - ox) * cpp;
            unsigned bytes = (unsigned)(x2 - x1) * cpp;
            if (!(((uintptr_t)dst | (uintptr_t)src | bytes) & 3u))
                for (unsigned k = 0; k < bytes; k += 4)
                    *(volatile uint32_t *)(dst + k) = *(volatile const uint32_t *)(src + k);
            else for (unsigned k = 0; k < bytes; ++k) dst[k] = src[k];
        }
    }
    framebuffer_write_drain();
    return 0;
}
bool trident_3d_available(unsigned generation)
{
    const struct video_native *n = &state.native;
    return generation && generation == n->fb.generation && n->ready && n->touched && !n->quarantined && !n->pause &&
        !state.ddx.lease && !display_dos_fullscreen_active() && (n->fb.bpp == 16 || n->fb.bpp == 32) &&
        state.dri_adapter && (gpuhist_trident_blade_engine(state.dri_adapter->device) ||
                              gpuhist_trident_xp_engine(state.dri_adapter->device));
}
int trident_3d_enter(unsigned generation)
{
    int e = fbdev_render3d_enter(generation);
    if (!e && state.windowed3d && dri_gen()) state.native.cpu_safe = false; /* the engine is the 3D owner's now */
    return e;
}
void trident_3d_leave(void) { fbdev_render3d_leave(); }
void trident_3d_set_windowed(bool on) { state.windowed3d = on; }
/* A windowed request is over: idle, the upstream 2D re-arm (trident_port_restore2d, as the owner's close ends
 * with), idle again, and the 2D accelerator is the desktop's until the next request. */
int trident_3d_handback2d(void)
{
    if (!state.dri || !dri_gen() || dri_cl() || dri_op()) return -ESTALE;
    if (!state.ddx.screen || state.ddx.lease || !state.ddx.port || !state.dri->hardware.idle) return -EBUSY;
    int e = state.dri->hardware.idle(state.dri->hardware.ctx);
    if (!e) e = dri_io_ready();
    if (!e) {
        state.dri_restore_error = 0;
        state.dri_restoring = true;
        e = trident_port_restore2d(state.ddx.port);
        state.dri_restoring = false;
        if (state.dri_restore_error) e = state.dri_restore_error;
    }
    if (!e) e = state.dri->hardware.idle(state.dri->hardware.ctx);
    if (!e) e = dri_io_ready();
    if (!e) state.native.cpu_safe = true;
    return e > 0 ? -EIO : e;
}
void trident_3d_fault(int error) { (void)video_fault(&state.native, "gl3d_stream_failed", error < 0 ? error : -EIO); }
/* A windowed session survives the desktop's own 2D operations; a full-screen lease does not. */
static int yield_3d(void) { return state.windowed3d ? 0 : trident_dri_close(); }

/* ---- the durable 3D attempt marker (fx-tridentxp round 3, round-1 carry-over) ---------------------------------
 * As the Riva 128's (riva128/driver.c): a hang of the chip inside a 3D stream must not be retried by the next
 * boot. The marker is its own keyed file in the SETTINGS folder (accel-3d-trident-1023-<device>.cfg, declared in
 * attempt_files with the 3D-only mask bit as every other 3D family's; the 2D owner's trident.cfg is separate),
 * written before the first 3D open and cleared after the session was handed back. File I/O never runs under the
 * display reservation: the frontend calls these outside the presenter section, and a marker a close could not
 * clear (the presenter was held) is owed to attempt_retire. A marker left by an earlier boot blocks 3D for this
 * boot (previous_attempt); 2D keeps running. */
#define GL3D_MARKER_LEAF "accel-3d-trident-1023-%04x.cfg"
static struct vfs *gl3d_vfs;
static bool gl3d_marker, gl3d_blocked;
static const char *gl3d_reason = "none";
static int gl3d_marker_io(struct vfs *vfs, bool clear, bool *previous)
{
    if (!vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    char leaf[40], marker_file[80];
    if (ksnprintf(leaf, sizeof(leaf), GL3D_MARKER_LEAF, state.pci.device) >= (int)sizeof(leaf) ||
        !system_settings_path(marker_file, sizeof(marker_file), "C:", leaf)) return -EINVAL;
    static struct vfs_table *table; /* lowmem2: NORMAL pages while open (vfs_table_pages.h); worker-only */
    int e = vfs_table_open(vfs, &table, 2);
    if (e) return e;
    struct fat_entry entry;
    if (!clear) {
        e = vfs_stat(table, marker_file, &entry);
        if (!e && entry.size) { *previous = true; goto done; }
        if (e && e != -FS_ENOENT) goto done;
        e = 0;
    }
    if (vfs->volumes[2]->readonly) { e = -FS_EROFS; goto done; }
    int fd = vfs_open(table, marker_file, VFS_WRITE | VFS_CREATE, VFS_DENY_ALL, 0);
    if (fd < 0) { e = fd; goto done; }
    if (clear) e = vfs_truncate(table, fd, 0);
    else {
        char data[48] = "driver=trident\npci=1023:0000\nstate=3d\n";
        static const char hex[] = "0123456789abcdef";
        for (unsigned i = 0; i < 4; ++i) data[24 + i] = hex[(state.pci.device >> (12 - 4 * i)) & 15u];
        size_t length = strlen(data), written = 0;
        e = vfs_write(table, fd, data, length, &written);
        if (!e && written != length) e = -FS_EIO;
    }
    if (!e) e = vfs_commit(table, fd);
    int closed = vfs_close(table, fd);
    if (!e) e = closed;
done:
    vfs_table_close(&table);
    return e;
}
int trident_3d_attempt_begin(void)
{
    if (gl3d_marker) return 0;                          /* still owed from an earlier session: it stays armed */
    if (gl3d_blocked) return -EOPNOTSUPP;
    if (!gl3d_vfs) return -ENODEV;
    bool previous = false;
    int e = gl3d_marker_io(gl3d_vfs, false, &previous);
    if (e || previous) {
        gl3d_blocked = true;
        gl3d_reason = previous ? "previous_attempt" : "marker_unavailable";
        klog("[gl3d] driver=trident result=blocked reason=%s", gl3d_reason);
        return e ? e : -EIO;
    }
    gl3d_marker = true;
    return 0;
}
int trident_3d_attempt_end(void)
{
    if (!gl3d_marker) return 0;
    if (dri_gen() || state.native.quarantined) return -EBUSY;   /* a live or quarantined session keeps it */
    bool previous = false;
    int e = gl3d_marker_io(gl3d_vfs, true, &previous);
    if (!e) gl3d_marker = false;
    return e;
}
/* attempt_retire (display_driver.h): the owed marker of a session a mode change or a client's death closed while
 * the presenter was held. A quarantined engine keeps it (a cold retained attempt). */
static int trident_attempt_retire(struct vfs *vfs)
{
    (void)vfs;
    if (!gl3d_marker || dri_gen() || state.native.quarantined) return 0;
    return trident_3d_attempt_end();
}

static int dri_open(const struct gpuhist_dri_owner_config *input)
{
    if (!input) return -EINVAL;
    if (dri_gen() || dri_op()) return -EBUSY;
    struct gpuhist_dri_owner_config c = *input;
    int e = trident_dri_live(NULL, c.dma.generation);
    if (e) return e;
    const struct pci_func *p = state.dri_adapter;
    if (!gpuhist_trident_blade_engine(p->device) && !gpuhist_trident_xp_engine(p->device)) return -EOPNOTSUPP;
    if (!state.native.cpu_safe || c.storage || !c.budget ||
        !c.hardware.pin_resources || !c.hardware.unpin_resources ||
        c.hardware.live != trident_dri_live || c.server.generation != c.dma.generation ||
        c.dma.register_token != (void *)state.mapped[C_REGISTERS] ||
        c.dma.register_bytes != REGISTER_BYTES || c.server.register_bytes != REGISTER_BYTES ||
        c.server.registers != state.pci.bar[1] ||
        c.server.framebuffer != state.pci.bar0 || c.server.framebuffer_bytes != state.vram ||
        c.native.attach != gpuhist_trident_native_attach || c.native.detach != gpuhist_trident_native_detach ||
        !gpuhist_trident_native_matches(c.native.ctx, state.ddx.port, p->device, p->bus, p->dev, p->fn))
        return -EINVAL;
    /* Trusted resource/revoke (and XP idle) keep their original ctx;
     * physical I/O/time/logging always use this driver's retained services. */
    c.hardware.now_us = sv_now;
    c.hardware.delay_us = dri_delay;
    c.hardware.read32 = dri_read32;
    c.hardware.write32 = dri_write32;
    c.hardware.idle = dri_idle; /* Blade: VT8601A/vendor status; XP: the vendor's DMA idle (round 3) */
    c.hardware.log = sv_log;
    c.hardware.port_read8 = NULL;
    c.hardware.port_write8 = NULL;
    /* Blade: CPU-register submission, no DMA master; XP: the engine reads the granted buffers (round 3) */
    c.server.bus_master = gpuhist_trident_xp_engine(p->device) ? dri_bus_master : NULL;
    c.native.restore2d = dri_restore2d;
    c.family = gpuhist_trident_owner_family; /* no caller-selected DMA implementation */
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
int trident_dri_open(const struct gpuhist_dri_owner_config *input)
{
    return state.dri_native ? -EBUSY : dri_open(input);
}
int trident_dri_open_native(const struct gpuhist_dri_owner_config *input)
{
    if (!input) return -EINVAL;
    if (state.dri_native || dri_gen() || dri_op()) return -EBUSY;
    /* Snapshot transient inputs before any provider can reuse them. The
     * native preparer has no allocation/provider or hardware side effects. */
    struct gpuhist_dri_owner_config c = *input;
    if (!c.hardware.verify || !c.hardware.revoke ||
        !c.hardware.pin_resources || !c.hardware.unpin_resources) return -EINVAL;
    struct gpuhist_dri_physical p;
    int e = trident_dri_describe(&p);
    if (e) return e;
    e = gpuhist_trident_native_prepare(&p, &state.dri_native);
    if (e) return e < 0 ? e : -EIO;
    c.native = (struct gpuhist_dri_native){.ctx=state.dri_native,
        .attach=gpuhist_trident_native_attach, .detach=gpuhist_trident_native_detach};
    e = dri_open(&c);
    if (e && !dri_gen()) {
        int released = gpuhist_trident_native_release(state.dri_native);
        if (!released) state.dri_native = NULL;
        else state.native.cpu_safe = false; /* retry through named close */
    }
    return e;
}
int trident_dri_close(void)
{
    bool retained = dri_gen() != 0 || state.dri_native != NULL;
    int e = state.dri ? gpuhist_dri_owner_close(state.dri) : 0;
    if (!e && state.dri) { kpages_free(state.dri, sizeof(*state.dri)); state.dri = NULL; }
    if (!e && state.dri_native) {
        e = gpuhist_trident_native_release(state.dri_native);
        if (!e) state.dri_native = NULL;
        else e = e < 0 ? e : -EIO;
    }
    if (!e && retained) {
        state.native.cpu_safe = true; /* restore2d AND native retirement completed */
        state.windowed3d = false;
    }
    if (!e) e = view_end(); /* round 3: the frontend's CPU view and claim go with the session */
    return e;
}
struct gpuhist_dri_owner *trident_dri_current(void)
{
    return dri_gen() && !dri_op() && !dri_cl() &&
        !trident_dri_live(NULL, dri_gen()) ? state.dri : NULL;
}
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


static int resident_release(void *);
static bool extent(uint32_t base, uint32_t bytes)
{
    uint64_t end = (uint64_t)base + bytes;
    if (!bytes || end > UINT32_MAX || (base < bootinfo_get()->kernel_end && end > bootinfo_get()->kernel_start)) return false;
    for (unsigned n = 0; n < bootinfo_get()->e820_count; n++) {
        const struct ciuki_e820 *e = &bootinfo_get()->e820[n];
        if (e->type == CBI_E820_RAM && (e->length > UINT64_MAX-e->base || (base < e->base + e->length && end > e->base))) return false;
    }
    return true;
}
static bool lease_idle(int handle, gen_t generation)
{
    if (state.dri_native || dri_gen() || dri_op()) return false;
    (void)handle; (void)generation;

    for (unsigned i = 0; i < NCLAIMS; i++) if (state.mapped[i]) return false;
    return true;
}
static int release(void)
{
    int closed = trident_dri_close();
    if (closed) return closed; /* retain every alias/lease on failed DRI cleanup */
    /* A latched DDX fault is not an idle proof. Retain the rejecting owner
     * and all aliases/leases until reboot rather than lend an unsafe engine. */
    if ((state.ddx.port && trident_port_fault(state.ddx.port)) ||
        (state.native.touched && !state.native.cpu_safe)) return -EIO;
    int resident_error=resident_heap_release(&state.resident,state.native.cpu_safe);
    if(resident_error)return resident_error;
    static const uint32_t sizes[NCLAIMS] = {0, 0, REGISTER_BYTES, PAGE_SIZE, VGA_BYTES, 0};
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

    if (at != state.windows[which] && state.ddx.port) trident_ddx_close(&state.ddx);
    state.mapped[which] = at;
    return 0;
}

static int acquire(const struct fb_device *f, uint32_t frame_bytes)
{
    if (state.acquired) return 0;
    uint32_t bar = (uint32_t)state.pci.bar0;
    int e = claim(C_COLOUR, RES_PORT, CIUKI_VGA_COLOR_FIRST, CIUKI_VGA_COLOR_END - CIUKI_VGA_COLOR_FIRST);
    if (!e) e = claim(C_MONO, RES_PORT, CIUKI_VGA_MONO_FIRST, CIUKI_VGA_MONO_END - CIUKI_VGA_MONO_FIRST);
    if (!e && !extent((uint32_t)state.pci.bar[1], REGISTER_BYTES)) e = -ENODEV;
    if (!e) e = claim(C_REGISTERS, RES_MMIO, (uint32_t)state.pci.bar[1], REGISTER_BYTES);
    if (!e) e = window(C_REGISTERS, (uint32_t)state.pci.bar[1], REGISTER_BYTES);
    state.cursor_page = false;
    uint32_t page = state.vram - PAGE_SIZE;
    if (state.pci.device == 0x9880 && page >= 0x3ff000u) page = 0x3fe000u;
    if (!e && state.vram >= PAGE_SIZE && frame_bytes <= page && extent(bar + page, PAGE_SIZE) &&
        !claim(C_CURSOR, RES_MMIO, bar + page, PAGE_SIZE) && !window(C_CURSOR, bar + page, PAGE_SIZE)) {
        state.cursor_page = true; state.cursor_page_offset = page;
    }
    else if (!e && state.claims[C_CURSOR] >= 0) e = -EBUSY;
    state.vga_window = false;
    if (!e) e = claim(C_VGA, RES_MMIO, 0xA0000, VGA_BYTES);
    if (!e) e = window(C_VGA, 0xA0000, VGA_BYTES);
    state.vga_window = !e; /* Primary adapter: fonts must be restorable for DOS. */
    (void)f;
    if (e) { (void)release(); return e; }
    state.acquired = true;
    return 0;
}

/* fx-e500cursor round 2: the aperture base of a port that has no mapped
 * page (Option "SWCursor"): reserved, never mapped (aperture_trap.h), so a
 * stray store faults in this module instead of landing in `state`. */
static struct aperture_trap trap;
static int sv_map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{
    (void)ctx;
    if (!state.acquired || !registry_valid(state.claims[C_REGISTERS], state.generations[C_REGISTERS])) return -EIO;
    if (kind == XDDX_MAP_REGISTERS && physical == state.pci.bar[1] && (bytes == REGISTER_BYTES || bytes == 0x10000u)) {
        *out = (void *)state.mapped[C_REGISTERS];
        return 0;
    }
    if (kind == XDDX_MAP_VGA && physical == 0xA0000 && bytes == VGA_BYTES && state.vga_window) {
        *out = (void *)state.mapped[C_VGA];
        return 0;
    }
    if (kind == XDDX_MAP_FRAMEBUFFER && physical == state.pci.bar0) {

        if (!state.cursor_page) { *out = aperture_trap_base(&trap, bytes); return *out ? 0 : -ENOMEM; } /* Option "SWCursor": never dereferenced */
        if (bytes != state.vram) return -ENODEV;
        *out = (void *)((uintptr_t)state.mapped[C_CURSOR] - state.cursor_page_offset);
        return 0;
    }
    return -EINVAL;
}
/* fx-e500cursor round 2 (class rule of the Mach64 fix): the port's own
 * cursor image, FbBase + CursorOffset where TridentLoadCursorImage stores
 * 1 KiB (trident_dac.c TridentHWCursorInit/TridentLoadCursorImage), must be
 * the page this driver mapped. 0: consistent, or no hardware cursor (Option
 * "SWCursor": the port never dereferences the aperture). */
static const char *cursor_mismatch(const struct trident_info *info)
{
    if (!info->hw_cursor) return 0;
    if (!state.cursor_page || !state.mapped[C_CURSOR]) return "unmapped";
    if (info->cursor_offset != state.cursor_page_offset) return "offset";
    if ((const volatile uint8_t *)info->cursor_image != state.mapped[C_CURSOR]) return "outside_page";
    return 0;
}
/* A refusal is a record, never a store: the hardware cursor stays off. */
static void cursor_refuse(const char *why, const struct trident_info *info)
{
    state.cursor_refused = true;
    state.native.cursor_available = false;
    if (state.cursor_refusals++ < 4)
        klog("[trident] cursor refused reason=%s ddx_offset=%x ddx_image=%x mapped_offset=%x page=%x video_ram=%uK vram=%u",
             why, info->cursor_offset, (unsigned)(uintptr_t)info->cursor_image, state.cursor_page_offset,
             (unsigned)(uintptr_t)state.mapped[C_CURSOR], info->video_ram_kb, state.vram);
}
/* Before every image upload. */
static bool cursor_guard(void)
{
    if (state.cursor_refused) return false;
    struct trident_info info;
    trident_port_info(state.ddx.port, &info);
    const char *why = cursor_mismatch(&info);
    if (why) cursor_refuse(why, &info);
    return !why;
}
static void sv_unmap(void *ctx, enum xddx_map_kind kind, void *address, uint32_t bytes)
{ (void)ctx; (void)kind; (void)address; (void)bytes;  }
struct mmio16 { uint16_t value; } __attribute__((packed));
struct mmio32 { uint32_t value; } __attribute__((packed));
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
    if (!p || !state.acquired || !registry_valid(state.claims[C_REGISTERS], state.generations[C_REGISTERS]) ||
        (width != 8 && width != 16 && width != 32) || offset > REGISTER_BYTES - width / 8) return UINT32_MAX;
    return width == 8 ? *(p + offset) : width == 16 ? ((volatile struct mmio16 *)(p + offset))->value : ((volatile struct mmio32 *)(p + offset))->value;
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
    if (!p || !state.acquired || !registry_valid(state.claims[C_REGISTERS], state.generations[C_REGISTERS]) ||
        (width != 8 && width != 16 && width != 32) || offset > REGISTER_BYTES - width / 8) return;
    if (width == 8) *(p + offset) = (uint8_t)value;
    else if (width == 16) ((volatile struct mmio16 *)(p + offset))->value = (uint16_t)value;
    else ((volatile struct mmio32 *)(p + offset))->value = value;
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
    return state.acquired && ((port >= CIUKI_VGA_COLOR_FIRST && port < CIUKI_VGA_COLOR_END &&
        registry_valid(state.claims[C_COLOUR], state.generations[C_COLOUR])) ||
        (port >= CIUKI_VGA_MONO_FIRST && port < CIUKI_VGA_MONO_END &&
        registry_valid(state.claims[C_MONO], state.generations[C_MONO])));
}
static uint8_t sv_in(void *ctx, uint16_t port) { (void)ctx; return port_owned(port) ? inb(port) : 0xff; }
static void sv_out(void *ctx, uint16_t port, uint8_t value) { (void)ctx; if (port_owned(port)) outb(port, value); }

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
static void *sv_alloc(void *ctx, size_t bytes) { (void)ctx; return trident_arena_alloc(&state.arena, bytes); }
static void sv_free(void *ctx, void *p, size_t bytes) { (void)ctx; (void)bytes; trident_arena_free(&state.arena, p); }
static void sv_log(void *ctx, const char *format, va_list args)
{
    (void)ctx; char text[160];
    kvsnprintf(text, sizeof(text), format, args);
    klog("[trident] ddx %s", text);
}

static const struct xddx_services services = {
    .map=sv_map, .unmap=sv_unmap, .reg_read=sv_read, .reg_write=sv_write,
    .port_in=sv_in, .port_out=sv_out, .delay_us=sv_delay, .now_us=sv_now,
    .alloc=sv_alloc, .free=sv_free, .log=sv_log
};

static const struct display_match matches[] = {
    {0x1023,0x9880,3,255},{0x1023,0x9540,3,255},{0x1023,0x8400,3,255},{0x1023,0x8420,3,255},
    {0x1023,0x8500,3,255},{0x1023,0x8520,3,255},{0x1023,0x8600,3,255},{0x1023,0x8620,3,255},
    {0x1023,0x9910,3,255},{0x1023,0x8820,3,255},{0x1023,0x2100,3,255},{0x1023,0x2200,3,255}
};
static bool probe(const struct pci_func *p)
{
    return p && p->class_code == 3 && trident_ddx_device(p->vendor, p->device) && (p->command & 3) == 3 &&
        !(p->bar[0] & 7) && (p->bar[0] & ~15u) && !(p->bar[1] & 7u) && (p->bar[1] & ~15u) && !(p->header_type & 0x7fu);
}
static bool adopt(const struct pci_func *p, const struct fb_device *f)
{
    uint32_t vram = bootinfo_get()->display.vram_bytes;
    if (!probe(p) || (p->bar[0] & ~15u) != f->phys || !vram || f->phys > UINT32_MAX-vram || vram > 0x4000000 || (vram & (PAGE_SIZE - 1))) return false;
    state.pci = (struct xddx_pci){.vendor = p->vendor, .device = p->device, .revision = p->revision,
        .bar0 = p->bar[0] & ~15u, .primary = true,
        .bar={p->bar[0]&~15u,p->bar[1]&~15u}, .bar_bytes={vram,REGISTER_BYTES}};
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
    if (!trident_ddx_describe(p->device, f, bootinfo_get()->display.vram_bytes, &l, &m)) { s->reason = "unsupported_format"; return false; }
    return true;
}

static int outcome(struct video_native *s, int e, const char *what)
{
    if (!e) { s->operations++; return 0; }
    if (e == -EOPNOTSUPP || e == -EINVAL) return -EOPNOTSUPP;
    return video_fault(s, what, e);
}
static uint32_t offscreen(void *ctx,uint32_t *first)
{
    struct video_native *s=ctx;
    if(!s->ready || s->quarantined || !state.ddx.port)return 0;
    const bool published=resident_heap_live(&state.resident);
    uint32_t end=resident_heap_rows(&state.resident,first);
    if(end && trident_port_resident_rows(state.ddx.port,end)) {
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
    return outcome(s,trident_port_image(state.ddx.port,clip->x,clip->y,clip->width,clip->height,source,stride,3),"engine_timeout");
}
static int wait_vblank(void *ctx)
{
    struct video_native *s=ctx;
    return s->ready && !s->quarantined ? trident_port_wait_vblank(state.ddx.port):-EOPNOTSUPP;
}
static void panic_home(void *ctx)
{ (void)ctx; trident_port_home(state.ddx.port); }
static int flip(void *ctx,uint32_t row,bool wait)
{
    struct video_native *s=ctx;
    if(!s->ready || s->quarantined)return -EIO;
    if(row && (!resident_heap_band(&state.resident,(int32_t)row,(int32_t)s->fb.height,0) ||
        ((uint64_t)row*s->fb.pitch&7u)))return -EINVAL;
    int e=trident_port_adjust_frame(state.ddx.port,row);
    return !e && wait ? wait_vblank(ctx):e;
}
static int resident_release(void *ctx)
{
    struct video_native *s=ctx;
    if(!resident_heap_live(&state.resident))return 0;
    int e=video_sync(s);
    if(!e)e=trident_port_adjust_frame(state.ddx.port,0);
    if(!e)e=wait_vblank(ctx);
    if(!e)e=trident_port_resident_rows(state.ddx.port,0);
    return e ? e:resident_heap_release(&state.resident,s->cpu_safe);
}
static int fill(void *ctx, const struct fb_rect *r, uint32_t colour)
{
    int closed = yield_3d();
    if (closed) return closed;

    struct video_native *s = ctx;
    if (!s->ready || s->quarantined) return -EIO;
    if(!resident_rect(s,r))return -EOPNOTSUPP;
    return outcome(s, trident_port_fill(state.ddx.port,r->x,r->y,r->width,r->height,colour), "engine_timeout");
}
static int copy(void *ctx, const struct fb_rect *r, int32_t x, int32_t y)
{
    int closed = yield_3d();
    if (closed) return closed;

    struct video_native *s = ctx;
    if (!s->ready || s->quarantined) return -EIO;
    struct fb_rect dst={x,y,r?r->width:0,r?r->height:0};
    if(!resident_rect(s,r) || !resident_rect(s,&dst))return -EOPNOTSUPP;
    return outcome(s, trident_port_copy(state.ddx.port,r->x,r->y,x,y,r->width,r->height), "engine_timeout");
}
static int pattern(void *ctx, const struct fb_rect *r, const uint8_t bits[8], uint32_t fg, uint32_t bg)
{
    int closed = yield_3d();
    if (closed) return closed;

    struct video_native *s = ctx;
    if (!s->ready || s->quarantined) return -EIO;
    return outcome(s, trident_ddx_pattern(&state.ddx, r, bits, fg, bg), "engine_timeout");
}
static int cursor_set(void *ctx, const struct accel_cursor *c)
{
    int closed = yield_3d();
    if (closed) return closed;

    struct video_native *s = ctx;
    if (!s->cursor_available) return -EOPNOTSUPP;
    if (!s->ready || s->quarantined) return -EIO;
    if (!cursor_guard()) return -EOPNOTSUPP;   /* fx-e500cursor round 2 */
    int e = trident_ddx_cursor_set(&state.ddx, c);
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
    return trident_ddx_cursor_move(&state.ddx, x, y);
}
static int cursor_show(void *ctx, bool show)
{
    int closed = yield_3d();
    if (closed) return closed;

    struct video_native *s = ctx;
    if (!s->cursor_available) return -EOPNOTSUPP;
    if (show && (!s->ready || s->quarantined)) return -EIO;
    return trident_ddx_cursor_show(&state.ddx, show);
}
static int dpms(void *ctx, int mode)
{
    int closed = trident_dri_close();
    if (closed) return closed;

    struct video_native *s = ctx;
    if (!s->ready || s->quarantined) return -EOPNOTSUPP;
    return trident_ddx_dpms(&state.ddx, mode);
}
static unsigned capabilities(void *ctx)
{
    struct video_native *s = ctx;
    return s->ready && !s->quarantined ? trident_ddx_capabilities(&state.ddx) & (state.cursor_refused ? ~2u : ~0u) : 0;
}
static int idle(struct video_native *s)
{
    int closed = trident_dri_close();
    if (closed) return closed;

    (void)s;
    if (!state.ddx.screen) return trident_ddx_quiet(&state.ddx) || state.ddx.lease ? 0 : -EIO;
    return trident_ddx_sync(&state.ddx) ? -EIO : 0;
}
static int hide(struct video_native *s)
{
    int closed = trident_dri_close();
    if (closed) return closed;
    (void)s;
    return trident_ddx_cursor_show(&state.ddx, false);
}

static int restore(struct video_native *s)
{
    int closed = trident_dri_close();
    if (closed) return closed;
    (void)s;
    return trident_ddx_stop(&state.ddx);
}
static int stop(void *ctx)
{
    int drm = trident_3d_drm_stop();
    if (drm) { quarantine("gl3d_drm_stop_failed"); return drm; }
    int closed = trident_dri_close();
    if (closed) return closed;

    struct video_native *s = ctx;
    int e = resident_release(s);
    if(e)return e;
    e = video_stop(s);
    if (e) return e;
    if (!state.ddx.lease) e = release();

    if (!e && !s->quarantined) s->attempted = s->armed = false;
    return e;
}

static int probe_pixels(void *ctx)
{
    struct video_native *s = ctx;
    const unsigned bytes = s->fb.bpp / 8, pitch = 16 * bytes;
    uint8_t saved[16 * 16 * 4], reference[sizeof(saved)];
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
    gl3d_vfs = vfs; /* the volume the 3D session's attempt marker uses (outside the presenter) */
    struct video_native *s = &state.native;
    const struct pci_func *p = display_driver_owner(), *proved = 0;
    const struct display_driver *table[] = {&trident_blade_driver};
    const char *why;
    struct xddx_layout l;
    struct xddx_mode m;
    if (state.dri_native || dri_gen() || dri_op() || display_accel_disabled(&why) || s->quarantined || !s->armed || !f || f != fbdev_get() || !f->mapped || !probe(p) ||
        !trident_ddx_describe(p->device, f, bootinfo_get()->display.vram_bytes, &l, &m) ||
        display_driver_select(f, table, 1, &proved) != &trident_blade_driver || p != proved || !adopt(p, f)) return 0;
    s->fb = *f; s->cpu_safe = true; s->reason = "transport_refused"; s->pending_record = true;

    if (trident_arena_reserve(&state.arena)) {
        s->reason = "arena_no_memory";
        klog("[trident] start result=%d reason=arena_no_memory fallback=firmware", -ENOMEM);
        return 0;
    }
    if (acquire(f, f->size)) { trident_arena_trim(&state.arena); return 0; }
    state.pci.primary = state.vga_window;
    video_hardware_io(s, (void *)state.mapped[C_REGISTERS]);
    s->idle = idle; s->hide = hide; s->restore = restore;
    s->ops = (struct accel_ops){.ctx = s, .sync = sync_2d, .copy_rect = copy, .fill_rect = fill, .pattern_rect = pattern,
        .cursor_set = cursor_set, .cursor_move = cursor_move, .cursor_show = cursor_show, .stop = stop,
        .capabilities = capabilities, .cpu_ready = cpu_ready, .set_pause = video_pause, .dpms = dpms,
        .offscreen=offscreen,.offscreen_cpu=offscreen_cpu,.write_rect=write_rect,.flip=flip,.wait_vblank=wait_vblank,
        .panic_home=panic_home,.resident_release=resident_release};
    state.cursor_refused = false;
    aperture_trap_clear_refusal(&trap);
    int e = trident_ddx_start(&state.ddx, &state.pci, f, state.vram, state.cursor_page);
    /* fx-e500cursor round 2: the port's own CursorOffset after start decides.
     * An image outside the mapped page is refused before any upload and the
     * port restarts with Option "SWCursor" (no aperture dereference; its base
     * is then the never-mapped trap). */
    struct trident_info info;
    trident_port_info(state.ddx.port, &info);
    const char *why_cursor = e ? 0 : cursor_mismatch(&info);
    if (why_cursor) {
        cursor_refuse(why_cursor, &info);
        if (!state.ddx.lease) {
            e = trident_ddx_stop(&state.ddx);
            state.cursor_page = false;
            if (!e) e = trident_ddx_start(&state.ddx, &state.pci, f, state.vram, false);
            trident_port_info(state.ddx.port, &info);
        }
    }
    klog("[trident] start result=%d reason=%s mode=%ux%ux%u pitch=%u cursor_page=%u vga_window=%u arena_peak=%u "
         "hw_cursor=%u cursor=%x cursor_refused=%u trap_refused=%u",
         e, e ? aperture_trap_reason(&trap, state.ddx.reason ? state.ddx.reason : "none") : state.ddx.reason ? state.ddx.reason : "none", f->width, f->height, f->bpp, f->pitch,
         (unsigned)state.cursor_page, (unsigned)state.vga_window, state.arena.peak,
         (unsigned)info.hw_cursor, info.cursor_offset, (unsigned)state.cursor_refused, aperture_trap_refused(&trap));
    if (e) {

        if (e == -ETIMEDOUT || (state.ddx.port && trident_port_fault(state.ddx.port))) { s->touched = true; (void)video_fault(s, "engine_timeout", e); return 0; }
        s->reason = aperture_trap_reason(&trap, state.ddx.reason ? state.ddx.reason : "mode_refused");
        (void)release();
        trident_arena_trim(&state.arena);
        s->attempted = s->armed = false;
        return 0;
    }
    resident_heap_init(&state.resident,f,state.pci.device==0x9880 && state.vram>=0x400000u?0x3fe000u:state.vram-PAGE_SIZE,2048,s->id);
    unsigned caps = trident_ddx_capabilities(&state.ddx) & (state.cursor_refused ? ~2u : ~0u);
    s->cursor_available = caps & 2;
    s->touched = true; s->ready = true;
    if (!(caps & 1) || fbdev_accel_probe(f, probe_pixels, s)) {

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
        struct trident_info info;
        trident_port_info(state.ddx.port, &info);
        klog("[accel] driver=%s ready=%u quarantined=%u cpu_ready=%u reason=%s ops=%llu engine_timeouts=%u retrace_timeouts=%u",
             s->id, s->ready, s->quarantined, s->cpu_safe, s->reason, s->operations, info.engine_timeouts, info.retrace_timeouts);
    }
}
static void quarantine(const char *why) { (void)video_fault(&state.native, why, -EIO); }
static bool summary(bool *r, bool *u, const char **why) { return video_summary(&state.native, r, u, why); }
static void snapshot(struct ciuki_accel_info *out) { video_snapshot(&state.native, out); out->capabilities = capabilities(&state.native); }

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
        f && f->present && (p->bar[0] & ~15u) == f->phys && f->size >= DOS_VBE_LEGACY_BYTES && vram && f->phys <= UINT32_MAX-vram && vram <= 0x4000000 &&
        !(vram & (PAGE_SIZE - 1)) && trident_ddx_app_mode(p->device, m->width, m->height, m->bpp, m->pitch, vram, &l, &want);
}
static int prepare(const struct fb_device *f, uint16_t mode)
{
    int closed = trident_dri_close();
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

    const struct resource *r = registry_get(frame_handle);
    return r && r->generation == frame_generation && r->state == RS_QUIESCING && r->type == RES_MMIO &&
        r->start == linear_phys && r->end - linear_phys >= DOS_VBE_LEGACY_BYTES;
}
static int enter(uint16_t mode)
{
    int closed = trident_dri_close();
    if (closed) return closed;
    const struct dos_video_mode *m = dos_video_mode(mode);
    if (!m || !adapter) return -EOPNOTSUPP;
    state.pci = (struct xddx_pci){.vendor = adapter->vendor, .device = adapter->device, .revision = adapter->revision,
        .bar0 = adapter->bar[0] & ~15u, .primary = true,
        .bar={adapter->bar[0]&~15u,adapter->bar[1]&~15u}, .bar_bytes={bootinfo_get()->display.vram_bytes,REGISTER_BYTES}};
    state.vram = bootinfo_get()->display.vram_bytes;
    state.ddx.services = &services;
    if (trident_arena_reserve(&state.arena)) {
        klog("[display] native_trident phase=enter mode=%x result=%d reason=arena_no_memory", mode, -ENOMEM);
        return -ENOMEM;
    }
    int e = acquire(0, DOS_VBE_LEGACY_BYTES);
    if (e) {
        trident_arena_trim(&state.arena);
        return e == -EINVAL ? -EOPNOTSUPP : e;
    }
    state.pci.primary = state.vga_window;
    e = trident_ddx_lease_begin(&state.ddx, &state.pci, m->width, m->height, m->bpp, m->pitch, state.vram, state.cursor_page);
    if (!e) {
        /* fx-e500cursor round 2: as at start; the application's mode stays,
         * without a hardware cursor. */
        struct trident_info info;
        trident_port_info(state.ddx.port, &info);
        const char *why_cursor = cursor_mismatch(&info);
        if (why_cursor) cursor_refuse(why_cursor, &info);
    }
    if (e) {
        trident_arena_trim(&state.arena);
        if (state.ddx.port && trident_port_fault(state.ddx.port)) {
            state.native.touched=true;
            (void)video_fault(&state.native, "mode_owner_unproved", e);
        }
    }
    klog("[display] native_trident phase=enter mode=%x result=%d", mode, e);
    return e;
}
static int provider_begin(uint16_t mode)
{
    int closed = trident_dri_close();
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
        return e;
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
    int e = enter(mode);
    if (e) { if (e != -EOPNOTSUPP) strikes++; return e; }
    if (!linear) linear=vmm_replace_framebuffer(linear_window,DOS_VBE_LEGACY_BYTES,linear_phys,DOS_VBE_LEGACY_BYTES);
    if (!linear) return -ENOMEM;
    linear_mode = mode;
    return 0;
}
static int provider_end(void)
{
    int closed = trident_dri_close();
    if (closed) return closed;
    linear_mode = 0;
    if (linear) vmm_revoke_mmio((void *)linear, DOS_VBE_LEGACY_BYTES);
    linear = 0;
    if (!state.ddx.lease && !state.acquired) return 0;
    int e = 0;
    if (state.ddx.lease) {

        e = acquire(0, DOS_VBE_LEGACY_BYTES);
        if (!e) e = trident_ddx_lease_end(&state.ddx);
    }
    klog("[display] native_trident phase=restore result=%d", e);
    restore_failed = e != 0;
    if (e) {
        state.native.touched=true;
        return video_fault(&state.native, "mode_restore_unproved", e);
    }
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
    int closed = trident_dri_close();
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

    return release();
}
static const struct display_mode_provider modes = {
    .supported=supported, .prepare=prepare, .begin=provider_begin,
    .write=provider_write, .end=provider_end, .complete=provider_complete,
    .lfb=provider_lfb, .publish=provider_publish,
    .indexed_dac_bits=6,
    .set_mode=provider_set_mode
};

/* fx-kmod K2 (KM3, KM10.5, section 11 "Unload returns the MMIO windows"):
 * TRIDENT.CKM's exit gives back the kernel MMIO windows reserved once per load
 * (registers, cursor page, VGA window of window(); the DOS full-screen window
 * of prepare()). Every alias was revoked by the settled stop (release();
 * leave()); a binding that did not settle stays QUARANTINED and never reaches
 * exit, and the guard below keeps the windows then. */
void trident_module_exit(void)
{
    static const uint32_t sizes[NCLAIMS] = {0, 0, REGISTER_BYTES, PAGE_SIZE, VGA_BYTES, 0};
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
#include "../render3d.h"
/* fx-tridentxp round 3: every Trident 3D chip (Blade and XP engines) reaches the one Trident owner through the
 * CiukiOS DRM transport (trident_3d_drm.c, private id 21); the family stays unqualified with its backend, like
 * the other DRM-only families. */
static const struct render3d_family render_family = {
    .status=R3D_UNQUALIFIED, .potential_units=1, .potential_texture_size=256,
    .backend=trident_3d_backend
};
const struct display_driver trident_blade_driver = {
    .render3d=&render_family,
    .id = "trident", .name = "Trident Blade / CyberBlade",
    .attempt_files = {"trident.cfg", "accel-trident.cfg", GL3D_MARKER_LEAF}, .attempt_3d_mask = 1u<<2,
    .matches = matches, .match_count = ARRAY_SIZE(matches), .framebuffer_bar = 0,
    .probe = probe, .eligible = eligible, .start = start, .fallback = fallback,
    .attempt_begin = begin, .attempt_end = end, .attempt_failed = failed, .record = record,
    .quarantine = quarantine, .summary = summary, .snapshot = snapshot,
    .modes = &modes, .mode_adapter = mode_adapter, .cursor_test = video_cursor_test,
    .attempt_retire = trident_attempt_retire,

};
