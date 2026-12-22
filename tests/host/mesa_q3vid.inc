/* SPDX-License-Identifier: MIT
 * q3vid: Quake III Arena's vid_restart (r_mode changed) on the trial machine
 * (test build a92b2aa0): GLimp_Shutdown (wglMakeCurrent NULL,
 * wglDeleteContext, ReleaseDC, DestroyWindow, ChangeDisplaySettings 0), then
 * GLimp_Init (ChangeDisplaySettings to the new mode, CreateWindowEx,
 * GLW_ChoosePFD, SetPixelFormat, wglCreateContext, wglMakeCurrent, the first
 * frames); id Software's GPL release, code/win32/win_glimp.c GLimp_Shutdown,
 * GLW_CreateWindow, GLW_InitDriver:
 * https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_glimp.c
 * On the trial the lease was revoked (a click outside the 512x384 screen
 * activated the desktop) while wglMakeCurrent was opening the DRM device,
 * granted again twice when the game window was activated, and the game
 * exited with code 1: the device stayed bound to the revoked lease, the
 * kernel answered EACCES, and Mesa 7.11.2 savageFlushCmdBufLocked calls
 * exit(1) on a failed DRM_SAVAGE_BCI_CMDBUF. On the old code this scenario
 * ends the test process with status 1 at the first flush after the revoke.
 * Included by mesa_wgl_test.c (its model, fakes and helpers). */
static unsigned q3vid_lost_records,q3vid_rebound_records,q3vid_refused_records;
static int q3vid_revoke_after_open;
static bool q3vid_live(uint32_t pid,uint32_t token,uint32_t generation)
{ (void)pid; return !model.no_lease && token==model.token && generation==model.generation; }
/* display_present revoke: the mode returns to the desktop (a new display
 * generation), the kernel closes the lease's DRM client (drm_reap) and its
 * card memory is reused by the desktop. */
static void q3vid_revoke(void)
{
    model.no_lease=1; model.token++; model.generation++; model.service->generation=model.generation;
    drm_reap(model.service,q3vid_live);
    memset(model.texture,0xa5,layout().texture_bytes);
}
static void q3vid_grant(void)
{ model.no_lease=0; model.token++; model.generation++; model.service->generation=model.generation; }
static void q3vid_record(const char *line)
{
    if(!strncmp(line,"[gl] mesa phase=lost ",21)) q3vid_lost_records++;
    if(!strncmp(line,"[gl] mesa phase=rebound ",24)) q3vid_rebound_records++;
    if(!strncmp(line,"[gl] mesa phase=rebind result=refused ",38)) q3vid_refused_records++;
}
static void q3vid_frame(GLuint texture)
{
    w32_glViewport(0,0,640,480);w32_glClearColor(0,0,0,0);
    w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    w32_glMatrixMode(GL_PROJECTION);w32_glLoadIdentity();w32_glOrtho(0,640,480,0,0,1);
    w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();
    w32_glEnable(GL_TEXTURE_2D);w32_glBindTexture(GL_TEXTURE_2D,texture);
    for(unsigned i=0;i<40;i++) {   /* enough batches to fill and flush Mesa's command buffer */
        w32_glBegin(GL_TRIANGLES);
        w32_glTexCoord2f(0,0);w32_glVertex2f(10.f+i,10);
        w32_glTexCoord2f(1,0);w32_glVertex2f(300.f+i,10);
        w32_glTexCoord2f(0,1);w32_glVertex2f(10.f+i,200);
        w32_glEnd();
        w32_glFlush();
    }
}
/* GLimp_Init on a fresh window DC: returns the current HGLRC. */
static HGLRC q3vid_init(void)
{
    display_bpp=32;
    assert(DeleteDC(model.dc));
    static uint32_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,32,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR want={.nSize=40,.nVersion=1,
        .dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,.iPixelType=PFD_TYPE_RGBA,
        .cColorBits=32,.cDepthBits=24,.cStencilBits=8};
    int format=q3_choose_pfd(model.dc,&want);assert(format);
    PIXELFORMATDESCRIPTOR got;assert(DescribePixelFormat(model.dc,format,sizeof(got),&got));
    assert(SetPixelFormat(model.dc,format,&got));
    HGLRC rc=wglCreateContext(model.dc);assert(rc);
    assert(wglMakeCurrent(model.dc,rc));   /* GLW_InitDriver: TRY_PFD_FAIL_HARD if this fails */
    assert(gl_current()->mesa_private && gl_current()->path_hardware);
    return rc;
}
static void q3vid_shutdown(HGLRC rc)
{ assert(wglMakeCurrent(0,0) && wglDeleteContext(rc)); }
/* Each 64 KiB granule the game had written (non-zero before the revoke) is
 * the same again; the revoke filled the kernel's copy with 0xa5. */
