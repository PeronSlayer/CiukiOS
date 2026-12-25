/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright 1998-2009 VIA Technologies, Inc. All Rights Reserved.
 * Copyright 2001-2008 S3 Graphics, Inc. All Rights Reserved.
 * Copyright 2009 Jonathan Corbet <corbet@lwn.net>
 * Origin: Linux v6.12 drivers/video/fbdev/via/{via-core.c,chip.h,hw.h}:
 * device IDs, BAR selection and firmware UMA-size decoding.
 * CiukiOS registry/resource/marker glue; no Linux compatibility layer.
 */
#include <ciuki/kernel.h>
#include <ciuki/system_settings.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>
#include <ciuki/timing.h>
#include "../../../fs/vfs.h"
#include "../../../fs/vfs_table_pages.h"
#include "engine.h"
#include "../resident_heap.h"
static struct resident_heap resident;
#include "regs.h"
#include "unichrome3d.h"
#include "via_platform.h"
#include "ddx.h"

#include "../render3d.h"
#include "../accel_recovery.h"
static const struct render3d_family render_family = {
    .status=R3D_UNQUALIFIED, .potential_units=2, .potential_texture_size=512,
    .backend=uc3d_backend
};

static const struct display_match matches[]={
    {0x1106,0x3122,3,255}, {0x1106,0x7205,3,255},
    {0x1106,0x3108,3,255}, {0x1106,0x3118,3,255}
};
static struct uc_engine engine;
static volatile uint8_t *registers;
static void *register_window, *scratch_window;
static uint8_t *scratch_mapping;
static int register_claim=-1, scratch_claim=-1;
static gen_t register_gen, scratch_gen;
static int (*engine_stop)(void *);
static bool blocked, marker_persisted, marker_retained;
static const char *decision="pending";
static struct vfs *render_vfs;
static uint32_t measured_vram;
static struct vfs_table *marker_table; /* lowmem2: NORMAL pages while open (vfs_table_pages.h) */
/* leaves of the SETTINGS folder (system_settings_path; attempt_files grammar) */
#define MARKER_LEAF "via2d.cfg"
#define LEGACY_LEAF "accel.cfg"

bool uc_pci_supported(const struct pci_func *p)
{
    if (!p || p->vendor!=0x1106 || p->class_code!=3 || p->subclass ||
        (p->header_type&127u) || !(p->command&2u)) return false;
    for (unsigned i=0;i<ARRAY_SIZE(matches);i++)
        if (p->device==matches[i].device) return true;
    return false;
}
static const struct pci_func *owner_of(const struct fb_device *fb)
{
    const struct display_driver *table[]={&unichrome_driver};
    const struct pci_func *p=0;
    return display_driver_select(fb,table,1,&p) ? p : 0;
}
static bool physical(uint32_t start, uint32_t bytes, const struct fb_device *fb)
{
    if (start<0x100000 || !bytes || bytes>UINT32_MAX-start) return false;
    uint64_t end=(uint64_t)start+bytes;
    if ((start<bootinfo_get()->kernel_end && end>bootinfo_get()->kernel_start) ||
        (start<(uint64_t)fb->phys+fb->size && end>fb->phys)) return false;
    for (unsigned i=0;i<bootinfo_get()->e820_count;i++) {
        const struct ciuki_e820 *r=&bootinfo_get()->e820[i];
        if (r->type==CBI_E820_RAM && start<r->base+r->length && end>r->base) return false;
    }
    return true;
}
static bool eligible(const struct fb_device *fb)
{
    const char *why;
    if (display_accel_disabled(&why)) { decision=why; return false; }
    if (blocked || engine.quarantined) { decision="session_quarantined"; return false; }
    const struct pci_func *p=owner_of(fb);
    if (!p) { decision="ownership_unproved"; return false; }
    uint32_t base=p->bar[1]&~15u;
    uint64_t aperture_end=(uint64_t)fb->phys+bootinfo_get()->display.vram_bytes;
    if ((p->bar[1]&15u) || (base&(UC_MMIO_BYTES-1)) ||
        aperture_end>UINT32_MAX ||
        (base<aperture_end && (uint64_t)base+UC_MMIO_BYTES>fb->phys) ||
        !physical(base,UC_MMIO_BYTES,fb)) { decision="register_bar_invalid"; return false; }
    if (!fb->mapped || fb->width<8 || fb->height<8 || fb->width>4096 || fb->height>4096 ||
        (fb->bpp!=16 && fb->bpp!=32) || !fb->pitch || (fb->pitch&0xffffc007u)) {
        decision="mode_unsupported"; return false;
    }
    return true;
}

