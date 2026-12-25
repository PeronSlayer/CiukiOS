/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 5: radeon2d's render3d backend for the R300/R4xx KMS module
 * through the shared Linux DRM layer's adapter; kms_owner.h has the event
 * map. No register programming lives here: the device is programmed by the
 * radeon module (radeon_kms/, Linux 6.1.100) and radeon2d's engine; this
 * file only sequences who owns it, as vmwaresvga/vmwgfx_owner.c does for
 * SVGA II. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include <ciuki/mm.h>
#include <ciuki/system_settings.h>
#include "../render3d.h"
#include "../linuxdrm/adapter.h"
#include "../linuxdrm/kernel.h"
#include "../drm/drm.h"   /* round 26: drm_frame_conversion */
#include "../radeon_kms/owner.h"
#include "engine.h"
#include "kms_owner.h"

static struct {
    struct radeon_kms_backend_host host;
    bool configured, selected, lost, loaded, provider_candidate;
    bool vram_held;               /* round 6: radeon2d's VRAM grant is held */
    struct radeon_kms_vram_grant vram;
    bool agp_armed;
    struct radeon_kms_params params;
    struct render3d_service *service;
    struct linuxdrm_ciuki_owner owner;
    bool registered;
    int last_error;
    const char *reason;
    uint32_t attaches, loads, load_failures, unloads, layouts, presents;
    uint32_t scanout_offers, present_failures;   /* round 7 */
    /* Round 7 (D23): the attempt marker of the module's first lifetime per
     * boot: NONE (not begun), ARMED (BEGIN written, the load or the module
     * runs), DONE (ended clean, or never needed again this boot), KEPT (the
     * module was lost: the marker stays for the next boot's ASD count),
     * FAILED (no store, diagnostic only; functional admission unchanged). */
    enum { MARK_NONE, MARK_ARMED, MARK_DONE, MARK_KEPT, MARK_FAILED } mark;
    /* fx-r300 c21 (design 21.34): provider mode, the DRI2 back held. */
    const struct radeon_kms_backend_provider *prov;
    bool back_held;
    unsigned int back_token, back_name, back_pitch;
    uint32_t back_offers, provider_presents, authentications;
    /* fx-r300 c22 (design 21.35): the worker handed the device back with the
     * module kept loaded: clients and the back stay, requests wait (EAGAIN);
     * the back's release owed to the server until it is back on its VT; the
     * epoch of the server's screen the back belongs to; a back that died
     * with its screen (epoch changed) is remembered so its clients get
     * ENODEV rather than a stranger's object. */
    bool away, release_owed;
    uint32_t epoch;
    unsigned int dead_name;
    uint32_t aways, resumes, away_refusals;
    /* c22 (design 21.36): the window drawable's own back (DRI2GetBuffers of
     * a window), its release owed while away, the name of one that died
     * with its screen. */
    bool win_held, win_release_owed;
    unsigned int win_token, win_name, win_pitch, win_width, win_height, dead_win_name;
    uint32_t window_offers, window_presents;
    /* fx-r300 c23 (design 21.37): the lease epoch the shared 3D core reads
     * (render3d_backend.lease_epoch): one value per provider record and per
     * server screen of it, so a client opened under it is carried across a
     * kept hand-back and ends with a new screen or the record's withdrawal;
     * lifetimes numbers them (never 0). kept_stops counts the guest stops
     * that left the away provider's service to it. */
    uint32_t lifetime, lifetimes, kept_stops;
    /* fx-r300 c24 (design 21.42): the server's DRI2 invalidations of the
     * record (a mode or screen size set through the running server, the
     * same screen and server: DRI2InvalidateBuffers). The backs the clients
     * held then are remembered so their next PRESENT answers ESTALE (the
     * client asks CIUKI_DRM_BUFFERS) instead of ending them. */
    uint32_t invalidations, invalidates, stale_refusals;
    uint32_t client_closes;   /* fx-radeonops final round: lease holder closes (client_closed) */
    unsigned int stale_name, stale_win_name;
} g = { .reason = "unconfigured" };
static void lifetime_next(void)
{
    if (!++g.lifetimes) g.lifetimes = 1;
    g.lifetime = g.lifetimes;
}

static const char *const mark_names[] = {"none", "armed", "ended", "kept", "failed"};

/* D23: END once the first lifetime finished without a hang. */
static void marker_end(void)
{
    if (g.mark != MARK_ARMED) return;
    bool previous = false;
    int e = g.host.marker ? g.host.marker(g.host.ctx, true, &previous) : 0;
    g.mark = MARK_DONE;
    if (e) klog("[3d] radeon-kms attempt end error=%d admission=unchanged", e);
}

static const struct render3d_backend *backend(void);
/* fx-r300 c21: provider mode (defined below). */
static int provider_layout(const struct render3d_service *, const struct ciuki_w32_render3d_args *,
                           struct ciuki_drm_info *);
static int provider_present(struct linuxdrm_file *, const struct ciuki_drm_present *, const struct ciuki_drm_info *);
static int authenticate_client(void *ctx, struct linuxdrm_file *);
static void back_release(bool sectioned);
static void client_closed(void *ctx);

static void lose(const char *why)
{
    if (!g.lost) {
        g.lost = true;
        g.reason = why;
        klog("[3d] radeon-kms owner lost reason=%s error=%d loaded=%u", why, g.last_error, (unsigned)g.loaded);
    }
    g.selected = false;
    if (g.service && !g.service->quarantined) render3d_device_lost(g.service);
}

/* ---- the handover owner's host (radeon_kms/owner.h): radeon2d's pieces ---- */
static unsigned int h_read(void *ctx, unsigned int reg)
{
    (void)ctx;
    struct radeon_engine *e = g.host.engine;
    return e->io.read(e->io.ctx, reg);
}

static void h_write(void *ctx, unsigned int reg, unsigned int value)
{
    (void)ctx;
    struct radeon_engine *e = g.host.engine;
    e->io.write(e->io.ctx, reg, value);
}

/* RREG8 through the 32-bit accessor (the register file is byte addressed,
 * little endian). */
static unsigned char h_read8(void *ctx, unsigned int reg)
{
    return (unsigned char)(h_read(ctx, reg & ~3u) >> ((reg & 3u) * 8u));
}

static int h_write8(void *ctx, unsigned int reg, unsigned char value)
{
    (void)ctx;
    return g.host.write8 ? g.host.write8(g.host.ctx, reg, value) : -EOPNOTSUPP;
}

/* radeon2d still vouches for its mapping: the engine active, not
 * quarantined, the same scanout generation. */
static int h_valid(void *ctx)
{
    (void)ctx;
    const struct radeon_engine *e = g.host.engine;
    return e && e->active && !e->quarantined && e->fb.generation == g.host.generation;
}

static int h_idle(void *ctx)
{
    (void)ctx;
    return radeon_engine_idle(g.host.engine);
}

/* The owner lost the device: radeon2d's engine quarantined (its VESA
 * fallback keeps the mode), the service lost for the boot. */
