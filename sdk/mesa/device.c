/* SPDX-License-Identifier: MIT
 * No client GPU mapping: texture dirtiness uploads only the changed object;
 * software span access synchronizes attachments only when Mesa requests it. */
#include "device.h"
#include "driver.h"
#include <stdlib.h>
#include <string.h>
struct cm_device {
    const struct cm_driver *driver;
    cm_exchange exchange;
    void *opaque;
    struct ciuki_w32_render3d_args request;
    struct ciuki_drm_info info;
    struct cm_display display;
    unsigned char *scratch;
    unsigned char *staging; /* fx-q3mesa3: retained wire record (cm_device_staging) */
    size_t staging_bytes;
    int error,probe;
};
static int exchange(struct cm_device *d,struct ciuki_w32_render3d_args *a,void *data) {
    if(d->probe) return -13; /* No hardware operation on capability contexts. */
    if(d->error && a->kind!=CIUKI_DRM_CLOSE) return d->error;
    a->header=(struct ciuki_w32_header){1,sizeof(*a),W32_RENDER3D,0};
    a->action=CIUKI_R3D_DRM; a->context=d->request.context;
    a->token=d->request.token; a->generation=d->request.generation;
    a->width=d->request.width; a->height=d->request.height;
    int e=d->exchange(d->opaque,a,data);
    return e;
}
/* fx-q3mesa3: each record is one W32_RENDER3D system call, one display
 * worker job and, on Savage, one engine barrier and drawing claim. Records
 * use the family's kernel bound (Savage 256 KiB: a 256x256 RGBA8888 mip
 * chain is 2 records instead of 6); 64 KiB for every other family. */
static int transfer(struct cm_device *d,unsigned plane,unsigned offset,void *data,unsigned bytes,int write) {
    unsigned char *p=data;
    unsigned limit=d->driver->transfer_bytes;
    if(limit<4096 || limit>262144) limit=65536;
    while(bytes) {
        unsigned n=bytes>limit?limit:bytes;
        struct ciuki_w32_render3d_args a={.kind=write?CIUKI_DRM_UPLOAD:CIUKI_DRM_READ,
            .resource=offset,.format=plane,.bytes=n};
        int e=exchange(d,&a,p); if(e) return e;
        offset+=n; p+=n; bytes-=n;
    }
    return 0;
}
static int upload(void *opaque,uint32_t offset,const void *data,uint32_t bytes) {
    struct cm_device *d=opaque;
    const struct ciuki_drm_info *i=&d->info;
    if(offset>=i->texture && bytes<=i->texture_bytes && offset-i->texture<=i->texture_bytes-bytes)
        return transfer(d,CIUKI_DRM_TEXTURE,offset-i->texture,(void *)data,bytes,1);
    /* fx-agpport: a texture Mesa placed in its AGP heap (SAVAGE_AGP_HEAP). */
    if(i->agp_texture_bytes && offset>=i->agp_texture && bytes<=i->agp_texture_bytes &&
       offset-i->agp_texture<=i->agp_texture_bytes-bytes)
        return transfer(d,CIUKI_DRM_AGP_TEXTURE,offset-i->agp_texture,(void *)data,bytes,1);
    return -22;
}
static int spans(void *opaque,int write) {
    struct cm_device *d=opaque;
    unsigned width=d->info.width,height=d->info.height,pitch=d->info.aperture_pitch;
    unsigned plane_bytes=height*pitch;
    for(unsigned plane=0;plane<3;plane++) {
        unsigned bpp=plane==2?(d->info.depth_bits==16?2:4):d->info.color_bits/8;
        unsigned row=width*bpp,rows_per=65536/row;
        for(unsigned y=0;y<height;) {
            unsigned rows=height-y<rows_per?height-y:rows_per;
            unsigned char *alias=d->display.aperture+plane*plane_bytes+y*pitch;
            if(write) for(unsigned i=0;i<rows;i++) memcpy(d->scratch+i*row,alias+i*pitch,row);
            int e=transfer(d,CIUKI_DRM_FRONT+plane,y*row,d->scratch,rows*row,write);
            if(e) return e;
            if(!write) for(unsigned i=0;i<rows;i++) memcpy(alias+i*pitch,d->scratch+i*row,row);
            y+=rows;
        }
    }
    return 0;
}
/* fx-q3mesa3: a family's wire encoder copies each command buffer into one
 * record (Savage: ~22 a frame in Quake III, up to 320 KiB). The record is
 * retained and grown to the largest size used instead of a malloc/free
 * pair per control through Wine msvcrt's private heap. Controls of one
 * device are serialized by its caller (WGL lock / native GL ownership). */
