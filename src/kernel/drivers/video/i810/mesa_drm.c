/* SPDX-License-Identifier: MIT
 * Original Linux emitters behind a transactional copied-state verifier. */
#include <ciuki/kernel.h>
#include "mesa_drm.h"
#include "../../../../../sdk/mesa/drivers/i810/glx_wire.h"
#include "mesa_drm_port.h"
#include "../../../../../sdk/mesa/drivers/i810/wire.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "../../../../../third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810_3d_reg.h"
#pragma clang diagnostic pop
#define OUTPUT_WORDS 16384u
struct i810_mesa {
    struct i810_mesa_host host;
    struct i810_mesa_config config;
    drm_i810_private_t upstream;
    drm_i810_sarea_t state;
    struct drm_clip_rect clip;
    uint32_t output[OUTPUT_WORDS],flat[OUTPUT_WORDS];
    uint32_t vertices[1026];
    unsigned count,error,age;
};
static void i810_mesa_emit(struct i810_mesa *m,uint32_t word) {
    if(m->count<OUTPUT_WORDS)m->output[m->count++]=word;else m->error=1;
}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-parameter"
#include "../../../../../third_party/linux-dri1-drm/i810/i810_dma.c"
#pragma clang diagnostic pop
int i810_mesa_plan(struct i810_mesa_config *c) {
    if(!c || !c->width || !c->height || c->width>2048 || c->height>2048 ||
       (c->heap_first&4095u) || (c->heap_bytes&4095u) ||
       (uint64_t)c->heap_first+c->heap_bytes>32u*1024u*1024u) return -EINVAL;
    c->pitch=512;while(c->pitch<c->width*2)c->pitch*=2;
    uint32_t plane=(c->pitch*c->height+4095u)&~4095u;
    uint64_t needed=(uint64_t)plane*3+8*4096u+65536u;
    if(needed>c->heap_bytes)return -ENOSPC;
    c->front=c->heap_first+4096;c->back=c->front+plane+8192;c->depth=c->back+plane+8192;
    c->texture=c->depth+plane+8192;
    c->texture_bytes=(c->heap_first+c->heap_bytes-c->texture-4096u)&~65535u;
    if(c->texture_bytes<65536)return -ENOSPC;
    return 0;
}
struct i810_mesa *i810_mesa_create(const struct i810_mesa_host *host,const struct i810_mesa_config *config) {
    if(!host || !host->alloc || !host->free || !host->submit || !config)return NULL;
    struct i810_mesa_config c=*config;
    if(i810_mesa_plan(&c) || memcmp(&c,config,sizeof(c)))return NULL;
    struct i810_mesa *m=host->alloc(host->ctx,sizeof(*m));if(!m)return NULL;
    memset(m,0,sizeof(*m));m->host=*host;m->config=c;
    m->clip=(struct drm_clip_rect){0,0,c.width,c.height};
    drm_i810_private_t *p=&m->upstream;p->port=m;p->sarea_priv=&m->state;
    unsigned bits=c.pitch==512?0:c.pitch==1024?1:c.pitch==2048?2:3;
    p->front_di1=c.front|bits;p->back_di1=c.back|bits;p->zi1=c.depth|bits;
    p->front_offset=c.front;p->back_offset=c.back;p->depth_offset=c.depth;
    p->w=c.width;p->h=c.height;p->pitch=c.pitch;
    return m;
}
void i810_mesa_destroy(struct i810_mesa *m) { if(m)m->host.free(m->host.ctx,m); }
static int clips_valid(const struct i810_mesa *m,const drm_i810_sarea_t *s) {
    if(s->nbox>I810_NR_SAREA_CLIPRECTS)return 0;
    for(unsigned i=0;i<s->nbox;i++) {
        const struct drm_clip_rect *b=&s->boxes[i];
        if(b->x1>=b->x2 || b->y1>=b->y2 || b->x2>m->config.width || b->y2>m->config.height)return 0;
    }
    return !s->pf_enabled && !s->pf_active && !s->pf_current_page;
}
static int texture_valid(const struct i810_mesa *m,unsigned unit) {
    const uint32_t *t=m->state.TexState[unit];
    if(t[0]!=GFX_OP_MAP_INFO || ((t[1]>>28)&15)!=unit ||
       (t[1] & (MI1_ENABLE_FENCE_REGS|MI1_TILED_SURFACE|MI1_VERT_STRIDE_1|MI1_VERT_OFFSET_1)) ||
       (((t[1]>>24)&7)>2 && ((t[1]>>24)&7)!=5) || (t[1]&15)>9 || (t[3]&15))return 0;
    unsigned w,h;
    if(t[2]&0x80000000u) {
        if((t[2]&~0x800f000fu) || (t[2]&15)>11 || ((t[2]>>16)&15)>11)return 0;
        w=1u<<(t[2]&15);h=1u<<((t[2]>>16)&15);
    } else {
        if(t[2]&~0x01ff01ffu)return 0;w=(t[2]&511)+1;h=((t[2]>>16)&511)+1;
    }
    unsigned pitch=8u<<(t[1]&15),levels=(t[6]&15)+1,rows=0;
    unsigned bpp=((t[1]>>24)&7)<2?1:2,max_levels=1,edge=w>h?w:h;
    while(edge>1){edge/=2;max_levels++;}
    if(w*bpp>pitch || levels>max_levels || ((t[6]>>5)&255u)>(levels-1)*16u)return 0;
    for(unsigned i=0;i<levels;i++){rows+=h;h=h>1?h/2:1;}
    uint64_t bytes=(uint64_t)pitch*rows;
    if(t[3]<m->config.texture || (uint64_t)t[3]+bytes>(uint64_t)m->config.texture+m->config.texture_bytes)return 0;
    const uint32_t op[4]={GFX_OP_MAP_FILTER,GFX_OP_MAP_LOD_CTL,GFX_OP_MAP_LOD_LIMITS,GFX_OP_MAP_COORD_SETS};
    for(unsigned i=0;i<4;i++)if((t[4+i]&0xfff80000u)!=op[i] ||
        (t[4+i]&0x70000u)!=(unit<<16))return 0;
    return 1;
}
static int state_valid(struct i810_mesa *m,unsigned used) {
    drm_i810_sarea_t *s=&m->state;
    const uint32_t ops[16]={GFX_OP_VERTEX_FMT,GFX_OP_MAP_TEXELS,GFX_OP_MAP_COLOR_STAGES,GFX_OP_MAP_COLOR_STAGES,GFX_OP_MAP_COLOR_STAGES,
        GFX_OP_MAP_ALPHA_STAGES,GFX_OP_MAP_ALPHA_STAGES,GFX_OP_MAP_ALPHA_STAGES,GFX_OP_SRC_DEST_MONO,GFX_OP_FOG_COLOR,GFX_OP_BOOL_1,GFX_OP_BOOL_2,
        GFX_OP_LINEWIDTH_CULL_SHADE_MODE,GFX_OP_PV_RULE,GFX_OP_ZBIAS_ALPHAFUNC,GFX_OP_ANTIALIAS};
    for(unsigned i=0;i<16;i++) {
        uint32_t mask=i==1?0xfff80000u:0xff000000u;
        if((s->ContextState[i+4]&mask)!=ops[i])return 0;
    }
    const uint32_t *b=s->BufferState;
    if((b[1]!=m->upstream.front_di1 && b[1]!=m->upstream.back_di1) ||
       b[3]!=DV_PF_565 || b[5] || b[6] || b[7]!=((m->config.height<<16)|m->config.width) || b[8])return 0;
    unsigned enabled=s->ContextState[I810_CTXREG_MT];
    for(unsigned i=0;i<2;i++)if(enabled&(i?MT_TEXEL1_ENABLE:MT_TEXEL0_ENABLE)) {
        unsigned map=(enabled>>(i?8:0))&1u;if(!texture_valid(m,map))return 0;
    }
    uint32_t vf=s->ContextState[I810_CTXREG_VF];
    unsigned coords=(vf>>8)&3,position=(vf>>1)&7;
    if(coords>2 || (vf&~(GFX_OP_VERTEX_FMT|0x3deu)) || !(vf&VF_RGBA_ENABLE) || (position!=1 && position!=2))return 0;
    unsigned stride=(position==1?3:4)+1+((vf&VF_SPEC_FOG_ENABLE)?1:0)+2*coords;
    unsigned n=used/4;
    if(used<4 || (n-1)%stride)return 0;
    unsigned vertices=(n-1)/stride,prim=(unsigned)s->vertex_prim;
    if((prim&~PR_MASK) || vertices<1 || ((prim==PR_TRIANGLES || prim==PR_RECTS) && vertices%3) ||
       (prim==PR_LINES && vertices%2))return 0;
    for(unsigned at=1;at<n;at+=stride) {
        for(unsigned i=0;i<stride;i++) {
            unsigned color=position==1?3:4;
            if(i==color || ((vf&VF_SPEC_FOG_ENABLE) && i==color+1))continue;
            if((m->vertices[at+i]&0x7f800000u)==0x7f800000u)return 0;
        }
        if((m->vertices[at]&0x7fffffffu)>0x45800000u || (m->vertices[at+1]&0x7fffffffu)>0x45800000u)return 0;
    }
    return 1;
}
static int flatten(struct i810_mesa *m,unsigned used,unsigned *count) {
    unsigned n=0;
    for(unsigned at=0;at<m->count;) {
        unsigned len=1;uint32_t op=m->output[at];
        if(op==CMD_OP_BATCH_BUFFER) {
            unsigned words=(used+7u)/8u*2u;
            if(at+4>m->count || n+words>OUTPUT_WORDS)return -EINVAL;
            memcpy(m->flat+n,m->vertices,words*4);n+=words;at+=4;continue;
        }
        if(op==CMD_STORE_DWORD_IDX) { if(at+3>m->count)return -EINVAL;at+=3;continue; }
        if(op==CMD_REPORT_HEAD) {at++;continue;}
        if((op>>29)==2 || (op&0xff000000u)==0x7d000000u)len=(op&255u)+2;
        else if(op==CMD_OP_DESTBUFFER_INFO || op==CMD_OP_Z_BUFFER_INFO)len=2;
        if(at+len>m->count || n+len>OUTPUT_WORDS)return -EINVAL;
        memcpy(m->flat+n,m->output+at,len*4);n+=len;at+=len;
    }
    if(n&1)m->flat[n++]=0;*count=n;return 0;
}
int i810_mesa_control(struct i810_mesa *m,unsigned command,void *data,uint32_t bytes) {
    if(command==CM_I810_GLX_COMMAND)return -EOPNOTSUPP;
    if(!m || !data || bytes<sizeof(struct cm_i810_wire))return -EINVAL;
    struct cm_i810_wire *w=data;
    if(w->vertex_bytes>4096 || bytes!=sizeof(*w)+w->vertex_bytes || !clips_valid(m,&w->state))return -EINVAL;
    if(m->age==0x7fffffffu)return -ENOSPC;
    m->state=w->state;m->count=m->error=0;
    struct drm_device device={.dev_private=&m->upstream};int e=0;
    if(command==DRM_I810_VERTEX) {
        if(w->vertex.idx || w->vertex.used<0 || (unsigned)w->vertex.used!=w->vertex_bytes ||
           (w->vertex_bytes&3) || (w->vertex.discard!=0 && w->vertex.discard!=1))return -EINVAL;
        memcpy(m->vertices,w+1,w->vertex_bytes);m->vertices[w->vertex_bytes/4]=0;
        if(!w->vertex_bytes)goto complete;
        if(!state_valid(m,w->vertex_bytes))return -EINVAL;
        if(!m->state.nbox) {
            m->state.nbox=1;m->state.boxes[0]=m->clip;
        }
        /* The owner restores shared state after every transaction. Re-emit
         * all active state, independently of the caller's dirty cache. */
        m->state.dirty=I810_UPLOAD_CTX|I810_UPLOAD_BUFFERS;
        unsigned enabled=m->state.ContextState[I810_CTXREG_MT];
        for(unsigned i=0;i<2;i++)if(enabled&(i?MT_TEXEL1_ENABLE:MT_TEXEL0_ENABLE))
            m->state.dirty|=I810_UPLOAD_TEX0<<((enabled>>(i?8:0))&1u);
        uint32_t in_use=1;
        drm_i810_buf_priv_t priv={.in_use=&in_use,.currently_mapped=1,.kernel_virtual=m->vertices};
        struct drm_buf buf={.dev_private=&priv,.bus_address=0};
        struct { unsigned long base; } agp={0};device.agp=(void *)&agp;
        i810_dma_dispatch_vertex(&device,&buf,0,w->vertex.used);
    } else if(command==DRM_I810_CLEAR) {
        if(w->vertex_bytes || (w->clear.flags&~7u))return -EINVAL;
        i810_dma_dispatch_clear(&device,w->clear.flags,w->clear.clear_color,w->clear.clear_depth);
    } else if(command==DRM_I810_SWAP) {
        if(w->vertex_bytes)return -EINVAL;i810_dma_dispatch_swap(&device);
    } else if(command==DRM_I810_FLUSH || command==DRM_I810_GETAGE) {
        if(w->vertex_bytes)return -EINVAL;
    } else return -EINVAL;
    unsigned count=0;
    if(m->error)return -EINVAL;
    e=flatten(m,w->vertex_bytes,&count);
    if(!e && count)e=m->host.submit(m->host.ctx,m->flat,count);
complete:
    if(!e) {
        if(command==DRM_I810_VERTEX && w->vertex_bytes) m->clip=m->state.boxes[m->state.nbox-1];
        m->age++;w->state.last_enqueue=w->state.last_dispatch=w->state.last_quiescent=(int)m->age;
    }
    return e;
}

