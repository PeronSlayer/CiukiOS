/* Packet research and refusal evidence, not physical hardware qualification.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/i810/i8103d.h"
#include "../../src/kernel/drivers/video/i810/driver.h"
#include "i8103d_model.h"

static struct i8103d_heap heap={{4096,32u*1024*1024-4096},16u*1024*1024,0x7121};
static struct render3d_resource images[5],*refs[R3D_REFS];
static struct render3d_request q;
static uint32_t words[I8103D_WORDS],mutant[I8103D_WORDS];
static uint8_t *memory;
static unsigned cases,strict_refusals,max_rgb_error,max_alpha_error,max_depth_error,admitted_cases,max_native_error;
static uint64_t fragments;
static uint64_t clock_us(void *ctx) { (void)ctx; return 0; }
static void *allocate(void *ctx,size_t bytes) { (void)ctx; return calloc(1,bytes); }
static void deallocate(void *ctx,void *p) { (void)ctx; free(p); }
static void cleanup(void)
{ for (unsigned i=0;i<5;i++) { free(images[i].shadow); images[i].shadow=0; refs[i]=0; } }
static void resource(unsigned i,unsigned kind,unsigned w,unsigned h,uint32_t offset,unsigned format,unsigned levels)
{
    struct render3d_resource *r=images+i;
    *r=(struct render3d_resource){.kind=kind,.width=w,.height=h,.pitch=w*(kind==R3D_D16 ? 2u : 4u),
        .bytes=w*h*(kind==R3D_D16 ? 2u : 4u),.offset=offset,.hardware=true,.format=format,.levels=levels};
    if (kind==R3D_TEXTURE) {
        r->bytes=0;
        for (unsigned l=0;l<levels;l++) { r->level_offset[l]=r->bytes; r->bytes+=w*h*4; w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1; }
    }
    r->shadow=calloc(1,r->bytes); assert(r->shadow);
    struct i8103d_image im; assert(!i8103d_image_layout(r,&im)); r->reserved=im.reserved;
    assert((uint64_t)offset+r->reserved<=heap.range.first+heap.range.bytes);
}
static struct render3d_vertex vertex(int x,int y,unsigned z,uint32_t color,int u,int v)
{ return (struct render3d_vertex){.x=x*65536,.y=y*65536,.z=z,.rhw=65536,.color=color,.u=u,.v=v}; }
static void setup(unsigned width,unsigned height,unsigned units,unsigned levels)
{
    cleanup(); memset(&q,0,sizeof(q));
    resource(0,R3D_COLOR565,width,height,heap.range.first,0,0);
    resource(1,R3D_D16,width,height,images[0].offset+images[0].reserved,0,0);
    resource(2,R3D_TEXTURE,4,4,heap.texture_first,R3D_RGB565,levels);
    resource(4,R3D_TEXTURE,4,4,images[2].offset+images[2].reserved,R3D_ARGB4444,levels);
    memset(memory,0xa5,heap.range.first+heap.range.bytes);
    const uint32_t colors[]={0xffff0000,0xff00ff00,0xff0000ff,0xffffffff};
    for (unsigned i=0;i<5;i++) if (images[i].shadow) {
        if (i==1) for (unsigned n=0;n<images[i].bytes/2;n++) ((uint16_t *)images[i].shadow)[n]=20000;
        else for (unsigned n=0;n<images[i].bytes/4;n++) ((uint32_t *)images[i].shadow)[n]=i==0 ? 0xff214263 : colors[(n+i)%4];
    }
    refs[0]=images; refs[1]=images+1;
    q.flags=R3D_DEPTH_TEST|R3D_DEPTH_WRITE; q.count=3;
    if (units) { refs[2]=images+2; q.flags|=R3D_TEXTURED; }
    if (units==2) { refs[4]=images+4; q.flags|=R3D_TEXTURE1; }
    unsigned edge=width<32 ? width : 32;
    q.vertices[0]=vertex(0,0,10000,0xff204060,24576,40960);
    q.vertices[1]=vertex((int)edge,0,30000,0xff80a0c0,24576,40960);
    q.vertices[2]=vertex(0,(int)edge,50000,0xffc06020,24576,40960);
    for (unsigned i=0;i<3;i++) { q.uv1[i][0]=40960; q.uv1[i][1]=24576; }
    q.flat_color[0]=0xff29a55a;
}
static void upload(void)
{
    for (unsigned i=0;i<5;i++) if (refs[i]) {
        struct render3d_resource *r=refs[i]; struct i8103d_image im;
        assert(!i8103d_image_layout(r,&im));
        if (r->kind==R3D_TEXTURE) assert(!i8103d_pack_texture(r,memory+r->offset,r->reserved));
        else for (unsigned y=0;y<r->height;y++) for (unsigned x=0;x<r->width;x++) {
            unsigned index=y*r->width+x;
            uint16_t p=r->kind==R3D_D16 ? ((uint16_t *)r->shadow)[index] :
                i8103d_rgb565(((uint32_t *)r->shadow)[index]);
            memcpy(memory+i8103d_base(r)+y*im.pitch+x*2,&p,2);
        }
    }
}
static void guards(void)
{
    for (unsigned i=0;i<5;i++) if (images[i].shadow) {
        const struct render3d_resource *r=images+i;
        for (unsigned n=0;n<4096;n++) assert(memory[r->offset+n]==0xa5 &&
            memory[r->offset+r->reserved-4096+n]==0xa5);
    }
    for (unsigned n=0;n<heap.range.first;n++) assert(memory[n]==0xa5);
}
static void differential(void)
{
    upload(); size_t n=0;
    assert(!i8103d_encode(&heap,&q,refs,words,I8103D_WORDS,&n));
    struct model_state state; assert(!model_decode(words,n,refs,&state));
    model_render(&state,memory,&fragments);
    struct render3d_job job={0};
    unsigned steps=0; while (!render3d_scalar_slice(&q,refs,&job,0)) assert(++steps<10000);
    struct i8103d_image im; assert(!i8103d_image_layout(images,&im));
    bool strict=true;
    struct i8103d_device device={.heap=heap,.width=1024,.height=1024};
    bool admitted=!i8103d_backend()->validate(&device,&q,refs);
    if (admitted) admitted_cases++;
    for (unsigned y=0;y<images[0].height;y++) for (unsigned x=0;x<images[0].width;x++) {
        unsigned at=y*images[0].width+x;
        uint16_t p,z; memcpy(&p,memory+i8103d_base(images)+y*im.pitch+x*2,2);
        memcpy(&z,memory+i8103d_base(images+1)+y*im.pitch+x*2,2);
        uint32_t a=model_decode565(p),b=((uint32_t *)images[0].shadow)[at];
        for (unsigned shift=0;shift<32;shift+=8) {
            int delta=(int)((a>>shift)&255)-(int)((b>>shift)&255); if (delta<0) delta=-delta;
            if (shift==24) { if ((unsigned)delta>max_alpha_error) max_alpha_error=(unsigned)delta; }
            else if ((unsigned)delta>max_rgb_error) max_rgb_error=(unsigned)delta;
            if (delta>2) strict=false;
            /* Exploratory error bound for these constant-UV, base-level
             * fixtures only. This does NOT loosen production admission. */
            if (shift!=24 && delta>9) {
                fprintf(stderr,"case=%u xy=%u,%u shift=%u actual=%08x scalar=%08x delta=%d blend=%u,%u,%u formats=%u,%u combine=%u,%u wrap=%u,%u\n",
                    cases,x,y,shift,a,b,delta,q.state.blend,q.state.source,q.state.destination,
                    images[2].format,images[4].format,q.state.sampler[0].combine,q.state.sampler[1].combine,
                    q.state.sampler[0].repeat_u,q.state.sampler[0].repeat_v);
                assert(delta<=9);
            }
        }
        if (admitted) {
            unsigned expected565=model_encode565(b);
            for (unsigned channel=0;channel<3;channel++) {
                unsigned shift=channel==0 ? 11 : channel==1 ? 5 : 0, mask=channel==1 ? 63 : 31;
                unsigned ca=(p>>shift)&mask,cb=(expected565>>shift)&mask,delta=ca>cb ? ca-cb : cb-ca;
                if (delta>max_native_error) max_native_error=delta;
                assert(delta<=1);
            }
        }
        unsigned expected=((uint16_t *)images[1].shadow)[at];
        unsigned error=z>expected ? z-expected : expected-z;
        if (error>max_depth_error) max_depth_error=error;
        assert(error<=1); if (error>1) strict=false;
    }
    if (!strict) strict_refusals++;
    guards(); cases++;
}
static void matrix(void)
{
    for (unsigned depth=0;depth<8;depth++) for (unsigned combine=0;combine<4;combine++)
    for (unsigned units=0;units<3;units++) for (unsigned flat=0;flat<2;flat++)
    for (unsigned perspective=0;perspective<2;perspective++) for (unsigned linear=0;linear<2;linear++) {
        setup(32,32,units,1); q.state.depth_func=depth; q.state.flat=flat;
        for (unsigned u=0;u<2;u++) { q.state.sampler[u].combine=combine; q.state.sampler[u].filter=linear; }
        if (perspective) { q.vertices[0].rhw=32768; q.vertices[1].rhw=131072; }
        differential();
    }
    for (unsigned fn=0;fn<8;fn++) {
        setup(32,32,1,1); q.state.alpha_test=1; q.state.alpha_func=fn; q.state.alpha_ref=128;
        q.state.depth_func=R3D_ALWAYS; differential();
    }
    const unsigned factors[]={R3D_ONE,R3D_ZERO,R3D_SRC_ALPHA,R3D_INV_SRC_ALPHA};
    for (unsigned src=0;src<4;src++) for (unsigned dst=0;dst<4;dst++) {
        setup(32,32,0,1); q.state.blend=1; q.state.source=factors[src]; q.state.destination=factors[dst];
        for (unsigned v=0;v<3;v++) q.vertices[v].color=0x804080c0;
        q.state.depth_func=R3D_ALWAYS; differential();
    }
    const unsigned sources[]={R3D_ONE,R3D_ZERO,R3D_SRC_ALPHA,R3D_INV_SRC_ALPHA,R3D_DST_COLOR,R3D_INV_DST_COLOR};
    const unsigned destinations[]={R3D_ONE,R3D_ZERO,R3D_SRC_ALPHA,R3D_INV_SRC_ALPHA,R3D_SRC_COLOR,R3D_INV_SRC_COLOR};
    for (unsigned src=0;src<6;src++) for (unsigned dst=0;dst<6;dst++) {
        setup(32,32,0,1); q.state.blend=1; q.state.source=sources[src]; q.state.destination=destinations[dst];
        for (unsigned i=0;i<images[0].bytes/4;i++) ((uint32_t *)images[0].shadow)[i]=0xffffffffu;
        for (unsigned v=0;v<3;v++) q.vertices[v].color=0x804080c0;
        q.state.depth_func=R3D_ALWAYS; differential();
    }
    /* Both independent maps, all six canonical formats and four combiners,
     * including negative coordinates under clamp and repeat. Constant UV
     * isolates packed-format semantics from the unqualified sampler gate. */
    for (unsigned a=0;a<6;a++) for (unsigned b=0;b<6;b++)
    for (unsigned mode=0;mode<4;mode++) for (unsigned repeat=0;repeat<2;repeat++) {
        setup(32,32,2,1); images[2].format=a; images[4].format=b;
        /* Match the service's canonical decode invariants: L8 is grayscale
         * and A8 has white RGB. Changing a format tag alone is not an upload. */
        for (unsigned u=0;u<2;u++) {
            struct render3d_resource *t=refs[u ? 4 : 2];
            uint32_t *p=t->shadow;
            for (unsigned i=0;i<t->bytes/4;i++) {
                if (t->format==R3D_L8) p[i]=i&1 ? 0xffffffffu : 0xff000000u;
                if (t->format==R3D_A8) p[i]=i&1 ? 0xffffffffu : 0x00ffffffu;
            }
        }
        q.state.depth_func=R3D_ALWAYS;
        for (unsigned u=0;u<2;u++) {
            q.state.sampler[u].combine=mode;
            q.state.sampler[u].repeat_u=q.state.sampler[u].repeat_v=repeat;
        }
        for (unsigned i=0;i<3;i++) {
            q.vertices[i].u=-24576; q.vertices[i].v=81920;
            q.uv1[i][0]=81920; q.uv1[i][1]=-24576;
        }
        differential();
    }
    setup(640,480,2,1); differential(); setup(1024,768,2,1); differential();
    for (unsigned filter=R3D_NEAREST_MIP;filter<=R3D_TRILINEAR;filter++) {
        setup(32,32,2,3); heap.device_id=0x1132;
        q.state.depth_func=R3D_ALWAYS;
        for (unsigned u=0;u<2;u++) {
            q.state.sampler[u].filter=filter; q.state.sampler[u].combine=R3D_REPLACE;
            struct render3d_resource *r=refs[u ? 4 : 2];
            for (unsigned l=0;l<3;l++) {
                unsigned end=l==2 ? r->bytes : r->level_offset[l+1];
                for (unsigned at=r->level_offset[l];at<end;at+=4)
                    *(uint32_t *)((uint8_t *)r->shadow+at)=l==0 ? 0xffff0000 : l==1 ? 0xff00ff00 : 0xff0000ff;
            }
        }
        q.vertices[0].u=q.vertices[0].v=0; q.vertices[1].u=16*65536; q.vertices[1].v=0;
        q.vertices[2].u=0; q.vertices[2].v=16*65536;
        for (unsigned i=0;i<3;i++) { q.uv1[i][0]=q.vertices[i].u; q.uv1[i][1]=q.vertices[i].v; }
        differential(); heap.device_id=0x7121;
    }
    for (unsigned winding=0;winding<2;winding++) {
        setup(32,32,2,1); q.state.depth_func=R3D_ALWAYS;
        q.state.sampler[0].filter=q.state.sampler[1].filter=R3D_BILINEAR;
        q.vertices[0].u=q.vertices[0].v=0; q.vertices[1].u=65536; q.vertices[1].v=0;
        q.vertices[2].u=0; q.vertices[2].v=65536;
        q.vertices[0].rhw=32768; q.vertices[1].rhw=131072;
        if (winding) { struct render3d_vertex v=q.vertices[1]; q.vertices[1]=q.vertices[2]; q.vertices[2]=v; }
        differential();
    }
    printf("EXPLORATORY i810 packets/scalar: cases=%u fragments=%llu max_rgb_error=%u max_alpha_error=%u max_D16_error=%u strict_2_channel_refusals=%u; no hardware qualification\n",
        cases,(unsigned long long)fragments,max_rgb_error,max_alpha_error,max_depth_error,strict_refusals);
    assert(admitted_cases>100 && max_native_error<=1);
    printf("RGB565 admitted differential: cases=%u maximum_native_LSB=%u maximum_D16_LSB=%u PASS\n",admitted_cases,max_native_error,max_depth_error);
}
static uint32_t rng(void)
{ static uint32_t seed=0x810815; seed=seed*1664525u+1013904223u; return seed; }
static void security(void)
{
    setup(32,32,2,3); upload();
    size_t n=0; assert(!i8103d_encode(&heap,&q,refs,words,I8103D_WORDS,&n));
    struct model_state state; assert(!model_decode(words,n,refs,&state));
    assert(state.map[0].levels==3 && state.map[1].levels==3 && state.stride==9);
    uint32_t before[16]; for (unsigned i=0;i<16;i++) before[i]=0xdeadbeef;
    size_t untouched=123;
    assert(i8103d_encode(&heap,&q,refs,before,16,&untouched)==-ENOSPC && untouched==123);
    for (unsigned i=0;i<16;i++) assert(before[i]==0xdeadbeef);
    for (unsigned i=0;i<10000;i++) {
        struct render3d_request saved=q;
        unsigned where=rng()%sizeof(q); ((uint8_t *)&q)[where]^=(uint8_t)(1u<<(rng()%8));
        int e=i8103d_encode(&heap,&q,refs,mutant,I8103D_WORDS,&untouched);
        if (!e) assert(!model_decode(mutant,untouched,refs,&state));
        q=saved;
    }
    unsigned rejected=0;
    for (unsigned i=0;i<10000;i++) {
        memcpy(mutant,words,n*4); mutant[rng()%n]^=rng();
        if (model_decode(mutant,n,refs,&state)) rejected++;
    }
    for (size_t i=0;i<n;i++) (void)model_decode(words,i,refs,&state);
    assert(rejected>5000);
    uint32_t old=images[0].reserved; images[0].reserved=UINT32_MAX;
    assert(i8103d_validate(&heap,&q,refs)==-EINVAL); images[0].reserved=old;
    old=images[1].offset; images[1].offset=images[0].offset;
    assert(i8103d_validate(&heap,&q,refs)==-EINVAL); images[1].offset=old;
    old=images[2].offset; images[2].offset=images[0].offset;
    assert(i8103d_validate(&heap,&q,refs)==-EINVAL); images[2].offset=old;
    q.state.alpha_test=1; q.state.alpha_ref=127;
    assert(i8103d_validate(&heap,&q,refs)==-EOPNOTSUPP);
    q.state.alpha_test=0; q.state.blend=1; q.state.source=R3D_DST_ALPHA;
    assert(i8103d_validate(&heap,&q,refs)==-EOPNOTSUPP);
    q.state.blend=0; q.flags|=R3D_CLEAR_COLOR;
    assert(!i8103d_encode(&heap,&q,refs,mutant,I8103D_WORDS,&untouched));
    q.flags&=~R3D_CLEAR_COLOR;
    q.count=R3D_VERTICES;
    for (unsigned i=3;i<R3D_VERTICES;i++) q.vertices[i]=q.vertices[i%3];
    assert(!i8103d_encode(&heap,&q,refs,mutant,I8103D_WORDS,&untouched));
    assert(!(untouched&1) && untouched>6912 && untouched*4+8<65536);
    assert(!model_decode(mutant,untouched,refs,&state) && state.count==R3D_VERTICES);
    q.state.sampler[0].filter=R3D_TRILINEAR;
    assert(i8103d_validate(&heap,&q,refs)==-EOPNOTSUPP);
    heap.device_id=0x1132; assert(!i8103d_validate(&heap,&q,refs)); heap.device_id=0x7121;
    guards();
    printf("packet/typed fuzz: 10000 mutations each, packet_rejections=%u, truncations=%zu, max_list_words=%zu, extents/overlap/alpha/atomic refusal PASS\n",rejected,n,untouched);
}
static void texture_layout(void)
{
    for (unsigned fmt=0;fmt<6;fmt++) {
        setup(32,32,1,3); images[2].format=fmt;
        uint32_t *p=images[2].shadow;
        for (unsigned i=0;i<images[2].bytes/4;i++) p[i]=0x7f123456;
        struct i8103d_image im; assert(!i8103d_image_layout(images+2,&im));
        assert(im.pitch==32 && im.level_offset[0]==0 && im.level_offset[1]==128 && im.level_offset[2]==192);
        assert(!i8103d_pack_texture(images+2,memory+images[2].offset,images[2].reserved));
        uint16_t first,last; memcpy(&first,memory+images[2].offset+4096,2);
        memcpy(&last,memory+images[2].offset+4096+192,2);
        assert(first==last);
        assert(first==(fmt==R3D_RGB565 || fmt==R3D_L8 ? 0x11aa : fmt==R3D_A8 ? 0x7fff : 0x7135));
        assert(i8103d_pack_texture(images+2,memory+images[2].offset,images[2].reserved-1)==-EINVAL);
        guards();
    }
    const unsigned shapes[][2]={{16,2},{2,16},{1,64},{64,1},{1024,1},{1,1024}};
    for (unsigned shape=0;shape<sizeof(shapes)/sizeof(*shapes);shape++) {
        setup(32,32,1,1);
        free(images[2].shadow); free(images[4].shadow); memset(images+4,0,sizeof(images[4]));
        unsigned w=shapes[shape][0],h=shapes[shape][1],levels=1;
        for (unsigned side=w>h ? w : h;side>1;side/=2) levels++;
        resource(2,R3D_TEXTURE,w,h,heap.texture_first,R3D_RGB565,levels);
        struct i8103d_image im; assert(!i8103d_image_layout(images+2,&im));
        unsigned offset=0;
        for (unsigned l=0;l<levels;l++) {
            assert(im.level_offset[l]==offset);
            uint32_t color=l&1 ? 0xffff0000u : 0xff0000ffu;
            uint32_t *p=(void *)((uint8_t *)images[2].shadow+images[2].level_offset[l]);
            for (unsigned n=0;n<w*h;n++) p[n]=color;
            offset+=im.pitch*h; w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1;
        }
        assert(im.payload==((offset+4095u)&~4095u));
        assert(!i8103d_pack_texture(images+2,memory+images[2].offset,images[2].reserved));
        w=images[2].width; h=images[2].height;
        for (unsigned l=0;l<levels;l++) {
            for (unsigned y=0;y<h;y++) for (unsigned x=0;x<im.pitch;x++) {
                uint8_t p=memory[images[2].offset+4096+im.level_offset[l]+y*im.pitch+x];
                uint16_t color=l&1 ? 0xf800u : 0x001fu;
                assert(p==(x<w*2 ? (uint8_t)(color>>((x&1)*8)) : 0xa5));
            }
            w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1;
        }
        guards();
    }
    puts("six formats, six rectangular/1D mip chains through 1024, constant pitch, row padding, conversions/guards PASS");
}
static void aliases(void)
{
    setup(32,32,2,3);
    size_t n=123;
    /* Output must never overwrite a later vertex, a referenced descriptor,
     * the resource table, the heap, a shadow, or its own receipt. */
    assert(i8103d_encode(&heap,&q,refs,(void *)&q,I8103D_WORDS,&n)==-EINVAL && n==123);
    assert(i8103d_encode(&heap,&q,refs,(void *)images,I8103D_WORDS,&n)==-EINVAL && n==123);
    assert(i8103d_encode(&heap,&q,refs,(void *)refs,I8103D_WORDS,&n)==-EINVAL && n==123);
    assert(i8103d_encode(&heap,&q,refs,(void *)&heap,I8103D_WORDS,&n)==-EINVAL && n==123);
    assert(i8103d_encode(&heap,&q,refs,images[0].shadow,I8103D_WORDS,&n)==-EINVAL && n==123);
    assert(i8103d_encode(&heap,&q,refs,words,I8103D_WORDS,(void *)words)==-EINVAL);
    assert(i8103d_encode(&heap,&q,refs,words,I8103D_WORDS,(void *)&q)==-EINVAL);
    assert(i8103d_encode(&heap,&q,refs,words,I8103D_WORDS,(void *)images)==-EINVAL);
    assert(i8103d_encode(&heap,&q,refs,words,I8103D_WORDS,(void *)refs)==-EINVAL);
    assert(i8103d_encode(&heap,&q,refs,words,I8103D_WORDS,(void *)&heap)==-EINVAL);
    assert(i8103d_encode(&heap,&q,refs,words,I8103D_WORDS,images[0].shadow)==-EINVAL);
    assert(i8103d_encode(&heap,&q,refs,(void *)((uint8_t *)words+1),I8103D_WORDS,&n)==-EINVAL);
    assert(i8103d_encode(&heap,&q,refs,(void *)(UINTPTR_MAX-3),I8103D_WORDS,&n)==-EINVAL);
    void *saved=images[0].shadow; images[0].shadow=(void *)(UINTPTR_MAX-1);
    assert(i8103d_validate(&heap,&q,refs)==-EINVAL); images[0].shadow=saved;
    assert(i8103d_pack_texture(images+2,(void *)(UINTPTR_MAX-1),images[2].reserved)==-EINVAL);
    assert(i8103d_pack_texture(images+2,images+2,images[2].reserved)==-EINVAL);
    assert(i8103d_pack_texture(images+2,images[2].shadow,images[2].reserved)==-EINVAL);
    assert(q.count==3 && images[0].shadow==saved && refs[0]==images && heap.range.first==4096);
    assert(!i8103d_encode(&heap,&q,refs,words,I8103D_WORDS,&n));
    /* Canonical texture bytes can arrive unaligned at the private packer. */
    saved=images[2].shadow;
    uint8_t *unaligned=malloc(images[2].bytes+1); assert(unaligned);
    memcpy(unaligned+1,saved,images[2].bytes); images[2].shadow=unaligned+1;
    assert(!i8103d_pack_texture(images+2,memory+images[2].offset,images[2].reserved));
    images[2].shadow=saved; free(unaligned); guards();
    puts("input/output/receipt/shadow aliases, alignment and pointer overflow refuse atomically; unaligned texture bytes PASS");
}
static void refusal(void)
{
    struct render3d_service *s=malloc(sizeof(*s)); assert(s);
    struct render3d_host host={0,allocate,deallocate,clock_us,0};
    struct render3d_family family={R3D_UNQUALIFIED,2,2048,i8103d_backend};
    render3d_init_family(s,&host,7,&family,0,heap.range);
    struct render3d_caps caps; render3d_query_caps(s,&caps); assert(!caps.hardware_features && !caps.hardware_max_size);
    struct ciuki_r3d_caps snapshot; memset(&snapshot,0xa5,sizeof(snapshot)); render3d_backend_caps(s,&snapshot);
    const struct ciuki_r3d_caps zero={0}; assert(!memcmp(&snapshot,&zero,sizeof(zero)));
    uint32_t context,target; assert(render3d_create_context(s,1,R3D_HARDWARE_REQUIRED,&context)==-EOPNOTSUPP);
    assert(!render3d_create_context(s,1,R3D_AUTO,&context)); assert(!s->contexts[0].hardware);
    assert(!render3d_create_resource(s,1,context,R3D_COLOR,8,8,0,0,&target));
    struct render3d_request *clear=calloc(1,sizeof(*clear)); assert(clear);
    clear->flags=R3D_CLEAR_COLOR; clear->target=target; clear->clear_color=0x7f123456;
    struct render3d_fence fence;
    assert(!render3d_submit(s,1,context,clear,sizeof(*clear),&fence));
    while (s->queued) assert(render3d_step(s)>=0);
    uint32_t pixels[64]; assert(!render3d_readback(s,1,context,target,pixels,sizeof(pixels)));
    for (unsigned i=0;i<64;i++) assert(pixels[i]==clear->clear_color);
    assert(!render3d_wait(s,1,context,fence,0)); assert(!render3d_close(s) && !s->ram_bytes);
    free(clear); free(s);
    puts("unqualified native snapshot=zero, REQUIRED refusal, AUTO scalar/fences/readback PASS");
}
int main(void)
{
    setvbuf(stdout,0,_IONBF,0);
    i8103d_precision_gate=true; /* fx-trust-hw: the cases test the oracle */
    memory=malloc(heap.range.first+heap.range.bytes); assert(memory);
    texture_layout(); matrix(); security(); aliases(); refusal(); cleanup(); free(memory);
    return 0;
}
