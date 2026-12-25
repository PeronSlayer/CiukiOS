/* Real production owner, stubbed OS services, same independent GPU model.
 * Each scenario is a fresh process: qualification never persists a pass. */
#include <stdarg.h>
#include <ciuki/mm.h>
#include "../../src/kernel/fs/vfs.h"
struct ciuki_boot_info g_boot;
static struct pci_func owner_pci;
static struct resource owner_claims[4];
static unsigned claim_count,revokes,pins,prepared,marker_starts,marker_clears,live_allocs;
static bool previous_marker,fail_marker,fail_clear,fail_map,fail_activation,deny_pin,truncate_inventory;
static uint8_t extra_page[4096];
static struct tdfx_engine owner_engine;
static bool owner_marker;
void *(kmalloc)(size_t n) { if (n>KHEAP_MAX_REQUEST) return 0; void *p=calloc(1,n); if (p) live_allocs++; return p; }
void kfree(void *p) { if (p) { assert(live_allocs); live_allocs--; free(p); } }
const struct pci_func *display_driver_owner(void) { return &owner_pci; }
void registry_inventory(struct registry_inventory_copy *out)
{
    memset(out,0,sizeof(*out)); out->truncated=truncate_inventory;
    out->resource_count=2;
    out->resources[0]=(struct resource){.type=RES_MMIO,.start=owner_engine.fb.phys,
        .end=owner_engine.fb.phys+owner_engine.fb.size,.state=RS_ACTIVE};
    out->resources[1]=(struct resource){.type=RES_MMIO,.start=owner_pci.bar[0],
        .end=owner_pci.bar[0]+0x201000,.state=RS_ACTIVE};
}
/* fx-q3exit round 2: registry.c's f3-43 takeover, as render3d_lease.h uses it
 * for a lost device's quarantined claims: the offer quarantines and runs the
 * owner's proof; only the named successor's exact-range claim consumes it,
 * in the same slot with a fresh generation. */
