/* SPDX-License-Identifier: MIT
 * Pinned Linux Savage command verifier and PIO fake-DMA engine.
 * fx-q3cpu round 3 (lead decision 2026-11-21 18:30 item 2): as Linux v6.1.100
 * savage_bci_cmdbuf, a command buffer is copied once into kernel memory, then
 * verified and emitted into the fake-DMA pages, and every fake-DMA flush
 * writes those words straight to the owner's bounded PIO transport (Linux
 * savage_fake_dma_flush), with no staged copy of the whole output.
 * fx-q3cpu round 4 (lead decision 2026-11-21 20:59 items 2, 3, 6):
 * - The checks CiukiOS adds to Linux's verifier (its trust model binds every
 *   target, texture and clip to the client's own heap and drawable; Linux
 *   trusts the authenticated DRI client) run inside upstream's own walk, at
 *   the point upstream dispatches each command (ciuki_savage_state and
 *   ciuki_savage_draw, called from savage_state.c under CIUKI_DRM_PORT), and
 *   once per buffer for the clip rectangles (buffer_checks). There is no
 *   separate pass over the buffer any more; every check of that pass which
 *   upstream also makes is gone. The register mirror those checks use is
 *   updated only by a STATE command upstream accepted and is about to emit,
 *   so it always describes the words the engine has received.
 * - A command buffer refused part-way is refused as Linux refuses it: the
 *   prefix upstream emitted reaches the engine (savage_bci_cmdbuf DMA_FLUSH
 *   before `goto done`), the ioctl returns the error and the client's next
 *   buffers are accepted. Only a transport failure (the owner's PIO, or the
 *   per-ioctl output bound CiukiOS adds) ends the client: words upstream
 *   produced never reached the engine, so neither its shadow state nor the
 *   mirror describes the engine any more.
 * - Faked DMA as upstream: a flush of the full faked buffer inside the ioctl
 *   (savage_dma_alloc) continues the stream without a fence
 *   (host.submit_more); only the ioctl's last flush (DMA_FLUSH) is fenced. */
#include <ciuki/abi.h>
#include "mesa_drm.h"
#define CIUKI_DRM_PORT 1
#include "mesa_drm_port.h"
#include "../../../../../third_party/linux-savage-drm/savage_drv.h"
#if __STDC_HOSTED__
#include <stdio.h>
#include <stdarg.h>
#define cm_vsnprintf vsnprintf
#else
#define cm_vsnprintf kvsnprintf
#endif
#define CM_COMMAND_BYTES 65536u
#define CM_VERTEX_BYTES 262144u
#define CM_BOXES 64u
/* Words one ioctl may emit (the bound of the former staged output). */
#define CM_OUTPUT_WORDS 131072u
#define CM_VERTICES (CM_VERTEX_BYTES/8u) /* vb_stride >= 2 dwords */
#define CM_TEMP_BYTES (CM_COMMAND_BYTES+CM_VERTEX_BYTES+CM_BOXES*8u+32u)
/* Upstream BCI words outside the fake DMA: savage_bci_emit_event writes at
 * most two (WAIT, then the tag), which the owner replaces with its own
 * physical fence (EVENT_EMIT below). Any other direct BCI write is refused:
 * the DMA vertex paths that also write the BCI return before any write
 * without DMA buffers (savage_dispatch_dma_prim/_idx, "called without dma
 * buffers"), and this port has none. */
#define CM_BCI_WORDS 8u
struct mesa_drm {
    struct mesa_drm_host host;
    struct mesa_drm_config config;
    mesa_drm_capture_fn capture;
    void *capture_ctx;
    bool capture_frame;
    struct mesa_drm_stats stats;
    struct mesa_drm_textures textures; /* fx-gtamenu */
    drm_savage_private_t upstream;
    drm_savage_dma_page_t pages[4];
    drm_local_map_t agp_map;  /* fx-agpport: savage_do_init_bci's agp_textures */
    uint32_t fake[SAVAGE_FAKE_DMA_SIZE/4];
    uint32_t bci[CM_BCI_WORDS];
    unsigned bci_count,temp_used;
    /* fx-q3cpu round 3: words this ioctl handed to the owner. Round 4: open =
     * a continued flush is not fenced yet; transport = the owner's PIO or
     * the output bound failed in this ioctl; failed = the client is refused
     * from then on (a transport failure only). */
    unsigned submitted,open,transport,failed;
    /* fx-q3cpu round 4: targets_valid of the mirror, -1 until checked after
     * the last STATE command of this buffer; draws of this ioctl. */
    int targets;
    unsigned draws;
    /* The single copy's source: read(ctx,dst,address,bytes) for a
     * CONTROL_REF (the caller's memory), NULL for kernel buffers. */
    int (*read)(void *,void *,uintptr_t,uint32_t);
    void *read_ctx;
    unsigned char *temp;
    uint32_t registers[0x40];
    unsigned error,initialized;
    uint32_t completed_event;
    /* fx-q3perf4: per-command-buffer validation memo. vertex_stamp[i] is
     * (generation << 8 | skip) of the last check that proved vertex i valid
     * under that layout; a new generation per command buffer forgets them. */
    uint32_t *vertex_stamp,vertex_generation;
    unsigned vertex_count, float_skip, float_count;
    uint8_t float_at[8];
    struct { uint32_t count; uint64_t ticket; } events[64];
    unsigned event_head,event_count;
    /* fx-hlslow: last reader of each 4 KiB heap page. Pending pages are
     * collected once per ioctl, then aged by its final physical ticket,
     * including a rejected buffer's emitted prefix and continued DMA. */
    uint64_t *texture_age;
    uint32_t *texture_pending;
    unsigned texture_pages,card_pages,texture_pending_count;
    /* fx-anim3d round 3: the clip rectangle upstream's walk emitted last
     * (savage_dispatch_draw emits one per box before that box's draws),
     * which bounds the pixels a draw can touch (the scissor). */
    struct drm_clip_rect clip;
    int clip_valid;
    /* fx-q3scanout: the private front plane's tiled descriptor (what
     * mesa_drm_create computed) and whether upstream.front_offset/front_bd
     * name the scanout instead (mesa_drm_front_target). */
    uint32_t front_bd_private;
    bool front_scanout;
    struct mesa_drm_front_hooks front;
    int (*plane_pending)(void *,unsigned);   /* fx-q3cpu2 (mesa_drm_set_plane_pending) */
    uint32_t *(*dma_buffer)(void *);          /* fx-q3net2 (mesa_drm_set_dma_buffer) */
    /* fx-q3cpu2 round 2: the staged vertex buffer has a place of its own
     * (CM_VERTEX_BYTES, zeroed at create), so that a command buffer's
     * unnamed leading vertices need no copy (stage_copy); vertex_request
     * is that prefix, in bytes, for the ioctl being run. */
    unsigned char *vertex_keep;
    uint32_t vertex_request;
    /* fx-hlstep (mesa_drm.h mesa_drm_refusal, diagnostic only): the record
     * of the last refused control; refused = this control has its record
     * (the first check that refused wins); cmd_base/cmd_now, the staged
     * command buffer and the command upstream's walk is dispatching
     * (ciuki_savage_command); dims, the buffer being verified (size,
     * vb_size, vb_stride, nbox, skipped prefix). */
    struct mesa_drm_refusal refusal;
    unsigned refused;
    const drm_savage_cmd_header_t *cmd_base,*cmd_now;
    uint32_t dims[5];
};
/* fx-hlstep: the refusal record. Written only on a refusing path. */
static void refusal_note(struct mesa_drm *m,const char *site,unsigned line,const char *fmt,va_list ap) {
    if(m->refused) return;
    m->refused=1;
    struct mesa_drm_refusal *r=&m->refusal;
    r->site=site; r->line=line;
    if(cm_vsnprintf(r->text,sizeof(r->text),fmt,ap)<0) r->text[0]=0;
    r->text[sizeof(r->text)-1]=0;
    size_t n=strlen(r->text);
    for(size_t i=0;i<n;i++) if(r->text[i]=='\n' || r->text[i]=='\r' || r->text[i]=='"') r->text[i]=' ';
    while(n && r->text[n-1]==' ') r->text[--n]=0;
    r->at=UINT32_MAX; r->header[0]=r->header[1]=0;
    if(m->cmd_now) { memcpy(r->header,m->cmd_now,sizeof(r->header)); r->at=(uint32_t)(m->cmd_now-m->cmd_base); }
}
void mesa_drm_error(struct mesa_drm *m,const char *site,unsigned line,const char *fmt,...) {
    va_list ap; va_start(ap,fmt); refusal_note(m,site,line,fmt,ap); va_end(ap);
}
/* The port's own refusing checks: names the check and returns -EINVAL. */
static int refuse(struct mesa_drm *m,const char *site,const char *fmt,...) __attribute__((format(printf,3,4)));
static int refuse(struct mesa_drm *m,const char *site,const char *fmt,...) {
    va_list ap; va_start(ap,fmt); refusal_note(m,site,0,fmt,ap); va_end(ap);
    return -EINVAL;
}
static void refusal_begin(struct mesa_drm *m) {
    m->refused=0; m->cmd_base=m->cmd_now=NULL; memset(m->dims,0,sizeof(m->dims));
}
static void refusal_end(struct mesa_drm *m,unsigned command,int e,unsigned words) {
    if(!e) return;
    if(!m->refused) (void)refuse(m,"unnamed","command=%u",command);
    struct mesa_drm_refusal *r=&m->refusal;
    r->count++; r->error=e; r->command=command; r->words=words;
    r->size=m->dims[0]; r->vb_size=m->dims[1]; r->vb_stride=m->dims[2]; r->nbox=m->dims[3]; r->prefix=m->dims[4];
}
void mesa_drm_get_refusal(const struct mesa_drm *m,struct mesa_drm_refusal *r) { *r=m->refusal; }
void mesa_drm_bci_write(struct mesa_drm *m,uint32_t word) {
    if (m->bci_count<CM_BCI_WORDS) m->bci[m->bci_count++]=word;
    else { m->error=EINVAL; (void)refuse(m,"bci_write","direct BCI word %08x beyond %u",word,CM_BCI_WORDS); }
}
void *mesa_drm_tmp_alloc(struct mesa_drm *m,size_t n,size_t size) {
    if (size && n>(CM_TEMP_BYTES-m->temp_used)/size) return NULL;
    size_t bytes=(n*size+7u)&~(size_t)7u;
    if (bytes>CM_TEMP_BYTES-m->temp_used) return NULL;
    void *p=m->temp+m->temp_used; m->temp_used+=(unsigned)bytes; return p;
}
/* fx-q3cpu round 3: upstream's memdup_user/copy_from_user find the buffer
 * already copied at the very slot their kmalloc takes (stage_copy below
 * lays the copies out in upstream's own allocation order and sizes), so the
 * copy is not made twice. Any other source is copied, and counted. */
