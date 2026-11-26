/* SPDX-License-Identifier: MIT
 * Complete upstream MGA state emitters behind copied private extents.
 * No upstream register reaches the owner before the whole request passes. */
#include "mesa_drm.h"
#define CIUKI_MGA_DRM_PORT 1
#include "mesa_drm_port.h"
#include "../../../../../third_party/linux-dri1-drm/mga/mga_drv.h"
#include "../../../../../sdk/mesa/drivers/mga/mga_wire.h"
#include "warp_firmware.h"
#define PRIMARY_BYTES 16384u
struct mga_mesa_drm {
    struct mga_mesa_host host;
    struct mga_mesa_config config;
    struct mga_mesa_stats stats;
    drm_mga_private_t upstream;
    drm_mga_sarea_t state;
    drm_local_map_t primary,warp;
    drm_mga_buf_priv_t buffer_private;
    drm_mga_freelist_t entry;
    struct drm_buf buffer;
    struct drm_buf *buffers[1];
    struct drm_device_dma dma;
    struct drm_device device;
    uint32_t *packets;
    unsigned char *microcode,*vertex_copy;
    /* fx-legacydrm: Linux keeps one drm_mga_private_t per device, so its
     * fences (next_fence_to_post, last_fence_retired, fence_queue), its
     * vbl_received and its interrupt are device-global. CiukiOS keeps one
     * verifier instance per client and one device instance per owner
     * (mga_mesa_device_create): a client's `shared` is its owner's device
     * instance. pci stands for the struct pci_dev mga_getparam reads. */
    struct mga_mesa_drm *shared;
    struct pci_dev pci;
    bool device_instance;
    void *io_ctx;
    uint32_t (*read)(void *,unsigned);
    void (*write)(void *,unsigned,uint32_t);
};
/* These reads describe the staging engine, whose flush does not touch MMIO.
 * The owner's real completion proof happens only after successful preflight. */
uint32_t mga_port_read(struct mga_mesa_drm *m,unsigned reg) {
    if(m->read) return m->read(m->io_ctx,reg);
    if(reg==MGA_STATUS) return MGA_ENDPRDMASTS;
    if(reg==MGA_WMISC) return MGA_WUCODECACHE_ENABLE|MGA_WMASTER_ENABLE;
    /* The copied staging stream has not run. Reporting its moving tail
     * as a consumed head makes Linux see only the flush padding as free
     * space, wrap on the next plane, and discard the staged clears. */
    if(reg==MGA_PRIMADDRESS) return m->config.primary_bus;
    return 0;
}
void mga_port_write(struct mga_mesa_drm *m,unsigned reg,uint32_t v) { if(m->write) m->write(m->io_ctx,reg,v); }
static struct platform_device firmware_device;
struct platform_device *platform_device_register_simple(const char *s,int id,void *p,int n) {
    (void)s;(void)id;(void)p;(void)n;return &firmware_device;
}
void platform_device_unregister(struct platform_device *p) { (void)p; }
/* Validate the complete binary ihex before exposing a record to Linux. */
int request_ihex_firmware(const struct firmware **out,const char *name,void *dev) {
    (void)dev;
    static const struct firmware fw[2]={{sizeof(mga_g200_firmware),mga_g200_firmware},{sizeof(mga_g400_firmware),mga_g400_firmware}};
    const struct firmware *f;
    if(!strncmp(name,"matrox/g200_warp.fw",sizeof("matrox/g200_warp.fw"))) f=&fw[0];
    else if(!strncmp(name,"matrox/g400_warp.fw",sizeof("matrox/g400_warp.fw"))) f=&fw[1]; else return -EINVAL;
    size_t at=0;
    for(;;) {
        if(at>f->size || f->size-at<6) return -EINVAL;
        unsigned n=mga_be16(f->data+at+4);
        if(!n) { if(at+6!=f->size) return -EINVAL;break; }
        size_t next=ALIGN(at+6+n,4u);if(next<=at || next>f->size) return -EINVAL;at=next;
    }
    *out=f;return 0;
}
void release_firmware(const struct firmware *f) { (void)f; }
const struct ihex_binrec *ihex_next_binrec(const struct ihex_binrec *r) {
    const struct ihex_binrec *n=(const void *)((const unsigned char *)r+ALIGN(6u+mga_be16(r->len),4u));
    return mga_be16(n->len)?n:NULL;
}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#include "../../../../../third_party/linux-dri1-drm/mga/mga_dma.c"
#include "../../../../../third_party/linux-dri1-drm/mga/mga_state.c"
#include "../../../../../third_party/linux-dri1-drm/mga/mga_warp.c"
/* fx-legacydrm: the original mga_irq.c (Linux v6.1.100, unmodified): the
 * VLINE vblank interrupt with its software counter vbl_received, the
 * SOFTRAP fence interrupt (acknowledge, primary DMA restart,
 * last_fence_retired, fence_queue) and mga_driver_fence_wait. */
