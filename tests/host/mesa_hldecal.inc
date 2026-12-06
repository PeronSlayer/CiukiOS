/* SPDX-License-Identifier: MIT
 * fx-hldecal: Half-Life 1.0's decal pass on the production WGL front end,
 * Mesa 7.11.2 Savage and the copied DRM verifier. The Z of the wall and of
 * the decal drawn on it are read back from the Savage vertex packets, so the
 * separation the hardware receives is measured, not inferred.
 *
 * hw.dll (retail 1998, SHA-256 7a62c4a6...00fb1da, read in the lane's scratch
 * only; no binary content is tracked), decal pass at 0x100863d0:
 *   glEnable(GL_BLEND); glEnable(GL_ALPHA_TEST);
 *   glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA); glDepthMask(0);
 *   if (gl_polyoffset.value) {
 *     glEnable(GL_POLYGON_OFFSET_FILL);
 *     glPolygonOffset(1, gl_ztrick.value && gldepthmin >= 0.5 ? gl_polyoffset.value : -gl_polyoffset.value);
 *   }
 *   one GL_POLYGON per decal; then glDisable(GL_POLYGON_OFFSET_FILL),
 *   GL_ALPHA_TEST, GL_BLEND and glDepthMask(1).
 * Cvar defaults in that hw.dll: gl_polyoffset "4" (archived), gl_ztrick "1".
 * R_Clear (0x1002f750, GLQuake gl_rmain.c) with gl_ztrick alternates
 * glDepthRange(0,0.49999)+GL_LEQUAL and glDepthRange(1,0.5)+GL_GEQUAL
 * (gldepthmin 0 or 1); without it glDepthRange(0,1)+GL_LEQUAL.
 *
 * GL 1.1 (section 3.5.5): o = m*factor + r*units, r the smallest resolvable
 * window depth difference (one step of the depth buffer). Mesa 7.11.2's
 * t_dd_tritmp.h computes the constant part as units*DEPTH_SCALE*_MRD; the
 * Savage driver's DEPTH_SCALE is its depth_scale (1/0xffff or 1/0xffffff),
 * and _MRD is 1/DepthMaxF (main/framebuffer.c), so each unit moves the decal
 * by 1/DepthMaxF of a step instead of one step. The test asserts the measured
 * separation against that formula (HLDECAL_UNIT_STEPS 0: upstream Mesa;
 * 1: the GL 1.1 r of one step, the proposal in docs/validation/fx-hldecal.md). */
#ifndef HLDECAL_UNIT_STEPS
#define HLDECAL_UNIT_STEPS 0
#endif
static struct {
    unsigned phase,vertices[3],draws[3];
    float x[3][32],y[3][32],z[3][32];
} hld;
static void hld_on_draw(struct mock *m,uint32_t header,const uint32_t *v,unsigned count,unsigned stride)
{
    (void)m;
    unsigned p=hld.phase;
    if(!p) return;
    assert(!m->s3d && !(header&SAVAGE_SKIP_Z) && stride>=3);
    hld.draws[p]++;
    for(unsigned i=0;i<count;i++) {
        unsigned n=hld.vertices[p]++;
        assert(n<32);
        memcpy(&hld.x[p][n],v+i*stride,4);memcpy(&hld.y[p][n],v+i*stride+1,4);memcpy(&hld.z[p][n],v+i*stride+2,4);
    }
}
/* One wall and one decal on its plane. slope: the wall's dz/dx in eye space
 * (0: facing the viewer). The decal's vertices differ from the wall's, as a
 * real decal clipped to its surface. */
static void hld_quad(float x0,float y0,float x1,float y1,float z,float slope)
{
    w32_glBegin(GL_POLYGON);
    w32_glTexCoord2f(0,0);w32_glVertex3f(x0,y0,z+slope*x0);
    w32_glTexCoord2f(1,0);w32_glVertex3f(x1,y0,z+slope*x1);
    w32_glTexCoord2f(1,1);w32_glVertex3f(x1,y1,z+slope*x1);
    w32_glTexCoord2f(0,1);w32_glVertex3f(x0,y1,z+slope*x0);
    w32_glEnd();
}
/* Depth steps the decal stands in front of the wall (positive: nearer), at
 * the decal's vertices, from the plane through the wall's first triangle.
 * The Savage driver writes 1 - z_window/DepthMax (reversed range,
 * savagestate.c savageCalcViewport); nearer is a larger value under GL_LEQUAL
 * and a smaller one under GL_GEQUAL. Also returns the wall's largest depth
 * slope in steps per pixel (GL 1.1's m). */
