/* Complete release save/restore -> actual VIA master/module/DMA model.
 * Screen registration/VT dispatch is deliberately not substituted here.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#include "xddx_dri.h"
#include "via_driver.h"
#include "via_drm.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "via_drm_replay.h"

struct xddx *xddx_current;
static struct xddx server;
static struct xddx_services services;
static struct xddx_driver driver;
static ScrnInfoRec scrn;
static VIARec via;
static struct buffer_object bo;
static void *snapshot_raw, *snapshot;
static unsigned alignment, allocations, frees, maps, unmaps, commands, retries;
static bool refuse_alloc, refuse_map, retry_sync, freeze_clock, refuse_stop;
static bool refuse_dma_free;
static unsigned dma_allocations, dma_frees;
static uint64_t clock_us, step_us, command_delay;
static uint8_t expected[8192];

void *xddx_malloc(size_t bytes)
{
    if(refuse_alloc)return NULL;
    assert(!snapshot_raw);
    snapshot_raw=uc_replay_native_alloc(bytes+4096);
    assert(snapshot_raw);
    memset(snapshot_raw,0xa5,bytes+4096);
    snapshot=(uint8_t *)snapshot_raw+alignment;
    allocations++;
    return snapshot;
}
void xddx_free(void *p)
{
    assert(p==snapshot && snapshot_raw);
    uc_replay_native_free(snapshot_raw);snapshot_raw=snapshot=NULL;frees++;
}
static void *dma_allocate(void *ctx,size_t bytes)
{ (void)ctx;dma_allocations++;return xddx_malloc(bytes); }
static int dma_free(void *ctx,void *p,size_t bytes)
{
    (void)ctx;assert(bytes==bo.size+16 && p==snapshot);
    if(refuse_dma_free)return -16;
    dma_frees++;xddx_free(p);return 0;
}
void *drm_bo_map(ScrnInfoPtr s,struct buffer_object *b)
{
    assert(s==&scrn && b==&bo);maps++;
    return refuse_map?NULL:(uint8_t *)uc_replay_native_vram()+b->offset;
}
void drm_bo_unmap(ScrnInfoPtr s,struct buffer_object *b)
{ assert(s==&scrn && b==&bo);unmaps++; }
void xf86DrvMsg(int i,MessageType t,const char *fmt,...)
{ (void)i;(void)t;(void)fmt; }
int drmCommandWriteRead(int fd,unsigned long command,void *data,unsigned long bytes)
{
    assert(fd==32);
    assert((command==DRM_VIA_DMA_BLIT && bytes==sizeof(drm_via_dmablit_t)) ||
           (command==DRM_VIA_BLIT_SYNC && bytes==sizeof(drm_via_blitsync_t)));
    commands++;
    if(retries && (!retry_sync || command==DRM_VIA_BLIT_SYNC)){retries--;return -11;}
    int result=uc_replay_native_command(command,data);
    clock_us+=command_delay;
    return result;
}
int drmCommandWrite(int fd,unsigned long command,void *data,unsigned long bytes)
{
    assert(fd==32 && command==DRM_VIA_DMA_INIT && bytes==sizeof(drm_via_dma_init_t));
    if(refuse_stop && ((drm_via_dma_init_t *)data)->func==VIA_CLEANUP_DMA)return -16;
    return uc_replay_native_command(command,data);
}
static uint64_t now(void *ctx)
{ (void)ctx;if(!freeze_clock)clock_us+=step_us;return clock_us+uc_replay_native_now(); }
static void reset(void)
{
    assert(!snapshot_raw);
    via=(VIARec){0};bo=(struct buffer_object){.offset=0x100000,.size=sizeof(expected)};
    scrn=(ScrnInfoRec){.driverPrivate=&via};
    via.driOffScreenMem=&bo;via.drmmode.fd=32;
    services=(struct xddx_services){.now_us=now,.dma_alloc=dma_allocate,.dma_free=dma_free};
    server=(struct xddx){.sv=&services,.driver=&driver,.state=XDDX_ACTIVE};
    xddx_current=&server;
    allocations=frees=maps=unmaps=commands=retries=0;
    dma_allocations=dma_frees=0;refuse_dma_free=false;
    refuse_alloc=refuse_map=retry_sync=freeze_clock=false;clock_us=command_delay=0;step_us=1;
    for(unsigned i=0;i<sizeof(expected);i++)expected[i]=(i*37u+(i>>3))&255;
    memcpy((uint8_t *)uc_replay_native_vram()+bo.offset,expected,sizeof(expected));
}
static void restore_and_check(void)
{
    memset((uint8_t *)uc_replay_native_vram()+bo.offset,0x33,sizeof(expected));
    viaDRIOffscreenRestore(&scrn);
    assert(!memcmp((uint8_t *)uc_replay_native_vram()+bo.offset,expected,sizeof(expected)));
    assert(!via.driOffScreenSave && !via.native_dri_snapshot_bo && !via.native_dri_snapshot_bytes &&
        !via.native_dri_snapshot_offset);
    assert(!snapshot_raw && allocations==frees && !via.native_vt_failed && !server.fault);
    assert(!via.native_dri_snapshot_allocation && !via.native_dri_snapshot_dma);
}
int main(void)
{
    /* The master comes from the complete upstream DRI unit and real Linux
     * module; the replay fixture closes its temporary client before use. */
    assert(uc_replay_owner_start(0x100000,15u<<20));
    for(alignment=0;alignment<16;alignment++)for(unsigned dma=0;dma<2;dma++) {
        reset();via.drmVerMajor=dma?2:1;via.drmVerMinor=11;
        viaDRIOffscreenSave(&scrn);
        assert(via.driOffScreenSave==snapshot && via.native_dri_snapshot_bo==&bo);
        assert(via.native_dri_snapshot_bytes==bo.size && !server.fault && maps==1 && unmaps==1);
        uint8_t *saved=(void *)(((uintptr_t)snapshot+15)&~(uintptr_t)15);
        assert(!memcmp(saved,expected,sizeof(expected)));
        for(uint8_t *p=snapshot_raw;p<saved;p++)assert(*p==0xa5);
        for(unsigned i=0;i<16;i++)assert(saved[sizeof(expected)+i]==0xa5);
        assert(commands==(dma?2u:0u));uc_replay_native_drain();restore_and_check();
        assert(dma_allocations==dma && dma_frees==dma);
    }
    reset();via.drmVerMajor=2;via.drmVerMinor=11;services.dma_alloc=NULL;
    viaDRIOffscreenSave(&scrn);
    assert(via.native_vt_failed && !allocations && !maps && !commands);
    reset();via.drmVerMajor=2;via.drmVerMinor=11;services.dma_free=NULL;
    viaDRIOffscreenSave(&scrn);
    assert(via.native_vt_failed && !allocations && !dma_allocations && !commands);
    reset();via.drmVerMajor=2;via.drmVerMinor=11;refuse_map=true;refuse_dma_free=true;
    viaDRIOffscreenSave(&scrn);
    assert(via.native_vt_failed && snapshot && via.native_dri_snapshot_allocation==bo.size+16 &&
        via.native_dri_snapshot_dma && !commands && !frees);
    refuse_dma_free=false;assert(!dma_free(NULL,snapshot,bo.size+16));
    reset();via.drmVerMajor=2;via.drmVerMinor=11;
    viaDRIOffscreenSave(&scrn);uc_replay_native_drain();refuse_dma_free=true;
    viaDRIOffscreenRestore(&scrn);
    assert(via.native_vt_failed && snapshot && via.native_dri_snapshot_bo==&bo &&
        via.native_dri_snapshot_dma && !dma_frees && unmaps==2);
    server.fault=NULL;unsigned before_maps=maps;viaDRIOffscreenRestore(&scrn);
    assert(snapshot && maps==before_maps && !dma_frees);
    refuse_dma_free=false;assert(!dma_free(NULL,snapshot,bo.size+16));
    reset();refuse_alloc=true;viaDRIOffscreenSave(&scrn);
    assert(via.native_vt_failed && !snapshot && !maps && !commands);
    reset();refuse_map=true;viaDRIOffscreenSave(&scrn);
    assert(via.native_vt_failed && !snapshot && allocations==frees && maps==1 && !commands);
    reset();bo.size=UINT32_MAX;viaDRIOffscreenSave(&scrn);
    assert(via.native_vt_failed && !allocations && !maps && !commands);
    reset();bo.size=0;viaDRIOffscreenSave(&scrn);
    assert(via.native_vt_failed && !allocations && !maps && !commands);
    reset();bo.offset=UINT32_MAX-16;viaDRIOffscreenSave(&scrn);
    assert(via.native_vt_failed && !allocations && !maps && !commands);
    reset();via.driOffScreenMem=NULL;viaDRIOffscreenSave(&scrn);
    assert(via.native_vt_failed && !allocations && !maps && !commands);
    reset();viaDRIOffscreenSave(&scrn);void *retained=snapshot;
    viaDRIOffscreenSave(&scrn);
    assert(via.native_vt_failed && snapshot==retained && allocations==1 && !frees);
    server.fault=NULL;viaDRIOffscreenRestore(&scrn);
    assert(snapshot==retained && !frees); /* private quarantine persists */
    xddx_free(snapshot);via.driOffScreenSave=NULL;
    reset();viaDRIOffscreenSave(&scrn);retained=snapshot;
    struct buffer_object replacement=bo;via.driOffScreenMem=&replacement;
    unsigned mapped_before=maps;viaDRIOffscreenRestore(&scrn);
    assert(via.native_vt_failed && snapshot==retained && !frees && maps==mapped_before);
    xddx_free(snapshot);via.driOffScreenSave=NULL;
    reset();viaDRIOffscreenSave(&scrn);retained=snapshot;bo.offset+=16;
    viaDRIOffscreenRestore(&scrn);assert(via.native_vt_failed && snapshot==retained && !frees);
    xddx_free(snapshot);via.driOffScreenSave=NULL;
    reset();via.drmVerMajor=2;via.drmVerMinor=11;services.now_us=NULL;
    viaDRIOffscreenSave(&scrn);
    assert(via.native_vt_failed && snapshot && !commands && !frees && !unmaps);
    xddx_free(snapshot);via.driOffScreenSave=NULL;
    reset();viaDRIOffscreenSave(&scrn);retained=snapshot;bo.size--;
    viaDRIOffscreenRestore(&scrn);assert(via.native_vt_failed && snapshot==retained && !frees);
    xddx_free(snapshot);via.driOffScreenSave=NULL;
    reset();viaDRIOffscreenSave(&scrn);retained=snapshot;refuse_map=true;
    viaDRIOffscreenRestore(&scrn);assert(via.native_vt_failed && snapshot==retained && !frees);
    xddx_free(snapshot);via.driOffScreenSave=NULL;
    /* Positive EAGAIN recovery reaches the actual module. */
    reset();via.drmVerMajor=2;via.drmVerMinor=11;retries=3;
    viaDRIOffscreenSave(&scrn);assert(commands==5 && !server.fault);
    uc_replay_native_drain();restore_and_check();
    /* Rejected submission is never CPU-copied; iteration bound also works
     * with a frozen platform clock. No device request was accepted here. */
    reset();via.drmVerMajor=2;via.drmVerMinor=11;retries=10000;freeze_clock=true;
    viaDRIOffscreenSave(&scrn);
    assert(commands==4096 && via.native_vt_failed && server.engine_timeouts==1 && snapshot && !frees && !unmaps);
    xddx_free(snapshot);via.driOffScreenSave=NULL;
    reset();via.drmVerMajor=2;via.drmVerMinor=11;retries=10000;step_us=100000;
    viaDRIOffscreenSave(&scrn);
    assert(commands && commands<6 && via.native_vt_failed && server.engine_timeouts==1 && snapshot && !frees);
    xddx_free(snapshot);via.driOffScreenSave=NULL;
    /* A provider returning success after the total deadline must not hide
     * the overrun merely because it never returned EAGAIN. */
    reset();via.drmVerMajor=2;via.drmVerMinor=11;command_delay=500001;
    viaDRIOffscreenSave(&scrn);
    assert(commands==1 && via.native_vt_failed && snapshot && server.engine_timeouts==1 && !frees && !unmaps);
    uc_replay_native_drain();xddx_free(snapshot);via.driOffScreenSave=NULL;
    /* An accepted transfer with a refused completion retains its mapped BO
     * and backing even if the device completed; fault clearing cannot lift
     * the private quarantine. Drain the real provider before fixture-only
     * disposal, never call a production recovery path. */
    reset();via.drmVerMajor=2;via.drmVerMinor=11;retries=10000;retry_sync=true;freeze_clock=true;
    viaDRIOffscreenSave(&scrn);retained=snapshot;
    assert(commands==4097 && via.native_vt_failed && snapshot && !frees && !unmaps);
    uc_replay_native_drain();server.fault=NULL;viaDRIOffscreenRestore(&scrn);
    assert(snapshot==retained && !frees);xddx_free(snapshot);via.driOffScreenSave=NULL;
    reset();server.state=XDDX_BORROWED_3D;viaDRIOffscreenSave(&scrn);
    assert(!allocations && !maps && !commands);
    reset();server.state=XDDX_AWAY;viaDRIOffscreenSave(&scrn);
    assert(!allocations && !maps && !commands);
    via.native_vt_entering=TRUE;viaDRIOffscreenSave(&scrn);assert(snapshot);restore_and_check();
    /* A rejected STOP cannot clear the driver's ring-active record or
     * authorize later VT/free stages. The real provider remains running. */
    reset();DRIInfoRec info={0};VIADRIRec client={0};
    info.devPrivate=&client;via.pDRIInfo=&info;client.ringBufActive=1;
    refuse_stop=true;assert(uc_replay_native_ring_ready());
    VIADRIRingBufferCleanup(&scrn);
    assert(client.ringBufActive && uc_replay_native_ring_ready() && via.native_vt_failed && server.fault);
    /* Fixture-only retry uses the actual module. This is completion/cleanup
     * evidence; it does not lift the driver's retained quarantine. */
    refuse_stop=false;VIADRIRingBufferCleanup(&scrn);
    assert(!client.ringBufActive && !uc_replay_native_ring_ready() && via.native_vt_failed);
    reset();via.pDRIInfo=&info;via.agpEnable=TRUE;via.agpSize=30u<<20;
    via.drmVerMajor=2;via.drmVerMinor=11;via.ChipId=0x3122;
    assert(VIADRIRingBufferInit(&scrn) && client.ringBufActive && uc_replay_native_ring_ready());
    assert(!uc_replay_owner_stop());
    puts("OpenChrome actual DRI offscreen: all alignments, CPU and real master DMA, balanced maps, allocation/map/extent cuts, bounded retries, retained uncertain completion and ownership refusal PASS");
    return 0;
}
