/* SPDX-License-Identifier: GPL-2.0-only
 * fx-chromeh6 part 3 (obligation 4a): the kernel owner of the VIA Chrome9 HD
 * (VX900, PCI 1106:7122); chrome9_owner.h has the event map. No register
 * programming lives here: the device is programmed by the Chrome9 DRM module
 * (chrome9/, rxrbln/via-chrome9 f27a5925 on the shared Linux 6.1.100 layer);
 * this file holds the resources, the accessors the module's readl/writel,
 * inb/outb, pci_*_config and clflush_cache_range reach, and the order in which
 * the module, the render3d service and the firmware own the device.
 *
 * Sources: Linux v6.1.100 drivers/pci/access.c (configuration mechanism #1
 * through CF8/CFC, pci_bus_read_config_*), arch/x86/include/asm/io.h
 * (inb/outb/inw/outw), arch/x86/mm/pat/set_memory.c clflush_cache_range
 * (CLFLUSH per boot_cpu_data.x86_clflush_size line, WBINVD where the CPU has
 * no CLFLUSH: CPUID.1:EDX[19], line size CPUID.1:EBX[15:8] * 8, Intel SDM
 * vol. 2A "CLFLUSH" and "CPUID"); the VX900 BARs and register blocks of
 * third_party/via-chrome9-f27a5925/docs/research/chrome9-hd-hardware.md;
 * the module's own placement rules (chrome9_drv.c chrome9_detect_vram,
 * chrome9_gem.c chrome9_sl_init, chrome9_engine.c the engine's tail pages). */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/fbdev.h>
#include <ciuki/registry.h>
#include <ciuki/vga_ports.h>
#include <ciuki/display_driver.h>
#include <ciuki/hw_delay.h>
#include <ciuki/kpages.h>
#include <ciuki/accel.h>
#include "../render3d.h"
#include "../linuxdrm/adapter.h"
#include "../linuxdrm/kernel.h"
#include "chrome9/chrome9_port.h"
#include "msddx/ms_port.h"
#include "msddx/drm_chrome9.h"
#include "chrome9_owner.h"

#define MARKER_ID "chrome9"
#define C9_PAGE 4096u

enum { C_BAR0, C_BAR1, C_LOCAL, C_COLOR, C_MONO, NCLAIMS };
static const char *const claim_names[NCLAIMS] = {
    "chrome9-bar0", "chrome9-bar1", "chrome9-local", "chrome9-vga", "chrome9-vga-mono" };

static struct {
    struct pci_func pci;                 /* the owner's function (a copy of the inventory entry) */
    bool have_pci;
    int claim[NCLAIMS];
    gen_t gen[NCLAIMS];
    void *window[2];                     /* BAR0/BAR1 windows, reserved once per load */
    volatile uint8_t *regs[2];
    uint32_t bar[3], bar_bytes[3];
    struct fb_device fb;                 /* the scanout this activation serves */
    struct chrome9_port *port, *retained;
    struct render3d_service *service;
    struct linuxdrm_ciuki_owner owner;
    bool registered, active, lost, blocked, cpu_safe, marker_persisted, marker_retained;
    bool clflush, clflush_known;
    unsigned clflush_line;
    const char *decision, *reason;
    int last_error, create_error, first_create_error, cursor_refusal;
    struct accel_ops ops;
    /* Part 3 obligation 4c (decision D2): the X.Org modesetting DDX 0.9.0
     * on the module's KMS (msddx/), its front published as fbdev's view. */
    struct xddx *ddx;
    struct chrome9_ddx_drm drm;
    struct xddx_services services;
    struct fb_device front;
    bool published;
    /* fx-chromeh6 part 4: a PRESENT view whose release failed (contained). */
    struct linuxdrm_bo_view present_view;
    struct chrome9_owner_stats st;
} c9 = { .claim = {-1, -1, -1, -1, -1}, .decision = "pending", .reason = "unconfigured", .cpu_safe = true };

/* ---- hardware primitives (the host test supplies its model here) --------------- */
#ifdef CHROME9_OWNER_HOST_TEST
uint32_t chrome9_owner_test_mmio_read(unsigned bar, uint32_t offset, unsigned bytes);
void chrome9_owner_test_mmio_write(unsigned bar, uint32_t offset, uint32_t value, unsigned bytes);
uint32_t chrome9_owner_test_port_read(uint16_t port, unsigned bytes);
void chrome9_owner_test_port_write(uint16_t port, uint32_t value, unsigned bytes);
int chrome9_owner_test_cfg_read(unsigned devfn, unsigned where, uint32_t *value, unsigned bytes);
int chrome9_owner_test_cfg_write(unsigned devfn, unsigned where, uint32_t value, unsigned bytes);
void chrome9_owner_test_clflush(const void *address, unsigned long bytes, bool clflush, unsigned line);
bool chrome9_owner_test_cpu_clflush(unsigned *line);
void chrome9_owner_test_delay(unsigned us);     /* the model's clock (the DDX's services) */
uint64_t chrome9_owner_test_now_us(void);
#endif

static uint32_t hw_mmio_read(unsigned bar, uint32_t offset, unsigned bytes)
{
#ifdef CHROME9_OWNER_HOST_TEST
    return chrome9_owner_test_mmio_read(bar, offset, bytes);
#else
    volatile uint8_t *p = c9.regs[bar] + offset;
    return bytes == 1 ? *p : bytes == 2 ? *(volatile uint16_t *)(volatile void *)p
                                        : *(volatile uint32_t *)(volatile void *)p;
#endif
}
static void hw_mmio_write(unsigned bar, uint32_t offset, uint32_t value, unsigned bytes)
{
#ifdef CHROME9_OWNER_HOST_TEST
    chrome9_owner_test_mmio_write(bar, offset, value, bytes);
#else
    volatile uint8_t *p = c9.regs[bar] + offset;
    if (bytes == 1) *p = (uint8_t)value;
    else if (bytes == 2) *(volatile uint16_t *)(volatile void *)p = (uint16_t)value;
    else *(volatile uint32_t *)(volatile void *)p = value;
#endif
}
static uint32_t hw_port_read(uint16_t port, unsigned bytes)
{
#ifdef CHROME9_OWNER_HOST_TEST
    return chrome9_owner_test_port_read(port, bytes);
#else
    return bytes == 2 ? cpu_inw(port) : inb(port);
#endif
}
static void hw_port_write(uint16_t port, uint32_t value, unsigned bytes)
{
#ifdef CHROME9_OWNER_HOST_TEST
    chrome9_owner_test_port_write(port, value, bytes);
#else
    if (bytes == 2) cpu_outw(port, (uint16_t)value);
    else outb(port, (uint8_t)value);
#endif
}
/* Configuration mechanism #1 (drivers/pci/access.c on x86: pci_conf1_read/
 * write of arch/x86/pci/direct.c): the dword address in CF8, the byte lane
 * at CFC + (where & 3). The previous CF8 is restored, interrupts masked, so
 * a firmware or another kernel reader keeps its selection. */
static int hw_cfg_read(unsigned devfn, unsigned where, uint32_t *value, unsigned bytes)
{
#ifdef CHROME9_OWNER_HOST_TEST
    return chrome9_owner_test_cfg_read(devfn, where, value, bytes);
#else
    uint32_t flags = irq_save();
    uint32_t previous = inl(0xcf8);
    outl(0xcf8, 0x80000000u | devfn << 8 | (where & 0xfcu));
    uint16_t data = (uint16_t)(0xcfc + (where & 3u));
    *value = bytes == 1 ? inb(data) : bytes == 2 ? cpu_inw(data) : inl(0xcfc);
    outl(0xcf8, previous);
    irq_restore(flags);
    return 0;
#endif
}
static int hw_cfg_write(unsigned devfn, unsigned where, uint32_t value, unsigned bytes)
{
#ifdef CHROME9_OWNER_HOST_TEST
    return chrome9_owner_test_cfg_write(devfn, where, value, bytes);
#else
    uint32_t flags = irq_save();
    uint32_t previous = inl(0xcf8);
    outl(0xcf8, 0x80000000u | devfn << 8 | (where & 0xfcu));
    uint16_t data = (uint16_t)(0xcfc + (where & 3u));
    if (bytes == 1) outb(data, (uint8_t)value);
    else if (bytes == 2) cpu_outw(data, (uint16_t)value);
    else outl(0xcfc, value);
    outl(0xcf8, previous);
    irq_restore(flags);
    return 0;
#endif
}
/* clflush_cache_range: one CLFLUSH per line of the CPU's flush size, fenced
 * by the integer write drain (no SSE fence on the P6 baseline). One noinline
 * function under this name: the kernel's FPU/SIMD audit admits exactly this
 * instruction here (scripts/build_kernel.py FPU_ALLOWED_PER_FUNCTION). */
