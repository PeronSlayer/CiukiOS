/* Bounded task-context request arbitration. The existing IRQ transport waiter
 * is the executor's deferred continuation; no filesystem/pin work in IRQs.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "blkdev.h"
#include <ciuki/ledger.h>
#ifndef FS_HOST
#include <ciuki/kernel.h>
#endif

static struct fs_request_scope *contexts;
#ifdef FS_HOST
unsigned fs_host_request_lookups; /* fx-q3load: fs_request_current calls (tests/host/fs/q3load_paths.c) */
static pthread_mutex_t context_lock=PTHREAD_MUTEX_INITIALIZER;
static uintptr_t context_take(void) { pthread_mutex_lock(&context_lock); return 0; }
static void context_drop(uintptr_t f) { (void)f; pthread_mutex_unlock(&context_lock); }
#else
static uintptr_t context_take(void) { return irq_save(); }
static void context_drop(uintptr_t f) { irq_restore(f); }
#endif
static uintptr_t executor_id(void);
void fs_request_enter(struct fs_request_scope *s,const struct vfs_request *r) {
    uintptr_t f=context_take();
    *s=(struct fs_request_scope){contexts,executor_id(),r,0}; contexts=s;
#ifndef FS_HOST
    if (g_current) { s->outer=g_current->fs_scope; g_current->fs_scope=s; }
#endif
    context_drop(f);
}
void fs_request_leave(struct fs_request_scope *s) {
    uintptr_t f=context_take(); struct fs_request_scope **at=&contexts;
    while (*at && *at!=s) at=&(*at)->next;
    if (*at) {
        *at=s->next;
#ifndef FS_HOST
        /* The entering task's chain, innermost first; scopes normally leave in order. */
        struct task *owner=(struct task *)s->task;
        if (owner) {
            struct fs_request_scope **link=&owner->fs_scope;
            while (*link && *link!=s) link=&(*link)->outer;
            if (*link) *link=s->outer;
        }
#endif
    }
    context_drop(f);
}
const struct vfs_request *fs_request_current(void) {
#ifndef FS_HOST
    /* fx-q3load: the running task's innermost scope is the first entry the
     * list walk below would match (enter pushes at the head of both). It is
     * written only by that task's enter/leave with IF clear, so the read
     * needs no section; a cached Win32 read made 30 of these lookups, each
     * a timed IF-clear section. Before tasks exist the walk still serves. */
    if (g_current) {
        const struct fs_request_scope *own=g_current->fs_scope;
        if (g_current->cost) g_current->cost->scopes+=own ? 1 : 0; /* fx-q3io */
        return own ? own->request : 0;
    }
#endif
    uintptr_t f=context_take(), task=executor_id(); const struct vfs_request *r=0;
    for (struct fs_request_scope *s=contexts;s;s=s->next)
        if (s->task==task) { r=s->request; break; }
    context_drop(f);
#ifdef FS_HOST
    fs_host_request_lookups++; /* fx-q3load: host replays count the lookups */
#endif
    return r;
}
uintptr_t fs_task_token(void) { return executor_id(); }
int fs_request_check(void) {
    const struct vfs_request *r=fs_request_current();
    if (!r) return 0;
    if (r->cancelled && r->cancelled(r->arg)) return -VFS_ECANCELLED;
    uint64_t now=fs_request_now(r),end=fs_request_deadline(r);
    return now>=end ? -VFS_ETIMEOUT : 0;
}
void fs_request_wait(enum vfs_wait_reason reason,uint64_t begin,int error) {
#ifndef FS_HOST
    if (g_current && g_current->win32) g_current->w32_wait_kind=reason;
#endif
    const struct vfs_request *r=fs_request_current(); if (!r || !r->wait) return;
    uint64_t elapsed=fs_request_now(r)-begin;
    if ((elapsed || error) && (!r->wait->valid || !r->wait->outcome)) {
        uint32_t drives=r->wait->drives;
        *r->wait=(struct vfs_wait_info){r->owner,elapsed,drives,reason,error,true};
    }
}
bool blk_request_interrupted(void) { return fs_request_check()!=0; }
uint32_t blk_request_remaining_ms(void) {
    const struct vfs_request *r=fs_request_current(); if (!r) return UINT32_MAX;
    uint64_t now=fs_request_now(r);
    uint64_t end=fs_request_deadline(r);
    if (now>=end || (r->cancelled && r->cancelled(r->arg))) return 0;
    uint64_t left=(end-now)/1000+((end-now)%1000!=0);
    return left>UINT32_MAX ? UINT32_MAX : (uint32_t)left;
}

