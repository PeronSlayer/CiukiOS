/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gap61 (G5): platform glue of the Linux v4.4 DRI1 radeon port on the
 * existing Radeon owner. It reuses the qualified 3D heap mapping and claims
 * of radeon3d_owner.c, the 2D owner's MMIO, and allocates the private PCI
 * GART pages. The original CP lifecycle runs only while a DRM client is
 * open; the desktop's 2D registers are restored around every CP use, and
 * PCI bus mastering is enabled only for that time (the 2D owner is
 * admitted with it off). Firmware: linux-firmware radeon/R100_cp.bin and
 * radeon/R200_cp.bin, installed in the FIRMWARE folder (ID 62; C:/System/firmware). */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include <ciuki/fbdev.h>
#include <ciuki/folder_path.h>
#include <ciuki/display_driver.h>
#include "../../../fs/vfs.h"
#include "radeon3d.h"
#include "mesa_owner.h"
#include "../drm/drm.h"
#include "../drm/dri1_irq_kernel.h"
#include "../../../../../third_party/linux-dri1-drm/radeon/radeon_family.h"

/* Linux v4.4 include/drm/drm_pciids.h radeon_PCI_IDS: the family and flags
 * Linux hands radeon_driver_load for each device. */
#define PCI_ANY_ID 0xffffffffu
struct radeon_pci_id { uint32_t vendor, device, subvendor, subdevice, class_code, class_mask; unsigned long data; };
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-field-initializers" /* the table's {0, 0, 0} terminator */
static const struct radeon_pci_id radeon_ids[] = {
#include "../../../../../third_party/linux-dri1-drm/radeon/drm_pciids.h"
    radeon_PCI_IDS
};
#pragma clang diagnostic pop

static const unsigned saved_2d[] = {
    0x16e0, /* DEFAULT_PITCH_OFFSET */ 0x142c, /* DST_PITCH_OFFSET */ 0x1428, /* SRC_PITCH_OFFSET */
    0x16e8, /* DEFAULT_SC_BOTTOM_RIGHT */ 0x16ec, /* SC_TOP_LEFT */ 0x16f0, /* SC_BOTTOM_RIGHT */
    0x146c, /* DP_GUI_MASTER_CNTL */ 0x147c, /* DP_BRUSH_FRGD_CLR */ 0x16cc, /* DP_WRITE_MSK */
    0x16c0, /* DP_CNTL */ 0x1c3c, /* RB3D_CNTL */ 0x3428, /* RB2D_DSTCACHE_MODE */ 0x0b00, /* SURFACE_CNTL */
};

static struct {
    struct radeon_mesa_owner owner;
    struct radeon_engine *engine;
    struct radeon_mesa_cp *cp;
    volatile uint8_t *linear;
    struct render3d_extent heap;
    struct { void *pointer; uint32_t physical, bytes; struct mm_pin pin; } dma[2];
    uint8_t firmware[2048];
    uint32_t firmware_class; /* 1 R100, 2 R200 once loaded */
    uint32_t saved[ARRAY_SIZE(saved_2d)];
    bool lost, master;
    /* fx-legacydrm: the module's interrupt (shared DRI1 core, kernel slot
     * RADEON_DRI1_SLOT); claimed while the line's registry claim is held. */
    struct dri1_device vbl;
    bool irq_claimed;
    /* fx-legacydrm round 3: between radeon_mesa_owner_power(false) and (true). */
    bool suspended;
    uint32_t power_saved[ARRAY_SIZE(saved_2d)];
    /* fx-legacydrm round 5 (lead decision 1; mesa-drm-port.md L.8.1, L.9):
     * the retained claim, as rage128/mesa_platform.c. retained: the CP runs
     * the client's queued work and the 2D owner's registers wait in saved[];
     * parked: the client's fbdev claim is kept between its requests;
     * queued_us: the last request, for the display worker's hold;
     * wait_start: the bound of the current wait (ring space, ages). */
    bool retained, parked, in_section;
    uint64_t queued_us, wait_start;
    /* fx-legacydrm round 5 (L.10): a flip client's console scanout. crtc2:
     * the chip has a second CRTC (not RADEON_SINGLE_CRTC), whose offset
     * registers radeon_cp_dispatch_flip also writes; their values at OPEN. */
    bool crtc2;
    uint32_t crtc2_offset, crtc2_offset_cntl;
    /* fx-legacydrm round 6 (R5-6; L.12.1): the plane the module's last
     * queued flip shows (VRAM offset, 0: row 0), its frame age, and whether
     * the hardware's LAST_FRAME (SCRATCH_REG0) has passed it. */
    uint32_t shown_offset, shown_frame;
    bool shown_settled;
} platform;
/* The hold of a drained parked claim before the display worker releases it
 * (Savage's SAVAGE3D_MESA_HOLD_US, r128 R128_MESA_HOLD_US) and the bound of
 * one wait for ring space, a DMA buffer, a frame or an IRQ_WAIT sequence. */
#define RADEON_MESA_HOLD_US 20000u
#define RADEON_MESA_WAIT_US 2000000u
extern bool fbdev_change_pending(void) __attribute__((weak));
extern int fbdev_render3d_sleep(void) __attribute__((weak));
/* fx-legacydrm round 6 (R5-6): weak for the fixtures without the display's
 * page tracking. */
extern void fbdev_render3d_scanout(uint32_t, bool) __attribute__((weak));
extern bool fbdev_render3d_pointer_owed(void) __attribute__((weak));
#define RADEON_DRI1_SLOT DRI1_DISPLAY_SLOT
#define RADEON_DRI1_OWNER "radeon-dri1"

