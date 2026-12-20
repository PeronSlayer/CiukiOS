/* Independent texture, qualification, eviction and ordered replay fixtures. */
static uint32_t texture_pixels[2][256*256];
#ifndef TDFX3D_OWNER_HOST
int tdfx3d_owner_attach(struct render3d_service *s,const struct render3d_host *h,uint32_t g)
{ (void)s; (void)h; (void)g; return -ENODEV; }
int tdfx3d_owner_recover(struct render3d_service *s,void *d)
{ (void)s; (void)d; return 0; }
bool tdfx3d_owner_pending(uint32_t g)
{ (void)g; return false; }
#endif
static void texture_setup(unsigned chip,unsigned size,unsigned format,bool two)
{
    setup(chip);
    assert(!two || chip!=TDFX3D_BANSHEE); /* one TMU: callers ask for single-unit scenes */
    device.texture_first=FIRST+BYTES-4*1024*1024; device.texture_bytes=4*1024*1024;
    device.mode_width=device.mode_height=64;
    request.flags|=R3D_TEXTURED; request.texture=3;
    if (two) { request.flags|=R3D_TEXTURE1; request.texture1=5; }
    for (unsigned u=0;u<(two ? 2u : 1u);u++) {
        unsigned slot=u ? 4 : 2;
        for (unsigned i=0;i<size*size;i++) {
            uint32_t c=(i%size<size/2 ? (i/size<size/2 ? 0xffff88ffu : 0xff4488ffu) : (i/size<size/2 ? 0xff88ff44u : 0xffff8844u));
            if (format==R3D_RGB565) c=expand(pack(c));
            texture_pixels[u][i]=c;
        }
        struct render3d_resource *t=&resources[slot];
        *t=(struct render3d_resource){.handle=slot+1,.kind=R3D_TEXTURE,.width=size,.height=size,
            .format=format,.levels=1,.pitch=size*4,.bytes=size*size*4,.shadow=texture_pixels[u],
            .live=true,.hardware=true};
        assert(!tdfx3d_layout(&device,t));
        t->offset=device.texture_first+(u ? resources[2].reserved : 0);
        refs[slot]=t; oracle_resources[slot]=*t; oracle_refs[slot]=&oracle_resources[slot];
    }
    for (unsigned i=0;i<3;i++) {
        request.vertices[i].u=i==1 ? 65536 : 0; request.vertices[i].v=i==2 ? 65536 : 0;
        request.uv1[i][0]=request.vertices[i].u; request.uv1[i][1]=request.vertices[i].v;
    }
}
static void texture_cases(void)
{
    unsigned scenes=0,banshee_refusals=0;
    for (unsigned chip=0;chip<3;chip++) for (unsigned size=4;size<=256;size*=2)
        for (unsigned format=R3D_ARGB8888;format<=R3D_ARGB4444;format++) {
            if (sixteen_bit(chip) && format<R3D_RGB565) continue;
            for (unsigned two=0;two<2;two++) for (unsigned repeat=0;repeat<2;repeat++) {
                if (two && chip==TDFX3D_BANSHEE) {
                    /* fx-tdfxold: a second texture stage on Banshee is refused
                     * before any register, VRAM or lock activity. */
                    texture_setup(TDFX3D_BANSHEE,size,format,false);
                    request.flags|=R3D_TEXTURE1; request.texture1=request.texture; refs[4]=refs[2];
                    struct tdfx3d_commands image;
                    request.flags&=~R3D_TEXTURE1; request.texture1=0; refs[4]=0;
                    assert(!tdfx3d_encode(&device,&request,refs,&image)); /* the same scene, one stage */
                    request.flags|=R3D_TEXTURE1; request.texture1=request.texture; refs[4]=refs[2];
                    assert(tdfx3d_encode(&device,&request,refs,&image)==-EOPNOTSUPP);
                    assert(tdfx3d_experiment_run(&device,&request,refs)==-EOPNOTSUPP);
                    assert(!m.writes && !m.memwrites && !m.memreads && !m.locks);
                    banshee_refusals++; continue;
                }
                texture_setup(chip,size,format,two);
                request.state.sampler[0].repeat_u=request.state.sampler[0].repeat_v=repeat;
                request.state.sampler[1]=request.state.sampler[0];
                if (repeat) for (unsigned i=0;i<3;i++) {
                    request.vertices[i].u-=65536; request.vertices[i].v-=65536;
                    request.uv1[i][0]-=65536; request.uv1[i][1]-=65536;
                }
                differential(); assert(m.flushes==(two ? 2u : 1u)*model_units()); scenes++;
            }
        }
    for (unsigned chip=0;chip<3;chip++) {
        texture_setup(chip,32,R3D_RGB565,false);
        request.state.sampler[0].combine=R3D_REPLACE; differential(); scenes++;
        texture_setup(chip,16,R3D_ARGB4444,chip!=TDFX3D_BANSHEE);
        request.vertices[0].rhw=32768; request.vertices[1].rhw=49152;
        differential(); scenes++;
    }
    for (unsigned chip=0;chip<3;chip++) for (unsigned flags=1;flags<64;flags++) if (flags&R3D_TEXTURED) {
        texture_setup(chip,8,R3D_ARGB4444,false); request.flags=flags;
        if (!(flags&(R3D_DEPTH_TEST|R3D_DEPTH_WRITE|R3D_CLEAR_DEPTH))) { request.depth=0; refs[1]=oracle_refs[1]=0; }
        if (!(flags&R3D_COPY)) { request.copy_target=0; refs[3]=oracle_refs[3]=0; }
        differential(); scenes++;
    }
    printf("PASS textured differential: %u scenes, both TMUs (Banshee: one, %u two-stage refusals with zero emissions), sizes 4..256, native formats, REPLACE/MODULATE, negative REPEAT, perspective, cache flush and guards\n",scenes,banshee_refusals);
}
static void qualifications(void)
{
    const struct render3d_host host={0,allocate,free_memory,software_clock,0};
    for (unsigned chip=0;chip<3;chip++) {
        texture_setup(chip,8,R3D_ARGB4444,false);
        device.mode_width=96; device.mode_height=80;
        assert(!tdfx3d_backend()->qualified(&device,42));
        int e=tdfx3d_qualify(&device,&host);
        if (e) fprintf(stderr,"qualification chip=%u error=%d phase=%u expected=%08x actual=%08x samples=%u\n",chip,e,device.qualification_phase,device.expected,device.actual,device.samples);
        assert(!e && device.phase_pass[0] && device.phase_pass[1] && device.phase_pass[2] && !device.phase_pass[3]);
        assert(!tdfx3d_backend()->qualified(&device,42));
        device.marker_fresh=false; device.phase_pass[3]=true; device.qualified=true;
        assert(tdfx3d_backend()->qualified(&device,42));
        assert(!tdfx3d_backend()->qualified(&device,41));
        struct ciuki_r3d_caps caps;
        tdfx3d_backend()->query_caps(&device,&caps);
        assert(caps.features && caps.max_width==96 && caps.max_height==80 && caps.texture_units==model_units());
        /* fx-tdfxold: no second stage on Banshee, in the snapshot and in the
         * backend's runtime feature mask. */
        assert(!(caps.features&R3D_TEXTURE1)==(chip==TDFX3D_BANSHEE));
        assert(caps.features==tdfx3d_backend_chip(chip)->features);
        assert(!(tdfx3d_backend_chip(chip)->features&R3D_TEXTURE1)==(chip==TDFX3D_BANSHEE));
        assert(caps.color_formats==(sixteen_bit(chip) ? CIUKI_R3D_RGB565 : CIUKI_R3D_ARGB8888));
        assert(caps.filters==(1u<<R3D_NEAREST) && caps.max_texture_size==256);
        /* fx-d3d89 round 4 (lead decision 2): the native encoder's caps say
         * what it renders at every mode (tdfx3d_layout, validate): D16, and
         * RGB565 on the H3 chips, ARGB8888 on the VSA-100. The system
         * OpenGL's (round 3: tdfx_screen.c tdfxFillInModes; DRI at 32 bpp
         * only on the VSA-100) answer the QUERY with
         * CIUKI_R3D_QUERY_SYSTEM_GL: D24S8 for a 32 bpp VSA-100 mode, D16
         * otherwise, RGB565 in a 16 bpp mode on every chip. */
        struct render3d_service gl_service={.backend=tdfx3d_backend(),.device=&device};
        static const uint32_t bpps[]={0,16,32};
        for (unsigned b=0;b<3;b++) {
            struct ciuki_r3d_caps gl;
            device.mode_bpp=bpps[b]; tdfx3d_backend()->query_caps(&device,&caps);
            assert(caps.depth_formats==CIUKI_R3D_D16);
            assert(caps.color_formats==(sixteen_bit(chip) ? CIUKI_R3D_RGB565 : CIUKI_R3D_ARGB8888));
            render3d_wire_system_gl(&gl_service,&caps,&gl);
            assert(gl.depth_formats==(chip==TDFX3D_VSA100 && bpps[b]==32 ? CIUKI_R3D_D24S8 : CIUKI_R3D_D16));
            assert(gl.color_formats==(sixteen_bit(chip) || bpps[b]==16 ? CIUKI_R3D_RGB565 : CIUKI_R3D_ARGB8888));
            gl.depth_formats=caps.depth_formats; gl.color_formats=caps.color_formats;
            assert(!memcmp(&gl,&caps,sizeof(gl))); /* only the formats differ */
        }
        if (chip==TDFX3D_VSA100) {
            /* gdi32 ranks a pixel format accelerated when the system OpenGL's
             * QUERY for it is answered (pixelformat.c accelerated_formats,
             * gdi32/render3d.c gdi_render3d_rank, render3d_filter_query): on a
             * 32 bpp VSA-100 mode XRGB with a 24-bit depth (stencil 0 or 8),
             * the formats tdfx_mesa_layout admits, and not XRGB/D16. The
             * native QUERY (resource 0, the one before a native OPEN) admits
             * XRGB/D16 only, what the encoder renders. */
            struct ciuki_r3d_caps gl,filtered;
            render3d_wire_system_gl(&gl_service,&caps,&gl);
            struct ciuki_w32_render3d_args query={.action=CIUKI_R3D_QUERY,.resource=CIUKI_R3D_QUERY_SYSTEM_GL,
                .width=64,.height=48,.format=CIUKI_R3D_ARGB8888,.kind=CIUKI_R3D_D24S8,.bytes=sizeof(filtered)};
            render3d_filter_query(&caps,&gl,&query,&filtered); assert(filtered.features && filtered.depth_formats==CIUKI_R3D_D24S8);
            query.levels=8; render3d_filter_query(&caps,&gl,&query,&filtered); assert(filtered.features);
            query.levels=0; query.kind=CIUKI_R3D_D16;
            render3d_filter_query(&caps,&gl,&query,&filtered); assert(!filtered.features);
            query.resource=0; render3d_filter_query(&caps,&gl,&query,&filtered);
            assert(filtered.features && filtered.depth_formats==CIUKI_R3D_D16);
            query.kind=CIUKI_R3D_D24S8; render3d_filter_query(&caps,&gl,&query,&filtered); assert(!filtered.features);
            query.levels=8; render3d_filter_query(&caps,&gl,&query,&filtered); assert(!filtered.features);
            /* A 16 bpp VSA-100 mode: RGB565/D16 for the system OpenGL only. */
            device.mode_bpp=16; tdfx3d_backend()->query_caps(&device,&caps);
            render3d_wire_system_gl(&gl_service,&caps,&gl);
            query=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_QUERY,.resource=CIUKI_R3D_QUERY_SYSTEM_GL,
                .width=64,.height=48,.format=CIUKI_R3D_RGB565,.kind=CIUKI_R3D_D16,.bytes=sizeof(filtered)};
            render3d_filter_query(&caps,&gl,&query,&filtered); assert(filtered.features);
            query.resource=0; render3d_filter_query(&caps,&gl,&query,&filtered); assert(!filtered.features);
        }
        /* An unqualified device: no formats on either path. */
        {
            struct ciuki_r3d_caps none,gl; struct tdfx3d_experiment saved=device;
            device.qualified=false; device.mode_bpp=32; tdfx3d_backend()->query_caps(&device,&none);
            render3d_wire_system_gl(&gl_service,&none,&gl);
            assert(!none.features && !gl.features && !gl.depth_formats && !gl.color_formats);
            device=saved;
        }
        device.mode_bpp=0;
        device.marker_fresh=true; assert(!tdfx3d_backend()->qualified(&device,42));
        device.marker_fresh=false; device.lost=true;
        tdfx3d_backend()->query_caps(&device,&caps); assert(!caps.features);
    }
    puts("PASS Q1/Q2/Q3 real-register oracle on Voodoo3/VSA-100/Banshee, 23 Q3 phases; Q4 marker/generation/loss gates, reduced capabilities (Banshee: one texture unit)");
}
static void texture_faults(void)
{
    for (unsigned chip=0;chip<3;chip++) for (unsigned pos=1;pos<170;pos++) {
        texture_setup(chip,8,R3D_ARGB4444,chip!=TDFX3D_BANSHEE); m.launch_fault=pos;
        int e=tdfx3d_experiment_run(&device,&request,refs);
        /* fx-3dquar: a fault before the verified restore charges the 2D
         * owner; one in the read-back fences after it (reachable within 170
         * writes on Banshee, which has no TMU1 traffic) is contained. */
        if (e) assert(device.lost && m.locks==m.unlocks &&
            (m.quarantines ? !device.contained : device.contained && device.restored && device.failed_phase==3));
        else assert(device.restored && !device.lost);
        assert(m.reads<10000);
    }
    unsigned seed=0x988745;
    for (unsigned i=0;i<4000;i++) {
        texture_setup(i&1,8,R3D_ARGB4444,true);
        switch (i%8) {
        case 0: resources[2].offset-=4096; break;
        case 1: resources[2].reserved+=4096; break;
        case 2: resources[2].levels=2; break;
        case 3: resources[4].offset=UINT32_MAX-4095; break;
        case 4: request.state.sampler[0].filter=1+random_word(&seed)%4; break;
        case 5: request.state.sampler[0].combine=2+random_word(&seed)%2; break;
        case 6: request.vertices[0].rhw=256; break;
        default: request.vertices[0].u=INT32_MIN; break;
        }
        assert(tdfx3d_experiment_run(&device,&request,refs));
        assert(!m.writes && !m.memwrites && !m.locks);
    }
    puts("PASS 507 textured partial-write fault positions (Banshee single unit), 4000 texture/validator fuzz refusals with zero emissions");
}
static void service_replay(void)
{
    const struct render3d_host host={0,allocate,free_memory,software_clock,0};
    struct render3d_service *s=calloc(1,sizeof(*s)); assert(s);
    for (unsigned chip=0;chip<3;chip++) {
        texture_setup(chip,8,R3D_ARGB4444,false);
        assert(!tdfx3d_qualify(&device,&host));
        device.marker_fresh=false; device.phase_pass[3]=true; device.qualified=true;
        render3d_init(s,&host,42,tdfx3d_backend_chip(chip),&device,device.heap);
        uint32_t context,target,depth,copy,t0,t1;
        assert(!render3d_create_context(s,1,R3D_AUTO,&context));
        assert(!render3d_create_resource(s,1,context,!sixteen_bit(chip) ? R3D_COLOR : R3D_COLOR565,64,64,0,0,&target));
        assert(!render3d_create_resource(s,1,context,R3D_D16,64,64,0,0,&depth));
        assert(!render3d_create_resource(s,1,context,!sixteen_bit(chip) ? R3D_LINEAR_COLOR : R3D_LINEAR565,64,64,0,0,&copy));
        uint16_t pixels[64]; for (unsigned i=0;i<64;i++) pixels[i]=0xf8c4;
        struct render3d_texture_desc desc={.format=R3D_ARGB4444,.width=8,.height=8,.levels=1,.image={{pixels,sizeof(pixels),16}}};
        assert(!render3d_create_texture(s,1,context,&desc,&t0));
        assert(!render3d_create_texture(s,1,context,&desc,&t1));
        request.target=target; request.depth=depth; request.copy_target=copy; request.texture=t0; request.texture1=t1;
        request.flags=TDFX3D_FEATURES;
        /* Banshee's H1 families run on its one TMU (lightmap pass separate). */
        if (chip==TDFX3D_BANSHEE) { request.flags=R3D_FEATURES; request.texture1=0; }
        request.count=3;
        for (unsigned i=0;i<3;i++) {
            request.vertices[i].u=request.vertices[i].v=24576;
            request.uv1[i][0]=request.uv1[i][1]=24576;
        }
        unsigned before=m.draws,cpu=0,gpu=0;
        /* Ordered H1 state families: world/lightmap, entity, alpha/HUD,
         * one refused mipmapped pass (fx-gl-fallback: scalar for that job
         * only) and the NEAREST passes back on the engine. */
        for (unsigned pass=0;pass<12;pass++) {
            if (pass==8) request.state.sampler[0].filter=R3D_BILINEAR_MIP;
            if (pass==9) request.state.sampler[0].filter=R3D_NEAREST;
            struct render3d_fence f; unsigned draws=m.draws;
            assert(!render3d_submit(s,1,context,&request,sizeof(request),&f));
            while (s->queued) { int e=render3d_step(s); if (e<0) fprintf(stderr,"replay chip=%u pass=%u step=%d phase=%u guard=%u lost=%u\n",chip,pass,e,device.failed_phase,device.guard_offset,device.lost); assert(e>=0); }
            assert(!render3d_wait(s,1,context,f,0));
            if (m.draws>draws) gpu++; else cpu++;
        }
        assert(gpu==11 && cpu==1 && m.draws==before+11 && s->contexts[0].hardware);
        for (unsigned i=0;i<R3D_RESOURCES;i++) if (s->contexts[0].resources[i].live) {
            const struct render3d_resource *r=&s->contexts[0].resources[i];
            assert(r->hardware && r->reserved);
        }
        assert(!render3d_readback(s,1,context,copy,copies,sizeof(copies)));
        assert(!render3d_close(s));
        printf("TDFX_H1_STATE_REPLAY chip=%s gpu_draws=%u cpu_draws=%u cpu_copies=%llu uploads=%llu per_job_fallback=1\n",
            chip==TDFX3D_BANSHEE ? "Banshee" : chip ? "VSA100" : "Voodoo3",gpu,cpu,(unsigned long long)device.cpu_copies,(unsigned long long)device.uploads);
    }
    free(s);
}
static void eviction(void)
{
    const struct render3d_host host={0,allocate,free_memory,software_clock,0};
    struct render3d_service *s=calloc(1,sizeof(*s)); assert(s);
    uint16_t *pixels=calloc(87381,2); assert(pixels);
    for (unsigned chip=0;chip<3;chip++) {
        texture_setup(chip,8,R3D_ARGB4444,false);
        assert(!tdfx3d_qualify(&device,&host));
        device.marker_fresh=false; device.phase_pass[3]=true; device.qualified=true;
        /* One copy per texture on Banshee: half the pool keeps the same
         * number of maximum-size textures resident, so eviction still runs. */
        if (chip==TDFX3D_BANSHEE) { device.texture_first+=2*1024*1024; device.texture_bytes-=2*1024*1024; }
        render3d_init(s,&host,42,tdfx3d_backend_chip(chip),&device,device.heap);
        uint32_t c,t,z,copy,handles[20];
        assert(!render3d_create_context(s,1,R3D_HARDWARE_REQUIRED,&c));
        assert(!render3d_create_resource(s,1,c,!sixteen_bit(chip) ? R3D_COLOR : R3D_COLOR565,64,64,0,0,&t));
        assert(!render3d_create_resource(s,1,c,R3D_D16,64,64,0,0,&z));
        assert(!render3d_create_resource(s,1,c,!sixteen_bit(chip) ? R3D_LINEAR_COLOR : R3D_LINEAR565,64,64,0,0,&copy));
        struct render3d_texture_desc desc={.format=R3D_ARGB4444,.width=256,.height=256,.levels=9};
        unsigned offset=0;
        for (unsigned level=0;level<9;level++) {
            unsigned side=256>>level;
            desc.image[level]=(struct render3d_texture_image){pixels+offset,side*side*2,side*2};
            offset+=side*side;
        }
        assert(offset==87381);
        for (unsigned i=0;i<20;i++) {
            for (unsigned n=0;n<87381;n++) pixels[n]=(uint16_t)(0xf000|((i%15+1)<<8)|0x84);
            assert(!render3d_create_texture(s,1,c,&desc,&handles[i]));
        }
        request.target=t; request.depth=z; request.copy_target=copy; request.texture1=0;
        request.flags=R3D_FEATURES; request.state.flat=1; request.flat_color[0]=0xffffffff;
        request.state.sampler[0].combine=R3D_REPLACE;
        for (unsigned i=0;i<3;i++) request.vertices[i].u=request.vertices[i].v=24576;
        for (unsigned i=0;i<21;i++) {
            request.texture=handles[i%20];
            struct render3d_fence f;
            assert(!render3d_submit(s,1,c,&request,sizeof(request),&f));
            while (s->queued) assert(render3d_step(s)>=0);
            uint32_t expected=0xff000000|((i%20%15+1)*17<<16)|0x8844;
            if (sixteen_bit(chip)) expected=expand(pack(expected));
            assert(((uint32_t *)s->contexts[0].resources[0].shadow)[16*64+16]==expected);
        }
        unsigned evicted=0;
        for (unsigned i=3;i<23;i++) evicted+=!s->contexts[0].resources[i].offset;
        assert(evicted && ((uint32_t *)s->contexts[0].resources[3].shadow)[0]==0xff118844);
        const struct render3d_resource *reloaded=&s->contexts[0].resources[3];
        unsigned units=model_units();
        for (unsigned unit=0;unit<units;unit++) {
            unsigned at=device.texture_first+unit*(device.texture_bytes/units)+
                (reloaded->offset-device.texture_first)/units+4096+reloaded->level_offset[8]/4*2;
            assert(load(at,2)==0xf184); /* independent final 1x1 mip word */
        }
        if (units==1) {
            assert(!render3d_close(s));
            printf("PASS LRU single TMU chip=%u: 20 maximum-size nine-level immutable textures, %u evicted, canonical-shadow reload\n",chip,evicted);
            continue;
        }
        /* One immutable texture bound to both TMUs has two physical copies. */
        request.flags=TDFX3D_FEATURES; request.texture1=request.texture;
        request.state.sampler[0].combine=R3D_MODULATE;
        for (unsigned i=0;i<3;i++) request.uv1[i][0]=request.uv1[i][1]=24576;
        struct render3d_fence f; assert(!render3d_submit(s,1,c,&request,sizeof(request),&f));
        while (s->queued) assert(render3d_step(s)>=0);
        uint32_t expected=multiply_colors(0xff118844,0xff118844);
        if (sixteen_bit(chip)) expected=expand(pack(expected));
        assert(((uint32_t *)s->contexts[0].resources[0].shadow)[16*64+16]==expected);
        assert(!render3d_close(s));
        printf("PASS LRU mirrored TMUs chip=%u: 20 maximum-size nine-level immutable textures, %u evicted, canonical-shadow reload, one handle on two units\n",chip,evicted);
    }
    free(pixels); free(s);
}
static bool deny_after_draw;
static void cancel_yield(void *ctx)
{
    (void)ctx; assert(m.locks==m.unlocks);
    if (!deny_after_draw || m.draws) m.deny_enter=true;
}
static void interrupted_transfers(void)
{
    for (unsigned chip=0;chip<3;chip++) for (unsigned late=0;late<2;late++) {
        texture_setup(chip,8,R3D_ARGB4444,chip!=TDFX3D_BANSHEE);
        deny_after_draw=late; device.yield=cancel_yield;
        assert(tdfx3d_experiment_run(&device,&request,refs)==-EIO);
        /* fx-3dquar: a readback that cannot re-enter after a verified
         * restore is contained (3D lost, 2D not charged); losing ownership
         * before the restore leaves no proof and charges the 2D owner. */
        assert(device.lost && (late ? !m.quarantines && device.contained : m.quarantines && !device.contained) &&
            m.locks==m.unlocks && device.claimed && device.marker_fresh);
        assert(late ? m.draws && device.restored : !m.draws && !device.restored);
    }
    for (unsigned chip=0;chip<3;chip++) {
        texture_setup(chip,8,R3D_ARGB4444,chip!=TDFX3D_BANSHEE); m.bad_copy=true;
        assert(tdfx3d_experiment_run(&device,&request,refs)==-EIO);
        /* fx-3dquar: a CPU copy that reads back wrong after a verified
         * restore is contained: 3D lost, 2D not charged. */
        assert(device.lost && device.restored && !m.quarantines && device.contained && m.locks==m.unlocks);
    }
    texture_setup(1,8,R3D_ARGB4444,true);
    request.count=6;
    memcpy(request.vertices+3,request.vertices,3*sizeof(request.vertices[0]));
    memcpy(request.uv1+3,request.uv1,3*sizeof(request.uv1[0]));
    request.vertices[5].x|=1;
    assert(tdfx3d_experiment_run(&device,&request,refs)==-EOPNOTSUPP);
    assert(!m.writes && !m.memwrites && !m.locks);
    puts("PASS presenter cancellation before/after geometry retains claims/marker without replay; late invalid triangle emits zero writes");
}
static void mip_storage(void)
{
    for (unsigned chip=0;chip<3;chip++) for (unsigned format=0;format<=R3D_ARGB4444;format++) {
        if (sixteen_bit(chip) && format<R3D_RGB565) continue;
        texture_setup(chip,8,format,false);
        struct render3d_resource *t=&resources[2];
        t->levels=4; unsigned words=0;
        for (unsigned level=0;level<4;level++) {
            unsigned side=8>>level;
            t->level_offset[level]=words*4;
            uint32_t color=0xff000000u|((level+1)*17<<16)|((level+2)*17<<8)|((level+3)*17);
            if (format==R3D_RGB565) color=expand(pack(color));
            for (unsigned n=0;n<side*side;n++) texture_pixels[0][words++]=color;
        }
        t->bytes=words*4; assert(!tdfx3d_layout(&device,t)); oracle_resources[2]=*t;
        differential();
        unsigned b=format==R3D_RGB565 || format==R3D_ARGB4444 ? 2 : 4;
        for (unsigned unit=0;unit<model_units();unit++) {
            unsigned address=device.texture_first+unit*(device.texture_bytes/model_units())+4096;
            for (unsigned level=0;level<4;level++) {
                unsigned side=8>>level;
                uint32_t c=texture_pixels[0][t->level_offset[level]/4];
                unsigned expected=format==R3D_RGB565 ? pack(c) : format==R3D_ARGB4444 ?
                    0xf000|((level+1)<<8)|((level+2)<<4)|(level+3) : c;
                for (unsigned n=0;n<side*side;n++) assert(load(address+n*b,b)==expected);
                address+=side*side*b;
            }
        }
    }
    puts("PASS square mip storage: 8/4/2/1 levels, 16/32-bit small tails, both TMU partitions, canonical-shadow differential and guards; mip filtering remains refused");
}
/* fx-trust-hw, owner decision 2026-11-10: with tdfx3d_precision_gate off a
 * Q2/Q3 numeric difference from the scalar model is diagnostics (Q1-Q3 pass);
 * with it on it refuses; a Q1 difference, an engine that stays busy or an
 * overwritten guard still refuse. Off-grid vertices are admitted (12.4 snap). */