#ifdef FS_HOST
static pthread_mutex_t pool_init_lock=PTHREAD_MUTEX_INITIALIZER;
static fs_lock pool_lock=PTHREAD_MUTEX_INITIALIZER;
#else
static fs_lock pool_lock;
#endif
static bool pool_initialized;
static struct blk_request *pool;
void blk_queue_record(const char *,const struct blk_queue_stats *) __attribute__((weak));
static void pool_init(void) {
#ifndef FS_HOST
    fs_lock_init(&pool_lock);
    pool=fs_contig_alloc(sizeof(*pool)*BLKREQ_CAPACITY);
    if (pool) mm_claim(V2P(pool),(sizeof(*pool)*BLKREQ_CAPACITY+4095)/4096,MM_IO_REQUEST);
#else
    pool=calloc(BLKREQ_CAPACITY,sizeof(*pool));
#endif
    if (pool) for (unsigned i=0;i<BLKREQ_CAPACITY;i++) fs_event_init(&pool[i].event);
}
static void initialize(void) {
#ifdef FS_HOST
    pthread_mutex_lock(&pool_init_lock);
    if (!pool_initialized) { pool_initialized=true; pool_init(); }
    pthread_mutex_unlock(&pool_init_lock);
#else
    /* Boot and all allocation-capable callers run on this single CPU. Mark
     * before allocation; an interrupt never enters request preparation. */
    if (!pool_initialized) { pool_initialized=true; pool_init(); }
#endif
}
#ifdef FS_HOST
int blk_request_pool_host_cleanup(void) {
    /* Fixture boundary only: no concurrent callers or live queue workers.
     * A terminal but unreleased record still owns its completion event. */
    pthread_mutex_lock(&pool_init_lock);
    fs_lock_take(&pool_lock);
    if (pool) {
        for (unsigned i=0;i<BLKREQ_CAPACITY;i++) if (pool[i].state!=BLK_FREE) {
            fs_lock_drop(&pool_lock); pthread_mutex_unlock(&pool_init_lock);
            return -FS_EBUSY;
        }
        for (unsigned i=0;i<BLKREQ_CAPACITY;i++) fs_event_destroy(&pool[i].event);
        free(pool); pool=0;
    }
    pool_initialized=false;
    fs_lock_drop(&pool_lock); pthread_mutex_unlock(&pool_init_lock);
    return 0;
}
#endif
static bool terminal(const struct blk_request *r) {
    return r->state==BLK_COMPLETED || r->state==BLK_CANCELLED;
}
#ifndef FS_HOST
/* fx-dosdisk: a controller queue's executor is device service (P_DEVICE:
 * the reserved high band of contract R2, under the shared 4 ms per 10 ms
 * device budget and its max-min demotion, f1-90). It issues each command and
 * continues it after the completion interrupt, which is service of a device
 * event and not ordinary-thread work (Win95 DDK, Multitasking: "The VMM
 * often raises the execution priority for a virtual machine that needs to
 * service a high-priority device event"; the reading already taken in
 * docs/validation/t23-theme-music-hang-2026-10-25.md).
 * As an ordinary-priority task (P_NORMAL until fx-dosdisk) it ran at the
 * level its requester lent, so each of its dispatches for a command (issue,
 * continuation after the interrupt, and in PIO again after every 2 KiB
 * burst, ata.c transfer_block) waited its turn among the ready tasks of
 * that level, or for the 100 ms starvation dispatch below a busier level
 * (tests/host/fs/wait_latency_test.c). QEMU acc-t23, where the PIIX3
 * channel is PIO: `[storage] vfs_hold ... task=dosvm op=read ... scope=file`
 * of 125-350 ms for a 4 KiB read and 50-60 ms for 512 bytes on image
 * 5cfff0de (50-370 ms on build 04876b55 of 2026-11-05), while barriers of
 * up to 8 KiB by the storage writer, whose requests are lent 24, took 2 ms
 * (median). Record: docs/validation/fx-dosdisk.md. A demoted executor keeps
 * the requester's donation (executor_lend below). The negative control of
 * the replay builds with -DBLK_EXECUTOR_CLASS=P_NORMAL. */
#ifndef BLK_EXECUTOR_CLASS
#define BLK_EXECUTOR_CLASS P_DEVICE
#endif
static void queue_timer(void *,uint32_t,unsigned);
static void queue_worker(void *arg) {
    struct blk_queue *q=arg;
    for (;;) {
        if (blk_queue_run_one(q)) { task_yield(); continue; }
        fs_lock_take(&q->lock);
        if (q->stopped && !q->head && !q->busy) {
            if (!ktimer_cancel(&q->report_timer)) {
                fs_lock_drop(&q->lock); task_yield(); continue;
            }
            q->worker=0; fs_event_wake(&q->changed); fs_lock_drop(&q->lock); task_exit(0);
        }
        fs_event_wait(&q->changed,&q->lock); fs_lock_drop(&q->lock);
    }
}
#endif
void blk_queue_init(struct blk_queue *q,const char *name,uint32_t max_bytes) {
    memset(q,0,sizeof(*q)); fs_lock_init(&q->lock); fs_event_init(&q->changed);
    q->name=name; q->max_bytes=max_bytes && max_bytes<BLKREQ_COMMAND_BYTES ? max_bytes : BLKREQ_COMMAND_BYTES;
    q->limit_bytes=q->max_bytes; q->last_record=fs_now_ms();
}
void blk_queue_set_limits(struct blk_queue *q,uint32_t max_bytes,uint32_t floor_bytes) {
    max_bytes-=max_bytes%BLKDEV_SECTOR_SIZE; floor_bytes-=floor_bytes%BLKDEV_SECTOR_SIZE;
    if (max_bytes<BLKDEV_SECTOR_SIZE) max_bytes=BLKDEV_SECTOR_SIZE;
    if (max_bytes>BLKREQ_COMMAND_BYTES) max_bytes=BLKREQ_COMMAND_BYTES;
    if (floor_bytes>max_bytes) floor_bytes=max_bytes;
    fs_lock_take(&q->lock);
    q->max_bytes=max_bytes; q->floor_bytes=floor_bytes;
    if (q->limit_bytes>max_bytes) q->limit_bytes=max_bytes;
    if (q->limit_bytes<floor_bytes) q->limit_bytes=floor_bytes;
    q->record_dirty=true; fs_lock_drop(&q->lock);
}
int blk_queue_start(struct blk_queue *q) {
    initialize(); if (!pool) return -FS_ENOMEM;
#ifndef FS_HOST
    if (q->worker) return 0;
    q->worker=task_create_kernel("storage-io",queue_worker,q,BLK_EXECUTOR_CLASS);
    if (!q->worker) return -FS_ENOMEM;
    q->report_generation=q->worker->generation;
    task_start(q->worker);
    ktimer_arm(&q->report_timer,deadline_after_ms(5000),0,q,&q->report_generation,queue_timer);
#else
    (void)q;
#endif
    return 0;
}
int blk_queue_destroy(struct blk_queue *q) {
    fs_lock_take(&q->lock);
    if (q->busy || q->head || q->requests) { fs_lock_drop(&q->lock); return -FS_EBUSY; }
    q->stopped=true; fs_event_wake(&q->changed);
    while (q->worker) fs_event_wait(&q->changed,&q->lock);
    fs_lock_drop(&q->lock);
    fs_event_destroy(&q->changed); fs_lock_destroy(&q->lock); return 0;
}
/* f0-49: records promised to reservations, and those currently prepared. */
static unsigned reserved_total, reserved_used;
int blk_request_reserve(struct blk_reservation *res,unsigned count) {
    if (!res || res->live || !count || count>BLKREQ_CAPACITY) return -FS_EINVAL;
    initialize(); if (!pool) return -FS_ENOMEM;
    fs_lock_take(&pool_lock);
    unsigned free=0;
    for (unsigned i=0;i<BLKREQ_CAPACITY;i++) free+=pool[i].state==BLK_FREE;
    int e=0;
    /* A promise must be satisfiable now, beside every earlier promise. */
    if (reserved_total+count>BLKREQ_CAPACITY || free<reserved_total-reserved_used+count) e=-FS_EAGAIN;
    else { reserved_total+=count; *res=(struct blk_reservation){.count=count,.live=true}; }
    fs_lock_drop(&pool_lock); return e;
}
int blk_request_unreserve(struct blk_reservation *res) {
    if (!res || !res->live) return -FS_EINVAL;
    fs_lock_take(&pool_lock);
    int e=res->used ? -FS_EBUSY : 0;
    if (!e) { reserved_total-=res->count; res->live=false; res->count=0; }
    fs_lock_drop(&pool_lock); return e;
}
static struct blk_request *prepare(struct blk_reservation *res,struct blkdev *d,enum blk_operation op,
    uint64_t lba,uint32_t bytes,void *buf,enum blk_priority priority,uint64_t frontier,
    uint32_t deadline,uint32_t timeout);
