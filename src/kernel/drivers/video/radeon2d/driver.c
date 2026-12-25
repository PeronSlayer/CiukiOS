/*
 *	drivers/video/aty/radeon_base.c
 *
 *	framebuffer driver for ATI Radeon chipset video boards
 *
 *	Copyright 2003	Ben. Herrenschmidt <benh@kernel.crashing.org>
 *	Copyright 2000	Ani Joshi <ajoshi@kernel.crashing.org>
 *
 *	i2c bits from Luca Tettamanti <kronos@kronoz.cjb.net>
 *
 *	Special thanks to ATI DevRel team for their hardware donations.
 *
 *	...Insert GPL boilerplate here...
 *
 *	Significant portions of this driver apdated from XFree86 Radeon
 *	driver which has the following copyright notice:
 *
 *	Copyright 2000 ATI Technologies Inc., Markham, Ontario, and
 *                     VA Linux Systems Inc., Fremont, California.
 *
 *	All Rights Reserved.
 *
 *	Permission is hereby granted, free of charge, to any person obtaining
 *	a copy of this software and associated documentation files (the
 *	"Software"), to deal in the Software without restriction, including
 *	without limitation on the rights to use, copy, modify, merge,
 *	publish, distribute, sublicense, and/or sell copies of the Software,
 *	and to permit persons to whom the Software is furnished to do so,
 *	subject to the following conditions:
 *
 *	The above copyright notice and this permission notice (including the
 *	next paragraph) shall be included in all copies or substantial
 *	portions of the Software.
 *
 *	THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * 	EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 *	MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 *	NON-INFRINGEMENT.  IN NO EVENT SHALL ATI, VA LINUX SYSTEMS AND/OR
 *	THEIR SUPPLIERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
 *	WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 *	OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 *	DEALINGS IN THE SOFTWARE.
 *
 *	XFree86 driver authors:
 *
 *	   Kevin E. Martin <martin@xfree86.org>
 *	   Rickard E. Faith <faith@valinux.com>
 *	   Alan Hourihane <alanh@fairlite.demon.co.uk>
 *
 */


/* Native PCI/resource/marker adapter; no upstream OS glue imported.
 * PCI whitelist origin: Linux v6.12 drivers/video/fbdev/aty/radeon_base.c,
 * radeonfb_pci_table (discrete primary R100/R200/R300/R420 variants).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../resident_heap.h"
#include <ciuki/kernel.h>
#include <ciuki/system_settings.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/timing.h>
#include "../../../fs/vfs.h"
#include "../../../fs/vfs_table_pages.h"
#include "engine.h"

#include "../render3d.h"
#include "../accel_recovery.h"
extern const struct render3d_backend *radeon3d_backend(void) __attribute__((weak));
extern void radeon3d_boot_diagnostic(struct radeon_engine *, const struct fb_device *) __attribute__((weak));
extern void radeon3d_bind_vfs(struct vfs *) __attribute__((weak));
extern int radeon3d_owner_stop(struct radeon_engine *) __attribute__((weak));
extern int radeon_mesa_owner_stop(void) __attribute__((weak));
/* fx-r300: the R300/R4xx KMS 3D owner (radeon_kms/owner.h), a guest of this
 * owner; refuses (-EBUSY) while its 3D session holds the engine.
 * Round 6: its render3d backend (kms_owner.c, staged with the module) is
 * configured from each start by kms_host.c (kms_host.h); weak until the
 * staged object is linked, then the family's backend on R300/R4xx. */
extern int radeon_kms_owner_stop(void) __attribute__((weak));
extern void radeon_kms_host_start(struct radeon_engine *, const struct fb_device *, const struct pci_func *, void *,
                                  uint32_t, uint32_t) __attribute__((weak));
extern const struct render3d_backend *radeon_kms_host_backend(void) __attribute__((weak));
extern int radeon_kms_host_stop(void) __attribute__((weak));
extern void radeon_kms_host_forget(void) __attribute__((weak));
/* fx-r300 round 7 (D23): the module's attempt marker store and its hold. */
extern void radeon_kms_host_bind_vfs(struct vfs *) __attribute__((weak));
extern bool radeon_kms_host_attempt_retained(void) __attribute__((weak));
/* fx-r300 continuation 19 (design 21.30): the KMS scanout worker (kms_worker.c),
 * registered with the display's transaction from each R300/R4xx start. */
