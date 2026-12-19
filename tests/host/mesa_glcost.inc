/* fx-glcost: the system calls a steady GL frame makes through the
 * production opengl32 (sdk/win32/opengl32) and the real Mesa 7.11.2 savage
 * path, counted per frame (tests/host/glcost_bench.py, tests/host/test_glcost.py).
 *
 * What is a system call on CiukiOS and how it is counted here:
 *  - w32_services alloc/free: W32_VM_ALLOC/W32_VM_FREE (sdk/win32/services/
 *    ciuki.c map/release; `[3d] vm runtime=` on the trial machine);
 *  - w32_services wait_word/wake_word: W32_WORD (the lock's contended path);
 *  - w32_services diagnostic: W32_DIAGNOSTIC;
 *  - gl_mesa_host_exchange: W32_RENDER3D (one per DRM request);
 *  - gl_host_display_frame: W32_DISPLAY.
 * With GLCOST_HEAP the fixture also provides kernel32's HeapCreate/
 * HeapAlloc/HeapFree/HeapDestroy, modelled on Wine 10.0 ntdll/heap.c: a
 * block below HEAP_MIN_LARGE_BLOCK_SIZE (0x7eff8 on i386: HEAP_MAX_USED_
 * BLOCK_SIZE 0xffff*8 less 0x1000) is served inside the heap's committed
 * subheaps with no kernel entry; a larger one is mapped privately, one
 * W32_VM_ALLOC and one W32_VM_FREE. Counted, not timed.
 * SPDX-License-Identifier: MIT */
#include <execinfo.h>
struct glcost_counts {
    unsigned long vm_alloc,vm_free,word,diagnostic,render3d,display;
    unsigned long heap_alloc,heap_free,heap_large_alloc,heap_large_free,user_target;
    unsigned long crt_alloc,crt_free,crt_large_alloc,crt_large_free;
    unsigned long kinds[16];
};
static struct glcost_counts glcost;
static int glcost_measuring,glcost_trace;
static unsigned glcost_traced;
static struct w32_services glcost_services,glcost_host_services;
extern const struct w32_services *test_services_override;
/* GLCOST_TRACE=1: the return addresses of the first allocations made in the
 * measured frames, bounded, for addr2line (the script resolves them). */
static void glcost_backtrace(const char *what,unsigned bytes) {
    if(!glcost_trace || !glcost_measuring || glcost_traced>=24) return;
    glcost_traced++;
    void *frames[8];int n=backtrace(frames,8);
    printf("GLCOST_TRACE %s bytes=%u",what,bytes);
    for(int i=1;i<n;i++) printf(" %p",frames[i]);
    printf("\n");
}
static void *glcost_alloc(void *opaque,uint32_t bytes) {
    if(glcost_measuring) { glcost.vm_alloc++; glcost_backtrace("vm_alloc",bytes); }
    return glcost_host_services.alloc(opaque,bytes);
}
static void glcost_free(void *opaque,void *p,uint32_t bytes) {
    if(glcost_measuring && p) glcost.vm_free++;
    glcost_host_services.free(opaque,p,bytes);
}
static void glcost_wait(void *opaque,volatile uint32_t *w,uint32_t v) {
    if(glcost_measuring) glcost.word++;
    glcost_host_services.wait_word(opaque,w,v);
}
static void glcost_wake(void *opaque,volatile uint32_t *w) {
    if(glcost_measuring) glcost.word++;
    glcost_host_services.wake_word(opaque,w);
}
static void glcost_diagnostic(void *opaque,const char *level,const char *module,const char *line) {
    if(glcost_measuring) glcost.diagnostic++;
    if(glcost_host_services.diagnostic) glcost_host_services.diagnostic(opaque,level,module,line);
}
static void glcost_exchange(const struct ciuki_w32_render3d_args *a) {
    if(!glcost_measuring) return;
    glcost.render3d++; glcost.kinds[a->kind<16?a->kind:15]++;
}
static void glcost_display(void) { if(glcost_measuring) glcost.display++; }
static void glcost_user_target(void) { if(glcost_measuring) glcost.user_target++; }
#ifdef GLCOST_HEAP
#define GLCOST_LARGE 0x7eff8u
static unsigned long glcost_heaps;
void *W32API HeapCreate(DWORD flags,DWORD initial,DWORD maximum) {
    (void)flags;(void)initial;(void)maximum; glcost_heaps++;
    return (void *)(uintptr_t)(0x4ea90000u+glcost_heaps);
}
BOOL W32API HeapDestroy(void *heap) { return heap!=0; }
void *W32API HeapAlloc(void *heap,DWORD flags,DWORD bytes) {
    (void)flags; assert(heap);
    if(glcost_measuring) {
        glcost.heap_alloc++;
        if(bytes>=GLCOST_LARGE) { glcost.heap_large_alloc++; glcost_backtrace("heap_large",bytes); }
    }
    /* A header keeps the size; the payload stays 8-byte aligned as Wine's
     * BLOCK_ALIGN on i386 (opengl32 aligns its own blocks to 16). */
    uint64_t *p=calloc(1,(size_t)bytes+8); if(!p) return 0;
    p[0]=bytes; return p+1;
}
BOOL W32API HeapFree(void *heap,DWORD flags,void *v) {
    (void)flags; assert(heap);
    if(!v) return 1;
    uint64_t *p=(uint64_t *)v-1;
    if(glcost_measuring) { glcost.heap_free++; if(p[0]>=GLCOST_LARGE) glcost.heap_large_free++; }
    free(p); return 1;
}
/* Mesa's C runtime (glcost_bench.py renames malloc, calloc, realloc, free
 * and posix_memalign to these in a copy of the Mesa archive only): on
 * CiukiOS Mesa's malloc is msvcrt.dll's (Wine 10.0 dlls/msvcrt/heap.c),
 * HeapAlloc on msvcrt's own heap, so a block of GLCOST_LARGE bytes or more
 * is a private mapping there too (W32_VM_ALLOC, W32_VM_FREE). */
