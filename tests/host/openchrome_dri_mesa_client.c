/* Complete Mesa 7.11.2 frontend/driver against the existing DDX's module.
 * Kept outside the X server vocabulary. SPDX-License-Identifier: MIT */
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include "ciuki_mesa.h"
#include <ciuki/abi.h>
#include "via_drm_replay.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static struct cm_context *context;
static void *shadow,*aperture;
static unsigned width,height;
static int command(void *ctx,unsigned op,void *data,size_t bytes)
{ (void)ctx;return uc_replay_command(op,data,bytes); }
void chrome_mesa_begin(struct uc_via_device *device,const struct uc_mesa_config *c)
{
    assert(device && !context);uc_replay_client_open(c);
    shadow=calloc(1,8u<<20);aperture=calloc(1,8192u*c->height*5);assert(shadow && aperture);
    struct cm_display d={.driver=5,.chipset=c->chipset,.width=c->width,.height=c->height,
        .color_bits=c->color_bits,.depth_bits=c->depth_bits,.double_buffer=1,
        .alpha_bits=c->color_bits==32?8:0,.stencil_bits=c->depth_bits==24?8:0,
        .front=c->front,.back=c->back,.depth=c->depth,.color_pitch=c->color_pitch,.depth_pitch=c->depth_pitch,
        .texture=c->texture,.texture_bytes=c->texture_bytes,.framebuffer=shadow,.framebuffer_bytes=8u<<20,
        .aperture=aperture,.aperture_bytes=8192u*c->height*5,.aperture_pitch=8192,.ioctl=command};
    context=cm_create(&d,NULL);assert(context);width=c->width;height=c->height;
}
void chrome_mesa_draw(void)
{
    assert(context);glViewport(0,0,width,height);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    glBegin(GL_TRIANGLES);glColor4f(1,.5,.25,1);
    glVertex3f(-.5,-.5,0);glVertex3f(.5,-.5,0);glVertex3f(-.5,.5,0);glEnd();glFinish();
    assert(glGetError()==GL_NO_ERROR);
    struct cm_cost cost;cm_get_cost(context,&cost);
    assert(!cost.error && !cost.fallback_mask && !cost.software_spans && cost.draws && cost.submissions);
    assert(!cm_swap(context));
}
void chrome_mesa_end(void)
{
    assert(context);cm_destroy(context);context=NULL;
    uc_replay_client_close();free(shadow);free(aperture);shadow=aperture=NULL;
}