void mesa_drm_copy(struct mesa_drm *m,void *d,const void *s,size_t bytes) {
    if (d==s || !bytes) return;
    memcpy(d,s,bytes); m->stats.recopied_bytes+=bytes;
}
void *mesa_drm_memdup(struct mesa_drm *m,const void *p,size_t bytes) {
    /* fx-q3cpu2 round 2: the vertex buffer is staged in its own place,
     * not in the arena; upstream's memdup_user of it is that copy. */
    if (p==m->vertex_keep && bytes<=CM_VERTEX_BYTES) return m->vertex_keep;
    void *d=mesa_drm_tmp_alloc(m,bytes,1);
    if (!d) return (void *)(intptr_t)-ENOMEM;
    mesa_drm_copy(m,d,p,bytes); return d;
}
uint32_t mesa_drm_read(struct mesa_drm *m,uint32_t reg) {
    /* Only used by the original verifier's synchronous adapter. Async
     * logical waits use retained physical tickets, never a fabricated tag. */
    return reg==SAVAGE_STATUS_WORD1 ? m->completed_event&0xffffu : 0;
}
/* fx-q3cpu round 4: the CiukiOS checks, called by savage_state.c (under
 * CIUKI_DRM_PORT) where upstream dispatches a STATE or a vertex-buffer draw,
 * after upstream's own checks of it and before its words are emitted. */
static int ciuki_savage_state(drm_savage_private_t *,unsigned,unsigned,const uint32_t *);
static int ciuki_savage_draw(drm_savage_private_t *,unsigned,const uint32_t *,unsigned,unsigned,
    unsigned,unsigned,const uint16_t *);
static int ciuki_savage_clear(drm_savage_private_t *,unsigned,uint32_t,unsigned,const struct drm_clip_rect *);
static int ciuki_savage_swap(drm_savage_private_t *,unsigned,const struct drm_clip_rect *);
static void ciuki_fake_dma_flush(drm_savage_private_t *);
static void ciuki_fake_dma_flush_last(drm_savage_private_t *);
/* fx-hlstep: the command upstream's walk is dispatching (savage_state.c
 * under CIUKI_DRM_PORT), for the refusal record only. */
static inline void ciuki_savage_command(drm_savage_private_t *dev_priv,const drm_savage_cmd_header_t *h)
{ ((struct mesa_drm *)dev_priv->port)->cmd_now=h; }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#include "../../../../../third_party/linux-savage-drm/savage_bci.c"
/* Upstream's DMA_FLUSH ends a command buffer's stream (savage_state.c
 * savage_bci_cmdbuf and its error paths); savage_dma_alloc's own flush of a
 * full buffer (savage_bci.c) calls dev_priv->dma_flush, which continues it. */
#undef DMA_FLUSH
#define DMA_FLUSH() ciuki_fake_dma_flush_last(dev_priv)
/* DMA_COPY is upstream's memcpy followed by a dword advance. On i686 the
 * variable-sized memcpy is an out-of-line call per indexed vertex. Keep
 * the copies to ordinary fake DMA RAM inline for all 2..10 dword layouts,
 * and use the original block copy for STATE or longer contiguous spans. */
static inline __attribute__((always_inline)) void dma_copy_words(uint32_t *dst,const uint32_t *src,unsigned n)
{
    switch(n) {
#define COPY_WORDS(k) case k: __builtin_memcpy(dst,src,4u*(k)); break
    COPY_WORDS(2); COPY_WORDS(3); COPY_WORDS(4); COPY_WORDS(5); COPY_WORDS(6);
    COPY_WORDS(7); COPY_WORDS(8); COPY_WORDS(9); COPY_WORDS(10);
#undef COPY_WORDS
    default: memcpy(dst,src,n*4u); break;
    }
}
#undef DMA_COPY
#define DMA_COPY(src,n) do { unsigned words_=(n); dma_copy_words(dma_ptr,(src),words_); dma_ptr+=words_; } while(0)
#include "../../../../../third_party/linux-savage-drm/savage_state.c"
#pragma clang diagnostic pop

/* fx-q3cpu round 3: upstream's fake-DMA flush (savage_bci.c
 * savage_fake_dma_flush) writes pages first..current of the fake buffer
 * into the BCI, every page but the last full. The same words are
 * contiguous in m->fake and go to the owner's bounded PIO transport in one
 * call (its FIFO credit waits are upstream's BEGIN_BCI); the pages are
 * reset as upstream resets them. After a failed submission nothing more is
 * written; the ioctl returns that error.
 * Round 4: savage_dma_alloc's flush of a full faked buffer (last=false) is
 * continued by the same ioctl, so it goes to host.submit_more without a
 * fence, as upstream writes it into the BCI with no event (faked pages do
 * not age: savage_dma_wait returns for &dev_priv->fake_dma); DMA_FLUSH
 * (last=true, the end of savage_bci_cmdbuf or its error paths) and the
 * ioctl's own final flush are fenced (host.submit). */
/* fx-q3net2 (mesa_drm.h mesa_drm_set_dma_buffer): the buffer the next faked-DMA
 * words go to. Only with the faked buffer empty (pages reset): upstream
 * reads cmd_dma->handle afresh at every BEGIN_DMA, savage_dma_alloc and
 * DMA_COMMIT, and keeps no pointer into the buffer across a flush. */
_Static_assert(MESA_DRM_DMA_WORDS*4u==SAVAGE_FAKE_DMA_SIZE,"faked DMA size");
static void dma_target(struct mesa_drm *m)
{
    uint32_t *b=m->dma_buffer ? m->dma_buffer(m->host.ctx) : NULL;
    m->upstream.fake_dma.handle=b ? b : m->fake;
    if (b) m->stats.host_buffers++;
}
static void fake_flush(drm_savage_private_t *dev_priv,int last)
{
    struct mesa_drm *m=dev_priv->port;
    unsigned first=dev_priv->first_dma_page,current=dev_priv->current_dma_page,count=0;
    if (first==current && !dev_priv->dma_pages[current].used) return;
    for (unsigned i=first;i<=current && dev_priv->dma_pages[i].used;i++) {
        if (i<current && dev_priv->dma_pages[i].used!=SAVAGE_DMA_PAGE_SIZE) {
            m->transport=EINVAL;
            (void)refuse(m,"fake_flush_page","partial DMA page %u: used=%u current=%u",i,dev_priv->dma_pages[i].used,current);
        }
        count+=dev_priv->dma_pages[i].used;
        dev_priv->dma_pages[i].used=0;
    }
    const uint32_t *words=(const uint32_t *)dev_priv->cmd_dma->handle+first*SAVAGE_DMA_PAGE_SIZE;
    dev_priv->first_dma_page=dev_priv->current_dma_page=0;
    if (m->transport || !count) return;
    if (count>CM_OUTPUT_WORDS-m->submitted) {
        m->transport=EINVAL;
        (void)refuse(m,"fake_flush_bound","flush of %u words after %u exceeds %u a control",count,m->submitted,CM_OUTPUT_WORDS);
        return;
    }
    int more=!last && m->host.submit_more;
    int e=more ? m->host.submit_more(m->host.ctx,words,count) : m->host.submit(m->host.ctx,words,count);
    if (e) {
        dma_target(m);   /* fx-q3net2: the host may have kept the buffer before the failure */
        m->transport=(unsigned)-e;
        (void)refuse(m,more ? "host_submit_more" : "host_submit","error=%d words=%u after=%u first=%08x",e,count,m->submitted,words[0]);
        return;
    }
    m->submitted+=count; m->stats.flushes++; m->open=more;
    if (!more) m->stats.fences++;
    dma_target(m);
}
static void ciuki_fake_dma_flush(drm_savage_private_t *dev_priv) { fake_flush(dev_priv,0); }
static void ciuki_fake_dma_flush_last(drm_savage_private_t *dev_priv) { fake_flush(dev_priv,1); }

static int in_heap(const struct mesa_drm_config *c,uint32_t at,uint64_t bytes) {
    return bytes && at>=c->heap_first && (uint64_t)at+bytes<=(uint64_t)c->heap_first+c->heap_bytes;
}
static int disjoint(uint32_t a,uint64_t na,uint32_t b,uint64_t nb) {
    return (uint64_t)a+na<=b || (uint64_t)b+nb<=a;
}
/* fx-savagefam: every chip the X.Org DDX runs DRI on (xf86-video-savage
 * 2.3.9 savage_driver.c 3286-3292): S3_SAVAGE3D .. S3_SUPERSAVAGE; the
 * Savage2000 is not in that list. */
