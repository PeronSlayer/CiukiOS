/* SPDX-License-Identifier: MIT
 * fx-savagefam: the complete Mesa 7.11.2 Savage driver on every chip the
 * X.Org DDX runs DRI on (Linux chipset 1-7), through the pinned Linux
 * verifier, and the Savage3D register set's refusals. Expected words come
 * from the upstream rules, not from the port: Linux savage_bci.c 822-849
 * (bitmap-descriptor tile format), savage_state.c 38-80 (scissor
 * registers), Mesa savagestate.c 1624-1660 (DestCtrl/ZBufOffset),
 * savagetex.c 1580-1720 (S3D texture registers). */
static unsigned family_tile,family_clears,family_swaps;
static void family_clear(struct mock *m,const uint32_t *p,uint32_t mask)
{
    (void)m; (void)mask;
    /* explicit-PBD clear: p[0] offset, p[1] descriptor (BW disabled) */
    assert(((p[1]>>24)&0xfu)==family_tile && (p[1]&(1u<<28)));
    family_clears++;
}
static void family_swap(struct mock *m,const uint32_t *p)
{
    (void)p;
    /* E3 = front descriptor (destination), E5 = back descriptor (source) */
    assert(((m->bitmap[1]>>24)&0xfu)==family_tile && ((m->bitmap[3]>>24)&0xfu)==family_tile);
    family_swaps++;
}
static void family_triangle(void)
{
    glBegin(GL_TRIANGLES);
    glColor4f(1,.5f,.25f,1);
    glTexCoord2f(0,0); glVertex3f(-.5f,-.5f,0);
    glTexCoord2f(4,0); glVertex3f(.5f,-.5f,0);
    glTexCoord2f(0,4); glVertex3f(-.5f,.5f,0);
    glEnd();
}
static void family_frames(void)
{
    static const char *const names[]={"","Savage3D","Savage/MX/IX","Savage4","ProSavage","Twister","ProSavage DDR","SuperSavage"};
    for(unsigned chipset=1;chipset<=7;chipset++) for(unsigned profile=0;profile<2;profile++) {
        struct mock m={0};
        m.s3d=chipset<=2; m.on_clear=family_clear; m.on_swap=family_swap;
        struct mesa_drm_config c=layout(); c.chipset=chipset;
        if(profile) { c.color_bits=c.depth_bits=16; c.color_pitch=c.depth_pitch=1280; }
        family_tile=chipset<=3 ? (profile ? 2u : 3u) : 1u;
        family_clears=family_swaps=0;
        struct mesa_drm_host host={&m,allocate,deallocate,submit,NULL,NULL,NULL,NULL,NULL};
        m.drm=mesa_drm_create(&host,&c); assert(m.drm);
        drm_savage_init_t i=init(&c); if(profile) i.depth_bpp=16;
        assert(!control(&m,DRM_SAVAGE_BCI_INIT,&i,sizeof(i)));
        unsigned char *fb=calloc(1,0x1000000),*aperture=calloc(1,0x5000000); assert(fb && aperture);
        struct cm_display d={.driver=1,.chipset=chipset,.width=640,.height=480,.color_bits=c.color_bits,
            .depth_bits=c.depth_bits,.double_buffer=1,.alpha_bits=profile?0:8,.stencil_bits=profile?0:8,
            .front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
            .texture=c.texture,.texture_bytes=c.texture_bytes,.framebuffer=fb,.aperture=aperture,
            .framebuffer_bytes=0x1000000,.aperture_bytes=0x5000000,.aperture_pitch=chipset<=2 || !profile ? 8192 : 4096,
            .opaque=&m,.ioctl=control};
        struct cm_context *ctx=cm_create(&d,NULL); assert(ctx);
        const char *extensions=(const char *)glGetString(GL_EXTENSIONS);
        assert(extensions && strstr(extensions,"GL_S3_s3tc"));
        assert(!!strstr(extensions,"GL_EXT_texture_compression_s3tc")==(chipset>=3));
        assert(strstr(extensions,"GL_EXT_vertex_array_bgra"));
        GLint units=0; glGetIntegerv(GL_MAX_TEXTURE_UNITS_ARB,&units);
        assert(units==(chipset<=2 ? 1 : 2)); /* savage_xmesa.c 417-420 */
        glViewport(0,0,640,480); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
        glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        GLuint texture; glGenTextures(1,&texture); glBindTexture(GL_TEXTURE_2D,texture);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        static uint32_t pixels[64*64];
        for(unsigned p=0;p<64*64;p++) pixels[p]=0xff8040c0u;
        for(unsigned level=0,side=64;side;level++,side/=2)
            glTexImage2D(GL_TEXTURE_2D,(GLint)level,GL_RGBA,(GLsizei)side,(GLsizei)side,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
        glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
        glEnable(GL_TEXTURE_2D);
        family_triangle(); glFinish(); assert(glGetError()==GL_NO_ERROR);
        struct cm_cost cost; cm_get_cost(ctx,&cost);
        assert(!cost.error && !cost.fallback_mask && !cost.software_spans && cost.draws);
        assert(m.triangles==1 && !m.rejected && family_clears);
        /* DestCtrl/ZBufOffset: same register and layout on both sets. */
        unsigned tiles=profile ? 10u : 20u;
        uint32_t dest=m.state[0x34]&~0x80u,z=m.state[0x33];
        assert(dest==(((c.back>>11)<<8)|tiles|(profile ? 0 : 0x80000000u)));
        assert(z==((c.depth>>11)|(tiles<<25)|(profile ? 0 : 0x80000000u)));
        if(chipset<=2) {
            /* S3D: one unit at 0x1a-0x1c, texEn (bit 16), mipmapping on
             * (mipmapDisable bit 2 clear), card heap (bits 2:0 = 2), a
             * format of the first eight; the S3D scissor at 0x35/0x36
             * (11-bit X and Y at bit 16). */
            uint32_t addr=m.state[0x1a],descr=m.state[0x1b],ctl=m.state[0x1c];
            assert((ctl&0x10000u) && !(ctl&4u) && (addr&7u)==2u);
            assert((addr&~7u)>=c.texture && (addr&~7u)<c.texture+c.texture_bytes);
            assert((descr&15u)==6 && ((descr>>8)&15u)==6);
            unsigned format=(descr>>16)&7u; assert(format==(profile ? 5u : 3u));  /* ARGB4444 at 16 bpp, ARGB8888 */
            assert((m.state[0x35]&0x07ff07ffu)==0 && (m.state[0x36]&0x07ff07ffu)==(639u|(479u<<16)));
        } else {
            assert((m.state[0x22]&7u)==2u && (m.state[0x27]&(1u<<25)));
            assert((m.state[0x35]&0x00fff7ffu)==0 && (m.state[0x36]&0x00fff7ffu)==(639u|(479u<<12)));
        }
        assert(!cm_swap(ctx) && family_swaps==1 && !m.rejected);
        /* fx-hlstep: the saved lost-context state of this chip's register
         * set when the command buffer fills during a register update. */
        lost_context_state(&m,ctx,chipset<=2,1,family_triangle);
        glDeleteTextures(1,&texture); cm_destroy(ctx);
        mesa_drm_destroy(m.drm); free(aperture); free(fb);
        printf("Mesa Savage family %s (chipset %u) %s: complete driver, %s register set, BD tile %u, mipmapped texture, clear, swap, lost-context state after a full command buffer, no rejection PASS (%u words)\n",
            names[chipset],chipset,profile ? "RGB565/D16" : "XRGB8888/D24S8",chipset<=2 ? "S3D" : "S4",family_tile,m.words);
    }
}
/* A Savage3D buffer with its own STATE (Z, destination, optional texture
 * unit) and one VB_PRIM of 8-dword vertices. */
static int s3d_buffer(struct mock *m,const struct mesa_drm_config *c,const uint32_t *texture,unsigned skip)
{
    static drm_savage_cmd_header_t cmds[16];
    static uint32_t vertices[3*8];
    memset(cmds,0,sizeof(cmds)); memset(vertices,0,sizeof(vertices));
    for(unsigned v=0;v<3;v++) { vertices[v*8]=0x42000000u+v*0x100000u; vertices[v*8+1]=0x42000000u; vertices[v*8+3]=0x3f800000u; }
    unsigned at=0;
    cmds[at].state.cmd=SAVAGE_CMD_STATE; cmds[at].state.start=0x33; cmds[at].state.count=2;
    uint32_t *regs=(uint32_t *)(cmds+at+1);
    regs[0]=(c->depth>>11)|(20u<<25)|0x80000000u; regs[1]=((c->back>>11)<<8)|20u|0x80000000u;
    at+=2;
    if(texture) {
        cmds[at].state.cmd=SAVAGE_CMD_STATE; cmds[at].state.start=0x1a; cmds[at].state.count=3;
        memcpy(cmds+at+1,texture,3*sizeof(uint32_t)); at+=3;
    }
    cmds[at].prim.cmd=SAVAGE_CMD_VB_PRIM; cmds[at].prim.prim=SAVAGE_PRIM_TRILIST; cmds[at].prim.count=3;
    cmds[at].prim.skip=(uint16_t)skip; at++;
    struct drm_clip_rect box={0,0,640,480};
    drm_savage_cmdbuf_t b={.cmd_addr=cmds,.size=at,.vb_addr=vertices,.vb_size=sizeof(vertices),.vb_stride=8,.box_addr=&box,.nbox=1};
    return control(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b));
}
static void s3d_rejections(void)
{
    struct mock m={.s3d=1}; struct mesa_drm_config c=layout(); c.chipset=1;
    struct mesa_drm_host host={&m,allocate,deallocate,submit,NULL,NULL,NULL,NULL,NULL};
    m.drm=mesa_drm_create(&host,&c); assert(m.drm && !mesa_drm_start(m.drm));
    assert(!s3d_buffer(&m,&c,NULL,0) && m.triangles==1 && m.draws==1);
    /* The Savage3D scissor pair, written by savage_emit_clip_rect_s3d. */
    assert(m.state[0x35]==0 && m.state[0x36]==(639u|(479u<<16)));
    /* Savage4-only skip bits (U1/V1): Linux refuses (SAVAGE_SKIP_ALL_S3D). */
    assert(s3d_buffer(&m,&c,NULL,0x40)==-22 && m.draws==1);
    /* A Savage4 selector on a Savage3D: savage_verify_state_s3d refuses. */
    {
        drm_savage_cmd_header_t cmds[2]={0};
        cmds[0].state.cmd=SAVAGE_CMD_STATE; cmds[0].state.start=0x39; cmds[0].state.count=1;
        struct drm_clip_rect box={0,0,640,480};
        drm_savage_cmdbuf_t b={.cmd_addr=cmds,.size=2,.box_addr=&box,.nbox=1};
        unsigned submits=m.submits;
        assert(control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22 && m.submits==submits);
    }
    const uint32_t end=c.texture+c.texture_bytes;
    /* texaddr, texdescr (log2 w 3:0, log2 h 11:8, format 18:16), texctrl
     * (texEn 16, mipmapDisable 2). */
    uint32_t tex[3];
    /* Outside the heap: Linux savage_verify_texaddr refuses the STATE. */
    tex[0]=(end+4096u)|2u; tex[1]=8u|(8u<<8)|(3u<<16); tex[2]=0x10000u|4u;
    unsigned draws=m.draws;
    assert(s3d_buffer(&m,&c,tex,0)==-22 && m.draws==draws);
    /* A 256x256 ARGB8888 single level (256 KiB) ending at the heap end. */
    tex[0]=(end-0x40000u)|2u;
    assert(!s3d_buffer(&m,&c,tex,0) && m.draws==++draws);
    /* The same texture mipmapped: the Savage3D reads every level down to
     * 1x1 (no maximum level), past the heap end: CiukiOS refuses the draw. */
    tex[2]=0x10000u;
    assert(s3d_buffer(&m,&c,tex,0)==-22 && m.draws==draws);
    tex[0]=(end-0x60000u)|2u;  /* room for 256+64+16+4+1+... KiB */
    assert(!s3d_buffer(&m,&c,tex,0) && m.draws==++draws);
    /* A paletted format (1: Pal8Bit565) is never chosen by Mesa: refused. */
    tex[1]=8u|(8u<<8)|(1u<<16); tex[2]=0x10000u|4u;
    assert(s3d_buffer(&m,&c,tex,0)==-22 && m.draws==draws);
    /* A 2048x8 ARGB8888 level: 64 KiB by size, but its 64 incomplete tiles
     * advance 2048 bytes each on the Savage3D series (savagetex.c 296-300):
     * 63 * 2048 + 32 * 4 * 8 bytes. */
    tex[1]=11u|(3u<<8)|(3u<<16);
    tex[0]=(end-0x10000u)|2u;
    assert(s3d_buffer(&m,&c,tex,0)==-22 && m.draws==draws);
    tex[0]=(end-0x20000u)|2u;
    assert(!s3d_buffer(&m,&c,tex,0) && m.draws==++draws);
    /* A disabled unit is never checked (Linux and CiukiOS). */
    tex[0]=(end+4096u)|2u; tex[2]=4u;
    assert(!s3d_buffer(&m,&c,tex,0) && m.draws==++draws);
    mesa_drm_destroy(m.drm);
    /* The Savage2000 is outside the DRI list: no verifier instance. */
    struct mesa_drm_config k=layout(); k.chipset=8;
    assert(!mesa_drm_create(&host,&k));
    k.chipset=0; assert(!mesa_drm_create(&host,&k));
    puts("Savage3D register set: S3D scissor, skip and selector refusals, one-unit texture footprints (all mip levels, 2048-byte incomplete tiles, paletted formats), Savage2000/unknown refused PASS");
}
