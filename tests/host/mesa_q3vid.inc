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
