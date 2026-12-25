/* SPDX-License-Identifier: MIT
 * fx-hlplay-gl: Half-Life 1.0's OpenGL renderer (hw.dll, 1998 retail) on the
 * production WGL front end, the complete Mesa Savage driver and the copied
 * DRM verifier. The pixel format request is hw.dll's own (read from the
 * binary: PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER, 24 colour
 * bits, 32 depth bits, no stencil; the GLQuake bSetupPixelFormat request).
 * fx-hlfps3: a context with two texture units lists GL_SGIS_multitexture
 * (sdk/mesa/loader.c), so hw.dll sets gl_texsort 0 and draws a world face
 * once with both textures (R_DrawSequentialPoly, hw.dll 0x10082d27: GL_MODULATE
 * on both units, glMTexCoord2fSGIS for 0x835E and 0x835F, glVertex3fv in
 * GL_POLYGON); frames 4 and 5 keep the two-pass path a single-unit context
 * (or -nomtex) takes. The calls follow the GoldSrc/GLQuake GL
 * renderer: GL_Init state, gl_ztrick depth ranges without depth clears,
 * R_SetupGL, two-pass lightmaps (GL_ZERO/GL_SRC_COLOR) with glTexSubImage2D
 * dynamic-light updates, GL_POLYGON world faces, studio model strips and
 * fans in smooth shading, decals with polygon offset, alpha-tested and
 * additive sprites, the view model's reduced depth range, an untextured
 * polyblend, then GL_Set2D with GL_QUADS pictures and the console.
 * Gate: every state in hardware (no fallback), zero software spans, no GL
 * error, no rejected submission, one present per frame. Packets, not
 * rasterized pixels: the T23 records confirm the rest. */
#include "mesa_wgl_namespace.inc" /* fx-hlcd2, generated with mesa_extensions.c */
/* fx-hlcd2: GL_Bind's texture binder, as GL_Init (below) chose it. */
static void (W32API *hl_bind)(GLenum,GLuint);
/* fx-hlfps3: qglMTexCoord2fSGIS and qglSelectTextureSGIS (gl_mtexable), as
 * GL_Init's CheckMultiTextureExtensions (hw.dll 0x10094aa0) stored them. */
static void (W32API *hl_mtexcoord)(unsigned,GLfloat,GLfloat);
static void (W32API *hl_select)(unsigned);
static int hl_listed(const char *list,const char *name)
{
    size_t n=strlen(name);
    for(const char *at=list;(at=strstr(at,name));at+=n)
        if((at==list || at[-1]==' ') && (!at[n] || at[n]==' ')) return 1;
    return 0;
}
/* fx-hlcd2 (upd12q boot 70, hl.exe pid 48): with the CD the launcher's check
 * passed, hw.dll loaded and wglMakeCurrent succeeded; then hw.dll GL_Init
 * (0x10094d40, export of the 1998 retail hw.dll) ran its extension checks
 * (0x10094920 and 0x10094aa0, GLQuake gl_vidnt.c CheckTextureExtensions):
 *  - GL_EXT_paletted_texture and GL_EXT_shared_texture_palette: it stores
 *    wglGetProcAddress("glColorTableEXT") without a check;
 *  - "GL_EXT_texture_object " (with the space, strstr) and no -gl11:
 *    wglGetProcAddress("glBindTextureEXT"); NULL is
 *    Sys_Error("GetProcAddress for BindTextureEXT failed"), which in launcher
 *    mode unwinds to hl.exe's _SetGameMode exception frame (0x41a15c): the
 *    engine window is not returned, Eng_Load frees hw.dll and the launcher
 *    shows string 428 ("the selected OpenGL mode is not supported by the
 *    video card") in its Ok-only dialog, after 0 frames;
 *  - "GL_SGIS_multitexture ": glMTexCoord2fSGIS and glSelectTextureSGIS.
 * Mesa 7.11.2 lists GL_EXT_texture_object and GL_EXT_vertex_array for every
 * driver (main/extensions.c default_extensions); hw.dll's other names are
 * GL_EXT_vertex_array's (0x10094a00). The binder is then GL_Bind's for every
 * texture. */
