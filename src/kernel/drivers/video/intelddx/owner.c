/* Platform ownership only: all mode/PLL/ring/drawing code is Intel 2.21.15.
 * Linux 6.1.100 agpgart owns the only GTT allocator and its restoration.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "owner.h"
#include "../i810/driver.h"
#include "../i810/registers.h"
#include "../../agp/i81x_owner.h"
#include "../xddx/include/services.h"
#include <ciuki/cpu.h>
#include <ciuki/kpages.h>
#include <ciuki/hw_delay.h>
#include <ciuki/timing.h>
#include <ciuki/vga_ports.h>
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
        if ((!disabled || (!(lp & 1u) && !(hp & 1u))) && (done & 0x7bu) == 0x7bu &&
            lp_idle && hp_idle) return 0;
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
int intel_ddx_owner_end(struct intel_ddx_owner *o)
{
    if (!o || active != o) return -EINVAL;
    o->closing = true;
    int e;
    /* Upstream may dereference its ring mapping before its next MMIO read.
     * Refuse before entering it when authority was lost, retaining all RAM. */
    if ((o->ddx || o->lent) && (e = access(o))) return e;
    if (o->ddx) {
        if (xddx_state(o->ddx) == XDDX_ACTIVE) {
            int sync = intel_ddx_sync(o->ddx);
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
    if (o->changing) fbdev_change_end();
    memset(o, 0, sizeof(*o));
    active = NULL;
    return 0;
}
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
        .config_read = sv_config, .host_config_read = sv_host, .gpu_quiesce = ddx_quiesce};
    e = xddx_kernel_agp_services(&o->services);
    if (!e) {
        o->agp = o->services;
        o->services.agp_info = sv_agp_info; o->services.agp_acquire = sv_agp_acquire;
        o->services.agp_release = sv_agp_release; o->services.agp_alloc = sv_agp_alloc;
        o->services.agp_free = sv_agp_free; o->services.agp_bind = sv_agp_bind;
        o->services.agp_unbind = sv_agp_unbind;
    }
    if (!e) e = intel_ddx_open(&o->pci, &o->services, NULL, 0, &o->ddx);
    if (!e) e = intel_ddx_enter(o->ddx, layout, mode);
    if (!e) return 0;
fail: {
        int cleanup = intel_ddx_owner_end(o);
        return cleanup ? cleanup : e;
    }
}
struct xddx *intel_ddx_owner_port(struct intel_ddx_owner *o)
{ return o && active == o && !o->closing && !o->faulted && o->ddx && o->lent && !access(o) && !intel_ddx_fault(o->ddx) ? o->ddx : NULL; }
