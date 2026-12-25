/* SPDX-License-Identifier: MIT
 * Frame-thread recorder, compiled once in client.c. Hot paths append only
 * to an already allocated buffer. A sealed buffer is handed to one writer
 * after motion and its hold end; the frame thread never performs file I/O.
 * Overflow is explicit; a partial trace is never replayable.
 *
 * What the input thread never does for a capture (fx-animhw2 round 7):
 * create a thread (the one worker is created at desktop start,
 * desk_trace_prepare, and parks on a condition), allocate, first-touch or
 * free the capture buffers (the worker does all three), read a client's
 * surface (the worker does), or copy a desktop-owned image for longer than
 * the snapshot allowance of a refresh (trace_snapshot_step: the copy goes
 * on in the next refreshes).
 */
#include "animation_trace.h"
#ifdef __linux__
/* Host suites compile client.c with their own flags, and not all of them
 * with the header order of tests/host/desktop/replay_base.h: the ABI's
 * plain macros for names the host's <unistd.h> declares as enumerators are
 * dropped here as that header drops them (test_taskbar, test_transients and
 * test_deskurgent did not compile since this file was added). */
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#endif
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <time.h>
#include <sys/mman.h>
#ifdef __linux__
/* The same suites use -std=c17 with no feature macro; the host's headers
 * then hide these three POSIX 2008 declarations (their types are visible).
 * Repeating a visible declaration is harmless. */
#include <sys/types.h>
int clock_gettime(clockid_t, struct timespec *);
int nanosleep(const struct timespec *, struct timespec *);
size_t strnlen(const char *, size_t);
#endif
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
    /* A desktop-owned image (the RAM frame, a cache shadow, a motion's
     * window image, a built-in window): copied by the input thread, a
     * snapshot allowance a refresh, from `source` found again at every
     * step (trace_source). The worker takes the job once it is ready. */
    const uint32_t *source;
    uint32_t source_stride, next_row, rows;
    unsigned pending, ready;
    uint64_t copied_ns;
    void *owned;   /* an image its owner gave up while pending (desk_trace_adopt): read and freed by the worker */
    unsigned complete;
    int fd;
    void *(*map)(int, int);
    int (*unmap)(void *, size_t);
    int (*close_fd)(int);
    uint64_t queued_ns, begin_ns, end_ns;
};
struct desk_workload_trace {
    uint8_t *data, *pixel_data, *snapshots;
    size_t pixel_used;
    unsigned jobs, worker, pixel_error, ready, initialized, touched;
    unsigned snapshot_pending;   /* jobs whose copy is not finished (input thread only) */
    unsigned releasing, released; /* the worker frees the buffers (desk_trace_dispose) */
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
/* The worker exists from desktop start and sleeps on its condition until a
 * capture is armed: arming and rotating only signal it. Creating it then
 * reserved a thread stack on the input thread, which can wait for the
 * pager (src/kernel/proc/uaddr.c). */
static struct {
    pthread_mutex_t lock;
    pthread_cond_t changed;
    unsigned started, run, release;
    unsigned events;   /* what the input thread has published to the running capture (trace_worker_wake) */
} trace_worker={.lock=PTHREAD_MUTEX_INITIALIZER,.changed=PTHREAD_COND_INITIALIZER};
static int trace_priority_error;
static void *trace_worker_main(void *);
int desk_trace_prepare(void)
{
    if (trace_worker.started) return 0;
    pthread_attr_t attr;
    int error=pthread_attr_init(&attr);
    if (error) return -error;
    error=pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED);
    if (!error) { pthread_t worker; error=pthread_create(&worker,&attr,trace_worker_main,NULL); }
    pthread_attr_destroy(&attr);
    if (!error) trace_worker.started=1;
    return -error;
}
static void trace_worker_signal(int release)
{
    pthread_mutex_lock(&trace_worker.lock);
    if (release) trace_worker.release=1; else trace_worker.run=1;
    pthread_cond_signal(&trace_worker.changed);
    pthread_mutex_unlock(&trace_worker.lock);
}
/* fx-animhw2 round 8: the worker of a running capture sleeps on the same
 * condition until the input thread publishes something it reads: a job
 * queued or made ready, the seal, a cancellation (trace_write's wait). It
 * polled these every millisecond for as long as a capture was armed, a
 * thousand wake-ups a second beside the motions being measured. Every
 * store the wait reads is followed by this call; the count, read under the
 * lock before the worker looks, makes a publication between its look and
 * its sleep wake it. The lock is held for these few instructions only,
 * never across I/O, encoding or allocation. */
