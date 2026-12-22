/* SPDX-License-Identifier: MIT
 * Actual Mesa GL -> Savage -> original Linux verifier -> bounded DRM mock.
 * Packet assertions are independent of the GL implementation's counters. */
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include "ciuki_mesa.h"
#include "src/kernel/drivers/video/s3savage/mesa_drm.h"
#include <ciuki/abi.h>
#include "savage_drm.h"
#include "xmlconfig.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mesa_mock.h"
#include "savagecontext.h"
#include "savageioctl.h"
#include "main/context.h"
#include "main/varray.h"
#undef NDEBUG
#include <assert.h>
static int fail_command=-1,fail_malloc;
static void (*lock_hook)(int,drm_context_t);
static drm_hw_lock_t *contended_lock;
int __real_drmGetLock(int,drm_context_t,drmLockFlags);
int __wrap_drmGetLock(int fd,drm_context_t context,drmLockFlags flags) {
    if(lock_hook) lock_hook(fd,context);
    int e=__real_drmGetLock(fd,context,flags);
    if(contended_lock) {
        /* Model B waiting for this lock: unlock takes the contended path,
         * making A's next acquisition reach drmGetLock again. */
        contended_lock->lock|=DRM_LOCK_CONT;contended_lock=NULL;
    }
    return e;
}
/* fx-hllows: driAllocateTextureOrdered (patch 0019) as savagetex.c calls it.
 * alloc_hook observes each allocation; fail_allocations returns upstream's
 * heap == -1 for that many next allocations. (Only driver structures are
 * read here: Mesa core structures such as gl_texture_object are laid out
 * with the library's -DPTHREADS mutexes, not this unit's.) */
static void (*alloc_hook)(driTextureObject *);
static unsigned fail_allocations;
int __real_driAllocateTextureOrdered(driTexHeap *const *,unsigned,driTextureObject *,GLboolean);
int __wrap_driAllocateTextureOrdered(driTexHeap *const *heaps,unsigned count,driTextureObject *t,GLboolean mru) {
    if(alloc_hook) alloc_hook(t);
    if(fail_allocations) { fail_allocations--;return -1; }
    return __real_driAllocateTextureOrdered(heaps,count,t,mru);
}
/* The fatal-mode runs end in upstream exit(1) while main still owns the
 * context; a file-scope reference keeps it reachable for LeakSanitizer
 * whatever register allocation main gets. */
static struct cm_context *volatile live_context;
static void check_split_color(struct mock *m,uint32_t header,const uint32_t *v,unsigned count,unsigned stride) {
    (void)m; (void)header;
    assert(count==3 && stride>=5);
    for(unsigned i=0;i<count;i++) assert(v[i*stride+4]==0xffcb8040u);
}
void *__real_malloc(size_t);
void *__wrap_malloc(size_t bytes) {
    if(fail_malloc) { fail_malloc=0; return NULL; }
    return __real_malloc(bytes);
}
static int fault_control(void *ctx,unsigned command,void *data,size_t bytes) {
    if(fail_command==(int)command) return -13;
    return control(ctx,command,data,bytes);
}
static void initial_scissor(void) {
    struct mock m={0}; struct mesa_drm_config c=layout();
    struct mesa_drm_host host={&m,allocate,deallocate,submit,NULL,NULL,NULL,NULL,NULL};
    m.drm=mesa_drm_create(&host,&c); assert(m.drm && !mesa_drm_start(m.drm));
    /* A previous client left a large hardware clip. The new client's first
     * control flags and inclusive 1x1 scissor are both zero. */
    m.state[0x35]=0; m.state[0x36]=639u|(479u<<12);
    drm_savage_cmd_header_t commands[5]={0};
    commands[0].state.cmd=SAVAGE_CMD_STATE;commands[0].state.start=0x33;commands[0].state.count=4;
    uint32_t *regs=(uint32_t *)(commands+1);
    regs[0]=(c.depth>>11)|(20u<<25)|0x80000000u;
    regs[1]=((c.front>>11)<<8)|20u|0x80000000u;
    commands[3].prim.cmd=SAVAGE_CMD_VB_PRIM;commands[3].prim.prim=SAVAGE_PRIM_TRILIST;commands[3].prim.count=3;
    uint32_t vertices[30]={0};
    struct drm_clip_rect clip={0,0,1,1};
    drm_savage_cmdbuf_t b={.cmd_addr=commands,.size=4,.vb_addr=vertices,.vb_size=sizeof(vertices),.vb_stride=10,.box_addr=&clip,.nbox=1};
    assert(!control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b)));
    assert(m.triangles==1 && m.state[0x35]==0 && m.state[0x36]==0);
    mesa_drm_destroy(m.drm);
    puts("New DRM client: first zero-control 1x1 clip replaces previous hardware scissor PASS");
}
/* fx-q3perf4: the preflight validates targets once per STATE command and
 * each vertex once per command buffer and layout, with the same rejections
 * (stats counters; on the old preflight a 50-draw indexed buffer cost 50
 * target checks and 3000 vertex checks). */
static unsigned memo_buffer(drm_savage_cmd_header_t *commands,const struct mesa_drm_config *c,
                            unsigned draws,unsigned per_draw,unsigned vertices,uint32_t dest)
{
    unsigned at=0;
    commands[at].state.cmd=SAVAGE_CMD_STATE;commands[at].state.start=0x33;commands[at].state.count=4;
    uint32_t *regs=(uint32_t *)(commands+at+1);
    regs[0]=(c->depth>>11)|(20u<<25)|0x80000000u; regs[1]=dest; regs[2]=regs[3]=0;
    at+=3;
    for(unsigned d=0;d<draws;d++) {
        commands[at].idx.cmd=SAVAGE_CMD_VB_IDX;commands[at].idx.prim=SAVAGE_PRIM_TRILIST;commands[at].idx.count=(uint16_t)per_draw;
        uint16_t *indices=(uint16_t *)(commands+at+1);
        for(unsigned i=0;i<per_draw;i++) indices[i]=(uint16_t)((d*7u+i)%vertices);
        at+=1+(per_draw+3)/4;
    }
    return at;
}
static void preflight_memo(void) {
    struct mock m={0}; struct mesa_drm_config c=layout();
    struct mesa_drm_host host={&m,allocate,deallocate,submit,NULL,NULL,NULL,NULL,NULL};
    m.drm=mesa_drm_create(&host,&c); assert(m.drm && !mesa_drm_start(m.drm));
    drm_savage_init_t init_args=init(&c); assert(!control(&m,DRM_SAVAGE_BCI_INIT,&init_args,sizeof(init_args)));
    static drm_savage_cmd_header_t commands[1024];
    static uint32_t vertices[40*10];
    memset(commands,0,sizeof(commands)); memset(vertices,0,sizeof(vertices));
    const uint32_t front=((c.front>>11)<<8)|20u|0x80000000u;
    struct drm_clip_rect clip={0,0,640,480};
    unsigned size=memo_buffer(commands,&c,50,60,40,front);
    drm_savage_cmdbuf_t b={.cmd_addr=commands,.size=size,.vb_addr=vertices,.vb_size=sizeof(vertices),.vb_stride=10,.box_addr=&clip,.nbox=1};
    struct mesa_drm_stats before,after; mesa_drm_get_stats(m.drm,&before);
    assert(!control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b)));
    mesa_drm_get_stats(m.drm,&after);
    if(after.target_checks-before.target_checks!=1 || after.vertex_checks-before.vertex_checks!=40 || after.draws-before.draws!=50) {
        printf("preflight memo: targets=%llu vertices=%llu draws=%llu\n",(unsigned long long)(after.target_checks-before.target_checks),
            (unsigned long long)(after.vertex_checks-before.vertex_checks),(unsigned long long)(after.draws-before.draws));abort();}
    /* A new command buffer validates every vertex again. */
    before=after; assert(!control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b)));
    mesa_drm_get_stats(m.drm,&after); assert(after.vertex_checks-before.vertex_checks==40);
    /* A NaN vertex is still checked: the first draw naming it is refused
     * and emits nothing (fx-q3cpu round 4: what upstream emitted before it,
     * the STATE and the scissor, reaches the engine, as Linux). */
    vertices[39*10]=0x7fc00000u; unsigned draws=m.draws;
    assert(control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22 && m.draws==draws);
    vertices[39*10]=0;
    /* Another layout (skip mask) of an already proven vertex checks again:
     * dword 5 is the unchecked specular colour without skip, but s0 once
     * field 1 (rhw) is skipped (skip 0x02), where it must be finite. */
    memset(commands,0,sizeof(commands));
    size=memo_buffer(commands,&c,2,3,3,front);
    commands[3+2].idx.skip=0x02;
    vertices[2*10+5]=0x7f800000u; /* Inf in a slot only the second layout validates */
    b.size=size; b.vb_size=3*10*4;
    draws=m.draws; /* the first layout's draw goes out, the second is refused */
    assert(control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22 && m.draws==draws+1);
    commands[3+2].idx.skip=0; assert(!control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))); /* first layout alone passes */
    vertices[2*10+5]=0;
    /* A STATE command between draws revalidates the target: an invalid
     * destination after valid draws refuses the draw that would use it;
     * the three draws before it reach the engine (Linux), the fourth not. */
    memset(commands,0,sizeof(commands));
    unsigned first=memo_buffer(commands,&c,3,3,3,front);
    unsigned second=memo_buffer(commands+first,&c,1,3,3,0u);
    b.size=first+second; draws=m.draws;
    assert(control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22 && m.draws==draws+3 && !m.state[SAVAGE_DESTCTRL_S4]);
    /* The mirror is the engine's: the destination 0 the refused buffer left
     * on the engine refuses a later buffer's draw too, until a STATE sets
     * a valid one again. */
    b.cmd_addr=commands+3; b.size=first-3; /* the three draws without their STATE */
    assert(control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22 && m.draws==draws+3);
    b.cmd_addr=commands; b.size=first;
    assert(!control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b)) && m.draws==draws+6);
    mesa_drm_destroy(m.drm);
    puts("Savage checks in upstream's walk: 50 indexed draws cost 1 target and 40 vertex checks (was 50 and 3000); new buffers, layouts and STATE commands validate again; a refused draw emits nothing, its prefix reaches the engine PASS");
}
/* fx-q3cpu round 3: CIUKI_DRM_CONTROL_REF. The caller's three ranges are
 * read once each (stats.copied_bytes, recopied_bytes 0), the words reach
 * host.submit at upstream's fake-DMA flushes (no staged output: a buffer
 * of more than 4096 output words gives one submission per flush, each a
 * whole packet stream), the same words as the inline CONTROL record; a
 * fault copies nothing further and submits nothing; a refusal after a
 * flush ends the client's command stream. Addresses are small fake user
 * addresses resolved by the reader, as ua_read resolves the caller's. */
