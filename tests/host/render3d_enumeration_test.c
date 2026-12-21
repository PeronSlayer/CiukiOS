/* Actual GDI format enumeration/provider, with the copied syscall boundary
 * connected to the production owner in savage3d_owner_test.c.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../sdk/win32/gdi32/internal.h"
#include <w32/pixelformat.h>
#include "../../sdk/win32/opengl32/backend.h"
#include <assert.h>
#include <stdlib.h>
struct ciuki_w32_render3d_args;
extern const struct gl_hw_driver *W32API w32_gdi_render3d(unsigned);
static struct dc descriptor_dc;
static struct w32_dib descriptor_bitmap={.width=640,.height=480};
static unsigned held;
void gdi_lock(void) { assert(!held); held=1; }
void gdi_unlock(int *unused) { (void)unused; assert(held); held=0; }
struct dc *gdi_dc(HDC dc) { assert(dc==1); return &descriptor_dc; }
/* No redirected/resident surface: the raw target is this fixture bitmap. */
struct w32_dib *gdi_target_raw(struct dc *dc) { assert(dc==&descriptor_dc); return &descriptor_bitmap; }
void *gdi_alloc(uint32_t bytes) { return calloc(1,bytes); }
void gdi_free(void *p,uint32_t bytes) { (void)bytes; free(p); }
extern int owner_enumeration_exchange(struct ciuki_w32_render3d_args *,void *);
int w32_render3d_host_exchange(struct ciuki_w32_render3d_args *a,void *payload)
{ return owner_enumeration_exchange(a,payload); }
void owner_enumerate_formats(void)
{
    PIXELFORMATDESCRIPTOR p={0};
    int count=DescribePixelFormat(1,1,sizeof(p),&p);
    assert(count==16); /* fx-intelops round 6: gdi32 formats 11-16 (R5-2) */
    for (int i=1;i<=count;i++) assert(DescribePixelFormat(1,i,sizeof(p),&p)==count);
    assert(ChoosePixelFormat(1,&p)>0);
    const struct gl_hw_driver *driver=w32_gdi_render3d(GL_HW_VERSION);
    struct gl_hw_format f={640,480,24,8,0};
    struct gl_hw_caps caps={0};
    assert(driver && !driver->query(1,&f,&caps) && caps.query_error==GL_HW_QUERY_TIMEOUT);
}