static int q3vid_texture_intact(const unsigned char *saved,unsigned bytes)
{
    unsigned written=0;
    for(unsigned at=0;at<bytes;at+=65536) {
        unsigned n=bytes-at<65536?bytes-at:65536,used=0;
        for(unsigned i=0;i<n && !used;i++) used=saved[at+i]!=0;
        if(!used) continue;
        written++;
        if(memcmp(model.texture+at,saved+at,n)) return 0;
    }
    return written>0;
}
static void q3vid(void)
{
    struct mesa_drm_config cfg=layout();
    unsigned char *saved=malloc(cfg.texture_bytes);assert(saved);
    memset(model.texture,0,cfg.texture_bytes);   /* earlier scenarios' devices wrote here too */
    /* 1. A running game: textures uploaded, frames presented. */
    unsigned opens=model.opens,closes=model.closes;
    HGLRC rc=q3vid_init();assert(model.opens==opens+1);
    GLuint wall=q3_image(256,256,GL_RGBA,1,0xff4080a0u);
    q3vid_frame(wall);assert(w32_gl_swap(model.dc));
    unsigned presents=model.presents,uploaded=model.uploaded;
    assert(presents && uploaded);
    memcpy(saved,model.texture,cfg.texture_bytes);
    /* 2. The lease is revoked (Alt+Tab, a click on the desktop): the game
     * keeps rendering; nothing reaches the kernel, nothing exits. */
    q3vid_revoke();
    for(unsigned f=0;f<3;f++) {
        q3vid_frame(wall);assert(w32_glGetError()==GL_NO_ERROR);
        assert(!w32_gl_swap(model.dc));   /* no lease, no frame */
    }
    assert(model.presents==presents && q3vid_lost_records==1);
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error);
    /* 3. The game window is activated again: a new lease of the same mode.
     * The device follows it, its texture memory is written again, frames reach
     * the screen. */
    q3vid_grant();
    unsigned before_uploads=model.uploaded;
    q3vid_frame(wall);assert(w32_gl_swap(model.dc));
    assert(model.opens==opens+2 && model.presents==presents+1 && q3vid_rebound_records==1 && q3vid_lost_records==1);
    assert(model.uploaded>before_uploads);
    assert(q3vid_texture_intact(saved,cfg.texture_bytes));   /* every texture is back where Mesa left it */
    GLuint late=q3_image(64,64,GL_RGBA,0,0xff00ff00u);
    w32_glBindTexture(GL_TEXTURE_2D,late);q3vid_frame(late);assert(w32_gl_swap(model.dc));
    cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error && !cost.software_spans);
    assert(w32_glGetError()==GL_NO_ERROR);
    w32_glDeleteTextures(1,&wall);w32_glDeleteTextures(1,&late);
    q3vid_shutdown(rc);assert(model.closes==closes+2 && !model.service->drm);   /* reaped at the revoke, closed at the delete */
    /* 4. vid_restart, the trial sequence, five times: the lease of the new
     * window is revoked right after the DRM device opened, then granted
     * again when the window is activated. */
    for(unsigned round=0;round<5;round++) {
        q3vid_revoke(); q3vid_grant();   /* GLimp_Shutdown's ChangeDisplaySettings(0), GLimp_Init's CDS */
        unsigned o=model.opens,lost=q3vid_lost_records,rebound=q3vid_rebound_records;
        q3vid_revoke_after_open=1;
        rc=q3vid_init();assert(!q3vid_revoke_after_open && model.opens==o+1);
        GLuint image=q3_image(128,128,GL_RGBA,1,0xff102030u+round);   /* R_Init: textures while lost */
        q3vid_frame(image);assert(!w32_gl_swap(model.dc));
        assert(q3vid_lost_records==lost+1);
        q3vid_grant();
        unsigned p=model.presents;
        for(unsigned f=0;f<3;f++) { q3vid_frame(image);assert(w32_gl_swap(model.dc)); }
        assert(model.presents==p+3 && model.opens==o+2 && q3vid_rebound_records==rebound+1);
        assert(w32_glGetError()==GL_NO_ERROR);
        w32_glDeleteTextures(1,&image);
        q3vid_shutdown(rc);assert(!model.service->drm);
    }
    /* 5. A grant whose drawable layout differs cannot carry the context:
     * refused once, recorded, no exit; the program's next context opens. */
    rc=q3vid_init();
    GLuint image=q3_image(64,64,GL_RGBA,0,0xff445566u);
    q3vid_revoke(); q3vid_grant(); model.layout_change=1;
    unsigned refused=q3vid_refused_records;
    q3vid_frame(image);assert(!w32_gl_swap(model.dc));
    q3vid_frame(image);assert(!w32_gl_swap(model.dc));
    assert(q3vid_refused_records==refused+1);
    model.layout_change=0;
    w32_glDeleteTextures(1,&image);
    q3vid_shutdown(rc);
    rc=q3vid_init();q3vid_frame(0);assert(w32_gl_swap(model.dc));q3vid_shutdown(rc);
    assert(!model.service->drm);
    free(saved);
    puts("q3vid: lease revoked under a running game and during wglMakeCurrent, granted again (five vid_restart rounds): no exit, no GL error, the device follows the new lease with its textures written again, a different layout refused once PASS");
}
/* fx-chromefin part 15 (lead decision 1 on the Part 14 report): the same-lease
 * reopen of sdk/mesa/device.c cm_device_follow on the Savage's own model. An
 * accelerator recovery stop closes every DRM client of the device
 * (drm.c drm_close_service -> drm_close_excluded) while the program keeps its
 * lease: the same token and generation. The next request of the old client
 * answers EACCES (drm_client_request: no client), the device is lost, and the
 * next present opens the same lease again, writes the touched texture
 * granules back and tells the family (savage.c rebound: no swap event
 * pending, the context's register state re-emitted). The stop wipes the
 * kernel's texture memory (0xa5), as the desktop's reuse would. Afterwards
 * the program draws again: frames reach the screen, its kept texture is
 * sampled from intact texels and a texture it creates now is uploaded to the
 * new client. Without the same-lease reopen the device stays lost on its own
 * lease and no frame is shown again (the swap answers TRUE for frames that go
 * nowhere). */