struct blk_request *blk_request_prepare(struct blkdev *d,enum blk_operation op,
    uint64_t lba,uint32_t bytes,void *buf,enum blk_priority priority,uint64_t frontier,
    uint32_t deadline,uint32_t timeout) {
    return prepare(0,d,op,lba,bytes,buf,priority,frontier,deadline,timeout);
}
struct blk_request *blk_request_prepare_reserved(struct blk_reservation *res,struct blkdev *d,
    enum blk_operation op,uint64_t lba,uint32_t bytes,void *buf,enum blk_priority priority,
    uint64_t frontier,uint32_t deadline,uint32_t timeout) {
    if (!res || !res->live) return 0;
    return prepare(res,d,op,lba,bytes,buf,priority,frontier,deadline,timeout);
}
static struct blk_request *prepare(struct blk_reservation *res,struct blkdev *d,enum blk_operation op,
    uint64_t lba,uint32_t bytes,void *buf,enum blk_priority priority,uint64_t frontier,
    uint32_t deadline,uint32_t timeout) {
    if (!d || (unsigned)op>BLK_FLUSH || (unsigned)priority>=BLK_PRIORITIES || !timeout ||
        timeout>INT32_MAX || (op==BLK_FLUSH ? bytes!=0 :
        (!buf || !bytes || !d->sector_size || bytes%d->sector_size ||
         blkdev_range(d,lba,bytes/d->sector_size)))) return 0;
    initialize(); if (!pool) return 0;
    struct blk_queue *q=d->queue;
    if (q) {
        fs_lock_take(&q->lock);
        if (q->stopped) { fs_lock_drop(&q->lock); return 0; }
    }
    fs_lock_take(&pool_lock); struct blk_request *r=0;
    unsigned free=0, first=BLKREQ_CAPACITY;
    for (unsigned i=0;i<BLKREQ_CAPACITY;i++) if (pool[i].state==BLK_FREE) { if (!free++) first=i; }
    /* Unused promised records are never consumed by ordinary callers. */
    bool admitted=res ? res->used<res->count && free : free>reserved_total-reserved_used;
    if (admitted && first<BLKREQ_CAPACITY) {
        r=&pool[first]; memset(r,0,offsetof(struct blk_request,event));
        r->device=d; r->queue=d->queue; r->operation=op; r->lba=lba;
        r->length=bytes; r->buffer=buf; r->generation=d->media_generation;
        r->priority=priority; r->frontier=frontier; r->deadline=deadline;
        r->timeout=timeout; r->state=BLK_PREPARED;
        r->failfast=op==BLK_READ && priority==BLK_SPECULATIVE; /* fx-ataerr round 2: REQ_RAHEAD */
        if (res) { r->reservation=res; res->used++; reserved_used++; }
    }
    fs_lock_drop(&pool_lock);
    if (r) r->context=fs_request_current();
    if (q) {
        if (r) q->requests++; else q->stats.backpressure++;
        fs_lock_drop(&q->lock);
    }
    return r;
}
static void finish(struct blk_request *r,int e) {
    /* Called by the thread executor only, after the lower layer proved DMA
     * stopped and retired its pins. An issued write's real result wins over
     * a cancellation request; cancellation cannot claim it never happened. */
    r->result=e; r->completed=fs_now_ms();
    r->state=(r->cancel && !r->bytes) ? BLK_CANCELLED : BLK_COMPLETED;
#ifdef FS_HOST
    fs_event_wake(&r->event);
#else
    /* The executor's inherited priority ends with the request, on every
     * terminal transition and whoever performs it (a queued request
     * cancelled by another task included): revoked by the executor's name. */
    if (r->queue && r->queue->worker) fs_depend_revoke((uintptr_t)r->queue->worker,r);
    uint32_t flags=irq_save(); r->event.sequence++; irq_restore(flags);
    kwait_wake_io(&r->event.wait);
#endif
}
static int execute_raw(struct blk_request *r,uint32_t bytes) {
    struct blkdev *d=r->device;
    if (d->media_generation!=r->generation || d->quarantined) return -FS_EIO;
    if (r->operation==BLK_FLUSH) {
        int (*fn)(struct blkdev *)=d->request_flush ? d->request_flush : d->flush;
        return fn ? fn(d) : -FS_EROFS;
    }
    uint32_t n=bytes/d->sector_size;
    if (r->operation==BLK_READ) {
        int (*fn)(struct blkdev *,uint64_t,uint32_t,void *)=d->request_read ? d->request_read : d->read;
        return fn ? fn(d,r->lba+r->bytes/d->sector_size,n,(uint8_t *)r->buffer+r->bytes) : -FS_EINVAL;
    }
    int (*fn)(struct blkdev *,uint64_t,uint32_t,const void *)=d->request_write ? d->request_write : d->write;
    return fn ? fn(d,r->lba+r->bytes/d->sector_size,n,(uint8_t *)r->buffer+r->bytes) : -FS_EROFS;
}
static uintptr_t executor_id(void) {
#ifdef FS_HOST
    return (uintptr_t)pthread_self();
#else
    return (uintptr_t)g_current;
#endif
}
/* fx-ataerr round 2: the requests each task is executing, innermost first
 * (a logical provider's request may execute a physical one in the same
 * task). The lower layer reports a failed command's completed prefix
 * (blk_request_partial) and asks whether it serves a read-ahead
 * (blk_request_failfast) against the innermost entry of its own task. */