static uint32_t cfg_read(const struct pci_func *p, unsigned reg)
{
#ifdef UC_HOST_TEST
    extern uint32_t uc_test_cfg(const struct pci_func *,unsigned);
    return uc_test_cfg(p,reg);
#else
    /* CF8 address selection is not a PCI configuration write. Preserve it
     * and serialize the pair against every other uniprocessor PCI reader. */
    uint32_t flags=irq_save();
    uint32_t previous=inl(0xcf8);
    outl(0xcf8,0x80000000u | (uint32_t)p->bus<<16 | (uint32_t)p->dev<<11 |
                (uint32_t)p->fn<<8 | (reg&0xfcu));
    uint32_t result=inl(0xcfc);
    outl(0xcf8,previous); irq_restore(flags);
    return result;
#endif
}
static uint32_t uma_size(const struct pci_func *gpu)
{
    uint16_t nb=gpu->device==0x3122 ? 0x3123 : gpu->device==0x7205 ? 0x3205 :
                gpu->device==0x3108 ? 0x3204 : 0x3259;
    const struct pci_func *found=0;
    for (unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if (p && p->vendor==0x1106 && p->device==nb && p->class_code==6 && p->fn==3) {
            if (found) return 0;
            found=p;
        }
    }
    if (!found) return 0;
    uint32_t raw=cfg_read(found,gpu->device==0x3122 || gpu->device==0x7205 ? 0xe0 : 0xa0);
    if (raw==UINT32_MAX) return 0;
    unsigned code=(raw>>12)&7u;
    return code>=4 && code<=6 ? (16u<<20)<<(code-4) : 0;
}
static uint32_t io_read(void *ctx, unsigned reg)
{
    (void)ctx;
#ifdef UC_HOST_TEST
    extern uint32_t uc_test_read(unsigned);
    return uc_test_read(reg);
#else
    return *(volatile uint32_t *)(registers+reg);
#endif
}
static void io_write(void *ctx, unsigned reg, uint32_t value)
{
    (void)ctx;
#ifdef UC_HOST_TEST
    extern void uc_test_write(unsigned,uint32_t);
    uc_test_write(reg,value);
#else
    *(volatile uint32_t *)(registers+reg)=value;
#endif
}
static uint8_t io_indexed(void *ctx, bool sequencer, uint8_t index)
{
    (void)ctx;
#ifdef UC_HOST_TEST
    extern uint8_t uc_test_indexed(bool,uint8_t);
    return uc_test_indexed(sequencer,index);
#else
    /* VGA MMIO aliases avoid claiming global VGA ports. The index is the
     * only write: preserve it so firmware/DOS readers see their old latch. */
    unsigned port=sequencer ? 0x83c4 : 0x83d4;
    uint32_t flags=irq_save();
    uint8_t old=registers[port]; registers[port]=index;
    uint8_t value=registers[port+1]; registers[port]=old;
    irq_restore(flags);
    return value;
#endif
}
static void io_indexed_write(void *ctx, bool sequencer, uint8_t index, uint8_t value)
{
    (void)ctx;
#ifdef UC_HOST_TEST
    extern void uc_test_indexed_write(bool,uint8_t,uint8_t);
    uc_test_indexed_write(sequencer,index,value);
#else
    unsigned port=sequencer ? 0x83c4 : 0x83d4;
    uint32_t flags=irq_save();
    uint8_t old=registers[port]; registers[port]=index;
    registers[port+1]=value; registers[port]=old;
    irq_restore(flags);
#endif
}
static uint64_t io_now(void *ctx)
{
    (void)ctx;
    if (cpu_tsc_available() && ktime_tsc_per_ms()) {
        uint64_t cycles=ktime_cycles();
        return cycles/ktime_tsc_per_ms()*1000+(cycles%ktime_tsc_per_ms())*1000/ktime_tsc_per_ms();
    }
    return ktime_ticks()*1000;
}
static void io_drain(void *ctx) { (void)ctx; framebuffer_write_drain(); }
static bool io_valid(void *ctx)
{
    (void)ctx;
    return registers && registry_valid(register_claim,register_gen) &&
        (!scratch_mapping || registry_valid(scratch_claim,scratch_gen)) && engine.fb &&
        ((engine.retiring && engine.session_away && engine.quarantined && engine.cpu_safe) ||
         registry_valid(engine.fb->handle,engine.generation));
}
static uint8_t input_status(void *ctx)
{
    (void)ctx;
#ifdef UC_HOST_TEST
    return (uint8_t)io_read(NULL,0x83da);
#else
    return registers ? registers[0x83da] : 255;
#endif
}
static const struct uc_io native_io={0,io_read,io_write,io_indexed,io_now,io_drain,io_valid,io_indexed_write,input_status};

