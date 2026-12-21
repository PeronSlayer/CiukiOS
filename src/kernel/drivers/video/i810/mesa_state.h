/* Shared native copied-state admission checks; no command emission. MIT. */
#ifndef CIUKI_I810_MESA_STATE_H
#define CIUKI_I810_MESA_STATE_H
static int i810_mesa_clips_valid(const struct i810_mesa_config *c,const drm_i810_sarea_t *s) {
    if(s->nbox>I810_NR_SAREA_CLIPRECTS)return 0;
    for(unsigned i=0;i<s->nbox;i++) {
        const struct drm_clip_rect *b=&s->boxes[i];
        if(b->x1>=b->x2 || b->y1>=b->y2 || b->x2>c->width || b->y2>c->height)return 0;
    }
    return !s->pf_enabled && !s->pf_active && !s->pf_current_page;
}
static int i810_mesa_texture_valid(const struct i810_mesa_config *c,const drm_i810_sarea_t *s,unsigned unit) {
    const uint32_t *t=s->TexState[unit];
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
    if(t[3]<c->texture || (uint64_t)t[3]+bytes>(uint64_t)c->texture+c->texture_bytes)return 0;
    const uint32_t op[4]={GFX_OP_MAP_FILTER,GFX_OP_MAP_LOD_CTL,GFX_OP_MAP_LOD_LIMITS,GFX_OP_MAP_COORD_SETS};
    for(unsigned i=0;i<4;i++)if((t[4+i]&0xfff80000u)!=op[i] ||
        (t[4+i]&0x70000u)!=(unit<<16))return 0;
    return 1;
}
static int i810_mesa_state_valid(const struct i810_mesa_config *c,const drm_i810_sarea_t *s) {
    const uint32_t ops[16]={GFX_OP_VERTEX_FMT,GFX_OP_MAP_TEXELS,GFX_OP_MAP_COLOR_STAGES,GFX_OP_MAP_COLOR_STAGES,GFX_OP_MAP_COLOR_STAGES,
        GFX_OP_MAP_ALPHA_STAGES,GFX_OP_MAP_ALPHA_STAGES,GFX_OP_MAP_ALPHA_STAGES,GFX_OP_SRC_DEST_MONO,GFX_OP_FOG_COLOR,GFX_OP_BOOL_1,GFX_OP_BOOL_2,
        GFX_OP_LINEWIDTH_CULL_SHADE_MODE,GFX_OP_PV_RULE,GFX_OP_ZBIAS_ALPHAFUNC,GFX_OP_ANTIALIAS};
    for(unsigned i=0;i<16;i++) {
        uint32_t mask=i==1?0xfff80000u:0xff000000u;
        if((s->ContextState[i+4]&mask)!=ops[i])return 0;
    }
    unsigned bits=c->pitch==512?0:c->pitch==1024?1:c->pitch==2048?2:3;
    const uint32_t *b=s->BufferState;
    if((b[1]!=(c->front|bits) && b[1]!=(c->back|bits)) ||
       b[3]!=DV_PF_565 || b[5]!=DR1_RECT_CLIP_ENABLE ||
       (b[6]&65535u)>(b[7]&65535u) || (b[6]>>16)>(b[7]>>16) ||
       /* Mesa i810EmitDrawingRectangle emits one past the last pixel; the
        * drawing-rectangle maximum is inclusive; the guard row after the
        * depth plane (mesa_module.c i810_mesa_module_open) contains it. */
       (b[7]&65535u)>c->width || (b[7]>>16)>c->height ||
       (b[8]&65535u)>=c->width || (b[8]>>16)>=c->height)return 0;
    unsigned enabled=s->ContextState[I810_CTXREG_MT];
    for(unsigned i=0;i<2;i++)if(enabled&(i?MT_TEXEL1_ENABLE:MT_TEXEL0_ENABLE)) {
        unsigned map=(enabled>>(i?8:0))&1u;if(!i810_mesa_texture_valid(c,s,map))return 0;
    }
    return i810_mesa_clips_valid(c,s);
}
#endif
