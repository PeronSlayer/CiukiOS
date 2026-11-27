/* SPDX-License-Identifier: MIT. Actual Mesa core, complete SiS, actual port. */
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#include "ciuki_mesa.h"
#include "mesa_sis_mock.h"
#include "mesa_clear_rectangles.inc"
static void triangle(void) {
    glBegin(GL_TRIANGLES);glColor4f(1,.5f,.25f,.5f);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,0);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,0);glVertex3f(-.5f,-.5f,0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,1,0);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,1,0);glVertex3f(.5f,-.5f,0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,1);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,1);glVertex3f(-.5f,.5f,0);glEnd();
}
static void rejects(struct mock *m) {
    struct { unsigned count,reserved; struct cm_sis_pair pairs[4]; } b={.count=2,.pairs={{0x8a50,0},{0x89e4,0}}};
    unsigned n=m->submits;
    assert(sis_mesa_control(m->drm,CM_SIS_SUBMIT,&b,24)==-22);assert(m->submits==n);
    b.pairs[1]=(struct cm_sis_pair){0x8a28,0};assert(sis_mesa_control(m->drm,CM_SIS_SUBMIT,&b,24)==-22);
    b.pairs[1]=(struct cm_sis_pair){0x8a14,0};assert(sis_mesa_control(m->drm,CM_SIS_SUBMIT,&b,24)==-22);
    b.pairs[1]=(struct cm_sis_pair){0x8a90,0x1000};assert(sis_mesa_control(m->drm,CM_SIS_SUBMIT,&b,24)==-22);
    b.pairs[1]=(struct cm_sis_pair){0x8870,0xffffffff};b.reserved=1;assert(sis_mesa_control(m->drm,CM_SIS_SUBMIT,&b,24)==-22);
    b.reserved=0;b.count=5;assert(sis_mesa_control(m->drm,CM_SIS_SUBMIT,&b,24)==-22);
    assert(m->submits==n);
    /* Every adversarial state update precedes a genuine implicit engine fire.
     * The last admitted Q3 state must survive each rejected transaction. */
    const struct cm_sis_pair bad[]={
        {0x8a90,m->state[0xa90/4]+512u*512u*2u-4u}, /* allocation footprint */
        {0x8a80,m->state[0xa80/4]|0x40000u}, /* host/system texture */
        {0x8a08,m->state[0xa08/4]|0x80000u}, /* host/system Z */
        {0x8a20,m->state[0xa20/4]|0x800000u}, /* host/system destination */
        {0x8a20,(m->state[0xa20/4]&~4095u)|4095u}, /* oversized pitch */
        {0x8a54,480u}, /* clip beyond private height */
        {0x8a04,1u}, /* block layout not used by Mesa */
        {0x8808,0x7fc00000u}, /* NaN */
        {0x8a44,m->state[0xa44/4]|0x08000000u}, /* host stencil */
    };
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        b.count=2;b.pairs[0]=bad[i];b.pairs[1]=(struct cm_sis_pair){0x8870,0xffffffffu};
        assert(sis_mesa_control(m->drm,CM_SIS_SUBMIT,&b,24)==-22 && m->submits==n);
    }
    struct cm_sis_memory mem={.size=16};assert(!sis_mesa_control(m->drm,4,&mem,16));
    unsigned key=mem.key;assert(!sis_mesa_control(m->drm,5,&mem,16));assert(sis_mesa_control(m->drm,5,&mem,16)==-22);
    mem=(struct cm_sis_memory){.size=16};assert(!sis_mesa_control(m->drm,4,&mem,16));assert(mem.key!=key);
    assert(!sis_mesa_control(m->drm,5,&mem,16));
    struct cm_sis_memory chunks[5]={{.size=64},{.size=32},{.size=64},{.size=16},{.size=64}};
    for(unsigned i=0;i<5;i++) assert(!sis_mesa_control(m->drm,4,&chunks[i],16));
    assert(!sis_mesa_control(m->drm,5,&chunks[0],16));
    unsigned best=chunks[3].offset;assert(!sis_mesa_control(m->drm,5,&chunks[3],16));
    mem=(struct cm_sis_memory){.size=8};assert(!sis_mesa_control(m->drm,4,&mem,16) && mem.offset==best && mem.size==16);
    assert(!sis_mesa_control(m->drm,5,&mem,16));
    for(unsigned i=1;i<5;i++) if(i!=3) assert(!sis_mesa_control(m->drm,5,&chunks[i],16));
    for(unsigned i=0;i<1030;i++) {
        mem=(struct cm_sis_memory){.size=16};assert(!sis_mesa_control(m->drm,4,&mem,16));
        assert(mem.key>key);key=mem.key;assert(!sis_mesa_control(m->drm,5,&mem,16));
    }
    puts("SiS transactional bad-tail/address/shape rejection and allocation key lifecycle PASS");
}
static void clear_profiles(void) {
    for(unsigned profile=0;profile<2;profile++) {
        struct mock m={0};struct sis_mesa_config c=layout();
        if(profile){c.color_bits=c.depth_bits=16;c.color_pitch=c.depth_pitch=1280;}
        struct sis_mesa_host host={&m,allocate,deallocate,submit,gpu_idle};m.drm=sis_mesa_create(&host,&c);assert(m.drm);
        struct cm_display d={.driver=3,.chipset=0x0300,.width=640,.height=480,.color_bits=c.color_bits,.depth_bits=c.depth_bits,
            .alpha_bits=profile?0:8,.stencil_bits=profile?0:8,.double_buffer=1,.front=c.front,.back=c.back,.depth=c.depth,
            .color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,.texture=c.texture,.texture_bytes=c.texture_bytes,
            .framebuffer_bytes=0x1000000,.aperture_bytes=640*480*4*5,.aperture_pitch=2560,.opaque=&m,.ioctl=control};
        d.framebuffer=calloc(1,d.framebuffer_bytes);d.aperture=calloc(1,d.aperture_bytes);assert(d.framebuffer && d.aperture);
        struct cm_context *ctx=cm_create(&d,NULL);assert(ctx);
        struct clear_oracle oracle={.offsets={d.front,d.back,d.depth},.color_bits=d.color_bits,.depth_bits=d.depth_bits};
        clear_oracle_init(&oracle);m.oracle=&oracle;
        clear_rectangles(ctx,&oracle,profile?0xffffu:0x00ffffffu,d.stencil_bits);
        clear_masks(&oracle,d.stencil_bits,24);
        m.oracle=NULL;clear_oracle_free(&oracle);cm_destroy(ctx);sis_mesa_destroy(m.drm);assert(!m.allocations && !sis_mesa_unclean_takedowns());free(d.aperture);free(d.framebuffer);
    }
    puts("PASS SiS repeated clear/swap pixel rectangles, RGB565/D16 and ARGB8888/D24S8, scissor/empty clip, depth disable, colour/stencil masks and values, front/back and packed Z/S isolation");
}
int main(void) {
    setbuf(stdout,NULL);clear_profiles();
    setbuf(stdout,NULL);struct mock m={0};struct sis_mesa_config c=layout();
    struct sis_mesa_host host={&m,allocate,deallocate,submit,gpu_idle};m.drm=sis_mesa_create(&host,&c);assert(m.drm);
    unsigned char *rawfb=calloc(1,0x1000000+8),*ap=calloc(1,640*480*4*5);assert(rawfb && ap);
    unsigned char *fb=rawfb+8; /* Target malloc need not align RAM shadows to 16. */
    struct cm_display d={.driver=3,.chipset=0x0300,.width=640,.height=480,.color_bits=32,.depth_bits=24,
        .stencil_bits=8,.double_buffer=1,.front=c.front,.back=c.back,.depth=c.depth,
        .color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,.texture=c.texture,.texture_bytes=c.texture_bytes,
        .framebuffer=fb,.aperture=ap,.framebuffer_bytes=0x1000000,.aperture_bytes=640*480*4*5,.aperture_pitch=2560,.opaque=&m,.ioctl=control};
    struct cm_context *ctx=cm_create(&d,NULL);assert(ctx);
    printf("SiS vendor=%s renderer=%s\n",glGetString(GL_VENDOR),glGetString(GL_RENDERER));
    glClearColor(1,.5f,.25f,1);glViewport(0,0,640,480);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    GLuint textures[2];glGenTextures(2,textures);
    for(unsigned unit=0;unit<2;unit++) {
        unsigned side=unit?8:512;uint32_t *data=malloc(side*side*4);assert(data);memset(data,255,side*side*4);
        glActiveTextureARB(GL_TEXTURE0_ARB+unit);glBindTexture(GL_TEXTURE_2D,textures[unit]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP);
        glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,side,side,0,GL_RGBA,GL_UNSIGNED_BYTE,data);glEnable(GL_TEXTURE_2D);free(data);
    }
    for(unsigned frame=0;frame<10;frame++) {
        if(frame==5) glBlendFunc(GL_ONE,GL_ONE);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();assert(!cm_swap(ctx));
        struct cm_cost cost;cm_get_cost(ctx,&cost);assert(!cost.error && !cost.fallback_mask && !cost.software_spans);
        assert((m.state[0xa00/4]&0x2400)==0x2400);assert(((m.state[0xa08/4]>>16)&7)==3);
        assert((m.state[0xa50/4]&255)==(frame<5?0x54u:0x11u));
        assert((m.state[0xa7c/4]&255)==0x99 && (m.state[0xadc/4]&255)==0x33);
        assert((m.state[0xa7c/4]&0x330000)==0x210000);
        assert((m.state[0xa80/4]&0x3c000)==0x24000);
    }
    /* Each packed depth-only clear now uses the masked rectangle path
     * (one C-fire counted here), followed by the scene's triangle. */
    assert(m.triangles==20 && m.swaps==10);
    rejects(&m);triangle();assert(!cm_swap(ctx) && m.triangles==21);glDeleteTextures(2,textures);cm_destroy(ctx);
    sis_mesa_destroy(m.drm);assert(!m.allocations && !sis_mesa_unclean_takedowns());free(ap);free(rawfb);
    puts("Complete Mesa SiS: Q3 blend/depth/512+8 textures/LINEAR/REPEAT+CLAMP/MODULATE/multitexture, 10 GPU frames, zero software spans PASS");
}
