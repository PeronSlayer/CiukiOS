/* SPDX-License-Identifier: MIT; production module/dispatcher/owner, fake PCI. */
#include <ciuki/kernel.h>
#include "unichrome3d_fake.h"
#include "src/kernel/drivers/video/drm/drm.h"
#ifdef VIA_OWNER_RING
#include "via_drm_replay.h"
#include "src/kernel/drivers/video/unichrome/via_drm/uc_via_drm.h"
static unsigned ring_claims;
static unsigned sarea_calls,sarea_closes;
static bool sarea_mapped;
static int ring_start(struct uc_engine *e,uint32_t first,uint32_t bytes)
{ e->drm=uc_replay_owner_start(first,bytes);return 0; }
static int ring_stop(struct uc_engine *e)
{ int err=uc_replay_owner_stop();if(!err)e->drm=NULL;return err; }
static int ring_idle(struct uc_engine *e)
{ ring_claims++;int err=uc_via_engine_claim(e->drm);if(!err)uc_via_engine_release(e->drm);return err; }
static void unlocked(void *ctx) { (*(unsigned *)ctx)++; }
static void *ring_map_create(void *p)
{ assert(p==uc_via_sarea(uc_engine.drm));return p; }
static int ring_map_control(void *p,uint32_t pid,uint32_t command,void *record,uint32_t bytes)
{
    assert(p==uc_via_sarea(uc_engine.drm) && pid==7);sarea_calls++;
    if(command==CIUKI_DRM_IOCTL_MAP) {
        assert(bytes==sizeof(struct ciuki_drm_map) && !sarea_mapped);
        ((struct ciuki_drm_map *)record)->address=0x23450000;sarea_mapped=true;
    } else {
        assert(command==CIUKI_DRM_IOCTL_UNMAP && bytes==sizeof(struct ciuki_drm_unmap) && sarea_mapped);
        sarea_mapped=false;
    }
    return 0;
}
static int ring_map_close(void *p)
{ assert(p==uc_via_sarea(uc_engine.drm) && !sarea_mapped);sarea_closes++;return 0; }
#endif
static const struct render3d_host host={&uc_fake,uc_alloc,uc_free,uc_clock,0};
int main(void) {
    setbuf(stdout,NULL);uc_prepare(64,64);
#ifdef VIA_OWNER_RING
    uc_fake.heap.bytes=15u*1024u*1024u;
    uc_engine.drm_start=ring_start;uc_engine.drm_stop=ring_stop;uc_engine.drm_quiesce=ring_idle;
    uc_engine.drm_map_create=ring_map_create;uc_engine.drm_map_control=ring_map_control;uc_engine.drm_map_close=ring_map_close;
#else
    uc_fake.heap.bytes=63u*1024u*1024u;
#endif
    uc_device.heap=uc_fake.heap;
    uc_fake.ram=realloc(uc_fake.ram,uc_fake.heap.bytes);assert(uc_fake.ram);
    assert(!uc3d_probe(&uc_device,&host));uc_device.mesa_chipset=0x3122;
    struct render3d_service *s=calloc(1,sizeof(*s));assert(s);
    render3d_init(s,&host,42,uc3d_backend(),&uc_device,uc_device.heap);
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_QUERY,.token=9,.generation=42,
        .width=64,.height=64,.format=32,.levels=24,.bytes=sizeof(info)};
    unsigned writes=uc_fake.writes;
    /* The approved metadata query needs no presentation lease or client. */
    assert(!drm_dispatch(s,7,&a,&info,sizeof(info),&uc_framebuffer,false));
    assert(!s->drm && !s->next_handle && !uc_allocations && uc_fake.writes==writes);
    assert(!drm_dispatch(s,7,&a,&info,sizeof(info),&uc_framebuffer,true));
    assert(info.driver==5 && info.chipset==0x3122 && !uc_allocations && uc_fake.writes==writes);
    assert((uint64_t)info.heap_first+info.heap_bytes==
#ifdef VIA_OWNER_RING
        16u*1024u*1024u
#else
        32u*1024u*1024u
#endif
    );
    a.kind=CIUKI_DRM_OPEN;
    assert(drm_dispatch(s,7,&a,&info,sizeof(info),&uc_framebuffer,false)==-EACCES);
    assert(!s->drm && !s->next_handle && !uc_allocations && uc_fake.writes==writes);
    assert(!drm_dispatch(s,7,&a,&info,sizeof(info),&uc_framebuffer,true) && a.context==1);
    unsigned live=uc_allocations;assert(live>=4);