int radeon_mesa_display_write_byte(unsigned, uint8_t);
int radeon_mesa_display_master(int);
volatile uint8_t *radeon3d_owner_heap(uint32_t, struct render3d_extent *, struct radeon_engine **, struct vfs **);
void radeon3d_owner_bind_mesa(struct radeon_mesa_owner *);

static bool valid(void)
{
    return platform.engine && platform.engine->active && !platform.engine->quarantined &&
        platform.engine->fb.generation == platform.owner.generation;
}
static uint32_t read_register(void *ctx, unsigned reg)
{
    (void)ctx;
    if (!valid() || reg >= RADEON_REGSIZE || (reg & 3u)) return UINT32_MAX;
    return platform.engine->io.read(platform.engine->io.ctx, reg);
}
static void write_register(void *ctx, unsigned reg, uint32_t value)
{
    (void)ctx;
    if (!valid() || reg >= RADEON_REGSIZE || (reg & 3u)) { platform.lost = true; return; }
    platform.engine->io.write(platform.engine->io.ctx, reg, value);
}
static void write_byte(void *ctx, unsigned reg, uint8_t value)
{
    (void)ctx;
    if (!valid() || radeon_mesa_display_write_byte(reg, value)) platform.lost = true;
}
static void delay_us(void *ctx, unsigned us)
{
    (void)ctx;
    if (platform.engine) (void)platform.engine->io.delay(platform.engine->io.ctx, us);
}
static void barrier(void *ctx) { (void)ctx; __atomic_thread_fence(__ATOMIC_SEQ_CST); }
static uint64_t now_us(void) { return platform.engine ? platform.engine->io.now(platform.engine->io.ctx) : 0; }
/* One step of a bounded wait inside a 3D section: the presenter is released
 * for a scheduler tick (fbdev_render3d_sleep), the claim kept. */
static void wait_step(void)
{
    if (fbdev_render3d_sleep) (void)fbdev_render3d_sleep();
    else delay_us(NULL, 1000);
}
/* radeon_mesa_io.pause: the transport's ring-space wait, bounded. */
static int pause_op(void *ctx)
{
    (void)ctx;
    if (!valid() || now_us() - platform.wait_start >= RADEON_MESA_WAIT_US) return 1;
    wait_step();
    return 0;
}
static void *allocate(void *ctx, size_t bytes)
{
    (void)ctx;
    if (!bytes || bytes > 512u * 1024u - 16) return NULL;
    uint32_t *p = desktop_buffer_alloc((uint32_t)bytes + 16, MM_IO_REQUEST);
    if (p) { *p = (uint32_t)bytes + 16; return p + 4; }
    return NULL;
}
static void deallocate(void *ctx, void *pointer)
{
    (void)ctx;
    if (pointer) { uint32_t *p = (uint32_t *)pointer - 4; desktop_buffer_free(p, *p, MM_IO_REQUEST); }
}
/* Pinned, coherent, physically contiguous pages below 1 GiB (the GART
 * pages and the PCI GART table), as the r128 port. */
static void *dma_allocate(void *ctx, uint32_t bytes, uint32_t *physical)
{
    (void)ctx;
    if (!bytes || (bytes & 4095u) || bytes > RADEON_MESA_GART_BYTES) return NULL;
    unsigned slot = 0;
    while (slot < 2 && platform.dma[slot].pointer) slot++;
    if (slot == 2 || !mm_pin || !mm_unpin) return NULL;
    uint32_t p = pmm_alloc_contig(bytes / PAGE_SIZE);
    if (!p) return NULL;
    if ((uint64_t)p + bytes > 0x40000000ull || !vmm_cache_alias_ok(p, bytes, 0)) goto fail;
    for (unsigned i = 0; i < bytes / PAGE_SIZE; i++) {
        uint32_t phys = p + i * PAGE_SIZE, pte = vmm_kernel_pte((uint32_t)(uintptr_t)P2V(phys));
        if ((pte & ~4095u) != phys || (pte & (PTE_P | PTE_W | PTE_U)) != (PTE_P | PTE_W)) goto fail;
    }
    mm_claim(p, bytes / PAGE_SIZE, MM_DMA);
    struct mm_pin pin = {.generation = platform.owner.generation, .first_pfn = p / PAGE_SIZE, .pages = bytes / PAGE_SIZE,
                         .address_mask = UINT32_MAX, .alignment = PAGE_SIZE, .direction = MM_PIN_BIDIRECTIONAL};
    if (mm_pin(&pin)) { mm_release(p, bytes / PAGE_SIZE, MM_DMA); goto fail; }
    platform.dma[slot].pointer = P2V(p);
    platform.dma[slot].physical = p;
    platform.dma[slot].bytes = bytes;
    platform.dma[slot].pin = pin;
    *physical = p;
    return P2V(p);
fail:
    for (unsigned i = 0; i < bytes / PAGE_SIZE; i++) pmm_free(p + i * PAGE_SIZE);
    return NULL;
}
static void dma_release(void *ctx, void *pointer, uint32_t bytes, uint32_t physical)
{
    (void)ctx;
    for (unsigned slot = 0; slot < 2; slot++)
        if (platform.dma[slot].pointer == pointer && platform.dma[slot].physical == physical &&
            platform.dma[slot].bytes == bytes) {
            if (mm_unpin(&platform.dma[slot].pin, platform.owner.generation)) { platform.lost = true; return; }
            for (unsigned i = 0; i < bytes / PAGE_SIZE; i++) mm_free(physical + i * PAGE_SIZE, MM_DMA);
            memset(&platform.dma[slot], 0, sizeof(platform.dma[slot]));
            return;
        }
    platform.lost = true;
}
static const struct radeon_mesa_io io = {.alloc = allocate, .free = deallocate, .read = read_register,
    .write = write_register, .write8 = write_byte, .delay_us = delay_us, .dma_alloc = dma_allocate,
    .dma_free = dma_release, .barrier = barrier, .pause = pause_op};

