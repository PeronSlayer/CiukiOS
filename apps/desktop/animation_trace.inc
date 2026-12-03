/* SPDX-License-Identifier: MIT
 * Frame-thread recorder, compiled once in client.c. Hot paths append only
 * to an already allocated buffer. A sealed buffer is handed to one writer
 * after motion and its hold end; the frame thread never performs file I/O.
 * Overflow is explicit; a partial trace is never replayable.
 */
#include "animation_trace.h"
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <time.h>
#include <sys/mman.h>
#include "worker_role.h"
extern void desk_anim3d_trace(struct desktop *) __attribute__((weak));
#define TRACE_PIXEL_JOBS 64u
#define TRACE_SNAPSHOT_CAP (DESK_TRACE_CAP*2u)
/* Host adapters override descriptor retention, just as desk_ops supplies
 * their map/unmap/close operations. Retention must not survive exec. */
__attribute__((weak)) int desk_trace_surface_dup(int fd) { return fcntl(fd,F_DUPFD_CLOEXEC,0); }
#define TRACE_PIXEL_REF 0x80000004u /* in-memory only, expanded by the worker */
#define TRACE_SLICE_NS 1000000ull
struct trace_mapping {
    const void *pixels;
    size_t bytes;
    int (*unmap)(void *,size_t);
    unsigned refs, released;
};
struct trace_pixel_job {
    const uint32_t *pixels;
    struct trace_mapping *borrowed;
    uint32_t width, height, stride;
    int slot;
    size_t mapping_bytes, offset, bytes, snapshot_offset, snapshot_bytes;
    unsigned complete;
    int fd;
    void *(*map)(int, int);
    int (*unmap)(void *, size_t);
    int (*close_fd)(int);
    uint64_t queued_ns, begin_ns, end_ns;
};
static void *trace_write(void *);
struct desk_workload_trace {
    uint8_t *data, *pixel_data, *snapshots;
    size_t pixel_used;
    unsigned jobs, worker, pixel_error, ready, initialized, touched;
    unsigned mappings;
    struct trace_mapping mapping[TRACE_PIXEL_JOBS];
    struct trace_pixel_job job[TRACE_PIXEL_JOBS];
    uint64_t snapshot_window_ns, snapshot_spent_ns;
    size_t used;
    unsigned remaining, sequence, motions, overflow, sealed;
    /* Only the writer touches the immutable sealed payload. done publishes
     * its final access; the frame thread can then reclaim/reset it. */
    unsigned writing, done, cancelled, incomplete, write_remaining;
    int error, priority_error;
    uint64_t check, phase;
    uint64_t overhead_ns, sprite_px;
    uint32_t row[8192]; /* one stable row from a concurrently painting client */
    char directory[256];
};
/* One desktop recorder and one detached worker. The control block is
 * static: arming never commits a heap arena on the input thread. */
static struct desk_workload_trace trace_control;
static struct desktop *trace_control_owner;
static int trace_live(const struct desk_workload_trace *t)
{ return t && t->initialized; }
int desk_trace_ready(const struct desktop *d)
{ return trace_live(d->workload_trace); }
static void trace_mapping_put(struct trace_mapping *m)
{
    if (__atomic_fetch_sub(&m->refs,1,__ATOMIC_ACQ_REL)==1)
        m->unmap((void *)m->pixels,m->bytes);
}
/* Client replacement/destruction transfers its mapping reference here.
 * A queued sample owns the existing mapping even when surface == -1. */