#ifdef VIA_OWNER_RING
    struct ciuki_drm_wait_vblank vb={.type=1,.sequence=1};unsigned unlocked_calls=0;
    assert(!drm_wait_vblank(s,7,&a,&vb,unlocked,&unlocked_calls) && vb.sequence>=1 && unlocked_calls==1);
    assert(drm_wait_vblank(s,8,&a,&vb,unlocked,&unlocked_calls)==-EACCES && unlocked_calls==2);
    struct ciuki_drm_map map={.bytes=8192,.prot=3};
    a.kind=CIUKI_DRM_CONTROL;a.format=0;a.resource=CIUKI_DRM_IOCTL_MAP;a.bytes=sizeof(map);
    assert(drm_dispatch(s,8,&a,&map,sizeof(map),&uc_framebuffer,true)==-EACCES && !sarea_calls);
    assert(!drm_dispatch(s,7,&a,&map,sizeof(map),&uc_framebuffer,true) && map.address==0x23450000 && sarea_calls==1);
    struct ciuki_drm_unmap unmap={.address=map.address,.bytes=map.bytes};
    a.resource=CIUKI_DRM_IOCTL_UNMAP;a.bytes=sizeof(unmap);
    assert(!drm_dispatch(s,7,&a,&unmap,sizeof(unmap),&uc_framebuffer,true) && !sarea_mapped && sarea_calls==2);
#endif
    uint32_t pixels[3]={0xaabbccdd,0x12345678,0x98765432},copy[3]={0};
    a.kind=CIUKI_DRM_UPLOAD;a.format=CIUKI_DRM_TEXTURE;a.resource=3;a.bytes=sizeof(pixels);
    assert(!drm_dispatch(s,7,&a,pixels,sizeof(pixels),&uc_framebuffer,true));
    a.kind=CIUKI_DRM_READ;
    assert(!drm_dispatch(s,7,&a,copy,sizeof(copy),&uc_framebuffer,true) && !memcmp(copy,pixels,sizeof(copy)));
    assert(drm_dispatch(s,8,&a,copy,sizeof(copy),&uc_framebuffer,true)==-EACCES);
    a.token++;assert(drm_dispatch(s,7,&a,copy,sizeof(copy),&uc_framebuffer,true)==-EACCES);a.token--;
    a.generation++;assert(drm_dispatch(s,7,&a,copy,sizeof(copy),&uc_framebuffer,true)==-EACCES);a.generation--;
    a.context++;assert(drm_dispatch(s,7,&a,copy,sizeof(copy),&uc_framebuffer,true)==-EACCES);a.context--;
    a.resource=info.texture_bytes-4;assert(drm_dispatch(s,7,&a,copy,sizeof(copy),&uc_framebuffer,true)==-EINVAL);
    /* Original PCI parser -> qualified owner's transport and restore chain. */
    uint32_t packet[]={0xf0000001,0x300,0xf0000006,0x11223344,0xf000000b,0,
        0xf000000c,info.front>>3,0xf000000d,info.front>>3,
        0xf000000e,0x80000000u|((info.color_pitch/8)<<16)|(info.color_pitch/8),
        0xf0000002,0,0xf0000003,0,0xf0000004,0,0xf0000000,0xf0002001};
    a.kind=CIUKI_DRM_CONTROL;a.format=0;a.resource=10;a.bytes=sizeof(packet);
    assert(!drm_dispatch(s,7,&a,packet,sizeof(packet),&uc_framebuffer,true));
    assert(uc_memread(&uc_fake,info.front,4)==0x11223344 && !uc_device.dirty && uc_engine.cpu_safe);
    assert(uc_fake.regs[UC_MODE/4]==0x12340000);
    uint32_t bad[sizeof(packet)/4+1];memcpy(bad,packet,sizeof(packet));bad[sizeof(packet)/4]=0xdeadbeef;
    writes=uc_fake.writes;a.bytes=sizeof(bad);
    assert(drm_dispatch(s,7,&a,bad,sizeof(bad),&uc_framebuffer,true)==-EINVAL && uc_fake.writes==writes);
