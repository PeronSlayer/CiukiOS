/* SPDX-License-Identifier: MIT
 * Production family registration and dispatcher, private RAM owner fixture. */
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/rage128/rage3d.h"
#include "mesa_r128_mock.h"
static unsigned char *memory;
static struct r128_mesa_config active;
static unsigned guards_checked,presented,reserves,unreserves;
static void extents(const struct r128_mesa_config *c,uint32_t at[5],uint32_t bytes[5]) {
    unsigned rows=(c->height+15u)&~15u;
    at[0]=c->front;at[1]=c->back;at[2]=c->depth;at[3]=c->dma_first;at[4]=c->texture;
    bytes[0]=bytes[1]=(c->color_pitch*rows+4095u)&~4095u;
    bytes[2]=(c->depth_pitch*rows+4095u)&~4095u;bytes[3]=16384;bytes[4]=c->texture_bytes;
}
static int init(void *ctx,const struct r128_mesa_config *c) {
    struct mock *m=ctx;m->config=*c;active=*c;
    memset(memory+c->heap_first,0,c->heap_bytes);
    uint32_t at[5],bytes[5];extents(c,at,bytes);
    for(unsigned i=0;i<5;i++) {
        memset(memory+at[i]-4096,0x5a,4096);memset(memory+at[i]+bytes[i],0x5a,4096);
    }
    return 0;
}
static int guards(void *ctx,const struct r128_mesa_config *c) {
    (void)ctx;guards_checked++;
    uint32_t at[5],bytes[5];extents(c,at,bytes);
    for(unsigned i=0;i<5;i++) for(unsigned j=0;j<4096;j++)
        if(memory[at[i]-4096+j]!=0x5a || memory[at[i]+bytes[i]+j]!=0x5a) return -5;
    return 0;
}
static int transfer(void *ctx,const struct r128_mesa_config *c,uint32_t plane,uint32_t at,void *data,uint32_t bytes,int write) {
    (void)ctx;
    unsigned base=plane==CIUKI_DRM_TEXTURE?c->texture:plane==CIUKI_DRM_FRONT?c->front:plane==CIUKI_DRM_BACK?c->back:c->depth;
    if(write) memcpy(memory+base+at,data,bytes);else memcpy(data,memory+base+at,bytes);return 0;
}
static int present(void *ctx,const struct r128_mesa_config *c,const struct fb_device *fb) {
    (void)ctx;assert(c->width<=fb->width && c->height<=fb->height);presented++;return 0;
}
static bool qualified(void *device,uint32_t gen) {
    struct r1283d_device *d=device;return d->mesa_owner->ready && d->mesa_owner->generation==gen;
}
static int reserve(void *device) { (void)device;reserves++;return 0; }
static void unreserve(void *device) { (void)device;unreserves++; }
static bool gone(uint32_t p,uint32_t t,uint32_t g) { (void)p;(void)t;(void)g;return false; }
int main(void) {
    setbuf(stdout,NULL);
    struct mock m={0};memory=malloc(0x1000000);assert(memory);memset(memory,0xdd,0x1000000);
    struct r128_mesa_owner o={.transport={.ctx=&m,.submit=submit,.idle=idle},.chipset=0x5046,.generation=7,.ready=1,
        .initialize=init,.guards=guards,.transfer=transfer,.present=present};
    struct r1283d_device d={.mesa_owner=&o};
    const struct render3d_backend backend={.drm=&r128_mesa_drm_driver,.qualified=qualified,.reserve=reserve,.unreserve=unreserve};
    struct render3d_service *s=calloc(1,sizeof(*s));assert(s);
    s->backend=&backend;s->device=&d;s->generation=7;s->admission=true;s->heap_first=0x100000;s->heap_end=0x1000000;
    s->host=(struct render3d_host){.ctx=&m,.alloc=allocate,.free=deallocate};
    /* fx-d3d89 round 4: the screen has the depth the client opens with (drm.c refuses another at OPEN). */
    struct fb_device fb={.width=640,.height=480,.bpp=32,.generation=7};struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=4,.generation=7,
        .width=640,.height=480,.format=32,.levels=24,.bytes=sizeof(info)};
    assert(drm_dispatch(s,10,&a,&info,sizeof(info),&fb,false)==-13 && !m.allocations);
    o.ready=0;assert(drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true)==-13);o.ready=1;
    a.kind=CIUKI_DRM_QUERY;assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && info.driver==6 && !s->drm && !m.allocations);
    a.kind=CIUKI_DRM_OPEN;assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && a.context==1);
    assert(!memory[active.front] && !memory[active.back] && !memory[active.depth] && !memory[active.texture]);
    assert(drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true)==-16);
    struct cm_r128_wire w={.version=1,.argument={R128_BACK,0x12345678,0,0xffffffffu,0xffffffffu},
        .state={.boxes={{0,0,640,480}},.nbox=1}};
    a.kind=CIUKI_DRM_CONTROL;a.resource=DRM_R128_CLEAR;a.format=0;a.bytes=sizeof(w);
    assert(drm_dispatch(s,11,&a,&w,sizeof(w),&fb,true)==-13);
    a.token++;assert(drm_dispatch(s,10,&a,&w,sizeof(w),&fb,true)==-13);a.token--;
    a.context++;assert(drm_dispatch(s,10,&a,&w,sizeof(w),&fb,true)==-13);a.context--;
    a.generation++;assert(drm_dispatch(s,10,&a,&w,sizeof(w),&fb,true)==-13);a.generation--;
    assert(!drm_dispatch(s,10,&a,&w,sizeof(w),&fb,true) && m.clears==1);
    a.format=1;assert(drm_dispatch(s,10,&a,&w,sizeof(w),&fb,true)==-22);a.format=0;
    uint32_t pixel=0xcafebabe;a.kind=CIUKI_DRM_UPLOAD;a.format=CIUKI_DRM_TEXTURE;a.bytes=4;a.resource=0;
    assert(!drm_dispatch(s,10,&a,&pixel,4,&fb,true));pixel=0;a.kind=CIUKI_DRM_READ;
    assert(!drm_dispatch(s,10,&a,&pixel,4,&fb,true) && pixel==0xcafebabe);
    a.resource=info.texture_bytes-3;assert(drm_dispatch(s,10,&a,&pixel,4,&fb,true)==-22);a.resource=0;
    for(unsigned plane=CIUKI_DRM_FRONT;plane<=CIUKI_DRM_DEPTH;plane++) {
        a.format=plane;a.kind=CIUKI_DRM_UPLOAD;pixel=0x98765432;
        assert(!drm_dispatch(s,10,&a,&pixel,4,&fb,true));a.kind=CIUKI_DRM_READ;pixel=0;
        assert(!drm_dispatch(s,10,&a,&pixel,4,&fb,true) && pixel==0x98765432);
        a.resource=640u*480u*4-3;assert(drm_dispatch(s,10,&a,&pixel,4,&fb,true)==-22);a.resource=0;
    }
    a.format=99;assert(drm_dispatch(s,10,&a,&pixel,4,&fb,true)==-22);a.format=0;
    a.kind=CIUKI_DRM_PRESENT;a.bytes=0;assert(!drm_dispatch(s,10,&a,NULL,0,&fb,true) && presented==1);
    unsigned held=m.allocations,unreserved=unreserves;
    memory[active.back-1]^=1;a.kind=CIUKI_DRM_CLOSE;assert(drm_dispatch(s,10,&a,NULL,0,&fb,true)==-5 && s->drm && m.allocations==held && unreserves==unreserved);
    assert(s->quarantined && !s->admission && !o.ready);
    memory[active.back-1]^=1;m.stuck=1;assert(drm_close_service(s)==-5 && s->drm && m.allocations==held);m.stuck=0;
    assert(!drm_close_service(s) && !s->drm && !m.allocations && unreserves==reserves);
    o.ready=1;s->quarantined=false;s->admission=true; /* explicit owner requalification in the fixture */
    a.kind=CIUKI_DRM_OPEN;a.format=32;a.bytes=sizeof(info);
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true));
    m.fail_submit=1;a.kind=CIUKI_DRM_CONTROL;a.resource=DRM_R128_CLEAR;a.format=0;a.bytes=sizeof(w);
    assert(drm_dispatch(s,10,&a,&w,sizeof(w),&fb,true)==-5 && !s->admission && s->quarantined && !o.ready);
    m.stuck=1;drm_reap(s,gone);assert(s->drm && m.allocations);m.stuck=0;drm_reap(s,gone);
    assert(!s->drm && !m.allocations && unreserves==reserves && guards_checked>=4);
    free(s);free(memory);puts("r128 owner/dispatcher: lease, pid, token, generation, handles, extents, guards, retention and quarantine PASS");
}