static void lost(void)
{
    if (!platform.lost) klog("[3d] radeon-mesa lost cp=%u master=%u", platform.cp != NULL, platform.master);
    platform.lost = true;
    platform.owner.ready = 0;
    if (platform.engine) {
        platform.engine->cpu_safe = false;
        radeon_engine_quarantine(platform.engine, "mesa_cp_failure");
    }
}
void radeon_mesa_owner_lost(void *ctx) { (void)ctx; lost(); }

static void save_2d(void)
{
    for (unsigned i = 0; i < ARRAY_SIZE(saved_2d); i++) platform.saved[i] = read_register(NULL, saved_2d[i]);
}
static int restore_2d(void)
{
    for (unsigned i = 0; i < ARRAY_SIZE(saved_2d); i++) write_register(NULL, saved_2d[i], platform.saved[i]);
    if (platform.lost) return -EIO;
    return radeon_engine_idle(platform.engine);
}
static int wait_idle(void *ctx)
{
    (void)ctx;
    if (!valid() || platform.lost) return -ENODEV;
    return platform.cp ? radeon_mesa_cp_idle(platform.cp) : radeon_engine_idle(platform.engine);
}
static int submit(void *ctx, const uint32_t *words, unsigned n, const struct radeon_mesa_dma *dma, unsigned ndma)
{
    (void)ctx;
    if (!platform.cp || !valid() || platform.lost) return -EACCES;
    if (platform.suspended) return -EAGAIN;   /* never reached: the power pass refuses 3D sections */
    if (platform.retained) return -EBUSY;      /* fx-legacydrm round 5: never beside the retained CP */
    save_2d();
    platform.engine->cpu_safe = false;
    int e = radeon_mesa_cp_submit(platform.cp, words, n, dma, ndma);
    if (e) { lost(); return e; }
    e = restore_2d();
    if (e) lost();
    return e;
}
/* fx-legacydrm round 5 (L.9): the transport's asynchronous operations,
 * inside the client's 3D section. The first request after a release saves
 * the 2D registers mesalock restores (saved_2d); the CP then keeps running
 * between requests until release(). */
static int queue(void *ctx, const uint32_t *words, unsigned n, const struct radeon_mesa_dma *dma, unsigned ndma)
{
    (void)ctx;
    if (!platform.cp || !valid() || platform.lost) return -EACCES;
    if (platform.suspended) return -EAGAIN;   /* never reached: the power pass refuses 3D sections */
    if (!platform.retained) {
        save_2d();
        platform.engine->cpu_safe = false;
        platform.retained = true;
    }
    platform.wait_start = now_us();
    int e = radeon_mesa_cp_queue(platform.cp, words, n, dma, ndma);
    if (e) { lost(); return e; }
    platform.queued_us = now_us();
    return 0;
}
/* The hardware's ages, with reg < 4 first the bounded wait until
 * scratch[reg] >= target: on the module's software interrupt for LAST_SWI
 * when installed (the original radeon_irq_wait, 3 s per pass), else polled
 * with a presenter sleep between reads (inside a 3D section) or a plain
 * delay (IRQ_WAIT and AGES run without one). A target the hardware never
 * reaches within the bound is a hung engine: the owner's loss. */
static int ages(void *ctx, uint32_t *scratch, unsigned reg, uint32_t target)
{
    (void)ctx;
    if (!platform.cp || !valid() || platform.lost) return -EACCES;
    uint64_t start = now_us();
    for (;;) {
        int e = radeon_mesa_cp_ages(platform.cp, scratch);
        if (e) { lost(); return e; }
        if (reg >= 4 || scratch[reg] >= target) return 0;
        if (!valid() || now_us() - start >= RADEON_MESA_WAIT_US) { lost(); return -EBUSY; }
        if (reg == 3 && platform.owner.irq) {
            e = radeon_mesa_cp_wait_irq(platform.cp, target);
            if (e && e != -EBUSY && e != -EINTR) { lost(); return e; }
        } else if (platform.in_section) wait_step();
        else delay_us(NULL, 1000);
    }
}
/* fx-legacydrm round 6 (R5-6; L.12.1): the shown plane is settled once the
 * hardware's LAST_FRAME reached its flip's frame. */
static void shown_settle(void)
{
    if (!platform.shown_offset || platform.shown_settled) return;
    platform.shown_settled = true;
    if (fbdev_render3d_scanout) fbdev_render3d_scanout(platform.shown_offset, true);
}
static bool shown_passed(void)
{
    uint32_t scratch[4] = {0};
    return platform.cp && !radeon_mesa_cp_ages(platform.cp, scratch) &&
        (int32_t)(scratch[0] - platform.shown_frame) >= 0;
}
/* The owner's op (mesa_owner.c shown), inside the client's section after a
 * flipping client's request, and with offset 0 after its flip cleanup. */
