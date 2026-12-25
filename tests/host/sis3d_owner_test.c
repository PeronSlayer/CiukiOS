/* Real marker persistence and production owner with independently decoded MMIO.
 * Each process is a separate boot. GPL-2.0-only. */
#define main old_marker_main
#define klog old_marker_log
#include "display_attempt_test.c"
#undef klog
#undef main
#include <stdlib.h>
#include <ciuki/mm.h>
#include "sis3d_model.h"
#define THREE_KEY "C:/system/settings/accel-3d-sis300-1039-0300.cfg"
struct ciuki_boot_info g_boot;
static struct pci_func pci3={.vendor=0x1039,.device=0x0300,.class_code=3,.command=3,
    .bar={0xe0000000,0xd0000000,0x3c1}};
static struct resource claim3;
static unsigned claimed3,released3,quarantined3,variant3;
static bool prepared3;
static unsigned lends3, returns3;
static bool ddx_lent3;
static int ddx_lend3(struct sis_engine *engine,bool take)
{
    assert(engine==&sis_model.engine && sis_model.locks==1 && ddx_lent3!=take);
    ddx_lent3=take;
    if(take) lends3++; else returns3++;
    return 0;
}
static void *allocations3[64];static unsigned allocation_count3;
static uint32_t allocation_sizes3[64],page_bytes3;
static void bgqual_observe(const char *line);
static char result3[512];
void klog(const char *fmt,...) {
    assert(!sis_model.locks); char line[512]; va_list ap; va_start(ap,fmt);
    vsnprintf(line,sizeof(line),fmt,ap); va_end(ap); bgqual_observe(line);
    if(strstr(line,"[3d] probe driver=sis300 result=")) strcpy(result3,line);
}
static void *backing_alloc(size_t n) {
    assert(!sis_model.locks);
    if(variant3==8 && allocation_count3==2) return 0;
    void *p=calloc(1,n);assert(p && allocation_count3<64);allocations3[allocation_count3++]=p;return p;
}
void *(kmalloc)(size_t n) { return n>KHEAP_MAX_REQUEST ? 0 : backing_alloc(n); }
void *desktop_buffer_alloc(uint32_t n,enum mm_owner owner) {
    assert(n && owner==MM_IO_REQUEST);
    void *p=backing_alloc(n);
    if (p) {
        allocation_sizes3[allocation_count3-1]=n;
        page_bytes3+=(n+PAGE_SIZE-1)&~(PAGE_SIZE-1);
        assert(page_bytes3+sis3d_backend()->resident_bytes<=R3D_RAM_LIMIT);
    }
    return p;
}
void desktop_buffer_free(void *p,uint32_t n,enum mm_owner owner) {
    assert(!sis_model.locks && owner==MM_IO_REQUEST);
    for(unsigned i=0;i<allocation_count3;i++) if(allocations3[i]==p) {
        assert(allocation_sizes3[i]==n);
        page_bytes3-=(n+PAGE_SIZE-1)&~(PAGE_SIZE-1);
        free(p);allocations3[i]=0;return;
    }
    assert(!p);
}
void kfree(void *p) {
    assert(!sis_model.locks);for(unsigned i=0;i<allocation_count3;i++) if(allocations3[i]==p) {free(p);allocations3[i]=0;return;}assert(!p);
}
const struct pci_func *display_driver_owner(void) {return &pci3;}
bool sis_pci_supported(const struct pci_func *p,enum sis_generation g)
{return g==SIS_300 && p->vendor==0x1039 && (p->device==0x0300 || p->device==0x5300 || p->device==0x6300);}
uint32_t pmm_free_count(void) {return 10000;}
uint32_t pmm_total_usable(void) {return 20000;}
void registry_inventory(struct registry_inventory_copy *out) {
    memset(out,0,sizeof(*out));
    if(variant3==10) out->truncated=true;
    if(variant3==11) {out->resource_count=1;out->resources[0]=(struct resource){.type=RES_MMIO,
        .start=0xe0000000+sis_model.device.heap.first,.end=0xe0000000+sis_model.device.heap.first+4096,.state=RS_ACTIVE};}
}
/* fx-q3exit round 2: registry.c's f3-43 takeover, as render3d_lease.h uses it
 * for a lost device's quarantined claims: the offer quarantines and runs the
 * owner's proof; only the named successor's exact-range claim consumes it,
 * in the same slot with a fresh generation. */