#include "../../../../../third_party/linux-dri1-drm/mga/mga_irq.c"
#pragma clang diagnostic pop
int mga_freelist_put(struct drm_device *d,struct drm_buf *b) { (void)d;(void)b;return 0; }
/* fx-legacydrm: the wait queue of the original fence code is a queue of the
 * shared DRI1 core of the instance that owns it (init_waitqueue_head in
 * mga_driver_irq_postinstall, wake_up in the handler, wait_event_timeout in
 * mga_driver_fence_wait; mesa_drm_port.h). */
static struct mga_mesa_drm *queue_owner(wait_queue_head_t *q) {
    return ((drm_mga_private_t *)(void *)((char *)q-offsetof(drm_mga_private_t,fence_queue)))->port;
}
void cm_mga_queue_init(wait_queue_head_t *q) {
    struct dri1_device *v=queue_owner(q)->device.vbl;
    int n=v?dri1_queue_init(v):-ENOSPC;
    *q=n<0?(int)DRI1_QUEUES:n;   /* an unknown queue: wakes ignored, waits bounded */
}
void cm_mga_wake_up(wait_queue_head_t *q) {
    struct dri1_device *v=queue_owner(q)->device.vbl;
    if(v) dri1_wake_up(v,(unsigned)*q);
}
struct dri1_device *cm_mga_queue_device(wait_queue_head_t *q) {
    struct dri1_device *v=queue_owner(q)->device.vbl;
    return v && v->irq_enabled?v:NULL;
}
static int extent(uint32_t first,uint32_t bytes,uint32_t at,uint64_t length) {
    return length && at>=first && length<=bytes && (uint64_t)at-first+length<=bytes;
}
static int config_valid(const struct mga_mesa_config *c) {
    if(!c || (c->chipset!=MGA_CARD_TYPE_G200 && c->chipset!=MGA_CARD_TYPE_G400) ||
        !c->width || !c->height || c->width>2048 || c->height>2048 ||
        (c->color_bits!=16 && c->color_bits!=32) || (c->depth_bits!=16 && c->depth_bits!=24) || (c->color_bits==16 && c->depth_bits!=16) ||
        !c->heap_first || ((c->heap_first|c->heap_bytes)&4095u) ||
        (uint64_t)c->heap_first+c->heap_bytes>32u*1024u*1024u ||
        c->depth_pitch!=c->color_pitch/(c->color_bits/8)*(c->depth_bits==16?2u:4u) || c->color_pitch<c->width*(c->color_bits/8) ||
        c->color_pitch>8192 || (c->color_pitch&31u) ||
        !c->primary_bus || (c->primary_bus&63u) || c->primary_bus>UINT32_MAX-PRIMARY_BYTES ||
        !c->warp_bus || (c->warp_bus&255u) || !c->vertex_bus || (c->vertex_bus&63u) ||
        c->warp_bus>UINT32_MAX-MGA_WARP_UCODE_SIZE || c->vertex_bus>UINT32_MAX-CM_MGA_BUFFER_BYTES) return 0;
    uint32_t at[4]={c->front,c->back,c->depth,c->texture};
    uint64_t n[4]={(uint64_t)c->color_pitch*c->height,(uint64_t)c->color_pitch*c->height,
        (uint64_t)c->depth_pitch*c->height,c->texture_bytes};
    for(unsigned i=0;i<4;i++) {
        if((at[i]&4095u) || !extent(c->heap_first,c->heap_bytes,at[i]-4096u,ALIGN(n[i],4096u)+8192u)) return 0;
        for(unsigned j=0;j<i;j++) if((uint64_t)at[i]+ALIGN(n[i],4096u)+4096u>at[j]-4096u &&
            (uint64_t)at[j]+ALIGN(n[j],4096u)+4096u>at[i]-4096u) return 0;
    }
    return 1;
}
struct mga_mesa_drm *mga_mesa_create(const struct mga_mesa_host *h,const struct mga_mesa_config *c) {
    if(!h || !h->alloc || !h->free || !h->submit || !config_valid(c) || !h->buffer!=!h->queue) return NULL;
    struct mga_mesa_drm *m=h->alloc(h->ctx,sizeof(*m));if(!m) return NULL;
    memset(m,0,sizeof(*m));m->host=*h;m->config=*c;
    m->packets=h->alloc(h->ctx,PRIMARY_BYTES);m->microcode=h->alloc(h->ctx,MGA_WARP_UCODE_SIZE);
    m->vertex_copy=h->alloc(h->ctx,CM_MGA_BUFFER_BYTES);
    if(!m->packets || !m->microcode || !m->vertex_copy) { mga_mesa_destroy(m);return NULL; }
    memset(m->microcode,0,MGA_WARP_UCODE_SIZE);
    m->warp=(drm_local_map_t){.offset=c->warp_bus,.size=MGA_WARP_UCODE_SIZE,.handle=m->microcode};
    m->primary=(drm_local_map_t){.offset=c->primary_bus,.size=PRIMARY_BYTES,.handle=m->packets};
    drm_mga_private_t *p=&m->upstream;
    p->port=m;p->chipset=c->chipset;p->sarea_priv=&m->state;p->warp=&m->warp;p->primary=&m->primary;
    p->warp_pipe=MGA_MAX_WARP_PIPES;p->usec_timeout=1;
    p->front_offset=c->front;p->back_offset=c->back;p->depth_offset=c->depth;
    p->fb_cpp=c->color_bits/8;p->depth_cpp=c->depth_bits==16?2:4;
    p->front_pitch=p->back_pitch=p->depth_pitch=c->color_pitch/p->fb_cpp;
    p->texture_offset=c->texture;p->texture_size=c->texture_bytes;
    p->maccess=(c->color_bits==16?1u:2u)|(c->depth_bits==16?0u:3u<<3);p->clear_cmd=MGA_DWGCTL_CLEAR|MGA_ATYPE_RSTR;
    m->buffer_private.list_entry=&m->entry;
    m->buffer=(struct drm_buf){.idx=0,.bus_address=c->vertex_bus,.dev_private=&m->buffer_private};
    m->buffers[0]=&m->buffer;m->dma=(struct drm_device_dma){m->buffers,1};
    m->device=(struct drm_device){.dev_private=p,.dma=&m->dma,.dev=&m->pci};
    int e=mga_warp_install_microcode(p);
    if(e) { mga_mesa_destroy(m);return NULL; }
    return m;
}
void mga_mesa_destroy(struct mga_mesa_drm *m) {
    if(!m) return;
    struct mga_mesa_host h=m->host;
    if(m->vertex_copy) h.free(h.ctx,m->vertex_copy);
    if(m->microcode) h.free(h.ctx,m->microcode);
    if(m->packets) h.free(h.ctx,m->packets);
    h.free(h.ctx,m);
}
static int texture_valid(struct mga_mesa_drm *m,unsigned unit) {
    const drm_mga_texture_regs_t *t=&m->state.tex_state[unit];
    unsigned w=((t->texwidth>>18)&2047u)+1,h=((t->texheight>>18)&2047u)+1;
    bool power_of_two=!(w&(w-1)) && !(h&(h-1));
    unsigned wl=0,hl=0;for(unsigned i=w;i>1;i>>=1) wl++;for(unsigned i=h;i>1;i>>=1) hl++;
    unsigned bias=m->config.chipset==MGA_CARD_TYPE_G200?28u:11u;
    uint32_t expected_w=((w-1u)<<18)|(((2u-wl)&63u)<<9)|((wl+bias)&63u);
    uint32_t expected_h=((h-1u)<<18)|(((2u-hl)&63u)<<9)|((hl+bias)&63u);
    bool normal=power_of_two && t->texwidth==expected_w && t->texheight==expected_h;
    bool rectangle=t->texwidth==(((w-1u)<<18)|(2u<<9)|bias) &&
        t->texheight==(((h-1u)<<18)|(2u<<9)|bias);
    if(!normal && !rectangle) return 0;
    unsigned fmt=t->texctl&15u,bpp;
    switch(fmt) {
    case 1: case 7: bpp=1;break;
    case 2: case 3: case 4: case 8: case 10: case 11: bpp=2;break;
    case 6: bpp=4;break;
    default:return 0;
    }
    if((fmt==10 || fmt==11) && (w&1u)) return 0;
    if(!(t->texctl&256u) || ((t->texctl>>9)&2047u)!=(w&2047u)) return 0;
    unsigned levels=((t->texfilter>>29)&7u)|(((t->texfilter>>18)&1u)<<3);
    if((!normal && levels) || levels>(wl>hl?wl:hl) || levels>10 || (m->config.chipset==MGA_CARD_TYPE_G200 && levels>4)) return 0;
    uint64_t bytes=0;unsigned first=w*h*bpp;
    for(unsigned l=0;l<=levels;l++) {
        uint32_t address=t->texorg;
        unsigned n=w*h*bpp;if(n<32) n=32;
        if(m->config.chipset==MGA_CARD_TYPE_G200) {
            const unsigned origins[5]={t->texorg,t->texorg1,t->texorg2,t->texorg3,t->texorg4};
            address=origins[l];
        } else {
            if((t->texorg&31u)!=4u) return 0;
            address&=~31u;
            if(l && t->texorg1!=first) return 0;
            if(t->texorg2 || t->texorg3 || t->texorg4) return 0;
            if((uint64_t)address+bytes>UINT32_MAX) return 0;address+=(uint32_t)bytes;
        }
        if((address&31u) || !extent(m->config.texture,m->config.texture_bytes,address,n)) return 0;
        bytes+=n;w=w>1?w/2:1;h=h>1?h/2:1;
    }
    return 1;
}
static int state_valid(struct mga_mesa_drm *m,bool draw) {
    const struct mga_mesa_config *c=&m->config;const drm_mga_sarea_t *s=&m->state;
    if(s->nbox>MGA_NR_SAREA_CLIPRECTS || s->warp_pipe>=(c->chipset==MGA_CARD_TYPE_G200?8u:16u) ||
        (s->context_state.dstorg!=c->front && s->context_state.dstorg!=c->back) ||
        (s->context_state.maccess&~((1u<<26)|(1u<<30)))!=m->upstream.maccess) return 0;
    for(unsigned i=0;i<s->nbox;i++) if(s->boxes[i].x1>=s->boxes[i].x2 || s->boxes[i].y1>=s->boxes[i].y2 ||
        s->boxes[i].x2>c->width || s->boxes[i].y2>c->height) return 0;
    if(draw) {
        if(!s->nbox) return 0;
        unsigned opcode=s->context_state.dwgctl&15u;
        if((opcode!=4 && opcode!=6) || (s->context_state.dwgctl&0x80000000u)) return 0;
        unsigned stride=(s->warp_pipe&MGA_T2)?10u:8u;
        if(s->vertsize!=stride || (opcode==6 && (!texture_valid(m,0) || ((s->warp_pipe&MGA_T2) && !texture_valid(m,1))))) return 0;
    }
    return 1;
}
/* WGL can pair 32-bit color with D16, unlike the old X server's
 * equal-cpp layout. Reuse the original clear dispatcher for each plane
 * with the plane's pixel format, then restore the color format. */