static void shown_op(void *ctx, uint32_t offset, uint32_t frame)
{
    (void)ctx;
    if (offset == platform.shown_offset && frame == platform.shown_frame) return;
    platform.shown_offset = offset;
    platform.shown_frame = frame;
    platform.shown_settled = !offset || !platform.retained || shown_passed();
    if (fbdev_render3d_scanout) fbdev_render3d_scanout(offset, platform.shown_settled);
}
/* Before a parked claim: the lease's software pointer waits for the queued
 * flip (fbdev_render3d_pointer_owed); the wait for its frame (bounded, the
 * owner's loss beyond RADEON_MESA_WAIT_US) is paid only while a software
 * pointer is shown over a flipping client. */
static void shown_wait(void)
{
    if (!platform.shown_offset || platform.shown_settled || !fbdev_render3d_pointer_owed ||
        !fbdev_render3d_pointer_owed()) return;
    uint64_t start = now_us();
    while (!shown_passed()) {
        if (!valid() || platform.lost || now_us() - start >= RADEON_MESA_WAIT_US) { lost(); return; }
        wait_step();
    }
    shown_settle();
}
/* L.8.1 release: the module's idle and CP stop, the 2D owner's registers
 * back, its engine idle. Presenter held (the client's section). */
static int release_cp(void)
{
    if (!platform.retained) return 0;
    if (!platform.cp || !valid() || platform.lost) return -EACCES;
    int e = radeon_mesa_cp_release(platform.cp);
    if (!e) e = restore_2d();
    if (e) { lost(); return e; }
    platform.retained = false;
    shown_settle(); /* fx-legacydrm round 6: radeon_do_cp_idle ran every flip */
    return 0;
}
static int gart_write(void *ctx, uint32_t at, const void *data, uint32_t bytes)
{
    (void)ctx;
    if (!platform.cp || !valid() || platform.lost) return -EACCES;
    return radeon_mesa_cp_gart_write(platform.cp, at, data, bytes);
}
/* fx-q3cpu round 6: CONTROL_REF's GART write, read from the caller once. */
static int gart_write_user(void *ctx, uint32_t at, const struct radeon_mesa_user *user, uint32_t address, uint32_t bytes)
{
    (void)ctx;
    if (!platform.cp || !valid() || platform.lost) return -EACCES;
    return radeon_mesa_cp_gart_write_user(platform.cp, at, user, address, bytes);
}
static int memory(void *ctx, uint32_t at, void *data, uint32_t bytes, int write)
{
    (void)ctx;
    struct render3d_extent h = platform.heap;
    if (!valid() || !platform.linear || at < h.first || bytes > h.bytes || at - h.first > h.bytes - bytes) return -EINVAL;
    int e = wait_idle(NULL);
    if (e) { lost(); return e; }
    volatile uint8_t *p = platform.linear + (at - h.first);
    uint8_t *d = data;
    if (write) for (uint32_t i = 0; i < bytes; i++) p[i] = d[i];
    else for (uint32_t i = 0; i < bytes; i++) d[i] = p[i];
    platform.engine->io.drain(platform.engine->io.ctx);
    return 0;
}
static void extents(const struct radeon_mesa_config *c, uint32_t at[4], uint32_t bytes[4])
{
    uint32_t rows = (c->height + 15u) & ~15u;
    at[0] = c->front; at[1] = c->back; at[2] = c->depth; at[3] = c->texture;
    bytes[0] = bytes[1] = PAGE_ALIGN_UP(c->color_pitch * rows);
    bytes[2] = PAGE_ALIGN_UP(c->depth_pitch * rows);
    bytes[3] = c->texture_bytes;
}
static int guards(void *ctx, const struct radeon_mesa_config *c)
{
    (void)ctx;
    int e = wait_idle(NULL);
    if (e) return e;
    if (!valid() || !platform.linear) return -ENODEV;
    uint32_t at[4], bytes[4];
    extents(c, at, bytes);
    for (unsigned i = 0; i < 4; i++) for (unsigned j = 0; j < 4096; j++)
        if (platform.linear[at[i] - platform.heap.first - 4096 + j] != 0x5a ||
            platform.linear[at[i] - platform.heap.first + bytes[i] + j] != 0x5a) return -EIO;
    return 0;
}
/* fx-legacydrm: the line's claim goes after the module's own lastclose
 * uninstalled its interrupt (radeon_mesa_cp_destroy) or an install failed. */
static void irq_release(void)
{
    if (!platform.irq_claimed) return;
    (void)dri1_kernel_bind(RADEON_DRI1_SLOT, NULL);
    int e = dri1_kernel_release(RADEON_DRI1_SLOT);
    if (e) klog("[3d] radeon-mesa irq release result=%d", e);
    else platform.irq_claimed = false;
    platform.owner.irq = 0;
}
/* fx-legacydrm: drmCtlInstHandler of the X.Org DDX after radeon_cp_init
 * (xf86-video-ati 6.14.6 radeon_dri.c RADEONDRIIrqInit): the original
 * radeon_driver_irq_preinstall/postinstall on the shared PCI line, through
 * the shared DRI1 core. No firmware-proven level route, or any failure:
 * the module keeps its no-IRQ path (Mesa reads IRQ_NR 0), as the DDX
 * continues without an interrupt when drmCtlInstHandler fails. */