static void hl_gl_init_extensions(void)
{
    const char *extensions=(const char *)w32_glGetString(GL_EXTENSIONS);assert(extensions);
    if(strstr(extensions,"GL_EXT_paletted_texture") && strstr(extensions,"GL_EXT_shared_texture_palette"))
        assert(wglGetProcAddress("glColorTableEXT"));
    assert(strstr(extensions,"GL_EXT_texture_object ")); /* the Sys_Error branch is the one taken */
    hl_bind=(void (W32API *)(GLenum,GLuint))wglGetProcAddress("glBindTextureEXT");
    if(!hl_bind) puts("HL Sys_Error: GetProcAddress for BindTextureEXT failed (T23 upd12q: string 428, 0 frames)");
    assert(hl_bind);
    /* An upstream alias is the exported core function: the same CiukiOS
     * dispatch (capability refusal, GL error record, provider changes). */
    assert((void *)hl_bind==(void *)w32_glBindTexture);
    /* fx-hlfps3: "GL_SGIS_multitexture " (strstr, with the space) on a context
     * with two units, appended after Mesa's own names (each keeps its offset). */
    /* The enum exists only with GL_ARB_multitexture (Mesa 7.11 get.c: a
     * Banshee context without it answers GL_INVALID_ENUM). */
    GLint units=1;
    if(hl_listed(extensions,"GL_ARB_multitexture")) w32_glGetIntegerv(GL_MAX_TEXTURE_UNITS_ARB,&units);
    hl_mtexcoord=0;hl_select=0;
    if(units>=2) {
        const char *sgis=strstr(extensions,"GL_SGIS_multitexture ");
        assert(sgis && !strstr(sgis+1,"GL_SGIS_multitexture") && !strcmp(sgis,"GL_SGIS_multitexture ") &&
               hl_listed(extensions,"GL_ARB_multitexture"));
        hl_mtexcoord=(void (W32API *)(unsigned,GLfloat,GLfloat))wglGetProcAddress("glMTexCoord2fSGIS");
        hl_select=(void (W32API *)(unsigned))wglGetProcAddress("glSelectTextureSGIS");
        assert(hl_mtexcoord && hl_select);
        /* The tokens and errors measured on the Windows 9x ICD (sis315_render.c):
         * 0x835E + i selects the server unit as glActiveTextureARB; a later SGIS
         * token is GL_INVALID_OPERATION, an ARB token GL_INVALID_ENUM. */
        GLint active=0;
        hl_select(0x835F);w32_glGetIntegerv(GL_ACTIVE_TEXTURE_ARB,&active);
        assert(active==GL_TEXTURE1_ARB && w32_glGetError()==GL_NO_ERROR);
        hl_select(GL_TEXTURE0_ARB);assert(w32_glGetError()==GL_INVALID_ENUM);
        hl_select(0x835Eu+(GLenum)units);assert(w32_glGetError()==GL_INVALID_OPERATION);
        w32_glGetIntegerv(GL_ACTIVE_TEXTURE_ARB,&active);assert(active==GL_TEXTURE1_ARB);
        hl_mtexcoord(GL_TEXTURE1_ARB,0,0);assert(w32_glGetError()==GL_INVALID_ENUM);
        hl_mtexcoord(0x835F,.25f,.75f);
        GLfloat coord[4]={0};w32_glGetFloatv(GL_CURRENT_TEXTURE_COORDS,coord);   /* unit 1's */
        assert(coord[0]==.25f && coord[1]==.75f && w32_glGetError()==GL_NO_ERROR);
        hl_select(0x835E);w32_glGetIntegerv(GL_ACTIVE_TEXTURE_ARB,&active);
        assert(active==GL_TEXTURE0_ARB && w32_glGetError()==GL_NO_ERROR);
        /* glTexCoord stays on unit 0 (glSelectTextureCoordSetSGIS changes nothing). */
        void (W32API *coord_set)(unsigned)=(void (W32API *)(unsigned))wglGetProcAddress("glSelectTextureCoordSetSGIS");
        assert(coord_set);coord_set(0x835F);w32_glTexCoord2f(.5f,.5f);w32_glGetFloatv(GL_CURRENT_TEXTURE_COORDS,coord);
        assert(coord[0]==.5f && coord[1]==.5f && w32_glGetError()==GL_NO_ERROR);
        /* Inside glBegin/glEnd: a select is an error, a coordinate is not. */
        w32_glBegin(GL_POINTS);hl_select(0x835E);hl_mtexcoord(0x835E,0,0);w32_glEnd();
        assert(w32_glGetError()==GL_INVALID_OPERATION && w32_glGetError()==GL_NO_ERROR);
    } else
        assert(!strstr(extensions,"GL_SGIS_multitexture") &&
               !wglGetProcAddress("glMTexCoord2fSGIS") && !wglGetProcAddress("glSelectTextureSGIS"));
    /* GL_EXT_vertex_array: aliases are the exports, the pointer calls with a
     * count are Mesa's own entry points through the stdcall thunks. */
    assert(hl_listed(extensions,"GL_EXT_vertex_array"));
    assert(wglGetProcAddress("glArrayElementEXT")==(void *)w32_glArrayElement);
    /* The thunks' exact C type (Mesa's GLenum is unsigned): UBSan -fsanitize=function. */
    void (W32API *vertex)(GLint,unsigned,GLsizei,GLsizei,const void *)=wglGetProcAddress("glVertexPointerEXT");
    void (W32API *color)(GLint,unsigned,GLsizei,GLsizei,const void *)=wglGetProcAddress("glColorPointerEXT");
    void (W32API *coord)(GLint,unsigned,GLsizei,GLsizei,const void *)=wglGetProcAddress("glTexCoordPointerEXT");
    assert(vertex && color && coord);
    static const float xyz[9]={0},st[6]={0};static const unsigned char rgba[12]={0};
    vertex(3,GL_FLOAT,0,3,xyz);color(4,GL_UNSIGNED_BYTE,0,3,rgba);coord(2,GL_FLOAT,0,3,st);
    void *got[3]={0};
    w32_glGetPointerv(GL_VERTEX_ARRAY_POINTER,&got[0]);w32_glGetPointerv(GL_COLOR_ARRAY_POINTER,&got[1]);
    w32_glGetPointerv(GL_TEXTURE_COORD_ARRAY_POINTER,&got[2]);
    GLint size=0,stride=-1;w32_glGetIntegerv(GL_VERTEX_ARRAY_SIZE,&size);w32_glGetIntegerv(GL_VERTEX_ARRAY_STRIDE,&stride);
    assert(got[0]==xyz && got[1]==rgba && got[2]==st && size==3 && !stride && w32_glGetError()==GL_NO_ERROR);
    w32_glVertexPointer(3,GL_FLOAT,0,0);w32_glColorPointer(4,GL_UNSIGNED_BYTE,0,0);w32_glTexCoordPointer(2,GL_FLOAT,0,0);
    /* The binder binds: GL_TEXTURE_BINDING_2D follows it. */
    GLuint probe=0;w32_glGenTextures(1,&probe);hl_bind(GL_TEXTURE_2D,probe);
    GLint bound=0;w32_glGetIntegerv(GL_TEXTURE_BINDING_2D,&bound);
    assert(probe && (GLuint)bound==probe && w32_glGetError()==GL_NO_ERROR);
    hl_bind(GL_TEXTURE_2D,0);w32_glDeleteTextures(1,&probe);
    printf("PASS fx-hlcd2 hw.dll GL_Init extensions: GL_EXT_texture_object listed, glBindTextureEXT=w32_glBindTexture, "
           "GL_EXT_vertex_array pointers through Mesa, SGIS multitexture %s\n",hl_mtexcoord?"listed and resolved (2 units)":"absent (1 unit)");
}
/* fx-hlcd2: every Mesa static entry point of what the context advertises
 * (GL_VERSION's core versions above 1.1 and each GL_EXTENSIONS name) is
 * returned by wglGetProcAddress, as Mesa's own WGL returns
 * _glapi_get_proc_address's static names. */