static int clear_attachments(struct mga_mesa_drm *m,drm_mga_clear_t clear) {
    drm_mga_private_t *dev_priv=&m->upstream;
    DMA_LOCALS;
    BEGIN_DMA(1);
    DMA_BLOCK(MGA_MACCESS,dev_priv->maccess,MGA_DMAPAD,0,MGA_DMAPAD,0,MGA_DMAPAD,0);
    ADVANCE_DMA();
    if(dev_priv->depth_cpp==dev_priv->fb_cpp) return mga_dma_clear(&m->device,&clear,NULL);
    drm_mga_clear_t color=clear;color.flags&=MGA_FRONT|MGA_BACK;
    int e=color.flags?mga_dma_clear(&m->device,&color,NULL):0;
    if(!e && (clear.flags&MGA_DEPTH)) {
        BEGIN_DMA(1);
        DMA_BLOCK(MGA_MACCESS,(dev_priv->maccess&~3u)|(dev_priv->depth_cpp==2?1u:2u),MGA_DMAPAD,0,MGA_DMAPAD,0,MGA_DMAPAD,0);
        ADVANCE_DMA();
        clear.flags=MGA_DEPTH;e=mga_dma_clear(&m->device,&clear,NULL);
    }
    BEGIN_DMA(1);
    DMA_BLOCK(MGA_MACCESS,dev_priv->maccess,MGA_DMAPAD,0,MGA_DMAPAD,0,MGA_DMAPAD,0);
    ADVANCE_DMA();mga_do_dma_flush(dev_priv);return e;
}
static int blit_valid(struct mga_mesa_drm *m,const drm_mga_blit_t *b) {
    const struct mga_mesa_config *c=&m->config;
    unsigned pitch=c->color_pitch/(c->color_bits/8);
    if((b->srcorg!=c->front && b->srcorg!=c->back) || (b->dstorg!=c->front && b->dstorg!=c->back) ||
        b->src_pitch!=(int)pitch || b->dst_pitch!=(int)pitch || (b->ydir!=1 && b->ydir!=-1) ||
        (b->ydir==-1 && b->height!=(int)c->height)) return 0;
    for(unsigned i=0;i<m->state.nbox;i++) {
        const struct drm_clip_rect *r=&m->state.boxes[i];
        int64_t sx=(int64_t)r->x1+b->delta_sx,sy=(int64_t)r->y1+b->delta_sy;
        int64_t dx=(int64_t)r->x1+b->delta_dx,dy=(int64_t)r->y1+b->delta_dy;
        unsigned width=r->x2-r->x1,height=r->y2-r->y1;
        if(sx<0 || sy<0 || dx<0 || dy<0 || sx+width>c->width || sy+height>c->height ||
            dx+width>c->width || dy+height>c->height) return 0;
    }
    return 1;
}
static int finite_vertex(const unsigned char *v,unsigned stride) {
    uint32_t words[10];memcpy(words,v,stride*4u);
    for(unsigned j=0;j<stride;j++) if(j!=4 && j!=5 && (words[j]&0x7f800000u)==0x7f800000u) return 0;
    return (words[0]&0x7fffffffu)<=0x45800000u && (words[1]&0x7fffffffu)<=0x45800000u;
}
int mga_mesa_control(struct mga_mesa_drm *m,unsigned cmd,void *data,uint32_t bytes) {
    if(!m || !data || bytes<sizeof(struct cm_mga_wire)) return -EINVAL;
    struct cm_mga_wire h;memcpy(&h,data,sizeof(h));
    if(h.reserved || h.state_bytes!=sizeof(m->state) || h.argument_bytes>sizeof(drm_mga_blit_t) ||
        h.vertex_bytes>CM_MGA_BUFFER_BYTES || sizeof(h)+(uint64_t)h.argument_bytes+h.state_bytes+h.vertex_bytes!=bytes) return -EINVAL;
    unsigned char *args=(unsigned char *)data+sizeof(h);
    unsigned char *vertices=args+h.argument_bytes+h.state_bytes;
    drm_mga_private_t saved=m->upstream;
    drm_mga_sarea_t old=m->state;
    memcpy(&m->state,args+h.argument_bytes,sizeof(m->state));
    int e=-EINVAL;unsigned draws=0;bool fence_posted=false;
    /* fx-legacydrm round 6 (L.12.2): on the retained ring a request whose
     * data the engine reads by bus address (vertices, an index table and the
     * vertices it names, ILOAD texels) gets its own DMA buffer from the
     * original freelist before anything is emitted; a refusal emits nothing
     * and keeps the reservation for the retry (A4). */
    bool async=m->host.buffer && m->host.queue;
    bool buffered=h.vertex_bytes && (cmd==DRM_MGA_VERTEX || cmd==DRM_MGA_INDICES || cmd==DRM_MGA_ILOAD);
    m->buffer.bus_address=m->config.vertex_bus;
    if(async && buffered) {
        uint32_t bus=0;
        e=m->host.buffer(m->host.ctx,&bus);
        if(e) { m->stats.rejected++;memcpy(&m->state,&old,sizeof(old));return e; }
        if(!bus || (bus&63u) || bus>UINT32_MAX-CM_MGA_BUFFER_BYTES) { m->stats.rejected++;memcpy(&m->state,&old,sizeof(old));return -EIO; }
        m->buffer.bus_address=bus;e=-EINVAL;
    }
    m->upstream.prim=(drm_mga_primary_buffer_t){.start=(u8 *)m->packets,.size=PRIMARY_BYTES,.space=PRIMARY_BYTES,.high_mark=1024};
    /* Registers are restored by the owner after every transaction. Their
     * software cache must never suppress the next complete state emission. */
    m->upstream.warp_pipe=MGA_MAX_WARP_PIPES;m->state.dirty|=MGA_UPLOAD_CONTEXT|MGA_UPLOAD_TEX0|MGA_UPLOAD_TEX1|MGA_UPLOAD_PIPE;
    if(cmd==DRM_MGA_VERTEX && h.argument_bytes==sizeof(drm_mga_vertex_t) && !h.vertex_bytes) {
        drm_mga_vertex_t v;memcpy(&v,args,sizeof(v));
        if(v.idx==0 && !v.used && (v.discard==0 || v.discard==1)) e=0;
    } else if(cmd==DRM_MGA_VERTEX && h.argument_bytes==sizeof(drm_mga_vertex_t) && state_valid(m,true)) {
        drm_mga_vertex_t v;memcpy(&v,args,sizeof(v));
        unsigned stride=m->state.vertsize*4u;
        if(v.idx==0 && v.used>=0 && (unsigned)v.used==h.vertex_bytes && !(h.vertex_bytes%(stride*3u)) && (v.discard==0 || v.discard==1)) {
            bool finite=true;
            for(unsigned at=0;at<h.vertex_bytes;at+=stride) if(!finite_vertex(vertices+at,m->state.vertsize)) finite=false;
            if(finite) { e=mga_dma_vertex(&m->device,&v,NULL);draws=h.vertex_bytes/(stride*3u); }
        }
    } else if(cmd==DRM_MGA_INDICES && h.argument_bytes==sizeof(drm_mga_indices_t) && state_valid(m,true)) {
        drm_mga_indices_t indices;memcpy(&indices,args,sizeof(indices));
        unsigned stride=m->state.vertsize*4u;
        if(indices.idx==0 && indices.start<=indices.end && indices.end<=h.vertex_bytes &&
            !((indices.start|indices.end)&3u) && !((indices.end-indices.start)%12u) &&
            (indices.discard==0 || indices.discard==1)) {
            bool valid=true;memcpy(m->vertex_copy,vertices,h.vertex_bytes);
            for(unsigned at=indices.start;at<indices.end;at+=4) {
                uint32_t offset;memcpy(&offset,vertices+at,4);
                if((offset&3u) || offset>h.vertex_bytes || stride>h.vertex_bytes-offset ||
                    (offset<indices.end && offset+stride>indices.start) || !finite_vertex(vertices+offset,m->state.vertsize)) { valid=false;break; }
                uint32_t address=(uint32_t)m->buffer.bus_address+offset;memcpy(m->vertex_copy+at,&address,4);
            }
            if(valid) { vertices=m->vertex_copy;e=mga_dma_indices(&m->device,&indices,NULL);draws=(indices.end-indices.start)/12u; }
        }
    } else if(cmd==DRM_MGA_CLEAR && h.argument_bytes==sizeof(drm_mga_clear_t) && !h.vertex_bytes && state_valid(m,false)) {
        drm_mga_clear_t c;memcpy(&c,args,sizeof(c));if(!(c.flags&~7u)) e=clear_attachments(m,c);
    } else if(cmd==DRM_MGA_SWAP && !h.argument_bytes && !h.vertex_bytes && state_valid(m,false)) e=mga_dma_swap(&m->device,NULL,NULL);
    else if(cmd==DRM_MGA_ILOAD && h.argument_bytes==sizeof(drm_mga_iload_t)) {
        drm_mga_iload_t l;memcpy(&l,args,sizeof(l));
        if(l.idx==0 && l.length==h.vertex_bytes && l.length && !(l.length&63u) &&
            extent(m->config.texture,m->config.texture_bytes,l.dstorg,l.length)) e=mga_dma_iload(&m->device,&l,NULL);
    } else if(cmd==DRM_MGA_BLIT && h.argument_bytes==sizeof(drm_mga_blit_t) && !h.vertex_bytes && state_valid(m,false)) {
        drm_mga_blit_t blit;memcpy(&blit,args,sizeof(blit));
        if(blit_valid(m,&blit)) e=mga_dma_blit(&m->device,&blit,NULL);
    } else if(cmd==DRM_MGA_FLUSH && h.argument_bytes==8 && !h.vertex_bytes) e=0;
    else if(cmd==DRM_MGA_SET_FENCE && h.argument_bytes==4 && !h.vertex_bytes) {
        /* fx-legacydrm: the original mga_set_fence: the device's
         * next_fence_to_post, a SOFTRAP at the end of the primary stream;
         * the device's interrupt (or the owner's poll, mga_mesa_irq_poll)
         * retires it when the primary DMA reaches it. */
        uint32_t fence=0;
        if(m->shared) m->upstream.next_fence_to_post=m->shared->upstream.next_fence_to_post;
        e=mga_set_fence(&m->device,&fence,NULL);
        if(!e) { memcpy(args,&fence,4);fence_posted=true; }
    } else if(cmd==DRM_MGA_WAIT_FENCE && h.argument_bytes==4 && !h.vertex_bytes) {
        /* The original mga_wait_fence -> mga_driver_fence_wait on the
         * device: returns the last retired fence (never an error). */
        uint32_t fence;memcpy(&fence,args,4);
        e=mga_wait_fence(m->shared?&m->shared->device:&m->device,&fence,NULL);
        if(!e) memcpy(args,&fence,4);
    } else if(cmd==DRM_MGA_GETPARAM && h.argument_bytes==8 && !h.vertex_bytes) {
        /* The original mga_getparam. Fixed-width wire {param, value}: the
         * value is written into the reply instead of through a user
         * pointer (copy_to_user). IRQ_NR is the device's installed line. */
        uint32_t words[2];memcpy(words,args,sizeof(words));int value=0;
        drm_mga_getparam_t param={.param=(int)words[0],.value=&value};
        m->pci.irq=m->shared?mga_mesa_irq(m->shared):0u;
        e=mga_getparam(&m->device,&param,NULL);
        if(!e) { words[1]=(uint32_t)value;memcpy(args,words,sizeof(words)); }
    }
    if(!e && m->upstream.prim.tail && async) e=m->host.queue(m->host.ctx,m->packets,m->upstream.prim.tail/4,
        vertices,h.vertex_bytes);
    else if(!e && m->upstream.prim.tail) e=m->host.submit(m->host.ctx,m->packets,m->upstream.prim.tail/4,
        vertices,h.vertex_bytes,m->microcode,MGA_WARP_UCODE_SIZE);
    if(!e && fence_posted && m->shared) m->shared->upstream.next_fence_to_post=m->upstream.next_fence_to_post;
    if(e) { m->upstream=saved;m->state=old;m->stats.rejected++; }
    else { memcpy(args+h.argument_bytes,&m->state,sizeof(m->state));m->stats.submissions++;m->stats.draws+=draws;m->stats.words+=m->upstream.prim.tail/4; }
    return e;
}
void mga_mesa_get_stats(const struct mga_mesa_drm *m,struct mga_mesa_stats *s) { *s=m->stats; }
uint32_t mga_mesa_reply_bytes(uint32_t command,const void *record,uint32_t bytes) {
    (void)command;struct cm_mga_wire h;
    if(!record || bytes<sizeof(h)) return 0;
    memcpy(&h,record,sizeof(h));
    uint64_t out=(uint64_t)sizeof(h)+h.argument_bytes+h.state_bytes;
    return out<=bytes ? (uint32_t)out : 0;
}

