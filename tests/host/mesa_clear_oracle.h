/* SPDX-License-Identifier: MIT. Independent clear/swap packet pixel oracle. */
#ifndef MESA_CLEAR_ORACLE_H
#define MESA_CLEAR_ORACLE_H
struct clear_oracle {
    uint32_t *plane[3];
    uint32_t offsets[3];
    unsigned color_bits,depth_bits,clears[3],swaps;
    unsigned triangle_pending;
};
static inline unsigned clear_plane(struct clear_oracle *o,unsigned offset) {
    for(unsigned i=0;i<3;i++)if(offset==o->offsets[i])return i;
    assert(!"clear target outside attachments");return 0;
}
static inline void clear_pixels(struct clear_oracle *o,unsigned plane,unsigned x,unsigned y,unsigned w,unsigned h,uint32_t value,uint32_t mask) {
    assert(w && h && x+w<=640 && y+h<=480);
    if((plane==2?o->depth_bits:o->color_bits)==16)mask&=65535;
    for(unsigned j=y;j<y+h;j++)for(unsigned i=x;i<x+w;i++) {
        uint32_t *p=&o->plane[plane][j*640+i];*p=(*p&~mask)|(value&mask);
    }
    o->clears[plane]++;
}
static inline void clear_copy(struct clear_oracle *o,unsigned x,unsigned y,unsigned w,unsigned h) {
    assert(x+w<=640 && y+h<=480 && w && h);
    for(unsigned j=y;j<y+h;j++)for(unsigned i=x;i<x+w;i++)o->plane[0][j*640+i]=o->plane[1][j*640+i];
    o->swaps++;
}
static inline void clear_oracle_init(struct clear_oracle *o) {
    for(unsigned p=0;p<3;p++){o->plane[p]=malloc(640*480*4);assert(o->plane[p]);}
}
static inline void clear_oracle_free(struct clear_oracle *o) { for(unsigned p=0;p<3;p++)free(o->plane[p]); }
#endif
