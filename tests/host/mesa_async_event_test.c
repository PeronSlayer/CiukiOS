/* SPDX-License-Identifier: MIT
 * Include the production port once to seed only its otherwise unreachable
 * 32-bit exhaustion boundary. No alternative verifier implementation. */
#include "../../src/kernel/drivers/video/s3savage/mesa_drm.c"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
struct model { uint64_t tail,done; unsigned submits,waits; int failure; };
static void *allocate(void *ctx,size_t n) { (void)ctx; return calloc(1,n); }
static void deallocate(void *ctx,void *p) { (void)ctx; free(p); }
static int submit(void *ctx,const uint32_t *p,unsigned n)
{ struct model *m=ctx; assert(p && n);m->submits++;m->tail++;return 0; }
static uint64_t tail(void *ctx) { return ((struct model *)ctx)->tail; }
static int wait_ticket(void *ctx,uint64_t t)
{ struct model *m=ctx;assert(t<=m->tail);m->waits++;if(m->failure)return m->failure;m->done=t;return 0; }
int main(void)
{
    struct model model={0};
    struct mesa_drm_config c={.chipset=7,.width=640,.height=480,.color_bits=32,.depth_bits=24,
        .heap_first=0x100000,.heap_bytes=0xf00000,.front=0x100000,.back=0x230000,.depth=0x360000,
        .color_pitch=2560,.depth_pitch=2560,.texture=0x490000,.texture_bytes=0xb00000};
    struct mesa_drm_host h={&model,allocate,deallocate,submit,tail,wait_ticket,NULL,NULL,NULL};
    struct mesa_drm *m=mesa_drm_create(&h,&c);assert(m && !mesa_drm_start(m));
    drm_savage_cmd_header_t cmd[2]={0};cmd[0].clear0.cmd=SAVAGE_CMD_CLEAR;
    cmd[0].clear0.flags=SAVAGE_BACK;cmd[1].clear1.mask=UINT32_MAX;cmd[1].clear1.value=0x12345678;
    struct drm_clip_rect box={0,0,640,480};
    drm_savage_cmdbuf_t b={.cmd_addr=cmd,.size=2,.box_addr=&box,.nbox=1};
    assert(!mesa_drm_ioctl(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b)) && model.tail==1 && !model.done);
    m->upstream.event_counter=65534;
    drm_savage_event_emit_t e={0};
    assert(!mesa_drm_ioctl(m,DRM_SAVAGE_BCI_EVENT_EMIT,&e,sizeof(e)) && e.count==65535 && !model.waits && model.submits==1);
    uint32_t first=e.count;
    assert(!mesa_drm_ioctl(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b)) && model.tail==2 && !model.done);
    assert(!mesa_drm_ioctl(m,DRM_SAVAGE_BCI_EVENT_EMIT,&e,sizeof(e)) && e.count==65537 && !model.waits);
    drm_savage_event_wait_t w={.count=first};model.failure=-EIO;
    assert(mesa_drm_ioctl(m,DRM_SAVAGE_BCI_EVENT_WAIT,&w,sizeof(w))==-EIO && !m->completed_event);
    model.failure=0;
    assert(!mesa_drm_ioctl(m,DRM_SAVAGE_BCI_EVENT_WAIT,&w,sizeof(w)) && model.done==1 && m->completed_event==first);
    for(unsigned i=0;i<66;i++) assert(!mesa_drm_ioctl(m,DRM_SAVAGE_BCI_EVENT_EMIT,&e,sizeof(e)));
    assert(m->event_count==64 && m->completed_event>first);
    unsigned waits=model.waits;
    assert(!mesa_drm_ioctl(m,DRM_SAVAGE_BCI_EVENT_WAIT,&w,sizeof(w)) && model.waits==waits);
    for(unsigned i=0;i<3;i++) {
        w.count=i==0?0:i==1?65536:UINT32_MAX;
        assert(mesa_drm_ioctl(m,DRM_SAVAGE_BCI_EVENT_WAIT,&w,sizeof(w))==-EINVAL && model.waits==waits);
    }
    assert(!mesa_drm_ioctl(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b)) && model.tail==3 && model.done==2);
    assert(!mesa_drm_ioctl(m,DRM_SAVAGE_BCI_EVENT_EMIT,&e,sizeof(e)));
    w.count=e.count;assert(!mesa_drm_ioctl(m,DRM_SAVAGE_BCI_EVENT_WAIT,&w,sizeof(w)) && model.done==3);
    m->upstream.event_wrap=65535;m->upstream.event_counter=65535;
    waits=model.waits;
    assert(mesa_drm_ioctl(m,DRM_SAVAGE_BCI_EVENT_EMIT,&e,sizeof(e))==-ENOSPC && model.waits==waits && model.submits==3);
    mesa_drm_destroy(m);
    h.wait=NULL;assert(!mesa_drm_create(&h,&c));
    puts("Async logical events: physical ticket snapshots, failure propagation, 16-bit wrap, ledger pressure/completed-prefix, zero/future rejection and 32-bit exhaustion PASS");
    return 0;
}