bool mga_mesa_is_wait_fence(unsigned cmd) { return cmd==DRM_MGA_WAIT_FENCE; }
bool mga_mesa_fence_request(const void *record,uint32_t bytes,uint32_t *fence) {
    struct cm_mga_wire h;
    if(!record || !fence || bytes<sizeof(h)+4) return false;
    memcpy(&h,record,sizeof(h));
    if(h.argument_bytes!=4 || h.vertex_bytes || (uint64_t)sizeof(h)+h.argument_bytes+h.state_bytes!=bytes) return false;
    memcpy(fence,(const unsigned char *)record+sizeof(h),4);return true;
}
const void *mga_mesa_microcode(const struct mga_mesa_drm *m,uint32_t *bytes) {
    if(!m || m->device_instance || !bytes) return NULL;
    *bytes=MGA_WARP_UCODE_SIZE;return m->microcode;
}
int mga_mesa_warp_initialize(struct mga_mesa_drm *m,void *ctx,uint32_t (*read)(void *,unsigned),void (*write)(void *,unsigned,uint32_t)) {
    if(!m || !read || !write || m->read || m->write) return -EINVAL;
    m->io_ctx=ctx;m->read=read;m->write=write;
    int e=mga_warp_init(&m->upstream);
    m->io_ctx=NULL;m->read=NULL;m->write=NULL;return e;
}

