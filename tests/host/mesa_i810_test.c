/* SPDX-License-Identifier: MIT
 * Real Mesa -> complete DRI driver -> Linux emitters -> independent decoder. */
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include "ciuki_mesa.h"
#include "src/kernel/drivers/video/i810/mesa_drm.h"
#include "third_party/linux-dri1-drm/i810/i810_drm.h"
#include "drivers/i810/wire.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mesa_i810_mock.h"
#include "main/context.h"
#include "swrast/swrast.h"
static void triangle(void) {
    glBegin(GL_TRIANGLES);glColor4f(1,.5f,.25f,.5f);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,0);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,0);glVertex3f(-.5f,-.5f,0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,1,0);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,1,0);glVertex3f(.5f,-.5f,0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,1);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,1);glVertex3f(-.5f,.5f,0);glEnd();
}
static void rejected(struct mock *m) {
    unsigned bytes=sizeof(m->last)+m->last.vertex_bytes;
    struct cm_i810_wire *w=malloc(bytes);assert(w);
    #define RESET() do { *w=m->last;memcpy(w+1,m->last_vertices,w->vertex_bytes); } while(0)
    #define BAD() assert(i810_mesa_control(m->drm,DRM_I810_VERTEX,w,bytes)==-22)
    unsigned before=m->submissions;
    RESET();w->state.ContextState[19]=0x01000000u;BAD(); /* bad tail after valid state */
    RESET();w->state.BufferState[1]=0;BAD();
    RESET();w->state.BufferState[3]=0;BAD();
    RESET();w->state.TexState[0][3]=m->config.texture+m->config.texture_bytes-16;BAD();
    RESET();w->state.TexState[0][1]|=1u<<9;BAD();
    RESET();w->state.TexState[0][2]=0x800f000fu;BAD();
    RESET();w->state.nbox=9;BAD();
    RESET();w->state.boxes[0].x2=641;w->state.nbox=1;BAD();
    RESET();w->state.pf_enabled=1;BAD();
    RESET();w->vertex.idx=1;BAD();
    RESET();((uint32_t *)(w+1))[1]=0x7fc00000u;BAD();
    RESET();w->vertex.used--;BAD();
    RESET();w->state.TexState[0][4]^=1u<<16;BAD();
    RESET();w->state.TexState[0][3]=m->config.texture+m->config.texture_bytes-512*512*2;
    w->state.TexState[0][6]=(w->state.TexState[0][6]&~15u)|9u;BAD();
    assert(m->submissions==before);free(w);
    puts("Fourteen hostile requests, including bad tail: no submitted prefix PASS");
}
int main(void) {
    setbuf(stdout,NULL);
    struct mock m={.config={.chipset=0x7121,.width=640,.height=480,.heap_first=0x100000,.heap_bytes=8*1024*1024}};
    assert(!i810_mesa_plan(&m.config));
    struct i810_mesa_host host={&m,allocate,deallocate,submit};m.drm=i810_mesa_create(&host,&m.config);assert(m.drm);
    struct i810_mesa_config *c=&m.config;
    unsigned char *fb=calloc(1,c->heap_first+c->heap_bytes),*aperture=calloc(1,8192*480*5);assert(fb && aperture);
    struct cm_display display={.driver=2,.chipset=c->chipset,.width=640,.height=480,.color_bits=16,.depth_bits=16,.double_buffer=1,
        .front=c->front,.back=c->back,.depth=c->depth,.color_pitch=c->pitch,.depth_pitch=c->pitch,.texture=c->texture,.texture_bytes=c->texture_bytes,
        .framebuffer=fb,.framebuffer_bytes=c->heap_first+c->heap_bytes,.aperture=aperture,.aperture_bytes=8192*480*5,.aperture_pitch=8192,
        .opaque=&m,.ioctl=control,.upload=upload,.span=spans};
    struct cm_context *ctx=cm_create(&display,NULL);assert(ctx);
    GLint actual_depth;glGetIntegerv(GL_DEPTH_BITS,&actual_depth);printf("Depth bits: %d\n",actual_depth);assert(actual_depth==16);
    glViewport(0,0,640,480);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    GLuint textures[2];glGenTextures(2,textures);
    for(unsigned unit=0;unit<2;unit++) {
        unsigned edge=unit?8:512;unsigned char *pixels=malloc(edge*edge*4);assert(pixels);memset(pixels,255,edge*edge*4);
        glActiveTextureARB(GL_TEXTURE0_ARB+unit);glEnable(GL_TEXTURE_2D);glBindTexture(GL_TEXTURE_2D,textures[unit]);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,edge,edge,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);free(pixels);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,unit?GL_CLAMP:GL_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,unit?GL_CLAMP:GL_REPEAT);
        glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
    }
    triangle();glFinish();assert(!cm_swap(ctx));
    unsigned alpha_blend=m.blend;unsigned uploads=m.uploads;
    glBlendFunc(GL_ONE,GL_ONE);triangle();glFinish();assert(!cm_swap(ctx));
    struct cm_cost cost;cm_get_cost(ctx,&cost);
    printf("draws=%u clears=%u swaps=%u tex=%u,%u uploads=%u spans=%u mask=%u error=%u bytes=%llu\n",m.draws,m.clears,m.swaps,m.tex[0],m.tex[1],m.uploads,m.spans,cost.fallback_mask,glGetError(),(unsigned long long)cost.upload_bytes);
    assert(glGetError()==GL_NO_ERROR && m.draws>=2 && m.clears>=2 && m.swaps==2 && m.tex[0] && m.tex[1]);
    assert((m.depth&0xf0000u)==0x40000u && (alpha_blend&0x3cfu)==0x146u && (m.blend&0x3cfu)==0x82u);
    assert((m.filter[0]&9u)==9u && (m.filter[1]&9u)==9u);
    assert((m.wrap[0]&0x33u)==0 && (m.wrap[1]&0x33u)==0x22u);
    assert(alpha_blend!=m.blend && uploads==2 && m.uploads==uploads && cost.upload_bytes==524544 && !m.spans && !cost.software_spans && !cost.fallback_mask);
    glEnable(GL_SCISSOR_TEST);glScissor(0,0,320,240);
    triangle();glFinish();assert(m.clip[0]==0x00f00000u && m.clip[1]==0x01df013fu);
    triangle();glFinish();assert(m.clip[0]==0x00f00000u && m.clip[1]==0x01df013fu);
    glDisable(GL_SCISSOR_TEST);
    puts("Cached clip survives zero-box DRI optimization and owner state restoration PASS");
    rejected(&m);
    /* Explicit readback alone enters spans; normal tested Q3 frames above
     * have none. Exercise the original depth16 span function with shadows. */
    *(uint16_t *)(aperture+2*8192*480+479*8192)=0x4321;
    struct gl_context *mesa=_mesa_get_current_context();
    struct gl_renderbuffer *rb=mesa->DrawBuffer->Attachment[BUFFER_DEPTH].Renderbuffer;
    struct swrast_device_driver *swdd=_swrast_GetDeviceDriverReference(mesa);
    uint32_t depth=0;swdd->SpanRenderStart(mesa);rb->GetRow(mesa,rb,1,0,0,&depth);swdd->SpanRenderFinish(mesa);
    assert(depth==0x4321 && m.spans==2);
    puts("Copied depth16 shadow readback enters spans only on explicit readback PASS");
    struct cm_context *peer=cm_create(&display,ctx);assert(peer && cm_make_current(peer));
    glBindTexture(GL_TEXTURE_2D,textures[0]);glEnable(GL_TEXTURE_2D);triangle();glFinish();
    cm_destroy(ctx);triangle();glFinish();assert(glGetError()==GL_NO_ERROR);
    glDeleteTextures(2,textures);cm_make_current(NULL);cm_destroy(peer);cm_platform_shutdown();
    puts("Native shared textures survive creator destruction and remain drawable PASS");
    i810_mesa_destroy(m.drm);free(aperture);free(fb);
    printf("Real Mesa: %u draws, %u submissions, two texture units, alpha/add blend, LEQUAL, LINEAR, REPEAT/CLAMP, zero software spans PASS\n",m.draws,m.submissions);
    return 0;
}
