/* Independently authored from Linux v6.1 r128_drv.h:481-549,
 * r128_cce.c:192-225 and r128_state.c:571-613. GPL-2.0-only.
 * Source audit and the unresolved owner boundary are recorded in the design.
 * Never accepts client packets, never starts a DMA engine or changes a GART. */
#include <ciuki/kernel.h>
#include "rage3d_ring.h"
#define BUFFER_OFFSET 0x0700u
#define BUFFER_CNTL 0x0704u
#define RPTR 0x0710u
#define WPTR 0x0714u
#define PM4_STAT 0x07b8u
#define MICRO_CNTL 0x07fcu
#define CACHE 0x0184u
#define DONE (1u << 31)
#define RING_MASK (R1283D_RING_WORDS - 1u)
static bool disjoint(struct render3d_extent a,struct render3d_extent b)
{ return (uint64_t)a.first+a.bytes<=b.first || (uint64_t)b.first+b.bytes<=a.first; }
static bool vm_extent(struct render3d_extent e)
{
    /* Linux's PCI GART covers the 32 MiB VM window above local VRAM. */
    return e.first>=0x02000000u && !(e.first&4095u) && e.bytes && !(e.bytes&4095u) &&
        (uint64_t)e.first+e.bytes<=0x04000000u;
}
static int shape(const struct r1283d_ring *r)
{
    if (!r || !r->locked || r->lost || !r->words || !r->vertices ||
        !r->io.read || !r->io.write || !r->io.now || !r->io.drain || !r->io.valid ||
        !vm_extent(r->command) || !vm_extent(r->vertex) || !disjoint(r->command,r->vertex) ||
        r->command.bytes<(R1283D_RING_WORDS+R1283D_RING_PAD_WORDS)*4u ||
        r->vertex.bytes<R1283D_VERTEX_WORDS*4u ||
        r->word_capacity<R1283D_RING_WORDS+R1283D_RING_PAD_WORDS ||
        r->vertex_capacity<R1283D_VERTEX_WORDS || r->tail>RING_MASK) return -EINVAL;
    uintptr_t commands=(uintptr_t)r->words,vertices=(uintptr_t)r->vertices;
    const unsigned command_bytes=(R1283D_RING_WORDS+R1283D_RING_PAD_WORDS)*4u;
    const unsigned vertex_bytes=R1283D_VERTEX_WORDS*4u;
    if ((commands&3u) || (vertices&3u) || commands>UINTPTR_MAX-command_bytes ||
        vertices>UINTPTR_MAX-vertex_bytes ||
        !(commands+command_bytes<=vertices || vertices+vertex_bytes<=commands)) return -EINVAL;
    return 0;
}
static int live(struct r1283d_ring *r)
{
    if (!r->io.valid(r->io.ctx)) return -ENODEV;
    /* Exactly Linux's 192BM mode, log2(4096 / 8), NOUPDATE. This module
     * deliberately refuses PIO, AGP setup and somebody else's ring. */
    if (r->io.read(r->io.ctx,BUFFER_CNTL)!=0x28000009u ||
        r->io.read(r->io.ctx,BUFFER_OFFSET)!=r->command.first ||
        r->io.read(r->io.ctx,MICRO_CNTL)!=(1u<<30) ||
        (r->io.read(r->io.ctx,WPTR)&~DONE)!=r->tail) return -ENODEV;
    return 0;
}
static int fail(struct r1283d_ring *r,int e)
{ r->lost=true; return e; }
static int wait_head(struct r1283d_ring *r,unsigned needed,uint64_t start,bool idle)
{
    for (unsigned i=0;i<R128_POLL_LIMIT;i++) {
        int e=live(r); if (e) return e;
        uint32_t head=r->io.read(r->io.ctx,RPTR);
        if (head>RING_MASK) return -EIO;
        uint32_t free=(head-r->tail-1u)&RING_MASK;
        if (!idle && free>=needed) return r->io.now(r->io.ctx)-start>=R128_WAIT_US ? -ETIMEDOUT : 0;
        if (idle && head==r->tail) {
            uint32_t status=r->io.read(r->io.ctx,PM4_STAT);
            if (status==UINT32_MAX) return -EIO;
            if ((status&0x0fffu)>=192 && !(status&0x80010000u))
                return r->io.now(r->io.ctx)-start>=R128_WAIT_US ? -ETIMEDOUT : 0;
        }
        if (r->io.now(r->io.ctx)-start>=R128_WAIT_US) return -ETIMEDOUT;
    }
    return -ETIMEDOUT;
}
static int idle_until(struct r1283d_ring *r,uint64_t start)
{
    int e=shape(r); if (e) return e;
    e=live(r); if (e) return fail(r,e);
    if (r->pending) {
        r->io.write(r->io.ctx,WPTR,r->tail|DONE);
        r->io.drain(r->io.ctx);
    }
    e=wait_head(r,0,start,true); if (e) return fail(r,e);
    uint32_t cache=r->io.read(r->io.ctx,CACHE);
    if (cache==UINT32_MAX) return fail(r,-EIO);
    r->io.write(r->io.ctx,CACHE,cache|0xffu);
    r->io.drain(r->io.ctx);
    for (unsigned i=0;i<R128_POLL_LIMIT;i++) {
        if (!r->io.valid(r->io.ctx)) return fail(r,-ENODEV);
        cache=r->io.read(r->io.ctx,CACHE);
        if (cache==UINT32_MAX) return fail(r,-EIO);
        if (!(cache&DONE)) {
            if (r->io.now(r->io.ctx)-start>=R128_WAIT_US) return fail(r,-ETIMEDOUT);
            r->pending=false; return 0;
        }
        if (r->io.now(r->io.ctx)-start>=R128_WAIT_US) break;
    }
    return fail(r,-ETIMEDOUT);
}
int r1283d_ring_idle(struct r1283d_ring *r)
{
    int e=shape(r); if (e) return e;
    return idle_until(r,r->io.now(r->io.ctx));
}
/* Only locally compiled state, saved state and a checked primitive reach
 * this function. Keep one unused word so full and empty never alias. */
