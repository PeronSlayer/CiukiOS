/* SPDX-License-Identifier: MIT
 * Linux sis memory manager plus the copied-register platform verifier.
 * Linux has no SiS command verifier: preflight below is the MMIO boundary. */
#include "mesa_drm.h"
#include "mesa_linux.h"
#include "../../../../../third_party/mesa-7.11.2/src/mesa/drivers/dri/sis/sis_reg.h"
struct sis_mesa {
    struct sis_mesa_host host;
    struct sis_mesa_config config;
    struct drm_device dev;
    struct drm_file file;
    struct drm_master master;
    uint32_t regs[0x400/4],next[0x400/4];
    struct cm_sis_pair output[CM_SIS_MAX_PAIRS+256];
    bool loaded,opened;
};
void *sis_port_alloc(struct drm_device *dev,size_t bytes,bool zero) {
    struct sis_mesa *m=dev->port;void *p=m->host.alloc(m->host.ctx,bytes);
    if(p && zero) memset(p,0,bytes);return p;
}
void sis_port_free(struct drm_device *dev,void *p) { if(p) dev->port->host.free(dev->port->host.ctx,p); }
int sis_port_idle(struct drm_device *dev) { return dev->port->host.idle(dev->port->host.ctx); }
unsigned ciuki_sis_mm_unclean;
unsigned sis_mesa_unclean_takedowns(void) { return ciuki_sis_mm_unclean; }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#include "../../../../../third_party/linux-dri1-drm/sis/sis_mm.c"
#include "../../../../../third_party/linux-dri1-drm/sis/sis_drv.c"
#pragma clang diagnostic pop
#undef kfree
#define R(r) m->next[((r)-0x8800)/4]
/* Exact operands used by sis_context.c, sis_tris.c and sis_clear.c; never
 * broaden these into an MMIO range. sis_reg.h supplies every named offset. */