extern void radeon_kms_host_worker_start(const struct fb_device *, const struct pci_func *) __attribute__((weak));
extern int radeon_kms_host_worker_stop(void) __attribute__((weak));
extern int radeon_kms_host_nominate(const struct fb_device *, const struct pci_func *, uint32_t) __attribute__((weak));
static const struct render3d_backend *family_backend(void)
{
    const struct render3d_backend *b=radeon_kms_host_backend ? radeon_kms_host_backend() : 0;
    return b ? b : radeon3d_backend ? radeon3d_backend() : 0;
}
static const struct render3d_family render_family = {
    .status=R3D_UNQUALIFIED, .potential_units=6, .potential_texture_size=2048,
    .backend=family_backend
};

/* Discrete primary functions from Linux v6.12 radeonfb_pci_table, extended
 * with the frozen R300/R4xx primaries in Linux 6.1.100 drm_pciids.h and
 * (fx-radeonops row 4) its RS100/RS200/RS300 IGPs, which only the KMS
 * provider serves (engine.h RADEON_IGP).
 * Shared list prevents the registry match and generation selection diverging. */
#define RADEON_CHIPS(X) \
    X(0x4c59, R100) \
    X(0x4c5a, R100) \
    X(0x5159, R100) \
    X(0x515a, R100) \
    X(0x4242, R200) \
    X(0x4243, R200) \
    X(0x5148, R200) \
    X(0x514c, R200) \
    X(0x514d, R200) \
    X(0x4c57, R100) \
    X(0x4c58, R100) \
    X(0x5157, R100) \
    X(0x5158, R100) \
    X(0x4c64, R200) \
    X(0x4c65, R200) \
    X(0x4c66, R200) \
    X(0x4c67, R200) \
    X(0x4966, R200) \
    X(0x4967, R200) \
    X(0x5c61, R200) \
    X(0x5c63, R200) \
    X(0x5960, R200) \
    X(0x5961, R200) \
    X(0x5962, R200) \
    X(0x5964, R200) \
    X(0x5965, R200) \
    X(0x4144, R300) \
    X(0x4145, R300) \
    X(0x4146, R300) \
    X(0x4147, R300) \
    X(0x4e44, R300) \
    X(0x4e45, R300) \
    X(0x4e46, R300) \
    X(0x4e47, R300) \
    X(0x4e50, R300) \
    X(0x4e51, R300) \
    X(0x4e52, R300) \
    X(0x4e53, R300) \
    X(0x4e54, R300) \
    X(0x4e56, R300) \
    X(0x4150, R300) \
    X(0x4151, R300) \
    X(0x4152, R300) \
    X(0x4153, R300) \
    X(0x4154, R300) \
    X(0x4156, R300) \
    X(0x4148, R300) \
    X(0x4149, R300) \
    X(0x414a, R300) \
    X(0x414b, R300) \
    X(0x4e48, R300) \
    X(0x4e49, R300) \
    X(0x4e4a, R300) \
    X(0x4e4b, R300) \
    X(0x3e50, R300) \
    X(0x3e54, R300) \
    X(0x3150, R300) \
    X(0x3154, R300) \
    X(0x5b60, R300) \
    X(0x5b62, R300) \
    X(0x5b63, R300) \
    X(0x5b64, R300) \
    X(0x5b65, R300) \
    X(0x5460, R300) \
    X(0x5464, R300) \
    X(0x4a48, R4XX) \
    X(0x4a49, R4XX) \
    X(0x4a4a, R4XX) \
    X(0x4a4b, R4XX) \
    X(0x4a4c, R4XX) \
    X(0x4a4d, R4XX) \
    X(0x4a4e, R4XX) \
    X(0x4a50, R4XX) \
    X(0x5548, R4XX) \
    X(0x5549, R4XX) \
    X(0x554a, R4XX) \
    X(0x554b, R4XX) \
    X(0x5551, R4XX) \
    X(0x5552, R4XX) \
    X(0x5554, R4XX) \
    X(0x5d57, R4XX) \
    X(0x5144, R100) \
    X(0x5145, R100) \
    X(0x5146, R100) \
    X(0x5147, R100) \
    X(0x3151, R300) \
    X(0x3152, R300) \
    X(0x3155, R300) \
    X(0x4155, R300) \
    X(0x4a4f, R4XX) \
    X(0x4a54, R4XX) \
    X(0x4b48, R4XX) \
    X(0x4b49, R4XX) \
    X(0x4b4a, R4XX) \
    X(0x4b4b, R4XX) \
    X(0x4b4c, R4XX) \
    X(0x5462, R300) \
    X(0x554c, R4XX) \
    X(0x554d, R4XX) \
    X(0x554e, R4XX) \
    X(0x554f, R4XX) \
    X(0x5550, R4XX) \
    X(0x564a, R4XX) \
    X(0x564b, R4XX) \
    X(0x564f, R4XX) \
    X(0x5652, R4XX) \
    X(0x5653, R4XX) \
    X(0x5657, R4XX) \
    X(0x5d48, R4XX) \
    X(0x5d49, R4XX) \
    X(0x5d4a, R4XX) \
    X(0x5d4c, R4XX) \
    X(0x5d4d, R4XX) \
    X(0x5d4e, R4XX) \
    X(0x5d4f, R4XX) \
    X(0x5d50, R4XX) \
    X(0x5d52, R4XX) \
    X(0x5e48, R4XX) \
    X(0x5e4a, R4XX) \
    X(0x5e4b, R4XX) \
    X(0x5e4c, R4XX) \
    X(0x5e4d, R4XX) \
    X(0x5e4f, R4XX) \
    X(0x4136, IGP) \
    X(0x4137, IGP) \
    X(0x4237, IGP) \
    X(0x4336, IGP) \
    X(0x4337, IGP) \
    X(0x4437, IGP) \
    X(0x5834, IGP) \
    X(0x5835, IGP) \
    X(0x7834, IGP) \
    X(0x7835, IGP)