static void hl_wgl_namespace(void)
{
    const char *extensions=(const char *)w32_glGetString(GL_EXTENSIONS),*version=(const char *)w32_glGetString(GL_VERSION);
    int major=0,minor=0;assert(extensions && version && sscanf(version,"%d.%d",&major,&minor)==2);
    /* Mesa has this symbol globally, but Savage does not advertise it. */
    assert(!hl_listed(extensions,"GL_ATI_envmap_bumpmap"));
    assert(!wglGetProcAddress("glTexBumpParameterfvATI"));
    unsigned checked=0,failures=0,versions=0,named=0;const char *last="";
    for(unsigned i=0;i<sizeof(mesa_wgl_namespace)/sizeof(mesa_wgl_namespace[0]);i++) {
        const char *category=mesa_wgl_namespace[i].category;int listed;
        if(category[0]>='0' && category[0]<='9') {
            int cmajor=0,cminor=0;assert(sscanf(category,"%d.%d",&cmajor,&cminor)==2);
            listed=cmajor<major || (cmajor==major && cminor<=minor);
        } else listed=hl_listed(extensions,category);
        if(!listed) continue;
        if(strcmp(category,last)) { if(category[0]>='0' && category[0]<='9') versions++; else named++; last=category; }
        checked++;
        if(!wglGetProcAddress(mesa_wgl_namespace[i].name)) {
            printf("FAIL fx-hlcd2 wglGetProcAddress(%s) = NULL, advertised by %s\n",mesa_wgl_namespace[i].name,category);
            failures++;
        }
    }
    assert(!failures && checked);
    printf("PASS fx-hlcd2 wglGetProcAddress namespace (GL_VERSION %s): %u entry points of %u core versions and %u extensions\n",
        version,checked,versions,named);
}
static GLuint hl_texture(unsigned w,unsigned h,int internal,int mip,uint32_t pixel,int filter)
{
    GLuint id;w32_glGenTextures(1,&id);hl_bind(GL_TEXTURE_2D,id);
    uint32_t *data=malloc(w*h*4);assert(data);
    for(unsigned level=0;;level++) {
        for(unsigned i=0;i<w*h;i++) data[i]=pixel^(i&1?0x00101010u:0);
        w32_glTexImage2D(GL_TEXTURE_2D,level,internal,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,data);
        if(!mip || (w==1 && h==1)) break;
        w=w>1?w/2:1;h=h>1?h/2:1;
    }
    free(data);
    w32_glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,mip?GL_LINEAR_MIPMAP_NEAREST:filter);
    w32_glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
    assert(w32_glGetError()==GL_NO_ERROR);
    return id;
}
static unsigned hl_polygon(float x,float y,float z,float size,unsigned sides)
{
    w32_glBegin(GL_POLYGON);
    for(unsigned i=0;i<sides;i++) {
        float a=(float)i/(float)sides*6.2831853f,c=cosf(a),s=sinf(a); /* convex, counter-clockwise */
        w32_glTexCoord2f(.5f+c*.5f,.5f+s*.5f);w32_glVertex3f(x+c*size,y+s*size,z);
    }
    w32_glEnd();
    return sides-2;
}
/* fx-hlfps3: R_DrawSequentialPoly with gl_mtexable (hw.dll 0x10082d27):
 * GL_SelectTexture(TEXTURE0_SGIS), GL_Bind(texture), GL_MODULATE;
 * GL_EnableMultitexture (select 0x835F, glEnable(GL_TEXTURE_2D)), GL_Bind
 * (lightmap page), glTexSubImage2D when the page was modified, GL_MODULATE;
 * glBegin(GL_POLYGON) with qglMTexCoord2fSGIS(0x835E, s, t),
 * qglMTexCoord2fSGIS(0x835F, ls, lt) and glVertex3fv per vertex. */
