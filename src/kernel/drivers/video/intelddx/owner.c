/* Platform ownership only: all mode/PLL/ring/drawing code is Intel 2.21.15.
 * Linux 6.1.100 agpgart owns the only GTT allocator and its restoration.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "owner.h"
#include "../i810/driver.h"
#include "../i810/registers.h"
#include "../../agp/i81x_owner.h"
#include "../xddx/include/services.h"
#include "../i810/drm_owner.h"
#include "../i810/drm_provider.h"
#include <ciuki/cpu.h>
#include <ciuki/kpages.h>
#include <ciuki/hw_delay.h>
#include <ciuki/timing.h>
#include <ciuki/sync.h>
#include <ciuki/task.h>
#include <ciuki/vga_ports.h>
#include <ciuki/fbdev_native.h>
#include <ciuki/indexed_palette.h>
#include <ciuki/edid.h>
#include <ciuki/vbe_timing.h>
#include "../../../../../third_party/xf86-video-intel-2.21.15/ciuki/intel_port.h"

#define REGISTER_BYTES 0x80000u
#define FONT_BYTES 0x20000u
static struct intel_ddx_owner *active;
#ifdef INTEL_DDX_OWNER_HOST
extern uint32_t intel_owner_read(volatile uint8_t *, unsigned);
extern void intel_owner_write(volatile uint8_t *, unsigned, uint32_t);
extern uint8_t intel_owner_in(uint16_t);
extern void intel_owner_out(uint16_t, uint8_t);
extern int intel_owner_config(const struct pci_func *, unsigned, uint32_t *);
extern uint64_t intel_owner_now(void);
extern void *intel_owner_alloc(size_t);
extern void intel_owner_free(void *, size_t);
extern void intel_owner_delay(unsigned);
#else
#define intel_owner_alloc kpages_alloc
#define intel_owner_free kpages_free
static void intel_owner_delay(unsigned us) { (void)hw_delay_us(us, HW_DELAY_STEP_US, 0); }
static uint32_t intel_owner_read(volatile uint8_t *p, unsigned width)
{ return width == 8 ? *p : width == 16 ? *(volatile uint16_t *)p : *(volatile uint32_t *)p; }
static void intel_owner_write(volatile uint8_t *p, unsigned width, uint32_t v)
{ if (width == 8) *p = (uint8_t)v; else if (width == 16) *(volatile uint16_t *)p = (uint16_t)v; else *(volatile uint32_t *)p = v; }
#define intel_owner_in inb
#define intel_owner_out outb
static int intel_owner_config(const struct pci_func *p, unsigned at, uint32_t *v)
{
    if (!p || !v || at >= 256 || (at & 3u)) return -EINVAL;
    uint32_t flags = irq_save();
    outl(0xcf8, 0x80000000u | (uint32_t)p->bus << 16 | (uint32_t)p->dev << 11 |
         (uint32_t)p->fn << 8 | at);
    *v = inl(0xcfc);
    irq_restore(flags);
    return *v == UINT32_MAX ? -ENODEV : 0;
}
static uint64_t intel_owner_now(void)
{
    uint32_t rate = ktime_tsc_per_ms();
    if (!cpu_tsc_available() || !rate) return ktime_ticks() * 1000;
    uint64_t c = ktime_cycles();
    return c / rate * 1000 + c % rate * 1000 / rate;
}
#endif
static bool supported(const struct pci_func *p)
{
    return p && p->vendor == 0x8086 && p->class_code == 3 && !p->subclass &&
        !(p->header_type & 0x7f) && (p->command & 7u) == 7u &&
        (p->device == 0x7121 || p->device == 0x7123 || p->device == 0x7125 || p->device == 0x1132);
}
static bool aperture_live(const struct intel_ddx_owner *o)
{
    const struct resource *r = registry_get((unsigned)o->aperture.handle);
    return r && r->generation == o->aperture.generation && r->type == RES_MMIO &&
        r->state == RS_ACTIVE && r->start == o->aperture.start && r->end == o->aperture.end;
}
static int access_current(struct intel_ddx_owner *o)
{
    if (active != o || !o->changing || !aperture_live(o) ||
        !xddx_resource_valid(&o->registers) || !xddx_resource_valid(&o->font) ||
        !xddx_resource_valid(&o->mono) || !xddx_resource_valid(&o->color)) return -EIO;
    uint32_t v;
    int e = intel_owner_config(o->function, 0, &v);
    if (e || v != ((uint32_t)o->pci.device << 16 | o->pci.vendor)) return -ENODEV;
    e = intel_owner_config(o->function, 4, &v);
    if (e || (v & 7u) != 7u) return -EIO;
    for (unsigned i = 0; i < 2; i++) {
        e = intel_owner_config(o->function, 0x10 + i * 4, &v);
        if (e || (v & ~15u) != o->pci.bar[i] || (v & 7u)) return -EIO;
    }
    if (o->checked && (!xddx_resource_valid(&o->table) ||
        intel_owner_read(o->registers.mapped + PGTBL_CTL, 32) != o->root)) return -EIO;
    return 0;
}
static int access(void *ctx)
{
    struct intel_ddx_owner *o = ctx;
    int e = access_current(o);
    if (e && active == o) o->faulted = true;
    return e;
}
static bool register_ok(struct intel_ddx_owner *o, uint32_t at, unsigned width)
{
    return (width == 8 || width == 16 || width == 32) && !(at & (width / 8 - 1)) &&
        at <= REGISTER_BYTES - width / 8 && !access(o);
}
static uint32_t sv_read(void *ctx, uint32_t at, unsigned width)
{
    struct intel_ddx_owner *o = ctx;
    return register_ok(o, at, width) ? intel_owner_read(o->registers.mapped + at, width) : UINT32_MAX;
}
static void sv_write(void *ctx, uint32_t at, unsigned width, uint32_t v)
{
    struct intel_ddx_owner *o = ctx;
    if (register_ok(o, at, width)) intel_owner_write(o->registers.mapped + at, width, v);
}
static int sv_checked_read(void *ctx, uint32_t at, unsigned width, uint32_t *v)
{
    struct intel_ddx_owner *o = ctx;
    if (!v || !register_ok(o, at, width)) return -EIO;
    *v = intel_owner_read(o->registers.mapped + at, width);
    return 0;
}
static int sv_checked_write(void *ctx, uint32_t at, unsigned width, uint32_t v)
{
    struct intel_ddx_owner *o = ctx;
    if (!register_ok(o, at, width)) return -EIO;
    intel_owner_write(o->registers.mapped + at, width, v);
    return 0;
}
/* Same stopped-ring proof as the incumbent i810 transport. Never disable a
 * live ring or interpret a wedge as idle. Original DDX LeaveVT restores the
 * disabled LP/HP state inherited after fbdev_change_begin stopped the owner. */
