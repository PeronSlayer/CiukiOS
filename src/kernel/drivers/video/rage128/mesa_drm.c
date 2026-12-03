/* SPDX-License-Identifier: MIT
 * Complete Linux state emitter behind copied preflight and transactional
 * staging. The separate owner CCE personality runs the original PCI lifecycle. */
#include "mesa_drm.h"
#define CIUKI_R128_DRM_PORT 1
#include "mesa_drm_port.h"
#include "../../../../../sdk/mesa/drivers/r128/wire.h"
#include "../../../../../third_party/linux-dri1-drm/r128/r128_drv.h"
#define RING_WORDS 65536u
/* fx-legacydrm round 4: Mesa 7.11.2 r128_ioctl.c 217 R128_MAX_OUTSTANDING,
 * the swaps r128WaitForFrameCompletion lets the hardware lag behind. */
#define R128_MAX_OUTSTANDING 2u
/* fx-legacydrm round 3: the struct pci_dev r128_getparam reads
 * (to_pci_dev(dev->dev)->irq): the line of the owner's installed interrupt. */
struct pci_dev { int irq; };
struct r128_mesa {
    struct r128_mesa_host host;
    struct r128_mesa_config config;
    struct r128_mesa_stats stats;
    drm_r128_private_t upstream;
    drm_r128_sarea_t state;
    drm_r128_buf_priv_t buffer_private;
    struct drm_buf buffer;
    struct drm_buf *buffer_list[1];
    struct drm_device_dma dma;
    drm_local_map_t map;
    struct drm_device device;
    struct drm_file file;
    struct pci_dev pci;
    struct firmware firmware;
    uint32_t *ring;
    unsigned char *vertices,*temp;
    unsigned temp_used;
    uint32_t last_frame,last_dispatch;
    /* fx-legacydrm round 5 (L.10): a FLIP reached the module (its
     * r128_do_init_pageflip may have programmed the CRTC): the saved console
     * scanout is owed until r128_mesa_flip_cleanup proved it back. */
    bool scanout_owed;
    int error;
    const struct r128_mesa_user *user; /* fx-q3cpu round 5: inside r128_mesa_control_ref only */
};
_Static_assert(sizeof(struct r128_mesa)+(RING_WORDS+32u)*4u+2u*CM_R128_BUFFER_BYTES<384u*1024u,"verifier resident reservation");
uint32_t r128_mesa_read(struct r128_mesa *m,unsigned reg) {
    return m->host.read?m->host.read(m->host.ctx,reg):0;
}
void r128_mesa_write(struct r128_mesa *m,unsigned reg,uint32_t value) {
    /* COMMIT_RING commits only to staging RAM. No accepted draw can program
     * a register outside the owner's later transport. */
    if(m->error || reg==R128_PM4_BUFFER_DL_WPTR) return;
    if(m->host.write) {
        int e=m->host.write(m->host.ctx,reg,value);if(e) m->error=e;
    } else m->error=-EOPNOTSUPP;
}
void *r128_mesa_tmp(struct r128_mesa *m,const void *p,size_t n) {
    if(n>CM_R128_BUFFER_BYTES-m->temp_used)return (void *)(intptr_t)-ENOMEM;
    void *out=m->temp+m->temp_used;m->temp_used+=(n+3u)&~3u;
    if(p)memcpy(out,p,n);return out;
}
unsigned long r128_mesa_copy_from_user(struct r128_mesa *m,void *to,const void *from,unsigned long n) {
    if(!n) return 0;
    if(m && m->user) return (uintptr_t)from>UINT32_MAX || n>UINT32_MAX ||
        m->user->read(m->user->ctx,to,(uint32_t)(uintptr_t)from,(uint32_t)n) ? n : 0;
    memcpy(to,from,n);return 0;
}
int r128_wait_ring(drm_r128_private_t *p,int n) { (void)p;(void)n;return -EBUSY; }
int r128_do_cce_idle(drm_r128_private_t *p) {
    return p->port->host.idle?p->port->host.idle(p->port->host.ctx):-EOPNOTSUPP;
}
void r128_freelist_reset(struct drm_device *dev) { (void)dev; }
static int r128_do_wait_for_idle(drm_r128_private_t *p) { return r128_do_cce_idle(p); }
/* fx-legacydrm round 3: r128_getparam (r128_state.c, compiled since this
 * round) copies its int to param->value, which the verifier points at its
 * own kernel variable (control_run); no other caller exists here. */
#define to_pci_dev(d) ((struct pci_dev *)(d))
#define copy_to_user(d,s,n) (memcpy((d),(s),(n)),0ul)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wsign-compare"
#include "../../../../../third_party/linux-dri1-drm/r128/r128_cce.c"
#include "../../../../../third_party/linux-dri1-drm/r128/r128_state.c"
#pragma clang diagnostic pop

