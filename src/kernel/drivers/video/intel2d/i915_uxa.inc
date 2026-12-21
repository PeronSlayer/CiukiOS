/* SPDX-License-Identifier: GPL-2.0-only
 * fx-intelops round 4 (docs/design/intel-ddx-port.md "Round 4"): the
 * persistent i915 KMS provider's X server. xf86-video-intel 2.21.15 runs
 * as the DRM master on the Linux v6.1.100 module (intelddx/uxa_port.c,
 * linked in INTEL.CKM): its front is the desktop's framebuffer and intel2d's
 * 2D operations are its UXA hooks. Included by i915_platform.c after
 * i915_kms.inc; no upstream C file is included.
 *
 * The sequence is Linux's with an X server on the module:
 * - Start (Xorg InitOutput on the bound module): the server's PciProbe,
 *   PreInit, ScreenInit and EnterVT through the native DDX services
 *   (intel_i915_ddx_services, the kernel's lazy BO aliases) at the console's
 *   size and depth. Its front (intel_uxa_create_screen_resources) goes on
 *   every CRTC (xf86SetDesiredModes).
 * - Publication: after every module operation the owner publishes what the
 *   planes scan out (kms_console_leave). While the server is the master,
 *   that is the server's front, read from the module's committed state
 *   (i915_port_scanout: its fenced GGTT view, linear through the aperture),
 *   so the desktop's CPU drawing reaches the same pixels as the server's.
 * - 2D (intel2d engine delegate): fbdev's fills and copies are UXA's solid
 *   and copy hooks on the screen pixmap, each submitted and awaited
 *   (intel_uxa_sync: the front back in the GTT domain), so the CPU may draw
 *   after every operation. fbdev holds the presenter while it draws and a
 *   display operation takes the reservation before the presenter, so the
 *   operation only tries the reservation (w32_render3d_try_locked) and
 *   draws on the CPU when another task holds it, as when UXA falls back.
 *   Such an operation changes no plane: the console hooks of its module
 *   operation leave fbdev's view as it is (uxa.op, written only by the
 *   reservation's holder).
 * - PRESENT while the server is the master: its DRI2 copy of the client's
 *   object (intel_uxa_present: I830DRI2CopyRegion on a WindowRec), the
 *   object named by its flink name (i915_port_flink), as an X server copies
 *   a DRI2 drawable's back buffer; the module's own copy into the committed
 *   scanout serves only the console (present.c: refused while a file is
 *   the master). The copy's scan-line wait (on the covering CRTC's pipe) is
 *   admitted by the batch verifier for the server's file on the pipes the
 *   publication recorded (i915_port_scanout), until the server leaves its
 *   VT or closes (i915_port_server_clear).
 * - The console's operations (mode inventory and mode set, the firmware's
 *   display, blanking) run while the server is away: LeaveVT (DropMaster)
 *   first, the console's operation on the module, then EnterVT at the
 *   console's size (xf86VTSwitch around a console's own use of the display;
 *   a new size is a new screen generation, xf86SetDesiredModes on a new
 *   front). Blanking is the server's DPMS (xf86DPMSSet), not the console's.
 * - Stop: CloseScreen and FreeScreen through the server before the module
 *   goes (the primary file's lastclose restores the console).
 * Kernel log records: "[display] i915 uxa start|stop|away|back|fault". */
#include "../intelddx/uxa_port.h"
#pragma weak intel_uxa_start
#pragma weak intel_uxa_fill
#pragma weak intel_uxa_copy
#pragma weak intel_uxa_sync
#pragma weak intel_uxa_leave
#pragma weak intel_uxa_enter
#pragma weak intel_uxa_surface
#pragma weak intel_uxa_retire
#pragma weak intel_uxa_destroy
#pragma weak intel_uxa_destroy_ready
#pragma weak intel_uxa_drm_file
#pragma weak intel_uxa_fault
#pragma weak intel_uxa_present
#pragma weak xddx_dpms

static struct {
    struct xddx *server;
    struct xddx_services sv;
    struct intel_uxa_surface front;
    struct xddx_layout layout;
    struct xddx_mode mode;
    struct xddx_pci pci;
    struct accel_ops ops;
    const void *view;                 /* the owner's aperture view of the published front */
    uint32_t view_offset, view_bytes;
    bool away, op, cpu_safe, quarantined, retirement_pending;
    /* fx-intelops round 10 (review r3 finding 4): CloseScreen completed, the
     * module's stop refused for a transient reason; the module's console
     * waits for the next poll (uxa_closed_publish). */
    bool closed_pending;
    const char *reason;
    uint32_t starts, stops, fills, copies, busy, fallbacks, aways;
} uxa;

/* ---- the server's services (xddx_services): memory, clock and log ------- *
 * The KMS driver maps, reads and writes nothing through the legacy services
 * (its registers and memory are the module's; I830PreInit with KMS maps no
 * BAR): those refuse, as RADEON.CKM's KMS server's (kms_host.c). */
