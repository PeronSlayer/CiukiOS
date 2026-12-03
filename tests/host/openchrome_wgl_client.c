/* Production WGL/Mesa image, isolated from the native X server namespace.
 * Display authority is modeled; all copied device requests reach the real
 * canonical master through chrome_wgl_exchange. SPDX-License-Identifier: MIT */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#include "tests/host/win32/gdi32/support.h"
#include <w32/display_lease.h>
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static HDC dc;
static HGLRC context;
static unsigned generation, bpp;
static int windowed;
static void *pixels;
static const struct ciuki_w32_compat compat;
extern int chrome_wgl_exchange(struct ciuki_w32_render3d_args *,void *);
const struct ciuki_w32_compat *w32_shim_current(void) { return &compat; }
int w32_strcmp(const char *a,const char *b) { return strcmp(a,b); }
void w32_diag(const char *event,const char *module,const char *detail)
{ (void)event;(void)module;(void)detail; }
void test_gl_diagnostic(const char *line) { (void)line; }
BOOL w32_user_gl_target(DWORD handle,DWORD *v)
{
    if(handle!=dc)return FALSE;
    v[0]=640;v[1]=480;v[2]=7;v[3]=!windowed;return TRUE;
}
BOOL w32_user_gl_damage(DWORD handle) { assert(handle==dc);return TRUE; }
BOOL w32_user_display_mode(DWORD *v) { v[0]=640;v[1]=480;v[2]=bpp;return TRUE; }
int32_t w32_user_display_lease(uintptr_t window,DWORD w,DWORD h,DWORD bits,struct dd_lease *out)
{
    assert(window==7);
    *out=(struct dd_lease){!windowed,11,generation,w,h,bits,w*(bits/8),bits==16?2u:1u};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window==7); }
int32_t w32_user_gl_window(DWORD handle,DWORD action,DWORD *out)
{
    assert(windowed && handle==dc && action<=2);
    if(action==1){out[0]=21;out[1]=generation;out[2]=640;out[3]=480;}
    return 0;
}
int32_t gl_host_display_frame(struct ciuki_w32_display_args *args,const void *data)
{ (void)args;(void)data;assert(!"hardware context must not present a software frame");return -1; }
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *args,void *data)
{ return chrome_wgl_exchange(args,data); }

void chrome_wgl_begin(unsigned bits,unsigned epoch,int window)
{
    assert(!context && !dc && !pixels);bpp=bits;generation=epoch;windowed=window;
    pixels=calloc(640*480,bpp/8);assert(pixels);
    struct w32_dib dib=test_dib(pixels,640,480,bpp,0,1);
    dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,
        .dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,.iPixelType=PFD_TYPE_RGBA,
        .cColorBits=bpp,.cDepthBits=bpp==16?16:24,.cStencilBits=bpp==16?0:8};
    int format=ChoosePixelFormat(dc,&pfd);assert(format && SetPixelFormat(dc,format,&pfd));
    context=wglCreateContext(dc);assert(context && wglMakeCurrent(dc,context));
    assert(gl_current()->mesa_private);
}
void chrome_wgl_draw(void)
{
    assert(gl_current() && gl_current()->mesa_private);
    w32_glViewport(0,0,640,480);w32_glEnable(GL_DEPTH_TEST);w32_glDepthFunc(GL_LEQUAL);
    w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    w32_glBegin(GL_TRIANGLES);w32_glColor4f(1,.5f,.25f,1);
    w32_glVertex3f(-.5f,-.5f,0);w32_glVertex3f(.5f,-.5f,0);w32_glVertex3f(-.5f,.5f,0);w32_glEnd();
    w32_glFinish();assert(w32_glGetError()==GL_NO_ERROR && w32_gl_swap(dc));
    assert(gl_current());
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
    assert(!cost.error && !cost.fallback_mask && !cost.software_spans && cost.draws && cost.submissions);
}
void chrome_wgl_end(void)
{
    assert(context && wglMakeCurrent(0,0) && wglDeleteContext(context));context=0;
    assert(DeleteDC(dc));dc=0;free(pixels);pixels=NULL;test_reset();
}