int desk_trace_unmap(struct desktop *d, void *pixels, size_t bytes)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (t) for (unsigned i=0;i<t->mappings;i++) {
        struct trace_mapping *m=&t->mapping[i];
        if (m->pixels==pixels && m->bytes==bytes && !m->released) {
            m->released=1; trace_mapping_put(m); return 0;
        }
    }
    return d->ops.unmap(pixels,bytes);
}
static uint64_t trace_clock(struct desktop *d)
{ return d->time_ns ? d->time_ns() : d->now_ns; }
static void trace_u32(uint8_t *p, uint32_t v)
{ for (unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(i*8)); }
static void trace_u64(uint8_t *p, uint64_t v)
{ for (unsigned i=0;i<8;i++) p[i]=(uint8_t)(v>>(i*8)); }
static uint8_t *trace_record(struct desktop *d, unsigned type, size_t bytes)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!trace_live(t) || t->sealed || t->overflow) return NULL;
    /* Leave room for an END even when the last input exceeds the cap. */
    size_t limit=type==DT_END ? DESK_TRACE_CAP : DESK_TRACE_CAP-128u;
    if (bytes>limit-16u || t->used>limit-16u-bytes) {
        t->overflow=1; return NULL;
    }
    uint8_t *p=t->data+t->used; t->used+=16u+bytes;
    trace_u32(p,type); trace_u32(p+4,(uint32_t)bytes); trace_u64(p+8,trace_clock(d));
    return p+16;
}
void desk_trace_words(struct desktop *d, unsigned type, const uint64_t *v, unsigned n)
{
    if (!trace_live(d->workload_trace) || d->workload_trace->sealed) return;
    uint64_t start=trace_clock(d);
    if (type==DT_CHECK && n==2) { d->workload_trace->check=v[0]; d->workload_trace->phase=v[1]; }
    uint8_t *p=trace_record(d,type,(size_t)n*8u);
    if (p) for (unsigned i=0;i<n;i++) trace_u64(p+i*8u,v[i]);
    uint64_t end=trace_clock(d);
    if (end>=start) d->workload_trace->overhead_ns+=end-start;
}
void desk_trace_bytes(struct desktop *d, unsigned type, const void *data, size_t bytes)
{
    if (!trace_live(d->workload_trace) || d->workload_trace->sealed) return;
    uint64_t start=trace_clock(d);
    uint8_t *p=trace_record(d,type,bytes);
    if (p && bytes) memcpy(p,data,bytes);
    uint64_t end=trace_clock(d);
    if (end>=start) d->workload_trace->overhead_ns+=end-start;
}
/* Native samples retain the existing mapping until the last worker read;
 * descriptor-free clients use exactly the same path. Heap-only compositor
 * images use a bounded raw snapshot. All counting/encoding runs on the
 * worker; a missed snapshot deadline is explicit incomplete evidence. */
static void trace_pixels_queue(struct desktop *d, int slot, const uint32_t *pixels,
    uint32_t width, uint32_t height, uint32_t stride, size_t mapping_bytes, int fd, struct trace_mapping *borrowed)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!trace_live(t) || t->sealed || t->overflow || !pixels || !width || !height || stride<width*4ull) return;
    if (width>8192 || height>8192 || t->jobs==TRACE_PIXEL_JOBS) { t->overflow=1; return; }
    uint64_t start=trace_clock(d);
    struct trace_pixel_job job={.pixels=pixels,.width=width,.height=height,.stride=stride,.slot=slot,.queued_ns=start};
    if (borrowed) { job.borrowed=borrowed; }
    else if (mapping_bytes) {
        job.mapping_bytes=mapping_bytes; job.unmap=d->ops.unmap;
        job.fd=fd; job.map=d->ops.map; job.close_fd=d->ops.close;
    } else {
        size_t bytes=(size_t)width*height*4u;
        size_t at=0;
        for (unsigned pass=0;pass<=t->jobs;pass++) {
            size_t next=at;
            for (unsigned i=0;i<t->jobs;i++) {
                const struct trace_pixel_job *old=&t->job[i];
                if (!__atomic_load_n(&old->complete,__ATOMIC_ACQUIRE) && old->snapshot_bytes &&
                    at<old->snapshot_offset+old->snapshot_bytes && old->snapshot_offset<at+bytes)
                    next=old->snapshot_offset+old->snapshot_bytes;
            }
            if (next==at) break;
            at=next;
        }
        if (at>TRACE_SNAPSHOT_CAP || bytes>TRACE_SNAPSHOT_CAP-at) { t->overflow=3; return; }
        job.snapshot_offset=at; job.snapshot_bytes=bytes;
        if (start-t->snapshot_window_ns>=DESK_FRAME_NS) {
            t->snapshot_window_ns=start; t->snapshot_spent_ns=0;
        }
        uint64_t allowance=TRACE_SLICE_NS/2u;
        uint64_t left=allowance>t->snapshot_spent_ns ? allowance-t->snapshot_spent_ns : 0;
        uint64_t until=start+left;
        uint32_t *copy=(uint32_t *)(t->snapshots+at);
        for (uint32_t y=0;y<height;y++) {
            if (!left || trace_clock(d)>=until) { t->overflow=4; break; }
            memcpy(copy+(size_t)y*width,(const uint8_t *)pixels+(size_t)y*stride,(size_t)width*4u);
        }
        uint64_t end=trace_clock(d), spent=end>=start ? end-start : 0;
        t->snapshot_spent_ns+=spent; t->overhead_ns+=spent;
        if (t->overflow) return;
        job.pixels=copy; job.stride=width*4u;
    }
    uint8_t *ref=trace_record(d,TRACE_PIXEL_REF,8);
    if (!ref) { if (job.close_fd) job.close_fd(fd); return; }
    if (borrowed) __atomic_add_fetch(&borrowed->refs,1,__ATOMIC_RELAXED);
    unsigned index=t->jobs; trace_u64(ref,index); t->job[index]=job;
    __atomic_store_n(&t->jobs,index+1u,__ATOMIC_RELEASE);
}
static void trace_pixels(struct desktop *d, int slot, const uint32_t *pixels,
    uint32_t width, uint32_t height, uint32_t stride)
{ trace_pixels_queue(d,slot,pixels,width,height,stride,0,-1,NULL); }
void desk_trace_surface(struct desktop *d, int i)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!trace_live(t) || t->sealed || t->overflow || i<0 || i>=DESK_CLIENTS) return;
    const struct desk_client *c=&d->clients[i];
    if (!c->pixels || !c->info.width || !c->info.height) return;
    if (!c->internal && c->info.allocation_bytes && d->ops.unmap) {
        if (t->jobs==TRACE_PIXEL_JOBS || c->info.width>8192 || c->info.height>8192 ||
            c->info.stride<c->info.width*4ull ||
            (uint64_t)(c->info.height-1u)*c->info.stride+c->info.width*4ull>c->info.allocation_bytes) { t->overflow=1; return; }
        struct trace_mapping *m=NULL;
        for (unsigned k=0;k<t->mappings;k++) if (t->mapping[k].pixels==c->pixels && !t->mapping[k].released)
            m=&t->mapping[k];
        if (!m) {
            if (t->mappings==TRACE_PIXEL_JOBS) { t->overflow=1; return; }
            m=&t->mapping[t->mappings++];
            *m=(struct trace_mapping){.pixels=c->pixels,.bytes=c->info.allocation_bytes,.unmap=d->ops.unmap,.refs=1};
        }
        trace_pixels_queue(d,i,c->pixels,c->info.width,c->info.height,c->info.stride,0,-1,m);
    } else trace_pixels(d,i,c->pixels,c->info.width,c->info.height,c->info.stride);
}

