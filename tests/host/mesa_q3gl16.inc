/* SPDX-License-Identifier: MIT
 * q3gl16: Quake III Arena in a 16 bpp full-screen mode (r_colorbits 16), the
 * trial-machine sequence of build 5aa45cc4: ChangeDisplaySettings 16 bpp,
 * GLW_ChoosePFD over DescribePixelFormat, SetPixelFormat, wglCreateContext,
 * wglMakeCurrent, the first frame. Pixel-format selection follows id
 * Software's GPL release, code/win32/win_glimp.c (GLW_CreatePFD,
 * GLW_ChoosePFD, GLW_InitDriver: depth 16 and no stencil below 24-bit colour);
 * https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_glimp.c
 * Included by mesa_wgl_test.c (its model, fakes and helpers). */
static int q3_choose_pfd(HDC dc,const PIXELFORMATDESCRIPTOR *want)
{
    PIXELFORMATDESCRIPTOR pfds[33];
    int count=DescribePixelFormat(dc,1,sizeof(pfds[0]),&pfds[0]);
    assert(count>0 && count<33);
    for(int i=1;i<=count;i++) assert(DescribePixelFormat(dc,i,sizeof(pfds[i]),&pfds[i]));
    int best=0;
    for(int i=1;i<=count;i++) {
        if(pfds[i].dwFlags&PFD_GENERIC_FORMAT) continue;       /* r_allowSoftwareGL 0 */
        if(pfds[i].iPixelType!=PFD_TYPE_RGBA) continue;
        if((pfds[i].dwFlags&want->dwFlags)!=want->dwFlags) continue;
        if(pfds[i].cDepthBits<15) continue;
        if(pfds[i].cStencilBits<4 && want->cStencilBits>0) continue;
        if(!best) { best=i; continue; }
        if(pfds[best].cColorBits!=want->cColorBits) {
            if(pfds[i].cColorBits==want->cColorBits || pfds[i].cColorBits>pfds[best].cColorBits) { best=i; continue; }
        }
        if(pfds[best].cDepthBits!=want->cDepthBits) {
            if(pfds[i].cDepthBits==want->cDepthBits || pfds[i].cDepthBits>pfds[best].cDepthBits) { best=i; continue; }
        }
        if(pfds[best].cStencilBits!=want->cStencilBits) {
            if(pfds[i].cStencilBits==want->cStencilBits ||
               (pfds[i].cStencilBits>want->cStencilBits && pfds[best].cStencilBits<want->cStencilBits)) { best=i; continue; }
        }
    }
    return best;
}
/* One Quake III start at COLORBITS in a DISPLAY_BPP full-screen mode. X555:
 * the desktop leased a x1r5g5b5 mode. Returns 1 when Mesa Savage drew it. */
