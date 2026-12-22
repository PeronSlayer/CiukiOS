/* SPDX-License-Identifier: MIT
 * Linux's original VIA hazard verifier, PCI parser and memory manager on a
 * copied private owner. All MMIO output is staged until the entire buffer
 * and every accessed footprint pass. No client mapping or second PCI owner. */
#include "mesa_drm.h"
#define CIUKI_VIA_DRM_PORT 1
#define CIUKI_VIA_FIXES 1
#include "mesa_drm_port.h"
#include "regs.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wsign-compare"
#include "../../../../../third_party/linux-dri1-drm/via/via_dri1.c"
#pragma clang diagnostic pop
#define OUTPUT_WORDS (VIA_PCI_BUF_SIZE/2u+4096u)
struct uc_registers { uint32_t state[4][256],blit[16],selector; };
struct uc_mesa_drm {
    struct uc_mesa_host host;
    struct uc_mesa_config config;
    struct uc_mesa_stats stats;
    drm_via_private_t upstream;
    struct drm_device device;
    struct via_file_private file;
    struct uc_registers regs,saved;
    uint32_t *output;
    unsigned count,draws,error;
    const struct uc_mesa_user *user; /* fx-q3cpu round 5: inside uc_mesa_wire_ref only */
    /* fx-viadrm: a dry run's rollback image until uc_mesa_settle. */
    drm_via_state_t tx_hc;
    struct uc_registers tx_regs;
    bool pending;
};
void *uc_port_alloc(struct drm_device *d,size_t bytes) {
    struct uc_mesa_drm *m=d->port;void *p=m->host.alloc(m->host.ctx,bytes);
    if(p) memset(p,0,bytes);return p;
}
void uc_port_free(struct drm_device *d,void *p) { struct uc_mesa_drm *m=d->port;if(p) m->host.free(m->host.ctx,p); }
unsigned long uc_port_copy_from_user(struct drm_device *d,void *to,const void *from,unsigned long n) {
    struct uc_mesa_drm *m=d->port;
    if(!n) return 0;
    if(m && m->user) return (uintptr_t)from>UINT32_MAX || n>UINT32_MAX ||
        m->user->read(m->user->ctx,to,(uint32_t)(uintptr_t)from,(uint32_t)n) ? n : 0;
    memcpy(to,from,n);return 0;
}
static bool inside(uint32_t first,uint32_t bytes,uint64_t at,uint64_t n) {
    return n && at>=first && at-first<=bytes && n<=bytes-(at-first);
}
static bool surface(const struct uc_mesa_config *c,uint64_t at,uint64_t bytes) {
    return inside(c->front,c->color_pitch*c->height,at,bytes) ||
           inside(c->back,c->color_pitch*c->height,at,bytes) ||
           inside(c->depth,c->depth_pitch*c->height,at,bytes) ||
           inside(c->front-8192,256,at,bytes);
}
static bool texture(struct uc_mesa_drm *m,unsigned unit) {
    const uint32_t *s=m->regs.state[unit+1];
    unsigned lo=s[0x77]&63,hi=(s[0x77]>>6)&63;
    if(lo>hi || hi>9 || (s[0x7b]&3)) return false;
    unsigned bpp;
    switch(s[0x7b]&0xff0000u) {
    case 0x0b0000:case 0x130000:case 0x1b0000:bpp=1;break;
    case 0x150000:case 0x880000:case 0x890000:case 0x8a0000:case 0x8b0000:bpp=2;break;
    case 0x980000:case 0x990000:bpp=4;break;
    default:return false;
    }
    for(unsigned i=lo;i<=hi;i++) {
        uint64_t at=s[i]|((uint64_t)((s[0x20+i/3]>>((i%3)*8))&255)<<24);
        unsigned pitch_log=(s[0x2b+i]>>20)&15;
        unsigned hlog=(s[0x51+i/6]>>((i%6)*4))&15;
        unsigned wlog=(s[0x4b+i/6]>>((i%6)*4))&15;
        uint64_t pitch=(i==0 && (s[0x2b]&0x80000))?(s[0x2b]&0x3fff):(1u<<pitch_log);
        if(pitch<(1u<<wlog)*bpp) return false;
        uint64_t bytes=pitch*((1u<<hlog)-1)+(1u<<wlog)*bpp;
        if(!inside(m->config.texture,m->config.texture_bytes,at,bytes)) return false;
    }
    return true;
}
static bool targets(struct uc_mesa_drm *m) {
    const struct uc_mesa_config *c=&m->config;const uint32_t *s=m->regs.state[0];
    uint32_t dest=s[0x40]|(s[0x41]<<24),z=s[0x10]|(s[0x11]<<24);
    uint32_t df=(c->color_bits==32?0x90000u:0x10000u)|c->color_pitch;
    uint32_t zf=(c->depth_bits==24?0x30000u:0)|c->depth_pitch;
    if(s[0x41]>255 || s[0x11]>255 || (dest!=c->front && dest!=c->back) || s[0x42]!=df ||
       (s[0x70]>>12)>(s[0x70]&4095) || (s[0x70]&4095)>c->height ||
       (s[0x71]>>12)>(s[0x71]&4095) || (s[0x71]&4095)>c->width || s[0x7c]) return false;
    if((s[0]&0x7000) && (z!=c->depth || (s[0x12]&~0x200000u)!=zf)) return false;
    if(s[0]&0x40) {
        if(!texture(m,0)) return false;
        if((m->regs.state[3][0]&8) && !texture(m,1)) return false;
    }
    return true;
}
static bool blit_valid(struct uc_mesa_drm *m,uint32_t cmd) {
    const uint32_t *r=m->regs.blit;
    if(cmd!=UC_FILL && cmd!=UC_COPY) return false;
    unsigned bpp=r[UC_MODE/4]==0x300?4:r[UC_MODE/4]==0x100?2:0;
    unsigned w=(r[UC_DIM/4]&65535)+1,h=(r[UC_DIM/4]>>16)+1;
    unsigned dp=((r[UC_PITCH/4]>>16)&0x7fff)*8,sp=(r[UC_PITCH/4]&65535)*8;
    unsigned dx=r[UC_DST/4]&65535,dy=r[UC_DST/4]>>16;
    uint64_t at=(uint64_t)r[UC_DSTBASE/4]*8+(uint64_t)dy*dp+(uint64_t)dx*bpp;
    if(!bpp || !(r[UC_PITCH/4]&0x80000000u) || (uint64_t)(dx+w)*bpp>dp ||
       !surface(&m->config,at,(uint64_t)(h-1)*dp+(uint64_t)w*bpp)) return false;
    if(cmd==UC_COPY) {
        unsigned sx=r[UC_SRC/4]&65535,sy=r[UC_SRC/4]>>16;
        at=(uint64_t)r[UC_SRCBASE/4]*8+(uint64_t)sy*sp+(uint64_t)sx*bpp;
        if((uint64_t)(sx+w)*bpp>sp || !surface(&m->config,at,(uint64_t)(h-1)*sp+(uint64_t)w*bpp)) return false;
    }
    return true;
}
static void via_write(drm_via_private_t *u,uint32_t reg,uint32_t word) {
    struct uc_mesa_drm *m=u->port;
    if(m->error) return;
    if(reg==UC_TRANSET) {
        switch(word) {
        case 0:case 0x10000:case 0x20000:case 0x1020000:case 0xfe020000:case 0x14030000: break;
        default:m->error=EINVAL;return;
        }
        m->regs.selector=word;
        if(!word && !targets(m)) { m->error=EINVAL;return; }
    } else if(reg>=UC_TRANSPACE && reg<UC_TRANSPACE+64 && !(reg&3)) {
        unsigned selector=m->regs.selector;
        if(selector && selector!=0x14030000) {
            unsigned bank=selector==0x10000?0:selector==0x20000?1:selector==0x1020000?2:3;
            m->regs.state[bank][word>>24]=word&0xffffff;
            if((bank==1 || bank==2) && word>>24==0x7b && (word&3)) { m->error=EINVAL;return; }
        }
    } else {
        switch(reg) {
        case UC_CMD:case UC_MODE:case UC_SRC:case UC_DST:case UC_DIM:
        case UC_FG:case 0x2c:case UC_SRCBASE:case UC_DSTBASE:case UC_PITCH:break;
        default:m->error=EINVAL;return;
        }
        m->regs.blit[reg/4]=word;
        if(reg==UC_CMD && !blit_valid(m,word)) { m->error=EINVAL;return; }
    }
    if(m->count+2>OUTPUT_WORDS) { m->error=EINVAL;return; }
    m->output[m->count++]=reg;m->output[m->count++]=word;
}
static void replay_state(struct uc_mesa_drm *m) {
    /* The owner restores its HC/2D baseline after each request. Linux's
     * verifier is stateful, so restore its accepted register image before
     * parsing a delta stream. The original hazard tables select state
     * registers; boundary, dummy and fire commands are never synthesized.
     * Unknown initial state is explicitly zeroed, not inherited from another
     * client's hardware context. This prologue is staged transactionally. */
    const hazard_t *tables[]={table1,table2,table2,table3};
    const uint32_t selectors[]={0x10000,0x20000,0x1020000,0xfe020000};
    for(unsigned bank=0;bank<4;bank++) {
        via_write(&m->upstream,UC_TRANSET,selectors[bank]);
        for(unsigned reg=0;reg<256;reg++) {
            hazard_t hz=tables[bank][reg];
            if(hz==no_check || seqs[hz]!=no_sequence || hz==check_for_vertex_count || hz==check_number_texunits)
                via_write(&m->upstream,UC_TRANSPACE,(reg<<24)|m->regs.state[bank][reg]);
        }
    }
    const unsigned regs[]={UC_MODE,UC_SRC,UC_DST,UC_DIM,UC_FG,0x2c,UC_SRCBASE,UC_DSTBASE,UC_PITCH};
    for(unsigned i=0;i<ARRAY_SIZE(regs);i++) via_write(&m->upstream,regs[i],m->regs.blit[regs[i]/4]);
}
static bool config_valid(const struct uc_mesa_config *c) {
    if(!c || !c->width || !c->height || c->width>2048 || c->height>2048 ||
       (c->color_bits!=16 && c->color_bits!=32) || (c->depth_bits!=16 && c->depth_bits!=24) ||
       !c->heap_bytes || (uint64_t)c->heap_first+c->heap_bytes>32u*1024u*1024u ||
       ((c->heap_first|c->heap_bytes|c->front|c->back|c->depth|c->texture|c->texture_bytes)&4095) ||
       c->front<c->heap_first+12288 || !c->texture_bytes ||
       c->color_pitch<c->width*(c->color_bits/8) || c->color_pitch>0x3fff ||
       c->depth_pitch<c->width*(c->depth_bits==16?2:4) || c->depth_pitch>0x3fff) return false;
    uint32_t at[]={c->front,c->back,c->depth,c->texture};
    uint32_t bytes[]={c->color_pitch*c->height,c->color_pitch*c->height,c->depth_pitch*c->height,c->texture_bytes};
    for(unsigned i=0;i<4;i++) {
        uint64_t end=(uint64_t)at[i]+((bytes[i]+4095)&~4095u)+4096;
        if(at[i]<c->heap_first+4096 || end>(uint64_t)c->heap_first+c->heap_bytes) return false;
        for(unsigned j=0;j<i;j++) if(end>at[j]-4096 && (uint64_t)at[j]+((bytes[j]+4095)&~4095u)+4096>at[i]-4096) return false;
    }
    return true;
}
struct uc_mesa_drm *uc_mesa_create(const struct uc_mesa_host *h,const struct uc_mesa_config *c) {
    if(!h || !h->alloc || !h->free || !h->submit || !config_valid(c)) return NULL;
    struct uc_mesa_drm *m=h->alloc(h->ctx,sizeof(*m));if(!m) return NULL;
    memset(m,0,sizeof(*m));m->host=*h;m->config=*c;
    m->output=h->alloc(h->ctx,OUTPUT_WORDS*4);if(!m->output) { h->free(h->ctx,m);return NULL; }
    m->device=(struct drm_device){.dev_private=&m->upstream,.port=m};
    m->upstream.port=m;m->upstream.chipset=(c->chipset==0x3118)?VIA_PRO_GROUP_A:VIA_OTHER;
    uc_list_init(&m->file.obj_list);
    drm_via_fb_t fb={c->texture,c->texture_bytes};
    (void)via_fb_init(&m->device,&fb,NULL);via_init_command_verifier();return m;
}
void uc_mesa_destroy(struct uc_mesa_drm *m) {
    if(!m) return;
    /* fx-chromefin part 16: as the client's file (via_mem_free frees only
     * the caller's own blocks; every block here is this file's). */
    struct drm_file f={&m->file};
    while(m->upstream.object_idr.first) {
        drm_via_mem_t mem={.index=m->upstream.object_idr.first->key};
        if(via_mem_free(&m->device,&mem,&f)) break;
    }
    m->host.free(m->host.ctx,m->output);m->host.free(m->host.ctx,m);
}
/* PCICMD (dry: fx-viadrm footprint dry run of an AGP-ring stream, nothing
 * submitted; the rollback image is kept until uc_mesa_settle). */
