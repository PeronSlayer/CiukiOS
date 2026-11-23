/* SPDX-License-Identifier: MIT
 * Independent rectangle oracle: actual Mesa clear/swap -> original DRM
 * packets. This checks buffer lifetime and masks, not silicon raster timing. */
struct frame_oracle {
    struct mesa_drm_config config;
    uint32_t *plane[3];
    unsigned clears[3],swaps;
};
static unsigned frame_plane(const struct frame_oracle *o,uint32_t offset)
{
    if(offset==o->config.front)return 0;
    if(offset==o->config.back)return 1;
    assert(offset==o->config.depth);return 2;
}
static void frame_clear(struct mock *m,const uint32_t *p,uint32_t mask)
{
    struct frame_oracle *o=m->frame_oracle;
    unsigned plane=frame_plane(o,p[0]),bits=plane==2?o->config.depth_bits:o->config.color_bits;
    bits=bits==24?32:bits;
    unsigned pitch=(plane==2?o->config.depth_pitch:o->config.color_pitch)/(bits/8);
    assert(p[1]==(0x11000000u|(bits<<16)|pitch));
    unsigned x=p[3]&0xffff,y=p[3]>>16,w=p[4]&0xffff,h=p[4]>>16;
    assert(x+w<=640 && y+h<=480 && w && h);
    if(bits==16)mask&=0xffff;
    for(unsigned j=y;j<y+h;j++)for(unsigned i=x;i<x+w;i++) {
        uint32_t *pixel=&o->plane[plane][j*640+i];
        *pixel=(*pixel&~mask)|(p[2]&mask);
    }
    o->clears[plane]++;
}
static void frame_swap(struct mock *m,const uint32_t *p)
{
    struct frame_oracle *o=m->frame_oracle;
    assert(m->bitmap[0]==o->config.front && m->bitmap[2]==o->config.back);
    unsigned sx=p[0]&0xffff,sy=p[0]>>16,dx=p[1]&0xffff,dy=p[1]>>16,w=p[2]&0xffff,h=p[2]>>16;
    assert(sx+w<=640 && dx+w<=640 && sy+h<=480 && dy+h<=480 && w && h);
    for(unsigned j=0;j<h;j++)for(unsigned i=0;i<w;i++)
        o->plane[0][(dy+j)*640+dx+i]=o->plane[1][(sy+j)*640+sx+i];
    o->swaps++;
}
static void clear_frames(void)
{
    for(unsigned profile=0;profile<2;profile++) {
        struct frame_oracle o={.config=layout()};
        struct mesa_drm_config *c=&o.config;
        if(profile) { c->color_bits=c->depth_bits=16;c->color_pitch=c->depth_pitch=1280; }
        for(unsigned p=0;p<3;p++) { o.plane[p]=malloc(640*480*4);assert(o.plane[p]); }
        struct mock m={.on_clear=frame_clear,.on_swap=frame_swap,.frame_oracle=&o};
        struct mesa_drm_host host={&m,allocate,deallocate,submit,NULL,NULL,NULL,NULL,NULL};
        m.drm=mesa_drm_create(&host,c);assert(m.drm && !mesa_drm_start(m.drm));
        unsigned char *fb=calloc(1,0x1000000),*aperture=calloc(1,0x5000000);assert(fb && aperture);
        struct cm_display d={.driver=1,.chipset=7,.width=640,.height=480,
            .color_bits=c->color_bits,.depth_bits=c->depth_bits,.double_buffer=1,
            .alpha_bits=profile?0:8,.stencil_bits=profile?0:8,
            .front=c->front,.back=c->back,.depth=c->depth,.color_pitch=c->color_pitch,.depth_pitch=c->depth_pitch,
            .texture=c->texture,.texture_bytes=c->texture_bytes,.framebuffer=fb,.aperture=aperture,
            .framebuffer_bytes=0x1000000,.aperture_bytes=0x5000000,.aperture_pitch=8192,.opaque=&m,.ioctl=control};
        struct cm_context *ctx=cm_create(&d,NULL);assert(ctx);
        /* Previous text/crosshairs and depth survive in all attachments.
         * Every new full clear must remove them on every pixel of BACK/Z,
         * leaving FRONT untouched until the actual upstream swap. */
        for(unsigned frame=0;frame<4;frame++) {
            uint32_t old=profile?0x5a5au:0xa5a55a5au;
            for(unsigned p=0;p<3;p++)for(unsigned i=0;i<640*480;i++)o.plane[p][i]=old;
            glDrawBuffer(GL_BACK);glDisable(GL_SCISSOR_TEST);glColorMask(1,1,1,1);glDepthMask(1);
            glClearColor(frame&1?1:0,frame&1?0:1,0,1);glClearDepth(1);
            glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);glFinish();
            uint32_t color=profile?(frame&1?0xf800:0x07e0):(frame&1?0xffff0000u:0xff00ff00u);
            for(unsigned i=0;i<640*480;i++) {
                assert(o.plane[0][i]==old && o.plane[1][i]==color);
                assert(o.plane[2][i]==(profile?0:0xa5000000u));
            }
            assert(!cm_swap(ctx));
            for(unsigned i=0;i<640*480;i++)assert(o.plane[0][i]==color);
        }
        /* Bottom-left GL scissor -> top-left DRM rectangle. Colour masks
         * and depth write-disable must not affect unrelated pixels. */
        glEnable(GL_SCISSOR_TEST);glScissor(7,11,13,17);glColorMask(0,0,1,0);glDepthMask(0);
        glClearColor(0,0,1,0);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);glFinish();
        uint32_t before=profile?0xf800:0xffff0000u,after=profile?0xf81f:0xffff00ffu;
        for(unsigned y=0;y<480;y++)for(unsigned x=0;x<640;x++)
            assert(o.plane[1][y*640+x]==(x>=7 && x<20 && y>=452 && y<469?after:before));
        assert(o.clears[2]==4);
        /* A zero-area/outside scissor emits no clear. Swap still copies
         * the entire drawable, including outside that scissor. */
        unsigned clears=o.clears[1];
        glScissor(700,0,0,1);glClear(GL_COLOR_BUFFER_BIT);glFinish();assert(o.clears[1]==clears);
        assert(!cm_swap(ctx));
        assert(!memcmp(o.plane[0],o.plane[1],640*480*4));
        glDisable(GL_SCISSOR_TEST);glColorMask(1,1,1,1);glDrawBuffer(GL_FRONT);
        glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);glFinish();
        for(unsigned i=0;i<640*480;i++)assert(o.plane[0][i]==(profile?0:0xff000000u));
        assert(o.plane[1][0]==before && o.swaps==5 && glGetError()==GL_NO_ERROR);
        if(!profile) {
            /* Stencil-only clears preserve all 24 depth bits and masked
             * stencil bits; a combined clear updates exactly both planes. */
            for(unsigned i=0;i<640*480;i++)o.plane[2][i]=0xa5123456u;
            glStencilMask(0x0f);glClearStencil(0x3c);glClear(GL_STENCIL_BUFFER_BIT);glFinish();
            for(unsigned i=0;i<640*480;i++)assert(o.plane[2][i]==0xac123456u);
            glStencilMask(0xf0);glClearStencil(0x51);glDepthMask(1);
            glClear(GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT);glFinish();
            for(unsigned i=0;i<640*480;i++)assert(o.plane[2][i]==0x5c000000u);
            assert(o.clears[2]==6);
        }
        cm_destroy(ctx);mesa_drm_destroy(m.drm);free(fb);free(aperture);
        for(unsigned p=0;p<3;p++)free(o.plane[p]);
    }
    puts("PASS fx-t23q3 real Mesa/DRM clear+swap: every pixel, repeated frames, RGB565/D16 and ARGB8888/D24, front/back isolation, colour/stencil masks and values, scissor/empty clip, depth write-disable");
}