struct ref_space { struct { uint32_t address; const void *p; uint32_t bytes; } range[3]; unsigned reads,fault; uint64_t bytes; };
static int ref_read(void *ctx,void *dst,uintptr_t address,uint32_t bytes) {
    struct ref_space *u=ctx; u->reads++;
    for(unsigned i=0;i<3;i++)
        if(address>=u->range[i].address && address-u->range[i].address<=u->range[i].bytes &&
           bytes<=u->range[i].bytes-(address-u->range[i].address)) {
            if(u->fault==i+1) return -14;
            memcpy(dst,(const unsigned char *)u->range[i].p+(address-u->range[i].address),bytes); u->bytes+=bytes; return 0;
        }
    return -14;
}
struct ref_capture { struct mock m; uint32_t *words; unsigned count,capacity,chunks,largest; };
static int ref_submit(void *ctx,const uint32_t *words,unsigned count) {
    struct ref_capture *r=ctx;
    if(r->count+count>r->capacity) { r->capacity=(r->count+count)*2; r->words=realloc(r->words,r->capacity*4); assert(r->words); }
    memcpy(r->words+r->count,words,count*4); r->count+=count; r->chunks++; if(count>r->largest) r->largest=count;
    return submit(&r->m,words,count);
}
/* fx-q3net2 (mesa_drm_set_dma_buffer): a host that hands upstream its own
 * faked-DMA buffers, alternating two, as the 3D owner lends its queue's
 * chunks. Every flush must come from the buffer last handed out; the
 * buffer of the previous flush is poisoned when it is handed back and must
 * stay poisoned (upstream keeps no pointer into a buffer across a flush). */
struct lend_capture { struct ref_capture r; uint32_t buffer[2][4096]; unsigned current,flushes,stale; int started; };
static uint32_t *lend_buffer(void *ctx) {
    struct lend_capture *l=ctx;
    l->current^=1u; l->started=1;
    return l->buffer[l->current];
}
static int lend_submit(void *ctx,const uint32_t *words,unsigned count) {
    struct lend_capture *l=ctx;
    const uint32_t *own=l->buffer[l->current],*other=l->buffer[l->current^1u];
    assert(l->started && words>=own && words+count<=own+4096);
    for(unsigned i=0;i<4096;i++) if(other[i]!=0xdead0000u) { l->stale++; break; }
    int e=ref_submit(&l->r,words,count);
    for(unsigned i=0;i<4096;i++) l->buffer[l->current][i]=0xdead0000u;   /* fed: it is the queue's until handed back */
    l->flushes++;
    return e;
}
static void control_ref_path(void) {
    struct mesa_drm_config c=layout();
    struct ref_capture inline_capture={0},ref_capture={0};
    struct mesa_drm_host hi={&inline_capture,allocate,deallocate,ref_submit,NULL,NULL,NULL,NULL,NULL};
    struct mesa_drm_host hr={&ref_capture,allocate,deallocate,ref_submit,NULL,NULL,NULL,NULL,NULL};
    struct mesa_drm *a=mesa_drm_create(&hi,&c),*b=mesa_drm_create(&hr,&c); assert(a && b && !mesa_drm_start(a) && !mesa_drm_start(b));
    static struct lend_capture lent; memset(&lent,0,sizeof(lent));
    for(unsigned i=0;i<2*4096;i++) lent.buffer[i/4096][i%4096]=0xdead0000u;
    struct mesa_drm_host hl={&lent,allocate,deallocate,lend_submit,NULL,NULL,NULL,NULL,NULL};
    struct mesa_drm *l=mesa_drm_create(&hl,&c); assert(l && !mesa_drm_start(l));
    mesa_drm_set_dma_buffer(l,lend_buffer);
    static drm_savage_cmd_header_t commands[2048]; static uint32_t vertices[200*10];
    memset(commands,0,sizeof(commands));
    for(unsigned i=0;i<200*10;i++) vertices[i]=i%10<2 ? 0x43000000u+(i%7)*0x10000u : 0x3f000000u;
    const uint32_t front=((c.front>>11)<<8)|20u|0x80000000u;
    struct drm_clip_rect clip={0,0,640,480};
    /* 40 indexed draws of 120 indices over 200 vertices: about 48 000
     * output words, many fake-DMA flushes. */
    unsigned size=memo_buffer(commands,&c,40,120,200,front);
    for(unsigned k=0;k<2;k++) {
        struct ciuki_drm_cmdbuf h={size*8,sizeof(vertices),10,1};
        size_t total=sizeof(h)+size*8+sizeof(vertices)+8;
        unsigned char *record=malloc(total); assert(record);
        memcpy(record,&h,sizeof(h)); memcpy(record+sizeof(h),commands,size*8);
        memcpy(record+sizeof(h)+size*8,vertices,sizeof(vertices)); memcpy(record+sizeof(h)+size*8+sizeof(vertices),&clip,8);
        uint32_t event=0;
        assert(!mesa_drm_wire_control(a,DRM_SAVAGE_BCI_CMDBUF,0,record,(uint32_t)total,&event));
        assert(!mesa_drm_wire_control(l,DRM_SAVAGE_BCI_CMDBUF,0,record,(uint32_t)total,&event));
        free(record);
        struct ref_space u={.range={{0x10000,commands,size*8},{0x40000,vertices,sizeof(vertices)},{0x80000,&clip,8}}};
        struct ciuki_drm_cmdbuf_ref r={0x10000,size*8,0x40000,sizeof(vertices),10,0x80000,1};
        assert(!mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_CMDBUF,0,&r,ref_read,&u,&event));
        assert(u.reads==3 && u.bytes==size*8+sizeof(vertices)+8);
    }
    struct mesa_drm_stats sa,sb; mesa_drm_get_stats(a,&sa); mesa_drm_get_stats(b,&sb);
    assert(inline_capture.count==ref_capture.count && !memcmp(inline_capture.words,ref_capture.words,ref_capture.count*4));
    {
        struct mesa_drm_stats sl; mesa_drm_get_stats(l,&sl);
        assert(lent.r.count==inline_capture.count && !memcmp(lent.r.words,inline_capture.words,inline_capture.count*4));
        assert(lent.flushes==sa.flushes && lent.flushes>2 && !lent.stale && sl.host_buffers>=lent.flushes && !sa.host_buffers);
        printf("fx-q3net2 DMA_BUFFER: %u flushes written into the host's buffers, identical words, no write after a flush PASS\n",lent.flushes);
        mesa_drm_destroy(l); free(lent.r.words);
    }
    assert(sb.copied_bytes==2*((uint64_t)size*8+sizeof(vertices)+8) && !sb.recopied_bytes && !sa.recopied_bytes);
    assert(ref_capture.chunks==sb.flushes && ref_capture.chunks>2 && ref_capture.largest<=4096u);
    assert(sb.words==ref_capture.count && ref_capture.m.draws>=80 && !ref_capture.m.rejected);
    /* A fault in the vertex range: -EFAULT, nothing submitted, no poison. */
    unsigned submits=ref_capture.m.submits;
    struct ref_space u={.range={{0x10000,commands,size*8},{0x40000,vertices,sizeof(vertices)},{0x80000,&clip,8}},.fault=2};
    struct ciuki_drm_cmdbuf_ref r={0x10000,size*8,0x40000,sizeof(vertices),10,0x80000,1};
    uint32_t event=0;
    assert(mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_CMDBUF,0,&r,ref_read,&u,&event)==-14 && ref_capture.m.submits==submits);
    r.vertex_address=0x50000; /* outside every range */
    assert(mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_CMDBUF,0,&r,ref_read,&u,&event)==-14 && ref_capture.m.submits==submits);
    /* Malformed records: unaligned lengths, a buffer without its address. */
    r=(struct ciuki_drm_cmdbuf_ref){0x10000,size*8+4,0x40000,sizeof(vertices),10,0x80000,1};
    assert(mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_CMDBUF,0,&r,ref_read,&u,&event)==-22);
    r=(struct ciuki_drm_cmdbuf_ref){0,size*8,0x40000,sizeof(vertices),10,0x80000,1};
    assert(mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_CMDBUF,0,&r,ref_read,&u,&event)==-22);
    assert(mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_EVENT_EMIT,0,&r,ref_read,&u,&event)==-22);
    /* Events take no record. */
    assert(!mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_EVENT_EMIT,0,NULL,ref_read,&u,&event) && event);
    /* Upstream refuses a 4-vertex triangle list (savage_dispatch_vb_prim:
     * n % 3) after the group's first draw was emitted; its error path
     * flushes that prefix to the engine (Linux savage_bci_cmdbuf DMA_FLUSH
     * before done). fx-q3cpu round 4: as Linux, the client goes on. */
    memset(commands,0,sizeof(commands));
    unsigned at=memo_buffer(commands,&c,0,0,200,front);
    commands[at].prim.cmd=SAVAGE_CMD_VB_PRIM;commands[at].prim.prim=SAVAGE_PRIM_TRILIST;commands[at].prim.count=3;at++;
    commands[at].prim.cmd=SAVAGE_CMD_VB_PRIM;commands[at].prim.prim=SAVAGE_PRIM_TRILIST;commands[at].prim.count=4;at++;
    u=(struct ref_space){.range={{0x10000,commands,at*8},{0x40000,vertices,sizeof(vertices)},{0x80000,&clip,8}}};
    r=(struct ciuki_drm_cmdbuf_ref){0x10000,at*8,0x40000,sizeof(vertices),10,0x80000,1};
    submits=ref_capture.m.submits; unsigned draws=ref_capture.m.draws;
    struct mesa_drm_stats before; mesa_drm_get_stats(b,&before);
    assert(mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_CMDBUF,0,&r,ref_read,&u,&event)==-22 && ref_capture.m.submits==submits+1);
    assert(ref_capture.m.draws==draws+1);
    struct mesa_drm_stats after; mesa_drm_get_stats(b,&after);
    assert(after.partial==before.partial+1 && after.rejected==before.rejected+1);
    r.command_bytes=(at-1)*8; /* the valid prefix alone */
    assert(!mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_CMDBUF,0,&r,ref_read,&u,&event) && ref_capture.m.draws==draws+2);
    assert(!mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_EVENT_EMIT,0,NULL,ref_read,&u,&event));
    mesa_drm_destroy(a); mesa_drm_destroy(b); free(inline_capture.words); free(ref_capture.words);
    printf("CONTROL_REF: %u words per buffer in %u fake-DMA flushes (largest %u), identical to the inline record; one copy per range (%llu bytes, 0 recopied); fault, malformed; a refusal after a flush leaves the client usable PASS\n",
        (unsigned)(sb.words/2),(unsigned)sb.flushes,ref_capture.largest,(unsigned long long)sb.copied_bytes);
}
/* fx-q3cpu2 round 2: the skipped vertex prefix of a CONTROL_REF command
 * buffer (abi.h: format). The bytes below a buffer's lowest named vertex
 * are not read from the client; the engine receives the same words. A
 * client that skips vertices its draws name gets its own earlier bytes or
 * zeros, checked as always, and no fault. Malformed prefixes are refused. */