void *cm_device_staging(void *opaque,size_t bytes) {
    struct cm_device *d=opaque;
    if(!d || !bytes) return NULL;
    if(bytes>d->staging_bytes) {
        unsigned char *larger=malloc(bytes); if(!larger) return NULL;
        free(d->staging); d->staging=larger; d->staging_bytes=bytes;
    }
    return d->staging;
}
static int control_exchange(void *opaque,struct ciuki_w32_render3d_args *a,void *data)
{ return exchange(opaque,a,data); }
static int control(void *opaque,unsigned command,void *data,size_t bytes)
{
    struct cm_device *d=opaque;
    return d->driver->wire_control(d,control_exchange,command,data,bytes);
}
static struct cm_device *device_open(cm_exchange call,void *opaque,const struct ciuki_w32_render3d_args *request,int probe) {
    if(!call || !request) return NULL;
    struct cm_device *d=calloc(1,sizeof(*d)); if(!d) return NULL;
    d->exchange=call; d->opaque=opaque; d->request=*request;
    struct ciuki_w32_render3d_args a=*request;
    a.kind=probe?CIUKI_DRM_QUERY:CIUKI_DRM_OPEN; a.bytes=sizeof(d->info);
    if(exchange(d,&a,&d->info)) { free(d); return NULL; }
    d->request.context=a.context; d->probe=probe;
    const struct ciuki_drm_info *i=&d->info;
    for(unsigned n=0;cm_drivers[n];n++) if(cm_drivers[n]->id==i->driver) d->driver=cm_drivers[n];
    uint64_t end=(uint64_t)i->heap_first+i->heap_bytes;
    uint64_t alias=(uint64_t)i->aperture_pitch*i->height*5;
    if(i->version!=CIUKI_DRM_VERSION || !d->driver || (!probe && i->generation!=request->generation) ||
        i->width!=request->width || i->height!=request->height || i->color_bits!=request->format ||
        i->depth_bits!=request->levels || !i->width || !i->height || i->width>2048 || i->height>2048 ||
        !i->aperture_pitch || i->aperture_pitch<i->width*4u || end>32u*1024u*1024u ||
        alias>80u*1024u*1024u || i->agp_texture_bytes>256u*1024u*1024u ||
        (!i->agp_texture_bytes && i->agp_texture) || ((i->agp_texture|i->agp_texture_bytes)&4095u) ||
        (uint64_t)i->agp_texture+i->agp_texture_bytes>0x100000000ull) { cm_device_close(d); return NULL; }
    d->display=(struct cm_display){.driver=i->driver,.chipset=i->chipset,.width=i->width,.height=i->height,
        .color_bits=i->color_bits,.depth_bits=i->depth_bits,.front=i->front,.back=i->back,.depth=i->depth,
        .color_pitch=i->color_pitch,.depth_pitch=i->depth_pitch,.texture=i->texture,.texture_bytes=i->texture_bytes,
        .framebuffer_bytes=(uint32_t)end,.aperture_bytes=(uint32_t)alias,.aperture_pitch=i->aperture_pitch,
        .read_only=probe,.opaque=d,.ioctl=control,.upload=probe?NULL:upload,.span=probe?NULL:spans,
        .agp_texture=i->agp_texture,.agp_texture_bytes=i->agp_texture_bytes};
    d->display.framebuffer=calloc(1,(size_t)end);
    d->display.aperture=calloc(1,(size_t)alias); d->scratch=malloc(65536);
    /* The RAM image of the AGP heap Mesa writes textures into; only
     * dirty texture objects are copied to the kernel (cm_texture_update). */
    if(i->agp_texture_bytes) d->display.agp=calloc(1,i->agp_texture_bytes);
    if(!d->display.framebuffer || !d->display.aperture || !d->scratch ||
       (i->agp_texture_bytes && !d->display.agp)) { cm_device_close(d); return NULL; }
    return d;
}
struct cm_device *cm_device_open(cm_exchange call,void *opaque,const struct ciuki_w32_render3d_args *r) { return device_open(call,opaque,r,0); }
struct cm_device *cm_device_probe(cm_exchange call,void *opaque,const struct ciuki_w32_render3d_args *r) { return device_open(call,opaque,r,1); }
void cm_device_close(struct cm_device *d) {
    if(!d) return;
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_CLOSE};
    if(!d->probe) (void)exchange(d,&a,NULL);
    free(d->staging); free(d->scratch); free(d->display.agp); free(d->display.aperture); free(d->display.framebuffer); free(d);
}
struct cm_context *cm_device_context(struct cm_device *d,struct cm_context *share,int double_buffer,unsigned alpha,unsigned stencil) {
    if(!d) return NULL;
    struct cm_display display=d->display; display.double_buffer=double_buffer;
    display.alpha_bits=alpha;display.stencil_bits=stencil;
    return cm_create(&display,share);
}
int cm_device_present(struct cm_device *d) {
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_PRESENT}; return exchange(d,&a,NULL);
}
int cm_device_present_plane(struct cm_device *d,unsigned plane) {
    if(plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK) return -22;
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_PRESENT_PLANE,.resource=plane};
    return exchange(d,&a,NULL);
}
int cm_device_matches(const struct cm_device *d,const struct ciuki_w32_render3d_args *a) {
    return d && d->request.token==a->token && d->request.generation==a->generation &&
        d->request.width==a->width && d->request.height==a->height && d->request.format==a->format && d->request.levels==a->levels;
}