static bool release_idle(int handle, gen_t generation)
{
    /* Each claim is independent during pre-I/O rollback. A failed optional
     * scratch map was never submitted to the engine, even if register MMIO
     * is live. Used mappings are revoked only after authoritative stop. */
    if (handle==scratch_claim && generation==scratch_gen) return !scratch_mapping;
    if (handle==register_claim && generation==register_gen) return !registers;
    return false;
}
static int release_claim(int *handle, gen_t generation)
{
    if (*handle<0) return 0;
    const struct resource *r=registry_get((unsigned)*handle);
    int err=!r || r->generation!=generation ? -EINVAL : 0;
    if (!err && r->state==RS_ACTIVE) err=registry_quiesce(*handle,generation,release_idle);
    if (!err) err=registry_release(*handle,generation);
    if (!err) *handle=-1;
    else if (!engine.session_away || (err!=-EBUSY && err!=-EAGAIN && err!=-EINTR))
        registry_quarantine(*handle,generation);
    return err;
}
/* Called only before hardware was touched or by the authoritative successful
 * stop. An uncertain engine retains mappings, leases and its rejecting ops. */
static int release_resources(void)
{
    if (scratch_mapping) vmm_revoke_mmio(scratch_mapping,UC_SCRATCH_BYTES);
    scratch_mapping=0;
    if (registers) vmm_revoke_mmio((void *)registers,UC_MMIO_BYTES);
    registers=0;
    int a=release_claim(&scratch_claim,scratch_gen);
    int b=release_claim(&register_claim,register_gen);
    return a ? a : b;
}
static int claim(uint32_t base, uint32_t bytes, const char *name, gen_t *gen)
{
    int h=registry_claim(RES_MMIO,base,base+bytes,name,false);
    if (h<0) return h;
    const struct resource *r=registry_get((unsigned)h);
    if (!r) { *gen=0; return -EIO; }
    *gen=r->generation;
    int err=registry_activate(h,*gen);
    if (err) { if (registry_release(h,*gen)) registry_quarantine(h,*gen); return err; }
    return h;
}
static uint32_t resident_rows(void *ctx,uint32_t *first)
{
    struct uc_engine *e=ctx;
    if(first)*first=0;
    if(!e->active || e->quarantined)return 0;
    uint32_t begin=0,end=resident_heap_rows(&resident,&begin);
    if(end && uc_ddx_resident_rows(e,begin,end))return 0;
    if(first)*first=begin;
    return end;
}
static uint8_t *resident_cpu(void *ctx,uint32_t *first,uint32_t *end,uint32_t *pitch)
{
    if(!resident_rows(ctx,first))return NULL;
    return resident_heap_cpu(&resident,first,end,pitch);
}
static int resident_release(void *ctx)
{
    if(!resident.initialized || resident.claim<0)return 0;
    struct uc_engine *e=ctx;
    int err=e->ops.sync(ctx);
    if(!err)err=e->ops.flip(ctx,0,true);
    if(!err)err=uc_ddx_resident_rows(e,0,0);
    if(err)return err;
    e->resident_first=e->resident_end=0;
    return resident_heap_release(&resident,e->cpu_safe);
}
static int access_session(struct uc_engine *e,bool resume)
{
    if (e!=&engine || !e->session_away || !e->cpu_safe) return -EBUSY;
    if (!resume) {
        if (resident.mapping) {vmm_revoke_mmio(resident.mapping,resident.bytes);resident.mapping=NULL;}
        return release_resources();
    }
    if (resident.initialized && resident.claim>=0) {
        int error=uc_ddx_session_lookup(e,resident.owner,resident.first*resident.pitch,resident.bytes,
            &resident.claim,&resident.generation);
        if (error) return error;
    }
    const struct pci_func *pci=owner_of(e->fb);
    if (!pci) return -ENODEV;
    uint32_t base=pci->bar[1]&~15u;
    if (register_claim<0) register_claim=claim(base,UC_MMIO_BYTES,"unichrome",&register_gen);
    if (register_claim<0) return register_claim;
    if (!registers) registers=vmm_replace_mmio(register_window,UC_MMIO_BYTES,base,UC_MMIO_BYTES);
    return registers==(volatile uint8_t *)register_window ? 0 : -ENOMEM;
}
static int stop_adapter(void *ctx)
{
    struct uc_engine *s=ctx;
    /* Stop admission before sync/entered stop can yield or refuse. Keep the
     * service and its clients alive until the ordinary stop can finish. */
    if (s->session_away && s->render && s->render->consumer) {
        if (!s->session_admission_held) {
            s->session_admission=s->render->consumer->admission;
            s->session_admission_held=true;
        }
        s->render->consumer->drm_paused=!s->quarantined;
        s->render->consumer->admission=false;
    }
    if (!registers && s->cpu_safe && !s->session_away) return 0;
    /* sync() answers -EAGAIN for every away engine (no register authority
     * after LeaveVT). The retained lifetime's stop proves idle itself and
     * refuses -EIO without it, so an unproven away engine still reaches it. */
    int idle=s->session_away ? 0 : s->ops.sync(ctx);
    if (idle) return idle; /* sync's fault path hides independently */
    if (s->session_away) {
        /* The ordinary engine stop marks permanent loss before the 3D
         * close, so its paused files can take the CPU-only device-loss path. */
        int parked=engine_stop(ctx);
        bool transient=parked==-EBUSY || parked==-EAGAIN || parked==-EINTR;
        if (s->render && s->render->consumer && (!parked || !transient || s->quarantined))
            s->render->consumer->drm_paused=false;
        if (parked && (parked!=-EIO || !s->cpu_safe)) return parked;
    }
    int render_stop=uc3d_owner_stop(s);
    if (render_stop) return render_stop;
    /* The DDX returns its borrowed DRM descriptors before the one master
     * can stop. Its stop hook owns that reverse-order transaction. */
    int err=engine_stop(ctx);
    if (!err) {
        err=release_resources();
        /* A subsequent mode may activate again; same-boot quarantine stays. */
        s->fb=0; s->scratch=0;
    }
    return err;
}
/* Activation after eligibility, the boot attempt marker and the UMA size:
 * the register BAR claim and map, the complete DDX, the pixel probe and the
 * resident heap. fx-chromefin part 14: a separate function so that the
 * end-to-end host test (8 MiB VRAM model; uma_size decodes 16-64 MiB) runs
 * this production activation, resident heap and stop_adapter unchanged. */