__attribute__((noinline)) static void chrome9_clflush_range(const void *p, unsigned long bytes, unsigned line)
{
#ifdef CHROME9_OWNER_HOST_TEST
    chrome9_owner_test_clflush(p, bytes, true, line);
#else
    uintptr_t end = (uintptr_t)p + bytes;
    cpu_write_drain();
    for (uintptr_t at = (uintptr_t)p & ~(uintptr_t)(line - 1u); at < end; at += line)
        __asm__ volatile("clflush (%0)" :: "r"(at) : "memory");
    cpu_write_drain();
#endif
}
static void cpu_flush_features(void)
{
    if (c9.clflush_known) return;
    c9.clflush_known = true;
#ifdef CHROME9_OWNER_HOST_TEST
    unsigned line = 0;
    c9.clflush = chrome9_owner_test_cpu_clflush(&line);
    c9.clflush_line = line;
#else
    uint32_t a, b, c, d;
    cpuid(0, &a, &b, &c, &d);
    if (a >= 1) {
        cpuid(1, &a, &b, &c, &d);
        c9.clflush = (d >> 19) & 1u;
        c9.clflush_line = ((b >> 8) & 0xffu) * 8u;
    }
#endif
    if (!c9.clflush_line || (c9.clflush_line & (c9.clflush_line - 1u))) c9.clflush = false;
}

/* ---- the lease ---------------------------------------------------------------- */
static bool claim_live(unsigned i)
{
    if (c9.claim[i] < 0 || !registry_valid(c9.claim[i], c9.gen[i])) return false;
    const struct resource *r = registry_get((unsigned)c9.claim[i]);
    return r && r->state == RS_ACTIVE;
}
static bool lease_valid(void)
{
    c9.st.lease_checks++;
    bool ok = c9.active && !c9.lost && c9.regs[0] && c9.regs[1] && c9.fb.handle >= 0 &&
              registry_valid(c9.fb.handle, c9.fb.generation);
    for (unsigned i = 0; ok && i < NCLAIMS; i++) ok = claim_live(i);
    if (!ok) c9.st.lease_failures++;
    return ok;
}

/* ---- chrome9_port_io: the module's accessors ---------------------------------- */
static uint32_t io_mmio_read(void *ctx, unsigned bar, uint32_t offset, unsigned bytes)
{
    (void)ctx;
    if (bar > 1 || (bytes != 1 && bytes != 2 && bytes != 4) || (offset & (bytes - 1u)) ||
        offset > CHROME9_OWNER_REG_WINDOW - bytes || !lease_valid()) {
        c9.st.mmio_refused++;
        return 0xffffffffu;
    }
    c9.st.mmio_reads++;
    return hw_mmio_read(bar, offset, bytes);
}
static void io_mmio_write(void *ctx, unsigned bar, uint32_t offset, uint32_t value, unsigned bytes)
{
    (void)ctx;
    if (bar > 1 || (bytes != 1 && bytes != 2 && bytes != 4) || (offset & (bytes - 1u)) ||
        offset > CHROME9_OWNER_REG_WINDOW - bytes || !lease_valid()) {
        c9.st.mmio_refused++;
        return;
    }
    c9.st.mmio_writes++;
    hw_mmio_write(bar, offset, value, bytes);
}
/* The module names the GPU function and the north-bridge functions D0F0,
 * D0F2 and D0F3 of bus 0 (glue.c ciuki_chrome9_pci_get_slot); every other
 * function is refused here too, and the glue admits only the writes the
 * module makes (glue.c admitted_write). */
static bool cfg_function(unsigned devfn)
{
    return devfn == (unsigned)(c9.pci.dev << 3 | c9.pci.fn) || devfn == 0 || devfn == 2 || devfn == 3;
}
static bool cfg_shape(unsigned devfn, unsigned where, unsigned bytes)
{
    return c9.have_pci && cfg_function(devfn) && where <= 0xff && (bytes == 1 || bytes == 2 || bytes == 4) &&
           !(where & (bytes - 1u));
}
static int io_pci_read(void *ctx, unsigned devfn, unsigned where, uint32_t *value, unsigned bytes)
{
    (void)ctx;
    *value = 0xffffffffu;
    if (!cfg_shape(devfn, where, bytes) || !lease_valid()) { c9.st.cfg_refused++; return -ENODEV; }
    c9.st.cfg_reads++;
    return hw_cfg_read(devfn, where, value, bytes);
}
static int io_pci_write(void *ctx, unsigned devfn, unsigned where, uint32_t value, unsigned bytes)
{
    (void)ctx;
    if (!cfg_shape(devfn, where, bytes) || !lease_valid()) { c9.st.cfg_refused++; return -ENODEV; }
    c9.st.cfg_writes++;
    return hw_cfg_write(devfn, where, value, bytes);
}
static bool port_owned(uint16_t port, unsigned bytes)
{
    uint16_t last = (uint16_t)(port + bytes - 1u);
    if (ciuki_vga_color_port(port) && ciuki_vga_color_port(last)) return claim_live(C_COLOR);
    if (ciuki_vga_mono_port(port) && ciuki_vga_mono_port(last)) return claim_live(C_MONO);
    return false;
}
static uint32_t io_port_read(void *ctx, uint16_t port, unsigned bytes)
{
    (void)ctx;
    if ((bytes != 1 && bytes != 2) || !port_owned(port, bytes) || !lease_valid()) {
        c9.st.port_refused++;
        return bytes == 2 ? 0xffffu : 0xffu;
    }
    c9.st.port_reads++;
    return hw_port_read(port, bytes);
}
static void io_port_write(void *ctx, uint16_t port, uint32_t value, unsigned bytes)
{
    (void)ctx;
    if ((bytes != 1 && bytes != 2) || !port_owned(port, bytes) || !lease_valid()) {
        c9.st.port_refused++;
        return;
    }
    c9.st.port_writes++;
    hw_port_write(port, value, bytes);
}
static void io_clflush(void *ctx, const void *address, unsigned long bytes)
{
    (void)ctx;
    if (!address || !bytes) return;
    cpu_flush_features();
    if (c9.clflush) {
        c9.st.clflushes++;
        chrome9_clflush_range(address, bytes, c9.clflush_line);
    } else {
        /* clflush_cache_range's caller, drm_clflush_virt_range: WBINVD
         * where the CPU has no CLFLUSH (drivers/gpu/drm/drm_cache.c). */
        c9.st.wbinvds++;
#ifdef CHROME9_OWNER_HOST_TEST
        chrome9_owner_test_clflush(address, bytes, false, 0);
#else
        wbinvd();
#endif
    }
}
static bool io_valid(void *ctx) { (void)ctx; return lease_valid(); }

static const struct chrome9_port_io port_io = {
    .ctx = &c9, .mmio_read = io_mmio_read, .mmio_write = io_mmio_write, .pci_read = io_pci_read,
    .pci_write = io_pci_write, .port_read = io_port_read, .port_write = io_port_write, .clflush = io_clflush,
    .valid = io_valid,
};