static int stopped_engine(struct intel_ddx_owner *o, bool disabled)
{
    int e = access(o);
    if (e) return e;
    uint64_t start = intel_owner_now();
    for (unsigned n = 0; n < VIDEO_WAIT_POLLS; n++) {
        uint32_t lp = sv_read(o, LRING + 12, 32), hp = sv_read(o, IRING + 12, 32);
        uint32_t done = sv_read(o, INSTDONE, 16), error = sv_read(o, PGTBL_ER, 32);
        if (lp == UINT32_MAX || hp == UINT32_MAX || done == 0xffff || error) return -EIO;
        /* A disabled ring can retain stale firmware head/tail metadata.
         * It cannot fetch new commands; INSTDONE still proves retirement
         * of anything it had already fetched. Compare pointers on live rings. */
        bool lp_idle = !(lp & 1u) ||
            (sv_read(o, LRING, 32) & 0x1ffff8u) == (sv_read(o, LRING + 4, 32) & 0x1ffffcu);
        bool hp_idle = !(hp & 1u) ||
            (sv_read(o, IRING, 32) & 0x1ffff8u) == (sv_read(o, IRING + 4, 32) & 0x1ffffcu);
        /* fx-intelops round 4 item 3: the i810 DRM module dispatches client
         * DMA to the same LP ring; no client may hold the DRM lock and no
         * dispatched buffer may be unretired (ci810_engine_idle). */
        int module = o->drm ? i810_drm_owner_engine_idle(o->drm) : 0;
        if (module == -EIO) return -EIO;
        if ((!disabled || (!(lp & 1u) && !(hp & 1u))) && (done & 0x7bu) == 0x7bu &&
            lp_idle && hp_idle && !module) return 0;
        if (intel_owner_now() - start >= VIDEO_WAIT_US) break;
    }
    return -ETIMEDOUT;
}
static int quiesce(void *ctx) { return stopped_engine(ctx, true); }
/* A serialized Mesa handback needs retirement, while the original DDX
 * refreshes its still-enabled shared ring. Whole-GTT return additionally
 * requires both rings disabled after LeaveVT. */
static int ddx_quiesce(void *ctx) { return stopped_engine(ctx, false); }
static int sv_map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{
    struct intel_ddx_owner *o = ctx;
    if (!out || !bytes) return -EINVAL;
    *out = NULL;
    if (access(o)) return -EIO;
    if (kind == XDDX_MAP_REGISTERS && physical == o->pci.bar[1] && bytes == REGISTER_BYTES) *out = (void *)o->registers.mapped;
    if (kind == XDDX_MAP_VGA && physical == 0xa0000 && bytes <= FONT_BYTES) *out = (void *)o->font.mapped;
    if (kind == XDDX_MAP_FRAMEBUFFER && physical == o->pci.bar0 && bytes && bytes <= o->aperture_bytes) *out = (void *)o->frame;
    return *out ? 0 : -EINVAL;
}
static void sv_unmap(void *ctx, enum xddx_map_kind kind, void *p, uint32_t bytes)
{ (void)ctx; (void)kind; (void)p; (void)bytes; /* retained until DDX destruction + GTT restore */ }
static bool port_ok(struct intel_ddx_owner *o, uint16_t port)
{
    return !access(o) && ((port >= CIUKI_VGA_MONO_FIRST && port < CIUKI_VGA_MONO_END) ||
        (port >= CIUKI_VGA_COLOR_FIRST && port < CIUKI_VGA_COLOR_END));
}
static uint8_t sv_in(void *ctx, uint16_t port) { return port_ok(ctx, port) ? intel_owner_in(port) : 255; }
static void sv_out(void *ctx, uint16_t port, uint8_t v) { if (port_ok(ctx, port)) intel_owner_out(port, v); }
static int sv_port_read(void *ctx, uint16_t port, uint8_t *v)
{ if (!v || !port_ok(ctx, port)) return -EIO; *v = intel_owner_in(port); return 0; }
static int sv_port_write(void *ctx, uint16_t port, uint8_t v)
{ if (!port_ok(ctx, port)) return -EIO; intel_owner_out(port, v); return 0; }
static void sv_delay(void *ctx, unsigned us) { (void)ctx; intel_owner_delay(us); }
static uint64_t sv_now(void *ctx) { (void)ctx; return intel_owner_now(); }
static void *sv_alloc(void *ctx, size_t bytes) { (void)ctx; return intel_owner_alloc(bytes); }
static void sv_free(void *ctx, void *p, size_t bytes) { (void)ctx; intel_owner_free(p, bytes); }
static int sv_ddc(void *ctx, struct xddx_regs *r)
{
    struct intel_ddx_owner *o = ctx;
    int e = access(o);
    if (e) return e;
    o->bios.deadline_ms = deadline_after_ms(2000);
    return o->firmware_ddc.int10(o->firmware_ddc.ctx, r);
}
static void *sv_real_alloc(void *ctx, unsigned n, uint32_t *linear)
{
    struct intel_ddx_owner *o = ctx;
    return access(o) ? NULL : o->firmware_ddc.real_alloc(o->firmware_ddc.ctx, n, linear);
}
static void sv_real_free(void *ctx, void *p, unsigned n)
{ struct intel_ddx_owner *o = ctx; o->firmware_ddc.real_free(o->firmware_ddc.ctx, p, n); }
static const void *sv_real_view(void *ctx, uint32_t linear)
{
    struct intel_ddx_owner *o = ctx;
    return access(o) ? NULL : o->firmware_ddc.real_view(o->firmware_ddc.ctx, linear);
}
static int sv_monitor(void *ctx, const uint8_t base[128])
{
    struct intel_ddx_owner *o = ctx;
    if (access(o)) return -EIO;
    if (!ciuki_edid_valid(base)) return -EINVAL;
    memcpy(o->monitor_edid, base, 128); o->monitor_valid = true;
    return 0;
}
static bool sv_mode(void *ctx, unsigned w, unsigned h)
{
    struct intel_ddx_owner *o = ctx;
    if (access(o)) return false;
    struct ciuki_monitor_info monitor;
    if (!o->monitor_valid || !ciuki_edid_decode(o->monitor_edid, &monitor)) return true;
    return ciuki_monitor_mode_allows(&monitor, w, h, w == o->firmware.width && h == o->firmware.height);
}
static bool sv_timing(void *ctx, uint32_t clock, unsigned ht, unsigned vt)
{
    struct intel_ddx_owner *o = ctx;
    return !access(o) && (!o->monitor_valid || vbe_timing_limits(o->monitor_edid, clock, ht, vt));
}
static void sv_log(void *ctx, const char *format, va_list args)
{
    (void)ctx;
#ifndef INTEL_DDX_OWNER_HOST
    char line[512];
    kvsnprintf(line, sizeof(line), format, args);
    klog("[i810-ddx] %s", line);
#else
    (void)format; (void)args;
#endif
}
static int sv_config(void *ctx, unsigned at, uint32_t *v)
{ struct intel_ddx_owner *o = ctx; return access(o) ? -EIO : intel_owner_config(o->function, at, v); }
static int sv_host(void *ctx, unsigned at, uint32_t *v)
{
    struct intel_ddx_owner *o = ctx;
    if (access(o)) return -EIO;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (p->bus == 0 && p->dev == 0 && p->fn == 0 && p->class_code == 6 && !p->subclass)
            return intel_owner_config(p, at, v);
    }
    return -ENODEV;
}
static int claim_map(struct xddx_resource *r, uint32_t base, uint32_t bytes)
{ int e = xddx_claim(r, RES_MMIO, base, bytes, "i810-ddx"); return e ? e : xddx_map(r, false); }
/* Every AGP operation rechecks the same display authority, including cleanup.
 * A lost PCI or aperture lease cannot turn a DDX failure into GTT writes. */