static void irq_install(void)
{
    platform.owner.irq = 0;
    const struct pci_func *pci = display_driver_owner();
    if (!pci || !platform.cp) return;
    int line = dri1_kernel_claim(RADEON_DRI1_SLOT, pci, RADEON_DRI1_OWNER), e = line < 0 ? line : 0;
    if (!e) {
        platform.irq_claimed = true;
        e = radeon_mesa_cp_irq_init(platform.cp, &platform.vbl, &dri1_kernel_platform, RADEON_DRI1_SLOT);
        if (!e) e = dri1_kernel_bind(RADEON_DRI1_SLOT, &platform.vbl);
        if (!e) e = radeon_mesa_cp_irq_install(platform.cp, (unsigned)line);
    }
    klog("[3d] radeon-mesa irq pin=%u line=%d result=%d", pci->irq_pin, line, e);
    if (!e) { platform.owner.irq = (uint32_t)line; return; }
    /* A postinstall whose free_irq was refused keeps the chain member, the
     * claim and the transport (radeon_mesa_cp_irq_install: broken); the
     * release then fails and the owner quarantines, as any unproven stop. */
    if (line > 0 && platform.vbl.irq == (unsigned)line) return;
    irq_release();
}
static int wait_vblank(void *ctx, struct dri1_wait_vblank *w)
{
    (void)ctx;
    return platform.cp ? radeon_mesa_cp_wait_vblank(platform.cp, w) : -EOPNOTSUPP;
}
static int release(void *ctx)
{
    (void)ctx;
    if (!platform.cp) return 0;
    /* fx-legacydrm round 5: a retained CP's 2D registers are the ones its
     * first request saved; radeon_mesa_cp_destroy idles and stops it. */
    if (!platform.retained) save_2d();
    platform.retained = false;
    /* fx-legacydrm round 6: never leave fbdev following a plane whose heap
     * may be reused (the close's cleanup normally said 0 already). */
    if (platform.shown_offset && fbdev_render3d_scanout) fbdev_render3d_scanout(0, true);
    platform.shown_offset = platform.shown_frame = 0;
    platform.shown_settled = false;
    int e = radeon_mesa_cp_destroy(platform.cp);
    klog("[3d] radeon-mesa release result=%d", e);
    if (e) { lost(); return e; }
    platform.cp = NULL;
    irq_release();
    if (platform.master) {
        e = radeon_mesa_display_master(0);
        if (e) { lost(); return e; }
        platform.master = false;
    }
    e = restore_2d();
    if (e) lost();
    /* fx-legacydrm round 5 (L.10): the close's cleanup gave the console its
     * scanout back before this release; the 2D proof checks it again. */
    else if (platform.engine) platform.engine->scanout_lent = false;
    return e;
}
/* fx-legacydrm round 5 (docs/design/mesa-drm-port.md L.10): the module's
 * page flip shows the client's front and back planes with the CRTC of the
 * leased mode, so they must be what this mode's CRTC scans: its size, pixel
 * format and pitch (CRTC_PITCH, qualified equal to fb.pitch by
 * radeon_engine_prepare), past the visible frame, 8-byte aligned
 * (xf86-video-ati 6.14.6 RADEONDoAdjustFrame: "Base &= ~7"). Linux v4.4
 * radeon_cp_dispatch_flip writes CRTC2_OFFSET too (crtc2_base + page): a
 * chip with a second CRTC flips only while CRTC2 is off (CRTC2_GEN_CNTL
 * 0x3f8, CRTC2_EN bit 25: xf86-video-ati radeon_reg.h), so no other head
 * shows the client's planes; its offset registers are kept for
 * scanout_home. radeon_do_init_pageflip reads CRTC_OFFSET_CNTL and
 * CRTC2_OFFSET_CNTL; their values seed the verifier's register file. */
#define RADEON_FLIP_CRTC_OFFSET 0x0224u
#define RADEON_FLIP_CRTC_OFFSET_CNTL 0x0228u
#define RADEON_FLIP_CRTC2_OFFSET 0x0324u
#define RADEON_FLIP_CRTC2_OFFSET_CNTL 0x0328u
#define RADEON_FLIP_CRTC2_GEN_CNTL 0x03f8u
#define RADEON_FLIP_CRTC2_EN (1u << 25)
#define RADEON_FLIP_SINGLE_CRTC 0x00040000u /* radeon_family.h RADEON_SINGLE_CRTC */
static int flip_layout(void *ctx, struct radeon_mesa_config *c)
{
    (void)ctx;
    if (!valid() || platform.lost) return -EACCES;
    const struct fb_device *fb = &platform.engine->fb;
    uint64_t plane = (uint64_t)c->color_pitch * ((c->height + 15u) & ~15u);
    if (fb->windowed || fb->bpp != c->color_bits || fb->width != c->width || fb->height != c->height ||
        fb->pitch != c->color_pitch || ((c->front | c->back) & 7u) || c->front < fb->size || c->back < fb->size ||
        (uint64_t)c->front + plane > RADEON_MESA_VRAM_LIMIT || (uint64_t)c->back + plane > RADEON_MESA_VRAM_LIMIT)
        return -EINVAL;
    bool crtc2 = !(platform.owner.chip.flags & RADEON_FLIP_SINGLE_CRTC);
    uint32_t cntl = read_register(NULL, RADEON_FLIP_CRTC_OFFSET_CNTL), cntl2 = 0, offset2 = 0;
    if (crtc2) {
        uint32_t gen2 = read_register(NULL, RADEON_FLIP_CRTC2_GEN_CNTL);
        if (gen2 == UINT32_MAX || (gen2 & RADEON_FLIP_CRTC2_EN)) return -EBUSY;
        cntl2 = read_register(NULL, RADEON_FLIP_CRTC2_OFFSET_CNTL);
        offset2 = read_register(NULL, RADEON_FLIP_CRTC2_OFFSET);
    }
    if (cntl == UINT32_MAX || cntl2 == UINT32_MAX || offset2 == UINT32_MAX) return -EIO;
    platform.crtc2 = crtc2;
    platform.crtc2_offset = offset2;
    platform.crtc2_offset_cntl = cntl2;
    c->crtc_offset_cntl = cntl;
    c->crtc2_offset_cntl = cntl2;
    return 0;
}
/* The console's scanout: CRTC_OFFSET_CNTL and CRTC_OFFSET as
 * radeon_engine_prepare qualified them (both 0), CRTC2's as read at OPEN.
 * Register writes on the current mode's mapping, also after the owner's
 * loss (the engine quarantined): showing the console is always safe. */
