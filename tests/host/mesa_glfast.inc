/* fx-glfast: the WGL->Mesa bridge's per-call path (docs/validation/fx-glfast.md).
 * Half-Life draws in immediate mode: glBegin, then glTexCoord2f and glVertex3f
 * per vertex, glEnd (trial boot 133: about 268 draws and 40.7k command words
 * a frame). */
#include <pthread.h>
#include <semaphore.h>
extern int pause(void);
extern void _exit(int);
extern void W32API CiukiGlThreadExit(void);
#include <sys/syscall.h>
extern long syscall(long,...); /* <unistd.h> collides with the SDK ABI constants here */
/* The PE runtime reads the thread id from the TEB (sdk/win32/services/ciuki.c
 * tid); the shared host fixture asks the host kernel (gettid). The benchmark
 * and the service-call counts below use a cached id so that host numbers
 * describe the bridge, not the host system call. */
static _Thread_local uint32_t glfast_tid_cache;
static _Thread_local unsigned long glfast_tid_calls; /* the calling thread's */
static uint32_t glfast_tid(void *opaque) {
    (void)opaque;
    glfast_tid_calls++;
    if(!glfast_tid_cache) glfast_tid_cache=(uint32_t)syscall(SYS_gettid);
    return glfast_tid_cache;
}
static int glfast_exit_tid; /* the "ExitProcess thread" of the takeover case */
static int glfast_process_exit(void *opaque) { (void)opaque; return glfast_exit_tid && (int)syscall(SYS_gettid)==glfast_exit_tid; }
#ifdef GLFAST_BENCH_ONLY
/* tests/host/glfast_bench.py: the benchmark alone, so that the same file
 * also builds against the bridge of an earlier revision (--before). */
static void glfast_exchange(const struct ciuki_w32_render3d_args *a) { (void)a; }
static void glfast_case(const char *name,HGLRC rc) { (void)name;(void)rc; }
#else
#include "sdk/win32/opengl32/fast.h"
static _Thread_local HGLRC glfast_expected; /* this thread's current context, asked from inside Mesa */
static unsigned long glfast_nested;       /* answers given inside a fast call */
static int glfast_park_tid;               /* the thread that never returns from its fast call */
static sem_t glfast_parked;
static void glfast_exchange(const struct ciuki_w32_render3d_args *a) {
    /* A Mesa callback that enters the bridge's lock: it nests, as it did
     * when every call held the lock, also while another thread waits to
     * revoke the caller. */
    if(glfast_expected) {
        assert(wglGetCurrentContext()==glfast_expected);
        if(gl_fast_thread && gl_fast_thread->inside) __atomic_fetch_add(&glfast_nested,1,__ATOMIC_RELAXED);
    }
    if(glfast_park_tid && (int)syscall(SYS_gettid)==glfast_park_tid &&
       (a->kind==CIUKI_DRM_CONTROL || a->kind==CIUKI_DRM_CONTROL_REF)) {
        assert(gl_fast_thread && gl_fast_thread->inside); /* a lock-free call, not a locked one */
        assert(!sem_post(&glfast_parked));
        for(;;) pause();
    }
}
#endif
static struct w32_services glfast_services;
extern const struct w32_services *test_services_override;
static void glfast_services_on(void) {
    test_services_override=0;
    glfast_services=*w32_get_services();
    glfast_services.thread_id=glfast_tid;
    glfast_services.process_exit=glfast_process_exit;
    test_services_override=&glfast_services;
}
static void glfast_services_off(void) { test_services_override=0; }
#define GLFAST_FAN 5u
static void glfast_fans(unsigned polygons) {
    for(unsigned p=0;p<polygons;p++) {
        float z=-40-(float)(p&7);
        w32_glBegin(GL_TRIANGLE_FAN);
        for(unsigned v=0;v<GLFAST_FAN;v++) {
            w32_glTexCoord2f((float)(v&1),(float)(v>>1));
            w32_glVertex3f((float)(v&1)*8-4,(float)(v>>1)*4-4,z);
        }
        w32_glEnd();
    }
}
/* The same calls straight into Mesa's entry points: the floor the bridge
 * adds its per-call cost to. */
