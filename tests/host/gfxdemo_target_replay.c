/* fx-gldemo: actual window scene preparation on a qualified fake Savage.
 * The GPU and software renderers, copied transport and kernel are production
 * code. Benchmark mode also runs on the old application for comparison.
 * SPDX-License-Identifier: MIT */
#include "../../apps/gfxdemo/gfxdemo.h"
#include "../../apps/gfxdemo/fps.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void gl_native_setup(int qualified);
void gl_native_teardown(void);
unsigned gl_native_reads(void), gl_native_uploads(void), gl_native_exchanges(void);
unsigned gl_native_draws(void), gl_native_writes(void);
void gl_native_lease(unsigned token,unsigned generation);
unsigned gl_native_copies(void), gl_native_gpu_presents(void), gl_native_cpu_presents(void);
void gl_native_window(unsigned handle,int x,int y,unsigned count,const int32_t (*boxes)[4]);
unsigned gl_native_window_swaps(void);
uint32_t gl_native_window_pixel(unsigned x,unsigned y);

enum { WIDTH=672, HEIGHT=670, FRAMES=6 };
static const char *const names[]={"cube-flat","cube-gouraud","tiles"};
static uint32_t automatic[GFX_MAX_W*GFX_MAX_H];
static uint64_t now(void)
{
    struct timespec t;
    assert(!clock_gettime(CLOCK_MONOTONIC,&t));
    return (uint64_t)t.tv_sec*1000000000ull+(unsigned)t.tv_nsec;
}
static void frame(struct gfx_app *a,unsigned n)
{
    a->elapsed_ns=1234567890ull+(uint64_t)n*400000000ull;
    if (n&1) {
        gfx_prepare_scene(a,a->ui->canvas.pixels,WIDTH);
        gfx_submit_scene(a,a->ui->canvas.pixels,WIDTH);
    } else gfx_update_scene(a);
    assert(!a->scene.error && a->scene_ready);
}
static void replay(const uint32_t *portrait,unsigned scene,unsigned policy,int native,int benchmark)
{
    struct gfx_app *a=calloc(1,sizeof(*a)); assert(a);
    struct du_ui *ui=calloc(1,sizeof(*ui)); assert(ui);
    uint32_t *pixels=calloc(WIDTH*HEIGHT,4); assert(pixels);
    ui->canvas=(struct du_canvas){.pixels=pixels,.width=WIDTH,.height=HEIGHT,.clip={0,0,WIDTH,HEIGHT}};
    a->ui=ui; a->portrait=portrait; a->page=scene==2 ? 2 : 1;
    a->gouraud=scene==1; a->native_resolution=native; a->backend=policy;
    assert(!ciuki_gl_set_backend(policy));
    unsigned initial_exchanges=gl_native_exchanges(),initial_writes=gl_native_writes();
    frame(a,0); /* Exclude context/texture setup and initial frame. */
    if (!benchmark && policy==CIUKI_GL_BACKEND_AUTO)
        assert(gl_native_exchanges()==initial_exchanges && gl_native_writes()==initial_writes);
    unsigned reads=gl_native_reads(),uploads=gl_native_uploads(),exchanges=gl_native_exchanges();
    unsigned draws=gl_native_draws(),writes=gl_native_writes();
    uint64_t samples[FRAMES],total=0;
    for (unsigned n=0;n<FRAMES;n++) {
        uint64_t start=now(); frame(a,n+1); samples[n]=now()-start; total+=samples[n];
    }
    qsort(samples,FRAMES,sizeof(*samples),gfx_fps_compare);
    reads=gl_native_reads()-reads; uploads=gl_native_uploads()-uploads;
    exchanges=gl_native_exchanges()-exchanges; draws=gl_native_draws()-draws;
    writes=gl_native_writes()-writes;
    printf("GL_DEMO_TARGET scene=%s policy=%u source=%ux%u frames=%u frame_us=%llu p95_us=%llu "
        "reads=%u uploads=%u exchanges=%u gpu_draws=%u writes=%u\n",names[scene],policy,
        a->scene.width,a->scene.height,FRAMES,(unsigned long long)(total/FRAMES/1000),
        (unsigned long long)(samples[FRAMES-1]/1000),reads,uploads,exchanges,draws,writes);
    if (!benchmark) {
        if (policy==CIUKI_GL_BACKEND_HARDWARE) {
            assert(reads==FRAMES*2 && draws && a->gl.hardware_frames==FRAMES+1);
        } else {
            assert(!reads && !uploads && !exchanges && !draws && !writes);
            assert(a->gl.backend==CIUKI_GL_BACKEND_SOFTWARE && a->gl.software_frames==FRAMES+1);
            if (policy==CIUKI_GL_BACKEND_AUTO)
                memcpy(automatic,a->scene.pixels,a->scene.width*a->scene.height*4);
            else assert(!memcmp(automatic,a->scene.pixels,a->scene.width*a->scene.height*4));
        }
    }
    ciuki_gl_close();
    free(pixels); free(ui); free(a);
}
static void transitions(const uint32_t *portrait)
{
    struct gfx_app *a=calloc(1,sizeof(*a)); assert(a);
    struct du_ui *ui=calloc(1,sizeof(*ui)); assert(ui);
    uint32_t *pixels=calloc(WIDTH*HEIGHT,4); assert(pixels);
    ui->canvas=(struct du_canvas){.pixels=pixels,.width=WIDTH,.height=HEIGHT,.clip={0,0,WIDTH,HEIGHT}};
    a->ui=ui; a->portrait=portrait; a->page=1; a->native_resolution=1;
    assert(!ciuki_gl_set_backend(CIUKI_GL_BACKEND_AUTO));
    unsigned exchanges=gl_native_exchanges(),reads=gl_native_reads();
    frame(a,0);
    a->full_state=GFX_FULL_REQUESTED; frame(a,1);
    assert(gl_native_exchanges()==exchanges && a->gl.policy==CIUKI_GL_BACKEND_SOFTWARE);
    a->full_state=GFX_FULL_ACTIVE;
    gfx_apply_backend(a);
    struct ciuki_gl_lease lease={.token=1234,.generation=42,.width=640,.height=480,.bpp=32,.pitch=640*4};
    gl_native_lease(1234,42);
    uint32_t *target=malloc(640*480*4); assert(target);
    a->scene.target=target; a->scene.lease=&lease;
    unsigned copies=gl_native_copies(),presents=gl_native_gpu_presents();
    for (unsigned n=0;n<3;n++) {
        if (n==2) gfx_sprites(&a->scene,1234567890ull,portrait);
        else gfx_cube(&a->scene,1234567890ull,portrait,(int)n);
        assert(!a->scene.error && a->scene.presented==1);
    }
    assert(gl_native_gpu_presents()==presents+3 && gl_native_copies()==copies+3 && gl_native_reads()==reads);
    /* The runtime frees the leased target before returning to its window. */
    free(target); a->scene.target=NULL; a->scene.lease=NULL; a->full_state=GFX_WINDOWED;
    exchanges=gl_native_exchanges(); frame(a,2); gfx_gl_status(a);
    assert(gl_native_reads()==reads && a->gl.policy==CIUKI_GL_BACKEND_SOFTWARE && !a->gl.hardware_failed);
    /* Closing the GPU session at the transition is allowed once; subsequent
     * window frames must not query, upload or download anything. */
    assert(gl_native_exchanges()>exchanges);
    exchanges=gl_native_exchanges(); frame(a,3); assert(gl_native_exchanges()==exchanges);
    /* The explicit Software choice is also retained in full screen. */
    a->backend=CIUKI_GL_BACKEND_SOFTWARE; a->full_state=GFX_FULL_ACTIVE; gfx_apply_backend(a);
    a->scene.lease=&lease;
    unsigned cpu=gl_native_cpu_presents(); exchanges=gl_native_exchanges();
    gfx_cube(&a->scene,1234567890ull,portrait,0);
    assert(!a->scene.error && !a->scene.presented && gl_native_cpu_presents()==cpu+1 && gl_native_exchanges()==exchanges);
    ciuki_gl_close(); free(pixels); free(ui); free(a);
    puts("PASS demo target transitions: pending lease stays in RAM; active lease has one provider copy/frame and zero attachment reads; freed lease target returns to software; explicit Software lease stays on CPU");
}
/* fx-glwindow: a window region the desktop gave to the GPU. Automatic
 * renders there in hardware and the frame reaches the screen through the
 * windowed swap, without the colour+depth download of the RAM path. */