static void vertex_skip_path(void) {
    struct mesa_drm_config c=layout();
    struct ref_capture whole={0},skipped={0},liar={0};
    struct mesa_drm_host hw={&whole,allocate,deallocate,ref_submit,NULL,NULL,NULL,NULL,NULL};
    struct mesa_drm_host hs={&skipped,allocate,deallocate,ref_submit,NULL,NULL,NULL,NULL,NULL};
    struct mesa_drm_host hl={&liar,allocate,deallocate,ref_submit,NULL,NULL,NULL,NULL,NULL};
    struct mesa_drm *a=mesa_drm_create(&hw,&c),*b=mesa_drm_create(&hs,&c),*l=mesa_drm_create(&hl,&c);
    assert(a && b && l && !mesa_drm_start(a) && !mesa_drm_start(b) && !mesa_drm_start(l));
    static drm_savage_cmd_header_t commands[64]; static uint32_t vertices[200*10];
    for(unsigned i=0;i<200*10;i++) vertices[i]=i%10<2 ? 0x43000000u+(i%7)*0x10000u+i : 0x3f000000u+i;
    const uint32_t front=((c.front>>11)<<8)|20u|0x80000000u;
    struct drm_clip_rect clip={0,0,640,480};
    uint32_t event=0;
    /* Three command buffers as Mesa sends them while it keeps the client
     * buffer: each names the buffer from its start, its draw begins where
     * the previous one ended (vertices 0-59, 60-149, 150-199). */
    static const unsigned first[3]={0,60,150},count[3]={60,90,48},used[3]={60,150,200};
    uint64_t read_whole=0,read_skipped=0;
    for(unsigned k=0;k<3;k++) {
        memset(commands,0,sizeof(commands));
        unsigned at=memo_buffer(commands,&c,0,0,200,front);
        commands[at].prim.cmd=SAVAGE_CMD_VB_PRIM;commands[at].prim.prim=SAVAGE_PRIM_TRILIST;
        commands[at].prim.start=(uint16_t)first[k];commands[at].prim.count=(uint16_t)count[k];at++;
        uint32_t bytes=used[k]*40u,skip=first[k]*40u;
        struct ref_space u={.range={{0x10000,commands,at*8},{0x40000,vertices,bytes},{0x80000,&clip,8}}};
        struct ciuki_drm_cmdbuf_ref r={0x10000,at*8,0x40000,bytes,10,0x80000,1};
        assert(!mesa_drm_wire_control_ref(a,DRM_SAVAGE_BCI_CMDBUF,0,&r,ref_read,&u,&event));
        read_whole+=u.bytes-at*8-8;
        u.bytes=0;u.reads=0;
        assert(!mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_CMDBUF,skip,&r,ref_read,&u,&event));
        assert(u.bytes==at*8+(bytes-skip)+8);
        read_skipped+=u.bytes-at*8-8;
        /* Unaligned, or beyond the range: refused before any copy. */
        u.reads=0;
        assert(mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_CMDBUF,skip+2,&r,ref_read,&u,&event)==-22 && !u.reads);
        assert(mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_CMDBUF,bytes+4,&r,ref_read,&u,&event)==-22 && !u.reads);
    }
    struct mesa_drm_stats sa,sb; mesa_drm_get_stats(a,&sa); mesa_drm_get_stats(b,&sb);
    assert(whole.count==skipped.count && whole.count && !memcmp(whole.words,skipped.words,whole.count*4));
    assert(whole.m.draws==3 && skipped.m.draws==3 && !skipped.m.rejected);
    assert(read_whole==(60u+150u+200u)*40u && read_skipped==(60u+90u+50u)*40u);
    assert(sa.vertex_bytes==read_whole && !sa.vertex_skipped && sb.vertex_bytes==read_whole && sb.vertex_skipped==(60u+150u)*40u);
    assert(!sb.recopied_bytes && !sa.recopied_bytes);
    /* A client that skips what it draws: a new client's vertices are the
     * zeros of its creation (a valid, degenerate vertex), nothing of the
     * client's range is read and nothing of another owner is emitted; then
     * the stale bytes of its own earlier buffer. No fault either way. */
    memset(commands,0,sizeof(commands));
    unsigned at=memo_buffer(commands,&c,0,0,200,front);
    commands[at].prim.cmd=SAVAGE_CMD_VB_PRIM;commands[at].prim.prim=SAVAGE_PRIM_TRILIST;commands[at].prim.count=3;at++;
    struct ref_space u={.range={{0x10000,commands,at*8},{0x40000,vertices,120},{0x80000,&clip,8}}};
    struct ciuki_drm_cmdbuf_ref r={0x10000,at*8,0x40000,120,10,0x80000,1};
    unsigned before=liar.count;
    assert(!mesa_drm_wire_control_ref(l,DRM_SAVAGE_BCI_CMDBUF,120,&r,ref_read,&u,&event) && u.bytes==at*8+8);
    unsigned zero_run=0,best=0;
    for(unsigned i=before;i<liar.count;i++) { zero_run=liar.words[i] ? 0 : zero_run+1; if(zero_run>best) best=zero_run; }
    assert(liar.m.draws==1 && best>=30);   /* three vertices of ten zero dwords */
    for(unsigned i=before;i<liar.count;i++) for(unsigned v=0;v<30;v++) assert(liar.words[i]!=vertices[v] || !vertices[v]);
    u.bytes=0;
    assert(!mesa_drm_wire_control_ref(l,DRM_SAVAGE_BCI_CMDBUF,0,&r,ref_read,&u,&event) && u.bytes==at*8+120+8);
    vertices[0]^=0x00100000u;   /* the client changes vertex 0 and skips it */
    before=liar.count; u.bytes=0;
    assert(!mesa_drm_wire_control_ref(l,DRM_SAVAGE_BCI_CMDBUF,40,&r,ref_read,&u,&event) && u.bytes==at*8+80+8);
    unsigned stale=0;
    for(unsigned i=before;i<liar.count;i++) { stale|=liar.words[i]==(vertices[0]^0x00100000u); assert(liar.words[i]!=vertices[0]); }
    assert(stale && liar.m.draws==3 && !liar.m.rejected);
    vertices[0]^=0x00100000u;
    mesa_drm_destroy(a); mesa_drm_destroy(b); mesa_drm_destroy(l); free(whole.words); free(skipped.words); free(liar.words);
    printf("fx-q3cpu2 vertex prefix: %llu of %llu vertex bytes read for three command buffers on a kept client buffer, the same %u BCI words; "
        "malformed prefixes refused; a skipped vertex that is drawn is the client's own stale bytes or zeros PASS\n",
        (unsigned long long)read_skipped,(unsigned long long)read_whole,whole.count);
}
/* fx-q3cpu round 4 (lead decision item 3): with host.submit_more, a buffer
 * larger than the faked DMA is one stream behind one fence, as Linux's
 * faked DMA writes it into the BCI (savage_bci.c savage_dma_alloc flushes
 * the full faked buffer and goes on; savage_fake_dma_flush emits no event):
 * the continued flushes go to submit_more, only the last to submit; the
 * words are the same as with a fence per flush. A refusal after continued
 * flushes still ends with a fenced flush of the prefix, and a failing
 * owner (a transport failure) ends the client. */