static void trace_worker_wake(void)
{
    pthread_mutex_lock(&trace_worker.lock);
    trace_worker.events++;
    pthread_cond_signal(&trace_worker.changed);
    pthread_mutex_unlock(&trace_worker.lock);
}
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
/* A desktop-owned image, found again by its slot: the address a pending
 * snapshot reads is the one its owner holds now, with the same size, or
 * the image is gone (the frame of another mode, a cache entry given back,
 * a motion's image dropped, a built-in window closed). */
static const uint32_t *trace_source(const struct desktop *d, const struct trace_pixel_job *j)
{
    const uint32_t *p=NULL; uint32_t w=0, h=0;
    if (j->slot==-1) { p=d->pixels; w=d->width; h=d->height; }
    else if (j->slot==-2) { p=d->animation.sprite.img; w=(uint32_t)d->animation.sprite.img_w; h=(uint32_t)d->animation.sprite.img_h; }
    else if (j->slot<=-16 && j->slot>-16-(int)DESK_VRAM_ENTRIES) {
        const struct desk_vram_entry *v=&d->vram[-16-j->slot];
        if (v->valid) { p=v->shadow; w=v->width; h=v->height; }
    } else if (j->slot>=0 && j->slot<DESK_CLIENTS) {
        const struct desk_client *c=&d->clients[j->slot];
        p=c->pixels; w=c->info.width; h=c->info.height;
    }
    return p && p==j->source && w==j->width && h==j->height ? p : NULL;
}
/* Pending snapshots, oldest first: rows are copied until this refresh's
 * snapshot allowance (half a slice) is spent; the next refresh goes on.
 * At least one row a refresh, so every snapshot ends. A whole RAM frame
 * within one allowance needed 6 GB/s; the trial machine copies a few
 * hundred MB/s, so every capture there ended incomplete. The sample's
 * interval (queued to copied) says which refreshes the rows are from. */
static void trace_snapshot_step(struct desktop *d)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!t->snapshot_pending || t->sealed) return;
    uint64_t start=trace_clock(d);
    if (start-t->snapshot_window_ns>=DESK_FRAME_NS) { t->snapshot_window_ns=start; t->snapshot_spent_ns=0; }
    uint64_t allowance=TRACE_SLICE_NS/2u;
    if (t->snapshot_spent_ns>=allowance) return;
    uint64_t until=start+(allowance-t->snapshot_spent_ns), now=start;
    unsigned finished=0;
    for (unsigned i=0;i<t->jobs && now<until;i++) {
        struct trace_pixel_job *j=&t->job[i];
        if (!j->pending) continue;
        const uint32_t *source=trace_source(d,j);
        if (!source) {
            /* Its owner is gone: no rows, and the capture says so. */
            j->rows=0; t->overflow=4;
        } else {
            uint32_t *copy=(uint32_t *)(t->snapshots+j->snapshot_offset);
            do {
                memcpy(copy+(size_t)j->next_row*j->width,(const uint8_t *)source+(size_t)j->next_row*j->source_stride,(size_t)j->width*4u);
                j->next_row++; now=trace_clock(d);
            } while (j->next_row<j->height && now<until);
            if (j->next_row<j->height) break;
        }
        j->pending=0; j->copied_ns=now; t->snapshot_pending--;
        __atomic_store_n(&j->ready,1,__ATOMIC_RELEASE); finished++;
    }
    if (finished) trace_worker_wake();
    uint64_t spent=now>=start ? now-start : 0;
    t->snapshot_spent_ns+=spent; t->overhead_ns+=spent;
}
/* The owner of a malloc'd image is about to free it. A snapshot still
 * being copied from it takes the image instead: nobody writes it any
 * more, so the worker reads it whole and frees it. No copy, no wait. */
