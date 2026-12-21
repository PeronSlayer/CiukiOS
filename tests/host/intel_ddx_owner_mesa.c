/* SPDX-License-Identifier: MIT
 * fx-intelops round 6 item D: Mesa 7.11.2 i810 (sdk/mesa/drivers/i810, the
 * DRI driver over cm_display) as a client of the live Linux v6.1.100 i810
 * DRM module whose X DRI1 master (xf86-video-intel 2.21.15 i810_dri.c on
 * xorg-server 1.7.7 dri.c) published the screen. In CiukiOS the cm_display
 * callbacks are opengl32's side of CIUKI_R3D_DRM, which the kernel's
 * i810/mesa_drm.c hands to i810/mesa_module.c while the module is live
 * (module_open, control, module_transfer); here they call mesa_module.c
 * directly, with the same plane geometry as module_transfer.
 * Compiled apart from the X server's headers and linked through a localized
 * partial link (test_intel_ddx.py), so Mesa's libdrm personality never meets
 * the server's. */
#define USE_MGL_NAMESPACE 1
#include <GL/gl.h>
#include "ciuki_mesa.h"
#include "src/kernel/drivers/video/i810/mesa_module.h"
#include "intel_ddx_owner_mesa.h"
#include "glx_wire.h"
#include "driver.h"
extern const struct cm_driver cm_i810_driver;
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

struct client {
    struct i810_mesa_module *module;
    struct i810_mesa_module_screen screen;
    unsigned char *planes;
    void (*run)(void);
    struct intel_owner_mesa_stats *stats;
    unsigned fail_op;
    int exited;
};
static int control(void *ctx, unsigned cmd, void *data, size_t bytes)
{
    struct client *c = ctx;
    c->stats->ioctls++;
    if(cmd==CM_I810_GLX_COMMAND) {
        struct cm_i810_glx_wire *w=data;
        if(c->exited)return 0; /* host cleanup of the simulated dead process */
        if(w->op==c->fail_op)return -12;
    } else if(c->exited) { fprintf(stderr,"dead frontend attempted GPU work\n");abort(); }
    int e = i810_mesa_module_control(c->module, cmd, data, (uint32_t)bytes);
    if(cmd==CM_I810_GLX_COMMAND) {
        struct cm_i810_glx_wire *w=data;
        if(w->op<13 && !e)c->stats->glx_ops[w->op]++;
        if(e){c->stats->glx_error=e;fprintf(stderr,"native GLX op %u returned %d\n",w->op,e);}
    }
    c->run();
    return e;
}
static int upload(void *ctx, uint32_t at, const void *data, uint32_t bytes)
{
    struct client *c = ctx;
    c->stats->uploads++;
    return i810_mesa_module_access(c->module, at, (void *)data, bytes, true);
}
/* Mesa's software spans read or write the three planes of the client's
 * image (front, back, depth; aperture_pitch rows), as module_transfer moves
 * them row by row through the module's aperture access. */