static int sv_agp_info(void *ctx, struct xddx_agp_info *v)
{ struct intel_ddx_owner *o = ctx; int e = access(o); return e ? e : o->agp.agp_info(ctx, v); }
static int sv_agp_acquire(void *ctx)
{ struct intel_ddx_owner *o = ctx; int e = access(o); return e ? e : o->agp.agp_acquire(ctx); }
static int sv_agp_release(void *ctx)
{ struct intel_ddx_owner *o = ctx; int e = access(o); return e ? e : o->agp.agp_release(ctx); }
static int sv_agp_alloc(void *ctx, uint32_t bytes, unsigned type, uint32_t *phys)
{ struct intel_ddx_owner *o = ctx; int e = access(o); return e ? e : o->agp.agp_alloc(ctx, bytes, type, phys); }
static int sv_agp_free(void *ctx, int key)
{ struct intel_ddx_owner *o = ctx; int e = access(o); return e ? e : o->agp.agp_free(ctx, key); }
static int sv_agp_bind(void *ctx, int key, uint32_t at)
{ struct intel_ddx_owner *o = ctx; int e = access(o); return e ? e : o->agp.agp_bind(ctx, key, at); }
static int sv_agp_unbind(void *ctx, int key)
{ struct intel_ddx_owner *o = ctx; int e = access(o); return e ? e : o->agp.agp_unbind(ctx, key); }
/* fx-intelops round 4 item 3: the i810 DRM module's AGP bridge (Linux
 * drm_agpsupport.c over agpgart) is this transaction's: the same checked
 * provider the DDX uses, keys and byte offsets in 4 KiB pages. */
static int drm_agp_acquire(void *ctx) { struct intel_ddx_owner *o = ctx; return o->agp.agp_acquire(o); }
static int drm_agp_release(void *ctx) { struct intel_ddx_owner *o = ctx; return o->agp.agp_release(o); }
static int drm_agp_enable(void *ctx, uint32_t mode)
{ (void)ctx; return ciuki_agp_drm_enable ? ciuki_agp_drm_enable(mode) : -ENODEV; }
static int drm_agp_info(void *ctx, int *major, int *minor, uint32_t *mode, uint32_t *max_pages, uint32_t *used_pages)
{
    (void)ctx;
    struct ciuki_agp_info info;
    int e = ciuki_agp_drm_info ? ciuki_agp_drm_info(&info) : -ENODEV;
    if (e) return e;
    /* drm_legacy_agp_info: memory_allowed/used = max/current_memory << PAGE_SHIFT */
    *major = (int)info.version_major; *minor = (int)info.version_minor; *mode = info.mode;
    *max_pages = info.memory_allowed >> 12; *used_pages = info.memory_used >> 12;
    return 0;
}
static int drm_agp_alloc(void *ctx, uint32_t pages, uint32_t type, uint32_t *key, uint32_t *physical)
{
    struct intel_ddx_owner *o = ctx;
    if (!pages || pages > UINT32_MAX / 4096u) return -EINVAL;
    uint32_t phys = 0;
    int k = o->agp.agp_alloc(o, pages * 4096u, type, &phys);
    if (k < 0) return k;
    *key = (uint32_t)k; *physical = phys;
    return 0;
}
static int drm_agp_bind(void *ctx, uint32_t key, uint32_t page)
{
    struct intel_ddx_owner *o = ctx;
    return key > INT32_MAX || page > UINT32_MAX / 4096u ? -EINVAL : o->agp.agp_bind(o, (int)key, page * 4096u);
}
static int drm_agp_unbind(void *ctx, uint32_t key)
{ struct intel_ddx_owner *o = ctx; return key > INT32_MAX ? -EINVAL : o->agp.agp_unbind(o, (int)key); }
static int drm_agp_free(void *ctx, uint32_t key)
{ struct intel_ddx_owner *o = ctx; return key > INT32_MAX ? -EINVAL : o->agp.agp_free(o, (int)key); }
static const struct ci810_agp_ops drm_agp = {drm_agp_acquire, drm_agp_release, drm_agp_enable, drm_agp_info,
                                             drm_agp_alloc, drm_agp_bind, drm_agp_unbind, drm_agp_free};