static int config_valid(const struct mesa_drm_config *c) {
    if (c->chipset<S3_SAVAGE3D || c->chipset>S3_SUPERSAVAGE || !c->width || !c->height || c->width>2048 || c->height>2048 ||
        (c->color_bits!=16 && c->color_bits!=32) || (c->depth_bits!=16 && c->depth_bits!=24) ||
        !c->heap_bytes || (c->heap_first&4095) || (c->heap_bytes&4095) ||
        (uint64_t)c->heap_first+c->heap_bytes>32u*1024u*1024u) return 0;
    unsigned color_pitch=(c->width*(c->color_bits/8)+127u)&~127u;
    unsigned depth_pitch=(c->width*(c->depth_bits==16?2:4)+127u)&~127u;
    if (c->color_pitch!=color_pitch || c->depth_pitch!=depth_pitch ||
        ((c->front|c->back|c->depth|c->texture)&2047u)) return 0;
    uint32_t at[4]={c->front,c->back,c->depth,c->texture};
    uint64_t bytes[4]={(uint64_t)color_pitch*((c->height+15)&~15u),
        (uint64_t)color_pitch*((c->height+15)&~15u),
        (uint64_t)depth_pitch*((c->height+15)&~15u),c->texture_bytes};
    for(unsigned i=0;i<4;i++) {
        if (!in_heap(c,at[i],bytes[i])) return 0;
        /* fx-anim3d round 5: one colour plane, the back offset naming the
         * front plane exactly (the desktop's single-buffered animation
         * client, savage3d_owner.c mesa_open); every other pair disjoint. */
        for(unsigned j=0;j<i;j++) if (!(i==1 && j==0 && c->back==c->front) && !disjoint(at[i],bytes[i],at[j],bytes[j])) return 0;
    }
    /* fx-agpport: an AGP heap is page aligned in the 32-bit bus space. */
    if (c->agp_texture_bytes && (((c->agp_texture|c->agp_texture_bytes)&4095u) ||
        !c->agp_texture || (uint64_t)c->agp_texture+c->agp_texture_bytes>0x100000000ull)) return 0;
    if (!c->agp_texture_bytes && c->agp_texture) return 0;
    return 1;
}
static unsigned image_size(unsigned w,unsigned h,unsigned bpp,int compressed) {
    /* Mesa savagetex.c:savage[Compressed]TexImageSize, with the tiny tail
     * included once. Dimensions have already been bounded to 2^11. */
    if(compressed) { w=(w+3)/4; h=(h+3)/4; }
    unsigned edge=compressed?2:8;
    if (w>=edge && h>=edge) return w*h*bpp;
    if (w<edge && h<edge) return 0;
    if (w>=edge) return w*edge*bpp;
    return edge*h*bpp;
}
/* fx-gtamenu: one enabled unit of a texture-state validation (mesa_drm.h
 * struct mesa_drm_textures). */
static void texture_note(struct mesa_drm *m,unsigned unit,unsigned format,unsigned wlog,unsigned hlog,
                         unsigned levels,uint32_t address) {
    struct mesa_drm_textures *t=&m->textures;
    unsigned heap=(address&7u)==3u;
    t->unit[unit&1u]++;
    for(unsigned i=0;i<MESA_DRM_TEX_KINDS;i++) {
        struct mesa_drm_tex_kind *k=&t->kinds[i];
        if(!k->count) {
            *k=(struct mesa_drm_tex_kind){(uint8_t)unit,(uint8_t)format,(uint8_t)wlog,(uint8_t)hlog,(uint8_t)levels,(uint8_t)heap,1};
            return;
        }
        if(k->unit==unit && k->format==format && k->wlog==wlog && k->hlog==hlog && k->levels==levels && k->heap==heap) {
            k->count++; return;
        }
    }
    t->other++;
}
void mesa_drm_take_textures(struct mesa_drm *m,struct mesa_drm_textures *out) {
    *out=m->textures;
    memset(&m->textures,0,sizeof(m->textures));
}
/* fx-savagefam: an enabled texture's whole footprint inside the client's
 * card or AGP texture heap. Location bits as savage_state.c
 * savage_verify_texaddr: bit 1 set, bit 2 clear; bit 0 selects AGP (Mesa
 * savagetex.c ORs 0x1 for SAVAGE_AGP_HEAP). */
static int texture_in_heap(struct mesa_drm *m,uint32_t address,unsigned bytes) {
    uint32_t base=m->config.texture,size=m->config.texture_bytes;
    const uint32_t named=address;
    if((address&7u)==3u) { base=m->config.agp_texture; size=m->config.agp_texture_bytes; }
    else if((address&7u)!=2u) return refuse(m,"texture_location","texAddr %08x location bits",named),0;
    if(!size) return refuse(m,"texture_heap_absent","texAddr %08x names a heap of 0 bytes",named),0;
    int agp=(address&7u)==3u;
    address&=~7u;
    if(!(address>=base && bytes<=size && address-base<=size-bytes))
        return refuse(m,"texture_footprint","texAddr %08x footprint %u bytes outside heap %08x+%u",named,bytes,base,size),0;
    /* fx-anim3d round 2: a lazily zeroed card heap zeroes what this
     * footprint has not written yet (mesa_drm.h host.use). */
    int e=agp || !m->host.use ? 0 : m->host.use(m->host.ctx,address,bytes);
    if(e) return refuse(m,"texture_host_use","texAddr %08x footprint %u bytes host error=%d",named,bytes,e),0;
    if(m->texture_age && bytes) {
        unsigned first=(address-base)/4096u,last=(address-base+bytes-1u)/4096u;
        unsigned bias=agp ? m->card_pages : 0;
        for(unsigned p=first+bias;p<=last+bias;p++) {
            if(m->texture_age[p]==UINT64_MAX) continue;
            m->texture_age[p]=UINT64_MAX;
            m->texture_pending[m->texture_pending_count++]=p;
        }
    }
    return 1;
}
/* A byte range, not a client-provided texture description. The ages came
 * only from the same footprint checks used by actual verified draws. */
int mesa_drm_texture_ticket(struct mesa_drm *m,bool agp,uint32_t at,uint32_t bytes,uint64_t *ticket) {
    if(!m || !ticket || !bytes) return -EINVAL;
    uint32_t size=agp ? m->config.agp_texture_bytes : m->config.texture_bytes;
    if(at>size || bytes>size-at) return -EINVAL;
    if(m->failed) return -EIO;
    *ticket=0;
    if(!m->texture_age) return 0; /* explicitly synchronous host */
    unsigned bias=agp ? m->card_pages : 0;
    for(unsigned p=bias+at/4096u;p<=bias+(at+bytes-1u)/4096u;p++) {
        uint64_t age=m->texture_age[p];
        if(age==UINT64_MAX) return -EBUSY; /* an ioctl is still being verified */
        if(age>*ticket) *ticket=age;
    }
    return 0;
}
/* fx-hllight (mesa_drm.h): the engine writes this range at `ticket`. */
int mesa_drm_texture_written(struct mesa_drm *m,bool agp,uint32_t at,uint32_t bytes,uint64_t ticket) {
    if(!m || !bytes || !ticket) return -EINVAL;
    uint32_t size=agp ? m->config.agp_texture_bytes : m->config.texture_bytes;
    if(at>size || bytes>size-at) return -EINVAL;
    if(m->failed) return -EIO;
    if(!m->texture_age) return -EINVAL; /* a synchronous host has no queued writer */
    unsigned bias=agp ? m->card_pages : 0;
    for(unsigned p=bias+at/4096u;p<=bias+(at+bytes-1u)/4096u;p++) {
        uint64_t *age=&m->texture_age[p];
        /* A page of a buffer under verification takes that buffer's final
         * ticket, newer than this one, which orders it as well. */
        if(*age!=UINT64_MAX && *age<ticket) *age=ticket;
    }
    return 0;
}
/* fx-savagefam: the Savage3D/MX/IX texture unit (Mesa 7.11.2 savage_3d_reg.h
 * savageRegTexDescr_s3d / savageRegTexCtrl_s3d, savagetex.c
 * savageUpdateTexState_s3d 1580-1720). One unit: TexCtrl (0x1c) texEn bit 16
 * (Linux SAVAGE_TEXCTRL_TEXEN_MASK), mipmapDisable bit 2; TexDescr (0x1b)
 * width log2 3:0, height log2 11:8, format 18:16 (the first 8 formats only;
 * Mesa asserts hwFormat <= 7 and never chooses the paletted 1, 2, 7). The
 * Savage3D has no maximum mipmap level ("There is no way to specify a
 * maximum mipmap level", 1683): with mipmapDisable clear the engine reads
 * every level down to 1x1. Level sizes as Mesa savageTexImageSize /
 * savageCompressedTexImageSize; on the Savage3D series a vertically
 * incomplete 32 bpp level (width >= 32, height 8 < the 16-line tile)
 * advances 2048 bytes per tile (savagetex.c 293-300), which can reach past
 * the level's own size: the footprint is the furthest byte any level
 * reaches. */