static int q3vid_draw_intact(const unsigned char *saved)
{
    struct mesa_drm_config c=layout();
    if(!(q3.descr&(1u<<25))) return 0;
    uint32_t at=(q3.addr&~7u)-c.texture;
    unsigned w=1u<<(q3.descr&15),h=1u<<((q3.descr>>4)&15),fmt=(q3.descr>>8)&15;
    unsigned bytes=w*h*(fmt==3?4:fmt>=12?1:2);
    if(at>c.texture_bytes || bytes>c.texture_bytes-at) return 0;
    return !memcmp(model.texture+at,saved+at,bytes);
}
static void q3vid_recovery(void)
{
    struct mesa_drm_config cfg=layout();
    unsigned char *saved=malloc(cfg.texture_bytes);assert(saved);
    memset(model.texture,0,cfg.texture_bytes);
    unsigned opens=model.opens,closes=model.closes,rejected=model.gpu.rejected;
    unsigned lost=q3vid_lost_records,rebound=q3vid_rebound_records;
    HGLRC rc=q3vid_init();assert(model.opens==opens+1);
    model.gpu.on_draw=q3_draw;q3.empty=0;
    GLuint wall=q3_image(256,256,GL_RGBA,1,0xff4080a0u);
    for(unsigned f=0;f<2;f++) { q3vid_frame(wall);assert(w32_gl_swap(model.dc)); }
    memcpy(saved,model.texture,cfg.texture_bytes);
    uint32_t wall_addr=q3.addr,token=model.token,generation=model.generation;
    assert(q3vid_draw_intact(saved));
    /* The recovery stop: every client closed, the lease stays. */
    assert(!drm_close_service(model.service) && !model.service->drm && model.closes==closes+1);
    memset(model.texture,0xa5,cfg.texture_bytes);
    unsigned presents=model.presents,draws=model.gpu.draws;
    /* Within two presents the device is lost and reopened on its own lease. */
    for(unsigned f=0;f<2 && q3vid_rebound_records==rebound;f++) { q3vid_frame(wall);(void)w32_gl_swap(model.dc); }
    if(q3vid_rebound_records!=rebound+1 || model.opens!=opens+2)
        fprintf(stderr,"part 15 savage recovery: lost %u rebound %u opens %u/%u presents %u/%u\n",
                q3vid_lost_records-lost,q3vid_rebound_records-rebound,model.opens,opens,model.presents,presents);
    assert(q3vid_lost_records==lost+1 && q3vid_rebound_records==rebound+1 && model.opens==opens+2);
    assert(model.token==token && model.generation==generation && model.service->drm);
    assert(q3vid_texture_intact(saved,cfg.texture_bytes));   /* the touched granules written again */
    /* It draws again: the kept texture from intact texels, then a new one. */
    unsigned shown=model.presents;
    q3vid_frame(wall);assert(w32_gl_swap(model.dc));
    assert(model.presents==shown+1 && model.gpu.draws>draws && q3.addr==wall_addr && q3vid_draw_intact(saved));
    unsigned uploaded=model.uploaded;
    GLuint late=q3_image(64,64,GL_RGBA,0,0xff00ff00u);
    q3vid_frame(late);assert(w32_gl_swap(model.dc));
    assert(model.presents==shown+2 && model.uploaded>uploaded && q3.addr!=wall_addr && !q3.empty);
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error && !cost.software_spans);
    assert(w32_glGetError()==GL_NO_ERROR && model.gpu.rejected==rejected);
    w32_glDeleteTextures(1,&wall);w32_glDeleteTextures(1,&late);
    model.gpu.on_draw=0;
    q3vid_shutdown(rc);assert(model.closes==closes+2 && !model.service->drm);
    free(saved);
    printf("chromefin P15 savage recovery stop: same lease reopened (lost %u, rebound %u, opens %u), kept texture %#x intact, new texture %#x, frames shown PASS\n",
           q3vid_lost_records-lost,q3vid_rebound_records-rebound,model.opens-opens,wall_addr,q3.addr);
}
/* fx-chromefin part 16 (review r7 finding 1): a paused lease resumes on the
 * client it kept (sdk/mesa/device.c exchange: EAGAIN on a lease-bound
 * request, the display composing; resume: AGES, the replay of the touched
 * granules, the family's rebound only). The client is the same, so its
 * event counter goes on (s3savage/mesa_drm.c event_counter): the swap after
 * the resume still waits for the swap event emitted before the pause, as
 * Mesa 7.11.2 savageSwapBuffers limits the lag to one frame
 * (savageioctl.c:460-473, lastSwap). The kept texture stays where it was,
 * the replay is the only upload, nothing errs. With the split reverted
 * (savage.c reopened's lastSwap=0 done on a resume) the swap after the
 * resume sends no EVENT_WAIT. */