static void h_quarantine(void *ctx, const char *reason)
{
    (void)ctx;
    if (g.host.engine && !g.host.engine->quarantined) radeon_engine_quarantine(g.host.engine, reason);
    lose(reason);
}

static int h_enter(void *ctx)
{
    (void)ctx;
    return fbdev_render3d_enter(g.host.generation);
}

static int h_mc_relocated(void *ctx, unsigned int location)
{
    (void)ctx;
    struct radeon_engine *e = g.host.engine;
    if (!e || !h_valid(NULL)) return -ENODEV;
    uint32_t base = location << 16;
    uint64_t end = ((uint64_t)(location >> 16) + 1u) << 16;
    if ((uint64_t)base != g.host.aperture_base || end <= base || end - base < e->fb.size) return -EIO;
    e->memory_location = location;
    e->local_base = base;
    e->local_bytes = end - base;
    e->pitch_offset = ((e->fb.pitch / 64u) << 22) | (base >> 10);
    return 0;
}

static void h_leave(void *ctx)
{
    (void)ctx;
    fbdev_render3d_leave();
}

/* The CPU fallback of PRESENT (round 7: D18 replaced, the GPU path is the
 * client's blit into the scanout object): the rows of the client's linear
 * colour buffer go to the leased scanout at (0,0), clipped to the mode,
 * inside radeon2d's presenter section with its engine proved idle (the CPU
 * and the 2D engine never write the scanout together). */
static int h_present(void *ctx, void *client, const struct radeon_kms_image *image)
{
    (void)ctx; (void)client;
    struct radeon_engine *e = g.host.engine;
    if (!e || !image || !image->read_row) return -EINVAL;
    const struct fb_device *fb = &e->fb;
    if (!fb->mapped || fb->generation != g.host.generation || fb->windowed) return -ENODEV;
    if (image->cpp * 8u != fb->bpp) return -EINVAL;
    /* fx-gpuhist round 24: the image's place on the scanout (a window's
     * box; 0,0 for a lease), clipped to the scanout as before. */
    if (image->dst_x >= fb->width || image->dst_y >= fb->height) return -EINVAL;
    unsigned int room_w = fb->width - image->dst_x, room_h = fb->height - image->dst_y;
    unsigned int rows = image->height < room_h ? image->height : room_h;
    unsigned int fit = image->width <= room_w;
    uint8_t *row = NULL;
    if (!fit) {
        row = kmalloc((size_t)image->width * image->cpp);
        if (!row) return -ENOMEM;
    }
    int r = h_enter(NULL);
    if (!r) {
        r = radeon_engine_idle(e);
        size_t bytes = (size_t)(fit ? image->width : room_w) * image->cpp;
        for (unsigned int y = 0; !r && y < rows; y++) {
            uint8_t *dst = fb->mapped + (size_t)(image->dst_y + y) * fb->pitch + (size_t)image->dst_x * image->cpp;
            if (fit) r = image->read_row(image, y, dst);
            else if (!(r = image->read_row(image, y, row))) memcpy(dst, row, bytes);
        }
        h_leave(NULL);
    }
    if (row) kfree(row);
    if (!r) g.presents++;
    return r;
}

/* The retained claim excludes native 2D. CPU borrowing additionally needs
 * every scanout reader/writer complete (Round 11): the reservation snapshot
 * is taken under the DRM service reservation and the held presenter. */
static void h_park(void *ctx)
{
    (void)ctx;
    fbdev_render3d_park_screen(radeon_kms_scanout_clear());
    fbdev_render3d_park();
}

static int h_resume(void *ctx)
{
    (void)ctx;
    return fbdev_render3d_resume(g.host.generation);
}

static int h_change_pending(void *ctx)
{
    (void)ctx;
    return fbdev_change_pending();
}

static unsigned long long h_now_us(void *ctx)
{
    (void)ctx;
    struct radeon_engine *e = g.host.engine;
    return e && e->io.now ? e->io.now(e->io.ctx) : 0;
}

static void *h_io_map(void *ctx, unsigned int offset, unsigned int bytes, int caching)
{
    (void)ctx;
    return g.vram_held && g.vram.io_map ? g.vram.io_map(g.vram.io_ctx, offset, bytes, caching) : NULL;
}
static void h_io_unmap(void *ctx, void *address, unsigned int bytes)
{
    (void)ctx;
    if (g.vram_held && g.vram.io_unmap) g.vram.io_unmap(g.vram.io_ctx, address, bytes);
}
static int h_io_query(void *ctx, const void *address, unsigned int bytes,
                       unsigned long long *physical, int *applied)
{
    (void)ctx;
    return g.vram_held && g.vram.io_query ?
        g.vram.io_query(g.vram.io_ctx, address, bytes, physical, applied) : -EOPNOTSUPP;
}

static struct radeon_kms_owner_host owner_host(const struct radeon_kms_vram_grant *v)
{
    const struct radeon_kms_backend_host *h = &g.host;
    const struct fb_device *fb = h->engine ? &h->engine->fb : NULL;
    /* Round 7 (design 15.5): radeon2d's scanout at VRAM offset 0 (kms_host.c
     * starts only when the frame buffer is BAR0's first byte), not while
     * fbdev shows a window. */
    bool scanout = fb && fb->mapped && !fb->windowed && (fb->bpp == 16 || fb->bpp == 32) && fb->pitch;
    return (struct radeon_kms_owner_host){
        .ctx = NULL, .services = h->services, .vendor = h->vendor, .device = h->device, .irq = h->irq,
        .aperture_base = h->aperture_base, .aperture_bytes = v ? v->aperture_bytes : h->aperture_bytes,
        .register_base = h->register_base, .aperture_window = v ? v->aperture_window : h->aperture_window,
        .register_window = h->register_window, .register_bytes = h->register_bytes,
        .heap_first = v ? v->heap_first : h->heap_first, .heap_end = v ? v->heap_end : h->heap_end,
        .read = h_read, .write = h_write, .read8 = h_read8, .write8 = h_write8, .config = h->config,
        .copy_from_user = h->copy_from_user, .copy_to_user = h->copy_to_user,   /* kernel: NULL (kms_owner.h) */
        .rom = h->rom, .rom_release = h->rom_release, .valid = h_valid, .idle = h_idle,
        .firmware_restore = h->firmware_restore,
        .quarantine = h_quarantine, .present = h_present, .params = &g.params, .enter = h_enter, .leave = h_leave,
        /* round 7: the whole VRAM aperture, mapped on demand (kms_vram.c io window) */
        .io_map = v && v->io_map ? h_io_map : NULL, .io_unmap = v && v->io_unmap ? h_io_unmap : NULL,
        .io_query = v && v->io_query ? h_io_query : NULL,
        /* round 7: the claim parked between requests (D19 replaced) */
        .park = h_park, .resume = h_resume, .change_pending = h_change_pending, .now_us = h_now_us,
        .scanout_width = scanout ? fb->width : 0, .scanout_height = scanout ? fb->height : 0,
        .scanout_pitch = scanout ? fb->pitch : 0, .scanout_cpp = scanout ? fb->bpp / 8u : 0,
        .subsystem_vendor = h->subsystem_vendor, .subsystem_device = h->subsystem_device,   /* round 8 */
        .mc_relocated = h_mc_relocated,
    };
}