static int texture_valid_s3d(struct mesa_drm *m) {
    uint32_t ctl=m->registers[SAVAGE_TEXCTRL_S3D];
    if (!(ctl&SAVAGE_TEXCTRL_TEXEN_MASK)) { m->textures.none++; return 1; }
    uint32_t desc=m->registers[SAVAGE_TEXDESCR_S3D];
    unsigned wlog=desc&15u,hlog=(desc>>8)&15u,fmt=(desc>>16)&7u;
    texture_note(m,0,fmt,wlog,hlog,(ctl&4u) ? 1u : (wlog>hlog ? wlog : hlog)+1u,m->registers[SAVAGE_TEXADDR_S3D]);
    if (wlog>11 || hlog>11) return refuse(m,"texture_size_s3d","texDescr %08x texCtrl %08x size 2^%u x 2^%u",desc,ctl,wlog,hlog),0;
    unsigned bpp,compressed=0;
    switch(fmt) {
    case 0: bpp=8; compressed=1; break;
    case 3: bpp=4; break;
    case 4: case 5: case 6: bpp=2; break;
    default: return refuse(m,"texture_format_s3d","texDescr %08x texCtrl %08x format %u",desc,ctl,fmt),0;
    }
    unsigned max_level=(ctl&4u) ? 0 : (wlog>hlog ? wlog : hlog);
    unsigned w=1u<<wlog,h=1u<<hlog,offset=0,last=0,reach=0;
    for(unsigned level=0;;level++) {
        last=image_size(w,h,bpp,compressed);
        unsigned extent=last;
        if (!compressed && bpp==4 && w>=32 && h>=8 && h<16) extent=(w/32u-1u)*2048u+32u*4u*h;
        if (offset+extent>reach) reach=offset+extent;
        offset+=last;
        if(level==max_level) break;
        w=w>1?w/2:1; h=h>1?h/2:1;
    }
    if(!last) offset+=(compressed?4:64)*bpp;
    if (offset>reach) reach=offset;
    reach=(reach+2047u)&~2047u;
    return texture_in_heap(m,m->registers[SAVAGE_TEXADDR_S3D],reach);
}
static int texture_valid(struct mesa_drm *m,unsigned unit) {
    uint32_t desc=m->registers[SAVAGE_TEXDESCR_S4];
    if (!(desc&(1u<<(25+unit)))) return 1;
    unsigned shift=unit?12:0;
    unsigned wlog=(desc>>shift)&15,hlog=(desc>>(shift+4))&15,fmt=(desc>>(shift+8))&15;
    uint32_t ctl=m->registers[SAVAGE_TEXCTRL0_S4+unit];
    texture_note(m,unit,fmt,wlog,hlog,((ctl&4u)?(ctl>>12)&15u:0)+1u,m->registers[SAVAGE_TEXADDR0_S4+unit]);
    if (wlog>11 || hlog>11)
        return refuse(m,"texture_size","unit %u texDescr %08x texCtrl %08x size 2^%u x 2^%u",unit,desc,ctl,wlog,hlog),0;
    unsigned bpp,compressed=0;
    switch(fmt) {
    case 0: bpp=8; compressed=1; break;
    case 3: bpp=4; break;
    case 4: case 5: case 6: bpp=2; break;
    case 8: case 9: bpp=16; compressed=1; break;
    case 12: case 14: case 15: bpp=1; break;
    default: /* Mesa never chooses paletted/reserved formats. */
        return refuse(m,"texture_format","unit %u texDescr %08x texCtrl %08x format %u",unit,desc,ctl,fmt),0;
    }
    unsigned w=1u<<wlog,h=1u<<hlog,bytes=0,last=0;
    unsigned max_level=(ctl&4u)?(ctl>>12)&15u:0;
    if(max_level>(wlog>hlog?wlog:hlog))
        return refuse(m,"texture_levels","unit %u texDescr %08x texCtrl %08x dMax %u above 2^%u x 2^%u",unit,desc,ctl,max_level,wlog,hlog),0;
    for(unsigned level=0;;level++) {
        last=image_size(w,h,bpp,compressed); bytes+=last;
        if(level==max_level) break;
        w=w>1?w/2:1; h=h>1?h/2:1;
    }
    if(!last) bytes+=(compressed?4:64)*bpp;
    bytes=(bytes+2047u)&~2047u;
    /* The whole footprint stays in the client's heap. */
    return texture_in_heap(m,m->registers[SAVAGE_TEXADDR0_S4+unit],bytes);
}
static int targets_valid(struct mesa_drm *m) {
    const struct mesa_drm_config *c=&m->config;
    uint32_t dest=m->registers[SAVAGE_DESTCTRL_S4]&~0x80u; /* Mesa sets destination bit 7. */
    uint32_t z=m->registers[SAVAGE_ZBUFOFF_S4];
    unsigned ctiles=(c->width+(c->color_bits==16?63:31))/(c->color_bits==16?64:32);
    unsigned ztiles=(c->width+(c->depth_bits==16?63:31))/(c->depth_bits==16?64:32);
    uint32_t front=((c->front>>11)<<8)|ctiles|(c->color_bits==32?0x80000000u:0);
    uint32_t back=((c->back>>11)<<8)|ctiles|(c->color_bits==32?0x80000000u:0);
    uint32_t depth=(c->depth>>11)|(ztiles<<25)|(c->depth_bits==24?0x80000000u:0);
    /* fx-savagefam: DestCtrl and ZBufOffset "have the same position and
     * layout on savage4 and savage3d" (Mesa 7.11.2 savagestate.c 1627-1628,
     * SAVAGE_DESTCTRL_S3D/S4 = 0x34, SAVAGE_ZBUFOFF_S3D/S4 = 0x33). */
    if (!(dest==front || dest==back) || z!=depth)
        return refuse(m,"draw_targets","destCtrl %08x zBufOffset %08x, client front %08x back %08x depth %08x",
            m->registers[SAVAGE_DESTCTRL_S4],z,front,back,depth),0;
    /* fx-gtamenu: the texture record (texture_note). */
    m->textures.checks++;
    if (!S3_SAVAGE3D_SERIES(c->chipset) && !(m->registers[SAVAGE_TEXDESCR_S4]&(3u<<25))) m->textures.none++;
    int ok=S3_SAVAGE3D_SERIES(c->chipset) ? texture_valid_s3d(m) : texture_valid(m,0) && texture_valid(m,1);
    if (!ok) m->textures.refused++;
    return ok;
}
/* A vertex is valid when its position is within 4096 in magnitude
 * (including the hardware subpixel bias at the right edge; a NaN or an
 * infinity is above it) and every float it carries besides is finite: of
 * the eight optional dwords after X and Y (Z, W, the two colours, U0, V0,
 * U1, V1; a set skip bit leaves one out) all but the colours.
 * fx-q3cpu2 round 2: the layout is the same for every vertex of a draw, so
 * the dwords to test are listed per layout (vertex_floats) instead of
 * walking the eight skip bits for every vertex. */
static unsigned vertex_floats(unsigned skip,uint8_t at[8]) {
    unsigned n=0,dword=2;
    for(unsigned i=0;i<8;i++) {
        if(skip&(1u<<i)) continue;
        if(i!=2 && i!=3) at[n++]=(uint8_t)dword;
        dword++;
    }
    return n;
}
static inline int vertex_valid(const uint32_t *v,const uint8_t *at,unsigned n) {
    if((v[0]&0x7fffffffu)>0x45800000u || (v[1]&0x7fffffffu)>0x45800000u) return 0;
    for(unsigned k=0;k<n;k++) if((v[at[k]]&0x7f800000u)==0x7f800000u) return 0;
    return 1;
}
/* fx-q3perf4: a vertex is validated once per command buffer and layout
 * (skip mask) instead of once per index that names it: Quake III's indexed
 * lists name each vertex several times; the target/texture footprint check
 * depends only on the mirrored registers, so it runs once after each STATE
 * command. A STATE command, a new command buffer or another layout always
 * validates again.
 * fx-q3cpu round 4 (lead decision 2026-11-21 20:59 item 6): the separate
 * preflight pass over the whole buffer is gone. Linux v6.1.100's verifier
 * (savage_state.c) already refuses, in its own walk: a command running past
 * the buffer (savage_bci_cmdbuf: STATE, CLEAR, VB_IDX/DMA_IDX lengths), an
 * unknown command, a DMA draw without DMA buffers (savage_dispatch_dma_prim
 * and _idx), a STATE outside 0x1e..0x39 (savage_verify_state_s4), a
 * texture address with reserved bits or outside the texture/AGP heap
 * (savage_verify_texaddr), an invalid primitive or vertex count, skip
 * flags above SAVAGE_SKIP_ALL_S4, a vertex size above the stride, and a
 * VB_PRIM range outside the vertex buffer (savage_dispatch_vb_prim). The
 * preflight's copies of those checks are removed. What upstream does not
 * check, CiukiOS still checks, each once at the point upstream dispatches
 * the command (ciuki_savage_state, ciuki_savage_draw) or once per buffer
 * (buffer_checks): see docs/validation/fx-q3cpu.md section 10. */
static int targets_cached(struct mesa_drm *m) {
    if(m->targets<0) { m->stats.target_checks++; m->targets=targets_valid(m); }
    return m->targets;
}
/* Once per command buffer, before upstream's walk: CiukiOS's bound on the
 * stride (the vertex memo and vertex_valid read at most ten dwords of a
 * vertex), dword-sized vertex data, and every clip rectangle inside the
 * client's drawable (Linux trusts the DRI client's cliprects; here they
 * place SAVAGE_CMD_CLEAR's and SAVAGE_CMD_SWAP's rectangles and the
 * scissor, so they must stay inside the client's own buffers). The sizes
 * and pointers were bounded by stage_copy. */
static int buffer_checks(struct mesa_drm *m,const drm_savage_cmdbuf_t *b) {
    if(b->vb_stride>10) return refuse(m,"buffer_stride","vb_stride %u dwords above 10",b->vb_stride);
    if(b->vb_size&3u) return refuse(m,"buffer_vertex_bytes","vb_size %u not in dwords",b->vb_size);
    for(unsigned i=0;i<b->nbox;i++) {
        const struct drm_clip_rect *r=b->box_addr+i;
        if(r->x1>=r->x2 || r->y1>=r->y2 || r->x2>m->config.width || r->y2>m->config.height)
            return refuse(m,"buffer_clip_rect","box %u of %u: %u,%u-%u,%u outside drawable %ux%u",i,b->nbox,
                r->x1,r->y1,r->x2,r->y2,m->config.width,m->config.height);
    }
    /* One immutable staged vertex buffer and stride for the entire walk.
     * The skip mask can still change per draw. */
    m->vertex_count=b->vb_stride ? b->vb_size/(b->vb_stride*4u) : 0;
    m->float_skip=256;
    if(++m->vertex_generation>=(1u<<24)) {
        /* Stamps carry 24 generation bits: forget every old one at the wrap. */
        memset(m->vertex_stamp,0,CM_VERTICES*sizeof(*m->vertex_stamp)); m->vertex_generation=1;
    }
    m->targets=-1;
    m->clip_valid=0;   /* fx-anim3d round 3: no draw before this buffer's first clip */
    return 0;
}
/* A STATE command savage_verify_state_s4 accepted, before its words are
 * emitted: the palette address (which upstream does not check) stays in
 * the client's texture heap, then the mirror takes the registers, so the
 * mirror holds exactly what the engine receives, and the targets are
 * checked again at the next draw. A refused STATE emits nothing and leaves
 * the mirror as it was. */
/* fx-savagefam: savage_state.c calls this after savage_verify_state_s3d as
 * well (the S3D register set 0x18..0x38, palette address 0x18). */