/* ---- detection ------------------------------------------------------------------ */
static bool chrome9_probe(const struct pci_func *p)
{
    return p && p->vendor == CHROME9_OWNER_VENDOR && p->device == CHROME9_OWNER_DEVICE && p->class_code == 3 &&
           !p->subclass && !(p->header_type & 127u) && (p->command & 2u) && !p->bus;
}
static const struct display_match matches[] = { {CHROME9_OWNER_VENDOR, CHROME9_OWNER_DEVICE, 3, 255} };
extern const struct display_driver chrome9_driver;
static const struct pci_func *owner_of(const struct fb_device *fb)
{
    const struct display_driver *table[] = { &chrome9_driver };
    const struct pci_func *p = NULL;
    return display_driver_select(fb, table, 1, &p) ? p : NULL;
}
/* Device memory, never RAM nor the kernel image (as driver.c physical). */
static bool device_range(uint32_t start, uint32_t bytes)
{
    if (start < 0x100000u || !bytes || bytes > UINT32_MAX - start) return false;
    uint64_t end = (uint64_t)start + bytes;
    const struct ciuki_boot_info *b = bootinfo_get();
    if (start < b->kernel_end && end > b->kernel_start) return false;
    for (unsigned i = 0; i < b->e820_count; i++) {
        const struct ciuki_e820 *r = &b->e820[i];
        if (r->type == CBI_E820_RAM && start < r->base + r->length && end > r->base) return false;
    }
    return true;
}
static bool memory_bar(const struct pci_func *p, unsigned bar, uint32_t *base, uint32_t *bytes)
{
    uint32_t flags = pci_bar_flags(p, bar);
    *base = p->bar[bar] & ~15u;
    *bytes = pci_bar_bytes(p, bar);
    return (flags & PCI_RES_MEM) && !(flags & (PCI_RES_DISABLED | PCI_RES_UNSET)) && !(p->bar[bar] & 1u) &&
           *bytes && device_range(*base, *bytes);
}
static bool d0f3_present(void)
{
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *f = pci_get(i);
        if (f && !f->bus && !f->dev && f->fn == 3 && f->vendor == CHROME9_OWNER_VENDOR &&
            f->device == CHROME9_OWNER_D0F3) return true;
    }
    return false;
}
static bool eligible(const struct fb_device *fb)
{
    const char *why;
    if (display_accel_disabled(&why)) { c9.decision = why; return false; }
    if (c9.blocked || c9.lost) { c9.decision = c9.lost ? "module_lost" : "session_quarantined"; return false; }
    const struct pci_func *p = owner_of(fb);
    if (!p || !chrome9_probe(p)) { c9.decision = "ownership_unproved"; return false; }
    uint32_t base[3], bytes[3];
    for (unsigned b = 0; b < 3; b++)
        if (!memory_bar(p, b, &base[b], &bytes[b])) { c9.decision = "bar_invalid"; return false; }
    if (bytes[0] != CHROME9_OWNER_REG_BYTES || bytes[1] != CHROME9_OWNER_REG_BYTES ||
        bytes[2] <= CHROME9_OWNER_LOCAL_FIRST + 16u * 1024u * 1024u + CHROME9_OWNER_TAIL_RESERVED) {
        c9.decision = "bar_size_unsupported"; return false;
    }
    for (unsigned a = 0; a < 3; a++)
        for (unsigned b = a + 1; b < 3; b++)
            if (base[a] < (uint64_t)base[b] + bytes[b] && base[b] < (uint64_t)base[a] + bytes[a]) {
                c9.decision = "bar_overlap"; return false;
            }
    /* The firmware scanout lies inside the first 16 MiB of BAR2, below the
     * module's local pool (chrome9_sl_init) and its tail pages. */
    if (!fb->mapped || fb->windowed || fb->phys < base[2] || !fb->size ||
        (uint64_t)fb->phys + fb->size > (uint64_t)base[2] + CHROME9_OWNER_LOCAL_FIRST) {
        c9.decision = "scanout_outside_aperture"; return false;
    }
    /* The presentation is the modesetting DDX at depth 24 on a 32 bpp dumb
     * front (chrome9_gem.c chrome9_gem_dumb_create admits bpp 32 only, as
     * the module's primary plane formats are XRGB8888/ARGB8888), and fbdev
     * lends only a view of the same layout (fbdev_accel_scanout). */
    if (fb->width < 320 || fb->height < 200 || fb->width > 4096 || fb->height > 4096 || fb->bpp != 32 ||
        fb->red_size != 8 || fb->green_size != 8 || fb->blue_size != 8 || !fb->pitch) {
        c9.decision = "mode_unsupported"; return false;
    }
    if (!d0f3_present()) { c9.decision = "dram_controller_absent"; return false; }
    return true;
}

/* ---- claims and windows -------------------------------------------------------- */
static bool releasing_idle(int handle, gen_t generation)
{
    (void)handle; (void)generation;
    return !c9.port && !c9.regs[0] && !c9.regs[1];
}
static int release_claims(void)
{
    int e = 0;
    for (unsigned i = 0; i < NCLAIMS; i++) {
        if (c9.claim[i] < 0) continue;
        const struct resource *r = registry_get((unsigned)c9.claim[i]);
        int x = !r || r->generation != c9.gen[i] ? -EINVAL : 0;
        if (!x && r->state == RS_ACTIVE) x = registry_quiesce(c9.claim[i], c9.gen[i], releasing_idle);
        if (!x) x = registry_release(c9.claim[i], c9.gen[i]);
        if (x) { (void)registry_quarantine(c9.claim[i], c9.gen[i]); e = -EIO; }
        c9.claim[i] = -1;
    }
    return e;
}
static void revoke_windows(void)
{
    for (unsigned b = 0; b < 2; b++) {
        if (c9.regs[b]) vmm_revoke_mmio((void *)c9.regs[b], CHROME9_OWNER_REG_WINDOW);
        c9.regs[b] = NULL;
    }
}
static int claim(unsigned i, enum res_type type, uint32_t start, uint32_t bytes)
{
    int h = registry_claim(type, start, start + bytes, claim_names[i], false);
    if (h < 0) return h;
    const struct resource *r = registry_get((unsigned)h);
    if (!r) return -EIO;
    c9.claim[i] = h;
    c9.gen[i] = r->generation;
    return registry_activate(h, c9.gen[i]);
}
static int acquire(const struct pci_func *p)
{
    for (unsigned b = 0; b < 3; b++) (void)memory_bar(p, b, &c9.bar[b], &c9.bar_bytes[b]);
    int e = claim(C_BAR0, RES_MMIO, c9.bar[0], c9.bar_bytes[0]);
    if (!e) e = claim(C_BAR1, RES_MMIO, c9.bar[1], c9.bar_bytes[1]);
    if (!e) e = claim(C_LOCAL, RES_MMIO, c9.bar[2] + CHROME9_OWNER_LOCAL_FIRST,
                      c9.bar_bytes[2] - CHROME9_OWNER_LOCAL_FIRST);
    if (!e) e = claim(C_COLOR, RES_PORT, CIUKI_VGA_COLOR_FIRST, CIUKI_VGA_COLOR_END - CIUKI_VGA_COLOR_FIRST);
    if (!e) e = claim(C_MONO, RES_PORT, CIUKI_VGA_MONO_FIRST, CIUKI_VGA_MONO_END - CIUKI_VGA_MONO_FIRST);
    for (unsigned b = 0; !e && b < 2; b++) {
        if (!c9.window[b]) c9.window[b] = vmm_reserve_mmio(CHROME9_OWNER_REG_WINDOW);
        c9.regs[b] = c9.window[b] ? vmm_replace_mmio(c9.window[b], CHROME9_OWNER_REG_WINDOW, c9.bar[b],
                                                     CHROME9_OWNER_REG_WINDOW) : NULL;
        if (!c9.regs[b]) e = -ENOMEM;
    }
    if (e) {
        revoke_windows();
        (void)release_claims();
    }
    return e;
}

/* ---- render3d and the adapter -------------------------------------------------- */
static const struct render3d_backend *backend(void);
static void lose(const char *why)
{
    if (!c9.lost) {
        c9.lost = true;
        c9.reason = why;
        klog("[display] chrome9 owner lost reason=%s error=%d", why, c9.last_error);
    }
    c9.blocked = true;
    c9.cpu_safe = false;
    if (c9.service && !c9.service->quarantined) render3d_device_lost(c9.service);
}
/* ---- fx-chromeh6 part 4: the Chrome9 Gallium client's lease and PRESENT -------
 * The client is the Mesa 26.2.2 chrome9 driver back-ported onto the 21.3.9
 * Gallium core (sdk/gallium/chrome9.c, ciukigl-chrome9.dll, CG_FAMILY_CHROME9
 * 24): a buffer-object family (sdk/mesa/device.c bo_device_open) whose GEM
 * objects live in the module; the native render3d contexts stay software
 * (no heap extent), as for the other linuxdrm owners (vmwgfx_owner.c,
 * nouveau61_platform.c). */