static const char *owner_offered[4];
static unsigned owner_offers,owner_takeovers;
int registry_offer_takeover(int h,gen_t g,const char *successor,registry_idle_proof_fn proof)
{
    assert(h>=0 && (unsigned)h<claim_count && owner_claims[h].generation==g && owner_claims[h].state!=RS_RELEASED &&
        successor && !strcmp(successor,"tdfx-3d") && proof);
    owner_claims[h].state=RS_QUARANTINED; owner_offered[h]=0;
    if (!proof(h,g)) return -EFAULT;
    owner_offered[h]=successor; owner_offers++; return 0;
}
int registry_claim(enum res_type t,uint32_t a,uint32_t b,const char *o,bool share)
{
    for (unsigned i=0;i<claim_count;i++)
        if (owner_claims[i].state==RS_QUARANTINED && owner_offered[i] && !strcmp(owner_offered[i],o) && !share &&
            owner_claims[i].start==a && owner_claims[i].end==b) {
            owner_offered[i]=0; owner_takeovers++; owner_claims[i].generation+=100; owner_claims[i].state=RS_CLAIMED; return (int)i;
        }
    for (unsigned i=0;i<claim_count;i++)
        if (owner_claims[i].state==RS_RELEASED && owner_claims[i].start==a && owner_claims[i].end==b) {
            assert(t==RES_MMIO && !share && m.locks==m.unlocks && !strcmp(o,"tdfx-3d"));
            owner_claims[i].generation+=100;owner_claims[i].state=RS_CLAIMED;return (int)i;
        }
    assert(t==RES_MMIO && !share && a<b && claim_count<4 && m.locks==m.unlocks);
    if (claim_count==0) assert(a>=owner_engine.fb.phys+owner_engine.fb.size && b<=owner_engine.fb.phys+FIRST+BYTES);
    else assert(a==owner_pci.bar[0]+0x201000 && b==a+4096);
    unsigned i=claim_count++;
    owner_claims[i]=(struct resource){.type=t,.start=a,.end=b,.state=RS_CLAIMED,.owner=o,.generation=100+i};
    return i;
}
const struct resource *registry_get(unsigned i) { assert(i<claim_count); return &owner_claims[i]; }
int registry_activate(int h,gen_t g)
{ assert(h>=0 && (unsigned)h<claim_count && owner_claims[h].generation==g); if (fail_activation) return -EIO; owner_claims[h].state=RS_ACTIVE; return 0; }
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{ assert(owner_claims[h].generation==g && owner_claims[h].state==RS_ACTIVE); if (!proof(h,g)) return -EIO; owner_claims[h].state=RS_QUIESCING; return 0; }
int registry_release(int h,gen_t g)
{ assert(owner_claims[h].generation==g && (owner_claims[h].state==RS_QUIESCING || owner_claims[h].state==RS_CLAIMED)); owner_claims[h].state=RS_RELEASED; return 0; }
int registry_quarantine(int h,gen_t g)
{ assert(owner_claims[h].generation==g); owner_claims[h].state=RS_QUARANTINED; owner_offered[h]=0; return 0; }
/* fx-kmod K2 (KM10.5): TDFX.CKM's exit gives the owner's heap windows back (tdfx3d_module_release). */
void tdfx3d_module_release(void);
static unsigned window_reserves,window_releases;
void *vmm_reserve_mmio(uint32_t cap)
{ window_reserves++; return cap==4096 ? extra_page : m.ram; }
void vmm_release_mmio(void *v,uint32_t cap)
{ assert(v==(cap==4096 ? (void *)extra_page : (void *)m.ram) && m.locks==m.unlocks); window_releases++; }
void *vmm_replace_mmio(void *v,uint32_t cap,uint32_t phys,uint32_t bytes)
{
    assert(bytes<=cap && m.locks==m.unlocks);
    if (bytes==4096) assert(phys==owner_pci.bar[0]+0x201000);
    else assert(phys==owner_engine.fb.phys+FIRST && bytes==BYTES);
    return fail_map ? 0 : v;
}
void vmm_revoke_mmio(void *v,uint32_t b) { assert(v && (b==4096 || b==BYTES)); revokes++; }
int fbdev_render3d_prepare(uint32_t g) { assert(g==42 && !pins); if (deny_pin) return -EBUSY; pins++; return 0; }
void fbdev_render3d_prepared(void) { assert(pins==1); pins--; prepared++; }
int fbdev_render3d_enter(uint32_t g) {
    assert(m.locks==m.unlocks && (pins || !owner_marker ||
        (claim_count && owner_claims[0].state==RS_ACTIVE)));
    return enter(0,g);
}
void fbdev_render3d_leave(void) { leave(0); }
int display_attempt_marker(struct vfs *v,const char *id,uint16_t vendor,uint16_t dev,const char *legacy,bool clear,bool *old,const char *reason)
{
    (void)v;(void)reason; assert(!strcmp(id,"3d-tdfx") && vendor==0x121a && dev==owner_pci.device && !legacy && m.locks==m.unlocks);
    if (clear) { marker_clears++; if (fail_clear) return -EIO; owner_marker=false; return 0; }
    marker_starts++; if (old) *old=previous_marker;
    if (fail_marker) return -EIO;
    owner_marker=true; return 0;
}
static int lend_fifo(struct tdfx_engine *e)
{ assert(e==&owner_engine && m.ddx_fifo==256); m.ddx_fifo=0; m.lends++; return 0; }
static int return_fifo(struct tdfx_engine *e)
{ assert(e==&owner_engine && !m.ddx_fifo); m.ddx_fifo=256; m.returns++; return 0; }
void tdfx_engine_quarantine(struct tdfx_engine *e,const char *why)
{ assert(e==&owner_engine && why); e->active=e->cpu_safe=false; e->quarantined=true; m.quarantines++; }
void kpreempt_point(void) { assert(m.locks==m.unlocks); }
static void bgqual_observe(const char *line);
static char owner_result[768],owner_armed[768];
void klog(const char *fmt,...) {
    assert(m.locks==m.unlocks); char line[768]; va_list ap; va_start(ap,fmt);
    vsnprintf(line,sizeof(line),fmt,ap); va_end(ap); bgqual_observe(line);
    if (strstr(line,"[3d] probe driver=tdfx result=")) strcpy(owner_result,line);
    if (strstr(line,"[3d] probe driver=tdfx phase=armed")) strcpy(owner_armed,line);
}
#define BGQUAL_CLOCK m.clock
#define BGQUAL_LOCKED (m.locks!=m.unlocks)
#define BGQUAL_WRITES m.writes
#include "render3d_bgqual_fixture.h"
extern void tdfx3d_desktop_presented(uint32_t);
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner)
{ assert(owner==MM_IO_REQUEST); void *p=calloc(1,bytes); if (p) live_allocs++; return p; }
void desktop_buffer_free(void *data,uint32_t bytes,enum mm_owner owner)
{ (void)bytes; assert(owner==MM_IO_REQUEST); kfree(data); }
int main(int argc,char **argv)
{
    tdfx3d_precision_gate=true; /* fx-trust-hw: the cases test the oracle */
    assert(argc==2); const char *scenario=argv[1];
    bool h3=strstr(scenario,"h3")!=0;
    /* fx-tdfxold: h3-banshee is a 16-bit Banshee 121a:0003 (one TMU, no TMU1
     * page); h3-velocity the DDX's PCI_CHIP_VELOCITY 121a:0004, Voodoo3 class. */
    bool banshee=h3 && !strncmp(scenario,"h3-banshee",10);
    setup(banshee ? TDFX3D_BANSHEE : h3 ? 0 : 1);
    owner_engine=(struct tdfx_engine){.active=true,.cpu_safe=true,.io=device.io,
        .fb={.phys=0xe0000000,.size=FIRST-8192,.width=96,.height=80,.bpp=h3 ? 16 : 32,.generation=42,
             .red_pos=h3 ? 11 : 16,.red_size=h3 ? 5 : 8,.green_pos=h3 ? 5 : 8,.green_size=h3 ? 6 : 8,.blue_size=h3 ? 5 : 8}};
    owner_pci=(struct pci_func){.vendor=0x121a,.device=h3 ? 5 : 9,.bar={0xf0000000,0xe0000000}};
    /* fx-tdfxall: h5-v4 is the DDX's Voodoo4 identity 121a:0007; h5-v5 a
     * Voodoo5 5500 whose 2D owner proved two dies out of SLI/AA and drives
     * the master die (engine.dies); h5-banshee stays outside the owner. */
    if (strstr(scenario,"v4")) owner_pci.device=7;
    if (strstr(scenario,"v5")) owner_engine.dies=2;
    if (strstr(scenario,"banshee")) owner_pci.device=3;
    if (strstr(scenario,"velocity")) owner_pci.device=4;
    unsigned want_claims=banshee ? 1u : 2u;
    g_boot.display.vram_bytes=FIRST+BYTES;
    memcpy(g_boot.options,"3d=probe",9);
    if (strstr(scenario,"retained")) previous_marker=true;
    if (strstr(scenario,"marker")) fail_marker=true;
    if (strstr(scenario,"clear")) fail_clear=true;
    if (strstr(scenario,"map")) fail_map=true;
    if (strstr(scenario,"activate")) fail_activation=true;
    if (strstr(scenario,"pin")) deny_pin=true;
    if (strstr(scenario,"inventory")) truncate_inventory=true;
    if (strstr(scenario,"fault")) m.after_launch=true;
    if (strstr(scenario,"pixels")) m.drop=true; /* fx-3dquar: restored engine, wrong pixels */
    if (strstr(scenario,"format")) owner_engine.fb.red_pos=0;
    if (strstr(scenario,"fifo")) m.inherited_fifo=256;
    if (strstr(scenario,"ddx")) {
        /* fx-gap61 tdfxddx: the 2D owner keeps FIFO 0 enabled between its
         * requests and lends it for each 3D register section. */
        m.ddx_fifo=256; owner_engine.fifo_release=lend_fifo; owner_engine.fifo_reclaim=return_fifo;
    }
    if (strstr(scenario,"noopt")) g_boot.options[0]=0;
    struct vfs vfs={0};
    if (strstr(scenario,"delayed")) {
        owner_engine.active=false;
        tdfx3d_boot_diagnostic(&owner_engine,&vfs);
        assert(!claim_count && !m.writes);
        owner_engine.active=true;
    }
    tdfx3d_boot_diagnostic(&owner_engine,&vfs);
    bgqual_drain(tdfx3d_desktop_presented,42);
    struct render3d_service *s=calloc(1,sizeof(*s)); assert(s);
    const struct render3d_host host={0,allocate,free_memory,software_clock,0};
    int result=tdfx3d_owner_attach(s,&host,42);
    if (bgqual_test) {
        assert(!strcmp(bgqual_test,"stale") || bgqual_jumped);
        assert(result==-ENODEV && !owner_engine.quarantined && !m.quarantines && !live_allocs && !owner_marker);
        assert(bgqual_jumped ? marker_starts==1 && marker_clears==1 && revokes==2 : !marker_starts && !marker_clears && !revokes);
        free(s);
        printf("PASS background owner tdfx3d_owner_fixture.inc %s restored and refused\n",bgqual_test);
        return 0;
    }
    if (previous_marker || fail_marker || fail_clear) {
        assert(!result && m.draws && !m.quarantines);
        assert(!render3d_close(s) && !tdfx3d_owner_stop(&owner_engine));
        assert(!live_allocs && !pins && m.locks==m.unlocks && revokes==2);
        free(s); puts("PASS 3dfx marker persistence is diagnostic, functional admission preserved"); return 0;
    }
    bool forced=strstr(scenario,"forced")!=0;
    bool good=forced || !strcmp(scenario,"h3-success") || !strcmp(scenario,"h5-success") || !strcmp(scenario,"h5-2dloss") || !strcmp(scenario,"h5-delayed") ||
        !strcmp(scenario,"h5-ddx") || !strcmp(scenario,"h3-ddx") || !strcmp(scenario,"h5-v4") || !strcmp(scenario,"h5-v5") ||
        banshee || !strcmp(scenario,"h3-velocity") || !strncmp(scenario,"h5-reset",8) || !strncmp(scenario,"h3-reset",8);
    if (strstr(scenario,"v4") || strstr(scenario,"v5")) {
        char want[64];
        snprintf(want,sizeof(want),"pci=121a:%04x revision=0 dies=%u ",owner_pci.device,owner_engine.dies);
        assert(strstr(owner_armed,want) && strstr(owner_result,"result=qualified reason=Q1_Q4"));
    }
    if (strstr(scenario,"velocity") || banshee) {
        char want[96];
        snprintf(want,sizeof(want),"pci=121a:%04x revision=0 dies=0 ",owner_pci.device);
        assert(strstr(owner_armed,want) && strstr(owner_result,"result=qualified reason=Q1_Q4"));
        assert(strstr(owner_armed,banshee ? " tmus=1 mmio_extra=0 " : " tmus=2 mmio_extra=4096 "));
        assert(claim_count==want_claims);
    }
    /* A Banshee in a 32-bit mode stays refused: H3 renders RGB565 only. */
    if (!strcmp(scenario,"h5-banshee")) assert(!owner_armed[0] && strstr(owner_result,"result=refused reason=identity_mode_store") && !m.writes);
    if (good) {
        assert(!result && m.draws>0 && m.checks2d>0 && marker_starts==2 && marker_clears==1 && owner_marker);
        struct ciuki_r3d_caps caps; render3d_backend_caps(s,&caps); assert(caps.features);
        /* The attached service carries the chip's feature mask. */
        assert(caps.texture_units==(banshee ? 1u : 2u) && !(caps.features&R3D_TEXTURE1)==banshee &&
            !(s->backend->features&R3D_TEXTURE1)==banshee);
        assert(tdfx3d_owner_attach(s,&host,41)==-ENODEV);
        /* Qualification returned the idle heap to 2D. Reset tests must
         * count only the claims reacquired by the runtime context. */
        unsigned qualification_revokes=revokes;
        if (strstr(scenario,"reset-parked")) {
            struct tdfx3d_experiment *old=s->device;
            assert(old->parked && !old->claimed && !s->ram_bytes);
            unsigned before=m.writes;
            owner_engine.reset_epoch++;
            tdfx3d_owner_reset(&owner_engine);
            tdfx3d_owner_reset_complete(&owner_engine,true);
            assert(!s->backend->recover_service(s,s->device));
            assert(!s->backend && !s->quarantined && !s->ram_bytes && !owner_marker &&
                m.writes==before && revokes==qualification_revokes && !pins);
            bgqual_drain(tdfx3d_desktop_presented,42);
            assert(!tdfx3d_owner_attach(s,&host,42));
            uint32_t context,target;
            assert(!render3d_create_context(s,1,R3D_HARDWARE_REQUIRED,&context));
            assert(!render3d_create_resource(s,1,context,h3 ? R3D_COLOR565 : R3D_COLOR,16,16,0,0,&target));
            struct render3d_request *q=calloc(1,sizeof(*q)); assert(q);
            *q=(struct render3d_request){.target=target,.flags=R3D_CLEAR_COLOR,.clear_color=0xff112233};
            struct render3d_fence f;
            assert(!render3d_submit(s,1,context,q,sizeof(*q),&f));
            assert(render3d_step(s)>0 && !s->quarantined);
            assert(!render3d_close(s) && !tdfx3d_owner_stop(&owner_engine));
            assert(!live_allocs && !pins && !owner_marker && revokes==qualification_revokes+2*want_claims);
            free(q); free(s);
            puts("PASS parked reset retires without unowned writes, freshly qualifies and draws at unchanged mode");
            return 0;
        }
        if (strstr(scenario,"reset-recover") || strstr(scenario,"reset-restore")) {
            uint32_t context,target;
            assert(!render3d_create_context(s,1,R3D_HARDWARE_REQUIRED,&context));
            assert(!render3d_create_resource(s,1,context,h3 ? R3D_COLOR565 : R3D_COLOR,16,16,0,0,&target));
            struct render3d_request *q=calloc(1,sizeof(*q)); assert(q);
            *q=(struct render3d_request){.target=target,.flags=R3D_CLEAR_COLOR,.clear_color=0xff112233};
            struct render3d_fence old_fence;
            assert(!render3d_submit(s,1,context,q,sizeof(*q),&old_fence));
            uint32_t next=s->next_handle; uint64_t sequence=s->sequence;
            unsigned before=m.writes;
            owner_engine.reset_epoch++; owner_engine.cpu_safe=false;
            tdfx3d_owner_reset(&owner_engine);
            assert(!s->admission && s->quarantined && s->queued==1);
            tdfx3d_owner_reset_complete(&owner_engine,false);
            assert(!s->backend->recover_service(s,s->device) && m.writes==before && s->queued==1);
            owner_engine.cpu_safe=true;
            struct tdfx3d_experiment *old=s->device;
            old->guard_offset=4096;
            tdfx3d_owner_reset_complete(&owner_engine,true);
            assert(!s->backend->recover_service(s,s->device) && m.writes==before && s->queued==1);
            old->guard_offset=0;
            tdfx3d_owner_reset_complete(&owner_engine,true);
            owner_engine.reset_epoch++;
            assert(!s->backend->recover_service(s,s->device) && m.writes==before && s->queued==1);
            owner_engine.reset_epoch--;
            s->generation=41;
            assert(!s->backend->recover_service(s,s->device) && m.writes==before && s->queued==1);
            s->generation=42;
            s->drm_users=1;
            assert(s->backend->recover_service(s,s->device)==-EBUSY && m.writes==before);
            s->drm_users=0; deny_pin=true;
            assert(s->backend->recover_service(s,s->device)==-EBUSY && m.writes==before);
            deny_pin=false;
            if (strstr(scenario,"reset-restore")) {
                m.dead=true;
                assert(s->backend->recover_service(s,s->device)==-EIO && s->quarantined && s->queued==1);
                assert(owner_marker && revokes==qualification_revokes && !pins && !owner_engine.cpu_safe && m.writes==before);
                /* Fixture teardown only: an independent external idle proof
                 * retires retained memory; no fresh admission is attempted. */
                m.dead=false; owner_engine.cpu_safe=true;
                assert(!render3d_reset_retire(s) && !tdfx3d_owner_stop(&owner_engine));
                assert(!live_allocs && owner_marker && revokes==qualification_revokes+want_claims);
                free(q); free(s); puts("PASS failed 3D baseline restore retains jobs/claims/marker and closes admission"); return 0;
            }
            assert(!s->backend->recover_service(s,s->device));
            assert(!s->backend && !s->quarantined && !s->queued && !s->ram_bytes && !owner_marker &&
                s->next_handle==next && s->sequence==sequence && revokes==qualification_revokes+want_claims && !pins);
            assert(m.writes>before && !live_allocs && m.locks==m.unlocks);
            /* New Q1-Q4, same mode, fresh lease generations and marker. */
            assert(tdfx3d_backend()->admission_pending(42) && !tdfx3d_backend()->admission_pending(41));
            bgqual_drain(tdfx3d_desktop_presented,42);
            assert(!tdfx3d_backend()->admission_pending(42));
            assert(!tdfx3d_owner_attach(s,&host,42));
            s->next_handle=next; s->sequence=sequence; /* native_refresh preserves these */
            uint32_t fresh;
            assert(!render3d_create_context(s,1,R3D_HARDWARE_REQUIRED,&fresh) && fresh>target);
            assert(render3d_submit(s,1,context,q,sizeof(*q),&old_fence)==-ENOENT);
            assert(!render3d_create_resource(s,1,fresh,h3 ? R3D_COLOR565 : R3D_COLOR,16,16,0,0,&q->target));
            assert(!render3d_submit(s,1,fresh,q,sizeof(*q),&old_fence));
            assert(render3d_step(s)>0 && !s->quarantined);
            assert(!render3d_close(s) && !tdfx3d_owner_stop(&owner_engine));
            assert(!live_allocs && !pins && !owner_marker && revokes==qualification_revokes+3*want_claims && bgqual_reaps==2);
            free(q); free(s);
            puts("PASS reset retires queued work/handles and freshly qualifies/draws at unchanged mode"); return 0;
        }
        if (!strcmp(scenario,"h5-reset")) {
            uint32_t context;
            assert(!render3d_create_context(s,1,R3D_HARDWARE_REQUIRED,&context));
            unsigned before=m.writes;
            owner_engine.cpu_safe=false;
            tdfx3d_owner_reset(&owner_engine);
            assert(!s->admission && s->quarantined && s->faulted && s->contexts[0].failure==-EIO);
            render3d_backend_caps(s,&caps); assert(!caps.features);
            assert(m.writes==before && revokes==qualification_revokes && owner_marker);
            assert(tdfx3d_owner_attach(s,&host,42)==-ENODEV);
            /* Failed reset cannot retire a writer. Successful raw reset
             * proof is supplied by the production-driver fixture. */
            assert(tdfx3d_owner_stop(&owner_engine)==-EIO && revokes==qualification_revokes);
            owner_engine.cpu_safe=true;
            assert(!tdfx3d_owner_stop(&owner_engine) && revokes==qualification_revokes+want_claims);
            assert(!live_allocs && !pins && owner_marker);
            free(s); puts("PASS reset invalidates all native/DRM users before reuse; unproved claims retained"); return 0;
        }
        if (strstr(scenario,"2dloss")) {
            owner_engine.active=false; owner_engine.quarantined=true;
            render3d_backend_caps(s,&caps); assert(!caps.features);
            /* Test model confirms the asynchronous 2D loss immediately
             * revokes the snapshot. Restore the fake idle owner for teardown. */
            owner_engine.active=true; owner_engine.quarantined=false;
        }
        assert(claim_count==want_claims && revokes==want_claims);
        for(unsigned i=0;i<want_claims;i++) assert(owner_claims[i].state==RS_RELEASED);
        /* Cached capabilities are claim-free. An unsuccessful preparation
         * leaves the plan retryable and does not publish an active mapping. */
        deny_pin=true;assert(s->backend->reserve(s->device)==-EBUSY);deny_pin=false;
        assert(!pins && revokes==want_claims);
        assert(!s->backend->reserve(s->device));
        for(unsigned i=0;i<want_claims;i++) assert(owner_claims[i].state==RS_ACTIVE && owner_claims[i].generation==200+i);
        assert(!s->backend->reserve(s->device)); /* first-context admission is idempotent */
        struct render3d_resource *retained=calloc(R3D_RESOURCES,sizeof(*retained));assert(retained);
        retained[0]=(struct render3d_resource){.live=true,.hardware=true};
        s->contexts[R3D_CONTEXTS-1].resources=retained;
        s->backend->unreserve(s->device);
        assert(revokes==want_claims); /* retained hardware objects pin the heap */
        s->contexts[R3D_CONTEXTS-1].resources=NULL;free(retained);
        s->backend->unreserve(s->device);
        assert(!pins && revokes==2*want_claims);
        for(unsigned i=0;i<want_claims;i++) assert(owner_claims[i].state==RS_RELEASED);
        render3d_backend_caps(s,&caps);assert(caps.features); /* parked again */
        assert(!s->backend->reserve(s->device));
        for(unsigned i=0;i<want_claims;i++) assert(owner_claims[i].state==RS_ACTIVE && owner_claims[i].generation==300+i);
        /* fx-kmod K2: the real exit release keeps the windows while the owner holds its claims and aliases. */
        tdfx3d_module_release(); assert(!window_releases);
        if (forced) {
            assert(!tdfx3d_owner_stop(&owner_engine) && !s->admission && owner_marker && marker_clears==1);
            assert(!tdfx3d_owner_retire_marker(&vfs) && !owner_marker && marker_clears==2);
            assert(!tdfx3d_owner_retire_marker(&vfs) && marker_clears==2);
        } else assert(!render3d_close(s) && !owner_marker && marker_clears==2);
        assert(!tdfx3d_owner_stop(&owner_engine)); assert(revokes==3*want_claims);
        assert(tdfx3d_owner_attach(s,&host,42)==-ENODEV);
        assert(!tdfx3d_owner_stop(&owner_engine) && revokes==3*want_claims);
        owner_engine.fb.generation++;
        assert(!tdfx3d_owner_stop(&owner_engine) && revokes==3*want_claims); /* new 2D owner */
        /* After the settled stop every window goes back once (two with the H5 extra page), then nothing. */
        assert(window_reserves==want_claims);
        tdfx3d_module_release(); assert(window_releases==window_reserves);
        tdfx3d_module_release(); assert(window_releases==window_reserves);
    } else {
        assert(result==-ENODEV);
        if (previous_marker || fail_marker || fail_map || fail_activation || deny_pin || truncate_inventory ||
            strstr(scenario,"format") || strstr(scenario,"noopt") || strstr(scenario,"fifo")) assert(!m.draws && !m.writes);
        if (m.after_launch) { assert(owner_marker && owner_engine.quarantined && !revokes); }
        /* fx-3dquar: uncontained keeps the marker and charges 2D; contained
         * clears it, keeps 2D active and returns both claims. */
        if (m.after_launch) assert(strstr(owner_result,"result=failed") && strstr(owner_result,"marker=retained contained=0 accel2d=0"));
        if (m.drop) {
            assert(!owner_marker && !owner_engine.quarantined && owner_engine.active && !m.quarantines && revokes==2 && m.draws);
            assert(strstr(owner_result,"result=refused") && strstr(owner_result,"marker=clear contained=1 accel2d=1"));
        }
        if (fail_clear) assert(owner_marker && !m.quarantines);
    }
    assert(!live_allocs && !pins && m.locks==m.unlocks);
    if (owner_engine.fifo_release) assert(m.lends && m.lends==m.returns && m.ddx_fifo==256);
    free(s); printf("PASS real owner %s claims=%u marker_starts=%u marker_clears=%u draws=%u 2d_checks=%u revokes=%u\n",scenario,claim_count,marker_starts,marker_clears,m.draws,m.checks2d,revokes);
    return 0;
}