static int ciuki_savage_state(drm_savage_private_t *dev_priv,unsigned start,unsigned count,const uint32_t *regs) {
    struct mesa_drm *m=dev_priv->port;
    int s3d=S3_SAVAGE3D_SERIES(dev_priv->chipset);
    unsigned first=s3d ? SAVAGE_TEXPALADDR_S3D : SAVAGE_DRAWLOCALCTRL_S4;
    unsigned end=s3d ? SAVAGE_DESTTEXRWWATERMARK_S3D+1u : SAVAGE_TEXBLENDCOLOR_S4+1u;
    unsigned pal=s3d ? SAVAGE_TEXPALADDR_S3D : SAVAGE_TEXPALADDR_S4;
    /* The mirror's bounds (upstream refused anything outside them already). */
    if(start<first || start+count>end) return refuse(m,"state_range","registers %02x+%u outside %02x..%02x",start,count,first,end-1u);
    uint32_t palette=m->registers[pal];
    if(start<=pal && start+count>pal) palette=regs[pal-start];
    /* Palette fetches never escape the private pool, even if a malformed
     * stream changes only the palette register. */
    if(palette && (palette<m->config.texture || palette>m->config.texture+m->config.texture_bytes-1024u))
        return refuse(m,"state_palette","texPalAddr %08x outside texture heap %08x+%u",palette,m->config.texture,m->config.texture_bytes);
    memcpy(m->registers+start,regs,count*sizeof(*regs));
    m->targets=-1; /* any register write revalidates targets and textures */
    return 0;
}
/* fx-anim3d round 3 (lead decision 2026-11-22 11:32 item 2): the pixels a
 * draw can touch, for the lazily zeroed planes (mesa_drm.h host.plane): its
 * vertices' bounds, a pixel wider on each side for the rasterisation rule
 * and Mesa's sub-pixel offsets (savagecontext.h SUBPIXEL_X/Y), inside the
 * clip rectangle upstream emitted for this box (the scissor) and the
 * drawable. The colour target is the plane DESTCTRL names (targets_valid
 * proved it is the front or back plane); the depth plane is touched only
 * with zBufEn (Mesa 7.11.2 savage_3d_reg.h savageRegZBufCtrl_s4 bit 5,
 * which savagestate.c savageDDDepthFunc_s4 sets for the depth test, for
 * stencil and while colour writes are off). Positions are IEEE singles that
 * vertex_valid bounded to 4096 in magnitude: integer arithmetic only. */
static int32_t float_floor(uint32_t bits) {
    uint32_t mag=bits&0x7fffffffu;
    int neg=(int)(bits>>31);
    if(mag<0x3f800000u) return neg && mag ? -1 : 0;
    unsigned shift=150u-(mag>>23);   /* 23 - unbiased exponent: 11..23 */
    uint32_t mant=(mag&0x7fffffu)|0x800000u, whole=mant>>shift;
    int frac=(mant&((1u<<shift)-1u))!=0;
    return neg ? -(int32_t)whole-(frac ? 1 : 0) : (int32_t)whole;
}
static int draw_planes(struct mesa_drm *m,const uint32_t *vtxbuf,unsigned vb_stride,unsigned start,unsigned n,const uint16_t *idx) {
    if((!m->host.plane && !m->front_scanout && !m->front.front2d) || !n) return 0;
    /* fx-q3cpu2: the bounds serve the lazily zeroed planes (host.plane) and
     * the empty-box rule of a front-plane draw's hooks below. A draw into
     * the back plane of a host whose planes have all been used
     * (mesa_drm_set_plane_pending) needs neither: no walk over its indices. */
    {
        uint32_t target=m->registers[SAVAGE_DESTCTRL_S4]&~0x80u;
        int front=((target>>8)&0x3fffu)==(m->config.front>>11);
        int hooks=front && (m->front_scanout || m->front.front2d);
        /* (the planes host.plane would be called for below: the colour
         * target and, with zBufEn, the depth plane) */
        unsigned color=front ? CIUKI_DRM_FRONT : CIUKI_DRM_BACK;
        int planes=m->host.plane && (!m->plane_pending || m->plane_pending(m->host.ctx,color) ||
            ((m->registers[SAVAGE_ZBUFCTRL_S4]&(1u<<5)) && m->plane_pending(m->host.ctx,CIUKI_DRM_DEPTH)));
        if(!hooks && !planes) { m->stats.bounds_skipped++; return 0; }
    }
    m->stats.bounds++;
    int32_t x1=INT32_MAX,y1=INT32_MAX,x2=INT32_MIN,y2=INT32_MIN;
    for(unsigned i=0;i<n;i++) {
        const uint32_t *v=vtxbuf+(idx ? idx[i] : start+i)*vb_stride;
        int32_t x=float_floor(v[0]),y=float_floor(v[1]);
        if(x<x1) x1=x;
        if(x>x2) x2=x;
        if(y<y1) y1=y;
        if(y>y2) y2=y;
    }
    x1-=1; y1-=1; x2+=2; y2+=2;
    /* (upstream emits a box's clip before its draws; without one, the
     * drawable bounds them) */
    if(m->clip_valid) {
        if(x1<m->clip.x1) x1=m->clip.x1;
        if(y1<m->clip.y1) y1=m->clip.y1;
        if(x2>m->clip.x2) x2=m->clip.x2;
        if(y2>m->clip.y2) y2=m->clip.y2;
    }
    if(x2>(int32_t)m->config.width) x2=(int32_t)m->config.width;
    if(y2>(int32_t)m->config.height) y2=(int32_t)m->config.height;
    if(x1<0) x1=0;
    if(y1<0) y1=0;
    if(x1>=x2 || y1>=y2) return 0;
    const struct mesa_drm_config *c=&m->config;
    uint32_t dest=m->registers[SAVAGE_DESTCTRL_S4]&~0x80u;
    /* (front first: with one colour plane, round 5, back names the front plane) */
    unsigned color=((dest>>8)&0x3fffu)==(c->front>>11) ? CIUKI_DRM_FRONT : CIUKI_DRM_BACK;
    if(color==CIUKI_DRM_FRONT && m->front_scanout) {
        /* fx-q3scanout: the 3D engine renders into the tiled private plane
         * (DESTCTRL), never into the linear scanout: the front plane's
         * pixels come back first. Everything upstream emitted before this
         * draw (a swap to the scanout among it) reaches the engine before
         * the host's copy, in order. */
        ciuki_fake_dma_flush(&m->upstream);
        if(m->transport) return refuse(m,"front_draw_flush","transport error=%u before a front-plane draw",m->transport);
        if(!m->front.front_leave) return refuse(m,"front_draw_leave","no front_leave hook with the scanout as front plane");
        int left=m->front.front_leave(m->host.ctx);
        if(left) return refuse(m,"front_draw_leave","host error=%d leaving the scanout for a front-plane draw",left);
        if(m->front_scanout) return refuse(m,"front_draw_leave","the scanout is still the front plane after front_leave");
    } else if(color==CIUKI_DRM_FRONT && m->front.front2d) {
        int front=m->front.front2d(m->host.ctx,3);
        if(front) return refuse(m,"front_draw_hook","host error=%d for a front-plane draw",front);
    }
    if(!m->host.plane) return 0;
    int e=m->host.plane(m->host.ctx,color,x1,y1,x2,y2,0);
    if(e) return refuse(m,"draw_plane","host error=%d plane=%u box %d,%d-%d,%d",e,color,(int)x1,(int)y1,(int)x2,(int)y2);
    if(m->registers[SAVAGE_ZBUFCTRL_S4]&(1u<<5)) {
        e=m->host.plane(m->host.ctx,CIUKI_DRM_DEPTH,x1,y1,x2,y2,0);
        if(e) return refuse(m,"draw_plane","host error=%d plane=%u box %d,%d-%d,%d",e,(unsigned)CIUKI_DRM_DEPTH,(int)x1,(int)y1,(int)x2,(int)y2);
    }
    return 0;
}
/* A vertex-buffer draw (SAVAGE_CMD_VB_PRIM: idx NULL, vertices start..start+n-1;
 * SAVAGE_CMD_VB_IDX: the n indices) that upstream accepted, before any of
 * its words are emitted: the destination and depth registers name the
 * client's own buffers and every enabled texture's whole footprint lies in
 * its heap (targets_valid), each index is strictly below the vertex count
 * (upstream's savage_dispatch_vb_idx accepts an index equal to it, one
 * vertex past the copied buffer), and each vertex it names is finite with
 * its position inside the 4096 range (vertex_valid). */
static int ciuki_savage_draw(drm_savage_private_t *dev_priv,unsigned skip,const uint32_t *vtxbuf,unsigned vb_size,
    unsigned vb_stride,unsigned start,unsigned n,const uint16_t *idx) {
    struct mesa_drm *m=dev_priv->port;
    const unsigned nv=m->vertex_count;
    /* fx-savagefam: the Savage3D vertex has no second texture coordinate
     * pair (8 dwords, SAVAGE_SKIP_ALL_S3D): its absent U1/V1 are "skipped"
     * for the layout the vertex check walks. */
    int s3d=S3_SAVAGE3D_SERIES(dev_priv->chipset);
    if(skip>(s3d ? SAVAGE_SKIP_ALL_S3D : SAVAGE_SKIP_ALL_S4)) return refuse(m,"draw_skip","skip flags %04x",skip);
    if(!targets_cached(m))   /* (named by targets_valid when it was computed; a later draw of the same state: this) */
        return refuse(m,"draw_targets","targets or textures of the current state were refused (destCtrl %08x texDescr %08x)",
            m->registers[SAVAGE_DESTCTRL_S4],m->registers[s3d ? SAVAGE_TEXDESCR_S3D : SAVAGE_TEXDESCR_S4]);
    if(s3d) skip|=0xc0u;
    /* fx-q3cpu2: the memo's table and stamp are loop constants (the loop
     * read both from the client record for every index: an indexed list
     * names each vertex several times, and the stores to the table made
     * the compiler reload them). Same checks in the same order. */
    uint32_t *const stamps=m->vertex_stamp;
    const uint32_t stamp=(m->vertex_generation<<8)|skip;
    unsigned checked=0;
    if(m->float_skip!=skip) {
        m->float_count=vertex_floats(skip,m->float_at);
        m->float_skip=skip;
    }
    const uint8_t *floats=m->float_at;
    const unsigned nfloats=m->float_count;
    for(unsigned i=0;i<n;i++) {
        unsigned v=idx ? idx[i] : start+i;
        if(v>=nv) {
            m->stats.vertex_checks+=checked;
            return refuse(m,"draw_index","vertex %u (element %u of %u, start %u) not below %u (vb_size %u stride %u)",v,i,n,start,nv,vb_size,vb_stride);
        }
        if(stamps[v]==stamp) continue;
        checked++;
        if(!vertex_valid(vtxbuf+v*vb_stride,floats,nfloats)) {
            m->stats.vertex_checks+=checked;
            const uint32_t *w=vtxbuf+v*vb_stride;
            unsigned bad=0;   /* the first refused dword: 0/1 the position, else a non-finite float */
            if((w[0]&0x7fffffffu)<=0x45800000u) {
                bad=1;
                if((w[1]&0x7fffffffu)<=0x45800000u) for(unsigned k=0;k<nfloats;k++) if((w[floats[k]]&0x7f800000u)==0x7f800000u) { bad=floats[k]; break; }
            }
            return refuse(m,"draw_vertex","vertex %u (element %u of %u) skip %02x dword %u = %08x (x %08x y %08x)",v,i,n,skip,bad,w[bad],w[0],w[1]);
        }
        stamps[v]=stamp;
    }
    m->stats.vertex_checks+=checked;
    m->draws++;
    return draw_planes(m,vtxbuf,vb_stride,start,n,idx);
}
/* fx-anim3d round 3: CLEAR and SWAP as upstream dispatches them (their
 * boxes are the client's clip rectangles, inside its drawable:
 * buffer_checks). A full-mask clear writes every byte of the boxes, a swap
 * every byte of the front plane's boxes after reading the back plane's. */