/* ---- the module around the first OPEN and the last CLOSE --------------------- */
/* Round 6: radeon2d's VRAM back once nothing of the module can reach it
 * (unloaded, or never loaded). */
static void vram_give(void)
{
    if (!g.vram_held) return;
    g.vram_held = false;
    if (g.host.vram_release) g.host.vram_release(g.host.ctx);
    g.vram = (struct radeon_kms_vram_grant){0};
}

static bool agp_capable(void)
{
    unsigned int v = 0;
    if (!g.host.config || g.host.config(g.host.ctx, 0, 6, 2, &v) || !(v & 0x10u) ||
        g.host.config(g.host.ctx, 0, 0x34, 1, &v)) return false;
    unsigned int next = v & 0xfcu;
    for (unsigned int n = 0; next >= 0x40u && n < 48; n++) {
        if (g.host.config(g.host.ctx, 0, next, 2, &v)) return false;
        if ((v & 0xffu) == 2u) return true;   /* PCI_CAP_ID_AGP */
        next = (v >> 8) & 0xfcu;
    }
    return false;
}

static void agp_attempt_end(void)
{
    if (g.agp_armed && g.host.agp_marker && !g.host.agp_marker(g.host.ctx, true, NULL))
        g.agp_armed = false;
}

static int agp_attempt_begin(void)
{
    radeon_kms_default_params(&g.params);
    if (g.host.agp_marker && g.host.agp_mode == SYSTEM_AGP_OFF) { g.params.agpmode = -1; return 0; }
    if (g.agp_armed) return 0;
    if (!g.host.agp_marker || !agp_capable()) return 0;
    bool previous = false;
    int e = g.host.agp_marker(g.host.ctx, false, &previous);
    if (e == -ECANCELED) return e;
    if (!e && !previous) { g.agp_armed = true; return 0; }
    /* Historical records cannot diagnose this boot's AGP engine. Keep the
     * explicit setting; the module still checks AGP bring-up and faults. */
    g.agp_armed = !e;
    klog("[3d] radeon-kms AGP attempt diagnostic previous=%u error=%d admission=unchanged",
         (unsigned)previous, e);
    return 0;
}

static int module_load(void)
{
    int e = linuxdrm_kernel_init();
    if (e) { g.reason = "layer_init"; return e; }
    e = agp_attempt_begin();
    if (e) return e;
    /* Keep the attempt and its outcome for diagnosis. Only this boot's
     * functional failure can refuse/quarantine the device (fx-gpugates). */
    if (g.mark == MARK_NONE && g.host.marker) {
        bool previous = false;
        e = g.host.marker(g.host.ctx, false, &previous);
        if (e == -ECANCELED) { agp_attempt_end(); return e; }
        g.mark = e ? MARK_FAILED : MARK_ARMED;
        if (e || previous)
            klog("[3d] radeon-kms attempt diagnostic previous=%u error=%d admission=unchanged",
                 (unsigned)previous, e);
    }
    struct radeon_kms_vram_grant grant, *v = NULL;
    if (g.host.vram_hold) {
        /* Round 6: the heap planned against the live claims, claimed and
         * mapped now; refused: nothing is held and the next OPEN tries
         * again (a 2D claim may have gone). */
        e = g.host.vram_hold(g.host.ctx, &grant);
        if (e) {
            agp_attempt_end();
            g.load_failures++;
            g.last_error = e;
            g.reason = "vram_refused";
            klog("[3d] radeon-kms vram refused error=%d", e);
            return e;
        }
        g.vram_held = true;
        g.vram = grant;
        v = &grant;
    }
    struct radeon_kms_owner_host oh = owner_host(v);
    e = radeon_kms_owner_prepare(&oh);
    if (!e) e = radeon_kms_owner_load();
    if (!e) {
        g.owner.device = radeon_kms_layer_device();
        if (g.owner.device) {
            agp_attempt_end();
            g.loaded = true; g.loads++; g.reason = "loaded"; return 0;
        }
        e = -EIO;   /* unreachable: a loaded module is bound */
    }
    g.load_failures++;
    g.last_error = e;
    if (radeon_kms_owner_state() == RADEON_KMS_LOST) {
        /* The module may still reach the heap (the owner keeps it when the
         * CP stop is unproved): the VRAM stays lent for the boot. D23: the
         * marker stays (a lost device counts as a failed attempt). */
        if (!radeon_kms_layer_device()) vram_give();
        if (g.mark == MARK_ARMED) g.mark = MARK_KEPT;
        lose(radeon_kms_owner_reason());
        return e;
    }
    vram_give();
    agp_attempt_end();
    /* D23: a bounded refusal (no hang) ends the attempt; a refused section
     * touched nothing and keeps it armed for the retry. */
    if (e != -EACCES && e != -EBUSY && e != -EINTR) marker_end();
    /* A refused presenter section (a mode change or another holder,
     * fbdev_render3d_enter) touched nothing and is transient: the next
     * OPEN tries again. */
    if (e == -EACCES || e == -EBUSY || e == -EINTR) {
        g.reason = "section_refused";
        return e;
    }
    /* A bounded refusal (no heap, no microcode, acceleration off): nothing
     * is held, radeon2d keeps its engine; 3D stays off for this start. */
    g.selected = false;
    g.reason = radeon_kms_owner_reason();
    klog("[3d] radeon-kms load refused error=%d reason=%s", e, g.reason);
    return e;
}

static void module_unload(void)
{
    if (!g.loaded) return;
    g.owner.device = NULL;
    int e = radeon_kms_owner_unload();
    if (e == -EBUSY) {
        /* A file of the module is still open: unreachable after the
         * client's close; the module keeps the device. */
        g.owner.device = radeon_kms_layer_device();
        g.last_error = e;
        lose("unload_busy");
        return;
    }
    if (e) {
        /* LOST and the module retained (the CP not proved stopped, or the
         * layer quarantined its device): everything stays allocated. D23:
         * the marker stays for the next boot. */
        g.last_error = e;
        if (g.mark == MARK_ARMED) g.mark = MARK_KEPT;
        lose(radeon_kms_owner_reason());
        return;
    }
    g.loaded = false;
    g.unloads++;
    g.reason = "unloaded";
    vram_give();
    /* D23: the first lifetime ended clean (a LOST owner that still unloaded
     * keeps the marker: the device failed). */
    if (g.lost) { if (g.mark == MARK_ARMED) g.mark = MARK_KEPT; }
    else marker_end();
}

/* ---- fx-r300 c21: provider mode (design 21.34) ------------------------------ */
/* One server turn inside the display's presenter section: the presenter
 * excludes the desktop's accel_ops (the same single-threaded server) and
 * fbdev_render3d_enter's engine sync is the front idle wait upstream's
 * copy throttles on (radeon_dri2.c 472-487, radeon_bo_wait of the front). */
