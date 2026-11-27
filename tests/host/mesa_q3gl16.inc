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
    /* A x1r5g5b5 16-bit mode: no 5:5:5 Mesa Savage visual; the CPU provider
     * draws and presents it in its own layout instead of crashing or showing
     * RGB565 bytes. */
    assert(q3_gl16_start(16,16,1)==0);
}