static int q3_gl16_start(unsigned colorbits,unsigned bpp,unsigned x555)
{
    display_bpp=bpp; lease_x555=x555;
    assert(DeleteDC(model.dc));
    static uint32_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,32,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    /* GLW_InitDriver: depthbits 0 -> 16 below 24-bit colour, stencil only with 24-bit depth. */
    unsigned depthbits=colorbits>16?24:16,stencilbits=depthbits==24?8:0;
    PIXELFORMATDESCRIPTOR want={.nSize=40,.nVersion=1,
        .dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,.iPixelType=PFD_TYPE_RGBA,
        .cColorBits=(uint8_t)colorbits,.cDepthBits=(uint8_t)depthbits,.cStencilBits=(uint8_t)stencilbits};
    int format=q3_choose_pfd(model.dc,&want);assert(format);
    PIXELFORMATDESCRIPTOR got;assert(DescribePixelFormat(model.dc,format,sizeof(got),&got));
    printf("Q3 GLW_ChoosePFD (%u bpp mode, r_colorbits %u): format=%d color=%u depth=%u stencil=%u\n",
        bpp,colorbits,format,got.cColorBits,got.cDepthBits,got.cStencilBits);
    assert(got.cColorBits==bpp && SetPixelFormat(model.dc,format,&got));
    unsigned opens=model.opens,presents=model.presents,frames=cpu_frames,triangles=model.gpu.triangles;
    unsigned providers=provider_records;
    HGLRC rc=wglCreateContext(model.dc);assert(rc);
    /* The trial crash: wglMakeCurrent -> gl_mesa_bind -> gl_mesa_lease, USER
     * wrote its 8-word lease into a 7-word object and the saved context
     * pointer became the lease format (2), then gl_hw_coherent(c=2). */
    assert(wglMakeCurrent(model.dc,rc));
    struct gl_context *c=gl_current();assert(c && c->handle==rc);
    assert(!!c->sw.rgb565==(bpp==16));
    int hardware=c->mesa_private!=0;
    if(hardware) {
        assert(c->path_hardware && model.opens==opens+1);
        assert(model.open_format==bpp && model.open_levels==got.cDepthBits);
    } else {
        assert(model.opens==opens && provider_records==providers+1 && strstr(provider_last,"reason=format "));
    }
    /* First frame: RB_BeginFrame clear, one primitive, GLimp_EndFrame swap. */
    w32_glViewport(0,0,640,480);w32_glClearColor(1,0,0,1);
    w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();
    assert(w32_glGetError()==GL_NO_ERROR && SwapBuffers(model.dc));
    if(hardware) {
        struct cm_cost cost;cm_get_cost(gl_mesa_context(c),&cost);
        assert(!cost.error && !cost.fallback_mask && !cost.software_spans);
        assert(model.presents==presents+1 && model.gpu.triangles==triangles+1 && cpu_frames==frames);
    } else {
        /* The CPU provider presents the lease's own 16-bit layout: red is
         * 0x7c00 in x1r5g5b5, 0xf800 in r5g6b5 (pixel 0 is the clear colour). */
        assert(cpu_frames==frames+1 && model.presents==presents);
        assert(cpu_frame_pixel==(x555?0x7c00u:0xf800u));
    }
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    display_bpp=32; lease_x555=0;
    printf("PASS q3gl16 Quake III r_colorbits %u in a %u bpp%s mode: format %d (%u/%u), %s, first frame presented\n",
        colorbits,bpp,x555?" 5:5:5":"",format,got.cColorBits,got.cDepthBits,hardware?"Mesa Savage hardware":"CPU provider (5:5:5 lease)");
    return hardware;
}
static void q3_gl16(void)
{
    /* The owner's setting: 16-bit colour, the 800x600x16 mode of the log. */
    assert(q3_gl16_start(16,16,0)==1);
    /* r_colorbits 32 (and 0 on the 32-bit desktop): the 32-bit mode and
     * XRGB8888 D24S8 on hardware, as on upd12a. */
    assert(q3_gl16_start(32,32,0)==1);
    /* A x1r5g5b5 16-bit mode: no 5:5:5 Mesa Savage visual. Until round 25 the
     * CPU provider drew it (opengl32 refused the lease); fx-gpuhist round 25
     * (lead decision 5): the lease is admitted and Mesa Savage draws its
     * RGB565 frame, which the kernel converts to the mode's layout after the
     * family's present, as the X server composites differing formats through
     * pixman (drm.c drm_present_convert, every value checked against pixman in
     * drm_present_convert_test.c). The family's OPEN stays the authority on the
     * modes it serves (a real Savage never sets a 5:5:5 mode: s3savage/platform.c). */
    assert(q3_gl16_start(16,16,1)==1);
    /* fx-d3d89 round 4: back to the 32 bpp desktop's DC, made as mesa_wgl_test.c main makes it (32/24/8). The blocks
     * after this one open on 32 bpp screens, and drm.c now refuses a 16-bit drawable on one at OPEN (lead decision 3);
     * until then the 5:5:5 start's 16-bit DC leaked into them. */
    assert(DeleteDC(model.dc));
    static uint32_t desktop[640*480]; struct w32_dib dib=test_dib(desktop,640,480,32,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=32,.cDepthBits=24,.cStencilBits=8};
    int format=ChoosePixelFormat(model.dc,&pfd); assert(format && SetPixelFormat(model.dc,format,&pfd));
}
/* fx-gpuhist round 22 (lead decision 3): a window context on a 16-bit desktop reaches the Savage hardware. The Savage's 16 bpp
 * mode is always R5G6B5 (s3savage/platform.c), its colour buffers are R5G6B5 (savage_xmesa.c) and the kernel's windowed swap
 * copies the plane at the desktop's own depth (savage3d.c scanout_valid), so a 16-bit window context on a 16-bit desktop is
 * a hardware context; opengl32 asked USER for the physical desktop's mode (gl_screen_mode: w32_user_display_caps in production)
 * and the kernel's QUERY named the family. The other depth pairings stay on the CPU provider: a 32-bit context never meets a
 * 16 bpp screen (its XRGB8888 plane cannot be copied onto it), a 16-bit one never meets a 32 bpp screen. */