#define C9_GALLIUM_FAMILY 24u      /* CG_FAMILY_CHROME9, sdk/gallium/ciuki_gallium.h; GL_MODULE_FAMILY_CHROME9 */
#define C9_LAYOUT_MAX 2048u        /* chrome9_resource.c CHROME9_MAX_SURFACE_DIMENSION */
/* chrome9_drm.h (f27a5925): DRM_IOCTL_CHROME9_GEM_CPU_ACCESS =
 * DRM_IOW(DRM_COMMAND_BASE + 0x1f, struct drm_chrome9_gem_cpu_access
 * {__u32 handle, flags; __u64 offset, size;}): 'd' 0x5f, 24 bytes;
 * DRM_CHROME9_GEM_CPU_PREPARE_READ (1 << 2). tests/host/chrome9_owner_test.c
 * checks both against the UAPI header. */
#define C9_GEM_CPU_ACCESS 0x4018645fu
#define C9_GEM_CPU_PREPARE_READ (1u << 2)
struct c9_cpu_access { uint32_t handle, flags; uint64_t offset, size; };

/* The scanout this owner presents into: the DDX's published front, or the
 * firmware view before it (ddx_present publishes it before any client). */
static const struct fb_device *present_target(void) { return c9.published ? &c9.front : &c9.fb; }

/* QUERY/OPEN: the client's ciuki_drm_info. The desktop is the DDX's
 * XRGB8888 front (ddx_present: depth 24, 32 bpp), so the client renders
 * 32-bit colour (B8G8R8X8/A8: sdk/gallium/chrome9.c present); its colour
 * buffers are linear display targets (chrome9_resource.c
 * chrome9_resource_local: DISPLAY_TARGET stays in GART pages), at most the
 * surface limit and the screen. A depth request (16 or 24 bits) is granted
 * Z16: the driver's depth targets are Z16 (DRAW_TRIANGLE_D16), while X8Z24
 * and S8Z24 stay behind its CHROME9_EXPERIMENTAL_X8Z24 switch, off by
 * default "until the complete Gallium FBO/draw/clear/rebind path passes on
 * silicon" (chrome9_resource.c chrome9_format_supported), so a 24-bit
 * lease would leave the client without a visual; WGL's pixel format choice
 * is a best match, and the mach64 owner grants Z16 the same way. */
static int layout(void *ctx, const struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                  struct ciuki_drm_info *info)
{
    (void)ctx;
    c9.st.layouts++;
    const struct fb_device *fb = present_target();
    if (!c9.port || c9.lost || !c9.active || s->generation != c9.fb.generation || !fb->mapped ||
        fb->generation != s->generation) return -ENODEV;
    if (!a->width || !a->height || a->width > fb->width || a->height > fb->height || a->width > C9_LAYOUT_MAX ||
        a->height > C9_LAYOUT_MAX) return -EINVAL;
    if (a->format != 32 || fb->bpp != 32 || (a->levels != 0 && a->levels != 16 && a->levels != 24))
        return -EOPNOTSUPP;
    *info = (struct ciuki_drm_info){ .version = CIUKI_DRM_VERSION, .driver = C9_GALLIUM_FAMILY,
                                     .chipset = c9.pci.device, .generation = s->generation,
                                     .width = a->width, .height = a->height, .color_bits = a->format,
                                     .depth_bits = a->levels ? 16u : 0u };
    c9.st.layouts_granted++;
    return 0;
}

/* The bytes of the record's rows inside its object: [offset, offset + span). */
static uint64_t record_span(const struct ciuki_drm_present *r)
{
    return (uint64_t)(r->height - 1u) * r->pitch + (uint64_t)r->width * r->cpp;
}

/* The CPU copy of PRESENT and the window present (adapter.h present_bo,
 * present_window_bo), as upstream's X server copies a linear client buffer
 * with the CPU (the modesetting DDX 0.9.0 has no acceleration;
 * chrome9_resource.c "Linear shadows are copied by the CPU to the
 * drawable"): first the driver's own CPU access rule, GEM_CPU_ACCESS
 * PREPARE_READ over the record's rows (chrome9_engine.c
 * chrome9_gem_cpu_access_ioctl: the wait until the device no longer uses
 * the object, 5 s, then the invalidate of the CPU lines the device's
 * non-snooped writes made stale), through the client's handle (present_bo)
 * or on the object the adapter holds (present_window_bo,
 * chrome9_port_cpu_read_object); then the object's kernel view (the
 * module's shmem vmap) and the rows copied into the scanout inside one
 * presenter section. The front is the DDX's GART object, which IGA1 reads
 * through snooped PTEs (chrome9_drm.h: "Scanout reads snoop the CPU caches
 * and need no announcement"). rect[i] = {source x, y in the record's plane,
 * destination x, y on the scanout, width, height}. */
static int present_rects(struct linuxdrm_file *file, struct drm_gem_object *frame, const struct ciuki_drm_present *r,
                         uint32_t generation, const struct fb_device *fb, const uint32_t (*rect)[6], unsigned count)
{
    for (unsigned i = 0; i < count; i++)
        if (rect[i][0] + (uint64_t)rect[i][4] > r->width || rect[i][1] + (uint64_t)rect[i][5] > r->height ||
            rect[i][2] + (uint64_t)rect[i][4] > fb->width || rect[i][3] + (uint64_t)rect[i][5] > fb->height)
            return -EINVAL;
    if ((uint64_t)r->width * r->cpp > r->pitch) return -EINVAL;
    int e;
    if (frame) {
        e = chrome9_port_cpu_read_object(c9.port, frame, r->offset, record_span(r));
    } else {
        struct c9_cpu_access access = { r->handle, C9_GEM_CPU_PREPARE_READ, r->offset, record_span(r) };
        e = linuxdrm_ioctl(file, C9_GEM_CPU_ACCESS, &access, sizeof(access), (uintptr_t)&access, NULL);
    }
    struct linuxdrm_bo_view view = {0};
    if (!e) e = frame ? linuxdrm_bo_vmap_object(file, frame, &view) : linuxdrm_ciuki_present_view(file, r, &view);
    if (!e && frame && (uint64_t)r->offset + record_span(r) > view.bytes) {
        int u = linuxdrm_bo_vunmap(file, &view);   /* a failed release keeps the view (below) */
        e = u ? u : -EINVAL;
    }
    int view_error = e;
    if (!e) {
        e = fbdev_render3d_enter(generation);
        if (!e) {
            /* The DDX's own writes to the front first (op_sync: modesetting
             * queues none; its sync answers its fault state). */
            if (c9.ddx && chrome9_ddx_sync(c9.ddx)) e = -EIO;
            if (!e) {
                const uint8_t *src = (const uint8_t *)view.pixels + r->offset;
                for (unsigned i = 0; i < count; i++) {
                    size_t bytes = (size_t)rect[i][4] * r->cpp;
                    const uint8_t *from = src + (size_t)rect[i][1] * r->pitch + (size_t)rect[i][0] * r->cpp;
                    uint8_t *to = fb->mapped + (size_t)rect[i][3] * fb->pitch + (size_t)rect[i][2] * r->cpp;
                    for (uint32_t y = 0; y < rect[i][5]; y++)
                        memcpy(to + (size_t)y * fb->pitch, from + (size_t)y * r->pitch, bytes);
                }
            }
            fbdev_render3d_leave();
        }
    }
    int release_error = 0;
    if (view_error && (view.pixels || view.priv[0])) release_error = view_error;
    else if (view.pixels) release_error = frame ? linuxdrm_bo_vunmap(file, &view) : linuxdrm_ciuki_present_view_end(file, &view);
    else if (view.priv[0]) release_error = -EIO;
    if (release_error) {
        /* An uncompleted release keeps the view record: the device is contained. */
        c9.present_view = view;
        e = release_error;
        c9.last_error = e;
        lose("present_release");
    } else if (e == -EIO || e == -ETIMEDOUT) {
        c9.last_error = e;
        lose(e == -EIO ? "present_lost" : "present_timeout");
    }
    if (e) c9.st.present_failures++;
    else c9.st.presents++;
    return e;
}

