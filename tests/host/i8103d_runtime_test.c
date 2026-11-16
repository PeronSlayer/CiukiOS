/* Independent packet engine through the real guarded backend/qualification.
 * No scalar calls in the fake engine. GPL-2.0-only. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* Host libc wait macros collide with the target ABI under _GNU_SOURCE. */
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include "../../src/kernel/drivers/video/i810/i8103d.h"
#include "../../src/kernel/drivers/video/render3d_transport.h"
#include "i8103d_model.h"
static struct i8103d_device device;
static uint8_t *memory;
static uint32_t fence_regs[3];
static unsigned enters,leaves,begins,finishes,checks,writes,faults,hang,corrupt,fail_begin,fail_finish,drop;
static uint64_t fragments;
static bool active;
static void *allocate(void *ctx,size_t bytes) { (void)ctx; return calloc(1,bytes); }
static void release(void *ctx,void *p) { (void)ctx; free(p); }
static uint64_t now(void *ctx) { (void)ctx; return 0; }
static int enter(void *ctx,uint32_t generation) { (void)ctx; assert(generation==device.generation); enters++; return 0; }
static void leave(void *ctx) { (void)ctx; leaves++; }
static int begin(void *ctx)
{ (void)ctx; assert(!active); begins++; active=true; return fail_begin ? -EIO : 0; }
static int fence(void *ctx,unsigned n,uint32_t value)
{ (void)ctx; assert(active && n<3 && value&1); fence_regs[n]=value; return 0; }
static void range(uint32_t offset,unsigned bytes)
{
    assert(active && (bytes==2 || bytes==4) && !(offset&(bytes-1)) && offset>=device.heap.range.first &&
        (uint64_t)offset+bytes<=device.heap.range.first+device.heap.range.bytes);
}
static uint32_t read_memory(void *ctx,uint32_t offset,unsigned bytes)
{ (void)ctx; range(offset,bytes); uint32_t value=0; memcpy(&value,memory+offset,bytes); return value; }
static void write_memory(void *ctx,uint32_t offset,uint32_t value,unsigned bytes)
{ (void)ctx; range(offset,bytes); memcpy(memory+offset,&value,bytes); writes++; }
static int decode(const uint32_t *p,size_t n,struct model_state *state)
{
    /* Reconstruct descriptors from wire packets and installed fences; the
     * engine receives neither native requests nor service descriptors. */
    struct render3d_resource resources[R3D_REFS]={0},*refs[R3D_REFS]={0};
    unsigned width=0,height=0;
    for (size_t i=0;i<n;i++) {
        if (p[i]==0x7d800003 && n-i>=5) { width=(p[i+3]&65535)+1; height=(p[i+3]>>16)+1; }
        if ((p[i]&0xff000000u)==0x7f000000u) break;
    }
    for (size_t i=0;i<n;) {
        uint32_t word=p[i++];
        if (word==0x0a800000 || word==0x0b000000) {
            assert(i<n); unsigned index=word==0x0b000000 ? 1 : 0;
            uint32_t base=p[i++]&~4095u;
            resources[index]=(struct render3d_resource){.kind=index ? R3D_D16 : R3D_COLOR565,
                .width=width,.height=height,.offset=base-4096}; refs[index]=resources+index;
        } else if (word==0x7d000002) {
            assert(n-i>=3); unsigned u=p[i]>>28,index=u ? 4 : 2; assert(u<2);
            resources[index]=(struct render3d_resource){.kind=R3D_TEXTURE,.width=1u<<(p[i+1]&15),
                .height=1u<<((p[i+1]>>16)&15),.offset=p[i+2]-4096,.reserved=4*1024*1024};
            refs[index]=resources+index; i+=3;
        } else if (word==0x7d800003) i+=4;
        else if (word==0x7d850000 || word==0x7d830000) i++;
        else if ((word&0xff000000u)==0x7f000000u) i+=(word&0x3ffffu)+1;
        else if ((word&0xfffe0000u)==0x7c180000u) {
            unsigned index=word&0x10000 ? 4 : 2; resources[index].levels=(word&15)+1;
        }
        assert(i<=n);
    }
    int e=model_decode(p,n,refs,state); if (e) return e;
    unsigned fence=0;
    for (unsigned i=0;i<2;i++) if (refs[i]) {
        uint32_t value=fence_regs[fence++],base=value&0x03f80000u;
        assert((i ? state->depth : state->dest)==base);
        assert((128u<<((value>>4)&7))==state->pitch);
    }
    return 0;
}
/* fx-trust-hw: numeric biases for the full-mode (failed_phase>84) and Q1 scenes. */
static unsigned color_bias,color_bias_minimum;
static int submit(void *ctx,const uint32_t *p,size_t n)
{
    (void)ctx; assert(active);
    if (hang) return -ETIMEDOUT;
    struct model_state state; assert(!decode(p,n,&state));
    model_color_bias=device.failed_phase>84 ? color_bias : color_bias_minimum;
    if (!drop) model_render(&state,memory,&fragments);
    model_color_bias=0;
    if (corrupt) memory[device.heap.range.first]^=1;
    return 0;
}
static int finish(void *ctx,const uint32_t *p,size_t n)
{
    (void)ctx; finishes++;
    if (fail_finish || hang) return -EIO;
    if (active && !fail_begin) {
        struct model_state state; assert(!decode(p,n,&state) && !state.count);
    }
    memset(fence_regs,0,sizeof(fence_regs)); active=false; return 0;
}
static int idle(void *ctx) { (void)ctx; return active || hang ? -EIO : 0; }
static int check2d(void *ctx) { (void)ctx; if (active) return -EIO; checks++; return 0; }
static void fault(void *ctx) { (void)ctx; faults++; }
static void setup(unsigned width,unsigned height)
{
    memset(memory,0xa5,32*1024*1024);
    device=(struct i8103d_device){.heap={{4096,32*1024*1024-4096},24*1024*1024,0x1132},
        .generation=9,.width=width,.height=height,
        .io={0,enter,leave,begin,fence,read_memory,write_memory,submit,finish,idle,check2d,fault}};
    enters=leaves=begins=finishes=checks=writes=faults=hang=corrupt=fail_begin=fail_finish=drop=0;
    active=false;
}
static unsigned presented;
static int present_copy(void *ctx,uint32_t pid,const struct ciuki_w32_render3d_args *a,const void *data,uint32_t bytes)
{
    if (!data) return -EOPNOTSUPP;
    (void)ctx; assert(pid==1 && a->token==1 && bytes==64*64*4);
    const uint32_t *pixels=data;
    for (unsigned i=0;i<64*64;i++) assert(pixels[i]==0xff103452);
    presented++; return 0;
}
static void service(void)
{
    setup(64,64);
    const struct render3d_host host={0,allocate,release,now,0};
    assert(!i8103d_probe(&device,&host));
    struct render3d_service *s=calloc(1,sizeof(*s)); assert(s);
    render3d_init(s,&host,9,i8103d_backend(),&device,device.heap.range);
    struct ciuki_r3d_caps caps; render3d_backend_caps(s,&caps);
    assert(caps.color_formats==CIUKI_R3D_RGB565 && caps.filters==1 && !(caps.blend_factors&(1u<<R3D_DST_ALPHA)));
    uint32_t context,color,depth,linear;
    assert(!render3d_create_context(s,1,R3D_HARDWARE_REQUIRED,&context));
    assert(!render3d_create_resource(s,1,context,R3D_COLOR565,64,64,0,0,&color));
    assert(!render3d_create_resource(s,1,context,R3D_D16,64,64,0,0,&depth));
    assert(!render3d_create_resource(s,1,context,R3D_LINEAR565,64,64,0,0,&linear));
    struct render3d_request *q=calloc(1,sizeof(*q)); assert(q);
    *q=(struct render3d_request){.flags=R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_COPY,
        .target=color,.depth=depth,.copy_target=linear,.clear_color=0x41123456,.clear_depth=65535};
    struct render3d_fence receipt;
    assert(!render3d_submit(s,1,context,q,sizeof(*q),&receipt));
    while (s->queued) assert(render3d_step(s)>=0);
    assert(!render3d_wait(s,1,context,receipt,0));
    uint32_t pixels[64*64];
    assert(!render3d_readback(s,1,context,linear,pixels,sizeof(pixels)));
    for (unsigned i=0;i<64*64;i++) assert(pixels[i]==0xff103452);
    struct render3d_transport transport={s,0,present_copy};
    struct ciuki_w32_render3d_args args={.action=CIUKI_R3D_PRESENT,.generation=9,.context=context,
        .resource=linear,.token=1,.width=64,.height=64,.pitch=256,.bytes=sizeof(pixels),
        .sequence_lo=(uint32_t)receipt.sequence,.ordinal_lo=(uint32_t)receipt.ordinal};
    assert(!render3d_transport_dispatch(&transport,1,&args,pixels,sizeof(pixels)) && presented==1);
    args.resource=color;
    assert(render3d_transport_dispatch(&transport,1,&args,pixels,sizeof(pixels))==-EINVAL && presented==1);
    assert(!render3d_close(s) && !s->ram_bytes); free(s); free(q);
    assert(enters==leaves && begins==finishes);
}
static void eviction(void)
{
    setup(64,64); device.heap.texture_first=32*1024*1024-I8103D_TEXTURE_MIN;
    const struct render3d_host host={0,allocate,release,now,0};
    assert(!i8103d_probe(&device,&host));
    struct render3d_service *s=calloc(1,sizeof(*s)); assert(s);
    render3d_init(s,&host,9,i8103d_backend(),&device,device.heap.range);
    uint32_t context,color,depth,textures[18];
    assert(!render3d_create_context(s,1,R3D_HARDWARE_REQUIRED,&context));
    assert(!render3d_create_resource(s,1,context,R3D_COLOR565,64,64,0,0,&color));
    assert(!render3d_create_resource(s,1,context,R3D_D16,64,64,0,0,&depth));
    uint16_t pixels[64*64];
    struct render3d_texture_desc tex={.format=R3D_RGB565,.width=64,.height=64,.levels=1,
        .image={{pixels,sizeof(pixels),128}}};
    for (unsigned i=0;i<18;i++) {
        for (unsigned j=0;j<64*64;j++) pixels[j]=(uint16_t)(0x20u+i*0x400u);
        assert(!render3d_create_texture(s,1,context,&tex,textures+i));
    }
    struct render3d_request *q=calloc(1,sizeof(*q)); assert(q);
    q->flags=R3D_TEXTURED|R3D_DEPTH_TEST|R3D_DEPTH_WRITE; q->target=color; q->depth=depth;
    q->state.depth_func=R3D_ALWAYS; q->count=3;
    for (unsigned i=0;i<3;i++) q->vertices[i]=(struct render3d_vertex){.x=i==1 ? 8*65536 : 0,
        .y=i==2 ? 8*65536 : 0,.rhw=65536,.color=0xffffffff,.u=512,.v=1536,.z=1000};
    for (unsigned i=0;i<19;i++) {
        unsigned which=i==18 ? 0 : i; q->texture=textures[which];
        struct render3d_fence f; assert(!render3d_submit(s,1,context,q,sizeof(*q),&f));
        while (s->queued) assert(render3d_step(s)>=0);
        assert(!render3d_wait(s,1,context,f,0));
        uint32_t output[64*64]; assert(!render3d_readback(s,1,context,color,output,sizeof(output)));
        assert(output[0]==i8103d_expand565((uint16_t)(0x20u+which*0x400u)));
        if (i==17) assert(!s->contexts[0].resources[2].offset && !s->contexts[0].resources[2].resident);
    }
    assert(s->contexts[0].resources[2].resident && s->contexts[0].resources[2].offset);
    assert(!render3d_close(s) && !s->ram_bytes); free(s); free(q);
    puts("i810 immutable RGB565 textures: 256-KiB fence-aware LRU pool, eviction/reupload, 19 GPU draws, native pixels PASS");
}
/* fx-trust-hw, owner decision 2026-11-10: with i8103d_precision_gate off a
 * full-mode numeric difference from the scalar model is diagnostics (3D
 * qualifies); with it on it refuses; the minimum, a guard overrun or a hang
 * still refuse 3D. */
