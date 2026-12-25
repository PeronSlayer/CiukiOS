/* Production Mach64 3D owner against the real keyed-marker implementation,
 * the committed/cache VFS fixture and the independent register model.
 * Each process is one boot. SPDX-License-Identifier: GPL-2.0-only */
#define main old_marker_main
#define klog old_marker_log
#include "display_attempt_test.c"
#undef klog
#undef main
#include <stdlib.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include "mach64_3d_model.h"
#define THREE_KEY "C:/system/settings/accel-3d-mach64-1002-4c4d.cfg"
struct ciuki_boot_info g_boot;
static struct pci_func pci3={.vendor=0x1002,.device=0x4c4d,.class_code=3,.command=3,.revision=0x64,
    .bar={0xe0000000,0,0xe1000000}};
static struct resource claim3,reserved3;
static unsigned variant3,claimed3,released3,quarantined3,logs3;
static bool prepared3;
static void *allocations3[64]; static unsigned allocation_count3;
static uint32_t allocation_sizes3[64],page_bytes3;
static char lines3[64][512]; static unsigned line_count3;
static void bgqual_observe(const char *line);
void klog(const char *fmt,...)
{
    assert(!m64m.locks); logs3++;
    char line[512]; va_list ap; va_start(ap,fmt); vsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
    bgqual_observe(line);
    assert(strstr(line,"[3d] probe") || strstr(line,"[3d] fullsize") || strstr(line,"[3d] precision") || strstr(line,"[accel] retry ") || strstr(line,"[3d] diagnostic ") ||
        strstr(line,"[3d] stop driver=mach64 "));
    if (line_count3<64) strcpy(lines3[line_count3++],line);
    if (getenv("M64_TRACE")) fprintf(stderr,"%s\n",line);
}
static bool logged(const char *text)
{
    for (unsigned i=0;i<line_count3;i++) if (strstr(lines3[i],text)) return true;
    return false;
}
void *desktop_buffer_alloc(uint32_t n,enum mm_owner owner)
{
    assert(!m64m.locks && n && owner==MM_IO_REQUEST);
    if (variant3==8 && allocation_count3==3) return 0;
    void *p=calloc(1,n); assert(p && allocation_count3<64); allocation_sizes3[allocation_count3]=n;
    allocations3[allocation_count3++]=p;
    page_bytes3+=(n+PAGE_SIZE-1)&~(PAGE_SIZE-1);
    assert(page_bytes3+mach64_3d_backend()->resident_bytes<=R3D_RAM_LIMIT);
    return p;
}
void desktop_buffer_free(void *p,uint32_t n,enum mm_owner owner)
{
    assert(!m64m.locks && owner==MM_IO_REQUEST);
    for (unsigned i=0;i<allocation_count3;i++) if (allocations3[i]==p) {
        assert(allocation_sizes3[i]==n);
        page_bytes3-=(n+PAGE_SIZE-1)&~(PAGE_SIZE-1);
        free(p); allocations3[i]=0; return;
    }
    assert(!p);
}
const struct pci_func *display_driver_owner(void) { return &pci3; }
uint32_t pmm_free_count(void) { return 10000; }
void registry_inventory(struct registry_inventory_copy *out)
{
    memset(out,0,sizeof(*out));
    if (variant3==10) out->truncated=true;
    if (variant3==11) { out->resource_count=1; out->resources[0]=reserved3; }
}
/* fx-q3exit round 2: registry.c's f3-43 takeover for the owner's claim:
 * the offer quarantines and runs the owner's proof; only the named
 * successor's exact-range claim consumes it, same slot, fresh generation. */