static int pci_stream(struct uc_mesa_drm *m,drm_via_cmdbuffer_t *b,bool dry) {
    drm_via_state_t saved=m->upstream.hc_state;m->saved=m->regs;m->count=m->draws=m->error=0;
    replay_state(m);
    int e=via_dispatch_pci_cmdbuffer(&m->device,b);
    if(!e && m->error) e=-(int)m->error;
    if(!e && !dry && m->count) e=m->host.submit(m->host.ctx,m->output,m->count);
    if(e) { m->upstream.hc_state=saved;m->regs=m->saved;m->stats.rejected++; }
    else if(dry) { m->tx_hc=saved;m->tx_regs=m->saved;m->pending=true; }
    else { m->stats.submissions++;m->stats.writes+=m->count/2;m->stats.draws+=m->upstream.num_fire_offsets; }
    return e;
}
int uc_mesa_ioctl(struct uc_mesa_drm *m,unsigned command,void *data,size_t bytes) {
    if(!m || (bytes && !data)) return -EINVAL;
    struct drm_file f={&m->file};
    if(command==DRM_VIA_ALLOCMEM) {
        if(bytes!=sizeof(drm_via_mem_t)) return -EINVAL;
        drm_via_mem_t *b=data;
        if(b->type!=VIA_MEM_VIDEO || !b->size || b->size>m->config.texture_bytes || b->index || b->offset) return -EINVAL;
        return via_mem_alloc(&m->device,data,&f);
    }
    if(command==DRM_VIA_FREEMEM) return bytes==sizeof(drm_via_mem_t)?via_mem_free(&m->device,data,&f):-EINVAL;
    if(command==DRM_VIA_FLUSH) return bytes?-EINVAL:0; /* every accepted PIO call is synchronous */
    if(command!=DRM_VIA_PCICMD || bytes!=sizeof(drm_via_cmdbuffer_t)) return -EOPNOTSUPP;
    drm_via_cmdbuffer_t *b=data;
    if(!b->buf || !b->size || b->size>VIA_PCI_BUF_SIZE || (b->size&3) || m->pending) return -EINVAL;
    return pci_stream(m,b,false);
}
int uc_mesa_wire(struct uc_mesa_drm *m,unsigned command,void *data,uint32_t bytes) {
    if(command==DRM_VIA_PCICMD) { drm_via_cmdbuffer_t b={(char *)data,bytes};return uc_mesa_ioctl(m,command,&b,sizeof(b)); }
    if(command==DRM_VIA_ALLOCMEM || command==DRM_VIA_FREEMEM) {
        if(bytes!=16 || !data) return -EINVAL;
        uint32_t *w=data;drm_via_mem_t b={.type=w[0],.size=w[1],.index=w[2],.offset=w[3]};
        int e=uc_mesa_ioctl(m,command,&b,sizeof(b));if(!e) { w[2]=b.index;w[3]=b.offset; }return e;
    }
    if(command==DRM_VIA_FLUSH && !bytes) return uc_mesa_ioctl(m,command,NULL,0);
    return -EOPNOTSUPP;
}
/* fx-q3cpu round 5 (lead decision 2026-11-21 23:40 item 1): CONTROL_REF.
 * Linux v6.1.100 via_dri1.c via_dispatch_pci_cmdbuffer copies the caller's
 * command words once (copy_from_user into dev_priv->pci_buf) before the
 * verifier; here that copy reads the caller's memory, so the words are no
 * longer copied into a kernel record first and then into pci_buf. */
