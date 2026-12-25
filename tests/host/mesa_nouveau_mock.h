/* SPDX-License-Identifier: MIT
 * fx-mesanv host stand-in for the kernel's nouveau DRM 0.0.16 (Linux v3.3
 * drivers/gpu/drm/nouveau). It is a test oracle, not a port: it answers the
 * copied records as Linux v3.3 does (nouveau_state.c getparam,
 * nouveau_channel.c fifo_alloc, nouveau_object.c grobj/notifier/gpuobj,
 * nouveau_gem.c new/info/pushbuf/cpu_prep, drm_gem.c flink/open/close),
 * admits exactly the object classes Linux v3.3 registers for the chipset
 * (nv04_graph.c, nv10_graph.c, nv20_graph.c *_graph_create), applies
 * relocations as nouveau_gem_pushbuf_reloc_apply and decodes every pushed
 * range as the PFIFO DMA fetcher does (method headers, subchannel binds,
 * the jump/return suffix). Nothing here is linked into CiukiOS. */
#ifndef MESA_NOUVEAU_MOCK_H
#define MESA_NOUVEAU_MOCK_H
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "drm.h"
#include "nouveau_drm.h"
#include "sdk/mesa/drivers/nouveau/wire.h"
#define NVM_BOS 512
/* Every refusal names its line on stderr (the kernel would log it). */
#define NVM_FAIL(e) (fprintf(stderr,"nouveau stand-in: %s refused at line %d\n",#e,__LINE__),(e))
#define NVM_OBJECTS 64
#include "nouveau_raster_types.h"
struct nvm_bo { uint32_t handle,size,domain,offset,name; int live; unsigned char *data; };
struct nvm_object { uint32_t handle,grclass; int live; struct nvgm_object raster; };
/* Linux v3.3: one RAMHT (object namespace), ring and subchannel state per
 * channel; NV04 has 16 FIFO channels, NV10-NV2x 32 (nouveau_state.c). */
#define NVM_CHANNELS 4
struct nvm_channel {
    int live;
    struct nvm_object objects[NVM_OBJECTS];
    uint32_t notifier_next,suffix0,suffix1,ring_cur,subc_class[8],subc_handle[8],fb_dma,gart_dma;
};
struct nouveau_mock {
    uint32_t chipset,device;
    uint32_t vram_next,gart_next;
    struct nvm_bo bos[NVM_BOS];
    uint32_t next_handle;
    struct nvm_channel channels[NVM_CHANNELS];
    unsigned channels_live,channels_opened;
    /* statistics */
    unsigned pushbufs,pushes,methods,draws,binds,relocs,swaps,bo_writes,bo_reads,cpu_preps,refused,moves;
    unsigned class_methods[0x600];
    uint64_t write_bytes,read_bytes;
    int sw_methods; /* NV04 methods the Linux PGRAPH IRQ handler emulates (NVOBJ_MTHD) */
    struct nvm_channel *raster_channel;
    int raster_enabled,drop_triangles,smear_triangles;
    unsigned raster_errors,triangles,fragments;
    /* fx-d3dbeta round 2: the colour surface the 3D engine was last given
     * (NV04_CONTEXT_SURFACES_3D_OFFSET_COLOR 0x30c, NV10/NV20_3D_COLOR_OFFSET
     * 0x210 of the Mesa 7.11.2 *_3d.xml.h headers), as decoded. */
    uint32_t color_offset;unsigned color_offsets;
};
static const uint16_t nvm_nv04_classes[]={0x0012,0x0017,0x0018,0x0019,0x001c,0x001d,0x001e,0x001f,0x0021,0x0030,
    0x0036,0x0037,0x0038,0x0039,0x0042,0x0043,0x0044,0x0048,0x004a,0x004b,0x0052,0x0053,0x0054,0x0055,0x0057,
    0x0058,0x0059,0x005a,0x005b,0x005c,0x005d,0x005e,0x005f,0x0060,0x0061,0x0064,0x0065,0x0066,0x0072,0x0076,
    0x0077,0x506e};