static int contained(uint32_t first,uint32_t bytes,uint32_t at,uint64_t n) {
    return n && at>=first && (uint64_t)at+n<=(uint64_t)first+bytes;
}
static int config_valid(const struct r128_mesa_config *c) {
    if(!c || !c->width || !c->height || c->width>2048 || c->height>2048 ||
       (c->color_bits!=16 && c->color_bits!=32) || (c->depth_bits!=16 && c->depth_bits!=24) ||
       !c->heap_first || (c->heap_first&4095u) || (c->heap_bytes&4095u) ||
       (uint64_t)c->heap_first+c->heap_bytes>32u*1024*1024 ||
       c->color_pitch< c->width*(c->color_bits/8) || (c->color_pitch&31u) ||
       c->depth_pitch< c->width*(c->depth_bits==16?2:4) || (c->depth_pitch&31u) ||
       c->color_pitch>8192 || c->depth_pitch>8192 || c->texture_bytes<65536 || c->flip>1) return 0;
    uint32_t at[5]={c->front,c->back,c->depth,c->texture,c->dma_first};
    uint64_t n[5]={(uint64_t)c->color_pitch*((c->height+15)&~15u),
        (uint64_t)c->color_pitch*((c->height+15)&~15u),
        (uint64_t)c->depth_pitch*((c->height+15)&~15u),c->texture_bytes,CM_R128_BUFFER_BYTES};
    for(unsigned i=0;i<5;i++) {
        if((at[i]&4095u) || !contained(c->heap_first,c->heap_bytes,at[i],n[i])) return 0;
        for(unsigned j=0;j<i;j++) if(!((uint64_t)at[i]+n[i]<=at[j] || (uint64_t)at[j]+n[j]<=at[i])) return 0;
    }
    return 1;
}
static uint32_t pitch_offset(uint32_t at,uint32_t pitch,uint32_t bpp) {
    return ((pitch/(bpp/8)/8)<<21)|(at>>5);
}
static int texture_valid(const struct r128_mesa_config *c,const drm_r128_sarea_t *s,unsigned unit) {
    if(!(s->context_state.tex_cntl_c&(0x10u<<unit))) return 1;
    const drm_r128_texture_regs_t *t=&s->tex_state[unit];
    unsigned desc=s->context_state.tex_size_pitch_c>>(unit*16);
    unsigned w=desc&15u,max=(desc>>4)&15u,h=(desc>>8)&15u,min=(desc>>12)&15u;
    if(w>10 || h>10 || max!=(w>h?w:h) || min>max || (t->tex_cntl&0x80000000u)) return 0;
    unsigned fmt=(t->tex_cntl>>16)&15u,bpp;
    switch(fmt) {
    case 3:case 4:case 11:case 12:case 15:bpp=2;break;
    case 6:bpp=4;break;
    case 8:case 9:bpp=1;break;
    default:return 0; /* Reject palette/VQ/system-memory formats. */
    }
    unsigned levels=(t->tex_cntl&0x80u)?1:max-min+1;
    for(unsigned level=0;level<levels;level++) {
        unsigned width=1u<<(w>level?w-level:0),height=1u<<(h>level?h-level:0);
        unsigned bank=levels==1?0:levels-level-1;
        uint32_t at=t->tex_offset[bank];
        uint64_t bytes=((uint64_t)width*height*bpp+31u)&~(uint64_t)31u;
        if((at&31u) || !contained(c->texture,c->texture_bytes,at,bytes)) return 0;
    }
    return 1;
}
static int state_valid(const struct r128_mesa_config *c,const drm_r128_sarea_t *s) {
    const drm_r128_context_regs_t *r=&s->context_state;
    uint32_t front=pitch_offset(c->front,c->color_pitch,c->color_bits),back=pitch_offset(c->back,c->color_pitch,c->color_bits);
    return (r->dst_pitch_offset_c==front || r->dst_pitch_offset_c==back) &&
        r->z_offset_c==c->depth && r->z_pitch_c==((c->depth_pitch/(c->depth_bits==16?2:4)/8)|0x10000u) &&
        ((r->dp_gui_master_cntl_c>>8)&15u)==(c->color_bits==16?4u:6u) &&
        (r->z_sten_cntl_c&6u)==(c->depth_bits==16?0u:2u) &&
        !r->window_xy_offset && texture_valid(c,s,0) && texture_valid(c,s,1);
}
static int vertex_valid(const drm_r128_sarea_t *s,const uint32_t *v) {
    /* Position, reciprocal-W and texture coordinates must be finite; packed
     * colors are deliberately not interpreted as floating-point values. */
    if((v[0]&0x7fffffffu)>0x45800000u || (v[1]&0x7fffffffu)>0x45800000u ||
       (v[2]&0x7f800000u)==0x7f800000u ||
       ((s->vc_format&1u) && (v[3]&0x7f800000u)==0x7f800000u)) return 0;
    unsigned start=4+!!(s->vc_format&1u)+!!(s->vc_format&0x40u);
    for(unsigned i=start;i<s->vertsize;i++) if((v[i]&0x7f800000u)==0x7f800000u) return 0;
    return 1;
}
/* payload: the vertex_bytes after the header (inline CONTROL) or already
 * in the DMA buffer (CONTROL_REF); NULL only for CONTROL_REF's STIPPLE,
 * whose mask upstream reads itself and this check never inspects. */