static void q3vid_pause(void)
{
    struct mesa_drm_config cfg=layout();
    unsigned char *saved=malloc(cfg.texture_bytes);assert(saved);
    memset(model.texture,0,cfg.texture_bytes);
    unsigned opens=model.opens,closes=model.closes,rejected=model.gpu.rejected;
    unsigned lost=q3vid_lost_records,rebound=q3vid_rebound_records;
    HGLRC rc=q3vid_init();assert(model.opens==opens+1);
    model.gpu.on_draw=q3_draw;q3.empty=0;
    GLuint wall=q3_image(256,256,GL_RGBA,1,0xff4080a0u);
    for(unsigned f=0;f<2;f++) { q3vid_frame(wall);assert(w32_gl_swap(model.dc)); }
    memcpy(saved,model.texture,cfg.texture_bytes);
    uint32_t wall_addr=q3.addr;
    assert(q3vid_draw_intact(saved));
    for(unsigned cycle=0;cycle<3;cycle++) {
        unsigned emitted=model.last_emit,waits=model.event_waits,uploaded=model.uploaded,shown=model.presents;
        assert(emitted);   /* the last swap's event (sync_frames off: emitted after the swap) */
        /* The lease composes: one request answered EAGAIN, the desktop
         * reuses the covered memory. */
        model.eagain=1;memset(model.texture,0xa5,cfg.texture_bytes);
        q3vid_frame(wall);   /* a later flush resumes: AGES, the replay, rebound */
        assert(!model.eagain && model.uploaded>uploaded && q3vid_texture_intact(saved,cfg.texture_bytes));
        uploaded=model.uploaded;
        assert(w32_gl_swap(model.dc));   /* waits for the swap event emitted before the pause */
        if(model.event_waits!=waits+1 || model.last_wait!=emitted)
            fprintf(stderr,"part 16 savage pause cycle %u: %u waits, last wait %u, emitted before the pause %u\n",cycle,
                    model.event_waits-waits,model.last_wait,emitted);
        assert(model.event_waits==waits+1 && model.last_wait==emitted);
        q3vid_frame(wall);assert(w32_gl_swap(model.dc));
        assert(model.presents==shown+2 && q3.addr==wall_addr && q3vid_draw_intact(saved));
        assert(model.uploaded==uploaded);   /* after the replay nothing is uploaded again */
    }
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error && !cost.software_spans);
    assert(w32_glGetError()==GL_NO_ERROR && model.gpu.rejected==rejected);
    assert(model.opens==opens+1 && model.closes==closes && q3vid_lost_records==lost && q3vid_rebound_records==rebound);
    w32_glDeleteTextures(1,&wall);
    model.gpu.on_draw=0;
    q3vid_shutdown(rc);assert(model.closes==closes+1 && !model.service->drm);
    free(saved);
    printf("chromefin P16 savage pause: resumed three times on its own client (no reopen, no rebound record), each next swap waits for the event emitted before the pause, kept texture %#x intact, nothing uploaded after the replay PASS\n",
           wall_addr);
}
