/* Exercise Wine 10.0's prerequisites on the actual CiukiOS GL engine.
 * A successful test reports the missing features; it does not qualify D3D.
 * SPDX-License-Identifier: MIT */
#include "../../../../sdk/win32/opengl32/backend.h"
#include "../gdi32/support.h"
#include "../gl/aliases.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <w32/opengl32.h>

void gl_kernel_setup(int);
void gl_kernel_teardown(void);
void gl_hardware_native(int);
struct gl_context;
struct gl_context *gl_current(void);

static int extension(const char *all, const char *name) {
    size_t n = strlen(name);
    for (const char *p = all; (p = strstr(p, name)); p += n)
        if ((p == all || p[-1] == ' ') && (!p[n] || p[n] == ' ')) return 1;
    return 0;
}

/* Independent of Wine's admission checks: real attachment transfers, padded
 * pixel-store rows, clipping and display-list ownership. */
static void depth_transfers(void) {
    unsigned short source[16], result[16];
    for (unsigned i=0;i<16;i++) source[i]=65535;
    source[5]=11111; source[6]=22222; source[9]=33333; source[10]=44444;
    glClearDepth(1); glClear(GL_DEPTH_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glColorMask(0,0,0,0); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_ALWAYS); glDepthMask(1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,3); glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    glPixelStorei(GL_UNPACK_SKIP_ROWS,1); glPixelStorei(GL_UNPACK_SKIP_PIXELS,1);
    unsigned list=glGenLists(1); assert(list);
    glNewList(list,GL_COMPILE);
    glRasterPos2f(-1,-1); glDrawPixels(2,2,GL_DEPTH_COMPONENT,GL_UNSIGNED_SHORT,source);
    glEndList();
    source[5]=source[6]=source[9]=source[10]=0; /* list owns the original data */
    glCallList(list);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,0); glPixelStorei(GL_UNPACK_SKIP_ROWS,0); glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);
    glPixelStorei(GL_PACK_ROW_LENGTH,3); glPixelStorei(GL_PACK_ALIGNMENT,4);
    glPixelStorei(GL_PACK_SKIP_ROWS,1); glPixelStorei(GL_PACK_SKIP_PIXELS,1);
    memset(result,0x5a,sizeof(result));
    glReadPixels(0,0,2,2,GL_DEPTH_COMPONENT,GL_UNSIGNED_SHORT,result);
    assert(result[5]==11111 && result[6]==22222 && result[9]==33333 && result[10]==44444);
    assert(result[0]==0x5a5a && result[7]==0x5a5a && result[11]==0x5a5a);
    glPixelStorei(GL_PACK_ROW_LENGTH,0); glPixelStorei(GL_PACK_SKIP_ROWS,0); glPixelStorei(GL_PACK_SKIP_PIXELS,0);
    unsigned value=0; float f=0;
    glReadPixels(0,0,1,1,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,&value);
    assert(value==(unsigned)(((unsigned long long)11111*0xffffffffu+32767)/65535));
    glReadPixels(0,0,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&f);
    assert(f>0.1695f && f<0.1696f);
    glReadPixels(0,0,1,1,GL_DEPTH_COMPONENT,GL_BITMAP,&value);
    assert(glGetError()==GL_INVALID_ENUM);
    glDeleteLists(list,1); glColorMask(1,1,1,1); glDisable(GL_DEPTH_TEST);
    assert(glGetError()==GL_NO_ERROR);
    puts("PASS GL depth transfers: D16/U32/float, padded rows, display-list copy, invalid type");
}

void gl_wined3d_gate(int hardware) {
    if (hardware) {
        gl_kernel_setup(1);
        gl_hardware_native(1);
    }
    HDC dc = CreateCompatibleDC(0);
    assert(dc && DescribePixelFormat(dc, 0, 0, NULL) == 10);
    BITMAPINFO bi = {.bmiHeader = {.biSize = 40, .biWidth = 64, .biHeight = -64,
            .biPlanes = 1, .biBitCount = 32}};
    void *pixels = NULL;
    HBITMAP bitmap = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &pixels, 0, 0);
    assert(dc && bitmap && SelectObject(dc, bitmap));
    PIXELFORMATDESCRIPTOR format = {.nSize = 40, .nVersion = 1,
            .dwFlags = PFD_DRAW_TO_BITMAP | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER,
            .cColorBits = 32, .cDepthBits = 16};
    assert(SetPixelFormat(dc, ChoosePixelFormat(dc, &format), &format));
    HGLRC rc = wglCreateContext(dc);
    assert(rc && wglMakeCurrent(dc, rc));
    int active = gl_hw_active(gl_current());
    assert(active == hardware);
    depth_transfers();
    const char *version = (const char *)glGetString(GL_VERSION);
    const char *extensions = (const char *)glGetString(GL_EXTENSIONS);
    assert(version && extensions);
    printf("GL_GATE route=%s active=%d version=%s\n", hardware ? "savage-model" : "software", active, version);
    const char *required[] = {"GL_ARB_fragment_shader", "GL_ARB_shading_language_100",
            "GL_ARB_vertex_shader", "GL_EXT_framebuffer_object", "GL_ARB_texture_non_power_of_two"};
    for (unsigned i = 0; i < sizeof(required) / sizeof(required[0]); ++i) {
        int present = extension(extensions, required[i]);
        printf("GL_REQUIREMENT %s present=%d\n", required[i], present);
        assert(!present); /* Changing GL support requires re-running the real D3D gates. */
    }
    const char *functions[] = {"glCreateShader", "glCreateShaderObjectARB",
            "glGenFramebuffers", "glGenFramebuffersEXT"};
    for (unsigned i = 0; i < sizeof(functions) / sizeof(functions[0]); ++i) {
        void *address = wglGetProcAddress(functions[i]);
        printf("GL_ENTRY %s present=%d\n", functions[i], address != NULL);
        assert(!address);
    }
    assert(glGetError() == GL_NO_ERROR);
    printf("GL_GATE blocked=shader-fbo-glsl120 route=%s\n", hardware ? "savage-model" : "software");
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
    assert(DeleteDC(dc) && DeleteObject(bitmap));
    if (hardware) {
        gl_hardware_native(0);
        gl_kernel_teardown();
    }
}