static int preflight(struct r128_mesa *m,unsigned cmd,const struct cm_r128_wire *w,const void *payload,uint32_t payload_bytes) {
    if(w->version!=CM_R128_WIRE_VERSION ||
       w->vertex_bytes>CM_R128_BUFFER_BYTES || payload_bytes!=w->vertex_bytes ||
       (!payload && payload_bytes && cmd!=DRM_R128_STIPPLE) ||
       w->state.nbox>R128_NR_SAREA_CLIPRECTS || (w->state.dirty&~R128_UPLOAD_ALL)) return -EINVAL;
    /* fx-legacydrm round 5 (L.10): a flip client's SAREA carries the DDX's
     * pfAllowPageFlip (1) and the module's pfCurrentPage (0/1, which the
     * module writes and never reads: its own current_page is used). */
    if(m->config.flip ? (unsigned)w->state.pfAllowPageFlip>1u || (unsigned)w->state.pfCurrentPage>1u :
       w->state.pfCurrentPage || w->state.pfAllowPageFlip) return -EINVAL;
    const drm_r128_sarea_t *s=&w->state;
    for(unsigned i=0;i<s->nbox;i++) {
        const struct drm_clip_rect *b=&s->boxes[i];
        if(b->x1>=b->x2 || b->y1>=b->y2 || b->x2>m->config.width || b->y2>m->config.height) return -EINVAL;
    }
    const uint32_t *a=w->argument;
    unsigned used=0,expected=0;
    switch(cmd) {
    case DRM_R128_CCE_IDLE:used=0;break;
    case DRM_R128_GETPARAM:used=1;break;   /* fx-legacydrm round 3: argument[0] = param */
    case DRM_R128_SWAP:if(!s->nbox) return -EINVAL;break;
    case DRM_R128_FLIP:if(!m->config.flip) return -EOPNOTSUPP;break;   /* fx-legacydrm round 5 */
    case DRM_R128_CLEAR:used=5;if(!s->nbox || (a[0]&~7u)) return -EINVAL;break;
    case DRM_R128_STIPPLE:expected=128;break;
    case DRM_R128_VERTEX:case DRM_R128_INDICES: {
        used=cmd==DRM_R128_VERTEX?3:4;
        if(!s->nbox || !state_valid(&m->config,s) || a[0]<1 || a[0]>7 ||
           (s->vc_format&~0x1c9u) || !(s->vc_format&8u) ||
           s->vertsize!=4u+!!(s->vc_format&1u)+!!(s->vc_format&0x40u)+2*!!(s->vc_format&0x80u)+2*!!(s->vc_format&0x100u)) return -EINVAL;
        const uint32_t *v=payload;unsigned nv;
        if(cmd==DRM_R128_VERTEX) {
            uint64_t n=(uint64_t)a[1]*s->vertsize*4;
            if(n>CM_R128_BUFFER_BYTES || a[2]>1) return -EINVAL;
            expected=(unsigned)n;nv=a[1];
        } else {
            if(a[1]<20 || (a[1]-20)&7u || a[2]<a[1] || a[2]>CM_R128_BUFFER_BYTES-4 ||
               (a[1]&1u) || (a[2]&1u) || a[3]>1) return -EINVAL;
            expected=CM_R128_BUFFER_BYTES;nv=(a[1]-20)/(s->vertsize*4);
            if(w->vertex_bytes!=expected) return -EINVAL;
            const uint16_t *ix=(const void *)((const unsigned char *)v+a[1]);
            for(unsigned i=0;i<(a[2]-a[1])/2;i++) if(ix[i]>=nv) return -EINVAL;
        }
        if(w->vertex_bytes!=expected) return -EINVAL;
        for(unsigned i=0;i<nv;i++) if(!vertex_valid(s,v+i*s->vertsize)) return -EINVAL;
        break;
    }
    case DRM_R128_BLIT: {
        used=7;expected=CM_R128_BUFFER_BYTES;
        unsigned bpp=a[2]==6?4:(a[2]==3 || a[2]==4 || a[2]==11 || a[2]==12 || a[2]==15)?2:(a[2]==8 || a[2]==9)?1:0;
        uint64_t pitch=(uint64_t)a[0]*8,span;
        if(!bpp || !a[0] || a[0]>128 || !a[5] || !a[6] || a[5]>1024 || a[6]>1024 ||
           a[3]>1024 || a[4]>1024 || (uint64_t)a[3]+a[5]>pitch ||
           (uint64_t)a[5]*a[6]*bpp>CM_R128_BUFFER_BYTES-32 || ((uint64_t)a[5]*a[6]*bpp&3u) || (a[1]&31u)) return -EINVAL;
        span=((uint64_t)(a[4]+a[6]-1)*pitch+a[3]+a[5])*bpp;
        if(!contained(m->config.texture,m->config.texture_bytes,a[1],span)) return -EINVAL;
        break;
    }
    default:return -EOPNOTSUPP;
    }
    if(w->vertex_bytes!=expected) return -EINVAL;
    for(unsigned i=used;i<8;i++) if(a[i]) return -EINVAL;
    return 0;
}
struct r128_mesa *r128_mesa_create(const struct r128_mesa_host *h,const struct r128_mesa_config *c) {
    if(!h || !h->alloc || !h->free || !h->submit || !config_valid(c)) return NULL;
    struct r128_mesa *m=h->alloc(h->ctx,sizeof(*m));if(!m) return NULL;
    memset(m,0,sizeof(*m));m->host=*h;m->config=*c;
    m->ring=h->alloc(h->ctx,(RING_WORDS+32)*4);m->vertices=h->alloc(h->ctx,CM_R128_BUFFER_BYTES);m->temp=h->alloc(h->ctx,CM_R128_BUFFER_BYTES);
    if(!m->ring || !m->vertices || !m->temp) { r128_mesa_destroy(m);return NULL; }
    drm_r128_private_t *p=&m->upstream;p->port=m;p->sarea_priv=&m->state;p->usec_timeout=1;
    p->front_offset=c->front;p->back_offset=c->back;p->depth_offset=c->depth;
    p->front_pitch=p->back_pitch=c->color_pitch/(c->color_bits/8);p->depth_pitch=c->depth_pitch/(c->depth_bits==16?2:4);
    p->front_pitch_offset_c=pitch_offset(c->front,c->color_pitch,c->color_bits);
    p->back_pitch_offset_c=pitch_offset(c->back,c->color_pitch,c->color_bits);
    p->depth_pitch_offset_c=pitch_offset(c->depth,c->depth_pitch,c->depth_bits==16?16:32)|R128_DST_TILE;
    p->span_offset=c->dma_first;p->span_pitch_offset_c=pitch_offset(c->dma_first,c->depth_pitch,c->depth_bits==16?16:32);
    p->color_fmt=c->color_bits==16?4:6;p->depth_fmt=c->depth_bits==16?4:6;
    p->ring=(drm_r128_ring_buffer_t){.start=m->ring,.end=m->ring+RING_WORDS,.size=RING_WORDS*4,
        .tail_mask=RING_WORDS-1,.space=RING_WORDS*4,.high_mark=128};
    m->buffer=(struct drm_buf){.idx=0,.total=CM_R128_BUFFER_BYTES,.bus_address=h->dma_address?h->dma_address:c->dma_first,
        .dev_private=&m->buffer_private,.file_priv=&m->file};
    m->buffer_list[0]=&m->buffer;m->dma=(struct drm_device_dma){m->buffer_list,1};
    m->map=(drm_local_map_t){.offset=h->dma_address?h->dma_address:c->dma_first,.size=CM_R128_BUFFER_BYTES,.handle=m->vertices};
    m->device=(struct drm_device){.dev_private=p,.dma=&m->dma,.agp_buffer_map=&m->map,.dev=&m->pci};
    /* fx-legacydrm round 4 (L.8.2): Linux r128 ages a discarded buffer with
     * the SAREA last_dispatch before incrementing it (v6.1.100 r128_state.c
     * 618, 676, 757), so the first buffer's age 0 equals the LAST_DISPATCH_REG
     * value r128_do_init_cce writes (r128_cce.c 559) and r128_freelist_get
     * (`age <= done_age`) could hand it out before the CCE ran it; radeon
     * pre-increments (radeon_state.c 1585). On the asynchronous transport the
     * count starts at 1: every age is then above the initial register value. */
    if(h->buffer && h->queue && h->ages) m->last_dispatch=1;
    return m;
}
void r128_mesa_set_irq(struct r128_mesa *m,uint32_t irq) { if(m) m->pci.irq=irq<=15u?(int)irq:0; }
void r128_mesa_destroy(struct r128_mesa *m) {
    if(!m) return;struct r128_mesa_host h=m->host;
    if(m->temp) h.free(h.ctx,m->temp);
    if(m->ring) h.free(h.ctx,m->ring);if(m->vertices) h.free(h.ctx,m->vertices);h.free(h.ctx,m);
}
/* fx-legacydrm round 4 (L.8.2): the asynchronous transport, when the host
 * provides it (mesa_drm.h buffer/queue/ages). */