struct fence_capture { struct ref_capture c; unsigned more,fenced,fail_at; uint32_t *open_words; };
static int fence_submit(void *ctx,const uint32_t *words,unsigned count) {
    struct fence_capture *f=ctx; f->fenced++;
    if(f->fail_at && f->more+f->fenced==f->fail_at) return -5;
    return ref_submit(&f->c,words,count);
}
static int fence_more(void *ctx,const uint32_t *words,unsigned count) {
    struct fence_capture *f=ctx; f->more++;
    if(f->fail_at && f->more+f->fenced==f->fail_at) return -5;
    return ref_submit(&f->c,words,count);
}
static void continued_flushes(void) {
    struct mesa_drm_config c=layout();
    struct ref_capture plain={0}; struct fence_capture f={0};
    struct mesa_drm_host hp={&plain,allocate,deallocate,ref_submit,NULL,NULL,NULL,NULL,NULL};
    struct mesa_drm_host hf={&f,allocate,deallocate,fence_submit,NULL,NULL,fence_more,NULL,NULL};
    struct mesa_drm *a=mesa_drm_create(&hp,&c),*b=mesa_drm_create(&hf,&c);
    assert(a && b && !mesa_drm_start(a) && !mesa_drm_start(b));
    static drm_savage_cmd_header_t commands[2048]; static uint32_t vertices[200*10];
    memset(commands,0,sizeof(commands));
    for(unsigned i=0;i<200*10;i++) vertices[i]=i%10<2 ? 0x43000000u+(i%7)*0x10000u : 0x3f000000u;
    const uint32_t front=((c.front>>11)<<8)|20u|0x80000000u;
    struct drm_clip_rect clip={0,0,640,480};
    unsigned size=memo_buffer(commands,&c,40,120,200,front);
    struct ref_space u={.range={{0x10000,commands,size*8},{0x40000,vertices,sizeof(vertices)},{0x80000,&clip,8}}};
    struct ciuki_drm_cmdbuf_ref r={0x10000,size*8,0x40000,sizeof(vertices),10,0x80000,1};
    uint32_t event=0;
    assert(!mesa_drm_wire_control_ref(a,DRM_SAVAGE_BCI_CMDBUF,0,&r,ref_read,&u,&event));
    u.reads=0; u.bytes=0;
    assert(!mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_CMDBUF,0,&r,ref_read,&u,&event));
    struct mesa_drm_stats sa,sb; mesa_drm_get_stats(a,&sa); mesa_drm_get_stats(b,&sb);
    assert(f.fenced==1 && f.more==sb.flushes-1 && f.more>=2 && sb.fences==1 && sa.fences==sa.flushes);
    assert(plain.count==f.c.count && !memcmp(plain.words,f.c.words,plain.count*4) && f.c.m.draws==40);
    /* The same buffer with an invalid triangle list as its last draw: the
     * continued prefix and its fenced end reach the engine, the client goes on. */
    unsigned at=size;
    commands[at].prim.cmd=SAVAGE_CMD_VB_PRIM;commands[at].prim.prim=SAVAGE_PRIM_TRILIST;commands[at].prim.count=4;at++;
    u.range[0].bytes=at*8; r.command_bytes=at*8;
    unsigned fenced=f.fenced,draws=f.c.m.draws;
    assert(mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_CMDBUF,0,&r,ref_read,&u,&event)==-22);
    assert(f.fenced==fenced+1 && f.c.m.draws==draws+40);
    r.command_bytes=size*8;
    assert(!mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_CMDBUF,0,&r,ref_read,&u,&event) && f.fenced==fenced+2);
    /* A failing continued flush: words upstream emitted are lost, so the
     * client is refused from then on. */
    f.fail_at=f.more+f.fenced+1;
    assert(mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_CMDBUF,0,&r,ref_read,&u,&event)==-5);
    f.fail_at=0;
    assert(mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_CMDBUF,0,&r,ref_read,&u,&event)==-5);
    assert(mesa_drm_wire_control_ref(b,DRM_SAVAGE_BCI_EVENT_EMIT,0,NULL,ref_read,&u,&event)==-5);
    uint64_t ticket=0;
    assert(mesa_drm_texture_ticket(b,false,0,4,&ticket)==-5);
    mesa_drm_destroy(a); mesa_drm_destroy(b); free(plain.words); free(f.c.words);
    printf("Faked DMA as upstream: %u words in %u flushes, %u continued without a fence and 1 fenced, the same words as a fence per flush; refusal after continued flushes fenced, transport failure ends the client PASS\n",
        (unsigned)sb.words,(unsigned)sb.flushes,(unsigned)(sb.flushes-sb.fences));
}
extern int cm_option_set(void *,const char *,int);
static void option_defaults(void) {
    const char *xml="<driinfo><option name=\"other_family_bool\" type=\"bool\" default=\"true\"/>"
        "<option name=\"other_family_float\" type=\"float\" default=\"0.5\"/>"
        "<option name=\"other_family_enum\" type=\"enum\" default=\"3\"/></driinfo>";
    driOptionCache info,context;
    driParseOptionInfo(&info,xml,3);driParseConfigFiles(&context,&info,0,"other_family");
    assert(driCheckOption(&context,"other_family_bool",DRI_BOOL) && driQueryOptionb(&context,"other_family_bool"));
    assert(driQueryOptionf(&context,"other_family_float")==.5f && driQueryOptioni(&context,"other_family_enum")==3);
    assert(cm_option_set(&context,"other_family_bool",0) && !driQueryOptionb(&context,"other_family_bool"));
    assert(driQueryOptionb(&info,"other_family_bool") && !cm_option_set(&context,"missing",0));
    driDestroyOptionCache(&context);driDestroyOptionInfo(&info);
    puts("Shared DRI schema defaults: another-family names, bool/float/enum, independent context values PASS");
}
static void triangle(void) {
    glBegin(GL_TRIANGLES);
    glColor4f(1,.5f,.25f,.5f);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,0); glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,0); glVertex3f(-.5f,-.5f,0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,1,0); glMultiTexCoord2fARB(GL_TEXTURE1_ARB,1,0); glVertex3f(.5f,-.5f,0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,1); glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,1); glVertex3f(-.5f,.5f,0);
    glEnd();
}
/* fx-q3cpu round 4: refusals as Linux's savage_bci_cmdbuf makes them. What
 * upstream emitted before the refused command reaches the engine (DMA_FLUSH
 * before done), the refused command emits nothing, and the client's next
 * buffers are accepted. No refused draw ever reaches the engine. */