static int sv_map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{ (void)ctx; (void)kind; (void)physical; (void)bytes; if (out) *out = NULL; return -EPERM; }
static void sv_unmap(void *ctx, enum xddx_map_kind kind, void *address, uint32_t bytes)
{ (void)ctx; (void)kind; (void)address; (void)bytes; }
static uint32_t sv_reg_read(void *ctx, uint32_t offset, unsigned width)
{ (void)ctx; klog("[display] i915 uxa refused register read offset=%x width=%u", offset, width); return 0; }
static void sv_reg_write(void *ctx, uint32_t offset, unsigned width, uint32_t value)
{ (void)ctx; (void)value; klog("[display] i915 uxa refused register write offset=%x width=%u", offset, width); }
static uint8_t sv_port_in(void *ctx, uint16_t port)
{ (void)ctx; klog("[display] i915 uxa refused port read port=%x", port); return 0xff; }
static void sv_port_out(void *ctx, uint16_t port, uint8_t value)
{ (void)ctx; (void)value; klog("[display] i915 uxa refused port write port=%x", port); }
static void sv_delay(void *ctx, unsigned us)
{
    (void)ctx;
    uint64_t end = ktime_ticks() + (us + 999u) / 1000u;
    while (ktime_ticks() < end) task_sleep_ms(1);
}
static uint64_t sv_now(void *ctx) { (void)ctx; return ktime_ticks() * 1000u; }
/* INTEL.CKM imports only CKM_EXPORT names: kmalloc, not kzalloc. */
static void *sv_alloc(void *ctx, size_t bytes)
{
    (void)ctx;
    void *p = (kmalloc)(bytes);
    if (p) memset(p, 0, bytes);
    return p;
}
static void sv_free(void *ctx, void *p, size_t bytes) { (void)ctx; (void)bytes; if (p) kfree(p); }
static void sv_log(void *ctx, const char *format, va_list args)
{
    (void)ctx;
    char line[160];
    kvsnprintf(line, sizeof(line), format, args);
    klog("[display] i915 uxa server: %s", line);
}

static bool uxa_linked(void)
{
    return intel_uxa_start && intel_uxa_fill && intel_uxa_copy && intel_uxa_sync && intel_uxa_leave &&
        intel_uxa_enter && intel_uxa_surface && intel_uxa_destroy && intel_uxa_drm_file && intel_uxa_fault &&
        intel_uxa_present && xddx_dpms;
}
/* The server is the master and its front is this owner's to publish. */
static bool uxa_master(void) { return uxa.server && uxa.front.handle && !uxa.away && !uxa.quarantined; }
static bool uxa_waiting(void) { return (uxa.server && uxa.quarantined) || uxa.closed_pending; }
static bool uxa_closed_waiting(void) { return uxa.closed_pending; }
static struct linuxdrm_file *uxa_file(void)
{
    return uxa.server ? linuxdrm_native_layer_file(&platform.ddx, intel_uxa_drm_file(uxa.server)) : NULL;
}
static bool uxa_usable(void) { return uxa_master() && uxa.view && !platform.lost && !platform.firmware; }
static bool uxa_fault_result(int error)
{
    return error == -EIO || error == -EFAULT || platform.lost ||
        (uxa.server && (uxa.quarantined || uxa.op) && intel_uxa_fault(uxa.server));
}

static void uxa_view_drop(void)
{
    if (uxa.view) intel2d_i915_aperture_unmap(uxa.view, uxa.view_bytes);
    uxa.view = NULL; uxa.view_offset = uxa.view_bytes = 0;
}
/* fx-intelops round 10 (review r3 finding 7): once the server is gone, the
 * X front's view is unmapped only after fbdev no longer maps it (a stop
 * runs inside fbdev's change, which replaces or revokes the view after the
 * stop returns: change_idle). Called from the poll, the stop, the start and
 * after a desktop frame. */
static void uxa_view_release(void)
{
    if (!uxa.view || uxa.server) return;
    const struct fb_device *fb = fbdev_get();
    if (fb && fb->mapped && (const void *)fb->mapped == uxa.view) return;
    uxa_view_drop();
}
/* kms_shutdown_locked after a refused uxa_destroy_locked: 1, the server is
 * kept (its front and file intact, or a failed CloseScreen retained for
 * retirement); -1, the server without its file and no retirement; 0, the
 * server is gone (CloseScreen completed). */
static int uxa_server_state(void)
{
    if (!uxa.server) return 0;
    return uxa_file() || uxa.retirement_pending ? 1 : -1;
}
static void uxa_cpu_refuse(void) { uxa.cpu_safe = false; }
static void uxa_quarantine(const char *why)
{
    if (!uxa.quarantined) klog("[display] i915 uxa fault reason=%s server=%s", why,
                               uxa.server ? intel_uxa_fault(uxa.server) ? intel_uxa_fault(uxa.server) : "-" : "-");
    uxa.quarantined = true;
    uxa.cpu_safe = false;
    uxa.reason = why;
    __atomic_store_n(&platform.view.engine->delegate, &uxa.ops, __ATOMIC_RELEASE);
    if (!platform.retiring && !fbdev_kms_begin()) fbdev_kms_end(false, false);
}