static void glfast_fans_direct(unsigned polygons) {
    void (*begin)(unsigned)=(void (*)(unsigned))cm_get_proc("glBegin");
    void (*end)(void)=(void (*)(void))cm_get_proc("glEnd");
    void (*texcoord)(float,float)=(void (*)(float,float))cm_get_proc("glTexCoord2f");
    void (*vertex)(float,float,float)=(void (*)(float,float,float))cm_get_proc("glVertex3f");
    assert(begin && end && texcoord && vertex);
    for(unsigned p=0;p<polygons;p++) {
        float z=-40-(float)(p&7);
        begin(GL_TRIANGLE_FAN);
        for(unsigned v=0;v<GLFAST_FAN;v++) {
            texcoord((float)(v&1),(float)(v>>1));
            vertex((float)(v&1)*8-4,(float)(v>>1)*4-4,z);
        }
        end();
    }
}
static void glfast_scene(GLuint image) {
    static const float projection[16]={1,0,0,0,0,1.3333f,0,0,0,0,-1.002f,-1,0,0,-8.008f,0};
    w32_glMatrixMode(GL_PROJECTION);w32_glLoadMatrixf(projection);
    w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();
    w32_glDisable(GL_SCISSOR_TEST);w32_glDisable(GL_CULL_FACE);w32_glDisable(GL_BLEND);
    w32_glEnable(GL_DEPTH_TEST);w32_glDepthMask(GL_TRUE);
    w32_glDisableClientState(GL_VERTEX_ARRAY);w32_glDisableClientState(GL_COLOR_ARRAY);
    q3_select(1);w32_glDisable(GL_TEXTURE_2D);w32_glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    q3_select(0);w32_glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    w32_glEnable(GL_TEXTURE_2D);w32_glBindTexture(GL_TEXTURE_2D,image);
    w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
    w32_glColor4f(1,1,1,1);
}
/* tests/host/glfast_bench.py, never a test gate: host nanoseconds of one GL
 * call through the bridge and straight into Mesa, i686 code generation, no
 * sanitizer; the mock verifier/decoder is excluded (control_cpu_ns). */
static void glfast_bench(void)
{
    GLuint image=q3_image(64,64,GL_RGB,0,0xff8090a0u);
    glfast_scene(image);
    glfast_services_on();
    const unsigned polygons=1000,calls=polygons*(2+2*GLFAST_FAN);
    const char *env=getenv("GLFAST_BENCH_FRAMES");
    unsigned frames=env && atoi(env)>1 ? (unsigned)atoi(env) : 41;
    double ns[2]={0,0};
    for(unsigned mode=0;mode<2;mode++) {
        uint64_t best=~0ull;
        for(unsigned frame=0;frame<frames;frame++) {
            mesa_clock_ms=100+frame*400;
            w32_glClear(GL_DEPTH_BUFFER_BIT);
            uint64_t start=cpu_ns(),control=control_cpu_ns;
            if(mode) glfast_fans_direct(polygons); else glfast_fans(polygons);
            uint64_t elapsed=cpu_ns()-start-(control_cpu_ns-control);
            assert(w32_gl_swap(model.dc));
            if(frame && elapsed<best) best=elapsed;
        }
        ns[mode]=(double)best/calls;
    }
    glfast_services_off();
    assert(!w32_glGetError());
    printf("GLFAST_BENCH calls_per_frame=%u host_ns_per_call_bridge=%.1f host_ns_per_call_mesa=%.1f host_ns_per_call_bridge_overhead=%.1f\n",
        calls,ns[0],ns[1],ns[0]-ns[1]);
    w32_glDeleteTextures(1,&image);
}

#ifndef GLFAST_BENCH_ONLY
/* ---- tests (tests/host/test_glfast.py; "threads" also runs in test_mesa_wgl.py) ---- */
static GLuint glfast_image;
/* The engine's vertices (the mock counts whole packets, not fans): a fan of
 * GLFAST_FAN vertices arrives as a fan or as its triangles. */