static const char *offered3;
static unsigned offers3,takeovers3;
int registry_offer_takeover(int h,gen_t generation,const char *successor,registry_idle_proof_fn proof)
{
    assert(!sis_model.locks && !h && claimed3 && generation==claim3.generation && claim3.state!=RS_RELEASED &&
        successor && !strcmp(successor,"sis-3d") && proof);
    if (claim3.state!=RS_QUARANTINED) { claim3.state=RS_QUARANTINED; quarantined3++; }
    offered3=0;
    if (!proof(h,generation)) return -EFAULT;
    offered3=successor; offers3++; return 0;
}
int registry_claim(enum res_type type,uint32_t first,uint32_t end,const char *owner,bool shared) {
    if (claimed3 && claim3.state==RS_QUARANTINED && offered3 && !strcmp(offered3,owner) && !shared &&
        claim3.start==first && claim3.end==end) {
        offered3=0; takeovers3++; claim3.generation+=100; claim3.state=RS_CLAIMED; return 0;
    }
    assert(!sis_model.locks && prepared3 && type==RES_MMIO && !shared && !strcmp(owner,"sis-3d"));
    assert(first>=0xe0000000+sis_model.device.heap.first && end<=0xe0000000+sis_model.device.heap.first+sis_model.device.heap.bytes);
    if(variant3==9) return -EBUSY;
    assert(!claimed3 || claim3.state==RS_RELEASED);
    claimed3++;claim3=(struct resource){.type=type,.start=first,.end=end,.owner=owner,.generation=7+100*(claimed3-1),.state=RS_CLAIMED};return 0;
}
const struct resource *registry_get(unsigned i) {assert(!i && claimed3);return &claim3;}
int registry_activate(int h,gen_t generation) {assert(!h && generation==claim3.generation);claim3.state=RS_ACTIVE;return 0;}
int registry_quiesce(int h,gen_t generation,registry_idle_proof_fn proof) {
    assert(!h && generation==claim3.generation && !sis_model.locks);if(!proof(h,generation)) return -EIO;claim3.state=RS_QUIESCING;return 0;
}
int registry_release(int h,gen_t generation) {assert(!h && generation==claim3.generation && (claim3.state==RS_QUIESCING || claim3.state==RS_CLAIMED));claim3.state=RS_RELEASED;released3++;return 0;}
int registry_quarantine(int h,gen_t generation) {assert(!h && generation==claim3.generation);claim3.state=RS_QUARANTINED;quarantined3++;offered3=0;return 0;}
static unsigned window_reserves3,window_releases3;
void *vmm_reserve_mmio(uint32_t bytes) {assert(!sis_model.locks && bytes<=sis_model.device.heap.bytes);window_reserves3++;return sis_model.vram;}
void *vmm_replace_mmio(void *p,uint32_t cap,uint32_t phys,uint32_t bytes) {
    assert(p && cap>=bytes && phys==claim3.start);return variant3==4 ? 0 : sis_model.vram+phys-(0xe0000000+sis_model.device.heap.first);
}
void vmm_revoke_mmio(void *p,uint32_t bytes) {assert(p && bytes && !sis_model.locks);}
/* fx-kmod K2 (KM10.5): SIS.CKM's exit gives the 3D owner's heap window back (sis3d_module_release). */
void sis3d_module_release(void);
void vmm_release_mmio(void *p,uint32_t bytes) {assert(p==sis_model.vram && bytes && !sis_model.locks);window_releases3++;}
int fbdev_render3d_prepare(uint32_t generation) {assert(generation==42 && !prepared3);prepared3=true;return 0;}
void fbdev_render3d_prepared(void) {assert(prepared3 && !sis_model.locks);prepared3=false;}
int fbdev_render3d_enter(uint32_t generation) {
    assert((prepared3 || claim3.state==RS_ACTIVE) && generation==42 && !opened && !table_open && !sis_model.locks);
    if(variant3==6) return -EBUSY;
    sis_model.locks=1;return 0;
}
void fbdev_render3d_leave(void) {assert(sis_model.locks==1);sis_model.locks=0;}
#define BGQUAL_CLOCK sis_model.clock
#define BGQUAL_LOCKED sis_model.locks
#define BGQUAL_WRITES sis_model.writes
#include "render3d_bgqual_fixture.h"
extern void sis3d_desktop_presented(uint32_t);
int main(int argc,char **argv) {
    sis3d_precision_gate=true; /* fx-trust-hw: the variants test the oracle */
    assert(argc==2);variant3=(unsigned)atoi(argv[1]);reset();sis_model_init(256,64);
    sis_model.engine.ddx_lend=ddx_lend3;
    sis_model.engine.cursor_offset=16u*1024*1024-4096;
    sis_model.engine.fb.phys=0xe0000000;
    sis_model.device.heap=(struct render3d_extent){65536,sis_model.engine.cursor_offset-65536};
    g_boot.display.vram_bytes=16*1024*1024;
    strcpy(g_boot.options,variant3==0 ? "x3d=probe 3d=probeX" : "3d=probe");
    if(variant3==1) sis_model.engine.generation=SIS_315;
    if(variant3==2) put(THREE_KEY,"accel=attempt\n");
    if(variant3==5) fail_step=5;
    if(variant3==7) sis_model.dead=true;
    if(variant3==12) volume.readonly=true;
    if(variant3==13) sis_model.drop=true;
    if(variant3!=3) sis3d_bind_vfs(&storage);
    sis3d_boot_diagnostic(&sis_model.engine,&sis_model.engine.fb);
    bgqual_drain(sis3d_desktop_presented,42);
    assert(!prepared3 && !sis_model.locks && !ddx_lent3 && lends3==returns3);
    struct render3d_service *consumer=calloc(1,sizeof(*consumer));assert(consumer);
    struct render3d_host h={0,sis_model_alloc,sis_model_free,sis_model_now,0};
    int attached=sis3d_owner_attach(consumer,&h,42);
    if (bgqual_test) {
        assert(!strcmp(bgqual_test,"stale") || bgqual_jumped);
        assert(attached==-ENODEV && !quarantined3 && !sis_model.engine.quarantined && !page_bytes3 && !size_of(THREE_KEY));
        assert(bgqual_jumped ? claimed3==1 && released3==1 && commits==2 : !claimed3 && !commits);
        free(consumer); for(unsigned i=0;i<allocation_count3;i++) free(allocations3[i]); sis_model_destroy();
        printf("PASS background owner sis3d_owner_test.c %s restored and refused\n",bgqual_test);
        return 0;
    }
    if(variant3==2 || variant3==5 || variant3==12 || variant3==14 || variant3==11) {
        assert(!attached && !size_of(THREE_KEY) && sis_model.draws && claimed3==1 && released3==1 && !quarantined3);
        assert(claim3.state==RS_RELEASED); /* cached capability owns no idle VRAM */
        struct ciuki_r3d_caps caps;render3d_backend_caps(consumer,&caps);assert(caps.features);
        assert(claimed3==1 && released3==1); /* capability query never claims */
        unsigned boot_variant=variant3;variant3=9;
        uint32_t context=0;
        assert(render3d_create_context(consumer,77,R3D_HARDWARE_REQUIRED,&context)==-EBUSY);
        assert(claimed3==1 && released3==1 && !prepared3 && !context);
        variant3=boot_variant;
        assert(!render3d_create_context(consumer,77,R3D_HARDWARE_REQUIRED,&context) && context);
        assert(claimed3==2 && released3==1 && claim3.state==RS_ACTIVE && claim3.generation==107);
        uint32_t color=0;
        assert(!render3d_create_resource(consumer,77,context,R3D_COLOR,16,16,NULL,0,&color) && color);
        assert(consumer->ram_bytes); /* actual native resource metadata and canonical shadow */
        assert(!render3d_destroy_context(consumer,77,context));
        assert(!consumer->ram_bytes); /* collect frees resources before heap unreserve */
        assert(claimed3==2 && released3==2 && claim3.state==RS_RELEASED && !prepared3);
        assert(!render3d_create_context(consumer,77,R3D_HARDWARE_REQUIRED,&context));
        assert(claimed3==3 && released3==2 && claim3.state==RS_ACTIVE && claim3.generation==207);
        /* fx-kmod K2 (KM10.5): the real SIS.CKM exit release. While the owner holds its heap claim
         * and alias nothing goes back; after the settled stop the window goes back once. */
        sis3d_module_release();assert(!window_releases3);
        assert(!sis3d_owner_stop(&sis_model.engine) && !consumer->admission && !size_of(THREE_KEY));assert(released3==3);
        assert(!sis3d_owner_stop(&sis_model.engine));
        sis3d_module_release();assert(window_reserves3==1 && window_releases3==1);
        sis3d_module_release();assert(window_releases3==window_reserves3);   /* nothing left to give back */
    } else {
        assert(attached==-ENODEV);
        if(variant3==7) assert(sis_model.engine.quarantined && quarantined3 && !released3 && size_of(THREE_KEY)==14);
        else assert(!claimed3 || released3==1);
        /* fx-3dquar: dead MMIO is uncontained; a restored numeric miss is a
         * contained refusal with 2D kept and the marker cleared. */
        if(variant3==7) assert(strstr(result3,"result=failed") && strstr(result3,"marker=retained contained=0 accel2d=0"));
        if(variant3==13) assert(strstr(result3,"result=refused") && strstr(result3,"marker=clear contained=1 accel2d=1") &&
            sis_model.engine.active);
        if(variant3==2) assert(!commits && size_of(THREE_KEY)==14);
        if(variant3==13) assert(sis_model.draws && !sis_model.engine.quarantined && !size_of(THREE_KEY));
        if(variant3!=13) assert(!sis_model.writes && !sis_model.memory_writes);
    }
    if(variant3==2) {
        static const struct display_driver declaration={.id="sis300",.attempt_files={LEGACY_LEAF,
            "sis300.cfg","accel-3d-sis300-1039-%04x.cfg"}};
        static const char other[]="C:/system/settings/accel-3d-sis300-1039-5300.cfg";
        put(other,"accel=attempt\n");put(DISPLAY_RETRY_PATH,"driver=sis300\npci=1039:0300\n");
        retry_mode=true;bool retained=true;
        assert(!display_attempt_prepare(&storage,&declaration,&pci3,false,&retained));
        assert(!retained && !size_of(THREE_KEY) && size_of(other)==14);
    }
    assert(!ddx_lent3 && lends3==returns3);
    free(consumer);
    if (variant3!=7) assert(!page_bytes3);
    /* Destroying the model represents reboot, including retained fault data. */
    for(unsigned i=0;i<allocation_count3;i++) free(allocations3[i]);sis_model_destroy();
    assert(takeovers3==offers3);   /* fx-q3exit round 2: every takeover offer consumed by the owner's exact claim */
    printf("PASS SiS real owner/marker/claim boot variant %u\n",variant3);return 0;
}