/* kms_console_leave while the server is the master: its front, as the
 * planes scan it out, becomes fbdev's framebuffer. */
static int uxa_publish(const struct i915_port_console *c, bool *drawable)
{
    struct linuxdrm_file *f = linuxdrm_native_layer_file(&platform.ddx, intel_uxa_drm_file(uxa.server));
    if (!f) return -ENODEV;
    struct i915_port_scanout sc;
    int e = i915_port_scanout(platform.port, f, uxa.front.handle, &sc);
    if (e) return e;
    uint64_t bytes = (uint64_t)sc.pitch * sc.height;
    if (sc.width != uxa.front.width || sc.height != uxa.front.height || sc.pitch != uxa.front.pitch ||
        sc.bpp != uxa.front.bpp || bytes > sc.bytes || sc.physical < platform.view.aperture_bus) return -EINVAL;
    const void *view = uxa.view;
    if (!view || uxa.view_offset != sc.offset || uxa.view_bytes != (uint32_t)bytes) {
        view = intel2d_i915_aperture_map(sc.offset, (uint32_t)bytes);
        if (!view) return -ENOMEM;
    }
    struct kms_mode *m = kms_mode_add(sc.width, sc.height, sc.bpp, c->refresh);
    if (m) platform.mode_id = (uint16_t)(KMS_MODE_FIRST + (unsigned)(m - kms_modes));
    struct fb_device next = {.width = sc.width, .height = sc.height, .pitch = sc.pitch, .size = (uint32_t)bytes,
        .phys = sc.physical, .mapped = (void *)view, .bpp = (uint8_t)sc.bpp,
        .red_size = (uint8_t)sc.red_length, .red_pos = (uint8_t)sc.red_offset,
        .green_size = (uint8_t)sc.green_length, .green_pos = (uint8_t)sc.green_offset,
        .blue_size = (uint8_t)sc.blue_length, .blue_pos = (uint8_t)sc.blue_offset,
        .mode_id = platform.mode_id, .present = true};
    gen_t before = fbdev_get()->generation;
    e = fbdev_kms_publish(&next);
    if (e) {
        if (view != uxa.view) intel2d_i915_aperture_unmap(view, (uint32_t)bytes);
        return e;
    }
    if (view != uxa.view) {
        uxa_view_drop();
        uxa.view = view; uxa.view_offset = sc.offset; uxa.view_bytes = (uint32_t)bytes;
    }
    platform.view.fb = *fbdev_get();
    platform.generation = platform.qualified_generation = platform.view.fb.generation;
    platform.refresh = c->refresh;
    if (before != platform.generation && display_kms_changed) display_kms_changed();
    __atomic_store_n(&platform.view.engine->delegate, &uxa.ops, __ATOMIC_RELEASE);
    *drawable = true;
    return i915_port_console_retire(platform.port);
}

/* ---- intel2d's 2D operations on the server (engine delegate) ------------ */
struct uxa_op { int kind; const struct fb_rect *r; uint32_t pixel; int32_t dx, dy; bool entered, synced; };
enum { UXA_FILL, UXA_COPY, UXA_SYNC };
static int uxa_op_run(void *arg)
{
    struct uxa_op *o = arg;
    int e = 0;
    if (o->kind == UXA_FILL) e = intel_uxa_fill(uxa.server, o->r->x, o->r->y, o->r->width, o->r->height, o->pixel);
    else if (o->kind == UXA_COPY)
        e = intel_uxa_copy(uxa.server, o->r->x, o->r->y, o->dx, o->dy, o->r->width, o->r->height);
    /* Submitted and awaited: the CPU's drawing may follow at once. A UXA
     * fallback ran nothing; the wait still proves the front idle. */
    int s = intel_uxa_sync(uxa.server);
    o->synced = !s;
    return s ? s : e;
}
/* The reservation's holder only: the flag the console hooks read. */
static int uxa_op_locked(void *arg)
{
    ((struct uxa_op *)arg)->entered = true;
    if (!uxa_usable()) return -EOPNOTSUPP;
    bool outer = uxa.op;
    uxa.op = true;
    uxa.cpu_safe = false;
    int e = intel_i915_ddx_call(uxa_op_run, arg);
    uxa.op = outer;
    if (uxa_fault_result(e)) {
        uxa_quarantine("operation_failed");
        if (!platform.lost) (void)kms_retain_uxa();
        return -EIO;
    }
    uxa.cpu_safe = ((struct uxa_op *)arg)->synced && !uxa.quarantined;
    return e;
}
static int uxa_op(struct uxa_op *o)
{
    if (!uxa_usable()) return -EOPNOTSUPP;
    o->entered = false;
    int e = w32_render3d_try_locked(uxa_op_locked, o);
    if (!o->entered) {
        uxa.busy++;            /* another task holds the reservation: nothing ran */
        return -EOPNOTSUPP;
    }
    /* Refused before the driver (a rectangle outside the screen, the
     * server busy with a mapping) or UXA's fallback: nothing was drawn,
     * and every earlier operation was awaited. */
    if (!e || e == -EOPNOTSUPP || e == -EINVAL || e == -EBUSY) {
        uxa.cpu_safe = o->synced && !uxa.quarantined && !platform.lost;
        if (e) uxa.fallbacks++;
        return uxa.cpu_safe ? (e ? -EOPNOTSUPP : 0) : -EIO;
    }
    /* Resource/authority/back-pressure errors do not poison the server.
     * The next request can retry. Synchronization ran even on fallback. */
    return e;
}
static int uxa_fill_op(void *ctx, const struct fb_rect *r, uint32_t pixel)
{
    (void)ctx;
    struct uxa_op o = {.kind = UXA_FILL, .r = r, .pixel = pixel};
    int e = uxa_op(&o);
    if (!e) uxa.fills++;
    return e;
}
static int uxa_copy_op(void *ctx, const struct fb_rect *r, int32_t dx, int32_t dy)
{
    (void)ctx;
    struct uxa_op o = {.kind = UXA_COPY, .r = r, .dx = dx, .dy = dy};
    int e = uxa_op(&o);
    if (!e) uxa.copies++;
    return e;
}
static int uxa_sync_op(void *ctx)
{
    (void)ctx;
    if (uxa.cpu_safe) return 0;
    if (uxa.quarantined || platform.lost) return -EIO;
    struct uxa_op o = {.kind = UXA_SYNC};
    int e = uxa_op(&o);
    return e == -EOPNOTSUPP && uxa.cpu_safe ? 0 : e;
}
static unsigned uxa_caps_op(void *ctx) { (void)ctx; return uxa_usable() ? 1u : 0u; }
static bool uxa_cpu_ready_op(void *ctx) { (void)ctx; return uxa.cpu_safe; }