static double hld_toward(GLenum func,double step,double *m_steps,double *spread)
{
    assert(hld.vertices[1]>=3 && hld.vertices[2]>=3);
    double x0=hld.x[1][0],y0=hld.y[1][0],z0=hld.z[1][0];
    double ax=hld.x[1][1]-x0,ay=hld.y[1][1]-y0,az=hld.z[1][1]-z0;
    double bx=hld.x[1][2]-x0,by=hld.y[1][2]-y0,bz=hld.z[1][2]-z0;
    double nx=ay*bz-az*by,ny=az*bx-ax*bz,nz=ax*by-ay*bx;
    assert(fabs(nz)>1e-6);
    double dzdx=-nx/nz,dzdy=-ny/nz;
    *m_steps=fmax(fabs(dzdx),fabs(dzdy))/step;
    double lo=1e30,hi=-1e30,sum=0;
    for(unsigned i=0;i<hld.vertices[2];i++) {
        double wall=z0+dzdx*(hld.x[2][i]-x0)+dzdy*(hld.y[2][i]-y0);
        double d=(hld.z[2][i]-wall)/step;
        if(func==GL_GEQUAL) d=-d;
        lo=fmin(lo,d);hi=fmax(hi,d);sum+=d;
    }
    *spread=hi-lo;
    return sum/hld.vertices[2];
}
struct hld_frame { const char *name; double near,far; GLenum func; };
/* One wall and its decal in one R_Clear frame; returns the decal's depth
 * steps toward the viewer. gl_polyoffset: the cvar's value; the units
 * hw.dll passes are +/- that by the gl_ztrick half. */