static bool async(const struct r128_mesa *m) { return m->host.buffer && m->host.queue && m->host.ages; }
/* The staged words of a request without a DMA buffer (CLEAR, SWAP,
 * STIPPLE, PRESENT, depth spans): queued on the asynchronous transport,
 * submitted and completed on a synchronous one. */
static int submit_words(struct r128_mesa *m,const void *vertices,unsigned bytes) {
    if(!m->upstream.ring.tail) return 0;
    if(async(m)) return m->host.queue(m->host.ctx,m->ring,m->upstream.ring.tail,NULL,0,0);
    return m->host.submit(m->host.ctx,m->ring,m->upstream.ring.tail,vertices,bytes);
}
static int control_run(struct r128_mesa *m,unsigned cmd,const struct cm_r128_wire *w,const void *payload,
                       uint32_t stipple_user,uint32_t *frame,uint32_t *dispatch) {
    int e=preflight(m,cmd,w,payload,w->vertex_bytes);if(e) { m->stats.rejected++;return e; }
    /* fx-legacydrm round 4 (L.7.4 A3/A4): a request that dispatches a DMA
     * buffer emits into the transport's next free one, reserved before
     * emission; a request refused from here on keeps it reserved for the
     * next. */
    bool buffered=async(m) && (cmd==DRM_R128_VERTEX || cmd==DRM_R128_INDICES || cmd==DRM_R128_BLIT);
    if(buffered) {
        uint32_t bus=0;
        e=m->host.buffer(m->host.ctx,&bus);
        if(e) { m->stats.rejected++;return e; }
        m->buffer.bus_address=bus;m->map.offset=bus;
    }
    m->error=0;m->temp_used=0;m->state=w->state;m->state.last_frame=m->last_frame;m->state.last_dispatch=m->last_dispatch;
    m->state.pfCurrentPage=m->upstream.current_page;   /* the module's, never the client's */
    /* Each copied submission is self-contained, including first-client clips. */
    m->state.dirty=R128_UPLOAD_ALL;
    m->upstream.ring.tail=0;m->upstream.ring.space=RING_WORDS*4;
    m->buffer.used=m->buffer.pending=0;memset(&m->buffer_private,0,sizeof(m->buffer_private));
    if(w->vertex_bytes && payload && payload!=m->vertices) memcpy(m->vertices,payload,w->vertex_bytes);
    const uint32_t *a=w->argument;
    if(cmd==DRM_R128_GETPARAM) {
        /* fx-legacydrm round 3: the original r128_getparam (R128_PARAM_IRQ_NR
         * = pdev->irq, the owner's installed line; 0 = none, Mesa's no-IRQ
         * path). Pointer-free reply: the value travels back in the frame
         * word (render3d sequence_lo), the copy_to_user of param->value. */
        int value=0;drm_r128_getparam_t g={.param=(int)a[0],.value=&value};
        e=r128_getparam(&m->device,&g,&m->file);
        if(e) { m->stats.rejected++;return e; }
        *frame=(uint32_t)value;*dispatch=m->last_dispatch;return 0;
    }
    /* fx-legacydrm round 4: on the asynchronous transport every buffer is
     * discarded (discard 1: upstream ages it and writes LAST_DISPATCH_REG).
     * Each copied request lands in its own transport buffer, so no client
     * keeps one across requests (Mesa's discard 0 of a multi-cliprect flush
     * names the buffer it re-sends in the next request: here that next
     * request carries its own copy). */
    switch(cmd) {
    case DRM_R128_VERTEX: {
        drm_r128_vertex_t v={(int)a[0],0,(int)a[1],buffered?1:(int)a[2]};e=r128_cce_vertex(&m->device,&v,&m->file);break;
    }
    case DRM_R128_INDICES: {
        drm_r128_indices_t i={(int)a[0],0,(int)a[1],(int)a[2],buffered?1:(int)a[3]};e=r128_cce_indices(&m->device,&i,&m->file);break;
    }
    case DRM_R128_BLIT: {
        drm_r128_blit_t b={0,(int)a[0],(int)a[1],(int)a[2],(uint16_t)a[3],(uint16_t)a[4],(uint16_t)a[5],(uint16_t)a[6]};
        e=r128_cce_blit(&m->device,&b,&m->file);break;
    }
    case DRM_R128_CLEAR: {
        drm_r128_clear_t c;memcpy(&c,a,sizeof(c));e=r128_cce_clear(&m->device,&c,&m->file);break;
    }
    case DRM_R128_SWAP:e=r128_cce_swap(&m->device,NULL,&m->file);break;
    /* fx-legacydrm round 5 (L.10): the original r128_cce_flip; its first
     * call runs r128_do_init_pageflip (CRTC_OFFSET/CNTL saved, the client's
     * front shown, the flip latch on) through the host's CRTC access. */
    case DRM_R128_FLIP:m->scanout_owed=true;e=r128_cce_flip(&m->device,NULL,&m->file);break;
    case DRM_R128_STIPPLE: {
        drm_r128_stipple_t s={m->user ? (void *)(uintptr_t)stipple_user : (void *)m->vertices};
        e=r128_cce_stipple(&m->device,&s,&m->file);break;
    }
    case DRM_R128_CCE_IDLE:e=m->host.idle?m->host.idle(m->host.ctx):0;break;
    default:e=-EOPNOTSUPP;break;
    }
    if(!e) e=m->error;
    uint32_t done=m->state.last_frame;
    if(!e && buffered && !m->buffer.pending) e=-EINVAL;   /* upstream aged every buffered request (discard 1) */
    if(!e && buffered) e=m->host.queue(m->host.ctx,m->ring,m->upstream.ring.tail,m->vertices,CM_R128_BUFFER_BYTES,
                                       m->buffer_private.age);
    else if(!e) e=submit_words(m,m->vertices,CM_R128_BUFFER_BYTES);
    /* fx-legacydrm round 4 (A5): what Mesa reads as LAST_FRAME_REG is the
     * hardware's; after a SWAP the reply waits (bounded) until at most
     * R128_MAX_OUTSTANDING swaps are pending, the test Mesa's
     * r128WaitForFrameCompletion spins on before its next swap, so the
     * client's spin on the copied register page always ends. */
    if(!e && async(m)) {
        uint32_t hw_dispatch=0;
        e=m->host.ages(m->host.ctx,m->state.last_frame,
                       cmd==DRM_R128_SWAP || cmd==DRM_R128_FLIP?R128_MAX_OUTSTANDING:UINT32_MAX,&done,&hw_dispatch);
    }
    if(e) { m->stats.rejected++;return e; }
    m->last_frame=m->state.last_frame;m->last_dispatch=m->state.last_dispatch;
    *frame=m->last_frame;*dispatch=done;
    m->stats.submissions++;m->stats.words+=m->upstream.ring.tail;
    if(cmd==DRM_R128_VERTEX || cmd==DRM_R128_INDICES) m->stats.draws++;
    return 0;
}
int r128_mesa_control(struct r128_mesa *m,unsigned cmd,void *data,uint32_t bytes,uint32_t *frame,uint32_t *dispatch) {
    if(!m || !data || ((uintptr_t)data&3u) || !frame || !dispatch) return -EINVAL;
    const struct cm_r128_wire *w=data;
    if(bytes<sizeof(*w) || bytes-sizeof(*w)!=w->vertex_bytes) { m->stats.rejected++;return -EINVAL; }
    return control_run(m,cmd,w,w+1,0,frame,dispatch);
}
/* fx-q3cpu round 5 (lead decision 2026-11-21 23:40 item 1): CONTROL_REF.
 * Linux r128 clients write vertices into a mapped DMA buffer and the ioctl
 * names it (r128_cce_vertex/indices: buf->idx), so the kernel copies no
 * vertex at all; CiukiOS maps no client buffer, so the one copy is from the
 * caller straight into that DMA buffer (m->vertices), replacing the copy
 * into a kernel record and the memcpy from it. STIPPLE's mask is copied by
 * upstream's copy_from_user (r128_state.c 1504) from the caller. */