/* ---- start, away and back, stop (reservation held) ---------------------- */
static int uxa_layout(const struct i915_port_console *c, struct xddx_layout *layout, struct xddx_mode *mode)
{
    unsigned depth = c->red_length + c->green_length + c->blue_length;
    if ((c->bpp != 32 || depth != 24) && (c->bpp != 16 || depth != 16)) return -EINVAL;
    /* The console's visible size (every output shows it) is the screen's;
     * the driver chooses its front's pitch and tiling (I830PreInit,
     * intel_uxa_create_screen_resources). */
    *layout = (struct xddx_layout){.bpp = c->bpp, .depth = depth, .pitch_pixels = c->width};
    *mode = (struct xddx_mode){.width = c->width, .height = c->height};
    return 0;
}
struct uxa_run { int (*fn)(void); };
static int uxa_run_start(void)
{
    struct xddx *p = NULL;
    struct intel_uxa_surface front;
    int e = intel_uxa_start(&uxa.pci, &uxa.sv, &uxa.layout, &uxa.mode, &p, &front);
    uxa.server = p;                 /* a failed start is destroyed by the caller */
    if (!e) uxa.front = front;
    return e;
}
static int uxa_run_leave(void) { return intel_uxa_leave(uxa.server); }
static int uxa_run_enter(void)
{
    int e = intel_uxa_enter(uxa.server, &uxa.layout, &uxa.mode);
    struct intel_uxa_surface front;
    if (!e) e = intel_uxa_surface(uxa.server, &front);
    if (!e) uxa.front = front;
    return e;
}
static int uxa_run_destroy(void)
{
    int e = intel_uxa_destroy(uxa.server);
    if (!e) uxa.server = NULL;
    return e;
}
static int uxa_scope(void *arg) { return ((const struct uxa_run *)arg)->fn(); }
static int uxa_call(int (*fn)(void))
{
    struct uxa_run r = {fn};
    return intel_i915_ddx_call(uxa_scope, &r);
}
static int uxa_destroy_locked(void)
{
    if (uxa.retirement_pending) return -EBUSY;
    if (!uxa.server) {
        /* Under a stop (retiring) the delegate stays as it is until the
         * module's destroy (kms_shutdown_locked). */
        if (!platform.retiring) __atomic_store_n(&platform.view.engine->delegate, NULL, __ATOMIC_RELEASE);
        return 0;
    }
    int ready = intel_uxa_destroy_ready ? intel_uxa_destroy_ready(uxa.server) : -ENOSYS;
    if (ready) {
        /* Round 10 (review r3 finding 9b): a fault latched outside an
         * operation (no quarantine yet) makes release_ready refuse forever.
         * Quarantine it and schedule the retirement, as an operation's
         * fault does; the stop is refused meanwhile. */
        if (intel_uxa_fault(uxa.server) && !uxa.quarantined) {
            uxa_quarantine("destroy_fault");
            int r = kms_retain_uxa();
            if (platform.lost) return r;
        }
        return ready;
    }
    struct intel_uxa_surface saved = uxa.front;
    const struct accel_ops *delegate = __atomic_load_n(&platform.view.engine->delegate, __ATOMIC_ACQUIRE);
    bool cpu_safe = uxa.cpu_safe;
    /* Round 10 (review r3 finding 7): inside a stop, fbdev keeps the X
     * front's view until its change replaces it: a refusing delegate, not
     * none, so no CPU write reaches the view while it is torn down. */
    if (platform.retiring) {
        uxa.cpu_safe = false;
        __atomic_store_n(&platform.view.engine->delegate, &uxa.ops, __ATOMIC_RELEASE);
    } else __atomic_store_n(&platform.view.engine->delegate, NULL, __ATOMIC_RELEASE);
    uxa.front.handle = 0;           /* nothing of the server's is published from here */
    i915_port_server_clear(platform.port);   /* no scan-line wait of the server's after this */
    int e = uxa_call(uxa_run_destroy);
    if (e) {
        uxa.front = saved;
        if (uxa_fault_result(e)) { uxa_quarantine("destroy_refused"); (void)kms_retain_uxa(); }
        else {
            /* The view never moved. Re-register its scan-line permissions
             * without entering fbdev under the caller's changing flag.
             * Round 10 (finding 9a): an away server's front is not
             * published (LeaveVT cleared its permissions); re-registering
             * it would fail and abandon a healthy device. */
            if (saved.handle && !uxa.away) {
                struct i915_port_scanout sc;
                struct linuxdrm_file *file = uxa_file();
                if (!file || i915_port_scanout(platform.port,file,saved.handle,&sc))
                    return kms_abandon("uxa_republish");
            }
            uxa.cpu_safe = cpu_safe;
            __atomic_store_n(&platform.view.engine->delegate, delegate, __ATOMIC_RELEASE);
        }
        klog("[display] i915 uxa stop error=%d", e);
        return e;
    }
    /* A render file can keep lastclose from running (failed VT entry or
     * leave). Check the committed planes, then ask upstream's fbdev client
     * to restore its console before releasing the X front's CPU alias. */
    struct i915_port_console c;
    e = kms_result(i915_port_console(platform.port, &c));
    if (!e && c.master) e = kms_result(i915_port_console_restore(platform.port));
    if (e) return e;
    /* Round 10 (finding 7): unmapped now only if fbdev already replaced it
     * (the publication of the restore above, outside a stop); else after
     * fbdev's change (uxa_view_release). */
    uxa_view_release();
    uxa.away = uxa.quarantined = false;
    uxa.retirement_pending = false;
    uxa.stops++;
    klog("[display] i915 uxa stop");
    return 0;
}
static int uxa_start_locked(void *arg)
{
    (void)arg;
    if (!uxa_linked()) return -ENOSYS;
    if (uxa.quarantined || uxa.closed_pending) return -EIO;
    uxa_view_release();
    if (uxa.server || !platform.port || platform.lost || platform.firmware || !platform.pci) return -EBUSY;
    struct i915_port_console c;
    int e = kms_result(i915_port_console(platform.port, &c));
    if (e) return e;
    if (c.master || c.suspended) return -EBUSY;
    e = uxa_layout(&c, &uxa.layout, &uxa.mode);
    if (e) return e;
    uxa.sv = (struct xddx_services){.map = sv_map, .unmap = sv_unmap, .reg_read = sv_reg_read,
        .reg_write = sv_reg_write, .port_in = sv_port_in, .port_out = sv_port_out, .delay_us = sv_delay,
        .now_us = sv_now, .alloc = sv_alloc, .free = sv_free, .log = sv_log};
    /* The kernel's lazy native aliases (the NULL mapper). */
    e = intel_i915_ddx_services(&uxa.sv, NULL);
    if (e) return e;
    const struct pci_func *pci = platform.pci;
    uxa.pci = (struct xddx_pci){.vendor = 0x8086, .device = platform.view.device, .revision = platform.view.revision, .primary = true,
        .bus = pci->bus, .dev = pci->dev, .func = pci->fn};
    /* The BARs as the bound function decodes them (gen2: GMADR, MMADR;
     * gen3: MMADR, IOBAR, GMADR, GTTADR; intel-gtt.c i830_setup and
     * i9xx_setup): 512 KiB of registers, the aperture, a 256 KiB GTT. */
    const struct intel2d_i915_view *v = &platform.view;
    if (v->gen3) {
        uxa.pci.bar[0] = v->mmio_bus; uxa.pci.bar_bytes[0] = 512u << 10;
        uxa.pci.bar[1] = pci->bar[1] & ~3u; uxa.pci.bar_bytes[1] = 8;
        uxa.pci.bar[2] = v->aperture_bus; uxa.pci.bar_bytes[2] = v->aperture_bytes;
        uxa.pci.bar[3] = v->gtt_bus; uxa.pci.bar_bytes[3] = 256u << 10;
    } else {
        uxa.pci.bar[0] = v->aperture_bus; uxa.pci.bar_bytes[0] = v->aperture_bytes;
        uxa.pci.bar[1] = v->mmio_bus; uxa.pci.bar_bytes[1] = 512u << 10;
    }
    uxa.pci.bar0 = uxa.pci.bar[0];
    uxa.ops = (struct accel_ops){.ctx = &uxa, .sync = uxa_sync_op, .fill_rect = uxa_fill_op,
        .copy_rect = uxa_copy_op, .capabilities = uxa_caps_op, .cpu_ready = uxa_cpu_ready_op};
    uxa.away = uxa.quarantined = false;
    uxa.cpu_safe = true;
    e = uxa_call(uxa_run_start);
    if (e) {
        klog("[display] i915 uxa start error=%d fault=%s", e,
             uxa.server && intel_uxa_fault(uxa.server) ? intel_uxa_fault(uxa.server) : "-");
        int d = uxa_destroy_locked();
        if (d) return d;
        return e;
    }
    uxa.starts++;
    klog("[display] i915 uxa start %ux%u bpp=%u pitch=%u tiling=%u published=%u", uxa.front.width,
         uxa.front.height, uxa.front.bpp, uxa.front.pitch, uxa.front.tiling, uxa.view != NULL);
    return uxa.view ? 0 : -EIO;
}
/* xf86VTSwitch around the console's own use of the display. */
static int uxa_away_locked(void)
{
    if (uxa.retirement_pending) return -EBUSY;
    if (!uxa.server || uxa.away) return 0;
    __atomic_store_n(&platform.view.engine->delegate, NULL, __ATOMIC_RELEASE);
    /* The console's operation may switch pipes off: the server's batches
     * wait for no scan line until its front is published again. */
    i915_port_server_clear(platform.port);
    int e = uxa_call(uxa_run_leave);
    if (e) {
        if (!uxa_fault_result(e)) return e;
        /* The server keeps the master: CloseScreen ends it, and the
         * primary file's lastclose gives the console back. */
        uxa_quarantine("leave_failed");
        (void)kms_retain_uxa(); return e;
    }
    uxa.away = true;
    uxa.aways++;
    klog("[display] i915 uxa away");
    return 0;
}
static int uxa_back_locked(void)
{
    if (uxa.retirement_pending) return -EBUSY;
    if (!uxa.server || !uxa.away) return 0;
    if (!platform.port || platform.lost || platform.firmware) return -ENODEV;
    struct i915_port_console c;
    int e = kms_result(i915_port_console(platform.port, &c));
    if (!e) e = uxa_layout(&c, &uxa.layout, &uxa.mode);
    if (e) return e;
    uxa.away = false;              /* the EnterVT's operation publishes the front */
    e = uxa_call(uxa_run_enter);
    if (e) {
        if (!uxa_fault_result(e)) { uxa.away = true; return e; }
        uxa_quarantine("enter_failed");
        (void)kms_retain_uxa(); return e;
    }
    klog("[display] i915 uxa back %ux%u published=%u", uxa.front.width, uxa.front.height, uxa.view != NULL);
    return uxa.view ? 0 : -EIO;
}
/* A console operation with the server away for its duration. */
static int uxa_console_op(int (*fn)(void *), void *arg)
{
    if (uxa.retirement_pending || uxa.closed_pending) return -EBUSY;
    bool server = uxa.server && !uxa.away;
    if (server) {
        int e = uxa_away_locked();
        if (e) return e;
    }
    int e = fn(arg);
    if (server && !platform.firmware) {
        int b = uxa_back_locked();
        if (!e) e = b;
    }
    return e;
}
/* xf86DPMSSet through the server: the master's outputs (DPMSModeOff 3,
 * DPMSModeOn 0; X11/extensions/dpmsconst.h). */
