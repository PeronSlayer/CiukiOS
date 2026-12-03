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
extern void desk_anim3d_trace(struct desktop *) __attribute__((weak));
struct desk_workload_trace {
    uint8_t *data;
    size_t used;
    unsigned remaining, sequence, motions, overflow, sealed;
    /* Only the writer touches the immutable sealed payload. done publishes
     * its final access; the frame thread can then reclaim/reset it. */
    unsigned writing, done, cancelled, incomplete, write_remaining;
    int error;
    uint64_t check, phase;
    uint64_t overhead_ns, sprite_px;
    uint32_t row[8192]; /* one stable row from a concurrently painting client */
    char directory[256];
};
static uint64_t trace_clock(struct desktop *d)
{ return d->time_ns ? d->time_ns() : d->now_ns; }
static void trace_u32(uint8_t *p, uint32_t v)
{ for (unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(i*8)); }
static void trace_u64(uint8_t *p, uint64_t v)
{ for (unsigned i=0;i<8;i++) p[i]=(uint8_t)(v>>(i*8)); }
static uint8_t *trace_record(struct desktop *d, unsigned type, size_t bytes)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!t || t->sealed || t->overflow) return NULL;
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
    if (!d->workload_trace || d->workload_trace->sealed) return;
    uint64_t start=trace_clock(d);
    if (type==DT_CHECK && n==2) { d->workload_trace->check=v[0]; d->workload_trace->phase=v[1]; }
    uint8_t *p=trace_record(d,type,(size_t)n*8u);
    if (p) for (unsigned i=0;i<n;i++) trace_u64(p+i*8u,v[i]);
    uint64_t end=trace_clock(d);
    if (end>=start) d->workload_trace->overhead_ns+=end-start;
}
void desk_trace_bytes(struct desktop *d, unsigned type, const void *data, size_t bytes)
{
    if (!d->workload_trace || d->workload_trace->sealed) return;
    uint64_t start=trace_clock(d);
    uint8_t *p=trace_record(d,type,bytes);
    if (p && bytes) memcpy(p,data,bytes);
    uint64_t end=trace_clock(d);
    if (end>=start) d->workload_trace->overhead_ns+=end-start;
}
/* RLE per row: (count,pixel) pairs, lossless ARGB, no addresses on disk.
 * A row is atomic. The strict cap includes incompressible photographs. */