/* CIUKI_DRM_IOCTL_PRESENT: the client's colour object on its lease, at the
 * scanout's origin. No conversion hook (adapter.h present_window_convert):
 * this owner's screen is always XRGB8888, so drm_frame_conversion is
 * DRM_CONVERT_NONE for every frame it presents (a 16-bit layout is refused
 * at the layout). */
static int present_bo(void *ctx, struct linuxdrm_file *file, const struct ciuki_drm_present *r,
                      const struct ciuki_drm_info *lease)
{
    (void)ctx;
    const struct fb_device *fb = present_target();
    if (!c9.port || c9.lost || !c9.active || !fb->mapped || fb->windowed || fb->generation != lease->generation)
        return -ENODEV;
    if (!r->width || !r->height || r->width > lease->width || r->height > lease->height || r->cpp * 8u != fb->bpp)
        return -EINVAL;
    const uint32_t whole[1][6] = { { 0, 0, 0, 0, r->width < fb->width ? r->width : fb->width,
                                     r->height < fb->height ? r->height : fb->height } };
    return present_rects(file, NULL, r, lease->generation, fb, whole, 1);
}

/* PRESENT_WINDOW of a window drawable's client (adapter.h
 * present_window_bo): the object the adapter holds (`frame`, never the
 * record's handle) copied into the window's visible boxes by present_bo's
 * CPU copy. The screen the kernel names must be this owner's scanout. No
 * box: nothing of this owner is in flight (every copy completes inside its
 * request). */
static int present_window_bo(void *ctx, struct linuxdrm_file *file, struct drm_gem_object *frame,
                             const struct ciuki_drm_present *r, const struct ciuki_drm_info *lease,
                             const struct fb_device *screen, const uint32_t (*rect)[6], unsigned count)
{
    (void)ctx;
    const struct fb_device *fb = present_target();
    if (!c9.port || c9.lost || !c9.active || !fb->mapped || fb->windowed || fb->generation != lease->generation)
        return -ENODEV;
    if (!screen || screen->generation != fb->generation || screen->width != fb->width ||
        screen->height != fb->height || screen->bpp != fb->bpp || r->cpp * 8u != fb->bpp) return -EACCES;
    if (!r->width || !r->height || r->width > lease->width || r->height > lease->height || count > R3D_WINDOW_BOXES)
        return -EINVAL;
    if (!frame) return -EINVAL;
    if (!count) return 0;
    c9.st.window_presents++;
    return present_rects(file, frame, r, lease->generation, fb, rect, count);
}
static bool qualified(void *dev, uint32_t generation)
{
    (void)dev;
    struct chrome9_port_stats ps;
    if (!c9.port || c9.lost || !c9.active || generation != c9.fb.generation) return false;
    chrome9_port_get_stats(c9.port, &ps);
    return ps.engine_ready && !ps.quarantined;
}
static int no_layout(void *dev, struct render3d_resource *r) { (void)dev; (void)r; return -EOPNOTSUPP; }
static int no_validate(void *dev, const struct render3d_request *q, struct render3d_resource *const r[R3D_REFS])
{ (void)dev; (void)q; (void)r; return -EOPNOTSUPP; }
static int unavailable(void *dev) { (void)dev; return -EOPNOTSUPP; }
static void leave(void *dev) { (void)dev; }
static int no_execute(void *dev, const struct render3d_request *q, struct render3d_resource *const r[R3D_REFS])
{ (void)dev; (void)q; (void)r; return -EOPNOTSUPP; }
static void service_quarantine(void *dev) { (void)dev; }
static void caps(void *dev, struct ciuki_r3d_caps *out) { (void)dev; *out = (struct ciuki_r3d_caps){0}; }
static int attach(struct render3d_service *s, const struct render3d_host *host, uint32_t generation)
{
    if (!qualified(NULL, generation)) return -ENODEV;
    if (c9.service) return -EBUSY;
    render3d_init(s, host, generation, backend(), &c9, (struct render3d_extent){0, 0});
    c9.owner = (struct linuxdrm_ciuki_owner){ .service = s, .device = chrome9_port_device(c9.port), .ctx = &c9,
                                              .layout = layout, .present_bo = present_bo,
                                              .present_window_bo = present_window_bo };
    linuxdrm_kernel_owner_hooks(&c9.owner);
    int e = linuxdrm_ciuki_register(&c9.owner);
    if (e) { s->backend = NULL; s->admission = false; return e; }
    c9.registered = true;
    c9.service = s;
    c9.st.attaches++;
    return 0;
}
static void detach(struct render3d_service *s, void *dev)
{
    (void)dev;
    if (c9.service != s) return;
    if (c9.registered) linuxdrm_ciuki_unregister(&c9.owner);
    c9.registered = false;
    c9.service = NULL;
}
/* The module is bound by the 2D start for the whole mode: a client's open
 * finds it bound (reserve) and its close leaves it bound (unreserve). */
static int reserve(void *dev) { (void)dev; return c9.port && !c9.lost ? 0 : -ENODEV; }
static void unreserve(void *dev) { (void)dev; }
static const struct render3d_backend c9_backend = {
    .drm = &linuxdrm_ciuki_driver, .features = 0, .qualified = qualified, .layout = no_layout,
    .validate = no_validate, .enter = unavailable, .leave = leave, .execute = no_execute, .idle = unavailable,
    .quarantine = service_quarantine, .attach = attach, .detach = detach, .query_caps = caps,
    .reserve = reserve, .unreserve = unreserve,
};
static const struct render3d_backend *backend(void) { return &c9_backend; }

/* ---- the presentation: X.Org modesetting DDX on the module's KMS -------------------
 * Part 3 obligation 4c (decision D2): upstream presents through the
 * modesetting DDX on this module's KMS; the DDX reaches the device only
 * through DRM files of the module (msddx/drm_chrome9.c). Its register, port
 * and aperture services refuse, and a register or port access is an owner
 * fault, as for nouveau's KMS DDX (nv2d/nouveau61_platform.c). */
static void ddx_refused(const char *why) { c9.st.ddx_refused++; if (c9.active) lose(why); }
static int ddx_map(void *ctx, enum xddx_map_kind kind, uint64_t phys, uint32_t bytes, void **out)
{ (void)ctx; (void)kind; (void)phys; (void)bytes; *out = NULL; c9.st.ddx_refused++; return -EOPNOTSUPP; }
static void ddx_unmap(void *ctx, enum xddx_map_kind kind, void *mapped, uint32_t bytes)
{ (void)ctx; (void)kind; (void)mapped; (void)bytes; }
static uint32_t ddx_reg_read(void *ctx, uint32_t at, unsigned width)
{ (void)ctx; (void)at; (void)width; ddx_refused("ddx_register_access"); return UINT32_MAX; }
static void ddx_reg_write(void *ctx, uint32_t at, unsigned width, uint32_t value)
{ (void)ctx; (void)at; (void)width; (void)value; ddx_refused("ddx_register_access"); }
static uint8_t ddx_in(void *ctx, uint16_t at) { (void)ctx; (void)at; ddx_refused("ddx_port_access"); return 255; }
static void ddx_out(void *ctx, uint16_t at, uint8_t value) { (void)ctx; (void)at; (void)value; ddx_refused("ddx_port_access"); }
static void ddx_delay(void *ctx, unsigned us)
{
    (void)ctx;
#ifdef CHROME9_OWNER_HOST_TEST
    chrome9_owner_test_delay(us);
#else
    (void)hw_delay_us(us, HW_DELAY_STEP_US, 0);
#endif
}
static uint64_t ddx_now(void *ctx)
{
    (void)ctx;
#ifdef CHROME9_OWNER_HOST_TEST
    return chrome9_owner_test_now_us();
#else
    uint64_t per_ms = ktime_tsc_per_ms();
    if (!cpu_tsc_available() || !per_ms) return ktime_ticks() * 1000u;
    uint64_t c = ktime_cycles();
    return c / per_ms * 1000u + c % per_ms * 1000u / per_ms;
#endif
}
/* The X server's log to klog (fx-chromeh6 part 4 item 3), as the other KMS
 * DDX owners route theirs (radeon2d/kms_host.c sv_log). What reaches it is
 * always "%s" with a finished line: the server's messages (xddx xserver.c
 * emit, its errors and warnings, formatted by the server's own integer
 * formatter) and libdrm's fprintf (msddx/libc.c, formatted by the same
 * formatter); the composition references no drmMsg, the one raw-format
 * path (test_chrome9_ddx.py). Bounded like printk_ratelimited, with
 * Linux's defaults (include/linux/ratelimit_types.h
 * DEFAULT_RATELIMIT_INTERVAL 5 * HZ, DEFAULT_RATELIMIT_BURST 10): at most
 * 10 lines per 5 s, the suppressed count logged when the next interval
 * opens (lib/ratelimit.c ___ratelimit "callbacks suppressed"). */