static int scanout_home(void *ctx)
{
    (void)ctx;
    struct radeon_engine *g = platform.engine;
    if (!g || g->fb.generation != platform.owner.generation || !g->io.write) return -ENODEV;
    g->io.write(g->io.ctx, RADEON_FLIP_CRTC_OFFSET_CNTL, 0);
    g->io.write(g->io.ctx, RADEON_FLIP_CRTC_OFFSET, 0);
    if (platform.crtc2) {
        g->io.write(g->io.ctx, RADEON_FLIP_CRTC2_OFFSET_CNTL, platform.crtc2_offset_cntl);
        g->io.write(g->io.ctx, RADEON_FLIP_CRTC2_OFFSET, platform.crtc2_offset);
    }
    return 0;
}
static int initialize(void *ctx, const struct radeon_mesa_config *c)
{
    (void)ctx;
    if (!platform.linear || platform.cp || platform.lost || !valid()) return -EBUSY;
    /* fx-legacydrm round 5 (L.10): from a flip client's OPEN to its release
     * (after the close's cleanup), CRTC_OFFSET/CNTL are the module's. */
    platform.engine->scanout_lent = c->flip != 0;
    int e = radeon_engine_idle(platform.engine);
    if (e) return e;
    /* Clear the client's heap with CPU stores, then fence it with guards. */
    for (uint32_t j = c->heap_first; j < c->heap_first + c->heap_bytes; j++) {
        platform.linear[j - platform.heap.first] = 0;
        if ((j & 65535u) == 65535u) {
            fbdev_render3d_yield();
            if (!valid() || fbdev_render3d_interrupted()) return -EINTR;
        }
    }
    uint32_t at[4], bytes[4];
    extents(c, at, bytes);
    for (unsigned i = 0; i < 4; i++) for (unsigned j = 0; j < 4096; j++) {
        platform.linear[at[i] - platform.heap.first - 4096 + j] = 0x5a;
        platform.linear[at[i] - platform.heap.first + bytes[i] + j] = 0x5a;
    }
    platform.engine->io.drain(platform.engine->io.ctx);
    const uint8_t *fw = platform.firmware;
    platform.cp = radeon_mesa_cp_create(&io, &platform.owner.chip, fw, sizeof(platform.firmware));
    if (!platform.cp) return -ENOMEM;
    save_2d();
    /* Linux pci_set_master: the CP's ring fetch, scratch writeback and GART
     * table reads are bus-master cycles. */
    e = radeon_mesa_display_master(1);
    platform.master = !e;
    if (!e) e = radeon_mesa_cp_begin(platform.cp);
    if (!e) irq_install();
    if (!e) e = restore_2d();
    if (!e) e = guards(NULL, c);
    klog("[3d] radeon-mesa begin pci=%04x family=%u r200=%u result=%d width=%u height=%u color=%u depth=%u "
         "heap_first=%u heap_bytes=%u texture_bytes=%u master=%u",
         platform.owner.chip.pci_id, platform.owner.chip.family, platform.owner.chip.r200, e, c->width, c->height,
         c->color_bits, c->depth_bits, c->heap_first, c->heap_bytes, c->texture_bytes, platform.master);
    if (e) { if (release(NULL)) lost(); }
    return e;
}
/* mesalock (docs/validation/mesalock.md): the CP ring, the PCI GART pages
 * and the 2D registers saved and restored around every CP use (saved_2d) are
 * also used by the desktop's 2D requests and cursor, by stop/LeaveVT and by
 * the DOS mode provider, all under the fbdev presenter. A Mesa DRM operation
 * runs under the render3d service reservation (the display worker's poll,
 * or since fx-q3cpu round 4 a CONTROL in the calling thread) without it
 * (display_present_drm_control releases lease_lock before dispatching), so
 * the dispatcher client
 * (mesa_owner.c) runs each operation that reaches the engine inside one
 * presenter 3D section (fbdev_render3d_enter: presenter mutex, drawing
 * claim, 2D engine synchronised), as the Savage owner brackets its BCI
 * (savage3d.c enter) and the tdfx platform its FIFO lend. initialize's
 * fbdev_render3d_yield needs that section held. A refused section (mode
 * change, generation, busy presenter) touched nothing. */
/* fx-legacydrm round 5 (L.8.1, the rage128/mesa_platform.c model): a
 * parked claim resumes instead of entering (fbdev_render3d_resume: the
 * presenter back, the claim never left); a claim no longer parked enters
 * afresh. Leaving with the CP retained parks the claim: the presenter is
 * free, 2D requests and batches stay refused, the desktop's CPU presents go
 * through it, since nothing the client queued writes the scanout (its
 * requests write its private planes; PRESENT waits for its own swap). A
 * pending mode change, a lost owner or a quarantined client leave it. All
 * under the render3d service reservation (the display worker's poll too). */
