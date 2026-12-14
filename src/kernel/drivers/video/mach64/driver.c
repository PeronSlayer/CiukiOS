/* ATI Mach64 / Rage Pro / Rage LT Pro / Rage XL / Rage Mobility: CiukiOS
 * display driver on the X.Org xf86-video-mach64 6.9.7 DDX (fx-gap61
 * mach64ddx, round 2 mach64ddx2). SPDX-License-Identifier: GPL-2.0-only
 *
 * Platform glue only: PCI identity, resource leases and mappings, the video
 * BIOS image, the activation marker, quarantine, the 3D owner record, the
 * mode-provider transaction and the hand-over to the 3D transports. Mode,
 * LCD panel, 2D engine, hardware cursor and DPMS are programmed by the
 * upstream driver (ddx.h gives the event mapping, docs/design/
 * mach64-ddx-port.md the port). The PCI table is upstream's
 * Mach64PciChipsets (atimach64probe.c), every id of mach64_device_match.
 *
 * Lead decisions 2026-11-20: at boot the DDX keeps the firmware's mode,
 * panel and scanout (f2-114 rule) and takes over only the draw engine and
 * the cursor (m64_port_attach); it programs a mode only for an application
 * or DOS mode (the provider below), and LeaveVT restores. Any failure before
 * the engine is proved leaves the firmware picture in place and the
 * software renderer on it ("[mach64] fallback=firmware ...").
 *
 * 3D: the complete Mesa 7.11.2 mach64 driver over the drm.git mach64 module
 * (mesa_platform.c) runs on this owner for the 3D Rage Pro and later (the
 * upstream DRI rule); after each submission the DDX restores its 2D context
 * (m64_port_dri_sync). */
#include "../resident_heap.h"
#include "../aperture_trap.h"
#include <ciuki/kernel.h>
#include <ciuki/system_settings.h>
#include <ciuki/cpu.h>
#include <ciuki/display.h>
#include <ciuki/display_driver.h>
#include <ciuki/dos_video_modes.h>
#include <ciuki/fbdev.h>
#include <ciuki/hw_delay.h>
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>
#include <ciuki/registry.h>
#include <ciuki/timing.h>
#include <ciuki/vga_ports.h>
#include "engine.h"
#include "registers.h"
#include "ddx.h"
#include "../pixel_diagnostic.h"
#include "../../../fs/vfs.h"
#include "../../../fs/vfs_table_pages.h"
#include "../render3d.h"
#include "mach64_3d.h"
/* f7-27: the setup-engine backend is linked into the kernel; host 2D
 * fixtures without it see null weak symbols and stay software-only. */
extern const struct render3d_backend *mach64_3d_backend(void) __attribute__((weak));
extern void mach64_3d_boot_diagnostic(struct m64_engine *, const struct fb_device *) __attribute__((weak));
extern void mach64_3d_bind_vfs(struct vfs *) __attribute__((weak));
extern int mach64_3d_owner_stop(struct m64_engine *) __attribute__((weak));
/* fx-gap61 (G5): the hardware GL of this family is the complete Mesa 7.11.2
 * mach64 driver over the drm.git mach64 module (mesa_platform.c,
 * docs/validation/fx-mesamach64.md). The f7-27 setup-engine backend stays
 * the opt-in 3d=probe boot diagnostic only. */
extern const struct render3d_backend *mach64_mesa_backend(void) __attribute__((weak));
extern int mach64_mesa_owner_stop(struct m64_engine *) __attribute__((weak));
/* fx-q3exit round 2: a lost 3D device's quarantined heap lease, retired once
 * this stop proved the engine idle (mach64_3d_owner.c). */
extern void mach64_3d_owner_retire(struct m64_engine *) __attribute__((weak));
static const struct render3d_family render_family = {
    .status=R3D_UNQUALIFIED, .potential_units=2, .potential_texture_size=1024,
    .backend=mach64_mesa_backend
};

/* Mach64PciChipsets / mach64_device_match (atimach64probe.c), in order. */
static const struct display_match matches[]={
    {0x1002,0x4758,3,255},{0x1002,0x4358,3,255},{0x1002,0x4354,3,255},{0x1002,0x4554,3,255},
    {0x1002,0x5654,3,255},{0x1002,0x4754,3,255},{0x1002,0x5655,3,255},{0x1002,0x4755,3,255},
    {0x1002,0x4c47,3,255},{0x1002,0x5656,3,255},{0x1002,0x4756,3,255},{0x1002,0x4757,3,255},
    {0x1002,0x4759,3,255},{0x1002,0x475a,3,255},{0x1002,0x4742,3,255},{0x1002,0x4744,3,255},
    {0x1002,0x4749,3,255},{0x1002,0x4750,3,255},{0x1002,0x4751,3,255},{0x1002,0x4c42,3,255},
    {0x1002,0x4c44,3,255},{0x1002,0x4c49,3,255},{0x1002,0x4c50,3,255},{0x1002,0x4c51,3,255},
    {0x1002,0x474c,3,255},{0x1002,0x474d,3,255},{0x1002,0x474e,3,255},{0x1002,0x474f,3,255},
    {0x1002,0x4752,3,255},{0x1002,0x4753,3,255},{0x1002,0x4c4d,3,255},{0x1002,0x4c4e,3,255},
    {0x1002,0x4c52,3,255},{0x1002,0x4c53,3,255}
};
extern const struct display_driver mach64_driver;

/* ---- leases: what ATIMapApertures and the CPIO register macros touch ---- */
enum { C_REGISTERS, C_IO, C_COLOUR, C_MONO, C_WAKE_A, C_WAKE_B, C_VGA, C_CURSOR, NCLAIMS };
#define VGA_BYTES 0x10000u
static struct m64_engine engine;     /* owner record of the 3D transports */
static struct m64ddx ddx;
static struct m64ddx_arena arena;
static struct xddx_pci pci_id;
static int claims[NCLAIMS]={-1,-1,-1,-1,-1,-1,-1,-1};
static gen_t generations[NCLAIMS];
static void *windows[NCLAIMS];
static volatile uint8_t *mapped[NCLAIMS];
static uint32_t register_phys,io_base,vram,cursor_page_offset,cursor_offset;
static int chip=-1;               /* upstream ATI_CHIP_* of the bound adapter */
static bool acquired,cursor_ok,cursor_in_registers,blocked,marker_owned,wake_ports;
/* fx-e500cursor: the port's cursor image was found outside the mapped page
 * (start cross-check or an upload guard): no hardware cursor this binding. */
static bool cursor_refused;
static unsigned cursor_refusals;
/* fx-e500cursor round 2: the aperture base the port gets when no page of
 * the aperture is mapped for it (aperture_trap.h); never &engine again. */
static struct aperture_trap trap;
/* The firmware scanout the driver found (CRTC_GEN_CNTL, CRTC_OFF_PITCH) and
 * re-reads after every DDX exit: the evidence that the picture was kept. */
static uint32_t firmware_crtc,firmware_pitch;
static bool firmware_known,ddx_ran;
static const char *reason="pending";
static bool recorded,last_active,last_quarantined,last_safe;
static const char *last_reason;
static unsigned logs,log_panning,dropped_ports;
/* fx-m64true: the native desktop (below the provider). desktop_in_force:
 * index of the desktop mode the DDX set; desktop_suspended: an application
 * or DOS mode of this provider replaced it, provider end sets it again. */
static int desktop_in_force=-1;
static bool desktop_suspended;
static bool desktop_native(void) { return desktop_in_force>=0 && !desktop_suspended; }
static int desktop_enter(unsigned index);
static int desktop_suspend(void);
/* 32-bit access to the leased register page (host fixtures route it to the
 * register model). */
#ifndef MACH64_REG_READ
#define MACH64_REG_READ(page,offset) (*(volatile uint32_t *)((page)+(offset)))
#define MACH64_REG_WRITE(page,offset,value) (*(volatile uint32_t *)((page)+(offset))=(value))
#endif
/* CRTC_GEN_CNTL fields (Linux include/video/mach64.h, atiregs.h); the
 * display bits are what the scanout depends on (double scan, interlace, sync
 * disables, composite sync, blank, pixel width, byte order, FIFO low-water
 * mark, extended display, enable), not the lock or interrupt-ack bits ATIUnlock
 * changes. */
#define M64_CRTC_DISPLAY_BITS 0x030f0fffu
#define M64_SCRATCH_REG1 (0x0c00+0x0084)   /* block 0 dword 21h (atiregs.h, mach64.h) */
#define M64_CRTC_EN 0x02000000u
#define M64_CRTC_EXT_DISP_EN 0x01000000u
#define M64_CRTC_PIX_WIDTH 0x00000700u
static uint32_t hw_peek(unsigned reg);

static bool safe_extent(uint32_t base,uint32_t size)
{
    if (base<0x100000 || !size || base>UINT32_MAX-size) return false;
    uint64_t end=(uint64_t)base+size;
    if (base<bootinfo_get()->kernel_end && end>bootinfo_get()->kernel_start) return false;
    for (unsigned i=0;i<bootinfo_get()->e820_count;i++) {
        const struct ciuki_e820 *e=&bootinfo_get()->e820[i];
        if (e->type==CBI_E820_RAM && base<e->base+e->length && end>e->base) return false;
    }
    return true;
}
/* Where the register page is (ATIMach64Probe, atiprobe.c): the auxiliary
 * aperture (PCI BAR2, block 1 at +0, block 0 at +400h) when the chip has
 * one, else the tail of the 8 MiB little-endian linear aperture (block 0 at
 * BAR0 + 7FFC00h). Every PCI Mach64 decodes 16 MiB at BAR0 (both apertures);
 * the 4 MiB aperture of early 88800GX boards is not probed (fails closed). */