#define DDX_LOG_INTERVAL_US 5000000u
#define DDX_LOG_BURST 10u
static struct { uint64_t begin; uint32_t printed, missed; bool open; } ddx_log_rs;
static void ddx_log(void *ctx, const char *format, va_list args)
{
    uint64_t now = ddx_now(ctx);
    if (!ddx_log_rs.open || now - ddx_log_rs.begin >= DDX_LOG_INTERVAL_US) {
        if (ddx_log_rs.missed) klog("[display] chrome9 ddx: %u server messages suppressed", ddx_log_rs.missed);
        ddx_log_rs.begin = now;
        ddx_log_rs.printed = ddx_log_rs.missed = 0;
        ddx_log_rs.open = true;
    }
    if (ddx_log_rs.printed >= DDX_LOG_BURST) {
        ddx_log_rs.missed++;
        c9.st.ddx_log_suppressed++;
        return;
    }
    ddx_log_rs.printed++;
    c9.st.ddx_log_lines++;
    char line[160];
    kvsnprintf(line, sizeof(line), format, args);
    klog("[display] chrome9 ddx %s", line);
}
static void *ddx_alloc(void *ctx, size_t bytes)
{ (void)ctx; return bytes <= KHEAP_MAX_REQUEST ? kmalloc(bytes) : kpages_alloc(bytes); }
static void ddx_free(void *ctx, void *mapped, size_t bytes)
{ (void)ctx; if (bytes <= KHEAP_MAX_REQUEST) kfree(mapped); else kpages_free(mapped, bytes); }
/* The scanout leaves the DDX: the front's picture back in the firmware frame
 * buffer, fbdev's view withdrawn, then CloseScreen (drmmode's CRTC off, the
 * front removed, its DRM file closed). 0; fbdev's error with the view still
 * lent; or -EIO with the view withdrawn and the DDX kept. */
static int ddx_withdraw(void)
{
    if (c9.published) {
        for (uint32_t y = 0; y < c9.fb.height; y++)
            memcpy(c9.fb.mapped + (size_t)y * c9.fb.pitch, c9.front.mapped + (size_t)y * c9.front.pitch,
                   (size_t)c9.fb.width * (c9.fb.bpp / 8u));
        int e = fbdev_accel_scanout(c9.fb.generation, NULL);
        if (e) return e;
        c9.published = false;
    }
    if (c9.ddx) {
        int e = chrome9_ddx_destroy(c9.ddx);
        if (e) { c9.st.ddx_error = e; return -EIO; }
        c9.ddx = NULL;
        c9.st.ddx_destroys++;
    }
    c9.st.presenting = false;
    return 0;
}
/* After chrome9_port_create: the DDX on the bound module, the firmware
 * picture copied into its front, fbdev's scanout lent to that front. */
static int ddx_present(const struct fb_device *fb, const struct pci_func *p)
{
    c9.st.ddx_starts++;
    c9.drm = (struct chrome9_ddx_drm){ .port = c9.port,
        .pci = { .vendor = p->vendor, .device = p->device, .revision = p->revision, .bar0 = c9.bar[0],
                 .primary = true, .bar = {c9.bar[0], c9.bar[1], c9.bar[2]},
                 .bar_bytes = {c9.bar_bytes[0], c9.bar_bytes[1], c9.bar_bytes[2]},
                 .domain = 0, .bus = p->bus, .dev = p->dev, .func = p->fn } };
    c9.services = (struct xddx_services){ .ctx = &c9, .map = ddx_map, .unmap = ddx_unmap, .reg_read = ddx_reg_read,
        .reg_write = ddx_reg_write, .port_in = ddx_in, .port_out = ddx_out, .delay_us = ddx_delay, .now_us = ddx_now,
        .log = ddx_log, .alloc = ddx_alloc, .free = ddx_free, .drm = &chrome9_ddx_drm_ops, .drm_ctx = &c9.drm };
    const struct xddx_layout l = { .bpp = 32, .depth = 24, .pitch_pixels = fb->width };
    const struct xddx_mode m = { .width = fb->width, .height = fb->height, .refresh = 60 };
    struct chrome9_ddx_surface s = {0};
    int e = chrome9_ddx_start(&c9.drm.pci, &c9.services, &l, &m, &c9.ddx, &s);
    if (!e && (c9.lost || !s.pixels || s.width != fb->width || s.height < fb->height || s.bpp != 32 ||
               s.depth != 24 || s.pitch < fb->width * 4u || (uint64_t)s.pitch * fb->height > s.bytes ||
               (uint64_t)s.pitch * fb->height > UINT32_MAX)) e = -EIO;
    if (!e) {
        /* System memory behind the GART (chrome9_gem.c shmem objects,
         * chrome9_engine.c snooped scanout PTEs): no linear physical alias,
         * so the view carries phys 0; fbdev only compares it while lent. */
        c9.front = *fb;
        c9.front.mapped = s.pixels;
        c9.front.phys = 0;
        c9.front.pitch = s.pitch;
        c9.front.size = s.pitch * fb->height;
        for (uint32_t y = 0; y < fb->height; y++)
            memcpy(c9.front.mapped + (size_t)y * c9.front.pitch, fb->mapped + (size_t)y * fb->pitch,
                   (size_t)fb->width * 4u);
        e = fbdev_accel_scanout(fb->generation, &c9.front);
        c9.published = !e;
    }
    if (!e) { c9.st.presenting = true; return 0; }
    c9.st.ddx_failures++;
    c9.st.ddx_error = e;
    klog("[display] chrome9 ddx start error=%d fault=%s", e, c9.ddx ? chrome9_ddx_fault(c9.ddx) : "none");
    return e;
}

/* ---- the 2D owner's accel_ops --------------------------------------------------- */
static int op_sync(void *ctx)
{
    (void)ctx;
    if (c9.lost) return -EIO;
    if (c9.active && !lease_valid()) { lose("lease_lost"); return -EIO; }
    /* No 2D work is queued (modesetting 0.9.0 has no acceleration); the
     * server's sync answers its fault state. */
    if (c9.ddx && chrome9_ddx_sync(c9.ddx)) { lose("ddx_fault"); return -EIO; }
    return 0;
}
static bool cursor_hardware(void) { return c9.ddx && !c9.lost && chrome9_ddx_cursor_capable(c9.ddx); }
static unsigned op_capabilities(void *ctx) { (void)ctx; return cursor_hardware() ? 2u : 0u; }
static bool op_cpu_ready(void *ctx) { (void)ctx; return c9.cpu_safe; }
static int cursor_result(int e)
{
    if (e && e != -EOPNOTSUPP && e != -EINVAL) lose("ddx_cursor");
    return e;
}
static int op_cursor_set(void *ctx, const struct accel_cursor *c)
{
    (void)ctx;
    if (!c) return -EINVAL;
    if (!cursor_hardware()) return -EOPNOTSUPP;
    /* fbdev supplies the colours as 0xRRGGBB (exact_rgb); a depth 24
     * XRGB8888 pixel is the same value otherwise. */
    uint32_t fg = c->exact_rgb ? c->foreground_rgb : c->foreground & 0xffffffu;
    uint32_t bg = c->exact_rgb ? c->background_rgb : c->background & 0xffffffu;
    return cursor_result(chrome9_ddx_cursor_image(c9.ddx, c->mask, c->image, bg, fg));
}
static int op_cursor_move(void *ctx, int32_t x, int32_t y)
{ (void)ctx; return cursor_hardware() ? cursor_result(chrome9_ddx_cursor_move(c9.ddx, x, y)) : -EOPNOTSUPP; }
static int op_cursor_show(void *ctx, bool show)
{ (void)ctx; return cursor_hardware() ? cursor_result(chrome9_ddx_cursor_show(c9.ddx, show)) : -EOPNOTSUPP; }
static int op_cursor_off(void *ctx) { return op_cursor_show(ctx, false); }
/* The sole stop authority: the order in which the device goes back to the
 * firmware (display.c's VBE hand-back follows a successful stop). */