static void verifier_rejections(struct mock *m) {
    drm_savage_cmd_header_t cmds[3]={0};
    struct drm_clip_rect box={0,0,640,480};
    drm_savage_cmdbuf_t b={.cmd_addr=cmds,.size=1,.box_addr=&box,.nbox=1};
    unsigned submits=m->submits,draws=m->draws,swaps=m->swaps;
    const uint32_t dest=m->state[SAVAGE_DESTCTRL_S4],texaddr=m->state[SAVAGE_TEXADDR0_S4];
    assert(dest && (texaddr&7u)==2u);
    cmds[0].state.cmd=SAVAGE_CMD_STATE; cmds[0].state.start=0xe0; cmds[0].state.count=1;
    assert(control(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22); /* truncated */
    b.size=2; assert(control(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22); /* unauthorized selector */
    assert(m->submits==submits); /* refused first commands: nothing to flush */
    cmds[0].cmd.cmd=SAVAGE_CMD_SWAP; cmds[1].cmd.cmd=255;
    assert(control(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22); /* valid prefix + invalid tail */
    assert(m->swaps==swaps+1 && m->submits==submits+1); /* the prefix reaches the engine, as Linux */
    submits=m->submits;
    b.size=1; box.x2=641; assert(control(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22); /* clip outside the drawable */
    assert(m->submits==submits); /* a per-buffer check: nothing emitted */
    box.x2=640; cmds[0].prim.cmd=SAVAGE_CMD_DMA_PRIM;
    assert(control(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22); /* no DMA buffers (upstream) */
    cmds[0].state.cmd=SAVAGE_CMD_STATE; cmds[0].state.start=0x34; cmds[0].state.count=1;
    ((uint32_t *)(cmds+1))[0]=0; /* visible-memory target */
    cmds[2].prim.cmd=SAVAGE_CMD_VB_PRIM; cmds[2].prim.count=3; b.size=3;
    uint32_t vertices[30]={0}; b.vb_addr=vertices; b.vb_size=sizeof(vertices); b.vb_stride=10;
    assert(control(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22);
    assert(m->draws==draws && !m->state[SAVAGE_DESTCTRL_S4]); /* the STATE went out, the draw did not */
    b.cmd_addr=cmds+2; b.size=1; /* a later buffer's draw sees what the engine has */
    assert(control(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22 && m->draws==draws);
    b.cmd_addr=cmds; b.size=3; ((uint32_t *)(cmds+1))[0]=dest; /* the client goes on */
    assert(!control(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b)) && m->draws==draws+1 && m->state[SAVAGE_DESTCTRL_S4]==dest);
    draws=m->draws;
    memset(cmds,0,sizeof(cmds));
    cmds[0].state.cmd=SAVAGE_CMD_STATE;cmds[0].state.start=0x22;cmds[0].state.count=1;
    ((uint32_t *)(cmds+1))[0]=layout().texture+layout().texture_bytes-2048u+2u;
    cmds[2].prim.cmd=SAVAGE_CMD_VB_PRIM;cmds[2].prim.count=3;
    assert(control(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22); /* Full 512-square footprint overruns pool. */
    assert(m->draws==draws);
    ((uint32_t *)(cmds+1))[0]=texaddr; b.size=2; assert(!control(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b)));
    memset(cmds,0,sizeof(cmds));b.size=2;
    cmds[0].idx.cmd=SAVAGE_CMD_VB_IDX;cmds[0].idx.count=3;
    uint16_t *indices=(uint16_t *)(cmds+1);indices[0]=0;indices[1]=1;indices[2]=3;
    assert(control(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22); /* index == vertex count (upstream accepts it) */
    b.size=1;cmds[0].prim.cmd=SAVAGE_CMD_VB_PRIM;cmds[0].prim.start=0;vertices[0]=0x7fc00000u;
    assert(control(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22); /* NaN position */
    vertices[0]=0;vertices[6]=0x7fc00000u;
    assert(control(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22); /* NaN texture coordinate */
    assert(m->draws==draws);
    vertices[6]=0; assert(!control(m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b)) && m->draws==draws+1);
    submits=m->submits;
    drm_savage_event_wait_t future={.count=UINT32_MAX};
    assert(control(m,DRM_SAVAGE_BCI_EVENT_WAIT,&future,sizeof(future))==-22);
    drm_savage_event_emit_t invalid={.flags=4};
    assert(control(m,DRM_SAVAGE_BCI_EVENT_EMIT,&invalid,sizeof(invalid))==-22);
    assert(m->submits==submits);
}
static void event_wrap(struct mock *m) {
    drm_savage_event_emit_t event={0};unsigned previous=0,submits=m->submits,words=m->words;
    for(unsigned i=0;i<65540;i++) {
        assert(!control(m,DRM_SAVAGE_BCI_EVENT_EMIT,&event,sizeof(event)));
        assert(event.count>previous);previous=event.count;
    }
    assert(event.count>65536 && !control(m,DRM_SAVAGE_BCI_EVENT_WAIT,&event,sizeof(event)));
    assert(m->submits==submits && m->words==words);
    event.flags=SAVAGE_WAIT_2D|SAVAGE_WAIT_3D;
    assert(!control(m,DRM_SAVAGE_BCI_EVENT_EMIT,&event,sizeof(event)));
    assert(!control(m,DRM_SAVAGE_BCI_EVENT_WAIT,&event,sizeof(event)) && m->submits==submits);
    puts("DRM logical completion: 65540 events, original 16-bit wrap/aging, zero redundant GPU fences PASS");
}
/* fx-hlstep: the command buffers of a client whose context is lost at
 * every ioctl (sdk/mesa/drivers/savage/savage.c savage_command, fx-q3mesa2),
 * when the command buffer fills while the register changes are being emitted
 * with the texture address unchanged (savagestate.c savageUpdateRegister_s4
 * and _s3d hold oldRegs.texAddr = ffffffff until its chunk is emitted;
 * savageEmitContiguousRegs -> savageAllocCmdBuf -> savageFlushCmdBuf ->
 * savageEmitOldState copied that marker as the state of a lost context).
 * The buffer after it then began with texAddr = ffffffff and the kernel
 * refused it as Linux does: Mesa printed "cmdbuf ioctl returned -22" and
 * left the program (Half-Life in Training, trial boot 131). The saved state
 * now holds the address the engine has. s3d: the Savage3D register set (one
 * unit at 0x1a, state saved as 0x18..0x1c); else the Savage4 set (units at
 * 0x22/0x23, state saved as 0x1e..0x39); units: the enabled texture units. */
static struct { unsigned buffers,full,after,s3d; uint32_t texaddr[2]; } lost;
static void lost_capture(void *ctx,const uint32_t h[4],const void *commands,const void *vertices,const void *boxes,bool frame) {
    (void)ctx; (void)vertices; (void)boxes; (void)frame;
    const drm_savage_cmd_header_t *c=commands; unsigned units=h[0]/8;
    lost.buffers++;
    if(units>=SAVAGE_CMDBUF_SIZE-1) { lost.full++; return; }
    if(lost.full!=1 || lost.after) return;
    /* The buffer after the full one: its first command is the saved state. */
    const unsigned start=lost.s3d ? 0x18 : 0x1e,count=lost.s3d ? 5 : 28;
    assert(units>(count+1)/2 && c->state.cmd==SAVAGE_CMD_STATE && c->state.global && c->state.start==start && c->state.count==count);
    const uint32_t *regs=(const uint32_t *)(c+1);
    lost.texaddr[0]=regs[(lost.s3d ? 0x1a : 0x22)-start]; lost.texaddr[1]=lost.s3d ? 0 : regs[0x23-start]; lost.after=1;
}
static void lost_context_state(struct mock *m,struct cm_context *ctx,unsigned s3d,unsigned units,void (*draw)(void)) {
    savageContextPtr s=SAVAGE_CONTEXT(_mesa_get_current_context());
    glFinish();
    unsigned rejected=m->rejected,triangles=m->triangles,submits=m->submits;
    const uint32_t texaddr0=m->state[s3d ? 0x1a : 0x22],texaddr1=m->state[0x23];
    assert((texaddr0&7u)==2u && (s3d ? (m->state[0x1c]&0x10000u) : (m->state[0x27]&0x02000000u)));
    assert(units==1 || (!s3d && (texaddr1&7u)==2u && (m->state[0x27]&0x04000000u)));
    memset(&lost,0,sizeof(lost)); lost.s3d=s3d; mesa_drm_set_capture(m->drm,lost_capture,NULL);
    /* One free unit: the next register chunk does not fit (empty STATE
     * commands, which savage_dispatch_state returns from at once, stand
     * for the draws and state changes of a frame of small surfaces). */
    while((unsigned)(s->cmdBuf.write-s->cmdBuf.base)<s->cmdBuf.size-1u) {
        drm_savage_cmd_header_t *h=savageAllocCmdBuf(s,0);
        memset(h,0,sizeof(*h)); h->state.cmd=SAVAGE_CMD_STATE;
    }
    assert(m->submits==submits);
    /* The same textures, another texture environment: the texture state is
     * revalidated (SAVAGE_UPLOAD_TEX0 | TEX1) with the addresses the engine
     * has. */
    glActiveTextureARB(GL_TEXTURE0_ARB); glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_REPLACE);
    draw(); glFinish(); assert(glGetError()==GL_NO_ERROR);
    mesa_drm_set_capture(m->drm,NULL,NULL);
    struct cm_cost cost; cm_get_cost(ctx,&cost);
    assert(!cost.error && m->rejected==rejected && m->triangles==triangles+1 && m->submits==submits+2);
    assert(lost.full==1 && lost.after && lost.buffers==2);
    assert(lost.texaddr[0]==texaddr0 && (s3d || units==1 || lost.texaddr[1]==texaddr1));
    assert(s3d || lost.texaddr[1]!=0xffffffffu);   /* (a disabled unit's saved address is no marker either) */
    assert(m->state[s3d ? 0x1a : 0x22]==texaddr0 && (units==1 || m->state[0x23]==texaddr1));
    glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
    draw(); glFinish(); assert(glGetError()==GL_NO_ERROR && m->rejected==rejected && m->triangles==triangles+2);
    struct mesa_drm_refusal r; mesa_drm_get_refusal(m->drm,&r); assert(!r.count);
}
#include "mesa_savage_frames.inc"
#include "mesa_savage_family.inc"
#include "mesa_hlslow.inc"
#include "mesa_hllight.inc"   /* fx-hllight */
#include "mesa_texture_age.inc"
#include "mesa_q3cin.inc"
/* fx-savage16: the complete Mesa 7.11.2 Savage driver on a 16 bpp screen
 * (savage_xmesa.c savageInitDriver cpp=2 -> frontFormat DV_PF_565,
 * savageInitScreen offers depth 16 / stencil 0, savage_dri.c zpp=cpp),
 * through the pinned Linux verifier at fb_bpp=16, depth_bpp=16: 64-pixel
 * colour/Z tiles, 16-bit destination and Z formats, and the driconf
 * texture_depth default (DRI_CONF_TEXTURE_DEPTH_FB) choosing 16-bit
 * texels. This is the path the 512x384x16 trial mode now opens. */
/* fx-gtamenu: the texture record's kind of UNIT, or NULL. */
static const struct mesa_drm_tex_kind *tex_kind(const struct mesa_drm_textures *t,unsigned unit) {
    for(unsigned i=0;i<MESA_DRM_TEX_KINDS && t->kinds[i].count;i++) if(t->kinds[i].unit==unit) return &t->kinds[i];
    return NULL;
}
static void rgb565_frame(void) {
    struct mock m={0};
    struct mesa_drm_config c={.chipset=7,.width=640,.height=480,.color_bits=16,.depth_bits=16,
        .heap_first=0x100000,.heap_bytes=0xf00000,.front=0x100000,.back=0x200000,.depth=0x300000,
        .color_pitch=1280,.depth_pitch=1280,.texture=0x400000,.texture_bytes=0xb00000};
    struct mesa_drm_host host={&m,allocate,deallocate,submit,NULL,NULL,NULL,NULL,NULL};
    m.drm=mesa_drm_create(&host,&c); assert(m.drm);
    drm_savage_init_t i=init(&c); i.depth_bpp=16;
    assert(!control(&m,DRM_SAVAGE_BCI_INIT,&i,sizeof(i)));
    unsigned char *fb=calloc(1,0x1000000),*aperture=calloc(1,0x5000000); assert(fb && aperture);
    struct cm_display d={.driver=1,.chipset=7,.width=640,.height=480,.color_bits=16,.depth_bits=16,
        .double_buffer=1,.front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.framebuffer=fb,.aperture=aperture,
        .framebuffer_bytes=0x1000000,.aperture_bytes=0x5000000,.aperture_pitch=8192,.opaque=&m,.ioctl=control};
    struct cm_context *ctx=cm_create(&d,NULL); assert(ctx);
    glViewport(0,0,640,480); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
    glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    GLuint textures[2]; glGenTextures(2,textures);
    for(unsigned unit=0;unit<2;unit++) {
        unsigned side=unit?8:256; uint32_t *pixels=malloc(side*side*4); assert(pixels);
        for(unsigned p=0;p<side*side;p++) pixels[p]=0xff8040c0u;
        glActiveTextureARB(GL_TEXTURE0_ARB+unit); glBindTexture(GL_TEXTURE_2D,textures[unit]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGB,side,side,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
        glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
        glEnable(GL_TEXTURE_2D); free(pixels);
    }
    triangle(); glFinish(); assert(glGetError()==GL_NO_ERROR);
    struct cm_cost cost; cm_get_cost(ctx,&cost);
    assert(!cost.error && !cost.fallback_mask && !cost.software_spans && cost.draws);
    assert(m.triangles==1 && !m.rejected);
    /* Linux savage_verify_state_s4 inputs: 16-bit destination (bit 31
     * clear, ten 64-pixel tiles) and 16-bit Z (bit 31 clear). */
    uint32_t dest=m.state[SAVAGE_DESTCTRL_S4]&~0x80u,z=m.state[SAVAGE_ZBUFOFF_S4];
    assert(dest==(((c.back>>11)<<8)|10u) && z==((c.depth>>11)|(10u<<25)));
    unsigned format=(m.state[SAVAGE_TEXDESCR_S4]>>8)&15u;
    assert(format==4 || format==5 || format==6); /* a 2-byte texel at texture_depth FB */
    /* fx-gtamenu: the texture record names both units as the hardware
     * sees them: 256^2 and 8^2, one level, the card heap, the 2-byte
     * format of TexDescr; nothing refused. */
    struct mesa_drm_textures tx; mesa_drm_take_textures(m.drm,&tx);
    const struct mesa_drm_tex_kind *k0=tex_kind(&tx,0),*k1=tex_kind(&tx,1);
    assert(tx.checks>=1 && tx.unit[0]>=1 && tx.unit[1]>=1 && !tx.none && !tx.refused && !tx.other);
    assert(k0 && k0->format==format && k0->wlog==8 && k0->hlog==8 && k0->levels==1 && !k0->heap);
    assert(k1 && k1->wlog==3 && k1->hlog==3 && k1->levels==1 && !k1->heap);
    mesa_drm_take_textures(m.drm,&tx); assert(!tx.checks && !tx.kinds[0].count);   /* taken: a new window */
    assert(!cm_swap(ctx) && m.swaps==1 && !m.rejected);
    /* GL_TEXTURE_2D off on both units: the draws name no unit (the legacy
     * texture environment's refusal in wined3d looks like this). */
    for(unsigned unit=0;unit<2;unit++) { glActiveTextureARB(GL_TEXTURE0_ARB+unit); glDisable(GL_TEXTURE_2D); }
    triangle(); glFinish(); assert(glGetError()==GL_NO_ERROR && !m.rejected);
    mesa_drm_take_textures(m.drm,&tx);
    assert(tx.checks>=1 && tx.none==tx.checks && !tx.unit[0] && !tx.unit[1] && !tx.kinds[0].count);
    glDeleteTextures(2,textures); cm_destroy(ctx);
    mesa_drm_destroy(m.drm); free(aperture); free(fb);
    printf("Mesa Savage RGB565/D16: complete driver at cpp=2, 16-bit destination/Z tiles, 16-bit texels, swap, no rejection PASS (%u words)\n",m.words);
}
/* fx-q3scanout (owner decision 2026-12-04): the unchanged Mesa 7.11.2 Savage
 * driver against the front-plane hooks of the verifier (mesa_drm.h
 * mesa_drm_front_hooks). savageSwapBuffers' SAVAGE_CMD_SWAP carries the
 * drawable's one clip rectangle, the whole drawable (kind 2), so a host that
 * names the scanout gets upstream's swap words with its destination
 * (offset 0, the linear descriptor) and the back plane as source. When the
 * application then draws into GL_FRONT, Mesa points DESTCTRL at the front
 * plane (savagestate.c savageDDDrawBuffer) and the verifier asks the host
 * to leave before that draw's words, after the swaps emitted so far; the
 * next swap writes the private (tiled) plane again. Without hooks nothing
 * changes (every other case of this file). */
static struct { struct mesa_drm *drm; unsigned kinds[4],leaves,swaps_at_leave; uint32_t bd,dest,dest_bd,source; int admit; } sf;
static int sf_front2d(void *ctx,int kind) {
    (void)ctx; assert(kind>=0 && kind<=3); sf.kinds[kind]++;
    if(kind==2 && sf.admit && !mesa_drm_front_scanout(sf.drm)) mesa_drm_front_target(sf.drm,0,sf.bd);
    return 0;
}
static int sf_front_leave(void *ctx) {
    struct mock *m=ctx; assert(mesa_drm_front_scanout(sf.drm));
    sf.leaves++; sf.swaps_at_leave=m->swaps; sf.admit=0;
    mesa_drm_front_target(sf.drm,0,0); return 0;
}
static void sf_on_swap(struct mock *m,const uint32_t *packet) {
    (void)packet; sf.dest=m->bitmap[0]; sf.dest_bd=m->bitmap[1]; sf.source=m->bitmap[2];
}
static void scanout_front_frames(void) {
    struct mock m={0};
    struct mesa_drm_config c=layout();
    struct mesa_drm_host host={&m,allocate,deallocate,submit,NULL,NULL,NULL,NULL,NULL};
    m.drm=mesa_drm_create(&host,&c); assert(m.drm);
    memset(&sf,0,sizeof(sf)); sf.drm=m.drm; sf.admit=1;
    sf.bd=0x10000000u|(32u<<16)|640u;   /* a linear 640-pixel 32 bpp scanout */
    const struct mesa_drm_front_hooks hooks={sf_front2d,sf_front_leave};
    mesa_drm_set_front(m.drm,&hooks);
    m.on_swap=sf_on_swap;
    drm_savage_init_t i=init(&c);
    assert(!control(&m,DRM_SAVAGE_BCI_INIT,&i,sizeof(i)));
    unsigned char *fb=calloc(1,0x1000000),*aperture=calloc(1,0x5000000); assert(fb && aperture);
    struct cm_display d={.driver=1,.chipset=7,.width=640,.height=480,.color_bits=32,.depth_bits=24,
        .double_buffer=1,.front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.framebuffer=fb,.aperture=aperture,
        .framebuffer_bytes=0x1000000,.aperture_bytes=0x5000000,.aperture_pitch=8192,.opaque=&m,.ioctl=control};
    struct cm_context *ctx=cm_create(&d,NULL); assert(ctx);
    const uint32_t tiled=640u|0x10000000u|(32u<<16)|(1u<<24);
    const uint32_t front_dest=((c.front>>11)<<8)|20u|0x80000000u, back_dest=((c.back>>11)<<8)|20u|0x80000000u;
    glViewport(0,0,640,480); glDisable(GL_TEXTURE_2D);
    for(unsigned frame=0;frame<2;frame++) {
        glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT);
        triangle();
        assert(!cm_swap(ctx) && m.swaps==frame+1 && !m.rejected);
        assert(sf.kinds[2]==frame+1 && !sf.kinds[1] && mesa_drm_front_scanout(m.drm));
        assert(!sf.dest && sf.dest_bd==sf.bd && sf.source==c.back);
        assert((m.state[SAVAGE_DESTCTRL_S4]&~0x80u)==back_dest);
    }
    assert(!sf.leaves && !sf.kinds[0]);
    /* The application draws into the front buffer with the 3D engine. */
    glDrawBuffer(GL_FRONT);
    triangle(); glFinish(); assert(glGetError()==GL_NO_ERROR && !m.rejected);
    struct cm_cost cost; cm_get_cost(ctx,&cost);
    assert(!cost.error && !cost.software_spans);
    assert(sf.leaves==1 && sf.swaps_at_leave==2 && !mesa_drm_front_scanout(m.drm) && !sf.kinds[3]);
    assert((m.state[SAVAGE_DESTCTRL_S4]&~0x80u)==front_dest);
    /* A further front draw, into the private plane now, is only announced (kind 3). */
    triangle(); glFinish(); assert(sf.kinds[3]>=1 && sf.leaves==1 && !m.rejected);
    /* A front clear is announced (kind 0) and, off the scanout, fills the private plane. */
    glClear(GL_COLOR_BUFFER_BIT); glFinish();
    assert(sf.kinds[0]>=1 && !m.rejected);
    glDrawBuffer(GL_BACK);
    triangle();
    assert(!cm_swap(ctx) && m.swaps==3 && !m.rejected && sf.kinds[2]==3);
    assert(sf.dest==c.front && sf.dest_bd==tiled && sf.source==c.back && sf.leaves==1);
    cm_destroy(ctx);
    mesa_drm_destroy(m.drm); free(aperture); free(fb);
    printf("fx-q3scanout Mesa Savage unchanged: swap of the whole drawable -> the named scanout (2 frames), GL_FRONT draw leaves before its words, next swap -> private front PASS (%u words)\n",m.words);
}
/* fx-agpport: the complete Mesa 7.11.2 Savage driver with the AGP texture
 * heap the DDX sets up on an AGP SuperSavage (savage_dri.c
 * SAVAGEDRIAgpInit/SAVAGEDRIFinishScreenInit: agpTextureHandle = the AGP
 * map, 16 MiB, log granularity 20), through the pinned Linux verifier with
 * agp_textures set as savage_do_init_bci does. A 512-square RGBA texture
 * does not fit the 256 KiB card heap: Mesa's driAllocateTexture puts it in
 * SAVAGE_AGP_HEAP, savagetex.c ORs location bit 0, savage_verify_texaddr
 * accepts it in the AGP map, and the upload names the AGP heap. Fails on
 * the pre-fx-agpport port, which refused agp_textures_offset and AGP
 * texture addresses. */
struct agp_uploads { unsigned agp,card; uint32_t first,last; const unsigned char *shadow; uint32_t agp_texture; };
struct agp_env { struct mock m; struct agp_uploads u; };
static int capture_upload(void *opaque,uint32_t offset,const void *data,uint32_t bytes) {
    struct agp_uploads *u=&((struct agp_env *)opaque)->u;
    if(offset>=0xe0000000u) {
        assert(offset+bytes<=0xe0000000u+(16u<<20));
        assert(data==u->shadow+(offset-u->agp_texture));  /* the RAM image of the AGP map */
        u->agp++; u->first=u->first?u->first:offset; u->last=offset+bytes;
    } else u->card++;
    return 0;
}
static int agp_control(void *ctx,unsigned cmd,void *arg,size_t bytes) { return control(&((struct agp_env *)ctx)->m,cmd,arg,bytes); }
static void agp_heap_frame(void) {
    static struct agp_env env;
    env=(struct agp_env){0};
    struct mesa_drm_config c=layout();
    c.texture_bytes=0x40000; c.agp_texture=0xe0000000u; c.agp_texture_bytes=16u<<20;
    struct mesa_drm_host host={&env.m,allocate,deallocate,submit,NULL,NULL,NULL,NULL,NULL};
    env.m.drm=mesa_drm_create(&host,&c); assert(env.m.drm);
    drm_savage_init_t i=init(&c);
    assert(control(&env.m,DRM_SAVAGE_BCI_INIT,&i,sizeof(i))==-22);             /* no AGP map named */
    i.agp_textures_offset=c.agp_texture; i.dma_type=SAVAGE_DMA_AGP;
    drm_savage_init_t wrong=i; wrong.agp_textures_offset+=4096u;
    assert(control(&env.m,DRM_SAVAGE_BCI_INIT,&wrong,sizeof(wrong))==-22);     /* another map */
    assert(!control(&env.m,DRM_SAVAGE_BCI_INIT,&i,sizeof(i)));
    unsigned rejected=env.m.rejected;
    unsigned char *fb=calloc(1,0x1000000),*aperture=calloc(1,0x5000000),*agp=calloc(1,16u<<20);
    assert(fb && aperture && agp);
    env.u=(struct agp_uploads){.shadow=agp,.agp_texture=c.agp_texture};
    struct cm_display d={.driver=1,.chipset=7,.width=640,.height=480,.color_bits=32,.depth_bits=24,
        .double_buffer=1,.alpha_bits=8,.stencil_bits=8,
        .front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.framebuffer=fb,.aperture=aperture,
        .framebuffer_bytes=0x1000000,.aperture_bytes=0x5000000,.aperture_pitch=8192,.opaque=&env,.ioctl=agp_control,
        .upload=capture_upload,.agp_texture=c.agp_texture,.agp_texture_bytes=c.agp_texture_bytes,.agp=agp};
    struct cm_context *ctx=cm_create(&d,NULL); assert(ctx);
    savageContextPtr s=SAVAGE_CONTEXT(_mesa_get_current_context());
    assert(s->savageScreen->textureSize[SAVAGE_AGP_HEAP]==16u<<20 && s->lastTexHeap==2);
    assert(s->savageScreen->texVirtual[SAVAGE_AGP_HEAP]==agp && s->textureHeaps[SAVAGE_AGP_HEAP]);
    glViewport(0,0,640,480); glEnable(GL_DEPTH_TEST);
    glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    /* fx-hllight (trial fact 4): after the first lock on the zeroed SAREA
     * (texmem.c driAgeTextures resets the LRU with driTexturesGone over the
     * whole heap) each heap is one evictable placeholder; the trial's
     * "used=16777216 largest=0" was that placeholder. It is not texture
     * memory in use. */
    glFinish();
    struct cm_texture_stats heaps;
    assert(cm_get_texture_stats(ctx,&heaps) && heaps.heap[1].size==16u<<20);
    printf("AGP heap before: used=%u largest=%u placeholder=%u\n",heaps.heap[1].used,heaps.heap[1].largest,heaps.heap[1].placeholder);
    assert(!heaps.heap[1].used && heaps.heap[1].placeholder==16u<<20 && !heaps.heap[1].largest);
    GLuint texture; glGenTextures(1,&texture);
    uint32_t *pixels=malloc(512*512*4); assert(pixels);
    for(unsigned p=0;p<512*512;p++) pixels[p]=0xff000000u|(p*2654435761u>>8);
    glActiveTextureARB(GL_TEXTURE0_ARB); glBindTexture(GL_TEXTURE_2D,texture);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,512,512,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_REPLACE); glEnable(GL_TEXTURE_2D); free(pixels);
    triangle(); glFinish(); assert(glGetError()==GL_NO_ERROR);
    struct cm_cost cost; cm_get_cost(ctx,&cost);
    assert(!cost.error && !cost.fallback_mask && !cost.software_spans && cost.draws);
    assert(env.u.agp && env.u.first<=(env.m.state[SAVAGE_TEXADDR0_S4]&~7u) && env.u.last>(env.m.state[SAVAGE_TEXADDR0_S4]&~7u));
    assert(env.m.triangles==1 && env.m.rejected==rejected);
    uint32_t addr=env.m.state[SAVAGE_TEXADDR0_S4];
    assert((addr&7u)==3u && (addr&~7u)>=c.agp_texture && (addr&~7u)<c.agp_texture+c.agp_texture_bytes);
    /* fx-gtamenu: the texture record names the AGP heap. */
    {
        struct mesa_drm_textures tx; mesa_drm_take_textures(env.m.drm,&tx);
        const struct mesa_drm_tex_kind *k=tex_kind(&tx,0);
        assert(tx.unit[0]>=1 && !tx.unit[1] && !tx.refused && k && k->heap==1 && k->wlog==9 && k->hlog==9 && k->format==3);
    }
    /* The allocation evicted the placeholder (driAllocateTexture's
     * duty-sorted pass), as upstream: the heap now holds the texture. */
    assert(cm_get_texture_stats(ctx,&heaps));
    printf("AGP heap after: used=%u largest=%u placeholder=%u\n",heaps.heap[1].used,heaps.heap[1].largest,heaps.heap[1].placeholder);
    assert(!heaps.heap[1].placeholder && heaps.heap[1].used>=1u<<20 && heaps.heap[1].used+heaps.heap[1].largest==16u<<20);
    puts("fx-hllight AGP heap: the reset placeholder is reported apart from used, and the first AGP texture evicts it PASS");
    /* The image Mesa tiled is in the AGP map's RAM image. */
    unsigned nonzero=0; for(uint32_t at=(addr&~7u)-c.agp_texture,k=0;k<4096;k++) nonzero+=agp[at+k]!=0;
    assert(nonzero);
    assert(!cm_swap(ctx) && env.m.swaps==1 && env.m.rejected==rejected);
    /* Verifier: an AGP footprint past the map, and AGP without a map. */
    drm_savage_cmd_header_t cmds[3]={0};
    struct drm_clip_rect box={0,0,640,480};
    uint32_t vertices[30]={0};
    drm_savage_cmdbuf_t b={.cmd_addr=cmds,.size=3,.box_addr=&box,.nbox=1,.vb_addr=vertices,.vb_size=sizeof(vertices),.vb_stride=10};
    cmds[0].state.cmd=SAVAGE_CMD_STATE;cmds[0].state.start=0x22;cmds[0].state.count=1;
    ((uint32_t *)(cmds+1))[0]=c.agp_texture+c.agp_texture_bytes-2048u+3u;
    cmds[2].prim.cmd=SAVAGE_CMD_VB_PRIM;cmds[2].prim.count=3;
    /* fx-q3cpu round 4: the address is inside the map, so upstream emits
     * the STATE (Linux); the CiukiOS footprint check refuses the draw. */
    unsigned draws=env.m.draws;
    assert(control(&env.m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22 && env.m.draws==draws);
    unsigned submits=env.m.submits;
    ((uint32_t *)(cmds+1))[0]=0xd0000000u+3u;   /* below the map: upstream refuses the STATE itself */
    assert(control(&env.m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22 && env.m.submits==submits && env.m.draws==draws);
    glDeleteTextures(1,&texture); cm_destroy(ctx);
    mesa_drm_destroy(env.m.drm);
    /* The same address on a client without an AGP heap. */
    struct mesa_drm_config local=layout();
    struct mock m={0}; host.ctx=&m; m.drm=mesa_drm_create(&host,&local); assert(m.drm);
    i=init(&local); assert(!control(&m,DRM_SAVAGE_BCI_INIT,&i,sizeof(i)));
    ((uint32_t *)(cmds+1))[0]=addr;
    /* No texture is enabled yet, so upstream emits the STATE; the draw is
     * refused (no AGP heap, no client targets) and never reaches the engine. */
    assert(control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22 && !m.draws);
    struct mesa_drm_config bad=layout(); bad.agp_texture=0xe0000800u; bad.agp_texture_bytes=4096;
    assert(!mesa_drm_create(&host,&bad));   /* unaligned map */
    bad.agp_texture=0xe0000000u; bad.agp_texture_bytes=0;
    assert(!mesa_drm_create(&host,&bad));   /* address without a heap */
    mesa_drm_destroy(m.drm); free(agp); free(aperture); free(fb);
    printf("Mesa Savage AGP heap: 512^2 texture in SAVAGE_AGP_HEAP (texAddr %08x, %u AGP uploads), verifier bounds, init map, swap PASS\n",addr,env.u.agp);
}
/* fx-hlstep: the refusal record (mesa_drm.h mesa_drm_refusal). The first
 * buffer is the shape the trial machine refused (boot 131: error -22, no word
 * of it on the engine): its first command is the whole Savage4 register
 * state with the texture unit enabled and texAddr0 = ffffffff, which Linux
 * savage_verify_texaddr refuses ("reserved bits"). That refusal is upstream's
 * and stays; the record names it. Then one of the port's own per-buffer
 * checks, one of its draw checks behind an accepted STATE, and an upstream
 * draw check, each with the command it refused. */
static void refusal_records(void) {
    struct mock m={0}; struct mesa_drm_config c=layout();
    struct mesa_drm_host host={&m,allocate,deallocate,submit,NULL,NULL,NULL,NULL,NULL};
    m.drm=mesa_drm_create(&host,&c); assert(m.drm && !mesa_drm_start(m.drm));
    struct mesa_drm_refusal r; mesa_drm_get_refusal(m.drm,&r); assert(!r.count);
    drm_savage_cmd_header_t cmds[20]={0};
    cmds[0].state.cmd=SAVAGE_CMD_STATE; cmds[0].state.global=1; cmds[0].state.start=0x1e; cmds[0].state.count=28u;
    uint32_t *regs=(uint32_t *)(cmds+1);
    regs[0x33-0x1e]=(c.depth>>11)|(20u<<25)|0x80000000u;
    regs[0x34-0x1e]=((c.back>>11)<<8)|20u|0x80000000u;
    regs[0x27-0x1e]=0x02000000u|9u|(9u<<4)|(3u<<8);   /* tex0En, 512x512 ARGB8888 */
    regs[0x22-0x1e]=0xffffffffu;                      /* savagestate.c's forced-emit marker */
    cmds[15].prim.cmd=SAVAGE_CMD_VB_PRIM; cmds[15].prim.prim=SAVAGE_PRIM_TRILIST; cmds[15].prim.count=3;
    uint32_t vertices[40]={0};
    struct drm_clip_rect box={0,0,640,480};
    drm_savage_cmdbuf_t b={.cmd_addr=cmds,.size=16,.vb_addr=vertices,.vb_size=sizeof(vertices),.vb_stride=10,.box_addr=&box,.nbox=1};
    struct mesa_drm_stats t;
    assert(control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22 && !m.submits);
    mesa_drm_get_stats(m.drm,&t); assert(t.rejected==1 && !t.partial && !t.words);
    mesa_drm_get_refusal(m.drm,&r);
    assert(r.count==1 && r.error==-22 && r.command==DRM_SAVAGE_BCI_CMDBUF && r.line && !strcmp(r.site,"savage_verify_texaddr"));
    assert(!strcmp(r.text,"bad texAddr0 ffffffff (reserved bits)"));
    assert(!r.at && (r.header[0]&255u)==SAVAGE_CMD_STATE && (r.header[0]>>16)==28u && (r.header[1]&65535u)==0x1e);
    assert(r.size==16 && r.vb_size==sizeof(vertices) && r.vb_stride==10 && r.nbox==1 && !r.prefix && !r.words);
    /* The state Mesa emits now (the address the engine holds) is accepted. */
    regs[0x22-0x1e]=c.texture|2u;
    assert(!control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b)) && m.submits==1 && m.triangles==1);
    mesa_drm_get_refusal(m.drm,&r); assert(r.count==1);
    /* A per-buffer check of the port: before upstream's walk, no command. */
    box.x2=641;
    assert(control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22 && m.submits==1);
    mesa_drm_get_refusal(m.drm,&r);
    assert(r.count==2 && !r.line && !strcmp(r.site,"buffer_clip_rect") && r.at==UINT32_MAX && !r.header[0] && !r.words);
    assert(!strcmp(r.text,"box 0 of 1: 0,0-641,480 outside drawable 640x480"));
    box.x2=640;
    /* A draw check of the port behind the accepted STATE: the prefix is on
     * the engine (words), the record names the draw and the vertex dword. */
    vertices[10+6]=0x7fc00000u;
    assert(control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22 && m.submits==2 && m.triangles==1);
    mesa_drm_get_refusal(m.drm,&r);
    assert(r.count==3 && !r.line && !strcmp(r.site,"draw_vertex") && r.at==15 && r.words);
    assert((r.header[0]&255u)==SAVAGE_CMD_VB_PRIM && (r.header[1]&65535u)==3 && !(r.header[1]>>16));
    assert(!strcmp(r.text,"vertex 1 (element 1 of 3) skip 00 dword 6 = 7fc00000 (x 00000000 y 00000000)"));
    mesa_drm_get_stats(m.drm,&t); assert(t.rejected==3 && t.partial==1);
    vertices[10+6]=0;
    /* An upstream draw check: its DRM_ERROR text and line. */
    cmds[15].prim.count=4;
    assert(control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22 && m.triangles==1);
    mesa_drm_get_refusal(m.drm,&r);
    assert(r.count==4 && r.line && !strcmp(r.site,"savage_dispatch_vb_prim") && r.at==15 && (r.header[1]&65535u)==4);
    assert(!strcmp(r.text,"wrong number of vertices 4 in TRILIST"));
    /* A footprint outside the heap: named when the targets are computed. */
    cmds[15].prim.count=3; regs[0x22-0x1e]=(c.texture+c.texture_bytes-2048u)|2u;
    assert(control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22 && m.triangles==1);
    mesa_drm_get_refusal(m.drm,&r);
    assert(r.count==5 && !strcmp(r.site,"texture_footprint") && r.at==15 && strstr(r.text,"footprint 1048576 bytes outside heap"));
    regs[0x22-0x1e]=c.texture|2u;
    assert(!control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b)) && m.triangles==2);
    mesa_drm_get_refusal(m.drm,&r); assert(r.count==5);
    mesa_drm_destroy(m.drm);
    puts("fx-hlstep refusal record: upstream texAddr marker refusal (first command, no word emitted), port buffer/draw/texture checks and an upstream draw check named with their command PASS");
}
int main(int argc,char **argv) {
    setbuf(stdout,NULL);
    if((argc==3 || argc==4) && !strcmp(argv[1],"hllows")) {
        /* fx-hllows rows alone: hllows <2|7> [interleave|double|unresident0|unresident1] */
        unsigned chip=(unsigned)strtoul(argv[2],NULL,10);assert(chip==2 || chip==7);
        const char *row=argc==4 ? argv[3] : "";
        if(!*row || !strcmp(row,"interleave")) light_eviction(chip,2);
        if(!*row || !strcmp(row,"double")) light_eviction(chip,3);
        if(!*row || !strcmp(row,"unresident0")) light_unresident(chip,0);
        if(chip==7 && (!*row || !strcmp(row,"unresident1"))) light_unresident(chip,1);
        return 0;
    }
    if((argc==2 || argc==3) && !strcmp(argv[1],"hllight")) {
        /* fx-hllight model alone: hllight [chip]; every family by default. */
        if(argc==3) hl_light((unsigned)strtoul(argv[2],NULL,10),true);
        else for(unsigned chip=1;chip<=7;chip++) hl_light(chip,chip==2 || chip==7);
        return 0;
    }
    if(argc==2 && !strcmp(argv[1],"scissor")) { initial_scissor(); return 0; }
    if(argc==1) initial_scissor();
    if(argc==1) preflight_memo();
    if(argc==1) clear_frames();
    if(argc==1) rgb565_frame();
    if(argc==1) q3cin_cinematic();   /* fx-q3cin */
    if(argc==1) scanout_front_frames();   /* fx-q3scanout */
    if(argc==1) agp_heap_frame();
    if(argc==1) { control_ref_path(); vertex_skip_path(); }
    if(argc==1) continued_flushes();
    if(argc==1) refusal_records();   /* fx-hlstep */
    if(argc==1) s3d_rejections();
    if(argc==1) family_frames();
    if(argc==1) { texture_tickets(); light_frames(2); light_frames(7);
        light_eviction(2,0); light_eviction(7,0); light_eviction(2,1); light_eviction(7,1);
        light_eviction(2,2); light_eviction(7,2); light_eviction(2,3); light_eviction(7,3);
        light_unresident(2,0); light_unresident(7,0); light_unresident(7,1); }
    option_defaults();
    struct mock m={0}; struct mesa_drm_config c=layout();
    struct mesa_drm_host host={&m,allocate,deallocate,submit,NULL,NULL,NULL,NULL,NULL};
    m.drm=mesa_drm_create(&host,&c); assert(m.drm);
    drm_savage_init_t i=init(&c); assert(!control(&m,DRM_SAVAGE_BCI_INIT,&i,sizeof(i)));
    unsigned char *fb=calloc(1,0x1000000),*aperture=calloc(1,0x5000000); assert(fb && aperture);
    struct cm_display d={.driver=1,.chipset=7,.width=640,.height=480,.color_bits=32,.depth_bits=24,
        .double_buffer=1,.alpha_bits=8,.stencil_bits=8,
        .front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture,.texture_bytes=c.texture_bytes,.framebuffer=fb,.aperture=aperture,
        .framebuffer_bytes=0x1000000,.aperture_bytes=0x5000000,.aperture_pitch=8192,.opaque=&m,.ioctl=fault_control};
    struct cm_context *ctx=cm_create(&d,NULL); assert(ctx); live_context=ctx;
    if(argc==2) {
        savageContextPtr s=SAVAGE_CONTEXT(_mesa_get_current_context());
        if(!strcmp(argv[1],"event")) {
            fail_command=DRM_SAVAGE_BCI_EVENT_EMIT;savageEmitEvent(s,0);
        } else if(!strcmp(argv[1],"wait")) {
            fail_command=DRM_SAVAGE_BCI_EVENT_WAIT;savageWaitEvent(s,0);
        } else {
            savageAllocCmdBuf(s,0)->cmd.cmd=SAVAGE_CMD_SWAP;
            if(!strcmp(argv[1],"allocation")) { s->scissor.enabled=1;fail_malloc=1; }
            else fail_command=DRM_SAVAGE_BCI_CMDBUF;
            /* A flush must never return with full command/vertex cursors
             * after an allocation, lease or transport rejection. */
            savageFlushCmdBuf(s,GL_FALSE);
        }
        fputs("ERROR: fatal driver failure returned to Mesa allocator\n",stderr);
        abort();
    }
    glViewport(0,0,640,480); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    /* Check Mesa's generic array validation directly. Savage exposes the
     * conventional colour arrays, without a vertex program extension. */
    {
        static const GLubyte bgra[]={0x40,0x80,0xcb,0xff};
        GLint size=0;
        _mesa_VertexAttribPointerARB(1,GL_BGRA,GL_UNSIGNED_BYTE,GL_FALSE,0,bgra);
        assert(glGetError()==GL_INVALID_VALUE);
        _mesa_VertexAttribPointerARB(1,GL_BGRA,GL_UNSIGNED_BYTE,GL_TRUE,0,bgra);
        _mesa_GetVertexAttribivARB(1,GL_VERTEX_ATTRIB_ARRAY_SIZE_ARB,&size);
        assert(size==GL_BGRA && glGetError()==GL_NO_ERROR);
        _mesa_SecondaryColorPointerEXT(GL_BGRA,GL_UNSIGNED_BYTE,0,bgra);
        glGetIntegerv(GL_SECONDARY_COLOR_ARRAY_SIZE_EXT,&size);
        assert(size==GL_BGRA && glGetError()==GL_NO_ERROR);
        GLfloat secondary[4];
        glEnableClientState(GL_SECONDARY_COLOR_ARRAY_EXT);
        glArrayElement(0);
        glGetFloatv(GL_CURRENT_SECONDARY_COLOR_EXT,secondary);
        for(unsigned i=0;i<3;i++) assert((unsigned)(secondary[i]*255+0.5f)==bgra[2-i]);
        glDisableClientState(GL_SECONDARY_COLOR_ARRAY_EXT);
        assert(glGetError()==GL_NO_ERROR);
        _mesa_EnableVertexAttribArrayARB(1);
        glArrayElement(0);
        GLfloat attrib[4];
        _mesa_GetVertexAttribfvARB(1,GL_CURRENT_VERTEX_ATTRIB_ARB,attrib);
        for(unsigned i=0;i<4;i++) assert((unsigned)(attrib[i]*255+0.5f)==bgra[i==3?3:2-i]);
        _mesa_DisableVertexAttribArrayARB(1);
        assert(glGetError()==GL_NO_ERROR);
    }
    GLuint textures[2]; glGenTextures(2,textures);
    for(unsigned unit=0;unit<2;unit++) {
        unsigned side=unit?8:512; uint32_t *pixels=malloc(side*side*4); assert(pixels);
        for(unsigned p=0;p<side*side;p++) pixels[p]=0xffffffff;
        glActiveTextureARB(GL_TEXTURE0_ARB+unit); glBindTexture(GL_TEXTURE_2D,textures[unit]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP);
        glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,side,side,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
        glEnable(GL_TEXTURE_2D); free(pixels);
    }
    triangle(); glFinish(); assert(glGetError()==GL_NO_ERROR);
    struct cm_cost cost; cm_get_cost(ctx,&cost);
    assert(!cost.error && !cost.fallback_mask && !cost.software_spans && cost.draws);
    assert(m.triangles==1 && m.states && !m.rejected);
    struct cm_texture_stats textures_before,textures_after;
    assert(cm_get_texture_stats(ctx,&textures_before));
    assert(textures_before.textured==1 && !textures_before.untextured);
    assert(textures_before.heap[0].used && textures_before.heap[0].largest &&
           textures_before.heap[0].largest<=textures_before.heap[0].size-textures_before.heap[0].used);
    /* fx-agpport: without an AGP heap every texture stays in card memory. */
    assert((m.state[SAVAGE_TEXADDR0_S4]&7u)==2u && SAVAGE_CONTEXT(_mesa_get_current_context())->lastTexHeap==1);
    assert(!cm_swap(ctx)); assert(m.swaps);
    lost_context_state(&m,ctx,0,2,triangle);   /* fx-hlstep */
    {
        /* More than MaxArrayLockSize between the index bounds forces
         * vbo_split_copy even though the draw has only one triangle. */
        static const GLfloat pos[3200][2]={{-.5f,-.5f},{.5f,-.5f},[3199]={0,.5f}};
        static const GLushort idx[]={0,1,3199};
        static GLubyte colors[3200][4];
        for(unsigned i=0;i<3200;i++) memcpy(colors[i],(GLubyte[]){0x40,0x80,0xcb,0xff},4);
        unsigned before=m.draws;
        glVertexPointer(2,GL_FLOAT,0,pos);
        glColorPointer(GL_BGRA,GL_UNSIGNED_BYTE,0,colors);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        m.on_draw=check_split_color;
        glDrawElements(GL_TRIANGLES,3,GL_UNSIGNED_SHORT,idx);
        glFinish();
        m.on_draw=NULL;
        glDisableClientState(GL_COLOR_ARRAY);
        glDisableClientState(GL_VERTEX_ARRAY);
        assert(m.draws==before+1 && glGetError()==GL_NO_ERROR);
        puts("Savage split indexed BGRA 0..3199 PASS");
    }
    /* A large base is legal state on a temporarily incomplete texture.
     * The driver sees it before Mesa's completeness check. */
    glActiveTextureARB(GL_TEXTURE0_ARB);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,1000);
    assert(cm_get_texture_stats(ctx,&textures_after));
    assert(textures_after.parameters==textures_before.parameters+1 &&
           textures_after.nonalloc==textures_before.nonalloc+1 &&
           textures_after.heap[0].used<textures_before.heap[0].used &&
           !textures_after.lru && !textures_after.mru);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0);
    triangle(); glFinish(); assert(glGetError()==GL_NO_ERROR && !m.rejected);
    {
        /* ArrayElement issues generic attribute zero as the last vertex. */
        static const GLubyte bgra[][4]={{0,0,0,255},{0,0,255,255},{0,255,0,255}};
        unsigned before=m.triangles;
        _mesa_VertexAttribPointerARB(0,GL_BGRA,GL_UNSIGNED_BYTE,GL_TRUE,0,bgra);
        _mesa_EnableVertexAttribArrayARB(0);
        glBegin(GL_TRIANGLES);
        for(unsigned i=0;i<3;i++) glArrayElement(i);
        glEnd();
        _mesa_DisableVertexAttribArrayARB(0);
        glFinish();
        assert(glGetError()==GL_NO_ERROR && m.triangles==before+1 && !m.rejected);
    }
    puts("fx-hlstep lost-context state: a command buffer that fills while Mesa emits register changes saves the texture addresses the engine holds, the next buffer is accepted (SuperSavage, 2 units, real GL) PASS");
    verifier_rejections(&m);
    unsigned q3words=m.words;
    event_wrap(&m);
    glDeleteTextures(2,textures); cm_destroy(ctx);
    mesa_drm_destroy(m.drm); free(aperture); free(fb);
    printf("Mesa Savage: real GL Q3 states -> original DRM verifier PASS (%u triangles, %u Q3 words, %u rejected)\n",m.triangles,q3words,m.rejected);
    return 0;
}