static HGLRC savage_window_context(unsigned colorbits,unsigned depthbits,unsigned bpp)
{
    display_bpp=bpp; window_mode=1;
    assert(DeleteDC(model.dc));
    static uint32_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,32,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR want={.nSize=40,.nVersion=1,
        .dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,.iPixelType=PFD_TYPE_RGBA,
        .cColorBits=(uint8_t)colorbits,.cDepthBits=(uint8_t)depthbits};
    int format=q3_choose_pfd(model.dc,&want);assert(format);
    PIXELFORMATDESCRIPTOR got;assert(DescribePixelFormat(model.dc,format,sizeof(got),&got));
    assert(got.cColorBits==colorbits && SetPixelFormat(model.dc,format,&got));
    HGLRC rc=wglCreateContext(model.dc);assert(rc);
    return rc;
}
static void savage_window16(void)
{
    unsigned opens=model.opens,requests=window_requests,presents=window_presents,swapping=window_swapping;
    unsigned releases=window_releases,refusals=window_refusals;
    HGLRC rc=savage_window_context(16,16,16);
    assert(wglMakeCurrent(model.dc,rc));
    struct gl_context *c=gl_current();
    assert(c && c->sw.rgb565 && c->mesa_window && c->mesa_private && model.opens==opens+1 && window_requests==requests+1);
    assert(model.open_format==16 && model.open_levels==16);
    w32_glViewport(0,0,640,480);w32_glClearColor(1,0,0,1);
    for(unsigned frame=0;frame<2;frame++) {
        w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();
        assert(w32_glGetError()==GL_NO_ERROR && SwapBuffers(model.dc));
    }
    assert(window_presents==presents+2 && window_swapping==swapping+1 && window_releases==releases && window_refusals==refusals);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
    /* a 32-bit context on a 16 bpp desktop: the software provider, never a region */
    opens=model.opens;requests=window_requests;presents=window_presents;
    rc=savage_window_context(32,24,16);
    assert(wglMakeCurrent(model.dc,rc));
    c=gl_current();
    assert(c && !c->sw.rgb565 && !c->mesa_window && !c->mesa_private && model.opens==opens && window_requests==requests);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    /* a 16-bit context on a 32 bpp desktop: the same */
    rc=savage_window_context(16,16,32);
    assert(wglMakeCurrent(model.dc,rc));
    c=gl_current();
    assert(c && c->sw.rgb565 && !c->mesa_window && !c->mesa_private && model.opens==opens && window_requests==requests);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    window_mode=0;display_bpp=32;
    /* the family table (module.h): the families whose hardware renders a window at the desktop's depth and format, and
     * the ones that do not (no window present in the kernel, or another lane's family) */
    extern int gl_module_window16(uint32_t);
    /* round 25: every family with a kernel window present whose 16-bit windows match the desktop: Savage 1, MGA 2,
     * SiS 300 3 and Unichrome 5 (their 3D owners qualify on R5G6B5 desktops since round 25, as Mesa 7.11.2
     * sisFillInModes / viaFillInModes build 5:6:5 visuals at 16 bpp), i810 4, Rage 128 6, Radeon 7, Mach64 8, 3dfx 9,
     * nouveau 10, the Gallium families 11-14, the classic i915 15, Riva 128 16, ViRGE 20; fx-tridentxp round 8: the
     * Trident 21 (R5G6B5 windows through its owner's present_window); fx-i740win: the i740 19 (its windowed session's
     * R5G6B5 planes on its R5G6B5 desktop, i740_3d_drm.c window_present); fx-sis315win: the SiS 315/330 17
     * (its session's present_window, R5G6B5 planes, the provider's only 16 bpp mode). Not unused family 18 or the
     * Voodoo board (22, renumbered from 15 in round 25). fx-radeonops: the Radeon KMS family 23 (the complete Mesa
     * 7.11.2 R100/R200 GEM/DRI2 adapter; the KMS provider's window present, R5G6B5 planes on R5G6B5 desktops). */
    static const unsigned yes[]={1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,19,20,21,23};
    for(unsigned f=0;f<24;f++) {
        int listed=0; for(unsigned i=0;i<sizeof(yes)/sizeof(yes[0]);i++) listed|=yes[i]==f;
        assert(!gl_module_window16(f)==!listed);
    }
    assert(!gl_module_window16(0x8001u));
    puts("PASS fx-gpuhist round 22: Savage window context on a 16 bpp desktop is hardware, other depth pairings stay software, family table");
}