static int section_enter(void *ctx)
{
    (void)ctx;
    int e = -EIO;
    if (platform.parked) {
        e = fbdev_render3d_resume(platform.owner.generation);
        platform.parked = false;
    }
    if (e) e = fbdev_render3d_enter(platform.owner.generation);
    if (e) return e;
    if (!valid()) { fbdev_render3d_leave(); return -EACCES; }
    platform.in_section = true;
    return 0;
}
static void section_leave(void *ctx)
{
    (void)ctx;
    platform.in_section = false;
    bool keep = platform.retained && !platform.lost && platform.owner.ready;
    if (keep && fbdev_change_pending && fbdev_change_pending()) keep = !release_cp() && platform.retained;
    if (keep) {
        shown_wait(); /* fx-legacydrm round 6 (R5-6) */
        keep = !platform.lost;
    }
    if (keep) {
        fbdev_render3d_park_screen(true);
        platform.parked = true;
        fbdev_render3d_park();
        return;
    }
    fbdev_render3d_leave();
}
/* The display worker's maintenance (drm_driver.poll, drm_reap, under the
 * service reservation): a parked claim with no request for
 * RADEON_MESA_HOLD_US, or with a mode change waiting, is released and
 * left. A refused section is retried at the next poll. */
static int poll(void *ctx)
{
    (void)ctx;
    bool change = fbdev_change_pending && fbdev_change_pending();
    if (!platform.parked || (!change && now_us() - platform.queued_us < RADEON_MESA_HOLD_US)) return 0;
    int e = section_enter(NULL);
    if (e) return e == -EBUSY ? 0 : e;
    e = release_cp();
    section_leave(NULL);
    return e;
}
static int chip_identity(uint32_t pci, struct radeon_mesa_chip *chip)
{
    for (unsigned i = 0; i < ARRAY_SIZE(radeon_ids); i++) {
        if (radeon_ids[i].device != pci) continue;
        uint32_t family = (uint32_t)(radeon_ids[i].data & RADEON_FAMILY_MASK);
        uint32_t flags = (uint32_t)(radeon_ids[i].data & RADEON_FLAGS_MASK);
        /* R100/R200 classes with a PCI GART; IGP GARTs and R300+ are other ports. */
        if (family > CHIP_RV280 || (flags & (RADEON_IS_IGPGART | RADEON_IS_IGP))) return -EOPNOTSUPP;
        *chip = (struct radeon_mesa_chip){.pci_id = pci, .family = family, .flags = flags,
                                          .r200 = family >= CHIP_R200};
        return 0;
    }
    return -EOPNOTSUPP;
}
static int load_firmware(struct vfs *vfs, int r200)
{
    if (platform.firmware_class == (r200 ? 2u : 1u)) return 0;
    if (!vfs) return -ENODEV;
    /* fx-folderids: the CP microcode is in the FIRMWARE folder (ID 62). */
    char path[64];
    if (!folder_path(path, sizeof(path), "C:", FOLDER_ID_FIRMWARE, r200 ? "R200_cp.bin" : "R100_cp.bin")) return -ENAMETOOLONG;
    struct vfs_table *table = allocate(NULL, sizeof(*table));
    if (!table) return -ENOMEM;
    int e = vfs_table_init(vfs, table, 2), fd = -1;
    size_t done = 0;
    bool initialized = !e;
    if (!e) {
        fd = vfs_open(table, path,
                      VFS_READ, VFS_DENY_WRITE, 0);
        if (fd < 0) e = fd;
    }
    if (!e) e = vfs_read(table, fd, platform.firmware, sizeof(platform.firmware), &done);
    if (!e && done != sizeof(platform.firmware)) e = -EIO;
    if (fd >= 0) { int closed = vfs_close(table, fd); if (!e) e = closed; }
    if (initialized) vfs_table_destroy(table);
    deallocate(NULL, table);
    if (!e) platform.firmware_class = r200 ? 2u : 1u;
    return e;
}
int radeon_mesa_owner_prepare(uint32_t generation)
{
    struct render3d_extent heap;
    struct radeon_engine *engine = NULL;
    struct vfs *vfs = NULL;
    volatile uint8_t *linear = radeon3d_owner_heap(generation, &heap, &engine, &vfs);
    const struct pci_func *pci = display_driver_owner();
    if (!engine || !heap.bytes || !pci || platform.lost) return -ENODEV;
    if (platform.engine && platform.owner.generation != generation) {
        if (platform.cp) return -EBUSY;
        platform.engine = NULL;
    }
    struct radeon_mesa_chip chip;
    int e = chip_identity(pci->device, &chip);
    if (!e) e = load_firmware(vfs, (int)chip.r200);
    if (e) {
        static uint32_t reported;
        if (reported != generation) {
            reported = generation;
            klog("[3d] radeon-mesa prepare pci=%04x result=%d", pci->device, e);
        }
        return e;
    }
    chip.mc_fb_location = engine->io.read(engine->io.ctx, 0x0148);   /* MC_FB_LOCATION */
    chip.config_aper_size = engine->io.read(engine->io.ctx, 0x0108); /* CONFIG_APER_SIZE */
    if (chip.mc_fb_location == UINT32_MAX || chip.mc_fb_location != engine->memory_location) return -ENODEV;
    platform.engine = engine;
    platform.linear = linear;
    platform.heap = heap;
    platform.owner = (struct radeon_mesa_owner){.transport = {.submit = submit, .idle = wait_idle,
        .gart_write = gart_write, .memory = memory, .gart_write_user = gart_write_user, .queue = queue, .ages = ages},
        .chip = chip, .generation = generation, .ready = 1,
        .initialize = initialize, .guards = guards, .release = release, .enter = section_enter,
        .leave = section_leave, .wait_vblank = wait_vblank, .poll = poll,
        .flip_layout = flip_layout, .scanout_home = scanout_home, .shown = shown_op};
    radeon3d_owner_bind_mesa(&platform.owner);
    return 0;
}
/* fx-legacydrm round 3 (lead decision 6; docs/design/mesa-drm-port.md
 * L.7.3): the display owner's power pass with the DRM client kept open, as
 * Linux and the X.Org DDX keep DRI1 clients across a suspend. Thread
 * context, the presenter held by the display's power transaction (no 3D
 * section can run), no client request in flight. Without a client the
 * module has nothing to keep (0). suspend: the 2D registers mesalock
 * restores are remembered, then radeon_mesa_cp_suspend (the DDX's CP_STOP,
 * the original radeon_suspend). resume: PCI bus mastering on (the PCI
 * command register a power loss cleared; Linux's pci_restore_state runs
 * before the driver's resume), radeon_mesa_cp_resume (radeon_resume and
 * radeon_cp_resume -> radeon_do_resume_cp, as RADEONDRIResume), then the 2D
 * registers back and the 2D engine idle, as after every submission. Any
 * failure is the owner's loss (quarantine, nothing freed). */