/* pci_set_master (i810_driver_load): the transaction holds the function
 * with memory, I/O and bus mastering enabled (access_current). */
static int drm_master(void *ctx) { return access(ctx); }
#include "../../../../../sdk/mesa/drivers/i810/glx_wire.h"
static int drm_glx(void *ctx, const void *identity, void *wire, uint32_t bytes)
{
    struct intel_ddx_owner *o = ctx;
    if (bytes < sizeof(struct cm_i810_glx_wire)) return -EINVAL;
    return intel_ddx_glx_request(o->ddx, identity, wire, bytes);
}
static int drm_begin(struct intel_ddx_owner *o)
{
    const struct i810_drm_owner_desc desc = {.ctx = o, .pci_device = o->pci.device, .pci_bus = o->pci.bus,
        .pci_slot = o->pci.dev, .pci_function = o->pci.func, .mmio = o->registers.mapped,
        .mmio_bus = (uint32_t)o->pci.bar[1], .mmio_bytes = REGISTER_BYTES, .aperture = o->frame,
        .aperture_bus = (uint32_t)o->pci.bar[0], .aperture_bytes = o->aperture_bytes, .access = access,
        .set_master = drm_master, .agp = &drm_agp, .glx_request = drm_glx};
    int e = i810_drm_owner_create(&desc, &o->drm);
    if (e) return e;
    o->services.drm = &i810_drm_provider_ops;
    o->services.drm_ctx = o->drm;
    return 0;
}
static bool released(int handle, gen_t generation)
{ (void)handle; (void)generation; return active && active->restored && !active->ddx && !active->lent; }
static int release_resource(struct xddx_resource *r)
{
    void *window = r->window;
    uint32_t bytes = r->bytes;
    int e = xddx_release(r, released);
    if (!e && window) { vmm_release_mmio(window, bytes); r->window = NULL; }
    return e;
}
static bool aperture_stopped(int handle, gen_t generation)
{
    return active && active->aperture.handle == handle && active->aperture.generation == generation &&
        active->restored && !active->ddx && !active->lent && !active->frame &&
        active->registers.handle < 0 && active->table.handle < 0 && active->font.handle < 0 &&
        active->mono.handle < 0 && active->color.handle < 0;
}
static int front_geometry(struct intel_ddx_owner *o, const struct intel_ddx_front *front, struct fb_device *fb)
{
    if ((front->bpp != 8 && front->bpp != 16 && front->bpp != 24) ||
        (front->depth != 8 && front->depth != 15 && front->depth != 16 && front->depth != 24)) return -EOPNOTSUPP;
    if (front->offset >= o->aperture_bytes || front->bytes > o->aperture_bytes - front->offset) return -EIO;
    *fb = (struct fb_device){.width = front->width, .height = front->height, .pitch = front->pitch,
        .size = front->bytes, .phys = o->pci.bar0 + front->offset, .bpp = (uint8_t)front->bpp,
        .red_size = front->depth == 24 ? 8 : 5, .green_size = front->depth == 24 ? 8 : front->depth == 16 ? 6 : 5,
        .blue_size = front->depth == 24 ? 8 : 5, .red_pos = front->depth == 24 ? 16 : front->depth == 16 ? 11 : 10,
        .green_pos = front->depth == 24 ? 8 : 5, .rsvd_size = front->depth == 15 ? 1 : 0,
        .rsvd_pos = front->depth == 15 ? 15 : 0};
    if (front->bpp == 8) {
        fb->red_size = 3; fb->red_pos = 5; fb->green_size = 3; fb->green_pos = 2;
        fb->blue_size = 2; fb->blue_pos = 0;
    }
    return 0;
}
struct front_access { struct intel_ddx_owner *owner; fbdev_native_map_fn fn; void *ctx; };
static int front_mapped(void *ctx, const struct intel_ddx_front *front)
{
    struct front_access *q = ctx;
    struct intel_ddx_owner *o = q->owner;
    struct fb_device fb;
    int e = front_geometry(o, front, &fb);
    if (!e) e = ddx_quiesce(o);
    if (e) return e;
    int applied = -1;
    fb.mapped = vmm_ioremap(fb.phys, fb.size, VMM_CACHE_WC, &applied);
    if (!fb.mapped) return -ENOMEM;
    if (applied != VMM_CACHE_WC && applied != VMM_CACHE_UC) e = -EIO;
    else {
        fb.present = true;
        e = q->fn(q->ctx, &fb, applied);
        /* fbdev drains the writes before this alias is removed. Recheck
         * authority even on callback failure; release no backing here. */
        int current = access(o);
        if (current) e = current;
    }
    vmm_iounmap(fb.mapped, fb.size);
    return e;
}
static int front_access(void *ctx, fbdev_native_map_fn fn, void *map_ctx)
{
    struct intel_ddx_owner *o = ctx;
    if (!o || !fn || active != o || !o->front_reference || o->closing || o->faulted) return -EIO;
    if (o->callback_busy) return -EBUSY;
    int e = access(o);
    if (e) return e;
    o->callback_busy = true;
    struct front_access q = {.owner = o, .fn = fn, .ctx = map_ctx};
    e = intel_ddx_front_access(o->ddx, o, front_mapped, &q);
    o->callback_busy = false;
    return e;
}
static bool draw_ready(struct intel_ddx_owner *o)
{ return o && active == o && o->ddx && o->lent && !o->closing && !o->faulted && !o->callback_busy; }
static int clients_stopped(struct intel_ddx_owner *o)
{
    if (!o->drm) return 0;
    int pending = i810_drm_owner_reap(o->drm);
    if (pending) return pending;
    struct ci810_device *d = i810_drm_owner_device(o->drm);
    int e = ci810_stop_ready(d);
    if (e) return e;
    struct ci810_stats s;
    ci810_stats_get(d, &s);
    return s.open_files > (ci810_has_master(d) ? 1u : 0u) ? -EBUSY : 0;
}
static int draw_begin(struct intel_ddx_owner *o)
{
    if (!draw_ready(o)) return -EIO;
    o->cpu_safe = false;
    return access(o);
}
static int draw_end(struct intel_ddx_owner *o, int e)
{
    if (!e) e = stopped_engine(o, false);
    o->cpu_safe = !e;
    return e;
}
static int native_sync(void *ctx)
{ struct intel_ddx_owner *o = ctx; int e = draw_begin(o); return e ? e : draw_end(o, intel_ddx_sync(o->ddx)); }
static int native_fill(void *ctx, const struct fb_rect *r, uint32_t color)
{
    struct intel_ddx_owner *o = ctx;
    if (!r) return -EINVAL;
    int e = draw_begin(o);
    return e ? e : draw_end(o, intel_ddx_fill(o->ddx, r->x, r->y, r->width, r->height, color));
}
static int native_copy(void *ctx, const struct fb_rect *r, int32_t x, int32_t y)
{
    struct intel_ddx_owner *o = ctx;
    if (!r) return -EINVAL;
    int e = draw_begin(o);
    return e ? e : draw_end(o, intel_ddx_copy(o->ddx, r->x, r->y, x, y, r->width, r->height));
}
static int native_pattern(void *ctx, const struct fb_rect *r, const uint8_t bits[8], uint32_t fg, uint32_t bg)
{
    struct intel_ddx_owner *o = ctx;
    if (!r || !bits) return -EINVAL;
    int e = draw_begin(o);
    if (e) return e;
    uint32_t mask = o->front.bpp == 8 ? 255u : o->front.bpp == 16 ? 65535u : 0xffffffu;
    return draw_end(o, intel_ddx_pattern(o->ddx, r->x, r->y, r->width, r->height, bits, fg & mask, bg & mask));
}
static uint32_t cursor_rgb(const struct fb_device *fb, uint32_t color)
{
    return (((color >> fb->red_pos) & ((1u << fb->red_size) - 1u)) * 255 / ((1u << fb->red_size) - 1u) << 16) |
        (((color >> fb->green_pos) & ((1u << fb->green_size) - 1u)) * 255 / ((1u << fb->green_size) - 1u) << 8) |
        (((color >> fb->blue_pos) & ((1u << fb->blue_size) - 1u)) * 255 / ((1u << fb->blue_size) - 1u));
}
static int native_cursor_set(void *ctx, const struct accel_cursor *c)
{
    struct intel_ddx_owner *o = ctx;
    if (!c) return -EINVAL;
    int e = draw_begin(o);
    if (e) return e;
    uint8_t source[512] = {0}, mask[512] = {0};
    for (unsigned y = 0; y < 32; y++) for (unsigned x = 0; x < 32; x++) {
        /* accel_cursor has bit 31 at the left; X's native bitmap input has
         * bit 0 at the left of each byte. Shared RealizeCursor applies the
         * original driver's MSBFIRST, plane-swap and invert flags. */
        if (c->mask[y] & (1u << (31 - x))) mask[y * 8 + x / 8] |= (uint8_t)(1u << (x & 7));
        if (c->image[y] & (1u << (31 - x))) source[y * 8 + x / 8] |= (uint8_t)(1u << (x & 7));
    }
    e = intel_ddx_cursor_image(o->ddx, source, mask);
    if (!e) e = intel_ddx_cursor_colors(o->ddx, c->exact_rgb ? c->background_rgb : cursor_rgb(&o->front, c->background),
        c->exact_rgb ? c->foreground_rgb : cursor_rgb(&o->front, c->foreground));
    return draw_end(o, e);
}
static int native_cursor_move(void *ctx, int32_t x, int32_t y)
{ struct intel_ddx_owner *o = ctx; int e = draw_begin(o); return e ? e : draw_end(o, intel_ddx_cursor_move(o->ddx, x, y)); }
static int native_cursor_show(void *ctx, bool show)
{ struct intel_ddx_owner *o = ctx; int e = draw_begin(o); return e ? e : draw_end(o, intel_ddx_cursor_show(o->ddx, show)); }
static unsigned native_caps(void *ctx)
{ struct intel_ddx_owner *o = ctx; return draw_ready(o) ? intel_ddx_capabilities(o->ddx) : 0; }
static bool native_cpu_ready(void *ctx)
{ struct intel_ddx_owner *o = ctx; return draw_ready(o) && o->cpu_safe && !intel_ddx_fault(o->ddx); }
static int native_dpms(void *ctx, int mode)
{ struct intel_ddx_owner *o = ctx; int e = draw_begin(o); return e ? e : draw_end(o, intel_ddx_dpms(o->ddx, mode)); }
static int native_stop(void *ctx)
{
    struct intel_ddx_owner *o = ctx;
    if (!o || active != o || o->callback_busy) return -EBUSY;
    /* fx-intelops round 11 (review r4 finding 1): another task is ending
     * the owner. Its preflight and teardown yield (orphan closes, engine
     * polls) with the owner half torn down, so a stop from fbdev's fallback
     * guard or a batch recovery on another task refuses, transiently (fbdev
     * ends its own change). The nested stop inside that task's own
     * fbdev_change_begin runs on the same task and stays admitted. */
    if (o->ending && o->ending != task_current()) return -EBUSY;
    int retired = o->drm ? ci810_retire_ready(i810_drm_owner_device(o->drm)) : 0;
    if (retired) return retired;
    int preflight = o->before_stop ? o->before_stop(o->stop_ctx) : 0;
    if (!preflight) preflight = clients_stopped(o);
    if (preflight) return preflight;
    o->closing = true; o->cpu_safe = false;
    int e = access(o);
    if (e) return e;
    int sync = intel_ddx_sync(o->ddx);
    e = stopped_engine(o, false);
    if (e) return sync ? sync : e;
    /* With a latched engine timeout, original checked close uses the same
     * independently observed retirement proof after publication is gone. */
    if (!sync && (intel_ddx_capabilities(o->ddx) & 2)) e = intel_ddx_cursor_show(o->ddx, false);
    return e;
}
static int owner_handback(void *ctx) { return intel_ddx_owner_end_in_change(ctx); }
int intel_ddx_owner_publish(struct intel_ddx_owner *o)
{
    if (!draw_ready(o) || !o->changing) return -EIO;
    if (o->attached || (o->native_pending && !o->publication)) return -EBUSY;
    int e = access(o);
    if (e) return e;
    if (o->native_pending) goto attach;
    if (!o->front_reference) {
        struct intel_ddx_front front;
        e = intel_ddx_front_retain(o->ddx, o, &front);
        if (e) return e;
        o->front_reference = true;
        e = front_geometry(o, &front, &o->front);
        if (e) {
            int release = intel_ddx_front_release(o->ddx, o);
            if (!release) o->front_reference = false;
            return release ? release : e;
        }
    }
    o->ops = (struct accel_ops){.ctx = o, .sync = native_sync, .fill_rect = native_fill, .copy_rect = native_copy,
        .pattern_rect = native_pattern, .cursor_set = native_cursor_set, .cursor_move = native_cursor_move,
        .cursor_show = native_cursor_show, .stop = native_stop, .capabilities = native_caps,
        .cpu_ready = native_cpu_ready, .dpms = native_dpms};
    if (o->front.bpp == 8) {
        /* Reuse the desktop's RGB332 palette policy. That table is BGR0
         * at six-bit precision; the DDX's palette API accepts eight-bit RGB
         * and its original loader programs the actual DAC. Pack in place. */
        uint8_t palette[1024];
        ciuki_indexed_palette(palette);
        for (unsigned i = 0; i < 256; i++) {
            uint8_t r = (uint8_t)(palette[i * 4 + 2] * 255u / 63u);
            uint8_t g = (uint8_t)(palette[i * 4 + 1] * 255u / 63u);
            uint8_t b = (uint8_t)(palette[i * 4] * 255u / 63u);
            palette[i * 3] = r; palette[i * 3 + 1] = g; palette[i * 3 + 2] = b;
        }
        e = intel_ddx_palette(o->ddx, 0, 256, palette);
        if (e) return e;
    }
    o->native_pending = true;
    e = fbdev_native_publish(&o->aperture, &o->front, front_access, o, &o->publication);
    if (e) return e; /* end handles a retained failed-publication view too */
attach:
    if (o->automatic_handback) {
        e = fbdev_native_handback(o->publication, owner_handback);
        if (e) return e;
        o->automatic_handback = false; /* already installed, including attach retries */
    }
    e = fbdev_native_attach(&o->aperture, o->publication, 0, &o->ops);
    if (!e) { o->attached = true; o->cpu_safe = true; }
    return e;
}
static int owner_teardown(struct intel_ddx_owner *o, bool keep_change);
/* fx-intelops round 10 (review r3 finding 3): the teardown yields (bounded
 * client closes, engine polls) with the owner half torn down, so it runs
 * once at a time. The only nested entry is the automatic handback that
 * fbdev_change_begin runs on the same task (owner_handback), which then
 * completes the teardown for the outer call. */