static int uxa_dpms_mode;
static int uxa_run_dpms(void) { return xddx_dpms(uxa.server, uxa_dpms_mode); }
static int uxa_blank_locked(bool blank)
{
    uxa_dpms_mode = blank ? 3 : 0;
    bool outer = uxa.op;
    uxa.op = true;
    int e = uxa_call(uxa_run_dpms);
    uxa.op = outer;
    if (uxa_fault_result(e)) {
        uxa_quarantine("dpms_failed");
        if (!platform.lost) (void)kms_retain_uxa();
    }
    return e;
}
static bool uxa_in_op(void) { return uxa.op; }
/* The module operation of a UXA 2D primitive ended. A fault unwound it
 * inside the module (or the module was lost): the server's and the
 * front's state are unknown, so nothing draws on the front again. fbdev
 * holds the presenter (owned): its view is blocked as after any failed
 * operation. */
static void uxa_op_leave(int error)
{
    if (!uxa_fault_result(error)) return;
    uxa_quarantine("operation_unwound");
    platform.console_error = error ? error : -EIO;
    if (!platform.lost) (void)kms_retain_uxa();
    if (!fbdev_kms_begin()) fbdev_kms_end(false, false);
}

/* ---- PRESENT while the server is the master (reservation held) ---------- */
static struct {
    uint32_t name, pitch, width, height;
    int x, y;
    struct intel_uxa_box boxes[I915_PORT_PRESENT_RECTS];
    unsigned count;
} uxa_frame;
static int uxa_run_present(void)
{
    return intel_uxa_present(uxa.server, uxa_frame.name, uxa_frame.pitch, uxa_frame.width, uxa_frame.height,
                             uxa_frame.x, uxa_frame.y, uxa_frame.boxes, uxa_frame.count);
}
/* rect NULL: the whole frame at (0, 0) (CIUKI_DRM_IOCTL_PRESENT, a
 * full-screen client); else PRESENT_WINDOW's boxes {source x, y,
 * destination x, y, width, height}, every one at the window's origin. */