static const struct accel_ops *activate(const struct fb_device *fb, const struct pci_func *p, uint32_t size)
{
    uint32_t base=p->bar[1]&~15u;
    register_claim=claim(base,UC_MMIO_BYTES,"unichrome",&register_gen);
    if (register_claim<0) { decision="register_claim_failed"; return 0; }
    if (!register_window) register_window=vmm_reserve_mmio(UC_MMIO_BYTES);
    registers=register_window ? vmm_replace_mmio(register_window,UC_MMIO_BYTES,base,UC_MMIO_BYTES) : 0;
    if (!registers) { release_resources(); decision="register_map_failed"; return 0; }
    measured_vram=size;
    int err=uc_ddx_start(&engine,p,fb,&native_io,registers,size);
    engine.access_session=access_session;
    engine_stop=engine.ops.stop;
    if (engine_stop) engine.ops.stop=stop_adapter;
    if (!err) err=fbdev_accel_probe(fb,uc_ddx_probe,&engine);
    if (err) {
        blocked=true; decision=engine.reason ? engine.reason : "start_failed";
        /* A clean scanout refusal changed only access configuration. Use
         * the sole stop hook to restore it after idle, before releasing the
         * claims. A quarantine or failed proof keeps the rejecting guard. */
        if (!engine.quarantined && engine.cpu_safe && engine.ops.stop && !engine.ops.stop(&engine)) return 0;
        if (engine.touched || !engine.cpu_safe) {
            uc_engine_quarantine(&engine,decision);
            /* fallback keeps this engine, even if idle is proved later. */
        } else release_resources();
        return 0;
    }
    uint32_t resident_limit=size<bootinfo_get()->display.vram_bytes?size:bootinfo_get()->display.vram_bytes;
    if(resident_limit>=65536)resident_limit-=65536; /* firmware cursor/reserved tail */
    resident_heap_init(&resident,fb,resident_limit,engine.resident_max_rows,"unichrome-resident");
    engine.ops.offscreen=resident_rows;engine.ops.offscreen_cpu=resident_cpu;
    engine.ops.resident_release=resident_release;
    decision="none";
    return &engine.ops;
}
static const struct accel_ops *start(const struct fb_device *fb, struct vfs *vfs)
{
    (void)vfs; /* Marker I/O is exclusively in the worker hooks. */
    if (!eligible(fb) || !marker_persisted || marker_retained || registers) return 0;
    const struct pci_func *p=owner_of(fb);
    if (!p) return 0;
    /* A configuration-space read only; the order against the register
     * claim is not observable (an unknown size refuses in uc_ddx_start). */
    return activate(fb,p,uma_size(p));
}
static const struct accel_ops *fallback(void)
{
    if (!registers || !engine.ops.sync) return 0;
    (void)engine.ops.sync(&engine);
    return engine.quarantined && engine.cpu_safe ? NULL : &engine.ops;
}
static void quarantine(const char *why)
{
    blocked=true; decision=why;
    if (registers) uc_engine_quarantine(&engine,why);
    else { engine.quarantined=true; engine.active=false; engine.verified_write=false; engine.reason=why; }
}