static uint32_t register_page(const struct pci_func *p)
{
    return p->bar[2] ? p->bar[2]&~15u : (p->bar[0]&~15u)+0x7ff000u;
}
static bool probe(const struct pci_func *p)
{
    if (!p || p->vendor!=0x1002 || p->class_code!=3 || p->subclass ||
        (p->header_type&0x7f) || !(p->command&2u)) return false;
    bool known=false;
    for (unsigned i=0;i<ARRAY_SIZE(matches);i++) if (matches[i].device==p->device) known=true;
    /* BAR0 linear aperture, BAR1 block I/O (ATIMach64ProbeIO: a board with
     * only sparse I/O is not probed without Option "probe_sparse"), BAR2
     * register aperture if present, as the firmware assigned them. Never
     * size a BAR or enable PCI decode here. */
    uint32_t base=register_page(p);
    return known && !(p->bar[0]&7u) && (p->bar[0]&~15u) && !(p->bar[2]&7u) && (p->bar[1]&1u) && (p->command&1u) &&
        (p->bar[1]&~3u) && (p->bar[1]&~3u)<=0xff00u &&
        !(base&(PAGE_SIZE-1)) && safe_extent(base,PAGE_SIZE);
}
static const struct pci_func *candidate(const struct fb_device *d)
{
    const struct display_driver *const table[]={&mach64_driver};
    const struct pci_func *p=0;
    return display_driver_select(d,table,1,&p)==&mach64_driver ? p : 0;
}
static bool eligible(const struct fb_device *d)
{
    const char *why=0;
    struct xddx_layout l;
    struct xddx_mode m;
    if (display_accel_disabled(&why)) { reason=why; return false; }
    if (engine.quarantined) { reason=engine.reason; return false; }
    if (blocked) return false;
    if (!m64_format(d)) { reason="format_unsupported"; return false; }
    const struct pci_func *p=candidate(d);
    if (!p) { reason="ownership_unproved"; return false; }
    if (!m64ddx_describe(p->device,d,bootinfo_get()->display.vram_bytes,&l,&m)) { reason="mode_unsupported"; return false; }
    return true;
}
static bool lease_idle(int handle,gen_t generation)
{
    (void)handle; (void)generation;
    /* Synchronous CPU access only: no DMA, interrupt or worker to drain once
     * the mappings below are revoked. */
    for (unsigned i=0;i<NCLAIMS;i++) if (mapped[i]) return false;
    return true;
}
static int release(void)
{
    static const uint32_t sizes[NCLAIMS]={PAGE_SIZE,0,0,0,0,0,VGA_BYTES,PAGE_SIZE};
    int e=0;
    for (unsigned i=0;i<NCLAIMS;i++) {
        if (mapped[i] && sizes[i]) vmm_revoke_mmio((void *)mapped[i],sizes[i]);
        mapped[i]=0;
    }
    for (unsigned i=0;i<NCLAIMS;i++) {
        if (claims[i]<0) continue;
        int r=registry_quiesce(claims[i],generations[i],lease_idle);
        if (!r) r=registry_release(claims[i],generations[i]);
        if (r) { (void)registry_quarantine(claims[i],generations[i]); e=-EIO; }
        claims[i]=-1;
    }
    acquired=false; cursor_ok=false; wake_ports=false;
    return e;
}
static int claim(unsigned which,enum res_type type,uint32_t base,uint32_t bytes)
{
    int h=registry_claim(type,base,base+bytes,"mach64",false);
    if (h<0) return h;
    claims[which]=h;
    generations[which]=registry_get((unsigned)h)->generation;
    return registry_activate(h,generations[which]);
}
static int window(unsigned which,uint32_t base,uint32_t bytes)
{
    if (!windows[which]) windows[which]=vmm_reserve_mmio(bytes);
    void *at=windows[which] ? vmm_replace_mmio(windows[which],bytes,base,bytes) : 0;
    if (!at) return -ENOMEM;
    /* The port keeps its mapping addresses across LeaveVT/EnterVT. */
    if (at!=windows[which] && ddx.port) m64ddx_close(&ddx);
    mapped[which]=at;
    return 0;
}
/* Leases for a frame of frame_bytes at the linear aperture's start. */
static int acquire(const struct pci_func *p,uint32_t frame_phys,uint32_t frame_bytes)
{
    if (acquired) return 0;
    register_phys=register_page(p); io_base=p->bar[1]&~3u;
    if (register_phys<(uint64_t)frame_phys+frame_bytes && (uint64_t)register_phys+PAGE_SIZE>frame_phys) return -EINVAL;
    int e=claim(C_REGISTERS,RES_MMIO,register_phys,PAGE_SIZE);
    if (!e) e=window(C_REGISTERS,register_phys,PAGE_SIZE);
    if (!e) e=claim(C_IO,RES_PORT,io_base,256);
    if (!e) e=claim(C_COLOUR,RES_PORT,CIUKI_VGA_COLOR_FIRST,CIUKI_VGA_COLOR_END-CIUKI_VGA_COLOR_FIRST);
    if (!e) e=claim(C_MONO,RES_PORT,CIUKI_VGA_MONO_FIRST,CIUKI_VGA_MONO_END-CIUKI_VGA_MONO_FIRST);
    /* ATIFindVGA's wake sequence (GENENA 46E8h, GENVS 102h): optional. Not
     * owned, the writes are dropped (the VGA is awake in the firmware mode). */
    wake_ports=false;
    if (!e && !claim(C_WAKE_A,RES_PORT,0x46e8,1) && !claim(C_WAKE_B,RES_PORT,0x102,1)) wake_ports=true;
    /* The A0000h window: ATIMapApertures maps it for every VGA-capable
     * Mach64 (pci_device_map_legacy); PreInit fails without it. */
    if (!e) e=claim(C_VGA,RES_MMIO,0xA0000,VGA_BYTES);
    if (!e) e=window(C_VGA,0xA0000,VGA_BYTES);
    if (e) { (void)release(); return e; }
    /* Identity and memory size through the leased page, at the block-0
     * offsets of registers.h (page + C00h): the BAR2 aperture decodes the
     * 2 KiB register file twice (block 0 also at +400h, where the DDX
     * addresses it; confirmed on the E500 by the lead), the linear-tail page
     * has block 0 at +C00h. The chip ID rule is upstream ATIMach64ChipID's. */
    chip=m64_port_chip(p->device,MACH64_REG_READ(mapped[C_REGISTERS],CONFIG_CHIP_ID));
    if (chip<0) { (void)release(); return -ENODEV; }
    uint32_t mem_cntl=MACH64_REG_READ(mapped[C_REGISTERS],MEM_CNTL);
    /* vram: what this driver lets the presenter, the resident rows and the
     * 3D heaps use, MEM_CNTL's size within the firmware's VBE total. */
    vram=m64_port_video_ram_kb(chip,mem_cntl)*1024u;
    if (vram>bootinfo_get()->display.vram_bytes && bootinfo_get()->display.vram_bytes) vram=bootinfo_get()->display.vram_bytes;
    if (frame_bytes>vram || vram<2*PAGE_SIZE) { (void)release(); return -EINVAL; }
    /* fx-e500cursor: the 1 KiB cursor image is where ATIPreInit puts it
     * (CursorOffset, atipreinit.c 1783-1852): from MEM_CNTL's VideoRAM and
     * CONFIG_CNTL's LinearSize, never from the firmware's VBE total. The
     * Armada E500 (Rage Mobility 4c4d, 8 MiB, auxiliary BAR2) reports
     * TotalMemory 127 x 64 KiB (8323072 bytes): a cursor page computed from
     * that clamp was 7EF000h while the DDX stored at 7FFC00h, 10C00h past
     * the mapped page (boot 148, kernel page fault in
     * ATIMach64LoadCursorImage). The page is checked against the port's own
     * CursorOffset after the start (cursor_mismatch). */
    cursor_refused=false;
    cursor_offset=m64_port_cursor_offset(chip,mem_cntl,MACH64_REG_READ(mapped[C_REGISTERS],CONFIG_CNTL),!p->bar[2]);
    cursor_page_offset=cursor_offset&~(PAGE_SIZE-1u);
    uint32_t phys=frame_phys+cursor_page_offset;
    cursor_ok=cursor_in_registers=false;
    if (!cursor_offset || (cursor_offset&(PAGE_SIZE-1u))>PAGE_SIZE-1024u || cursor_offset>0x800000u-1024u) {
        cursor_page_offset=0;   /* no image PreInit could place: SWCursor */
    } else if (cursor_page_offset>=frame_bytes && phys==register_phys) {
        cursor_ok=cursor_in_registers=true;   /* ATIMapApertures: pCursorImage inside pMMIO */
    } else if (cursor_page_offset>=frame_bytes && (uint64_t)frame_phys+cursor_page_offset+PAGE_SIZE<=UINT32_MAX &&
               safe_extent(phys,PAGE_SIZE) && !claim(C_CURSOR,RES_MMIO,phys,PAGE_SIZE) && !window(C_CURSOR,phys,PAGE_SIZE)) {
        cursor_ok=true;
    } else if (claims[C_CURSOR]>=0) { (void)release(); return -EBUSY; }
    acquired=true;
    return 0;
}
/* Read-only: the firmware's accelerator-CRTC scanout is the presenter's
 * frame (pixel width, pitch, offset 0), or the DDX may not keep it. */
static const char *scanout_mismatch(const struct fb_device *f)
{
    uint32_t gen=hw_peek(CRTC_GEN_CNTL),pitch=hw_peek(CRTC_OFF_PITCH);
    /* PIX_WIDTH_* of atiregs.h: 15 bpp 3, 16 bpp 4, 24 bpp 5, 32 bpp 6. */
    unsigned width=f->bpp==32 ? 6u : f->bpp==24 ? 5u : f->green_size==6 ? 4u : 3u;
    firmware_crtc=gen; firmware_pitch=pitch; firmware_known=true;
    if ((gen&(M64_CRTC_EN|M64_CRTC_EXT_DISP_EN))!=(M64_CRTC_EN|M64_CRTC_EXT_DISP_EN)) return "firmware_vga_mode";
    if ((gen&M64_CRTC_PIX_WIDTH)!=width<<8) return "firmware_depth_mismatch";
    if (pitch!=(f->pitch/(f->bpp/8u)/8u)<<22) return "firmware_pitch_mismatch";
    return 0;
}
/* After every DDX exit: is the firmware's scanout still the one found? */
static const char *picture(void)
{
    if (!ddx_ran) return "untouched";
    if (!firmware_known || !mapped[C_REGISTERS]) return "unproved";
    uint32_t gen=hw_peek(CRTC_GEN_CNTL),pitch=hw_peek(CRTC_OFF_PITCH);
    return !((gen^firmware_crtc)&M64_CRTC_DISPLAY_BITS) && pitch==firmware_pitch ? "kept" : "changed";
}
/* ---- platform services of the port ---- */
static int sv_map(void *ctx,enum xddx_map_kind kind,uint64_t physical,uint32_t bytes,void **out)
{
    (void)ctx;
    if (!acquired) return -EIO;
    if (kind==XDDX_MAP_REGISTERS && physical==register_phys && bytes==PAGE_SIZE) { *out=(void *)mapped[C_REGISTERS]; return 0; }
    if (kind==XDDX_MAP_VGA && physical==0xA0000 && bytes==VGA_BYTES) { *out=(void *)mapped[C_VGA]; return 0; }
    if (kind==XDDX_MAP_FRAMEBUFFER && physical==pci_id.bar0 && bytes>=vram && bytes<=0x1000000u) {
        /* The driver dereferences the linear aperture only for the cursor
         * image at CursorOffset; that page alone is mapped. Without it the
         * port runs with Option "SWCursor" (or keeps the image in the
         * register page) and never dereferences this: it gets a reserved,
         * never-mapped window, so a stray store faults in this module. */
        *out=cursor_ok && !cursor_in_registers ? (void *)((uintptr_t)mapped[C_CURSOR]-cursor_page_offset) :
             aperture_trap_base(&trap,bytes);
        return *out ? 0 : -ENOMEM;
    }
    return -EINVAL;
}
/* fx-e500cursor: the port's own cursor image (pATI->pCursorImage, where
 * ATIMach64LoadCursorImage stores 1 KiB) must be the CursorOffset this
 * driver mapped: inside the cursor page, or the register page when
 * ATIMapApertures found the image there. 0: consistent (or no hardware
 * cursor, Option "SWCursor": the port never dereferences the aperture). */
