/* Real GL/provider/copied-wire nearest triangle, separate from full H1.
 * SPDX-License-Identifier: MIT */
#include "../../../../sdk/win32/opengl32/backend.h"
#include "../gdi32/support.h"
#include "aliases.h"
#include <w32/opengl32.h>
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
struct gl_context *gl_current(void);
void gl_tdfx_nearest_smoke(unsigned chip)
{
    extern unsigned gl_kernel_draws(void);
    HDC dc=CreateCompatibleDC(0); assert(dc);
    BITMAPINFO info={.bmiHeader={.biSize=40,.biWidth=64,.biHeight=-64,.biPlanes=1,.biBitCount=32}};
    void *bits=0;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,0,0);
    assert(bitmap && SelectObject(dc,bitmap));
    PIXELFORMATDESCRIPTOR format={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_BITMAP|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .cColorBits=32,.cDepthBits=16};
    /* This witness is specifically a 32-bit visual. Main's format ranking
     * may prefer an accelerated RGB565 visual on H3; enumerate strictly so
     * its 32-bit software path is still checked without changing ranking. */
    int selected=0;
    for (int i=1;;i++) {
        PIXELFORMATDESCRIPTOR actual;
        if (!DescribePixelFormat(dc,i,sizeof(actual),&actual)) break;
        if (actual.cColorBits==32 && actual.cDepthBits==16 && !actual.cStencilBits &&
            (actual.dwFlags&format.dwFlags)==format.dwFlags) { selected=i; break; }
    }
    assert(selected && SetPixelFormat(dc,selected,&format));
    HGLRC context=wglCreateContext(dc); assert(context && wglMakeCurrent(dc,context));
    glViewport(0,0,64,64); glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    uint8_t texels[4*4*4];
    for (unsigned i=0;i<16;i++) {
        texels[i*4]=0x20; texels[i*4+1]=0x40; texels[i*4+2]=0x60; texels[i*4+3]=255;
    }
    glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D,1);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,4,4,0,GL_RGBA,GL_UNSIGNED_BYTE,texels);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
    unsigned before=gl_kernel_draws();
    glColor4ub(255,255,255,255); glTexCoord2f(.375f,.375f);
    glBegin(GL_TRIANGLES); glVertex2f(-.75f,-.75f); glVertex2f(.75f,-.75f); glVertex2f(-.75f,.75f); glEnd();
    glFinish();
    uint8_t result[4*64*64]; glReadPixels(0,0,64,64,GL_RGBA,GL_UNSIGNED_BYTE,result);
    unsigned at=(16*64+16)*4;
    assert(result[at]==0x20 && result[at+1]==0x40 && result[at+2]==0x60 && result[at+3]==255);
    unsigned gpu=gl_kernel_draws()-before;
    assert(chip ? gpu==1 && gl_hw_active(gl_current()) : gpu==0 && !gl_hw_active(gl_current())); /* H3 32-bit visual correctly stays scalar. */
    assert(glGetError()==GL_NO_ERROR);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(context));
    assert(DeleteDC(dc) && DeleteObject(bitmap));
    printf("GL_TDFX_NEAREST chip=%s gpu_draws=%u cpu_draws=%u provider_wire_pixels=pass\n",chip ? "VSA100" : "Voodoo3",gpu,gpu ? 0 : 1);
}