static int provider_turn(int (*op)(void *, unsigned int), unsigned int value)
{
    const struct radeon_kms_backend_provider *p = g.prov;
    if (g.away) { g.away_refusals++; return -EAGAIN; }   /* c22: the firmware has the device */
    int e = fbdev_render3d_enter(p->generation);
    if (e) return e;
    e = op(p->ctx, value);
    fbdev_render3d_leave();
    if (e == -EIO) lose("provider_fault");
    return e;
}
static int back_acquire(void)
{
    if (g.back_held) return 0;
    if (g.away) { g.away_refusals++; return -EAGAIN; }
    const struct radeon_kms_backend_provider *p = g.prov;
    unsigned int token = 0, name = 0, pitch = 0;
    int e = fbdev_render3d_enter(p->generation);
    if (e) return e;
    e = p->acquire(p->ctx, &token, &name, &pitch);
    fbdev_render3d_leave();
    if (e) { if (e == -EIO) lose("provider_fault"); return e; }
    if (!token || !name || !pitch) return -EIO;
    g.back_held = true; g.back_token = token; g.back_name = name; g.back_pitch = pitch;
    /* c24: a flink name stays allocated while any handle holds its object
     * (Linux drm_gem_object_handle_free drops it with the last handle), so a
     * new back that has the dead or stale back's name means that object is
     * gone: the name is this back's now (also the c22 dead_name). */
    if (name == g.stale_name) g.stale_name = 0;
    if (name == g.dead_name) g.dead_name = 0;
    return 0;
}
/* sectioned: false inside the worker's hand-back (the display's change
 * already excludes the presenter and every server user). */
static void back_release(bool sectioned)
{
    if (!g.back_held || !g.prov) { g.back_held = false; return; }
    /* c22: the server is away from its VT; it gets the release at the
     * return (radeon_kms_backend_provide), the token stays its until then. */
    if (g.away) { g.release_owed = true; return; }
    g.release_owed = false;
    int e = sectioned ? provider_turn(g.prov->release, g.back_token) : g.prov->release(g.prov->ctx, g.back_token);
    if (e) klog("[3d] radeon-kms back release error=%d", e);
    g.back_held = false; g.back_token = g.back_name = g.back_pitch = 0;
}
/* c22 (design 21.36): the window back, as back_release. */
static void window_release(bool sectioned)
{
    if (!g.win_held || !g.prov) { g.win_held = false; return; }
    if (g.away) { g.win_release_owed = true; return; }
    g.win_release_owed = false;
    int e = sectioned ? provider_turn(g.prov->window_release, g.win_token)
                      : g.prov->window_release(g.prov->ctx, g.win_token);
    if (e) klog("[3d] radeon-kms window back release error=%d", e);
    g.win_held = false; g.win_token = g.win_name = g.win_pitch = g.win_width = g.win_height = 0;
}
static int window_acquire(unsigned int width, unsigned int height)
{
    if (g.win_held && g.win_width == width && g.win_height == height) return 0;
    if (g.away) { g.away_refusals++; return -EAGAIN; }
    if (!g.prov->window_acquire) return -EOPNOTSUPP;
    window_release(true);
    if (g.win_held) return -EBUSY;
    const struct radeon_kms_backend_provider *p = g.prov;
    unsigned int token = 0, name = 0, pitch = 0;
    int e = fbdev_render3d_enter(p->generation);
    if (e) return e;
    e = p->window_acquire(p->ctx, width, height, &token, &name, &pitch);
    fbdev_render3d_leave();
    if (e) { if (e == -EIO) lose("provider_fault"); return e; }
    if (!token || !name || !pitch) return -EIO;
    g.win_held = true; g.win_token = token; g.win_name = name; g.win_pitch = pitch;
    if (name == g.stale_win_name) g.stale_win_name = 0;   /* c24: as back_acquire */
    if (name == g.dead_win_name) g.dead_win_name = 0;
    g.win_width = width; g.win_height = height;
    return 0;
}
int radeon_kms_backend_window_layout(const struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                                     struct ciuki_drm_info *info)
{
    const struct radeon_kms_backend_provider *p = g.prov;
    if (!p || !s || !a || !info) return -EOPNOTSUPP;
    if (g.lost || s->generation != p->generation) return -ENODEV;
    if (g.away) { g.away_refusals++; return -EAGAIN; }
    if (!a->width || !a->height || a->width > p->width || a->height > p->height) return -EINVAL;
    if ((a->format != 32 && a->format != 16) || a->format != p->bpp ||
        (a->levels != 0 && a->levels != 16 && a->levels != 24)) return -EOPNOTSUPP;
    *info = (struct ciuki_drm_info){ .version = CIUKI_DRM_VERSION, .driver = radeon_kms_renderer(g.host.vendor, g.host.device),
                                     .chipset = g.host.device, .generation = s->generation,
                                     .width = a->width, .height = a->height, .color_bits = a->format,
                                     .depth_bits = a->levels };
    /* DRI2GetBuffers BackLeft of the window: a back of its size. */
    /* c24 (21.42): CIUKI_DRM_BUFFERS asks again, as OPEN. */
    if (a->kind == CIUKI_DRM_OPEN || a->kind == CIUKI_DRM_BUFFERS) {
        int e = window_acquire(a->width, a->height);
        if (e) return e;
        info->back = g.win_name;
        info->color_pitch = g.win_pitch;
        g.window_offers++;
    }
    g.layouts++;
    return 0;
}
int radeon_kms_backend_present_window(void *ctx, struct linuxdrm_file *file, struct drm_gem_object *frame,
                                      const struct ciuki_drm_present *record, const struct ciuki_drm_info *lease,
                                      const struct fb_device *fb, const uint32_t (*rect)[6], unsigned count)
{
    (void)ctx;
    const struct radeon_kms_backend_provider *p = g.prov;
    if (!p) return -EOPNOTSUPP;
    if (g.lost) return -ENODEV;
    if (g.away) { g.away_refusals++; return -EAGAIN; }
    if (!record || !lease) return -EINVAL;
    if (lease->back && lease->back == g.dead_win_name) return -ENODEV;
    /* c24 (21.42): invalidated by the server: re-query (CIUKI_DRM_BUFFERS). */
    if (lease->back && lease->back == g.stale_win_name) { g.stale_refusals++; return -ESTALE; }
    if (!g.win_held || lease->back != g.win_name) return -EOPNOTSUPP;
    if (!fb || fb->width != p->width || fb->height != p->height || fb->bpp != p->bpp ||
        fb->generation != p->generation || record->cpp * 8u != p->bpp) return -EACCES;
    /* c24 (design 21.41): the adapter's held object, never the handle
     * (the client may have closed it or named another object with it). */
    unsigned int name = 0;
    if (!frame) return -EINVAL;
    int e = radeon_kms_object_name(file, frame, &name);
    if (e) return e;
    if (name != g.win_name || record->offset || record->pitch != g.win_pitch || record->width != g.win_width ||
        record->height != g.win_height) return -EINVAL;
    if (count > 32u || (count && !rect)) return -EINVAL;
    if (!count) return 0;   /* the idle proof alone: every copy completed inside its request */
    /* One window origin for every rectangle (destination - source). */
    const long ox = (long)rect[0][2] - (long)rect[0][0], oy = (long)rect[0][3] - (long)rect[0][1];
    int box[32][4];
    for (unsigned i = 0; i < count; i++) {
        const uint32_t *q = rect[i];
        if (!q[4] || !q[5] || (long)q[2] - (long)q[0] != ox || (long)q[3] - (long)q[1] != oy ||
            q[0] + q[4] > g.win_width || q[1] + q[5] > g.win_height || q[2] + q[4] > fb->width ||
            q[3] + q[5] > fb->height) return -EINVAL;
        box[i][0] = (int)q[2]; box[i][1] = (int)q[3]; box[i][2] = (int)(q[2] + q[4]); box[i][3] = (int)(q[3] + q[5]);
    }
    e = fbdev_render3d_enter(p->generation);
    if (e) return e;
    e = p->window_submit(p->ctx, g.win_token, (int)ox, (int)oy, (const int (*)[4])box, count);
    fbdev_render3d_leave();
    if (e == -EIO) lose("provider_fault");
    if (!e) { g.presents++; g.window_presents++; }
    else g.present_failures++;
    return e;
}

