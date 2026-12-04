/* SPDX-License-Identifier: MIT
 * fx-q3cin: Quake III 1.32's cinematic frame through the complete Mesa
 * 7.11.2 Savage driver at 16 bpp (the trial mode, 800x600x16 in a 640x480
 * fixture). Call sequence of the GPL source (id-Software/Quake-III-Arena):
 * code/renderer/tr_backend.c RE_StretchRaw: GL_Bind(tr.scratchImage[client]);
 * glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, cols, rows, 0, GL_RGBA,
 * GL_UNSIGNED_BYTE) with LINEAR filters and GL_CLAMP on the first frame,
 * glTexSubImage2D of the whole image while `dirty` on every later one;
 * glColor3f(tr.identityLight x3); one GL_QUADS with texture coordinates
 * 0.5/cols .. (cols-0.5)/cols in the 2D projection (RB_SetGL2D: ortho,
 * no depth test, no cull, no blend); then the swap. The id logo and every
 * other RoQ of pak0.pk3 are 512x256.
 * The trial log (upd13f) shows this path working at start-up (524288 bytes
 * uploaded on each of 62 frames, one draw of 112 vertex bytes per frame);
 * the missing picture came from the doubled mouse click (see
 * docs/validation/fx-q3cin.md). This case keeps the rendering half proven:
 * each frame's new texels reach the card's texture memory (savage_tex.c
 * savageTexSubImage2D marks the tiles dirty, savageUploadTexImages writes
 * them before the draw) and each frame's quad reaches the command stream.
 * Synthesized pixels; no game data. */