void desk_trace_image(struct desktop *d, int slot, const uint32_t *p, uint32_t w, uint32_t h, uint32_t stride)
{ trace_pixels(d,slot,p,w,h,stride); }
static uint64_t trace_worker_clock(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC,&ts)) return 0;
    return (uint64_t)ts.tv_sec*1000000000ull+(uint64_t)ts.tv_nsec;
}
/* A cooperative deadline on the worker prevents a highly compressible
 * surface from consuming an unlimited timeslice. Storage and work caps
 * are independent. Cancellation is checked between every stable row. */
static void trace_encode(struct desk_workload_trace *t, struct trace_pixel_job *j)
{
    j->begin_ns=trace_worker_clock(); uint64_t deadline=j->begin_ns+TRACE_SLICE_NS;
    if (j->map) {
        void *mapping=t->pixel_error || __atomic_load_n(&t->cancelled,__ATOMIC_ACQUIRE) ? MAP_FAILED : j->map(j->fd,PROT_READ);
        (void)j->close_fd(j->fd);
        if (mapping==MAP_FAILED || !mapping) { t->pixel_error=1; j->pixels=NULL; }
        else j->pixels=mapping;
    }
    j->offset=t->pixel_used;
    uint8_t *sample=NULL;
    if (DESK_TRACE_CAP-t->pixel_used<64u) t->pixel_error=1;
    if (!t->pixel_error) {
        sample=t->pixel_data+t->pixel_used; t->pixel_used+=64u;
        trace_u32(sample,DT_PIXEL_SAMPLE); trace_u32(sample+4,48); trace_u64(sample+8,j->queued_ns);
        trace_u64(sample+16,(uint64_t)(int64_t)j->slot); trace_u64(sample+24,j->queued_ns);
        trace_u64(sample+32,j->begin_ns); trace_u64(sample+48,j->width); trace_u64(sample+56,j->height);
    }
    for (uint32_t y=0;y<j->height && !t->pixel_error;y++) {
        if (__atomic_load_n(&t->cancelled,__ATOMIC_ACQUIRE)) break;
        uint64_t now=trace_worker_clock();
        if (now>=deadline) {
            struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
            deadline=trace_worker_clock()+TRACE_SLICE_NS;
        }
        memcpy(t->row,(const uint8_t *)j->pixels+(size_t)y*j->stride,(size_t)j->width*4u);
        unsigned runs=0;
        for (uint32_t x=0;x<j->width;) { uint32_t p=t->row[x++]; while (x<j->width && t->row[x]==p) x++; runs++; }
        size_t bytes=48u+(size_t)runs*8u;
        if (bytes>DESK_TRACE_CAP-t->pixel_used) { t->pixel_error=1; break; }
        uint8_t *out=t->pixel_data+t->pixel_used; t->pixel_used+=bytes;
        trace_u32(out,DT_PIXELS); trace_u32(out+4,(uint32_t)bytes-16u); trace_u64(out+8,j->queued_ns); out+=16;
        trace_u64(out,(uint64_t)(int64_t)j->slot); trace_u64(out+8,y);
        trace_u64(out+16,j->width); trace_u64(out+24,j->height); out+=32;
        for (uint32_t x=0;x<j->width;) {
            uint32_t first=x,p=t->row[x++]; while (x<j->width && t->row[x]==p) x++;
            trace_u32(out,x-first); trace_u32(out+4,p); out+=8;
        }
    }
    j->bytes=t->pixel_used-j->offset; j->end_ns=trace_worker_clock();
    if (sample) trace_u64(sample+40,j->end_ns);
    if (j->unmap && j->pixels) { j->unmap((void *)j->pixels,j->mapping_bytes); j->unmap=NULL; }
    if (j->borrowed) trace_mapping_put(j->borrowed);
    __atomic_store_n(&j->complete,1,__ATOMIC_RELEASE);
}