/* The client's primary file, authenticated by the server's master
 * (drm_getmagic, DRI2Authenticate -> drmAuthMagic). */
static int authenticate_client(void *ctx, struct linuxdrm_file *file)
{
    (void)ctx;
    if (!g.prov || g.lost) return -ENODEV;
    if (g.away) { g.away_refusals++; return -EAGAIN; }   /* c22 */
    unsigned int magic = 0;
    int e = radeon_kms_file_magic(file, &magic);
    if (!e) e = provider_turn(g.prov->authenticate, magic);
    if (!e) g.authentications++;
    return e;
}
static int provider_layout(const struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                           struct ciuki_drm_info *info)
{
    const struct radeon_kms_backend_provider *p = g.prov;
    if (g.lost || s->generation != p->generation) return -ENODEV;
    if (g.away) { g.away_refusals++; return -EAGAIN; }   /* c22 */
    if (!a->width || !a->height || a->width > p->width || a->height > p->height ||
        a->width > 4096 || a->height > 4096) return -EINVAL;
    if ((a->format != 32 && a->format != 16) || a->format != p->bpp ||
        (a->levels != 0 && a->levels != 16 && a->levels != 24)) return -EOPNOTSUPP;
    *info = (struct ciuki_drm_info){ .version = CIUKI_DRM_VERSION, .driver = radeon_kms_renderer(g.host.vendor, g.host.device),
                                     .chipset = g.host.device, .generation = s->generation,
                                     .width = a->width, .height = a->height, .color_bits = a->format,
                                     .depth_bits = a->levels };
    /* A client of the whole mode draws into the server's DRI2 back
     * (DRI2GetBuffers BackLeft of the screen) and presents it. A smaller
     * client gets no back: PRESENT then has nothing to copy (-EOPNOTSUPP),
     * as the provider keeps no CPU copy path into its front. */
    if ((a->kind == CIUKI_DRM_OPEN || a->kind == CIUKI_DRM_BUFFERS) && a->width == p->width && a->height == p->height &&
        !back_acquire()) {
        info->back = g.back_name;
        info->color_pitch = g.back_pitch;
        g.back_offers++;
    }
    g.layouts++;
    return 0;
}
/* PRESENT of the back: the client's GEM handle must name the server's back
 * object (the one its layout named), the whole mode in its pitch; the
 * server copies it into the front with the GPU, ordered after the client's
 * rendering by the module (one ring; radeon_cs's reservation fences). */
static int provider_present(struct linuxdrm_file *file, const struct ciuki_drm_present *record,
                            const struct ciuki_drm_info *lease)
{
    const struct radeon_kms_backend_provider *p = g.prov;
    if (g.lost) return -ENODEV;
    if (g.away) { g.away_refusals++; return -EAGAIN; }   /* c22: libdrm's drmIoctl repeats it */
    /* c22: the back this client imported died with the server's screen (a
     * layout change on the return): the lease is lost, as after a resize
     * whose DRI2 invalidation the client never saw. */
    if (lease && lease->back && lease->back == g.dead_name) return -ENODEV;
    /* c24 (21.42): the server invalidated this back (another mode or size on
     * the same screen): the client asks its buffers again. */
    if (lease && lease->back && lease->back == g.stale_name) { g.stale_refusals++; return -ESTALE; }
    if (!g.back_held || !lease || !lease->back || lease->back != g.back_name) return -EOPNOTSUPP;
    unsigned int name = 0;
    int e = radeon_kms_handle_name(file, record->handle, &name);
    if (e) return e;
    if (name != g.back_name || record->offset || record->pitch != g.back_pitch || record->width != p->width ||
        record->height != p->height || record->cpp * 8u != p->bpp) return -EINVAL;
    e = provider_turn(p->submit, g.back_token);
    if (!e) { g.presents++; g.provider_presents++; }
    else g.present_failures++;
    return e;
}

/* ---- the adapter's owner hook --------------------------------------------------- */
/* The client's ciuki_drm_info for QUERY/OPEN: a buffer-object family
 * (sdk/mesa/device.c bo_device_open): the client's size and bits; the GEM
 * objects live in the module (no heap, texture, AGP or aperture fields). */
static int layout(void *ctx, const struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                  struct ciuki_drm_info *info)
{
    (void)ctx;
    /* c24 (design 21.36/21.41): a window drawable's client on the provider
     * gets its own back (DRI2GetBuffers of a window), never the screen's. */
    if (g.prov && s->window_open) return radeon_kms_backend_window_layout(s, a, info);
    if (g.prov) return provider_layout(s, a, info);
    const struct radeon_engine *e = g.host.engine;
    if (!g.selected || g.lost || !e || s->generation != g.host.generation) return -ENODEV;
    if (!a->width || !a->height || a->width > e->fb.width || a->height > e->fb.height ||
        a->width > 4096 || a->height > 4096) return -EINVAL;
    /* The module presents only the mode's pixel size (PRESENT's cpp). */
    if ((a->format != 32 && a->format != 16) || a->format != e->fb.bpp ||
        (a->levels != 0 && a->levels != 16 && a->levels != 24)) return -EOPNOTSUPP;
    *info = (struct ciuki_drm_info){ .version = CIUKI_DRM_VERSION, .driver = RADEON_KMS_GALLIUM_FAMILY,
                                     .chipset = g.host.device, .generation = s->generation,
                                     .width = a->width, .height = a->height, .color_bits = a->format,
                                     .depth_bits = a->levels };
    /* Round 7 (design 15.5; D18 replaced): a client of the whole mode gets
     * the scanout object's name (front) and pitch (color_pitch): Mesa r300
     * imports it as the DRI2 front buffer the X server names and presents
     * by blitting into it with the GPU (sdk/gallium/r300.c). front 0: the
     * CPU fallback (CIUKI_DRM_IOCTL_PRESENT -> present_bo). */
    unsigned int name = 0, pitch = 0;
    /* fx-gpuhist round 24: never for a window drawable's client (its
     * frame reaches the screen only through the window's boxes,
     * present_window_bo), whatever its size. */
    if (a->kind == CIUKI_DRM_OPEN && !s->window_open && g.loaded && a->width == e->fb.width &&
        a->height == e->fb.height && !radeon_kms_scanout_name(&name, &pitch)) {
        info->front = name;
        info->color_pitch = pitch;
        g.scanout_offers++;
    } else if (g.loaded) {
        radeon_kms_scanout_withdraw();   /* the OPEN after this layout gets no grant */
    }
    g.layouts++;
    return 0;
}