int r128_mesa_control_ref(struct r128_mesa *m,unsigned cmd,const void *argument,uint32_t argument_bytes,
                          uint32_t data_address,uint32_t data_bytes,const struct r128_mesa_user *user,
                          uint32_t *frame,uint32_t *dispatch) {
    if(!m || !argument || ((uintptr_t)argument&3u) || argument_bytes!=sizeof(struct cm_r128_wire) ||
       !user || !user->read || !frame || !dispatch) return -EINVAL;
    const struct cm_r128_wire *w=argument;
    if(w->vertex_bytes!=data_bytes || data_bytes>CM_R128_BUFFER_BYTES || (data_bytes && !data_address)) {
        m->stats.rejected++;return -EINVAL;
    }
    const void *payload=NULL;
    if(data_bytes && cmd!=DRM_R128_STIPPLE) {
        if(user->read(user->ctx,m->vertices,data_address,data_bytes)) { m->stats.rejected++;return -EFAULT; }
        payload=m->vertices;
    }
    m->user=user;
    int e=control_run(m,cmd,w,payload,data_address,frame,dispatch);
    m->user=NULL;
    return e;
}
void r128_mesa_get_stats(const struct r128_mesa *m,struct r128_mesa_stats *s) { *s=m->stats; }
/* fx-legacydrm round 3: PRESENT is the original r128_cce_dispatch_swap, as
 * radeon_mesa_present runs radeon_cp_dispatch_swap: its "back" is the
 * client's private front buffer, its "front" the leased scanout (card offset
 * and pitch from the owner after the dispatcher's lease check), one box of
 * the drawable size, current_page 0 (no page flipping on this path). The
 * swap's own LAST_FRAME_REG write is emitted; the client's frame counter is
 * left as its last SWAP set it (a presentation is not a client frame). */