void desk_trace_windows(struct desktop *d, int pixels)
{
    if (!trace_live(d->workload_trace) || d->workload_trace->sealed) return;
    for (int i=0;i<DESK_CLIENTS;i++) {
        const struct desk_client *c=&d->clients[i];
        if (!c->window) continue;
        DESK_TRACE(d,DT_WINDOW,i,c->window_id,c->pid,c->frame.x,c->frame.y,c->frame.w,c->frame.h,
            c->info.width,c->info.height,c->info.stride,c->info.format,c->internal,c->program,
            c->minimized,c->zoomed,c->closing,c->awaiting_frame,c->launched_ns,c->damage_ns,c->shown_ns,
            c->order,c->owner_id,c->v3_style,c->gfx_width,c->gfx_height);
        if (pixels) {
            DESK_TRACE(d,DT_LABEL,i);
            desk_trace_bytes(d,DT_LABEL,c->application,strnlen(c->application,sizeof(c->application)));
            desk_trace_surface(d,i);
        }
    }
    if (pixels) trace_pixels(d,-1,d->pixels,d->width,d->height,d->width*4u);
    for (unsigned i=0;i<DESK_VRAM_ENTRIES;i++) {
        const struct desk_vram_entry *v=&d->vram[i];
        DESK_TRACE(d,DT_CACHE,i,v->kind,v->client,v->valid,v->row,v->width,v->height,v->uploaded,
            v->serial,v->dirty_ns,v->order,d->vram_epoch);
        if (pixels && v->valid) trace_pixels(d,-16-(int)i,v->shadow,v->width,v->height,v->width*4u);
    }
    if (desk_anim3d_trace) desk_anim3d_trace(d);
}
/* Input-side activation only after the worker publishes prepared buffers. */
static void trace_activate(struct desktop *d)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (t->initialized || !__atomic_load_n(&t->ready,__ATOMIC_ACQUIRE)) return;
    t->initialized=1;
    t->snapshot_window_ns=trace_clock(d); t->snapshot_spent_ns=0;
    t->used=16;
    memcpy(t->data,"AWL1",4); trace_u32(t->data+4,1); trace_u32(t->data+8,DESK_TRACE_CAP); trace_u32(t->data+12,t->sequence);
    unsigned missed=t->overflow; t->overflow=0;
    DESK_TRACE(d,DT_STATE,d->width,d->height,d->lfb_bytes_per_pixel,d->next_frame_ns,d->now_ns,
        d->accel_generation,d->vram_epoch,d->accel_caps,d->focus,d->mouse_x,d->mouse_y);
    if (t->check) DESK_TRACE(d,DT_CHECK,t->check,t->phase);
    desk_trace_windows(d,1);
    if (missed) t->overflow=missed;
}
static void trace_start(struct desktop *d)
{
    struct desk_workload_trace *t=d->workload_trace;
    t->worker=1;
    pthread_attr_t attr;
    int error=pthread_attr_init(&attr);
    if (!error) {
        error=pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED);
        if (!error) { pthread_t worker; error=pthread_create(&worker,&attr,trace_write,t); }
        pthread_attr_destroy(&attr);
    }
    if (error) { t->worker=0; t->error=error; t->overflow=1; t->done=1; }
}
int desk_trace_arm(struct desktop *d, unsigned n)
{
    if (n>DESK_TRACE_MAX_ANIMATIONS) return -EINVAL;
    if (!n) {
        if (d->workload_trace) {
            d->workload_trace->remaining=0;
            if (d->workload_trace->worker) {
                __atomic_store_n(&d->workload_trace->cancelled,1,__ATOMIC_RELEASE);
                __atomic_store_n(&d->workload_trace->sealed,1,__ATOMIC_RELEASE);
            }
            if (d->workload_trace->motions) desk_trace_idle(d);
            else desk_trace_dispose(d);
        }
        return 0;
    }
    if (d->workload_trace || d->animation.active || d->animation.hold.active) return -EBUSY;
    const char *path=d->sh.profile.documents;
    if (!path[0] || path[0]!='/') return -ENOENT;
    if (trace_control_owner) return -EBUSY;
    if (strlen(path)>=sizeof(trace_control.directory)) return -ENAMETOOLONG;
    struct desk_workload_trace *t=&trace_control;
    memset(t,0,sizeof(*t));
    memcpy(t->directory,path,strlen(path)+1u);
    t->remaining=n; trace_control_owner=d; d->workload_trace=t;
    trace_start(d); return 0;
}