static int op_stop(void *ctx)
{
    (void)ctx;
    if (c9.service) {
        int e = render3d_close(c9.service);
        if (e && !render3d_close_retained(c9.service, e)) return e;   /* transient: a client transaction */
        if (e) c9.service->admission = false;
        if (c9.registered) linuxdrm_ciuki_unregister(&c9.owner);
        c9.registered = false;
        c9.service = NULL;
    }
    /* The presentation before the module: the module's KMS client ends
     * first, as Xorg exits before the module is removed. */
    int w = ddx_withdraw();
    if (w && c9.published) return w;            /* fbdev refused the hand-back: the DDX still presents */
    if (w) {
        /* CloseScreen failed (a quarantined device, a view the layer would
         * not release): the DDX keeps its DRM file and mappings, so the
         * module stays bound with its pages for the boot, as a retained
         * module below, and the claims are quarantined. */
        c9.retained = c9.port;
        c9.port = NULL;
        c9.st.retained++;
        c9.last_error = w;
        c9.active = false;
        lose("ddx_retained");
        for (unsigned i = 0; i < NCLAIMS; i++)
            if (c9.claim[i] >= 0) (void)registry_quarantine(c9.claim[i], c9.gen[i]);
        return -EIO;
    }
    if (c9.port) {
        struct chrome9_port *port = c9.port;
        int e = chrome9_port_destroy(port);
        if (e == -EBUSY) return e;              /* a file of the module is still open */
        c9.port = NULL;
        if (e) {
            /* Retained (chrome9_take_quarantine_hold, a quarantined layer):
             * the engine may still read its ring and GART pages. Keep every
             * claim (quarantined) and the windows: the device stays the
             * module's for the boot. */
            c9.retained = port;
            c9.st.retained++;
            c9.last_error = e;
            c9.active = false;
            lose("chrome9_retained");
            for (unsigned i = 0; i < NCLAIMS; i++)
                if (c9.claim[i] >= 0) (void)registry_quarantine(c9.claim[i], c9.gen[i]);
            return -EIO;
        }
        c9.st.destroys++;
    }
    c9.active = false;
    revoke_windows();
    int e = release_claims();
    c9.st.stops++;
    c9.fb = (struct fb_device){ .handle = -1 };
    if (e) { c9.last_error = e; lose("claim_release"); return e; }
    c9.decision = "stopped";
    return 0;
}
static int unichrome_c9_param(const char *name, const char *value)
{
    int e = chrome9_port_param(name, value);
    if (e) klog("[display] chrome9 parameter %s=%s error=%d", name, value, e);
    return e;
}
static const struct accel_ops *start(const struct fb_device *fb, struct vfs *vfs)
{
    (void)vfs;
    c9.st.starts++;
    if (!eligible(fb)) return NULL;
    if (!c9.marker_persisted || c9.marker_retained) { c9.decision = "marker_missing"; return NULL; }
    if (c9.port || c9.active) { c9.decision = "already_active"; return NULL; }
    const struct pci_func *p = owner_of(fb);
    if (!p) return NULL;
    c9.pci = *p;
    c9.have_pci = true;
    c9.fb = *fb;
    int e = acquire(p);
    if (e) { c9.decision = "claim_failed"; c9.last_error = e; c9.fb.handle = -1; return NULL; }
    c9.active = true;
    c9.cpu_safe = true;
    e = linuxdrm_kernel_init();
    if (e) { c9.decision = "layer_init"; goto refused; }
    /* chrome9_drv.c: enable binds the driver, engine brings up the
     * persistent GART/ring (chrome9_engine.c); both 0400 (set before the
     * bind, as on the kernel command line). */
    e = unichrome_c9_param("enable", "1");
    if (!e) e = unichrome_c9_param("engine", "1");
    /* chrome9_drv.c kms (native IGA1 KMS, 0400) and fixed_iga1 (IGA1 drives
     * every connector: the IGA2 path is not silicon-tested upstream,
     * docs/research/chrome9-kms-bringup.md); chrome9_kms.c cursor_sf (0400,
     * opt-in): the IGA1 hardware icon with its images in the local pool,
     * which the module maps on demand (patches 0006-0008; upstream's notes,
     * chrome9-hdmi-cursor.md "Hardware cursor": HI images fetched from SL,
     * as openchrome does). */
    if (!e) e = unichrome_c9_param("kms", "1");
    if (!e) e = unichrome_c9_param("fixed_iga1", "1");
    if (!e) e = unichrome_c9_param("cursor_sf", "1");
    if (e) { c9.decision = "parameters"; goto refused; }
    uint32_t pool = c9.bar_bytes[2] - CHROME9_OWNER_LOCAL_FIRST - CHROME9_OWNER_TAIL_RESERVED;
    const struct chrome9_port_config cfg = {
        .pci_device = p->device, .subsystem_vendor = p->sub_vendor, .subsystem_device = p->sub_device,
        .revision = p->revision, .slot = p->dev, .function = p->fn,
        .bar_bus = {c9.bar[0], c9.bar[1], c9.bar[2]},
        .bar_bytes = {c9.bar_bytes[0], c9.bar_bytes[1], c9.bar_bytes[2]},
        .fb_map = NULL,                 /* BAR2 ranges on demand: the layer's freeable ioremap */
        /* pdev->irq: the inventory's line (fx-pirq steering wrote it) when
         * the function has a pin; the layer's default route attaches it
         * through the shared DRI1 interrupt core, which refuses an unproved
         * line (-ENODEV: the module's request_irq then runs polled). */
        .irq = p->irq_pin && p->irq_line && p->irq_line < 16u ? p->irq_line : 0,
        .vram_first = CHROME9_OWNER_LOCAL_FIRST, .vram_bytes = pool & ~(C9_PAGE - 1u),
        /* The whole GART the module programs (chrome9_engine.c
         * CHROME9_GART_ENTRIES: a 64 KiB table of 4-byte entries), as the
         * i915 owner's budget is its whole GTT (owner decision 2026-11-25). */
        .ram_pages = CHROME9_OWNER_GART_PAGES,
    };
    c9.st.irq = cfg.irq;
    struct chrome9_port *port = NULL;
    c9.st.cursor_sf = true;
    e = chrome9_port_create(&port_io, &cfg, &port);
    c9.first_create_error = e;
    c9.cursor_refusal = e ? chrome9_port_cursor_refusal() : 0;
    if (e && e != -EIO && c9.cursor_refusal) {
        /* With cursor_sf=1 the probe fails when the icon cannot be set up
         * (chrome9_kms.c chrome9_cursor_init: no local pool, as when the
         * platform refuses its pages, or no engine; "cannot initialize
         * opt-in IGA1 cursor"), which the module reports to the port
         * (kernel patch 0007). Bind again with upstream's default 0, whose
         * path continues without them: the software cursor. Any other
         * probe error is the bind's answer: no second probe. */
        c9.st.cursor_rebinds++;
        c9.st.cursor_sf = false;
        int perr = unichrome_c9_param("cursor_sf", "0");
        e = perr ? perr : chrome9_port_create(&port_io, &cfg, &port);
    }
    c9.create_error = e;
    if (e) {
        c9.st.create_failures++;
        if (e == -EIO) {
            /* A BUG, a hung wait or a revoked lease during the probe: the
             * layer keeps the device quarantined with what it allocated. */
            c9.active = false;
            c9.last_error = e;
            lose("chrome9_probe_lost");
            for (unsigned i = 0; i < NCLAIMS; i++)
                if (c9.claim[i] >= 0) (void)registry_quarantine(c9.claim[i], c9.gen[i]);
            return NULL;
        }
        c9.decision = "create_refused";
        goto refused;
    }
    c9.port = port;
    c9.st.creates++;
    c9.ops = (struct accel_ops){ .ctx = &c9, .sync = op_sync, .stop = op_stop, .capabilities = op_capabilities,
                                 .cpu_ready = op_cpu_ready, .cursor_set = op_cursor_set, .cursor_move = op_cursor_move,
                                 .cursor_show = op_cursor_show, .cursor_off = op_cursor_off };
    e = ddx_present(fb, p);
    if (e) {
        /* The bound module is unbound by the same order as a stop; a DDX
         * or module that cannot be released leaves the owner lost with its
         * claims quarantined (op_stop). */
        int s = op_stop(&c9);
        c9.decision = "presentation_refused";
        c9.last_error = e;
        c9.blocked = true;
        klog("[display] chrome9 presentation refused error=%d stop=%d", e, s);
        return NULL;
    }
    c9.decision = "none";
    c9.reason = "bound";
    klog("[display] chrome9 bound pci=%04x:%04x irq=%u bar1=%08x bar2=%08x+%08x", p->vendor, p->device,
         (unsigned)cfg.irq, (unsigned)c9.bar[1], (unsigned)c9.bar[2], (unsigned)c9.bar_bytes[2]);
    return &c9.ops;
refused:
    c9.last_error = e;
    c9.blocked = true;
    c9.active = false;
    revoke_windows();
    if (release_claims()) lose("claim_release");
    c9.fb.handle = -1;
    klog("[display] chrome9 start refused reason=%s error=%d", c9.decision, e);
    return NULL;
}
static const struct accel_ops *fallback(void)
{
    if (!c9.port && !c9.retained) return NULL;
    return &c9.ops;
}
static void quarantine(const char *why)
{
    c9.blocked = true;
    c9.decision = why;
    /* The lease ends: the module's next access sees io.valid false and the
     * layer quarantines the device before any register write. */
    if (c9.active) c9.active = false;
}