/* fx-legacydrm: the device instance and the original mga_irq.c on the shared
 * DRI1 interrupt and vblank core (docs/design/mesa-drm-port.md L.6). */
struct mga_mesa_drm *mga_mesa_device_create(const struct mga_mesa_host *h,uint32_t chipset,void *ctx,
    uint32_t (*read)(void *,unsigned),void (*write)(void *,unsigned,uint32_t)) {
    if(!h || !h->alloc || !h->free || !read || !write || (chipset!=MGA_CARD_TYPE_G200 && chipset!=MGA_CARD_TYPE_G400)) return NULL;
    struct mga_mesa_drm *m=h->alloc(h->ctx,sizeof(*m));if(!m) return NULL;
    memset(m,0,sizeof(*m));m->host=*h;m->config.chipset=chipset;m->device_instance=true;
    m->io_ctx=ctx;m->read=read;m->write=write;
    m->upstream.port=m;m->upstream.chipset=chipset;
    m->device=(struct drm_device){.dev_private=&m->upstream,.dma=&m->dma,.dev=&m->pci};
    return m;
}
void mga_mesa_attach(struct mga_mesa_drm *client,struct mga_mesa_drm *device) {
    if(client && !client->device_instance && (!device || device->device_instance)) client->shared=device;
}
/* The hooks of Linux v6.1.100 mga_drv.c's struct drm_driver; ctx is the
 * device instance's struct drm_device. */