unsigned desk_trace_remaining(const struct desktop *d)
{ return d->workload_trace ? d->workload_trace->remaining : 0; }
void desk_trace_dispose(struct desktop *d)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!t) return;
    if (t->worker && !__atomic_load_n(&t->done,__ATOMIC_ACQUIRE)) {
        t->remaining=0;
        __atomic_store_n(&t->cancelled,1,__ATOMIC_RELEASE);
        __atomic_store_n(&t->sealed,1,__ATOMIC_RELEASE);
        return; /* Never join or free a blocked writer's buffer. */
    }
    free(t->data); free(t->pixel_data); free(t->snapshots); d->workload_trace=NULL; trace_control_owner=NULL;
}
void desk_trace_begin(struct desktop *d, int kind, int client, struct desk_box from, struct desk_box to)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!t || t->sealed || (!t->remaining && !t->motions)) return;
    if (!t->initialized) {
        /* An animation starting before asynchronous arming completes is
         * explicitly incomplete evidence, never a silently missing frame. */
        if (t->remaining) t->remaining--;
        t->motions++; t->overflow=5; return;
    }
    /* A replacement before the first idle flush belongs to the same
     * causal chain, even if it consumes the last requested motion. */
    if (t->remaining) t->remaining--;
    t->motions++;
    DESK_TRACE(d,DT_ANIMATION,kind,client,from.x,from.y,from.w,from.h,to.x,to.y,to.w,to.h);
    desk_trace_windows(d,0);
}
void desk_trace_request(struct desktop *d, int i, const struct ciuki_message *m)
{
    if (!trace_live(d->workload_trace) || d->workload_trace->sealed) return;
    DESK_TRACE(d,DT_REQUEST,i,m->length,m->fd_count);
    if (m->length<=sizeof(m->data)) desk_trace_bytes(d,DT_REQUEST,m->data,m->length);
}
void desk_trace_native(struct desktop *d, int i, const struct desk_packet *p)
{
    DESK_TRACE(d,DT_NATIVE,i,p->opcode,p->window_id,p->x,p->y,p->width,p->height,p->flags,p->request,
        p->source_w,p->source_h,p->damage_x,p->damage_y,p->damage_w,p->damage_h);
}
void desk_trace_paint(struct desktop *d, int i)
{
    if (!trace_live(d->workload_trace) || d->workload_trace->sealed) return;
    const struct desk_client *c=&d->clients[i];
    DESK_TRACE(d,DT_FIRST_PAINT,i,c->window_id,c->launched_ns,c->damage_ns,c->shown_ns);
}
void desk_trace_frame(struct desktop *d, int end, uint64_t measured_ns)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!trace_live(t) || t->sealed) return;
    if (!end) {
        t->sprite_px=d->animation.sprite.px;
        DESK_TRACE(d,DT_FRAME_BEGIN,d->next_frame_ns,d->now_ns,d->animation.active,d->animation.hold.preparing,measured_ns);
        desk_trace_windows(d,0);
    } else {
        const struct desk_frame_stats *s=&d->frame_stats;
        const struct desk_sprite *sp=&d->animation.sprite;
        DESK_TRACE(d,DT_FRAME_END,s->scene_px,s->lfb_bytes,s->copy_bytes,s->compare_px,s->replay_bytes,
            s->accel_fills,s->accel_copies,s->accel_writes,s->cache_rows,s->composite_ns,s->present_ns,
            s->marker_wait_ns,sp->px>=t->sprite_px ? sp->px-t->sprite_px : 0,
            d->animation.box.x,d->animation.box.y,d->animation.box.w,d->animation.box.h,sp->alpha,
            d->next_frame_ns,d->animation.active,d->animation.hold.preparing,sp->slide,
            d->animation.stats.frame_cpu_ns,d->cpu_ns ? d->cpu_ns() : 0,measured_ns);
    }
}
static uint32_t trace_get32(const uint8_t *p)
{ return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static int trace_write_bytes(struct desk_workload_trace *t, int fd, const uint8_t *p, size_t bytes)
{
    unsigned interruptions=0;
    while (bytes && !__atomic_load_n(&t->cancelled,__ATOMIC_ACQUIRE)) {
        size_t chunk=bytes>65536u ? 65536u : bytes;
        ssize_t n=write(fd,p,chunk);
        if (n<0 && errno==EINTR && ++interruptions<1024u) {
            struct timespec retry={0,1000000}; nanosleep(&retry,NULL); continue;
        }
        if (n<=0) return n<0 ? errno : EIO;
        interruptions=0; p+=n; bytes-=(size_t)n;
    }
    return bytes ? ECANCELED : 0;
}
static void *trace_write(void *arg)
{
    struct desk_workload_trace *t=arg;
    desk_worker_role("animation-capture");
#ifdef __i386__
    /* Use the existing native Win98 priority steps, never nice() (which
     * would lower the entire desktop process). Fail incomplete if the
     * background policy cannot be established. */
    t->priority_error=pthread_setschedprio(pthread_self(),CIUKI_THREAD_PRIORITY_LOWEST);
    if (t->priority_error) t->pixel_error=1;
#endif
    if (!t->data) t->data=malloc(DESK_TRACE_CAP);
    if (!t->pixel_data) t->pixel_data=malloc(DESK_TRACE_CAP);
    if (!t->snapshots) t->snapshots=malloc(TRACE_SNAPSHOT_CAP);
    if (!t->data || !t->pixel_data || !t->snapshots) {
        t->error=ENOMEM; __atomic_store_n(&t->done,1,__ATOMIC_RELEASE); return NULL;
    }
    /* The first touch of every page (a demand-zero fault, through the
     * pager when memory is short) is paid here as well, never by the
     * input thread's first records and snapshots. */
    if (!t->touched) {
        for (size_t off=0;off<DESK_TRACE_CAP && !__atomic_load_n(&t->cancelled,__ATOMIC_ACQUIRE);off+=4096u)
            t->data[off]=t->pixel_data[off]=0;
        for (size_t off=0;off<TRACE_SNAPSHOT_CAP && !__atomic_load_n(&t->cancelled,__ATOMIC_ACQUIRE);off+=4096u)
            t->snapshots[off]=0;
        t->touched=1;
    }
    __atomic_store_n(&t->ready,1,__ATOMIC_RELEASE);
    unsigned processed=0;
    for (;;) {
        unsigned count=__atomic_load_n(&t->jobs,__ATOMIC_ACQUIRE);
        while (processed<count) trace_encode(t,&t->job[processed++]);
        if (__atomic_load_n(&t->cancelled,__ATOMIC_ACQUIRE)) {
            /* Release all pins, including jobs queued just before cancel. */
            count=__atomic_load_n(&t->jobs,__ATOMIC_ACQUIRE);
            while (processed<count) trace_encode(t,&t->job[processed++]);
            t->error=ECANCELED; __atomic_store_n(&t->done,1,__ATOMIC_RELEASE); return NULL;
        }
        if (__atomic_load_n(&t->sealed,__ATOMIC_ACQUIRE)) {
            /* Acquire sealed before the last job-count read. */
            count=__atomic_load_n(&t->jobs,__ATOMIC_ACQUIRE);
            if (processed==count) break;
            continue;
        }
        struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
    }
    /* Expand private pixel references in stream order. The worker's encoded
     * rows never race the frame thread's small event append buffer. */
    size_t bytes=16;
    for (size_t off=16;off<t->used;) {
        const uint8_t *p=t->data+off; size_t n=16u+trace_get32(p+4);
        if (trace_get32(p)==TRACE_PIXEL_REF) bytes+=t->job[trace_get32(p+16)].bytes;
        else bytes+=n;
        off+=n;
    }
    t->incomplete|=t->pixel_error || bytes>DESK_TRACE_CAP;
    /* END is the final fixed-size record. Even a pixel/output cap failure
     * produces a parseable incomplete stream, never a replayable prefix. */
    trace_u64(t->data+t->used-24,t->incomplete);
    char path[320];
    snprintf(path,sizeof(path),"%s/AnimationTrace-%u.awl",t->directory,t->sequence%DESK_TRACE_ROTATIONS);
    int error=0;
    int fd=open(path,O_WRONLY|O_CREAT|O_TRUNC,0600);
    if (fd<0) error=errno ? errno : ECANCELED;
    else {
        size_t written=16;
        error=trace_write_bytes(t,fd,t->data,16);
        for (size_t off=16;off<t->used && !error;) {
            const uint8_t *p=t->data+off; size_t record=16u+trace_get32(p+4), n=record;
            if (trace_get32(p)==TRACE_PIXEL_REF) {
                const struct trace_pixel_job *j=&t->job[trace_get32(p+16)];
                p=t->pixel_data+j->offset; n=j->bytes;
            }
            if (trace_get32(t->data+off)!=TRACE_PIXEL_REF || bytes<=DESK_TRACE_CAP) {
                error=trace_write_bytes(t,fd,p,n); written+=n;
            }
            off+=record;
        }
        if (close(fd) && !error) error=errno;
        if (__atomic_load_n(&t->cancelled,__ATOMIC_ACQUIRE)) error=ECANCELED;
        if (error) (void)unlink(path);
        bytes=written;
    }
    fprintf(stderr,"[desktop] animation-trace file=%s bytes=%u incomplete=%u error=%d remaining=%u overhead_us=%llu priority_error=%d\n",
        path,(unsigned)bytes,t->incomplete,error,t->write_remaining,(unsigned long long)(t->overhead_ns/1000u),t->priority_error);
    t->error=error;
    __atomic_store_n(&t->done,1,__ATOMIC_RELEASE); /* last access to t */
    return NULL;
}

void desk_trace_idle(struct desktop *d)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!t) return;
    if (__atomic_load_n(&t->done,__ATOMIC_ACQUIRE) && t->error) { desk_trace_dispose(d); return; }
    if (t->writing) {
        if (!__atomic_load_n(&t->done,__ATOMIC_ACQUIRE)) return;
        if (t->error || !t->remaining) { desk_trace_dispose(d); return; }
        if (d->animation.active || d->animation.hold.active) return;
        t->sequence++;
        t->writing=t->done=t->cancelled=t->worker=t->ready=t->initialized=t->sealed=0;
        t->jobs=t->mappings=t->pixel_error=t->incomplete=t->overflow=t->motions=0;
        t->pixel_used=0; t->overhead_ns=0;
        trace_start(d);
    }
    if (__atomic_load_n(&t->done,__ATOMIC_ACQUIRE) && t->error) { desk_trace_dispose(d); return; }
    trace_activate(d);
    if (!t->initialized) return;
    if (!t->motions || d->animation.active || d->animation.hold.active) return;
    /* END is always present, even when the payload filled the buffer. */
    unsigned incomplete=t->overflow; t->overflow=0;
    DESK_TRACE(d,DT_END,incomplete,t->motions,t->overhead_ns);
    t->incomplete=incomplete; t->write_remaining=t->remaining;
    t->writing=1;
    __atomic_store_n(&t->sealed,1,__ATOMIC_RELEASE);
}
