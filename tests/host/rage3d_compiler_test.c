/* Independent register decoder/goldens, not a Rage 128 rasterizer model.
 * GPL-2.0-only. No silicon or replay GPU-count claim is made. */
#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include "../../src/kernel/drivers/video/rage128/rage3d.h"
#include "../../src/kernel/drivers/video/render3d_transport.h"
static struct render3d_request q;
static struct r1283d_device d;
static struct render3d_resource records[5],*refs[5];
static uint8_t shadow[1]; /* compiler must never dereference pixel data */
static uint32_t stream[128],regs[0x2000/4];
static unsigned words,checks;
static uint32_t random_state=0x128a731bu;
static uint32_t random32(void)
{ random_state^=random_state<<13; random_state^=random_state>>17; random_state^=random_state<<5; return random_state; }
static struct render3d_resource texture(unsigned w,unsigned h,unsigned levels,unsigned format)
{
    struct render3d_resource r={.kind=R3D_TEXTURE,.width=w,.height=h,.pitch=w*4,
        .hardware=true,.shadow=shadow,.format=format,.levels=levels};
    for (unsigned l=0;l<levels;l++) {
        r.level_offset[l]=r.bytes; r.bytes+=w*h*4;
        w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1;
    }
    return r;
}
static void fixture(void)
{
    d=(struct r1283d_device){.heap={0x100000,16*1024*1024},.texture_bytes=4*1024*1024,.width=1024,.height=768};
    memset(&q,0,sizeof(q)); memset(records,0,sizeof(records));
    uint32_t at=d.heap.first,pool=at+d.heap.bytes-d.texture_bytes;
    for (unsigned i=0;i<5;i++) {
        refs[i]=&records[i];
        if (i==2 || i==4) records[i]=texture(i==2 ? 256 : 128,i==2 ? 256 : 64,i==2 ? 9 : 8,0);
        else records[i]=(struct render3d_resource){.kind=i==1 ? R3D_D16 : i==3 ? R3D_LINEAR_COLOR : R3D_COLOR,
            .width=32,.height=32,.pitch=i==1 ? 64 : 128,.bytes=i==1 ? 2048 : 4096,.hardware=true,.shadow=shadow};
        assert(!r1283d_layout(&d,refs[i]));
        if (i==2 || i==4) { records[i].offset=pool; pool+=records[i].reserved; }
        else { records[i].offset=at; at+=records[i].reserved; }
    }
    q.flags=R3D_ALL_FEATURES; q.count=3; q.clear_depth=65535;
    q.vertices[0]=(struct render3d_vertex){0,0,32768,65536,0xff123456,0,0};
    q.vertices[1]=(struct render3d_vertex){32<<16,0,32768,131072,0xffabcdef,65536,0};
    q.vertices[2]=(struct render3d_vertex){0,32<<16,32768,32768,0xff998877,0,65536};
    assert(!r1283d_validate(&d,&q,refs));
}
static void decode(void)
{
    assert(!(words%2) && words<=128);
    memset(regs,0xa7,sizeof(regs));
    bool seen[0x2000/4]={0};
    for (unsigned i=0;i<words;i+=2) {
        /* PACKET0, count=0: one payload, no ONE_REG_WR and no reserved bits. */
        assert(!(stream[i]&~0x7ffu));
        unsigned r=stream[i]; assert(!seen[r]); seen[r]=true; regs[r]=stream[i+1];
        assert((r>=0x1c80/4 && r<=0x1ce4/4) || (r>=0x1d00/4 && r<=0x1d44/4) ||
            r==0x1a00/4 || r==0x1bc4/4 || r==0x71c/4 || r==0x1bcc/4 || r==0x16cc/4);
    }
    assert(regs[0x1c80/4]==((4u<<21)|((records[0].offset+4096)>>5)));
    assert(regs[0x1c88/4]==0 && regs[0x1c8c/4]==0x1f001f);
    assert(regs[0x1c90/4]==records[1].offset+4096);
    assert(regs[0x1c94/4]==4); /* proposed linear pitch, never hardware admitted */
    assert(regs[0x1c84/4]==0x7acc36da);
    assert(regs[0x1a00/4]==0xc701018a);
    assert(regs[0x1bc4/4]==0xf4020 && regs[0x71c/4]==0x43df);
    assert(regs[0x1d44/4]==UINT32_MAX && regs[0x16cc/4]==UINT32_MAX);
}
static unsigned compare_code(unsigned c)
{
    switch(c) {
    case R3D_NEVER:return 0; case R3D_LESS:return 1; case R3D_LEQUAL:return 2;
    case R3D_EQUAL:return 3; case R3D_GEQUAL:return 4; case R3D_GREATER:return 5;
    case R3D_NOTEQUAL:return 6; default:return 7;
    }
}
static unsigned blend_code(unsigned c)
{
    switch(c) {
    case R3D_ZERO:return 0; case R3D_ONE:return 1; case R3D_SRC_COLOR:return 2;
    case R3D_INV_SRC_COLOR:return 3; case R3D_SRC_ALPHA:return 4; case R3D_INV_SRC_ALPHA:return 5;
    case R3D_DST_ALPHA:return 6; case R3D_INV_DST_ALPHA:return 7; case R3D_DST_COLOR:return 8;
    default:return 9;
    }
}
static void states(void)
{
    fixture();
    for (unsigned depth=0;depth<8;depth++) for (unsigned alpha=0;alpha<8;alpha++)
    for (unsigned source=0;source<10;source++) for (unsigned dest=0;dest<10;dest++) {
        if (source==R3D_SRC_COLOR || source==R3D_INV_SRC_COLOR || dest==R3D_DST_COLOR || dest==R3D_INV_DST_COLOR) continue;
        q.state.depth_func=depth; q.state.alpha_func=alpha; q.state.alpha_test=1; q.state.alpha_ref=173;
        q.state.blend=1; q.state.source=source; q.state.destination=dest;
        assert(!r1283d_compile_state(&d,&q,refs,stream,&words)); decode();
        assert(!r1283d_check_state_stream(&d,&q,refs,stream,words));
        assert(((regs[0x1c98/4]>>4)&7)==compare_code(depth));
        assert(((regs[0x1ca0/4]>>24)&7)==compare_code(alpha));
        assert((regs[0x1ca0/4]&255)==173);
        assert(((regs[0x1ca0/4]>>16)&15)==blend_code(source));
        assert(((regs[0x1ca0/4]>>20)&15)==blend_code(dest));
        assert(regs[0x1c9c/4]&0x600);
        checks++;
    }
    for (unsigned f=0;f<6;f++) for (unsigned m=0;m<4;m++) for (unsigned s=0;s<2;s++)
    for (unsigned filter=0;filter<5;filter++) for (unsigned wrap=0;wrap<4;wrap++) {
        fixture();
        records[s ? 4 : 2].format=f;
        q.state.sampler[s]=(struct render3d_sampler){m,filter,wrap&1,wrap>>1};
        if (f==R3D_A8 && m==R3D_DECAL) { assert(r1283d_compile_state(&d,&q,refs,stream,&words)==-EOPNOTSUPP); continue; }
        assert(!r1283d_compile_state(&d,&q,refs,stream,&words)); decode();
        uint32_t c=regs[(s ? 0x1d04 : 0x1cb4)/4],t=regs[(s ? 0x1d00 : 0x1cb0)/4];
        unsigned rgb= c&15, a=(c>>14)&15;
        bool alpha=f==R3D_A8,rgb_only=f==R3D_RGB565 || f==R3D_L8;
        if (m==R3D_REPLACE) { assert(rgb==(alpha ? 2u : 0u)); assert(a==(rgb_only ? 2u : 0u)); }
        if (m==R3D_MODULATE) { assert(rgb==(alpha ? 2u : 3u)); assert(a==(rgb_only ? 2u : 3u)); }
        if (m==R3D_DECAL) { assert(rgb==(rgb_only ? 0u : 9u)); assert(a==2); }
        if (m==R3D_ADD) { assert(rgb==(alpha ? 2u : 6u)); assert(a==(rgb_only ? 2u : 3u)); }
        assert(((c>>10)&15)==(s ? 8u : 4u));
        assert(((c>>25)&7)==(s ? 4u : 2u));
        assert(((t>>8)&3)==((wrap&1) ? 0u : 2u));
        assert(((t>>11)&3)==((wrap&2) ? 0u : 2u));
        assert(((t>>16)&15)==6); /* all canonical texture pixels expanded */
        const unsigned expected_filters[]={0,1,2,3,5};
        assert(((t>>1)&7)==expected_filters[filter]);
        if (filter<R3D_NEAREST_MIP) {
            uint32_t sizes=regs[0x1cb8/4]>>(s*16);
            assert(((sizes>>12)&15)==((sizes>>4)&15));
            for (unsigned bank=0;bank<R3D_MIPS;bank++)
                assert(regs[((s ? 0x1d08 : 0x1cbc)+4*bank)/4]==records[s ? 4 : 2].offset+4096);
        }
        checks++;
    }
    printf("PASS %u independent register-state cases (no raster or GPU claim)\n",checks);
}
static uint32_t float_bits(float f) { uint32_t n; memcpy(&n,&f,4); return n; }
static void vertices(void)
{
    for (unsigned i=0;i<200000;i++) {
        int32_t v=(int32_t)random32(); unsigned frac=random32()%32;
        assert(r1283d_fixed_ieee(v,frac)==float_bits((float)ldexp((double)v,-(int)frac)));
    }
    assert(r1283d_fixed_ieee(INT32_MIN,0)==0xcf000000u);
    assert(!r1283d_fixed_ieee(1,32));
    fixture(); uint32_t v[27]; unsigned count=0,format=0;
    for (unsigned z=0;z<65536;z++) {
        q.vertices[0].z=z;
        assert(!r1283d_vertex_words(&q,0,v,&count,&format));
        assert(count==27 && format==0x189);
        assert(v[2]==float_bits((float)((double)z/65535.0)));
        assert(v[0]==0 && v[1]==0x3e000000 && v[3]==0x3f800000 && v[4]==0xff123456);
    }
    q.state.flat=1; q.flat_color[0]=0x12345678;
    assert(!r1283d_vertex_words(&q,0,v,&count,&format));
    assert(v[4]==0x12345678 && v[13]==0x12345678 && v[22]==0x12345678);
    memset(v,0xa5,sizeof(v)); count=format=0xabcdef;
    assert(r1283d_vertex_words(&q,UINT_MAX,v,&count,&format)==-EINVAL);
    assert(count==0xabcdef && v[0]==0xa5a5a5a5);
    puts("PASS 200000 IEEE conversions and all 65536 normalized D16 values");
}
static void primitives(void)
{
    const struct render3d_extent dma={0x02000000,32768};
    uint32_t p[5];
    for (unsigned stages=1;stages<=2;stages++) for (unsigned count=3;count<=768;count+=3) {
        unsigned format=stages==2 ? 0x189 : 0x89;
        assert(!r1283d_primitive_packet(dma,dma.first,count,format,p));
        /* Decode independent fields, including vertex-walk mode, rather than
         * accepting any arbitrary ring or indirect-buffer packet. */
        assert((p[0]&0xc0000000u)==0xc0000000u);
        assert(((p[0]>>16)&0x3fff)==3 && (p[0]&0xffff)==0x2300);
        assert(p[1]==dma.first && p[2]==count && p[3]==format);
        assert((p[4]&0xffff)==0x24 && (p[4]>>16)==count);
        assert((uint64_t)p[1]+p[2]*(stages==2 ? 36u : 28u)<=dma.first+dma.bytes);
    }
    memset(p,0xa5,sizeof(p));
    assert(r1283d_primitive_packet(dma,dma.first+32768,3,0x89,p)==-EINVAL);
    assert(r1283d_primitive_packet(dma,dma.first+4,3,0x89,p)==-EINVAL);
    assert(r1283d_primitive_packet(dma,dma.first,769,0x89,p)==-EINVAL);
    assert(r1283d_primitive_packet(dma,dma.first,3,0x88,p)==-EINVAL);
    assert(r1283d_primitive_packet((struct render3d_extent){UINT32_MAX-4095,8192},dma.first,3,0x89,p)==-EINVAL);
    for (unsigned i=0;i<5;i++) assert(p[i]==0xa5a5a5a5);
    puts("PASS 512 Linux memory-vertex packet goldens and DMA-range rejection (no DMA issued)");
}
static void layouts(void)
{
    unsigned cases=0;
    for (unsigned x=0;x<=10;x++) for (unsigned y=0;y<=10;y++) {
        unsigned last=x>y ? x : y;
        for (unsigned l=1;l<=last+1;l++) {
            struct render3d_resource r=texture(1u<<x,1u<<y,l,0);
            struct r1283d_texture_layout t;
            assert(!r1283d_texture_layout(&r,&t));
            unsigned w=r.width,h=r.height,at=0;
            for (unsigned level=0;level<l;level++) {
                assert(t.offset[l-1-level]==at);
                at=(at+w*h*4+31)&~31u; w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1;
            }
            assert(t.bytes==((at+4095)&~4095u));
            assert(t.size_pitch==(x|(last<<4)|(y<<8)|((last+1-l)<<12)));
            cases++;
        }
    }
    printf("PASS %u rectangular texture/mip layout cases\n",cases);
}
static void fuzz(void)
{
    fixture();
    assert(!r1283d_compile_state(&d,&q,refs,stream,&words));
    for (unsigned i=0;i<20000;i++) {
        unsigned at=random32()%words,bit=random32()%32;
        stream[at]^=1u<<bit;
        assert(r1283d_check_state_stream(&d,&q,refs,stream,words)==-EINVAL);
        stream[at]^=1u<<bit;
    }
    assert(r1283d_check_state_stream(&d,&q,refs,stream,words-1)==-EINVAL);
    assert(r1283d_check_state_stream(&d,&q,refs,stream,129)==-EINVAL);
    assert(r1283d_check_state_stream(&d,&q,refs,NULL,0)==-EINVAL);
    static struct render3d_request changed;
    uint32_t rejected[128];
    for (unsigned i=0;i<20000;i++) {
        changed=q; unsigned at=random32()%sizeof(changed);
        ((uint8_t *)&changed)[at]^=(uint8_t)(1u<<(random32()%8));
        unsigned n=0xabcdef; memset(rejected,0xa5,sizeof(rejected));
        int e=r1283d_compile_state(&d,&changed,refs,rejected,&n);
        if (e) { assert(n==0xabcdef); for (unsigned j=0;j<128;j++) assert(rejected[j]==0xa5a5a5a5); }
        else assert(!r1283d_check_state_stream(&d,&changed,refs,rejected,n));
    }
    for (unsigned i=0;i<5;i++) {
        struct render3d_resource saved=records[i];
        records[i].offset=UINT32_MAX-4095; assert(r1283d_validate(&d,&q,refs)); records[i]=saved;
        records[i].reserved+=4096; assert(r1283d_validate(&d,&q,refs)); records[i]=saved;
        records[i].pitch++; assert(r1283d_validate(&d,&q,refs)); records[i]=saved;
        records[i].width=UINT32_MAX; assert(r1283d_validate(&d,&q,refs)); records[i]=saved;
        records[i].offset=records[0].offset; if (i) assert(r1283d_validate(&d,&q,refs)); records[i]=saved;
        records[i].shadow=NULL; assert(r1283d_validate(&d,&q,refs)); records[i]=saved;
    }
    d.heap.bytes=UINT32_MAX; assert(r1283d_validate(&d,&q,refs));
    puts("PASS 20000 packet mutations, 20000 validator mutations, forged extents and atomic rejection");
}
static unsigned allocations;
static void *allocate(void *ctx,size_t bytes) { (void)ctx; void *p=calloc(1,bytes); if (p) allocations++; return p; }
static void release(void *ctx,void *p) { (void)ctx; if (p) allocations--; free(p); }
static uint64_t now(void *ctx) { (void)ctx; return 0; }
static void fallback(void)
{
    static struct render3d_service service;
    const struct render3d_backend *b=r1283d_backend();
    const struct render3d_host host={.alloc=allocate,.free=release,.now_us=now};
    /* Even a mistaken descriptor promotion cannot expose this compiler. */
    const struct render3d_family family={.status=R3D_UNQUALIFIED,.backend=r1283d_backend};
    for (unsigned i=0;i<3;i++) {
        fixture();
        render3d_init_family(&service,&host,i==2 ? UINT32_MAX : i,&family,&d,d.heap);
        struct ciuki_r3d_caps caps; memset(&caps,0xff,sizeof(caps)); render3d_backend_caps(&service,&caps);
        const uint8_t *bytes=(const void *)&caps; for (unsigned n=0;n<sizeof(caps);n++) assert(!bytes[n]);
        assert(!b->qualified(&d,i));
        struct render3d_caps native;
        render3d_query_caps(&service,&native);
        assert(!native.hardware_features && !native.hardware_max_size);
        assert(b->enter(&d)==-EOPNOTSUPP && b->idle(&d)==-EOPNOTSUPP);
        assert(b->execute(&d,&q,refs)==-EOPNOTSUPP);
        const struct r1283d_device saved=d;
        b->leave(&d); b->quarantine(&d);
        assert(!memcmp(&d,&saved,sizeof(d)));
        struct render3d_transport transport={.service=&service};
        for (unsigned format=0;format<2;format++) {
            struct ciuki_w32_render3d_args wire={.action=CIUKI_R3D_QUERY,
                .width=1024,.height=768,.format=CIUKI_R3D_ARGB8888,
                .kind=CIUKI_R3D_D16,.levels=format ? 8 : 0,.bytes=sizeof(caps)};
            memset(&caps,0xff,sizeof(caps));
            assert(!render3d_transport_dispatch(&transport,7,&wire,&caps,sizeof(caps)));
            assert(caps.version==CIUKI_R3D_VERSION && caps.generation==service.generation);
            assert(!caps.features && !caps.max_size && !caps.texture_bytes);
        }
        if (!i) { assert(!render3d_close(&service)); continue; }
        unsigned context;
        assert(render3d_create_context(&service,7,R3D_HARDWARE_REQUIRED,&context)==-EOPNOTSUPP);
        assert(!render3d_create_context(&service,7,R3D_AUTO,&context));
        assert(!service.contexts[0].hardware);
        unsigned target;
        assert(!render3d_create_resource(&service,7,context,R3D_COLOR,32,32,0,0,&target));
        memset(&q,0,sizeof(q)); q.flags=R3D_CLEAR_COLOR; q.target=target; q.clear_color=0xffabcdef;
        struct render3d_fence f;
        assert(!render3d_submit(&service,7,context,&q,sizeof(q),&f));
        while (service.queued) assert(render3d_step(&service)==1);
        assert(!render3d_wait(&service,7,context,f,0));
        static uint32_t pixels[32*32];
        assert(!render3d_readback(&service,7,context,target,pixels,sizeof(pixels)));
        for (unsigned n=0;n<32*32;n++) assert(pixels[n]==0xffabcdef);
        assert(!render3d_close(&service) && !allocations);
    }
    puts("PASS software-only capability snapshots, required-hardware refusal, AUTO rendering and fences");
}
int main(void)
{ states(); vertices(); primitives(); layouts(); fuzz(); fallback(); return 0; }