static void hook_irq_enabled(void *ctx,bool on) { ((struct drm_device *)ctx)->irq_enabled=on; }
static void hook_preinstall(void *ctx) { mga_driver_irq_preinstall(ctx); }
static int hook_postinstall(void *ctx) { return mga_driver_irq_postinstall(ctx); }
static void hook_uninstall(void *ctx) { mga_driver_irq_uninstall(ctx); }
/* Bounded failure (platform glue, not module logic): an all-ones STATUS (the
 * 2D owner no longer valid, or the device gone) is not this device's
 * interrupt; the shared chain's unclaimed-pass detection must see it. */
static bool hook_handler(void *ctx) {
    struct drm_device *dev=ctx;drm_mga_private_t *dev_priv=dev->dev_private;
    if(!dev_priv || MGA_READ(MGA_STATUS)==0xffffffffu) return false;
    return mga_driver_irq_handler(0,ctx)==IRQ_HANDLED;
}
static int hook_enable(void *ctx,unsigned pipe) { return mga_enable_vblank(ctx,pipe); }
static void hook_disable(void *ctx,unsigned pipe) { mga_disable_vblank(ctx,pipe); }
static uint32_t hook_counter(void *ctx,unsigned pipe) { return mga_get_vblank_counter(ctx,pipe); }
int mga_mesa_irq_init(struct mga_mesa_drm *m,struct dri1_device *vbl,const struct dri1_platform *platform,unsigned slot) {
    if(!m || !m->device_instance || !vbl || !platform || m->device.vbl) return -EINVAL;
    const struct dri1_driver hooks={.ctx=&m->device,.name="mga",.irq_enabled=hook_irq_enabled,
        .irq_preinstall=hook_preinstall,.irq_postinstall=hook_postinstall,.irq_uninstall=hook_uninstall,
        .irq_handler=hook_handler,.enable_vblank=hook_enable,.disable_vblank=hook_disable,
        .get_vblank_counter=hook_counter};
    /* mga_driver_load: drm_vblank_init(dev, 1); max_vblank_count stays 0
     * (vbl_received is a software count: one vblank an interrupt). */
    int e=dri1_init(vbl,&hooks,platform,slot,1);
    if(e) return e;
    m->device.vbl=vbl;return 0;
}
int mga_mesa_irq_install(struct mga_mesa_drm *m,unsigned irq) {
    if(!m || !m->device_instance || !m->device.vbl || m->device.irq_enabled || !irq) return -EINVAL;
    int e=dri1_irq_install(m->device.vbl,irq);
    if(!e) return 0;
    if(m->device.vbl->irq) return -EBUSY;   /* a failed postinstall whose free_irq was refused: keep */
    m->device.vbl=NULL;return e;
}
/* mga_do_cleanup_dma: "if (dev->irq_enabled) drm_legacy_irq_uninstall(dev)".
 * A refused free_irq leaves only a gated member (the core no longer enters
 * this instance once mga_driver_irq_uninstall cleared IEN); the instance may
 * be freed, the platform retries the removal. */
