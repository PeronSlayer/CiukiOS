/* SPDX-License-Identifier: MIT */
/* Same sequence on each family, through Mesa and the real kernel verifier. */
static void clear_rectangles(struct cm_context *ctx,struct clear_oracle *o,uint32_t zmax,unsigned stencil) {
    glViewport(0,0,640,480);
    for(unsigned frame=0;frame<4;frame++) {
        for(unsigned p=0;p<3;p++)for(unsigned i=0;i<640*480;i++)o->plane[p][i]=(p==2?o->depth_bits:o->color_bits)==16?0x5678:0x12345678;
        glDrawBuffer(GL_BACK);glDisable(GL_SCISSOR_TEST);glDisable(GL_DEPTH_TEST);
        glColorMask(1,1,1,1);glDepthMask(1);glStencilMask(255);glClearStencil(0);
        glClearColor(frame&1?1:0,frame&1?0:1,0,1);glClearDepth(1);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT|(stencil?GL_STENCIL_BUFFER_BIT:0));glFinish();
        unsigned error=glGetError();if(error)fprintf(stderr,"clear GL error=%x color=%u depth=%u\n",error,o->color_bits,o->depth_bits);assert(!error);
        uint32_t color=o->color_bits==16?(frame&1?0xf800:0x07e0):(frame&1?0xffff0000u:0xff00ff00u);
        for(unsigned i=0;i<640*480;i++) {
            if(o->plane[0][i]!=(o->color_bits==16?0x5678u:0x12345678u) || o->plane[1][i]!=color || o->plane[2][i]!=zmax)
                fprintf(stderr,"clear pixel=%u colorbits=%u depthbits=%u front=%08x back=%08x want=%08x z=%08x wantz=%08x clears=%u,%u,%u\n",i,o->color_bits,o->depth_bits,o->plane[0][i],o->plane[1][i],color,o->plane[2][i],zmax,o->clears[0],o->clears[1],o->clears[2]);
            assert(o->plane[0][i]==(o->color_bits==16?0x5678u:0x12345678u) && o->plane[1][i]==color && o->plane[2][i]==zmax);
        }
        assert(!cm_swap(ctx));for(unsigned i=0;i<640*480;i++)assert(o->plane[0][i]==color);
    }
    unsigned depths=o->clears[2];
    glEnable(GL_SCISSOR_TEST);glScissor(7,11,13,17);glDepthMask(0);glClearColor(0,0,1,1);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);glFinish();
    uint32_t before=o->color_bits==16?0xf800:0xffff0000u,after=o->color_bits==16?0x001f:0xff0000ffu;
    for(unsigned y=0;y<480;y++)for(unsigned x=0;x<640;x++)assert(o->plane[1][y*640+x]==(x>=7 && x<20 && y>=452 && y<469?after:before));
    assert(o->clears[2]==depths);
    unsigned colors=o->clears[1];glScissor(700,0,0,1);glClear(GL_COLOR_BUFFER_BIT);glFinish();assert(o->clears[1]==colors);
    assert(!cm_swap(ctx) && !memcmp(o->plane[0],o->plane[1],640*480*4));
    glDisable(GL_SCISSOR_TEST);glDrawBuffer(GL_FRONT);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);glFinish();
    for(unsigned i=0;i<640*480;i++)assert(o->plane[0][i]==(o->color_bits==16?0:0xff000000u));
    glDrawBuffer(GL_BACK);glDepthMask(1);
    assert(glGetError()==GL_NO_ERROR);
}
/* The packed Z/S byte differs by family: MGA S8 is low, SiS S8 high. */
static void clear_masks(struct clear_oracle *o,unsigned stencil,unsigned stencil_shift) {
    uint32_t old=o->color_bits==16?0xc7d8:0xa5b6c7d8;
    for(unsigned i=0;i<640*480;i++)o->plane[1][i]=old;
    glDrawBuffer(GL_BACK);glEnable(GL_SCISSOR_TEST);glScissor(7,11,13,17);glDepthMask(0);
    glColorMask(0,0,1,0);glClearColor(0,0,1,0);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);glFinish();
    uint32_t blue=o->color_bits==16?31:255;
    for(unsigned y=0;y<480;y++)for(unsigned x=0;x<640;x++)assert(o->plane[1][y*640+x]==(x>=7 && x<20 && y>=452 && y<469?(old|blue):old));
    for(unsigned i=0;i<640*480;i++)o->plane[1][i]=old;
    glColorMask(1,0,1,0);glClearColor(1,0,1,0);glClear(GL_COLOR_BUFFER_BIT);glFinish();
    uint32_t rb=o->color_bits==16?0xf81f:0x00ff00ff;
    for(unsigned y=0;y<480;y++)for(unsigned x=0;x<640;x++)assert(o->plane[1][y*640+x]==(x>=7 && x<20 && y>=452 && y<469?(old|rb):old));
    /* Masked FRONT clears exercise inclusive hardware scissor edges,
     * especially the last column/row and a one-pixel corner. */
    glDisable(GL_SCISSOR_TEST);glDrawBuffer(GL_FRONT);glColorMask(0,0,1,0);glClearColor(0,0,1,0);
    for(unsigned i=0;i<640*480;i++)o->plane[0][i]=old;
    glClear(GL_COLOR_BUFFER_BIT);glFinish();
    for(unsigned i=0;i<640*480;i++)assert(o->plane[0][i]==(old|blue));
    glEnable(GL_SCISSOR_TEST);glScissor(639,0,1,1);glClearColor(0,0,0,0);glClear(GL_COLOR_BUFFER_BIT);glFinish();
    for(unsigned i=0;i<640*480;i++)assert(o->plane[0][i]==(i==640*480-1?(old&~blue):(old|blue)));
    glDrawBuffer(GL_BACK);
    if(stencil) {
        glDisable(GL_SCISSOR_TEST);glColorMask(0,0,0,0);
        uint32_t zold=stencil_shift?0xa5123456:0x123456a5;
        for(unsigned i=0;i<640*480;i++)o->plane[2][i]=zold;
        glStencilMask(0x0f);glClearStencil(0x3c);glClear(GL_STENCIL_BUFFER_BIT);glFinish();
        uint32_t expected=(zold&~(255u<<stencil_shift))|(0xacu<<stencil_shift);
        for(unsigned i=0;i<640*480;i++)assert(o->plane[2][i]==expected);
        glStencilMask(0xf0);glClearStencil(0x51);glDepthMask(1);glClearDepth(1);
        glClear(GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT);glFinish();
        expected=(stencil_shift?0xffffffu:0xffffff00u)|(0x5cu<<stencil_shift);
        for(unsigned i=0;i<640*480;i++)assert(o->plane[2][i]==expected);
        /* A depth-only clear must preserve stencil, and vice versa. */
        glClearDepth(0);glClear(GL_DEPTH_BUFFER_BIT);glFinish();
        expected=0x5cu<<stencil_shift;
        for(unsigned i=0;i<640*480;i++)assert(o->plane[2][i]==expected);
    }
    glDisable(GL_SCISSOR_TEST);glDepthMask(1);glColorMask(1,1,1,1);glStencilMask(255);glClearDepth(1);
    assert(glGetError()==GL_NO_ERROR);
}