extern size_t malloc_usable_size(void *);
static void glcost_crt(size_t bytes) {
    if(!glcost_measuring) return;
    glcost.crt_alloc++;
    if(bytes>=GLCOST_LARGE) { glcost.crt_large_alloc++; glcost_backtrace("crt_large",(unsigned)bytes); }
}
static void glcost_crt_release(void *p) {
    if(glcost_measuring && p) { glcost.crt_free++; if(malloc_usable_size(p)>=GLCOST_LARGE) glcost.crt_large_free++; }
}
void *glcost_crt_malloc(size_t n) { glcost_crt(n); return malloc(n); }
void *glcost_crt_calloc(size_t n,size_t size) { glcost_crt(n*size); return calloc(n,size); }
void *glcost_crt_realloc(void *p,size_t n) { glcost_crt_release(p); glcost_crt(n); return realloc(p,n); }
int glcost_crt_posix_memalign(void **out,size_t align,size_t n) { glcost_crt(n); return posix_memalign(out,align,n); }
void glcost_crt_free(void *p) { glcost_crt_release(p); free(p); }
#endif
static void glcost_services_on(void) {
    test_services_override=0;
    glcost_services=glcost_host_services=*w32_get_services();
    glcost_services.alloc=glcost_alloc; glcost_services.free=glcost_free;
    glcost_services.wait_word=glcost_wait; glcost_services.wake_word=glcost_wake;
    glcost_services.diagnostic=glcost_diagnostic;
    test_services_override=&glcost_services;
}
/* One steady loop: WARM frames first (first-use allocations, texture
 * residency), then FRAMES counted. */
static void glcost_report(const char *loop,unsigned frames) {
    printf("GLCOST loop=%s frames=%u vm_alloc=%lu vm_free=%lu word=%lu diagnostic=%lu render3d=%lu display=%lu "
           "heap_alloc=%lu heap_free=%lu heap_large_alloc=%lu heap_large_free=%lu user_target=%lu "
           "crt_alloc=%lu crt_free=%lu crt_large_alloc=%lu crt_large_free=%lu kinds=",
        loop,frames,glcost.vm_alloc,glcost.vm_free,glcost.word,glcost.diagnostic,glcost.render3d,glcost.display,
        glcost.heap_alloc,glcost.heap_free,glcost.heap_large_alloc,glcost.heap_large_free,glcost.user_target,
        glcost.crt_alloc,glcost.crt_free,glcost.crt_large_alloc,glcost.crt_large_free);
    int first=1;
    for(unsigned k=0;k<16;k++) if(glcost.kinds[k]) { printf("%s%u:%lu",first?"":",",k,glcost.kinds[k]); first=0; }
    printf("%s\n",first?"-":"");
}
static void glcost_frames(const char *loop,void (*frame)(unsigned),unsigned warm,unsigned frames) {
    for(unsigned f=0;f<warm+frames;f++) {
        if(f==warm) { memset(&glcost,0,sizeof(glcost)); glcost_measuring=1; }
        mesa_clock_ms+=17; /* about 60 frames a second of the model clock */
        frame(f);
    }
    glcost_measuring=0;
    glcost_report(loop,frames);
}
static GLuint glcost_texture,glcost_light,glcost_dynamic;
/* Half-Life: immediate mode, glBegin/glTexCoord2f/glVertex3f/glEnd, one
 * texture (trial boot 133: about 268 draws a frame). */