static unsigned long glfast_vertices;
static void glfast_draw(struct mock *m,uint32_t header,const uint32_t *v,unsigned count,unsigned stride) {
    (void)m;(void)header;(void)v;(void)stride; glfast_vertices+=count;
}
static int glfast_polygons(unsigned long vertices,unsigned polygons) {
    return vertices==(unsigned long)polygons*GLFAST_FAN || vertices==(unsigned long)polygons*3u*(GLFAST_FAN-2);
}
static void *glfast_cm(void) { gl_lock(); void *p=gl_mesa_context(gl_current()); gl_unlock(0); return p; }
static struct cm_cost glfast_cost(void *context) {
    struct cm_cost cost; gl_lock(); cm_get_cost(context,&cost); gl_unlock(0); return cost;
}
/* The armed thread's calls reach Mesa without the lock: the lock asks the
 * thread id service at least twice a call (gl_lock, gl_current). */
static void glfast_single(HGLRC rc) {
    glfast_scene(glfast_image);
    glfast_vertices=0;
    w32_glClear(GL_DEPTH_BUFFER_BIT); glfast_fans(4);
    unsigned long before=glfast_tid_calls;
    glfast_fans(1000);
    unsigned long direct=glfast_tid_calls-before;
    assert(direct==0);
    /* Reading the current context keeps the thread armed. */
    before=glfast_tid_calls;
    assert(wglGetCurrentContext()==rc && wglGetCurrentDC()==model.dc);
    glfast_fans(10);
    assert(glfast_tid_calls-before<=4);
    /* The calls with bridge semantics take the lock; the next call arms again. */
    before=glfast_tid_calls;
    w32_glFinish(); assert(w32_glGetError()==GL_NO_ERROR);
    glfast_fans(100);
    assert(glfast_tid_calls-before<=24);
    /* A procedure of wglGetProcAddress outside the exports (generated mesa_extensions.c). */
    void (W32API *blend_color)(float,float,float,float)=wglGetProcAddress("glBlendColor"); /* GL 1.2 */
    assert(blend_color); blend_color(0,0,0,0); w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,0); /* first calls resolve the entries */
    before=glfast_tid_calls;
    for(unsigned i=0;i<1000;i++) { blend_color((float)(i&1),0,0,1); w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB+(i&1),0,0); }
    blend_color(0,0,0,0);
    assert(glfast_tid_calls-before==0);
    /* A swap, then the frame goes on. */
    assert(w32_gl_swap(model.dc));
    before=glfast_tid_calls;
    w32_glClear(GL_DEPTH_BUFFER_BIT); glfast_fans(100); assert(w32_gl_swap(model.dc));
    assert(glfast_tid_calls-before<=40);
    assert(w32_glGetError()==GL_NO_ERROR);
    assert(glfast_polygons(glfast_vertices,4+1000+10+100+100));
    struct cm_cost cost=glfast_cost(glfast_cm()); assert(!cost.error && !cost.fallback_mask);
    printf("PASS fx-glfast armed thread: 12000 immediate-mode calls, %lu thread-id service calls (the lock takes two a call); "
           "wglGetCurrentContext keeps it armed; glFinish/glGetError/SwapBuffers take the lock and the next call arms again; "
           "wglGetProcAddress procedures too\n",direct);
}
struct glfast_worker { HGLRC rc; unsigned polygons,frames; uint64_t vertex_bytes,draws; pthread_barrier_t *start; float id; };
static void *glfast_worker(void *p) {
    struct glfast_worker *w=p;
    assert(wglMakeCurrent(model.dc,w->rc));
    glfast_expected=w->rc;
    void *context=glfast_cm();
    glfast_scene(glfast_image); w32_glViewport(0,0,640,480);
    w32_glFinish();
    struct cm_cost before=glfast_cost(context);
    pthread_barrier_wait(w->start);
    for(unsigned frame=0;frame<w->frames;frame++) {
        /* State only this thread's context holds, written and read back
         * by lock-free calls around the frame's vertices. */
        float color[4]={0,0,0,0},mine[4]={w->id,(float)frame,.25f,1};
        w32_glColor4f(mine[0],mine[1],mine[2],mine[3]);
        float tx=w->id*.001f,ty=(float)frame*.0001f; /* small: every polygon stays in view */
        w32_glMatrixMode(GL_MODELVIEW); w32_glLoadIdentity(); w32_glTranslatef(tx,ty,0);
        glfast_fans(w->polygons);
        float matrix[16]; w32_glGetFloatv(GL_MODELVIEW_MATRIX,matrix); w32_glGetFloatv(GL_CURRENT_COLOR,color);
        assert(!memcmp(color,mine,sizeof(mine)) && matrix[12]==tx && matrix[13]==ty);
        w32_glLoadIdentity();
        w32_glFinish();
        { unsigned e=w32_glGetError(); if(e) { fprintf(stderr,"glfast worker %g frame %u GL error %#x\n",(double)w->id,frame,e); abort(); } }
        assert(wglGetCurrentContext()==w->rc);
    }
    struct cm_cost after=glfast_cost(context);
    assert(!after.error && !after.fallback_mask);
    w->vertex_bytes=after.vertex_bytes-before.vertex_bytes; w->draws=after.draws-before.draws;
    glfast_expected=0;
    assert(wglMakeCurrent(0,0));
    CiukiGlThreadExit();
    return 0;
}
static int glfast_stop;
static void *glfast_reader(void *p) {
    (void)p; unsigned long n=0;
    while(!__atomic_load_n(&glfast_stop,__ATOMIC_ACQUIRE)) { assert(!wglGetCurrentContext() && !wglGetCurrentDC()); n++; }
    return (void *)(uintptr_t)n;
}
/* Two threads, two current contexts on one device (sharing textures), and a
 * third thread that only reads its (empty) binding. Each context must
 * receive exactly its own thread's vertices, in whatever order the threads
 * interleave: a call that reached Mesa while another thread's context was
 * current there would put them in the other context's buffer. */