static const uint16_t nvm_nv10_classes[]={0x506e,0x0030,0x0039,0x004a,0x005f,0x009f,0x008a,0x0089,0x0062,0x0043,
    0x0012,0x0072,0x0019,0x0044,0x0052,0x0093,0x0094,0x0095};
static const uint16_t nvm_nv20_classes[]={0x506e,0x0030,0x0039,0x004a,0x009f,0x008a,0x0089,0x0062,0x0043,0x0012,
    0x0072,0x0019,0x0044,0x009e,0x0096};
static int nvm_class_valid(const struct nouveau_mock *m,uint32_t c) {
    const uint16_t *list;unsigned n;
    switch(m->chipset&0xf0) {
    case 0x00: list=nvm_nv04_classes;n=sizeof(nvm_nv04_classes)/2;break;
    case 0x10: list=nvm_nv10_classes;n=sizeof(nvm_nv10_classes)/2;
        if(c==(m->chipset<=0x10?0x56u:(m->chipset<0x17 || m->chipset==0x1a)?0x96u:0x99u)) return 1;
        break;
    case 0x20: list=nvm_nv20_classes;n=sizeof(nvm_nv20_classes)/2;
        if(c==(m->chipset<0x25?0x97u:0x597u)) return 1;
        break;
    default: return 0;
    }
    for(unsigned i=0;i<n;i++) if(list[i]==c) return 1;
    return 0;
}
static struct nvm_bo *nvm_bo(struct nouveau_mock *m,uint32_t handle) {
    for(unsigned i=0;i<NVM_BOS;i++) if(m->bos[i].live && m->bos[i].handle==handle) return &m->bos[i];
    return NULL;
}
static struct nvm_bo *nvm_new(struct nouveau_mock *m,uint32_t size,uint32_t domain) {
    for(unsigned i=0;i<NVM_BOS;i++) if(!m->bos[i].live) {
        struct nvm_bo *b=&m->bos[i];
        size=(size+4095u)&~4095u;
        *b=(struct nvm_bo){.handle=++m->next_handle,.size=size,.live=1,.data=calloc(1,size)};
        assert(b->data);
        if(domain&NOUVEAU_GEM_DOMAIN_VRAM) { b->domain=NOUVEAU_GEM_DOMAIN_VRAM;b->offset=m->vram_next;m->vram_next+=size; }
        else { b->domain=NOUVEAU_GEM_DOMAIN_GART;b->offset=m->gart_next;m->gart_next+=size; }
        return b;
    }
    return NULL;
}
static void nvm_info(const struct nvm_bo *b,struct drm_nouveau_gem_info *i) {
    i->handle=b->handle;i->size=b->size;i->domain=b->domain;i->offset=b->offset;
    i->map_handle=(uint64_t)b->handle<<16;i->tile_mode=0;i->tile_flags=0;
}
static struct nvm_channel *nvm_channel(struct nouveau_mock *m,int id) {
    return id>=0 && id<NVM_CHANNELS && m->channels[id].live?&m->channels[id]:NULL;
}
static struct nvm_object *nvm_object(struct nvm_channel *ch,uint32_t handle) {
    for(unsigned i=0;i<NVM_OBJECTS;i++) if(ch->objects[i].live && ch->objects[i].handle==handle) return &ch->objects[i];
    return NULL;
}
static int nvm_add_object(struct nvm_channel *ch,uint32_t handle,uint32_t grclass) {
    if(handle==~0u) return NVM_FAIL(-EINVAL);
    if(nvm_object(ch,handle)) return NVM_FAIL(-EEXIST);
    for(unsigned i=0;i<NVM_OBJECTS;i++) if(!ch->objects[i].live) {
        ch->objects[i]=(struct nvm_object){.handle=handle,.grclass=grclass,.live=1,.raster={.grclass=grclass}};return 0;
    }
    return NVM_FAIL(-ENOMEM);
}
static void nvm_init(struct nouveau_mock *m,uint32_t chipset,uint32_t device,uint32_t width,uint32_t height,unsigned cpp,unsigned zcpp) {
    memset(m,0,sizeof(*m));m->chipset=chipset;m->device=device;m->vram_next=0x100000;m->gart_next=0x10000;
    /* The three DRI2 buffers the kernel creates at OPEN (wire.h names). */
    uint32_t pitch=(width*cpp+63u)&~63u,zpitch=(width*zcpp+63u)&~63u;
    struct nvm_bo *f=nvm_new(m,pitch*height,NOUVEAU_GEM_DOMAIN_VRAM),*b=nvm_new(m,pitch*height,NOUVEAU_GEM_DOMAIN_VRAM),
        *z=nvm_new(m,zpitch*height,NOUVEAU_GEM_DOMAIN_VRAM);
    f->name=CM_NOUVEAU_NAME_FRONT;b->name=CM_NOUVEAU_NAME_BACK;z->name=CM_NOUVEAU_NAME_DEPTH;
}
static void nvm_free(struct nouveau_mock *m) { for(unsigned i=0;i<NVM_BOS;i++) if(m->bos[i].live) free(m->bos[i].data); }
static struct nvgm_object *nvm_raster_object(struct nouveau_mock *m,uint32_t handle) {
    struct nvm_object *o=nvm_object(m->raster_channel,handle);
    assert(o);return &o->raster;
}
static uint8_t *nvm_raster_dma(struct nouveau_mock *m,uint32_t handle,uint32_t at,uint32_t bytes) {
    struct nvm_channel *ch=m->raster_channel;
    uint32_t domain=handle==ch->fb_dma ? NOUVEAU_GEM_DOMAIN_VRAM :
                    handle==ch->gart_dma ? NOUVEAU_GEM_DOMAIN_GART : 0;
    for(unsigned i=0;i<NVM_BOS;i++) {
        struct nvm_bo *b=&m->bos[i];
        if(b->live && b->domain==domain && at>=b->offset && bytes<=b->size && at-b->offset<=b->size-bytes)
            return b->data+at-b->offset;
    }
    return NULL;
}
#define NV_RASTER_GPU struct nouveau_mock
#define NV_RASTER_OBJECT nvm_raster_object
#define NV_RASTER_DMA nvm_raster_dma
#include "nouveau_raster_model.h"
#undef NV_RASTER_GPU
#undef NV_RASTER_OBJECT
#undef NV_RASTER_DMA
/* Linux v3.3 nouveau_gem_pushbuf_reloc_apply. */
static int nvm_reloc(struct nouveau_mock *m,const struct drm_nouveau_gem_pushbuf_reloc *r,
                     const struct drm_nouveau_gem_pushbuf_bo *list,uint32_t n) {
    if(r->bo_index>=n || r->reloc_bo_index>=n) { fprintf(stderr,"reloc bo_index %u reloc_bo_index %u of %u buffers\n",r->bo_index,r->reloc_bo_index,n);return NVM_FAIL(-EINVAL); }
    struct nvm_bo *target=nvm_bo(m,list[r->bo_index].handle),*nvbo=nvm_bo(m,list[r->reloc_bo_index].handle);
    if(!target || !nvbo) return NVM_FAIL(-ENOENT);
    if(list[r->bo_index].presumed.valid) return 0;
    if(r->reloc_bo_offset+4>nvbo->size) return NVM_FAIL(-EINVAL);
    uint32_t data;
    if(r->flags&NOUVEAU_GEM_RELOC_LOW) data=list[r->bo_index].presumed.offset+r->data;
    else if(r->flags&NOUVEAU_GEM_RELOC_HIGH) data=(uint32_t)((list[r->bo_index].presumed.offset+r->data)>>32);
    else data=r->data;
    if(r->flags&NOUVEAU_GEM_RELOC_OR) data|=list[r->bo_index].presumed.domain&NOUVEAU_GEM_DOMAIN_GART?r->tor:r->vor;
    memcpy(nvbo->data+r->reloc_bo_offset,&data,4);m->relocs++;
    return 0;
}
static int nvm_decode(struct nouveau_mock *m,struct nvm_channel *ch,const struct nvm_bo *b,uint64_t offset,uint64_t length) {
    if(length<8 || (length&3) || (offset&3) || offset+length>b->size) return NVM_FAIL(-EINVAL);
    const uint32_t *w=(const uint32_t *)(b->data+offset);uint32_t n=(uint32_t)(length/4);
    /* libdrm appends the suffix the previous GEM_PUSHBUF returned. */
    if(w[n-2]!=ch->suffix0 || w[n-1]!=ch->suffix1) return NVM_FAIL(-EPROTO);
    for(uint32_t i=0;i<n-2;) {
        uint32_t h=w[i++];
        if((h&0xe0030003u)!=0 && (h&0xe0030003u)!=0x40000000u) return NVM_FAIL(-EPROTO); /* jump/call/return mid-range */
        uint32_t count=(h>>18)&0x7ff,subc=(h>>13)&7,mthd=h&0x1ffc,inc=!(h&0x40000000u);
        if(i+count>n-2) return NVM_FAIL(-EPROTO);
        for(uint32_t k=0;k<count;k++,i++) {
            uint32_t mt=inc?mthd+4*k:mthd,data=w[i];
            m->methods++;
            if(mt==0) {
                struct nvm_object *o=nvm_object(ch,data);
                if(!o) return NVM_FAIL(-ENOENT);
                ch->subc_class[subc]=o->grclass;ch->subc_handle[subc]=data;m->binds++;continue;
            }
            uint32_t c=ch->subc_class[subc];
            if(!c) return NVM_FAIL(-EPROTO); /* method on an unbound subchannel */
            if(mt>=0x180 && mt<0x200) { if(data && !nvm_object(ch,data)) return NVM_FAIL(-ENOENT); }
            m->class_methods[c<0x600?c:0x5ff]++;
            if(((c==0x53 || c==0x93) && mt==0x30c) ||
               ((c==0x56 || c==0x96 || c==0x99 || c==0x97 || c==0x597) && mt==0x210)) { m->color_offset=data;m->color_offsets++; }
            if(c==0x54 && mt>=0x600 && mt<0x640) m->draws++;
            if(c==0x55 && mt>=0x540 && mt<0x600) m->draws++;
            if((c==0x56 || c==0x96 || c==0x99) && (mt==0x0dfc || mt==0x13fc) && data) m->draws++; /* VERTEX_ and VTXBUF_BEGIN_END */
            if((c==0x97 || c==0x597) && mt==0x17fc && data) m->draws++;
            if((m->chipset&0xf0)==0 && (c==0x4a || c==0x5f || c==0x60 || c==0x61 || c==0x1f || c==0x21 || c==0x4b) &&
               ((mt>=0x184 && mt<=0x1a0) || mt==0x2fc || mt==0x3e4)) m->sw_methods++;
            if(m->raster_enabled) {
                m->raster_channel=ch;
                struct nvgm_object *o=nvm_raster_object(m,ch->subc_handle[subc]);
                if(mt<0x2000) o->graph[mt/4]=data;
                if(mt>=0x180 && mt<0x1a0) o->dma[(mt-0x180)/4]=data;
                nvgm_raster_method(m,o,mt,data);
            }
        }
    }
    return 0;
}
static int nvm_pushbuf(struct nouveau_mock *m,void *payload,uint32_t bytes) {
    if(bytes<sizeof(struct drm_nouveau_gem_pushbuf)) return NVM_FAIL(-EINVAL);
    struct drm_nouveau_gem_pushbuf *req=payload;
    struct nvm_channel *ch=nvm_channel(m,(int)req->channel);
    if(!ch || req->buffers || req->relocs || req->push) return NVM_FAIL(-EINVAL);
    req->vram_available=32u<<20;req->gart_available=16u<<20;
    if(req->nr_push>NOUVEAU_GEM_MAX_PUSH || req->nr_buffers>NOUVEAU_GEM_MAX_BUFFERS || req->nr_relocs>NOUVEAU_GEM_MAX_RELOCS) return NVM_FAIL(-EINVAL);
    uint64_t need=sizeof(*req)+(uint64_t)req->nr_buffers*40+(uint64_t)req->nr_relocs*28+(uint64_t)req->nr_push*24;
    if(need!=bytes) return NVM_FAIL(-EINVAL);
    struct drm_nouveau_gem_pushbuf_bo *list=(void *)(req+1);
    struct drm_nouveau_gem_pushbuf_push *push=(void *)(list+req->nr_buffers);
    struct drm_nouveau_gem_pushbuf_reloc *rel=(void *)(push+req->nr_push);
    if(req->nr_push) {
        for(uint32_t i=0;i<req->nr_buffers;i++) {
            struct nvm_bo *b=nvm_bo(m,list[i].handle);
            if(!b || !(list[i].valid_domains&b->domain)) return NVM_FAIL(-EINVAL);
            /* Every third submission moves the client's buffers that are not
             * pushed ranges or DRI2 buffers (TTM eviction/validation), so the
             * relocations and libdrm's presumed-offset update run. */
            int source=0;
            for(uint32_t k=0;k<req->nr_push;k++) if(push[k].bo_index==i) source=1;
            if(m->pushbufs%3==2 && !source && !b->name) {
                if(b->domain==NOUVEAU_GEM_DOMAIN_VRAM) { b->offset=m->vram_next;m->vram_next+=b->size; }
                else { b->offset=m->gart_next;m->gart_next+=b->size; }
                m->moves++;
            }
            /* nouveau_gem_pushbuf_validate: a presumed offset that differs is corrected (relocs then apply). */
            if(list[i].presumed.offset!=b->offset || list[i].presumed.domain!=b->domain) {
                list[i].presumed.offset=b->offset;list[i].presumed.domain=b->domain;list[i].presumed.valid=0;
            } else list[i].presumed.valid=1;
        }
        for(uint32_t i=0;i<req->nr_relocs;i++) { int e=nvm_reloc(m,&rel[i],list,req->nr_buffers);if(e) return e; }
        for(uint32_t i=0;i<req->nr_push;i++) {
            if(push[i].bo_index>=req->nr_buffers) return NVM_FAIL(-EINVAL);
            int e=nvm_decode(m,ch,nvm_bo(m,list[push[i].bo_index].handle),push[i].offset,push[i].length);
            if(e) return e;
            m->pushes++;
            if(m->chipset<0x25) ch->ring_cur+=2+8; /* NOUVEAU_DMA_SKIPS */
        }
        m->pushbufs++;
    }
    /* out_next: the suffix for the client's next ranges. */
    if(m->chipset>=0x25) { ch->suffix0=0x00020000u;ch->suffix1=0; }
    else { ch->suffix0=0x20000000u|(0x10000u*(unsigned)(ch-m->channels+1)+((ch->ring_cur+2)<<2));ch->suffix1=0; }
    req->suffix0=ch->suffix0;req->suffix1=ch->suffix1;
    return 0;
}
/* cm_display.ioctl: one copied record (sdk/mesa/drivers/nouveau/wire.h). */
static int nouveau_mock_ioctl(void *opaque,unsigned command,void *data,size_t bytes) {
    struct nouveau_mock *m=opaque;
    if(!data || bytes<sizeof(struct cm_nouveau_wire)) return NVM_FAIL(-EINVAL);
    struct cm_nouveau_wire *w=data;
    if(w->version!=CM_NOUVEAU_WIRE_VERSION || w->command!=command || w->bytes!=bytes-sizeof(*w)) return NVM_FAIL(-EINVAL);
    void *p=w+1;uint32_t n=w->bytes;
    switch(command) {
    case CM_NOUVEAU_ADMISSION:
        return n==sizeof(int32_t) ? 0 : -EINVAL;
    case DRM_NOUVEAU_GETPARAM: {
        if(n!=sizeof(struct drm_nouveau_getparam)) return NVM_FAIL(-EINVAL);
        struct drm_nouveau_getparam *g=p;
        switch(g->param) {
        case NOUVEAU_GETPARAM_CHIPSET_ID: g->value=m->chipset;return 0;
        case NOUVEAU_GETPARAM_PCI_VENDOR: g->value=0x10de;return 0;
        case NOUVEAU_GETPARAM_PCI_DEVICE: g->value=m->device;return 0;
        case NOUVEAU_GETPARAM_FB_SIZE: g->value=32u<<20;return 0;
        case NOUVEAU_GETPARAM_AGP_SIZE: g->value=16u<<20;return 0;
        case NOUVEAU_GETPARAM_VM_VRAM_BASE: g->value=0;return 0;
        case NOUVEAU_GETPARAM_HAS_BO_USAGE: case NOUVEAU_GETPARAM_HAS_PAGEFLIP: g->value=1;return 0;
        default: return NVM_FAIL(-EINVAL);
        }
    }
    case DRM_NOUVEAU_CHANNEL_ALLOC: {
        if(n!=sizeof(struct drm_nouveau_channel_alloc)) return NVM_FAIL(-EINVAL);
        struct drm_nouveau_channel_alloc *a=p;
        if(a->fb_ctxdma_handle==~0u || a->tt_ctxdma_handle==~0u) return NVM_FAIL(-EINVAL);
        int id=0;while(id<NVM_CHANNELS && m->channels[id].live) id++;
        if(id==NVM_CHANNELS) return NVM_FAIL(-ENOSPC);
        struct nvm_channel *ch=&m->channels[id];
        memset(ch,0,sizeof(*ch));ch->live=1;
        ch->fb_dma=a->fb_ctxdma_handle;ch->gart_dma=a->tt_ctxdma_handle;
        if(nvm_add_object(ch,a->fb_ctxdma_handle,0x3d) || nvm_add_object(ch,a->tt_ctxdma_handle,0x3d) ||
           nvm_add_object(ch,0x80000001u,0x39) || nvm_add_object(ch,0x8000000eu,0x506e)) { ch->live=0;return NVM_FAIL(-EINVAL); }
        struct nvm_bo *notifier=nvm_new(m,4096,NOUVEAU_GEM_DOMAIN_GART);
        if(!notifier) { ch->live=0;return NVM_FAIL(-ENOMEM); }
        m->channels_live++;m->channels_opened++;
        a->channel=id;a->pushbuf_domains=NOUVEAU_GEM_DOMAIN_GART; /* nouveau_vram_pushbuf=0 */
        a->subchan[0].handle=0x80000001u;a->subchan[0].grclass=0x0039; /* NvM2MF */
        a->subchan[1].handle=0x8000000eu;a->subchan[1].grclass=0x506e; /* NvSw */
        a->nr_subchan=2;a->notifier_handle=notifier->handle;
        ch->subc_class[0]=0x39;ch->subc_class[1]=0x506e;
        ch->subc_handle[0]=0x80000001u;ch->subc_handle[1]=0x8000000eu;return 0;
    }
    case DRM_NOUVEAU_CHANNEL_FREE: {
        struct nvm_channel *ch=n==sizeof(struct drm_nouveau_channel_free)?nvm_channel(m,((struct drm_nouveau_channel_free *)p)->channel):NULL;
        if(!ch) return NVM_FAIL(-EINVAL);
        ch->live=0;m->channels_live--;return 0;
    }
    case DRM_NOUVEAU_GROBJ_ALLOC: {
        struct drm_nouveau_grobj_alloc *g=p;struct nvm_channel *ch=n==sizeof(*g)?nvm_channel(m,g->channel):NULL;
        if(!ch) return NVM_FAIL(-EINVAL);
        if(!nvm_class_valid(m,(uint32_t)g->class)) { m->refused++;return NVM_FAIL(-EPERM); }
        return nvm_add_object(ch,g->handle,(uint32_t)g->class);
    }
    case DRM_NOUVEAU_NOTIFIEROBJ_ALLOC: {
        struct drm_nouveau_notifierobj_alloc *a=p;struct nvm_channel *ch=n==sizeof(*a)?nvm_channel(m,(int)a->channel):NULL;
        if(!ch || !a->size || ch->notifier_next+a->size>4096) return NVM_FAIL(-EINVAL);
        int e=nvm_add_object(ch,a->handle,0x3d);if(e) return e;
        a->offset=ch->notifier_next;ch->notifier_next+=(a->size+15u)&~15u;return 0;
    }
    case DRM_NOUVEAU_GPUOBJ_FREE: {
        struct drm_nouveau_gpuobj_free *f=p;struct nvm_channel *ch=n==sizeof(*f)?nvm_channel(m,f->channel):NULL;
        struct nvm_object *o=ch?nvm_object(ch,f->handle):NULL;
        if(!o) return NVM_FAIL(-ENOENT);
        o->live=0;return 0;
    }
    case DRM_NOUVEAU_GEM_NEW: {
        struct drm_nouveau_gem_new *r=p;
        if(n!=sizeof(*r) || !r->info.size || r->info.size>(16u<<20)) return NVM_FAIL(-EINVAL);
        if(r->info.tile_flags&NOUVEAU_GEM_TILE_LAYOUT_MASK) return NVM_FAIL(-EINVAL); /* nouveau_mem_flags_valid */
        struct nvm_bo *b=nvm_new(m,(uint32_t)r->info.size,r->info.domain);
        if(!b) return NVM_FAIL(-ENOMEM);
        nvm_info(b,&r->info);return 0;
    }
    case DRM_NOUVEAU_GEM_INFO: {
        struct drm_nouveau_gem_info *i=p;struct nvm_bo *b=n==sizeof(*i)?nvm_bo(m,i->handle):NULL;
        if(!b) return NVM_FAIL(-ENOENT);
        nvm_info(b,i);return 0;
    }
    case DRM_NOUVEAU_GEM_CPU_PREP: case DRM_NOUVEAU_GEM_CPU_FINI: {
        uint32_t handle=*(uint32_t *)p;
        if(n!=(command==DRM_NOUVEAU_GEM_CPU_PREP?sizeof(struct drm_nouveau_gem_cpu_prep):sizeof(struct drm_nouveau_gem_cpu_fini)) ||
           !nvm_bo(m,handle)) return NVM_FAIL(-ENOENT);
        if(command==DRM_NOUVEAU_GEM_CPU_PREP) m->cpu_preps++;
        return 0;
    }
    case DRM_NOUVEAU_GEM_PUSHBUF: return nvm_pushbuf(m,p,n);
    case CM_NOUVEAU_GEM_CLOSE: {
        struct drm_gem_close *c=p;struct nvm_bo *b=n==sizeof(*c)?nvm_bo(m,c->handle):NULL;
        if(!b) return NVM_FAIL(-EINVAL);
        if(!b->name) { free(b->data);b->live=0; }
        return 0;
    }
    case CM_NOUVEAU_GEM_FLINK: {
        struct drm_gem_flink *f=p;struct nvm_bo *b=n==sizeof(*f)?nvm_bo(m,f->handle):NULL;
        if(!b) return NVM_FAIL(-ENOENT);
        if(!b->name) b->name=0x100+b->handle;
        f->name=b->name;return 0;
    }
    case CM_NOUVEAU_GEM_OPEN: {
        struct drm_gem_open *o=p;if(n!=sizeof(*o)) return NVM_FAIL(-EINVAL);
        for(unsigned i=0;i<NVM_BOS;i++) if(m->bos[i].live && m->bos[i].name==o->name) {
            o->handle=m->bos[i].handle;o->size=m->bos[i].size;return 0;
        }
        return NVM_FAIL(-ENOENT);
    }
    case CM_NOUVEAU_BO_WRITE: case CM_NOUVEAU_BO_READ: {
        struct cm_nouveau_bo_range *r=p;
        if(n<sizeof(*r) || n-sizeof(*r)!=r->bytes || !r->bytes || r->bytes>CM_NOUVEAU_RANGE_BYTES) return NVM_FAIL(-EINVAL);
        struct nvm_bo *b=nvm_bo(m,r->handle);
        if(!b || r->offset>b->size || r->bytes>b->size-r->offset) return NVM_FAIL(-EINVAL);
        if(command==CM_NOUVEAU_BO_WRITE) { memcpy(b->data+r->offset,r+1,r->bytes);m->bo_writes++;m->write_bytes+=r->bytes; }
        else { memcpy(r+1,b->data+r->offset,r->bytes);m->bo_reads++;m->read_bytes+=r->bytes; }
        return 0;
    }
    case CM_NOUVEAU_SWAP: {
        struct nvm_bo *f=NULL,*b=NULL;
        for(unsigned i=0;i<NVM_BOS;i++) if(m->bos[i].live) {
            if(m->bos[i].name==CM_NOUVEAU_NAME_FRONT) f=&m->bos[i];
            if(m->bos[i].name==CM_NOUVEAU_NAME_BACK) b=&m->bos[i];
        }
        if(!f || !b || n!=sizeof(struct cm_nouveau_bo_range)) return NVM_FAIL(-EINVAL);
        memcpy(f->data,b->data,f->size);m->swaps++;return 0;
    }
    default: return NVM_FAIL(-EINVAL);
    }
}
/* fx-q3cpu round 5: the adapter (sdk/mesa/drivers/nouveau/nouveau.c) hands
 * its wire encoder a cm_nouveau_request (record with libdrm's own GEM_PUSHBUF
 * pointers, BO bytes apart). As cm_display.ioctl of a stand-in without the
 * encoder, this lays it out as the inline record wire.h describes (wire.c's
 * 64-bit form) and runs nouveau_mock_ioctl on it. */