static int ciuki_savage_clear(drm_savage_private_t *dev_priv,unsigned flags,uint32_t mask,unsigned nbox,
    const struct drm_clip_rect *boxes) {
    struct mesa_drm *m=dev_priv->port;
    /* fx-q3scanout: a front clear is the 2D engine's fill of
     * front_offset/front_bd (upstream's words): the host proves the scanout
     * again, or names the private plane, before any word. */
    if((flags&SAVAGE_FRONT) && nbox && m->front.front2d) {
        int front=m->front.front2d(m->host.ctx,0);
        if(front) return refuse(m,"clear_front_hook","host error=%d flags %x",front,flags);
    }
    if(!m->host.plane) return 0;
    static const unsigned bits[3]={SAVAGE_FRONT,SAVAGE_BACK,SAVAGE_DEPTH};
    static const unsigned planes[3]={CIUKI_DRM_FRONT,CIUKI_DRM_BACK,CIUKI_DRM_DEPTH};
    for(unsigned i=0;i<nbox;i++) for(unsigned k=0;k<3;k++) {
        if(!(flags&bits[k])) continue;
        /* (the scanout is not one of the lazily zeroed private planes) */
        if(k==0 && m->front_scanout) continue;
        int e=m->host.plane(m->host.ctx,planes[k],boxes[i].x1,boxes[i].y1,boxes[i].x2,boxes[i].y2,mask==0xffffffffu);
        if(e) return refuse(m,"clear_plane","host error=%d plane=%u box %u: %u,%u-%u,%u",e,planes[k],i,
            boxes[i].x1,boxes[i].y1,boxes[i].x2,boxes[i].y2);
    }
    return 0;
}
static int ciuki_savage_swap(drm_savage_private_t *dev_priv,unsigned nbox,const struct drm_clip_rect *boxes) {
    struct mesa_drm *m=dev_priv->port;
    m->capture_frame=true;
    /* fx-q3scanout: the host of an exclusive full-screen client names the
     * scanout as this swap's destination (mesa_drm.h mesa_drm_front_hooks): upstream's
     * words below then copy the back plane to the screen, as Linux's
     * BCI_CMD_DEST_GBD swap does, and the private front plane is not
     * touched. */
    if(m->front.front2d) {
        int whole=nbox==1 && !boxes[0].x1 && !boxes[0].y1 && boxes[0].x2==m->config.width && boxes[0].y2==m->config.height;
        int front=m->front.front2d(m->host.ctx,whole ? 2 : 1);
        if(front) return refuse(m,"swap_front_hook","host error=%d whole=%d boxes=%u",front,whole,nbox);
    }
    if(!m->host.plane) return 0;
    for(unsigned i=0;i<nbox;i++) {
        const struct drm_clip_rect *b=boxes+i;
        int e=m->host.plane(m->host.ctx,CIUKI_DRM_BACK,b->x1,b->y1,b->x2,b->y2,0);
        if(!e && !m->front_scanout) e=m->host.plane(m->host.ctx,CIUKI_DRM_FRONT,b->x1,b->y1,b->x2,b->y2,1);
        if(e) return refuse(m,"swap_plane","host error=%d box %u: %u,%u-%u,%u",e,i,b->x1,b->y1,b->x2,b->y2);
    }
    return 0;
}
/* fx-anim3d round 3: upstream's clip emitter, remembering the box (the
 * scissor of the draws that follow it). fx-savagefam: the emitter of the
 * chip's register set, as savage_do_init_bci selects it (savage_bci.c 877-880). */
static void ciuki_emit_clip_rect(drm_savage_private_t *dev_priv,const struct drm_clip_rect *pbox) {
    struct mesa_drm *m=dev_priv->port;
    m->clip=*pbox; m->clip_valid=1;
    if (S3_SAVAGE3D_SERIES(dev_priv->chipset)) savage_emit_clip_rect_s3d(dev_priv,pbox);
    else savage_emit_clip_rect_s4(dev_priv,pbox);
}
/* No cached scissor describes hardware owned by a previous client or
 * returned to 2D in between: a legal clip cannot have all coordinate bits
 * set (height <= 2048), so the unchanged upstream emitter writes both
 * registers again. The two state layouts of drm_savage_state_t overlap. */
static void forget_scissor(drm_savage_private_t *p) {
    if (S3_SAVAGE3D_SERIES(p->chipset)) p->state.s3d.scstart=p->state.s3d.scend=UINT32_MAX;
    else p->state.s4.drawctrl0=p->state.s4.drawctrl1=UINT32_MAX;
}
struct mesa_drm *mesa_drm_create(const struct mesa_drm_host *h,const struct mesa_drm_config *c) {
    if(!h || !h->alloc || !h->free || !h->submit || (!!h->tail!=!!h->wait) || !c || !config_valid(c)) return NULL;
    struct mesa_drm *m=h->alloc(h->ctx,sizeof(*m)); if(!m) return NULL;
    memset(m,0,sizeof(*m)); m->host=*h; m->config=*c;
    if(h->tail) {
        m->card_pages=(c->texture_bytes+4095u)/4096u;
        m->texture_pages=m->card_pages+(uint32_t)(((uint64_t)c->agp_texture_bytes+4095u)/4096u);
        m->texture_age=h->alloc(h->ctx,(size_t)m->texture_pages*12u);
        if(!m->texture_age) { mesa_drm_destroy(m); return NULL; }
        memset(m->texture_age,0,(size_t)m->texture_pages*12u);
        m->texture_pending=(uint32_t *)(m->texture_age+m->texture_pages);
    }
    m->temp=h->alloc(h->ctx,CM_TEMP_BYTES);
    m->vertex_stamp=h->alloc(h->ctx,CM_VERTICES*sizeof(*m->vertex_stamp));
    m->vertex_keep=h->alloc(h->ctx,CM_VERTEX_BYTES);   /* fx-q3cpu2 round 2 */
    if(!m->temp || !m->vertex_stamp || !m->vertex_keep) { mesa_drm_destroy(m); return NULL; }
    memset(m->vertex_keep,0,CM_VERTEX_BYTES);   /* (a skipped prefix never shows another owner's bytes) */
    memset(m->vertex_stamp,0,CM_VERTICES*sizeof(*m->vertex_stamp));
    drm_savage_private_t *p=&m->upstream;
    p->port=m; p->chipset=c->chipset; p->fb_bpp=c->color_bits; p->depth_bpp=c->depth_bits==16?16:32;
    forget_scissor(p);
    p->front_offset=c->front; p->back_offset=c->back; p->depth_offset=c->depth;
    p->front_pitch=p->back_pitch=c->color_pitch; p->depth_pitch=c->depth_pitch;
    p->texture_offset=c->texture; p->texture_size=c->texture_bytes;
    /* fx-agpport: savage_do_init_bci: agp_textures = the _DRM_AGP map named
     * by init->agp_textures_offset (its offset is the aperture address);
     * dma_type is SAVAGE_DMA_AGP when the DDX's AGP init succeeded
     * (savage_dri.c: init.dma_type = psav->AgpDMA ? AGP : PCI). No command
     * or vertex DMA: "DMA is not supported on SuperSavages" (savage_driver.c). */
    if(c->agp_texture_bytes) {
        m->agp_map=(drm_local_map_t){.offset=c->agp_texture,.size=c->agp_texture_bytes};
        p->agp_textures=&m->agp_map; p->dma_type=SAVAGE_DMA_AGP;
    }
    /* fx-savagefam: the bitmap descriptors as savage_do_init_bci sets them
     * up (savage_bci.c 822-849): TILE_16BPP/TILE_32BPP for chipset <=
     * S3_SAVAGE4, TILE_DEST after (the SuperSavage value used before). */
    unsigned color_tile=p->chipset<=S3_SAVAGE4 ? (c->color_bits==16 ? SAVAGE_BD_TILE_16BPP : SAVAGE_BD_TILE_32BPP) : SAVAGE_BD_TILE_DEST;
    unsigned depth_tile=p->chipset<=S3_SAVAGE4 ? (p->depth_bpp==16 ? SAVAGE_BD_TILE_16BPP : SAVAGE_BD_TILE_32BPP) : SAVAGE_BD_TILE_DEST;
    p->front_bd=p->back_bd=(c->color_pitch/(c->color_bits/8))|SAVAGE_BD_BW_DISABLE|(c->color_bits<<SAVAGE_BD_BPP_SHIFT)|
        (color_tile<<SAVAGE_BD_TILE_SHIFT);
    p->depth_bd=(c->depth_pitch/(p->depth_bpp/8))|SAVAGE_BD_BW_DISABLE|(p->depth_bpp<<SAVAGE_BD_BPP_SHIFT)|
        (depth_tile<<SAVAGE_BD_TILE_SHIFT);
    m->front_bd_private=p->front_bd;   /* fx-q3scanout */
    p->fake_dma.handle=m->fake; p->fake_dma.size=sizeof(m->fake); p->cmd_dma=&p->fake_dma;
    p->dma_pages=m->pages; p->nr_dma_pages=4; p->dma_flush=ciuki_fake_dma_flush;
    p->emit_clip_rect=ciuki_emit_clip_rect; p->wait_evnt=savage_bci_wait_event_reg;
    return m;
}
/* fx-q3scanout (mesa_drm.h). */
void mesa_drm_front_target(struct mesa_drm *m,uint32_t offset,uint32_t bd) {
    if(!m) return;
    drm_savage_private_t *p=&m->upstream;
    if(bd) { p->front_offset=offset; p->front_bd=bd; m->front_scanout=true; }
    else { p->front_offset=m->config.front; p->front_bd=m->front_bd_private; m->front_scanout=false; }
}
bool mesa_drm_front_scanout(const struct mesa_drm *m) { return m && m->front_scanout; }
void mesa_drm_set_front(struct mesa_drm *m,const struct mesa_drm_front_hooks *h)
{ if(m) m->front=h ? *h : (struct mesa_drm_front_hooks){0}; }
void mesa_drm_destroy(struct mesa_drm *m) {
    if(!m) return;
    struct mesa_drm_host h=m->host;
    if(m->temp) h.free(h.ctx,m->temp);
    if(m->vertex_stamp) h.free(h.ctx,m->vertex_stamp);
    if(m->vertex_keep) h.free(h.ctx,m->vertex_keep);
    if(m->texture_age) h.free(h.ctx,m->texture_age);
    h.free(h.ctx,m);
}
static int wait_logical(struct mesa_drm *m,uint32_t count)
{
    uint32_t issued=(m->upstream.event_wrap<<16)|m->upstream.event_counter;
    if (!count || !(count&65535u) || count>issued) return -EINVAL;
    if (count<=m->completed_event) return 0;
    for (unsigned i=0;i<m->event_count;i++) {
        unsigned at=(m->event_head+i)%64;
        if (m->events[at].count!=count) continue;
        int e=m->host.wait(m->host.ctx,m->events[at].ticket);
        if (e) return e;
        m->completed_event=count;
        m->event_head=(at+1)%64; m->event_count-=i+1; return 0;
    }
    return -EINVAL;
}
/* fx-q3cpu round 3: the one copy of a command buffer, made as upstream
 * savage_bci_cmdbuf makes it (kmalloc_array of size*8 for the commands,
 * memdup_user of vb_size, kmalloc_array of nbox clip rectangles, in that
 * order, into the temporary arena) before the CiukiOS buffer checks and
 * upstream's walk, which must see the bytes the engine will get. b then
 * points at the copies; the arena is rewound, upstream's allocations take
 * the same slots and its copies find source == destination. */