/* ---- the keyed Automatic Skip Driver marker ---------------------------------- */
static int marker(struct vfs *vfs, bool clear, bool *previous)
{
    const struct pci_func *p = owner_of(fbdev_get());
    return display_attempt_marker(vfs, MARKER_ID, CHROME9_OWNER_VENDOR, p ? p->device : CHROME9_OWNER_DEVICE,
                                  NULL, clear, previous, NULL);
}
static int attempt_begin(struct vfs *vfs)
{
    c9.marker_persisted = false;
    if (!eligible(fbdev_get())) return -EIO;
    bool previous = false;
    int e = marker(vfs, false, &previous);
    if (e || previous) {
        c9.blocked = true;
        c9.marker_retained = previous;
        c9.decision = previous ? "previous_attempt" : "marker_unavailable";
        return e ? e : -EIO;
    }
    c9.marker_persisted = true;
    return 0;
}
static int attempt_end(struct vfs *vfs)
{
    if (!c9.marker_persisted || c9.marker_retained || c9.lost) return -EIO;
    bool previous = false;
    int e = marker(vfs, true, &previous);
    c9.marker_persisted = false;
    if (e) klog("[display] chrome9 marker clear error=%d admission=unchanged", e);
    return e;
}
static int attempt_failed(struct vfs *vfs) { (void)vfs; c9.blocked = true; c9.marker_persisted = false; return 0; }

static bool summary(bool *ready, bool *used, const char **reason)
{
    *ready = c9.active && !c9.lost;
    *used = c9.port != NULL;
    *reason = c9.lost ? c9.reason : c9.decision;
    return true;
}
static void snapshot(struct ciuki_accel_info *out)
{
    memset(out, 0, sizeof(*out));
    out->driver = CIUKI_ACCEL_DRIVER_LEGACY_NATIVE;
    out->quarantined = c9.lost || c9.blocked;
    out->generation = c9.fb.generation;
}
static void record(void)
{
    struct chrome9_port_stats ps = {0};
    if (c9.port) chrome9_port_get_stats(c9.port, &ps);
    klog("[display] driver=chrome9 ready=%u lost=%u reason=%s engine=%u irq=%u mmio=%u/%u refused=%u",
         (unsigned)(c9.active && !c9.lost), (unsigned)c9.lost, c9.lost ? c9.reason : c9.decision,
         (unsigned)ps.engine_ready, (unsigned)c9.st.irq, (unsigned)c9.st.mmio_reads, (unsigned)c9.st.mmio_writes,
         (unsigned)c9.st.mmio_refused);
}
static int unbind_ready(void)
{
    /* A retained module keeps its pages and claims: the binding stays. */
    return c9.retained || c9.port ? -EBUSY : 0;
}

/* The family's second render3d descriptor (driver.c's render_family is the
 * UniChrome one), as intel2d's gen3_family and sis's sis315_family. */
static const struct render3d_family chrome9_family = {
    .status = R3D_UNQUALIFIED, .potential_units = 2, .potential_texture_size = 2048, .backend = backend };

const struct display_driver chrome9_driver = {
    .render3d = &chrome9_family, .id = "chrome9", .name = "VIA Chrome9 HD (VX900)",
    /* No declared attempt file: the registry's keyed 2D marker and the
     * runtime marker of display_attempt_marker("chrome9") are the only
     * attempt records (attempt.c). */
    .attempt_3d_mask = 0,
    .matches = matches, .match_count = ARRAY_SIZE(matches), .framebuffer_bar = 2,
    .probe = chrome9_probe, .eligible = eligible, .start = start, .fallback = fallback,
    .attempt_begin = attempt_begin, .attempt_end = attempt_end, .attempt_failed = attempt_failed,
    .quarantine = quarantine, .summary = summary, .snapshot = snapshot, .record = record,
    .unbind_ready = unbind_ready,
};

void chrome9_owner_get_stats(struct chrome9_owner_stats *out)
{
    *out = c9.st;
    out->active = c9.active;
    out->lost = c9.lost;
    out->blocked = c9.blocked;
    out->registered = c9.registered;
    out->marker_persisted = c9.marker_persisted;
    out->marker_retained = c9.marker_retained;
    out->decision = c9.decision;
    out->reason = c9.reason;
    out->last_error = c9.last_error;
    out->create_error = c9.create_error;
    out->first_create_error = c9.first_create_error;
    out->cursor_refusal = c9.cursor_refusal;
    struct chrome9_port_stats ps = {0};
    if (c9.port) chrome9_port_get_stats(c9.port, &ps);
    out->engine_ready = ps.engine_ready;
}
struct chrome9_port *chrome9_owner_port(void) { return c9.port; }
#ifdef CHROME9_OWNER_HOST_TEST
static void test_ddx_line(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    c9.services.log(c9.services.ctx, format, args);
    va_end(args);
}
/* A line as the bound DDX's server hands it to the log service it holds
 * (xddx xserver.c emit: "%s" and the finished line). */
bool chrome9_owner_test_ddx_log(const char *line)
{
    if (!c9.ddx || !c9.services.log) return false;
    test_ddx_line("%s", line);
    return true;
}
#endif

void chrome9_owner_module_release(void)
{
    if (c9.port || c9.retained || c9.regs[0] || c9.regs[1]) return;   /* a retained device keeps them */
    for (unsigned b = 0; b < 2; b++) {
        if (c9.window[b]) vmm_release_mmio(c9.window[b], CHROME9_OWNER_REG_WINDOW);
        c9.window[b] = NULL;
    }
}
