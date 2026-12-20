/* Native provider release errors, without a GPU or Linux object model.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xddx_dri.h"
#include "drm_linux.h"
#include "nv61.h"
#include "linuxdrm.h"
#include <nouveau_drm.h>
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#define GEM_INFO DRM_IOWR(DRM_COMMAND_BASE + DRM_NOUVEAU_GEM_INFO, struct drm_nouveau_gem_info)
static unsigned live, pins, views, unpin_calls, unmap_calls;
static int map_error, unmap_error, unpin_error, cursor_error;
static char pixels[4096];
static void *allocate(void *ctx, size_t n)
{ (void)ctx; void *p=calloc(1,n);if(p)live++;return p; }
static void release(void *ctx, void *p, size_t n)
{ (void)ctx;(void)n;assert(live);live--;free(p); }
struct linuxdrm_device *nv61_device(struct nv61 *n)
{ return (struct linuxdrm_device *)n; }
int linuxdrm_open_display(struct linuxdrm_device *d,uint32_t pid,struct linuxdrm_file **out)
{ (void)pid;*out=(struct linuxdrm_file *)d;return 0; }
int linuxdrm_close(struct linuxdrm_file *f) { assert(f);return 0; }
long linuxdrm_read(struct linuxdrm_file *f,linuxdrm_u64 a,uint32_t n,const struct linuxdrm_user *u)
{ (void)f;(void)a;(void)n;(void)u;return -11; }
int linuxdrm_ioctl(struct linuxdrm_file *f,uint32_t cmd,void *arg,uint32_t n,linuxdrm_u64 a,const struct linuxdrm_user *u)
{
    (void)f;(void)n;(void)a;(void)u;
    if(cmd==DRM_IOCTL_MODE_CURSOR)return cursor_error;
    assert(cmd==GEM_INFO);
    struct drm_nouveau_gem_info *i=arg;i->map_handle=4096;i->size=sizeof(pixels);return 0;
}
int nv61_cpu_reach(struct nv61 *n,struct linuxdrm_file *f,uint32_t h,void **pin)
{ (void)n;(void)f;assert(h==7);pins++;*pin=pixels;return 0; }
int nv61_cpu_release_checked(struct nv61 *n,void *pin)
{
    (void)n;assert(pin==pixels);unpin_calls++;
    if(unpin_error)return unpin_error;
    assert(pins);pins--;return 0;
}
int linuxdrm_bo_vmap(struct linuxdrm_file *f,uint32_t h,struct linuxdrm_bo_view *v)
{
    (void)f;assert(h==7);
    if(map_error)return map_error;
    views++;v->pixels=pixels;v->bytes=sizeof(pixels);return 0;
}
int linuxdrm_bo_vunmap_checked(struct linuxdrm_file *f,struct linuxdrm_bo_view *v)
{
    (void)f;assert(v->pixels==pixels);unmap_calls++;
    if(unmap_error)return unmap_error;
    assert(views);views--;memset(v,0,sizeof(*v));return 0;
}
int main(void)
{
    const struct xddx_services services={.alloc=allocate,.free=release};
    const struct xddx_drm_ops *ops=&nouveau_ddx_drm_ops;
    const int cursor_errors[]={-4,-11,-12,-22,-5,-110};
    for(unsigned i=0;i<sizeof(cursor_errors)/sizeof(*cursor_errors);i++) {
        struct xddx owner={.sv=&services};xddx_current=&owner;
        struct nouveau_ddx_drm d={.device=(struct nv61 *)&owner,.pci={.vendor=0x10de}};
        void *file=NULL;assert(!ops->open(&d,"nouveau",NULL,&file));
        cursor_error=cursor_errors[i];
        struct drm_mode_cursor cursor={0};
        assert(ops->ioctl(&d,file,DRM_IOCTL_MODE_CURSOR,&cursor,sizeof(cursor))==cursor_error);
        assert(!!owner.fault==(cursor_error!=-4 && cursor_error!=-11));
        assert(!ops->close(&d,file));xddx_free_all();assert(!live);
    }
    cursor_error=0;
    for(unsigned scenario=0;scenario<5;scenario++) {
        struct xddx owner={.sv=&services};xddx_current=&owner;
        struct nouveau_ddx_drm d={.device=(struct nv61 *)&owner,.pci={.vendor=0x10de}};
        void *file=NULL,*address=NULL,*lease=NULL;
        pins=views=unpin_calls=unmap_calls=0;map_error=unmap_error=unpin_error=0;
        assert(!ops->open(&d,"nouveau",NULL,&file));
        struct drm_nouveau_gem_info info={.handle=7};
        assert(!ops->ioctl(&d,file,GEM_INFO,&info,sizeof(info)));
        if(scenario>=3)map_error=-12;
        if(scenario==4)unpin_error=-5;
        int e=ops->map(&d,file,4096,sizeof(pixels),&address,&lease);
        if(scenario>=3) {
            assert(e==-12 && !address && !lease);
            if(scenario==3) {
                assert(!pins && !d.mappings && !d.retained_mappings && !owner.fault);
                assert(!ops->close(&d,file));
            } else {
                assert(pins==1 && d.mappings==1 && d.retained_mappings && owner.fault && !d.views);
                assert(ops->close(&d,file)==-16);
            }
        } else {
            assert(!e && address==pixels && lease && pins==1 && views==1 && d.views==1);
            if(scenario==1)unmap_error=-5;
            if(scenario==2)unpin_error=-5;
            e=ops->unmap(&d,lease);
            if(!scenario) {
                assert(!e && !pins && !views && !d.views && !d.mappings && !owner.fault);
                assert(!ops->close(&d,file));
            } else {
                assert(e==-5 && d.mappings==1 && owner.fault && pins==1);
                assert(views==(scenario==1) && d.views==views);   /* round A6: the owner's hold count */
                unsigned uc=unmap_calls,pc=unpin_calls;
                assert(ops->unmap(&d,lease)==-5 && unmap_calls==uc && unpin_calls==pc);
                assert(ops->close(&d,file)==-16);
            }
        }
        /* The entire fake owner ends after the retention assertions. No
         * hardware or Linux object backs its counters or allocation list. */
        xddx_free_all();xddx_current=NULL;assert(!live);
    }
    puts("Nouveau DRM provider: checked unmap/unpin, no retry after partial release, failed-map retention PASS");
    return 0;
}
