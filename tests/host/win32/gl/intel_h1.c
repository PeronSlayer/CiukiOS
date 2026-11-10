/* Production H1/GL/GDI/copied wire through the independent gen2 interpreter.
 * The synthetic owner is NOT boot or silicon qualification. GPL-2.0-only. */
#include "intel3d_fixture.inc"
#include "../../../../src/kernel/drivers/video/render3d_transport.h"
#include "../../../../sdk/win32/opengl32/backend.h"
#include "../gdi32/support.h"
#include "aliases.h"
#include <w32/opengl32.h>
static struct render3d_service service;
static unsigned mode_w=640,mode_h=480,synthetic_owner,scope,draw_class;
static uint64_t gpu,cpu,world,entities,world_gpu,entities_gpu;
static unsigned previous,switches;
void gl_kernel_mode(unsigned w,unsigned h) { mode_w=w; mode_h=h; }
void gl_kernel_setup(int unused)
{
    (void)unused; setup();
    model.capacity=MAX_BYTES; memset(model.memory,0x5a,MAX_BYTES);
    device.heap.bytes=MAX_BYTES; device.qualified=synthetic_owner;
    device.fullsize_qualified=device.precision_qualified=synthetic_owner;
    device.mode_width=mode_w; device.mode_height=mode_h; device.texture_bytes=1024*1024;
    struct render3d_host host={0,allocate,release,clock_us,0};
    render3d_init(&service,&host,42,intel3d_backend(),&device,device.heap);
}
void gl_kernel_teardown(void)
{
    assert(!render3d_close(&service) && !service.ram_bytes);
    assert(!device.lost && !model.quarantines && model.enters==model.leaves && model.saves==model.restores);
    if (!synthetic_owner) assert(!model.submits && !model.writes);
}
unsigned gl_kernel_draws(void) { return device.triangles; }
uint64_t gl_kernel_fragments(void) { return model.fragments; }
unsigned gl_kernel_writes(void) { return model.writes; }
/* Savage-only transport/lease workloads are linked by the common harness.
 * Refuse accidental selection instead of claiming their evidence for gen2. */
void gl_kernel_revoke(void) { assert(false); }
void gl_kernel_process_exit(void) { assert(false); }
unsigned gl_kernel_copies(void) { assert(false); return 0; }
unsigned gl_kernel_presents(void) { assert(false); return 0; }
const uint32_t *gl_kernel_pixels(void) { assert(false); return 0; }
void gl_kernel_work_reset(void) { assert(false); }
void gl_kernel_work_check(unsigned w,unsigned h) { (void)w; (void)h; assert(false); }
int w32_render3d_host_exchange(struct ciuki_w32_render3d_args *a,void *payload)
{
    struct ciuki_w32_render3d_args copy=*a;
    bool output=a->action==CIUKI_R3D_QUERY || a->action==CIUKI_R3D_READ;
    void *data=copy.bytes ? calloc(1,copy.bytes) : 0;
    if (copy.bytes && !data) return -ENOMEM;
    if (copy.bytes && !output) { assert(payload); memcpy(data,payload,copy.bytes); }
    struct render3d_transport transport={&service,0,0};
    int e=render3d_transport_dispatch(&transport,7,&copy,data,copy.bytes);
    if (!e && output) memcpy(payload,data,copy.bytes);
    if (!e) *a=copy;
    if (e) fprintf(stderr,"Intel H1 wire action=%u error=%d\n",a->action,e);
    free(data); return e;
}
/* Names are the existing H1 fixture hooks; the linked engine is Intel. */
void gl_savage_scope(unsigned value) { scope=value; }
void gl_savage_class(unsigned value) { draw_class=value; }
void gl_savage_begin(void)
{ gpu=cpu=world=entities=world_gpu=entities_gpu=previous=switches=0; }
void gl_host_draw(const struct sw_state *s,const struct sw_vertex *v,int hardware)
{
    (void)s; (void)v;
    if (draw_class==1) { world++; world_gpu+=hardware!=0; }
    if (draw_class==2) { entities++; entities_gpu+=hardware!=0; }
    if (hardware) gpu++; else cpu++;
    unsigned current=hardware ? 1 : 2;
    if (previous && current!=previous) switches++;
    previous=current;
}
void gl_savage_end(unsigned w,unsigned h,unsigned frame,unsigned engine_draws,uint64_t fragments,
                    uint64_t cpu_draws,uint64_t cpu_fragments)
{
    printf("GL_INTEL_H1 owner=%s scope=%s width=%u height=%u frame=%u gpu_draws=%u gpu_fragments=%llu "
        "cpu_draws=%llu cpu_fragments=%llu queued_gpu=%llu direct_cpu=%llu world_gpu=%llu/%llu "
        "entities_gpu=%llu/%llu switches=%u\n",
        synthetic_owner ? "synthetic" : "unqualified",scope ? "multipass" : "single-pass",w,h,frame,
        engine_draws,(unsigned long long)fragments,(unsigned long long)cpu_draws,(unsigned long long)cpu_fragments,
        (unsigned long long)gpu,(unsigned long long)cpu,(unsigned long long)world_gpu,(unsigned long long)world,
        (unsigned long long)entities_gpu,(unsigned long long)entities,switches);
    assert(world && entities && gpu+cpu==(scope ? 4600u : 3000u));
    assert(switches<=1 && engine_draws<=gpu);
    if (!synthetic_owner) assert(!engine_draws && !fragments && !gpu && cpu_draws==cpu);
    else assert(engine_draws==(scope ? 4600u : 3000u) && fragments && !cpu_draws && !cpu && !switches);
}
static void context_fallback(void)
{
    extern void gl_hardware_native(int);
    extern struct gl_context *gl_current(void);
    static uint32_t pixels[64*64];
    gl_hardware_native(1); gl_kernel_mode(64,64); gl_kernel_setup(2);
    struct w32_dib dib=test_dib(pixels,64,64,32,0,1);
    HDC dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0); assert(dc);
    PIXELFORMATDESCRIPTOR f={.nSize=40,.nVersion=1,.dwFlags=PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .cColorBits=32,.cDepthBits=16};
    assert(SetPixelFormat(dc,ChoosePixelFormat(dc,&f),&f));
    HGLRC rc=wglCreateContext(dc); assert(rc && wglMakeCurrent(dc,rc));
    glViewport(0,0,64,64); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    for (unsigned pass=0;pass<3;pass++) {
        if (pass==1) glEnable(GL_FOG);
        if (pass==2) glDisable(GL_FOG);
        glBegin(GL_TRIANGLES); glColor3f(1,0,0);
        glVertex2f(-.75f,-.75f); glVertex2f(.75f,-.75f); glVertex2f(-.75f,.75f); glEnd(); glFinish();
        assert(glGetError()==GL_NO_ERROR);
        /* fx-gl-fallback: the fogged pass is drawn on the CPU only; the
         * context stays on the engine and the next pass is an engine draw. */
        assert(gl_kernel_draws()==(pass==2 ? 2u : 1u) && gl_hw_active(gl_current()));
    }
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && DeleteDC(dc));
    gl_kernel_teardown(); gl_hardware_native(0);
    puts("PASS Intel GL context: engine draw, unsupported fog drawn on the CPU for that pass, engine draw again after fog is disabled");
}
void gl_i830_replay(int synthetic)
{
    extern void gl_quake3_savage(int);
    synthetic_owner=synthetic;
    gl_quake3_savage(0); test_reset();
    if (synthetic_owner) { context_fallback(); test_reset(); }
    puts("PASS Intel H1 production GL/GDI/wire, engine/CPU accounting and context fallback; no silicon admission");
}
