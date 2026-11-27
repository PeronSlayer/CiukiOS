/* Exact packed/scalar differential and per-routine costs. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../../../../sdk/libgl/software/renderer.c"
#ifdef SW_PROFILE
static uint64_t work[SW_WORK_COUNT];
void sw_profile_count(enum sw_work k, uint64_t n) { work[k] += n; }
#endif
static unsigned rng = 0x513af811;
static unsigned random_word(void) {
  rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng;
}
static uint64_t now(void) {
  struct timespec t; assert(!clock_gettime(CLOCK_MONOTONIC, &t));
  return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
static unsigned hash, sink;
static void absorb(unsigned v) { hash = (hash ^ v)*16777619u; }
static uint32_t pixels[2][4096];
static struct sw_texture tex[2];
static void textures(void) {
  for (unsigned t=0;t<2;t++) {
    tex[t]=(struct sw_texture){.target=GL_TEXTURE_2D,.wrap_s=GL_REPEAT,
      .wrap_t=GL_REPEAT,.min=GL_LINEAR_MIPMAP_NEAREST,.mag=GL_LINEAR};
    for (unsigned i=0;i<4096;i++) pixels[t][i]=random_word();
    for (unsigned l=0;l<7;l++) tex[t].image[l]=(struct sw_image){
      .w=64u>>l,.h=64u>>l,.pixels=pixels[t],.internal=GL_RGBA};
  }
}
static __attribute__((target("mmx,sse,no-sse2"))) void arithmetic(void) {
  for (unsigned a=0;a<256;a++) for (unsigned b=0;b<256;b++) {
    uint32_t actual=(uint32_t)px_pack16(px_mul(px_load(a*0x01010101u),
        px_load(b*0x01010101u)),0);
    assert(actual==((a*b+127)/255)*0x01010101u); absorb(actual);
  }
  px_empty();
}
static __attribute__((target("mmx,sse,no-sse2"))) unsigned packed_sample(
    const struct sw_texture *t,int u,int v,int lod) {
  unsigned p=(uint32_t)px_pack16(px_sample(t,u,v,lod),0); px_empty(); return p;
}
static unsigned scalar_sample(const struct sw_texture *t,int u,int v,int lod) {
  int out[4]; sample(t,u,v,lod,out); return pack(out);
}
static void sampling(void) {
  static const int filters[]={GL_NEAREST,GL_LINEAR,GL_NEAREST_MIPMAP_NEAREST,
    GL_LINEAR_MIPMAP_NEAREST,GL_NEAREST_MIPMAP_LINEAR,GL_LINEAR_MIPMAP_LINEAR};
  for (unsigned i=0;i<50000;i++) {
    tex[0].min=filters[i%6];tex[0].mag=i%2?GL_NEAREST:GL_LINEAR;
    tex[0].wrap_s=i%3?GL_REPEAT:GL_CLAMP_TO_EDGE;
    tex[0].wrap_t=i%5?GL_REPEAT:GL_CLAMP_TO_EDGE;
    tex[0].target=i%7?GL_TEXTURE_2D:GL_TEXTURE_1D;
    int u=(int)(random_word()%196609)-65536, v=(int)(random_word()%196609)-65536;
    int lod=(int)(random_word()%3585)-256;
    unsigned expected=scalar_sample(&tex[0],u,v,lod);
    unsigned actual=packed_sample(&tex[0],u,v,lod);
    assert(actual==expected);absorb(actual);
  }
  textures();
}
static void sampling_boundaries(void) {
  uint32_t corners[4]={0x0000ffffu,0xffff0000u,0x00ff00ffu,0xff00ff00u};
  struct sw_texture t={.target=GL_TEXTURE_2D,.wrap_s=GL_REPEAT,.wrap_t=GL_REPEAT,
    .min=GL_LINEAR,.mag=GL_LINEAR,
    .image={{.w=2,.h=2,.pixels=corners,.internal=GL_RGBA}}};
  for(int fy=0;fy<256;fy++)for(int fx=0;fx<256;fx++) {
    int u=16384+fx*128,v=16384+fy*128;
    unsigned actual=packed_sample(&t,u,v,0);
    assert(actual==scalar_sample(&t,u,v,0));absorb(actual);
  }
  puts("PASS all 65536 bilinear weight pairs with extreme signed-bias channels");
}
static void projection_boundaries(void) {
  static const int qs[]={-134217728,-1048576,-4097,-4096,-4095,-1,0,
    1,4095,4096,4097,1048576,134217728};
  static const int us[]={-134217728,-1048577,-65536,-4097,-4096,-1,0,
    1,4096,4097,65536,1048577,134217728};
  for(unsigned i=0;i<sizeof(qs)/sizeof(*qs);i++) {
    int q=qs[i];unsigned den=q<0?(unsigned)-q:(unsigned)q;
    uint64_t r=den>=4096?reciprocal48(den):0;
    for(unsigned j=0;j<sizeof(us)/sizeof(*us);j++) {
      int64_t expected=q?(int64_t)us[j]*1048576/q:0;
      assert(project(us[j],q,r)==expected);
    }
  }
  puts("PASS exact signed perspective at Q=0, +/-1, +/-4095/4096/4097 and UV limits");
}
static void dispatch(void) {
  unsigned edx=(1u<<15)|(1u<<23)|(1u<<24)|(1u<<25);
  assert(sw_cpu_select(edx,1)==SW_CPU_PACKED);
  for (unsigned bit=0;bit<32;bit++) if (edx&(1u<<bit))
    assert(sw_cpu_select(edx&~(1u<<bit),1)!=SW_CPU_PACKED);
  assert(sw_cpu_select(edx,0)==(SW_CPU_CMOV|SW_CPU_MMX));
  assert(!sw_cpu_select(0,1));
  assert(sw_cpu_detect(1)==SW_CPU_PACKED);
  puts("PASS CPU dispatch: missing CMOV/MMX/FXSR/SSE, OS unavailable, SSE1 available");
}
static void lod_certificates(void) {
  unsigned certified=0;
  const int filters[]={GL_NEAREST,GL_LINEAR,GL_NEAREST_MIPMAP_NEAREST,
    GL_LINEAR_MIPMAP_NEAREST,GL_NEAREST_MIPMAP_LINEAR,GL_LINEAR_MIPMAP_LINEAR};
  for(unsigned trial=0;trial<10000;trial++) {
    struct plane p[3]={0};struct gradient g[2]={0};
    int64_t area=17;
    for(unsigned k=0;k<2;k++) {
      p[k].value=(int)(random_word()%2000001)-1000000;
      if(trial%7) {
        p[k].row=p[k].value*area;
        p[k].dx=(int)(random_word()%4001)-2000;p[k].dy=1;
        plane_start(&p[k],0,area);
      }
    }
    p[2].value=(trial%2?-1:1)*(4096+(int)(random_word()%(1u<<20)));
    tex[0].min=filters[trial%6];tex[0].mag=trial%2?GL_LINEAR:GL_NEAREST;
    for(unsigned axis=0;axis<2;axis++) {
      g[axis].q=(int)(random_word()%2049)-1024;
      for(unsigned k=0;k<2;k++)g[axis].u[k]=(int)(random_word()%(1u<<19))-(1<<18);
    }
    int lod=packed_lod(&tex[0],g,p,63,area);
    if(lod<0)continue;
    certified++;
    for(int x=0;x<64;x++) {
      int uv[2];
      for(unsigned k=0;k<2;k++) {
        struct plane at=p[k];if(at.dx||at.dy)plane_start(&at,x,area);
        uv[k]=plane_value(&at);
      }
      assert(mip_lod(&tex[0],g,uv,(int)p[2].value)==lod);
    }
  }
  assert(certified>1000);
  printf("PASS 10000 LOD bound trials; %u certified segments checked at every fragment\n",certified);
  textures();
}
static void lod_boundaries(void) {
  const int thresholds[]={1,256,257,362,363,511,512,725,726,1024,2048,524288};
  const int filters[]={GL_NEAREST,GL_LINEAR,GL_NEAREST_MIPMAP_NEAREST,
    GL_LINEAR_MIPMAP_NEAREST,GL_NEAREST_MIPMAP_LINEAR,GL_LINEAR_MIPMAP_LINEAR};
  unsigned checked=0;
  for(unsigned f=0;f<6;f++)for(unsigned sign=0;sign<2;sign++)
  for(unsigned i=0;i<sizeof(thresholds)/sizeof(*thresholds);i++)for(int d=-1;d<=1;d++) {
    struct plane p[3]={{.dx=1},{0},{.value=sign?-(1<<20):(1<<20)}};
    struct gradient g[2]={{{thresholds[i]*4+d,0},0},{{0,0},0}};
    tex[0].min=filters[f];tex[0].mag=f%2?GL_NEAREST:GL_LINEAR;
    plane_start(p,0,1);
    int certified=packed_lod(&tex[0],g,p,8,1);
    assert(certified>=0);
    for(int x=0;x<=8;x++) {
      int uv[2]={x,0};assert(mip_lod(&tex[0],g,uv,(int)p[2].value)==certified);
    }
    /* Same endpoint magnitudes, determinant crosses zero in the middle.
     * The conservative bound must include that minimum, not certify both
     * endpoints and accidentally reuse the decision through magnification. */
    p[0]=(struct plane){.row=-1452,.dx=363};plane_start(p,0,1);
    g[0]=(struct gradient){.q=1<<20};
    assert(packed_lod(&tex[0],g,p,8,1)==-1);
    checked++;
  }
  printf("PASS %u signed-Q LOD threshold certificates and interior-zero rejections\n",checked);
  textures();
}
static void triangles(void) {
  uint32_t color[2][1024], second[2][1024], d24[2][1024];
  uint16_t depth[2][1024];uint8_t stencil[2][1024];
  const int filters[]={GL_NEAREST,GL_LINEAR,GL_NEAREST_MIPMAP_NEAREST,
    GL_LINEAR_MIPMAP_NEAREST,GL_NEAREST_MIPMAP_LINEAR,GL_LINEAR_MIPMAP_LINEAR};
  const int modes[]={GL_REPLACE,GL_MODULATE,GL_ADD};
  const unsigned caps[]={0,SW_CPU_CMOV,SW_CPU_MMX,SW_CPU_CMOV|SW_CPU_MMX,SW_CPU_PACKED};
#ifdef SW_PROFILE
  unsigned exercised[2][2]={0};
#endif
  for (unsigned trial=0;trial<1600;trial++) {
    unsigned d24_attached=random_word()%2, depth_enabled=random_word()%2;
    unsigned blended=random_word()%2;
    struct sw_vertex v[3]={0};
    for (unsigned j=0;j<3;j++) {
      v[j].x=(int)(random_word()%800)-128;v[j].y=(int)(random_word()%800)-128;
      v[j].z=random_word()%(d24_attached?16777216:65536);v[j].fog=random_word()%256;
      for (unsigned k=0;k<4;k++) v[j].color[k]=random_word()%256;
      for (unsigned t=0;t<2;t++) {
        v[j].qw[t]=trial%4?(int)(random_word()%(1u<<26))-(1<<25):1048576;
        for (unsigned k=0;k<2;k++) v[j].uv[t][k]=(int)(random_word()%(1u<<28))-(1<<27);
      }
    }
    /* Long horizontal segments, nonzero constant U, opposite-sign Q and UV. */
    if (trial%3==0) {
      v[0].x=0;v[0].y=0;v[1].x=512;v[1].y=0;v[2].x=0;v[2].y=512;
      for(unsigned t=0;t<2;t++) {
        v[0].qw[t]=v[1].qw[t]=trial%2?-(1<<20):(1<<20);
        v[2].qw[t]=trial%2?-(1<<19):(1<<19);
        for(unsigned j=0;j<3;j++) v[j].uv[t][0]=trial%7?j*65536:123456;
      }
    }
    for (unsigned i=0;i<1024;i++) {
      color[0][i]=color[1][i]=random_word();second[0][i]=second[1][i]=random_word();
      d24[0][i]=d24[1][i]=random_word()%16777216;
      depth[0][i]=depth[1][i]=(uint16_t)random_word();
      stencil[0][i]=stencil[1][i]=(uint8_t)random_word();
    }
    struct sw_state s={.width=32,.height=32,.color_mask=random_word()%7?~0u:0xff00ff,
      .color_disabled=trial%37==0,.depth_test=(int)depth_enabled,.depth_write=trial%3,
      .depth_func=GL_NEVER+random_word()%8,.alpha_test=random_word()%4==0,
      .alpha_func=GL_NEVER+random_word()%8,.alpha_ref=(int)(trial%256),
      .blend=(int)blended,.sfactor=trial%3==0?GL_ONE:trial%3==1?GL_SRC_ALPHA:GL_DST_COLOR,
      .dfactor=trial%3==0?GL_ONE:trial%3==1?GL_ONE_MINUS_SRC_ALPHA:GL_ZERO,
      .fog=trial%2,.fog_color=(int)random_word(),.rgb565=trial%13==0,
      .offset=(int)(trial%257)-128,.scissor=trial%7==0,.box={1,2,29,27},
      .stencil_test=trial%19==0,.stencil_func=GL_ALWAYS,.stencil_zpass=GL_INCR,
      .stencil_mask=255,.stencil_write_mask=255};
    for(unsigned t=0;t<2;t++) {
      tex[t].min=filters[(trial+t)%6];tex[t].mag=trial%2?GL_LINEAR:GL_NEAREST;
      tex[t].wrap_s=random_word()%7?GL_REPEAT:GL_CLAMP;
      tex[t].wrap_t=trial%11?GL_CLAMP_TO_EDGE:GL_REPEAT;
      tex[t].image[0].internal=trial%2?GL_RGB:GL_RGBA;
      for(unsigned l=1;l<7;l++)tex[t].image[l].internal=tex[t].image[0].internal;
      s.unit[t]=(struct sw_unit){.enabled=trial%5!=t,.texture=&tex[t],.mode=modes[(trial+t)%3]};
    }
    for(unsigned copy=0;copy<2;copy++) {
      s.cpu=copy?caps[trial%5]:0;s.color=color[copy];s.color2=trial%11==0?second[copy]:0;
      s.depth=depth[copy];s.depth24=d24_attached?d24[copy]:0;s.stencil=stencil[copy];
#ifdef SW_PROFILE
      uint64_t before=work[SW_PACKED_PIXEL];
#endif
      sw_triangle(&s,v,v+1,v+2);
#ifdef SW_PROFILE
      if(s.cpu!=SW_CPU_PACKED)assert(work[SW_PACKED_PIXEL]==before);
      else if(depth_enabled && work[SW_PACKED_PIXEL]>before)exercised[d24_attached][blended]++;
#endif
    }
    assert(!memcmp(color[0],color[1],sizeof(color[0])));
    assert(!memcmp(second[0],second[1],sizeof(second[0])));
    assert(!memcmp(d24[0],d24[1],sizeof(d24[0])));
    assert(!memcmp(depth[0],depth[1],sizeof(depth[0])));
    assert(!memcmp(stencil[0],stencil[1],sizeof(stencil[0])));
    for(unsigned i=0;i<1024;i++)absorb(color[1][i]);
  }
#ifdef SW_PROFILE
  for(unsigned d=0;d<2;d++)for(unsigned b=0;b<2;b++)assert(exercised[d][b]);
  assert(work[SW_PACKED_PIXEL]>10000 && work[SW_LOD_BOUND]>100);
  printf("PASS dispatch executed packed=%llu bounds=%llu\n",
    (unsigned long long)work[SW_PACKED_PIXEL],(unsigned long long)work[SW_LOD_BOUND]);
#endif
  /* MMX must leave an empty x87 tag stack before returning to GL transforms. */
  double answer; __asm__ volatile("fld1; fld1; faddp; fstpl %0":"=m"(answer)::"st");
  assert(answer==2);
}
static void depth_boundaries(void) {
  /* Offsets deliberately give natural alignment without SIMD alignment. */
  _Alignas(16) uint32_t colors[2][8], depths24[2][8];
  _Alignas(16) uint16_t depths16[2][8];
  unsigned cases=0;
  for(unsigned d=0;d<2;d++)for(unsigned blend=0;blend<2;blend++)
  for(unsigned write=0;write<2;write++)for(int fn=GL_NEVER;fn<=GL_ALWAYS;fn++)
  for(int delta=-1;delta<=1;delta++) {
    unsigned z=d?0x123456u:0x9876u, old=z+(unsigned)delta;
    struct sw_vertex v[3]={{.color={190,71,32,137}},{.x=32,.color={190,71,32,137}},
      {.y=32,.color={190,71,32,137}}};
    for(unsigned j=0;j<3;j++)v[j].z=(int)z;
    struct sw_statistics stats={0};
    struct sw_state s={.width=2,.height=2,.color_mask=~0u,.depth_test=1,
      .depth_write=(int)write,.depth_func=fn,.blend=(int)blend,
      .sfactor=GL_SRC_ALPHA,.dfactor=GL_ONE_MINUS_SRC_ALPHA};
    for(unsigned copy=0;copy<2;copy++) {
      for(unsigned i=0;i<8;i++) {
        colors[copy][i]=0x12345678u;depths24[copy][i]=old;depths16[copy][i]=(uint16_t)old;
      }
      s.cpu=copy?SW_CPU_PACKED:0;s.statistics=copy?&stats:0;
      s.color=colors[copy]+1;s.depth=depths16[copy]+1;s.depth24=d?depths24[copy]+1:0;
      sw_triangle(&s,v,v+1,v+2);
    }
    assert(stats.packed_draws==1 && !stats.scalar_draws);
    assert(!memcmp(colors[0],colors[1],sizeof(colors[0])));
    assert(!memcmp(depths24[0],depths24[1],sizeof(depths24[0])));
    assert(!memcmp(depths16[0],depths16[1],sizeof(depths16[0])));
    /* Pixel (0,0), attachment index 3, is covered by the half-open triangle. */
    int passed=compare(fn,(int)z,(int)old);
    assert((colors[1][3]!=0x12345678u)==passed);
    assert(depths24[1][3]==(d && passed && write?z:old));
    assert(depths16[1][3]==(uint16_t)(!d && passed && write?z:old));
    assert(colors[1][0]==0x12345678u && colors[1][5]==0x12345678u);
    absorb(colors[1][3]);cases++;
  }
  printf("PASS %u explicit packed D16/D24 blended/unblended comparisons and writes, adjacent D24 >65535, unaligned attachments\n",cases);
}
static void empty_mmx_exits(void) {
  uint32_t color[16]={0};uint16_t depth[16]={0};
  struct sw_statistics stats={0};
  struct sw_state s={.cpu=SW_CPU_PACKED,.statistics=&stats,.width=4,.height=4,
    .color=color,.depth=depth,.color_mask=~0u};
  for(unsigned kind=0;kind<4;kind++) {
    struct sw_vertex v[3]={{.color={255,0,0,255}},
      {.x=64,.color={255,0,0,255}},{.y=64,.color={255,0,0,255}}};
    if(kind==0)v[1].x=0; /* Degenerate. */
    s.scissor=kind==1;s.box[0]=10;s.box[1]=10;s.box[2]=1;s.box[3]=1;
    s.depth_test=kind==2;s.depth_func=GL_NEVER; /* Entirely depth rejected. */
    uint8_t state[512] __attribute__((aligned(16)));
    __asm__ volatile("emms");
    sw_triangle(&s,v,v+1,v+2);
    __asm__ volatile("fxsave %0":"=m"(state));
    assert(!state[4]); /* Compressed x87/MMX tag: no live register. */
  }
  assert(stats.packed_draws==4 && !stats.scalar_draws);
  puts("PASS EMMS/empty x87 tags after degenerate, clipped, rejected and shaded triangles");
}
static void advertised_states(void) {
  const int filters[]={GL_NEAREST,GL_LINEAR,GL_NEAREST_MIPMAP_NEAREST,
    GL_LINEAR_MIPMAP_NEAREST,GL_NEAREST_MIPMAP_LINEAR,GL_LINEAR_MIPMAP_LINEAR};
  const int modes[]={GL_REPLACE,GL_MODULATE,GL_ADD};
  for(unsigned test=0;test<34;test++) {
    uint32_t color[2][16],second[2][16],depth24[2][16];uint16_t depth16[2][16];
    unsigned z=test%2?0x123456:12345;
    struct sw_vertex v[3]={{.z=(int)z,.color={190,71,32,137},.fog=87,.qw={1048576,1048576}},
      {.x=64,.z=(int)z,.color={190,71,32,137},.fog=87,.uv={{65536,0},{65536,0}},.qw={1048576,1048576}},
      {.y=64,.z=(int)z,.color={190,71,32,137},.fog=87,.uv={{0,65536},{0,65536}},.qw={1048576,1048576}}};
    struct sw_texture t=tex[0];t.wrap_s=GL_REPEAT;t.wrap_t=GL_CLAMP_TO_EDGE;
    struct sw_state s={.width=4,.height=4,.color_mask=~0u,.depth_test=1,
      .depth_write=1,.depth_func=GL_LEQUAL,.fog_color=0x198aba71};
    if(test==1)s.color_mask=0x00ff00ff;
    if(test==2)s.rgb565=1;
    if(test==4)s.color_disabled=1;
    if(test==5)s.offset=1;
    if(test==6){s.scissor=1;s.box[0]=s.box[1]=1;s.box[2]=s.box[3]=2;}
    if(test==7)s.fog=1;
    if(test>=8 && test<16){s.alpha_test=1;s.alpha_func=GL_NEVER+(int)test-8;s.alpha_ref=137;}
    if(test>=16 && test<19) {
      s.blend=1;s.sfactor=test==16?GL_ONE:test==17?GL_SRC_ALPHA:GL_DST_COLOR;
      s.dfactor=test==16?GL_ONE:test==17?GL_ONE_MINUS_SRC_ALPHA:GL_ZERO;
    }
    if(test>=19) {
      unsigned base=test<25 && (test-19)/3?GL_RGB:GL_RGBA;
      for(unsigned l=0;l<7;l++)t.image[l].internal=base;
      if(test>=25 && test<31)t.min=filters[test-25];
      s.unit[0]=(struct sw_unit){.enabled=1,.mode=modes[test%3],.texture=&t};
      if(test==31 || test==32){s.unit[1]=s.unit[0];s.unit[0].enabled=test==32;}
      if(test==33)v[1].color[0]=v[1].color[3]=0;
    }
    struct sw_statistics stats={0};
    for(unsigned copy=0;copy<2;copy++) {
      for(unsigned i=0;i<16;i++) {
        color[copy][i]=second[copy][i]=0x19827136;
        depth16[copy][i]=65535;depth24[copy][i]=0xffffff;
      }
      s.cpu=copy?SW_CPU_PACKED:0;s.statistics=copy?&stats:0;
      s.color=color[copy];s.color2=test==3?second[copy]:0;
      s.depth=depth16[copy];s.depth24=test%2?depth24[copy]:0;
#ifdef SW_PROFILE
      uint64_t before=work[SW_PACKED_PIXEL];
#endif
      sw_triangle(&s,v,v+1,v+2);
#ifdef SW_PROFILE
      if(copy)assert(work[SW_PACKED_PIXEL]>before);
#endif
    }
    assert(stats.packed_draws==1 && !stats.scalar_draws);
    assert(!memcmp(color[0],color[1],sizeof(color[0])));
    assert(!memcmp(second[0],second[1],sizeof(second[0])));
    assert(!memcmp(depth16[0],depth16[1],sizeof(depth16[0])));
    assert(!memcmp(depth24[0],depth24[1],sizeof(depth24[0])));
  }
  puts("PASS 34 explicit packed states: masks, RGB565, dual targets, alpha functions, fog, blends, environments, filters, units, flat/varying colour");
}
static __attribute__((target("mmx,sse,no-sse2"))) unsigned routine_loop(unsigned routine,
    unsigned variant, unsigned count) {
  unsigned sum=0, color=0x7f193b5du;
  struct sw_state state={.width=1,.height=1,.color=&color,.color_mask=~0u,
    .blend=1,.sfactor=GL_SRC_ALPHA,.dfactor=GL_ONE_MINUS_SRC_ALPHA};
  struct sw_unit unit={.mode=GL_MODULATE,.texture=&tex[0]};
  for(unsigned i=0;i<count;i++) {
    unsigned p=0x9f8a7b6cu+i*0x01020304u, out;
    int c[4], t[4], primary[4]={1,2,3,4};
    if(variant) {
      px64 col=px_load(p);
      if(routine==0) col=px_sample(&tex[0],i&65535,(i*97)&65535,0);
      else if(routine==1) {
        col=px_environment(&unit,px_load(pixels[0][i&4095]),col);
        col=px_environment(&unit,px_load(pixels[1][i&4095]),col);
      } else if(routine==2) {
        unsigned f=i&255;
        px64 n=px_add16(px_mullo(col,px_weight(f)),
            px_mullo(px_load(0x3f718bad),px_weight(255-f)));
        n=px_add16(n,px_weight(128));
        col=px_shr16(px_add16(n,px_shr16(n,8)),8);
      } else px_commit(&state,0,0,col,0,1);
      out=routine==3?color:(uint32_t)px_pack16(col,0);
    } else {
      unpack(p,c);
      if(routine==0) sample(&tex[0],i&65535,(i*97)&65535,0,c);
      else if(routine==1) {
        unpack(pixels[0][i&4095],t);environment(&unit,t,primary,c);
        unpack(pixels[1][i&4095],t);environment(&unit,t,primary,c);
      } else if(routine==2) {
        unpack(0x3f718bad,t);unsigned f=i&255;
        for(unsigned k=0;k<4;k++) c[k]=(c[k]*(int)f+t[k]*(int)(255-f)+127)/255;
      } else sw_fragment(&state,0,0,0,c);
      out=routine==3?color:pack(c);
    }
    sum+=out;
  }
  px_empty();return sum;
}
static void benchmark(void) {
  const unsigned count=1000000;
  static const char *names[]={"bilinear","two-modulate","fog-mix","alpha-fragment"};
  textures();tex[0].min=tex[0].mag=GL_LINEAR;
  for(unsigned routine=0;routine<4;routine++) {
    unsigned expected=0;
    for(unsigned variant=0;variant<2;variant++) {
      uint64_t start=now();unsigned sum=routine_loop(routine,variant,count);
      uint64_t elapsed=now()-start;sink^=sum;
      if(variant)assert(sum==expected);else expected=sum;
      printf("SWGL_ROUTINE routine=%s mode=%s iterations=%u checksum=%u ns=%llu\n",
        names[routine],variant?"packed":"scalar",count,sum,(unsigned long long)elapsed);
    }
  }
}

int main(int argc,char **argv) {
  setvbuf(stdout,0,_IONBF,0);
  dispatch(); textures();hash=2166136261u;
  arithmetic();sampling();sampling_boundaries();projection_boundaries();
  lod_certificates();lod_boundaries();triangles();depth_boundaries();empty_mmx_exits();advertised_states();
  printf("PASS exact packed arithmetic, 50000 samples, 1600 state/attachment/dispatch replays checksum=%u\n",hash);
  if(argc>1 && !strcmp(argv[1],"--benchmark"))benchmark();
  return sink==0x12345678u;
}