static int nouveau_mock_request(void *opaque,unsigned command,void *data,size_t bytes) {
    if(!data || bytes!=sizeof(struct cm_nouveau_request)) return NVM_FAIL(-EINVAL);
    const struct cm_nouveau_request *r=data;
    struct cm_nouveau_wire *w=r->record;
    if(!w || w->command!=command) return NVM_FAIL(-EINVAL);
    size_t extra=0;
    struct drm_nouveau_gem_pushbuf *req=NULL;
    if(command==DRM_NOUVEAU_GEM_PUSHBUF && w->bytes==sizeof(*req)) {
        req=(void *)(w+1);
        extra=req->nr_buffers*sizeof(struct drm_nouveau_gem_pushbuf_bo)+req->nr_push*sizeof(struct drm_nouveau_gem_pushbuf_push)+
              req->nr_relocs*sizeof(struct drm_nouveau_gem_pushbuf_reloc);
    } else extra=r->data_bytes;
    size_t total=sizeof(*w)+w->bytes+extra;
    unsigned char *flat=calloc(1,total);if(!flat) return -ENOMEM;
    struct cm_nouveau_wire *h=(void *)flat;
    *h=*w;h->bytes=(uint32_t)(total-sizeof(*w));memcpy(h+1,w+1,w->bytes);
    unsigned char *at=flat+sizeof(*w)+w->bytes;
    size_t nb=0;
    if(req) {
        struct drm_nouveau_gem_pushbuf *copy=(void *)(h+1);
        nb=req->nr_buffers*sizeof(struct drm_nouveau_gem_pushbuf_bo);
        size_t np=req->nr_push*sizeof(struct drm_nouveau_gem_pushbuf_push);
        if(nb) memcpy(at,(const void *)(uintptr_t)req->buffers,nb);
        if(np) memcpy(at+nb,(const void *)(uintptr_t)req->push,np);
        if(extra-nb-np) memcpy(at+nb+np,(const void *)(uintptr_t)req->relocs,extra-nb-np);
        copy->buffers=copy->push=copy->relocs=0;
    } else if(command==CM_NOUVEAU_BO_WRITE && extra) memcpy(at,r->data,extra);
    int e=nouveau_mock_ioctl(opaque,command,flat,total);
    if(!e) {
        /* req aliases the caller's record: keep its pointers across the copy. */
        uint64_t buffers=req ? req->buffers : 0,push=req ? req->push : 0,relocs=req ? req->relocs : 0;
        memcpy(w+1,h+1,w->bytes);
        if(req) {
            req->buffers=buffers;req->push=push;req->relocs=relocs;
            if(nb) memcpy((void *)(uintptr_t)buffers,at,nb);
        } else if(command==CM_NOUVEAU_BO_READ && extra) memcpy(r->data,at,extra);
    }
    free(flat);
    return e;
}
#endif
