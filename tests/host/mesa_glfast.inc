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
/* The module hooks mesa_wgl_d3dtests.inc falls back to (fx-d3dtests,
 * 0ae72e49e). The benchmarks offer no board module: no load succeeds, as
 * when opengl32's weak gl_test_module_* hooks were left undefined here. */
static void *glfast_module_load(const char *name) { (void)name; return 0; }
static void *glfast_module_symbol(void *m,const char *name) { (void)m;(void)name; return 0; }
static void glfast_module_free(void *m) { (void)m; }
#else
#include "sdk/win32/opengl32/fast.h"
#include <time.h>
/* The calling thread's fast-call record. test_glfast.py --bridge PATH builds
 * these cases against the bridge of round 1 (0a6caafed), where the thread
 * kept a pointer to its context slot's record: the round 2 cases fail
 * there. */
#ifdef GL_FAST_RECORDS
#define GLFAST_MINE() gl_fast_mine()
#define GLFAST_FORGE(record) (gl_fast_thread=(uintptr_t)((record)-gl_fast_records)+1)
#define GLFAST_TOKEN_DROPPED() (!gl_fast_thread)
#else
#define GLFAST_MINE() gl_fast_thread
#define GLFAST_FORGE(record) (gl_fast_thread=(record))
#define GLFAST_TOKEN_DROPPED() (!gl_fast_thread)
#endif
static _Thread_local HGLRC glfast_expected; /* this thread's current context, asked from inside Mesa */
static unsigned long glfast_nested;       /* answers given inside a fast call */
static int glfast_park_tid;               /* the thread that never returns from its fast call */
static sem_t glfast_parked;
static int glfast_hold_tid;               /* the thread whose next fast call pauses inside Mesa */
static int glfast_held;                   /* it is paused there now */
static sem_t glfast_step[2];              /* [0] wakes the second thread, [1] the first */
static void glfast_exchange(const struct ciuki_w32_render3d_args *a) {
    /* A Mesa callback that enters the bridge's lock: it nests, as it did
     * when every call held the lock, also while another thread waits to
     * revoke the caller. */
    if(glfast_expected) {
        assert(wglGetCurrentContext()==glfast_expected);
        if(GLFAST_MINE() && GLFAST_MINE()->inside) __atomic_fetch_add(&glfast_nested,1,__ATOMIC_RELAXED);
    }
    if(glfast_hold_tid && (int)syscall(SYS_gettid)==glfast_hold_tid && GLFAST_MINE() && GLFAST_MINE()->inside &&
       (a->kind==CIUKI_DRM_CONTROL || a->kind==CIUKI_DRM_CONTROL_REF)) {
        glfast_hold_tid=0;
        __atomic_store_n(&glfast_held,1,__ATOMIC_RELEASE);
        assert(!sem_post(&glfast_step[0]));
        struct timespec pause_for={0,300*1000*1000}; nanosleep(&pause_for,0);
        __atomic_store_n(&glfast_held,0,__ATOMIC_RELEASE);
    }
    if(glfast_park_tid && (int)syscall(SYS_gettid)==glfast_park_tid &&
       (a->kind==CIUKI_DRM_CONTROL || a->kind==CIUKI_DRM_CONTROL_REF)) {
        assert(GLFAST_MINE() && GLFAST_MINE()->inside); /* a lock-free call, not a locked one */
        assert(!sem_post(&glfast_parked));
        for(;;) pause();
    }
}
#endif
static struct w32_services glfast_services,glfast_host_services;
extern const struct w32_services *test_services_override;
/* Round 2: the wake system calls the calling thread makes, and the bridge's
 * "[gl] fast-call unwound" records. */
