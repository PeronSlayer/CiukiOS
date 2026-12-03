/* Production 3D owner against the real keyed-marker implementation and the
 * unchanged committed/cache VFS fixture. Each variant is a separate boot.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main old_marker_main
#define klog old_marker_log
#include "display_attempt_test.c"
#undef klog
#undef main
#include <stdlib.h>
#include <ciuki/mm.h>
#include "matrox3d_model.h"
#define THREE_KEY "C:/system/settings/accel-3d-matrox-102b-0525.cfg"
struct ciuki_boot_info g_boot;
static struct pci_func pci3={.vendor=0x102b,.device=0x0525,.revision=1,.command=3,.class_code=3,
    .bar={0xe0000000,0xd0000000,0}};
static struct fb_device fb3={.width=1024,.height=768,.pitch=4096,.size=3145728,
    .phys=0xe0000000,.bpp=32,.present=true,.generation=42};
static struct matrox_engine engine3;
static struct resource claims3[1];
static unsigned marker_notes3;
static unsigned variant3, claimed3, released3, quarantined3, locked3, logs3;
static bool prepared3,deny_claim3;
static unsigned claim_cycles3;
static void *allocations3[64];
static unsigned allocations_count3, reserves3;
static uint32_t page_sizes3[64],page_bytes3;
static unsigned page_attempts3;
static void bgqual_observe(const char *line);
static char result3[512];
void klog(const char *fmt,...)
{
    assert(!locked3); logs3++;
    char line[512]; va_list ap; va_start(ap,fmt); vsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
    bgqual_observe(line);
    if (strstr(line,"[3d] diagnostic ")) marker_notes3++;
    if (strstr(line,"[3d] probe result=")) strcpy(result3,line);
    if (getenv("CIUKI_TEST_TRACE")) fprintf(stderr,"%s\n",line);
    assert(strstr(line,"[3d] probe") || strstr(line,"[3d] fullsize") || strstr(line,"[3d] precision") || strstr(line,"[accel] retry ") || strstr(line,"[3d] diagnostic "));
}
static void *backing_alloc3(size_t bytes)
{
    assert(!locked3);
    if (variant3==9 && allocations_count3==2) return 0;
    void *p=calloc(1,bytes); assert(p && allocations_count3<64);
    allocations3[allocations_count3++]=p; return p;
}
void *(kmalloc)(size_t bytes)
{ return bytes>KHEAP_MAX_REQUEST ? 0 : backing_alloc3(bytes); }
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner)
{
    assert(bytes && owner==MM_IO_REQUEST);
    if (variant3==17 && !page_attempts3++) return 0;
    void *p=backing_alloc3(bytes);
    if (p) {
        page_sizes3[allocations_count3-1]=bytes;
        page_bytes3+=(bytes+PAGE_SIZE-1)&~(PAGE_SIZE-1);
        assert(page_bytes3+matrox3d_backend()->resident_bytes<=R3D_RAM_LIMIT);
    }
    return p;
}
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner)
{
    assert(!locked3 && p && owner==MM_IO_REQUEST);
    for (unsigned i=0;i<allocations_count3;i++) if (allocations3[i]==p) {
        assert(page_sizes3[i]==bytes);
        page_sizes3[i]=0; page_bytes3-=(bytes+PAGE_SIZE-1)&~(PAGE_SIZE-1);
        allocations3[i]=0; free(p); return;
    }
    assert(0);
}
void kfree(void *p)
{
    assert(!locked3);
    for (unsigned i=0;i<allocations_count3;i++) if (allocations3[i]==p) { assert(!page_sizes3[i]); allocations3[i]=0; free(p); return; }
    assert(!p);
}
const struct pci_func *display_driver_owner(void) { return &pci3; }
const struct display_driver *display_driver_bound(void)
{
    static const struct render3d_family family={.status=R3D_UNQUALIFIED,.backend=matrox3d_backend};
    static const struct display_driver driver={.render3d=&family}; return &driver;
}
const struct fb_device *fbdev_get(void) { return &fb3; }
uint32_t pmm_free_count(void) { return 10000; }
uint32_t pmm_total_usable(void) { return 20000; }
/* fx-q3exit round 2: registry.c's f3-43 takeover, as render3d_lease.h uses it
 * for a lost device's quarantined claims: the offer quarantines and runs the
 * owner's proof; only the named successor's exact-range claim consumes it,
 * in the same slot with a fresh generation. */