static int uxa_present_frame(struct linuxdrm_file *file, uint32_t handle, struct drm_gem_object *held,
                             const struct ciuki_drm_present *r, const uint32_t (*rect)[6], unsigned count)
{
    const struct fb_device *fb = &platform.view.fb;
    if (!uxa_usable()) return -EAGAIN;
    /* A DRI2 buffer has no offset (DRI2BufferRec); Mesa's Intel clients
     * present level 0 of their colour buffer (sdk/gallium/i915.c:
     * resource_get_handle's offset). */
    if (r->offset || r->cpp * 8u != fb->bpp || r->width > 32767 || r->height > 32767) return -EINVAL;
    if (count > I915_PORT_PRESENT_RECTS) return -EINVAL;
    int x = 0, y = 0;
    unsigned n = 0;
    if (!rect) {
        uint32_t w = r->width < fb->width ? r->width : fb->width, h = r->height < fb->height ? r->height : fb->height;
        uxa_frame.boxes[n++] = (struct intel_uxa_box){0, 0, (int16_t)w, (int16_t)h};
    } else {
        if (!count) return 0;
        x = (int)rect[0][2] - (int)rect[0][0];
        y = (int)rect[0][3] - (int)rect[0][1];
        for (unsigned i = 0; i < count; i++) {
            if ((int)rect[i][2] - (int)rect[i][0] != x || (int)rect[i][3] - (int)rect[i][1] != y) return -EINVAL;
            uxa_frame.boxes[n++] = (struct intel_uxa_box){(int16_t)rect[i][2], (int16_t)rect[i][3],
                (int16_t)(rect[i][2] + rect[i][4]), (int16_t)(rect[i][3] + rect[i][5])};
        }
    }
    bool outer = uxa.op;
    uxa.op = true;          /* flink, copy and put change no plane */
    uint32_t name = 0, kept = 0;
    int e = i915_port_flink(file, handle, held, &name, &kept);
    if (e) { uxa.op = outer; return e; }
    uxa_frame.name = name; uxa_frame.pitch = r->pitch; uxa_frame.width = r->width; uxa_frame.height = r->height;
    uxa_frame.x = x; uxa_frame.y = y; uxa_frame.count = n;
    e = uxa_call(uxa_run_present);
    /* The server's GEM_OPEN handle went with its copy (intel_uxa_present
     * unreferences the BO): the port's handle is the name's last one. */
    int put = i915_port_flink_put(kept);
    uxa.op = outer;
    if (!e) e = put;
    if (uxa_fault_result(e)) {
        uxa_quarantine("present_failed");
        if (!platform.lost) (void)kms_retain_uxa();
    }
    return e;
}

