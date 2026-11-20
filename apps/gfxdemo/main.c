/* SPDX-License-Identifier: MIT */
#include "gfxdemo.h"
#include "l10n.h"
#include "../desktop/rows.h"
#include "../accessories/acc.h"
#include "fps.h"
#include <ciuki/gl.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
/* The baseline YIELD syscall has no libc wrapper. */
extern uint32_t ciuki_syscall(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
struct runtime {
    struct du_ui ui;
    struct du_window window;
    struct gfx_app app;
    uint32_t *portrait;
    uint32_t serial,bench_serial,info_serial,system_serial;
    uint64_t next_info,next_bench;
    int bench_pending,scene_active;
    uint32_t frame_serial;
    uint64_t next_slot;
    uint64_t submitted_ns,submitted_render_ns,submitted_copy_ns;
    uint32_t timing_serial;
    unsigned benchmark_seconds,benchmark_page;
    int benchmark_started,benchmark_done,benchmark_error;
    struct gfx_fps fps;
    /* f7-14 full screen: the granted lease, the packed render target and
     * the next 60 Hz slot (uncapped in a full-screen benchmark). */
    struct ciuki_gl_lease lease;
    uint32_t *full_pixels;
    uint64_t next_full_ns;
    int full_uncapped;
    /* Requested and not released: a lease the desktop reactivates when the
     * window regains focus (after Alt+Tab) is taken again. */
    int full_wanted;
    uint64_t benchmark_software_frames;
    /* fx-glwindow: the scene viewport as a GPU window region (DESK_GPU_WINDOW).
     * gpu_state 0 none, 1 requested, 2 granted (frames swap on the GPU; the
     * desktop still shows its RAM copy), 3 swapping (the desktop publishes
     * the region's visible boxes to the kernel). gpu_off: refused or fell
     * back; not asked again until the policy changes. */
    int gpu_state, gpu_off;
    unsigned gpu_policy, gpu_cpu_frames;
    uint32_t gpu_serial;
    struct du_rect gpu_box;
    struct ciuki_gl_window gpu;
    uint64_t next_gpu_ns, gpu_requested_ns;
};
/* CPU frames a granted region tolerates before it is given back (the
 * provider's qualification can still be finishing after the grant). */
#define GFX_GPU_CPU_FRAMES 30u
/* Command-line choices beyond the original arguments() signature. */
static unsigned cli_backend=CIUKI_GL_BACKEND_AUTO;
static int cli_fullscreen;
static int arguments(int argc,char **argv,int *channel,int *test,unsigned *seconds,unsigned *page)
{
    char *filtered[16];int count=1;filtered[0]=argv[0];*seconds=0;*page=1;
    int have_scene=0;
    for (int i=1;i<argc;i++) {
        if (!strcmp(argv[i],"--benchmark")) {
            if (*seconds || ++i>=argc) return 2;
            char *end;long n=strtol(argv[i],&end,10);
            if (!argv[i][0] || *end || n<1 || n>60) return 2;
            *seconds=(unsigned)n;
        } else if (!strcmp(argv[i],"--backend")) {
            if (++i>=argc) return 2;
            if (!strcmp(argv[i],"auto")) cli_backend=CIUKI_GL_BACKEND_AUTO;
            else if (!strcmp(argv[i],"hardware")) cli_backend=CIUKI_GL_BACKEND_HARDWARE;
            else if (!strcmp(argv[i],"software")) cli_backend=CIUKI_GL_BACKEND_SOFTWARE;
            else return 2;
        } else if (!strcmp(argv[i],"--fullscreen")) {
            cli_fullscreen=1;
        } else if (!strcmp(argv[i],"--scene")) {
            if (have_scene || ++i>=argc) return 2;
            if (!strcmp(argv[i],"cube")) *page=1;
            else if (!strcmp(argv[i],"tiles")) *page=2;
            else return 2;
            have_scene=1;
        } else {
            if (count==16) return 2;
            filtered[count++]=argv[i];
        }
    }
    const char *path;
    int error=acc_args(count,filtered,"gfxdemo",channel,test,&path);
    return error || path ? 2 : 0;
}
static void benchmark_tick(struct runtime *r,uint64_t now)
{
    if (!r->benchmark_seconds || r->benchmark_done) return;
    /* A full-screen run needs the lease for its whole measurement. */
    if (cli_fullscreen==2 && r->app.full_state==GFX_WINDOWED) {
        printf("[gfxdemo] benchmark seconds=%u status=%s result=%d\n",r->benchmark_seconds,
            r->benchmark_started ? "fullscreen_ended" : "fullscreen_refused",r->app.full_error);
        fflush(stdout);r->benchmark_done=1;r->benchmark_error=1;return;
    }
    if (!r->benchmark_started) {
        /* A full-screen run measures from its first leased frame. */
        if (cli_fullscreen && r->app.full_state!=GFX_FULL_ACTIVE) return;
        /* fx-glwindow: a windowed run measures one path: from its first GPU
         * swap once the desktop granted the region, the RAM path otherwise. */
        if (!cli_fullscreen && r->gpu_state && r->gpu_state<3) return;
        gfx_fps_start(&r->fps,now,r->benchmark_seconds);r->benchmark_started=1;
        gfx_gl_status(&r->app);r->benchmark_software_frames=r->app.gl.software_frames;
    }
    if (now<r->fps.end) return;
    uint64_t elapsed=r->fps.end-r->fps.begin;
    uint64_t fps100=r->fps.frames*100000000000ull/elapsed;
    uint64_t p95=gfx_fps_p95(&r->fps);
    gfx_gl_status(&r->app);
    /* A required hardware backend must stay selected for every measured
     * frame (contract T2); a CPU frame fails that run. */
    uint64_t cpu=r->app.gl.software_frames-r->benchmark_software_frames;
    int hardware_lost=r->app.backend==CIUKI_GL_BACKEND_HARDWARE && (cpu || r->app.gl.backend!=CIUKI_GL_BACKEND_HARDWARE);
    int full=r->app.full_state==GFX_FULL_ACTIVE;
    printf("[gfxdemo] benchmark seconds=%u scene=%s source=%ux%u frames=%llu average_fps=%llu.%02llu frame_us=%llu p95_us=%llu status=%s "
        "backend=%s policy=%s gpu_frames=%llu cpu_frames=%llu refusals=%llu fallbacks=%llu present=%s pacing=%s\n",
        r->benchmark_seconds,r->app.page==1 ? "cube" : "tiles",full ? r->lease.width : r->app.scene.width,full ? r->lease.height : r->app.scene.height,
        (unsigned long long)r->fps.frames,(unsigned long long)(fps100/100),(unsigned long long)(fps100%100),
        (unsigned long long)(r->fps.frames ? elapsed/r->fps.frames/1000 : 0),
        (unsigned long long)(p95/1000),r->fps.overflow ? "overflow" : !r->fps.frames ? "no_frames" : hardware_lost ? "not_hardware" : "ok",
        r->app.gl.backend==CIUKI_GL_BACKEND_HARDWARE ? "hardware" : "software",gfx_backend_name(r->app.backend),
        (unsigned long long)r->app.gl.hardware_frames,(unsigned long long)r->app.gl.software_frames,
        (unsigned long long)r->app.gl.refusals,(unsigned long long)r->app.gl.fallbacks,gfx_present_name(&r->app),
        (full && r->full_uncapped) || (r->gpu_state==3 && r->benchmark_seconds) ? "uncapped" : "60hz-slots");
    fflush(stdout);r->benchmark_done=1;r->benchmark_error=r->fps.overflow || !r->fps.frames || hardware_lost;
}
/* DESK_LEASE: request (1) the common present lease for the focused window,
 * or release (0) it. Native resolution asks for the desktop's display size;
 * otherwise 320 x 240, which the kernel scales to the chosen mode. */
static int lease_request(struct runtime *r,unsigned on)
{
    struct ciuki_message m; desk_message(&m,DESK_LEASE,20);
    desk_put32(m.data+4,on);
    r->full_wanted=on!=0;
    if (on) {
        unsigned w=GFX_W,h=GFX_H;
        if (r->app.native_resolution) {
            w=r->app.have_info && r->app.display_w ? r->app.display_w : 640;
            h=r->app.have_info && r->app.display_h ? r->app.display_h : 480;
            if (w>GFX_FULL_MAX_W || h>GFX_FULL_MAX_H) { w=640;h=480; }
        }
        desk_put32(m.data+8,w); desk_put32(m.data+12,h); desk_put32(m.data+16,32);
    }
    return du_window_queue(&r->window,&m) ? -EIO : 0;
}
static void full_leave(struct runtime *r,int error)
{
    free(r->full_pixels); r->full_pixels=NULL;
    r->app.scene.target=NULL; r->app.scene.lease=NULL;
    r->lease=(struct ciuki_gl_lease){0};
    r->app.full_state=GFX_WINDOWED; r->app.full_error=error;
    r->app.full_width=r->app.full_height=0;
    /* The desktop repaints its composition; this window republishes its
     * whole surface and its windowed scene on the next turn. */
    r->ui.dirty=1; r->app.scene_ready=0; r->app.animation_due=1;
    r->app.frames=0; r->app.sample_begin=0;
}
static void lease_event(struct runtime *r,const struct desk_packet *p)
{
    if (p->flags==1 && (r->app.full_state!=GFX_WINDOWED || r->full_wanted)) {
        const struct desk_lease_tuple *t=&p->lease;
        if (t->surface.format!=CIUKI_PRESENT_XRGB8888 || t->surface.width>GFX_FULL_MAX_W || t->surface.height>GFX_FULL_MAX_H) {
            (void)lease_request(r,0); full_leave(r,-EOPNOTSUPP); return;
        }
        free(r->full_pixels);
        r->full_pixels=calloc((size_t)t->surface.width*t->surface.height,4);
        if (!r->full_pixels) { (void)lease_request(r,0); full_leave(r,-ENOMEM); return; }
        r->lease=(struct ciuki_gl_lease){t->token,t->generation,t->surface.width,t->surface.height,32,t->surface.pitch};
        r->app.full_state=GFX_FULL_ACTIVE; r->app.full_error=0;
        r->app.full_width=t->surface.width; r->app.full_height=t->surface.height;
        r->next_full_ns=du_now(); r->app.frames=0; r->app.sample_begin=0;
        printf("[gfxdemo] fullscreen=granted source=%ux%u native=%ux%ux%u scale=%u\n",t->surface.width,t->surface.height,
            t->native_width,t->native_height,t->native_bpp,t->scale);
        fflush(stdout);
    } else if (p->flags==0 || p->flags==3) {
        if (p->flags==0) r->full_wanted=0;
        if (r->app.full_state==GFX_WINDOWED) return;
        printf("[gfxdemo] fullscreen=%s result=%d\n",p->flags==3 ? "ended" : "refused",p->result);
        fflush(stdout);
        full_leave(r,p->flags==0 ? (p->result ? p->result : -EBUSY) : 0);
    }
}
/* One full-screen frame: render into the leased target and present it
 * (GPU copy on a qualified provider, CPU copy otherwise). */
static void full_frame(struct runtime *r,uint64_t now)
{
    struct gfx_app *a=&r->app; struct gfx_scene *s=&a->scene;
    unsigned w=s->width,h=s->height;
    s->target=r->full_pixels; s->lease=&r->lease; s->width=r->lease.width; s->height=r->lease.height;
    uint64_t begin=du_now();
    gfx_apply_backend(a);
    if (a->page==2) gfx_sprites(s,a->elapsed_ns,a->portrait);
    else gfx_cube(s,a->elapsed_ns,a->portrait,a->gouraud);
    a->render_ns=du_now()-begin;
    gfx_gl_status(a);
    int presented=s->presented,error=s->error;
    s->target=NULL; s->lease=NULL; s->width=w; s->height=h;
    if (error) {
        /* The windowed path reports the retained scene error and exits. */
        printf("[gfxdemo] fullscreen=render-failed result=%d\n",error); fflush(stdout);
        (void)lease_request(r,0); full_leave(r,-EIO);
        return;
    }
    if (presented>=0) {
        uint64_t done=du_now();
        gfx_presented(a,done);
        if (r->benchmark_started) gfx_fps_frame(&r->fps,done);
    } else if (presented!=-EBUSY && presented!=-EAGAIN) {
        /* Revoked or refused by the kernel: give the display back. */
        printf("[gfxdemo] fullscreen=present-failed result=%d\n",presented); fflush(stdout);
        (void)lease_request(r,0); full_leave(r,presented);
        return;
    }
    if (!r->full_uncapped)
        r->next_full_ns+=((now-r->next_full_ns)/GFX_FRAME_NS+1)*GFX_FRAME_NS;
}
/* fx-glwindow DESK_GPU_WINDOW (protocol.h): 1 request or move/resize the
 * region (surface pixels), 2 the first frame was swapped, 0 release. */
static int gpu_send(struct runtime *r,unsigned action,struct du_rect box)
{
    struct ciuki_message m; desk_message(&m,DESK_GPU_WINDOW,28);
    uint32_t serial=++r->serial; if (!serial) serial=++r->serial;
    desk_put32(m.data+4,serial); desk_put32(m.data+8,action);
    if (action==1) {
        desk_put32(m.data+12,(uint32_t)box.x); desk_put32(m.data+16,(uint32_t)box.y);
        desk_put32(m.data+20,(uint32_t)box.w); desk_put32(m.data+24,(uint32_t)box.h);
    }
    if (du_window_queue(&r->window,&m)) return -EIO;
    if (action==1) r->gpu_serial=serial;
    return 0;
}
/* The region returns to RAM composition: the next scene frame is whole. */
static void gpu_leave(struct runtime *r,const char *why,int result,int send)
{
    if (!r->gpu_state) return;
    if (send) (void)gpu_send(r,0,(struct du_rect){0});
    printf("[gfxdemo] gpu_window=%s result=%d frames=%llu\n",why,result,(unsigned long long)r->app.gl.hardware_presents);
    fflush(stdout);
    int swapped=r->gpu_state>=2;
    r->gpu_state=0; r->app.gpu_window=0; r->gpu_off=1; r->gpu_cpu_frames=0;
    if (!swapped) return; /* refused or unanswered: the RAM path never stopped */
    r->app.scene_ready=0; r->app.animation_due=1; r->ui.dirty=1;
    /* The scene buffer is stale after GPU frames: force a whole diff. */
    memset(r->app.scene.pixels,0,sizeof(r->app.scene.pixels));
}
static void gpu_event(struct runtime *r,const struct desk_packet *p)
{
    if (!r->gpu_state || (p->serial && p->serial!=r->gpu_serial)) return;
    if (p->flags==1) {
        r->gpu=(struct ciuki_gl_window){.size=sizeof(r->gpu),.handle=p->index,.generation=p->values[0]};
        if (r->gpu_state==1) {
            r->gpu_state=2; r->next_gpu_ns=du_now(); r->gpu_cpu_frames=0;
            printf("[gfxdemo] gpu_window=granted handle=%u generation=%u size=%ux%u\n",p->index,p->values[0],p->width,p->height);
            fflush(stdout);
        }
        r->app.gpu_window=1;
    } else gpu_leave(r,p->serial ? "refused" : "ended",p->result,0);
}
/* Ask for the region while the scene is shown 1:1 in a window; follow the
 * viewport; give it back when the scene no longer qualifies. */
static void gpu_tick(struct runtime *r,uint64_t now)
{
    struct gfx_app *a=&r->app;
    if (r->gpu_policy!=a->backend) { r->gpu_policy=a->backend; r->gpu_off=0; }
    if (!r->window.configured || r->window.closing || a->full_state!=GFX_WINDOWED) return;
    int eligible=gfx_gpu_eligible(a);
    if (!r->gpu_state) {
        if (r->gpu_off || !eligible) return;
        r->gpu_box=a->viewport; r->gpu_requested_ns=now;
        if (!gpu_send(r,1,a->viewport)) r->gpu_state=1;
        return;
    }
    if (!eligible) { gpu_leave(r,"ended",0,1); r->gpu_off=0; return; }
    /* No answer: the desktop predates GPU regions. */
    if (r->gpu_state==1 && now-r->gpu_requested_ns>2000000000ull) { gpu_leave(r,"unanswered",-ETIMEDOUT,0); return; }
    if (r->gpu_state>=2 && memcmp(&r->gpu_box,&a->viewport,sizeof(r->gpu_box))) {
        r->gpu_box=a->viewport; (void)gpu_send(r,1,a->viewport);
    }
}
/* One windowed frame swapped by the GPU into the region. */
static void gpu_frame(struct runtime *r,uint64_t now)
{
    struct gfx_app *a=&r->app;
    gfx_render_gpu(a,&r->gpu);
    int presented=a->scene.presented;
    if (a->scene.error) return; /* reported by the windowed path below */
    if (presented>0) {
        uint64_t done=du_now();
        gfx_presented(a,done);
        if (r->benchmark_started) gfx_fps_frame(&r->fps,done);
        r->gpu_cpu_frames=0;
        if (r->gpu_state==2 && !gpu_send(r,2,(struct du_rect){0})) {
            r->gpu_state=3;
            printf("[gfxdemo] gpu_window=swapping handle=%u boxes=%u stamp=%u source=%ux%u\n",r->gpu.handle,
                r->gpu.boxes,r->gpu.stamp,r->gpu.width,r->gpu.height);
            fflush(stdout);
        }
    } else if (!presented) {
        /* A CPU frame: not on the GPU. Before the region swaps it is
         * dropped (the desktop still shows the RAM scene); after, or when
         * hardware never comes, the scene returns to RAM composition. */
        if (r->gpu_state==3 || ++r->gpu_cpu_frames>=GFX_GPU_CPU_FRAMES) gpu_leave(r,"fallback",0,1);
    } else if (presented!=-ENODEV && presented!=-EBUSY && presented!=-EAGAIN) {
        /* -ENODEV: a mode change; the desktop sends the new generation. */
        gpu_leave(r,"present-failed",presented,1);
    }
    int uncapped=r->benchmark_seconds && r->benchmark_started;
    if (uncapped) r->next_gpu_ns=now;
    else r->next_gpu_ns+=((now-r->next_gpu_ns)/GFX_FRAME_NS+1)*GFX_FRAME_NS;
}
static int request(void *ctx,unsigned op,unsigned index)
{
    struct runtime *r=ctx; struct ciuki_message m;
    if (op==DESK_LEASE) return lease_request(r,index);
    desk_message(&m,op,(op==DESK_GFX_BENCH || op==DESK_GFX_QUERY_ENGINE) ? 12 : 8);
    uint32_t serial=++r->serial; desk_put32(m.data+4,serial);
    if (op==DESK_GFX_BENCH) desk_put32(m.data+8,index);
    if (op==DESK_GFX_QUERY_ENGINE) desk_put32(m.data+8,CIUKI_DISPLAY_ENGINE_VERSION);
    if (du_window_queue(&r->window,&m)) return -1;
    if (op==DESK_GFX_BENCH) { r->bench_serial=serial;r->bench_pending=1;r->next_bench=du_now()+150000000ull; }
    else if ((op==DESK_GFX_QUERY || op==DESK_GFX_QUERY_ENGINE)) r->info_serial=serial;
    else r->system_serial=serial;
    return 0;
}
static void message(struct du_window *w,const struct desk_packet *p,void *ctx)
{
    (void)w;struct runtime *r=ctx;
    if (p->opcode==DESK_GFX_PRESENTED && r->window.present_pending && p->serial==r->frame_serial) {
        r->window.present_pending=0; r->next_slot=p->next_frame_ns;
        uint64_t now=du_now();
        r->app.render_ns=r->submitted_render_ns;r->app.submit_ns=r->submitted_copy_ns;
        r->app.wait_ns=now>=r->submitted_ns ? now-r->submitted_ns : 0;
        r->app.convert_ns=p->convert_ns;r->app.copy_ns=p->copy_ns;
        r->app.slot_ns=p->slot_ns;r->app.refresh_ns=p->refresh_ns;r->app.have_timing=1;
        r->timing_serial=p->serial;
        if (!p->result && r->scene_active) {
            gfx_presented(&r->app,p->completed_ns);
            if (r->benchmark_started) gfx_fps_frame(&r->fps,p->completed_ns);
        }
        if (p->result && p->result!=-EAGAIN) { r->window.error=-p->result; r->window.closed=1; }
        if (p->result) {
            r->app.scene_ready=0;r->app.animation_due=0;r->app.next_ns=p->next_frame_ns;
        }
    } else if ((p->opcode==DESK_GFX_RESULT || (p->opcode==DESK_TASK_RESULT && p->request==DESK_GFX_BENCH)) &&
        r->bench_pending && p->serial==r->bench_serial) {
        r->bench_pending=0;
        if (p->opcode==DESK_GFX_RESULT && p->result==-EBUSY) return; /* wait for focus/rate limit */
        gfx_receive(&r->app,p);
    } else if ((p->opcode==DESK_GFX_INFO || p->opcode==DESK_GFX_INFO_ENGINE || (p->opcode==DESK_TASK_RESULT && (p->request==DESK_GFX_QUERY || p->request==DESK_GFX_QUERY_ENGINE))) && p->serial==r->info_serial)
        gfx_receive(&r->app,p);
    else if ((p->opcode==DESK_SYSTEM_INFO || (p->opcode==DESK_TASK_RESULT && p->request==DESK_SYSTEM_QUERY)) && p->serial==r->system_serial)
        gfx_receive(&r->app,p);
    else if (p->opcode==DESK_LEASE_EVENT)
        lease_event(r,p);
    else if (p->opcode==DESK_GPU_WINDOW_EVENT)
        gpu_event(r,p);
}
static void idle(void *ctx)
{
    struct runtime *r=ctx;uint64_t now=du_now();
    if (!r->window.configured || r->window.closing) return;
    if (r->benchmark_seconds && (r->app.page!=r->benchmark_page || r->app.paused || r->app.gouraud)) {
        fprintf(stderr,"gfxdemo: benchmark interrupted by a scene/pause/shading change\n");
        r->benchmark_error=1;r->benchmark_done=1;return;
    }
    benchmark_tick(r,now);
    if (r->benchmark_done) return;
    gfx_advance(&r->app,now);
    if (r->app.full_state==GFX_FULL_ACTIVE) {
        /* The desktop's composition is suspended under the lease. */
        if (!r->app.paused && (r->full_uncapped || now>=r->next_full_ns)) full_frame(r,now);
    } else if (cli_fullscreen==1 && r->app.page && r->app.have_info && r->window.configured) {
        cli_fullscreen=2;
        r->app.full_error=lease_request(r,1);
        if (!r->app.full_error) r->app.full_state=GFX_FULL_REQUESTED;
    }
    /* Windowed frames continue until the desktop grants the lease. */
    if (r->app.full_state==GFX_FULL_ACTIVE) goto queries;
    /* fx-glwindow: the GPU swaps the scene into the window region; only
     * the toolkit's own damage still goes through the composition. */
    gpu_tick(r,now);
    int gpu=r->gpu_state>=2;
    if (gpu && r->app.page && !r->app.paused && now>=r->next_gpu_ns) gpu_frame(r,now);
    gpu=r->gpu_state>=2;
    /* Rendering touches only the private scene. Toolkit repaint/replacement
     * stays completion-gated; it supersedes any prepared successor. */
    if (!gpu && r->app.page && !r->app.paused && !r->ui.dirty && !r->window.swap_sent &&
        !r->window.request_serial && r->app.animation_due && !r->app.scene_ready) {
        uint64_t phase=r->app.elapsed_ns;
        /* Predict the successor's slot, including on a coarse monotonic clock.
         * Keep the elapsed-time accumulator tied to actual time. */
        if (r->window.present_pending) r->app.elapsed_ns+=GFX_FRAME_NS;
        gfx_prepare_scene(&r->app,r->window.pixels,r->window.info.width);
        r->app.elapsed_ns=phase;
    }
    if (r->app.scene.error) {
        fprintf(stderr,"gfxdemo: TinyGL render error %d\n",r->app.scene.error);
        r->window.error=EIO;r->window.closed=1;return;
    }
    if (r->benchmark_seconds && !cli_fullscreen && r->app.scene_ready &&
        (r->app.scene.width!=640 || r->app.scene.height!=480)) {
        fprintf(stderr,"gfxdemo: benchmark requires a 640x480 scene (client at least 672x644)\n");
        r->benchmark_error=1;r->benchmark_done=1;return;
    }
    if (!r->window.present_pending && !r->window.swap_sent && !r->ui.dirty && r->window.count<16) {
        if (r->app.scene_ready || (gpu && (r->window.damaged || r->window.replacement))) {
            struct gfx_app *a=&r->app; struct du_rect box=a->viewport,dirty=a->scene_damage;
            uint64_t begin=du_now();
            if (a->page || r->scene_active || r->window.damaged) {
                /* Explicit changed source bounds; no whole-window diff on animation. */
                /* A toolkit repaint already published its source rows. */
                if (!gpu && a->page && dirty.w>0 && dirty.h>0) gfx_submit_scene(a,r->window.pixels,r->window.info.width);
                struct ciuki_message m; desk_message(&m,DESK_GFX_FRAME,84);
                uint32_t serial=r->serial+1; if (!serial) serial++;
                desk_put32(m.data+4,serial);
                if (a->page && !gpu) {
                    desk_put32(m.data+8,(uint32_t)box.x); desk_put32(m.data+12,(uint32_t)box.y);
                    desk_put32(m.data+16,(uint32_t)box.w); desk_put32(m.data+20,(uint32_t)box.h);
                    desk_put32(m.data+24,a->scene.width); desk_put32(m.data+28,a->scene.height);
                    desk_put32(m.data+32,(uint32_t)dirty.x); desk_put32(m.data+36,(uint32_t)dirty.y);
                    desk_put32(m.data+40,(uint32_t)dirty.w); desk_put32(m.data+44,(uint32_t)dirty.h);
                }
                if (r->window.damaged) {
                    struct du_rect ui=r->window.damage;
                    desk_put32(m.data+48,(uint32_t)ui.x);desk_put32(m.data+52,(uint32_t)ui.y);
                    desk_put32(m.data+56,(uint32_t)ui.w);desk_put32(m.data+60,(uint32_t)ui.h);
                }
                if (r->window.replacement) {
                    desk_put32(m.data+64,r->window.configure_serial);
                    m.fd_count=1;m.fds[0]=r->window.surface;
                }
                /* Previous acknowledged frame: wait is known only on reply.
                 * Serial makes the one-frame telemetry lag explicit. */
                desk_put32(m.data+68,r->timing_serial);
                desk_put32(m.data+72,(uint32_t)(a->render_ns/1000));
                desk_put32(m.data+76,(uint32_t)(a->submit_ns/1000));
                desk_put32(m.data+80,(uint32_t)(a->wait_ns/1000));
                if (!du_window_queue(&r->window,&m)) {
                    r->submitted_ns=du_now();r->submitted_copy_ns=r->submitted_ns-begin;
                    r->submitted_render_ns=a->scene_render_ns;
                    r->serial=r->frame_serial=serial; r->window.present_pending=1; r->scene_active=a->page!=0 && !gpu;
                    a->scene_ready=0;
                    /* Prepare immediately on the next turn, after FIFO flush.
                     * There is at most one successor and one outstanding frame. */
                    if (a->page && !a->paused && !gpu) a->animation_due=1;
                    r->window.damaged=0;
                    if (r->window.replacement) r->window.swap_sent=1;
                }
            } else a->scene_ready=0;
        }
    }
queries:
    if (now>=r->next_info) {
        request(r,DESK_GFX_QUERY_ENGINE,0); request(r,DESK_SYSTEM_QUERY,0); r->next_info=now+1000000000ull;
    }
    if (r->app.bench_running && !r->bench_pending && now>=r->next_bench)
        request(r,DESK_GFX_BENCH,r->app.bench_index);
}
int main(int argc,char **argv)
{
    int channel,test;unsigned seconds,page;
    if (arguments(argc,argv,&channel,&test,&seconds,&page)) return 2;
    if (signal(SIGPIPE,SIG_IGN)==SIG_ERR) return 1;
    struct runtime *r=calloc(1,sizeof(*r)); if (!r) return 1;
    /* Exact approved runtime conversion shared with Desktop and Setup. */
    FILE *f=fopen("/system/assets/ciuki-portrait.xrgb","rb");
    if (f) {
        r->portrait=malloc(256*256*4);
        int valid=r->portrait && fread(r->portrait,4,256*256,f)==256*256 && fgetc(f)==EOF && !ferror(f);
        if (fclose(f)) valid=0;
        if (!valid) { free(r->portrait);r->portrait=NULL; }
    }
    if (seconds && !r->portrait) {
        fprintf(stderr,"gfxdemo: benchmark requires the approved Ciuki portrait payload\n");
        free(r);return 1;
    }
    int width,height;acc_window_size(760,660,&width,&height);
    if (du_window_open_resizable(&r->window,&r->ui,channel,width,height,_("Graphics Demo"),560,360)) {
        fprintf(stderr,"gfxdemo: desktop connection failed: %s\n",strerror(errno)); free(r->portrait);free(r);return 1;
    }
    du_help_topic(&r->ui, "gfxdemo");   /* G15: F1 opens this program's Help topic */
    gfx_attach(&r->app,&r->ui,r->portrait);
    r->app.page=page;du_get(&r->ui,GFX_TABS)->active=page;
    du_get(&r->ui,GFX_RUN)->hidden=1;du_get(&r->ui,GFX_SHADE)->hidden=page!=1;
    r->benchmark_seconds=seconds;r->benchmark_page=page;
    printf("[gfxdemo] renderer=TinyGL authors=Fabrice_Bellard,Gek_DMHSW,C-Chads engine=ciuki-gl policy=%s fullscreen=%d\n",
        gfx_backend_name(cli_backend),cli_fullscreen);fflush(stdout);
    gfx_set_backend(&r->app,cli_backend);
    if (r->app.backend_error) { printf("[gfxdemo] backend=%s result=%d (software rendering)\n",gfx_backend_name(cli_backend),r->app.backend_error);fflush(stdout); }
    r->full_uncapped=seconds && cli_fullscreen;
    r->app.time_ns=du_now;
    r->app.request=request;r->app.request_ctx=r;
    r->window.message=message;r->window.user=r;
    r->app.deferred=1;
    r->window.manual_damage=1;
    if (test) du_window_move(&r->window,24,48);
    int result;
    while ((result=du_window_turn(&r->window,du_now()))>0) {
        idle(r);
        if (r->benchmark_done || r->window.closed) break;
        uint64_t next=du_next_deadline(&r->ui);
        if (r->app.full_state==GFX_FULL_ACTIVE && !r->app.paused) {
            if (r->full_uncapped) next=0;
            else if (r->next_full_ns<next) next=r->next_full_ns;
        }
        if (r->app.page && !r->app.paused && !r->window.present_pending && r->app.next_ns<next) next=r->app.next_ns;
        if (r->gpu_state>=2 && r->app.page && !r->app.paused && r->next_gpu_ns<next) next=r->next_gpu_ns;
        if (r->benchmark_started && r->fps.end<next) next=r->fps.end;
        if (du_window_wait(&r->window,next)) { result=-1;break; }
    }
    int failed=result<0 || r->window.error || r->benchmark_error ||
        (r->benchmark_seconds && !r->benchmark_done);
    if (r->app.full_state!=GFX_WINDOWED) { (void)lease_request(r,0); (void)du_window_turn(&r->window,du_now()); }
    else if (r->gpu_state) { (void)gpu_send(r,0,(struct du_rect){0}); (void)du_window_turn(&r->window,du_now()); }
    du_window_destroy(&r->window);ciuki_gl_close();free(r->full_pixels);free(r->portrait);free(r);return failed ? 1 : 0;
}
