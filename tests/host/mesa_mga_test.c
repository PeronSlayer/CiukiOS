/* SPDX-License-Identifier: MIT */
#define USE_MGL_NAMESPACE
#include <GL/gl.h>
#include <GL/glext.h>
#include "mesa_mga_mock.h"
#include "mesa_clear_rectangles.inc"
static void triangle(void) {
    glBegin(GL_TRIANGLES);glColor4f(1,.5f,.25f,.5f);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,0);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,0);glVertex3f(-.5f,-.5f,0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,1,0);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,1,0);glVertex3f(.5f,-.5f,0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,1);glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,1);glVertex3f(-.5f,.5f,0);
    glEnd();
}
static void rejects(struct mga_mock *m) {
    assert(m->captured && m->captured_bytes);
    unsigned char *bad=malloc(m->captured_bytes+1);assert(bad);
    unsigned before=m->submits;
    for(unsigned variant=0;variant<15;variant++) {
        memcpy(bad,m->captured,m->captured_bytes);
        struct cm_mga_wire *h=(void *)bad;
        drm_mga_vertex_t *v=(void *)(bad+sizeof(*h));
        drm_mga_sarea_t *s=(void *)(bad+sizeof(*h)+h->argument_bytes);
        uint32_t *vertices=(void *)((unsigned char *)s+h->state_bytes);
        unsigned bytes=m->captured_bytes;
        switch(variant) {
        case 0: bytes--;break;
        case 1: bad[bytes++]=0xff;break; /* Valid packet plus unconsumed bad tail. */
        case 2: v->idx=1;break; /* Linux's original comparison admits idx==count. */
        case 3: v->used=-1;break;
        case 4: s->context_state.dstorg=0;break;
        case 5: s->tex_state[0].texorg=m->config.texture-4;break;
        case 6: s->tex_state[0].texorg=m->config.texture+m->config.texture_bytes-32;break;
        case 7: s->tex_state[0].texctl^=1u<<10;break; /* Pitch/footprint mismatch. */
        case 8: s->warp_pipe=m->config.chipset==1?8:16;break;
        case 9: s->nbox=9;break;
        case 10: s->boxes[0].x2=641;break;
        case 11: vertices[0]=0x7fc00000;break;
        case 12: s->context_state.dwgctl|=0x80000000u;break;
        case 13: s->context_state.maccess|=0x8000;break;
        case 14: s->nbox=0;break;
        }
        assert(mga_mesa_control(m->drm,DRM_MGA_VERTEX,bad,bytes)==-22);
        assert(m->submits==before);
    }
    assert(!mga_mesa_control(m->drm,DRM_MGA_VERTEX,m->captured,m->captured_bytes));
    assert(m->submits==before+1);free(bad);
    puts("Private targets/texture footprints, pipe/index bounds, NaN, bad tails: zero emitted prefixes PASS");
}
static void indexed_and_blit(struct mga_mock *m) {
    const struct cm_mga_wire *original=(const void *)m->captured;
    const drm_mga_sarea_t *state=(const void *)(m->captured+sizeof(*original)+original->argument_bytes);
    unsigned bytes=sizeof(struct cm_mga_wire)+sizeof(drm_mga_indices_t)+sizeof(*state)+16+original->vertex_bytes;
    unsigned char *wire=calloc(1,bytes);assert(wire);
    struct cm_mga_wire *h=(void *)wire;
    *h=(struct cm_mga_wire){sizeof(drm_mga_indices_t),sizeof(*state),16+original->vertex_bytes,0};
    drm_mga_indices_t *idx=(void *)(wire+sizeof(*h));*idx=(drm_mga_indices_t){.start=0,.end=12,.discard=1};
    memcpy(wire+sizeof(*h)+sizeof(*idx),state,sizeof(*state));
    uint32_t *vertices=(void *)(wire+sizeof(*h)+sizeof(*idx)+sizeof(*state));
    for(unsigned i=0;i<3;i++) vertices[i]=16+i*state->vertsize*4;
    memcpy((unsigned char *)vertices+16,(const unsigned char *)state+sizeof(*state),original->vertex_bytes);
    assert(!mga_mesa_control(m->drm,DRM_MGA_INDICES,wire,bytes) && vertices[0]==16);
    unsigned before=m->submits;vertices[2]=h->vertex_bytes-4;
    assert(mga_mesa_control(m->drm,DRM_MGA_INDICES,wire,bytes)==-22 && m->submits==before);
    free(wire);
    struct { struct cm_mga_wire header;drm_mga_blit_t blit;drm_mga_sarea_t state; } b={0};
    b.header=(struct cm_mga_wire){sizeof(b.blit),sizeof(b.state),0,0};b.state=*state;
    b.blit=(drm_mga_blit_t){.planemask=~0u,.srcorg=m->config.back,.dstorg=m->config.front,
        .src_pitch=(int)(m->config.color_pitch/(m->config.color_bits/8)),.dst_pitch=(int)(m->config.color_pitch/(m->config.color_bits/8)),.ydir=1};
    assert(!mga_mesa_control(m->drm,DRM_MGA_BLIT,&b,sizeof(b)));
    before=m->submits;b.blit.srcorg=0;
    assert(mga_mesa_control(m->drm,DRM_MGA_BLIT,&b,sizeof(b))==-22 && m->submits==before);
    b.blit.srcorg=m->config.back;b.blit.delta_dx=0x7fffffff;
    assert(mga_mesa_control(m->drm,DRM_MGA_BLIT,&b,sizeof(b))==-22 && m->submits==before);
    puts("Original setup-DMA indices and private blits, offset relocation and bad-tail/address rejection PASS");
}
int main(int argc,char **argv) {
    (void)argc;(void)argv;setbuf(stdout,NULL);
    /* fx-legacydrm round 6 (L.12.2): modes 6-11 replay the same real GL
     * through the verifier's asynchronous host (buffer reservation, queue):
     * every SECADDRESS/SETUPADDRESS and index address relocated to the
     * reserved buffer. */
    for(unsigned run=0;run<12;run++) {
        unsigned mode=run%6;bool async=run>=6;
        unsigned chip=(mode%2)+1;
        struct mga_mock m={.config=mga_layout(chip)};
        m.config.color_bits=mode>=4?16:32;m.config.depth_bits=mode>=2?16:24;
        m.config.color_pitch=640*(m.config.color_bits/8);m.config.depth_pitch=640*(m.config.depth_bits==16?2:4);
        struct mga_mesa_host host={&m,mga_allocate,mga_free,mga_decode,async?mga_buffer:NULL,async?mga_queue:NULL};
        m.drm=mga_mesa_create(&host,&m.config);assert(m.drm);
        struct cm_display d={.driver=CM_MGA_FAMILY,.chipset=chip,.width=640,.height=480,.color_bits=m.config.color_bits,.depth_bits=m.config.depth_bits,
            .double_buffer=1,.alpha_bits=m.config.color_bits==32?8:0,.stencil_bits=chip==2 && m.config.depth_bits==24?8:0,
            .front=m.config.front,.back=m.config.back,.depth=m.config.depth,.color_pitch=m.config.color_pitch,.depth_pitch=m.config.depth_pitch,
            .texture=m.config.texture,.texture_bytes=m.config.texture_bytes,.framebuffer_bytes=0x1000000,
            .aperture_bytes=8192*480*5,.aperture_pitch=8192,.opaque=&m,.ioctl=mga_mock_control};
        d.framebuffer=calloc(1,d.framebuffer_bytes);d.aperture=calloc(1,d.aperture_bytes);assert(d.framebuffer && d.aperture);
        struct cm_context *ctx=cm_create(&d,NULL);assert(ctx);
        assert(m.getparams>=1);   /* fx-legacydrm: Mesa's MGA_PARAM_IRQ_NR answered by the original mga_getparam */
        struct clear_oracle oracle={.offsets={d.front,d.back,d.depth},.color_bits=d.color_bits,.depth_bits=d.depth_bits};
        clear_oracle_init(&oracle);m.oracle=&oracle;
        clear_rectangles(ctx,&oracle,d.depth_bits==16?0xffffu:0xffffff00u,d.stencil_bits);
        clear_masks(&oracle,d.stencil_bits,0);
        m.oracle=NULL;clear_oracle_free(&oracle);
        puts("PASS MGA repeated clear/swap pixels, scissor/empty clip, depth disable, colour/stencil masks and values, front/back and packed Z/S isolation");
        glViewport(0,0,640,480);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);
        glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
        GLuint textures[2];glGenTextures(2,textures);
        for(unsigned unit=0;unit<chip;unit++) {
            unsigned side=unit?8:512;uint32_t *pixels=malloc(side*side*4);assert(pixels);
            memset(pixels,255,side*side*4);
            glActiveTextureARB(GL_TEXTURE0_ARB+unit);glBindTexture(GL_TEXTURE_2D,textures[unit]);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP);
            glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,side,side,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
            glEnable(GL_TEXTURE_2D);free(pixels);
        }
        for(unsigned pass=0;pass<2;pass++) {
            if(pass) glBlendFunc(GL_ONE,GL_ONE);
            glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();glFinish();
            struct cm_cost cost;cm_get_cost(ctx,&cost);
            printf("chip=%u color=%u depth=%u pass=%u error=%d fallback=%u spans=%llu draws=%llu submissions=%llu\n",chip,m.config.color_bits,m.config.depth_bits,pass,cost.error,cost.fallback_mask,(unsigned long long)cost.software_spans,(unsigned long long)cost.draws,(unsigned long long)cost.submissions);
            assert(glGetError()==GL_NO_ERROR && !cost.error && !cost.fallback_mask && !cost.software_spans && cost.draws);
            assert((m.registers[0x2c7c/4]&255u)==(pass?0x11u:0x54u));
            assert((m.registers[0x1c00/4]&0x700u)==0x500u); /* LEQUAL. */
            assert(!cm_swap(ctx));
        }
        assert(m.triangles==2 && m.pipes);
        assert((m.registers[0x2c58/4]&255u)==0x22u); /* LINEAR min/mag. */
        assert((m.registers[0x2c30/4]&(3u<<27))==(1u<<27)); /* REPEAT S, CLAMP T. */
        rejects(&m);indexed_and_blit(&m);
        glActiveTextureARB(GL_TEXTURE0_ARB);
        GLuint extra;glGenTextures(1,&extra);glBindTexture(GL_TEXTURE_2D,extra);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        uint32_t pixel=0xffffffffu;
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);triangle();glFinish();
        struct cm_cost small;cm_get_cost(ctx,&small);assert(!small.error && !small.software_spans);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
        for(unsigned level=0,side=512;level<10;level++,side=side>1?side/2:1) {
            uint32_t *pixels=malloc(side*side*4);assert(pixels);memset(pixels,255,side*side*4);
            glTexImage2D(GL_TEXTURE_2D,(int)level,GL_RGBA,(int)side,(int)side,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);free(pixels);
        }
        triangle();glFinish();cm_get_cost(ctx,&small);assert(!small.error && !small.software_spans);
        glDeleteTextures(1,&extra);
        /* fx-legacydrm: every glFinish/swap fence is the original mga_set_fence:
         * one SOFTRAP block per accepted SET_FENCE in the submitted stream. */
        assert(m.fences>=2 && m.softraps==m.fences);
        glDeleteTextures(2,textures);cm_destroy(ctx);
        /* fx-legacydrm round 3: a capability context (read_only: no DRM
         * client, WineD3D's adapter probe) creates its screen with the
         * GETPARAM answers given locally (IRQ_NR 0, CARD_TYPE the chipset):
         * mgaInitDriver fails on any GETPARAM error, and the kernel refuses
         * a context without a client. Nothing reaches the device. */
        {
            unsigned getparams=m.getparams;
            d.read_only=1;
            struct cm_context *caps=cm_create(&d,NULL);
            assert(caps && m.getparams==getparams);
            cm_destroy(caps);d.read_only=0;
        }
        if(async) assert(m.reservations>=4 && m.queues==m.submits && !m.reserved);
        mga_mesa_destroy(m.drm);free(d.aperture);free(d.framebuffer);free(m.captured);
        printf("Mesa MGA chip %u real GL -> Linux verifier -> independent packets, capability context%s PASS\n",chip,
               async?", asynchronous host (buffers reserved and relocated, fx-legacydrm round 6)":"");
    }
    return 0;
}