int desk_trace_adopt(struct desktop *d, void *pixels)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!trace_live(t) || t->sealed || !t->snapshot_pending) return 0;
    for (unsigned i=0;i<t->jobs;i++) {
        struct trace_pixel_job *j=&t->job[i];
        if (!j->pending || j->source!=pixels) continue;
        j->owned=pixels; j->pixels=pixels; j->stride=j->source_stride;
        j->pending=0; j->copied_ns=trace_clock(d); t->snapshot_pending--;
        __atomic_store_n(&j->ready,1,__ATOMIC_RELEASE);
        trace_worker_wake();
        return 1;
    }
    return 0;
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
        uint32_t *copy=(uint32_t *)(t->snapshots+at);
        job.source=pixels; job.source_stride=stride;
        if (trace_source(d,&job)) job.pending=1;   /* copied across refreshes (trace_snapshot_step) */
        else {
            /* An image nothing names after this call cannot be found again:
             * it is copied now, within what is left of this refresh's
             * allowance, or the capture is incomplete. */
            if (start-t->snapshot_window_ns>=DESK_FRAME_NS) {
                t->snapshot_window_ns=start; t->snapshot_spent_ns=0;
            }
            uint64_t allowance=TRACE_SLICE_NS/2u;
            uint64_t left=allowance>t->snapshot_spent_ns ? allowance-t->snapshot_spent_ns : 0;
            uint64_t until=start+left;
            for (uint32_t y=0;y<height;y++) {
                if (!left || trace_clock(d)>=until) { t->overflow=4; break; }
                memcpy(copy+(size_t)y*width,(const uint8_t *)pixels+(size_t)y*stride,(size_t)width*4u);
            }
            uint64_t end=trace_clock(d), spent=end>=start ? end-start : 0;
            t->snapshot_spent_ns+=spent; t->overhead_ns+=spent;
            if (t->overflow) return;
            job.copied_ns=end;
        }
        job.pixels=copy; job.stride=width*4u;
    }
    uint8_t *ref=trace_record(d,TRACE_PIXEL_REF,8);
    if (!ref) { if (job.close_fd) job.close_fd(fd); return; }
    if (borrowed) __atomic_add_fetch(&borrowed->refs,1,__ATOMIC_RELAXED);
    job.rows=height; job.ready=!job.pending;
    unsigned index=t->jobs; trace_u64(ref,index); t->job[index]=job;
    __atomic_store_n(&t->jobs,index+1u,__ATOMIC_RELEASE);
    if (job.pending) { t->snapshot_pending++; trace_snapshot_step(d); }
    else trace_worker_wake();   /* a pending snapshot wakes the worker when its last row is copied */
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
        /* A snapshot was sampled by the input thread, from its queueing to
         * its last row; a mapping is sampled here, while it is encoded. */
        trace_u64(sample+32,j->snapshot_bytes ? j->queued_ns : j->begin_ns);
        trace_u64(sample+48,j->width); trace_u64(sample+56,j->height);
    }
    for (uint32_t y=0;y<j->rows && !t->pixel_error;y++) {
        if (__atomic_load_n(&t->cancelled,__ATOMIC_ACQUIRE)) break;
        uint64_t now=trace_worker_clock();
        if (now>=deadline) {
            struct timespec pause={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&pause,NULL);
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
    if (sample) trace_u64(sample+40,j->snapshot_bytes ? j->copied_ns : j->end_ns);
    if (j->unmap && j->pixels) { j->unmap((void *)j->pixels,j->mapping_bytes); j->unmap=NULL; }
    if (j->borrowed) trace_mapping_put(j->borrowed);
    free(j->owned); j->owned=NULL;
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
    /* A cancelled capture's buffers are the worker's to free: never touched here again. */
    if (t->initialized || t->cancelled || !__atomic_load_n(&t->ready,__ATOMIC_ACQUIRE)) return;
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
/* Arming and every rotation: the parked worker is signalled, never created. */
static void trace_start(struct desktop *d)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!trace_worker.started) { t->worker=0; t->error=EAGAIN; t->overflow=1; t->done=1; return; }
    t->worker=1;
    trace_worker_signal(0);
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
                trace_worker_wake();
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
    if (!trace_worker.started) return -EAGAIN;   /* no worker from desktop start: none is made here */
    if (strlen(path)>=sizeof(trace_control.directory)) return -ENAMETOOLONG;
    struct desk_workload_trace *t=&trace_control;
    memset(t,0,sizeof(*t));
    memcpy(t->directory,path,strlen(path)+1u);
    t->remaining=n; trace_control_owner=d; d->workload_trace=t;
    trace_start(d); return 0;
}