int radeon_mesa_owner_power(bool resume)
{
    if (!platform.cp) return 0;
    if (platform.lost || !valid() || platform.suspended == !resume) return platform.lost ? -EIO : -EINVAL;
    /* fx-legacydrm round 5 (L.11): a page-flipping client is not kept
     * across a power cycle (its scanout is the module's; the firmware's
     * restore resets CRTC_OFFSET under it): refused, nothing touched, and
     * the display's stop path decides (it refuses while a client is open). */
    if (!resume && platform.engine->scanout_lent) {
        klog("[3d] radeon-mesa power suspend result=%d reason=page-flip", -EBUSY);
        return -EBUSY;
    }
    int e;
    if (!resume) {
        /* fx-legacydrm round 5: a retained CP is idled and stopped by the
         * suspend (the DDX's CP_STOP); the 2D owner's registers are the ones
         * its first request saved, and the next request starts it again. */
        for (unsigned i = 0; i < ARRAY_SIZE(saved_2d); i++)
            platform.power_saved[i] = platform.retained ? platform.saved[i] : read_register(NULL, saved_2d[i]);
        e = radeon_mesa_cp_suspend(platform.cp);
        if (!e) { platform.suspended = true; platform.retained = false; }
    } else {
        e = radeon_mesa_display_master(1);
        if (!e) platform.master = true;
        if (!e) e = radeon_mesa_cp_resume(platform.cp);
        if (!e) {
            platform.suspended = false;
            for (unsigned i = 0; i < ARRAY_SIZE(saved_2d); i++) platform.saved[i] = platform.power_saved[i];
            e = restore_2d();
        }
    }
    klog("[3d] radeon-mesa power %s result=%d", resume ? "resume" : "suspend", e);
    if (e) lost();
    return e;
}
int radeon_mesa_owner_reserve(void *ctx)
{
    struct radeon3d_device *d=ctx;
    if(platform.lost)return -EIO;
    int e=d && d->reserve ? d->reserve(d->memory.ctx) : 0;
    if(e || !d || !d->reserve || !platform.engine)return e;
    struct render3d_extent heap;struct radeon_engine *engine=NULL;struct vfs *vfs=NULL;
    platform.linear=radeon3d_owner_heap(d->generation,&heap,&engine,&vfs);
    if(!platform.linear || engine!=platform.engine || heap.first!=platform.heap.first || heap.bytes!=platform.heap.bytes) {
        if(d->unreserve)d->unreserve(d->memory.ctx);
        platform.linear=NULL;return -EIO;
    }
    return 0;
}
void radeon_mesa_owner_unreserve(void *ctx)
{
    struct radeon3d_device *d=ctx;
    if(!d || !d->unreserve)return;
    d->unreserve(d->memory.ctx);
    if(platform.engine) {
        struct render3d_extent heap;struct radeon_engine *engine=NULL;struct vfs *vfs=NULL;
        platform.linear=radeon3d_owner_heap(d->generation,&heap,&engine,&vfs);
    }
}
int radeon_mesa_owner_stop(void)
{
    if (platform.cp) return -EBUSY; /* a live DRM client closes first */
    platform.owner.ready = 0;
    platform.engine = NULL;
    platform.linear = NULL;
    radeon3d_owner_bind_mesa(NULL);
    return 0;
}

int radeon_mesa_display_master(int enabled)
{
    const struct pci_func *p = display_driver_owner();
    if (!p || !valid()) return -ENODEV;
    uint32_t f = irq_save();
    outl(0xcf8, 0x80000004u | (uint32_t)p->bus << 16 | (uint32_t)p->dev << 11 | (uint32_t)p->fn << 8);
    uint16_t old = cpu_inw(0xcfc), next = enabled ? (old | 4u) : (old & ~4u);
    int e = old == 0xffffu || !(old & 2u) ? -EIO : 0;
    if (!e) { cpu_outw(0xcfc, next); if (cpu_inw(0xcfc) != next) e = -EIO; }
    irq_restore(f);
    return e;
}