static void window_swap(const uint32_t *portrait)
{
    struct gfx_app *a=calloc(1,sizeof(*a)); assert(a);
    struct du_ui *ui=calloc(1,sizeof(*ui)); assert(ui);
    uint32_t *pixels=calloc(WIDTH*HEIGHT,4); assert(pixels);
    ui->canvas=(struct du_canvas){.pixels=pixels,.width=WIDTH,.height=HEIGHT,.clip={0,0,WIDTH,HEIGHT}};
    a->ui=ui; a->portrait=portrait; a->page=1; a->native_resolution=1; a->backend=CIUKI_GL_BACKEND_AUTO;
    assert(!ciuki_gl_set_backend(CIUKI_GL_BACKEND_AUTO));
    frame(a,0);
    assert(gfx_gpu_eligible(a) && a->scene.width==640 && a->scene.height==480);
    /* Granted: the region at (100,50) with its lower right part covered. */
    static const int32_t boxes[2][4]={{100,50,420,530},{420,50,740,170}};
    gl_native_window(5,100,50,2,boxes);
    a->gpu_window=1;
    struct ciuki_gl_window w={.size=sizeof(w),.handle=5,.generation=42};
    unsigned reads=gl_native_reads(),swaps=gl_native_window_swaps(),uploads=gl_native_uploads();
    for (unsigned n=0;n<3;n++) {
        a->elapsed_ns=1234567890ull+(uint64_t)n*400000000ull;
        gfx_render_gpu(a,&w);
        assert(!a->scene.error && a->scene.presented==1 && w.boxes==2 && w.width==640 && w.height==480);
    }
    gfx_gl_status(a);
    assert(gl_native_window_swaps()==swaps+3 && gl_native_reads()==reads && gl_native_uploads()==uploads);
    assert(a->gl.backend==CIUKI_GL_BACKEND_HARDWARE && a->gl.hardware_presents>=3 && !strcmp(gfx_present_name(a),"gpu-window"));
    /* The swapped pixels are the frame, inside the boxes only. */
    ciuki_gl_finish();
    for (unsigned y=50;y<530;y+=7) for (unsigned x=100;x<740;x+=5) {
        int inside=(x<420) || (y<170);
        uint32_t got=gl_native_window_pixel(x,y);
        if (inside) assert(got==a->scene.pixels[(y-50)*640+(x-100)]);
        else assert(got==0);
    }
    assert(!gl_native_window_pixel(99,50) && !gl_native_window_pixel(100,49) && !gl_native_window_pixel(740,60));
    /* The desktop withdrew the drawable: the swap fails, the frame completes in RAM. */
    gl_native_window(0,0,0,0,boxes);
    gfx_render_gpu(a,&w);
    assert(a->scene.presented==-EACCES && gl_native_window_swaps()==swaps+3);
    /* Back to RAM composition: Automatic renders on the CPU again. */
    a->gpu_window=0; frame(a,4); gfx_gl_status(a);
    assert(a->gl.policy==CIUKI_GL_BACKEND_SOFTWARE && strcmp(gfx_present_name(a),"gpu-window"));
    ciuki_gl_close(); free(pixels); free(ui); free(a);
    puts("PASS demo GPU window: a granted region renders in hardware under Automatic and swaps through PRESENT_WINDOW with zero attachment reads; the swapped pixels are the frame, inside the boxes only; a withdrawn drawable refuses and the window returns to software");
}
int main(int argc,char **argv)
{
    assert(argc==2 || (argc==3 && !strcmp(argv[2],"--benchmark")));
    setvbuf(stdout,NULL,_IONBF,0);
    uint32_t *portrait=malloc(256*256*4); assert(portrait);
    FILE *f=fopen(argv[1],"rb"); assert(f && fread(portrait,4,256*256,f)==256*256 && !fclose(f));
    gl_native_setup(2);
    for (int native=0;native<=1;native++) for (unsigned scene=0;scene<3;scene++)
        for (unsigned policy=0;policy<3;policy++) replay(portrait,scene,policy,native,argc==3);
    if (argc==2) { transitions(portrait); window_swap(portrait); }
    gl_native_teardown();
    free(portrait);
    if (argc==2) puts("PASS demo automatic RAM target: zero render3d exchanges; explicit Hardware and Software honoured at 320x240 and 640x480");
    return 0;
}