bool sis_mesa_register(unsigned reg) {
    switch(reg) {
    case REG_SRC_ADDR:case REG_SRC_PITCH:case REG_SRC_X_Y:case REG_DST_X_Y:
    case REG_DST_ADDR:case REG_DST_PITCH_HEIGHT:case REG_WIDTH_HEIGHT:case REG_PATFG:
    case REG_BLIT_CMD:case REG_CommandQueue:
    case REG_3D_PrimitiveSet:case REG_3D_TEnable:case REG_3D_TEnable2:
    case REG_3D_ZSet:case REG_3D_ZStWriteMask:case REG_3D_ZAddress:case REG_3D_AlphaSet:
    case REG_3D_DstSet:case REG_3D_DstAlphaWriteMask:case REG_3D_DstAddress:
    case REG_3D_LinePattern:case REG_3D_FogSet:case REG_3D_FogInverseDistance:
    case REG_3D_FogFarDistance:case REG_3D_FogFactorDensity:
    case REG_3D_StencilSet:case REG_3D_StencilSet2:case REG_3D_DstBlendMode:
    case REG_3D_ClipTopBottom:case REG_3D_ClipLeftRight:
    case REG_3D_TextureSet:case REG_3D_TextureMip:
    case REG_3D_TextureTransparencyColorHigh:case REG_3D_TextureTransparencyColorLow:
    case REG_3D_TextureBorderColor:case REG_3D_Texture1Set:case REG_3D_Texture1Mip:
    case REG_3D_Texture1BorderColor:
    case REG_3D_TextureBlendFactor:case REG_3D_TextureColorBlendSet0:case REG_3D_TextureColorBlendSet1:
    case REG_3D_TextureAlphaBlendSet0:case REG_3D_TextureAlphaBlendSet1:
    case REG_3D_EndPrimitiveList|CM_SIS_BYTE:case 0x8b60:
        return true;
    default:
        if(!(reg&3) && reg>=0x8800 && reg<=0x8884 && (reg-0x8800)%0x30<=0x24) return true;
        return !(reg&3) && ((reg>=REG_3D_TextureAddress0 && reg<=REG_3D_TextureAddress11) ||
            (reg>=REG_3D_TexturePitch0 && reg<=REG_3D_TexturePitch10) ||
            (reg>=REG_3D_Texture1Address0 && reg<=REG_3D_Texture1Address11) ||
            (reg>=REG_3D_Texture1Pitch0 && reg<=REG_3D_Texture1Pitch10));
    }
}
static bool texture_range(struct sis_mesa *m,uint32_t at,uint64_t bytes) {
    drm_sis_private_t *d=m->dev.dev_private;
    for(unsigned i=0;i<SIS_OBJECTS;i++) {
        struct sis_memblock *b=d->object_idr.objects[i];if(!b) continue;
        uint64_t first=d->vram_offset+(b->mm_node.start<<SIS_MM_ALIGN_SHIFT);
        uint64_t size=b->mm_node.size<<SIS_MM_ALIGN_SHIFT;
        if(at>=first && bytes<=size && at-first<=size-bytes) return true;
    }
    return false;
}
static bool texture_valid(struct sis_mesa *m,unsigned unit) {
    unsigned delta=unit*0x60;
    uint32_t desc=R(REG_3D_TextureSet+delta),mip=R(REG_3D_TextureMip+delta);
    unsigned wlog=(desc>>4)&15,hlog=desc&15,last=(desc>>8)&15,bpp;
    switch(desc&0xff000000u) {
    case TEXEL_ARGB_8888_32:bpp=4;break;
    case TEXEL_ARGB_4444_16:case TEXEL_ARGB_1555_16:case TEXEL_RGB_565_16:case TEXEL_AL88:
    case TEXEL_YUV422:case TEXEL_VUY422:bpp=2;break;
    case TEXEL_RGB_332_8:case TEXEL_I8:case TEXEL_A8:case TEXEL_L8:bpp=1;break;
    default:return false;
    }
    if(wlog>10 || hlog>10 || last>10 || last>(wlog>hlog?wlog:hlog) || (mip&(MASK_TextureLevelInSystem|MASK_TextureBlockLength))) return false;
    for(unsigned level=0;level<=last;level++) {
        unsigned w=1u<<(wlog>level?wlog-level:0),h=1u<<(hlog>level?hlog-level:0);
        unsigned encoded=R(REG_3D_TexturePitch0+delta+(level/2)*4)>>((level&1)?0:16);
        encoded&=65535u;
        unsigned pitch=(encoded&0x1ffu)<<((encoded>>9)&15);
        unsigned shift=0;while((1u<<shift)<w*bpp) shift++;
        if(encoded!=((shift<<9)|1u)) return false;
        uint32_t at=R(REG_3D_TextureAddress0+delta+level*4);
        if(pitch!=w*bpp || (at&3) || !texture_range(m,at,(uint64_t)pitch*h)) return false;
    }
    return true;
}
static bool targets(struct sis_mesa *m) {
    const struct sis_mesa_config *c=&m->config;
    uint32_t dst=R(REG_3D_DstAddress),set=R(REG_3D_DstSet);
    unsigned format=c->color_bits==32?DST_FORMAT_ARGB_8888:DST_FORMAT_RGB_565;
    if((dst!=c->front/2 && dst!=c->back/2) || (set&MASK_DstBufferInSystem) ||
       (set&MASK_Dst7BitFormat)!=format || (set&MASK_DstBufferPitch)!=c->color_pitch/4) return false;
    unsigned enable=R(REG_3D_TEnable);
    if(enable&(MASK_BumpMapEnable|MASK_AlphaBufferEnable|MASK_AlphaWriteEnable)) return false;
    if((R(REG_3D_TEnable2)&3u) || (R(REG_3D_TextureMip)&MASK_TextureLevelInSystem) ||
        (R(REG_3D_Texture1Mip)&MASK_TextureLevelInSystem)) return false;
    if(enable&(MASK_StencilBufferEnable|MASK_StencilTestEnable|MASK_StencilWriteEnable)) {
        if(c->depth_bits!=24 || (R(REG_3D_StencilSet)&MASK_StencilBufferInSystem) ||
            (R(REG_3D_StencilSet)&MASK_StencilFormat)!=STENCIL_FORMAT_8) return false;
    }
    if(enable&(MASK_ZTestEnable|MASK_ZWriteEnable|MASK_StencilTestEnable|MASK_StencilWriteEnable)) {
        unsigned z=R(REG_3D_ZSet),fmt=c->depth_bits==16?SiS_ZFORMAT_Z16:SiS_ZFORMAT_S8Z24;
        if(R(REG_3D_ZAddress)!=c->depth/4 || (z&MASK_ZBufferInSystem) ||
            (z&MASK_ZBufferFormat)!=fmt || (z&MASK_ZBufferPitch)!=c->depth_pitch/4) return false;
    }
    unsigned tb=R(REG_3D_ClipTopBottom),lr=R(REG_3D_ClipLeftRight);
    if((tb&8191)>=c->height || (tb>>13)>=c->height || (lr&8191)>=c->width || (lr>>13)>=c->width) return false;
    if(enable&MASK_TextureEnable) {
        unsigned units=(enable&MASK_TextureNumUsed)>>12;
        if(!units || units>2) return false;
        for(unsigned i=0;i<units;i++) if(!texture_valid(m,i)) return false;
    }
    return true;
}
static bool blit_valid(const struct sis_mesa_config *c,const uint32_t *b) {
    unsigned rop=b[8];
    if(rop!=0x3cc00u && rop!=0x3f000u) return false;
    unsigned depth=b[1]>>30,bpp=depth==3?4:depth==2?2:0;
    if(!bpp || (b[1]&0x3fff0000u)) return false;
    unsigned pitch=b[5]&65535,srcpitch=b[1]&65535;
    uint32_t dest=b[4];unsigned dp;
    if(dest==c->front || dest==c->back) dp=c->color_pitch;
    else if(dest==c->depth) dp=c->depth_pitch;
    else return false;
    if(pitch!=dp || bpp!=(dest==c->depth?(c->depth_bits==16?2u:4u):c->color_bits/8)) return false;
    unsigned x=b[3]>>16,y=b[3]&65535,w=b[6]&65535,h=b[6]>>16;
    if(!w || !h || x>c->width || w>c->width-x || y>c->height || h>c->height-y || (b[5]>>16)<y+h) return false;
    if(rop==0x3cc00u && ((b[0]!=c->front && b[0]!=c->back) || srcpitch!=c->color_pitch || bpp!=c->color_bits/8 ||
        (b[2]>>16)>c->width-w || (b[2]&65535)>c->height-h)) return false;
    return true;
}
static int submit_buffer(struct sis_mesa *m,void *data,uint32_t bytes) {
    struct cm_sis_buffer *b=data;
    if(bytes<8 || b->reserved || !b->count || b->count>CM_SIS_MAX_PAIRS || bytes!=8+b->count*8) return -EINVAL;
    memcpy(m->next,m->regs,sizeof(m->regs));
    uint32_t blit[9]={0};unsigned blit_mask=0;
    /* Reestablish this client's retained state under the owner; no vertex,
     * end-list, AGP or 2D fire operand appears in this generated prefix. */
    unsigned n=0;m->output[n++]=(struct cm_sis_pair){REG_3D_PrimitiveSet,2};
    for(unsigned r=0x8a00;r<=0x8b4c;r+=4) if(sis_mesa_register(r)) m->output[n++]=(struct cm_sis_pair){r,m->regs[(r-0x8800)/4]};
    m->output[n++]=(struct cm_sis_pair){REG_3D_PrimitiveSet,m->regs[(REG_3D_PrimitiveSet-0x8800)/4]};
    for(unsigned i=0;i<b->count;i++) {
        struct cm_sis_pair p=b->pairs[i];unsigned r=p.reg,v=p.value;
        if(!sis_mesa_register(r)) return -EINVAL;
        if(r<0x8800) {
            static const unsigned br[]={REG_SRC_ADDR,REG_SRC_PITCH,REG_SRC_X_Y,REG_DST_X_Y,REG_DST_ADDR,
                REG_DST_PITCH_HEIGHT,REG_WIDTH_HEIGHT,REG_PATFG,REG_BLIT_CMD};
            if(r==REG_CommandQueue) {
                if(v!=UINT32_MAX || (blit_mask&0x17au)!=0x17au || !blit_valid(&m->config,blit)) return -EINVAL;
                blit_mask=0;
            } else for(unsigned j=0;j<9;j++) if(r==br[j]) { blit[j]=v;blit_mask|=1u<<j; }
        } else if(r==(REG_3D_EndPrimitiveList|CM_SIS_BYTE)) { if(v!=255) return -EINVAL; }
        else if(r==0x8b60) { if(v!=UINT32_MAX) return -EINVAL; }
        else {
            R(r)=v;
            if(r==REG_3D_DstAddress && v!=m->config.front/2 && v!=m->config.back/2) return -EINVAL;
            if(r==REG_3D_ZAddress && v!=m->config.depth/4) return -EINVAL;
            if(((r>=0x8a90 && r<=0x8abc) || (r>=0x8af0 && r<=0x8b1c)) && v && !texture_range(m,v,1)) return -EINVAL;
            if(r==REG_3D_PrimitiveSet && (v&MASK_DrawPrimitiveCommand)>OP_3D_TRIANGLE_DRAW) return -EINVAL;
            if(r==REG_3D_PrimitiveSet && (v&0x3f00u)!=OP_3D_FIRE_TSARGBa &&
               (v&0x3f00u)!=OP_3D_FIRE_TSARGBb && (v&0x3f00u)!=OP_3D_FIRE_TSARGBc && (v&0x3f00u)!=0) return -EINVAL;
            if(r<0x8890 && (r-0x8800)%0x30!=0 && (r-0x8800)%0x30!=0x10 &&
               (v&0x7f800000u)==0x7f800000u) return -EINVAL;
            if(r==0x8810 || r==0x8840 || r==0x8870) {
                unsigned fire=R(REG_3D_PrimitiveSet)&0x3f00u;
                if(fire==((r-0x8810)/0x30*0x800+0x100) && !targets(m)) return -EINVAL;
            }
        }
        m->output[n++]=p;
    }
    if(blit_mask) return -EINVAL;
    int e=m->host.submit(m->host.ctx,m->output,n);
    if(!e) memcpy(m->regs,m->next,sizeof(m->regs));return e;
}
static bool config_valid(const struct sis_mesa_config *c) {
    if(!c->width || !c->height || c->width>1024 || c->height>1024 ||
       (c->color_bits!=16 && c->color_bits!=32) || (c->depth_bits!=16 && c->depth_bits!=24) ||
       (c->heap_first&4095) || !c->heap_bytes || (c->heap_bytes&4095) ||
       (uint64_t)c->heap_first+c->heap_bytes>CM_SIS_SHADOW_END ||
       c->color_pitch!=((c->width*c->color_bits/8+3)&~3u) || /* sis_alloc.c ALIGNMENT(w * cpp, 4) */ c->depth_pitch!=((c->width*(c->depth_bits==16?2:4)+3)&~3u)) return false;
    uint32_t at[]={c->front,c->back,c->depth,c->texture};
    uint64_t len[]={(uint64_t)c->color_pitch*c->height+20,(uint64_t)c->color_pitch*c->height+20,
        (uint64_t)c->depth_pitch*c->height+20,c->texture_bytes};
    for(unsigned i=0;i<4;i++) {
        if((at[i]&4095) || at[i]<c->heap_first+4096u || !len[i] || (uint64_t)at[i]+len[i]+4096u>(uint64_t)c->heap_first+c->heap_bytes) return false;
        for(unsigned j=0;j<i;j++) if((uint64_t)at[i]<at[j]+len[j]+8192 && (uint64_t)at[j]<at[i]+len[i]+8192) return false;
    }
    return true;
}
struct sis_mesa *sis_mesa_create(const struct sis_mesa_host *h,const struct sis_mesa_config *c) {
    if(!h || !h->alloc || !h->free || !h->submit || !h->idle || !c || !config_valid(c)) return NULL;
    struct sis_mesa *m=h->alloc(h->ctx,sizeof(*m));if(!m) return NULL;
    memset(m,0,sizeof(*m));m->host=*h;m->config=*c;m->dev.port=m;
    INIT_LIST_HEAD(&m->dev.maplist);m->master.lock.hw_lock=m;m->dev.master=&m->master;m->file.master=&m->master;
    if(sis_driver_load(&m->dev,SIS_OTHER)) goto fail;m->loaded=true;
    if(sis_driver_open(&m->dev,&m->file)) goto fail;m->opened=true;
    drm_sis_fb_t fb={c->texture,c->texture_bytes};
    if(sis_fb_init(&m->dev,&fb,&m->file)) goto fail;
    m->regs[(REG_3D_DstAddress-0x8800)/4]=c->front/2;
    m->regs[(REG_3D_ZAddress-0x8800)/4]=c->depth/4;
    m->regs[(REG_3D_PrimitiveSet-0x8800)/4]=2;
    return m;
fail:sis_mesa_destroy(m);return NULL;
}
void sis_mesa_destroy(struct sis_mesa *m) {
    if(!m) return;
    if(m->opened) { sis_reclaim_buffers_locked(&m->dev,&m->file);sis_driver_postclose(&m->dev,&m->file); }
    if(m->loaded) { sis_lastclose(&m->dev);sis_driver_unload(&m->dev); }
    m->host.free(m->host.ctx,m);
}
int sis_mesa_control(struct sis_mesa *m,unsigned command,void *data,uint32_t bytes) {
    if(!m || !data) return -EINVAL;
    if(command==CM_SIS_SUBMIT) return submit_buffer(m,data,bytes);
    if((command!=DRM_SIS_FB_ALLOC && command!=DRM_SIS_FB_FREE) || bytes!=sizeof(struct cm_sis_memory)) return -EINVAL;
    struct cm_sis_memory *w=data;
    drm_sis_mem_t mem={.context=(int)w->context,.offset=0,.size=w->size,.free=w->key};
    if(command==DRM_SIS_FB_ALLOC) {
        if(!w->size || w->size>m->config.texture_bytes || w->key || w->offset) return -EINVAL;
    } else if(sis_port_idle(&m->dev)) return -EIO;
    int e=sis_ioctls[command].func(&m->dev,&mem,&m->file);
    w->offset=mem.offset;w->size=mem.size;w->key=mem.free;return e;
}