static int owner_end(struct intel_ddx_owner *o, bool keep_change)
{
    if (!o || active != o) return -EINVAL;
    if (o->callback_busy) return -EBUSY;
    struct task *self = task_current();
    if (o->ending && (o->ending != self || !o->ending_change)) return -EBUSY;
    bool outer = !o->ending;
    if (outer) o->ending = self;
    int e = owner_teardown(o, keep_change);
    /* A completed teardown cleared the record (memset); else end the scope. */
    if (outer && active == o) { o->ending = NULL; o->ending_change = false; }
    return e;
}
static int owner_teardown(struct intel_ddx_owner *o, bool keep_change)
{
    int e;
    /* Round 10 (finding 3): the retirement proof and the clients' stop
     * first, so a refused handback never holds fbdev's change (a held
     * change freezes the desktop until a retry succeeds). None needs the
     * change (clients_stopped only reaps orphaned files after the module's
     * own checks); the checks run again below, after it, where they decide.
     * Round 11 (review r4 finding 2): in native_stop's order, with its
     * before_stop: the render3d service's idle DRM client is closed here
     * (render_stop takes only the render3d try-lock), as native_stop would
     * close it inside the change; a client in use refuses (-EBUSY) and the
     * handback is retried. Without it an idle GL program kept the
     * quarantine's handback refused until it exited. */
    if (o->attached && fbdev_native_attached() && o->drm) {
        if ((e = ci810_retire_ready(i810_drm_owner_device(o->drm)))) return e;
        if (o->before_stop && (e = o->before_stop(o->stop_ctx))) return e;
        if ((e = clients_stopped(o))) return e;
    }
    o->closing = true;
    if (o->attached) {
        if (fbdev_native_attached()) {
            o->ending_change = true;
            e = fbdev_change_begin();
            o->ending_change = false;
            if (e) return e;
            /* An automatic handback already completed our teardown in
             * this call's change. Only its caller ends that change. */
            if (active != o) { if (!keep_change) fbdev_change_end(); return 0; }
        }
        o->attached = false;
    }
    /* Upstream may dereference its ring mapping before its next MMIO read.
     * Refuse before entering it when authority was lost, retaining all RAM. */
    if ((o->ddx || o->lent) && (e = access(o))) return e;
    if (o->drm && (e = ci810_retire_ready(i810_drm_owner_device(o->drm)))) return e;
    if ((e = clients_stopped(o))) return e;
    if (o->native_pending) {
        e = fbdev_native_withdraw(&o->aperture, o->publication);
        /* Token zero and EINVAL with valid immutable aperture authority:
         * publish failed before retaining any view. A retained failed view
         * has token zero too and withdraw must close it successfully. */
        if (e && !(e == -EINVAL && !o->publication)) return e;
        o->native_pending = false; o->publication = 0;
    }
    if (o->front_reference) {
        e = intel_ddx_front_release(o->ddx, o);
        if (e) return e;
        o->front_reference = false;
    }
    if (o->ddx) {
        if (xddx_state(o->ddx) == XDDX_ACTIVE) {
            struct ci810_stats stats = {0};
            if (o->drm) ci810_stats_get(i810_drm_owner_device(o->drm), &stats);
            int sync = stats.lost ? -EIO : intel_ddx_sync(o->ddx);
            e = stopped_engine(o, false);
            if (e) return sync ? sync : e; /* no unbind/free after an unproved writer */
            /* A latched DDX timeout is not permanent teardown authority or
             * a permanent teardown veto. After genuine retirement, the
             * original checked close uses gpu_quiesce for its fault path. */
        }
        e = intel_ddx_destroy(o->ddx);
        if (e) return e;
        o->ddx = NULL;
    }
    if (o->drm) {
        /* -EBUSY while a DRM file is open or an i8103d borrow holds the
         * module: the aperture and its AGP memory stay lent (retry). */
        e = i810_drm_owner_destroy(o->drm);
        if (e) return e;
        o->drm = NULL;
        o->services.drm = NULL; o->services.drm_ctx = NULL;
    }
    if (o->lent) {
        e = ciuki_agp_i81x_handover_end();
        if (e) return e;
        o->lent = false;
    } else if (o->checked && !o->restored) {
        /* Bring-up can refuse after the initial live/idle validation. A
         * lost lease or newly busy engine invalidates that old stop proof. */
        e = quiesce(o);
        if (e) return e;
        if (sv_read(o, PGTBL_CTL, 32) != o->root) return -EIO;
    }
    o->restored = true;
    /* No further driver/provider call may run after any alias is revoked. */
    if (o->frame) { vmm_revoke_mmio((void *)o->frame, o->aperture_bytes); o->frame = NULL; }
    if ((e = release_resource(&o->font)) || (e = release_resource(&o->color)) ||
        (e = release_resource(&o->mono)) || (e = release_resource(&o->table)) ||
        (e = release_resource(&o->registers))) return e;
    if (o->frame_window) { vmm_release_mmio(o->frame_window, o->aperture_bytes); o->frame_window = NULL; }
    if (o->aperture_bytes) {
        if (!o->stopped) {
            e = fbdev_aperture_quiesce(&o->aperture, aperture_stopped);
            if (e) return e;
            o->stopped = true;
        }
        e = fbdev_aperture_restore(&o->aperture, &o->firmware);
        if (e) return e;
        o->aperture_bytes = 0;
    } else if (o->changing) {
        /* Taking the aperture failed, so the original stopped frame's claim
         * still belongs to fbdev. No DDX or GTT operation has occurred. */
        e = fbdev_change_commit(&o->firmware);
        if (e) return e;
    }
    if (o->changing && !keep_change) fbdev_change_end();
    memset(o, 0, sizeof(*o));
    active = NULL;
    return 0;
}
int intel_ddx_owner_end(struct intel_ddx_owner *o) { return owner_end(o, false); }
int intel_ddx_owner_end_in_change(struct intel_ddx_owner *o) { return owner_end(o, true); }
int intel_ddx_owner_begin(struct intel_ddx_owner *o, const struct pci_func *p,
                         const struct xddx_layout *layout, const struct xddx_mode *mode)
{
    if (!o || !layout || !mode || !supported(p) || p != display_driver_owner()) return -EINVAL;
    if (active || o->changing || o->ddx) return -EBUSY;
    const struct fb_device *fb = fbdev_get();
    uint32_t bytes = i810_aperture_bytes(p), base = p->bar[0] & ~15u, regs = p->bar[1] & ~15u;
    if (!fb || !fb->present || !fb->mapped || fb->windowed ||
        !bytes || (p->bar[0] & 7u) || (p->bar[1] & 7u) ||
        (base & (bytes - 1)) || !xddx_extent(base, bytes) || !xddx_extent(regs, REGISTER_BYTES) ||
        (regs & (REGISTER_BYTES - 1)) || !video_disjoint(base, bytes, regs, REGISTER_BYTES) ||
        fb->phys != base || fb->size > bytes) return -ENODEV;
    memset(o, 0, sizeof(*o));
    o->registers.handle = o->table.handle = o->font.handle = o->mono.handle = o->color.handle = -1;
    o->function = p; o->firmware = *fb;
    o->pci = (struct xddx_pci){.vendor = p->vendor, .device = p->device, .revision = p->revision,
        .bar0 = base, .primary = true, .bus = p->bus, .dev = p->dev, .func = p->fn};
    o->pci.bar[0] = base; o->pci.bar_bytes[0] = bytes;
    o->pci.bar[1] = regs; o->pci.bar_bytes[1] = REGISTER_BYTES;
    int e = fbdev_change_begin();
    if (e) return e;
    active = o; o->changing = true;
    e = fbdev_change_take_aperture(base, bytes, "i810-ddx", &o->aperture);
    if (e) goto fail;
    o->aperture_bytes = bytes;
    e = registry_activate(o->aperture.handle, o->aperture.generation);
    if (e) goto fail;
    if ((e = claim_map(&o->registers, regs, REGISTER_BYTES)) ||
        (e = claim_map(&o->font, 0xa0000, FONT_BYTES)) ||
        (e = xddx_claim(&o->mono, RES_PORT, CIUKI_VGA_MONO_FIRST, CIUKI_VGA_MONO_END - CIUKI_VGA_MONO_FIRST, "i810-ddx")) ||
        (e = xddx_claim(&o->color, RES_PORT, CIUKI_VGA_COLOR_FIRST, CIUKI_VGA_COLOR_END - CIUKI_VGA_COLOR_FIRST, "i810-ddx"))) goto fail;
    o->frame_window = vmm_reserve_mmio(bytes);
    o->frame = o->frame_window ? vmm_replace_framebuffer(o->frame_window, bytes, base, bytes) : NULL;
    if (!o->frame) { e = -ENOMEM; goto fail; }
    o->root = sv_read(o, PGTBL_CTL, 32);
    uint32_t table = o->root & ~4095u;
    if (!(o->root & 1u) || o->root == UINT32_MAX || !xddx_extent(table, 65536) ||
        !video_disjoint(table, 65536, base, bytes) || !video_disjoint(table, 65536, regs, REGISTER_BYTES)) {
        e = -ENODEV; goto fail;
    }
    e = xddx_claim(&o->table, RES_MMIO, table, 65536, "i810-ddx");
    if (e) goto fail;
    o->checked = true;
    struct ciuki_agp_pci req = {.bus = p->bus, .dev = p->dev, .fn = p->fn, .vendor = p->vendor,
        .device = p->device, .class_code = p->class_code, .revision = p->revision};
    memcpy(req.bar, p->bar, sizeof(req.bar));
    const struct ciuki_agp_i81x_owner owner = {.ctx = o, .access = access, .quiesce = quiesce};
    struct ciuki_agp_status status;
    e = ciuki_agp_i81x_handover_begin(&req, &owner, &status);
    if (e) goto fail;
    o->lent = true;
    o->services = (struct xddx_services){.ctx = o, .map = sv_map, .unmap = sv_unmap,
        .reg_read = sv_read, .reg_write = sv_write, .port_in = sv_in, .port_out = sv_out,
        .read = sv_checked_read, .write = sv_checked_write, .port_read = sv_port_read, .port_write = sv_port_write,
        .delay_us = sv_delay, .now_us = sv_now, .alloc = sv_alloc, .free = sv_free,
        .config_read = sv_config, .host_config_read = sv_host, .gpu_quiesce = ddx_quiesce,
        .log = sv_log, .monitor_edid = sv_monitor, .mode_allowed = sv_mode, .timing_allowed = sv_timing};
    const struct xddx_resource *leases[] = {&o->mono, &o->color, &o->font, &o->registers};
    for (unsigned i = 0; i < XDDX_BIOS_LEASES; i++) {
        o->bios.handles[i] = leases[i]->handle;
        o->bios.generations[i] = leases[i]->generation;
    }
    biosvm_xddx_ddc_services(&o->bios, &o->firmware_ddc);
    if (o->firmware_ddc.int10 && o->firmware_ddc.real_alloc && o->firmware_ddc.real_free && o->firmware_ddc.real_view) {
        o->services.int10 = sv_ddc; o->services.real_alloc = sv_real_alloc;
        o->services.real_free = sv_real_free; o->services.real_view = sv_real_view;
    }
    e = xddx_kernel_agp_services(&o->services);
    if (!e) {
        o->agp = o->services;
        o->services.agp_info = sv_agp_info; o->services.agp_acquire = sv_agp_acquire;
        o->services.agp_release = sv_agp_release; o->services.agp_alloc = sv_agp_alloc;
        o->services.agp_free = sv_agp_free; o->services.agp_bind = sv_agp_bind;
        o->services.agp_unbind = sv_agp_unbind;
    }
    if (!e) e = drm_begin(o);
    if (!e) e = intel_ddx_open(&o->pci, &o->services, NULL, 0, &o->ddx);
    if (!e) e = intel_ddx_enter(o->ddx, layout, mode);
    if (!e && o->drm) {
        /* fx-intelops round 6: the X server's DRI1 screen (I810DRIScreenInit,
         * I810_INIT, DRIFinishScreenInit) is published to the module's
         * clients (i810/mesa_module.c), as GLX DRI gives it to a direct
         * client; a DDX without direct rendering publishes nothing. */
        struct intel_ddx_dri_screen d;
        int dri = intel_ddx_dri_screen(o->ddx, &d);
        if (!dri) {
            const struct i810_drm_screen screen = {.device_id = d.device_id, .width = d.width, .height = d.height,
                .cpp = d.cpp, .pitch = d.pitch, .pitch_bits = d.pitch_bits, .front_offset = d.front_offset,
                .back_offset = d.back_offset, .depth_offset = d.depth_offset, .texture_offset = d.texture_offset,
                .texture_bytes = d.texture_bytes, .log_texture_granularity = d.log_texture_granularity,
                .sarea_priv_offset = d.sarea_priv_offset, .sarea_token = d.sarea_token};
            e = i810_drm_owner_publish(o->drm, &screen);
        } else if (dri != -ENODEV) e = dri;
    }
    if (!e) return 0;
fail: {
        int cleanup = intel_ddx_owner_end(o);
        return cleanup ? cleanup : e;
    }
}
struct xddx *intel_ddx_owner_port(struct intel_ddx_owner *o)
{ return o && active == o && !o->front_reference && !o->closing && !o->faulted && o->ddx && o->lent && !access(o) && !intel_ddx_fault(o->ddx) ? o->ddx : NULL; }