struct blk_execution {
    struct blk_execution *next;
    uintptr_t task;
    const struct blk_request *request;
    uint32_t partial;
};
static struct blk_execution *executions;
static struct blk_execution *execution_current(uintptr_t task) {
    for (struct blk_execution *x=executions;x;x=x->next) if (x->task==task) return x;
    return 0;
}
void blk_request_partial(uint32_t sectors) {
    uintptr_t f=context_take();
    struct blk_execution *x=execution_current(executor_id());
    if (x) x->partial=sectors;
    context_drop(f);
}
bool blk_request_failfast(void) {
    uintptr_t f=context_take();
    struct blk_execution *x=execution_current(executor_id());
    bool failfast=x && x->request->failfast;
    context_drop(f);
    return failfast;
}
/* G30: device byte totals for System Monitor (call 70, disk_read_kib and
 * disk_write_kib). Diagnostic; kernel code is not preempted, and a torn
 * update under FS_HOST threads only loses a sample. */
uint64_t g_blk_read_bytes,g_blk_write_bytes;
/* *good: bytes of a failed read/write command that completed before its
 * error (blk_request_partial), always less than bytes; 0 on success. */
static int execute(struct blk_request *r,uint32_t bytes,uint32_t *good) {
    struct fs_request_scope scope; fs_request_enter(&scope,r->context);
    fs_lock_take(&pool_lock); r->executor=executor_id(); fs_lock_drop(&pool_lock);
    struct blk_execution x={0,executor_id(),r,0};
    uintptr_t f=context_take(); x.next=executions; executions=&x; context_drop(f);
    int result=fs_request_check();
    if (!result) result=execute_raw(r,bytes);
    f=context_take();
    struct blk_execution **at=&executions; while (*at && *at!=&x) at=&(*at)->next;
    if (*at) *at=x.next;
    context_drop(f);
    if (!result) {
        if (r->operation==BLK_READ) g_blk_read_bytes+=bytes;
        else if (r->operation==BLK_WRITE) g_blk_write_bytes+=bytes;
    }
    bool stale=r->device->media_generation!=r->generation || r->device->quarantined;
    if (!result && stale) result=-FS_EIO;
    *good=0;
    if (result && !stale && r->operation!=BLK_FLUSH && x.partial &&
        x.partial<bytes/r->device->sector_size) {
        *good=x.partial*r->device->sector_size;
        if (r->operation==BLK_READ) g_blk_read_bytes+=*good;
        else g_blk_write_bytes+=*good;
    }
    fs_lock_take(&pool_lock); r->executor=0; fs_lock_drop(&pool_lock);
    fs_request_leave(&scope);
    return result;
}
int blk_request_submit(struct blk_request *r) {
    if (!r || r->state!=BLK_PREPARED) return -FS_EINVAL;
    struct blk_queue *q=r->queue; r->enqueued=fs_now_ms(); r->serviced=r->enqueued;
    if (!q) { r->state=BLK_QUEUED; return 0; }
    fs_lock_take(&q->lock);
    if (q->stopped) { fs_lock_drop(&q->lock); return -FS_EIO; }
    r->order=++q->sequence; r->state=BLK_QUEUED;
    struct blk_request **at=&q->head; while (*at) at=&(*at)->next;
    *at=r; fs_event_wake(&q->changed); fs_lock_drop(&q->lock); return 0;
}
/* A flush/dependency frontier fences only its own device/generation. Demand
 * reads of unrelated files can pass writes, never a dependency predecessor. */