/* Fault quarantine retains the generation until a later serialized poll.
 * Retrying after the active native call unwinds avoids proving retirement
 * from inside the very execution/file reference being retired. */
static bool uxa_render_refused(void) { return uxa.quarantined || uxa.closed_pending; }
static bool uxa_retain_fault(void)
{
    if (!uxa.server || !uxa.quarantined || !platform.port || platform.lost) return false;
    struct i915_port_stats stats;
    i915_port_stats(platform.port, &stats);
    if (stats.fault || linuxdrm_quarantined(i915_port_device(platform.port))) return false;
    if (!uxa.retirement_pending) klog("[display] i915 uxa retirement pending");
    uxa.retirement_pending = true;
    return true;
}
static int uxa_run_retire(void)
{
    int e = intel_uxa_retire ? intel_uxa_retire(uxa.server) : -ENOSYS;
    if (!e) uxa.server = NULL;
    return e;
}
static int uxa_retire_pending(void)
{
    if (!uxa.retirement_pending) return 0;
    if (!uxa_retain_fault()) {
        uxa.retirement_pending=false;
        return platform.lost ? -EIO : kms_abandon("uxa_retirement_authority");
    }
    struct render3d_service *s = platform.service;
    if (platform.ddx.executions || (s && !render3d_drm_exclude(s))) return -EBUSY;
    int e = s && __atomic_load_n(&s->drm_users, __ATOMIC_SEQ_CST) ? -EBUSY : 0;
    /* No unbind/file-count check: this retires X, not the module. Its own
     * file may already be gone after a partially completed CloseScreen. */
    platform.console_error = 0;
    /* Only render3d's unreserve uses stopping; X cleanup needs ddx_access. */
    platform.stopping = true;
    if (!e && s) e = drm_close_excluded(s);
    platform.stopping = false;
    bool guarded = false, closed = false;
    if (!e) { e = fbdev_kms_begin(); guarded = !e; }
    platform.retiring = guarded;
    if (!e) e = i915_port_retire_ready(platform.port);
    if (!e) {
        i915_port_server_clear(platform.port);
        e = uxa_call(uxa_run_retire);
        closed = !e;
    }
    if (!e) {
        /* Original CloseScreen releases master and restores the fbdev
         * client; explicitly verify/restore it if lastclose was postponed. */
        struct i915_port_console c;
        e = i915_port_console(platform.port, &c);
        if (!e && c.master) e = i915_port_console_restore(platform.port);
        if (!e) e = i915_port_retire_ready(platform.port);
    }
    if (s) render3d_drm_unexclude(s);
    if (e && closed && kms_transient(e)) {
        /* fx-intelops round 11 (review r4 finding 5, the class of r3
         * finding 4): CloseScreen completed (the X server is gone) and the
         * module refused for a transient reason afterwards (a held device or
         * the idle wait in i915_port_retire_ready, the console query). Not a
         * fault: the retirement is done; the module's console is left to the
         * next poll (uxa_closed_publish, as the r3 stop deferral), behind a
         * refusing delegate with the X front's view still mapped (fbdev
         * shows it). The server is cleared while this guard and `retiring`
         * are still held: outside them the nested layer call's operation
         * hooks would publish the module's console inside this refusal. */
        if (s) s->admission = false;
        i915_port_server_clear(platform.port);
        uxa.front.handle = 0;
        uxa.retirement_pending = false; uxa.away = true;
        platform.retiring = false;
        fbdev_kms_end(false, false);
        uxa_closed_defer("retire_console", e);
        return -EBUSY;
    }
    if (e) {
        platform.retiring = false;
        if (guarded) fbdev_kms_end(false, false);
        if (!closed && kms_transient(e)) return e;     /* retried by the next poll */
        uxa.retirement_pending = false; return kms_abandon("uxa_retirement_failed");
    }
    if (s) s->admission = false;
    i915_port_server_clear(platform.port);
    uxa.front.handle = 0;
    uxa.retirement_pending = false; uxa.away = true;
    /* Publish the module's separately owned, retired console through the
     * existing KMS publication, under the guard taken above (it ends it);
     * `retiring` keeps its nested layer calls from re-entering fbdev.
     * The failed UXA/3D generation remains refused. */
    kms_console_publish(0);
    platform.retiring = false;
    if (platform.lost) return -EIO;
    uxa.cpu_safe = true;
    __atomic_store_n(&platform.view.engine->delegate, &uxa.ops, __ATOMIC_RELEASE);
    klog("[display] i915 uxa retired: console drawable");
    return 0;
}