static int span(void *ctx, int write)
{
    struct client *c = ctx;
    const struct i810_mesa_module_screen *s = &c->screen;
    const uint32_t base[3] = {s->front, s->back, s->depth}, plane = s->pitch * s->height;
    c->stats->spans++;
    for (unsigned i = 0; i < 3; i++)
        for (uint32_t y = 0; y < s->height; y++) {
            int e = i810_mesa_module_access(c->module, base[i] + y * s->pitch, c->planes + i * plane + y * s->pitch,
                                            s->width * 2, write != 0);
            if (e) return e;
        }
    return 0;
}
int intel_owner_mesa_frame(struct i810_mesa_module *module, const struct i810_mesa_module_screen *s, void (*run)(void),
                           struct intel_owner_mesa_stats *stats)
{
    memset(stats, 0, sizeof(*stats));
    struct client c = {.module=module, .screen=*s, .run=run, .stats=stats};
    const uint32_t plane = s->pitch * s->height, heap = s->texture + s->texture_bytes;
    unsigned char *framebuffer = calloc(1, heap);
    c.planes = calloc(3, plane);
    int result = -1;
    if (!framebuffer || !c.planes) goto out;
    struct cm_display d = {.driver = 4, .chipset = s->chipset, .width = s->width, .height = s->height,
        .color_bits = 16, .depth_bits = 16, .double_buffer = 1,
        .front = s->front, .back = s->back, .depth = s->depth, .color_pitch = s->pitch, .depth_pitch = s->pitch,
        .texture = s->texture, .texture_bytes = s->texture_bytes,
        .framebuffer = framebuffer, .framebuffer_bytes = heap,
        .aperture = c.planes, .aperture_bytes = 3 * plane, .aperture_pitch = s->pitch,
        .opaque = &c, .ioctl = control, .upload = upload, .span = span};
    struct cm_context *ctx = cm_create(&d, NULL);
    if (!ctx) goto out;
    GLint depth = 0;
    glGetIntegerv(GL_DEPTH_BITS, &depth);
    stats->depth_bits = (unsigned)depth;
    glViewport(0, 0, (GLsizei)s->width, (GLsizei)s->height);
    glClearColor(1.0f, 0.0f, 0.0f, 1.0f); /* RGB565 0xf800 */
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glFinish();
    stats->gl_error = glGetError();
    stats->swap = cm_swap(ctx);
    struct cm_cost cost;
    cm_get_cost(ctx, &cost);
    stats->submissions = (unsigned)cost.submissions;
    stats->cost_error = cost.error;
    cm_make_current(NULL);
    cm_destroy(ctx);
    /* Fail each commit after the real driver allocated its object: the
     * loader must destroy it and roll the kernel DRI record back. */
    const unsigned failures[2]={CM_GLX_CONTEXT_COMMIT,CM_GLX_DRAWABLE_COMMIT};
    for(unsigned i=0;i<2;i++) {
        c.fail_op=failures[i];ctx=cm_create(&d,NULL);
        if(ctx){cm_destroy(ctx);goto out;}
        stats->rollbacks++;
    }
    c.fail_op=0;ctx=cm_create(&d,NULL);if(!ctx)goto out;
    cm_make_current(NULL);
    struct cm_i810_glx_wire exit={.version=CM_I810_GLX_VERSION,.op=CM_GLX_EXIT};
    if(i810_mesa_module_control(module,CM_I810_GLX_COMMAND,&exit,sizeof(exit))) {cm_destroy(ctx);goto out;}
    stats->exits++;
    cm_i810_driver.rebound(&c);
    cm_get_cost(ctx,&cost);if(cost.error || !cm_make_current(ctx) || cm_swap(ctx)){cm_destroy(ctx);goto out;}
    cm_make_current(NULL);
    if(i810_mesa_module_control(module,CM_I810_GLX_COMMAND,&exit,sizeof(exit))){cm_destroy(ctx);goto out;}
    stats->exits++;c.exited=1;cm_destroy(ctx);c.exited=0;
    cm_platform_shutdown();
    result = 0;
out:
    free(c.planes);
    free(framebuffer);
    return result;
}

#include "device.h"
int intel_owner_mesa_device_frame(cm_exchange exchange,void *opaque)
{
    struct ciuki_w32_render3d_args request={.width=64,.height=64,.format=16,.levels=16,.generation=1,.token=7};
    struct cm_device *probe=cm_device_probe(exchange,opaque,&request);if(!probe)return -3;
    struct cm_context *caps=cm_device_context(probe,NULL,1,0,0);
    if(!caps){cm_device_close(probe);return -4;}
    cm_make_current(NULL);cm_destroy(caps);cm_device_close(probe);
    struct cm_device *d=cm_device_open(exchange,opaque,&request);if(!d)return -1;
    struct cm_context *ctx=cm_device_context(d,NULL,1,0,0);
    if(!ctx){cm_device_close(d);return -2;}
    glClearColor(0,0,1,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);glFinish();
    int e=cm_swap(ctx);
    if(!e)e=cm_device_present_window(d,CIUKI_DRM_FRONT,NULL);
    if(!e){glClearColor(0,1,0,1);glClear(GL_COLOR_BUFFER_BIT);glFinish();e=cm_device_present_plane(d,CIUKI_DRM_BACK);}
    if(!e)e=cm_device_present(d);
    cm_make_current(NULL);cm_destroy(ctx);cm_device_close(d);cm_platform_shutdown();
    return e;
}