static bool eligible(struct blk_queue *q,struct blk_request *r) {
    for (struct blk_request *p=q->head;p && p!=r;p=p->next) {
        if (p->device!=r->device || p->generation!=r->generation) continue;
        if (p->operation==BLK_FLUSH || r->operation==BLK_FLUSH ||
            (r->operation==BLK_WRITE && p->operation==BLK_WRITE && p->frontier!=r->frontier)) return false;
        if (r->operation!=BLK_FLUSH && p->operation!=BLK_FLUSH) {
            uint64_t a=p->lba+p->bytes/p->device->sector_size,b=r->lba+r->bytes/r->device->sector_size;
            uint32_t pn=(p->length-p->bytes)/p->device->sector_size,rn=(r->length-r->bytes)/r->device->sector_size;
            if (a<b+rn && b<a+pn && (p->operation==BLK_WRITE || r->operation==BLK_WRITE)) return false;
        }
    }
    return true;
}
static unsigned rank(struct blk_queue *q,struct blk_request *r,uint32_t now) {
    if (now-(r->bytes ? r->serviced : r->enqueued)>=BLKREQ_PROMOTE_MS) return 0;
    if (r->operation!=BLK_READ) {
        bool after=false,barrier=r->operation==BLK_FLUSH;
        for (struct blk_request *p=q->head;p;p=p->next) {
            if (p==r) { after=true; continue; }
            if (!after || p->device!=r->device || p->generation!=r->generation) continue;
            if (p->operation==BLK_FLUSH) barrier=true;
            if (p->priority==BLK_DEMAND) {
                uint64_t a=r->lba+r->bytes/r->device->sector_size,b=p->lba+p->bytes/p->device->sector_size;
                uint32_t an=(r->length-r->bytes)/r->device->sector_size,bn=(p->length-p->bytes)/p->device->sector_size;
                if (barrier || (a<b+bn && b<a+an)) return BLK_DEMAND+2;
            }
        }
    }
    if (r->operation==BLK_READ && r->priority==BLK_DEMAND && r->context && r->context->urgent_reader) return 1;
    /* fx-23: idle-class maintenance reads wait behind every other request
     * (ionice -c3, THREAD_MODE_BACKGROUND_BEGIN); the age promotion above
     * still bounds their wait to BLKREQ_PROMOTE_MS. */
    if (r->operation==BLK_READ && r->context && r->context->background) return BLK_PRIORITIES+2;
    return (unsigned)r->priority+2;
}
static bool better(struct blk_queue *q,struct blk_request *a,struct blk_request *b,uint32_t now) {
    if (!b) return true;
    unsigned ar=rank(q,a,now),br=rank(q,b,now);
    if (ar!=br) return ar<br;
    if ((ar==1 || ar==BLK_DEMAND+2) && a->deadline && b->deadline && a->deadline!=b->deadline)
        return (int32_t)(a->deadline-b->deadline)<0;
    return a->order<b->order;
}
static void unlink_request(struct blk_queue *q,struct blk_request *r) {
    struct blk_request **at=&q->head; while (*at && *at!=r) at=&(*at)->next;
    if (*at) *at=r->next;
    r->next=0;
}
static int pre_dispatch_error(const struct blk_request *r,uint32_t now) {
    /* Device invalidation wins even if the waiter cancels before the worker
     * runs. An undispatched command's queue age alone is not an I/O error. */
    if (r->generation!=r->device->media_generation || r->device->quarantined) return -FS_EIO;
    if (r->cancel) return -FS_EAGAIN;
    return now-r->enqueued>=r->timeout ? -VFS_ETIMEOUT : 0;
}
bool blk_queue_run_one(struct blk_queue *q) {
    fs_lock_take(&q->lock);
    if (q->busy || !q->head) { fs_lock_drop(&q->lock); return false; }
    uint32_t now=fs_now_ms(); struct blk_request *r=0;
    for (struct blk_request *p=q->head;p;p=p->next)
        if (eligible(q,p) && better(q,p,r,now)) r=p;
    if (!r) { fs_lock_drop(&q->lock); return false; }
    unlink_request(q,r);
    int pre_error=pre_dispatch_error(r,now);
    if (pre_error) {
        if (now-r->enqueued>=r->timeout) q->stats.timeouts++;
        q->stats.cancelled++; q->record_dirty=true; finish(r,pre_error); fs_event_wake(&q->changed); fs_lock_drop(&q->lock); return true;
    }
    q->busy=true; q->active=r; r->state=BLK_ISSUED; if (!r->bytes) r->started=now;
    uint32_t bytes=r->length-r->bytes;
    if (bytes>q->limit_bytes) { bytes=q->limit_bytes; q->stats.split++; }
    bytes-=bytes%r->device->sector_size;
    if (!bytes && r->operation!=BLK_FLUSH) bytes=r->device->sector_size;
    struct blk_request *merged=0;
    /* Only an explicitly shared live pin can authorize a combined command.
     * Ordinary independently owned request buffers are never concatenated. */
    if (r->operation!=BLK_FLUSH && !r->bytes && bytes==r->length &&
        r->pin_owner && r->pin_owner->ticket) {
        for (struct blk_request *p=q->head;p;p=p->next) {
            if (p->operation==r->operation && p->device==r->device &&
                p->generation==r->generation && p->priority==r->priority &&
                p->frontier==r->frontier && p->context==r->context && p->pin_owner==r->pin_owner &&
                p->failfast==r->failfast && !p->bytes && !p->cancel && eligible(q,p) &&
                p->lba==r->lba+r->length/r->device->sector_size &&
                (uint8_t *)r->buffer+r->length==p->buffer &&
                p->length<=q->limit_bytes-bytes) {
                merged=p; unlink_request(q,p); p->state=BLK_ISSUED;
                p->started=now; bytes+=p->length; q->stats.merged++; break;
            }
        }
    }
    q->stats.issued++;
    fs_lock_drop(&q->lock);
    uint32_t good;
    int e=execute(r,bytes,&good); /* sleeps with IF=1; lower IRQ only wakes this continuation */
    fs_lock_take(&q->lock);
    q->record_dirty=true;
    uint32_t elapsed=fs_now_ms()-now;
    struct blkdev_stats *stats=&r->device->stats;
    unsigned bin=elapsed<2 ? 0 : elapsed<8 ? 1 : elapsed<32 ? 2 : 3;
    stats->service[bin]++;
    if (elapsed>stats->service_max_ms) stats->service_max_ms=elapsed;
    unsigned unit=r->device->stats_unit;
    if (unit<2) { q->stats.device[unit]=*stats; q->stats.device_seen[unit]=true; }
    r->serviced=fs_now_ms();
    if (r->generation!=r->device->media_generation && !e) e=-FS_EIO;
    /* Adaptive command size for reader fairness (C3): shrink after a slow
     * command, grow back after fast ones. The floor is one page, never one
     * sector: on the T23 (image 3d18f2db) one slow command early in the boot
     * ratcheted the limit to 512 bytes for the whole session, every request
     * was split into single-sector commands and the disk became unusable
     * (Files, DOS game loading). Real IDE command overhead dominates small
     * transfers; QEMU hides it. */
    uint32_t floor=BLKREQ_MIN_COMMAND_BYTES<r->device->sector_size ? r->device->sector_size : BLKREQ_MIN_COMMAND_BYTES;
    /* f1-96: a pinned controller floor (USB full speed) is not shrunk by
     * the reader budget; C3 reports such slow source commands instead. */
    if (q->floor_bytes>floor) floor=q->floor_bytes;
    if (floor>q->max_bytes) floor=q->max_bytes;
    /* A lone sequential reader has nobody to yield the device to. Service
     * time includes seek/IRQ scheduling and bounce overhead, not just bytes.
     * Do not extrapolate that fixed cost into a permanent 4 KiB limit.
     * Restore throughput after the contending reader has drained. */
    bool competing=false;
    for (struct blk_request *p=q->head;p;p=p->next)
        if (p->priority==BLK_DEMAND && eligible(q,p)) { competing=true; break; }
    if (!e && r->operation!=BLK_FLUSH && !competing) q->limit_bytes=q->max_bytes;
    else if (!e && elapsed>BLKREQ_READER_MS/2 && bytes>floor) {
        uint32_t limit=(uint32_t)((uint64_t)bytes*(BLKREQ_READER_MS/2)/elapsed);
        limit-=limit%r->device->sector_size;
        if (limit<floor) limit=floor;
        if (limit<q->limit_bytes) q->limit_bytes=limit;
    } else if (!e && elapsed<=BLKREQ_READER_MS/4 && bytes>=q->limit_bytes && q->limit_bytes<q->max_bytes) {
        uint32_t limit=q->limit_bytes*2;
        q->limit_bytes=limit>q->max_bytes ? q->max_bytes : limit;
    }
    /* fx-ataerr round 2: a failed command's completed prefix (good bytes)
     * completes first, as scsi_io_completion ends good_bytes before failing
     * the rest: a merged request wholly inside it succeeds, the request
     * that holds the failed sector keeps the bytes before it. */
    uint32_t mine=merged ? r->length : bytes;
    int mine_error=e;
    if (!e) r->bytes+=mine;
    else if (good) {
        r->bytes+=good<mine ? good : mine;
        if (merged && good>=mine) mine_error=0;
    }
    if (merged) {
        if (!e) merged->bytes=merged->length;
        else if (good>mine) merged->bytes=good-mine;
        finish(merged,e);
    }
    /* No retry of an issued error, including a partially completed write. */
    if (mine_error || r->bytes==r->length || r->cancel) {
        if (r->cancel) q->stats.cancelled++;
        finish(r,mine_error ? mine_error : r->cancel && r->bytes<r->length ? -FS_EAGAIN : 0);
    } else {
        r->state=BLK_QUEUED; r->next=q->head; q->head=r;
    }
    q->active=0; q->busy=false; fs_event_wake(&q->changed); fs_lock_drop(&q->lock);
    return true;
}
/* T23 trial 2ca3b0b6 (R2 request donation): a queued request is executed
 * by its controller's "storage-io" task, then an ordinary-priority (7)
 * worker (device class since fx-dosdisk, BLK_EXECUTOR_CLASS above; the
 * donation now matters while the device budget has demoted it), which
 * must run twice per command (issue, then the continuation after the
 * completion interrupt). Its waiters slept on an event without an owner, so
 * under a busy CPU the worker waited for the 100 ms starvation dispatch at
 * each step: the trial's ata0 svc_max_ms=105 and usb-storage svc_max_ms=1079
 * while an appearance change kept idle_pm at 0. Device service is not
 * ordinary work in the reference model (Win95 DDK, Multitasking: the VMM
 * raises the execution priority that services a device event; R2: donation
 * follows request dependencies). The waiter names the executor
 * (ksync_depend), which runs at the waiter's level, transitively, until the
 * request finishes. Cleared only by the replay's negative control
 * (docs/validation/t23-theme-music-hang-2026-10-25.md). */