static int stage_read(struct mesa_drm *m,void *dst,const void *src,uint32_t bytes)
{
    if (!bytes) return 0;
    if (!m->read) { memcpy(dst,src,bytes); m->stats.copied_bytes+=bytes; return 0; }
    int e=m->read(m->read_ctx,dst,(uintptr_t)src,bytes);
    if (!e) m->stats.copied_bytes+=bytes;
    return e ? -EFAULT : 0;
}
static int stage_copy(struct mesa_drm *m,drm_savage_cmdbuf_t *b)
{
    m->dims[0]=b->size; m->dims[1]=b->vb_size; m->dims[2]=b->vb_stride; m->dims[3]=b->nbox; m->dims[4]=m->vertex_request;
    if(b->size>CM_COMMAND_BYTES/8 || b->vb_size>CM_VERTEX_BYTES || b->nbox>CM_BOXES)
        return refuse(m,"stage_bounds","size %u (max %u) vb_size %u (max %u) nbox %u (max %u)",b->size,CM_COMMAND_BYTES/8,
            b->vb_size,CM_VERTEX_BYTES,b->nbox,CM_BOXES);
    if((b->size && !b->cmd_addr) || (b->vb_size && !b->vb_addr) || (b->nbox && !b->box_addr))
        return refuse(m,"stage_null","a named range has no address: commands %d vertices %d boxes %d",
            b->size && !b->cmd_addr,b->vb_size && !b->vb_addr,b->nbox && !b->box_addr);
    m->temp_used=0;
    void *cmd=b->size ? mesa_drm_tmp_alloc(m,b->size,8) : NULL;
    if (b->size && !cmd) return refuse(m,"stage_memory","no room for %u command units",b->size),-ENOMEM;
    int e=stage_read(m,cmd,b->cmd_addr,b->size*8);
    if (e) (void)refuse(m,"stage_read","commands: %u bytes unreadable",b->size*8);
    /* fx-q3cpu2 round 2: the vertex buffer is staged in its own place, at
     * its own offsets, without the leading bytes the client says no draw
     * of this command buffer names (the wire's skipped prefix). Mesa keeps
     * the client buffer across a flush while it still holds indexed
     * vertices (savageFlushCmdBufLocked resets it only when
     * !savageHaveIndexedVerts; savage_run_render releases the last draw's
     * only when the next one starts) and appends the next draw's vertices
     * behind them, so a command buffer names its vertex data from the
     * start of the buffer although its draws begin far into it; Linux
     * copies the dead prefix again every time (memdup_user of vb_size).
     * The bytes below the skipped prefix are whatever an earlier command
     * buffer of this client left there, or the zeros of mesa_drm_create.
     * A draw that names one of them all the same gets the usual checks
     * (ciuki_savage_draw: every vertex a draw names, in this buffer's
     * walk) on the client's own stale or zero bytes. */
    unsigned char *vb=!e && b->vb_size ? m->vertex_keep : NULL;
    uint32_t skip=m->vertex_request;
    m->vertex_request=0;
    if (skip>b->vb_size || (skip&3u)) skip=0;
    if (!e && vb) {
        e=stage_read(m,vb+skip,(const unsigned char *)b->vb_addr+skip,b->vb_size-skip);
        if (!e) { m->stats.vertex_bytes+=b->vb_size; m->stats.vertex_skipped+=skip; }
        else (void)refuse(m,"stage_read","vertices: %u bytes after a prefix of %u unreadable",b->vb_size-skip,skip);
    }
    void *box=!e && b->nbox ? mesa_drm_tmp_alloc(m,b->nbox,sizeof(struct drm_clip_rect)) : NULL;
    if (!e && b->nbox && !box) { e=-ENOMEM; (void)refuse(m,"stage_memory","no room for %u boxes",b->nbox); }
    if (!e) {
        e=stage_read(m,box,b->box_addr,b->nbox*(uint32_t)sizeof(struct drm_clip_rect));
        if (e) (void)refuse(m,"stage_read","boxes: %u unreadable",b->nbox);
    }
    if (e) return e;
    if (b->size) b->cmd_addr=cmd;
    if (b->vb_size) b->vb_addr=(void *)vb;
    if (b->nbox) b->box_addr=box;
    return 0;
}
int mesa_drm_ioctl(struct mesa_drm *m,unsigned command,void *data,size_t bytes) {
    if(!m || !data) return -EINVAL;
    refusal_begin(m);
    /* A transport failure ended the client's command stream (file header). */
    if(m->failed) {
        (void)refuse(m,"client_failed","an earlier control of this client lost words in the transport");
        refusal_end(m,command,-EIO,0); return -EIO;
    }
    int e=0;
    drm_savage_cmdbuf_t captured={0};
    m->capture_frame=false;
    m->bci_count=m->temp_used=m->submitted=m->open=m->transport=m->draws=0; m->error=0;
    dma_target(m);   /* fx-q3net2: the faked buffer is empty between controls */
    struct drm_device device={.dev_private=&m->upstream}; struct drm_file file={0};
    switch(command) {
    case DRM_SAVAGE_BCI_INIT: {
        if(bytes!=sizeof(drm_savage_init_t)) { e=refuse(m,"init_argument","%u bytes",(unsigned)bytes); break; }
        const drm_savage_init_t *i=data;
        if(i->func==SAVAGE_CLEANUP_BCI) { m->initialized=0; break; }
        if(i->func!=SAVAGE_INIT_BCI || i->dma_type!=(m->config.agp_texture_bytes ? SAVAGE_DMA_AGP : 0u) ||
            i->cob_size || i->cmd_dma_offset || i->buffers_offset ||
            i->agp_textures_offset!=m->config.agp_texture || i->status_offset ||
            i->front_offset!=m->config.front || i->back_offset!=m->config.back ||
            i->depth_offset!=m->config.depth || i->fb_bpp!=m->config.color_bits ||
            i->depth_bpp!=m->upstream.depth_bpp || i->front_pitch!=m->config.color_pitch ||
            i->back_pitch!=m->config.color_pitch || i->depth_pitch!=m->config.depth_pitch ||
            i->texture_offset!=m->config.texture || i->texture_size!=m->config.texture_bytes)
            e=refuse(m,"init_layout","func %u: a field differs from the client's layout",(unsigned)i->func);
        else m->initialized=1;
        break;
    }
    case DRM_SAVAGE_BCI_CMDBUF: {
        if(!m->initialized) { e=refuse(m,"not_initialized","command buffer before DRM_SAVAGE_BCI_INIT"); break; }
        if(bytes!=sizeof(drm_savage_cmdbuf_t)) { e=refuse(m,"cmdbuf_argument","%u bytes",(unsigned)bytes); break; }
        drm_savage_cmdbuf_t b=*(const drm_savage_cmdbuf_t *)data;
        e=stage_copy(m,&b);
        if(!e) e=buffer_checks(m,&b);
        if(!e) captured=b;
        m->temp_used=0; /* upstream's copies take the staged slots */
        /* CPU barriers or periodic retirement may return the engine to 2D
         * between controls. Without a retained-state epoch in this verifier,
         * conservatively invalidate its clip cache on every command buffer;
         * the original emitter then establishes both registers again. */
        forget_scissor(&m->upstream);
        if(!e) {
            m->cmd_base=b.cmd_addr;   /* (the staged copy upstream walks) */
            e=savage_bci_cmdbuf(&device,&b,&file);
        }
        break;
    }
    case DRM_SAVAGE_BCI_EVENT_EMIT:
        if(!m->initialized || bytes!=sizeof(drm_savage_event_emit_t) || (((drm_savage_event_emit_t *)data)->flags&~3u)) e=-EINVAL;
        else {
            if (m->upstream.event_wrap==65535u && m->upstream.event_counter==65535u) { e=-ENOSPC; break; }
            if (m->host.wait && m->event_count==64) {
                e=wait_logical(m,m->events[m->event_head].count);
                if (e) break;
            }
            e=savage_bci_event_emit(&device,data,&file);
            /* The owner fences every PIO window with its own physical tag.
             * Snapshot that tail, preserving the original logical wrap.
             * A logical tag must never overwrite the physical namespace. */
            m->bci_count=0;
            if (!e && m->host.tail) {
                unsigned at=(m->event_head+m->event_count)%64;
                m->events[at].count=((drm_savage_event_emit_t *)data)->count;
                m->events[at].ticket=m->host.tail(m->host.ctx); m->event_count++;
            }
        }
        break;
    case DRM_SAVAGE_BCI_EVENT_WAIT:
        if(!m->initialized || bytes!=sizeof(drm_savage_event_wait_t) ||
            (((drm_savage_event_wait_t *)data)->flags&~3u) ||
            !((drm_savage_event_wait_t *)data)->count ||
            !(((drm_savage_event_wait_t *)data)->count&65535u)) e=-EINVAL;
        else if (m->host.wait) e=wait_logical(m,((drm_savage_event_wait_t *)data)->count);
        else if (((drm_savage_event_wait_t *)data)->count>m->completed_event) e=-EINVAL;
        break;
    default: e=-EINVAL; break;
    }
    /* fx-q3cpu round 4: words upstream left in the faked buffer (a draw
     * refused by savage_dispatch_draw returns without DMA_FLUSH; Linux sends
     * them with its next flush) and a continued stream are flushed and
     * fenced now, so every ioctl ends with its words on the engine behind
     * one fence. */
    fake_flush(&m->upstream,1);
    if(m->texture_pending_count) {
        uint64_t ticket=m->host.tail(m->host.ctx);
        for(unsigned i=0;i<m->texture_pending_count;i++)
            m->texture_age[m->texture_pending[i]]=ticket;
        m->texture_pending_count=0;
    }
    if(!e && m->error) e=-(int)m->error;
    /* Every emitted word went through the fake DMA; a direct BCI word
     * (other than the event's, dropped above) has no place to go. */
    if(!e && m->bci_count) e=refuse(m,"bci_words","%u direct BCI words, first %08x",m->bci_count,m->bci[0]);
    if(!e && m->transport) e=-(int)m->transport;
    refusal_end(m,command,e,m->submitted);
    if(e) {
        /* As Linux: the prefix upstream emitted is on the engine and the
         * client goes on. A transport failure lost words upstream emitted:
         * the client is refused from now on. */
        if(m->transport) m->failed=1;
        if(m->submitted) m->stats.partial++;
        m->stats.rejected++; m->stats.words+=m->submitted; m->stats.draws+=m->draws;
        memset(m->pages,0,sizeof(m->pages)); m->upstream.current_dma_page=m->upstream.first_dma_page=0;
    } else {
        if (!m->host.wait) m->completed_event=(m->upstream.event_wrap<<16)|m->upstream.event_counter;
        m->stats.submissions++; m->stats.words+=m->submitted; m->stats.draws+=m->draws;
    }
    if (!e && command==DRM_SAVAGE_BCI_CMDBUF && m->capture) {
        const uint32_t h[]={captured.size*8,captured.vb_size,captured.vb_stride,captured.nbox};
        m->capture(m->capture_ctx,h,captured.cmd_addr,captured.vb_addr,captured.box_addr,m->capture_frame);
    }
    return e;
}
void mesa_drm_set_capture(struct mesa_drm *m,mesa_drm_capture_fn fn,void *ctx)
{ m->capture=fn; m->capture_ctx=ctx; }
void mesa_drm_get_stats(const struct mesa_drm *m,struct mesa_drm_stats *s) { *s=m->stats; }
void mesa_drm_set_plane_pending(struct mesa_drm *m,int (*pending)(void *,unsigned)) { if(m) m->plane_pending=pending; }
/* fx-q3net2: taken at the next control's start (dma_target). */
void mesa_drm_set_dma_buffer(struct mesa_drm *m,uint32_t *(*buffer)(void *)) { if(m) m->dma_buffer=buffer; }