static const char *offered3[1];
static unsigned offers3,takeovers3;
int registry_offer_takeover(int h,gen_t generation,const char *successor,registry_idle_proof_fn proof)
{
    assert(!locked3 && h>=0 && (unsigned)h<claimed3 && generation==claims3[h].generation &&
        claims3[h].state!=RS_RELEASED && successor && !strcmp(successor,"matrox-3d") && proof);
    if (claims3[h].state!=RS_QUARANTINED) { claims3[h].state=RS_QUARANTINED; quarantined3++; }
    offered3[h]=0;
    if (!proof(h,generation)) return -EFAULT;
    offered3[h]=successor; offers3++; return 0;
}
int registry_claim(enum res_type type,uint32_t first,uint32_t end,const char *owner,bool share)
{
    for (unsigned i=0;i<claimed3;i++)
        if (claims3[i].state==RS_QUARANTINED && offered3[i] && !strcmp(offered3[i],owner) && !share &&
            claims3[i].start==first && claims3[i].end==end) {
            offered3[i]=0; takeovers3++; claims3[i].generation+=100; claims3[i].state=RS_CLAIMED; return (int)i;
        }
    assert(!locked3 && prepared3 && type==RES_MMIO && !share && !strcmp(owner,"matrox-3d"));
    if(deny_claim3)return -EBUSY;
    if(claimed3 && claims3[0].state==RS_RELEASED) {
        assert(claims3[0].start==first && claims3[0].end==end);
        claims3[0].generation+=100;claims3[0].state=RS_CLAIMED;claim_cycles3++;return 0;
    }
    assert(claimed3<1);claim_cycles3++;
    assert(first>=0xe0300000 && end==0xe0fff000);
    unsigned i=claimed3++;
    claims3[i]=(struct resource){.type=type,.start=first,.end=end,.owner=owner,.generation=7+i,.state=RS_CLAIMED};
    return (int)i;
}
const struct resource *registry_get(unsigned i) { assert(i<claimed3); return &claims3[i]; }
void registry_inventory(struct registry_inventory_copy *out)
{
    memset(out,0,sizeof(*out));
    if (variant3==12) {
        out->resource_count=1;
        out->resources[0]=(struct resource){.type=RES_MMIO,.start=0xe0301000,.end=0xe0fff000,.state=RS_QUARANTINED};
    }
    if (variant3==13) out->truncated=true;
}
int registry_activate(int h,gen_t generation)
{
    assert(!locked3 && h>=0 && (unsigned)h<claimed3 && generation==claims3[h].generation && claims3[h].state==RS_CLAIMED);
    claims3[h].state=RS_ACTIVE; return 0;
}
int registry_quiesce(int h,gen_t generation,registry_idle_proof_fn proof)
{
    assert(!locked3 && h>=0 && (unsigned)h<claimed3 && generation==claims3[h].generation && claims3[h].state==RS_ACTIVE);
    claims3[h].state=RS_QUIESCING; return proof(h,generation) ? 0 : -EIO;
}
int registry_release(int h,uint32_t generation)
{
    assert(!locked3 && h>=0 && (unsigned)h<claimed3 && generation==claims3[h].generation &&
        (claims3[h].state==RS_QUIESCING || claims3[h].state==RS_CLAIMED));
    claims3[h].state=RS_RELEASED; released3++; return 0;
}
int registry_quarantine(int h,gen_t generation)
{
    assert(h>=0 && (unsigned)h<claimed3 && generation==claims3[h].generation);
    claims3[h].state=RS_QUARANTINED; quarantined3++; offered3[h]=0; return 0;
}
void *vmm_reserve_mmio(uint32_t bytes) { reserves3++; return backing_alloc3(bytes); }
void *vmm_replace_mmio(void *p,uint32_t capacity,uint32_t phys,uint32_t bytes)
{
    assert(!locked3 && capacity>=bytes && (phys==0xe0300000));
    if (variant3==4) return 0;
    model.ram=p; model.first=phys-0xe0000000; model.bytes=bytes; return p;
}
void vmm_revoke_mmio(void *p,uint32_t bytes) { assert(!locked3 && p && bytes); }
/* fx-kmod K2 (KM10.5): MATROX.CKM's exit gives the 3D owner's heap window back (matrox3d_module_release). */
static unsigned window_releases3;
void vmm_release_mmio(void *p,uint32_t bytes) { assert(!locked3 && p && bytes); window_releases3++; }
void matrox3d_module_release(void);
int fbdev_render3d_prepare(uint32_t generation)
{ assert(!locked3 && !prepared3 && generation==42); prepared3=true; return 0; }
void fbdev_render3d_prepared(void) { assert(!locked3 && prepared3); prepared3=false; }
int fbdev_render3d_enter(uint32_t generation)
{
    assert(!locked3 && (prepared3 || (claimed3 && claims3[0].state==RS_ACTIVE)) && generation==42 && !opened && !table_open);
    if (variant3==6) return -EBUSY;
    if (variant3==7) model.dead=true; /* fault after the durable BEGIN */
    locked3=1; model.locks=1; return 0;
}
void fbdev_render3d_leave(void) { assert(locked3); locked3=0; model.locks=0; }
/* fx-legacydrm round 6: matrox3d_owner.c's park/resume ops reach these. This
 * fixture's owner paths (qualification, render3d requests) never park a claim:
 * no Mesa client and no retained ring here (mesa_mga_owner_test.c covers
 * them), so any call is a failure (fx-xddxinteg round 3: the fixture linked
 * again). */