/* ---- a stop refused after CloseScreen (review r3 finding 4) -------------- *
 * The X server is gone and the module still bound (an idle wait, a held
 * device or a deferred file close refused its destroy). Until the module's
 * console is published, the X front's view stays mapped (fbdev shows it)
 * behind a refusing delegate. */
static void uxa_closed_defer(const char *why, int error)
{
    if (!uxa.closed_pending) klog("[display] i915 uxa stop deferred reason=%s error=%d", why, error);
    uxa.closed_pending = true;
    uxa.cpu_safe = false;
    __atomic_store_n(&platform.view.engine->delegate, &uxa.ops, __ATOMIC_RELEASE);
}
/* From the poll: the module's console through the existing KMS publication
 * under its own guard, as retirement publishes it (uxa_retire_pending). The
 * next stop finishes the module's destroy. */
static int uxa_closed_publish(void)
{
    if (!uxa.closed_pending) return 0;
    if (uxa.server || !platform.port || platform.lost) { uxa.closed_pending = false; return platform.lost ? -EIO : 0; }
    int e = fbdev_kms_begin();
    if (e) return e;            /* fbdev's change or a publication: the next poll */
    platform.retiring = true;   /* the nested layer calls leave fbdev to this guard */
    struct i915_port_console c;
    e = i915_port_console(platform.port, &c);
    if (!e && c.master) e = i915_port_console_restore(platform.port);
    if (e) {
        platform.retiring = false;
        fbdev_kms_end(false, false);
        if (kms_transient(e)) return e;
        uxa.closed_pending = false;
        return kms_abandon("uxa_closed_console");
    }
    uxa.closed_pending = false;
    kms_console_publish(0);     /* publishes the module's console, drops the X view, ends the guard */
    platform.retiring = false;
    if (platform.lost) return -EIO;
    uxa.cpu_safe = true;
    __atomic_store_n(&platform.view.engine->delegate, &uxa.ops, __ATOMIC_RELEASE);
    klog("[display] i915 uxa stop deferred: console drawable");
    return 0;
}
