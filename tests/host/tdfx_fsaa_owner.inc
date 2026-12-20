/* SPDX-License-Identifier: MIT. Actual FSAA owner/translator/transport with
 * independently addressed primary and secondary memories. */
static void fsaa_raw(unsigned chips, unsigned samples, unsigned bits, unsigned height, bool old)
{
    const unsigned width = 17, cpp = bits/8;
    chip = chip_new(); sli_test_chips = chips;
    owner = (struct tdfx_mesa_owner){.ready = 1, .generation = 12, .device = 9, .scanout_pitch = width*cpp,
        .submit = owner_submit, .memory = owner_memory, .lost = sli_raw_lost};
    sli_start_fixture(); heap_end = VRAM_BYTES; submits = sli_losses = 0;
    const struct render3d_backend backend = {.drm = &tdfx_mesa_drm_driver};
    struct render3d_service srv = {.host = {.alloc = allocate, .free = deallocate}, .backend = &backend, .device = &owner,
        .generation = 12, .heap_first = heap_first, .heap_end = heap_end, .admission = true};
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_OPEN, .width = width, .height = height,
        .format = bits, .levels = bits == 32 ? 24 : 16};
    struct ciuki_drm_info info; void *client;
    assert(!tdfx_mesa_drm_driver.open(&srv, &a, &info, &client));
    struct tdfx_mesa_config k;
    assert(!tdfx_mesa_layout(9, width, height, bits, a.levels, heap_first, heap_end, &k));
    struct ciuki_w32_render3d_args config = {.resource = CM_TDFX_CONFIGURE_AA};
    struct cm_tdfx_aa aa = {.version = 1, .samples = samples, .force_old = old};
    aa.jitter.present = (1u << CM_TDFX_JITTER_COUNT)-1u;
    for (unsigned i = 0; i < CM_TDFX_JITTER_COUNT; i++) aa.jitter.value[i] = i*3u;
    struct cm_tdfx_aa invalid = aa; invalid.samples = 3;
    assert(tdfx_mesa_drm_driver.control(client, &config, &invalid, sizeof invalid) == -22 && !submits);
    invalid = aa; invalid.force_old = 2;
    assert(tdfx_mesa_drm_driver.control(client, &config, &invalid, sizeof invalid) == -22 && !submits);
    invalid = aa; invalid.version = 2;
    assert(tdfx_mesa_drm_driver.control(client, &config, &invalid, sizeof invalid) == -22 && !submits);
    invalid = aa; invalid.jitter.present |= 1u << 31;
    assert(tdfx_mesa_drm_driver.control(client, &config, &invalid, sizeof invalid) == -22 && !submits);
    invalid = aa; invalid.jitter.value[27] = 128;
    assert(tdfx_mesa_drm_driver.control(client, &config, &invalid, sizeof invalid) == -22 && !submits);
    invalid = aa; invalid.jitter.present &= ~2u;
    assert(tdfx_mesa_drm_driver.control(client, &config, &invalid, sizeof invalid) == -22 && !submits);
    assert(tdfx_mesa_drm_driver.control(client, &config, &aa, sizeof aa-1) == -22 && !submits);
    assert(!tdfx_mesa_drm_driver.control(client, &config, &aa, sizeof aa) && !submits);
    unsigned per = old || samples > chips ? 2 : 1, groups = chips*per/samples, peers = chips/groups;
    k.samples = samples; k.sli_count = groups; k.samples_per_chip = per; k.force_old = old;
    k.jitter = aa.jitter;
    k.texture_bytes = aa.texture_bytes; k.second_front = aa.front; k.second_back = aa.back; k.second_depth = aa.depth;
    assert((per == 2) == !!aa.front);
    if (per == 2) assert(aa.front >= k.texture+k.texture_bytes+4096u && aa.back > aa.front && aa.depth > aa.back &&
        aa.depth+k.buffer_bytes <= k.back-4096u);
    assert(tdfx_mesa_drm_driver.control(client, &config, &aa, sizeof aa) == -16);
    for (unsigned reverse = 0; reverse < 2; reverse++) {
        uint32_t words[] = {PK4(1,0x44,1), 1u | (1u << 9) | (1u << 10) | (reverse << 17),
            PK4(1,0x52,1), 0xff336699u, PK4(1,0x4c,1), 0x1234, PK4(1,0x49,1), 0};
        assert(!sli_raw_control(client, words, sizeof words/4));
        struct tdfx_napalm_aa_request request = {.chips = chips, .samples = samples,
            .force_old = old, .fbz_mode = reverse << 17, .ctx = &aa.jitter, .jitter = cm_tdfx_jitter_get};
        struct tdfx_napalm_aa_plan plan;
        assert(!tdfx_port_napalm_aa_plan(&request, &plan));
        for (unsigned die = 0; die < chips; die++) {
            /* The translator changes scanline ownership for reversed odd
             * heights, but preserves all original seven-bit jitter fields. */
            assert((sli_dies[die]->fbi[0x84] & 0x0fffffffu) == (plan.aa[die] & 0x0fffffffu));
        }
        uint32_t colour = cpp == 4 ? 0xff336699u : 0x3333u;
        for (unsigned y = 0; y < height; y++) for (unsigned x = 0; x < width; x++)
        for (unsigned peer = 0; peer < peers; peer++) for (unsigned sample = 0; sample < per; sample++) {
            struct chip *die = sli_dies[(y%groups)*peers+peer];
            uint32_t value = 0, at = chip_tile(sample ? k.second_back : k.back,k.tile_stride,x*cpp,y/groups);
            memcpy(&value, die->vram+at,cpp); assert(value == colour);
            at = chip_tile(sample ? k.second_depth : k.depth,k.tile_stride,x*cpp,y/groups); value = 0;
            memcpy(&value, die->vram+at,cpp); assert(value == 0x1234);
        }
    }
    /* Packet-5 byte enables must reach every primary/secondary front
     * attachment belonging to this row, including a one-dword packet. */
    for (unsigned peer=0;peer<peers;peer++) for (unsigned sample=0;sample<per;sample++)
        memset(sli_dies[((height-1)%groups)*peers+peer]->vram+
            (sample?k.second_front:k.front)+((height-1)/groups)*k.color_pitch,0xa5,4);
    uint32_t upload[] = {5u | (1u << 3) | (5u << 26), k.front+(height-1)*k.color_pitch, 0x11223344u};
    assert(!sli_raw_control(client,upload,3));
    for (unsigned peer=0;peer<peers;peer++) for (unsigned sample=0;sample<per;sample++) {
        uint32_t value;
        memcpy(&value,sli_dies[((height-1)%groups)*peers+peer]->vram+
            (sample?k.second_front:k.front)+((height-1)/groups)*k.color_pitch,4);
        assert(value == 0x11a533a5u);
    }
    /* Different values in every sample distinguish real resolve from a
     * primary-only read, and unresolved swap from resolved replication. */
    uint8_t *want = calloc(width*height,cpp), *out = malloc(width*height*cpp); assert(want && out);
    for (unsigned y = 0; y < height; y++) for (unsigned x = 0; x < width; x++) {
        unsigned sum = 0;
        for (unsigned peer = 0; peer < peers; peer++) for (unsigned sample = 0; sample < per; sample++) {
            unsigned component = 16u+peer*32u+sample*64u+(y%3u)*8u;
            uint32_t value = cpp == 4 ? 0xff000000u | component*0x010101u :
                ((component >> 3) << 11) | ((component >> 2) << 5) | (component >> 3);
            uint32_t at = chip_tile(sample ? k.second_back : k.back,k.tile_stride,x*cpp,y/groups);
            memcpy(sli_dies[(y%groups)*peers+peer]->vram+at,&value,cpp);
            sum += component;
        }
        unsigned component = sum/samples;
        uint32_t expected = cpp == 4 ? 0xff000000u | component*0x010101u :
            ((component >> 3) << 11) | ((component >> 2) << 5) | (component >> 3);
        memcpy(want+(y*width+x)*cpp,&expected,cpp);
    }
    assert(!tdfx_mesa_drm_driver.transfer(client,CIUKI_DRM_BACK,0,out,width*height*cpp,false));
    assert(!memcmp(out,want,width*height*cpp));
    unsigned fmt = bits == 32 ? 5 : 3;
    uint32_t swap[] = {WAX4(0x0d,1), k.back | (1u << 31), WAX4(0x15,1), k.tile_stride | (fmt << 16),
        WAX4(0x17,0x39), 0, width | (height << 16), 0, 0xcc000101u};
    assert(!sli_raw_control(client,swap,sizeof swap/4));
    assert(!tdfx_mesa_drm_driver.transfer(client,CIUKI_DRM_FRONT,0,out,width*height*cpp,false));
    assert(!memcmp(out,want,width*height*cpp));
    struct fb_device fb = {.generation=12,.width=width,.height=height,.pitch=width*cpp,
        .size=width*height*cpp,.mapped=out,.bpp=bits,.green_size=6};
    memset(out,0,fb.size); assert(!tdfx_mesa_drm_driver.present(client,&fb) && !memcmp(out,want,fb.size));
    memset(out,0,fb.size);
    struct render3d_window window = {.count=1,.box={{1,0,width-1,height}}};
    assert(!tdfx_mesa_drm_driver.present_window(client,&fb,CIUKI_DRM_BACK,&window));
    for (unsigned y=0;y<height;y++) {
        assert(!memcmp(out+(y*width+1)*cpp,want+(y*width+1)*cpp,(width-2)*cpp));
        for (unsigned b=0;b<cpp;b++) assert(!out[y*width*cpp+b] && !out[((y+1)*width-1)*cpp+b]);
    }
    /* Software spans replicate writes into every contributing sample. */
    assert(!tdfx_mesa_drm_driver.transfer(client,CIUKI_DRM_BACK,0,want,width*height*cpp,true));
    for (unsigned y=0;y<height;y++) for (unsigned peer=0;peer<peers;peer++) for (unsigned sample=0;sample<per;sample++)
        for (unsigned x=0;x<width;x++) {
            unsigned at=chip_tile(sample?k.second_back:k.back,k.tile_stride,x*cpp,y/groups);
            assert(!memcmp(sli_dies[(y%groups)*peers+peer]->vram+at,want+(y*width+x)*cpp,cpp));
        }
    assert(!sli_losses && !srv.quarantined && !tdfx_mesa_drm_driver.close(client));
    free(want); free(out);
    for (unsigned die=0;die<chips;die++) chip_free(sli_dies[die]);
}
static void fsaa_tests(void)
{
    for (unsigned chips=1;chips<=4;chips*=2) for (unsigned samples=2;samples<=chips*2;samples*=2)
        for (unsigned bits=16;bits<=32;bits+=16) for (unsigned h=1;h<=5;h+=2) fsaa_raw(chips,samples,bits,h,false);
    fsaa_raw(2,2,32,5,true); fsaa_raw(4,2,32,5,true);
    chip=chip_new(); sli_test_chips=1;
    owner=(struct tdfx_mesa_owner){.ready=1,.generation=12,.device=9,.submit=owner_submit,.memory=owner_memory};
    sli_start_fixture(); submits=0;
    const struct render3d_backend backend = {.drm = &tdfx_mesa_drm_driver};
    struct render3d_service srv={.host={.alloc=allocate,.free=deallocate},.backend=&backend,.device=&owner,
        .generation=12,.heap_first=0x200000u,.heap_end=0x1000000u,.admission=true};
    struct ciuki_w32_render3d_args open={.kind=CIUKI_DRM_OPEN,.width=1024,.height=768,.format=32,.levels=24};
    struct ciuki_drm_info info; void *client;
    assert(!tdfx_mesa_drm_driver.open(&srv,&open,&info,&client));
    struct cm_tdfx_aa aa={.version=1,.samples=2}, before=aa;
    struct ciuki_w32_render3d_args set={.resource=CM_TDFX_CONFIGURE_AA};
    assert(tdfx_mesa_drm_driver.control(client,&set,&aa,sizeof aa)==-12 && !memcmp(&aa,&before,sizeof aa) && !submits);
    struct cm_tdfx_topology topology;
    struct ciuki_w32_render3d_args query={.resource=CM_TDFX_TOPOLOGY};
    assert(!tdfx_mesa_drm_driver.control(client,&query,&topology,sizeof topology) && topology.samples==1);
    assert(!tdfx_mesa_drm_driver.close(client)); chip_free(chip);
    puts("FSAA actual owner: original controls, independent sample fills, Y origins/odd heights, sample-preserving swap, "
         "colour reads, fullscreen/clipped resolve, replicated LFB writes and atomic configuration refusals PASS");
}
