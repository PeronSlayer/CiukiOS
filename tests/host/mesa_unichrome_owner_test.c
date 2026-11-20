/* SPDX-License-Identifier: MIT; production module/dispatcher/owner, fake PCI. */
#include <ciuki/kernel.h>
#include "unichrome3d_fake.h"
#include "src/kernel/drivers/video/drm/drm.h"
static const struct render3d_host host={&uc_fake,uc_alloc,uc_free,uc_clock,0};
int main(void) {
    setbuf(stdout,NULL);uc_prepare(64,64);
    uc_fake.heap.bytes=63u*1024u*1024u;uc_device.heap=uc_fake.heap;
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
    assert((uint64_t)info.heap_first+info.heap_bytes==32u*1024u*1024u);
    a.kind=CIUKI_DRM_OPEN;
    assert(drm_dispatch(s,7,&a,&info,sizeof(info),&uc_framebuffer,false)==-EACCES);
    assert(!s->drm && !s->next_handle && !uc_allocations && uc_fake.writes==writes);
    assert(!drm_dispatch(s,7,&a,&info,sizeof(info),&uc_framebuffer,true) && a.context==1);
    unsigned live=uc_allocations;assert(live>=4);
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
    free(uc_fake.scanout);uc_fake.scanout=NULL;free(s);uc_finish();
    puts("VIA production owner: QUERY/OPEN, guards, unaligned copied transfers, pid/lease/token/generation/handle, original PCI parser, baseline/2D restore, bad tail, failed idle retention and revoked-admission retirement PASS");
}