static void trace_pixels(struct desktop *d, int slot, const uint32_t *pixels,
                         uint32_t width, uint32_t height, uint32_t stride)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!t || t->sealed || !pixels || !width || !height || stride<width*4ull) return;
    if (width>sizeof(t->row)/sizeof(t->row[0])) { t->overflow=1; return; }
    uint64_t start=trace_clock(d);
    for (uint32_t y=0;y<height && !t->overflow;y++) {
        /* Count and encode the SAME pixels. The producer may change its
         * shared surface between these passes; counting live memory then
         * encoding it again could write more runs than were reserved. */
        memcpy(t->row,(const uint8_t *)pixels+(size_t)y*stride,(size_t)width*4u);
        const uint32_t *row=t->row;
        unsigned runs=0;
        for (uint32_t x=0;x<width;) { uint32_t p=row[x++]; while (x<width && row[x]==p) x++; runs++; }
        uint8_t *out=trace_record(d,DT_PIXELS,32u+(size_t)runs*8u);
        if (!out) break;
        trace_u64(out,(uint64_t)(int64_t)slot); trace_u64(out+8,y);
        trace_u64(out+16,width); trace_u64(out+24,height); out+=32;
        for (uint32_t x=0;x<width;) {
            uint32_t first=x,p=row[x++]; while (x<width && row[x]==p) x++;
            trace_u32(out,x-first); trace_u32(out+4,p); out+=8;
        }
    }
    uint64_t end=trace_clock(d); if (end>=start) t->overhead_ns+=end-start;
}
void desk_trace_surface(struct desktop *d, int i)
{
    if (!d->workload_trace || d->workload_trace->sealed || i<0 || i>=DESK_CLIENTS) return;
    struct desk_client *c=&d->clients[i];
    trace_pixels(d,i,c->pixels,c->info.width,c->info.height,c->info.stride);
}
void desk_trace_image(struct desktop *d, int slot, const uint32_t *p, uint32_t w, uint32_t h, uint32_t stride)
{ trace_pixels(d,slot,p,w,h,stride); }
void desk_trace_windows(struct desktop *d, int pixels)
{
    if (!d->workload_trace || d->workload_trace->sealed) return;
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
static void trace_reset(struct desktop *d)
{
    struct desk_workload_trace *t=d->workload_trace;
    t->writing=t->done=t->cancelled=0; t->error=0;
    t->used=16; t->overflow=t->sealed=t->motions=0; t->overhead_ns=0; t->sprite_px=0;
    memcpy(t->data,"AWL1",4); trace_u32(t->data+4,1); trace_u32(t->data+8,DESK_TRACE_CAP); trace_u32(t->data+12,t->sequence);
    DESK_TRACE(d,DT_STATE,d->width,d->height,d->lfb_bytes_per_pixel,d->next_frame_ns,d->now_ns,
        d->accel_generation,d->vram_epoch,d->accel_caps,d->focus,d->mouse_x,d->mouse_y);
    if (t->check) DESK_TRACE(d,DT_CHECK,t->check,t->phase);
    desk_trace_windows(d,1);
}
int desk_trace_arm(struct desktop *d, unsigned n)
{
    if (n>DESK_TRACE_MAX_ANIMATIONS) return -EINVAL;
    if (!n) {
        if (d->workload_trace) {
            d->workload_trace->remaining=0;
            if (d->workload_trace->writing) __atomic_store_n(&d->workload_trace->cancelled,1,__ATOMIC_RELEASE);
            if (d->workload_trace->motions) desk_trace_idle(d);
            else desk_trace_dispose(d);
        }
        return 0;
    }
    if (d->workload_trace || d->animation.active || d->animation.hold.active) return -EBUSY;
    const char *path=d->sh.profile.documents;
    if (!path[0] || path[0]!='/') return -ENOENT;
    struct desk_workload_trace *t=calloc(1,sizeof(*t));
    if (!t) return -ENOMEM;
    t->data=malloc(DESK_TRACE_CAP);
    if (!t->data) { free(t); return -ENOMEM; }
    if (snprintf(t->directory,sizeof(t->directory),"%s",path)>=(int)sizeof(t->directory)) {
        free(t->data); free(t); return -ENAMETOOLONG;
    }
    t->remaining=n; d->workload_trace=t; trace_reset(d); return 0;
}
unsigned desk_trace_remaining(const struct desktop *d)
{ return d->workload_trace ? d->workload_trace->remaining : 0; }
void desk_trace_dispose(struct desktop *d)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!t) return;
    if (t->writing && !__atomic_load_n(&t->done,__ATOMIC_ACQUIRE)) {
        t->remaining=0;
        __atomic_store_n(&t->cancelled,1,__ATOMIC_RELEASE);
        return; /* Never join or free a blocked writer's buffer. */
    }
    free(t->data); free(t); d->workload_trace=NULL;
}
void desk_trace_begin(struct desktop *d, int kind, int client, struct desk_box from, struct desk_box to)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!t || t->sealed || (!t->remaining && !t->motions)) return;
    /* A replacement before the first idle flush belongs to the same
     * causal chain, even if it consumes the last requested motion. */
    if (t->remaining) t->remaining--;
    t->motions++;
    DESK_TRACE(d,DT_ANIMATION,kind,client,from.x,from.y,from.w,from.h,to.x,to.y,to.w,to.h);
    desk_trace_windows(d,0);
}
void desk_trace_request(struct desktop *d, int i, const struct ciuki_message *m)
{
    if (!d->workload_trace || d->workload_trace->sealed) return;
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
    if (!d->workload_trace || d->workload_trace->sealed) return;
    const struct desk_client *c=&d->clients[i];
    DESK_TRACE(d,DT_FIRST_PAINT,i,c->window_id,c->launched_ns,c->damage_ns,c->shown_ns);
}
void desk_trace_frame(struct desktop *d, int end, uint64_t measured_ns)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!t || t->sealed) return;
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
static void *trace_write(void *arg)
{
    struct desk_workload_trace *t=arg;
    char path[320];
    snprintf(path,sizeof(path),"%s/AnimationTrace-%u.awl",t->directory,t->sequence%DESK_TRACE_ROTATIONS);
    int error=0;
    int fd=-1;
    if (!__atomic_load_n(&t->cancelled,__ATOMIC_ACQUIRE)) fd=open(path,O_WRONLY|O_CREAT|O_TRUNC,0600);
    if (fd<0) error=errno ? errno : ECANCELED;
    else {
        size_t off=0;
        unsigned interruptions=0;
        while (off<t->used && !__atomic_load_n(&t->cancelled,__ATOMIC_ACQUIRE)) {
            size_t bytes=t->used-off;
            if (bytes>65536u) bytes=65536u;
            ssize_t n=write(fd,t->data+off,bytes);
            /* Cancellation is observable between calls, including a storm
             * of EINTR. Also cap consecutive interruptions without input. */
            if (n<0 && errno==EINTR && ++interruptions<1024u) {
                struct timespec retry={0,1000000}; nanosleep(&retry,NULL);
                continue;
            }
            if (n<=0) { error=n<0 ? errno : EIO; break; }
            interruptions=0; off+=(size_t)n;
        }
        if (close(fd) && !error) error=errno;
        if (__atomic_load_n(&t->cancelled,__ATOMIC_ACQUIRE)) error=ECANCELED;
        if (error) (void)unlink(path);
    }
    fprintf(stderr,"[desktop] animation-trace file=%s bytes=%u incomplete=%u error=%d remaining=%u overhead_us=%llu\n",
        path,(unsigned)t->used,t->incomplete,error,t->write_remaining,(unsigned long long)(t->overhead_ns/1000u));
    t->error=error;
    __atomic_store_n(&t->done,1,__ATOMIC_RELEASE); /* last access to t */
    return NULL;
}
void desk_trace_idle(struct desktop *d)
{
    struct desk_workload_trace *t=d->workload_trace;
    if (!t) return;
    if (t->writing) {
        if (!__atomic_load_n(&t->done,__ATOMIC_ACQUIRE)) return;
        if (t->error || !t->remaining) { desk_trace_dispose(d); return; }
        if (d->animation.active || d->animation.hold.active) return;
        t->sequence++; trace_reset(d);
    }
    if (!t->motions || d->animation.active || d->animation.hold.active) return;
    /* END is always present, even when the payload filled the buffer. */
    unsigned incomplete=t->overflow; t->overflow=0;
    DESK_TRACE(d,DT_END,incomplete,t->motions,t->overhead_ns);
    t->incomplete=incomplete; t->write_remaining=t->remaining;
    t->sealed=1; t->writing=1;
    int saved=errno;
    pthread_attr_t attr;
    int error=pthread_attr_init(&attr);
    if (!error) {
        error=pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED);
        if (!error) { pthread_t worker; error=pthread_create(&worker,&attr,trace_write,t); }
        pthread_attr_destroy(&attr);
    }
    if (error) { t->error=error; __atomic_store_n(&t->done,1,__ATOMIC_RELEASE); }
    errno=saved;
}