/* fx-gpuhist round 26 (lead decision 2): a frame whose 16-bit layout is not the screen's is converted by the CPU
 * instead of copied by present_bo's platform rows. Sequence as the copy's: the retained CP released, the module's
 * admission and bounded writers' wait for the object (radeon_kms_frame_prep: the CPU may now read it), then inside
 * radeon2d's presenter section (h_enter, the engine idle: the CPU is the scanout's only writer) the object's kernel
 * view is read once and the screen written once (linuxdrm_ciuki_convert_frame -> drm_convert_copy). The scanout is
 * never read. Residual: the frame is read by the CPU from VRAM when it is a VRAM object. */
static int convert_frame(struct linuxdrm_file *file, struct drm_gem_object *frame, const struct ciuki_drm_present *record,
                         const uint32_t (*rect)[6], unsigned count, unsigned mode)
{
    struct radeon_engine *en = g.host.engine;
    if (!en) return -ENODEV;
    int e = radeon_kms_owner_release();
    if (!e) {
        const struct radeon_kms_present plane = { record->handle, record->offset, record->pitch, record->width,
                                                  record->height, record->cpp };
        e = radeon_kms_frame_prep(file, frame, &plane);
    }
    if (!e) e = h_enter(NULL);
    if (!e) {
        e = radeon_engine_idle(en);
        if (!e) e = linuxdrm_ciuki_convert_frame(file, frame, record, &en->fb, rect, count, mode);
        h_leave(NULL);
    }
    if (e) g.present_failures++;
    return e;
}

/* Round 7: the CPU fallback of PRESENT (adapter.h present_bo). The CPU
 * writes the scanout and radeon2d's engine must be proved idle: a CP the
 * owner retained is released first (fences drained, the CP stopped). */
static int present_bo(void *ctx, struct linuxdrm_file *file, const struct ciuki_drm_present *record,
                      const struct ciuki_drm_info *lease)
{
    (void)ctx;
    if (g.prov) return provider_present(file, record, lease);
    (void)lease;
    if (!g.loaded || g.lost) return -ENODEV;
    {   /* fx-gpuhist round 26: a lease whose layout is not the screen's converts (convert_frame) */
        const struct radeon_engine *en = g.host.engine;
        unsigned mode = en ? drm_frame_conversion(&en->fb, false) : 0;
        if (mode) {
            if (!record->width || !record->height || record->cpp * 8u != en->fb.bpp) return -EINVAL;
            const uint32_t whole[1][6] = { { 0, 0, 0, 0, record->width < en->fb.width ? record->width : en->fb.width,
                                             record->height < en->fb.height ? record->height : en->fb.height } };
            return convert_frame(file, NULL, record, whole, 1, mode);
        }
    }
    int e = radeon_kms_owner_release();
    if (!e) {
        const struct radeon_kms_present req = { record->handle, record->offset, record->pitch, record->width,
                                                record->height, record->cpp };
        e = radeon_kms_present(file, &req);
    }
    if (e) g.present_failures++;
    return e;
}