static double hld_measure(const struct hld_frame *f,float slope,float gl_polyoffset,double step,double *m,double *spread)
{
    /* R_Clear + R_SetupGL (fov 90 at 4:3: glFrustum(-4,4,-3,3,4,4096)). */
    w32_glDepthRange(f->near,f->far);w32_glDepthFunc(f->func);
    w32_glDepthMask(GL_TRUE);w32_glClear(GL_DEPTH_BUFFER_BIT);
    w32_glViewport(0,0,640,480);
    w32_glMatrixMode(GL_PROJECTION);w32_glLoadIdentity();w32_glFrustum(-4,4,-3,3,4,4096);
    w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();
    w32_glDisable(GL_CULL_FACE);w32_glEnable(GL_DEPTH_TEST);w32_glDisable(GL_BLEND);w32_glDisable(GL_ALPHA_TEST);
    w32_glFinish();
    memset(&hld,0,sizeof(hld));
    /* The wall: a world face, REPLACE, depth writes on. */
    hld.phase=1;hld_quad(-60,-40,60,40,-160,slope);w32_glFinish();
    /* The decal: hw.dll's decal pass. */
    float units=f->near>=.5 ? gl_polyoffset : -gl_polyoffset; /* gl_ztrick && gldepthmin >= 0.5 */
    w32_glEnable(GL_BLEND);w32_glEnable(GL_ALPHA_TEST);w32_glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);w32_glDepthMask(GL_FALSE);
    w32_glEnable(GL_POLYGON_OFFSET_FILL);w32_glPolygonOffset(1,units);
    hld.phase=2;hld_quad(-10,-6,14,9,-160,slope);w32_glFinish();hld.phase=0;
    w32_glDisable(GL_POLYGON_OFFSET_FILL);w32_glDisable(GL_ALPHA_TEST);w32_glDisable(GL_BLEND);w32_glDepthMask(GL_TRUE);
    assert(w32_glGetError()==GL_NO_ERROR && hld.draws[1] && hld.draws[2]);
    return hld_toward(f->func,step,m,spread);
}
static void hl_decal(unsigned bpp)
{
    display_bpp=bpp;
    assert(DeleteDC(model.dc));
    static uint32_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,32,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    /* hw.dll's request (fx-hlplay-gl): 24 colour, 32 depth, double buffer. */
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=24,.cDepthBits=32};
    int format=ChoosePixelFormat(model.dc,&pfd);assert(format);
    PIXELFORMATDESCRIPTOR got;assert(DescribePixelFormat(model.dc,format,sizeof(got),&got));
    assert(got.cColorBits==bpp && got.cDepthBits==(bpp==16?16:24));
    assert(SetPixelFormat(model.dc,format,&pfd));
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    GLint depth_bits=0;w32_glGetIntegerv(GL_DEPTH_BITS,&depth_bits);
    assert(depth_bits==got.cDepthBits);
    const double step=1.0/(double)((1u<<depth_bits)-1u); /* one step of the depth buffer, GL 1.1's r */
    /* GL_Init state (gl_vidnt.c), a decal texture with alpha above 0.666. */
    w32_glEnable(GL_TEXTURE_2D);w32_glAlphaFunc(GL_GREATER,.666f);w32_glShadeModel(GL_FLAT);
    w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_REPLACE);
    GLuint decal;w32_glGenTextures(1,&decal);w32_glBindTexture(GL_TEXTURE_2D,decal);
    static uint32_t image[16*16];for(unsigned i=0;i<16*16;i++) image[i]=0xff2040c0u;
    w32_glTexImage2D(GL_TEXTURE_2D,0,4,16,16,0,GL_RGBA,GL_UNSIGNED_BYTE,image);
    w32_glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);w32_glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    assert(w32_glGetError()==GL_NO_ERROR);
    static const struct hld_frame frames[3]={
        {"gl_ztrick odd frame, range 0..0.49999 LEQUAL",0,.49999,GL_LEQUAL},
        {"gl_ztrick even frame, range 1..0.5 GEQUAL",1,.5,GL_GEQUAL},
        {"gl_ztrick 0, range 0..1 LEQUAL",0,1,GL_LEQUAL}};
    static const float slopes[2]={0,.5f};
    model.gpu.on_draw=hld_on_draw;
    unsigned below=0;
    /* Float vertex Z: one ulp near the hardware value is about 1/16 step at
     * 16 bits and up to one step at 24 bits. */
    const double tolerance=depth_bits==16 ? .05 : 1.0;
    for(unsigned f=0;f<3;f++) for(unsigned s=0;s<2;s++) {
        double m=0,spread=0,toward=hld_measure(&frames[f],slopes[s],4,step,&m,&spread);
        /* GL 1.1 with r = one step: toward = |units|*1 -/+ factor*m (factor
         * 1 pushes the decal back under LEQUAL, forward under the reversed
         * GEQUAL range). Mesa 7.11.2: the units term times 1/DepthMaxF. */
        double factor_term=frames[f].func==GL_GEQUAL ? m : -m;
        double unit_steps=HLDECAL_UNIT_STEPS ? 1.0 : step;
        double expected=4.0*unit_steps+factor_term,spec=4.0+factor_term;
        printf("HL decal (%u bpp, Z%d, %s, wall slope %.1f): decal %+.3f depth steps toward the viewer "
               "(m=%.3f steps/pixel, vertex spread %.3f; GL 1.1 r=1 step: %+.3f; Mesa 7.11.2 Savage: %+.3f)\n",
            bpp,depth_bits,frames[f].name,slopes[s],toward,m,spread,spec,4.0*step+factor_term);
        assert(fabs(toward-expected)<=tolerance+spread);
        if(!s && toward<1.0) below++;
    }
    if(!HLDECAL_UNIT_STEPS) {
        /* The console check for the trial machine: gl_polyoffset 4*DepthMax
         * (262140 at Z16, 67108860 at Z24) gives upstream Mesa's units term
         * the GL 1.1 size of 4 steps on a facing wall. */
        float big=(float)(4.0/step);
        for(unsigned f=0;f<3;f++) {
            double m=0,spread=0,toward=hld_measure(&frames[f],0,big,step,&m,&spread);
            printf("HL decal (%u bpp, Z%d, %s, facing wall, gl_polyoffset %.0f): decal %+.3f depth steps toward the viewer\n",
                bpp,depth_bits,frames[f].name,(double)big,toward);
            assert(fabs(toward-4.0)<=tolerance+spread);
        }
    }
    model.gpu.on_draw=0;
    w32_glDeleteTextures(1,&decal);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    display_bpp=32;
    if(HLDECAL_UNIT_STEPS) assert(!below);
    else assert(below==3);
    printf("PASS fx-hldecal %u bpp Z%d: HL 1.0 decal glPolygonOffset(1,+/-4) on a facing wall: %s\n",bpp,depth_bits,
        HLDECAL_UNIT_STEPS ? "4 depth steps in front in every gl_ztrick frame (GL 1.1 r = one step)"
                           : "below one depth step in every frame (Mesa 7.11.2 Savage units term x 1/DepthMax): the decal fights its wall");
}
