/* Source-port tests: real ATI 6.14.6 XAA/cursor/PLL code on fake MMIO.
 * Does not exercise PreInit/ScreenInit/VT or claim complete DDX admission.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "radeon.h"
#include "radeon_reg.h"
#include "radeon_inventory.h"
#include "radeon_chipinfo_gen.h"

extern void radeon_crtc_show_cursor(xf86CrtcPtr);
extern void radeon_crtc_hide_cursor(xf86CrtcPtr);
extern void radeon_crtc_set_cursor_position(xf86CrtcPtr, int, int);
extern void radeon_crtc_set_cursor_colors(xf86CrtcPtr, int, int);
extern void radeon_crtc_load_cursor_argb(xf86CrtcPtr, CARD32 *);
extern int gRADEONEntityIndex;
static struct xddx port;
static ScrnInfoRec scrn;
static RADEONInfoRec info;
static RADEONSaveRec saved;
static struct radeon_accel_state accel;
static RADEONEntRec entity;
static EntityInfoRec ent;
static RADEONCrtcPrivateRec crtc_priv;
static xf86CrtcRec crtc;
static uint32_t regs[0x10000 / 4], pll[64];
static uint8_t vram[0x40000], expected[sizeof(vram)];
static uint32_t mm_index;
static unsigned pll_index, bpp, writes, launches, live;
static bool hung;
static bool pll_busy, frozen_clock;
static unsigned pll_reads;
static uint64_t clock_us;
static const struct xddx_wait waits[] = {
    {RADEON_RBBM_STATUS, 32, true, 64, 0, 0},
    {RADEON_RB3D_DSTCACHE_CTLSTAT, 32, true, 0, 0, 0},
    {R300_DSTCACHE_CTLSTAT, 32, true, 0, 0, 0},
};
static const struct xddx_driver descriptor = {.waits = waits, .wait_count = 3};
static void *allocate(void *ctx, unsigned long size) { (void)ctx; void *p = calloc(1, size); if (p) live++; return p; }
static void release(void *ctx, void *p, unsigned long size) { (void)ctx; (void)size; if (p) { assert(live); live--; free(p); } }
static uint64_t now(void *ctx) { (void)ctx; if (!frozen_clock) clock_us += 1000; return clock_us; }
static void delay(void *ctx, uint32_t us) { (void)ctx; clock_us += us; }
static uint32_t read_reg(void *ctx, uint32_t reg, unsigned width)
{
    (void)ctx; assert((width == 8 || width == 16 || width == 32) && reg + width / 8 <= sizeof(regs));
    if (reg == RADEON_RBBM_STATUS) return hung ? 0x80000000u : 64;
    if (reg == RADEON_RB3D_DSTCACHE_CTLSTAT || reg == R300_DSTCACHE_CTLSTAT) return 0;
    if (reg == RADEON_CLOCK_CNTL_DATA) {
        unsigned index = pll_index & 63; pll_reads++;
        uint32_t v = pll[index];
        if (index == RADEON_PPLL_REF_DIV || index == RADEON_P2PLL_REF_DIV)
            v = pll_busy ? v | RADEON_PPLL_ATOMIC_UPDATE_R : v & ~RADEON_PPLL_ATOMIC_UPDATE_R;
        return v;
    }
    if (reg == RADEON_MM_DATA) { assert(mm_index < sizeof(regs)); return regs[mm_index / 4]; }
    uint32_t value = 0; memcpy(&value, (uint8_t *)regs + reg, width / 8); return value;
}
static uint32_t pixel(const uint8_t *frame, int x, int y)
{
    assert(x >= 0 && x < 640 && y >= 0 && y < 64);
    uint32_t value = 0; memcpy(&value, frame + ((unsigned)y * 640 + (unsigned)x) * bpp, bpp); return value;
}
static void put(uint8_t *frame, int x, int y, uint32_t value)
{
    assert(x >= 0 && x < 640 && y >= 0 && y < 64);
    memcpy(frame + ((unsigned)y * 640 + (unsigned)x) * bpp, &value, bpp);
}
static void launch(uint32_t wh)
{
    int w = (int)(wh >> 16), h = (int)(wh & 0xffff);
    int dx = (int)(regs[RADEON_DST_Y_X / 4] & 0xffff), dy = (int)(regs[RADEON_DST_Y_X / 4] >> 16);
    int sx = (int)(regs[RADEON_SRC_Y_X / 4] & 0xffff), sy = (int)(regs[RADEON_SRC_Y_X / 4] >> 16);
    int ix = (regs[RADEON_DP_CNTL / 4] & RADEON_DST_X_LEFT_TO_RIGHT) ? 1 : -1;
    int iy = (regs[RADEON_DP_CNTL / 4] & RADEON_DST_Y_TOP_TO_BOTTOM) ? 1 : -1;
    unsigned rop = (regs[RADEON_DP_GUI_MASTER_CNTL / 4] >> 16) & 255;
    uint32_t mask = regs[RADEON_DP_WRITE_MASK / 4];
    assert(rop == 0xf0 || rop == 0xcc);
    launches++;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        uint32_t value = rop == 0xf0 ? regs[RADEON_DP_BRUSH_FRGD_CLR / 4] : pixel(vram, sx + ix * x, sy + iy * y);
        uint32_t old = pixel(vram, dx + ix * x, dy + iy * y);
        put(vram, dx + ix * x, dy + iy * y, (value & mask) | (old & ~mask));
    }
}
static void write_reg(void *ctx, uint32_t reg, unsigned width, uint32_t value)
{
    (void)ctx; assert((width == 8 || width == 16 || width == 32) && reg + width / 8 <= sizeof(regs));
    writes++;
    if (reg == RADEON_CLOCK_CNTL_INDEX) pll_index = value;
    if (reg == RADEON_CLOCK_CNTL_DATA) pll[pll_index & 63] = value;
    if (reg == RADEON_MM_INDEX) mm_index = value;
    if (reg == RADEON_MM_DATA) { assert(mm_index < sizeof(regs)); regs[mm_index / 4] = value; }
    memcpy((uint8_t *)regs + reg, &value, width / 8);
    if (reg == RADEON_DST_WIDTH_HEIGHT && !hung) launch(value);
    if (reg == RADEON_DST_HEIGHT_WIDTH && !hung) launch((value << 16) | (value >> 16));
}
static const struct xddx_services services = {
    .alloc = allocate, .free = release, .reg_read = read_reg, .reg_write = write_reg, .now_us = now, .delay_us = delay,
};
static void begin(unsigned family, unsigned bytes)
{
    memset(&port, 0, sizeof(port)); memset(&scrn, 0, sizeof(scrn)); memset(&info, 0, sizeof(info));
    memset(&saved, 0, sizeof(saved));
    memset(&accel, 0, sizeof(accel)); memset(&entity, 0, sizeof(entity)); memset(&crtc, 0, sizeof(crtc));
    memset(&crtc_priv, 0, sizeof(crtc_priv)); memset(regs, 0, sizeof(regs)); memset(pll, 0, sizeof(pll));
    memset(vram, 0, sizeof(vram)); memset(expected, 0, sizeof(expected));
    hung = pll_busy = frozen_clock = false; pll_reads = 0;
    bpp = bytes; writes = launches = 0; clock_us = 0; pll_index = 0; mm_index = 0;
    port.driver = &descriptor; port.sv = &services; port.reg_map = (unsigned char *)regs; port.reg_bytes = sizeof(regs);
    port.alloc_owner = 1;
    port.current = &port.screens[0]; port.current->scrn = &scrn;
    scrn.scrnIndex = 0; scrn.driverPrivate = &info; scrn.bitsPerPixel = (int)bytes * 8;
    scrn.depth = bytes == 4 ? 24 : (int)bytes * 8; scrn.displayWidth = scrn.virtualX = 640; scrn.virtualY = 64;
    scrn.pScreen = &port.current->screen; scrn.pScreen->myNum = 0;
    xf86Screens[0] = &scrn; screenInfo.screens[0] = scrn.pScreen;
    info.ModeReg = &saved;
    info.ChipFamily = family; info.accel_state = &accel; info.MMIO = (unsigned char *)regs; info.FB = vram; info.pEnt = &ent;
    info.CurrentLayout.pixel_code = bytes == 4 ? 32 : (int)bytes * 8;
    info.CurrentLayout.bitsPerPixel = (int)bytes * 8; info.CurrentLayout.depth = scrn.depth;
    info.CurrentLayout.displayWidth = 640; info.CurrentLayout.pixel_bytes = (int)bytes;
    accel.dst_pitch_offset = (640 * bytes / 64) << 22;
    crtc.scrn = &scrn; crtc.driver_private = &crtc_priv; crtc.mode.CrtcHDisplay = 640; crtc.mode.CrtcVDisplay = 64;
    crtc_priv.cursor_offset = 0x30000;
    entity.Controller[0] = &crtc_priv; entity.Controller[1] = &crtc_priv; entity.MMIO = (unsigned char *)regs;
    xddx_current = &port;
    gRADEONEntityIndex = xf86AllocateEntityPrivateIndex();
    assert(gRADEONEntityIndex == 0);
    xf86GetEntityPrivate(0, gRADEONEntityIndex)->ptr = &entity;
}
static void end(void)
{
    xddx_free_all(); assert(!live); xddx_reset_server(); xddx_current = NULL; xf86Screens[0] = NULL; screenInfo.screens[0] = NULL;
}
static void fill_copy(void)
{
    assert(RADEONAccelInit(scrn.pScreen));
    XAAInfoRecPtr a = accel.accel;
    assert(a && a->SetupForSolidFill && a->SubsequentSolidFillRect && a->SetupForScreenToScreenCopy);
    a->SetupForSolidFill(&scrn, 0x12345678, GXcopy, ~0u);
    a->SubsequentSolidFillRect(&scrn, 3, 4, 45, 18);
    for (int y = 4; y < 22; y++) for (int x = 3; x < 48; x++) put(expected, x, y, 0x12345678);
    assert(!memcmp(vram, expected, 640 * 64 * bpp));
    a->SetupForSolidFill(&scrn, 0xabcdef10, GXcopy, 0x00ff00ff);
    a->SubsequentSolidFillRect(&scrn, 8, 9, 22, 6);
    for (int y = 9; y < 15; y++) for (int x = 8; x < 30; x++)
        put(expected, x, y, (pixel(expected, x, y) & 0xff00ff00) | (0xabcdef10 & 0x00ff00ff));
    assert(!memcmp(vram, expected, 640 * 64 * bpp));
    for (int ydir = -1; ydir <= 1; ydir += 2) for (int xdir = -1; xdir <= 1; xdir += 2) {
        uint32_t temp[12 * 8];
        int sx = 8, sy = 9, dx = sx + (xdir < 0 ? 2 : -2), dy = sy + (ydir < 0 ? 2 : -2);
        for (int y = 0; y < 8; y++) for (int x = 0; x < 12; x++) temp[y * 12 + x] = pixel(expected, sx + x, sy + y);
        for (int y = 0; y < 8; y++) for (int x = 0; x < 12; x++) put(expected, dx + x, dy + y, temp[y * 12 + x]);
        a->SetupForScreenToScreenCopy(&scrn, xdir, ydir, GXcopy, ~0u, -1);
        a->SubsequentScreenToScreenCopy(&scrn, sx, sy, dx, dy, 12, 8);
        a->Sync(&scrn);
        assert(!memcmp(vram, expected, 640 * 64 * bpp));
    }
    assert(launches == 6 && writes > 40 && !port.fault);
}
static void cursor_test(void)
{
    CARD32 image[64 * 64];
    for (unsigned i = 0; i < 64 * 64; i++) image[i] = i & 1 ? 0xffffffff : 0;
    radeon_crtc_load_cursor_argb(&crtc, image);
    assert(!memcmp(vram + crtc_priv.cursor_offset, image, sizeof(image)));
    uint32_t before = 0x12340000;
    regs[RADEON_CRTC_GEN_CNTL / 4] = before;
    radeon_crtc_show_cursor(&crtc);
    assert(regs[RADEON_CRTC_GEN_CNTL / 4] & RADEON_CRTC_CUR_EN);
    radeon_crtc_set_cursor_position(&crtc, -3, -5);
    assert(regs[RADEON_CUR_HORZ_VERT_OFF / 4] == (0x80000000u | 4u << 16 | 6u));
    assert(regs[RADEON_CUR_OFFSET / 4] == crtc_priv.cursor_offset + 6 * 256);
    radeon_crtc_hide_cursor(&crtc);
    assert(!(regs[RADEON_CRTC_GEN_CNTL / 4] & RADEON_CRTC_CUR_EN));
    assert((regs[RADEON_CRTC_GEN_CNTL / 4] & ~RADEON_CRTC_CUR_MODE_MASK) == (before & ~RADEON_CRTC_CUR_MODE_MASK));
    crtc_priv.crtc_id = 1;
    radeon_crtc_show_cursor(&crtc);
    assert(regs[RADEON_CRTC2_GEN_CNTL / 4] & RADEON_CRTC_CUR_EN);
    radeon_crtc_set_cursor_position(&crtc, 10, 12);
    assert(regs[RADEON_CUR2_HORZ_VERT_POSN / 4] == (0x80000000u | 10u << 16 | 12u));
    radeon_crtc_hide_cursor(&crtc);
    assert(!(regs[RADEON_CRTC2_GEN_CNTL / 4] & RADEON_CRTC_CUR_EN));
}
static void pll_test(void)
{
    RADEONPLLRec p = {.reference_freq = 2700, .reference_div = 12, .pll_in_min = 40, .pll_in_max = 500,
        .pll_out_min = 20000, .pll_out_max = 35000, .min_ref_div = 2, .max_ref_div = 1023,
        .min_post_div = 1, .max_post_div = 16, .min_feedback_div = 4, .max_feedback_div = 2047,
        .max_frac_feedback_div = 9};
    const unsigned clocks[] = {25175, 40000, 65000, 108000};
    for (unsigned algo = 0; algo < 2; algo++) for (unsigned i = 0; i < sizeof(clocks) / sizeof(*clocks); i++) {
        uint32_t dot, fb, frac, ref, post;
        crtc_priv.pll_algo = algo;
        RADEONComputePLL(&crtc, &p, clocks[i], &dot, &fb, &frac, &ref, &post, RADEON_PLL_LEGACY | RADEON_PLL_USE_REF_DIV);
        assert(fb >= p.min_feedback_div && fb <= p.max_feedback_div && frac == 0);
        assert(ref >= p.min_ref_div && ref <= p.max_ref_div && post >= 1 && post <= 16);
        unsigned hz = (unsigned)((uint64_t)p.reference_freq * 10000 * fb / (ref * post));
        unsigned want = clocks[i] * 1000, error = hz > want ? hz - want : want - hz;
        assert(error < want / 100);
    }
}
static void display_register_test(void)
{
    /* Real legacy DPMS callbacks must preserve unrelated control bits, and
     * save/restore helpers must survive repeated console register changes.
     * This is source-level coverage, not EnterVT/LeaveVT lifecycle evidence. */
    for (unsigned head = 0; head < 2; head++) {
        crtc_priv.crtc_id = (int)head;
        unsigned reg = head ? RADEON_CRTC2_GEN_CNTL : RADEON_CRTC_GEN_CNTL;
        uint32_t mask = head ? (RADEON_CRTC2_EN | RADEON_CRTC2_DISP_DIS | RADEON_CRTC2_HSYNC_DIS |
                               RADEON_CRTC2_VSYNC_DIS | RADEON_CRTC2_DISP_REQ_EN_B) :
                              (RADEON_CRTC_EN | RADEON_CRTC_DISP_REQ_EN_B);
        regs[reg / 4] = 0x76543210u & ~mask;
        uint32_t other = regs[reg / 4];
        for (int mode = DPMSModeOn; mode <= DPMSModeOff; mode++) {
            legacy_crtc_dpms(&crtc, mode);
            assert((regs[reg / 4] & ~mask) == other);
            assert(!!(regs[reg / 4] & (head ? RADEON_CRTC2_EN : RADEON_CRTC_EN)) == (mode == DPMSModeOn));
        }
        legacy_crtc_dpms(&crtc, DPMSModeOn);
    }
    regs[RADEON_CRTC_H_TOTAL_DISP / 4] = 0x009f007f;
    regs[RADEON_CRTC_V_TOTAL_DISP / 4] = 0x032502ff;
    regs[RADEON_CRTC_PITCH / 4] = 0x00800080;
    regs[RADEON_CRTC2_H_TOTAL_DISP / 4] = 0x00cf009f;
    regs[RADEON_CRTC2_V_TOTAL_DISP / 4] = 0x03ff03bf;
    regs[RADEON_CRTC2_PITCH / 4] = 0x00a000a0;
    regs[RADEON_OVR_CLR / 4] = 0x12345678;
    RADEONSaveRec snapshot = {0};
    RADEONSaveCommonRegisters(&scrn, &snapshot);
    RADEONSaveCrtcRegisters(&scrn, &snapshot); RADEONSaveCrtc2Registers(&scrn, &snapshot);
    for (unsigned cycle = 0; cycle < 8; cycle++) {
        regs[RADEON_CRTC_H_TOTAL_DISP / 4] = regs[RADEON_CRTC2_H_TOTAL_DISP / 4] = 0;
        regs[RADEON_CRTC_V_TOTAL_DISP / 4] = regs[RADEON_CRTC2_V_TOTAL_DISP / 4] = 0;
        regs[RADEON_CRTC_PITCH / 4] = regs[RADEON_CRTC2_PITCH / 4] = 0;
        regs[RADEON_OVR_CLR / 4] = 0;
        RADEONRestoreCommonRegisters(&scrn, &snapshot);
        RADEONRestoreCrtcRegisters(&scrn, &snapshot); RADEONRestoreCrtc2Registers(&scrn, &snapshot);
        assert(regs[RADEON_CRTC_H_TOTAL_DISP / 4] == 0x009f007f);
        assert(regs[RADEON_CRTC_V_TOTAL_DISP / 4] == 0x032502ff);
        assert(regs[RADEON_CRTC_PITCH / 4] == 0x00800080);
        assert(regs[RADEON_CRTC2_H_TOTAL_DISP / 4] == 0x00cf009f);
        assert(regs[RADEON_CRTC2_V_TOTAL_DISP / 4] == 0x03ff03bf);
        assert(regs[RADEON_CRTC2_PITCH / 4] == 0x00a000a0);
        assert(regs[RADEON_OVR_CLR / 4] == 0x12345678 && !port.fault);
    }
}
extern int ciuki_radeon_wait_pll(ScrnInfoPtr, unsigned, uint32_t);
static void pll_wait_test(void)
{
    for (unsigned head = 0; head < 2; head++) {
        begin(CHIP_FAMILY_RV100, 4);
        saved.ppll_ref_div = saved.p2pll_ref_div = 12;
        saved.ppll_div_3 = saved.p2pll_div_0 = 0x10064;
        info.pll.reference_freq = 2700;
        if (head) RADEONRestorePLL2Registers(&scrn, &saved);
        else RADEONRestorePLLRegisters(&scrn, &saved);
        assert(!port.fault && pll_reads && writes);
        end();
        begin(CHIP_FAMILY_RV100, 4); pll_busy = true;
        info.pll.reference_freq = 2700;
        if (head) RADEONRestorePLL2Registers(&scrn, &saved);
        else RADEONRestorePLLRegisters(&scrn, &saved);
        assert(port.fault && !strcmp(port.fault, "pll_timeout") && port.engine_timeouts == 1);
        assert(clock_us < 600000 && pll_reads < 40000);
        unsigned before = writes;
        assert(!ciuki_radeon_wait_pll(&scrn, RADEON_PPLL_REF_DIV, RADEON_PPLL_ATOMIC_UPDATE_R));
        assert(writes == before); end();
    }
    begin(CHIP_FAMILY_RV100, 4); pll_busy = frozen_clock = true;
    assert(!ciuki_radeon_wait_pll(&scrn, RADEON_PPLL_REF_DIV, RADEON_PPLL_ATOMIC_UPDATE_R));
    assert(port.fault && pll_reads == 1000000); end();
}
int main(void)
{
    unsigned classified = 0, modeled = 0;
    bool families[CHIP_FAMILY_RV410 + 1] = {false};
    for (unsigned i = 0; i < sizeof(RADEONCards) / sizeof(*RADEONCards); i++) {
        struct radeon_ddx_card card;
        const RADEONCardInfo *source = &RADEONCards[i];
        int rc = radeon_ddx_card_info(0x1002, source->pci_device_id, &card);
        if (source->chip_family > CHIP_FAMILY_RV410) { assert(rc == -19); continue; }
        assert(rc == 0 && card.device == source->pci_device_id && card.family == source->chip_family);
        assert(card.mobility == !!source->mobility && card.integrated == !!source->igp && card.single_crtc == !!source->nocrtc2);
        families[card.family] = true; classified++;
    }
    struct radeon_ddx_card rejected = {.device = 1};
    assert(radeon_ddx_card_info(0xffff, 0x5159, &rejected) == -19 && !rejected.device);
    assert(radeon_ddx_card_info(0x1002, 0xffff, &rejected) == -19);
    assert(radeon_ddx_card_info(0x1002, 0x5159, NULL) == -22);
    assert(classified >= 100);
    for (unsigned family = 0; family <= CHIP_FAMILY_RV410; family++) if (families[family])
        for (unsigned bytes = 1; bytes <= 4; bytes *= 2) {
            begin(family, bytes); fill_copy(); cursor_test(); pll_test(); display_register_test(); end(); modeled++;
        }
    pll_wait_test();
    begin(CHIP_FAMILY_RV100, 4); assert(RADEONAccelInit(scrn.pScreen)); hung = true;
    xddx_wait_begin(); RADEONWaitForIdleMMIO(&scrn);
    assert(port.fault && !strcmp(port.fault, "engine_timeout") && port.engine_timeouts > 0 && clock_us < 600000);
    end();
    uint8_t unaligned[7] = {0};
    stl_u(0x87654321, unaligned + 1); assert(ldl_u(unaligned + 1) == 0x87654321);
    stw_u(0x4321, unaligned + 3); assert(ldw_u(unaligned + 3) == 0x4321);
    printf("Radeon DDX source model: PASS (%u source IDs, %u family/format cases, fill/copy/masks, cursor, PLL, DPMS/restore cycles, bounded engine/indexed PLL waits)\n", classified, modeled);
    return 0;
}