#ifdef VIA_OWNER_RING
    a.bytes=sizeof(packet);a.resource=8;
    assert(!drm_dispatch(s,7,&a,packet,sizeof(packet),&uc_framebuffer,true));
    struct uc_via_stats ring_stats;uc_via_stats_get(uc_engine.drm,&ring_stats);
    assert(ring_stats.ring_submissions==1 && !ring_stats.lost && ring_claims && !uc_device.dirty && uc_engine.cpu_safe);
    a.bytes=0;a.resource=9;
    assert(!drm_dispatch(s,7,&a,NULL,0,&uc_framebuffer,true));
    assert(!uc_device.dirty && uc_engine.cpu_safe && uc_fake.regs[UC_MODE/4]==0x12340000);
#endif
    /* Actual GPU blitter copies the nominated intact plane directly to
     * scanout. Distinct source bytes expose a wrong-plane or extra swap. */
    uc_fake.scanout_bytes=uc_framebuffer.size;uc_fake.scanout=calloc(1,uc_fake.scanout_bytes);assert(uc_fake.scanout);
    uc_memwrite(&uc_fake,info.front,0x13579bdf,4);uc_memwrite(&uc_fake,info.back,0x2468ace0,4);
    a.kind=CIUKI_DRM_PRESENT_PLANE;a.resource=CIUKI_DRM_BACK;a.bytes=0;
    unsigned copies=uc_fake.copies;
    int presented=drm_dispatch(s,7,&a,NULL,0,&uc_framebuffer,true);
    if(presented)fprintf(stderr,"selected back presentation error=%d dirty=%u qualified=%u lost=%u\n",presented,uc_device.dirty,uc_device.qualified,uc_device.lost);
    assert(!presented);
    assert(uc_fake.copies==copies+1 && uc_memread(&uc_fake,0,4)==0x2468ace0);
    assert(uc_memread(&uc_fake,info.front,4)==0x13579bdf && uc_memread(&uc_fake,info.back,4)==0x2468ace0);
    a.resource=CIUKI_DRM_FRONT;
    assert(!drm_dispatch(s,7,&a,NULL,0,&uc_framebuffer,true));
    assert(uc_fake.copies==copies+2 && uc_memread(&uc_fake,0,4)==0x13579bdf);
    assert(uc_memread(&uc_fake,info.front,4)==0x13579bdf && uc_memread(&uc_fake,info.back,4)==0x2468ace0);
    /* Retirement remains possible after qualification/admission revocation. */
    uc_device.qualified=false;s->admission=false;uc_fake.busy=true;
    assert(drm_close_service(s)<0 && s->drm && uc_allocations==live);
    uc_fake.busy=false;
    /* mesalock: a refused presenter retires without a section (as before);
     * a granted one retires inside it. */
    unsigned locks=uc_fake.locks;uc_fake.refuse_locks=1;uc_fake.busy=true;
    assert(drm_close_service(s)<0 && s->drm && uc_fake.locks==locks);
    uc_fake.refuse_locks=0;uc_fake.busy=false;
    assert(!drm_close_service(s) && !s->drm && !uc_allocations);
    assert(uc_fake.locks==locks+1 && uc_fake.unlocks==uc_fake.locks);
#ifdef VIA_OWNER_RING
    assert(!uc_engine.drm && ring_claims>4 && sarea_closes==1);
    puts("VIA production owner: actual OpenChrome master and complete module, CMDBUFFER/FLUSH in presenter transaction, native/PIO quiesce and restore, authenticated SAREA copyout, shared DRM vblank and reverse teardown PASS");
#endif
    free(uc_fake.scanout);uc_fake.scanout=NULL;free(s);uc_finish();
    puts("VIA production owner: QUERY/OPEN, guards, unaligned copied transfers, pid/lease/token/generation/handle, original PCI parser, baseline/2D restore, bad tail, failed idle retention and revoked-admission retirement PASS");
}
