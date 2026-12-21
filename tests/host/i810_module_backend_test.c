/* Production i810 Mesa backend over the live DDX/module. The copied-state
 * donor is deliberately absent; entering it is a fixture failure. MIT. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "../../src/kernel/drivers/video/render3d.h"
#include "../../src/kernel/drivers/video/drm/drm.h"
#include "../../src/kernel/drivers/video/i810/mesa_drm.h"
struct fixture {
    struct render3d_service service;
    struct fb_device fb;
    void *client;
    void (*run)(void);
    unsigned presents;
    uint16_t initial, left;
};
static struct fixture f;
unsigned intel_owner_allocation_count(void);
static uint16_t pixel(unsigned x,unsigned y)
{uint16_t p;memcpy(&p,(uint8_t *)f.fb.mapped+y*f.fb.pitch+x*2,2);return p;}
static void *allocate(void *ctx,size_t n) { (void)ctx;return calloc(1,n); }
static void release(void *ctx,void *p) { (void)ctx;free(p); }
void intel_module_backend_begin(void *pixels,uint32_t width,uint32_t height,uint32_t pitch,void (*run)(void))
{
    assert(!f.client);memset(&f,0,sizeof(f));f.service.generation=1;
    f.service.host.alloc=allocate;f.service.host.free=release;f.run=run;
    f.fb=(struct fb_device){.mapped=pixels,.width=width,.height=height,.pitch=pitch,.size=pitch*height,
        .bpp=16,.red_size=5,.green_size=6,.blue_size=5,.red_pos=11,.green_pos=5,.generation=1,.present=true};
    f.initial=pixel(0,0);f.left=pixel(12,22);
}
int intel_module_backend_exchange(void *ctx,struct ciuki_w32_render3d_args *a,void *data)
{
    (void)ctx;
    const struct drm_driver *d=&i810_mesa_drm_driver;
    int e=-EINVAL;
    if(a->kind==CIUKI_DRM_OPEN || a->kind==CIUKI_DRM_QUERY) {
        unsigned allocations=intel_owner_allocation_count();
        assert(!f.client);e=d->open(&f.service,a,data,&f.client);a->context=f.client?1:0;
        if(a->kind==CIUKI_DRM_QUERY)assert(!f.client && intel_owner_allocation_count()==allocations);
    } else if(a->kind==CIUKI_DRM_CLOSE) {e=d->close(f.client);if(!e)f.client=NULL;}
    else if(a->kind==CIUKI_DRM_CONTROL)e=d->control(f.client,a,data,a->bytes);
    else if(a->kind==CIUKI_DRM_UPLOAD || a->kind==CIUKI_DRM_READ)
        e=d->transfer(f.client,a->format,a->resource,data,a->bytes,a->kind==CIUKI_DRM_UPLOAD);
    else if(a->kind==CIUKI_DRM_PRESENT){e=d->present(f.client,&f.fb);if(!e)assert(pixel(0,0)==0x001f);}
    else if(a->kind==CIUKI_DRM_PRESENT_PLANE){e=d->present_plane(f.client,&f.fb,a->resource);if(!e)assert(pixel(0,0)==0x07e0);}
    else if(a->kind==CIUKI_DRM_PRESENT_WINDOW) {
        assert(pixel(0,0)==f.initial); /* SWAP did not publish to the desktop */
        struct render3d_window w={.x=10,.y=20,.count=1};
        w.box[0].x1=13;w.box[0].y1=22;w.box[0].x2=18;w.box[0].y2=25;
        e=d->present_window(f.client,&f.fb,a->resource,&w);
        if(!e){assert(pixel(13,22)==0x001f && pixel(12,22)==f.left && pixel(0,0)==f.initial);a->levels=1;a->width=64;a->height=64;}
    }
    if(!e && (a->kind==CIUKI_DRM_PRESENT || a->kind==CIUKI_DRM_PRESENT_PLANE || a->kind==CIUKI_DRM_PRESENT_WINDOW))f.presents++;
    f.run();return e;
}
void intel_module_backend_end(void) {assert(!f.client && f.presents==3);}
int i8103d_mesa_submit(struct i8103d_device *d,const uint32_t *p,unsigned n) {abort();}
int i8103d_mesa_transfer(struct i8103d_device *d,const struct i810_mesa_config *c,uint32_t p,uint32_t a,void *b,uint32_t n,bool w) {abort();}
int i8103d_mesa_guards(struct i8103d_device *d,const struct i810_mesa_config *c,bool b) {abort();}
int i8103d_mesa_present(struct i8103d_device *d,const struct i810_mesa_config *c,const struct fb_device *fb) {abort();}
int i8103d_mesa_present_plane(struct i8103d_device *d,const struct i810_mesa_config *c,const struct fb_device *fb,uint32_t p) {abort();}
int i8103d_mesa_present_rects(struct i8103d_device *d,const struct i810_mesa_config *c,const struct fb_device *fb,uint32_t p,const uint32_t (*r)[6],unsigned n) {abort();}
int i8103d_mesa_initialize(struct i8103d_device *d,const struct i810_mesa_config *c) {abort();}
