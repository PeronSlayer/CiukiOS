/* Whole legacy i810 DDX lifecycle on the checked model. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "intel_ddx_model.h"
static struct model chip;
static struct xddx_pci pci(uint16_t device)
{
    struct xddx_pci p = {.vendor = 0x8086, .device = device, .bar0 = FB_PHYS, .primary = true};
    p.bar[0] = FB_PHYS; p.bar_bytes[0] = APERTURE;
    p.bar[1] = REG_PHYS; p.bar_bytes[1] = REGS;
    return p;
}
static struct xddx_layout layout = {16, 16, 640};
static struct xddx_mode mode = {640, 480, 60};
/* fx-intelops round 6: the DRI1 build gives xf86ValidateModes the pitch
 * list {512, 1024, 2048, 4096} (i810_driver.c 516-520); xorg-server 1.7.7
 * xf86Mode.c 1366-1372 rounds a 640 or 832 virtual width to 1024. The
 * frame's pitch is the screen's displayWidth. */
static unsigned stride_px;
static unsigned pitch_of(struct xddx *port)
{
    assert(port && port->current && port->current->scrn);
    return (unsigned)port->current->scrn->displayWidth;
}
static void pixels(void)
{
    uint16_t *frame = (uint16_t *)chip.fb;
    for (unsigned y = 0; y < 480; y++) for (unsigned x = 0; x < 640; x++)
        assert(frame[y * stride_px + x] == ((x >= 10 && x < 40 && y >= 20 && y < 30) ? 0x1234 : 0));
}
static void drawing(struct xddx *port)
{
    enum { ROWS = 100 };
    const unsigned STRIDE = stride_px * 2;
    uint8_t *ref = malloc(STRIDE * ROWS), *tmp = malloc(64 * 64 * 2);
    assert(ref && tmp);
    for (unsigned i = 0; i < STRIDE * ROWS; i++) chip.fb[i] = (uint8_t)(i * 17 + i / 31);
    memcpy(ref, chip.fb, STRIDE * ROWS);
    const int copies[][4] = {{10, 10, 12, 11}, {12, 11, 10, 10}, {10, 10, 12, 10}, {12, 10, 10, 10}};
    for (unsigned k = 0; k < 4; k++) {
        int sx = copies[k][0], sy = copies[k][1], dx = copies[k][2], dy = copies[k][3];
        for (int y = 0; y < 23; y++) memcpy(tmp + y * 74, ref + (sy + y) * STRIDE + sx * 2, 74);
        for (int y = 0; y < 23; y++) memcpy(ref + (dy + y) * STRIDE + dx * 2, tmp + y * 74, 74);
        assert(intel_ddx_copy(port, sx, sy, dx, dy, 37, 23) == 0);
        assert(memcmp(ref, chip.fb, STRIDE * ROWS) == 0);
    }
    uint8_t pattern[8] = {0x80, 0x41, 0x22, 0x14, 0x08, 0x14, 0x22, 0x41};
    assert(intel_ddx_pattern(port, 13, 17, 35, 21, pattern, 0xa55a, 0x1234) == 0);
    for (int y = 17; y < 38; y++) for (int x = 13; x < 48; x++) {
        uint16_t v = (pattern[y & 7] >> (7 - (x & 7))) & 1 ? 0xa55a : 0x1234;
        memcpy(ref + y * STRIDE + x * 2, &v, 2);
    }
    assert(memcmp(ref, chip.fb, STRIDE * ROWS) == 0);
    uint8_t bits[4 * 9]; for (unsigned i = 0; i < sizeof(bits); i++) bits[i] = (uint8_t)(i * 37);
    assert(intel_ddx_expand(port, 31, 42, 29, 9, bits, 4, 0x5678, 0x4321) == 0);
    for (int y = 0; y < 9; y++) for (int x = 0; x < 29; x++) {
        uint16_t v = (bits[y * 4 + x / 8] >> (7 - (x & 7))) & 1 ? 0x5678 : 0x4321;
        memcpy(ref + (42 + y) * STRIDE + (31 + x) * 2, &v, 2);
    }
    assert(memcmp(ref, chip.fb, STRIDE * ROWS) == 0);
    assert(intel_ddx_fill(port, -1, 0, 2, 1, 0) == -22);
    /* Enough synchronous packets to wrap the upstream 64 KiB ring. */
    for (unsigned i = 0; i < 3000; i++) assert(intel_ddx_fill(port, 0, 0, 1, 1, i) == 0);
    assert(rd(chip.fb, 2) == 2999);
    free(tmp); free(ref);
}
static void lifecycle(uint16_t id)
{
    init(&chip); struct xddx_services sv = services(&chip); struct xddx_pci p = pci(id); struct xddx *port = NULL;
    assert(intel_ddx_open(&p, &sv, NULL, 0, &port) == 0);
    assert(chip.maps[0] == 0 && chip.writes == 0);
    int e = intel_ddx_enter(port, &layout, &mode);
    if (e) fprintf(stderr, "enter %x: %d (%s)\n", id, e, intel_ddx_fault(port));
    assert(e == 0);
    stride_px = pitch_of(port); assert(stride_px == 1024);
    assert(chip.agp_allocs == 3 && chip.acquired && chip.maps[1] == 1);
    assert(intel_ddx_fill(port, 10, 20, 30, 10, 0x1234) == 0); pixels();
    assert(intel_ddx_copy(port, 10, 20, 12, 21, 25, 8) == 0);
    for (unsigned y = 21; y < 29; y++) for (unsigned x = 12; x < 37; x++)
        assert(((uint16_t *)chip.fb)[y * stride_px + x] == 0x1234);
    drawing(port);
    uint8_t source[512], mask[512]; memset(source, 0x55, sizeof(source)); memset(mask, 0xff, sizeof(mask));
    assert(intel_ddx_cursor_image(port, source, mask) == 0);
    assert(intel_ddx_cursor_colors(port, 0x112233, 0xaabbcc) == 0);
    assert(intel_ddx_cursor_move(port, -7, 19) == 0);
    assert(intel_ddx_cursor_show(port, true) == 0);
    const unsigned sync[] = {0, 2, 8, 10};
    for (int i = 0; i < 4; i++) {
        assert(intel_ddx_dpms(port, i) == 0);
        assert(chip.regs[0x5002] == sync[i]);
        assert((chip.sr[1] & 0x20) == (i ? 0x20 : 0));
    }
    for (int i = 0; i < 3; i++) {
        assert(intel_ddx_leave(port) == 0); assert(!chip.acquired);
        assert(rd(chip.regs + 0x6008, 4) == 0 && chip.regs[0x6012] == 0);
        assert(rd(chip.regs + 0x203c, 4) == 0); /* saved firmware ring */
        assert(intel_ddx_enter(port, &layout, &mode) == 0); assert(chip.acquired);
        assert(intel_ddx_fill(port, i, i, 1, 1, (uint32_t)i) == 0);
    }
    printf("chip %04x lifecycle digest %016llx packets %u\n", id, (unsigned long long)chip.digest, chip.packets);
    assert(intel_ddx_close(port) == 0);
    assert(chip.agp_allocs == chip.agp_frees && !chip.acquired);
    /* A new server generation must allocate and bind fresh backing. */
    assert(intel_ddx_enter(port, &layout, &mode) == 0);
    assert(intel_ddx_destroy(port) == 0); fini(&chip);
}
static void failures(void)
{
    for (int which = 0; which < 7; which++) {
        init(&chip); struct xddx_services sv = services(&chip); struct xddx_pci p = pci(0x7121); struct xddx *port = NULL;
        if (which < 3) chip.fail_map = which + 1;
        if (which == 3) chip.fail_bind = true;
        if (which == 4) chip.fail_acquire = true;
        if (which == 5) chip.fail_info = true;
        if (which == 6) sv.host_config_read = NULL;
        assert(intel_ddx_open(&p, &sv, NULL, 0, &port) == 0);
        assert(intel_ddx_enter(port, &layout, &mode) < 0);
        chip.fail_map = 0; chip.fail_bind = chip.fail_acquire = chip.fail_info = false;
        assert(intel_ddx_destroy(port) == 0); fini(&chip);
    }
}
static void unsupported(void)
{
    const uint16_t ids[] = {0x3577, 0x2562, 0x3582, 0x2572, 0x2582, 0xffff};
    for (unsigned i = 0; i < sizeof(ids) / sizeof(*ids); i++) {
        init(&chip); struct xddx_services sv = services(&chip); struct xddx_pci p = pci(ids[i]); struct xddx *port = NULL;
        assert(intel_ddx_open(&p, &sv, NULL, 0, &port) == -19 && !port);
        assert(!chip.writes && !chip.agp_allocs); fini(&chip);
    }
    init(&chip); struct xddx_services sv = services(&chip); struct xddx_pci p = pci(0x7121); struct xddx *port = NULL;
    chip.fail_alloc = 1;
    assert(intel_ddx_open(&p, &sv, NULL, 0, &port) == -12 && !port);
    assert(!chip.writes); fini(&chip);
}
static int stopped(void *ctx)
{
    struct model *c = ctx;
    return !c->hang && rd(c->regs + 0x2034, 4) == rd(c->regs + 0x2030, 4) ? 0 : -16;
}
static void hang(void)
{
    init(&chip); struct xddx_services sv = services(&chip); struct xddx_pci p = pci(0x7121); struct xddx *port = NULL;
    assert(intel_ddx_open(&p, &sv, NULL, 0, &port) == 0);
    assert(intel_ddx_enter(port, &layout, &mode) == 0);
    chip.hang = true; uint64_t before = chip.now;
    assert(intel_ddx_fill(port, 0, 0, 1, 1, 1) == -110);
    assert(chip.now - before <= 600000 && intel_ddx_fault(port));
    unsigned writes = chip.writes;
    assert(intel_ddx_fill(port, 0, 0, 1, 1, 1) < 0 && writes == chip.writes);
    unsigned live = chip.live, frees = chip.agp_frees, unbinds = chip.unbinds;
    assert(intel_ddx_leave(port) == -16 && intel_ddx_close(port) == -16);
    assert(intel_ddx_destroy(port) == -16);
    assert(chip.live == live && chip.agp_frees == frees && chip.unbinds == unbinds && writes == chip.writes);
    chip.hang = false; run_ring(&chip); /* real drain in the model, not a synthetic read */
    sv.gpu_quiesce = stopped;
    assert(intel_ddx_destroy(port) == 0); fini(&chip);
}
static void optional_cursor(void)
{
    for (unsigned kind = 0; kind < 2; kind++) {
        init(&chip); chip.no_cursor = kind == 0; chip.fail_cursor_bind = kind == 1;
        struct xddx_services sv = services(&chip); struct xddx_pci p = pci(0x7121); struct xddx *port = NULL;
        assert(intel_ddx_open(&p, &sv, NULL, 0, &port) == 0);
        assert(intel_ddx_enter(port, &layout, &mode) == 0);
        assert(intel_ddx_fill(port, 0, 0, 1, 1, 0x4567) == 0);
        uint8_t bits[512] = {0};
        assert(intel_ddx_cursor_image(port, bits, bits) == -95);
        assert(rd(chip.fb, 2) == 0x4567); /* never upload at CursorStart zero */
        assert(intel_ddx_destroy(port) == 0); fini(&chip);
    }
}
static void dcache(void)
{
    for (unsigned failure = 0; failure < 2; failure++) {
        init(&chip); chip.dcache = true; chip.fail_dcache_bind = failure != 0;
        struct xddx_services sv = services(&chip); struct xddx_pci p = pci(0x7123); struct xddx *port = NULL;
        assert(intel_ddx_open(&p, &sv, NULL, 0, &port) == 0);
        assert(intel_ddx_enter(port, &layout, &mode) == 0);
        assert(chip.agp_allocs == 4); /* normal, optional local dcache, two physical cursors */
        assert(chip.bound[1] == !failure);
        assert(intel_ddx_fill(port, 0, 0, 1, 1, 0x4567) == 0);
        assert(intel_ddx_leave(port) == 0 && intel_ddx_enter(port, &layout, &mode) == 0);
        assert(intel_ddx_destroy(port) == 0); fini(&chip);
    }
}
static void hang_during_close(void)
{
    init(&chip); struct xddx_services sv = services(&chip); struct xddx_pci p = pci(0x7121); struct xddx *port = NULL;
    sv.gpu_quiesce = stopped;
    assert(intel_ddx_open(&p, &sv, NULL, 0, &port) == 0);
    assert(intel_ddx_enter(port, &layout, &mode) == 0);
    chip.hang = true;
    unsigned live = chip.live;
    assert(intel_ddx_destroy(port) == -16 && chip.live == live && !chip.agp_frees);
    for (unsigned i = 0; i < 3; i++) assert(chip.unmaps[i] < chip.maps[i]);
    unsigned writes = chip.writes;
    assert(intel_ddx_destroy(port) == -16 && writes == chip.writes);
    chip.hang = false; run_ring(&chip);
    assert(intel_ddx_destroy(port) == 0); fini(&chip);
}
static void modes(void)
{
    const struct xddx_layout layouts[] = {{8, 8, 640}, {16, 15, 640}, {16, 16, 640}, {24, 24, 640}};
    for (unsigned i = 0; i < 4; i++) {
        init(&chip); chip.cpp = layouts[i].bpp / 8;
        struct xddx_services sv = services(&chip); struct xddx_pci p = pci(0x1132); struct xddx *port = NULL;
        assert(intel_ddx_open(&p, &sv, NULL, 0, &port) == 0);
        assert(intel_ddx_enter(port, &layouts[i], &mode) == 0);
        unsigned before = chip.writes;
        assert(intel_ddx_enter(port, &layouts[i], &(struct xddx_mode){640,480,UINT32_MAX}) == -22);
        assert(chip.writes == before);
        assert(intel_ddx_fill(port, 0, 0, 8, 8, 0x123456) == 0);
        struct xddx_layout wide = layouts[i]; wide.pitch_pixels = 800;
        struct xddx_mode bigger = {800, 600, 60};
        /* The upstream i810 pitch list requires multiples of 64 pixels. */
        assert(intel_ddx_enter(port, &wide, &bigger) == -22);
        wide.pitch_pixels = 832;
        assert(intel_ddx_enter(port, &wide, &bigger) == 0);
        assert(pitch_of(port) == 1024);       /* xf86Mode.c 1366-1372 over i810_pitches */
        assert(intel_ddx_leave(port) == 0);
        assert(intel_ddx_enter(port, &wide, &bigger) == 0);
        assert(intel_ddx_destroy(port) == 0); fini(&chip);
    }
}
static int allocation_sequence(struct xddx *port)
{
    const struct xddx_layout variants[] = {{8,8,640}, {16,15,640}, {16,16,640}, {24,24,640},
        {16,16,832}, {8,8,832}, {16,16,1024}};
    uint8_t bits[512] = {0};
    for (unsigned i = 0; i < sizeof(variants) / sizeof(*variants); i++) {
        chip.cpp = variants[i].bpp / 8;
        int e = intel_ddx_enter(port, &variants[i], &mode);
        if (e) return e;
        e = intel_ddx_cursor_image(port, bits, bits);
        if (e && e != -95) return e;
        if ((e = intel_ddx_leave(port)) || (e = intel_ddx_enter(port, &variants[i], &mode)) ||
            (e = intel_ddx_close(port)) || (e = intel_ddx_enter(port, &variants[i], &mode))) return e;
    }
    return 0;
}
static void allocation_sweep(void)
{
    unsigned count = 0;
    for (unsigned ordinal = 0; ordinal <= count; ordinal++) {
        init(&chip); chip.fail_alloc = (int)ordinal;
        struct xddx_services sv = services(&chip); struct xddx_pci p = pci(0x7121); struct xddx *port = NULL;
        int e = intel_ddx_open(&p, &sv, NULL, 0, &port);
        if (!e) e = allocation_sequence(port);
        if (!ordinal) { assert(!e); count = chip.allocations; }
        chip.fail_alloc = 0;
        if (port) assert(intel_ddx_destroy(port) == 0);
        fini(&chip);
        /* Failure must not poison the per-process server or the next owner. */
        init(&chip); sv = services(&chip); port = NULL;
        assert(intel_ddx_open(&p, &sv, NULL, 0, &port) == 0);
        assert(intel_ddx_enter(port, &layout, &mode) == 0);
        assert(intel_ddx_destroy(port) == 0); fini(&chip);
    }
    assert(count > 100);
    fprintf(stderr, "Legacy allocation ordinals swept: %u\n", count);
}
static void handback(void)
{
    init(&chip); struct xddx_services sv = services(&chip);
    struct xddx_pci pci_info = pci(0x7121); struct xddx *p = NULL;
    assert(intel_ddx_open(&pci_info, &sv, NULL, 0, &p) == 0);
    assert(intel_ddx_enter(p, &layout, &mode) == 0);
    unsigned writes = chip.writes;
    assert(intel_ddx_handoff_3d(p) == -95 && chip.writes == writes);
    sv.gpu_quiesce = stopped;
    assert(intel_ddx_handback_2d(p) == -16);
    for (unsigned round = 0; round < 4; round++) {
        assert(intel_ddx_handoff_3d(p) == 0 && p->state == XDDX_BORROWED_3D);
        writes = chip.writes;
        assert(intel_ddx_handoff_3d(p) == -16);
        assert(intel_ddx_fill(p, 0, 0, 1, 1, 0) < 0);
        assert(intel_ddx_copy(p, 0, 0, 1, 1, 1, 1) < 0);
        assert(intel_ddx_sync(p) < 0 && intel_ddx_cursor_show(p, true) < 0);
        assert(intel_ddx_dpms(p, 3) < 0 && intel_ddx_enter(p, &layout, &mode) == -16);
        assert(intel_ddx_leave(p) < 0 && chip.writes == writes);
        chip.hang = true; /* owner refuses proof while another client is active */
        unsigned live = chip.live, unbinds = chip.unbinds;
        assert(intel_ddx_handback_2d(p) == -16 && p->state == XDDX_BORROWED_3D);
        assert(intel_ddx_close(p) == -16 && intel_ddx_destroy(p) == -16);
        assert(chip.live == live && chip.unbinds == unbinds && chip.writes == writes);
        chip.hang = false;
        /* Simulated serialized peer advances the actual shared ring. All
         * entries are MI_NOOP, with one cycle crossing the ring boundary.
         * The next DDX flush must start at the peer's tail, not its old one. */
        unsigned mask = (rd(chip.regs + 0x203c, 4) & 0x1ff000) + 4095;
        unsigned base = rd(chip.regs + 0x2038, 4) & 0xfffff000;
        unsigned tail = round == 3 ? mask - 7 : rd(chip.regs + 0x2030, 4);
        wr(chip.regs + 0x2034, 4, tail);
        for (unsigned i = 0; i < 16; i++) wr(chip.fb + base + ((tail + i * 4) & mask), 4, 0);
        unsigned peer_tail = (tail + 64) & mask;
        reg_write(&chip, 0x2030, 32, peer_tail);
        assert(intel_ddx_handback_2d(p) == 0 && p->state == XDDX_ACTIVE);
        assert(rd(chip.regs + 0x2030, 4) == ((peer_tail + 8) & mask));
        assert(intel_ddx_fill(p, 0, 0, 1, 1, round + 1) == 0);
        assert(rd(chip.fb, 2) == round + 1);
    }
    /* A proven stop also allows teardown directly from borrowed state. */
    assert(intel_ddx_handoff_3d(p) == 0);
    assert(intel_ddx_destroy(p) == 0); fini(&chip);
}
static int stop_then_stall(void *ctx)
{
    int e = stopped(ctx);
    if (!e) ((struct model *)ctx)->hang = true;
    return e;
}
static void handback_failures(void)
{
    for (unsigned which = 0; which < 3; which++) {
        init(&chip); struct xddx_services sv = services(&chip); sv.gpu_quiesce = stopped;
        struct xddx_pci pci_info = pci(0x7121); struct xddx *p = NULL;
        struct xddx_option option = {"NoAccel", "true"};
        assert(intel_ddx_open(&pci_info, &sv, which == 2 ? &option : NULL, which == 2 ? 1 : 0, &p) == 0);
        assert(intel_ddx_enter(p, &layout, &mode) == 0);
        if (which == 2) {
            unsigned writes = chip.writes;
            assert(intel_ddx_handoff_3d(p) == -95 && chip.writes == writes);
        } else {
            if (which == 0) {
                chip.hang = true;
                assert(intel_ddx_handoff_3d(p) == -110 && p->state == XDDX_ACTIVE);
            } else {
                assert(intel_ddx_handoff_3d(p) == 0);
                sv.gpu_quiesce = stop_then_stall;
                assert(intel_ddx_handback_2d(p) == -110 && p->state == XDDX_BORROWED_3D);
                sv.gpu_quiesce = stopped;
            }
            unsigned writes = chip.writes, live = chip.live, unbinds = chip.unbinds;
            assert(intel_ddx_destroy(p) == -16 && chip.writes == writes && chip.live == live && chip.unbinds == unbinds);
            chip.hang = false; run_ring(&chip);
        }
        assert(intel_ddx_destroy(p) == 0); fini(&chip);
    }
}
int main(void)
{
    const uint16_t ids[] = {0x7121, 0x7123, 0x7125, 0x1132};
    for (unsigned i = 0; i < 4; i++) lifecycle(ids[i]);
    allocation_sweep(); failures(); modes(); hang(); hang_during_close(); dcache(); optional_cursor(); unsupported(); handback(); handback_failures(); puts("Intel legacy DDX host model PASS"); return 0;
}