/* The loop's next turn for a capture that waits on its worker or still
 * copies a snapshot (both are served by desk_trace_idle); UINT64_MAX when
 * nothing is due, and always without a capture. */
uint64_t desk_trace_wake(const struct desktop *d, uint64_t now)
{
    const struct desk_workload_trace *t=d->workload_trace;
    if (!t) return UINT64_MAX;
    if (t->writing || t->releasing) return now+20000000ull;
    if (!t->initialized || t->snapshot_pending) return now+2000000ull;
    return UINT64_MAX;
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
        trace_worker_wake();
        return; /* Never join or free a blocked writer's buffer. */
    }
    /* The buffers (32 MiB) go back on the worker: unmapping them here
     * held the input thread, with or without a motion running. A capture
     * that ended without a rotation to come has freed them already. */
    if (t->releasing) {
        if (!__atomic_load_n(&t->released,__ATOMIC_ACQUIRE)) return;   /* desk_trace_idle asks again */
    } else if (t->data || t->pixel_data || t->snapshots) {
        t->releasing=1; trace_worker_signal(1);
        return;
    }
    d->workload_trace=NULL; trace_control_owner=NULL;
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
            struct timespec retry={.tv_sec=0,.tv_nsec=1000000}; nanosleep(&retry,NULL); continue;
        }
        if (n<=0) return n<0 ? errno : EIO;
        interruptions=0; p+=n; bytes-=(size_t)n;
    }
    return bytes ? ECANCELED : 0;
}
static void trace_buffers_free(struct desk_workload_trace *t)
{
    free(t->data); free(t->pixel_data); free(t->snapshots);
    t->data=t->pixel_data=t->snapshots=NULL; t->touched=0;
}
/* The worker's last access to a capture. Buffers a rotation will use
 * again stay; all others are freed here, off the input thread. */