static const char *offered3;
static unsigned offers3,takeovers3;
int registry_offer_takeover(int h,gen_t g,const char *successor,registry_idle_proof_fn proof)
{
    assert(!h && claimed3 && g==claim3.generation && claim3.state!=RS_RELEASED && successor && !strcmp(successor,"mach64-3d") && proof);
    if (claim3.state!=RS_QUARANTINED) { claim3.state=RS_QUARANTINED; quarantined3++; }
    offered3=0;
    if (!proof(h,g)) return -EFAULT;
    offered3=successor; offers3++; return 0;
}
int registry_claim(enum res_type type,uint32_t first,uint32_t end,const char *owner,bool shared)
{
    if (claimed3 && claim3.state==RS_QUARANTINED && offered3 && !strcmp(offered3,owner) && type==RES_MMIO && !shared &&
        first==claim3.start && end==claim3.end) {
        offered3=0; takeovers3++; claim3.generation+=100; claim3.state=RS_CLAIMED; return 0;
    }
    assert(!m64m.locks && prepared3 && type==RES_MMIO && !shared && !strcmp(owner,"mach64-3d") && (!claimed3 || claim3.state==RS_RELEASED));
    assert(first>=0xe0000000u+m64m.engine.fb.size && end<=0xe0000000u+0x7ff000u && !(first&4095) && !(end&4095));
    if (variant3==11) assert(first>=reserved3.end || end<=reserved3.start);
    if (variant3==9) return -EBUSY;
    unsigned generation=7+claimed3;claimed3++; claim3=(struct resource){.type=type,.start=first,.end=end,.owner=owner,.generation=generation,.state=RS_CLAIMED};
    return 0;
}
const struct resource *registry_get(unsigned i) { assert(!i && claimed3); return &claim3; }
int registry_activate(int h,gen_t g) { assert(!h && g==claim3.generation && claim3.state==RS_CLAIMED); claim3.state=RS_ACTIVE; return 0; }
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{
    assert(!h && g==claim3.generation && !m64m.locks && claim3.state==RS_ACTIVE);
    if (!proof(h,g)) return -EIO;
    claim3.state=RS_QUIESCING; return 0;
}
int registry_release(int h,gen_t g)
{
    assert(!h && g==claim3.generation && (claim3.state==RS_QUIESCING || claim3.state==RS_CLAIMED));
    claim3.state=RS_RELEASED; released3++; return 0;
}
int registry_quarantine(int h,gen_t g) { assert(!h && g==claim3.generation); claim3.state=RS_QUARANTINED; quarantined3++; offered3=0; return 0; }
static uint32_t reserved_bytes3;
void *vmm_reserve_mmio(uint32_t bytes) { assert(!m64m.locks && bytes<=0x7ff000u); reserved_bytes3=bytes; return m64m.vram; }
void mach64_3d_module_release(void);
/* fx-kmod K2: MACH64.CKM's exit returns the heap window once, after the claim is released. */
static unsigned window_releases3; static uint32_t window_bytes3;
void vmm_release_mmio(void *p,uint32_t capacity) { assert(p==m64m.vram && capacity); window_releases3++; window_bytes3+=capacity; }
void *vmm_replace_mmio(void *p,uint32_t capacity,uint32_t phys,uint32_t bytes)
{
    assert(p==m64m.vram && capacity>=bytes && phys==claim3.start && bytes==claim3.end-claim3.start);
    return variant3==4 ? 0 : m64m.vram+(phys-0xe0000000u);
}
void vmm_revoke_mmio(void *p,uint32_t bytes) { assert(p && bytes && !m64m.locks); }
int fbdev_render3d_prepare(uint32_t g) { assert(g==42 && !prepared3 && !m64m.locks); prepared3=true; return 0; }
void fbdev_render3d_prepared(void) { assert(prepared3 && !m64m.locks); prepared3=false; }
int fbdev_render3d_enter(uint32_t g)
{
    assert(prepared3 && g==42 && !opened && !table_open && !m64m.locks);
    if (variant3==6) return -EBUSY;
    m64m.locks=1; return 0;
}
void fbdev_render3d_leave(void) { assert(m64m.locks==1); m64m.locks=0; }
#define BGQUAL_CLOCK m64m.clock
#define BGQUAL_LOCKED m64m.locks
#define BGQUAL_WRITES m64m.writes
#include "render3d_bgqual_fixture.h"
extern void mach64_3d_desktop_presented(uint32_t);
int main(int argc,char **argv)
{
    assert(argc==2); variant3=(unsigned)atoi(argv[1]); reset();
    mach64_3d_precision_gate=true; /* fx-trust-hw: the variants test the oracle */
    unsigned w=variant3==18 ? 1024 : 320,h=variant3==18 ? 768 : 240;
    m64m_init(w,h);
    g_boot.display.vram_bytes=M64M_VRAM;
    strcpy(g_boot.options,variant3==0 ? "x3d=probe 3d=probeX" : "accel=1 3d=probe");
    reserved3=(struct resource){.type=RES_MMIO,.start=0xe0000000u+0x400000u,.end=0xe0000000u+0x401000u,.state=RS_ACTIVE};
    if (variant3==11) memset(m64m.vram+0x400000u,0x6d,4096);
    switch (variant3) {
    case 1: m64m.engine.quarantined=true; m64m.engine.active=false; break;
    case 2: put(THREE_KEY,"accel=attempt\n"); break;
    case 5: fail_step=5; break;
    case 7: m64m.dead=true; break;
    case 12: volume.readonly=true; break;
    case 13: m64m.block1_off=true; break;
    case 14: m64m.mirror_off=true; break;
    case 16: m64m.wrong_tie=true; break;
    case 17: m64m.corrupt_guard=true; break;
    case 19: m64m.bad_selfcheck=true; break;
    case 20: pci3.device=0x4742; break;
    }
    if (variant3!=3) mach64_3d_bind_vfs(&storage);
    mach64_3d_boot_diagnostic(&m64m.engine,&m64m.engine.fb);
    bgqual_drain(mach64_3d_desktop_presented,42);
    unsigned previous=logs3; mach64_3d_boot_diagnostic(&m64m.engine,&m64m.engine.fb); assert(logs3==previous);
    assert(!prepared3 && !m64m.locks);
    struct render3d_service *consumer=calloc(1,sizeof(*consumer)); assert(consumer);
    struct render3d_host host={0,m64m_alloc,m64m_free,m64m_now,0};
    int attached=mach64_3d_owner_attach(consumer,&host,42);
    if (bgqual_test) {
        assert(!strcmp(bgqual_test,"stale") || bgqual_jumped);
        assert(attached==-ENODEV && !quarantined3 && !m64m.engine.quarantined && !page_bytes3 && !size_of(THREE_KEY));
        assert(bgqual_jumped ? claimed3==1 && released3==1 && commits==2 : !claimed3 && !commits);
        free(consumer); for (unsigned i=0;i<allocation_count3;i++) free(allocations3[i]); m64m_destroy();
        printf("PASS background owner mach64_3d_owner_test.c %s restored and refused\n",bgqual_test);
        return 0;
    }
    switch (variant3) {
    case 0: assert(!logs3 && !claimed3 && !m64m.writes && !commits); break;
    case 1: case 3: case 6: case 10: case 13: case 14: case 20:
        assert(!claimed3 && !m64m.writes && !m64m.memory_writes && !commits && attached==-ENODEV);
        if (variant3==13) assert(logged("reason=block1_disabled") && logged("bus_cntl=7333a040"));
        if (variant3==14 || variant3==20) assert(logged("reason=aperture_layout"));
        break;
    case 7: assert(!claimed3 && !m64m.writes && logged("reason=register_preflight") && !m64m.engine.quarantined); break;
    case 4: case 8: case 9:
        assert(!m64m.writes && attached==-ENODEV && !m64m.engine.quarantined);
        assert(variant3==9 ? !claimed3 : claimed3==1 && released3==1 && !quarantined3);
        if (variant3==2) assert(size_of(THREE_KEY)==14 && logged("reason=retained_marker"));
        break;
    case 2: case 5: case 12: case 11: case 15:
        assert(!attached && claimed3==1 && released3==1 && !quarantined3 && !size_of(THREE_KEY));
        assert(m64m.engine.render3d_qualified && logged("result=qualified") && logged("[3d] fullsize result=qualified"));
        assert(logged("[3d] precision result=qualified"));
        {
            struct ciuki_r3d_caps caps; render3d_backend_caps(consumer,&caps);
            assert(caps.max_width==320 && caps.max_height==240 && caps.max_pixel_work==2*320*240);
        }
        mach64_3d_module_release(); assert(!window_releases3); /* cached qualification pins the reusable VA window */
        uint32_t first=claim3.start,end=claim3.end,c1,c2,res;
        assert(!render3d_create_context(consumer,9,R3D_HARDWARE_REQUIRED,&c1));
        assert(claimed3==2 && released3==1 && claim3.state==RS_ACTIVE && claim3.start==first && claim3.end==end);
        assert(!render3d_create_context(consumer,9,R3D_HARDWARE_REQUIRED,&c2) && claimed3==2);
        assert(!render3d_create_resource(consumer,9,c2,R3D_COLOR,16,16,NULL,0,&res));
        assert(!render3d_destroy_context(consumer,9,c1) && released3==1);
        assert(!render3d_destroy_context(consumer,9,c2) && released3==2 && claim3.state==RS_RELEASED);
        assert(m64m.engine.render3d_qualified && mach64_3d_backend()->qualified(consumer->device,42));
        assert(!render3d_create_context(consumer,9,R3D_HARDWARE_REQUIRED,&c1) && claimed3==3 && released3==2);
        assert(!render3d_destroy_context(consumer,9,c1) && released3==3);
        /* Revocation invalidates cached capability; the already idle heap stays returned. */
        assert(!mach64_3d_owner_stop(&m64m.engine) && released3==3 && !m64m.engine.render3d_qualified);
        assert(!mach64_3d_owner_stop(&m64m.engine));
        mach64_3d_module_release(); assert(window_releases3==1 && window_bytes3==reserved_bytes3);
        mach64_3d_module_release(); assert(window_releases3==1);        /* nothing left to give back */
        free(consumer); consumer=calloc(1,sizeof(*consumer)); assert(consumer);
        assert(mach64_3d_owner_attach(consumer,&host,42)==-ENODEV);
        break;
    case 16:
        assert(attached==-ENODEV && claimed3==1 && released3==1 && !quarantined3 && !m64m.engine.quarantined);
        assert(!size_of(THREE_KEY) && logged("reason=minimum_probe") && logged("coverage=1"));
        /* fx-3dquar: a restored coverage miss is a contained refusal. */
        assert(m64m.engine.active && logged("result=refused") && logged("marker=clear contained=1 accel2d=1"));
        break;
    case 17: case 19:
        assert(attached==-ENODEV && m64m.engine.quarantined && quarantined3 && !released3 && size_of(THREE_KEY)==14);
        assert(logged("result=failed") && logged("marker=retained contained=0 accel2d=0"));
        if (variant3==19) assert(logged("selfcheck_error=-5"));
        {
            /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 1): the
             * charged loss quarantined the 2D engine, so this owner's stop
             * (before the 2D idle proof, driver.c op_stop) keeps the
             * quarantined heap claim; once the 2D stop proved idle and left
             * the engine CPU-safe it takes the claim back (takeover, exact
             * range, fresh generation) and releases it. */
            assert(claim3.state==RS_QUARANTINED && !offers3);
            m64m.engine.cpu_safe=false;
            int stopped=mach64_3d_owner_stop(&m64m.engine);
            if (stopped || claim3.state!=RS_QUARANTINED || offers3 || released3) fprintf(stderr,"mach64 lost stop=%d state=%d offers=%u released=%u\n",stopped,(int)claim3.state,offers3,released3);
            assert(!stopped && claim3.state==RS_QUARANTINED && !offers3 && !released3);
            mach64_3d_owner_retire(&m64m.engine);   /* no proof yet: nothing */
            assert(claim3.state==RS_QUARANTINED && !offers3);
            m64m.engine.cpu_safe=true;                /* LeaveVT's idle wait succeeded */
            mach64_3d_owner_retire(&m64m.engine);
            assert(offers3==1 && takeovers3==1 && released3==1 && claim3.state==RS_RELEASED && claim3.generation==107);
            assert(logged("[3d] stop driver=mach64 state=lost-released when=2d-stop claim=-1 error=0"));
            mach64_3d_owner_retire(&m64m.engine);   /* nothing left */
            assert(!mach64_3d_owner_stop(&m64m.engine) && offers3==1 && released3==1);
        }
        break;
    case 18:
        /* fx-m64true round 2 (owner decision 2026-12-07 19:57): 1024x768x32
         * on 8 MiB leaves no room for its own Q2 surfaces (atiscreen.c:153-163);
         * the engine is qualified at the largest classic geometry the free
         * run holds (800x600: 5173248 of 5238784 bytes), the
         * card counts as 3D-capable, and larger surfaces are refused per
         * context (an AUTO context goes on in software). */
        assert(!attached && claimed3==1 && released3==1 && !quarantined3 && m64m.draws && !size_of(THREE_KEY));
        assert(logged("full=5173248 fullsize=1 qualify=800x600") && logged("[3d] fullsize result=qualified error=0 width=800 height=600 scanout=1024x768"));
        assert(m64m.engine.render3d_qualified && logged("result=qualified") && !logged("reason=fullsize_heap"));
        {
            struct ciuki_r3d_caps caps; render3d_backend_caps(consumer,&caps);
            assert(caps.max_width==800 && caps.max_height==600 && caps.max_pixel_work==2*800*600);
            uint32_t big,small,res;
            assert(!render3d_create_context(consumer,9,R3D_AUTO,&big) && consumer->contexts[0].hardware);
            /* A 1024x768 colour buffer is above the qualified envelope:
             * software for this context, before its first frame. */
            assert(!render3d_create_resource(consumer,9,big,R3D_COLOR,1024,768,NULL,0,&res));
            assert(!consumer->contexts[0].hardware);
            assert(render3d_create_context(consumer,9,R3D_HARDWARE_REQUIRED,&small)==0);
            assert(!render3d_create_resource(consumer,9,small,R3D_COLOR,800,600,NULL,0,&res));
            assert(render3d_create_resource(consumer,9,small,R3D_COLOR,1024,768,NULL,0,&res)==-EOPNOTSUPP);
            assert(!render3d_destroy_context(consumer,9,small) && !render3d_destroy_context(consumer,9,big));
            /* Surfaces inside the envelope that the free heap no longer
             * holds: the third 800x600 colour buffer of an AUTO context
             * (two colour and one depth plane fill the non-texture heap)
             * moves it to software before its first frame, and its heap
             * reservation goes back. */
            unsigned before=released3;
            uint32_t fill; struct render3d_context *f=0;
            assert(!render3d_create_context(consumer,9,R3D_AUTO,&fill));
            for (unsigned i=0;i<R3D_CONTEXTS;i++) if (consumer->contexts[i].live && consumer->contexts[i].handle==fill) f=&consumer->contexts[i];
            assert(f && f->hardware);
            assert(!render3d_create_resource(consumer,9,fill,R3D_COLOR,800,600,NULL,0,&res));
            assert(!render3d_create_resource(consumer,9,fill,R3D_D16,800,600,NULL,0,&res));
            assert(!render3d_create_resource(consumer,9,fill,R3D_COLOR,800,600,NULL,0,&res) && f->hardware);
            assert(!render3d_create_resource(consumer,9,fill,R3D_COLOR,800,600,NULL,0,&res));
            assert(!f->hardware && released3==before+1 && claim3.state==RS_RELEASED);
            for (unsigned i=0;i<R3D_RESOURCES;i++) assert(!f->resources[i].hardware && !f->resources[i].offset);
            assert(!render3d_destroy_context(consumer,9,fill) && released3==before+1);
            /* A context that requires the hardware gets the refusal. */
            assert(!render3d_create_context(consumer,9,R3D_HARDWARE_REQUIRED,&fill));
            assert(!render3d_create_resource(consumer,9,fill,R3D_COLOR,800,600,NULL,0,&res));
            assert(!render3d_create_resource(consumer,9,fill,R3D_D16,800,600,NULL,0,&res));
            assert(!render3d_create_resource(consumer,9,fill,R3D_COLOR,800,600,NULL,0,&res));
            assert(render3d_create_resource(consumer,9,fill,R3D_COLOR,800,600,NULL,0,&res)==-ENOMEM);
            assert(!render3d_destroy_context(consumer,9,fill));
        }
        break;
    default: assert(0);
    }
    if (variant3==11) for (unsigned i=0;i<4096;i++) assert(m64m.vram[0x400000u+i]==0x6d);
    if (variant3==2) {
        static const struct display_driver declaration={.id="mach64",.attempt_files={LEGACY_LEAF,
            "accel-3d-mach64-1002-%04x.cfg"}};
        static const char other[]="C:/system/settings/accel-3d-mach64-1002-4742.cfg";
        put(other,"accel=attempt\n"); put(DISPLAY_RETRY_PATH,"driver=mach64\npci=1002:4c4d\n");
        retry_mode=true; bool retained=true;
        assert(!display_attempt_prepare(&storage,&declaration,&pci3,false,&retained));
        assert(!retained && !size_of(THREE_KEY) && size_of(other)==14);
    }
    free(consumer);
    if (variant3!=17 && variant3!=19) assert(!page_bytes3);
    /* Destroying the model is the reboot, including retained fault data. */
    for (unsigned i=0;i<allocation_count3;i++) free(allocations3[i]);
    m64m_destroy();
    printf("PASS mach64 real owner/marker/claim boot variant %u\n",variant3);
    return 0;
}