#define CHIP_MATCH(id, group) {0x1002,id,3,255},
static const struct display_match matches[] = { RADEON_CHIPS(CHIP_MATCH) };
#undef CHIP_MATCH
static enum radeon_group chip_group(uint16_t device)
{
    switch (device) {
#define CHIP_GROUP(id, group) case id: return RADEON_##group;
        RADEON_CHIPS(CHIP_GROUP)
#undef CHIP_GROUP
    default: return RADEON_UNKNOWN;
    }
}
#undef RADEON_CHIPS
static struct radeon_engine engine;
static uint8_t *registers;
static void *register_window, *cursor_window;
static uint32_t register_bytes=RADEON_REGSIZE, register_capacity; /* fx-r300 round 6: engine.h radeon_register_bytes */
static bool prepared, authorized, attempt_blocked;
static int reg_claim=-1, cursor_claim=-1;
static gen_t reg_generation, cursor_generation;
static const char *decision="pending";
static bool safe_range(uint32_t start, uint32_t bytes)
{
    if (start<0x100000u || !bytes || bytes>UINT32_MAX-start) return false;
    uint64_t end=(uint64_t)start+bytes;
    if (start<bootinfo_get()->kernel_end && end>bootinfo_get()->kernel_start) return false;
    for (unsigned i=0; i<bootinfo_get()->e820_count; i++) {
        const struct ciuki_e820 *e=&bootinfo_get()->e820[i];
        if (e->length>UINT64_MAX-e->base ||
            (e->type==CBI_E820_RAM && start<e->base+e->length && end>e->base)) return false;
    }
    return true;
}
static bool probe(const struct pci_func *p)
{
    if (!p || p->vendor!=0x1002 || p->class_code!=3 || p->subclass || p->fn || p->revision==0xff ||
        (p->header_type & 0x7fu) || !(p->command & 2u) || (p->command & 4u) ||
        (p->bar[0] & 7u) || (p->bar[2] & 15u)) return false;
    bool found=false;
    for (unsigned i=0; i<ARRAY_SIZE(matches); i++) if (matches[i].device==p->device) found=true;
    uint32_t base=p->bar[2] & ~15u, regs=radeon_register_bytes(chip_group(p->device));
    if (!found || (base & (regs-1u)) || !safe_range(base,regs)) return false;
    uint32_t fb=p->bar[0] & ~15u, bytes=bootinfo_get()->display.vram_bytes;
    return safe_range(fb,bytes) && !(base<(uint64_t)fb+bytes && (uint64_t)base+regs>fb);
}
static bool eligible(const struct fb_device *d)
{
    const char *reason;
    if (display_accel_disabled(&reason)) { decision=reason; return false; }
    if (engine.quarantined || attempt_blocked) { decision="same_boot_blocked"; return false; }
    if (!radeon_format(d,0) || d->width<8 || d->height<4) { decision="unsupported_format"; return false; }
    /* Reuse the generic exact active fbdev lease, ambiguity and BAR proof. */
    const struct display_driver *table[]={&radeon2d_driver};
    const struct pci_func *owner=0;
    if (!display_driver_select(d,table,1,&owner)) { decision="ownership_unproved"; return false; }
    return true;
}
static uint32_t hw_read(void *ctx, uint32_t reg)
{ (void)ctx; return *(volatile uint32_t *)(registers+reg); }
static void hw_write(void *ctx, uint32_t reg, uint32_t value)
{ (void)ctx; *(volatile uint32_t *)(registers+reg)=value; }
static uint64_t hw_now(void *ctx)
{
    (void)ctx;
    if (!cpu_tsc_available() || !ktime_tsc_per_ms()) return ktime_ticks()*1000u;
    uint64_t cycles=ktime_cycles();
    return cycles/ktime_tsc_per_ms()*1000u + cycles%ktime_tsc_per_ms()*1000u/ktime_tsc_per_ms();
}
static int hw_delay(void *ctx, uint32_t us) { (void)ctx; return udelay(us); }
static void hw_drain(void *ctx) { (void)ctx; cpu_write_drain(); }
static bool access_idle(int handle, gen_t generation)
{
    if (engine.active || (prepared && (!engine.cpu_safe || !engine.cursor_hidden))) return false;
    if (handle==cursor_claim && generation==cursor_generation) {
        if (engine.cursor) vmm_revoke_mmio(engine.cursor,RADEON_CURSOR_BYTES);
        engine.cursor=0; return true;
    }
    if (handle==reg_claim && generation==reg_generation) {
        if (registers) vmm_revoke_mmio(registers,register_bytes);
        registers=0; return true;
    }
    return false;
}
static int release_access(int *handle, gen_t generation)
{
    if (*handle<0) return 0;
    int e=registry_quiesce(*handle,generation,access_idle);
    if (!e) e=registry_release(*handle,generation);
    if (!e) *handle=-1;
    return e;
}
static int release_resources(void)
{
    int e=release_access(&cursor_claim,cursor_generation);
    if (!e) e=release_access(&reg_claim,reg_generation);
    if (!e) prepared=false;
    return e;
}
static struct resident_heap resident;
static uint32_t resident_rows(void *ctx,uint32_t *first)
{
    struct radeon_engine *s=ctx;
    if (!s->active || s->quarantined || s->scanout_lent) { if(first)*first=0;return 0; }
    uint32_t begin=0,end=resident_heap_rows(&resident,&begin);
    s->resident_first=begin;s->resident_end=end;
    if(first)*first=begin;return end;
}
static uint8_t *resident_cpu(void *ctx,uint32_t *first,uint32_t *end,uint32_t *pitch)
{
    uint32_t begin=0;if(!resident_rows(ctx,&begin))return NULL;
    return resident_heap_cpu(&resident,first,end,pitch);
}
static int resident_write(void *ctx,const struct fb_rect *dst,const struct fb_rect *clip,const void *rows,uint32_t stride)
{
    struct radeon_engine *s=ctx;uint32_t first=0;
    if(!resident_rows(s,&first) || !clip || !resident_heap_band(&resident,clip->y,clip->height,0))return -EOPNOTSUPP;
    int e=s->ops.sync(s);if(e)return e;if(!s->cpu_safe)return -EIO;
    return resident_heap_write(&resident,dst,clip,rows,stride,s->fb.bpp/8u);
}
static int resident_release(void *ctx)
{
    struct radeon_engine *s=ctx;
    if(!resident_heap_live(&resident))return resident_heap_release(&resident,s->cpu_safe);
    int e=s->ops.sync(s);
    if(!e && s->resident_scanout)e=s->ops.flip(s,0,true);
    if(e)return e;
    s->resident_scanout=false;
    s->resident_first=s->resident_end=0;
    return resident_heap_release(&resident,true);
}

