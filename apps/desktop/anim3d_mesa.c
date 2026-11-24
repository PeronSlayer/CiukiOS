/* fx-anim3d: the production 3D backend of the window animations (anim3d.h):
 * sdk/mesa/compositor.c, i.e. the complete Mesa 7.11.2 savage driver, over
 * the native DRM node /dev/dri/card0 (CIUKI_SYS_DEVCTL W32_RENDER3D, the
 * copied record channel the WGL personality uses, with the desktop's own
 * token CIUKI_DRM_DESKTOP_TOKEN). The node is opened on first use and kept
 * for the session; the DRM client exists only while an animation draws.
 * SPDX-License-Identifier: MIT */
#include "desktop.h"
#include "anim3d.h"
#include "../../sdk/mesa/compositor.h"
#include "../../sdk/mesa/driver.h"
#include <ciuki/audio.h>   /* ciuki_devctl */
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

/* The desktop's Mesa adapter registry (sdk/mesa/drivers.c's role): the
 * Savage family alone, the one whose kernel module carries the desktop's
 * client and its box copy (savage3d_owner.c present_window) and whose
 * animation stream the host replay proves (tests/host/mesa_anim3d_test.c).
 * Defining it here keeps the other families' drivers out of the desktop's
 * link; QUERY refuses any other family (compositor.c cm_comp_query). */
extern const struct cm_driver cm_savage_driver;
const struct cm_driver *const cm_drivers[]={&cm_savage_driver,0};

static struct {
    int fd;
    struct cm_comp *comp;
} m={.fd=-1};

static int exchange(void *opaque, struct ciuki_w32_render3d_args *a, void *data)
{
    (void)opaque;
    if (m.fd<0) {
        m.fd=open("/dev/dri/card0",O_RDWR);
        if (m.fd<0) return errno ? -errno : -ENODEV;
    }
    a->header=(struct ciuki_w32_header){1,sizeof(*a),W32_RENDER3D,0};
    a->action=CIUKI_R3D_DRM;
    a->address=(uint32_t)(uintptr_t)data;
    a->result=a->error=0;
    if (ciuki_devctl(m.fd,W32_RENDER3D,a,sizeof(*a))<0) return errno ? -errno : -EIO;
    return a->error ? -(int)a->error : a->result ? 0 : -EIO;
}
/* round 5 (anim3d.h): the same minimum card heap on both sides. */
_Static_assert(DESK_GPU_HEAP_MIN==CM_COMP_HEAP_MIN,"anim3d.h and sdk/mesa/compositor.h disagree on the minimum card heap");
static struct cm_comp_config config(uint32_t w, uint32_t h, uint32_t generation, uint32_t keep_rows)
{
    return (struct cm_comp_config){.width=w,.height=h,.generation=generation,.token=CIUKI_DRM_DESKTOP_TOKEN,.keep_rows=keep_rows};
}
static int query(void *ctx, uint32_t w, uint32_t h, uint32_t generation, uint32_t keep_rows, uint32_t *texture_bytes)
{
    (void)ctx;
    struct cm_comp_config c=config(w,h,generation,keep_rows);
    return cm_comp_query(exchange,NULL,&c,texture_bytes);
}
static int open_client(void *ctx, uint32_t w, uint32_t h, uint32_t generation, uint32_t keep_rows)
{
    (void)ctx;
    if (m.comp) { cm_comp_close(m.comp); m.comp=NULL; }
    struct cm_comp_config c=config(w,h,generation,keep_rows);
    return cm_comp_open(&m.comp,exchange,NULL,&c);
}
static int image(void *ctx, const uint32_t *pixels, uint32_t stride, uint32_t w, uint32_t h)
{ (void)ctx; return m.comp ? cm_comp_image(m.comp,pixels,stride,w,h) : -ENODEV; }
static int load(void *ctx, unsigned strip)
{ (void)ctx; return m.comp ? cm_comp_load(m.comp,strip) : -ENODEV; }
static int draw(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h)
{ (void)ctx; return m.comp ? cm_comp_draw(m.comp,x,y,w,h,256) : -ENODEV; }
/* round 2: the opening motion's last frame (anim3d.h draw_exact): w, h are
 * the image's own size, so the draw is at scale one. */
static int draw_exact(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h)
{ (void)ctx; (void)w; (void)h; return m.comp ? cm_comp_draw_exact(m.comp,x,y) : -ENODEV; }
static int probe(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h)
{ (void)ctx; return m.comp ? cm_comp_probe(m.comp,x,y,w,h) : -ENODEV; }
static int present(void *ctx, int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    (void)ctx;
    if (!m.comp) return -ENODEV;
    const int32_t box[1][4]={{x1,y1,x2,y2}};
    return cm_comp_present(m.comp,box,1);
}
/* round 3 (section 16.9): the asynchronous copy (1 while queued), the
 * finish before the desktop's CPU presents, the strips kept for an image
 * now at another address (anim3d.h). */
static int present_async(void *ctx, int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    (void)ctx;
    if (!m.comp) return -ENODEV;
    const int32_t box[1][4]={{x1,y1,x2,y2}};
    return cm_comp_present_async(m.comp,box,1);
}
static int finish(void *ctx)
{ (void)ctx; return m.comp ? cm_comp_finish(m.comp) : -ENODEV; }
static int retain(void *ctx, const uint32_t *pixels, uint32_t stride, uint32_t w, uint32_t h)
{ (void)ctx; return m.comp ? cm_comp_retain(m.comp,pixels,stride,w,h) : -ENODEV; }
/* round 4 (anim3d.h clear): the box filled by the engine's solid fill. */
static int clear(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h)
{ (void)ctx; return m.comp ? cm_comp_clear(m.comp,x,y,w,h) : -ENODEV; }
static void close_client(void *ctx)
{
    (void)ctx;
    if (m.comp) cm_comp_close(m.comp);
    m.comp=NULL;
}
/* The backend's name is the stack, not a family (DM12, test_display_driver_names:
 * the family is the registry above, the kernel's QUERY answers which one is bound). */
const struct desk_gpu_backend desk_gpu_mesa={.name="mesa",.query=query,.texture_need=cm_comp_texture_need,
    .open=open_client,.image=image,.load=load,.probe=probe,.draw=draw,.draw_exact=draw_exact,.present=present,.close=close_client,
    .present_async=present_async,.finish=finish,.retain=retain,.clear=clear};