static bool executor_donation=true;
#ifndef FS_HOST
static bool executor_lend(struct blk_queue *q,struct blk_request *r) {
    struct task *executor=q->worker;
    if (!executor_donation || !executor || terminal(r)) return false;
    fs_depend((uintptr_t)executor,r,FS_DEPEND_IO); return true;
}
static void executor_withdraw(void) { fs_depend(0,0,0); }
#else
/* Host queues have no executor task; requesters run their own commands. */
static bool executor_lend(struct blk_queue *q,struct blk_request *r) { (void)q; (void)r; (void)executor_donation; return false; }
static void executor_withdraw(void) { }
#endif
int blk_request_wait(struct blk_request *r) {
    if (!r || r->state==BLK_PREPARED || r->state==BLK_FREE) return -FS_EINVAL;
    if (!r->queue) {
        if (r->state==BLK_QUEUED) {
            r->state=BLK_ISSUED; r->started=fs_now_ms(); int e=0;
            while (!e && r->bytes<r->length && !r->cancel) {
                uint32_t take=r->length-r->bytes, good; if (take>BLKREQ_COMMAND_BYTES) take=BLKREQ_COMMAND_BYTES;
                e=execute(r,take,&good); r->bytes+=e ? good : take;
            }
            uint32_t none;
            if (r->operation==BLK_FLUSH && !r->cancel) e=execute(r,0,&none);
            finish(r,e ? e : r->cancel ? -FS_EAGAIN : 0);
        }
        return r->result;
    }
    struct blk_queue *q=r->queue;
    const struct vfs_request *context=r->context;
    uint64_t begin=context ? fs_request_now(context) : 0;
    bool lent=false;
    for (;;) {
        int interrupted=fs_request_check();
        if (interrupted) (void)blk_request_cancel(r);
        /* Named before the queue lock, renewed on every wake: an edge that
         * would close a cycle (the executor queued for that lock) donates
         * nothing and is retried; an unchanged edge is a no-op. */
        if (executor_lend(q,r)) lent=true;
        fs_lock_take(&q->lock);
        if (terminal(r)) {
            int e=r->result; fs_lock_drop(&q->lock);
            if (lent) executor_withdraw();
            fs_request_wait(VFS_WAIT_TRANSPORT,begin,interrupted);
            return interrupted && !fs_error_device(e) && (e || r->operation==BLK_READ) ? interrupted : e;
        }
        if (context) {
            fs_lock_drop(&q->lock);
            if (!q->worker && blk_queue_run_one(q)) continue;
            fs_request_pause(context); continue;
        }
        if (q->worker) {
            fs_event_wait(&r->event,&q->lock); fs_lock_drop(&q->lock); continue;
        }
        if (q->busy) {
#ifdef FS_HOST
            struct timespec end; clock_gettime(CLOCK_REALTIME,&end); end.tv_sec++;
            uint32_t sequence=__atomic_load_n(&q->changed.sequence,__ATOMIC_ACQUIRE);
            fs_lock_drop(&q->lock); pthread_mutex_lock(&q->changed.mutex);
            if (sequence==__atomic_load_n(&q->changed.sequence,__ATOMIC_ACQUIRE))
                (void)pthread_cond_timedwait(&q->changed.changed,&q->changed.mutex,&end);
            pthread_mutex_unlock(&q->changed.mutex); fs_lock_take(&q->lock);
#else
            fs_event_wait(&q->changed,&q->lock);
#endif
        }
        fs_lock_drop(&q->lock);
        blk_queue_run_one(q);
    }
}
bool blk_request_cancel(struct blk_request *r) {
    if (!r) return false;
    struct blk_queue *q=r->queue; if (q) fs_lock_take(&q->lock);
    bool accepted=!terminal(r) && r->state!=BLK_FREE;
    if (accepted) {
        r->cancel=true;
        if (r->state==BLK_PREPARED) finish(r,-FS_EAGAIN);
        else if (q && r->state==BLK_QUEUED) {
            unlink_request(q,r); q->stats.cancelled++; q->record_dirty=true;
            finish(r,pre_dispatch_error(r,fs_now_ms()));
        }
    }
    if (q) { fs_event_wake(&q->changed); fs_lock_drop(&q->lock); }
    return accepted;
}
int blk_request_release(struct blk_request *r) {
    if (!r || !terminal(r)) return -FS_EBUSY;
    struct blk_queue *q=r->queue;
    fs_lock_take(&pool_lock); r->state=BLK_FREE;
    if (r->reservation) { r->reservation->used--; reserved_used--; r->reservation=0; }
    fs_lock_drop(&pool_lock);
    if (q) { fs_lock_take(&q->lock); q->requests--; fs_event_wake(&q->changed); fs_lock_drop(&q->lock); }
    return 0;
}
void blk_queue_cancel_device(struct blk_queue *q,struct blkdev *d) {
    if (!q) return;
    fs_lock_take(&q->lock);
    for (struct blk_request *r=q->head;r;r=r->next) if (r->device==d) r->cancel=true;
    if (q->active && q->active->device==d) q->active->cancel=true;
    fs_event_wake(&q->changed); fs_lock_drop(&q->lock);
}
static void snapshot_locked(struct blk_queue *q,struct blk_queue_stats *s) {
    *s=q->stats; memset(s->depth,0,sizeof(s->depth));
    s->oldest_ms=0; s->limit_bytes=q->limit_bytes;
    uint32_t now=fs_now_ms();
    for (struct blk_request *r=q->head;r;r=r->next) {
        s->depth[r->priority]++; uint32_t age=now-r->enqueued;
        if (age>s->oldest_ms) s->oldest_ms=age;
    }
    if (q->active) {
        s->depth[q->active->priority]++;
        uint32_t age=now-q->active->enqueued; if (age>s->oldest_ms) s->oldest_ms=age;
    }
}
void blk_queue_snapshot(struct blk_queue *q,struct blk_queue_stats *s) {
    fs_lock_take(&q->lock); snapshot_locked(q,s); fs_lock_drop(&q->lock);
}
static void record_queue(struct blk_queue *q,const struct blk_queue_stats *snapshot) {
    const struct blk_queue_stats s=*snapshot;
    if (blk_queue_record) blk_queue_record(q->name,&s);
#ifndef FS_HOST
    klog("[storage] queue name=%s depth=%u/%u/%u age_ms=%u issued=%llu merged=%llu split=%llu cancelled=%llu timeout=%llu backpressure=%llu limit=%u",
        q->name,s.depth[0],s.depth[1],s.depth[2],s.oldest_ms,s.issued,s.merged,s.split,s.cancelled,s.timeouts,s.backpressure,s.limit_bytes);
    for (unsigned unit=0;unit<2;unit++) if (s.device_seen[unit]) {
        const struct blkdev_stats *d=&s.device[unit];
        klog_periodic("[storage] queue name=%s unit=%u dma=%llu pio=%llu svc=%u/%u/%u/%u svc_max_ms=%u",
            q->name,unit,d->dma,d->pio,d->service[0],d->service[1],d->service[2],d->service[3],d->service_max_ms);
    }
#endif
}
/* Queue lock held. */
static bool record_due(const struct blk_queue *q,uint32_t now) {
    if (!(q->head || q->busy || q->record_dirty) || now-q->last_record<BLK_RECORD_MS) return false;
    const struct blk_queue_stats *s=&q->stats,*r=&q->recorded;
    if (q->head || q->busy || s->issued-r->issued>=BLK_RECORD_BURST || s->cancelled!=r->cancelled ||
        s->timeouts!=r->timeouts || s->backpressure!=r->backpressure || s->split!=r->split || q->limit_bytes!=r->limit_bytes)
        return true;
    return now-q->last_record>=BLK_RECORD_IDLE_MS;
}
static void record_taken(struct blk_queue *q,uint32_t now,struct blk_queue_stats *s) {
    q->last_record=now; snapshot_locked(q,s); q->record_dirty=false;
    q->recorded=q->stats; q->recorded.limit_bytes=q->limit_bytes;
}
void blk_queue_poll(struct blk_queue *q) {
    struct blk_queue_stats s; uint32_t now=fs_now_ms();
    fs_lock_take(&q->lock);
    bool report=record_due(q,now);
    if (report) record_taken(q,now,&s);
    fs_lock_drop(&q->lock);
    if (report) record_queue(q,&s);
}
#if !defined(FS_HOST) || defined(BLKREQ_HOST_TIMERS)
/* Deferred timer context: never block on a controller or allocate. This
 * reports even a submit-only request whose executor is stuck in hardware.
 * The f0-46 work consumer uses nonblocking record publication. */