int uc_mesa_wire_ref(struct uc_mesa_drm *m,unsigned command,void *argument,uint32_t argument_bytes,
                     uint32_t data_address,uint32_t data_bytes,const struct uc_mesa_user *user) {
    if(!m || !user || !user->read) return -EINVAL;
    if(command==DRM_VIA_PCICMD) {
        if(argument_bytes || !data_address) return -EINVAL;
        drm_via_cmdbuffer_t b={(char *)(uintptr_t)data_address,data_bytes};
        m->user=user;int e=uc_mesa_ioctl(m,command,&b,sizeof(b));m->user=NULL;
        return e;
    }
    if(data_bytes) return -EINVAL;
    return uc_mesa_wire(m,command,argument,argument_bytes);
}
uint32_t uc_mesa_reply_bytes(uint32_t command,const void *record,uint32_t bytes) {
    (void)record;return command==DRM_VIA_ALLOCMEM && bytes==16 ? 16 : 0;
}
void uc_mesa_stats(const struct uc_mesa_drm *m,struct uc_mesa_stats *s) { *s=m->stats; }
/* fx-viadrm: AGP-ring hooks of the complete module (via_drm/module.c). */
int uc_mesa_prologue(const struct uc_mesa_drm *m,uint32_t *out,unsigned max) {
    /* The same registers replay_state stages, in command-stream form: the
     * original hazard tables select them; each bank is one HALCYON_HEADER2
     * block with the PIO replay's selector, the 2D bank HEADER1 pairs. */
    const hazard_t *tables[]={table1,table2,table2,table3};
    const uint32_t selectors[]={0x10000,0x20000,0x1020000,0xfe020000};
    const unsigned regs[]={UC_MODE,UC_SRC,UC_DST,UC_DIM,UC_FG,0x2c,UC_SRCBASE,UC_DSTBASE,UC_PITCH};
    if(!m || !out) return -EINVAL;
    unsigned n=0;
    for(unsigned bank=0;bank<4;bank++) {
        if(n+2>max) return -ENOSPC;
        out[n++]=HALCYON_HEADER2;out[n++]=selectors[bank];
        for(unsigned reg=0;reg<256;reg++) {
            hazard_t hz=tables[bank][reg];
            if(hz==no_check || seqs[hz]!=no_sequence || hz==check_for_vertex_count || hz==check_number_texunits) {
                if(n+1>max) return -ENOSPC;
                out[n++]=(reg<<24)|m->regs.state[bank][reg];
            }
        }
    }
    /* AGP primitive lists must end on a quadword of the whole buffer: keep
     * the client's parity by repeating the last state word (idempotent). */
    if(n&1) { if(n+1>max) return -ENOSPC; out[n]=out[n-1];n++; }
    for(unsigned i=0;i<ARRAY_SIZE(regs);i++) {
        if(n+2>max) return -ENOSPC;
        out[n++]=(regs[i]>>2)|HALCYON_HEADER1;out[n++]=m->regs.blit[regs[i]/4];
    }
    return (int)n;
}
int uc_mesa_check(struct uc_mesa_drm *m,const uint32_t *words,uint32_t bytes) {
    if(!m || !words || !bytes || bytes>VIA_PCI_BUF_SIZE || (bytes&3) || m->pending || m->user) return -EINVAL;
    drm_via_cmdbuffer_t b={(char *)(uintptr_t)words,bytes};
    return pci_stream(m,&b,true);
}
void uc_mesa_settle(struct uc_mesa_drm *m,bool accept) {
    if(!m || !m->pending) return;
    if(accept) { m->stats.submissions++;m->stats.writes+=m->count/2;m->stats.draws+=m->upstream.num_fire_offsets; }
    else { m->upstream.hc_state=m->tx_hc;m->regs=m->tx_regs;m->stats.rejected++; }
    m->pending=false;
}
bool uc_mesa_owns(const struct uc_mesa_drm *m,uint64_t at,uint64_t bytes) {
    return m && (surface(&m->config,at,bytes) || inside(m->config.texture,m->config.texture_bytes,at,bytes));
}
