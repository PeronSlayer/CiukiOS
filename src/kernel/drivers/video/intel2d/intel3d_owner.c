/* Shared gen2 owner. Backing, aperture claim and GTT lifetime belong to the
 * existing 2D adapter; this file never allocates GPU pages or re-probes PCI.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/task.h>
#include <ciuki/display_driver.h>
#include <ciuki/desktop.h>
#include "intel2d.h"
#include "intel3d.h"
#include "../render3d_probe_worker.h"

#define BASELINE_BYTES (4u*12288u)
static struct intel3d_device device;
static struct intel_engine *engine;
static struct render3d_service *consumer;
static struct vfs *marker_vfs;
static bool reported,preparing,marker_fresh;
static struct render3d_extent allocation;

void intel3d_bind_vfs(struct vfs *vfs) { if (vfs) marker_vfs=vfs; }
static bool owns(void *ctx,uint32_t generation,struct render3d_extent heap)
{ (void)ctx; return intel2d_3d_live(generation,heap); }
static int enter(void *ctx,uint32_t generation) { (void)ctx; return fbdev_render3d_enter(generation); }
static void leave(void *ctx) { (void)ctx; fbdev_render3d_leave(); }
static uint64_t now(void *ctx) { (void)ctx; return engine->io.now(engine->io.ctx); }
static int idle(void *ctx,uint64_t deadline) { (void)ctx; return intel_engine_idle(engine,deadline); }
static int read_memory(void *ctx,uint32_t at,void *p,unsigned n)
{ (void)ctx; return intel2d_3d_memory(false,at,p,n); }
static int write_memory(void *ctx,uint32_t at,const void *p,unsigned n)
{ (void)ctx; return intel2d_3d_memory(true,at,(void *)p,n); }
static int submit(void *ctx,const uint32_t *p,unsigned n,uint64_t deadline)
{ (void)ctx; return intel2d_3d_submit(p,n,deadline); }
static void quarantine(void *ctx) { (void)ctx; intel_engine_quarantine(engine,"3d_quarantined"); }
static int selfcheck(void *ctx,uint64_t deadline)
{ (void)ctx; return intel_engine_selfcheck(engine,deadline); }
static void yield_reference(void *ctx) { (void)ctx; kpreempt_point(); }

int intel3d_owner_attach(struct render3d_service *s,const struct render3d_host *host,uint32_t generation)
{
    if (!s || !host || bg.control.active || preparing || marker_fresh || !device.qualified ||
        device.lost || generation!=device.generation || !intel2d_3d_live(generation,device.heap)) return -ENODEV;
    if (consumer) return -EBUSY;
    render3d_init(s,host,generation,intel3d_backend(),&device,device.heap); consumer=s; return 0;
}
void intel3d_owner_detach(struct render3d_service *s,void *arg)
{ if (arg==&device && consumer==s) consumer=0; }
int intel3d_owner_stop(void)
{
    if (preparing || bg.control.active) return -EBUSY;
    device.qualified=device.fullsize_qualified=device.precision_qualified=false;
    if (consumer) {
        int e=render3d_close(consumer);
        /* fx-q3exit: a service quarantined for the boot with nothing in flight
         * (render3d_close_retained) stays retained and never blocks the stop:
         * this owner holds no claim of its own; the 2D stop that follows
         * proves completion (intel_engine_stop, also when quarantined) and
         * restores the GTT, so the next mode set (the desktop, the VESA
         * fallback) is never refused because of a dead 3D service. Anything
         * busy keeps the refusal. */
        if (e && !render3d_close_retained(consumer,e)) return e;
        if (e) consumer->admission=false;
        else consumer=0;
    }
    device.lost=true;
    /* The 2D stop now proves idle, restores GTT and unpins all backing. */
    return 0;
}

struct scratch {
    struct intel3d_probe probe;
    struct render3d_resource hw[R3D_REFS],scalar[R3D_REFS];
};
/* Probe requests/surfaces exceed the class-heap limit. Match the shared
 * owner's page-backed allocator and keep the existing total RAM ceiling. */