static const char *cursor_mismatch(const struct m64_info *info)
{
    if (!info->hw_cursor) return 0;
    if (!cursor_ok) return "unmapped";
    if (info->cursor_offset!=cursor_offset) return "offset";
    uintptr_t page=(uintptr_t)(cursor_in_registers ? mapped[C_REGISTERS] : mapped[C_CURSOR]);
    uintptr_t image=(uintptr_t)info->cursor_image;
    if (!page || image<page || image-page>PAGE_SIZE-1024u || image-page!=(cursor_offset&(PAGE_SIZE-1u)))
        return "outside_page";
    return 0;
}
/* A refusal is a record, never a store: the hardware cursor stays off. */
static void cursor_refuse(const char *why,const struct m64_info *info)
{
    cursor_refused=true;
    if (cursor_refusals++<4)
        klog("[mach64] cursor refused reason=%s ddx_offset=%x ddx_image=%x mapped_offset=%x page=%x in_registers=%u "
             "video_ram=%uK vram=%u firmware_vram=%u",why,info->cursor_offset,(unsigned)(uintptr_t)info->cursor_image,
             cursor_offset,(unsigned)(uintptr_t)(cursor_in_registers ? mapped[C_REGISTERS] : mapped[C_CURSOR]),
             (unsigned)cursor_in_registers,info->video_ram_kb,vram,bootinfo_get()->display.vram_bytes);
}
static bool cursor_guard(void)
{
    if (cursor_refused) return false;
    struct m64_info info;
    m64_port_info(ddx.port,&info);
    const char *why=cursor_mismatch(&info);
    if (why) cursor_refuse(why,&info);
    return !why;
}
static void sv_unmap(void *ctx,enum xddx_map_kind kind,void *address,uint32_t bytes)
{ (void)ctx; (void)kind; (void)address; (void)bytes; /* leases end in release() */ }
static uint32_t sv_read(void *ctx,uint32_t offset,unsigned width)
{
    (void)ctx;
    volatile uint8_t *p=mapped[C_REGISTERS];
    if (!p || width!=32 || (offset&3u) || offset>PAGE_SIZE-4) return UINT32_MAX;
    return MACH64_REG_READ(p,offset);
}
static void sv_write(void *ctx,uint32_t offset,unsigned width,uint32_t value)
{
    (void)ctx;
    volatile uint8_t *p=mapped[C_REGISTERS];
    if (!p || width!=32 || (offset&3u) || offset>PAGE_SIZE-4) return;
    MACH64_REG_WRITE(p,offset,value);
}
static bool port_owned(uint16_t port,unsigned bytes)
{
    if (!acquired) return false;
    if (port>=io_base && port+bytes<=io_base+256u) return true;
    if (bytes!=1) return false;
    return (port>=CIUKI_VGA_COLOR_FIRST && port<CIUKI_VGA_COLOR_END) ||
        (port>=CIUKI_VGA_MONO_FIRST && port<CIUKI_VGA_MONO_END) || (wake_ports && (port==0x46e8 || port==0x102));
}
static uint8_t sv_in(void *ctx,uint16_t port) { (void)ctx; return port_owned(port,1) ? inb(port) : 0xff; }
static void sv_out(void *ctx,uint16_t port,uint8_t value)
{ (void)ctx; if (port_owned(port,1)) outb(port,value); else dropped_ports++; }
static uint32_t sv_in32(void *ctx,uint16_t port) { (void)ctx; return port_owned(port,4) ? inl(port) : UINT32_MAX; }
static void sv_out32(void *ctx,uint16_t port,uint32_t value)
{ (void)ctx; if (port_owned(port,4)) outl(port,value); else dropped_ports++; }
/* Upstream usleep() intervals (PLL settling, DAC programming) can exceed
 * udelay's 1000 us busy-wait bound: wait the whole interval in steps, with
 * a kernel safe point after each (ciuki/hw_delay.h, f0-42 R1). */
static void sv_delay(void *ctx,unsigned us) { (void)ctx; (void)hw_delay_us(us,HW_DELAY_STEP_US,0); }
static uint64_t sv_now(void *ctx)
{
    (void)ctx;
    if (!cpu_tsc_available() || !ktime_tsc_per_ms()) return ktime_ticks()*1000;
    uint64_t c=ktime_cycles();
    return c/ktime_tsc_per_ms()*1000+c%ktime_tsc_per_ms()*1000/ktime_tsc_per_ms();
}
static void *sv_alloc(void *ctx,size_t bytes) { (void)ctx; return m64ddx_arena_alloc(&arena,bytes); }
static void sv_free(void *ctx,void *p,size_t bytes) { (void)ctx; (void)bytes; m64ddx_arena_free(&arena,p); }
static void sv_log(void *ctx,const char *format,va_list args)
{
    (void)ctx;
    /* The default mode list's panning warnings repeat per mode: four are
     * kept, so that the BIOS, panel and error messages still reach the log. */
    bool panning=false;
    for (const char *f=format;*f && !panning;f++) panning=!strncmp(f,"cannot scroll",13);
    if (panning && ++log_panning>4) return;
    if (++logs>24) return;
    char text[160];
    kvsnprintf(text,sizeof(text),format,args);
    klog("[mach64] ddx %s",text);
}
/* The video BIOS image (xddx.md "Video BIOS image"): the C0000h shadow the
 * primary adapter's BIOS initialised, i.e. the bytes upstream copies from
 * the int10 view at BIOSseg << 4. Read-only; accepted only when it carries
 * the 55h AAh signature and a PCI data structure (PCI Firmware
 * Specification 3.0, 5.1.1: "PCIR" at the pointer in bytes 18h-19h, as
 * Linux drivers/pci/rom.c pci_get_rom_size reads it; vendor at +4, base
 * class at +0Fh) naming vendor 1002h and the display class. Without it upstream falls back to
 * the ReferenceClock option default (14.318 MHz) and the LCD registers. */
#ifndef MACH64_VIDEO_BIOS
#define MACH64_VIDEO_BIOS ((const volatile uint8_t *)P2V(0xC0000u))
#endif
#define VIDEO_BIOS_WINDOW 0x10000u
static const char *rom_reason="none";
static int sv_rom(void *ctx,uint8_t *out,unsigned bytes)
{
    (void)ctx;
    const volatile uint8_t *bios=MACH64_VIDEO_BIOS;
    if (!out || !pci_id.primary) { rom_reason="not_primary"; return -ENODEV; }
    /* Linux atyfb init_from_bios: the ATI BIOS records its own segment in
     * SCRATCH_REG1 bits 0-6 (C0000h + n * 2 KiB); only the C0000h shadow
     * is read here. */
    if (hw_peek(M64_SCRATCH_REG1)&0x7fu) { rom_reason="not_at_c0000"; return -ENODEV; }
    if (bios[0]!=0x55 || bios[1]!=0xaa || !bios[2]) { rom_reason="no_signature"; return -ENODEV; }
    unsigned size=(unsigned)bios[2]*512u,pcir=bios[0x18]|(unsigned)bios[0x19]<<8;
    if (size>VIDEO_BIOS_WINDOW) size=VIDEO_BIOS_WINDOW;
    if (pcir<0x1c || pcir>size-0x18 || bios[pcir]!='P' || bios[pcir+1]!='C' || bios[pcir+2]!='I' || bios[pcir+3]!='R' ||
        (bios[pcir+4]|(unsigned)bios[pcir+5]<<8)!=0x1002 || bios[pcir+0x0f]!=3) { rom_reason="not_ati_display"; return -ENODEV; }
    unsigned n=bytes<VIDEO_BIOS_WINDOW ? bytes : VIDEO_BIOS_WINDOW;
    for (unsigned i=0;i<n;i++) out[i]=bios[i];
    for (unsigned i=n;i<bytes;i++) out[i]=0;
    rom_reason="c0000";
    return 0;
}
static const struct xddx_services services={
    .map=sv_map,.unmap=sv_unmap,.reg_read=sv_read,.reg_write=sv_write,
    .port_in=sv_in,.port_out=sv_out,.port_in32=sv_in32,.port_out32=sv_out32,
    .delay_us=sv_delay,.now_us=sv_now,.alloc=sv_alloc,.free=sv_free,.rom=sv_rom,.log=sv_log
};

/* ---- the 3D owner record's view (BAR2 page offsets of registers.h) ---- */
static uint32_t hw_read(void *ctx,unsigned reg)
{ (void)ctx; return mapped[C_REGISTERS] && reg<PAGE_SIZE ? MACH64_REG_READ(mapped[C_REGISTERS],reg) : UINT32_MAX; }
static uint32_t hw_peek(unsigned reg) { return hw_read(0,reg); }
static void hw_write(void *ctx,unsigned reg,uint32_t value)
{ (void)ctx; if (mapped[C_REGISTERS] && reg<PAGE_SIZE) MACH64_REG_WRITE(mapped[C_REGISTERS],reg,value); }
static void hw_drain(void *ctx) { (void)ctx; framebuffer_write_drain(); }
static struct m64_io io={0,hw_read,hw_write,sv_now,hw_drain};
/* XAA Sync through the DDX while its screen is up; otherwise (a start that
 * failed inside the port) a read-only proof on the status registers
 * ATIMach64PollEngineStatus polls: empty FIFO, GUI_ACTIVE clear. */
static int owner_idle(struct m64_engine *s)
{
    (void)s;
    if (ddx.screen) return m64ddx_sync(&ddx) ? -EIO : 0;
    if (!mapped[C_REGISTERS]) return -EIO;
    return (hw_peek(FIFO_STAT)&0xffffu) || (hw_peek(GUI_STAT)&1u) ? -EIO : 0;
}
static int owner_hide(struct m64_engine *s) { (void)s; return m64ddx_cursor_show(&ddx,false); }
static int owner_dri_sync(struct m64_engine *s) { (void)s; return m64ddx_dri_sync(&ddx); }