/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW of a window
 * drawable's client (adapter.h present_window_bo; round 25: `frame`, the
 * object the adapter holds, never the record's handle): the object it recorded,
 * copied box by box into the window's visible boxes with present_bo's CPU
 * fallback (the retained CP released first, the module's writers' wait,
 * radeon2d's engine idle inside its presenter section: h_present), the
 * screen the kernel names being this owner's scanout. The GPU path of a
 * whole-mode lease (the client's blit into the scanout object) is never
 * offered to a window's client (layout). No box: nothing of this owner is
 * in flight (every copy completed inside its request). */
static int present_window_bo(void *ctx, struct linuxdrm_file *file, struct drm_gem_object *frame,
                             const struct ciuki_drm_present *record, const struct ciuki_drm_info *lease,
                             const struct fb_device *screen, const uint32_t (*rect)[6], unsigned count)
{
    /* c24 (design 21.41): on the KMS provider the server copies the
     * window's own back through its boxes (DRI2CopyRegion for a window). */
    if (g.prov) return radeon_kms_backend_present_window(ctx, file, frame, record, lease, screen, rect, count);
    (void)ctx;
    const struct radeon_engine *en = g.host.engine;
    if (!g.loaded || g.lost || !en) return -ENODEV;
    if (!screen || screen->width != en->fb.width || screen->height != en->fb.height || screen->bpp != en->fb.bpp ||
        screen->generation != en->fb.generation || record->cpp * 8u != en->fb.bpp) return -EACCES;
    if (!frame || record->width > lease->width || record->height > lease->height || count > RADEON_KMS_PRESENT_RECTS)
        return -EINVAL;
    if (!count) return 0;
    unsigned int r[RADEON_KMS_PRESENT_RECTS][6];
    for (unsigned i = 0; i < count; i++)
        for (unsigned k = 0; k < 6; k++) r[i][k] = rect[i][k];
    int e = radeon_kms_owner_release();
    if (!e) {
        const struct radeon_kms_present plane = { record->handle, record->offset, record->pitch, record->width,
                                                  record->height, record->cpp };
        e = radeon_kms_present_rects(file, frame, &plane, (const unsigned int (*)[6])r, count);
    }
    if (e) g.present_failures++;
    else g.window_presents++;
    return e;
}

static int present_window_convert(void *ctx, struct linuxdrm_file *file, struct drm_gem_object *frame,
                                  const struct ciuki_drm_present *record, const struct ciuki_drm_info *lease,
                                  const struct fb_device *screen, const uint32_t (*rect)[6], unsigned count,
                                  unsigned mode)
{
    (void)ctx;
    const struct radeon_engine *en = g.host.engine;
    if (!g.loaded || g.lost || !en) return -ENODEV;
    if (!screen || screen->width != en->fb.width || screen->height != en->fb.height || screen->bpp != en->fb.bpp ||
        screen->generation != en->fb.generation || record->cpp * 8u != en->fb.bpp) return -EACCES;
    if (!frame || record->width > lease->width || record->height > lease->height || count > RADEON_KMS_PRESENT_RECTS ||
        mode != drm_frame_conversion(screen, false))
        return -EINVAL;
    if (!count) return 0;
    int e = convert_frame(file, frame, record, rect, count, mode);
    if (!e) g.window_presents++;
    return e;
}

/* Round 7: the display worker's poll (adapter.h poll): a parked claim past
 * its hold, or with a mode change waiting, is released. */
static int owner_poll(void *ctx)
{
    (void)ctx;
    if (g.prov || !g.loaded || g.lost) return 0;
    int e = radeon_kms_owner_poll();
    if (e && radeon_kms_owner_state() == RADEON_KMS_LOST) lose(radeon_kms_owner_reason());
    return e;
}

/* ---- render3d backend ---------------------------------------------------------- */
static bool qualified(void *dev, uint32_t generation)
{
    (void)dev;
    if (g.prov) return g.provider_candidate && !g.lost && generation == g.prov->generation;
    return g.selected && !g.lost && generation == g.host.generation;
}
static int no_layout(void *dev, struct render3d_resource *r) { (void)dev; (void)r; return -EOPNOTSUPP; }
static int no_validate(void *dev, const struct render3d_request *q, struct render3d_resource *const r[R3D_REFS])
{ (void)dev; (void)q; (void)r; return -EOPNOTSUPP; }
static int unavailable(void *dev) { (void)dev; return -EOPNOTSUPP; }
static void leave(void *dev) { (void)dev; }
static int no_execute(void *dev, const struct render3d_request *q, struct render3d_resource *const r[R3D_REFS])
{ (void)dev; (void)q; (void)r; return -EOPNOTSUPP; }
/* render3d_device_lost: the service is quarantined for the boot. */
static void quarantine(void *dev)
{
    (void)dev;
    g.selected = false;
    g.provider_candidate = false;
}
static void caps(void *dev, struct ciuki_r3d_caps *out) { (void)dev; *out = (struct ciuki_r3d_caps){0}; }
/* c23 (design 21.37): only the provider keeps its clients' files across a
 * generation change (the module frozen and thawed, the server's VT left and
 * entered, c22); the guest module of radeon2d's own mode ends them. */
static uint32_t lease_epoch(void *dev)
{
    (void)dev;
    return g.prov && !g.lost ? g.lifetime : 0;
}

/* The service: buffers are the module's GEM objects, so the native render3d
 * contexts are software (no heap); the DRM wire is the adapter's. */
static int attach(struct render3d_service *s, const struct render3d_host *host, uint32_t generation)
{
    if (!qualified(NULL, generation)) return -ENODEV;
    if (g.service) return -EBUSY;
    render3d_init(s, host, generation, backend(), &g, (struct render3d_extent){0, 0});
    /* Round 7: present_bo is the CPU fallback (the module's writers' wait
     * and D7 policy, then radeon2d's copy); the GPU path needs no request.
     * poll releases a parked claim. */
    g.owner = (struct linuxdrm_ciuki_owner){ .service = s, .device = NULL, .ctx = &g, .layout = layout,
                                             .present_bo = present_bo, .poll = owner_poll,
                                             .authenticate = authenticate_client,
                                             .present_window_bo = present_window_bo,   /* fx-gpuhist round 24 */
                                             .present_window_convert = present_window_convert,   /* round 26 */
                                             .client_closed = client_closed };   /* fx-radeonops final round */
    int e = linuxdrm_ciuki_register(&g.owner);
    if (e) { s->backend = NULL; s->admission = false; return e; }
    g.registered = true;
    g.service = s;
    g.attaches++;
    return 0;
}

static void detach(struct render3d_service *s, void *dev)
{
    (void)dev;
    if (g.service != s || g.loaded) return;
    if (g.registered) linuxdrm_ciuki_unregister(&g.owner);
    g.registered = false;
    g.service = NULL;
}

/* fx-radeonops final round (adapter.h client_closed; lead review of
 * fx-drmrender, finding 3): the lease holder's file is released, so its
 * DRI2 back and window back go back to the server now. The unreserve may
 * not follow (fx-drmrender: render clients keep the device reserved); when
 * it does, its own release finds nothing held. Same section rules as the
 * unreserve's release (provider_turn; owed while the server is away).
 * Review Low 3: the adapter also calls it when an OPEN is refused after
 * this owner's layout took the back (ld_open), counted the same way. */
static void client_closed(void *ctx)
{
    (void)ctx;
    g.client_closes++;
    if (!g.prov) return;
    back_release(true);
    window_release(true);
}

/* drm.c: before the first client's open, and after its close. */
static int reserve(void *dev)
{
    (void)dev;
    if (g.prov) {
        /* The provider loaded the module (provider.c); its device is bound. */
        if (g.lost) return -ENODEV;
        g.owner.device = radeon_kms_layer_device();
        return g.owner.device ? 0 : -ENODEV;
    }
    if (!g.selected || g.lost) return -ENODEV;
    if (g.loaded) return -EBUSY;
    return module_load();
}
static void unreserve(void *dev)
{
    (void)dev;
    if (g.prov) { back_release(true); window_release(true); g.owner.device = NULL; return; }
    module_unload();
}

static const struct render3d_backend kms_backend = {
    .drm = &linuxdrm_ciuki_driver, .features = 0, .qualified = qualified, .layout = no_layout,
    .validate = no_validate, .enter = unavailable, .leave = leave, .execute = no_execute, .idle = unavailable,
    .quarantine = quarantine, .attach = attach, .detach = detach, .query_caps = caps,
    .reserve = reserve, .unreserve = unreserve, .lease_epoch = lease_epoch,
};
static const struct render3d_backend *backend(void) { return &kms_backend; }
const struct render3d_backend *radeon_kms_backend(void) { return backend(); }

/* ---- the 2D owner's side ------------------------------------------------------- */
void radeon_kms_backend_configure(const struct radeon_kms_backend_host *host)
{
    if (!host) return;
    if (g.loaded || g.service) return;   /* a start without the previous stop: keep the running record */
    g.host = *host;
    g.configured = true;
    unsigned int family = 0, flags = 0;
    bool listed = !radeon_kms_identify(host->vendor, host->device, &family, &flags);
    /* A provider owns its platform independently. A nominated identity
     * alone grants nothing until the actual worker supplies that owner. */
    g.provider_candidate = listed && host->generation;
    g.selected = !g.lost && listed && host->engine && host->generation && host->services && host->register_window &&
                 host->register_bytes && ((host->vram_hold && host->vram_release) || host->heap_end > host->heap_first);
    g.reason = g.lost ? g.reason
             : g.selected ? "selected" : !listed ? "not_listed" : "not_selected";
}

void radeon_kms_backend_forget(void)
{
    if (g.loaded || g.service) return;
    g.configured = false;
    g.selected = false;
    g.provider_candidate = false;
}

bool radeon_kms_backend_selected(void)
{
    /* Pre-R300 has a complete legacy fallback. Select its classic KMS
     * renderer only after the actual DDX provider owns the display. */
    return g.configured && !g.lost && (g.prov ? g.provider_candidate :
        g.selected && radeon_kms_renderer(g.host.vendor, g.host.device) == RADEON_KMS_R300_FAMILY);
}

int radeon_kms_backend_stop(void)
{
    /* c23 (design 21.37): radeon2d's guest stop while the provider is away
     * (the firmware mode's 2D owner leaving before the KMS hand-over) owns
     * nothing of the provider's service: its kept client stays for the
     * return; the provider's release or withdrawal closes it (provide). */
    if (g.service && g.prov && g.away) {
        g.kept_stops++;
        return 0;
    }
    if (g.service) {
        int e = render3d_close(g.service);
        if (e && !render3d_close_retained(g.service, e)) return e;
        if (e) g.service->admission = false;
        if (!g.loaded) {
            if (g.registered) linuxdrm_ciuki_unregister(&g.owner);
            g.registered = false;
            g.service = NULL;
        }
    }
    if (g.loaded) return -EIO;
    int e = radeon_kms_owner_stop();
    if (e == -EBUSY) return -EBUSY;
    /* Round 6: the module is gone (or keeps the device: -EIO, its VRAM
     * stays lent) - radeon2d's VRAM back before its own stop. */
    if (!e) vram_give();
    return e ? -EIO : 0;
}

void radeon_kms_backend_get_stats(struct radeon_kms_backend_stats *out)
{
    *out = (struct radeon_kms_backend_stats){
        .configured = g.configured, .selected = radeon_kms_backend_selected(), .loaded = g.loaded, .lost = g.lost,
        .last_error = g.last_error, .reason = g.reason, .attaches = g.attaches, .loads = g.loads,
        .load_failures = g.load_failures, .unloads = g.unloads, .layouts = g.layouts, .presents = g.presents,
        .scanout_offers = g.scanout_offers, .present_failures = g.present_failures, .marker = mark_names[g.mark],
        .provider = g.prov != NULL, .back_offers = g.back_offers, .provider_presents = g.provider_presents,
        .authentications = g.authentications, .away = g.away, .aways = g.aways, .resumes = g.resumes,
        .away_refusals = g.away_refusals, .window_offers = g.window_offers, .window_presents = g.window_presents,
        .lease_epoch = lease_epoch(NULL), .kept_stops = g.kept_stops,
        .invalidates = g.invalidates, .stale_refusals = g.stale_refusals,
        .back_held = g.back_held, .window_held = g.win_held, .client_closes = g.client_closes };
}

#ifdef CIUKI_RADEON_KMS_BACKEND_HOST
/* Host tests only: a new boot (lost and the D23 marker state are per boot). */
void radeon_kms_backend_reset_for_test(void);
void radeon_kms_backend_reset_for_test(void)
{
    g.lost = false;
    g.mark = MARK_NONE;
    g.agp_armed = false;
    g.configured = g.selected = false;
    g.provider_candidate = false;
    g.reason = "unconfigured";
}
#endif

/* fx-r300 c21 (kms_owner.h): the worker's server operations while its
 * scanout is attached; c22: the same record with `away` at a kept hand-back,
 * NULL when the worker unloads the module (its fallback, its release, its
 * unregister). The withdrawal closes the service's clients first (their DRM
 * files hold the module), then releases the back on the server, inside the
 * display's change. */
void radeon_kms_backend_provide(const struct radeon_kms_backend_provider *p)
{
    if (p && p == g.prov) {
        /* c22 (design 21.35): the same worker's record again. away: the
         * hand-back kept the module and the server (LeaveVT): nothing is
         * closed, every request waits. Back: the server is on its VT again;
         * the same screen keeps the back (DRI2 buffers survive a VT switch),
         * a re-created screen (epoch) took it with it. */
        if (p->away) {
            if (!g.away) g.aways++;
            g.away = true;
            g.reason = g.lost ? g.reason : "provider_away";
            return;
        }
        if (!g.away) return;
        g.away = false;
        g.resumes++;
        if (p->epoch != g.epoch) {
            lifetime_next();   /* c23: the old screen's clients end with it */
            if (g.back_held) g.dead_name = g.back_name;
            if (g.win_held) g.dead_win_name = g.win_name;
            g.back_held = g.release_owed = g.win_held = g.win_release_owed = false;
            g.back_token = g.back_name = g.back_pitch = 0;
            g.win_token = g.win_name = g.win_pitch = g.win_width = g.win_height = 0;
            g.epoch = p->epoch;
            g.invalidations = p->invalidations;
            g.stale_name = g.stale_win_name = 0;
        } else if (p->invalidations != g.invalidations) {
            /* c24 (design 21.42): the same screen of the same server set
             * another mode or size (xf86RandR12CrtcSet/ScreenSetSize): the
             * server invalidated every DRI2 buffer (DRI2InvalidateBuffers)
             * and freed its own. The clients keep their files and this
             * lifetime; the backs they hold are stale. */
            if (g.back_held) g.stale_name = g.back_name;
            if (g.win_held) g.stale_win_name = g.win_name;
            g.back_held = g.release_owed = g.win_held = g.win_release_owed = false;
            g.back_token = g.back_name = g.back_pitch = 0;
            g.win_token = g.win_name = g.win_pitch = g.win_width = g.win_height = 0;
            g.invalidations = p->invalidations;
            g.invalidates++;
        } else {
            if (g.release_owed) back_release(true);
            if (g.win_release_owed) window_release(true);
        }
        g.reason = g.lost ? g.reason : "provider";
        return;
    }
    if (!p) {
        if (g.service) {
            int e = render3d_close(g.service);
            if (e && !render3d_close_retained(g.service, e)) klog("[3d] radeon-kms provider close error=%d", e);
            if (e) g.service->admission = false;
            if (g.registered) linuxdrm_ciuki_unregister(&g.owner);
            g.registered = false;
            g.service = NULL;
        }
        if (g.away) {
            /* The server is away: its screen's buffers go with its close. */
            g.back_held = g.release_owed = g.win_held = g.win_release_owed = false;
            g.back_token = g.back_name = g.back_pitch = 0;
            g.win_token = g.win_name = g.win_pitch = g.win_width = g.win_height = 0;
        }
        back_release(false);
        window_release(false);
        g.prov = NULL;
        g.away = false;
        g.dead_name = g.dead_win_name = 0;
        g.stale_name = g.stale_win_name = 0;
        g.owner.device = NULL;
        g.reason = g.lost ? g.reason : "provider_withdrawn";
        return;
    }
    if (g.loaded || !p->authenticate || !p->acquire || !p->submit || !p->release || !p->generation) return;
    g.prov = p;
    lifetime_next();   /* c23 */
    g.back_held = g.release_owed = g.win_held = g.win_release_owed = false;
    g.away = p->away;
    g.epoch = p->epoch;
    g.invalidations = p->invalidations;
    g.dead_name = g.dead_win_name = 0;
    g.stale_name = g.stale_win_name = 0;
    g.reason = g.lost ? g.reason : "provider";
}

bool radeon_kms_backend_attempt_retained(void)
{
    return false; /* attempt history is diagnostic; live faults use g.lost */
}

/* fx-kmod K2: the one name radeon2d's kms_host.c links against (kms_owner.h). */
const struct radeon_kms_backend_operations radeon_kms_backend_operations = {
    .configure = radeon_kms_backend_configure, .selected = radeon_kms_backend_selected,
    .backend = radeon_kms_backend, .stop = radeon_kms_backend_stop, .forget = radeon_kms_backend_forget,
    .attempt_retained = radeon_kms_backend_attempt_retained,
    .provide = radeon_kms_backend_provide,
};