void fbdev_render3d_park_screen(bool clear) { (void)clear; assert(!"park_screen without a Mesa ring"); }
void fbdev_render3d_park(void) { assert(!"park without a Mesa ring"); }
int fbdev_render3d_resume(uint32_t generation) { (void)generation; assert(!"resume without a Mesa ring"); return -EIO; }
/* Runtime resource arrays use the host allocation service, not the small kernel heap ceiling. */
static void *attach_alloc(void *ctx,size_t bytes) { (void)ctx; return backing_alloc3(bytes); }
static void attach_free(void *ctx,void *p) { (void)ctx; kfree(p); }
static uint64_t attach_now(void *ctx) { (void)ctx; return model.time; }
#define BGQUAL_CLOCK model.time
#define BGQUAL_LOCKED locked3
#define BGQUAL_WRITES model.writes
#include "render3d_bgqual_fixture.h"
extern void matrox3d_desktop_presented(uint32_t);
int main(int argc,char **argv)
{
    assert(argc==2); variant3=(unsigned)atoi(argv[1]); reset();
    matrox3d_precision_gate=true; /* fx-trust-hw: the variants test the oracle */
    g_boot.display.vram_bytes=16*1024*1024;
    strcpy(g_boot.options,variant3==0 ? "x3d=probe 3d=probeX" : "3d=probe");
    memset(&model,0,sizeof(model)); model.credits=model.capacity=16;
    model.no_draw=variant3!=16 && variant3!=18; /* numerical refusal, or positive full boot (fx-q3exit: 18 as 16) */
    engine3=model_engine(); engine3.cursor_offset=0xfff000;
    if (variant3==15) model.dead=true; /* preflight refusal, no attempt */
    if (variant3==1) engine3.cursor_offset=0x301000;
    if (variant3==2) put(THREE_KEY,"accel=attempt\n");
    if (variant3==5) fail_step=5; /* commit cut */
    if (variant3==11) fail_step=6; /* committed BEGIN, failed close */
    if (variant3==14) volume.readonly=true;
    if (variant3==8) pci3.bar[0]|=4; /* unsupported 64-bit BAR, no sizing */
    if (variant3!=3) matrox3d_bind_vfs(&storage);
    matrox3d_boot_diagnostic(&engine3,&fb3);
    bgqual_drain(matrox3d_desktop_presented,42);
    unsigned previous_logs=logs3; matrox3d_boot_diagnostic(&engine3,&fb3); assert(logs3==previous_logs);
    assert(!locked3 && !prepared3);
    if (bgqual_test) {
        assert(!strcmp(bgqual_test,"stale") || bgqual_jumped);
        assert(!quarantined3 && !engine3.quarantined && !page_bytes3 && !size_of(THREE_KEY));
        assert(bgqual_jumped ? claimed3==1 && released3==1 && commits==2 : !claimed3 && !commits);
        for (unsigned i=0;i<allocations_count3;i++) free(allocations3[i]);
        printf("PASS background owner matrox3d_owner_test.c %s restored and refused\n",bgqual_test);
        return 0;
    }
    if (variant3==16) {
        static struct render3d_service attached,second;
        const struct render3d_host host={0,attach_alloc,attach_free,attach_now,0};
        assert(!size_of(THREE_KEY) && commits==2 && released3==1 && !quarantined3);
        assert(claim_cycles3==1 && claims3[0].state==RS_RELEASED); /* probe returned idle VRAM */
        matrox3d_module_release();assert(!window_releases3); /* cached generation keeps only its window */
        assert(matrox3d_owner_attach(&attached,&host,43)==-ENODEV);
        assert(!render3d_native_init(&attached,&host));
        struct ciuki_r3d_caps caps; render3d_backend_caps(&attached,&caps);
        assert(caps.max_width==1024 && caps.max_height==768 && caps.max_texture_size==256);
        assert(caps.sampling_features&CIUKI_R3D_PROJECTIVE_BILINEAR);
        assert(matrox3d_owner_attach(&second,&host,42)==-EBUSY);
        assert(claim_cycles3==1 && released3==1); /* attachment and caps are metadata only */
        fb3.generation++;assert(attached.backend->reserve(attached.device)==-ENODEV);fb3.generation--;
        assert(claim_cycles3==1 && released3==1 && !prepared3);
        deny_claim3=true;uint32_t context=0;
        assert(render3d_create_context(&attached,77,R3D_HARDWARE_REQUIRED,&context)==-EBUSY);
        deny_claim3=false;assert(!context && claim_cycles3==1 && released3==1 && !prepared3);
        assert(!render3d_create_context(&attached,77,R3D_HARDWARE_REQUIRED,&context));
        assert(claim_cycles3==2 && released3==1 && claims3[0].state==RS_ACTIVE && claims3[0].generation==107);
        uint32_t color=0;
        assert(!render3d_create_resource(&attached,77,context,R3D_COLOR,16,16,NULL,0,&color) && color && attached.ram_bytes);
        assert(!render3d_destroy_context(&attached,77,context));
        assert(!attached.ram_bytes && released3==2 && claims3[0].state==RS_RELEASED);
        /* A pending command, retained primary DMA, or a hardware object
         * prevents idle unreserve. The record hook retries when all retire. */
        assert(!attached.backend->reserve(attached.device) && claim_cycles3==3 && claims3[0].generation==207);
        attached.busy=true;attached.backend->unreserve(attached.device);
        assert(released3==2 && claims3[0].state==RS_ACTIVE);attached.busy=false;
        engine3.dma_pending=true;attached.backend->unreserve(attached.device);
        assert(released3==2);engine3.dma_pending=false;
        struct render3d_resource *retained=attach_alloc(NULL,R3D_RESOURCES*sizeof(*retained));
        retained[0]=(struct render3d_resource){.live=true,.hardware=true};
        attached.contexts[R3D_CONTEXTS-1].resources=retained;
        attached.backend->unreserve(attached.device);assert(released3==2);
        attached.contexts[R3D_CONTEXTS-1].resources=NULL;attach_free(NULL,retained);
        matrox3d_boot_diagnostic(&engine3,&fb3);
        assert(released3==3 && claims3[0].state==RS_RELEASED && !prepared3);
        render3d_backend_caps(&attached,&caps);assert(caps.features);
        assert(!render3d_create_context(&attached,77,R3D_HARDWARE_REQUIRED,&context));
        assert(claim_cycles3==4 && released3==3 && claims3[0].generation==307);
        assert(!matrox3d_owner_stop(&engine3) && released3==4 && !quarantined3);
        assert(matrox3d_owner_attach(&attached,&host,42)==-ENODEV);
    }
    if (variant3==18) {
        /* fx-q3exit (trial upd12o on Savage, the same shared-render3d path
         * here): a service quarantined while the owner's claim is still
         * active (a DRM reap whose close failed its idle proof) used to fail
         * the stop with EIO and keep the claim, so the next mode's
         * framebuffer could not be committed. Busy, it still refuses; idle,
         * the stop releases the claim and the service stays retained. */
        static struct render3d_service attached;
        const struct render3d_host host={0,attach_alloc,attach_free,attach_now,0};
        assert(!size_of(THREE_KEY) && commits==2 && released3==1 && !quarantined3);
        assert(!render3d_native_init(&attached,&host));
        assert(!attached.backend->reserve(attached.device) && claims3[0].state==RS_ACTIVE);
        attached.quarantined=true; attached.admission=false; attached.busy=true;
        assert(matrox3d_owner_stop(&engine3)==-EBUSY && released3==1 && !quarantined3);
        attached.busy=false;
        assert(!matrox3d_owner_stop(&engine3) && released3==2 && !quarantined3);
        assert(attached.quarantined && !attached.admission);
        assert(matrox3d_owner_attach(&attached,&host,42)==-ENODEV);
        assert(!matrox3d_owner_stop(&engine3) && released3==2 && !quarantined3);
        puts("fx-q3exit matrox: a quarantined, idle consumer no longer fails the stop: claim released, service retained, 3D off for the boot PASS");
    }
    if (variant3==2 || variant3==5 || variant3==11 || variant3==14) {
        assert(marker_notes3 && model.writes && claimed3==1);
        assert(!strstr(result3,"reason=marker_clear") && !strstr(result3,"reason=retained_marker"));
        for (unsigned i=0;i<allocations_count3;i++) free(allocations3[i]);
        puts("PASS marker persistence is diagnostic; the GPU result decides admission"); return 0;
    }
    if (claimed3) assert(reserves3==1);
    if (variant3==0) assert(!logs3 && !claimed3 && !commits);
    else if (variant3==1 || variant3==3 || variant3==8 || variant3==12 || variant3==13 || variant3==15)
        assert(!claimed3 && !commits && !model.writes);
    else if (variant3==7) {
        /* fx-3dquar uncontained: dead MMIO gives no idle proof. */
        assert(engine3.quarantined && !engine3.active && quarantined3==1 && !released3 && size_of(THREE_KEY)==14);
        assert(strstr(result3,"result=failed") && strstr(result3,"marker=retained contained=0 accel2d=0"));
    }
    else if (variant3!=16 && variant3!=18) {
        assert(claimed3==1 && released3==1 && !quarantined3);
        if (variant3==2) assert(size_of(THREE_KEY)==14 && !commits && !truncates && !model.writes);
        if (variant3==6) assert(!size_of(THREE_KEY) && commits==2 && truncates==1 && !model.writes);
        if (variant3==11) assert(size_of(THREE_KEY)==14 && commits==1 && !truncates);
        if (variant3==10) {
            /* fx-3dquar contained: a restored numeric refusal keeps 2D,
             * returns the claim and clears the marker. */
            assert(engine3.active && !engine3.quarantined && engine3.cpu_safe && !size_of(THREE_KEY) && model.writes);
            assert(strstr(result3,"result=refused reason=engine_probe") && strstr(result3,"marker=clear contained=1 accel2d=1"));
        }
    }
    if (variant3==17) assert(!commits && !model.writes && released3==1);
    assert(variant3==7 ? page_bytes3>0 : page_bytes3==0);
    /* fx-kmod K2 (KM10.5): the exit gives the heap window back at most once, and nothing while the
     * owner still holds its heap claim (a quarantined owner keeps it). */
    matrox3d_module_release(); unsigned released=window_releases3;
    matrox3d_module_release(); assert(window_releases3==released && released<=1 && (released==0 || reserves3));
    /* Destroy the emulated device/boot, then free all retained allocations.
     * This is fixture teardown, not a production quarantine-release path. */
    for (unsigned i=0;i<allocations_count3;i++) free(allocations3[i]);
    assert(takeovers3==offers3);   /* fx-q3exit round 2: every takeover offer consumed by the owner's exact claim */
    printf("owner marker/claim pre-write variant %u PASS\n",variant3); return 0;
}

/* Isolated native-hook fixture: no module is being removed here. */
bool display_driver_enter(struct display_binding_ref *ref) { *ref=(struct display_binding_ref){0}; return true; }
void display_driver_leave(const struct display_binding_ref *ref) { (void)ref; }