/* ---- accel_ops on the DDX ---- */
static int outcome(int e)
{
    if (!e) { engine.commands++; return 0; }
    if (e==-EOPNOTSUPP || e==-EINVAL) return -EOPNOTSUPP; /* nothing was submitted */
    m64_quarantine(&engine,e==-ETIMEDOUT ? "engine_timeout" : "engine_fault");
    return e;
}
static bool admitted(void) { return engine.active && !engine.quarantined; }
static int op_sync(void *ctx)
{
    (void)ctx;
    if (!engine.touched) return engine.cpu_safe ? 0 : -EIO;
    if (engine.quarantined) return engine.cpu_safe ? 0 : -EIO;
    int e=m64ddx_sync(&ddx);
    if (e) return outcome(e);
    engine.cpu_safe=true;
    framebuffer_write_drain();
    return 0;
}
static int op_fill(void *ctx,const struct fb_rect *r,uint32_t c)
{ (void)ctx; if (!admitted()) return -EIO; engine.cpu_safe=false; engine.touched=true; return outcome(m64ddx_fill(&ddx,r,c)); }
static int op_copy(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{ (void)ctx; if (!admitted()) return -EIO; engine.cpu_safe=false; engine.touched=true; return outcome(m64ddx_copy(&ddx,r,x,y)); }
/* fx-e500vid: at 24 bpp the engine runs at 8 bpp with x tripled, and the
 * programmed 8x8 mono pattern is indexed by the engine's x, a byte, not a
 * pixel (the DDX triples only colour-expansion source bits,
 * TRIPLE_BITS_24BPP; xf86-video-mach64 6.9.7 atimach64accel.c registers the
 * same Mono8x8 hooks at XModifier 3 and only triples x and width in
 * ATIMach64SubsequentMono8x8PatternFillRect). Round 2: a pattern whose
 * every row is all ones or all zeros draws the same whichever x selects the
 * bit, so it takes the upstream path unchanged; any other pattern stays
 * with the software renderer (nothing submitted): its 8-pixel period is 24
 * bytes, which an 8-bit pattern row cannot hold. */
static bool rows_uniform(const uint8_t bits[8])
{
    for (unsigned i=0;i<8;i++) if (bits[i]!=0 && bits[i]!=0xff) return false;
    return true;
}
static int op_pattern(void *ctx,const struct fb_rect *r,const uint8_t bits[8],uint32_t fg,uint32_t bg)
{
    (void)ctx; if (!admitted()) return -EIO;
    if (engine.fb.bpp==24 && (!bits || !rows_uniform(bits))) return -EOPNOTSUPP;
    engine.cpu_safe=false; engine.touched=true; return outcome(m64ddx_pattern(&ddx,r,bits,fg,bg));
}
/* fx-e500cursor: every image upload is checked against the mapped page
 * first (cursor_guard); a refused cursor is not offered again. */
static int op_cursor_set(void *ctx,const struct accel_cursor *c)
{ (void)ctx; if (!admitted()) return -EIO; if (!cursor_guard()) return -EOPNOTSUPP; return m64ddx_cursor_set(&ddx,c); }
static int op_cursor_move(void *ctx,int32_t x,int32_t y)
{ (void)ctx; if (!admitted()) return -EIO; if (cursor_refused) return -EOPNOTSUPP; return m64ddx_cursor_move(&ddx,x,y); }
static int op_cursor_show(void *ctx,bool show)
{
    (void)ctx; if (show && !admitted()) return -EIO;
    if (cursor_refused && show) return -EOPNOTSUPP;
    return m64ddx_cursor_show(&ddx,show);
}
static int op_dpms(void *ctx,int mode) { (void)ctx; return admitted() ? m64ddx_dpms(&ddx,mode) : -EOPNOTSUPP; }
static unsigned op_caps(void *ctx) { (void)ctx; return admitted() ? m64ddx_capabilities(&ddx)&(cursor_refused ? ~2u : ~0u) : 0; }
static bool op_cpu_ready(void *ctx) { (void)ctx; return engine.cpu_safe; }
static void op_pause(void *ctx,int (*pause)(void *),void *arg) { (void)ctx; engine.pause=pause; engine.pause_arg=arg; }
/* Both 3D owners close before the 2D stop; either refusing keeps the 2D
 * owner alive. Then LeaveVT gives the engine and cursor state back (the
 * firmware's mode was kept) before any other owner (DOS session, firmware,
 * mode provider) touches the adapter, and the leases end. On a published
 * application mode only the engine and cursor stop; the provider ends it. */
static int resident_flip(void *ctx,uint32_t row,bool wait)
{
    struct m64_engine *s=ctx;if(!s->active || s->quarantined)return -EOPNOTSUPP;
    if(row && (!ddx.resident_end || row<ddx.resident_first ||
        (uint64_t)row+s->fb.height>ddx.resident_end))return -EINVAL;
    if(row)ddx.resident_scanout=true;
    int e=m64ddx_adjust_frame(&ddx,row);if(!e)ddx.scanout_row=row;
    if(!e && wait)e=m64ddx_wait_vblank(&ddx);return e;
}
static int resident_vblank(void *ctx)
{ struct m64_engine *s=ctx;return s->active&&!s->quarantined?m64ddx_wait_vblank(&ddx):-EOPNOTSUPP; }
static void resident_panic_home(void *ctx)
{
    struct m64_engine *s=ctx;if(!s || !s->touched || !s->io.write)return;
    s->io.write(s->io.ctx,CRTC_OFF_PITCH,(s->fb.pitch/(s->fb.bpp/8u)/8u)<<22);ddx.scanout_row=0;
}
static struct resident_heap resident;
static uint32_t resident_rows(void *ctx,uint32_t *first)
{
    struct m64_engine *s=ctx;if(first)*first=0;
    /* fx-e500vid: the DDX keeps no offscreen pixmaps at 24 bpp (XModifier
     * != 1: no OFFSCREEN_PIXMAPS / PIXMAP_CACHE), so no resident rows. */
    if(!s->active || s->quarantined || s->fb.bpp==24)return 0;
    uint32_t begin=0,end=resident_heap_rows(&resident,&begin);
    if(end && m64ddx_resident_rows(&ddx,begin,end))return 0;
    if(first)*first=begin;return end;
}
static uint8_t *resident_cpu(void *ctx,uint32_t *first,uint32_t *end,uint32_t *pitch)
{
    uint32_t begin=0;if(!resident_rows(ctx,&begin))return NULL;
    return resident_heap_cpu(&resident,first,end,pitch);
}
static int resident_write(void *ctx,const struct fb_rect *dst,const struct fb_rect *clip,const void *rows,uint32_t stride)
{
    struct m64_engine *s=ctx;uint32_t first=0;
    if(!resident_rows(s,&first) || !clip || !resident_heap_band(&resident,clip->y,clip->height,0))return -EOPNOTSUPP;
    int e=op_sync(s);if(e)return e;if(!s->cpu_safe)return -EIO;
    return resident_heap_write(&resident,dst,clip,rows,stride,s->fb.bpp/8u);
}
static int resident_release(void *ctx)
{
    struct m64_engine *s=ctx;
    if(!resident_heap_live(&resident)) {
        /* fx-gpuedges E3: a claim that is no longer valid (quarantined) is not live: its
         * rows leave the DDX's record on this branch too, as upstream empties the
         * off-screen manager whatever becomes of the memory (xorg-server 1.7.7
         * exa_offscreen.c ExaOffscreenSwapOut/ExaOffscreenFini on disable): no flip or
         * DDX-side check accepts a row of it again. The claim itself stays retained. */
        if(resident.initialized && resident.claim>=0) {
            (void)m64ddx_resident_rows(&ddx,0,0);
            ddx.resident_first=ddx.resident_end=0;
        }
        return resident_heap_release(&resident,s->cpu_safe);
    }
    int e=op_sync(s);
    /* A prior home write may have timed out before it latched. Prove a
     * fresh home retrace on every release attempt, even with cached row 0. */
    if(!e && ddx.resident_scanout)e=resident_flip(s,0,true);
    if(!e)e=m64ddx_resident_rows(&ddx,0,0);
    if(e)return e;
    ddx.resident_scanout=false;
    return resident_heap_release(&resident,true);
}

static int op_stop(void *ctx)
{
    (void)ctx;
    int e=mach64_mesa_owner_stop ? mach64_mesa_owner_stop(&engine) : 0;
    if (!e && mach64_3d_owner_stop) e=mach64_3d_owner_stop(&engine);
    if (e) return e;
    e=resident_release(&engine);if(e)return e;
    engine.active=false;
    if (engine.touched && !engine.quarantined) {
        e=m64_idle_proof(&engine);
        if (e) { m64_quarantine(&engine,"stop_idle_failed"); return e; }
    }
    bool lease=ddx.lease;
    e=m64ddx_stop(&ddx);
    klog("[mach64] ddx LeaveVT result=%d picture=%s",e,lease ? "application" : picture());
    if (e) { m64_quarantine(&engine,e==-ETIMEDOUT ? "engine_timeout" : "leave_failed"); return e; }
    if (!lease) e=release();
    if (!e) { engine.reason=engine.quarantined ? engine.reason : "stopped"; engine.cpu_safe=true; }
    if (!e && mach64_3d_owner_retire) mach64_3d_owner_retire(&engine);
    return e;
}

/* ---- activation marker (file I/O in the marker worker, outside the presenter) ---- */
#define ATTEMPT_LEAF "accel.cfg" /* in the SETTINGS folder (system_settings_path) */
static struct vfs_table *marker_table; /* lowmem2: NORMAL pages while open (vfs_table_pages.h) */
static int marker_io(struct vfs *vfs,bool clear)
{
    if (!vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    char path[80]; if (!system_settings_path(path,sizeof(path),"C:",ATTEMPT_LEAF)) return -EINVAL;
    int e=vfs_table_open(vfs,&marker_table,2);
    if (e) return e;
    if (!clear) {
        struct fat_entry entry;
        e=vfs_stat(marker_table,path,&entry);
        if (!e && entry.size) { reason="previous_attempt"; e=-EIO; goto done; }
        if (e && e!=-FS_ENOENT) goto done;
    }
    if (vfs->volumes[2]->readonly) { e=-FS_EROFS; goto done; }
    int fd=vfs_open(marker_table,path,VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0);
    if (fd<0) { e=fd; goto done; }
    if (clear) e=vfs_truncate(marker_table,fd,0);
    else {
        char text[64];
        const struct pci_func *p=candidate(fbdev_get());
        ksnprintf(text,sizeof(text),"driver=mach64\npci=1002:%04x\n",p ? p->device : 0);
        size_t bytes=strlen(text),written=0;
        e=vfs_write(marker_table,fd,text,bytes,&written);
        if (!e && written!=bytes) e=-FS_EIO;
    }
    if (!e) e=vfs_commit(marker_table,fd);
    int closed=vfs_close(marker_table,fd);
    if (!e) e=closed;
done:
    vfs_table_close(&marker_table);
    return e;
}
static int attempt_begin(struct vfs *vfs)
{
    if (!eligible(fbdev_get()) || marker_owned) return -EIO;
    int e=marker_io(vfs,false);
    if (e) { blocked=true; if (strncmp(reason,"previous_attempt",sizeof("previous_attempt"))) reason="marker_unavailable"; }
    else marker_owned=true;
    return e;
}
static int attempt_end(struct vfs *vfs)
{
    if (!marker_owned) return -EIO;
    int e=marker_io(vfs,true);
    if (e) { klog("[accel] diagnostic reason=marker_clear_failed admission=unchanged"); }
    else marker_owned=false;
    return e;
}
static int attempt_failed(struct vfs *vfs)
{ (void)vfs; blocked=true; return 0; } /* retain this boot's marker */
static const struct accel_ops *fallback(void)
{
    if (!engine.touched) return 0;
    int (*saved)(void *)=engine.pause; engine.pause=0;
    int e=m64_idle_proof(&engine); engine.pause=saved;
    return e ? &engine.ops : 0;
}
static int cursor_test(const struct accel_ops *,uint64_t,bool (*)(void *),void *);
/* Activation reference: the driver's fill and copy on a saved 8x4 block
 * against the expected pixels, then the cursor register path. */
static int activation(void *ctx)
{
    struct m64_engine *s=ctx;
    uint8_t saved[8*4*4];
    unsigned bytes=s->fb.bpp/8,row=8*bytes;
    int e=op_sync(s);
    if (e) return e;
    for (unsigned y=0;y<4;y++) memcpy(saved+y*row,s->fb.mapped+y*s->fb.pitch,row);
    struct fb_rect left={0,0,4,4};
    uint32_t colour=0x005aa53cu & (s->fb.bpp==16 ? 0xffffu : 0xffffffu);
    e=s->ops.fill_rect(s,&left,colour);
    if (!e) e=s->ops.copy_rect(s,&left,4,0);
    if (!e) e=op_sync(s);
    if (!e) for (unsigned y=0;y<4;y++) for (unsigned x=0;x<8;x++) {
        uint32_t pixel=0;
        memcpy(&pixel,s->fb.mapped+y*s->fb.pitch+x*bytes,bytes);
        if (pixel!=colour) video_pixel_mismatch();
    }
    if (!e && (op_caps(s)&2u)) e=cursor_test(&s->ops,ktime_ticks()+1000,0,0);
    int idle=op_sync(s);
    if (!idle && s->cpu_safe) {
        for (unsigned y=0;y<4;y++) memcpy(s->fb.mapped+y*s->fb.pitch,saved+y*row,row);
        framebuffer_write_drain();
    } else if (!e) e=-EIO;
    if (e) m64_quarantine(s,"activation_failed");
    return e;
}
/* Every refusal before the engine is proved: the firmware's picture stays
 * (or LeaveVT gave it back) and fbdev keeps the software renderer on it. */
static const struct accel_ops *firmware_fallback(const char *why)
{
    const char *seen=picture();
    if (!ddx.lease) (void)release();
    m64ddx_arena_trim(&arena); /* lowmem2: no live port block, no backing */
    reason=why; blocked=true;
    klog("[mach64] fallback=firmware reason=%s picture=%s",why,seen);
    return 0;
}
static const struct accel_ops *start(const struct fb_device *d,struct vfs *vfs)
{
    if (mach64_3d_bind_vfs) mach64_3d_bind_vfs(vfs);
    if (!eligible(d) || !marker_owned || engine.active) return 0;
    const struct pci_func *p=candidate(d);
    firmware_known=ddx_ran=false;
    if ((p->bar[0]&~15u)!=d->phys) return firmware_fallback("framebuffer_not_bar0");
    /* lowmem2: the X server records live in NORMAL pages taken now, before
     * any lease or register access; without them the firmware path stays. */
    if (m64ddx_arena_reserve(&arena)) return firmware_fallback("arena_no_memory");
    pci_id=(struct xddx_pci){.vendor=p->vendor,.device=p->device,.revision=p->revision,.bar0=d->phys,.primary=true};
    pci_id.bar[0]=d->phys; pci_id.bar_bytes[0]=0x1000000u;   /* 16 MiB: little- and big-endian apertures */
    pci_id.bar[1]=p->bar[1]&~3u; pci_id.bar_bytes[1]=256;
    pci_id.bar[2]=p->bar[2]&~15u; pci_id.bar_bytes[2]=p->bar[2] ? PAGE_SIZE : 0;
    int e=acquire(p,d->phys,d->size);
    if (e) return firmware_fallback(e==-ENODEV ? "chip_id_mismatch" : "lease_refused");
    if (!ddx.lease) {
        /* f2-114: the DDX keeps the firmware's scanout, so it must be the
         * frame the presenter draws in. */
        const char *why=scanout_mismatch(d);
        if (why) return firmware_fallback(why);
    }
    m64_attach(&engine,d,&io,cursor_ok && !cursor_in_registers ? (uint8_t *)mapped[C_CURSOR] : 0,cursor_page_offset);
    engine.vram_bytes=vram;
    engine.mem_cntl=hw_read(0,MEM_CNTL);
    /* Below the cursor page and inside the firmware's VBE total. */
    resident_heap_init(&resident,d,cursor_ok && cursor_page_offset<vram ? cursor_page_offset : vram,16384,"mach64-resident");
    engine.render3d_stop=0; /* op_stop closes the 3D owners itself */
    engine.idle=owner_idle; engine.hide=owner_hide; engine.dri_sync=owner_dri_sync;
    engine.ops=(struct accel_ops){.ctx=&engine,.sync=op_sync,.fill_rect=op_fill,.copy_rect=op_copy,.pattern_rect=op_pattern,
        .cursor_set=op_cursor_set,.cursor_move=op_cursor_move,.cursor_show=op_cursor_show,.stop=op_stop,
        .capabilities=op_caps,.cpu_ready=op_cpu_ready,.set_pause=op_pause,.dpms=op_dpms,.offscreen=resident_rows,.offscreen_cpu=resident_cpu,
        .resident_release=resident_release,.write_rect=resident_write,.flip=resident_flip,.wait_vblank=resident_vblank,.panic_home=resident_panic_home};
    ddx.services=&services;
    logs=log_panning=0;
    engine.touched=true; engine.cpu_safe=false;
    ddx_ran=true;
    aperture_trap_clear_refusal(&trap);
    e=m64ddx_start(&ddx,&pci_id,d,vram,cursor_ok);
    struct m64_info info;
    m64_port_info(ddx.port,&info);
    /* fx-e500cursor: the port's own CursorOffset after PreInit decides. A
     * cursor image outside the mapped page is refused before any upload;
     * the port restarts with Option "SWCursor" (no aperture dereference). */
    const char *why_cursor=e ? 0 : cursor_mismatch(&info);
    if (why_cursor) {
        cursor_refuse(why_cursor,&info);
        if (!ddx.lease) {
            e=m64ddx_stop(&ddx);
            cursor_ok=false;
            if (!e) e=m64ddx_start(&ddx,&pci_id,d,vram,false);
            m64_port_info(ddx.port,&info);
        }
    }
    klog("[mach64] ddx start result=%d reason=%s chip=%04x class=%d vram=%uK mode=%ux%ux%u pitch=%u kept=%u panel=%d %ux%u "
         "clock=%ukHz bios=%u/%s refclk=%ukHz cursor=%u@%x mmio=%x cpio=%x wake=%u arena_peak=%u "
         "cursor_page=%x hw_cursor=%u cursor_refused=%u firmware_vram=%u trap_refused=%u method=%s",
         e,e ? aperture_trap_reason(&trap,ddx.reason ? ddx.reason : "none") : ddx.reason ? ddx.reason : "none",p->device,chip,info.video_ram_kb,d->width,d->height,d->bpp,d->pitch,
         (unsigned)info.scanout_kept,info.panel_id,info.panel_width,info.panel_height,info.panel_clock_khz,info.bios_bytes,
         rom_reason,info.ref_clock_khz,(unsigned)cursor_ok,info.cursor_offset,register_phys,info.cpio_base,
         (unsigned)wake_ports,arena.peak,cursor_ok ? cursor_page_offset : 0u,(unsigned)info.hw_cursor,
         (unsigned)cursor_refused,bootinfo_get()->display.vram_bytes,aperture_trap_refused(&trap),
         /* fx-m64true: who set the mode the engine starts on */
         !ddx.lease ? "firmware" : desktop_native() ? "native" : "application");
    if (e) {
        /* The port left the adapter in the firmware's mode: kept, never
         * reprogrammed, and a failed ScreenInit was undone by LeaveVT. Only
         * an engine that stopped answering leaves an unproved engine: the
         * picture is still the firmware's, the engine is quarantined. */
        if (e==-ETIMEDOUT) {
            m64_quarantine(&engine,"engine_timeout");
            blocked=true; reason="engine_timeout";
            klog("[mach64] fallback=firmware reason=engine_timeout picture=%s",picture());
            return 0;
        }
        /* fx-followups7 (e500cursor L2): a refused trap reservation is named. */
        const char *why=aperture_trap_reason(&trap,ddx.reason ? ddx.reason : "mode_refused");
        if (!ddx.lease) m64ddx_close(&ddx);
        engine.touched=false; engine.cpu_safe=true;
        return firmware_fallback(why);
    }
    engine.active=true; engine.cpu_safe=true; engine.reason="active";
    int probed=m64ddx_capabilities(&ddx)&1u ? fbdev_accel_probe(d,activation,&engine) : -EOPNOTSUPP;
    if (probed) {
        const char *why=probed==-EOPNOTSUPP ? "no_primitive" : probed==-EBUSY ? "presenter_busy" : "activation_failed";
        if (!engine.quarantined && !op_stop(&engine)) return firmware_fallback(why);
        blocked=true; reason=engine.reason;
        klog("[mach64] fallback=firmware reason=%s picture=%s",reason,picture());
        return 0;
    }
    reason="active";
    return &engine.ops;
}
static void quarantine(const char *why) { blocked=true; reason=why; m64_quarantine(&engine,why); }
static bool summary(bool *ready,bool *used,const char **why)
{
    *ready=engine.active && !engine.quarantined; *used=false;
    *why=engine.quarantined ? engine.reason : reason;
    return true;
}
static void snapshot(struct ciuki_accel_info *out)
{
    memset(out,0,sizeof(*out));
    out->driver=CIUKI_ACCEL_DRIVER_LEGACY_NATIVE;
    out->capabilities=op_caps(&engine);
    out->quarantined=engine.quarantined;
    out->generation=engine.fb.generation;
    out->operations=engine.commands;
}
extern void mach64_3d_desktop_presented(uint32_t) __attribute__((weak));
static void record(void)
{
    /* Worker context outside presenter: the opt-in (3d=probe) boot
     * qualification of f7-27 runs here until f7-13's background job. */
    if (mach64_3d_boot_diagnostic && engine.active && !engine.quarantined && m64_port_chip_dri(chip))
        mach64_3d_boot_diagnostic(&engine,fbdev_get());
    const char *why=engine.quarantined ? engine.reason : reason;
    if (recorded && last_active==engine.active && last_quarantined==engine.quarantined &&
        last_safe==engine.cpu_safe && last_reason==why) return;
    recorded=true; last_active=engine.active; last_quarantined=engine.quarantined;
    last_safe=engine.cpu_safe; last_reason=why;
    struct m64_info info;
    m64_port_info(ddx.port,&info);
    klog("[accel] mach64 ready=%u quarantine=%u cpu_ready=%u commands=%llu engine_timeouts=%u dri_syncs=%llu "
         "dropped_ports=%u kept=%u kept_loads=%u reason=%s",
        engine.active,engine.quarantined,engine.cpu_safe,engine.commands,info.engine_timeouts,info.dri_syncs,
        dropped_ports,(unsigned)info.scanout_kept,info.kept_loads,why);
}
static int cursor_test(const struct accel_ops *ops,uint64_t deadline,bool (*cancel)(void *),void *ctx)
{
    struct accel_cursor transparent={0};
    int e=0;
    for (unsigned step=0;step<4 && !e;step++) {
        if (ktime_ticks()>=deadline || (cancel && cancel(ctx))) { e=ktime_ticks()>=deadline ? -ETIMEDOUT : -EINTR; break; }
        if (!step) e=ops->cursor_show(ops->ctx,false);
        else if (step==1) e=ops->cursor_set(ops->ctx,&transparent);
        else if (step==2) e=ops->cursor_move(ops->ctx,-1,-1);
        else e=ops->cursor_show(ops->ctx,true);
    }
    int hidden=ops->cursor_show(ops->ctx,false);
    return e ? e : hidden;
}
/* ---- application and DOS modes: the display service's mode-provider transaction ----
 * Lead decision 2026-11-20: a mode is programmed by the DDX only on an
 * explicit mode change. The shell screen's engine is stopped (LeaveVT, the
 * firmware's mode was kept) before begin; begin enters the application's
 * layout (ScreenInit saves the firmware state, ModeInit programs the mode,
 * on a panel stretched to its native size); end runs LeaveVT, which restores
 * every saved register; the service restores and repaints the shell screen
 * after end. The legacy VBE tuples whose pitch the DDX accepts (640x480 at
 * 8 and 16 bpp, 800x600 at 16 bpp; 800-byte 800x600x8 is not a 64-byte
 * pitch on the 264VT-B and later) are native; everything else, and any
 * refusal before the scanout changed, keeps the firmware VBE path. */
#define NATIVE_STRIKES 3u
static unsigned strikes;
static const struct pci_func *mode_pci;
static void *linear_window;
static volatile uint8_t *linear;
static uint32_t linear_phys;
static uint16_t linear_mode;
static int frame_handle;
static gen_t frame_generation;
static bool published,restore_failed;

static const struct pci_func *single_adapter(void)
{
    const struct pci_func *found=0;
    unsigned displays=0;
    for (unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if (p && p->class_code==3) { displays++; found=p; }
    }
    return displays==1 && probe(found) ? found : 0;
}
static bool mode_adapter(const struct pci_func *p) { return probe(p); }
static bool supported(const struct fb_device *f,uint16_t mode)
{
    const struct dos_video_mode *m=dos_video_mode(mode);
    const struct pci_func *p=single_adapter();
    struct xddx_layout l;
    struct xddx_mode want;
    uint32_t vram_bytes=bootinfo_get()->display.vram_bytes;
    /* The 88800GX/CX load a 6-bit DAC (rgbBits 6); the provider declares 8,
     * so they keep the firmware VBE path. */
    return strikes<NATIVE_STRIKES && !engine.quarantined && dos_video_native_legacy(mode) && m && p &&
        f && f->present && (p->bar[0]&~15u)==f->phys && f->size>=DOS_VBE_LEGACY_BYTES && vram_bytes &&
        m64_port_chip_dac_bits(m64_port_chip(p->device,p->device))==8 &&
        m64ddx_app_mode(p->device,m->width,m->height,m->bpp,m->pitch,vram_bytes,&l,&want);
}
static int prepare(const struct fb_device *f,uint16_t mode)
{
    if (!supported(f,mode)) return -EOPNOTSUPP;
    if ((ddx.lease && !desktop_native()) || linear) return -EBUSY;
    mode_pci=single_adapter();
    linear_phys=f->phys;
    frame_handle=f->handle; frame_generation=f->generation;
    if (!linear_window) linear_window=vmm_reserve_mmio(DOS_VBE_LEGACY_BYTES);
    return linear_window ? 0 : -ENOMEM;
}
static bool frame_leased(void)
{
    /* fbdev_change_begin stopped the engine, revoked the screen aliases and
     * proved this lease idle; it is borrowed for the transaction only. */
    const struct resource *r=registry_get(frame_handle);
    return r && r->generation==frame_generation && r->state==RS_QUIESCING && r->type==RES_MMIO &&
        r->start==linear_phys && r->end-linear_phys>=DOS_VBE_LEGACY_BYTES;
}
static int enter(uint16_t mode)
{
    const struct dos_video_mode *m=dos_video_mode(mode);
    if (!m || !mode_pci) return -EOPNOTSUPP;
    pci_id=(struct xddx_pci){.vendor=mode_pci->vendor,.device=mode_pci->device,.revision=mode_pci->revision,
        .bar0=mode_pci->bar[0]&~15u,.primary=true};
    pci_id.bar[0]=pci_id.bar0; pci_id.bar_bytes[0]=0x1000000u;
    pci_id.bar[1]=mode_pci->bar[1]&~3u; pci_id.bar_bytes[1]=256;
    pci_id.bar[2]=mode_pci->bar[2]&~15u; pci_id.bar_bytes[2]=mode_pci->bar[2] ? PAGE_SIZE : 0;
    ddx.services=&services;
    if (m64ddx_arena_reserve(&arena)) {
        klog("[display] native_mach64 phase=enter mode=%x result=%d reason=arena_no_memory",mode,-ENOMEM);
        return -ENOMEM;
    }
    int e=acquire(mode_pci,linear_phys,DOS_VBE_LEGACY_BYTES);
    if (e) {
        m64ddx_arena_trim(&arena);
        return e==-EINVAL || e==-ENODEV ? -EOPNOTSUPP : e; /* an overlapping owner: the firmware path decides */
    }
    logs=log_panning=0;
    aperture_trap_clear_refusal(&trap);
    e=m64ddx_lease_begin(&ddx,&pci_id,m->width,m->height,m->bpp,m->pitch,vram,cursor_ok);
    if (e) m64ddx_arena_trim(&arena);
    struct m64_info info;
    m64_port_info(ddx.port,&info);
    /* fx-e500cursor: as at start; the application's mode stays, without a
     * hardware cursor. */
    const char *why_cursor=e ? 0 : cursor_mismatch(&info);
    if (why_cursor) cursor_refuse(why_cursor,&info);
    klog("[display] native_mach64 phase=enter mode=%x %ux%ux%u result=%d panel=%d stretch=%u clock=%ukHz trap_refused=%u",
         mode,m->width,m->height,m->bpp,e,info.panel_id,
         (unsigned)(info.panel_id>=0 && (m->width<info.panel_width || m->height<info.panel_height)),info.clock_khz,
         aperture_trap_refused(&trap));   /* fx-followups7 (e500cursor L2) */
    return e;
}
static int provider_begin(uint16_t mode)
{
    linear_mode=0; published=false; restore_failed=false;
    if (strikes>=NATIVE_STRIKES) return -EOPNOTSUPP;
    if (!mode_pci || !linear_window || (ddx.lease && !desktop_native()) || ddx.screen) return -EBUSY;
    int e=display_fullscreen_checkpoint("native-claim",0);
    if (e) return e;
    if (!frame_leased()) return -EIO;
    /* fx-m64true: the application's ScreenInit must save the firmware's
     * state (its LeaveVT restores it), so the native desktop leaves first;
     * provider end sets it again. */
    if (desktop_native()) {
        e=desktop_suspend();
        if (e) return e;
        m64ddx_close(&ddx); /* a new server for the application's layout (arena room) */
    }
    e=enter(mode);
    if (e) {
        if (e!=-EOPNOTSUPP) strikes++;
        return e; /* display_fullscreen_end owns the rollback (provider end) */
    }
    linear=vmm_replace_framebuffer(linear_window,DOS_VBE_LEGACY_BYTES,linear_phys,DOS_VBE_LEGACY_BYTES);
    if (!linear) return -ENOMEM;
    linear_mode=mode;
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
    if (!ddx.lease || published) return -EIO;
    if (!dos_video_native_legacy(mode)) return -EOPNOTSUPP;
    if (!frame_leased()) return -EIO;
    linear_mode=0;
    int e=enter(mode); /* SwitchMode inside one layout, else CloseScreen + ScreenInit */
    if (e) { if (e!=-EOPNOTSUPP) strikes++; return e; }
    if (!linear) linear=vmm_replace_framebuffer(linear_window,DOS_VBE_LEGACY_BYTES,linear_phys,DOS_VBE_LEGACY_BYTES);
    if (!linear) return -ENOMEM;
    linear_mode=mode;
    return 0;
}
static int provider_end(void)
{
    linear_mode=0;
    if (linear) vmm_revoke_mmio((void *)linear,DOS_VBE_LEGACY_BYTES);
    linear=0;
    bool desktop=desktop_in_force>=0 && desktop_suspended;
    if (!ddx.lease && !acquired && !desktop) return 0; /* begin never reached the mode_pci */
    int e=0;
    const char *seen="untouched";
    if (ddx.lease) {
        /* After a published mode the engine's stop released the leases. */
        e=acquire(mode_pci,linear_phys,DOS_VBE_LEGACY_BYTES);
        if (!e) e=m64ddx_lease_end(&ddx); /* LeaveVT: the saved firmware mode, panel and DAC */
        if (!e && firmware_known) seen=picture()[0]=='k' ? "restored" : "changed";
        else if (!e) seen="restored";
    }
    /* fx-m64true: the desktop this lease replaced was the driver's own. */
    if (!e && desktop) {
        e=desktop_enter((unsigned)desktop_in_force);
        seen=e ? "native_failed" : "native";
    }
    klog("[display] native_mach64 phase=restore result=%d picture=%s",e,seen);
    restore_failed=e!=0;
    int released=release();
    return e ? e : released;
}
static void provider_complete(bool recovered)
{
    if (restore_failed && !recovered) strikes++;
    if (!recovered) return;
    restore_failed=false; published=false;
}
static int provider_write(uint32_t offset,const void *data,uint32_t bytes)
{
    if (!linear || offset>DOS_VBE_LEGACY_BYTES || bytes>DOS_VBE_LEGACY_BYTES-offset) return -EIO;
    const uint8_t *src=data;
    for (unsigned i=0;i<bytes;i++) linear[offset+i]=src[i];
    return 0;
}
static int provider_lfb(struct display_lfb *out)
{
    const struct dos_video_mode *m=dos_video_mode(linear_mode);
    if (!out || !m || !linear || !frame_leased() || (linear_phys&(PAGE_SIZE-1))) return -EOPNOTSUPP;
    uint32_t cache=0;
    if (!vmm_cache_alias_ok(linear_phys,DOS_VBE_LEGACY_BYTES,cache)) {
        cache=PTE_PCD|PTE_PWT;
        if (!vmm_cache_alias_ok(linear_phys,DOS_VBE_LEGACY_BYTES,cache)) return -EOPNOTSUPP;
    }
    *out=(struct display_lfb){.physical=linear_phys,.bytes=DOS_VBE_LEGACY_BYTES,.pitch=m->pitch,
        .width=m->width,.height=m->height,.bpp=m->bpp,.cache_flags=cache,.mapped=linear};
    return 0;
}
static int provider_publish(struct fb_device *out)
{
    const struct dos_video_mode *m=dos_video_mode(linear_mode);
    struct display_lfb lfb;
    if (!out || !m || m->bpp!=16 || provider_lfb(&lfb)) return -EOPNOTSUPP;
    *out=(struct fb_device){.phys=lfb.physical,.size=m->pitch*m->height,.pitch=m->pitch,
        .width=m->width,.height=m->height,.bpp=m->bpp,.red_size=5,.red_pos=11,
        .green_size=6,.green_pos=5,.blue_size=5,.mode_id=m->number};
    vmm_revoke_mmio((void *)linear,DOS_VBE_LEGACY_BYTES);
    linear=0;
    published=true;
    /* fbdev claims the layout next; the engine's start takes the leases again. */
    return release();
}
/* ---- fx-m64true: the native desktop ----
 * Lead decision 2026-12-07 (owner request 16:17): the Mach64 desktop runs at
 * 32 bpp (depth 24) where the DDX's own mode set qualifies, else 16 bpp;
 * packed 24 bpp only when the user chooses it. The Armada E500's VBE BIOS
 * lists no 32 bpp mode (Rage Mobility 4c4d, modes 100h-118h); Windows 98's
 * ATI driver offers True Color there by programming the chip itself. So
 * does this one: a desktop layout the BIOS lacks is a lease of the DDX
 * (m64ddx_lease_begin: ATIPreInit, ATIScreenInit with ATIModeSet of
 * ATIModeCalculate/ATIMach64Calculate, panel expansion included), entered
 * inside the display service's change and kept while the engine stops and
 * starts on it. Its LeaveVT restores the firmware mode its ScreenInit saved
 * (OldHW): that is how every video BIOS call finds the BIOS's own mode
 * (desktop_leave; display.c calls it before INT 10h), and how an
 * application or DOS lease of this provider starts from it.
 * Driver rule 1: a mode is offered once the DDX validates it; it stays only
 * if it scans out as asked (register read-back after the set), draws (the
 * engine's activation on the next start) and restores (the firmware's
 * CRTC after LeaveVT); a failed check strikes it for the boot and the
 * display service takes its firmware 16 bpp fallback. */
#define M64_DESKTOP_FIRST 0x7c00u     /* outside VBE (<= 7FFFh OEM, 140h-1FFh detected) and KMS (8000h+) */
#define M64_DESKTOP_MAX 12u
#define M64_DESKTOP_RESERVE 0x10000u  /* cursor page and the resident minimum above the frame */
static struct m64_desktop {
    uint16_t width,height,bpp,pitch,fallback;
    bool failed;
} desktops[M64_DESKTOP_MAX];
static unsigned desktop_count;
static bool desktops_built;
static uint32_t desktop_crtc,desktop_off_pitch;   /* the firmware scanout the set replaced */
static bool desktop_reference;
/* fx-m64true round 3 (review F1): the panel side of the functional check.
 * On the LT/LT Pro/XL/Mobility, ATIModeSet also rewrites the panel
 * interface (atimode.c 870-894 and 985-1042: LCD_CONFIG_PANEL,
 * LCD_GEN_CNTL with LCD_ON/CRT_ON, the stretch registers, LCD_INDEX
 * without LCD_DISPLAY_DIS), with values ATIModePreInit/ATIModeCalculate
 * derive from the firmware's (atimode.c 286-334, 540-664: the panel size
 * fields, the outputs lit, the panel configuration are kept; stretching is
 * on exactly when the mode is smaller than the panel). A CRTC that reads
 * back right says nothing about a panel left dark or mistimed, so the
 * check also compares those registers with the firmware's values read
 * before the set. Register file: atiregs.h LCD_INDEX 29h, LCD_DATA 2Ah
 * (LT Pro and later, index in bits 0-5, ATIMach64GetLCDReg of
 * atimach64io.h), the 264LT's HORZ_STRETCHING 32h, VERT_STRETCHING 33h,
 * LCD_GEN_CTRL 35h; block 0 at page + C00h as registers.h. */
#define M64_LCD_INDEX (0x0c00+0x29u*4u)
#define M64_LCD_DATA (0x0c00+0x2au*4u)
#define M64_LT_HORZ_STRETCHING (0x0c00+0x32u*4u)
#define M64_LT_VERT_STRETCHING (0x0c00+0x33u*4u)
#define M64_LT_LCD_GEN_CTRL (0x0c00+0x35u*4u)
#define M64_LCD_REG_INDEX 0x3fu
#define M64_LCD_DISPLAY_DIS 0x100u
#define M64_LCD_CRT_ON 0x1u
#define M64_LCD_LCD_ON 0x2u
#define M64_LCD_STRETCH_EN 0x80000000u   /* HORZ_STRETCH_EN, VERT_STRETCH_EN */
#define M64_LCD_HORZ_PANEL_SIZE 0x0ff00000u
#define M64_LCD_VERT_PANEL_SIZE 0x003ff800u
#define M64_LCD_DONT_SHADOW_HEND 0x4000u
/* LCD register indices (atiregs.h 2295-2301). */
enum { M64_LCD_CONFIG_PANEL=0, M64_LCD_GEN_CNTL=1, M64_LCD_HORZ_STRETCHING=4, M64_LCD_VERT_STRETCHING=5,
       M64_LCD_EXT_VERT_STRETCH=6 };
struct m64_panel_regs { uint32_t index,config,gen,horz,vert,ext_vert; };
static struct m64_panel_regs desktop_panel;   /* the firmware's, read before the set */
static int desktop_panel_io;                  /* m64_port_chip_panel_io of the chip; 0: none read */
static uint32_t desktop_panel_gen;            /* LCD_GEN_CNTL after the set (the record) */
/* The firmware's linear mode with this geometry (16 bpp means 5:6:5). */
static uint16_t firmware_mode(unsigned width,unsigned height,unsigned bpp)
{
    const struct ciuki_boot_display *b=&bootinfo_get()->display;
    for (unsigned i=0;i<b->mode_count && i<CBI_DISPLAY_MAX;i++) {
        const struct ciuki_boot_display_mode *m=&b->modes[i];
        if (m->linear && m->width==width && m->height==height && m->bpp==bpp && (bpp!=16 || m->green_size!=5))
            return m->id;
    }
    return 0;
}
static void desktops_build(void)
{
    if (desktops_built) return;
    desktops_built=true; desktop_count=0;
    const struct pci_func *p=single_adapter();
    const struct ciuki_boot_display *b=&bootinfo_get()->display;
    uint32_t vram_bytes=b->vram_bytes;
    /* The 88800GX/CX: depth 8 only (ATIPreInit NoDepth24Support, 6-bit DAC). */
    if (!p || !vram_bytes || m64_port_chip_dac_bits(m64_port_chip(p->device,p->device))!=8) return;
    for (unsigned i=0;i<b->mode_count && i<CBI_DISPLAY_MAX;i++) {
        const struct ciuki_boot_display_mode *s=&b->modes[i];
        /* Desktop sizes only (Windows 98 Display Properties starts at 640x480). */
        bool seen=!s->linear || s->bpp<8 || s->width<640 || s->height<480;
        for (unsigned j=0;j<i && !seen;j++)
            seen=b->modes[j].linear && b->modes[j].width==s->width && b->modes[j].height==s->height;
        if (seen) continue;
        /* Sizes the firmware lists (the panel or monitor shows them), at the
         * depths it lacks; the VBE path stays for the modes it has. */
        for (unsigned bpp=32;bpp>=16;bpp-=16) {
            struct xddx_layout l;
            struct xddx_mode m;
            unsigned pitch=(s->width*(bpp/8u)+63u)&~63u;   /* pitchInc 64 bytes (264VT-B and later) */
            if (firmware_mode(s->width,s->height,bpp) || (uint64_t)pitch*s->height+M64_DESKTOP_RESERVE>vram_bytes ||
                !m64ddx_desktop_mode(p->device,s->width,s->height,bpp,pitch,vram_bytes,&l,&m)) continue;
            if (desktop_count==M64_DESKTOP_MAX) return;
            uint16_t fallback=firmware_mode(s->width,s->height,16);
            desktops[desktop_count++]=(struct m64_desktop){(uint16_t)s->width,(uint16_t)s->height,(uint16_t)bpp,
                (uint16_t)pitch,fallback ? fallback : s->id,false};
        }
    }
}
static int desktop_index(uint16_t id)
{
    desktops_build();
    unsigned i=(unsigned)id-M64_DESKTOP_FIRST;
    return id>=M64_DESKTOP_FIRST && i<desktop_count ? (int)i : -1;
}
/* The default depth (Windows 98 Setup's choice) at the loader's size:
 * 32 bpp, set natively while it qualifies, else 16 bpp. */
static uint16_t desktop_preferred(void)
{
    const struct ciuki_boot_info *bi=bootinfo_get();
    for (unsigned bpp=32;bpp>=16;bpp-=16) {
        uint16_t id=firmware_mode(bi->fb_width,bi->fb_height,bpp);
        if (id) return id;
        for (unsigned i=0;i<desktop_count;i++)
            if (!desktops[i].failed && desktops[i].width==bi->fb_width && desktops[i].height==bi->fb_height &&
                desktops[i].bpp==bpp) return (uint16_t)(M64_DESKTOP_FIRST+i);
    }
    return 0;
}
static unsigned provider_desktop_modes(struct display_native_desktop *out,unsigned cap,uint16_t *preferred)
{
    desktops_build();
    unsigned n=0;
    *preferred=0;
    /* A quarantined owner programs no new mode (contain real faults). */
    if (engine.quarantined && !desktop_native()) return 0;
    for (unsigned i=0;i<desktop_count && n<cap;i++) {
        const struct m64_desktop *d=&desktops[i];
        if (d->failed) continue;
        out[n++]=(struct display_native_desktop){(uint16_t)(M64_DESKTOP_FIRST+i),d->width,d->height,d->bpp,d->pitch,d->fallback};
    }
    *preferred=desktop_preferred();
    return n;
}
/* Scans out as asked: the CRTC the DDX programmed, read back (PIX_WIDTH of
 * atiregs.h: 16 bpp 4, 32 bpp 6; CRTC_OFF_PITCH pitch in 8-pixel units,
 * offset 0) and the port's own screen. */
static const char *desktop_check(const struct m64_desktop *d,const struct m64_info *info)
{
    if (info->state!=XDDX_ACTIVE || info->width!=d->width || info->height!=d->height || info->bpp!=d->bpp ||
        info->pitch_bytes!=d->pitch) return "geometry";
    uint32_t gen=hw_peek(CRTC_GEN_CNTL),pitch=hw_peek(CRTC_OFF_PITCH);
    if ((gen&(M64_CRTC_EN|M64_CRTC_EXT_DISP_EN))!=(M64_CRTC_EN|M64_CRTC_EXT_DISP_EN)) return "crtc_disabled";
    if ((gen&M64_CRTC_PIX_WIDTH)!=(d->bpp==32 ? 6u : 4u)<<8) return "pixel_width";
    if (pitch!=(uint32_t)(d->pitch/(d->bpp/8u)/8u)<<22) return "pitch";
    return 0;
}
static uint32_t panel_reg(uint32_t index,unsigned which)
{
    hw_write(0,M64_LCD_INDEX,(index&~M64_LCD_REG_INDEX)|which);
    return hw_peek(M64_LCD_DATA);
}
/* The panel registers as ATIModeSave reads them; LCD_INDEX is given back. */
static void panel_read(int io,struct m64_panel_regs *r)
{
    *r=(struct m64_panel_regs){0};
    if (io==1) {
        r->gen=hw_peek(M64_LT_LCD_GEN_CTRL);
        r->horz=hw_peek(M64_LT_HORZ_STRETCHING); r->vert=hw_peek(M64_LT_VERT_STRETCHING);
    } else if (io==2) {
        uint32_t index=hw_peek(M64_LCD_INDEX);
        r->index=index;
        r->config=panel_reg(index,M64_LCD_CONFIG_PANEL); r->gen=panel_reg(index,M64_LCD_GEN_CNTL);
        r->horz=panel_reg(index,M64_LCD_HORZ_STRETCHING); r->vert=panel_reg(index,M64_LCD_VERT_STRETCHING);
        r->ext_vert=panel_reg(index,M64_LCD_EXT_VERT_STRETCH);
        hw_write(0,M64_LCD_INDEX,index);
    }
}
/* After the set: every output the firmware lit is still lit, the panel is
 * not display-disabled, its configuration and size are the firmware's, and
 * stretching is on exactly when the mode is smaller than the panel (and the
 * driver drives it, OptionPanelDisplay). 0 when the panel is as asked. */
static const char *panel_check(const struct m64_desktop *d,const struct m64_info *info)
{
    if (info->panel_id<0 || !desktop_panel_io) return 0;
    struct m64_panel_regs now;
    panel_read(desktop_panel_io,&now);
    desktop_panel_gen=now.gen;
    const struct m64_panel_regs *was=&desktop_panel;
    uint32_t lit=was->gen&(M64_LCD_LCD_ON|M64_LCD_CRT_ON);
    if ((now.gen&lit)!=lit) return "panel_off";
    if (desktop_panel_io==2) {
        if (!(was->index&M64_LCD_DISPLAY_DIS) && (now.index&M64_LCD_DISPLAY_DIS)) return "panel_disabled";
        if ((now.config^was->config)&~M64_LCD_DONT_SHADOW_HEND) return "panel_config";
        if (((now.horz^was->horz)&M64_LCD_HORZ_PANEL_SIZE) || ((now.ext_vert^was->ext_vert)&M64_LCD_VERT_PANEL_SIZE))
            return "panel_size";
    }
    bool h=info->panel_display && d->width<info->panel_width, v=info->panel_display && d->height<info->panel_height;
    if (!!(now.horz&M64_LCD_STRETCH_EN)!=h || !!(now.vert&M64_LCD_STRETCH_EN)!=v) return "panel_stretch";
    return 0;
}
/* After LeaveVT: the firmware's outputs and stretching are back. */
static bool panel_restored(void)
{
    if (!desktop_panel_io) return true;
    struct m64_panel_regs now;
    panel_read(desktop_panel_io,&now);
    const struct m64_panel_regs *was=&desktop_panel;
    return !((now.gen^was->gen)&(M64_LCD_LCD_ON|M64_LCD_CRT_ON)) && !((now.horz^was->horz)&M64_LCD_STRETCH_EN) &&
           !((now.vert^was->vert)&M64_LCD_STRETCH_EN) && !((now.index^was->index)&M64_LCD_DISPLAY_DIS);
}
static void desktop_pci(const struct pci_func *p)
{
    pci_id=(struct xddx_pci){.vendor=p->vendor,.device=p->device,.revision=p->revision,.bar0=p->bar[0]&~15u,.primary=true};
    pci_id.bar[0]=pci_id.bar0; pci_id.bar_bytes[0]=0x1000000u;
    pci_id.bar[1]=p->bar[1]&~3u; pci_id.bar_bytes[1]=256;
    pci_id.bar[2]=p->bar[2]&~15u; pci_id.bar_bytes[2]=p->bar[2] ? PAGE_SIZE : 0;
}
/* LeaveVT of the screen in force (the desktop's or, for desktop_suspend,
 * the desktop's before an application lease): the firmware mode back. */
static int desktop_leave_vt(const char *why)
{
    const struct pci_func *p=single_adapter();
    const struct m64_desktop *d=&desktops[desktop_in_force];
    int e=p ? acquire(p,p->bar[0]&~15u,(uint32_t)d->pitch*d->height) : -ENODEV;
    if (!e) e=m64ddx_lease_end(&ddx);
    const char *seen=e ? "failed" : !desktop_reference ? "unproved" :
        !((hw_peek(CRTC_GEN_CNTL)^desktop_crtc)&M64_CRTC_DISPLAY_BITS) && hw_peek(CRTC_OFF_PITCH)==desktop_off_pitch &&
        panel_restored() ? "restored" : "changed";
    klog("[mach64] desktop leave mode=%ux%ux%u why=%s result=%d picture=%s",d->width,d->height,d->bpp,why,e,seen);
    /* Restores: a LeaveVT that left another scanout strikes the mode. */
    if (!e && seen[0]=='c') desktops[desktop_in_force].failed=true;
    (void)release();
    return e;
}
static int desktop_suspend(void)
{
    int e=desktop_leave_vt("application");
    if (!e) desktop_suspended=true;
    else { m64_quarantine(&engine,"desktop_leave_failed"); desktop_in_force=-1; desktop_suspended=false; }
    return e;
}
/* Inside an admitted change (or a provider end): the engine is stopped. */
static int desktop_enter(unsigned index)
{
    struct m64_desktop *d=&desktops[index];
    const struct pci_func *p=single_adapter();
    if (!p || engine.active) return -EBUSY;
    uint32_t bytes=(uint32_t)d->pitch*d->height;
    desktop_pci(p);
    ddx.services=&services;
    if (m64ddx_arena_reserve(&arena)) {
        klog("[mach64] desktop mode=%ux%ux%u method=native result=%d reason=arena_no_memory",d->width,d->height,d->bpp,-ENOMEM);
        return -ENOMEM;
    }
    int e=acquire(p,pci_id.bar0,bytes);
    if (e) {
        m64ddx_arena_trim(&arena);
        return e==-EINVAL || e==-ENODEV ? -EOPNOTSUPP : e;
    }
    /* The firmware scanout this set replaces: LeaveVT must give it back. */
    desktop_crtc=hw_peek(CRTC_GEN_CNTL); desktop_off_pitch=hw_peek(CRTC_OFF_PITCH); desktop_reference=true;
    desktop_panel_io=m64_port_chip_panel_io(chip);
    panel_read(desktop_panel_io,&desktop_panel);
    /* A new X server for the new configuration: the screens the idle port
     * retains (the firmware's kept one, an earlier desktop or application
     * layout) would not leave the arena room for a third PreInit. Nothing
     * of them is on the screen: their LeaveVT already ran. */
    if (ddx.port && !ddx.lease && !ddx.screen) m64ddx_close(&ddx);
    if (m64ddx_arena_reserve(&arena)) { (void)release(); return -ENOMEM; }   /* the close may have returned it */
    logs=log_panning=0;
    ddx_ran=true;
    e=m64ddx_lease_begin(&ddx,&pci_id,d->width,d->height,d->bpp,d->pitch,vram,cursor_ok);
    struct m64_info info;
    m64_port_info(ddx.port,&info);
    desktop_panel_gen=0;
    const char *check=e ? "enter" : desktop_check(d,&info);
    if (!check) check=panel_check(d,&info);   /* round 3 (F1) */
    int left=0;
    if (!e && check) {
        e=-EIO;
        left=m64ddx_lease_end(&ddx);   /* LeaveVT: the firmware mode back */
        if (left) m64_quarantine(&engine,"desktop_restore_failed");
    }
    /* fx-e500cursor: as at start; the desktop stays, without a hardware cursor. */
    const char *why_cursor=e ? 0 : cursor_mismatch(&info);
    if (why_cursor) cursor_refuse(why_cursor,&info);
    klog("[mach64] desktop mode=%ux%ux%u id=%x method=native result=%d check=%s panel=%d %ux%u stretch=%u clock=%ukHz "
         "pitch=%u fallback=%x leave=%d lcd=%x/%x",d->width,d->height,d->bpp,M64_DESKTOP_FIRST+index,e,
         check ? check : "pass",info.panel_id,info.panel_width,info.panel_height,
         (unsigned)(info.panel_id>=0 && (d->width<info.panel_width || d->height<info.panel_height)),info.clock_khz,
         d->pitch,d->fallback,left,desktop_panel.gen&(M64_LCD_LCD_ON|M64_LCD_CRT_ON),
         desktop_panel_gen&(M64_LCD_LCD_ON|M64_LCD_CRT_ON));
    if (e) {
        /* A refusal before any register write (-EOPNOTSUPP, -ENOMEM,
         * -EBUSY) is not a fault; anything after is (driver rule 1). */
        if (e!=-EOPNOTSUPP && e!=-ENOMEM && e!=-EBUSY) d->failed=true;
        if (desktop_in_force==(int)index) { desktop_in_force=-1; desktop_suspended=false; }
        (void)release();
        m64ddx_arena_trim(&arena);
        return e;
    }
    desktop_in_force=(int)index; desktop_suspended=false;
    /* The engine's start (fbdev's commit) takes the leases again. */
    return release();
}
static int provider_desktop_set(uint16_t id,struct fb_device *out)
{
    int index=desktop_index(id);
    if (index<0 || desktops[index].failed || !out) return -EOPNOTSUPP;
    if (engine.quarantined) return -EOPNOTSUPP;
    if (engine.active || ddx.screen || linear || (ddx.lease && !desktop_native())) return -EBUSY;
    int e=0;
    if (desktop_native()) {   /* another native mode: the firmware's first */
        e=desktop_leave_vt("switch");
        desktop_in_force=-1;
        if (e) return e;
    }
    e=desktop_enter((unsigned)index);
    if (e) return e;
    const struct m64_desktop *d=&desktops[index];
    const struct pci_func *p=single_adapter();
    *out=(struct fb_device){.phys=p->bar[0]&~15u,.size=(uint32_t)d->pitch*d->height,.pitch=d->pitch,
        .width=d->width,.height=d->height,.bpp=(uint8_t)d->bpp,.mode_id=id};
    if (d->bpp==32) { out->red_size=out->green_size=out->blue_size=8; out->red_pos=16; out->green_pos=8; }
    else { out->red_size=5; out->red_pos=11; out->green_size=6; out->green_pos=5; out->blue_size=5; }
    return 0;
}
static int provider_desktop_leave(void)
{
    if (desktop_in_force<0) return 0;
    if (desktop_suspended) {
        /* An application lease holds the screen; its end restores the
         * firmware mode and no desktop is set again. */
        desktop_in_force=-1; desktop_suspended=false;
        return 0;
    }
    if (engine.active) return -EBUSY;
    int e=desktop_leave_vt("firmware");
    desktop_in_force=-1;
    if (e) m64_quarantine(&engine,"desktop_leave_failed");
    return e;
}

static const struct display_mode_provider modes={
    .desktop_modes=provider_desktop_modes,.desktop_set=provider_desktop_set,.desktop_leave=provider_desktop_leave,
    .supported=supported,.prepare=prepare,.begin=provider_begin,
    .write=provider_write,.end=provider_end,.complete=provider_complete,
    .lfb=provider_lfb,.publish=provider_publish,
    .indexed_dac_bits=8, /* ATIPreInit rgbBits 8 (264CT and later); ATIScreenInit xf86HandleColormaps */
    .set_mode=provider_set_mode
};

/* fx-kmod K2 (KM3, KM10.5, section 11): MACH64.CKM's exit returns the kernel MMIO windows this
 * load reserved once and kept across stops: registers, VGA window and cursor page (window()), the
 * DOS full-screen window (prepare), the 3D owner's heap window and the Mesa platform's aperture
 * window. The settled stop revoked the aliases and released the claims; an unsettled stop is
 * QUARANTINED and never reaches exit, and the guard keeps the windows then. */
extern void mach64_3d_module_release(void), mach64_mesa_module_release(void);
/* KM10.4 step 4.3, KM10.5 step 9: the 3D qualification worker has left and is reaped before
 * anything else (lane unbind's join; never under a guard, so no unload leaves a zombie task). */
extern int mach64_3d_probe_join(void);
void mach64_module_exit(void)
{
    (void)mach64_3d_probe_join();
    static const uint32_t sizes[NCLAIMS]={PAGE_SIZE,0,0,0,0,0,VGA_BYTES,PAGE_SIZE};
    bool live=acquired || ddx.lease || ddx.screen || linear;
    for (unsigned i=0;i<NCLAIMS && !live;i++) live=mapped[i] || claims[i]>=0;
    if (!live) {
        resident_heap_destroy(&resident);
        for (unsigned i=0;i<NCLAIMS;i++) {
            if (windows[i] && sizes[i]) vmm_release_mmio(windows[i],sizes[i]);
            windows[i]=0;
        }
        if (linear_window) vmm_release_mmio(linear_window,DOS_VBE_LEGACY_BYTES);
        linear_window=0;
        aperture_trap_release(&trap);
    }
    mach64_3d_module_release();
    mach64_mesa_module_release();
}
const struct display_driver mach64_driver={
    .render3d=&render_family,
    .id="mach64",.attempt_files={ATTEMPT_LEAF,"accel-3d-mach64-1002-%04x.cfg"},.attempt_3d_mask=1u<<1 /* fx-q3lease3 */,.name="ATI Mach64 / Rage",.matches=matches,
    .match_count=ARRAY_SIZE(matches),.framebuffer_bar=0,.probe=probe,.eligible=eligible,
    .start=start,.fallback=fallback,.attempt_begin=attempt_begin,.attempt_end=attempt_end,
    .attempt_failed=attempt_failed,.desktop_presented=mach64_3d_desktop_presented,.record=record,.quarantine=quarantine,.summary=summary,
    .snapshot=snapshot,.cursor_test=cursor_test,.modes=&modes,.mode_adapter=mode_adapter
};

/* fx-gap61 (G5): existing-owner attachment for the Mesa/DRM port only; no
 * second PCI/MMIO discovery or claim. */
struct m64_engine *mach64_mesa_display(uint32_t generation);
struct m64_engine *mach64_mesa_display(uint32_t generation)
{
    const struct fb_device *fb=fbdev_get();
    /* fx-e500vid: not on a packed 24 bpp desktop (the Mesa driver renders 16/32). */
    if (!engine.active || engine.quarantined || !m64_port_chip_dri(chip) || !fb || fb->generation!=generation ||
        !m64_format_3d(&engine.fb) ||
        engine.fb.generation!=generation || !mapped[C_REGISTERS] || claims[C_REGISTERS]<0 ||
        !registry_valid(claims[C_REGISTERS],generations[C_REGISTERS])) return 0;
    return &engine;
}