static void nogate(const struct render3d_host *host)
{
    for (unsigned variant=0;variant<5;variant++) {
        i8103d_precision_gate=variant==1;
        setup(320,200);
        color_bias=variant<2 ? 3 : 0;
        if (variant==2) corrupt=1;
        if (variant==3) hang=1;
        if (variant==4) color_bias_minimum=3; /* the minimum still decides */
        int e=i8103d_probe(&device,host);
        printf("i810 nogate variant=%u: e=%d qualified=%u mismatches=%u color_lsb=%u lost=%u\n",variant,e,device.qualified,
            device.oracle_mismatches,device.max_color_error,device.lost);
        if (!variant || variant==4) assert(!e && device.qualified && device.oracle_mismatches && device.max_color_error>1 && !device.lost);
        else assert(e<0 && !device.qualified);
        if (variant==2 || variant==3) assert(device.lost);
        assert(enters==leaves);
        color_bias=color_bias_minimum=0;
    }
    i8103d_precision_gate=true;
    puts("i810 owner decision 2026-11-10: full-mode reference mismatch is diagnostics, guard/hang faults still disable 3D PASS");
}
int main(void)
{
    setvbuf(stdout,0,_IONBF,0); memory=malloc(32*1024*1024); assert(memory);
    struct render3d_host host={0,allocate,release,now,0};
    /* The existing cases test the oracle itself (fx-trust-hw). */
    i8103d_precision_gate=true;
    nogate(&host);
    setup(320,200);
    assert(!i8103d_probe(&device,&host));
    assert(device.qualified && !device.lost && checks==168 && enters==leaves && begins==finishes && device.triangles==848);
    printf("i810 runtime: minimum/full-mode 168 phase scenes, RGB565/D16 scalar oracle, two stages, guards, copy, baseline, 2D checks; GPU triangles=%llu fragments=%llu PASS\n",
        (unsigned long long)device.triangles,(unsigned long long)fragments);
    for (unsigned kind=0;kind<5;kind++) {
        setup(64,64);
        if (kind==0) fail_begin=1;
        if (kind==1) fail_finish=1;
        if (kind==2) corrupt=1;
        if (kind==3) hang=1;
        if (kind==4) drop=1; /* restored, idle, 2D check passes, wrong pixels */
        assert(i8103d_probe(&device,&host)<0 && !device.qualified && enters==leaves);
        /* fx-3dquar: an unrestored ring, a guard overrun or a hang charges
         * the 2D owner; a refused begin or wrong pixels refuse 3D only. */
        if (kind>=1 && kind<=3) assert(device.lost && faults && !device.contained && !device.refused);
        else assert(begins==finishes && !active && !device.lost && !faults && device.refused && device.contained);
    }
    /* fx-3dquar: a run-time loss with nothing borrowed is contained: 3D
     * lost, the 2D owner not charged. */
    setup(64,64); i8103d_backend()->quarantine(&device);
    assert(device.lost && device.contained && !device.refused && !faults);
    service(); eviction(); free(memory);
    puts("i810 runtime: failed begin/baseline restore/guard/timeout containment, current generation caps, service/fences/readback PASS");
    return 0;
}
/* Reuse the independent engine in the production GL/GDI/wire fixture. */
void i810_model_setup(struct render3d_service *s,const struct render3d_host *host,unsigned width,unsigned height)
{
    assert(!memory); memory=malloc(32*1024*1024); assert(memory); setup(width,height);
    device.generation=42;
    const struct render3d_host probe_host={0,allocate,release,now,0};
    assert(!i8103d_probe(&device,&probe_host));
    device.triangles=device.submissions=0; writes=0; fragments=0;
    render3d_init(s,host,42,i8103d_backend(),&device,device.heap.range); device.consumer=s;
}
void i810_model_finish(void) { assert(!active); free(memory); memory=0; }
unsigned i810_model_draws(void) { return (unsigned)device.triangles; }
unsigned i810_model_writes(void) { return writes; }
uint64_t i810_model_fragments(void) { return fragments; }
