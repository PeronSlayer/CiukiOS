/* Execute the production i686 worker on the host with each ABI stack residue.
 * No host CRT or emulation. SPDX-License-Identifier: MIT */
#include <stddef.h>
#include "../../../../sdk/libgl/software/renderer.c"
void *memset(void *p, int c, size_t n) {
  unsigned char *b=p;while(n--)*b++=(unsigned char)c;return p;
}
void *memcpy(void *p,const void *s,size_t n) {
  unsigned char *d=p;const unsigned char *b=s;while(n--)*d++=*b++;return p;
}
static uint64_t divide64(uint64_t n,uint64_t d,uint64_t *rem) {
  uint64_t q=0,r=0;
  for(int i=63;i>=0;i--) {
    unsigned carry=(unsigned)(r>>63);r=r*2+((n>>i)&1);
    if(carry || r>=d){r-=d;q|=1ULL<<i;}
  }
  *rem=r;return q;
}
uint64_t __udivdi3(uint64_t n,uint64_t d) {uint64_t r;return divide64(n,d,&r);}
uint64_t __umoddi3(uint64_t n,uint64_t d) {uint64_t r;divide64(n,d,&r);return r;}
int64_t __divdi3(int64_t n,int64_t d) {
  uint64_t a=n<0?0-(uint64_t)n:(uint64_t)n,b=d<0?0-(uint64_t)d:(uint64_t)d,r;
  uint64_t q=divide64(a,b,&r);return (int64_t)((n<0)!=(d<0)?0-q:q);
}
int64_t __moddi3(int64_t n,int64_t d) {return n-__divdi3(n,d)*d;}
extern void call_offset(unsigned,struct sw_state *,const struct sw_vertex *,
                        const struct sw_vertex *,const struct sw_vertex *);
_Alignas(16) static uint32_t color[20], depth[20], reference[20], texture[4]={
  0x10ff00ff,0xff00ff00,0x7fff0000,0x800000ff};
int test_alignment(void) {
  struct sw_texture t={.target=GL_TEXTURE_2D,.wrap_s=GL_REPEAT,.wrap_t=GL_REPEAT,
    .min=GL_LINEAR,.mag=GL_LINEAR,
    .image={{.w=2,.h=2,.pixels=texture,.internal=GL_RGBA}}};
  struct sw_statistics stats={0};
  struct sw_state s={.width=4,.height=4,.color=color+1,.depth24=depth+1,
    .color_mask=~0u,.depth_test=1,.depth_write=1,.depth_func=GL_LEQUAL,
    .unit={{.enabled=1,.mode=GL_MODULATE,.texture=&t}},.statistics=&stats};
  struct sw_vertex v[3]={
    {.z=0x123456,.color={255,127,61,200},.qw={1048576}},
    {.x=64,.z=0x123457,.color={255,127,61,200},.uv={{65536,0}},.qw={1048576}},
    {.y=64,.z=0x123458,.color={255,127,61,200},.uv={{0,65536}},.qw={524288}}};
  for(unsigned offset=0;offset<16;offset+=4) {
    for(unsigned i=0;i<20;i++){color[i]=0x31415926;depth[i]=0xffffff;}
    s.cpu=SW_CPU_PACKED;call_offset(offset,&s,v,v+1,v+2);
    for(unsigned i=0;i<20;i++)reference[i]=color[i];
    for(unsigned i=0;i<20;i++){color[i]=0x31415926;depth[i]=0xffffff;}
    s.cpu=0;sw_triangle(&s,v,v+1,v+2);
    for(unsigned i=0;i<20;i++)if(reference[i]!=color[i])return 1;
    if(reference[0]!=0x31415926 || reference[17]!=0x31415926)return 2;
  }
  return stats.packed_draws==4 && stats.scalar_draws==4?0:3;
}