static uint32_t q3cin_texel(const unsigned char *base,unsigned texels,unsigned size,unsigned *uniform) {
    uint32_t first=0; unsigned same=0; memcpy(&first,base,size);
    for(unsigned at=0;at<texels;at++) same+=!memcmp(base+at*size,&first,size);
    *uniform=same; return first;
}
static void q3cin_cinematic(void) {
    struct mock m={0};
    struct mesa_drm_config c={.chipset=7,.width=640,.height=480,.color_bits=16,.depth_bits=16,
        .heap_first=0x100000,.heap_bytes=0xf00000,.front=0x100000,.back=0x200000,.depth=0x300000,
        .color_pitch=1280,.depth_pitch=1280,.texture=0x400000,.texture_bytes=0xb00000};
    struct mesa_drm_host host={&m,allocate,deallocate,submit,NULL,NULL,NULL,NULL,NULL};
    m.drm=mesa_drm_create(&host,&c); assert(m.drm);
    drm_savage_init_t i=init(&c); i.depth_bpp=16;
    assert(!control(&m,DRM_SAVAGE_BCI_INIT,&i,sizeof(i)));
    unsigned char *fb=calloc(1,0x1000000),*aperture=calloc(1,0x5000000); assert(fb && aperture);
    struct cm_display d={.driver=1,.chipset=7,.width=640,.height=480,.color_bits=16,.depth_bits=16,
        .double_buffer=1,.front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.framebuffer=fb,.aperture=aperture,
        .framebuffer_bytes=0x1000000,.aperture_bytes=0x5000000,.aperture_pitch=8192,.opaque=&m,.ioctl=control};
    struct cm_context *ctx=cm_create(&d,NULL); assert(ctx);
    savageContextPtr s=SAVAGE_CONTEXT(_mesa_get_current_context());
    enum { COLS=512, ROWS=256, FRAMES=8 };
    uint32_t *pixels=malloc(COLS*ROWS*4); assert(pixels);
    GLuint scratch; glGenTextures(1,&scratch);
    /* RB_SetGL2D */
    glViewport(0,0,640,480); glScissor(0,0,640,480);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0,640,480,0,0,1);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_BLEND);
    glEnable(GL_TEXTURE_2D); glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
    uint32_t previous=0,address=0; unsigned texel_bytes=0;
    struct cm_cost before,after; cm_get_cost(ctx,&before);
    for(unsigned frame=0;frame<FRAMES;frame++) {
        /* A new picture each frame: one colour, far apart in 5:6:5. */
        uint32_t rgba=0xff000000u|((frame*37u+20u)&255u)|(((frame*83u+90u)&255u)<<8)|(((255u-frame*29u)&255u)<<16);
        for(unsigned p=0;p<COLS*ROWS;p++) pixels[p]=rgba;
        unsigned draws=m.draws,triangles=m.triangles,swaps=m.swaps;
        glFinish();   /* RE_StretchRaw: "we definately want to sync every frame for the cinematics" */
        glBindTexture(GL_TEXTURE_2D,scratch);
        if(!frame) {
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGB8,COLS,ROWS,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
            glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP);
            glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP);
        } else glTexSubImage2D(GL_TEXTURE_2D,0,0,0,COLS,ROWS,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
        glColor3f(1,1,1);
        glBegin(GL_QUADS);
        glTexCoord2f(0.5f/COLS,0.5f/ROWS); glVertex2f(0,0);
        glTexCoord2f((COLS-0.5f)/COLS,0.5f/ROWS); glVertex2f(640,0);
        glTexCoord2f((COLS-0.5f)/COLS,(ROWS-0.5f)/ROWS); glVertex2f(640,480);
        glTexCoord2f(0.5f/COLS,(ROWS-0.5f)/ROWS); glVertex2f(0,480);
        glEnd();
        assert(!cm_swap(ctx) && glGetError()==GL_NO_ERROR);
        /* The quad of this frame reached the engine, then the swap. */
        assert(m.draws==draws+1 && m.triangles==triangles+2 && m.swaps==swaps+1 && !m.rejected);
        /* The texture the engine samples is in the card heap, and its memory
         * holds this frame's picture: one colour, not the previous frame's. */
        uint32_t addr=m.state[SAVAGE_TEXADDR0_S4];
        assert((addr&7u)==2u && (addr&~7u)>=c.texture && (addr&~7u)<c.texture+c.texture_bytes);
        if(frame) assert(addr==address);   /* the same image, updated in place */
        address=addr;
        const unsigned char *texels=(const unsigned char *)s->savageScreen->texVirtual[SAVAGE_CARD_HEAP]+
            ((addr&~7u)-s->savageScreen->textureOffset[SAVAGE_CARD_HEAP]);
        /* GL_RGB8 names its component size: Mesa savage stores 8:8:8:8
         * (savageChooseTextureFormat), 512x256x4 = the 524288 bytes a frame
         * of the trial log. */
        GLint red=0; glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_RED_SIZE,&red);
        texel_bytes=red==8?4:2;
        unsigned uniform; uint32_t texel=q3cin_texel(texels,COLS*ROWS,texel_bytes,&uniform);
        if(uniform!=COLS*ROWS || (frame && texel==previous))
            printf("fx-q3cin frame %u: texel %08x previous %08x uniform %u of %u\n",frame,texel,previous,uniform,COLS*ROWS);
        assert(uniform==COLS*ROWS && (!frame || texel!=previous));
        previous=texel;
    }
    cm_get_cost(ctx,&after);
    assert(!after.error && !after.fallback_mask && after.software_spans==before.software_spans);
    assert(after.draws-before.draws==FRAMES);
    /* upload_bytes counts transfers through the upload callback; this fixture's
     * texture heap is mapped, so the texel memory above is the proof. */
    glDeleteTextures(1,&scratch); free(pixels); cm_destroy(ctx);
    mesa_drm_destroy(m.drm); free(aperture); free(fb);
    printf("Mesa Savage Quake III cinematic: TexImage2D then %u TexSubImage2D frames of 512x256, each frame's texels (%u bytes each) in card texture memory "
           "and its quad in the command stream, no fallback PASS\n",FRAMES-1,texel_bytes);
}