int mga_mesa_irq_uninstall(struct mga_mesa_drm *m) {
    if(!m || !m->device.vbl) return 0;
    int e=m->device.irq_enabled?dri1_irq_uninstall(m->device.vbl):0;
    m->device.vbl=NULL;m->device.irq_enabled=false;return e;
}
unsigned mga_mesa_irq(const struct mga_mesa_drm *m) {
    return m && m->device.vbl && m->device.irq_enabled?m->device.vbl->irq:0u;
}
int mga_mesa_wait_vblank(struct mga_mesa_drm *m,struct dri1_wait_vblank *w) {
    if(!m || !m->device_instance || !m->device.vbl) return -EOPNOTSUPP;
    return dri1_wait_vblank(m->device.vbl,w);
}
int mga_mesa_irq_poll(struct mga_mesa_drm *m) {
    if(!m || !m->device_instance || mga_mesa_irq(m)) return 0;
    return hook_handler(&m->device)?1:0;
}
void mga_mesa_fence_state(const struct mga_mesa_drm *m,uint32_t *posted,uint32_t *retired,uint32_t *vblanks) {
    const drm_mga_private_t *p=&m->upstream;
    if(posted) *posted=p->next_fence_to_post;
    if(retired) *retired=(uint32_t)atomic_read(&p->last_fence_retired);
    if(vblanks) *vblanks=(uint32_t)atomic_read(&p->vbl_received);
}