static unsigned hl_polygon_mtex(float x,float y,float z,float size,unsigned sides)
{
    w32_glBegin(GL_POLYGON);
    for(unsigned i=0;i<sides;i++) {
        float a=(float)i/(float)sides*6.2831853f,c=cosf(a),s=sinf(a);
        GLfloat v[3]={x+c*size,y+s*size,z};
        hl_mtexcoord(0x835E,.5f+c*.5f,.5f+s*.5f);hl_mtexcoord(0x835F,.25f+c*.125f,.25f+s*.125f);w32_glVertex3fv(v);
    }
    w32_glEnd();
    return sides-2;
}
static unsigned hl_studio(float z)
{
    /* R_StudioDrawPoints: GL_TRIANGLE_STRIP and GL_TRIANGLE_FAN, a lit colour per vertex. */
    w32_glBegin(GL_TRIANGLE_STRIP);
    for(unsigned i=0;i<8;i++) {
        w32_glTexCoord2f(i*.125f,i&1);w32_glColor4f(.4f+i*.05f,.5f,.6f,1);
        w32_glVertex3f(-8+i*2.f,i&1?6.f:-6.f,z);
    }
    w32_glEnd();
    w32_glBegin(GL_TRIANGLE_FAN);
    w32_glTexCoord2f(.5f,.5f);w32_glColor4ub(200,190,180,255);w32_glVertex3f(0,0,z-1);
    for(unsigned i=0;i<6;i++) {
        static const float fx[6]={4,2,-2,-4,-2,2},fy[6]={0,3.4f,3.4f,0,-3.4f,-3.4f};
        w32_glTexCoord2f(.5f+fx[i]/8,.5f+fy[i]/8);w32_glColor4ub(120,110,100,255);w32_glVertex3f(fx[i],fy[i],z-1);
    }
    w32_glEnd();
    return 6+4;
}
static unsigned hl_quad(float x,float y,float w,float h)
{
    w32_glBegin(GL_QUADS);
    w32_glTexCoord2f(0,0);w32_glVertex2f(x,y);
    w32_glTexCoord2f(1,0);w32_glVertex2f(x+w,y);
    w32_glTexCoord2f(1,1);w32_glVertex2f(x+w,y+h);
    w32_glTexCoord2f(0,1);w32_glVertex2f(x,y+h);
    w32_glEnd();
    return 2;
}
/* BPP: the colour depth of the full-screen mode hl.exe set before hw.dll's
 * GL_SetMode (its EngineModeBPP, 16 by default). Windows 98 drivers offer
 * that depth's formats (gdi32 ChoosePixelFormat, fx-hlplay-gl round 2). */