static uint32_t probe_resident_bytes;
static void *probe_alloc(size_t bytes)
{
    if (r3d_probe_checkpoint(&bg.control)) return 0;
    if (!bytes || bytes>R3D_RAM_LIMIT-8) return 0;
    uint32_t extent=(uint32_t)bytes+8;
    uint32_t charge=(extent+PAGE_SIZE-1)&~(PAGE_SIZE-1);
    uint32_t backend=intel3d_backend()->resident_bytes;
    if (backend>R3D_RAM_LIMIT-probe_resident_bytes ||
        charge>R3D_RAM_LIMIT-probe_resident_bytes-backend) return 0;
    probe_resident_bytes+=charge;
    uint32_t *p=desktop_buffer_alloc(extent,MM_IO_REQUEST);
    if (!p) { probe_resident_bytes-=charge; return 0; }
    p[0]=extent; p[1]=charge; return p+2;
}
static void probe_free(void *data)
{
    if (!data) return;
    uint32_t *p=(uint32_t *)data-2,charge=p[1];
    desktop_buffer_free(p,p[0],MM_IO_REQUEST);
    probe_resident_bytes-=charge;
}
static void scratch_free(struct scratch *s)
{
    if (!s) return;
    for (unsigned i=0;i<R3D_REFS;i++) { probe_free(s->hw[i].shadow); probe_free(s->scalar[i].shadow); }
    probe_free(s);
}
static struct scratch *scratch_create(enum intel3d_probe_phase phase,struct render3d_request *q)
{
    struct scratch *s=probe_alloc(sizeof(*s)); if (!s) return 0;
    memset(s,0,sizeof(*s)); s->probe.phase=phase; s->probe.request=q;
    unsigned width=phase==INTEL3D_MINIMUM ? 64 : device.mode_width;
    unsigned height=phase==INTEL3D_MINIMUM ? 64 : device.mode_height;
    uint32_t at=device.heap.first,tex=device.heap.first+device.heap.bytes-device.texture_bytes;
    static const enum render3d_kind kinds[]={R3D_COLOR,R3D_D16,R3D_TEXTURE,R3D_LINEAR_COLOR,R3D_TEXTURE};
    for (unsigned i=0;i<R3D_REFS;i++) {
        bool texture=i==2 || i==4;
        struct render3d_resource *r=&s->hw[i];
        *r=(struct render3d_resource){.handle=i+1,.kind=kinds[i],.width=texture ? 16 : width,
            .height=texture ? 16 : height,.format=R3D_ARGB8888,.levels=1,.live=true,.hardware=true};
        r->pitch=r->width*(i==1 ? 2u : 4u); r->bytes=r->pitch*r->height;
        if (texture && phase==INTEL3D_PRECISION) {
            r->levels=5; r->bytes=0;
            for (unsigned level=0,side=16;level<5;level++,side/=2) {
                r->level_offset[level]=r->bytes; r->bytes+=side*side*4;
            }
        }
        r->offset=texture ? tex : at;
        if (intel3d_layout(r)) goto failed;
        if (texture) tex+=r->reserved; else at+=r->reserved;
        if (at>device.heap.first+device.heap.bytes-device.texture_bytes ||
            tex>device.heap.first+device.heap.bytes) goto failed;
        s->scalar[i]=*r; s->scalar[i].hardware=false;
        r->shadow=probe_alloc(r->bytes); s->scalar[i].shadow=probe_alloc(r->bytes);
        if (!r->shadow || !s->scalar[i].shadow) goto failed;
        s->probe.hw[i]=r; s->probe.scalar[i]=&s->scalar[i];
    }
    return s;
failed:
    scratch_free(s); return 0;
}
static int baseline(struct render3d_request *q)
{
    struct render3d_resource resources[4],*refs[R3D_REFS]={0};
    uint32_t pixel=0;
    memset(q,0,sizeof(*q)); q->count=3;
    q->flags=R3D_CLEAR_COLOR|R3D_DEPTH_WRITE|R3D_TEXTURED|R3D_TEXTURE1;
    q->target=1; q->depth=2; q->texture=3; q->texture1=4;
    q->state.sampler[0].combine=q->state.sampler[1].combine=R3D_DECAL;
    for (unsigned i=0;i<3;i++) q->vertices[i]=(struct render3d_vertex){
        (i==1 ? 15 : 1)*65536,(i==2 ? 15 : 1)*65536,16384,65536,0xffffffffu,8192,8192};
    for (unsigned i=0;i<4;i++) {
        resources[i]=(struct render3d_resource){.handle=i+1,.kind=i==0 ? R3D_COLOR : i==1 ? R3D_D16 : R3D_TEXTURE,
            .width=16,.height=16,.pitch=i==1 ? 32 : 64,.bytes=i==1 ? 512 : 1024,.format=R3D_ARGB8888,
            .levels=1,.shadow=&pixel,.live=true,.hardware=true,.offset=allocation.first+i*12288u};
        int e=intel3d_layout(&resources[i]); if (e) return e;
        refs[i==3 ? 4 : i]=&resources[i];
    }
    struct render3d_extent client=device.heap;
    device.heap=allocation;
    int e=intel3d_baseline(&device,q,refs);
    device.heap=client;
    return e;
}