static int publish(struct r1283d_ring *r,const uint32_t *words,unsigned count,uint64_t start)
{
    if (!count || count>RING_MASK) return -EINVAL;
    int e=wait_head(r,count,start,false); if (e) return fail(r,e);
    unsigned at=r->tail;
    for (unsigned i=0;i<count;i++) {
        r->words[at]=words[i];
        /* Early revisions fetch 32 words beyond the logical end. Mirror
         * every changed prefix word, including a publish crossing index 32. */
        if (at<32) r->words[R1283D_RING_WORDS+at]=words[i];
        at=(at+1)&RING_MASK;
    }
    r->io.drain(r->io.ctx); /* CPU stores visible before the doorbell */
    if (!r->io.valid(r->io.ctx)) return fail(r,-ENODEV);
    r->tail=at; r->pending=true;
    r->io.write(r->io.ctx,WPTR,at);
    if ((r->io.read(r->io.ctx,WPTR)&~DONE)!=at) return fail(r,-EIO);
    return 0;
}
int r1283d_ring_draw(struct r1283d_ring *r,const struct r1283d_device *d,
    const struct render3d_request *q,struct render3d_resource *const refs[R3D_REFS])
{
    /* Clear/copy/upload/readback are NOT implemented by this draw transport.
     * Refuse them atomically; never silently omit a requested operation. */
    int e=shape(r); if (e) return e;
    if (!q || !q->count || (q->flags&(R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_COPY))) return -EOPNOTSUPP;
    uint32_t commands[R1283D_STATE_WORDS+5],saved[R1283D_STATE_WORDS];
    unsigned n=0;
    e=r1283d_compile_state(d,q,refs,commands,&n); if (e) return e;
    unsigned stride=q->flags&R3D_TEXTURE1 ? 9 : 7;
    uint32_t primitive[5];
    e=r1283d_primitive_packet(r->vertex,r->vertex.first,q->count,stride==9 ? 0x189u : 0x89u,primitive);
    if (e) return e;
    /* Validate all vertex serializers before any register/DMA write. */
    for (unsigned first=0;first<q->count;first+=3) {
        uint32_t v[27],format; unsigned count;
        e=r1283d_vertex_words(q,first,v,&count,&format); if (e) return e;
    }
    uint64_t start=r->io.now(r->io.ctx);
    e=idle_until(r,start); if (e) return e;
    for (unsigned i=0;i<n;i+=2) {
        saved[i]=commands[i]; saved[i+1]=r->io.read(r->io.ctx,commands[i]*4u);
        if (!r->io.valid(r->io.ctx)) return fail(r,-ENODEV);
        unsigned reg=commands[i]*4u;
        if (saved[i+1]==UINT32_MAX && reg!=0x16cc && reg!=0x1ca8 && reg!=0x1d44)
            return fail(r,-EIO);
    }
    for (unsigned first=0;first<q->count;first+=3) {
        uint32_t v[27],format; unsigned count;
        (void)r1283d_vertex_words(q,first,v,&count,&format);
        for (unsigned i=0;i<count;i++) r->vertices[first*stride+i]=v[i];
    }
    memcpy(commands+n,primitive,sizeof(primitive));
    e=publish(r,commands,n+5,start);
    if (!e) { r->submissions++; e=idle_until(r,start); }
    /* A failed idle proof forbids further packets, restoration or reuse of
     * DMA memory. Retain the owner; a write to stop is not an idle proof. */
    if (e) return e;
    /* Cleanup gets one fresh bounded interval after the draw's idle proof,
     * matching the common owner's separate restoration budget. */
    start=r->io.now(r->io.ctx);
    e=publish(r,saved,n,start);
    if (!e) e=idle_until(r,start);
    if (!e) for (unsigned i=0;i<n;i+=2) {
        if (!r->io.valid(r->io.ctx)) { e=fail(r,-ENODEV); break; }
        if (r->io.read(r->io.ctx,saved[i]*4u)!=saved[i+1]) { e=fail(r,-EIO); break; }
    }
    if (!e && r->io.now(r->io.ctx)-start>=R128_WAIT_US) e=fail(r,-ETIMEDOUT);
    if (!e) { r->completed++; r->triangles+=q->count/3; }
    return e;
}