static int runtime_stop(void *ctx)
{
    struct radeon_engine *s=ctx;
    /* Prove completion before the lost 3D owner's stop. Its quarantine is
     * not itself evidence of a writer. Hide even when idle cannot be proven. */
    int e=radeon_engine_idle(s);
    int hidden=radeon_cursor_hide(s);
    if (e || hidden) {
        s->cpu_safe=false; radeon_engine_quarantine(s,"stop_unproved");
        return e ? e : hidden;
    }
    /* fx-r300 round 6: the KMS backend closed and its module and VRAM
     * given back first (kms_host.c), else the owner alone (round 5). */
    if (radeon_kms_host_stop) { int e=radeon_kms_host_stop(); if (e) return e; }
    else if (radeon_kms_owner_stop) { int e=radeon_kms_owner_stop(); if (e) return e; }
    if (radeon_mesa_owner_stop) { int e=radeon_mesa_owner_stop(); if (e) return e; }
    if (radeon3d_owner_stop) { int e=radeon3d_owner_stop(s); if (e) return e; }
    e=resident_release(s);if(e)return e;
    s->active=false;
    e=release_resources();
    if (!e && radeon_kms_host_forget) radeon_kms_host_forget();
    return e;
}
static const struct accel_ops *fallback(void)
{
    if (!prepared) return 0;
    /* No reset and no optimistic CPU fallback. A recovered engine stays
     * quarantined; only the cached CPU-safety flag changes after proof. */
    if (!radeon_engine_idle(&engine) && radeon_cursor_hide(&engine)) engine.cpu_safe=false;
    return &engine.ops;
}
static const struct accel_ops *start_with_io(const struct fb_device *d, struct vfs *vfs, const struct radeon_io *io)
{
    if (vfs || !authorized || !eligible(d)) { authorized=false; return 0; }
    authorized=false;
    if (reg_claim>=0 || cursor_claim>=0) { decision="access_retained"; return 0; }
    const struct pci_func *p=display_driver_owner();
    if (!probe(p)) { decision="ownership_unproved"; return 0; }
    uint32_t base=p->bar[2] & ~15u, regs=radeon_register_bytes(chip_group(p->device));
    reg_claim=registry_claim(RES_MMIO,base,base+regs,"radeon2d",false);
    if (reg_claim<0) { decision="register_claim_failed"; return 0; }
    reg_generation=registry_get((unsigned)reg_claim)->generation;
    if (registry_activate(reg_claim,reg_generation)) {
        registry_quarantine(reg_claim,reg_generation); decision="register_activation_failed"; return 0;
    }
    if (!register_window || register_capacity<regs) {
        register_window=vmm_reserve_mmio(regs);
        register_capacity=register_window ? regs : 0;
    }
    registers=register_window ? vmm_replace_mmio(register_window,register_capacity,base,regs) : 0;
    register_bytes=regs;
    if (!registers) { decision="register_mapping_failed"; (void)release_resources(); return 0; }
    if (radeon_engine_prepare(&engine,d,io,chip_group(p->device))) {
        /* Read-only refusal is not an engine failure. KMS owns its own
         * register window and can replace a firmware layout the native
         * fallback cannot accelerate. Nomination must follow release; it
         * grants no 2D ops or rendering before actual DDX activation. */
        decision="scanout_unqualified";
        if (!release_resources() && radeon_kms_host_nominate &&
            !radeon_kms_host_nominate(d,p,bootinfo_get()->display.vram_bytes)) decision="kms_nominated";
        return 0;
    }
    prepared=true;
    /* Firmware and device memory size must agree on every reserved byte.
     * Cursor allocation never overlaps the active framebuffer lease. */
    uint32_t vram=io->read(io->ctx,CNFG_MEMSIZE);
    if (vram>bootinfo_get()->display.vram_bytes) vram=bootinfo_get()->display.vram_bytes;
    if (vram>engine.local_bytes) vram=(uint32_t)engine.local_bytes;
    if ((engine.group->features & RADEON_CURSOR) && vram>=RADEON_CURSOR_BYTES) {
        uint32_t off=(vram-RADEON_CURSOR_BYTES) & ~(RADEON_CURSOR_BYTES-1u);
        if (off>=d->size && off<=0x07fff000u && safe_range(d->phys+off,RADEON_CURSOR_BYTES)) {
            cursor_claim=registry_claim(RES_MMIO,d->phys+off,d->phys+off+RADEON_CURSOR_BYTES,"radeon-cursor",false);
            if (cursor_claim>=0) {
                cursor_generation=registry_get((unsigned)cursor_claim)->generation;
                if (registry_activate(cursor_claim,cursor_generation)) {
                    registry_quarantine(cursor_claim,cursor_generation);
                    decision="cursor_activation_failed";
                    if (!release_access(&reg_claim,reg_generation)) prepared=false;
                    return 0;
                }
                /* A private UC VRAM lease, not the active scanout mapper:
                 * that mapper deliberately accepts only g_boot.fb_phys. */
                if (!cursor_window) cursor_window=vmm_reserve_mmio(RADEON_CURSOR_BYTES);
                engine.cursor=cursor_window ? vmm_replace_mmio(cursor_window,RADEON_CURSOR_BYTES,
                    d->phys+off,RADEON_CURSOR_BYTES) : 0;
                if (!engine.cursor) (void)release_access(&cursor_claim,cursor_generation);
                else engine.cursor_offset=off;
            }
        }
    }
    resident_heap_init(&resident,d,vram>=RADEON_CURSOR_BYTES?vram-RADEON_CURSOR_BYTES:0,8192,"radeon-resident");
    engine.ops.offscreen=resident_rows;engine.ops.offscreen_cpu=resident_cpu;engine.ops.resident_release=resident_release;
    if(!engine.ops.write_rect)engine.ops.write_rect=resident_write;
    engine.ops.stop=runtime_stop;
    int e=fbdev_accel_probe(d,radeon_engine_activate,&engine);
    if (e) {
        if (!engine.quarantined) radeon_engine_quarantine(&engine,"probe_exclusion_failed");
        (void)fallback(); decision=engine.reason; return 0;
    }
    decision="none";
    /* fx-r300 round 6: R300/R4xx: the KMS backend of this start (kms_host.c;
     * nothing unless the staged module is linked). */
    if (radeon_kms_host_start) radeon_kms_host_start(&engine,d,p,registers,register_bytes,vram);
    /* Continuation 19: the display hands the scanout over to the ATI KMS
     * driver on the module in its own transaction (core/display.c); this
     * native owner keeps the firmware frame until then and after a hand-back. */
    if (radeon_kms_host_worker_start) radeon_kms_host_worker_start(d,p);
    return &engine.ops;
}
static const struct accel_ops *start(const struct fb_device *d, struct vfs *vfs)
{
    const struct radeon_io io={0,hw_read,hw_write,hw_now,hw_delay,hw_drain};
    return start_with_io(d,vfs,&io);
}