static void glcost_hl(unsigned f) {
    (void)f;
    w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    w32_glBindTexture(GL_TEXTURE_2D,glcost_texture);
    for(unsigned p=0;p<268;p++) {
        float z=-40-(float)(p&7);
        w32_glBegin(GL_TRIANGLE_FAN);
        for(unsigned v=0;v<5;v++) { w32_glTexCoord2f((float)(v&1),(float)(v>>1)); w32_glVertex3f((float)(v&1)*8-4,(float)(v>>1)*4-4,z); }
        w32_glEnd();
    }
    assert(w32_gl_swap(model.dc));
}
/* Quake III: two texture units, colour array, compiled vertex arrays,
 * glDrawElements (q3_bench's state). */
static void glcost_q3(unsigned f) {
    (void)f;
    w32_glClear(GL_DEPTH_BUFFER_BIT);
    for(unsigned i=0;i<500;i++) (void)q3_surface(-40-(float)(i&7),16,1);
    assert(w32_gl_swap(model.dc));
}
/* WineD3D's fixed-function draw on the GL adapter (Wine 9.0 dlls/wined3d):
 * per draw a texture bind and environment, the transform, the arrays and
 * glDrawArrays, each GL call followed by glGetError (checkGLcall while ERR
 * is on for the d3d channel, upstream's default); per frame the current
 * context check, viewport, scissor, clear and SwapBuffers. */
static float glcost_xyz[6][3]={{-4,-4,-40},{4,-4,-40},{4,4,-40},{-4,-4,-41},{4,4,-41},{-4,4,-41}};
static float glcost_st[6][2]={{0,0},{1,0},{1,1},{0,0},{1,1},{0,1}};
static void glcost_d3d(unsigned f) {
    (void)f;
    static const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    (void)wglGetCurrentContext(); (void)w32_glGetError();
    w32_glViewport(0,0,640,480); (void)w32_glGetError();
    w32_glScissor(0,0,640,480); (void)w32_glGetError();
    w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT); (void)w32_glGetError();
    for(unsigned d=0;d<200;d++) {
        w32_glBindTexture(GL_TEXTURE_2D,d&1?glcost_texture:glcost_light); (void)w32_glGetError();
        w32_glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,d&2?GL_MODULATE:GL_REPLACE); (void)w32_glGetError();
        w32_glMatrixMode(GL_MODELVIEW); w32_glLoadMatrixf(identity); (void)w32_glGetError();
        w32_glVertexPointer(3,GL_FLOAT,0,glcost_xyz); w32_glTexCoordPointer(2,GL_FLOAT,0,glcost_st); (void)w32_glGetError();
        w32_glDrawArrays(GL_TRIANGLES,0,6); (void)w32_glGetError();
    }
    assert(w32_gl_swap(model.dc));
}
/* A dynamic texture rewritten every frame (WineD3D's managed/dynamic
 * texture after Lock/Unlock, a movie frame): glTexSubImage2D 256x256 RGBA. */
static uint32_t glcost_pixels[256*256];
static void glcost_upload(unsigned f) {
    for(unsigned i=0;i<256*256;i++) glcost_pixels[i]=0xff000000u|(f*2654435761u+i);
    w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    w32_glBindTexture(GL_TEXTURE_2D,glcost_dynamic);
    w32_glTexSubImage2D(GL_TEXTURE_2D,0,0,0,256,256,GL_RGBA,GL_UNSIGNED_BYTE,glcost_pixels);
    w32_glBegin(GL_QUADS);
    w32_glTexCoord2f(0,0);w32_glVertex3f(-4,-4,-40);w32_glTexCoord2f(1,0);w32_glVertex3f(4,-4,-40);
    w32_glTexCoord2f(1,1);w32_glVertex3f(4,4,-40);w32_glTexCoord2f(0,1);w32_glVertex3f(-4,4,-40);
    w32_glEnd();
    assert(w32_gl_swap(model.dc));
}
/* The CPU provider's present on a 16 bpp lease (a context the DRM does not
 * admit, model.qualified 0, as on an adapter without a 3D family): every
 * SwapBuffers packs the frame into the lease's RGB565 layout and sends it
 * with one W32_DISPLAY FRAME (present.c gl_present's copy path). */