static int marker_io(struct vfs *vfs, bool clear, bool *previous)
{
    if (!vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    char marker_file[80], legacy_file[80];
    if (!system_settings_path(marker_file,sizeof(marker_file),"C:",MARKER_LEAF) ||
        !system_settings_path(legacy_file,sizeof(legacy_file),"C:",LEGACY_LEAF)) return -EINVAL;
    int err=vfs_table_open(vfs,&marker_table,2);
    if (err) return err;
    if (!clear) {
        const char *paths[]={legacy_file,marker_file};
        for (unsigned i=0;i<ARRAY_SIZE(paths);i++) {
            struct fat_entry entry;
            err=vfs_stat(marker_table,paths[i],&entry);
            if (!err && entry.size) { *previous=true; goto done; }
            if (err && err!=-FS_ENOENT) goto done;
        }
    }
    if (vfs->volumes[2]->readonly) { err=-FS_EROFS; goto done; }
    int fd=vfs_open(marker_table,marker_file,VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0);
    if (fd<0) { err=fd; goto done; }
    if (clear) err=vfs_truncate(marker_table,fd,0);
    else {
        const struct pci_func *p=owner_of(fbdev_get());
        char text[96];
        int count=ksnprintf(text,sizeof(text),"driver=unichrome\npci=%04x:%04x\nattempt=1\n",
                            p ? p->vendor : 0,p ? p->device : 0);
        size_t wrote=0;
        err=count<0 || (unsigned)count>=sizeof(text) ? -FS_EIO :
            vfs_write(marker_table,fd,text,(size_t)count,&wrote);
        if (!err && wrote!=(size_t)count) err=-FS_EIO;
    }
    if (!err) err=vfs_commit(marker_table,fd);
    int close=vfs_close(marker_table,fd);
    if (!err) err=close;
done:
    vfs_table_close(&marker_table);
    return err;
}
static int attempt_begin(struct vfs *vfs)
{
    render_vfs=vfs;
    marker_persisted=false;
    if (!eligible(fbdev_get())) return -EIO;
    bool previous=false;
    int err=marker_io(vfs,false,&previous);
    if (err || previous) {
        blocked=true; marker_retained=previous;
        decision=previous ? "previous_attempt" : "marker_unavailable";
        return err ? err : -EIO;
    }
    marker_persisted=true;
    return 0;
}
static int attempt_end(struct vfs *vfs)
{
    if (!marker_persisted || marker_retained || engine.quarantined ||
        (registers && !engine.cpu_safe)) return -EIO;
    bool previous=false;
    int err=marker_io(vfs,true,&previous);
    marker_persisted=false;
    if (err) { klog("[accel] diagnostic reason=marker_clear_failed admission=unchanged"); }
    return err;
}
static int attempt_failed(struct vfs *vfs)
{ (void)vfs; blocked=true; marker_persisted=false; return 0; /* retain committed file */ }
/* Only a shared-3D-owner charge earns a bounded fresh production activation.
 * fbdev calls recover only after our stop has proved idle and released access. */
static unsigned recoveries;
static bool recoverable(const char *trigger,const char **why)
{
    (void)trigger;
    /* The owner's failed heap release can charge the same shared engine.
     * Keep that explicit attribution distinct from a 2D idle/lease failure. */
    const char *cause=engine.reason && !strncmp(engine.reason,"render3d_release",sizeof("render3d_release")) ?
        "render3d_release" : "render3d_fault";
    return accel_recovery_allowed(engine.quarantined,engine.reason,cause,
        blocked || marker_retained,recoveries,why);
}
static int recover(const char **why)
{
    if (!recoverable("mode_change",why)) return -EPERM;
    if (!engine.cpu_safe || registers || engine.saved_valid || engine.transport_saved) {
        *why="unproven_stop"; return -EIO;
    }
    recoveries++;
    engine.quarantined=false; engine.active=false; engine.reason=0;
    *why="render3d_fault";
    return 0;
}
static bool summary(bool *ready, bool *used, const char **reason)
{
    *ready=engine.active && !engine.quarantined;
    *used=engine.operations!=0; *reason=engine.quarantined ? engine.reason : decision;
    return true;
}
static void snapshot(struct ciuki_accel_info *out)
{
    memset(out,0,sizeof(*out));
    out->driver=CIUKI_ACCEL_DRIVER_LEGACY_NATIVE;
    out->quarantined=engine.quarantined;
    out->capabilities=engine.ops.capabilities ? engine.ops.capabilities(&engine) : 0;
    out->generation=engine.generation;
    out->operations=engine.operations;
}
static void record(void)
{
    klog("[display] driver=unichrome ready=%u cpu_ready=%u quarantined=%u reason=%s operations=%llu timeouts=%llu",
        engine.active,engine.cpu_safe,engine.quarantined,engine.quarantined ? engine.reason : decision,
        engine.operations,engine.timeouts);
    /* Schedules the background 3D qualification; never runs Q1-Q4 here. */
    uc3d_boot_diagnostic(&engine,engine.fb,render_vfs,measured_vram);
}
static int check_begin(struct vfs *vfs, bool *retained)
{
    if (!(bootinfo_get()->flags&CBI_F_HW_CHECK) || !retained) return -EPERM;
    *retained=false;
    if (!eligible(fbdev_get())) return -EIO;
    int err=marker_io(vfs,false,retained);
    marker_retained=*retained; marker_persisted=!err && !*retained;
    return err;
}
static int selftest(uint64_t deadline, void (*line)(void *,const char *),void *ctx,
                    struct display_selftest_result *out)
{
    *out=(struct display_selftest_result){.first=-1,.restored=true};
    /* No private configuration sweep exists. Actual drawing comparison is
     * the generic native-only DM9 diagnostic, including activation proof. */
    if (ktime_ticks()>=deadline) { out->timeouts=1; return out->error=-ETIMEDOUT; }
    out->tried=1;
    if (!eligible(fbdev_get())) return out->error=-EOPNOTSUPP;
    if (marker_retained) { out->skipped=1; return out->error=-EOPNOTSUPP; }
    out->passed=out->completed=1; out->first=0;
    if (line) line(ctx,"Resource preflight only; native pixels are checked by the generic DM9 comparison");
    return 0;
}
/* fx-kmod K2 (KM3, KM10.5, section 11): UNICHROM.CKM's exit returns the kernel MMIO windows this
 * load reserved once and kept across stops: the register and upload-scratch windows of start()
 * and the 3D owner's UMA heap window. The settled stop revoked the aliases and released the
 * claims; an unsettled stop is QUARANTINED and never reaches exit (the guard keeps them). */
extern void unichrome3d_module_release(void);
/* KM10.4 step 4.3, KM10.5 step 9: the 3D qualification worker has left and is reaped before
 * anything else (lane unbind's join; never under a guard, so no unload leaves a zombie task). */
extern int uc3d_probe_join(void);
void unichrome_module_exit(void)
{
    resident_heap_destroy(&resident);
    (void)uc3d_probe_join();
    if (!registers && !scratch_mapping && register_claim<0 && scratch_claim<0) {
        if (register_window) vmm_release_mmio(register_window,UC_MMIO_BYTES);
        if (scratch_window) vmm_release_mmio(scratch_window,UC_SCRATCH_BYTES);
        register_window=scratch_window=0;
    }
    unichrome3d_module_release();
    uc_ddx_module_release();
}
const struct display_driver unichrome_driver={
    .render3d=&render_family,
    .id="unichrome",.attempt_files={LEGACY_LEAF,MARKER_LEAF,
        "accel-3d-unichrome-1106-%04x.cfg"},.attempt_3d_mask=1u<<2,.name="VIA UniChrome / UniChrome Pro",.matches=matches,
    .match_count=ARRAY_SIZE(matches),.framebuffer_bar=0,.probe=uc_pci_supported,.eligible=eligible,
    .start=start,.fallback=fallback,.attempt_begin=attempt_begin,.attempt_end=attempt_end,
    .attempt_failed=attempt_failed,.quarantine=quarantine,.recoverable=recoverable,.recover=recover,.summary=summary,.snapshot=snapshot,
    .record=record,.desktop_presented=uc3d_desktop_presented,.check_begin=check_begin,.selftest=selftest
};