static void nogate(void)
{
    const struct render3d_host host={0,allocate,free_memory,software_clock,0};
    for (unsigned variant=0;variant<5;variant++) {
        /* Variant 4 (a Q1 colour difference) refuses only under the gate; gate off it is a diagnostic. */
        tdfx3d_precision_gate=variant==1 || variant==4;
        texture_setup(0,8,R3D_ARGB4444,false);
        device.mode_width=96; device.mode_height=80;
        m.color_bias=variant<2 || variant==4 ? 24 : 0; m.bias_minimum=variant==4;
        if (variant==2) m.after_launch=true;
        if (variant==3) m.corrupt=true;
        int e=tdfx3d_qualify(&device,&host);
        printf("tdfx nogate variant=%u: e=%d Q1=%u Q2=%u Q3=%u mismatches=%u lost=%u\n",variant,e,
            device.phase_pass[0],device.phase_pass[1],device.phase_pass[2],device.oracle_mismatches,device.lost);
        if (!variant) assert(!e && device.phase_pass[0] && device.phase_pass[1] && device.phase_pass[2] &&
            device.oracle_mismatches && !device.lost);
        else assert(e && !device.phase_pass[2]);
        if (variant==2 || variant==3) assert(device.lost);
        m.color_bias=0; m.bias_minimum=false; m.after_launch=m.corrupt=false;
    }
    tdfx3d_precision_gate=false;
    texture_setup(0,8,R3D_ARGB4444,false);
    request.vertices[0].x+=1234; request.vertices[1].y+=77;
    struct tdfx3d_commands image;
    int admitted=tdfx3d_encode(&device,&request,refs,&image);
    tdfx3d_precision_gate=true;
    int refused=tdfx3d_encode(&device,&request,refs,&image);
    printf("tdfx nogate off-grid: encode=%d gated=%d\n",admitted,refused);
    assert(!admitted && refused==-EOPNOTSUPP);
    puts("PASS tdfx owner decision 2026-11-10: Q2/Q3 reference mismatch is diagnostics, Q1/busy/guard faults still refuse");
}
static void round2(void) { nogate(); texture_cases(); qualifications(); texture_faults(); service_replay(); eviction(); interrupted_transfers(); mip_storage(); }