static void hl_gl(unsigned bpp)
{
    display_bpp=bpp;
    /* A new window DC (hw.dll's GL_SetMode on the game window). */
    assert(DeleteDC(model.dc));
    static uint32_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,32,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=24,.cDepthBits=32};
    int format=ChoosePixelFormat(model.dc,&pfd);assert(format);
    PIXELFORMATDESCRIPTOR got;assert(DescribePixelFormat(model.dc,format,sizeof(got),&got));
    printf("HL pixel format (%u bpp mode): request color=24 depth=32 -> format=%d color=%u depth=%u stencil=%u double=%u generic=%u\n",
        bpp,format,got.cColorBits,got.cDepthBits,got.cStencilBits,!!(got.dwFlags&PFD_DOUBLEBUFFER),!!(got.dwFlags&PFD_GENERIC_FORMAT));
    assert(got.cColorBits==bpp && got.cDepthBits>=16 && !got.cStencilBits && (got.dwFlags&PFD_DOUBLEBUFFER) &&
           !(got.dwFlags&PFD_GENERIC_FORMAT));
    if(bpp==32) assert(got.cDepthBits==24);
    if(bpp==16) assert(format==2 && got.cDepthBits==16); /* q3gl16: RGB565 Z16, the Savage DRM's 16 bpp visual */
    assert(SetPixelFormat(model.dc,format,&pfd));
    unsigned opens=model.opens,presents=model.presents,rejected=model.gpu.rejected,triangles=model.gpu.triangles;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    assert(gl_current()->mesa_private && gl_current()->path_hardware); /* Mesa Savage, not the software provider */
    assert(!!gl_current()->sw.rgb565==(bpp==16)); /* the lease and the DRM drawable at the mode's depth */
    assert(model.opens==opens+1);
    const char *extensions=(const char *)w32_glGetString(GL_EXTENSIONS);assert(extensions);
    printf("HL GL: vendor=%s renderer=%s sgis_multitexture=%u\n",w32_glGetString(GL_VENDOR),w32_glGetString(GL_RENDERER),
        strstr(extensions,"GL_SGIS_multitexture")!=0);
    /* GL_Init: the extension checks first (fx-hlcd2), then the state. */
    hl_gl_init_extensions();
    hl_wgl_namespace();
    w32_glClearColor(1,0,0,0);w32_glCullFace(GL_FRONT);w32_glEnable(GL_TEXTURE_2D);
    w32_glEnable(GL_ALPHA_TEST);w32_glAlphaFunc(GL_GREATER,.666f);
    w32_glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);w32_glShadeModel(GL_FLAT);
    w32_glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);w32_glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    w32_glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);w32_glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
    w32_glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_REPLACE);
    w32_glHint(GL_PERSPECTIVE_CORRECTION_HINT,GL_NICEST);
    /* GL_Upload32: scaled to powers of two, engine mipmaps, solid 3 and alpha 4 components. */
    GLuint wall=hl_texture(128,128,3,1,0xff4080a0u,GL_LINEAR),grate=hl_texture(64,64,4,1,0x00ffffffu,GL_LINEAR);
    GLuint sky=hl_texture(256,256,3,0,0xff806040u,GL_LINEAR),water=hl_texture(64,64,3,1,0xff603020u,GL_LINEAR);
    GLuint skin=hl_texture(256,128,3,0,0xffa0a0a0u,GL_LINEAR),decal=hl_texture(32,32,4,0,0x80808080u,GL_LINEAR);
    GLuint sprite=hl_texture(64,64,4,0,0xc0ffc040u,GL_LINEAR),hud=hl_texture(128,128,4,0,0xffffa000u,GL_NEAREST);
    GLuint conback=hl_texture(256,256,3,0,0xff202020u,GL_LINEAR),chars=hl_texture(128,128,4,0,0xff00ff00u,GL_NEAREST);
    /* Lightmap pages: 128x128 RGBA blocks (coloured light). */
    GLuint lightmap=hl_texture(128,128,4,0,0xff606060u,GL_LINEAR);
    static uint32_t block[16*16];for(unsigned i=0;i<16*16;i++) block[i]=0xffc0a080u;
    struct cm_cost before;cm_get_cost(gl_mesa_context(gl_current()),&before);
    unsigned failures=0;
    /* fx-hlfps3: the world section's submitted Savage words (world faces,
     * grate, sky and the lightmap pass, between two glFlush), per frame. */
    uint64_t section_command[6]={0},section_vertex[6]={0};
    for(unsigned frame=0;frame<6;frame++) {
        int ztrick=frame<4;
        /* R_Clear: gl_ztrick alternates halves of the depth range instead of clearing depth. */
        if(ztrick) {
            if(frame&1) { w32_glDepthRange(0,.49999);w32_glDepthFunc(GL_LEQUAL); }
            else { w32_glDepthRange(1,.5);w32_glDepthFunc(GL_GEQUAL); }
            if(!frame) w32_glClear(GL_DEPTH_BUFFER_BIT);
        } else {
            w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);w32_glDepthRange(0,1);w32_glDepthFunc(GL_LEQUAL);
        }
        failures+=q3_fallback_check(ztrick?"HL R_Clear gl_ztrick depth range":"HL R_Clear colour+depth");
        /* R_SetupGL */
        w32_glViewport(0,0,640,480);
        w32_glMatrixMode(GL_PROJECTION);w32_glLoadIdentity();w32_glFrustum(-4,4,-3,3,4,4096);
        w32_glCullFace(GL_FRONT);
        w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();
        w32_glRotatef(-90,1,0,0);w32_glRotatef(90,0,0,1);w32_glRotatef(-(float)frame,1,0,0);w32_glRotatef(0,0,1,0);
        w32_glTranslatef(0,0,0);w32_glRotatef(-90,0,0,1);w32_glRotatef(90,1,0,0); /* back to a view down -z */
        GLfloat world[16];w32_glGetFloatv(GL_MODELVIEW_MATRIX,world);
        w32_glEnable(GL_CULL_FACE);w32_glDisable(GL_BLEND);w32_glDisable(GL_ALPHA_TEST);w32_glEnable(GL_DEPTH_TEST);
        failures+=q3_fallback_check("HL R_SetupGL");
        /* R_DrawWorld: textured faces (REPLACE), then sky. fx-hlfps3: with
         * gl_mtexable, frames 0-3 draw each face once with its lightmap. */
        int mtex=hl_mtexcoord && frame<4;
        struct cm_cost section;w32_glFlush();cm_get_cost(gl_mesa_context(gl_current()),&section);
        if(mtex) {
            hl_select(0x835E);hl_bind(GL_TEXTURE_2D,wall);w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
            hl_select(0x835F);w32_glEnable(GL_TEXTURE_2D);hl_bind(GL_TEXTURE_2D,lightmap);
            w32_glTexSubImage2D(GL_TEXTURE_2D,0,(frame*16)%112,16,16,16,GL_RGBA,GL_UNSIGNED_BYTE,block);
            w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
            for(unsigned i=0;i<6;i++) hl_polygon_mtex(-30+i*12.f,-5,-40-i*2.f,10,5+i%3);
            /* GL_DisableMultitexture (0x10082940) */
            w32_glDisable(GL_TEXTURE_2D);hl_select(0x835E);
            w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_REPLACE);
            failures+=q3_fallback_check("HL world GL_POLYGON faces, one pass with the lightmap (SGIS, MODULATE x2)");
        } else {
            w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_REPLACE);
            hl_bind(GL_TEXTURE_2D,wall);
            for(unsigned i=0;i<6;i++) hl_polygon(-30+i*12.f,-5,-40-i*2.f,10,5+i%3);
            failures+=q3_fallback_check("HL world GL_POLYGON faces (REPLACE)");
        }
        w32_glEnable(GL_ALPHA_TEST);hl_bind(GL_TEXTURE_2D,grate);hl_polygon(0,5,-35,6,4);w32_glDisable(GL_ALPHA_TEST);
        failures+=q3_fallback_check("HL alpha-tested {texture GT 0.666");
        hl_bind(GL_TEXTURE_2D,sky);hl_polygon(0,30,-200,80,4);
        failures+=q3_fallback_check("HL sky polygon");
        /* R_BlendLightmaps: dynamic lights first update the page in place.
         * With gl_texsort 0 no surface is left for this pass. */
        if(!mtex) {
        hl_bind(GL_TEXTURE_2D,lightmap);
        w32_glTexSubImage2D(GL_TEXTURE_2D,0,(frame*16)%112,16,16,16,GL_RGBA,GL_UNSIGNED_BYTE,block);
        w32_glDepthMask(GL_FALSE);w32_glEnable(GL_BLEND);w32_glBlendFunc(GL_ZERO,GL_SRC_COLOR);
        if(frame&1) w32_glBlendFunc(GL_ZERO,GL_ONE_MINUS_SRC_COLOR); /* gl_lightmap_format luminance variant */
        for(unsigned i=0;i<6;i++) hl_polygon(-30+i*12.f,-5,-40-i*2.f,10,5+i%3);
        w32_glDisable(GL_BLEND);w32_glDepthMask(GL_TRUE);w32_glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
        failures+=q3_fallback_check("HL two-pass lightmaps with glTexSubImage2D update");
        }
        { struct cm_cost after;w32_glFlush();cm_get_cost(gl_mesa_context(gl_current()),&after);
          section_command[frame]=after.command_bytes-section.command_bytes;section_vertex[frame]=after.vertex_bytes-section.vertex_bytes; }
        /* Decals: hw.dll's decal pass (fx-hldecal, 0x100863d0): alpha blend
         * and alpha test, no depth writes, glPolygonOffset(1,+/-gl_polyoffset)
         * with the sign of the gl_ztrick half (gldepthmin >= 0.5: +), default 4. */
        w32_glEnable(GL_BLEND);w32_glEnable(GL_ALPHA_TEST);w32_glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);w32_glDepthMask(GL_FALSE);
        w32_glEnable(GL_POLYGON_OFFSET_FILL);w32_glPolygonOffset(1,ztrick && !(frame&1) ? 4.0f : -4.0f);
        w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);w32_glColor4f(1,1,1,1);
        hl_bind(GL_TEXTURE_2D,decal);hl_polygon(-6,-5,-40,3,4);
        w32_glDisable(GL_POLYGON_OFFSET_FILL);w32_glDisable(GL_ALPHA_TEST);w32_glDisable(GL_BLEND);w32_glDepthMask(GL_TRUE);
        failures+=q3_fallback_check("HL decal SRC_ALPHA blend with polygon offset");
        /* Studio models: smooth shading, MODULATE, lit vertex colours. */
        w32_glShadeModel(GL_SMOOTH);w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
        w32_glPushMatrix();w32_glTranslatef(5,-3,-30);w32_glRotatef(30,0,0,1);
        hl_bind(GL_TEXTURE_2D,skin);hl_studio(0);
        w32_glPopMatrix();
        /* kRenderTransAdd model and an additive glow. */
        w32_glEnable(GL_BLEND);w32_glBlendFunc(GL_SRC_ALPHA,GL_ONE);w32_glDepthMask(GL_FALSE);
        w32_glColor4f(1,1,1,.5f);hl_bind(GL_TEXTURE_2D,sprite);hl_polygon(-10,8,-25,3,4);
        w32_glDisable(GL_BLEND);w32_glDepthMask(GL_TRUE);w32_glShadeModel(GL_FLAT);w32_glColor4f(1,1,1,1);
        failures+=q3_fallback_check("HL studio strips/fans and additive sprite");
        /* Water: translucent, MODULATE with r_wateralpha. */
        w32_glEnable(GL_BLEND);w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);w32_glColor4f(1,1,1,.3f);
        hl_bind(GL_TEXTURE_2D,water);hl_polygon(10,-12,-50,15,6);
        w32_glColor4f(1,1,1,1);w32_glDisable(GL_BLEND);w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_REPLACE);
        failures+=q3_fallback_check("HL translucent water");
        /* Particles: untextured coloured triangles, alpha blended. */
        w32_glDisable(GL_TEXTURE_2D);w32_glEnable(GL_BLEND);w32_glDepthMask(GL_FALSE);
        w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
        w32_glBegin(GL_TRIANGLES);
        for(unsigned i=0;i<4;i++) { w32_glColor4ub(255,128,0,200);w32_glVertex3f(i*2.f,0,-20);w32_glVertex3f(i*2.f+1,0,-20);w32_glVertex3f(i*2.f,1,-20); }
        w32_glEnd();
        w32_glDepthMask(GL_TRUE);w32_glDisable(GL_BLEND);w32_glEnable(GL_TEXTURE_2D);
        failures+=q3_fallback_check("HL particles");
        /* R_DrawViewModel: 30% of the current depth range. */
        if(ztrick) { if(frame&1) w32_glDepthRange(0,.3*.49999); else w32_glDepthRange(1,1-.3*.5); }
        else w32_glDepthRange(0,.3);
        w32_glShadeModel(GL_SMOOTH);w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
        hl_bind(GL_TEXTURE_2D,skin);w32_glPushMatrix();w32_glTranslatef(0,-4,-8);hl_studio(0);w32_glPopMatrix();
        w32_glShadeModel(GL_FLAT);
        if(ztrick) { if(frame&1) w32_glDepthRange(0,.49999); else w32_glDepthRange(1,.5); } else w32_glDepthRange(0,1);
        failures+=q3_fallback_check("HL view model depth range");
        /* R_PolyBlend: untextured full-screen tint. */
        w32_glDisable(GL_ALPHA_TEST);w32_glEnable(GL_BLEND);w32_glDisable(GL_DEPTH_TEST);w32_glDisable(GL_TEXTURE_2D);
        w32_glLoadIdentity();w32_glRotatef(-90,1,0,0);w32_glRotatef(90,0,0,1);
        w32_glColor4f(1,0,0,.2f);
        w32_glBegin(GL_QUADS);w32_glVertex3f(10,100,100);w32_glVertex3f(10,-100,100);w32_glVertex3f(10,-100,-100);w32_glVertex3f(10,100,-100);w32_glEnd();
        w32_glDisable(GL_BLEND);w32_glEnable(GL_TEXTURE_2D);w32_glEnable(GL_ALPHA_TEST);w32_glColor4f(1,1,1,1);
        failures+=q3_fallback_check("HL polyblend");
        /* GL_Set2D: HUD, console, characters. */
        w32_glViewport(0,0,640,480);
        w32_glMatrixMode(GL_PROJECTION);w32_glLoadIdentity();w32_glOrtho(0,640,480,0,-99999,99999);
        w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();
        w32_glDisable(GL_DEPTH_TEST);w32_glDisable(GL_CULL_FACE);w32_glDisable(GL_BLEND);w32_glEnable(GL_ALPHA_TEST);
        w32_glColor4f(1,1,1,1);w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_REPLACE);
        hl_bind(GL_TEXTURE_2D,conback);if(frame==5) hl_quad(0,0,640,240);
        hl_bind(GL_TEXTURE_2D,chars);
        for(unsigned i=0;i<24;i++) hl_quad(8+i*8.f,8,8,8);
        /* HUD sprites: additive, MODULATE with the HUD colour. */
        w32_glDisable(GL_ALPHA_TEST);w32_glEnable(GL_BLEND);w32_glBlendFunc(GL_SRC_ALPHA,GL_ONE);
        w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);w32_glColor4ub(255,160,0,255);
        hl_bind(GL_TEXTURE_2D,hud);
        for(unsigned i=0;i<4;i++) hl_quad(16+i*40.f,440,32,32);
        w32_glDisable(GL_BLEND);w32_glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);w32_glEnable(GL_ALPHA_TEST);
        w32_glColor4f(1,1,1,1);w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_REPLACE);
        failures+=q3_fallback_check("HL GL_Set2D pictures, characters, additive HUD");
        /* GL_EndRendering */
        w32_glEnable(GL_DEPTH_TEST);w32_glEnable(GL_CULL_FACE);
        assert(w32_glGetError()==GL_NO_ERROR && SwapBuffers(model.dc)); /* GL_EndRendering */
        failures+=q3_fallback_check("HL swap");
    }
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
    printf("HL GL (%u bpp): frames=6 presents=%u gpu_triangles=%u draws=%llu fallback=%x software_spans=%llu rejected=%u submissions=%llu state_failures=%u\n",
        bpp,model.presents-presents,model.gpu.triangles-triangles,(unsigned long long)(cost.draws-before.draws),cost.fallback_mask,
        (unsigned long long)(cost.software_spans-before.software_spans),model.gpu.rejected-rejected,
        (unsigned long long)(cost.submissions-before.submissions),failures);
    assert(!failures && !cost.error && !cost.fallback_mask && cost.software_spans==before.software_spans &&
        model.gpu.rejected==rejected && model.presents==presents+6 && cost.draws>before.draws &&
        model.gpu.triangles>triangles);
    /* Savage counts its bytes per CMDBUF, and glFlush submits one; other
     * drivers count at their own flush points, so the bracket is Savage's. */
    int savage=strstr((const char *)w32_glGetString(GL_RENDERER),"Savage")!=0;
    if(savage) {
        printf("HL world section (%u bpp), Savage command/vertex bytes per frame:",bpp);
        for(unsigned frame=0;frame<6;frame++) printf(" %llu/%llu",(unsigned long long)section_command[frame],(unsigned long long)section_vertex[frame]);
        printf("\n");
    }
    if(savage && hl_mtexcoord) {
        /* Frames 2 and 4 draw the same faces; 2 in one pass, 4 in two. */
        uint64_t one=section_command[2],two=section_command[4];
        printf("PASS fx-hlfps3 HL world in one SGIS pass (%u bpp): %llu command bytes (%llu vertex) against %llu (%llu) in two passes, %.0f%% of the bytes\n",
            bpp,(unsigned long long)one,(unsigned long long)section_vertex[2],(unsigned long long)two,
            (unsigned long long)section_vertex[4],100.0*(double)(one+section_vertex[2])/(double)(two+section_vertex[4]));
        assert(one && two && one<two && section_vertex[2]<section_vertex[4]);
    }
    GLuint all[]={wall,grate,sky,water,skin,decal,sprite,hud,conback,chars,lightmap};
    w32_glDeleteTextures(11,all);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    display_bpp=32;
    printf("PASS fx-hlplay-gl Half-Life hw.dll pixel format in a %u bpp mode (24/32 -> %s) and GoldSrc GL states on Mesa Savage: "
           "hardware, zero fallback, zero software spans\n",bpp,bpp==16?"RGB565 Z16":"XRGB8888 D24");
}