/* Preserve the part A global legacy record, including nonempty records from
 * any other driver. Keying/migration belongs to part B, not this family. */
#define ATTEMPT_LEAF "accel.cfg" /* in the SETTINGS folder (system_settings_path) */
static struct vfs_table *marker_table; /* lowmem2: NORMAL pages while open (vfs_table_pages.h) */
static int marker(struct vfs *vfs, bool clear)
{
    if (!vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    char path[80]; if (!system_settings_path(path,sizeof(path),"C:",ATTEMPT_LEAF)) return -EINVAL;
    int e=vfs_table_open(vfs,&marker_table,2);
    if (e) return e;
    if (!clear) {
        struct fat_entry entry;
        e=vfs_stat(marker_table,path,&entry);
        if (!e && entry.size) { decision="previous_attempt"; e=-EIO; goto out; }
        if (e && e!=-FS_ENOENT) goto out;
    }
    if (vfs->volumes[2]->readonly) { e=-FS_EROFS; goto out; }
    int fd=vfs_open(marker_table,path,VFS_WRITE | VFS_CREATE,VFS_DENY_ALL,0);
    if (fd<0) { e=fd; goto out; }
    if (clear) e=vfs_truncate(marker_table,fd,0);
    else {
        const char value[]="accel=attempt\n";
        size_t done=0;
        e=vfs_write(marker_table,fd,value,sizeof(value)-1,&done);
        if (!e && done!=sizeof(value)-1) e=-FS_EIO;
    }
    if (!e) e=vfs_commit(marker_table,fd);
    int closed=vfs_close(marker_table,fd);
    if (!e) e=closed;
out:
    vfs_table_close(&marker_table);
    return e;
}
static int attempt_begin(struct vfs *vfs)
{
    if (radeon3d_bind_vfs) radeon3d_bind_vfs(vfs);
    if (radeon_kms_host_bind_vfs) radeon_kms_host_bind_vfs(vfs);   /* fx-r300 round 7 (D23): the KMS module's marker */
    const char *reason;
    authorized=false;
    if (display_accel_disabled(&reason)) { decision=reason; return -EOPNOTSUPP; }
    if (engine.quarantined || attempt_blocked) return -EIO;
    int e=marker(vfs,false);
    if (e) { attempt_blocked=true; if (strncmp(decision,"previous_attempt",sizeof("previous_attempt"))) decision="marker_unavailable"; }
    else authorized=true;
    return e;
}
static int attempt_end(struct vfs *vfs)
{
    if (!prepared || !engine.active || engine.quarantined) return -EIO;
    int e=marker(vfs,true);
    if (e) { klog("[accel] diagnostic reason=marker_clear_failed admission=unchanged"); }
    return e;
}
static int attempt_failed(struct vfs *vfs)
{ (void)vfs; authorized=false; attempt_blocked=true; return 0; }
static void quarantine(const char *reason)
{
    attempt_blocked=true; authorized=false;
    if (prepared) radeon_engine_quarantine(&engine,reason);
    else { engine.quarantined=true; decision=reason; }
}
/* Only a shared-3D-owner charge earns a bounded fresh production activation.
 * fbdev calls recover only after our stop has proved idle and released access. */
static unsigned recoveries;
static bool recoverable(const char *trigger,const char **why)
{
    (void)trigger;
    return accel_recovery_allowed(engine.quarantined,engine.reason,"render3d_fault",
        attempt_blocked,recoveries,why);
}
static int recover(const char **why)
{
    if (!recoverable("mode_change",why)) return -EPERM;
    if (!engine.cpu_safe || prepared || registers) {
        *why="unproven_stop"; return -EIO;
    }
    recoveries++;
    engine.quarantined=false; engine.active=false; engine.reason=0;
    *why="render3d_fault";
    return 0;
}
static bool summary(bool *ready, bool *used, const char **reason)
{
    *ready=prepared && engine.active && !engine.quarantined;
    *used=false; /* Only the generic completed presenter counters establish YES. */
    *reason=engine.quarantined && engine.reason ? engine.reason : decision;
    /* fx-r300 round 7 (D23): 2D ready, 3D held by an earlier boot's
     * unfinished attempt of the R300/R4xx module (as savage2d_summary). */
    if (*ready && radeon_kms_host_attempt_retained && radeon_kms_host_attempt_retained()) *reason=DISPLAY_ATTEMPT_RETAINED;
    return true;
}
static void snapshot(struct ciuki_accel_info *out)
{
    memset(out,0,sizeof(*out));
    out->driver=CIUKI_ACCEL_DRIVER_LEGACY_NATIVE;
    out->capabilities=prepared ? engine.ops.capabilities(&engine) : 0;
    out->quarantined=engine.quarantined;
    out->generation=engine.fb.generation;
    out->operations=engine.commands;
    out->idle_waits=engine.waits;
}
extern void radeon3d_desktop_presented(uint32_t) __attribute__((weak));
static void record(void)
{
    if (prepared && radeon3d_boot_diagnostic) radeon3d_boot_diagnostic(&engine,&engine.fb);
    klog("[accel] driver=radeon2d ready=%u quarantined=%u cpu_ready=%u subgroup=%s verified=%x commands=%llu waits=%llu timeouts=%llu reason=%s",
        prepared && engine.active,engine.quarantined,engine.cpu_safe,engine.group ? engine.group->name : "unknown",engine.verified,engine.commands,engine.waits,
        engine.timeouts,engine.quarantined && engine.reason ? engine.reason : decision);
}
static int cursor_test(const struct accel_ops *ops, uint64_t deadline, bool (*cancel)(void *), void *ctx)
{
    struct accel_cursor transparent={0};
    int e=0;
    for (unsigned step=0; step<4 && !e; step++) {
        if (ktime_ticks()>=deadline || (cancel && cancel(ctx))) { e=ktime_ticks()>=deadline ? -ETIMEDOUT : -EINTR; break; }
        if (!step) e=ops->cursor_show(ops->ctx,false);
        else if (step==1) e=ops->cursor_set(ops->ctx,&transparent);
        else if (step==2) e=ops->cursor_move(ops->ctx,0,0);
        else e=ops->cursor_show(ops->ctx,true);
    }
    int hidden=ops->cursor_show(ops->ctx,false);
    return e ? e : hidden;
}
/* fx-kmod K2 (KM3, KM10.5, section 11): RADEON.CKM's exit returns the kernel MMIO windows this
 * load reserved once and kept across stops: the register and cursor windows of start() and the
 * 3D owner's heap window. The settled stop revoked the aliases and released the claims; an
 * unsettled stop is QUARANTINED and never reaches exit, and the guard keeps the windows then. */
extern void radeon3d_module_release(void);
/* KM10.4 step 4.3, KM10.5 step 9: the 3D qualification worker has left and is reaped before
 * anything else (lane unbind's join; never under a guard, so no unload leaves a zombie task). */
extern int radeon3d_probe_join(void);
void radeon2d_module_exit(void)
{
    (void)radeon3d_probe_join();
    if (radeon_kms_host_worker_stop) (void)radeon_kms_host_worker_stop();
    if (!registers && !engine.cursor && reg_claim<0 && cursor_claim<0) {
        resident_heap_destroy(&resident);
        if (register_window) vmm_release_mmio(register_window,register_capacity);
        if (cursor_window) vmm_release_mmio(cursor_window,RADEON_CURSOR_BYTES);
        register_window=cursor_window=0; register_capacity=0;
    }
    radeon3d_module_release();
}
const struct display_driver radeon2d_driver={
    .render3d=&render_family,
    .id="radeon2d", .attempt_files={ATTEMPT_LEAF,"accel-3d-radeon-1002-%04x.cfg","accel-3d-r300kms-1002-%04x.cfg"},.attempt_3d_mask=6u /* fx-r300 round 7 (D23): bits 1 and 2, the R100/R200 probe and the R300/R4xx module */, .name="ATI Radeon R100/R200/R300/R4xx", .matches=matches,
    .match_count=ARRAY_SIZE(matches), .framebuffer_bar=0, .probe=probe, .eligible=eligible,
    .start=start, .fallback=fallback, .attempt_begin=attempt_begin, .attempt_end=attempt_end,
    .attempt_failed=attempt_failed, .quarantine=quarantine, .recoverable=recoverable,.recover=recover,.summary=summary,
    .snapshot=snapshot, .desktop_presented=radeon3d_desktop_presented,.record=record, .cursor_test=cursor_test
};

/* fx-gap61: byte register access for the Linux DRI1 radeon port
 * (RADEON_WRITE8 of CLOCK_CNTL_INDEX in radeon_do_engine_reset); the
 * existing owner's register mapping, never a second claim. */
int radeon_mesa_display_write_byte(unsigned reg, uint8_t value)
{
    if (!registers || !engine.active || engine.quarantined || reg >= register_bytes) return -ENODEV;
    ((volatile uint8_t *)registers)[reg]=value;
    return 0;
}


/* Firmware hand-back after LOST: a new mapping under the native owner's
 * still-active register claim. No module MMIO accessor or engine admission. */
int radeon_kms_display_restore_scratch(void *ctx, const unsigned int scratch[8])
{
    (void)ctx;
    const struct pci_func *p = display_driver_owner();
    const struct resource *r = reg_claim >= 0 ? registry_get((unsigned)reg_claim) : 0;
    if (!scratch || !prepared || !p || p->vendor != 0x1002 || !r ||
        r->type != RES_MMIO || r->state != RS_ACTIVE || r->generation != reg_generation ||
        !r->owner || strncmp(r->owner, "radeon2d", sizeof("radeon2d")) || r->start != (p->bar[2] & ~15u) ||
        r->end - r->start != register_bytes || !safe_range(r->start, register_bytes) ||
        !register_window || register_capacity < register_bytes) return -ENODEV;
    /* Verify the current function still decodes this BAR (the cached
     * inventory alone cannot validate a firmware hand-back lease). */
    uint32_t f = irq_save();
    uint32_t addr = 0x80000000u | (uint32_t)p->bus << 16 | (uint32_t)p->dev << 11 | (uint32_t)p->fn << 8;
    outl(0xcf8, addr);
    uint32_t id = inl(0xcfc);
    outl(0xcf8, addr | 4u);
    uint32_t command = inl(0xcfc);
    outl(0xcf8, addr | 0x18u);
    uint32_t bar = inl(0xcfc);
    irq_restore(f);
    if (id != ((uint32_t)p->device << 16 | p->vendor) || !(command & 2u) ||
        (bar & ~15u) != r->start) return -ENODEV;
    registers = vmm_replace_mmio(register_window, register_capacity, r->start, register_bytes);
    if (!registers) return -EIO;
    for (unsigned i = 0; i < 8; i++) hw_write(0, 0x10u + 4u * i, scratch[i]);
    cpu_write_drain();
    for (unsigned i = 0; i < 8; i++) if (hw_read(0, 0x10u + 4u * i) != scratch[i]) return -EIO;
    return 0;
}