static void qualification(void *arg)
{
    (void)arg;
    bg.control.result=-ENODEV;
    void *memory;
    uint32_t generation;
    if (intel2d_3d_link(&engine,&memory,&allocation,&generation)) return;
    (void)memory; /* backing is accessed only through the shared 2D owner */
    if (allocation.bytes<=BASELINE_BYTES+INTEL3D_TEXTURE_BYTES ||
        bg_prepare(generation)) return;
    preparing=true;
    device=(struct intel3d_device){.qualification=&bg.control,.generation=generation,.pci_device=engine->chip->device,
        .heap={allocation.first+BASELINE_BYTES,allocation.bytes-BASELINE_BYTES},
        .mode_width=engine->fb.width,.mode_height=engine->fb.height,.texture_bytes=INTEL3D_TEXTURE_BYTES,
        .shadow_baseline=true,.io={.owns=owns,.enter=enter,.leave=leave,.now=now,.idle=idle,
            .read=read_memory,.write=write_memory,.submit=submit,.quarantine=quarantine,
            .selfcheck2d=selfcheck,.yield=yield_reference}};
    struct render3d_request *q=probe_alloc(sizeof(*q));
    int e=q ? baseline(q) : -ENOMEM;
    bool previous=false;
    if (!e) {
        e=bg_marker(marker_vfs,"intel3d",0x8086,device.pci_device,0,false,&previous,0);
        marker_fresh=!e && !previous;
        if (previous) e=-EIO;
    }
    for (unsigned phase=0;!e && phase<3;phase++) {
        e=r3d_probe_gate(&bg.control,phase==0 ? "Q1" : phase==1 ? "Q2" : "Q3");
        if (e) break;
        struct scratch *s=scratch_create(phase,q);
        e=s ? intel3d_probe_begin(&device,&s->probe) : -ENOMEM;
        if (!e) {
            do { e=intel3d_probe_step(&device,&s->probe); kpreempt_point(); } while (!e);
            if (e==1) e=0;
        }
        if (s) klog("[3d] driver=intel2d phase=%u result=%d cases=%u samples=%u color_error=%u depth_error=%u first_case=%u resource=%u pixel=%u expected=%08x actual=%08x oracle=%s oracle_mismatches=%u",
            phase,e,s->probe.next,s->probe.samples,s->probe.color_error,s->probe.depth_error,
            s->probe.failed_case,s->probe.failed_resource,s->probe.failed_pixel,s->probe.expected,s->probe.actual,
            intel3d_precision_gate ? "gate" : "diagnostic",s->probe.oracle_mismatches);
        scratch_free(s);
        /* A restored precision refusal keeps only the measured minimum/full
         * subset. Texture capabilities stay zero; engine failures quarantine. */
        if (phase==INTEL3D_PRECISION && !device.lost && !device.refused) e=0;
    }
    probe_free(q);
    if (!e) e=r3d_probe_gate(&bg.control,"Q4");
    if (r3d_probe_check(&bg.control)) e=-ETIMEDOUT;
    if (marker_fresh && !intel2d_3d_live(device.generation,device.heap)) {
        device.lost=true; e=-EIO; /* never clear an attempt after owner loss */
    }
    if (marker_fresh && !device.lost) {
        int clear=bg_marker(marker_vfs,"intel3d",0x8086,device.pci_device,0,true,&previous,0);
        if (!clear) marker_fresh=false; else e=clear;
    }
    if (!e && r3d_probe_check(&bg.control)) e=-ETIMEDOUT;
    if (e || marker_fresh || device.lost) device.qualified=device.fullsize_qualified=device.precision_qualified=false;
    bg.control.result=e;
    /* fx-3dquar: refused = a contained engine failure (2D kept, marker
     * cleared); failed = the 2D owner was charged and the marker kept. */
    klog("[3d] driver=intel2d result=%s error=%d heap=%u bytes=%u minimum=%u fullsize=%u precision=%u marker=%u contained=%u accel2d=%u",
        device.qualified ? "qualified" : device.lost ? "failed" : device.refused ? "refused" : "software",
        e,device.heap.first,device.heap.bytes,
        device.qualified,device.fullsize_qualified,device.precision_qualified,marker_fresh,
        device.contained,engine->active && !engine->quarantined);
    preparing=false; bg_prepared();
}

void intel3d_desktop_presented(uint32_t generation) { bg_presented(generation); }
void intel3d_boot_diagnostic(void)
{
    bg_reap();
    if (reported || preparing || !marker_vfs) return;
    void *memory; uint32_t generation;
    if (intel2d_3d_link(&engine,&memory,&allocation,&generation)) return;
    reported=bg_queue("intel2d",generation,qualification,0,engine->io.now,engine->io.ctx);
}