static void glfast_threads(HGLRC rc) {
    glfast_vertices=0;
    HGLRC peer=wglCreateContext(model.dc); assert(peer && wglShareLists(rc,peer));
    assert(wglMakeCurrent(0,0));
    pthread_barrier_t start; assert(!pthread_barrier_init(&start,0,2));
    struct glfast_worker a={rc,700,8,0,0,&start,1},b={peer,25,120,0,0,&start,2}; /* a: its vertex buffer fills inside lock-free calls */
    pthread_t ta,tb,tr;
    glfast_nested=0; glfast_stop=0;
    assert(!pthread_create(&tr,0,glfast_reader,0));
    assert(!pthread_create(&ta,0,glfast_worker,&a) && !pthread_create(&tb,0,glfast_worker,&b));
    void *reads=0;
    assert(!pthread_join(ta,0) && !pthread_join(tb,0));
    __atomic_store_n(&glfast_stop,1,__ATOMIC_RELEASE);
    assert(!pthread_join(tr,&reads));
    pthread_barrier_destroy(&start);
    assert(wglMakeCurrent(model.dc,rc));
    unsigned expected_a=a.polygons*a.frames,expected_b=b.polygons*b.frames;
    if(!glfast_polygons(glfast_vertices,expected_a+expected_b)) { fprintf(stderr,"glfast: %lu vertices for %u polygons\n",glfast_vertices,expected_a+expected_b); abort(); }
    if(getenv("GLFAST_VERBOSE")) printf("glfast draws %llu/%llu vertex_bytes %llu/%llu\n",(unsigned long long)a.draws,(unsigned long long)b.draws,
        (unsigned long long)a.vertex_bytes,(unsigned long long)b.vertex_bytes);
    assert(a.vertex_bytes && b.vertex_bytes && a.vertex_bytes*expected_b==b.vertex_bytes*expected_a);
    assert(glfast_nested);
    assert(w32_glGetError()==GL_NO_ERROR && !model.gpu.rejected);
    assert(wglDeleteContext(peer));
    printf("PASS fx-glfast two threads with two current contexts: %u+%u polygons reached the engine, each context kept its own state and received its own %llu/%llu vertex bytes, "
           "%lu concurrent binding reads, %lu locked calls nested inside lock-free calls\n",expected_a,expected_b,
           (unsigned long long)a.vertex_bytes,(unsigned long long)b.vertex_bytes,(unsigned long)(uintptr_t)reads,glfast_nested);
}
/* A device error raised inside a lock-free call reaches the program at the
 * next glGetError (cm_cost.error is sticky; mesa.c reads it there). Savage
 * exits on its next command buffer after such an error (savageioctl.c 606),
 * so this case ends the process. */