int mesa_drm_start(struct mesa_drm *m)
{
    const struct mesa_drm_config *c=&m->config;
    drm_savage_init_t i={.func=SAVAGE_INIT_BCI,.fb_bpp=c->color_bits,
        .front_offset=c->front,.back_offset=c->back,.depth_offset=c->depth,
        .front_pitch=c->color_pitch,.back_pitch=c->color_pitch,.depth_pitch=c->depth_pitch,
        .depth_bpp=c->depth_bits==16?16:32,.texture_offset=c->texture,.texture_size=c->texture_bytes,
        .agp_textures_offset=c->agp_texture,.dma_type=c->agp_texture_bytes ? SAVAGE_DMA_AGP : 0u};
    return mesa_drm_ioctl(m,DRM_SAVAGE_BCI_INIT,&i,sizeof(i));
}

/* fx-hlstep: a control the wire layer refuses before mesa_drm_ioctl. */
static int wire_refuse(struct mesa_drm *m,unsigned command,const char *site,const char *fmt,...) __attribute__((format(printf,4,5)));
static int wire_refuse(struct mesa_drm *m,unsigned command,const char *site,const char *fmt,...)
{
    if(!m) return -EINVAL;
    refusal_begin(m);
    va_list ap; va_start(ap,fmt); refusal_note(m,site,0,fmt,ap); va_end(ap);
    refusal_end(m,command,-EINVAL,0);
    return -EINVAL;
}
int mesa_drm_wire_control(struct mesa_drm *m,unsigned command,unsigned flags,void *data,uint32_t bytes,uint32_t *event)
{
    if(command==DRM_SAVAGE_BCI_INIT) {
        if(bytes || flags!=SAVAGE_INIT_BCI) return wire_refuse(m,command,"wire_init","bytes %u flags %u",bytes,flags);
        return mesa_drm_start(m);
    }
    if(command==DRM_SAVAGE_BCI_CMDBUF) {
        if(bytes<sizeof(struct ciuki_drm_cmdbuf) || flags) return wire_refuse(m,command,"wire_record","bytes %u flags %u",bytes,flags);
        const struct ciuki_drm_cmdbuf *h=data;
        uint64_t total=sizeof(*h)+(uint64_t)h->command_bytes+h->vertex_bytes+(uint64_t)h->box_count*8;
        if(total!=bytes || (h->command_bytes&7u) || (h->vertex_bytes&3u) || h->box_count>CM_BOXES)
            return wire_refuse(m,command,"wire_record","record of %u bytes: command_bytes %u vertex_bytes %u boxes %u",bytes,
                h->command_bytes,h->vertex_bytes,h->box_count);
        unsigned char *p=(unsigned char *)data+sizeof(*h);
        drm_savage_cmdbuf_t b={.cmd_addr=(void *)p,.size=h->command_bytes/8,
            .vb_addr=(void *)(p+h->command_bytes),.vb_size=h->vertex_bytes,.vb_stride=h->vertex_stride,
            .box_addr=(void *)(p+h->command_bytes+h->vertex_bytes),.nbox=h->box_count};
        return mesa_drm_ioctl(m,command,&b,sizeof(b));
    }
    if(command==DRM_SAVAGE_BCI_EVENT_EMIT || command==DRM_SAVAGE_BCI_EVENT_WAIT) {
        if(bytes) return wire_refuse(m,command,"wire_event","bytes %u",bytes);
        drm_savage_event_emit_t e={.count=*event,.flags=flags};
        int error=mesa_drm_ioctl(m,command,&e,sizeof(e));
        if(!error) *event=e.count;
        return error;
    }
    return wire_refuse(m,command,"wire_command","unknown command, flags %u bytes %u",flags,bytes);
}

/* fx-q3cpu round 3: CONTROL_REF. A command buffer names its three ranges
 * in the caller's memory; read() copies each once, as Linux copy_from_user
 * (stage_copy). The other commands carry no buffer. */
int mesa_drm_wire_control_ref(struct mesa_drm *m,unsigned command,unsigned flags,
    const struct ciuki_drm_cmdbuf_ref *r,int (*read)(void *,void *,uintptr_t,uint32_t),void *ctx,uint32_t *event)
{
    if(command!=DRM_SAVAGE_BCI_CMDBUF) return r ? -EINVAL : mesa_drm_wire_control(m,command,flags,NULL,0,event);
    /* fx-q3cpu2 round 2: a command buffer's flags are its skipped vertex
     * prefix in bytes (abi.h CIUKI_DRM_CONTROL_REF). */
    if(!r || !read) return wire_refuse(m,command,"wire_ref","no record or reader");
    if((flags&3u) || flags>r->vertex_bytes || (r->command_bytes&7u) || (r->vertex_bytes&3u) || r->box_count>CM_BOXES ||
        r->command_bytes>CM_COMMAND_BYTES || r->vertex_bytes>CM_VERTEX_BYTES ||
        (r->command_bytes && !r->command_address) || (r->vertex_bytes && !r->vertex_address) ||
        (r->box_count && !r->box_address))
        return wire_refuse(m,command,"wire_ref","prefix %u command_bytes %u@%08x vertex_bytes %u@%08x stride %u boxes %u@%08x",flags,
            r->command_bytes,r->command_address,r->vertex_bytes,r->vertex_address,r->vertex_stride,r->box_count,r->box_address);
    drm_savage_cmdbuf_t b={.cmd_addr=(void *)(uintptr_t)r->command_address,.size=r->command_bytes/8,
        .vb_addr=(void *)(uintptr_t)r->vertex_address,.vb_size=r->vertex_bytes,.vb_stride=r->vertex_stride,
        .box_addr=(void *)(uintptr_t)r->box_address,.nbox=r->box_count};
    m->read=read; m->read_ctx=ctx; m->vertex_request=flags;
    int e=mesa_drm_ioctl(m,command,&b,sizeof(b));
    m->read=NULL; m->read_ctx=NULL;
    return e;
}