int r128_mesa_present(struct r128_mesa *m,uint32_t scanout,uint32_t pitch) {
    if(!m || m->scanout_owed) return -EINVAL;   /* fx-legacydrm round 5: a flipping client presents by flipping */
    const struct r128_mesa_config *c=&m->config;
    unsigned bpp=c->color_bits/8;
    if(!pitch || pitch%(8u*bpp) || pitch/bpp/8u>0x3ffu || pitch/bpp<c->width ||
       (scanout&31u) || scanout>=(1u<<26)) return -EINVAL;
    drm_r128_private_t *dev_priv=&m->upstream;
    uint32_t front=dev_priv->front_pitch_offset_c,back=dev_priv->back_pitch_offset_c;
    m->error=0;m->temp_used=0;
    dev_priv->ring.tail=0;dev_priv->ring.space=RING_WORDS*4;
    m->state.nbox=1;
    m->state.boxes[0]=(struct drm_clip_rect){0,0,(uint16_t)c->width,(uint16_t)c->height};
    m->state.last_frame=m->last_frame;
    dev_priv->current_page=0;
    dev_priv->back_pitch_offset_c=front;
    dev_priv->front_pitch_offset_c=pitch_offset(scanout,pitch,c->color_bits);
    r128_cce_dispatch_swap(&m->device);
    COMMIT_RING();
    dev_priv->front_pitch_offset_c=front;dev_priv->back_pitch_offset_c=back;
    m->state.last_frame=m->last_frame;
    int e=m->error;
    if(!e) e=submit_words(m,NULL,0);
    if(e) { m->stats.rejected++;return e; }
    m->stats.submissions++;m->stats.words+=dev_priv->ring.tail;
    return 0;
}
/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW, the windowed swap.
 * Linux v6.1 drivers/gpu/drm/r128/r128_state.c r128_cce_dispatch_swap
 * (third_party/linux-dri1-drm/r128/r128_state.c 467-531) copies every SAREA
 * cliprect from back to front with one CCE_PACKET3(R128_CNTL_BITBLT_MULTI, 5):
 * the GMC word below, the source and destination pitch/offset, source x<<16|y,
 * destination x<<16|y, w<<16|h. Upstream's back and front share coordinates;
 * here the source is the client's private plane at `plane` (its front or
 * back) and the destination the leased scanout (card offset, pitch in bytes,
 * from the owner after the lease check), so each rectangle rect[i] = {sx, sy,
 * dx, dy, w, h} gives the packet its own source and destination corner. The
 * same packet, flags and pitch/offset encoding as the original swap that
 * r128_mesa_present runs; no LAST_FRAME_REG write (a presentation is not a
 * client frame; the client's own SWAP counted it). count 0 submits nothing.
 * -EINVAL before any emission for a plane, scanout or rectangle the packet
 * cannot address or that leaves the plane. */
/* The upstream ring macros compare the int ring space with sizeof (as in the included r128_state.c above). */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
int r128_mesa_present_rects(struct r128_mesa *m,uint32_t scanout,uint32_t pitch,uint32_t plane,const uint32_t (*rect)[6],unsigned count) {
    if(!m || m->scanout_owed || (!rect && count) || count>R128_MESA_WINDOW_RECTS) return -EINVAL;
    const struct r128_mesa_config *c=&m->config;
    unsigned bpp=c->color_bits/8;
    if(!pitch || pitch%(8u*bpp) || pitch/bpp/8u>0x3ffu || (scanout&31u) || scanout>=(1u<<26) ||
       (plane!=c->front && plane!=c->back)) return -EINVAL;
    for(unsigned i=0;i<count;i++) {
        const uint32_t *r=rect[i];
        if(!r[4] || !r[5] || r[0]>c->width || r[4]>c->width-r[0] || r[1]>c->height || r[5]>c->height-r[1] ||
           r[2]>pitch/bpp || r[4]>pitch/bpp-r[2] || r[3]>0x1fffu || r[5]>0x1fffu-r[3] ||
           (uint64_t)scanout+(uint64_t)(r[3]+r[5])*pitch>(1u<<26)) return -EINVAL;
    }
    if(!count) return 0;
    drm_r128_private_t *dev_priv=&m->upstream;
    uint32_t source=pitch_offset(plane,c->color_pitch,c->color_bits),dest=pitch_offset(scanout,pitch,c->color_bits);
    RING_LOCALS;
    m->error=0;m->temp_used=0;
    dev_priv->ring.tail=0;dev_priv->ring.space=RING_WORDS*4;
    for(unsigned i=0;i<count;i++) {
        const uint32_t *r=rect[i];
        BEGIN_RING(7);
        OUT_RING(CCE_PACKET3(R128_CNTL_BITBLT_MULTI, 5));
        OUT_RING(R128_GMC_SRC_PITCH_OFFSET_CNTL |
                 R128_GMC_DST_PITCH_OFFSET_CNTL |
                 R128_GMC_BRUSH_NONE |
                 (dev_priv->color_fmt << 8) |
                 R128_GMC_SRC_DATATYPE_COLOR |
                 R128_ROP3_S |
                 R128_DP_SRC_SOURCE_MEMORY |
                 R128_GMC_CLR_CMP_CNTL_DIS |
                 R128_GMC_AUX_CLIP_DIS | R128_GMC_WR_MSK_DIS);
        OUT_RING(source);
        OUT_RING(dest);
        OUT_RING((r[0] << 16) | r[1]);
        OUT_RING((r[2] << 16) | r[3]);
        OUT_RING((r[4] << 16) | r[5]);
        ADVANCE_RING();
    }
    COMMIT_RING();
    int e=m->error;
    if(!e) e=submit_words(m,NULL,0);
    if(e) { m->stats.rejected++;return e; }
    m->stats.submissions++;m->stats.words+=dev_priv->ring.tail;
    return 0;
}
/* fx-gpuhist round 27 (lead decision 3): the tail of the original swap for the converting PRESENT, whose copy the CPU makes
 * (round 26). Linux v6.1 r128_state.c r128_cce_dispatch_swap ends every swap (third_party/linux-dri1-drm/r128/r128_state.c
 * 519-530): "Increment the frame counter. The client-side 3D driver must throttle the framerate by waiting for this value
 * before performing the swapbuffer ioctl", one CCE_PACKET0(R128_LAST_FRAME_REG, 0) with the incremented SAREA last_frame.
 * The same two ring words and the same value r128_mesa_present's swap writes (the SAREA counter set from the client's last
 * frame, incremented by the swap, then the client's counter left as its last SWAP set it: a presentation is not a client
 * frame), submitted after the copy, so a client that waits on LAST_FRAME_REG sees the presentation as on the BLIT path. */
int r128_mesa_present_frame(struct r128_mesa *m) {
    if(!m || m->scanout_owed) return -EINVAL;
    drm_r128_private_t *dev_priv=&m->upstream;
    RING_LOCALS;
    m->error=0;m->temp_used=0;
    dev_priv->ring.tail=0;dev_priv->ring.space=RING_WORDS*4;
    m->state.last_frame=m->last_frame;
    dev_priv->sarea_priv->last_frame++;
    BEGIN_RING(2);
    OUT_RING(CCE_PACKET0(R128_LAST_FRAME_REG, 0));
    OUT_RING(dev_priv->sarea_priv->last_frame);
    ADVANCE_RING();
    COMMIT_RING();
    m->state.last_frame=m->last_frame;
    int e=m->error;
    if(!e) e=submit_words(m,NULL,0);
    if(e) { m->stats.rejected++;return e; }
    m->stats.submissions++;m->stats.words+=dev_priv->ring.tail;
    return 0;
}
#pragma clang diagnostic pop
bool r128_mesa_flipping(const struct r128_mesa *m) { return m && m->scanout_owed; }
bool r128_mesa_shown(const struct r128_mesa *m,uint32_t *offset,uint32_t *frame) {
    if(!m || !offset || !frame || !m->scanout_owed || !m->upstream.page_flipping) return false;
    *offset=m->upstream.current_page?m->upstream.back_offset:m->upstream.front_offset;
    *frame=m->last_frame;return true;
}
/* fx-legacydrm round 5 (L.10, decision 2 of round 3: the revoke restores the
 * console offset before the heap returns). Linux runs r128_do_cleanup_pageflip
 * from r128_driver_preclose; X's front buffer, which its page 0 shows, is the
 * console, so upstream ends there. Here page 0 is the client's private front
 * plane: after the module's own cleanup is idle, the CRTC_OFFSET and
 * CRTC_OFFSET_CNTL it saved at r128_do_init_pageflip (the console's scanout)
 * are written again. On a failure (ring refused, engine not idle) they are
 * still written, so the console shows if the engine stopped, and the error
 * stands: the caller keeps the heap. A later call retries the remainder. */
int r128_mesa_flip_cleanup(struct r128_mesa *m) {
    if(!m) return -EINVAL;
    if(!m->scanout_owed) return 0;
    drm_r128_private_t *dev_priv=&m->upstream;
    int e=0;
    if(dev_priv->page_flipping) {
        m->error=0;m->temp_used=0;
        dev_priv->ring.tail=0;dev_priv->ring.space=RING_WORDS*4;
        m->state.last_frame=m->last_frame;
        e=r128_do_cleanup_pageflip(&m->device);
        if(!e) e=m->error;
        if(!e) e=submit_words(m,NULL,0);
        if(!e) { m->last_frame=m->state.last_frame;m->stats.submissions++;m->stats.words+=dev_priv->ring.tail; }
    }
    if(!e) e=m->host.idle?m->host.idle(m->host.ctx):-EOPNOTSUPP;
    m->error=0;
    r128_mesa_write(m,R128_CRTC_OFFSET,dev_priv->crtc_offset);
    r128_mesa_write(m,R128_CRTC_OFFSET_CNTL,dev_priv->crtc_offset_cntl);
    if(!e) e=m->error;
    if(e) { m->stats.rejected++;return e; }
    m->scanout_owed=false;return 0;
}
int r128_mesa_load_microcode(const struct r128_mesa_host *h,const void *data,size_t bytes) {
    if(!h || !h->idle || !h->read || !h->write || !data || bytes!=2048) return -EINVAL;
    struct r128_mesa m={.host=*h,.firmware={data,bytes}};m.upstream.port=&m;
    int e=r128_cce_load_microcode(&m.upstream);return e?e:m.error;
}
/* The shared attachment wire is packed rows. ATI depth is tiled; the original
 * DRM commands copy one checked row into the reserved linear scratch extent. */
int r128_mesa_transfer(struct r128_mesa *m,uint32_t plane,uint32_t at,void *data,uint32_t bytes,int write) {
    if(!m || !m->host.memory || !m->host.idle || (bytes && !data))return -EINVAL;
    const struct r128_mesa_config *c=&m->config;
    unsigned bpp=plane==4?(c->depth_bits==16?2:4):c->color_bits/8;
    uint32_t limit=plane==1?c->texture_bytes:plane>=2 && plane<=4?c->width*c->height*bpp:0;
    if(!limit || bytes>limit || at>limit-bytes || (plane==4 && ((at|bytes)&(bpp-1))))return -EINVAL;
    int e=m->host.idle(m->host.ctx);if(e)return e;
    if(plane==1)return m->host.memory(m->host.ctx,c->texture+at,data,bytes,write);
    uint8_t *p=data;unsigned row=c->width*bpp;
    while(bytes) {
        unsigned y=at/row,x=at%row,n=row-x;if(n>bytes)n=bytes;
        if(plane!=4) {
            uint32_t offset=(plane==2?c->front:c->back)+y*c->color_pitch+x;
            e=m->host.memory(m->host.ctx,offset,p,n,write);
        } else {
            int sx=(int)(x/bpp),sy=(int)y;
            uint32_t *values=(void *)m->vertices;
            if(write) for(unsigned j=0;j<n/bpp;j++) {
                values[j]=0;memcpy(&values[j],p+j*bpp,bpp);
            }
            drm_r128_depth_t d={.func=write?R128_WRITE_SPAN:R128_READ_SPAN,.n=n/bpp,.x=&sx,.y=&sy,.buffer=values};
            m->temp_used=0;m->error=0;m->upstream.ring.tail=0;m->upstream.ring.space=RING_WORDS*4;
            e=write?r128_cce_dispatch_write_span(&m->device,&d):r128_cce_dispatch_read_span(&m->device,&d);
            if(!e)e=m->error;
            if(!e)e=submit_words(m,NULL,0);
            if(!e)e=m->host.idle(m->host.ctx);
            if(!e && !write)e=m->host.memory(m->host.ctx,c->dma_first,p,n,0);
        }
        if(e)return e;
        at+=n;p+=n;bytes-=n;
    }
    return 0;
}
