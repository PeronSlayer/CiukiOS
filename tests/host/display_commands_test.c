/* Literal Part C goldens plus the production registry/presenter fake adapter.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_DRIVER_NO_MAIN
#define DISPLAY_DRIVER_FAKE_LOADER 1   /* fx-kmod K2: the adapter is a manifest stub reached through the fake loader */
#include "display_driver_test.c"
#undef main
#include <assert.h>
static uint8_t dest_store[8192], source_store[8192], pristine[8192];
static unsigned vectors;
static struct swdib_target destination, source;
static uint32_t get(const struct swdib_target *t, unsigned x, unsigned y)
{
    const struct fb_device *d=&t->device; const uint8_t *p=d->mapped+y*d->pitch+x*(d->bpp/8);
    unsigned value=0; for (unsigned i=0;i<d->bpp/8;i++) value|=(unsigned)p[i]<<(i*8); return value;
}
static void raw(const struct swdib_target *t, unsigned x, unsigned y, uint32_t value)
{
    uint8_t *p=t->device.mapped+y*t->device.pitch+x*(t->device.bpp/8);
    for (unsigned i=0;i<t->device.bpp/8;i++) p[i]=(uint8_t)(value>>(i*8));
}
static void rgb(const struct swdib_target *t, unsigned x, unsigned y, uint32_t value)
{ raw(t,x,y,swdib_pack(&t->device,value)); }
static void expect(unsigned x, unsigned y, uint32_t value)
{ CHECK(get(&destination,x,y)==swdib_pack(&destination.device,value)); vectors++; }
static void guards(void)
{
    unsigned bytes=destination.device.bpp/8;
    for (unsigned i=0;i<sizeof(dest_store);i++) {
        bool pixel=i>=13 && i<13+destination.device.pitch*destination.device.height &&
            (i-13)%destination.device.pitch<destination.device.width*bytes;
        if (!pixel) CHECK(dest_store[i]==pristine[i]);
    }
}
static void reset_targets(unsigned bpp)
{
    memset(dest_store,0xa7,sizeof(dest_store)); memcpy(pristine,dest_store,sizeof(pristine));
    memset(source_store,0x6b,sizeof(source_store));
    destination=(struct swdib_target){.identity=dest_store,.rights=3,.kind=3,.device={.width=16,.height=16,
        .pitch=16*(bpp/8)+3,.size=16*(16*(bpp/8)+3),.mapped=dest_store+13,.bpp=bpp,
        .red_size=bpp==16 ? 5 : 8,.red_pos=bpp==16 ? 11 : 16,
        .green_size=bpp==16 ? 6 : 8,.green_pos=bpp==16 ? 5 : 8,.blue_size=bpp==16 ? 5 : 8}};
    source=destination; source.identity=source_store; source.device.mapped=source_store+11;
    CHECK(!swdib_target_valid(&destination));
    for (unsigned y=0;y<16;y++) for (unsigned x=0;x<16;x++) rgb(&destination,x,y,0);
}
static void draw(struct ciuki_batch_record r, const void *data, const struct ciuki_batch_clip *clips)
{
    r.record_bytes=128; r.dst=1;
    struct swdib_command c={&r,&destination,r.src ? &source : NULL,clips,data};
    CHECK(!swdib_validate(&c));
    bool footprint=r.opcode==CIUKI_CMD_LINE && swdib_footprint(&c);
    swdib_execute(&c,NULL,NULL); guards();
    if (r.opcode==CIUKI_CMD_LINE) {
        bool any=false;
        for (unsigned y=0;y<16;y++) for (unsigned x=0;x<16;x++) if (get(&destination,x,y)) any=true;
        CHECK(footprint==any);
    }
}
static void goldens(unsigned bpp)
{
    reset_targets(bpp);
    draw((struct ciuki_batch_record){.opcode=1,.dw=1,.dh=1,.foreground=0x123456},NULL,NULL);
    CHECK(get(&destination,0,0)==(bpp==16 ? 0x11aa : 0x123456));
    draw((struct ciuki_batch_record){.opcode=1,.dw=1,.dh=1,.foreground=0x070307},NULL,NULL);
    CHECK(get(&destination,0,0)==(bpp==16 ? 0 : 0x070307));
    draw((struct ciuki_batch_record){.opcode=1,.dw=1,.dh=1,.foreground=0x080408},NULL,NULL);
    CHECK(get(&destination,0,0)==(bpp==16 ? 0x821 : 0x080408));
    draw((struct ciuki_batch_record){.opcode=1,.dx=-1,.dw=2,.dh=2,.foreground=0xff0000},NULL,NULL);
    expect(0,0,0xff0000); expect(0,1,0xff0000); expect(1,0,0);
    uint8_t mono[]={0x81,0x80};
    draw((struct ciuki_batch_record){.opcode=5,.dw=10,.dh=1,.sw=10,.sh=1,.stride=2,.data_offset=8,.data_bytes=2,.foreground=0xff0000,.background=255},mono,NULL);
    for (unsigned i=0;i<10;i++) expect(i,0,(i==0 || i==7 || i==8) ? 0xff0000 : 255);
    for (unsigned i=0;i<3;i++) rgb(&destination,i,0,0x00ff00);
    draw((struct ciuki_batch_record){.opcode=5,.flags=1,.dx=-7,.dw=10,.dh=1,.sw=10,.sh=1,.stride=2,.data_offset=8,.data_bytes=2,.foreground=0xff0000},mono,NULL);
    expect(0,0,0xff0000); expect(1,0,0xff0000); expect(2,0,0x00ff00);
    uint8_t padded[]={0x80,0x7e,0x40};
    draw((struct ciuki_batch_record){.opcode=5,.dw=2,.dh=2,.sw=2,.sh=2,.stride=2,.data_offset=8,.data_bytes=3,.foreground=0xffffff},padded,NULL);
    expect(0,0,0xffffff); expect(1,0,0); expect(0,1,0); expect(1,1,0xffffff);
    struct ciuki_batch_record pattern={.opcode=3,.dw=3,.dh=2,.foreground=0xffffff,.pattern={0x80,0x40,0x20,0x10,8,4,2,1}};
    draw(pattern,NULL,NULL); expect(0,0,0xffffff); expect(1,0,0); expect(2,0,0); expect(0,1,0); expect(1,1,0xffffff);
    pattern.origin_x=pattern.origin_y=-1; draw(pattern,NULL,NULL); expect(0,0,0xffffff);
    rgb(&destination,0,0,0x123456);
    draw((struct ciuki_batch_record){.opcode=6,.dw=1,.dh=1},NULL,NULL);
    CHECK(get(&destination,0,0)==(bpp==16 ? 0xee55 : 0xedcba9));
    if (bpp==32) {
        raw(&destination,0,0,0xaa123456);
        draw((struct ciuki_batch_record){.opcode=6,.dw=1,.dh=1},NULL,NULL); CHECK(get(&destination,0,0)==0xaaedcba9);
        draw((struct ciuki_batch_record){.opcode=6,.dw=1,.dh=1},NULL,NULL); CHECK(get(&destination,0,0)==0xaa123456);
    }
    for (unsigned i=0;i<4;i++) rgb(&destination,i,0,0);
    struct ciuki_batch_clip clips[]={{0,0,3,1},{1,0,3,1},{1,0,3,1}};
    struct ciuki_batch_record invert={.opcode=6,.dw=4,.dh=1,.clip_count=3,.clip_offset=8};
    draw(invert,NULL,clips); for (unsigned i=0;i<4;i++) expect(i,0,0xffffff);
    draw(invert,NULL,clips); for (unsigned i=0;i<4;i++) expect(i,0,0);
    clips[0]=clips[1]=clips[2]=(struct ciuki_batch_clip){0}; draw(invert,NULL,clips); expect(0,0,0);
    uint32_t colours[]={0xff0000,0x00ff00,0x0000ff,0xffffff,0};
    for (unsigned i=0;i<5;i++) rgb(&destination,i,0,colours[i]);
    source=destination;
    struct ciuki_batch_clip union_clip[]={{3,0,2,1},{1,0,2,1}};
    draw((struct ciuki_batch_record){.opcode=2,.src=1,.dx=1,.dw=4,.dh=1,.clip_count=2,.clip_offset=8},NULL,union_clip);
    for (unsigned i=0;i<5;i++) expect(i,0,colours[i ? i-1 : 0]);
    for (unsigned i=0;i<5;i++) rgb(&destination,i,0,colours[i]);
    draw((struct ciuki_batch_record){.opcode=2,.src=1,.sx=1,.dw=4,.dh=1},NULL,NULL);
    for (unsigned i=0;i<5;i++) expect(i,0,colours[i<4 ? i+1 : 4]);
    for (unsigned direction=0;direction<2;direction++) {
        for (unsigned y=0;y<3;y++) for (unsigned x=0;x<2;x++) rgb(&destination,x,y,colours[(y*2+x)%5]);
        draw((struct ciuki_batch_record){.opcode=2,.src=1,.sy=direction ? 1 : 0,.dy=direction ? 0 : 1,.dw=2,.dh=2},NULL,NULL);
        for (unsigned y=0;y<2;y++) for (unsigned x=0;x<2;x++) expect(x,y+(direction ? 0 : 1),colours[((y+(direction ? 1 : 0))*2+x)%5]);
    }
    source.identity=source_store; source.device.mapped=source_store+11;
    rgb(&source,0,0,0xff0000); rgb(&source,1,0,255); rgb(&source,2,0,0xff00);
    for (unsigned i=0;i<3;i++) rgb(&destination,i,0,0xffffff);
    draw((struct ciuki_batch_record){.opcode=7,.src=1,.dw=3,.dh=1,.key=255},NULL,NULL);
    expect(0,0,0xff0000); expect(1,0,0xffffff); expect(2,0,0xff00);
    if (bpp==16) { rgb(&source,0,0,0xf8); draw((struct ciuki_batch_record){.opcode=7,.src=1,.dw=1,.dh=1,.key=255},NULL,NULL); expect(0,0,0xff0000); }
    if (bpp==32) {
        raw(&source,0,0,0xaa0000ff); raw(&destination,0,0,0xbb123456);
        draw((struct ciuki_batch_record){.opcode=7,.src=1,.dw=1,.dh=1,.key=255},NULL,NULL); CHECK(get(&destination,0,0)==0xbb123456);
        raw(&source,0,0,0xaa123456); draw((struct ciuki_batch_record){.opcode=2,.src=1,.dw=1,.dh=1},NULL,NULL); CHECK(get(&destination,0,0)==0x123456);
    }
    rgb(&source,0,0,0); rgb(&source,1,0,0xffffff);
    struct ciuki_batch_record scale={.opcode=8,.src=1,.sw=2,.sh=1,.dw=3,.dh=1};
    draw(scale,NULL,NULL); expect(0,0,0); expect(1,0,0xffffff); expect(2,0,0xffffff);
    scale.filter=1; draw(scale,NULL,NULL); expect(0,0,0); expect(1,0,0x808080); expect(2,0,0xffffff);
    scale.clip_count=1; scale.clip_offset=8; struct ciuki_batch_clip middle={1,0,1,1};
    rgb(&destination,0,0,255); draw(scale,NULL,&middle); expect(0,0,255); expect(1,0,0x808080);
    rgb(&source,0,0,0xff0000); rgb(&source,1,0,0xff00); rgb(&source,2,0,255);
    draw((struct ciuki_batch_record){.opcode=8,.src=1,.sw=3,.sh=1,.dw=2,.dh=1},NULL,NULL); expect(0,0,0xff0000); expect(1,0,255);
    rgb(&source,0,0,0); rgb(&source,1,0,0xff0000); rgb(&source,0,1,0xff00); rgb(&source,1,1,255);
    draw((struct ciuki_batch_record){.opcode=8,.src=1,.sw=2,.sh=2,.dw=1,.dh=1,.filter=1},NULL,NULL); expect(0,0,0x404040);
    struct fb_device *d=&destination.device;
    CHECK(swdib_cursor_argb(d,swdib_pack(d,255),0x80800000)==(bpp==16 ? 0x800f : 0x80007f));
    CHECK(swdib_cursor_argb(d,0xaa123456,0)==0xaa123456);
    CHECK(swdib_cursor_argb(d,0,0xffff0000)==swdib_pack(d,0xff0000));
    CHECK(swdib_cursor_argb(d,swdib_pack(d,0xff0000),0x80000080)==(bpp==16 ? 0x7810 : 0x7f0080));
    for (unsigned i=0;i<4;i++) CHECK(swdib_cursor_mono(d,swdib_pack(d,255),i/2,i%2,0xff0000,0xff00)==swdib_pack(d,(uint32_t[]){0xff00,0xff0000,255,0xffff00}[i]));
    uint8_t upload[]={0x56,0x34,0x12,0xaa};
    draw((struct ciuki_batch_record){.opcode=4,.dw=1,.dh=1,.sw=1,.sh=1,.data_offset=8,.data_bytes=4,.stride=4},upload,NULL); expect(0,0,0x123456);
    /* Literal line vectors L1-L6, original samples masked by target bounds. */
    const int endpoints[][4]={{0,0,4,2},{4,2,0,0},{0,0,2,4},{0,2,4,0},{-2,-1,2,1},{1,1,1,1},{2,3,2,0}};
    const int points[][8]={{0,0,1,1,2,1,3,2},{4,2,3,2,2,1,1,1},{0,0,1,1,1,2,2,3},{0,2,1,2,2,1,3,1},{0,0,1,1,-1,-1,-1,-1},{-1,-1,-1,-1,-1,-1,-1,-1},{2,3,2,2,2,1,-1,-1}};
    for (unsigned n=0;n<7;n++) {
        for (unsigned y=0;y<16;y++) for (unsigned x=0;x<16;x++) rgb(&destination,x,y,0);
        draw((struct ciuki_batch_record){.opcode=9,.dx=endpoints[n][0],.dy=endpoints[n][1],.sx=endpoints[n][2],.sy=endpoints[n][3],.foreground=0xffffff},NULL,NULL);
        for (unsigned y=0;y<16;y++) for (unsigned x=0;x<16;x++) {
            bool on=false; for (unsigned i=0;i<4;i++) if (points[n][2*i]==(int)x && points[n][2*i+1]==(int)y) on=true;
            expect(x,y,on ? 0xffffff : 0);
        }
    }
    /* All octants: reversal changes only the two endpoint inclusions, and
     * translation and clip permutations cannot rerasterize the line. */
    for (int vx=-4;vx<=4;vx++) for (int vy=-4;vy<=4;vy++) {
        uint8_t forward[16][16];
        for (unsigned y=0;y<16;y++) for (unsigned x=0;x<16;x++) rgb(&destination,x,y,0);
        draw((struct ciuki_batch_record){.opcode=9,.dx=8,.dy=8,.sx=8+vx,.sy=8+vy,.foreground=0xffffff},NULL,NULL);
        for (unsigned y=0;y<16;y++) for (unsigned x=0;x<16;x++) forward[y][x]=get(&destination,x,y)!=0;
        for (unsigned y=0;y<16;y++) for (unsigned x=0;x<16;x++) rgb(&destination,x,y,0);
        draw((struct ciuki_batch_record){.opcode=9,.dx=8+vx,.dy=8+vy,.sx=8,.sy=8,.foreground=0xffffff},NULL,NULL);
        for (int y=0;y<16;y++) for (int x=0;x<16;x++) if ((x!=8 || y!=8) && (x!=8+vx || y!=8+vy)) CHECK((get(&destination,x,y)!=0)==forward[y][x]);
        for (unsigned y=0;y<16;y++) for (unsigned x=0;x<16;x++) rgb(&destination,x,y,0);
        struct ciuki_batch_clip mask[]={{8,0,8,16},{8,0,8,16},{9,1,7,15}};
        draw((struct ciuki_batch_record){.opcode=9,.dx=9,.dy=9,.sx=9+vx,.sy=9+vy,.foreground=0xffffff,.clip_count=3,.clip_offset=8},NULL,mask);
        for (int y=1;y<16;y++) for (int x=1;x<16;x++) CHECK((get(&destination,x,y)!=0)==(x>=8 && forward[y-1][x-1]));
    }
    /* S6: decode source channels before repacking into another layout. */
    source.device.bpp=16; source.device.red_size=5; source.device.red_pos=11;
    source.device.green_size=6; source.device.green_pos=5; source.device.blue_size=5; source.device.blue_pos=0;
    raw(&source,0,0,0x8410);
    draw((struct ciuki_batch_record){.opcode=8,.src=1,.sw=1,.sh=1,.dw=1,.dh=1},NULL,NULL); expect(0,0,0x848284);
    struct swdib_target swapped=destination;
    destination.device.red_pos=0; destination.device.blue_pos=bpp==16 ? 11 : 16;
    draw((struct ciuki_batch_record){.opcode=1,.dw=1,.dh=1,.foreground=0x123456},NULL,NULL);
    CHECK(get(&destination,0,0)==(bpp==16 ? 0x51a2 : 0x563412)); destination=swapped;
    /* Invalid alpha and aliases are refused without touching backing. */
    uint8_t invalid_argb[]={0,255,0,128};
    struct ciuki_batch_record bad={.opcode=12,.record_bytes=128,.dst=1,.dw=1,.dh=1,.stride=4,.data_bytes=4,.data_offset=8};
    struct swdib_command command={&bad,&destination,NULL,NULL,invalid_argb};
    destination.kind=1; CHECK(swdib_validate(&command)==-EINVAL); destination.kind=3;
    bad=(struct ciuki_batch_record){.opcode=7,.record_bytes=128,.dst=1,.src=2,.dw=2,.dh=2};
    struct swdib_target alias=destination; command=(struct swdib_command){&bad,&destination,&alias,NULL,NULL};
    CHECK(swdib_validate(&command)==-EINVAL); alias.offset=1; bad.opcode=2; CHECK(swdib_validate(&command)==-EINVAL);
    /* Disjoint columns across several rows in one allocation are legal. */
    alias=destination; bad.opcode=7; bad.dx=4; CHECK(!swdib_validate(&command));
    if (bpp==16) {
        destination.device.red_pos=10; destination.device.green_size=5;
        draw((struct ciuki_batch_record){.opcode=1,.dw=1,.dh=1,.foreground=0xffffff},NULL,NULL); CHECK(get(&destination,0,0)==0x7fff);
        raw(&destination,0,0,0x9234); draw((struct ciuki_batch_record){.opcode=6,.dw=1,.dh=1},NULL,NULL); CHECK(get(&destination,0,0)==0xedcb);
        draw((struct ciuki_batch_record){.opcode=6,.dw=1,.dh=1},NULL,NULL); CHECK(get(&destination,0,0)==0x9234);
    }
    printf("commands %u bpp: P1-P4 C1-C5 M1-M3 T1-T2 I1-I4 K1-K2 S1-S6 L1-L6 W1 A1-A4, guards PASS\n",bpp);
}
struct wire { struct ciuki_batch_header h; struct ciuki_batch_record r[3]; struct ciuki_batch_target t; uint8_t payload[512]; };
static struct wire wire;
static struct display_batch job;
static struct accel_ops command_ops;
static uint32_t stretch_features(void *ctx) { (void)ctx; return CIUKI_CAP_STRETCH; }
static unsigned native_calls, accepted;
static int cmd_error;
static unsigned error_at;
static bool queued_check;
static unsigned completion_fail_at;
static void command_limits(void *ctx, uint32_t *w, uint32_t *h) { (void)ctx; *w=*h=64; }
static uint32_t command_bits(void *ctx) { (void)ctx; return 0x7ffe; }
static int command_native(void *ctx, const struct swdib_command *c)
{
    (void)ctx; native_calls++;
    if (queued_check) CHECK(job.reply.completed==native_calls-1 && syncs==native_calls-1);
    CHECK(locks==1 && drawing==PRESENT_BUSY && accel_inflight);
    int error=error_at && native_calls!=error_at ? 0 : cmd_error;
    if (error==-EOPNOTSUPP) return error;
    accepted++;
    if (sliced && pause_fn) CHECK(!pause_fn(pause_ctx));
    if (error) { pixels[0]^=1; unsafe=true; return error; }
    swdib_execute(c,NULL,NULL);
    if (native_calls==completion_fail_at) unsafe=true;
    return 0;
}
static void make_job(unsigned count)
{
    memset(&wire,0,sizeof(wire)); memset(&job,0,sizeof(job));
    wire.h=(struct ciuki_batch_header){CIUKI_BATCH_MAGIC,1,64,64+128*count+32+512,count,64,64+128*count,1,64+128*count+32,512,0,42,{0}};
    struct ciuki_batch_target t={.kind=1,.generation=42}; memcpy((uint8_t *)&wire+wire.h.targets_offset,&t,32);
    for (unsigned i=0;i<count;i++) wire.r[i]=(struct ciuki_batch_record){.opcode=1,.record_bytes=128,.dst=1,.dw=4,.dh=1,.foreground=0xff0000};
    job.blob=(const void *)&wire;
    CHECK(!display_batch_header(&wire,wire.h.total_bytes,&job.header));
    job.targets[0]=(struct swdib_target){.device=device,.identity=&device,.rights=3,.kind=1};
    job.reply=(struct ciuki_batch_reply){.size=64,.version=1,.fence=1};
    native_calls=accepted=completion_fail_at=0; cmd_error=0; error_at=0;
    command_ops=fake_ops; command_ops.command=command_native; command_ops.command_bits=command_bits; command_ops.cursor_limits=command_limits;
    acceleration=&command_ops; batch_owner=NULL;
}
static void batch_tests(void)
{
    /* Two distinct destinations changed before completion fails. Version 1
     * must report record 1 uncertain and must never execute record 2. */
    setup(); activate(); make_job(3); command_ops.queued_commands=true;
    for (unsigned i=0;i<3;i++) wire.r[i].dx=(int)i*4;
    completion_fail_at=2; stop_fail=true;
    CHECK(!display_batch_validate(&job)); CHECK(fbdev_batch_execute(&job)==-EIO);
    CHECK(native_calls==2 && job.reply.completed==1 && job.reply.first_uncompleted==1);
    CHECK(job.reply.state==CIUKI_FENCE_RECOVERING && (job.reply.flags&CIUKI_FENCE_PARTIAL_DIRTY) &&
        !(job.reply.flags&CIUKI_FENCE_CPU_SAFE));
    CHECK(pixels[2]==0xff && pixels[4*4+2]==0xff && pixels[8*4+2]==(uint8_t)((8*4+2)*71+13));
    unsafe=false; stop_fail=false; CHECK(fbdev_batch_recover(&job));
    CHECK(job.reply.completed==1 && job.reply.first_uncompleted==1 &&
        job.reply.state==CIUKI_FENCE_STOPPED && (job.reply.flags&CIUKI_FENCE_CPU_SAFE));
    setup(); activate(); make_job(3); command_ops.queued_commands=true; queued_check=true;
    CHECK(!display_batch_validate(&job)); CHECK(!fbdev_batch_execute(&job));
    queued_check=false;
    CHECK(native_calls==3 && syncs==4 && job.reply.completed==3); /* each record + recovery proof */
    setup(); activate(); make_job(3); command_ops.queued_commands=true;
    cmd_error=-EOPNOTSUPP; error_at=2;
    CHECK(!display_batch_validate(&job)); CHECK(!fbdev_batch_execute(&job));
    CHECK(native_calls==3 && syncs==5 && job.reply.completed==3); /* before CPU, each record, recovery */
    setup(); activate(); make_job(3); command_ops.queued_commands=true; sliced=true;
    CHECK(!display_batch_validate(&job)); CHECK(fbdev_batch_execute(&job)==-ECANCELED);
    CHECK(job.reply.completed==1 && !(job.reply.flags&CIUKI_FENCE_PARTIAL_DIRTY) &&
        (job.reply.flags&CIUKI_FENCE_CPU_SAFE) && !quarantined);
    setup(); activate(); make_job(3); command_ops.queued_commands=true;
    cmd_error=-EIO; error_at=2; stop_fail=true;
    CHECK(!display_batch_validate(&job)); CHECK(fbdev_batch_execute(&job)==-EIO);
    CHECK(job.reply.completed==1 && (job.reply.flags&CIUKI_FENCE_PARTIAL_DIRTY) && !(job.reply.flags&CIUKI_FENCE_CPU_SAFE));
    unsafe=false; stop_fail=false; CHECK(fbdev_batch_recover(&job));
    for (unsigned enabled=0;enabled<3;enabled++) {
        setup(); activate(); make_job(1);
        wire.r[0]=(struct ciuki_batch_record){.opcode=CIUKI_CMD_SCALED,.record_bytes=128,.src=1,.dst=1,
            .sx=8,.sy=0,.sw=4,.sh=1,.dw=4,.dh=2,.filter=CIUKI_FILTER_NEAREST_EDGE};
        command_ops.command=NULL;
        command_ops.command_features=stretch_features;
        command_ops.stretch_rect=enabled ? command_native : NULL;
        if (enabled==2) command_ops.command_features=NULL;
        struct ciuki_command_info info; CHECK(!fbdev_command_info(42,&info));
        CHECK(!!(info.capabilities&CIUKI_CAP_STRETCH)==(enabled==1));
        CHECK(!display_batch_validate(&job)); CHECK(!fbdev_batch_execute(&job));
        CHECK(native_calls==(enabled==1)); /* unsupported -> exact CPU fallback */
    }
    for (unsigned op=1;op<=14;op++) {
        if (op==10) continue;
        setup(); activate(); make_job(1);
        struct ciuki_batch_record *r=&wire.r[0]; r->opcode=op;
        if (op==2 || op==7 || op==8) { r->src=1; r->sx=8; }
        if (op==2 || op==6 || op==7 || op==8) r->foreground=0;
        if (op==8) { r->sw=4; r->sh=1; }
        if (op==4 || op==5 || op==11 || op==12) {
            r->sw=4; r->sh=1; r->stride=op==5 ? 1 : 16;
            r->data_offset=wire.h.payload_offset; r->data_bytes=op==5 ? 1 : 16;
            if (op==4) r->foreground=0;
            if (op>=11) { r->sw=r->sh=0; r->dw=r->dh=op==11 ? 32 : 1; r->stride=4; r->data_bytes=op==11 ? 256 : 4; if (op==12) r->foreground=0; }
        }
        if (op==9 || op==13 || op==14) { r->dw=r->dh=0; r->sx=op==9 ? 4 : 0; }
        if (op>=13) { r->foreground=0; batch_cursor_shape=true; }
        CHECK(!display_batch_validate(&job));
        CHECK(!fbdev_batch_execute(&job) && job.reply.completed==1 && job.reply.state==2 && (job.reply.flags&2));
        CHECK(native_calls==1 && accepted==1 && !drawing && !accel_inflight && !locks);
        uint8_t expected_pixels[sizeof(pixels)]; memcpy(expected_pixels,pixels,sizeof(pixels));
        struct ciuki_batch_record saved=*r;
        setup(); activate(); make_job(1); wire.r[0]=saved;
        if (op>=13) batch_cursor_shape=true;
        cmd_error=-EOPNOTSUPP;
        CHECK(!display_batch_validate(&job));
        if (op<=9) { CHECK(!fbdev_batch_execute(&job)); CHECK(!memcmp(expected_pixels,pixels,sizeof(pixels))); }
        else { memcpy(before,pixels,sizeof(pixels)); CHECK(fbdev_batch_execute(&job)==-EOPNOTSUPP); CHECK(!memcmp(before,pixels,sizeof(pixels))); }
        CHECK(!accepted && native_calls==1 && job.reply.state!=4);

    }
    setup(); activate(); make_job(1);
    wire.r[0]=(struct ciuki_batch_record){.opcode=5,.record_bytes=128,.dst=1,.dw=10,.dh=1,.sw=10,.sh=1,.foreground=0xff0000,.background=255,
        .data_offset=wire.h.payload_offset,.data_bytes=2,.stride=2};
    uint8_t *bits=(uint8_t *)&wire+wire.h.payload_offset; bits[0]=0x81; bits[1]=0x80;
    cmd_error=-EOPNOTSUPP; CHECK(!display_batch_validate(&job)); CHECK(!fbdev_batch_execute(&job));
    CHECK(!accepted && native_calls==1 && pixels[0]==0 && pixels[2]==255 && pixels[4]==255 && pixels[6]==0);
    setup(); activate(); make_job(2); batch_cursor_shape=false;
    wire.r[1]=(struct ciuki_batch_record){.opcode=CIUKI_CMD_CURSOR_MOVE,.record_bytes=128,.dst=1};
    memcpy(before,pixels,sizeof(pixels)); CHECK(!display_batch_validate(&job));
    CHECK(fbdev_batch_execute(&job)==-EINVAL && !job.reply.admitted && !native_calls && !memcmp(before,pixels,sizeof(pixels)));
    setup(); activate(); make_job(3); wire.r[1].opcode=6; wire.r[1].foreground=0; wire.r[2].reserved[0]=1;
    memcpy(before,pixels,sizeof(pixels)); CHECK(display_batch_validate(&job)==-EINVAL && !memcmp(before,pixels,sizeof(pixels))); /* B2 */
    wire.r[2].reserved[0]=0; wire.r[2].opcode=7; wire.r[2].foreground=0; wire.r[2].src=1; /* E1 */
    CHECK(display_batch_validate(&job)==-EINVAL);
    wire.r[2].opcode=8; wire.r[2].sw=4; wire.r[2].sh=1; CHECK(display_batch_validate(&job)==-EINVAL);
    /* B1: a complete prefix, then a clean COPY refusal with no CPU source. */
    setup(); activate(); make_job(3);
    wire.h.target_count=2; wire.h.payload_offset+=32; wire.h.payload_bytes-=32; job.header=wire.h;
    struct ciuki_batch_target extra={.kind=2,.handle=1,.generation=42};
    memcpy((uint8_t *)&wire+wire.h.targets_offset+32,&extra,32);
    /* fx-redsuites3: the batch preflight reads only rows an operation proved
     * under the presenter (fx-hlaccel round 2 part 3, 745fa6515: presenter_unlock
     * no longer asks the owner, which could claim a heap outside a request's
     * admission). The client's own OFFSCREEN query publishes them, as the
     * desktop's does (the same repair as savage3d_backend_test cache_epoch3d). */
    CHECK(fbdev_batch_video_target(42,&job.targets[1])==-EAGAIN);
    struct ciuki_accel_request rows={.size=sizeof(rows),.generation=42,.operation=CIUKI_ACCEL_OFFSCREEN};
    CHECK(fbdev_accel_request(&rows)==(48<<16 | 32));
    CHECK(!fbdev_batch_video_target(42,&job.targets[1]));
    wire.r[1].opcode=6; wire.r[1].foreground=0;
    wire.r[2]=(struct ciuki_batch_record){.opcode=2,.record_bytes=128,.dst=1,.src=2,.dw=4,.dh=1};
    error_at=3; cmd_error=-EOPNOTSUPP; CHECK(!display_batch_validate(&job));
    CHECK(fbdev_batch_execute(&job)==-EAGAIN && job.reply.completed==2 && job.reply.first_uncompleted==2 && job.reply.state==3 && !(job.reply.flags&1));
    /* B3: overlapping COPY fails after FILL, with a suffix never submitted. */
    setup(); activate(); make_job(3); cmd_error=-EIO; error_at=2; stop_fail=true;
    wire.r[1]=(struct ciuki_batch_record){.opcode=2,.record_bytes=128,.dst=1,.src=1,.dx=1,.dw=4,.dh=1};
    CHECK(!display_batch_validate(&job)); CHECK(fbdev_batch_execute(&job)==-EIO);
    CHECK(job.reply.completed==1 && job.reply.state==4 && (job.reply.flags&1) && !(job.reply.flags&2));
    CHECK(drawing==PRESENT_BUSY && accel_inflight && !fbdev_console_begin() && accepted==2);
    CHECK(!fbdev_batch_recover(&job) && !locks && batch_owner==&job);
    unsafe=false; stop_fail=false; sliced=true;
    CHECK(fbdev_batch_recover(&job) && job.reply.state==3 && (job.reply.flags&2));
    CHECK(!drawing && !accel_inflight && accepted==2); /* B3/B6 */
    setup(); activate(); make_job(2); sliced=true;
    CHECK(!display_batch_validate(&job)); CHECK(fbdev_batch_execute(&job)==-ECANCELED);
    CHECK(job.reply.completed==1 && job.reply.state==3 && native_calls==1 && yields>=1); /* B5 */
    setup(); make_job(2); acceleration=NULL; wire.r[0].dw=wire.r[0].dh=0; wire.r[1]=(struct ciuki_batch_record){.opcode=10,.record_bytes=128};
    CHECK(!display_batch_validate(&job)); CHECK(!fbdev_batch_execute(&job) && job.reply.completed==2 && job.reply.state==2); /* B8 */
    setup(); activate(); make_job(1); wire.r[0].dw=0;
    CHECK(!display_batch_validate(&job) && job.noop[0]);
    CHECK(!fbdev_batch_execute(&job) && job.reply.completed==1 && !native_calls);
    bool ready,used; const char *reason;
    CHECK(display_driver_summary(&ready,&used,&reason) && !used); /* no native evidence from an empty record */
    wire.h.record_count=65; CHECK(display_batch_header(&wire,wire.h.total_bytes,&job.header)==-E2BIG);
    CHECK(display_batch_header(&wire,1048584,&job.header)==-E2BIG); /* B7 */
    setup(); make_job(1); wire.r[0].clip_count=17; CHECK(display_batch_validate(&job)==-E2BIG);
    wire.r[0].clip_count=0; wire.r[0].opcode=65535; CHECK(display_batch_validate(&job)==-EOPNOTSUPP);
    printf("batch: all native opcodes, clean punt, complete preflight, no replay, quarantine/recovery ownership, sliced mode race, limits and noops PASS\n");
}
static int terminal_recovery_stop(void *ctx)
{
    CHECK(batch_recovery_active && changing && !power_stopped && locks==1 && pause_fn);
    /* The driver's idle wait yields through the batch's installed pause
     * hook, exactly where UniChrome's sliced idle can run the power task. */
    power_stop_on_recovery_yield=true;
    CHECK(!pause_fn(pause_ctx) && !power_stop_on_recovery_yield && power_stopped);
    return fake_stop(ctx);
}
static void terminal_recovery_tests(void)
{
    for (unsigned during_stop=0;during_stop<2;during_stop++) {
        setup(); activate(); make_job(3); cmd_error=-EIO; error_at=2; stop_fail=true;
        CHECK(!display_batch_validate(&job) && fbdev_batch_execute(&job)==-EIO);
        CHECK(job.reply.state==CIUKI_FENCE_RECOVERING && (job.reply.flags&CIUKI_FENCE_PARTIAL_DIRTY));
        CHECK(!changing && !power_stopped && batch_owner==&job);
        if (during_stop) command_ops.stop=terminal_recovery_stop; /* p1 B */
        else CHECK(fbdev_power_stop(0)==-EBUSY && changing && power_stopped); /* p1 A */
        unsafe=false; stop_fail=false;
        CHECK(fbdev_batch_recover(&job) && job.reply.state==CIUKI_FENCE_STOPPED &&
              (job.reply.flags&CIUKI_FENCE_CPU_SAFE));
        struct ciuki_command_info info;
        CHECK(changing && power_stopped && !live() && fbdev_command_info(42,&info)==-ENODEV);
        CHECK(!batch_owner && !drawing && !accel_inflight && !locks && !mode_stop_task);
        CHECK(!fbdev_stop_task() && !fbdev_change_stopping());
    }
    setup(); /* the terminal latch is reset only by this new-boot fixture */
    puts("terminal power stop: retained fence (A) and recovery stop pause yield (B) never re-arm the display PASS");
}
static bool terminal_power_holder(void)
{
    /* Only the wait after change_admit has set changing; earlier presenter
     * sections of change_begin run before the power task. */
    if (!changing) return false;
    presenter_holder=NULL; /* the power stop's own lock is not a wait */
    CHECK(!power_stopped && !locks && acceleration);
    CHECK(!fbdev_power_stop(0) && changing && power_stopped && !acceleration && !locks);
    return true;
}
static void terminal_mode_change_tests(void)
{
    setup(); activate();
    device.windowed=true; /* registry fixture with no MMIO replacement */
    struct fb_device next=device;
    windowed_fixture=true;window_phys=device.phys;window_bytes=device.size;window_base=(void *)device.mapped;
    CHECK(!fbdev_change_begin() && changing && !power_stopped);
    CHECK(!fbdev_power_stop(0) && changing && power_stopped);
    CHECK(!fbdev_change_commit(&next));
    /* A bound volume: fbdev_change_end's recovery and activation scheduling
     * (fbdev_accel_schedule, which does not test changing) are reachable. */
    accel_vfs=(struct vfs *)&reservation;
    unsigned creates=marker_worker_creates,starts=marker_worker_starts;
    fbdev_change_end();
    struct ciuki_command_info info;
    CHECK(changing && power_stopped && !live() && fbdev_command_info(42,&info)==-ENODEV);
    CHECK(accel_marker_request==ACCEL_MARKER_IDLE && !accel_queued && !locks);
    CHECK(marker_worker_creates==creates && marker_worker_starts==starts && !acceleration);
    CHECK(fbdev_change_begin()==-EBUSY);
    accel_vfs=NULL;
    windowed_fixture=false;window_phys=window_bytes=0;window_base=NULL;
    /* p3b: a change that set changing and then waited for the presenter
     * while the terminal power stop held it refuses after the lock and
     * leaves the latch (change_admit's post-lock power_stopped check). */
    setup(); activate();
    presenter_holder=terminal_power_holder;
    CHECK(fbdev_change_begin()==-EBUSY && !presenter_holder);
    CHECK(changing && power_stopped && !acceleration && !live() && !locks && !mode_stop_task);
    CHECK(fbdev_command_info(42,&info)==-ENODEV && accel_marker_request==ACCEL_MARKER_IDLE && !accel_queued);
    setup();
    puts("terminal power stop: in-flight mode commit/end, and a change that waited behind the stop, cannot re-arm or schedule acceleration PASS");
}
static void edge_sampling(unsigned bpp)
{
    const unsigned width=640,height=452;
    uint32_t *input=malloc(640*480*4); CHECK(input);
    unsigned pitch=width*(bpp/8), bytes=pitch*height;
    uint8_t *output=malloc(bytes+32); CHECK(output);
    struct swdib_target src={.identity=input,.kind=CIUKI_TARGET_SYSTEM,.rights=PROT_READ,
        .device={.width=640,.height=480,.pitch=2560,.size=640*480*4,.mapped=(void *)input,
        .bpp=32,.red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8}};
    struct swdib_target dst={.identity=output,.kind=CIUKI_TARGET_SYSTEM,.rights=3,
        .device={.width=width,.height=height,.pitch=pitch,.size=bytes,.mapped=output+16,.bpp=bpp,
        .red_size=bpp==16 ? 5 : 8,.red_pos=bpp==16 ? 11 : 16,
        .green_size=bpp==16 ? 6 : 8,.green_pos=bpp==16 ? 5 : 8,.blue_size=bpp==16 ? 5 : 8}};
    for (unsigned y=0;y<480;y++) for (unsigned x=0;x<640;x++) input[y*640+x]=(x*317u+y*4173u)&0xffffff;
    for (unsigned zoom=0;zoom<3;zoom++) for (unsigned clipped=0;clipped<2;clipped++) {
        memset(output,0xa7,bytes+32); memset(output+16,0,bytes);
        struct ciuki_batch_clip clip={7,13,width-17,height-29};
        struct ciuki_batch_record r={.opcode=CIUKI_CMD_SCALED,.record_bytes=128,.dst=1,.src=2,
            .sw=640,.sh=480,.dw=zoom==2 ? 800 : 640,.dh=zoom==0 ? 452 : zoom==2 ? 600 : 480,
            .dx=-3,.dy=-5,.filter=CIUKI_FILTER_NEAREST_EDGE,
            .clip_count=clipped,.clip_offset=clipped ? 8 : 0};
        struct swdib_command c={.record=&r,.src=&src,.dst=&dst,.clips=&clip};
        CHECK(!swdib_validate(&c)); swdib_execute(&c,NULL,NULL);
        for (unsigned y=0;y<height;y++) for (unsigned x=0;x<width;x++) {
            bool inside=!clipped || (x>=7 && x<width-10 && y>=13 && y<height-16);
            unsigned sx=(x+3)*640/r.dw,sy=(y+5)*480/r.dh;
            uint32_t expected=inside && sx<640 && sy<480 ? swdib_pack(&dst.device,input[sy*640+sx]) : 0;
            CHECK(get(&dst,x,y)==expected);
        }
        for (unsigned i=0;i<16;i++) CHECK(output[i]==0xa7 && output[bytes+16+i]==0xa7);
    }
    free(input); free(output);
    printf("DOS edge sampling %u bpp: Fit/100/125, original phase, clipped and unclipped scalar oracle PASS\n",bpp);
}
static void borrowed_scanout(void)
{
    setup();
    struct fb_device old=device, view=device;
    uint8_t alternate[sizeof(pixels)];
    view.mapped=alternate; view.phys+=0x100000;
    CHECK(fbdev_accel_scanout(42,&view)==-EBUSY);
    drawing=PRESENT_BUSY; accel_initializing=true;
    CHECK(fbdev_accel_scanout(43,&view)==-EBUSY);
    view.width++;
    CHECK(fbdev_accel_scanout(42,&view)==-EINVAL);
    view.width=old.width;
    changing=true; /* a request waiting behind the initialization's mode pin */
    CHECK(!fbdev_accel_scanout(42,&view));
    CHECK(device.mapped==alternate && device.phys==view.phys &&
          device.handle==old.handle && device.generation==old.generation);
    CHECK(fbdev_accel_scanout(42,&view)==-EINVAL);
    drawing=0; changing=true; accel_initializing=false;
    CHECK(!fbdev_accel_scanout(42,NULL));
    CHECK(device.mapped==old.mapped && device.phys==old.phys && device.pitch==old.pitch && device.size==old.size &&
          device.width==old.width && device.height==old.height && device.bpp==old.bpp &&
          device.handle==old.handle && device.generation==old.generation && !accel_borrowed);
    changing=false;
}
int main(void)
{
    struct task stop_task={0};g_current=&stop_task;
    borrowed_scanout();
    edge_sampling(16); edge_sampling(24); edge_sampling(32);
    goldens(16); goldens(24); goldens(32); batch_tests(); terminal_recovery_tests(); terminal_mode_change_tests();
    CHECK(!fbdev_stop_task() && !fbdev_change_stopping());g_current=NULL;
    printf("display commands: %u literal pixel checks, %u failures\n",vectors,failures);
    return failures ? 1 : 0;
}
