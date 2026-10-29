/* Production owner/registry/marker lifecycle to fake silicon. No filesystem
 * writes or real devices; the register engine is independently decoded.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include "unichrome3d_fake.h"
#include "../../src/kernel/drivers/video/unichrome/unichrome3d_owner.c"
struct ciuki_boot_info g_boot;
static struct pci_func pci={.vendor=0x1106,.device=0x3122,.command=2,.class_code=3};
static struct resource resource;
static unsigned claims,releases,quarantines,maps,revokes,begins,clears,pins,unpins;
static bool retained,marker_error,clear_error,mapping_error,activation_error,inventory_truncated;
const struct pci_func *display_driver_owner(void) { return &pci; }
void klog(const char *format,...) { (void)format; }
void *kmalloc(size_t bytes) { return uc_alloc(&uc_fake,bytes); }
void kfree(void *p) { uc_free(&uc_fake,p); }
int fbdev_render3d_enter(uint32_t generation) { return uc_lock(&uc_fake,generation); }
void fbdev_render3d_leave(void) { uc_unlock(&uc_fake); }
int fbdev_render3d_prepare(uint32_t generation) { assert(generation==42);pins++;return 0; }
void fbdev_render3d_prepared(void) { unpins++; }
void registry_inventory(struct registry_inventory_copy *out)
{
    *out=(struct registry_inventory_copy){.resource_count=1,.truncated=inventory_truncated};
    out->resources[0]=(struct resource){.type=RES_MMIO,.start=uc_framebuffer.phys,
        .end=uc_framebuffer.phys+0x100000,.state=RS_ACTIVE};
}
int registry_claim(enum res_type type,uint32_t start,uint32_t end,const char *owner,bool share)
{
    assert(!claims && type==RES_MMIO && !share && !strcmp(owner,"unichrome-3d"));
    assert(start>=uc_framebuffer.phys+0x100000 && end<=uc_framebuffer.phys+(16u<<20)-65536);
    resource=(struct resource){.type=type,.start=start,.end=end,.generation=23,.state=RS_CLAIMED};
    claims++;return 5;
}
const struct resource *registry_get(unsigned h) { assert(h==5);return &resource; }
bool registry_valid(int h,gen_t generation)
{ return h==5 && generation==23 && resource.state==RS_ACTIVE; }
int registry_activate(int h,gen_t generation)
{ assert(h==5 && generation==23); if (activation_error) return -EIO; resource.state=RS_ACTIVE;return 0; }
int registry_quarantine(int h,gen_t generation)
{ assert(h==5 && generation==23);quarantines++;resource.state=RS_QUARANTINED;return 0; }
int registry_quiesce(int h,gen_t generation,registry_idle_proof_fn proof)
{
    assert(h==5 && generation==23);
    if (resource.state!=RS_ACTIVE || !proof(h,generation)) return -EIO;
    resource.state=RS_QUIESCING;return 0;
}
int registry_release(int h,gen_t generation)
{ assert(h==5 && generation==23 && resource.state==RS_QUIESCING);resource.state=RS_RELEASED;releases++;return 0; }
void *vmm_reserve_mmio(uint32_t bytes) { assert(bytes<=uc_fake.heap.bytes);return uc_fake.ram; }
void *vmm_replace_mmio(void *address,uint32_t reserved,uint32_t physical,uint32_t bytes)
{
    assert(address==uc_fake.ram && bytes<=reserved && physical==resource.start && bytes==resource.end-resource.start);
    maps++; uc_fake.heap=(struct render3d_extent){physical-uc_framebuffer.phys,bytes};
    return mapping_error ? 0 : uc_fake.ram;
}
void vmm_revoke_mmio(void *address,uint32_t bytes)
{ assert(address==uc_fake.ram && bytes==resource.end-resource.start && uc_engine.cpu_safe);revokes++; }
int display_attempt_marker(struct vfs *vfs,const char *id,uint16_t vendor,uint16_t chip,
                           const char *legacy,bool clear,bool *previous,const char *diagnostic)
{
    assert(vfs && !strcmp(id,"3d-unichrome") && vendor==0x1106 && chip==0x3122 && !legacy && !diagnostic);
    if (clear) { assert(marker_fresh && !device.lost && uc_engine.cpu_safe);clears++;return clear_error ? -EIO : 0; }
    assert(!uc_fake.writes && !uc_fake.memory_writes);
    begins++; *previous=retained; return marker_error ? -EIO : 0;
}
static void reset(void)
{
    uc_prepare(64,64);uc_framebuffer.present=true;uc_framebuffer.phys=0x80000000;uc_framebuffer.size=64*64*4;
    g_boot=(struct ciuki_boot_info){0};g_boot.display.vram_bytes=16u<<20;memcpy(g_boot.options,"3d=probe",9);
    device=(struct uc3d_device){0}; mapping=window=0;capacity=0;heap_claim=-1;claim_generation=0;reported=marker_fresh=false;
    claims=releases=quarantines=maps=revokes=begins=clears=pins=unpins=0;
    retained=marker_error=clear_error=mapping_error=activation_error=inventory_truncated=false;
}
static void run(void) { uc3d_boot_diagnostic(&uc_engine,&uc_framebuffer,(struct vfs *)1,16u<<20); }
int main(void)
{
    reset();g_boot.options[0]=0;run();assert(!claims && !begins && !uc_fake.writes);uc_finish();
    for (unsigned fault=0;fault<9;fault++) {
        reset();
        if (fault==1) retained=true;
        if (fault==2) marker_error=true;
        if (fault==3) mapping_error=true;
        if (fault==4) activation_error=true;
        if (fault==5) inventory_truncated=true;
        if (fault==6) uc_fake.budget_jump=true;
        if (fault==7) uc_fake.corrupt_guard=true;
        if (fault==8) clear_error=true;
        run();assert(pins==unpins);
        if (!fault) {
            assert(device.qualified && claims==1 && maps==1 && begins==1 && clears==1 && !marker_fresh);
            struct render3d_service *s=malloc(sizeof(*s));assert(s);
            const struct render3d_host host={&uc_fake,uc_alloc,uc_free,uc_clock,0};
            assert(!uc3d_owner_attach(s,&host,42));
            assert(uc3d_owner_attach(s,&host,42)==-EBUSY && uc3d_owner_attach(s,&host,43)==-ENODEV);
            assert(!uc3d_owner_stop(&uc_engine) && releases==1 && revokes==1 && !mapping);
            assert(!uc3d_backend()->qualified(&device,42));free(s);
        } else if (fault==7) {
            assert(device.lost && marker_fresh && !clears && !releases && !revokes && quarantines);
            assert(uc3d_owner_stop(&uc_engine)==-EIO);
        } else {
            assert(!device.qualified);
            if (fault<6) assert(!uc_fake.writes && !uc_fake.memory_writes);
            if (fault==6) assert(!device.lost && clears==1 && !marker_fresh && releases==1);
            if (fault==8) assert(marker_fresh && !uc_engine.quarantined && releases==1);
        }
        uc_finish();
    }
    puts("PASS VIA production owner: token and measured reservation gates, durable/retained markers, claim/map failures, clean budget restoration, quarantine retention, shared attachment, generation revocation and orderly stop");
    return 0;
}