uint32_t i810_mesa_reply_bytes(uint32_t command,const void *record,uint32_t bytes) {
    if(command==CM_I810_GLX_COMMAND)return record && bytes>=sizeof(struct cm_i810_glx_wire)?sizeof(struct cm_i810_glx_wire):0;
    return record && bytes>=sizeof(struct cm_i810_wire) ? (uint32_t)sizeof(drm_i810_sarea_t) : 0;
}

#ifndef CIUKI_MESA_VERIFIER_ONLY
#include "i8103d.h"
#include <ciuki/fbdev.h>
#include "mesa_module.h"
struct client {
    struct render3d_service *service;
    struct i8103d_device *device;
    struct i810_mesa_config config;
    struct i810_mesa *drm;
    /* fx-intelops round 4 item 3: a client of the live i810 DRM module (the
     * X DRI1 master's transaction, mesa_module.h); NULL on the owner path. */
    struct i810_mesa_module *module;
};
/* Linux's model (lead decision, round 4): while the X DRI1 server holds the
 * module, a Mesa client is a DRM file of it; the copied-state owner path
 * below serves the native desktop otherwise. */
static int module_open(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *info,void **out) {
    struct i810_mesa_module *module=NULL;struct i810_mesa_module_screen m;
    int e=a->kind==CIUKI_DRM_QUERY?i810_mesa_module_query(&m):i810_mesa_module_open(&module,&m);if(e)return e;
    if(a->format!=16 || a->levels!=16 || a->width>m.width || a->height>m.height) {
        (void)i810_mesa_module_close(module);return -EOPNOTSUPP;
    }
    uint32_t alias_pitch=4096;while(alias_pitch<a->width*4u || alias_pitch<m.pitch)alias_pitch*=2;
    *info=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=4,.chipset=m.chipset,.generation=s->generation,
        .width=a->width,.height=a->height,.color_bits=16,.depth_bits=16,.heap_first=0,.heap_bytes=m.texture+m.texture_bytes,
        .front=m.front,.back=m.back,.depth=m.depth,.color_pitch=m.pitch,.depth_pitch=m.pitch,
        .texture=m.texture,.texture_bytes=m.texture_bytes,.aperture_pitch=alias_pitch,.flags=CIUKI_DRM_INFO_PRESENT_PLANE};
    *out=NULL;
    if(a->kind==CIUKI_DRM_QUERY)return 0;
    struct client *c=s->host.alloc(s->host.ctx,sizeof(*c));
    if(!c){(void)i810_mesa_module_close(module);return -ENOMEM;}
    memset(c,0,sizeof(*c));c->service=s;c->module=module;
    c->config=(struct i810_mesa_config){.chipset=m.chipset,.width=a->width,.height=a->height,.pitch=m.pitch,
        .front=m.front,.back=m.back,.depth=m.depth,.texture=m.texture,.texture_bytes=m.texture_bytes};
    *out=c;return 0;
}
/* A plane's bytes, row by row (at counts packed 16-bit pixels, as the owner path). */
static int module_transfer(struct client *m,uint32_t plane,uint32_t at,void *data,uint32_t bytes,bool write) {
    const struct i810_mesa_config *c=&m->config;
    if(!data || !bytes || (bytes|at)&1u || bytes>65536)return -EINVAL;
    if(plane==CIUKI_DRM_TEXTURE) {
        if(at>c->texture_bytes || bytes>c->texture_bytes-at)return -EINVAL;
        return i810_mesa_module_access(m->module,c->texture+at,data,bytes,write);
    }
    if(plane<CIUKI_DRM_FRONT || plane>CIUKI_DRM_DEPTH)return -EINVAL;
    uint32_t base=plane==CIUKI_DRM_FRONT?c->front:plane==CIUKI_DRM_BACK?c->back:c->depth,row=c->width*2,total=row*c->height;
    if(at>total || bytes>total-at)return -EINVAL;
    for(uint32_t n=0;n<bytes;) {
        uint32_t x=(at+n)%row,y=(at+n)/row,span=row-x<bytes-n?row-x:bytes-n;
        int e=i810_mesa_module_access(m->module,base+y*c->pitch+x,(unsigned char *)data+n,span,write);
        if(e)return e;
        n+=span;
    }
    return 0;
}
static void *client_alloc(void *ctx,size_t n) { struct client *c=ctx;return c->service->host.alloc(c->service->host.ctx,n); }
static void client_free(void *ctx,void *p) { struct client *c=ctx;c->service->host.free(c->service->host.ctx,p); }
static int client_submit(void *ctx,const uint32_t *p,unsigned n) { return i8103d_mesa_submit(((struct client *)ctx)->device,p,n); }
static int open(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *info,void **out) {
    int module=module_open(s,a,info,out);
    if(module!=-ENODEV)return module;
    struct i8103d_device *d=s->device;
    if(!d || !d->qualified || d->lost || d->refused || a->format!=16 || a->levels!=16 || a->width>d->width || a->height>d->height)return -EOPNOTSUPP;
    struct i810_mesa_config config={.chipset=d->heap.device_id,.width=a->width,.height=a->height,.heap_first=s->heap_first,.heap_bytes=s->heap_end-s->heap_first};
    int e=i810_mesa_plan(&config);if(e)return e;
    const struct i810_mesa_config *c=&config;
    *info=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=4,.chipset=c->chipset,.generation=s->generation,
        .width=c->width,.height=c->height,.color_bits=16,.depth_bits=16,.heap_first=c->heap_first,.heap_bytes=c->heap_bytes,
        .front=c->front,.back=c->back,.depth=c->depth,.color_pitch=c->pitch,.depth_pitch=c->pitch,
        .texture=c->texture,.texture_bytes=c->texture_bytes,.aperture_pitch=c->pitch<4096?4096:c->pitch,
        /* fx-d3d89 round 3 (abi.h CIUKI_DRM_INFO_PRESENT_PLANE): present_plane serves PRESENT_PLANE. */
        .flags=CIUKI_DRM_INFO_PRESENT_PLANE};
    *out=NULL;if(a->kind==CIUKI_DRM_QUERY)return 0;
    struct client *m=s->host.alloc(s->host.ctx,sizeof(*m));if(!m)return -ENOMEM;
    memset(m,0,sizeof(*m));m->service=s;m->device=d;m->config=config;
    struct i810_mesa_host host={m,client_alloc,client_free,client_submit};m->drm=i810_mesa_create(&host,c);
    if(!m->drm){s->host.free(s->host.ctx,m);return -ENOMEM;}
    e=i8103d_mesa_initialize(d,c);
    if(e){i810_mesa_destroy(m->drm);s->host.free(s->host.ctx,m);return e;}
    *out=m;return 0;
}
static int close(void *ctx) {
    struct client *m=ctx;if(!m)return 0;
    if(m->module) {
        int e=i810_mesa_module_close(m->module);if(e)return e;
        struct render3d_service *s=m->service;s->host.free(s->host.ctx,m);return 0;
    }
    if(m->service->busy || m->service->queued)return -EBUSY;
    int e=i8103d_mesa_guards(m->device,&m->config,false);if(e)return e;
    struct render3d_service *s=m->service;i810_mesa_destroy(m->drm);s->host.free(s->host.ctx,m);return 0;
}
static int control(void *ctx,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct client *m=ctx;
    if(m->module)return i810_mesa_module_control(m->module,a->resource,data,bytes);
    return i810_mesa_control(m->drm,a->resource,data,bytes);
}
static int transfer(void *ctx,uint32_t plane,uint32_t at,void *data,uint32_t bytes,bool write) {
    struct client *m=ctx;
    if(m->module)return module_transfer(m,plane,at,data,bytes,write);
    return i8103d_mesa_transfer(m->device,&m->config,plane,at,data,bytes,write);
}
/* Publication follows module SWAP into a private front. QUIESCENT retires
 * its DMA before the platform copies the selected visible rectangles. */
