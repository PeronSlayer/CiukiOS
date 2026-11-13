/* fx-q3-savage (T23 982b2c54, Quake III on the SuperSavage IX/C):
 *  - the texture size the heap admits (Mesa 7.11.2 savage_xmesa.c
 *    driCalculateMaxTextureLevels, Mesa 7.7 dri/common/texmem.c), not 256;
 *  - the hardware scissor (Linux v6.1 savage_emit_clip_rect_s4: DrawCtrl0/1)
 *    and scissored clears (savage_dispatch_clear's clip-box rectangles),
 *    compared with the scalar path;
 *  - a 640x480 colour + D24S8 upload and download over the 200 ms transfer
 *    bound at T23-like aperture costs: sliced and resumed (-EAGAIN), never a
 *    context failure (the T23's `[gl] hardware lost site=171 code=-110`).
 * Included by savage3d_backend_test.c (fake silicon, production backend). */
int render3d_upload(struct render3d_service *,uint32_t,uint32_t,uint32_t,const void *,size_t);
static uint32_t q3_pattern3d(unsigned x,unsigned y) { return 0xff000000u|((x*7u+y*13u)&0xffffffu); }
static void q3_quad3d(struct render3d_request *q,unsigned first,unsigned x0,unsigned y0,unsigned x1,unsigned y1,
                      uint32_t z,uint32_t color)
{
    const unsigned xs[6]={x0,x1,x0,x1,x1,x0},ys[6]={y0,y0,y1,y0,y1,y1};
    for (unsigned i=0;i<6;i++)
        q->vertices[first+i]=(struct render3d_vertex){(int32_t)(xs[i]<<16),(int32_t)(ys[i]<<16),z,65536,color,0,0};
    q->count=first+6;
}
static int q3_read3d(unsigned c,unsigned h,void *out,size_t bytes,unsigned *calls)
{
    int e;
    *calls=0;
    do { e=render3d_readback(&scratch3d,7,c,h,out,bytes); ++*calls; } while (e==-EAGAIN && *calls<64);
    return e;
}
static unsigned q3_run3d(unsigned *slices)
{
    unsigned steps=0; *slices=0;
    while (scratch3d.queued && steps<64) {
        int e=render3d_step(&scratch3d); steps++;
        if (e==-EAGAIN) ++*slices;
        else CHECK(e==1);
    }
    CHECK(!scratch3d.queued);
    return steps;
}
static void q3_suite3d(void)
{
    /* Mesa's rule on the T23 pools: 640x480 (10555392) and 1024x768
     * desktop (2887680) heaps hold two 512x512 mip chains; 1024 needs
     * 2 x 5595136 bytes; small heaps keep the qualified 256. */
    CHECK(savage3d_texture_limit(10555392)==512 && savage3d_texture_limit(2887680)==512);
    CHECK(savage3d_texture_limit(2*1400832-1)==256 && savage3d_texture_limit(480*1024)==256);
    CHECK(savage3d_texture_limit(2*5595136)==1024 && savage3d_texture_limit(UINT32_MAX)==1024);
    prepare(32); m.exact_clock=true; device.width=64;
    memset(ram3d,0x7a,sizeof(ram3d));
    gpu3d=(struct savage3d_device){.engine=&test_engine,.heap={0x800000,sizeof(ram3d)},.generation=42,
        .qualified=true,.fullsize_qualified=true,.perspective_qualified=true,.depth24_qualified=true,
        .mode_width=640,.mode_height=480,.texture_bytes=2887680,
        .memory={0,memory_read3d,memory_write3d,lock3d,unlock3d}};
    test_engine.render3d_qualified=true; test_engine.io.write32=write_engine3d;
    struct render3d_host host={0,allocate3d,free3d,clock3d,0};
    render3d_init(&scratch3d,&host,42,savage3d_backend(),&gpu3d,gpu3d.heap); gpu3d.consumer=&scratch3d;
    /* Trusted sampling is the owner's default (oracle off); the gate keeps
     * the sample-space envelopes for investigations. */
    bool gate=savage3d_precision_gate;
    struct ciuki_r3d_caps caps;
    savage3d_precision_gate=true; savage3d_backend()->query_caps(&gpu3d,&caps);
    CHECK(caps.max_texture_size==512 && (caps.features&CIUKI_R3D_SCISSOR) &&
        !(caps.sampling_features&CIUKI_R3D_TRUSTED_SAMPLING));
    savage3d_precision_gate=false; savage3d_backend()->query_caps(&gpu3d,&caps);
    CHECK(caps.max_texture_size==512 && (caps.features&CIUKI_R3D_SCISSOR) &&
        (caps.sampling_features&CIUKI_R3D_TRUSTED_SAMPLING));
    const unsigned w=640,h=480,n=w*h;
    unsigned c,color,depth,soft,soft_color;
    CHECK(!render3d_create_context(&scratch3d,7,R3D_AUTO,&c));
    CHECK(!render3d_create_resource(&scratch3d,7,c,R3D_COLOR,w,h,0,0,&color));
    CHECK(!render3d_create_resource(&scratch3d,7,c,R3D_D24S8,w,h,0,0,&depth));
    struct render3d_context *ctx=&scratch3d.contexts[0];
    struct render3d_resource *rc=&ctx->resources[0],*rd=&ctx->resources[1];
    CHECK(rc->hardware && rd->hardware);
    uint32_t *pixels=malloc(n*4),*z=malloc(n*4),*reference=malloc(n*4); CHECK(pixels && z && reference);
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
        pixels[y*w+x]=q3_pattern3d(x,y); z[y*w+x]=0x5a000000u|((x+y*w)&0xffffffu);
    }
    CHECK(!render3d_upload(&scratch3d,7,c,color,pixels,n*4) && !render3d_upload(&scratch3d,7,c,depth,z,n*4));
    /* 1. Upload over the bound: 614400 aperture writes at 0.4 us = 246 ms. */
    write_delay_ns3d=400; write_carry_ns3d=0;
    struct render3d_request *q=calloc(1,sizeof(*q)); CHECK(q);
    q->target=color; q->depth=depth; q->flags=R3D_DEPTH_TEST|R3D_DEPTH_WRITE;
    q->state.depth_func=R3D_ALWAYS;
    q3_quad3d(q,0,100,100,200,200,8388608,0xff00ff00);
    struct render3d_fence fence;
    unsigned draws=draw3d,uploads=gpu3d.uploads,slices_before=gpu3d.transfer_slices,slices;
    CHECK(!render3d_submit(&scratch3d,7,c,q,sizeof(*q),&fence));
    int e=render3d_step(&scratch3d);
    CHECK(e==-EAGAIN && scratch3d.queued==1 && !ctx->failure && !scratch3d.quarantined && draw3d==draws);
    CHECK((rc->resident && !rc->transferred && rd->transferred && !rd->resident) ||
          (!rc->resident && rc->transferred));
    unsigned steps=q3_run3d(&slices)+1;
    CHECK(steps>=2 && draw3d==draws+2 && rc->resident && rd->resident && !rc->transferred && !rd->transferred);
    CHECK(gpu3d.uploads==uploads+2 && gpu3d.transfer_slices>slices_before && !ctx->failure);
    unsigned upload_slices=(unsigned)(gpu3d.transfer_slices-slices_before);
    write_delay_ns3d=0;
    /* 2. Download over the bound: 307200 reads at 2 us per attachment. */
    read_delay3d=2;
    unsigned calls[2],downloads[2];
    uint64_t readback_start=m.us;
    unsigned readbacks=memory3d;
    CHECK(!q3_read3d(c,color,pixels,n*4,&downloads[0]) && !q3_read3d(c,depth,z,n*4,&downloads[1]));
    CHECK(downloads[0]>=3 && downloads[1]>=3 && !ctx->failure && !rc->stale && !rd->stale && !rc->transferred);
    CHECK(memory3d-readbacks==2*(n+2048) && m.us-readback_start==2u*(memory3d-readbacks));
    printf("fx-gllost readback model: 640x480 colour/depth accesses=%u cost_us=2 frame_readback_us=%llu calls=%u+%u retries=%u PASS\n",
        memory3d-readbacks,(unsigned long long)(m.us-readback_start),downloads[0],downloads[1],downloads[0]+downloads[1]-2);
    read_delay3d=0;
    /* fx-gllost: CPU elapsed time is not an incomplete engine event. A
     * completed read window interrupted for 1.5 ms must not poison the
     * context (the old code repeats that saved -110 for all 64 retries).
     * A longer interruption crosses the transfer budget: publish no partial
     * user output, retain progress, restore the tile register and resume. */
    for (unsigned stall=0;stall<4;stall++) {
        rc->stale=true;
        memset(pixels,0x6b,n*4);
        uint32_t tile_before=m.reg[0x48c40/4];
        if (stall>=2) guard_stall_us3d=stall&1 ? 250000 : 1500;
        else read_stall_us3d=stall ? 250000 : 1500;
        unsigned before=gpu3d.transfer_slices;
        int interrupted=render3d_readback(&scratch3d,7,c,color,pixels,n*4);
        CHECK(!ctx->failure && !scratch3d.quarantined && !gpu3d.lost && !locks);
        CHECK(m.reg[0x48c40/4]==tile_before);
        if (stall&1) {
            CHECK(interrupted==-EAGAIN && rc->transferred==(stall==1 ? 128 : n) && rc->stale);
            CHECK(pixels[0]==0x6b6b6b6b && pixels[n-1]==0x6b6b6b6b);
            CHECK(gpu3d.transfer_slices==before+1);
            CHECK(!q3_read3d(c,color,pixels,n*4,&calls[0]) && calls[0]==1);
        } else CHECK(!interrupted && gpu3d.transfer_slices==before);
        CHECK(!rc->stale && !rc->transferred);
        CHECK(pixels[150*w+150]==0xff00ff00 && pixels[n-1]==q3_pattern3d(w-1,h-1));
    }
    /* Slow but returning VRAM also exceeds 1 ms per 128 reads. Every slice
     * must advance, and the context stays usable through all of them. */
    rc->stale=true; read_delay3d=8;
    CHECK(!q3_read3d(c,color,pixels,n*4,&calls[0]) && calls[0]>10 && calls[0]<64);
    CHECK(!ctx->failure && !scratch3d.quarantined && !rc->stale && !rc->transferred);
    read_delay3d=0;
    puts("fx-gllost: completed read/guard interrupted 1.5 ms; 250 ms read resumes at 128 pixels, intact output/checkpoint/context/tile PASS");
    CHECK(pixels[150*w+150]==0xff00ff00 && pixels[50*w+50]==q3_pattern3d(50,50) &&
        pixels[479*w+639]==q3_pattern3d(639,479) && pixels[200*w+200]==q3_pattern3d(200,200));
    CHECK((z[150*w+150]>>24)==0x5a && (z[150*w+150]&0xffffffu)!=((150+150*w)&0xffffffu));
    CHECK(z[50*w+50]==(0x5a000000u|((50+50*w)&0xffffffu)) && z[479*w+639]==(0x5a000000u|((639+479*w)&0xffffffu)));
    /* 3. Scissored clears: colour, then depth only (stencil kept). */
    memset(q,0,sizeof(*q));
    q->target=color; q->flags=R3D_CLEAR_COLOR|R3D_SCISSOR; q->clear_color=0xff112233;
    q->scissor=(struct ciuki_r3d_scissor){16,24,100,50};
    unsigned clears=scissored_clears3d;
    CHECK(!render3d_submit(&scratch3d,7,c,q,sizeof(*q),&fence) && render3d_step(&scratch3d)==1);
    CHECK(scissored_clears3d==clears+1);
    memset(q,0,sizeof(*q));
    q->target=color; q->depth=depth; q->flags=R3D_CLEAR_DEPTH|R3D_SCISSOR; q->clear_depth=0x123456;
    q->scissor=(struct ciuki_r3d_scissor){0,0,10,10};
    CHECK(!render3d_submit(&scratch3d,7,c,q,sizeof(*q),&fence) && render3d_step(&scratch3d)==1);
    CHECK(!q3_read3d(c,color,pixels,n*4,&calls[0]) && !q3_read3d(c,depth,z,n*4,&calls[1]));
    CHECK(pixels[24*w+16]==0xff112233 && pixels[73*w+115]==0xff112233);
    CHECK(pixels[24*w+15]==q3_pattern3d(15,24) && pixels[23*w+16]==q3_pattern3d(16,23) &&
        pixels[74*w+16]==q3_pattern3d(16,74) && pixels[24*w+116]==q3_pattern3d(116,24));
    CHECK(z[0]==0x5a123456u && z[9*w+9]==0x5a123456u && z[10]==(0x5a000000u|10u) && z[10*w]==(0x5a000000u|((10*w)&0xffffffu)));
    /* 4. Scissored triangles: DrawCtrl0/1 carry the box (Linux
     * savage_emit_clip_rect_s4); the same job on the scalar path agrees. */
    memset(q,0,sizeof(*q));
    q->target=color; q->flags=R3D_SCISSOR;
    q->scissor=(struct ciuki_r3d_scissor){300,200,40,30};
    q3_quad3d(q,0,280,180,380,260,0,0xffabcdef);
    draws=draw3d; unsigned clipped=scissored3d;
    CHECK(!render3d_submit(&scratch3d,7,c,q,sizeof(*q),&fence) && render3d_step(&scratch3d)==1);
    CHECK(draw3d==draws+2 && scissored3d==clipped+2);
    CHECK((m.reg[0x485e0/4]&0x00fff7ffu)==(300u|(200u<<12)) && (m.reg[0x485e0/4]&0x800u));
    CHECK((m.reg[0x485e4/4]&0x00fff7ffu)==(339u|(229u<<12)));
    CHECK(!q3_read3d(c,color,pixels,n*4,&calls[0]));
    CHECK(pixels[200*w+300]==0xffabcdef && pixels[229*w+339]==0xffabcdef);
    CHECK(pixels[200*w+299]==q3_pattern3d(299,200) && pixels[200*w+340]==q3_pattern3d(340,200) &&
        pixels[199*w+300]==q3_pattern3d(300,199) && pixels[230*w+300]==q3_pattern3d(300,230));
    /* The scalar path (software context, R3D_SCISSOR drawn by the CPU). */
    CHECK(!render3d_create_context(&scratch3d,7,R3D_SOFTWARE,&soft));
    CHECK(!render3d_create_resource(&scratch3d,7,soft,R3D_COLOR,w,h,0,0,&soft_color));
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) reference[y*w+x]=q3_pattern3d(x,y);
    CHECK(!render3d_upload(&scratch3d,7,soft,soft_color,reference,n*4));
    struct render3d_request *sq=calloc(1,sizeof(*sq)); CHECK(sq);
    *sq=*q; sq->target=soft_color;
    CHECK(!render3d_submit(&scratch3d,7,soft,sq,sizeof(*sq),&fence));
    q3_run3d(&slices);
    memset(sq,0,sizeof(*sq));
    sq->target=soft_color; sq->flags=R3D_CLEAR_COLOR|R3D_SCISSOR; sq->clear_color=0xff112233;
    sq->scissor=(struct ciuki_r3d_scissor){16,24,100,50};
    CHECK(!render3d_submit(&scratch3d,7,soft,sq,sizeof(*sq),&fence));
    q3_run3d(&slices);
    CHECK(!q3_read3d(soft,soft_color,reference,n*4,&calls[0]));
    unsigned differ=0;
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++)
        if (!(x>=100 && x<200 && y>=100 && y<200) && pixels[y*w+x]!=reference[y*w+x]) differ++;
    CHECK(!differ);
    /* 5. A partial scissored clear never stands in for the upload; a box
     * covering the whole target does (f7-15 full-clear rule). */
    CHECK(!render3d_upload(&scratch3d,7,c,color,reference,n*4) && !rc->resident);
    memset(q,0,sizeof(*q));
    q->target=color; q->flags=R3D_CLEAR_COLOR|R3D_SCISSOR; q->clear_color=0xff445566;
    q->scissor=(struct ciuki_r3d_scissor){0,0,w,h-1};
    uploads=gpu3d.uploads; unsigned skips=gpu3d.upload_skips;
    CHECK(!render3d_submit(&scratch3d,7,c,q,sizeof(*q),&fence)); q3_run3d(&slices);
    CHECK(gpu3d.uploads==uploads+1 && gpu3d.upload_skips==skips && rc->resident);
    CHECK(!q3_read3d(c,color,pixels,n*4,&calls[0]) && pixels[(h-1)*w+5]==reference[(h-1)*w+5] && pixels[5]==0xff445566);
    CHECK(!render3d_upload(&scratch3d,7,c,color,reference,n*4));
    q->scissor=(struct ciuki_r3d_scissor){0,0,w,h};
    CHECK(!render3d_submit(&scratch3d,7,c,q,sizeof(*q),&fence)); q3_run3d(&slices);
    CHECK(gpu3d.uploads==uploads+1 && gpu3d.upload_skips==skips+1);
    /* 6. Wire validation: an empty or outside box, or a box without the flag. */
    q->scissor=(struct ciuki_r3d_scissor){0,0,0,10};
    CHECK(render3d_submit(&scratch3d,7,c,q,sizeof(*q),&fence)==-EINVAL);
    q->scissor=(struct ciuki_r3d_scissor){630,0,20,10};
    CHECK(render3d_submit(&scratch3d,7,c,q,sizeof(*q),&fence)==-EINVAL);
    q->flags=R3D_CLEAR_COLOR; q->scissor=(struct ciuki_r3d_scissor){1,0,0,0};
    CHECK(render3d_submit(&scratch3d,7,c,q,sizeof(*q),&fence)==-EINVAL);
    /* fx-q3lease: display colour bpp never constrains the Z attachment.
     * Exercise Q3's 640x480 RGB565 + D24S8 against the packet decoder. */
    gpu3d.color565_qualified=true;
    unsigned mixed,packed,mixed_depth;
    FULL_CHECK(!render3d_create_context(&scratch3d,7,R3D_HARDWARE_REQUIRED,&mixed));
    FULL_CHECK(!render3d_create_resource(&scratch3d,7,mixed,R3D_COLOR565,w,h,0,0,&packed));
    FULL_CHECK(!render3d_create_resource(&scratch3d,7,mixed,R3D_D24S8,w,h,0,0,&mixed_depth));
    memset(q,0,sizeof(*q));
    q->target=packed; q->depth=mixed_depth;
    q->flags=R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_CLEAR_STENCIL;
    q->clear_color=0xff0000ff; q->clear_depth=0xffffff;
    q->stencil.write_mask=255; q->stencil.clear=0x5a;
    unsigned qualification_writes=writes3d;
    gpu3d.color565_qualified=false;
    FULL_CHECK(render3d_submit(&scratch3d,7,mixed,q,sizeof(*q),&fence)==-EOPNOTSUPP);
    gpu3d.color565_qualified=true; gpu3d.depth24_qualified=false;
    FULL_CHECK(render3d_submit(&scratch3d,7,mixed,q,sizeof(*q),&fence)==-EOPNOTSUPP);
    gpu3d.depth24_qualified=true;
    FULL_CHECK(writes3d==qualification_writes && !scratch3d.queued);
    FULL_CHECK(!render3d_submit(&scratch3d,7,mixed,q,sizeof(*q),&fence)); q3_run3d(&slices);
    memset(q,0,sizeof(*q)); q->target=packed; q->depth=mixed_depth;
    q->flags=R3D_DEPTH_TEST|R3D_DEPTH_WRITE; q->state.depth_func=R3D_LESS;
    q3_quad3d(q,0,100,100,200,200,0x800000,0xff00ff00);
    unsigned packed_draws=draw3d;
    FULL_CHECK(!render3d_submit(&scratch3d,7,mixed,q,sizeof(*q),&fence)); q3_run3d(&slices);
    FULL_CHECK(draw3d==packed_draws+2);
    /* RGB565 is packed in VRAM; the service's RAM/readback is canonical ARGB. */
    FULL_CHECK(!q3_read3d(mixed,packed,pixels,n*4,&calls[0]) && !q3_read3d(mixed,mixed_depth,z,n*4,&calls[1]));
    FULL_CHECK(pixels[150*w+150]==0xff00ff00 && pixels[50*w+50]==0xff0000ff && pixels[n-1]==0xff0000ff);
    FULL_CHECK(z[150*w+150]==0x5a800000 && z[50*w+50]==0x5affffff);
    puts("fx-q3lease Savage: hardware-required 640x480 RGB565/D24S8 clear/draw/readback, preserved stencil, independent qualification refusals PASS");
    CHECK(!ctx->failure && !scratch3d.quarantined && !gpu3d.lost);
    savage3d_precision_gate=gate;
    free(q); free(sq); free(pixels); free(z); free(reference);
    CHECK(!render3d_close(&scratch3d) && !allocations3d); finish();
    printf("fx-q3-savage: texture limit 512 on the T23 heaps, scissor DrawCtrl0/1 and clip-box clears equal to the scalar path, "
        "640x480 colour+D24S8 upload in %u steps (%u slices) and downloads in %u/%u calls without a context failure PASS\n",
        steps,upload_slices,downloads[0],downloads[1]);
}
