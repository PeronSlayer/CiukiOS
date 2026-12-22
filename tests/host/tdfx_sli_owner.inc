/* SPDX-License-Identifier: MIT. Register-model acceptance of the actual
 * verifier/owner translator, in addition to the complete Mesa sessions. */
static unsigned sli_losses;
static void sli_raw_lost(void *ctx) { (void)ctx; sli_losses++; }
static int sli_raw_control(void *client, const uint32_t *words, unsigned n)
{
    struct { uint32_t words, flags, data[128]; } packet = {.words = n};
    assert(n <= 128); memcpy(packet.data, words, n*4);
    struct ciuki_w32_render3d_args a = {.resource = CM_TDFX_SUBMIT};
    return tdfx_mesa_drm_driver.control(client, &a, &packet, 8+n*4);
}
static void sli_raw(unsigned chips, unsigned bits, unsigned height)
{
    const unsigned width = 129, cpp = bits/8;
    chip = chip_new();
    sli_test_chips = chips;
    owner = (struct tdfx_mesa_owner){.ready = 1, .generation = 12, .device = 9, .scanout_pitch = width*cpp,
        .submit = owner_submit, .memory = owner_memory, .lost = sli_raw_lost};
    sli_start_fixture();
    heap_end = VRAM_BYTES; submits = sli_losses = 0;
    const struct render3d_backend backend = {.drm = &tdfx_mesa_drm_driver};
    struct render3d_service srv = {.host = {.alloc = allocate, .free = deallocate}, .backend = &backend, .device = &owner,
        .generation = 12, .heap_first = heap_first, .heap_end = heap_end, .admission = true};
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_OPEN, .width = width, .height = height,
        .format = bits, .levels = bits == 32 ? 24 : 16};
    struct ciuki_drm_info info; void *client;
    assert(!tdfx_mesa_drm_driver.open(&srv, &a, &info, &client));
    struct cm_tdfx_topology topology = {0};
    struct ciuki_w32_render3d_args query = {.resource = CM_TDFX_TOPOLOGY};
    assert(!tdfx_mesa_drm_driver.control(client, &query, &topology, sizeof(topology)));
    assert(topology.version == 1 && topology.chips == chips && topology.band_height == 1 && topology.samples == 1 && !submits);
    assert(tdfx_mesa_drm_driver.control(client, &query, &topology, sizeof(topology)-1) == -22 && !submits);
    struct tdfx_mesa_config k;
    assert(!tdfx_mesa_layout(9, width, height, bits, a.levels, heap_first, heap_end, &k));
    for (unsigned reverse = 0; reverse < 2; reverse++) {
        uint32_t colour = reverse ? 0xff996633u : 0xff336699u, depth = 0x1234;
        uint32_t words[] = {PK4(1, 0x44, 1), 1u | (1u << 9) | (1u << 10) | (reverse << 17),
            PK4(1, 0x52, 1), colour, PK4(1, 0x4c, 1), depth, PK4(1, 0x49, 1), 0};
        assert(!sli_raw_control(client, words, sizeof(words)/4));
        uint32_t expected = cpp == 4 ? colour : ((colour >> 8)&0xf800u) | ((colour >> 5)&0x7e0u) | ((colour >> 3)&31u);
        for (unsigned y = 0; y < height; y++) for (unsigned x = 0; x < width; x++) {
            uint32_t at = chip_tile(k.back, k.tile_stride, x*cpp, y/chips), v = 0;
            memcpy(&v, sli_dies[y%chips]->vram+at, cpp); assert(v == expected);
            at = chip_tile(k.depth, k.tile_stride, x*cpp, y/chips); v = 0;
            memcpy(&v, sli_dies[y%chips]->vram+at, cpp); assert(v == depth);
        }
    }
    /* Packet-5 LFB uploads can cross a logical row and therefore switch
     * physical dies. W2 and WN disable different bytes; row padding and
     * every disabled byte must survive unchanged. */
    for (unsigned die = 0; die < chips; die++)
        memset(sli_dies[die]->vram+k.front, 0x5a, ((height+chips-1)/chips)*k.color_pitch);
    unsigned first = height > 1 ? k.color_pitch-4 : 0, words = height > 1 ? 2 : 1;
    const uint32_t upload[] = {5u | (words << 3) | (5u << 26) | (10u << 22),
        k.front+first, 0x11223344u, 0x55667788u};
    assert(!sli_raw_control(client, upload, words+2));
    for (unsigned y = 0; y < height; y++) for (unsigned x = 0; x < k.color_pitch; x++) {
        unsigned linear = y*k.color_pitch+x;
        uint8_t expected = 0x5a;
        if (linear >= first && linear < first+words*4) {
            unsigned i = (linear-first)/4, b = (linear-first)%4, keep = i ? 10 : 5;
            if (!(keep&(1u << b))) expected = (uint8_t)(upload[2+i] >> (8*b));
        }
        assert(sli_dies[y%chips]->vram[k.front+(y/chips)*k.color_pitch+x] == expected);
    }
    /* A different value on every logical row makes a missing/duplicated
     * slave observable at the actual presentation output. */
    uint8_t *image = calloc((size_t)width*height, cpp), *out = malloc((size_t)width*height*cpp);
    assert(image && out);
    for (unsigned y = 0; y < height; y++) for (unsigned x = 0; x < width; x++) {
        uint32_t value = cpp == 4 ? 0xff000000u | (x << 16) | (y << 3) : (x << 8) | y;
        memcpy(image+((size_t)y*width+x)*cpp, &value, cpp);
    }
    assert(!tdfx_mesa_drm_driver.transfer(client, CIUKI_DRM_BACK, 0, image, width*height*cpp, true));
    assert(!tdfx_mesa_drm_driver.transfer(client, CIUKI_DRM_BACK, 0, out, width*height*cpp, false));
    assert(!memcmp(image, out, (size_t)width*height*cpp));
    uint32_t fmt = bits == 32 ? 5 : 3;
    uint32_t swap[] = {WAX4(0x0d, 1), k.back | (1u << 31), WAX4(0x15, 1), k.tile_stride | (fmt << 16),
        WAX4(0x17, 0x39), 0, width | (height << 16), 0, 0xcc000101u};
    assert(!sli_raw_control(client, swap, sizeof(swap)/4));
    struct fb_device fb = {.width = width+3, .height = height+4, .pitch = (width+3)*cpp,
        .size = (width+3)*(height+4)*cpp, .bpp = bits, .generation = 12, .green_size = 6};
    fb.mapped = malloc(fb.size); assert(fb.mapped); memset(fb.mapped, 0xaa, fb.size);
    assert(!tdfx_mesa_drm_driver.present(client, &fb));
    for (unsigned y = 0; y < height; y++) assert(!memcmp(fb.mapped+y*fb.pitch, image+(size_t)y*width*cpp, width*cpp));
    memset(fb.mapped, 0xaa, fb.size);
    struct render3d_window window = {.x = -3, .y = 2, .count = 2,
        .box = {{1, 2, 20, (int)height+2}, {40, 2, (int)width-3, (int)height+2}}};
    assert(!tdfx_mesa_drm_driver.present_window(client, &fb, CIUKI_DRM_BACK, &window));
    for (unsigned y = 0; y < fb.height; y++) for (unsigned x = 0; x < fb.width; x++) {
        bool visible = y >= 2 && y < height+2 && ((x >= 1 && x < 20) || (x >= 40 && x < width-3));
        uint32_t v = 0, want = cpp == 4 ? 0xaaaaaaaau : 0xaaaau;
        memcpy(&v, fb.mapped+y*fb.pitch+x*cpp, cpp);
        if (visible) memcpy(&want, image+((size_t)(y-2)*width+x+3)*cpp, cpp);
        assert(v == want);
    }
    /* Linear front copies preserve memmove ordering both within one row
     * and downwards across independently stored rows on different dies. */
    assert(!tdfx_mesa_drm_driver.transfer(client, CIUKI_DRM_FRONT, 0, image, width*height*cpp, true));
    uint32_t copy[] = {WAX4(0x0d, 1), k.front, WAX4(0x15, 1), k.color_pitch | (fmt << 16),
        WAX4(0x17, 0x39), 0, (width-1) | (1u << 16), 1, 0xcc000101u};
    assert(!sli_raw_control(client, copy, sizeof(copy)/4));
    memmove(image+cpp, image, (width-1)*cpp);
    if (height > 1) {
        copy[6] = width | ((height-1) << 16); copy[7] = 1u << 16;
        assert(!sli_raw_control(client, copy, sizeof(copy)/4));
        memmove(image+width*cpp, image, (size_t)width*(height-1)*cpp);
    }
    assert(!tdfx_mesa_drm_driver.transfer(client, CIUKI_DRM_FRONT, 0, out, width*height*cpp, false));
    assert(!memcmp(image, out, (size_t)width*height*cpp));
    /* Invalid tail: no earlier draw or initialized die is executed. */
    unsigned before = submits;
    uint32_t bad[] = {PK4(1, 0x49, 1), 0, PK4(1, 0x7b, 1), k.texture, PK4(1, 0x49, 1), 0};
    assert(sli_raw_control(client, bad, sizeof(bad)/4) == -22 && submits == before && !sli_losses);
    /* Stop any one die: both writers/rings remain retained, and no new
     * request is admitted to the lost service. */
    sli_stall_die = chips-1;
    uint32_t nop[] = {PK4(1, 0x48, 1), 0};
    assert(sli_raw_control(client, nop, 2) == -110 && sli_losses == 1 && !owner.ready && srv.quarantined);
    for (unsigned i = 0; i < chips; i++) assert(sli_dies[i]->enabled);
    assert(sli_raw_control(client, nop, 2) == -13);
    assert(!tdfx_mesa_drm_driver.close(client));
    free(image); free(out); free(fb.mapped);
    for (unsigned i = 0; i < chips; i++) chip_free(sli_dies[i]);
}
static void sli_raw_tests(void)
{
    static const unsigned heights[] = {1, 2, 3, 5, 33, 65, 479, 481};
    for (unsigned chips = 2; chips <= 4; chips += 2) for (unsigned bits = 16; bits <= 32; bits += 16)
        for (unsigned i = 0; i < sizeof(heights)/sizeof(*heights); i++) sli_raw(chips, bits, heights[i]);
    puts("SLI raw model: 32 chip/depth/odd-height cases, both Y origins, actual per-die colour/depth fills, "
         "masked row-crossing LFB upload, overlapping front copies, packed transfers, swap, fullscreen/clipped-window "
         "resolve, atomic refusal and retained slave fault PASS");
}