static unsigned glcost_cpu_frames0;
static void glcost_cpu16(unsigned f) {
    (void)f;
    w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();
    assert(SwapBuffers(model.dc));
}
static void glcost_cpu16_loop(unsigned frames) {
    HGLRC mesa_rc=wglGetCurrentContext(); HDC mesa_dc=model.dc;
    display_bpp=16;
    static uint32_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,32,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR want={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=16,.cDepthBits=16};
    int format=ChoosePixelFormat(model.dc,&want);assert(format);
    PIXELFORMATDESCRIPTOR got;assert(DescribePixelFormat(model.dc,format,sizeof(got),&got));
    assert(got.cColorBits==16 && SetPixelFormat(model.dc,format,&got));
    model.qualified=0;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    struct gl_context *c=gl_current();assert(c && !c->mesa_private && c->sw.rgb565);
    w32_glViewport(0,0,640,480);
    glcost_cpu_frames0=cpu_frames;
    glcost_frames("cpu16",glcost_cpu16,5,frames);
    assert(cpu_frames==glcost_cpu_frames0+5+frames); /* every frame took the CPU copy path */
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    assert(DeleteDC(model.dc));
    model.qualified=1; display_bpp=32; model.dc=mesa_dc;
    assert(wglMakeCurrent(model.dc,mesa_rc));
}
/* Prints one GLCOST line per loop; returns nonzero when any steady frame
 * made a W32_VM_ALLOC/W32_VM_FREE (services or large heap block). */
static int glcost_bench(void) {
    glcost_trace=getenv("GLCOST_TRACE")!=0;
    const char *env=getenv("GLCOST_FRAMES");
    unsigned frames=env && atoi(env)>0 && atoi(env)<=1000 ? (unsigned)atoi(env) : 30;
    glcost_services_on();
    static const float projection[16]={1,0,0,0,0,1.3333f,0,0,0,0,-1.002f,-1,0,0,-8.008f,0};
    w32_glMatrixMode(GL_PROJECTION);w32_glLoadMatrixf(projection);
    w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();
    w32_glEnable(GL_DEPTH_TEST);w32_glDepthMask(GL_TRUE);
    glcost_texture=q3_image(64,64,GL_RGB,1,0xff8090a0u);
    glcost_light=q3_image(32,32,GL_RGB,0,0xff404040u);
    glcost_dynamic=q3_image(256,256,GL_RGBA,0,0xff102030u);
    int dirty=0;
    unsigned long steady=0;
    q3_select(0);w32_glEnable(GL_TEXTURE_2D);
    w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
    glcost_frames("hl",glcost_hl,5,frames);
    steady+=glcost.vm_alloc+glcost.vm_free+glcost.heap_large_alloc+glcost.heap_large_free+glcost.crt_large_alloc+glcost.crt_large_free;
    w32_glVertexPointer(3,GL_FLOAT,16,q3_xyz);w32_glEnableClientState(GL_VERTEX_ARRAY);
    w32_glColorPointer(4,GL_UNSIGNED_BYTE,0,q3_colors);w32_glEnableClientState(GL_COLOR_ARRAY);
    w32_glBindTexture(GL_TEXTURE_2D,glcost_texture);
    w32_glTexCoordPointer(2,GL_FLOAT,0,q3_st0);w32_glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    q3_select(1);w32_glEnable(GL_TEXTURE_2D);w32_glBindTexture(GL_TEXTURE_2D,glcost_light);
    w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
    w32_glTexCoordPointer(2,GL_FLOAT,0,q3_st1);w32_glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    q3_select(0);
    unsigned saved_cva=q3.cva;q3.cva=1;
    glcost_frames("q3",glcost_q3,5,frames);
    steady+=glcost.vm_alloc+glcost.vm_free+glcost.heap_large_alloc+glcost.heap_large_free+glcost.crt_large_alloc+glcost.crt_large_free;
    q3.cva=saved_cva;
    q3_select(1);w32_glDisable(GL_TEXTURE_2D);w32_glDisableClientState(GL_TEXTURE_COORD_ARRAY);q3_select(0);
    w32_glDisableClientState(GL_COLOR_ARRAY);w32_glColor4f(1,1,1,1);
    w32_glEnable(GL_SCISSOR_TEST);
    glcost_frames("d3d",glcost_d3d,5,frames);
    steady+=glcost.vm_alloc+glcost.vm_free+glcost.heap_large_alloc+glcost.heap_large_free+glcost.crt_large_alloc+glcost.crt_large_free;
    w32_glDisable(GL_SCISSOR_TEST);
    w32_glDisableClientState(GL_VERTEX_ARRAY);w32_glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glcost_frames("upload",glcost_upload,5,frames);
    steady+=glcost.vm_alloc+glcost.vm_free+glcost.heap_large_alloc+glcost.heap_large_free+glcost.crt_large_alloc+glcost.crt_large_free;
    glcost_cpu16_loop(frames);
    steady+=glcost.vm_alloc+glcost.vm_free+glcost.heap_large_alloc+glcost.heap_large_free+glcost.crt_large_alloc+glcost.crt_large_free;
    test_services_override=0;
    dirty=steady!=0;
    return dirty;
}
