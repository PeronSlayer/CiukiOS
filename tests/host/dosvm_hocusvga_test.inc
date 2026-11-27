/* Independent VGA picture/access probe; contains no title code or assets.
 * Native cycles follow the production PTEs; faulted cycles use the real bus.
 * SPDX-License-Identifier: GPL-2.0-only */
static uint8_t hvg_load(struct dosvm *v, unsigned at)
{
    uint32_t *pte = window_pte(v, 0xA0000 + at);
    if (*pte & PTE_U) {
        *pte |= 0x20;
        return *window_memory(v, at);
    }
    uint8_t byte;
    CHECK(!video_read(v, 0xA0000 + at, &byte));
    return byte;
}
static void hvg_store(struct dosvm *v, unsigned at, uint8_t byte)
{
    uint32_t *pte = window_pte(v, 0xA0000 + at);
    if ((*pte & (PTE_U | PTE_W)) == (PTE_U | PTE_W)) {
        *window_memory(v, at) = byte;
        *pte |= 0x60;
    } else CHECK(!video_write(v, 0xA0000 + at, byte));
}
static void hvg_modify(struct dosvm *v, unsigned port, unsigned index,
                       unsigned clear, unsigned set)
{
    port_out(v, (uint16_t)port, 1, index);
    unsigned byte = port_in(v, (uint16_t)(port + 1), 1);
    port_out(v, (uint16_t)(port + 1), 1, (byte & ~clear) | set);
}
static void hvg_setup(struct dosvm *v)
{
    int10(v, 0x13, 0, 0, 0);
    hvg_modify(v, 0x3C4, 4, 8, 4);
    hvg_modify(v, 0x3CE, 5, 16, 0);
    hvg_modify(v, 0x3CE, 6, 2, 0);
    port_out(v, 0x3C4, 2, 0x0F02);
    port_out(v, 0x3D4, 2, 0x0109);
    hvg_modify(v, 0x3D4, 0x14, 64, 0);
    hvg_modify(v, 0x3D4, 0x17, 0, 64);
    port_out(v, 0x3C8, 1, 0);
    for (unsigned i = 0; i < 256; i++) {
        port_out(v, 0x3C9, 1, i & 63);
        port_out(v, 0x3C9, 1, 0);
        port_out(v, 0x3C9, 1, 0);
    }
}
static unsigned hvg_index(unsigned plane, unsigned at)
{ return 1 + plane * 16 + at % 15; }
static uint32_t hvg_rgb(unsigned index)
{ return ((index << 2) | (index >> 4)) << 16; }
static void test_hocusvga_picture(void)
{
    struct dosvm *v = create();
    hvg_setup(v);
    cvga_geometry g;
    CHECK(cvga_get_geometry(&v->vga, &g) && g.width == 320 && g.height == 200 && !g.blank);
    for (unsigned p = 0; p < 4; p++) {
        port_out(v, 0x3C4, 2, (1u << (p + 8)) | 2);
        for (unsigned at = 0; at < 16000; at++) hvg_store(v, at, (uint8_t)hvg_index(p, at));
    }
    dosvm_vga_sync(v, false);
    port_out(v, 0x3D4, 2, 0x3F0C); /* show the still-black second page */
    port_out(v, 0x3D4, 2, 0x000D);
    struct ciuki_rect damage;
    CHECK(dosvm_vga_present(v, capture_row, frame_buffer, 1000, &damage) == 1);
    for (unsigned i = 0; i < sizeof(frame_buffer); i++) CHECK(!frame_buffer[i]);
    port_out(v, 0x3CE, 2, 0x0008); /* mode 0, zero bit mask: latch copy */
    port_out(v, 0x3C4, 2, 0x0F02);
    port_out(v, 0x3CE, 2, 0x0204); /* a read-map select must not bypass latches */
    for (unsigned at = 0; at < 16000; at++) hvg_store(v, 0x3F00 + at, hvg_load(v, at));
    unsigned dirty = 0;
    for (unsigned p = 0; p < 4; p++) for (unsigned i = 0; i < CVGA_DIRTY_BYTES; i++)
        dirty += v->vga.dirty[p][i] != 0;
    int presented = dosvm_vga_present(v, capture_row, frame_buffer, 1040, &damage);
    /* Check the separate retained presenter before asserting the oracle, so
     * the unfixed run records both production outputs, including no damage. */
    cvp_format format = {2560, 640, 480, 4, 8, 16, 8, 8, 8, 0, 0};
    cvp_request q = {.window = {0, 40, 640, 440}, .flags = CVP_FORCE_FULL};
    cvp_stats stats;
    cvp_init(&reference_presenter);
    memset(reference_buffer, 0, sizeof(reference_buffer));
    CHECK(cvp_present(&reference_presenter, &v->vga, &format, &q, reference_buffer, &stats) == CVP_OK);
    uint32_t first, retained;
    memcpy(&first, frame_buffer + 40 * 2560, 4);
    memcpy(&retained, reference_buffer + 40 * 2560, 4);
    printf("fx-hocusvga picture: window=%08x retained=%08x dirty-bytes=%u presented=%d\n",
           first, retained & 0xFFFFFF, dirty, presented);
    fflush(stdout);
    CHECK(dirty && presented == 1 && stats.complete);
    for (unsigned y = 0; y < 200; y++) for (unsigned x = 0; x < 320; x++) {
        unsigned at = y * 80 + x / 4;
        uint32_t expected = hvg_rgb(hvg_index(x & 3, at));
        for (unsigned dy = 0; dy < 2; dy++) for (unsigned dx = 0; dx < 2; dx++) {
            unsigned offset = (40 + y * 2 + dy) * 2560 + (x * 2 + dx) * 4;
            memcpy(&first, frame_buffer + offset, 4);
            memcpy(&retained, reference_buffer + offset, 4);
            CHECK(first == expected && (retained & 0xFFFFFF) == expected);
        }
        CHECK(v->vga.plane[x & 3][0x3F00 + at] == hvg_index(x & 3, at));
    }
    /* A fade changes both presenters even with no aperture damage. Read
     * back the written six-bit component, then cross the DAC index wrap. */
    port_out(v, 0x3C8, 1, 1);
    port_out(v, 0x3C9, 1, 0xC0);
    CHECK(v->vga.dac[1][0]==1); /* red is pending until blue commits */
    port_out(v, 0x3C9, 1, 0); port_out(v, 0x3C9, 1, 0);
    CHECK(dosvm_vga_present(v, capture_row, frame_buffer, 1080, &damage) == 1);
    q.flags = 0;
    CHECK(cvp_present(&reference_presenter, &v->vga, &format, &q, reference_buffer, &stats) == CVP_OK);
    memcpy(&first, frame_buffer + 40 * 2560, 4);
    memcpy(&retained, reference_buffer + 40 * 2560, 4);
    CHECK(!first && !(retained & 0xFFFFFF) && stats.rows_drawn == 400);
    port_out(v, 0x3C7, 1, 1);
    CHECK(port_in(v, 0x3C9, 1) == 0 && port_in(v, 0x3C9, 1) == 0 && port_in(v, 0x3C9, 1) == 0);
    port_out(v, 0x3C8, 1, 255);
    const uint8_t dac[] = {0xFF, 17, 8, 0, 0, 0};
    for (unsigned i = 0; i < sizeof(dac); i++) port_out(v, 0x3C9, 1, dac[i]);
    CHECK(port_in(v, 0x3C8, 1) == 1);
    port_out(v, 0x3C7, 1, 255);
    for (unsigned i = 0; i < sizeof(dac); i++) CHECK(port_in(v, 0x3C9, 1) == (dac[i] & 63));
    destroy(v, true); empty();
    puts("PASS fx-hocusvga: independent 320x200 four-plane picture, native/fault reads, window/retained bytes, A000 damage, DAC fade/readback/wrap");
}
static void test_hocusvga_write_modes(void)
{
    static const uint8_t source[4] = {0x0F, 0x33, 0x55, 0xAA};
    /* Independent IBM write-pipeline vectors, including mode-0 latch copies
     * and XOR with an FF bit mask (neither may use native plane reads). */
    static const struct {
        uint8_t mode, rotate, bit_mask, set_reset, enable_set_reset, cpu, result[4];
    } cases[] = {
        {0, 0,    0,    0, 0, 0x96, {0x0F, 0x33, 0x55, 0xAA}},
        {0, 0x1C, 0x3C, 5, 5, 0x96, {0x33, 0x1B, 0x69, 0x82}},
        {0, 0x18, 0xFF, 0, 0, 0xA5, {0xAA, 0x96, 0xF0, 0x0F}},
        {1, 0x1F, 0,    5, 5, 0x96, {0x0F, 0x33, 0x55, 0xAA}},
        {2, 0x10, 0x3C, 0, 0, 0x0A, {0x0F, 0x3F, 0x55, 0xBE}},
        {3, 4,    0x3C, 5, 0, 0xF0, {0x0F, 0x33, 0x5D, 0xA2}},
    };
    struct dosvm *v = create();
    hvg_setup(v);
    for (unsigned p = 0; p < 4; p++) {
        port_out(v, 0x3C4, 2, (1u << (p + 8)) | 2);
        hvg_store(v, 0x9000, source[p]);
    }
    dosvm_vga_sync(v, false);
    for (unsigned c = 0; c < ARRAY_SIZE(cases); c++) {
        port_out(v, 0x3CE, 2, (unsigned)cases[c].set_reset << 8);
        port_out(v, 0x3CE, 2, ((unsigned)cases[c].enable_set_reset << 8) | 1);
        port_out(v, 0x3CE, 2, ((unsigned)cases[c].rotate << 8) | 3);
        port_out(v, 0x3CE, 2, ((0x40u | cases[c].mode) << 8) | 5);
        port_out(v, 0x3CE, 2, ((unsigned)cases[c].bit_mask << 8) | 8);
        for (unsigned read_map = 0; read_map < 4; read_map++) for (unsigned mask = 0; mask < 16; mask++) {
            unsigned at = 0x4000 + mask * 8 + read_map;
            port_out(v, 0x3C4, 2, (mask << 8) | 2);
            port_out(v, 0x3CE, 2, (read_map << 8) | 4);
            CHECK(!v->video_direct && cvga_direct_read_plane(&v->vga) == -1);
            memset(v->vga.latch, 0, sizeof(v->vga.latch));
            memset(v->vga.dirty, 0, sizeof(v->vga.dirty));
            CHECK(hvg_load(v, 0x9000) == source[read_map]);
            hvg_store(v, at, cases[c].cpu);
            for (unsigned p = 0; p < 4; p++) {
                unsigned expected = mask & (1u << p) ? cases[c].result[p] : 0;
                CHECK(v->vga.plane[p][at] == expected && v->vga.latch[p] == source[p]);
                unsigned bit = at / CVGA_DIRTY_GRANULE;
                CHECK(!!(v->vga.dirty[p][bit / 8] & (1u << (bit & 7))) == !!expected);
                cvga_store_plane(&v->vga, p, at, 0);
            }
        }
    }
    /* Returning to identity stores reopens the read-only read-map window;
     * the same-value sequencer selection then restores the writable plane. */
    port_out(v, 0x3CE, 2, 0x0001);
    port_out(v, 0x3CE, 2, 0x0003);
    port_out(v, 0x3CE, 2, 0x4005);
    port_out(v, 0x3CE, 2, 0xFF08);
    port_out(v, 0x3C4, 2, 0x0102);
    port_out(v, 0x3CE, 2, 0x0204);
    CHECK(v->video_direct == 3 && !v->video_writable);
    port_out(v, 0x3C5, 1, 1);
    CHECK(v->video_direct == 1 && v->video_writable);
    destroy(v, true); empty();
    puts("PASS fx-hocusvga: write modes 0-3, all 16 map masks, all read maps, rotate/set-reset/logical/masked latch stores and dirty granules");
}
static void hvg_attr(struct dosvm *v, unsigned index, unsigned byte)
{
    (void)port_in(v, 0x3DA, 1);
    port_out(v, 0x3C0, 1, index);
    port_out(v, 0x3C0, 1, byte);
    (void)port_in(v, 0x3DA, 1);
    port_out(v, 0x3C0, 1, 0x20);
}
static void test_hocusvga_movsb(void)
{
    struct dosvm *v = create();
    hvg_setup(v);
    for (unsigned p = 0; p < 4; p++) {
        port_out(v, 0x3C4, 2, (1u << (p + 8)) | 2);
        for (unsigned i = 0; i < 32; i++) hvg_store(v, 0x9000 + i, (uint8_t)(1 + p * 32 + i));
    }
    dosvm_vga_sync(v, false);
    port_out(v, 0x3CE, 2, 0x0008);
    port_out(v, 0x3C4, 2, 0x0F02);
    port_out(v, 0x3CE, 2, 0x0204);
    const uint8_t copy[] = {0xF3, 0xA4}; /* independent REP MOVSB */
    CHECK(!dosvm_write(v, 0x30000, copy, sizeof(copy)));
    struct v86_frame f = vf(0, 0, 32, 0);
    f.tf.cs = 0x3000; f.ds = f.es = 0xA000; f.tf.esi = 0x9000; f.tf.edi = 0x3F00;
    CHECK(!dosvm_vga_fault(v, &f) && !f.tf.ecx && f.tf.eip == sizeof(copy));
    for (unsigned p = 0; p < 4; p++) for (unsigned i = 0; i < 32; i++)
        CHECK(v->vga.plane[p][0x3F00 + i] == 1 + p * 32 + i);
    destroy(v, true); empty();
    puts("PASS fx-hocusvga: mode-0 zero-bit-mask REP MOVSB uses production fault decoding and copies all four latches");
}
static void test_hocusvga_split(void)
{
    struct dosvm *v = create();
    hvg_setup(v);
    for (unsigned p = 0; p < 4; p++) {
        port_out(v, 0x3C4, 2, (1u << (p + 8)) | 2);
        hvg_store(v, 65535, (uint8_t)(33 + p));
        hvg_store(v, 0, (uint8_t)(17 + p));
    }
    dosvm_vga_sync(v, false);
    port_out(v, 0x3D4, 2, 0xFF0C);
    port_out(v, 0x3D4, 2, 0xFF0D);
    port_out(v, 0x3D4, 2, 0x0118);
    hvg_modify(v, 0x3D4, 7, 0x10, 0);
    hvg_attr(v, 0x13, 6);
    hvg_attr(v, 0x10, 0x61);
    uint8_t pixels[320];
    CHECK(cvga_render_row8(&v->vga, 0, pixels, sizeof(pixels), 0) == 320);
    CHECK(pixels[0] == 36 && pixels[1] == 17 && pixels[2] == 18);
    CHECK(cvga_render_row8(&v->vga, 1, pixels, sizeof(pixels), 0) == 320);
    CHECK(pixels[0] == 17 && pixels[3] == 20); /* split resets start and pan */
    memset(v->vga.dirty, 0, sizeof(v->vga.dirty));
    port_out(v, 0x3C4, 2, 0x0802);
    hvg_store(v, 65535, 48);
    dosvm_vga_sync(v, false);
    CHECK(cvga_row_reads_dirty(&v->vga, 0, v->vga.dirty));
    CHECK(!cvga_row_reads_dirty(&v->vga, 1, v->vga.dirty));
    compare_with_reference(v, 2000);
    uint32_t pixel;
    memcpy(&pixel, frame_buffer + 40 * 2560, 4);
    CHECK(pixel == hvg_rgb(48));
    memcpy(&pixel, frame_buffer + 42 * 2560, 4);
    CHECK(pixel == hvg_rgb(17));
    destroy(v, true); empty();
    puts("PASS fx-hocusvga: CRTC start wrap, pitch, pixel pan, line compare/pan reset, exact row damage and both presenter paths");
}
static void test_hocusvga_fullscreen(void)
{
    window_fixtures();
    memset(fs_bitmap, 0xFF, sizeof(fs_bitmap));
    struct ciuki_dosvm_command w;
    CHECK(!create_window(0, "Planar probe", &w));
    struct dosvm_key key = {w.id, w.generation};
    struct dosvm *v = dosvm_lookup(key);
    CHECK(dosvm_input_focus(key, true));
    for (unsigned mode = 0; mode < 4; mode++) {
        hvg_setup(v);
        dosvm_vga_sync(v, true);
        v->fullscreen_parked = true;
        CHECK(!dosvm_fullscreen_enter(key));
        hardware = card_bus;
        vga_hardware_load(&v->vga, &hardware);
        CHECK(!fullscreen_frame_seen);
        dosvm_fullscreen_poll();
        CHECK(!fullscreen_frame_seen);
        /* The hardware seam executes CPU VGA cycles. The native CPU sets
         * the aperture PTE's D bit; the production detector consumes it. */
        for (unsigned p = 0; p < 4; p++) cvga_store_plane(&fs_card, p, 0x8000, (uint8_t)(p + 1));
        card_out(&fs_card, 0x3CE, 4); card_out(&fs_card, 0x3CF, 2);
        CHECK(card_read(&fs_card, 0x8000) == 3);
        card_out(&fs_card, 0x3CE, 0); card_out(&fs_card, 0x3CF, 15);
        card_out(&fs_card, 0x3CE, 5); card_out(&fs_card, 0x3CF, (uint8_t)(0x40 | mode));
        card_write(&fs_card, 0x3F00, 15);
        card_out(&fs_card, 0x3D4, 12); card_out(&fs_card, 0x3D5, 0x3F);
        *window_pte(v, 0xA3F00) |= DOSVM_PTE_DIRTY;
        uint8_t pixels[320];
        CHECK(cvga_render_row8(&fs_card, 0, pixels, sizeof(pixels), 0) == 320);
        CHECK(pixels[0] == (mode == 1 ? 1 : mode == 2 ? 255 : 15));
        dosvm_fullscreen_poll();
        CHECK(fullscreen_frame_seen && v->fullscreen);
        CHECK(!dosvm_fullscreen_leave(key, false));
        uint8_t captured[320];
        CHECK(cvga_render_row8(&v->vga, 0, captured, sizeof(captured), 0) == 320);
        CHECK(!memcmp(pixels, captured, sizeof(pixels)));
    }
    struct ciuki_dosvm_command close = command_for(key.id, key.generation);
    CHECK(!finish_test_vm(&close, sizeof(close))); empty();
    puts("PASS fx-hocusvga: modes 0-3 hardware seam, CRTC page, aperture D bit, production full-screen first-frame detector and captured scanout bytes");
}
static void test_hocusvga(void)
{
    test_hocusvga_picture(); test_hocusvga_write_modes();
    test_hocusvga_movsb(); test_hocusvga_split(); test_hocusvga_fullscreen();
    fflush(stdout);
}