static _Thread_local unsigned long glfast_wakes;
static unsigned long glfast_unwound_records;
static char glfast_unwound_last[96];
static void glfast_wake_word(void *opaque,volatile uint32_t *word) { glfast_wakes++; glfast_host_services.wake_word(opaque,word); }
static void glfast_diagnostic(void *opaque,const char *level,const char *module,const char *line) {
    if(!strncmp(line,"[gl] fast-call unwound",22)) { glfast_unwound_records++; snprintf(glfast_unwound_last,sizeof(glfast_unwound_last),"%s",line); }
    if(glfast_host_services.diagnostic) glfast_host_services.diagnostic(opaque,level,module,line);
}
static void glfast_services_on(void) {
    test_services_override=0;
    glfast_services=glfast_host_services=*w32_get_services();
    glfast_services.thread_id=glfast_tid;
    glfast_services.process_exit=glfast_process_exit;
    glfast_services.wake_word=glfast_wake_word;
    glfast_services.diagnostic=glfast_diagnostic;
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
    /* Round 2 (F6): WineD3D's checkGLcall asks glGetError after its GL calls.
     * One state call followed by glGetError, and the same state call alone. */
    double checked[2]={0,0};
    for(unsigned mode=0;mode<2;mode++) {
        uint64_t best=~0ull;
        for(unsigned frame=0;frame<frames;frame++) {
            uint64_t start=cpu_ns(),control=control_cpu_ns;
            for(unsigned i=0;i<calls;i++) { w32_glColor4f(1,(float)(i&1),1,1); if(!mode) (void)w32_glGetError(); }
            uint64_t elapsed=cpu_ns()-start-(control_cpu_ns-control);
            if(frame && elapsed<best) best=elapsed;
        }
        checked[mode]=(double)best/calls;
    }
    glfast_services_off();
    assert(!w32_glGetError());
    printf("GLFAST_BENCH calls_per_frame=%u host_ns_per_call_bridge=%.1f host_ns_per_call_mesa=%.1f host_ns_per_call_bridge_overhead=%.1f "
           "host_ns_per_checked_call=%.1f host_ns_per_unchecked_call=%.1f\n",
        calls,ns[0],ns[1],ns[0]-ns[1],checked[0],checked[1]);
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
    /* Round 2 (F6): glGetError takes the lock and leaves the thread armed:
     * the calls that follow a checked call are lock-free again. */
    before=glfast_tid_calls;
    assert(w32_glGetError()==GL_NO_ERROR);
    assert(glfast_tid_calls>before);
    before=glfast_tid_calls;
    glfast_fans(10);
    if(glfast_tid_calls!=before) { fprintf(stderr,"glfast: %lu thread-id service calls after glGetError: the thread was not left armed\n",glfast_tid_calls-before); abort(); }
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
    assert(glfast_polygons(glfast_vertices,4+1000+10+100+10+100));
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
    assert(!glfast_unwound_records); /* a locked call from inside a fast call is not taken for an unwound one */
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
/* ---- round 2 (docs/directives/fx-glfast.md "Round 2"; the independent review's findings) ---- */
/* F5. A thread revoked between two of its calls takes the locked path at its
 * next call without having published "inside": there is nothing to undo and
 * nobody to wake (round 1 made one wake system call here). */
static void *glfast_once(void *p) { (void)p; assert(!wglGetCurrentContext()); return 0; }
static void glfast_revoked(void) {
    glfast_scene(glfast_image); glfast_fans(4);
    assert(GLFAST_MINE() && GLFAST_MINE()->table);
    pthread_t other; assert(!pthread_create(&other,0,glfast_once,0) && !pthread_join(other,0));
    assert(GLFAST_MINE() && !GLFAST_MINE()->table && !GLFAST_MINE()->inside);
    unsigned long wakes=glfast_wakes,before=glfast_tid_calls;
    w32_glColor4f(1,1,1,1);
    assert(glfast_tid_calls>before);   /* the locked path */
    if(glfast_wakes!=wakes) { fprintf(stderr,"glfast: %lu wake system calls by a thread revoked between calls\n",glfast_wakes-wakes); abort(); }
    before=glfast_tid_calls; glfast_fans(10); assert(glfast_tid_calls==before); /* armed again */
    assert(w32_glGetError()==GL_NO_ERROR);
    puts("PASS fx-glfast round 2 F5: a thread revoked between calls takes the lock without a wake system call and arms again");
}
/* F2. A 3D add-in board's module beside the primary adapter's (module.c:
 * one module per adapter, the boundary calls go to the active one). */
extern int gl_module_select_voodoo(uint32_t device);
extern void gl_module_release_voodoo(void);
extern void gl_module_use_board(int on);
extern int gl_module_board_active(void);
static int glfast_board_offered;
static unsigned long glfast_board_resolved,glfast_board_calls;
static void glfast_board_noop(void) {}
static void glfast_board_unused(void) { abort(); }
static int glfast_board_current(struct cm_context *c) { (void)c; return 1; }
static void glfast_board_blend(float r,float g,float b,float a) { (void)r;(void)g;(void)b;(void)a; glfast_board_calls++; }
static void glfast_board_width(float w) { (void)w; glfast_board_calls++; }
static void *glfast_board_proc(const char *name) { (void)name; glfast_board_resolved++; return (void *)glfast_board_blend; }
static void *glfast_module_load(const char *name) { return glfast_board_offered && !strcmp(name,"ciukigl-voodoo2.dll") ? &glfast_board_offered : 0; }
static void *glfast_module_symbol(void *m,const char *name) {
    assert(m==&glfast_board_offered);
    if(!strcmp(name,"cm_platform_initialize") || !strcmp(name,"cm_platform_shutdown")) return (void *)glfast_board_noop;
    if(!strcmp(name,"cm_make_current")) return (void *)glfast_board_current;
    if(!strcmp(name,"cm_get_proc")) return (void *)glfast_board_proc;
    return !strncmp(name,"cm_",3) && strcmp(name,"cm_flipped") ? (void *)glfast_board_unused : 0;
}
static void glfast_module_free(void *m) { assert(m==&glfast_board_offered); }
static void glfast_module(void) {
    glfast_scene(glfast_image); glfast_fans(4);
    void (W32API *blend_color)(float,float,float,float)=wglGetProcAddress("glBlendColor"); assert(blend_color);
    w32_glLineWidth(1);
    void **entries=gl_fast_entries(0); assert(entries);
    void *width=entries[ID_glLineWidth]; assert(width);
    glfast_board_offered=1; assert(gl_module_select_voodoo(2)==1);
    /* The last lock holder served a context of the board: the boundary is on its module. */
    gl_lock(); gl_module_use_board(1); assert(gl_module_board_active()); gl_unlock(0);
    /* A wglGetProcAddress procedure's first call on a primary-adapter context
     * resolves and runs in that context's module (the generated thunk's
     * cm_get_proc is gl_mesa_current_proc, which selects it first): the
     * review's F2 scenario does not occur. */
    blend_color(.25f,.5f,.75f,1);
    float color[4]={0,0,0,0}; w32_glGetFloatv(0x8005 /* GL_BLEND_COLOR */,color);
    assert(!glfast_board_resolved && !glfast_board_calls && !gl_module_board_active());
    assert(color[0]==.25f && color[1]==.5f && color[2]==.75f && color[3]==1);
    /* The refusal: an entry point offered while the boundary is on another
     * module than the context's is neither kept nor armed. */
    gl_lock(); gl_module_use_board(1);
    gl_fast_arm(gl_current(),ID_glLineWidth,(void *)glfast_board_width);
    void *kept=entries[ID_glLineWidth]; struct gl_fast *mine=GLFAST_MINE(); int armed=mine && mine->table;
    entries[ID_glLineWidth]=width;
    gl_module_use_board(0); gl_unlock(0);
    if(kept!=width || armed) { fprintf(stderr,"glfast: an entry point of another module was %s\n",kept!=width?"kept in the context's table":"armed"); abort(); }
    w32_glLineWidth(1); blend_color(0,0,0,0);
    assert(!glfast_board_calls);
    gl_module_release_voodoo(); glfast_board_offered=0;
    unsigned long before=glfast_tid_calls; glfast_fans(10); assert(glfast_tid_calls==before);
    assert(w32_glGetError()==GL_NO_ERROR);
    puts("PASS fx-glfast round 2 F2: a procedure's first call resolves in its context's module; an entry point resolved on another module is neither kept nor armed");
}
/* F4. A fault that the program's own handler unwinds out of a fast call:
 * here the thread's entry for glLineWidth is a function that never returns
 * to Mesa's caller (longjmp to a frame above the call, as an exception
 * handler resumes above the faulting frame). The compiler's own
 * setjmp/longjmp: the C library's are intercepted by ThreadSanitizer, whose
 * interceptor fails on this host ("can't find longjmp buf", also in a
 * six-line program; clang 23.1.5, glibc of 2026-12). */
static void *glfast_resume[5];
#if defined(__has_feature) && __has_feature(address_sanitizer)
extern void __asan_handle_no_return(void);
#define GLFAST_NO_RETURN() __asan_handle_no_return()
#else
#define GLFAST_NO_RETURN() ((void)0)
#endif
static unsigned long glfast_lost;
static void glfast_faulting(float width) {
    (void)width;
    assert(GLFAST_MINE() && GLFAST_MINE()->inside);
    glfast_lost++;
    GLFAST_NO_RETURN();
    __builtin_longjmp(glfast_resume,1);
}
static volatile unsigned glfast_depth_sink;
__attribute__((noinline)) static int glfast_lose(unsigned depth) {   /* the call, DEPTH frames below the caller */
    if(depth) { int r=glfast_lose(depth-1); glfast_depth_sink+=depth; return r; }
    if(__builtin_setjmp(glfast_resume)) return 1;
    w32_glLineWidth(1);
    return 0;
}
__attribute__((noinline)) static void glfast_below(unsigned depth) { /* a GL call DEPTH frames below the caller */
    if(depth) { glfast_below(depth-1); glfast_depth_sink+=depth; return; }
    w32_glLineWidth(1);
}
static void glfast_unwind(void) {
    glfast_scene(glfast_image); glfast_fans(4);
    w32_glLineWidth(1);
    void **entries=gl_fast_entries(0); assert(entries);
    void *width=entries[ID_glLineWidth]; assert(width);
    for(unsigned round=1;round<=4;round++) {
        glfast_fans(1);
        struct gl_fast *mine=GLFAST_MINE(); assert(mine && mine->table && !mine->inside);
        entries[ID_glLineWidth]=(void *)glfast_faulting;
        unsigned long lost=glfast_lost;
        assert(glfast_lose(16)==1 && glfast_lost==lost+1);
        entries[ID_glLineWidth]=width;
        assert(mine->inside);                      /* the mark the lost call left */
        unsigned long records=glfast_unwound_records;
        /* A call from a frame below the lost one cannot be told from a call
         * made inside it: it runs as such a call does, and nothing is recovered yet. */
        glfast_below(4096);
        assert(mine->inside && glfast_unwound_records==records);
        /* The first call at or above the lost call's frame takes the mark back. */
        w32_glLineWidth(1);
        if(mine->inside) { fputs("glfast: the thread is still marked inside the call it was unwound from\n",stderr); abort(); }
        glfast_fans(1);                            /* the lock holder that follows writes the record */
        unsigned long expected=records+(round==3?0:1); /* rate limit: the 1st, 2nd, 4th... */
        if(glfast_unwound_records!=expected) { fprintf(stderr,"glfast: %lu unwound records after %u unwound calls\n",glfast_unwound_records,round); abort(); }
        unsigned long before=glfast_tid_calls; glfast_fans(100); assert(glfast_tid_calls==before); /* armed again */
        /* Another thread's GL call returns (round 1: it waited for good). */
        pthread_t other; assert(!pthread_create(&other,0,glfast_once,0) && !pthread_join(other,0));
    }
    assert(glfast_unwound_records==3 && !strcmp(glfast_unwound_last,"[gl] fast-call unwound count=4\n"));
    assert(w32_glGetError()==GL_NO_ERROR);
    puts("PASS fx-glfast round 2 F4: after a fault unwound out of a fast call the thread takes its mark back at its next call at or above that frame, "
         "arms again, other threads get in, records at the 1st, 2nd and 4th");
}
/* F3. What a thread finds in its TEB never makes another thread's record its
 * own. (a) The review's case: FreeLibrary's detach deletes a context that is
 * current on another thread, the image stays, and the freed slot's next
 * context is armed by a different thread. (b) A token that names a record
 * another thread holds, as a previous load of the DLL can leave one. */
static struct gl_fast *glfast_main_record;
static void *glfast_stale_thread(void *p) {
    assert(wglMakeCurrent(model.dc,(HGLRC)(uintptr_t)p));
    glfast_scene(glfast_image); w32_glViewport(0,0,640,480); glfast_fans(4);
    assert(GLFAST_MINE() && GLFAST_MINE()->table);
    assert(!sem_post(&glfast_step[1]) && !sem_wait(&glfast_step[0]));
    /* (a) This thread's context is gone and the first thread is armed on the slot it had. */
    struct gl_fast *mine=GLFAST_MINE();
    if(mine && mine->table) { fputs("glfast: a thread whose context was deleted is armed on another thread's record\n",stderr); abort(); }
    unsigned long before=glfast_tid_calls;
    glfast_fans(1);                                 /* no current context: the locked path, nothing reaches Mesa */
    assert(glfast_tid_calls>before && !wglGetCurrentContext());
    assert(!sem_post(&glfast_step[1]) && !sem_wait(&glfast_step[0]));
    assert(__atomic_load_n(&glfast_held,__ATOMIC_ACQUIRE));   /* the first thread is inside a fast call */
    assert(!wglGetCurrentContext());                /* the lock waits for it */
    if(__atomic_load_n(&glfast_held,__ATOMIC_ACQUIRE)) { fputs("glfast: a lock was taken while another thread was inside its fast call (a)\n",stderr); abort(); }
    assert(!sem_post(&glfast_step[1]) && !sem_wait(&glfast_step[0]));
    /* (b) The first thread is armed and between calls. */
    GLFAST_FORGE(glfast_main_record);
    struct gl_fast *record=0;
    if(gl_fast_enter(ID_glVertex3f,&record)) { fputs("glfast: a token naming another thread's record entered a fast call\n",stderr); abort(); }
    assert(!__atomic_load_n(&glfast_main_record->inside,__ATOMIC_ACQUIRE)); /* and left no mark in it */
    assert(!sem_post(&glfast_step[1]) && !sem_wait(&glfast_step[0]));
    assert(__atomic_load_n(&glfast_held,__ATOMIC_ACQUIRE));
    assert(!wglGetCurrentContext());
    if(__atomic_load_n(&glfast_held,__ATOMIC_ACQUIRE)) { fputs("glfast: a lock was taken while another thread was inside its fast call (b)\n",stderr); abort(); }
    assert(GLFAST_TOKEN_DROPPED());
    assert(!sem_post(&glfast_step[1]));
    return 0;
}
static void glfast_hold_one_call(void) {
    glfast_hold_tid=(int)syscall(SYS_gettid);
    while(glfast_hold_tid) glfast_fans(100);
}
static void glfast_stale(HGLRC rc) {
    extern BOOL W32API GlDllMain(void *,DWORD,void *);
    HGLRC peer=wglCreateContext(model.dc); assert(peer && wglShareLists(rc,peer));
    assert(!sem_init(&glfast_step[0],0,0) && !sem_init(&glfast_step[1],0,0));
    pthread_t other; assert(!pthread_create(&other,0,glfast_stale_thread,(void *)(uintptr_t)peer));
    assert(!sem_wait(&glfast_step[1]));
    assert(wglGetCurrentContext()==rc);              /* revokes the other thread; only it can clear its TEB */
    assert(GlDllMain(0,0,0)==1);                     /* FreeLibrary: every context deleted, also the other thread's */
    HGLRC fresh[2];
    for(unsigned i=0;i<2;i++) { fresh[i]=wglCreateContext(model.dc); assert(fresh[i]); }
    assert(((uintptr_t)fresh[1]&15)==((uintptr_t)peer&15)); /* the slot the other thread's context had */
    assert(wglMakeCurrent(model.dc,fresh[1]));
    glfast_image=q3_image(64,64,GL_RGB,0,0xff8090a0u);
    glfast_scene(glfast_image); w32_glViewport(0,0,640,480); glfast_fans(4);
    assert(GLFAST_MINE() && GLFAST_MINE()->table);
    assert(!sem_post(&glfast_step[0]) && !sem_wait(&glfast_step[1]));
    glfast_hold_one_call();
    assert(!sem_wait(&glfast_step[1]));
    glfast_fans(4);
    glfast_main_record=GLFAST_MINE(); assert(glfast_main_record && glfast_main_record->table && !glfast_main_record->inside);
    assert(!sem_post(&glfast_step[0]) && !sem_wait(&glfast_step[1]));
    unsigned long before=glfast_tid_calls; glfast_fans(10); assert(glfast_tid_calls==before); /* still armed */
    glfast_hold_one_call();
    assert(!sem_wait(&glfast_step[1]) && !pthread_join(other,0));
    glfast_fans(10);
    assert(w32_glGetError()==GL_NO_ERROR && !glfast_unwound_records && !model.gpu.rejected);
    puts("PASS fx-glfast round 2 F3: a thread whose context FreeLibrary's detach deleted, and a thread whose TEB names another thread's record, "
         "enter no fast call, leave no mark and wait for the thread that is inside one");
    fflush(stdout); _exit(0);
}
#ifdef GL_FAST_UNIPROCESSOR
#include <sched.h>
#endif
static void glfast_case(const char *name,HGLRC rc) {
#ifdef GL_FAST_UNIPROCESSOR
    /* fx-hlfps3: the plain marks are the uniprocessor handshake (fast.h
     * gl_fast_mark). The process is pinned to one CPU before any of the
     * case's threads exists (they inherit the mask), as CiukiOS has one. */
    if(getenv("GLFAST_UP")) {
        cpu_set_t one;CPU_ZERO(&one);int cpu=sched_getcpu();assert(cpu>=0);CPU_SET(cpu,&one);
        assert(!sched_setaffinity(0,sizeof(one),&one));
        gl_fast_uniprocessor=1;
        printf("PASS fx-glfast uniprocessor marks (fx-hlfps3): case %s pinned to CPU %d, no locked exchange on the fast path\n",name,cpu);
    }
#endif
    glfast_services_on();
    glfast_image=q3_image(64,64,GL_RGB,0,0xff8090a0u);
    if(!strcmp(name,"error")) glfast_error();
    if(!strcmp(name,"exit")) glfast_exit(rc);
    if(!strcmp(name,"stale")) glfast_stale(rc);
    if(!strcmp(name,"revoked") || !strcmp(name,"module") || !strcmp(name,"unwind")) {
        if(name[0]=='r') glfast_revoked(); else if(name[0]=='m') glfast_module(); else glfast_unwind();
        w32_glDeleteTextures(1,&glfast_image);
        glfast_services_off();
        return;
    }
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
