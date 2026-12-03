/* SPDX-License-Identifier: MIT; complete Mesa driver through VIA's AGP ring. */
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include "ciuki_mesa.h"
#include <ciuki/abi.h>
#include "via_drm_replay.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int command(void *ctx,unsigned op,void *data,size_t bytes)
{ (void)ctx;return uc_replay_command(op,data,bytes); }
static int vblank(void *ctx,struct ciuki_drm_wait_vblank *w)
{
    (void)ctx;uint32_t wire[4]={w->type,w->sequence,0,0};int e=uc_replay_vblank(wire);
    w->type=wire[0];w->sequence=wire[1];w->tval_sec=wire[2];w->tval_usec=wire[3];return e;
}
int main(int argc,char **argv)
{
    int agp=argc<2 || strcmp(argv[1],"pci"),irq=argc<3 || strcmp(argv[2],"poll");
    struct uc_mesa_config c;uc_replay_start(&c,agp,irq);
    void *fb=calloc(1,16u<<20),*aperture=calloc(1,8192u*480*5);assert(fb && aperture);
    struct cm_display d={.driver=5,.chipset=c.chipset,.width=c.width,.height=c.height,.color_bits=c.color_bits,
        .depth_bits=c.depth_bits,.double_buffer=1,.alpha_bits=8,.stencil_bits=8,
        .front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.framebuffer=fb,.framebuffer_bytes=16u<<20,
        .aperture=aperture,.aperture_bytes=8192u*480*5,.aperture_pitch=8192,.ioctl=command,.wait_vblank=vblank};
    struct cm_context *ctx=cm_create(&d,NULL);assert(ctx);
    assert(!cm_set_swap_interval(ctx,1));
    glViewport(0,0,c.width,c.height);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);
    GLuint texture;glGenTextures(1,&texture);glBindTexture(GL_TEXTURE_2D,texture);
    uint32_t pixels[64];for(unsigned i=0;i<64;i++) pixels[i]=0xff445566u+i;
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,8,8,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);glEnable(GL_TEXTURE_2D);
    for(unsigned i=0;i<(agp?6000u:20u);i++) {
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        glBegin(GL_TRIANGLES);glColor4f(1,.5,.25,1);
        glTexCoord2f(0,0);glVertex3f(-.5,-.5,0);
        glTexCoord2f(1,0);glVertex3f(.5,-.5,0);
        glTexCoord2f(0,1);glVertex3f(-.5,.5,0);glEnd();glFinish();
        assert(glGetError()==GL_NO_ERROR);
    }
    assert(!cm_wait_swap(ctx));
    assert(!cm_swap(ctx));
    struct cm_cost cost;cm_get_cost(ctx,&cost);
    assert(!cost.error && !cost.fallback_mask && !cost.software_spans && cost.draws && cost.submissions);
    glDeleteTextures(1,&texture);cm_destroy(ctx);free(fb);free(aperture);
    uc_replay_finish(agp);
    return 0;
}
