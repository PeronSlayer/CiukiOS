/* SPDX-License-Identifier: MIT */
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include "ciuki_mesa.h"
#include "mesa_r128_mock.h"
#include "mesa_swap_control.inc"
static void triangle(void) {
    glBegin(GL_TRIANGLES);glColor4f(1,.5f,.25f,.5f);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,0);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,0);glVertex3f(-.5f,-.5f,0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,1,0);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,1,0);glVertex3f(.5f,-.5f,0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,1);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,1);glVertex3f(-.5f,.5f,0);
    glEnd();
}
static void reject(struct mock *m,struct cm_r128_wire *w,unsigned bytes) {
    unsigned before=m->submits;uint32_t f=0,d=0;
    assert(r128_mesa_control(m->drm,m->saved_command,w,bytes,&f,&d)<0 && before==m->submits);
}
static void hostile(struct mock *m) {
    assert(m->saved);unsigned n=m->saved_bytes;
    struct cm_r128_wire *w=malloc(n+4);assert(w);
    memcpy(w,m->saved,n);w->state.context_state.dst_pitch_offset_c=0;reject(m,w,n);
    memcpy(w,m->saved,n);w->state.context_state.z_offset_c=0;reject(m,w,n);
    memcpy(w,m->saved,n);w->state.context_state.z_pitch_c^=1;reject(m,w,n);
    memcpy(w,m->saved,n);w->state.tex_state[0].tex_offset[0]=m->config.texture+m->config.texture_bytes-32;reject(m,w,n);
    memcpy(w,m->saved,n);w->state.boxes[0].x2=641;reject(m,w,n);
    memcpy(w,m->saved,n);w->state.pfAllowPageFlip=1;reject(m,w,n);
    memcpy(w,m->saved,n);w->vertex_bytes=CM_R128_BUFFER_BYTES+1;reject(m,w,n);
    memcpy(w,m->saved,n);w->argument[1]=0xffffffffu;reject(m,w,n);
    memcpy(w,m->saved,n);w->state.vertsize=0;reject(m,w,n);
    memcpy(w,m->saved,n);((uint32_t *)(w+1))[0]=0x7fc00000u;reject(m,w,n);
    memcpy(w,m->saved,n);((uint32_t *)(w+1))[5]=0x7fc00000u;reject(m,w,n);
    memcpy(w,m->saved,n);w->argument[7]=1;reject(m,w,n);
    memcpy(w,m->saved,n);reject(m,w,n-1);reject(m,w,n+4); /* bad tail emits no prefix */
    free(w);puts("r128 verifier: private targets, texture footprint, clips, NaN, lengths and bad tail PASS");
}
static void indexed(struct mock *m) {
    unsigned bytes=sizeof(struct cm_r128_wire)+CM_R128_BUFFER_BYTES;
    struct cm_r128_wire *w=calloc(1,bytes);assert(w && m->saved);
    *w=*m->saved;memset(w->argument,0,sizeof(w->argument));w->vertex_bytes=CM_R128_BUFFER_BYTES;
    unsigned data=m->saved->vertex_bytes,header=(data+7u)&~7u,start=header+20;
    w->argument[0]=4;w->argument[1]=start;w->argument[2]=start+6;w->argument[3]=1;
    memcpy(w+1,m->saved+1,data);uint16_t *indices=(void *)((unsigned char *)(w+1)+start);
    indices[0]=0;indices[1]=1;indices[2]=2;
    uint32_t f=0,d=0;unsigned before=m->indexed;
    assert(!r128_mesa_control(m->drm,DRM_R128_INDICES,w,bytes,&f,&d) && m->indexed==before+1);
    unsigned submitted=m->submits;indices[2]=3;
    assert(r128_mesa_control(m->drm,DRM_R128_INDICES,w,bytes,&f,&d)==-22 && m->submits==submitted);
    indices[2]=2;w->argument[2]=CM_R128_BUFFER_BYTES;
    assert(r128_mesa_control(m->drm,DRM_R128_INDICES,w,bytes,&f,&d)==-22 && m->submits==submitted);
    free(w);puts("r128 indexed replay: original indirect packet, odd-index endian padding and out-of-range rejection PASS");
}
struct fw_mock { unsigned writes,idles;uint32_t high,low;int stuck; };
static int fw_idle(void *ctx) { struct fw_mock *m=ctx;m->idles++;return m->stuck?-5:0; }
static uint32_t fw_read(void *ctx,unsigned reg) { (void)ctx;(void)reg;return 0; }
static int fw_write(void *ctx,unsigned reg,uint32_t v) {
    struct fw_mock *m=ctx;
    if(!m->writes) assert(reg==0x7d4 && !v);
    else { assert(reg==(m->writes&1?0x7dc:0x7e0));if(m->writes==1)m->high=v;if(m->writes==2)m->low=v; }
    m->writes++;return 0;
}
static void firmware(void) {
    FILE *f=fopen("third_party/linux-firmware/r128/r128_cce.bin","rb");assert(f);
    unsigned char bytes[2048];assert(fread(bytes,1,sizeof(bytes),f)==sizeof(bytes));fclose(f);
    struct fw_mock m={0};struct r128_mesa_host h={.ctx=&m,.idle=fw_idle,.read=fw_read,.write=fw_write};
    assert(r128_mesa_load_microcode(&h,bytes,2047)==-22 && !m.writes);
    m.stuck=1;assert(r128_mesa_load_microcode(&h,bytes,2048)==-5 && !m.writes);
    m.stuck=0;assert(!r128_mesa_load_microcode(&h,bytes,2048) && m.writes==513 && m.high==0 && m.low==0x10803800u);
    puts("r128 firmware: exact length, idle failure, original 256 big-endian high/low writes PASS");
}
static void attachment_transfers(void) {
    for(unsigned format=0;format<2;format++) {
        struct mock m={.config=layout()};
        if(format){m.config.color_bits=16;m.config.depth_bits=16;}
        m.memory=calloc(1,0x1000000);m.depth_pixels=calloc(1,640u*480u*4u);assert(m.memory && m.depth_pixels);
        struct r128_mesa_host h={.ctx=&m,.alloc=allocate,.free=deallocate,.submit=submit,.idle=idle,.memory=memory_transfer};
        m.drm=r128_mesa_create(&h,&m.config);assert(m.drm);
        unsigned bpp=format?2:4,row=640*bpp;
        uint32_t source[9]={0x81abcdef,0x23456789,0x12ffffff,0x44000000,0x55aaaaaa,0x66bbbbbb,0x77cccccc,0x88dddddd,0x99eeeeee};
        unsigned char output[sizeof(source)];
        for(unsigned plane=2;plane<=4;plane++) {
            assert(!r128_mesa_transfer(m.drm,plane,row-4,source,sizeof(source),1));
            memset(output,0,sizeof(output));assert(!r128_mesa_transfer(m.drm,plane,row-4,output,sizeof(output),0));
            assert(!memcmp(source,output,sizeof(output)));
        }
        unsigned before=m.submits;
        assert(r128_mesa_transfer(m.drm,4,row*480-3,output,4,1)==-22 && before==m.submits);
        assert(r128_mesa_transfer(m.drm,4,1,output,4,1)==-22 && before==m.submits);
        m.stuck=1;assert(r128_mesa_transfer(m.drm,3,0,output,4,1)==-5);m.stuck=0;
        r128_mesa_destroy(m.drm);assert(!m.allocations);free(m.memory);free(m.depth_pixels);
    }
    puts("r128 attachments: packed/padded color, original tiled depth span copies, D16/D24S8 bytes, row crossing and bounds PASS");
}
int main(void) {
    attachment_transfers();
    setbuf(stdout,NULL);firmware();struct mock m={.config=layout(),.dma_gpu=R128_CCE_VERTEX_GPU};
    struct r128_mesa_host h={.ctx=&m,.alloc=allocate,.free=deallocate,.submit=submit,.idle=idle,.dma_address=m.dma_gpu};
    m.drm=r128_mesa_create(&h,&m.config);assert(m.drm);
    unsigned char *fb=calloc(1,0x1000000);assert(fb);
    struct cm_display d={.driver=6,.chipset=0x5046,.width=640,.height=480,.color_bits=32,.depth_bits=24,
        .double_buffer=1,.alpha_bits=8,.stencil_bits=8,.front=m.config.front,.back=m.config.back,.depth=m.config.depth,
        .color_pitch=2560,.depth_pitch=2560,.texture=m.config.texture,.texture_bytes=m.config.texture_bytes,
        .framebuffer=fb,.framebuffer_bytes=0x1000000,.opaque=&m,.ioctl=control};
    test_vblank_bridge();
    struct cm_context *unsupported=cm_create(&d,NULL);assert(unsupported);
    assert(!cm_swap_control(unsupported) && cm_set_swap_interval(unsupported,1)==-95);
    cm_destroy(unsupported);
    d.wait_vblank=test_vblank;
    struct cm_context *c=cm_create(&d,NULL);assert(c);
    glViewport(0,0,640,480);glMatrixMode(GL_PROJECTION);glLoadIdentity();glMatrixMode(GL_MODELVIEW);glLoadIdentity();
    GLuint textures[2];glGenTextures(2,textures);
    unsigned char *pixels=malloc(512*512*4);assert(pixels);memset(pixels,0x7f,512*512*4);
    for(unsigned i=0;i<2;i++) {
        glActiveTextureARB(GL_TEXTURE0_ARB+i);glBindTexture(GL_TEXTURE_2D,textures[i]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,i?GL_CLAMP:GL_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
        glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,i?8:512,i?8:512,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);glEnable(GL_TEXTURE_2D);
    }
    glActiveTextureARB(GL_TEXTURE0_ARB);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glEnable(GL_BLEND);
    for(unsigned i=0;i<4;i++) {
        glBlendFunc(i&1?GL_ONE:GL_SRC_ALPHA,i&1?GL_ONE:GL_ONE_MINUS_SRC_ALPHA);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();assert(!cm_finish(c));
        assert((m.registers[0x1c98/4]&0x70u)==0x20u); /* LEQUAL */
        assert((m.registers[0x1ca0/4]&0xff0000u)==(i&1?0x110000u:0x540000u));
        assert((m.registers[0x1cb0/4]&0x1eu)==0x12u && (m.registers[0x1d00/4]&0x1eu)==0x12u); /* LINEAR */
        assert((m.registers[0x1cb0/4]&0x300u)==0 && (m.registers[0x1d00/4]&0x300u)==0x300u); /* REPEAT/CLAMP */
        assert((m.registers[0x1cb4/4]&15u)==3 && (m.registers[0x1d04/4]&15u)==3); /* MODULATE */
        assert(!cm_swap(c));
        assert(glGetError()==GL_NO_ERROR);
    }
    struct cm_cost cost;cm_get_cost(c,&cost);
    assert(m.draws>=4 && m.blits && m.clears && m.swaps==4 && !cost.software_spans && !cost.fallback_mask && !cost.error);
    uint64_t uploaded=m.uploaded;triangle();assert(!cm_finish(c) && m.uploaded==uploaded);
    hostile(&m);indexed(&m);
    printf("Mesa r128 Q3 states: %u draws, %u texture blits, %llu upload bytes, zero software spans/fallback PASS\n",m.draws,m.blits,(unsigned long long)m.uploaded);
    struct cm_context *shared=cm_create(&d,c);assert(shared && cm_share(shared,c));
    /* A texture first uploaded by the share partner is resident in that
     * context's own heap. Destroying the partner must retire its heap (no
     * leak, no callback into freed driver state) and the survivor must
     * upload the still-shared texture again on its next bind. */
    GLuint partner;glGenTextures(1,&partner);
    glActiveTextureARB(GL_TEXTURE0_ARB);glBindTexture(GL_TEXTURE_2D,partner);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,64,64,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);glEnable(GL_TEXTURE_2D);
    triangle();assert(!cm_finish(shared));
    uint64_t partner_upload=m.uploaded;
    cm_destroy(shared);assert(cm_make_current(c));
    glActiveTextureARB(GL_TEXTURE0_ARB);glBindTexture(GL_TEXTURE_2D,partner);
    triangle();assert(!cm_finish(c) && m.uploaded>partner_upload);
    cm_get_cost(c,&cost);assert(!cost.software_spans && !cost.fallback_mask && !cost.error);
    assert(glGetError()==GL_NO_ERROR);
    printf("Mesa r128 share group: partner heap retired, shared texture uploaded again by survivor PASS\n");
    glDeleteTextures(1,&partner);glDeleteTextures(2,textures);test_mesa_swap_control(c);cm_destroy(c);cm_platform_shutdown();r128_mesa_destroy(m.drm);
    assert(!m.allocations);free(m.saved);free(pixels);free(fb);return 0;
}
