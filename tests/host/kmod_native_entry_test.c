/* Production native attachment hooks: lookup/callback lifetime, every return,
 * and a refused entry before any provider lookup. GPL-2.0-only */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <ciuki/kernel.h>
#include <ciuki/display_driver.h>
#include "../../src/kernel/drivers/video/render3d.h"
static unsigned held, enters, leaves, lookups, calls;
static bool admit=true;
static int answer;
static struct fb_device fb={.present=true,.generation=7};
bool display_driver_enter(struct display_binding_ref *r)
{ enters++;if(!admit)return false;held++;*r=(struct display_binding_ref){1,1};return true; }
void display_driver_leave(const struct display_binding_ref *r)
{ assert(held && r->generation==1);held--;leaves++; }
static int prepare(uint32_t g) {assert(held && g==7);calls++;return answer;}
static bool pending(uint32_t g) {assert(held && g==7);calls++;return answer!=0;}
static int attach(struct render3d_service *s,const struct render3d_host *h,uint32_t g)
{ (void)s;(void)h;return prepare(g); }
static const struct render3d_backend backend={.prepare=prepare,.admission_pending=pending,.attach=attach};
static const struct render3d_backend *backend_get(void) {assert(held);return &backend;}
static const struct render3d_family family={.status=R3D_UNQUALIFIED,.backend=backend_get};
static const struct display_driver driver={.render3d=&family};
const struct display_driver *display_driver_bound(void) {assert(held);lookups++;return &driver;}
const struct fb_device *fbdev_get(void) {assert(held);return &fb;}
void render3d_init(struct render3d_service *s,const struct render3d_host *h,uint32_t g,
                  const struct render3d_backend *b,void *ctx,struct render3d_extent e)
{(void)b;(void)ctx;(void)e;assert(held);*s=(struct render3d_service){.host=*h,.generation=g};}
static void *alloc(void *ctx,size_t n) {(void)ctx;return malloc(n);}
static void free_mem(void *ctx,void *p) {(void)ctx;free(p);}
static uint64_t now(void *ctx) {(void)ctx;return 0;}
int main(void)
{
    const struct render3d_host host={.alloc=alloc,.free=free_mem,.now_us=now};
    struct render3d_service *s=calloc(1,sizeof(*s));assert(s);
    for(unsigned i=0;i<4;i++) {
        answer=i==0?0:i==1?-EIO:i==2?-ENODEV:-EOPNOTSUPP;
        assert(render3d_native_prepare()==answer);
        assert(render3d_native_pending()==(answer!=0));
        assert(render3d_native_init(s,&host)==(answer==-EIO?-EIO:0));
        s->generation=7;
        assert(render3d_native_refresh(s)==(answer==-EIO?-EIO:0));
        assert(!held && enters==leaves);
    }
    fb.present=false;
    assert(render3d_native_init(s,&host)==-ENODEV && !render3d_native_refresh(s));
    assert(!held && enters==leaves);
    unsigned before=lookups, cb=calls, done=leaves;
    admit=false;
    assert(render3d_native_prepare()==-ENODEV && !render3d_native_pending());
    assert(render3d_native_init(s,&host)==-ENODEV && render3d_native_refresh(s)==-ENODEV);
    assert(lookups==before && calls==cb && leaves==done && !held);
    free(s);puts("native 3D: guarded lookups/callbacks, every return, fenced refusal PASS");
}