static void glfast_error(void) {
    glfast_scene(glfast_image);
    glfast_fans(4); w32_glFinish(); assert(w32_glGetError()==GL_NO_ERROR);
    uint32_t pixel=0;
    w32_glReadPixels(0,0,-1,1,GL_RGBA,GL_UNSIGNED_BYTE,&pixel); /* resolves the entry; no device read */
    assert(w32_glGetError()==GL_INVALID_VALUE);
    glfast_fans(1);
    unsigned long before=glfast_tid_calls;
    glfast_fail_read=1;
    w32_glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
    glfast_fail_read=0;
    assert(glfast_tid_calls==before); /* the failing call was lock-free */
    struct cm_cost cost=glfast_cost(glfast_cm()); assert(cost.error==-5);
    assert(w32_glGetError()==GL_INVALID_OPERATION);
    puts("PASS fx-glfast device error inside a lock-free call: GL_INVALID_OPERATION at the next glGetError");
    fflush(stdout); _exit(0);
}
/* ExitProcess terminated a thread inside its lock-free call (here: it never
 * returns from a request). The exit thread's DLL detach still gets in, and
 * the half-updated context is treated like a dead lock owner's. */
static void *glfast_doomed(void *p) {
    assert(wglMakeCurrent(model.dc,(HGLRC)(uintptr_t)p));
    glfast_scene(glfast_image); w32_glViewport(0,0,640,480); glfast_fans(4);
    glfast_park_tid=(int)syscall(SYS_gettid);
    for(;;) glfast_fans(100);
    return 0;
}
static void glfast_exit(HGLRC rc) {
    extern BOOL W32API GlDllMain(void *,DWORD,void *);
    HGLRC peer=wglCreateContext(model.dc); assert(peer && wglShareLists(rc,peer));
    assert(!sem_init(&glfast_parked,0,0));
    pthread_t doomed; assert(!pthread_create(&doomed,0,glfast_doomed,(void *)(uintptr_t)peer));
    assert(!sem_wait(&glfast_parked));
    glfast_exit_tid=(int)syscall(SYS_gettid);
    assert(wglGetCurrentContext()==rc);          /* admitted past the parked call */
    assert(GlDllMain(0,0,(void *)1)==1);         /* ExitProcess detach: no wait, nothing freed */
    assert(wglMakeCurrent(0,0));
    puts("PASS fx-glfast ExitProcess with a thread terminated inside a lock-free call: the exit thread's GL calls and the DLL detach return");
    fflush(stdout); _exit(0);
}
static void glfast_case(const char *name,HGLRC rc) {
    glfast_services_on();
    glfast_image=q3_image(64,64,GL_RGB,0,0xff8090a0u);
    if(!strcmp(name,"error")) glfast_error();
    if(!strcmp(name,"exit")) glfast_exit(rc);
    assert(!strcmp(name,"threads"));
    void (*draw)(struct mock *,uint32_t,const uint32_t *,unsigned,unsigned)=model.gpu.on_draw;
    model.gpu.on_draw=glfast_draw;
    glfast_single(rc);
    glfast_threads(rc);
    glfast_single(rc); /* armed again after the other threads left */
    model.gpu.on_draw=draw;
    w32_glDeleteTextures(1,&glfast_image);
    w32_glMatrixMode(GL_PROJECTION);w32_glLoadIdentity();w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();
    glfast_services_off();
}
#endif