static void queue_timer(void *arg,uint32_t generation,unsigned kind) {
    (void)kind;
    struct blk_queue *q=arg; struct blk_queue_stats s;
    if (generation!=q->report_generation || q->stopped) return;
    if (!fs_lock_try_take(&q->lock)) {
        ktimer_arm(&q->report_timer,deadline_after_ms(1),0,q,&q->report_generation,queue_timer); return;
    }
    uint32_t now=fs_now_ms();
    bool report=record_due(q,now);
    if (report) record_taken(q,now,&s);
    fs_lock_drop(&q->lock);
    if (report) record_queue(q,&s);
    if (!q->stopped) ktimer_arm(&q->report_timer,deadline_after_ms(BLK_RECORD_MS),0,q,&q->report_generation,queue_timer);
}
#endif
int blkdev_request(struct blkdev *d,enum blk_operation op,uint64_t lba,uint32_t n,
                   void *buf,enum blk_priority priority,uint64_t frontier) {
    return blkdev_request_ex(d,op,lba,n,buf,priority,frontier,0,0);
}
int blkdev_request_ex(struct blkdev *d,enum blk_operation op,uint64_t lba,uint32_t n,
                      void *buf,enum blk_priority priority,uint64_t frontier,unsigned flags,uint32_t *done) {
    if (done) *done=0;
    const struct vfs_request *context=fs_request_current();
    uint64_t begin=context ? fs_request_now(context) : 0;
    int interrupted=fs_request_check(); if (interrupted) return interrupted;
    if (!d || (unsigned)op>BLK_FLUSH || (unsigned)priority>=BLK_PRIORITIES) return -FS_EINVAL;
    if (d->quarantined) return -FS_EQUARANTINED;
    if (op!=BLK_FLUSH) {
        if (!buf) return -FS_EINVAL;
        int range=blkdev_range(d,lba,n); if (range) return range;
        if (n>UINT32_MAX/d->sector_size) return -FS_EINVAL;
    }
    for (unsigned depth=0;d->request_parent;depth++) {
        struct blkdev *parent=d->request_parent;
        if (depth>=4 || d->media_generation!=parent->media_generation ||
            parent->quarantined || lba>UINT64_MAX-d->request_offset) return -FS_EIO;
        if (op!=BLK_FLUSH) lba+=d->request_offset;
        d=parent;
        if (op!=BLK_FLUSH) { int range=blkdev_range(d,lba,n); if (range) return range; }
    }
    uint32_t now=fs_now_ms();
    uint32_t deadline=priority==BLK_DEMAND ? now+BLKREQ_READER_MS : 0;
    /* Mount views keep their read gates, trace/counters and error refresh
     * callbacks. Carry the submitting context through those synchronous
     * calldowns instead of silently replacing its frontier/priority with the
     * physical device wrapper's defaults. Context is per executing task,
     * including across a sleep; it is never a process-global current I/O. */
    initialize(); if (!pool) return -FS_ENOMEM;
    fs_lock_take(&pool_lock);
    uintptr_t executor=executor_id();
    bool failfast=(flags&BLKDEV_FAILFAST) && op==BLK_READ;
    for (unsigned i=0;i<BLKREQ_CAPACITY;i++) if (pool[i].executor==executor && executor) {
        priority=pool[i].priority; frontier=pool[i].frontier; deadline=pool[i].deadline;
        failfast|=pool[i].failfast && op==BLK_READ; /* a stacked read-ahead stays one */
        break;
    }
    fs_lock_drop(&pool_lock);
    uint32_t timeout=op==BLK_FLUSH ? 60000 : 30000;
    /* The waiter has a separate deadline/cancel context. Shortening the
     * device's queue timeout to that deadline would fabricate EIO when a
     * caller merely ran out of time before its command was dispatched. */
    struct blk_request *r=blk_request_prepare(d,op,lba,op==BLK_FLUSH ? 0 : n*d->sector_size,buf,
        priority,frontier,deadline,timeout);
    if (!r) return -FS_EAGAIN;
    if (failfast) r->failfast=true;
    int e=blk_request_submit(r);
    if (!e) e=blk_request_wait(r);
    else blk_request_cancel(r);
    interrupted=fs_request_check();
    if (interrupted && !fs_error_device(e) && (e || op==BLK_READ)) e=interrupted;
    fs_request_wait(VFS_WAIT_TRANSPORT,begin,interrupted);
    if (done && op!=BLK_FLUSH && r->state==BLK_COMPLETED) *done=e ? r->bytes/d->sector_size : n;
    (void)blk_request_release(r); return e;
}
int blkdev_read(struct blkdev *d,uint64_t lba,uint32_t n,void *buf) {
    return blkdev_request(d,BLK_READ,lba,n,buf,BLK_DEMAND,0);
}
int blkdev_write(struct blkdev *d,uint64_t lba,uint32_t n,const void *buf) {
    return blkdev_request(d,BLK_WRITE,lba,n,(void *)buf,BLK_BACKGROUND,0);
}
int blkdev_flush(struct blkdev *d) {
    return blkdev_request(d,BLK_FLUSH,0,0,0,BLK_BACKGROUND,0);
}
