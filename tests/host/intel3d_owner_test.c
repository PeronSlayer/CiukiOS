/* Real owner orchestration over the independent gen2 interpreter.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "intel3d_fixture.inc"
#include "../../src/kernel/drivers/video/intel2d/intel2d.h"
#include <ciuki/desktop.h>
static struct intel_engine shared;
static const struct intel_chip shared_chip={0x3582,0x3580,true,0x01ffffc0u,0};
static unsigned variant,begin_calls,clear_calls,prepared,blocks;
static uint64_t max_blocks;
static unsigned allocation_calls;
static void *allocated[16];
static uint32_t allocated_bytes[16];
void *desktop_buffer_alloc(uint32_t n,enum mm_owner owner)
{
    assert(n && owner==MM_IO_REQUEST && !model.lock);
    unsigned call=allocation_calls++;
    if ((variant==8 && call==0) || (variant==9 && call==1) || (variant==10 && call==6)) return 0;
    void *p=malloc(n);
    if (p) {
        unsigned i=0; while (i<16 && allocated[i]) i++; assert(i<16);
        allocated[i]=p; allocated_bytes[i]=n;
        blocks++; if (blocks>max_blocks) max_blocks=blocks;
    }
    return p;
}
void desktop_buffer_free(void *p,uint32_t n,enum mm_owner owner)
{
    assert(p && blocks && owner==MM_IO_REQUEST && !model.lock);
    unsigned i=0; while (i<16 && allocated[i]!=p) i++; assert(i<16 && allocated_bytes[i]==n);
    allocated[i]=0; blocks--; free(p);
}
void kpreempt_point(void) { assert(!model.lock); }
static void bgqual_observe(const char *line);
static char result3[512];
void klog(const char *fmt,...) {
    char line[512]; va_list ap; va_start(ap,fmt); vsnprintf(line,sizeof(line),fmt,ap);
    va_end(ap); bgqual_observe(line);
    if (strstr(line,"[3d] driver=intel2d result=")) strcpy(result3,line);
}
int fbdev_render3d_prepare(uint32_t generation)
{ assert(generation==42 && !prepared && !model.lock); prepared=1; return 0; }
void fbdev_render3d_prepared(void) { assert(prepared && !model.lock); prepared=0; }
int fbdev_render3d_enter(uint32_t generation)
{ if (variant==6) return -EBUSY; return lock(0,generation); }
void fbdev_render3d_leave(void) { unlock(0); }
int intel2d_3d_link(struct intel_engine **e,void **memory,struct render3d_extent *heap,uint32_t *generation)
{
    *e=&shared; *memory=model.memory; *heap=(struct render3d_extent){FIRST,BYTES}; *generation=42; return 0;
}
bool intel2d_3d_live(uint32_t generation,struct render3d_extent heap)
{
    return model.live && shared.active && !shared.quarantined && generation==42 && heap.first>=FIRST &&
        heap.bytes && (uint64_t)heap.first+heap.bytes<=FIRST+BYTES;
}
int intel2d_3d_memory(bool write,uint32_t at,void *p,unsigned n)
{ return write ? write_memory(0,at,p,n) : read_memory(0,at,p,n); }
int intel2d_3d_submit(const uint32_t *p,unsigned n,uint64_t deadline)
{ return submit(0,p,n,deadline); }
int intel_engine_idle(struct intel_engine *e,uint64_t deadline)
{ assert(e==&shared); return idle_engine(0,deadline); }
int intel_engine_selfcheck(struct intel_engine *e,uint64_t deadline)
{ assert(e==&shared); return selfcheck2d(0,deadline); }
void intel_engine_quarantine(struct intel_engine *e,const char *why)
{ assert(e==&shared && why); e->active=false; e->quarantined=true; quarantine_model(0); }
int display_attempt_marker(struct vfs *vfs,const char *id,uint16_t vendor,uint16_t pci,
                           const char *legacy,bool clear,bool *previous,const char *diagnostic)
{
    assert(vfs && !strcmp(id,"intel3d") && vendor==0x8086 && pci==0x3582 && !legacy && !diagnostic && !model.lock);
    if (clear) { clear_calls++; return variant==3 ? -EIO : 0; }
    begin_calls++; *previous=variant==1;
    return variant==2 ? -EIO : 0;
}
#define BGQUAL_CLOCK model.clock
#define BGQUAL_LOCKED model.lock
#define BGQUAL_WRITES model.writes
#include "render3d_bgqual_fixture.h"
extern void intel3d_desktop_presented(uint32_t);
int main(int argc,char **argv)
{
    assert(argc==2); variant=(unsigned)strtoul(argv[1],0,10); setup();
    intel3d_precision_gate=true; /* fx-trust-hw: the variants test the oracle */
    shared=(struct intel_engine){.chip=&shared_chip,.active=true,.cpu_safe=true,
        .fb={.width=96,.height=80},.io={.now=clock_us}};
    if (variant==4) model.fail_selfcheck=1;
    if (variant==5) model.fail_submit=1;
    if (variant==7) model.revoke_write=2;
    intel3d_bind_vfs((struct vfs *)(uintptr_t)1); intel3d_boot_diagnostic();
    bgqual_drain(intel3d_desktop_presented,42);
    assert(!prepared && !blocks && model.enters==model.leaves);
    struct render3d_service *service=calloc(1,sizeof(*service)); assert(service);
    const struct render3d_host host={0,allocate,release,clock_us,0};
    int e=intel3d_owner_attach(service,&host,42);
    if (bgqual_test) {
        assert(!strcmp(bgqual_test,"stale") || bgqual_jumped);
        assert(e==-ENODEV && !shared.quarantined && !blocks);
        assert(bgqual_jumped ? begin_calls==1 && clear_calls==1 : !begin_calls && !clear_calls);
        free(service);
        printf("PASS background owner intel3d_owner_test.c %s restored and refused\n",bgqual_test);
        return 0;
    }
    if (variant<=3) {
        assert(!e && begin_calls==1 && clear_calls==1 && model.selfchecks==334);
        struct ciuki_r3d_caps caps; render3d_backend_caps(service,&caps);
        assert(caps.max_width==96 && caps.max_height==80 && !caps.texture_units && !(caps.features&R3D_TEXTURED));
        struct intel3d_device *live=service->device;
        assert(live->qualified && live->fullsize_qualified && !live->precision_qualified && live->shadow_baseline);
        assert(intel3d_owner_attach(service,&host,42)==-EBUSY);
        assert(intel3d_owner_attach(service,&host,41)==-ENODEV);
        assert(!render3d_close(service));
        assert(!intel3d_owner_attach(service,&host,42));
        assert(!intel3d_owner_stop() && !live->qualified && live->lost);
        assert(intel3d_owner_attach(service,&host,42)==-ENODEV);
    } else {
        assert(e==-ENODEV);
        if (variant==1 || variant==2 || variant==8) assert(!model.submits && !model.writes && !model.enters);
        /* fx-3dquar: a failed self-check (4) or a revoked lease (7) charges
         * the 2D owner and keeps the marker; a restored submit fault (5) and
         * a busy presenter before any write (6) refuse 3D only. */
        if (variant==4 || variant==7) assert(shared.quarantined && strstr(result3,"result=failed") &&
            strstr(result3,"contained=0 accel2d=0"));
        if (variant==5 || variant==6) assert(!shared.quarantined && shared.active && clear_calls==1 &&
            strstr(result3,"result=refused") && strstr(result3,"marker=0 contained=1 accel2d=1"));
        if (variant==1 || variant==2 || variant==4 || variant==7 || variant==8) assert(!clear_calls);
        if (variant==9 || variant==10) assert(begin_calls==1 && clear_calls==1 && !shared.quarantined);
        if (variant==3) assert(begin_calls==1 && clear_calls==1 && !shared.quarantined);
    }
    unsigned writes=model.writes,submits=model.submits;
    intel3d_boot_diagnostic(); assert(model.writes==writes && model.submits==submits);
    free(service);
    printf("PASS real gen2 owner variant=%u begin=%u clear=%u selfchecks=%u quarantine=%u peak_allocations=%llu\n",
        variant,begin_calls,clear_calls,model.selfchecks,model.quarantines,(unsigned long long)max_blocks);
    return 0;
}