static void trace_finish(struct desk_workload_trace *t, int error)
{
    t->error=error;
    if (error || !t->write_remaining) trace_buffers_free(t);
    __atomic_store_n(&t->done,1,__ATOMIC_RELEASE);
}
static void trace_write(struct desk_workload_trace *t)
{
    /* The background policy was set once, when the worker started. A
     * capture is incomplete if it could not be established. */
    t->priority_error=trace_priority_error;
    if (t->priority_error) t->pixel_error=1;
    if (!t->data) t->data=malloc(DESK_TRACE_CAP);
    if (!t->pixel_data) t->pixel_data=malloc(DESK_TRACE_CAP);
    if (!t->snapshots) t->snapshots=malloc(TRACE_SNAPSHOT_CAP);
    if (!t->data || !t->pixel_data || !t->snapshots) { trace_finish(t,ENOMEM); return; }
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
        /* What the input thread had published before this look. */
        pthread_mutex_lock(&trace_worker.lock);
        unsigned seen=trace_worker.events;
        pthread_mutex_unlock(&trace_worker.lock);
        /* In stream order; a snapshot the input thread is still copying
         * is waited for (a capture is sealed only with none pending). */
        unsigned count=__atomic_load_n(&t->jobs,__ATOMIC_ACQUIRE);
        while (processed<count && __atomic_load_n(&t->job[processed].ready,__ATOMIC_ACQUIRE))
            trace_encode(t,&t->job[processed++]);
        if (__atomic_load_n(&t->cancelled,__ATOMIC_ACQUIRE)) {
            /* Release all pins, including jobs queued just before cancel.
             * An unfinished snapshot holds none and is left alone. */
            count=__atomic_load_n(&t->jobs,__ATOMIC_ACQUIRE);
            for (;processed<count;processed++)
                if (__atomic_load_n(&t->job[processed].ready,__ATOMIC_ACQUIRE)) trace_encode(t,&t->job[processed]);
            trace_finish(t,ECANCELED); return;
        }
        if (__atomic_load_n(&t->sealed,__ATOMIC_ACQUIRE)) {
            /* Acquire sealed before the last job-count read. */
            count=__atomic_load_n(&t->jobs,__ATOMIC_ACQUIRE);
            if (processed==count) break;
            if (__atomic_load_n(&t->job[processed].ready,__ATOMIC_ACQUIRE)) continue;
        }
        /* Nothing to encode, not sealed, not cancelled: asleep until the
         * input thread publishes again (fx-animhw2 round 8; a 1 ms poll
         * before). Anything published since the look above is in the
         * count already, so it cannot be slept through. */
        pthread_mutex_lock(&trace_worker.lock);
        while (trace_worker.events==seen) pthread_cond_wait(&trace_worker.changed,&trace_worker.lock);
        pthread_mutex_unlock(&trace_worker.lock);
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
    trace_finish(t,error); /* last access to t */
}
static void *trace_worker_main(void *unused)
{
    (void)unused;
    desk_worker_role("animation-capture");
#ifdef __i386__
    /* Use the existing native Win98 priority steps, never nice() (which
     * would lower the entire desktop process). */
    trace_priority_error=pthread_setschedprio(pthread_self(),CIUKI_THREAD_PRIORITY_LOWEST);
#endif
    struct desk_workload_trace *t=&trace_control;
    for (;;) {
        pthread_mutex_lock(&trace_worker.lock);
        while (!trace_worker.run && !trace_worker.release) pthread_cond_wait(&trace_worker.changed,&trace_worker.lock);
        unsigned run=trace_worker.run, release=trace_worker.release;
        trace_worker.run=trace_worker.release=0;
        pthread_mutex_unlock(&trace_worker.lock);
        if (run) trace_write(t);
        if (release) { trace_buffers_free(t); __atomic_store_n(&t->released,1,__ATOMIC_RELEASE); }
    }
    return NULL;
}

void desk_trace_idle(struct desktop *d)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!t) return;
    if (t->releasing) { desk_trace_dispose(d); return; }
    if (__atomic_load_n(&t->done,__ATOMIC_ACQUIRE) && t->error) { desk_trace_dispose(d); return; }
    if (t->writing) {
        if (!__atomic_load_n(&t->done,__ATOMIC_ACQUIRE)) return;
        if (t->error || !t->remaining) { desk_trace_dispose(d); return; }
        if (d->animation.active || d->animation.hold.active) return;
        t->sequence++;
        t->writing=t->done=t->cancelled=t->worker=t->ready=t->initialized=t->sealed=0;
        t->jobs=t->mappings=t->pixel_error=t->incomplete=t->overflow=t->motions=0;
        t->pixel_used=0; t->overhead_ns=0; t->snapshot_pending=0;
        trace_start(d);
    }
    if (__atomic_load_n(&t->done,__ATOMIC_ACQUIRE) && t->error) { desk_trace_dispose(d); return; }
    trace_activate(d);
    if (!t->initialized) return;
    trace_snapshot_step(d);
    /* A snapshot still being copied belongs to the capture: END waits. */
    if (!t->motions || d->animation.active || d->animation.hold.active || t->snapshot_pending) return;
    /* END is always present, even when the payload filled the buffer. */
    unsigned incomplete=t->overflow; t->overflow=0;
    DESK_TRACE(d,DT_END,incomplete,t->motions,t->overhead_ns);
    t->incomplete=incomplete; t->write_remaining=t->remaining;
    t->writing=1;
    __atomic_store_n(&t->sealed,1,__ATOMIC_RELEASE);
    trace_worker_wake();
}