static int module_present(struct client *m,const struct fb_device *fb,uint32_t plane,
                          const uint32_t (*rect)[6],unsigned count) {
    if(plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK)return -EINVAL;
    if(!fb || !fb->mapped || fb->generation!=m->service->generation)return -EACCES;
    if((fb->bpp!=16 && fb->bpp!=32) || fb->red_size!=(fb->bpp==16?5:8) ||
       fb->green_size!=(fb->bpp==16?6:8) || fb->blue_size!=(fb->bpp==16?5:8) ||
       fb->red_pos!=(fb->bpp==16?11:16) || fb->green_pos!=(fb->bpp==16?5:8) || fb->blue_pos)return -EOPNOTSUPP;
    struct i810_mesa_surface surface={fb->mapped,fb->width,fb->height,fb->pitch,fb->size,fb->bpp};
    return i810_mesa_module_present(m->module,plane==CIUKI_DRM_BACK,&surface,rect,count);
}
static int present(void *ctx,const struct fb_device *fb) {
    struct client *m=ctx;
    if(m->module){const uint32_t rect[1][6]={{0,0,0,0,m->config.width,m->config.height}};
        return module_present(m,fb,CIUKI_DRM_FRONT,rect,1);}
    return i8103d_mesa_present(m->device,&m->config,fb);
}
static int present_plane(void *ctx,const struct fb_device *fb,uint32_t plane) {
    struct client *m=ctx;
    if(m->module){const uint32_t rect[1][6]={{0,0,0,0,m->config.width,m->config.height}};
        return module_present(m,fb,plane,rect,1);}
    return i8103d_mesa_present_plane(m->device,&m->config,fb,plane);
}
/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW of a window
 * drawable's client (drm.c drm_present_window, boxes placed and clipped by
 * core/display_drawable.c): the named private plane copied by the blitter
 * into the window's visible boxes, one GFX_OP_BLT per box as Linux i810_dma.c
 * i810_dma_dispatch_swap, through the owner's low ring with its guard proof,
 * baseline restore and containment (i8103d_owner.c i8103d_mesa_submit). No
 * box: the guard proof alone. Synchronous: R3D_WINDOW_RELEASE /
 * R3D_WINDOW_ASYNC are complete on return and FRONT stays intact for
 * R3D_WINDOW_REPAINT. A refused box set touches nothing; a ring fault is the
 * owner's (i8103d_fault), as for present. */
static int present_window(void *ctx,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w) {
    struct client *m=ctx;
    if(plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK)return -EINVAL;
    if(!fb || drm_window_boxes_check(w,fb,m->config.width,m->config.height))return -EINVAL;
    uint32_t rect[R3D_WINDOW_BOXES][6];
    if(m->module)return module_present(m,fb,plane,rect,drm_window_rects(w,rect));
    return i8103d_mesa_present_rects(m->device,&m->config,fb,plane==CIUKI_DRM_BACK?m->config.back:m->config.front,
                                     rect,drm_window_rects(w,rect));
}
const struct drm_driver i810_mesa_drm_driver={.id=4,.open=open,.close=close,.control=control,.transfer=transfer,.present=present,.present_plane=present_plane,
    .present_window=present_window /* fx-gpuhist round 24 */,.control_out=i810_mesa_reply_bytes};
#endif
