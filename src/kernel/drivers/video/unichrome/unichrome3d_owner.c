/* One registry owner shared with the existing 2D driver. No PCI probing,
 * UMA programming, scanout mapping, DMA or independent engine activation.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include "unichrome3d.h"
static struct uc3d_device device;
static volatile uint8_t *mapping;
static void *window;
static uint32_t capacity;
static int heap_claim=-1;
static gen_t claim_generation;
static bool reported,marker_fresh;
static uint32_t memory_read(void *ctx,uint32_t off,unsigned bytes)
{
    (void)ctx;
    volatile uint8_t *p=mapping+off-device.heap.first;
    return bytes==2 ? *(volatile uint16_t *)p : *(volatile uint32_t *)p;
}
static void memory_write(void *ctx,uint32_t off,uint32_t value,unsigned bytes)
{
    (void)ctx;
    volatile uint8_t *p=mapping+off-device.heap.first;
    if (bytes==2) *(volatile uint16_t *)p=(uint16_t)value;
    else *(volatile uint32_t *)p=value;
}
static bool memory_valid(void *ctx)
{ (void)ctx; return mapping && registry_valid(heap_claim,claim_generation); }
static int enter(void *ctx,uint32_t generation)
{ return memory_valid(ctx) ? fbdev_render3d_enter(generation) : -ENODEV; }
static void leave(void *ctx) { (void)ctx; fbdev_render3d_leave(); }
static void *allocate(void *ctx,size_t bytes) { (void)ctx; return kmalloc(bytes); }
static void release(void *ctx,void *p) { (void)ctx; kfree(p); }
static uint64_t clock_us(void *ctx)
{ (void)ctx; return device.engine->io.now(device.engine->io.ctx); }
static void probe_record(void *ctx,unsigned stage,unsigned phase,unsigned width,unsigned height,uint64_t elapsed,int err)
{
    (void)ctx;
    klog("[3d] probe driver=unichrome phase=Q%u scene=%u width=%u height=%u elapsed_us=%llu error=%d samples=%u channel_error=%u depth_error=%u",
        stage,phase,width,height,elapsed,err,device.samples,device.channel_error,device.depth_error);
}
static void lost(void *ctx)
{
    (void)ctx;
    if (heap_claim>=0) registry_quarantine(heap_claim,claim_generation);
}
static bool release_proof(int handle,gen_t generation)
{
    if (handle!=heap_claim || generation!=claim_generation || !device.engine->cpu_safe || device.locked || device.lost) return false;
    if (mapping) vmm_revoke_mmio((void *)mapping,device.heap.bytes);
    mapping=0; return true;
}
static int release_heap(void)
{
    if (heap_claim<0) return 0;
    int err=registry_quiesce(heap_claim,claim_generation,release_proof);
    if (!err) err=registry_release(heap_claim,claim_generation);
    if (err) registry_quarantine(heap_claim,claim_generation);
    else heap_claim=-1;
    return err;
}
int uc3d_owner_stop(struct uc_engine *engine)
{
    if (device.engine!=engine) return 0;
    device.qualified=device.fullsize_qualified=device.perspective_qualified=false;
    if (device.consumer) {
        int err=render3d_close(device.consumer); if (err) return err;
        device.consumer=0;
    }
    if (device.lost || !engine->cpu_safe || engine->quarantined) return -EIO;
    return release_heap();
}
int uc3d_owner_attach(struct render3d_service *s,const struct render3d_host *host,uint32_t generation)
{
    if (!uc3d_backend()->qualified(&device,generation) || marker_fresh || !mapping ||
        !registry_valid(heap_claim,claim_generation)) return -ENODEV;
    if (device.consumer) return -EBUSY;
    render3d_init(s,host,generation,uc3d_backend(),&device,device.heap);
    device.consumer=s; return 0;
}
static bool token(void)
{
    for (unsigned i=0;i<sizeof(g_boot.options) && g_boot.options[i];) {
        unsigned first=i;
        while (i<sizeof(g_boot.options) && g_boot.options[i] && g_boot.options[i]!=' ' &&
            g_boot.options[i]!='\t' && g_boot.options[i]!='\n' && g_boot.options[i]!='\r') i++;
        if (i-first==8 && !memcmp(g_boot.options+first,"3d=probe",8)) return true;
        if (i<sizeof(g_boot.options) && g_boot.options[i]) i++;
    }
    return false;
}
static bool safe(uint32_t first,uint32_t bytes)
{
    if (first<0x100000 || !bytes || first>UINT32_MAX-bytes ||
        (first<g_boot.kernel_end && (uint64_t)first+bytes>g_boot.kernel_start)) return false;
    for (unsigned i=0;i<g_boot.e820_count;i++) {
        const struct ciuki_e820 *m=&g_boot.e820[i];
        if (m->type==CBI_E820_RAM && first<m->base+m->length && (uint64_t)first+bytes>m->base) return false;
    }
    return true;
}
static int plan(const struct uc_engine *engine,const struct fb_device *fb,uint32_t measured,struct render3d_extent *heap)
{
    struct registry_inventory_copy inventory;
    registry_inventory(&inventory);
    if (inventory.truncated) return -ENOMEM;
    struct render3d_extent reserved[64];
    unsigned count=0;
    uint32_t end=measured<g_boot.display.vram_bytes ? measured : g_boot.display.vram_bytes;
    if (end<65536 || fb->phys>UINT32_MAX-end || !safe(fb->phys,end)) return -EINVAL;
    reserved[count++]=(struct render3d_extent){0,fb->size};
    reserved[count++]=(struct render3d_extent){end-65536,65536};
    if (engine->scratch) reserved[count++]=(struct render3d_extent){engine->scratch_offset,4096};
    for (unsigned i=0;i<inventory.resource_count;i++) {
        const struct resource *r=&inventory.resources[i];
        if (r->type!=RES_MMIO || r->state==RS_RELEASED || r->start>=fb->phys+end || r->end<=fb->phys) continue;
        if (count==ARRAY_SIZE(reserved)) return -ENOMEM;
        uint32_t first=r->start>fb->phys ? r->start-fb->phys : 0;
        uint32_t last=r->end<fb->phys+end ? r->end-fb->phys : end;
        reserved[count++]=(struct render3d_extent){first,last-first};
    }
    uint32_t color=(fb->width*4+31)&~31u,depth=(fb->width*2+31)&~31u;
    uint32_t required=((2*color+depth)*fb->height+4095u)&~4095u;
    required+=3*8192+2u*1024*1024;
    return uc3d_heap_candidate(measured,g_boot.display.vram_bytes,reserved,count,required,heap);
}
void uc3d_boot_diagnostic(struct uc_engine *engine,const struct fb_device *fb,struct vfs *vfs,uint32_t measured)
{
    if (reported || !token()) return;
    reported=true;
    const struct pci_func *pci=display_driver_owner();
    const char *reason="preflight";
    struct render3d_extent heap={0};
    int err=!engine || !uc3d_framebuffer_format(fb) || !engine->active || engine->quarantined ||
        !engine->cpu_safe || !pci || !uc3d_chip_class(pci->vendor,pci->device) || fb->width>1024 || fb->height>1024 ?
        -ENODEV : plan(engine,fb,measured,&heap);
    bool pinned=false;
    if (!err) { err=fbdev_render3d_prepare(fb->generation); pinned=!err; reason="presenter_pin"; }
    if (!err) {
        device=(struct uc3d_device){.engine=engine,.heap=heap,.generation=fb->generation,
            .mode_width=fb->width,.mode_height=fb->height,.texture_bytes=2u*1024*1024,
            .memory={0,memory_read,memory_write,enter,leave,memory_valid},.lost_notify=lost,.probe_record=probe_record};
        heap_claim=registry_claim(RES_MMIO,fb->phys+heap.first,fb->phys+heap.first+heap.bytes,"unichrome-3d",false);
        reason="heap_claim";
        if (heap_claim<0) err=heap_claim;
        else {
            const struct resource *r=registry_get(heap_claim);
            if (!r) err=-EIO;
            else { claim_generation=r->generation; err=registry_activate(heap_claim,claim_generation); }
        }
        if (!err) {
            reason="heap_mapping";
            if (window && capacity<heap.bytes) err=-ENOMEM;
            if (!window) { capacity=heap.bytes; window=vmm_reserve_mmio(capacity); }
            if (!err) mapping=window ? vmm_replace_mmio(window,capacity,fb->phys+heap.first,heap.bytes) : 0;
            if (!mapping) err=-ENOMEM;
        }
    }
    if (!err) {
        bool previous=false;
        err=display_attempt_marker(vfs,"3d-unichrome",pci->vendor,pci->device,0,false,&previous,0);
        if (previous) err=-EACCES;
        marker_fresh=!err; reason=previous ? "retained_marker" : "marker_begin";
    }
    if (!err) {
        const struct render3d_host host={0,allocate,release,clock_us,0};
        klog("[3d] probe driver=unichrome phase=armed pci=%04x:%04x revision=%u measured=%u firmware=%u heap_first=%u heap_bytes=%u marker=durable",
            pci->vendor,pci->device,pci->revision,measured,g_boot.display.vram_bytes,heap.first,heap.bytes);
        err=uc3d_probe(&device,&host); reason="Q1_Q4";
    }
    if (marker_fresh && !device.lost) {
        int clear=display_attempt_marker(vfs,"3d-unichrome",pci->vendor,pci->device,0,true,0,0);
        if (clear) { err=clear; reason="marker_clear"; device.qualified=false; }
        else marker_fresh=false;
    }
    if (err && device.engine && !device.lost) {
        device.qualified=false;
        if (release_heap()) { device.lost=true; uc_engine_quarantine(engine,"render3d_release"); }
    }
    if (pinned) fbdev_render3d_prepared();
    klog("[3d] precision driver=unichrome phase=%u samples=%u delta_q16=4096 channel_tolerance=2 depth_tolerance=1 filter_levels0=%u filter_levels1=%u",
        device.precision_phase,device.samples,device.filter_levels[0],device.filter_levels[1]);
    klog("[3d] probe driver=unichrome result=%s reason=%s error=%d phase=%u precision_phase=%u samples=%u channel_error=%u depth_error=%u expected=%08x actual=%08x guard=%u packets=%llu triangles=%llu copies=%llu marker=%s",
        !err ? "qualified" : device.lost ? "quarantined" : "refused",reason,err,device.failed_phase,device.precision_phase,
        device.samples,device.channel_error,device.depth_error,device.expected,device.actual,device.guard_offset,
        device.packets,device.triangles,device.copies,marker_fresh ? "retained" : "clear");
}
