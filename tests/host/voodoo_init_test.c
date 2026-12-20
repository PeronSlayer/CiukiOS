/* SPDX-License-Identifier: GPL-2.0-only
 * Complete original init bodies on the independent register model. This
 * fixture includes the owner to reach its private entry points and tests
 * fault containment without exporting a test API from the kernel module. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "voodoo_model.h"
#include "../../src/kernel/drivers/video/voodoo/voodoo_hw.c"

struct event { unsigned kind, at, first, last; };
struct fixture {
    struct vm model;
    struct voodoo_board board;
    unsigned calls, fail_at, clock_calls, clock_mode;
    struct event events[65536];
    unsigned nevents;
    unsigned nops;
    int dead_mmio, dead_config;
};
static struct fixture f;
static unsigned faults;
static unsigned allocations;
static void *ini_memory_alloc(void *ctx, size_t bytes)
{
    (void)ctx;
    void *p = malloc(bytes); assert(p); allocations++; return p;
}
static void ini_memory_free(void *ctx, void *p)
{
    (void)ctx; assert(p && allocations); allocations--; free(p);
}
static int access_event(struct fixture *f, unsigned kind, unsigned at)
{
    unsigned n = ++f->calls;
    assert(!f->board.fault); /* no callback after a latched failure */
    if (f->fail_at == n) { f->board.fault = -5; return 0; }
    if (!f->fail_at) {
        struct event *e = f->nevents ? &f->events[f->nevents - 1] : NULL;
        if (e && kind == 0 && e->kind == kind && e->at == at) e->last = n;
        else {
            assert(f->nevents < sizeof(f->events) / sizeof(f->events[0]));
            f->events[f->nevents++] = (struct event){kind, at, n, n};
        }
    }
    return 1;
}
static uint32_t read_model(void *ctx, uint32_t at)
{
    struct fixture *f = ctx;
    if (!access_event(f, 0, at)) return 0;
    return f->dead_mmio && !at ? UINT32_MAX : vm_read(&f->model, at);
}
static void write_model(void *ctx, uint32_t at, uint32_t value)
{
    struct fixture *f = ctx;
    if (access_event(f, 1, at)) {
        if (at == 4u * VR_NOPCMD && value < 32u) f->nops |= 1u << value;
        vm_write(&f->model, at, value);
    }
}
static uint32_t config_read_model(void *ctx, uint32_t at)
{
    struct fixture *f = ctx;
    if (!access_event(f, 2, at)) return 0;
    return f->dead_config ? UINT32_MAX : vm_cfg_read(&f->model, at);
}
static void config_write_model(void *ctx, uint32_t at, uint32_t value)
{
    struct fixture *f = ctx;
    if (access_event(f, 3, at)) vm_cfg_write(&f->model, at, value);
}
static void write16_model(void *ctx, uint32_t at, uint32_t value)
{
    struct fixture *f = ctx;
    if (access_event(f, 5, at)) vm_write16(&f->model, at, value);
}
static uint64_t clock_model(void *ctx)
{
    struct fixture *f = ctx;
    f->clock_calls++;
    if (f->clock_mode == 1) return 100; /* frozen */
    if (f->clock_mode == 2) return f->clock_calls < 3 ? 100 : 99;
    if (f->clock_mode == 3) return (uint64_t)f->clock_calls * VOODOO_WAIT_US;
    return vm_now(&f->model);
}
static void delay_model(void *ctx, uint32_t us)
{
    struct fixture *f = ctx;
    if (access_event(f, 4, us)) vm_delay(&f->model, us);
}
static void prepare(int cvg)
{
    memset(&f, 0, sizeof(f));
    vm_init(&f.model, cvg, DAC_ICS, 4, 2, 4, 4);
    struct voodoo_io io = {&f.model, vm_cfg_read, vm_cfg_write, vm_read, vm_write, vm_write16, vm_now, vm_delay};
    assert(!voodoo_board_init(&f.board, &io, cvg ? 2 : 1, 2));
    assert(!voodoo_video_open(&f.board, 640, 480, 60, 2, 1));
    f.board.io = (struct voodoo_io){&f, config_read_model, config_write_model,
        read_model, write_model, write16_model, clock_model, delay_model};
}
static void execute(unsigned op)
{
    struct voodoo_board *b = &f.board;
    struct voodoo_init u = vinit_begin(b);
    uint8_t r[32], g[32], blue[32];
    for (unsigned i = 0; i < 32; i++) { r[i] = i * 7u; g[i] = 255u - i * 5u; blue[i] = i * 3u; }
    switch (op) {
    case 0: VINIT_CALL(&u, sst1InitRenderingRegisters); break;
    case 1: voodoo_idle(b); break;
    case 2: idle_fbi_nonop(b); break;
    case 3: VINIT_CALL(&u, sst1InitIdleFBI); break;
    case 4: reset_tmus(b); break;
    case 5: set_resolution(b, b->mode, false); break;
    case 6: set_resolution(b, b->mode, true); break;
    case 7: case 22: voodoo_gamma(b, r, g, blue); break;
    case 8: voodoo_gamma(b, NULL, NULL, NULL); break;
    case 9: voodoo_relay(b, false); break;
    case 10: voodoo_relay(b, true); break;
    case 11: clear_swap_pending(b); break;
    case 12: vinit_cvg_sst1InitResetFbi(&u, &u); break;
    case 13: vinit_cvg_sst1InitMeasureSiProcess(&u, &u, false); break;
    case 14: vinit_cvg_sst1InitMeasureSiProcess(&u, &u, true); break;
    case 15: set_clk_delays(b); break;
    case 16: voodoo_monitor_detect(b); break;
    case 17: voodoo_cmdfifo_enable(b); break;
    case 18: voodoo_lfb_lock(b); break;
    case 19: voodoo_lfb_unlock(b); break;
    case 20: voodoo_cmdfifo_disable(b); break;
    case 21: voodoo_video_close(b); break;
    case 23:
        b->tmu_revision = 0xdead;
        VINIT_CALL(&u, sst1InitFillDeviceInfo, b);
        break;
    case 24: VINIT_CALL(&u, sst1InitRegisters); break;
    case 25: VINIT_CALL(&u, sst1InitShutdown); break;
    case 26: set_grx_clock(b, 50); break;
    case 27: set_video_clock(b, b->mode->clk24_khz); break;
    case 28: set_vid_mode(b, false); break;
    case 29:
        b->grx_done = false;
        VINIT_CALL(&u, sst1InitCalcGrxClk);
        VINIT_CALL(&u, sst1InitGrxClk);
        break;
    case 30: {
        static struct voodoo_board copied;
        int ok = VINIT_CALL(&u, sst1InitGetDeviceInfo, &copied);
        if (!b->fault) assert(ok && !memcmp(b, &copied, sizeof(copied)));
        break;
    }
    case 31: case 32: case 33: case 34:
        vinit_cvg_sst1InitAllocBuffers(&u, &u, op >= 33 ? 3u : 2u, op & 1u ? 0u : 1u);
        break;
    default: abort();
    }
}
static void successful_output(int cvg, unsigned op)
{
    struct voodoo_board *b = &f.board;
    struct vm *m = &f.model;
    assert(!b->fault);
    if (op == 0) {
        assert(!m->fbi[VR_FBZMODE] && !m->fbi[VR_TEXTUREMODE]);
        /* SST-1 clears stats only; CVG clears trianglesOut as well. */
        assert(f.nops & (1u << (cvg ? 3u : 1u)));
        assert(!(f.nops & (1u << (cvg ? 1u : 3u))));
        for (unsigned i = 0; i < 32; i++) assert(!m->fbi[VR_FOGTABLE + i]);
    }
    if (op == 7 || op == 8 || op == 22) {
        for (unsigned i = 0; i < 32; i++) {
            uint32_t want = op != 8 ? ((i * 7u) << 16) | ((255u - i * 5u) << 8) | (i * 3u) :
                (i * 8u) * 0x010101u;
            assert(m->clut[i] == want);
        }
        assert(m->clut[32] == 0xffffffu);
        if (!cvg) assert(b->init_gamma_called);
        if (op == 22) assert(m->fbi[VR_FBIINIT1] & VD_VIDEO_RESET);
    }
    if (op == 9) assert(!b->vga && (m->fbi[VR_FBIINIT0] & VD_EN_VGA_PASSTHRU));
    if (op == 10) assert(b->vga && !(m->fbi[VR_FBIINIT0] & VD_EN_VGA_PASSTHRU));
    if (op == 13) assert(b->nand_tree == 6000);
    if (op == 14) assert(b->nor_tree == 6400);
    if (op == 15) assert(b->ft_clkdel == 5 && b->tf_clkdel[0] == 8 && b->tf_clkdel[1] == 8);
    if (op == 16) assert(b->monitor == 1);
    if (op == 17) assert(b->cmdfifo && b->fifo_start == 450u * 4096u && b->fifo_size == 256u * 1024u);
    if (op == 18) assert(b->cmdfifo && b->lfb_locked && !(m->fbi[VR_FBIINIT7] & VD_EN_CMDFIFO_OFFSCREEN));
    if (op == 19) assert(b->cmdfifo && !b->lfb_locked && (m->fbi[VR_FBIINIT7] & VD_EN_CMDFIFO_OFFSCREEN));
    if (op == 20) assert(!b->cmdfifo && !(m->fbi[VR_FBIINIT7] & VD_EN_CMDFIFO));
    if (op == 21) assert(!b->video_on && b->vga && !(m->fbi[VR_FBIINIT0] & VD_EN_VGA_PASSTHRU));
    if (op == 23 || op == 24) {
        assert(b->fbi_mem_mb == 4 && b->tmus == 2 && b->tmu_mem_mb[0] == 4 && b->tmu_mem_mb[1] == 4);
        assert(!b->sli_paired && !b->sli_detected);
        if (cvg) assert(b->nand_tree == 6000 && b->nor_tree == 6400);
    }
    if (op == 24) {
        assert(m->fbi[VR_FBIINIT0] & VD_EN_LFB_MEMFIFO);
        assert(m->fbi[VR_FBIINIT0] & VD_EN_TEX_MEMFIFO);
        assert(b->grx_pll.khz == 16000u && b->grx_done == !cvg);
    }
    if (op == 25) {
        assert(!(m->fbi[VR_FBIINIT2] & VD_EN_DRAM_REFRESH));
        assert(m->fbi[VR_FBIINIT1] & VD_VIDEO_RESET);
        assert(m->fbi[VR_FBIINIT1] & VD_VIDEO_BLANK_EN);
        assert(b->grx_pll.khz == 30000u && !b->grx_done);
    }
    if (op == 26) assert(b->grx_pll.khz == 50000u);
    if (op == 29) assert(b->grx_done && b->grx_mhz == (cvg ? 70u : 40u) &&
                          b->grx_pll.khz == (cvg ? 70000u : 40000u));
    if (op == 27) assert(b->vid_pll.khz == b->mode->clk24_khz);
    if (op >= 31 && op <= 34) {
        /* Independent encodings from CVG's original allocation field. */
        const unsigned expected[] = {0, 0, 1, 2};
        assert((m->fbi[VR_FBIINIT5] & VD_BUFFER_ALLOC) == expected[op-31] << 9);
    }
    assert(!m->init_violations && !m->lock_violations && !m->unknown_packets);
}
static void fault_sweep(int cvg, unsigned op)
{
    prepare(cvg);
    if (op == 7 || op == 8 || op == 22) f.board.init_gamma_called = false;
    if (op == 22) f.model.fbi[VR_FBIINIT1] |= VD_VIDEO_RESET;
    if (op >= 18 && op <= 20) assert(!voodoo_cmdfifo_enable(&f.board));
    if (op == 19) assert(!voodoo_lfb_lock(&f.board));
    f.calls = f.nevents = 0;
    struct vm saved_model = f.model;
    struct voodoo_board saved_board = f.board;
    execute(op);
    successful_output(cvg, op);
    unsigned nevents = f.nevents;
    for (unsigned i = 0; i < nevents; i++) {
        struct event e = f.events[i];
        unsigned points[3] = {e.first, (e.first + e.last) / 2, e.last};
        if (op >= 23) {
            /* Long probes repeat the same register and pixel seams hundreds
             * of times. Inject first/middle/last globally per access address
             * while retaining every original access in the successful run. */
            unsigned count = 0;
            for (unsigned j = 0; j < i; j++)
                if (f.events[j].kind == e.kind && f.events[j].at == e.at) count++;
            if (count) continue;
            unsigned first = e.first, last = e.last, middle = e.first;
            count = 0;
            for (unsigned j = i; j < nevents; j++)
                if (f.events[j].kind == e.kind && f.events[j].at == e.at) { count++; last = f.events[j].last; }
            unsigned seen = 0;
            for (unsigned j = i; j < nevents; j++)
                if (f.events[j].kind == e.kind && f.events[j].at == e.at && seen++ == count / 2)
                    middle = (f.events[j].first + f.events[j].last) / 2;
            points[0] = first; points[1] = middle; points[2] = last;
        }
        for (unsigned j = 0; j < 3; j++) {
            if (j && points[j] == points[j-1]) continue;
            f.model = saved_model; f.board = saved_board;
            f.calls = f.clock_calls = 0; f.fail_at = points[j];
            execute(op);
            assert(f.board.fault == -5 && f.calls == f.fail_at);
            faults++;
        }
    }
    vm_free(&f.model);
}
static void waits(void)
{
    for (int cvg = 0; cvg < 2; cvg++) {
        prepare(cvg);
        f.dead_mmio = 1;
        assert(voodoo_idle(&f.board) == -5);
        unsigned calls = f.calls;
        assert(voodoo_idle(&f.board) == -5 && f.calls == calls);
        vm_free(&f.model);
    }
    prepare(1);
    f.dead_config = 1;
    assert(voodoo_cmdfifo_enable(&f.board) == -5);
    vm_free(&f.model);
    prepare(1);
    f.clock_mode = 1; f.model.hang = 1;
    uint64_t before = f.board.status_reads;
    assert(reset_tmus(&f.board) == -110);
    assert(f.board.status_reads - before >= 300000u && f.board.status_reads - before < 310000u);
    assert(!strcmp(f.board.reason, "original_init_reset"));
    unsigned stopped = f.calls;
    assert(!rd(&f.board, 0) && !cfg_rd(&f.board, VD_PCI_INIT_ENABLE));
    wr(&f.board, 4u * VR_NOPCMD, 0);
    cfg(&f.board, VD_PCI_INIT_ENABLE, 3);
    spin(&f.board);
    struct voodoo_init stopped_init = vinit_begin(&f.board);
    vinit_lfb_put(&stopped_init, 0, 0, 0xffff);
    assert(f.calls == stopped); /* transcribed callers obey the same latch */
    vm_free(&f.model);
    for (int cvg = 0; cvg < 2; cvg++) for (unsigned mode = 1; mode <= 3; mode++) {
        prepare(cvg);
        f.clock_mode = mode; f.model.hang = 1;
        assert(voodoo_idle(&f.board) == -110);
        assert(f.calls < VOODOO_READ_CAP && f.board.status_reads >= 3);
        unsigned calls = f.calls;
        assert(voodoo_idle(&f.board) == -110 && f.calls == calls);
        vm_free(&f.model);
    }
    prepare(1);
    f.model.hang = 1;
    struct voodoo_init u = vinit_begin(&f.board);
    assert(!vinit_cvg_sst1InitIdleFBIWithTimeout(&u, &u, true, 10));
    assert(!f.board.fault); /* a failed silicon test is an answer */
    f.model.hang = 0;
    assert(!reset_tmus(&f.board));
    u = vinit_begin(&f.board);
    unsigned calls = f.calls;
    assert(!vinit_check(&u, NULL) && f.calls == calls && f.board.fault == -22);
    f.board.fault = 0;
    /* Reject an overflowing allocation before any FIFO configuration. */
    f.model.fbi[VR_FBIINIT4] &= ~VD_MEM_FIFO_ROW_BASE;
    assert(voodoo_cmdfifo_enable(&f.board) == -22 && !f.board.cmdfifo);
    vm_free(&f.model);
    puts("original waits: dead MMIO/config, frozen/reversed/deadline bounds, no post-fault access, silicon timeout/recovery and FIFO extent refusal PASS");
}
static void settings(void)
{
    const struct cg_ini_memory memory = {NULL, ini_memory_alloc, ini_memory_free};
    const char text[] = "[Voodoo2]\nSSTV2_IGNORE_CLKDELAYS=1\nSSTV2_FT_CLKDEL=6\n"
        "SSTV2_TF0_CLKDEL=5\nSSTV2_TF1_CLKDEL=4\nSSTV2_TF2_CLKDEL=3\n"
        "SSTV2_MDETECT=0\nSSTV2_MDETECT_CONST=0x5c\nSSTV2_SIPROCESS_CNTR=0xfff\n"
        "SSTV2_CMDFIFO_DIRECT=1\nSSTV2_CMDFIFO_NOHOLES=1\n";
    prepare(1);
    assert(!voodoo_ini_parse(&memory, 0, text, sizeof(text)-1, &f.board.ini));
    assert(!set_clk_delays(&f.board));
    assert(f.board.ft_clkdel == 6 && f.board.tf_clkdel[0] == 5 &&
           f.board.tf_clkdel[1] == 4 && f.board.tf_clkdel[2] == 3);
    struct voodoo_init measure = vinit_begin(&f.board);
    vinit_cvg_sst1InitMeasureSiProcess(&measure, &measure, false);
    assert(!f.board.fault && f.board.nand_tree == 6000);
    assert(!voodoo_monitor_detect(&f.board) && !f.board.monitor);
    assert(!voodoo_cmdfifo_enable(&f.board));
    assert(f.model.fbi[VR_FBIINIT7] & VD_CMDFIFO_DISABLE_HOLES);
    assert(!(f.model.fbi[VR_FBIINIT7] & VD_EN_CMDFIFO_OFFSCREEN));
    assert(!voodoo_cmdfifo_disable(&f.board));
    voodoo_ini_destroy(f.board.ini); vm_free(&f.model);
    const char invalid[] = "[Voodoo2]\nSSTV2_INIT_TF0_RESET_DELAY=invalid\n";
    prepare(1);
    assert(!voodoo_ini_parse(&memory, 0, invalid, sizeof(invalid)-1, &f.board.ini));
    unsigned calls = f.calls;
    assert(set_clk_delays(&f.board) == -22 && f.calls == calls);
    voodoo_ini_destroy(f.board.ini); vm_free(&f.model);
    assert(!allocations);
    puts("original init settings: actual INI delay/monitor/silicon/FIFO options, malformed conversion before I/O, complete parser retirement PASS");
}
static void information_settings(void)
{
    const struct cg_ini_memory memory = {NULL, ini_memory_alloc, ini_memory_free};
    uint32_t scanned = 0;
    assert(ini_scan("010", "%u", &scanned) && scanned == 10u);
    assert(ini_scan("010", "%i", &scanned) && scanned == 8u);
    assert(ini_scan("4294967295", "%u", &scanned) && scanned == UINT32_MAX);
    assert(ini_scan("-1", "%u", &scanned) && scanned == UINT32_MAX);
    assert(ini_scan("+123", "%u", &scanned) && scanned == 123u);
    for (unsigned i = 0; i < 4; i++) {
        const char *invalid[] = {"4294967296", "0x10", "", "10junk"};
        scanned = 0xabcdef01u;
        assert(!ini_scan(invalid[i], "%u", &scanned) && scanned == 0xabcdef01u);
    }
    for (int cvg = 0; cvg < 2; cvg++) {
        prepare(cvg);
        const char *text = cvg ?
            "[Voodoo2]\nSSTV2_NODEVICEINFO=1\nSSTV2_FBICFG=3\nSSTV2_TMUCFG=64\nSSTV2_FBI_MEMSIZE=2\nSSTV2_TMU_MEMSIZE=1\n" :
            "[CFG]\nSST_NODEVICEINFO=1\nSST_FBICFG=3\nSST_TMUCFG=64\nSST_FBIMEM_SIZE=2\nSST_TMUMEM_SIZE=1\n";
        assert(!voodoo_ini_parse(&memory, !cvg, text, strlen(text), &f.board.ini));
        f.board.tmu_revision = 0xdead;
        struct voodoo_init u = vinit_begin(&f.board);
        assert(VINIT_CALL(&u, sst1InitFillDeviceInfo, &f.board) && !f.board.fault);
        assert(f.board.fbi_config == 3 && f.board.tmu_config == 64 && f.board.tmus == 2 &&
               f.board.fbi_mem_mb == 2 && f.board.tmu_mem_mb[0] == 1 && f.board.tmu_mem_mb[1] == 1);
        unsigned calls = f.calls;
        assert(VINIT_CALL(&u, sst1InitFillDeviceInfo, &f.board) && f.calls == calls);
        voodoo_ini_destroy(f.board.ini); vm_free(&f.model);

        prepare(cvg);
        text = cvg ? "[Voodoo2]\nSSTV2_TMU_MEMSIZE=2\nSSTV2_FBICFG=5\nSSTV2_FBI_MEMSIZE=1\n" :
                     "[CFG]\nSST_TMUMEM_SIZE=2\nSST_FBICFG=5\nSST_FBIMEM_SIZE=1\n";
        assert(!voodoo_ini_parse(&memory, !cvg, text, strlen(text), &f.board.ini));
        uint32_t size = 0;
        u = vinit_begin(&f.board);
        assert(VINIT_CALL(&u, sst1InitGetTmuMemory, &f.board, 0, &size) && size == 2 && !f.board.fault);
        assert(VINIT_CALL(&u, sst1InitGetFbiInfo, &f.board) && !f.board.fault);
        assert(f.board.fbi_mem_mb == 1 && f.board.fbi_config == 5);
        if (cvg) assert(!(f.board.tmu_init0[0] & (1u << 14))); /* original second-RAS disable */
        voodoo_ini_destroy(f.board.ini); vm_free(&f.model);

        /* Original SST-1 rejects unlike TMU revisions; CVG deliberately
         * retains the original #if 0 of that old restriction. */
        prepare(cvg);
        if (cvg) f.model.tmu_rev_word = (f.model.tmu_rev_word & ~(7u << 8)) | (2u << 8);
        else f.model.tmu_config_word = (f.model.tmu_config_word & ~(7u << 7)) | (3u << 7);
        f.board.tmu_revision = 0xdead;
        u = vinit_begin(&f.board);
        int ok = VINIT_CALL(&u, sst1InitFillDeviceInfo, &f.board);
        assert(ok == cvg && !f.board.fault);
        vm_free(&f.model);
    }
    assert(!allocations);
    puts("original information: configured sizes/straps, cached info, second RAS and per-chip mixed-TMU-revision policy PASS");
    prepare(1);
    struct voodoo_init u = vinit_begin(&f.board);
    unsigned calls = f.calls;
    assert(!vinit_cvg_sst1InitAllocBuffers(&u, &u, 1, 1));
    assert(!vinit_cvg_sst1InitAllocBuffers(&u, &u, 4, 0));
    assert(!vinit_cvg_sst1InitAllocBuffers(&u, &u, 2, 2));
    assert(f.calls == calls && !f.board.fault);
    /* A real 4 MiB mode with room for two colors and no auxiliary keeps
     * that layout. Upstream deliberately shares the 2C0Z/2C1Z encoding. */
    assert(!voodoo_video_open(&f.board, 1024, 768, 60, 2, 0));
    assert(f.board.naux == 0 && !(f.model.fbi[VR_FBIINIT5] & VD_BUFFER_ALLOC));
    u = vinit_begin(&f.board);
    f.board.sli_detected = 1;
    /* Upstream ignores the slave helper's bool. The owned-base seam still
     * latches missing authority, so an original true cannot admit a peer. */
    assert(vinit_cvg_sst1InitAllocBuffers(&u, &u, 2, 1));
    assert(f.board.fault == -22);
    vm_free(&f.model);
    puts("original buffer allocation: all four layouts, invalid combinations before I/O, production 2C0Z mode PASS");
}
static void optional_shutdown_clock(void)
{
    const struct cg_ini_memory memory = {NULL, ini_memory_alloc, ini_memory_free};
    for (unsigned present_but_failed = 0; present_but_failed < 2; present_but_failed++) {
        prepare(0);
        /* The normal raw model callbacks also permit the separate relay-safe
         * fault exit, which intentionally runs after a latched failure. */
        f.board.io = (struct voodoo_io){&f.model, vm_cfg_read, vm_cfg_write, vm_read, vm_write,
                                      vm_write16, vm_now, vm_delay};
        const char *text = present_but_failed ?
            "[DAC]\nmanufacturer=test\ndevice=test\ndetect=dacWr(0x0,0x0)\nsetMemClk=30;dacRd(0x2,0xfe)\n" :
            "[DAC]\nmanufacturer=test\ndevice=test\ndetect=dacWr(0x0,0x0)\n";
        assert(!voodoo_ini_parse(&memory, 1, text, strlen(text), &f.board.ini));
        struct cg_ini_hardware hardware = ini_hardware(&f.board);
        assert(!voodoo_ini_hardware_detect(f.board.ini, &hardware));
        uint32_t previous_clock = f.board.grx_pll.khz;
        int result = voodoo_board_shutdown(&f.board);
        if (present_but_failed) assert(result == -5 && f.board.fault);
        else {
            assert(!result && !f.board.fault && !f.board.mapped && !vm_enable(&f.model));
            assert(f.board.grx_pll.khz == previous_clock && previous_clock != 30000u);
            assert(!(f.model.fbi[VR_FBIINIT2] & VD_EN_DRAM_REFRESH));
        }
        assert(!(f.model.fbi[VR_FBIINIT0] & VD_EN_VGA_PASSTHRU));
        voodoo_ini_destroy(f.board.ini); vm_free(&f.model);
    }
    assert(!allocations);
    puts("original SST-1 shutdown: absent optional clock requires independent safe-state proof; present failed program remains failure; no claimed 30 MHz programming PASS");
}
static void unsupported_peer(const char *original_ini)
{
    const struct cg_ini_memory memory = {NULL, ini_memory_alloc, ini_memory_free};
    char text[32768] = "[Voodoo2]\nSSTV2_SLIDETECT=1\n";
    size_t prefix = strlen(text);
    FILE *input = fopen(original_ini, "rb"); assert(input);
    size_t bytes = fread(text+prefix, 1, sizeof(text)-prefix, input);
    assert(bytes && bytes < sizeof(text)-prefix && !ferror(input)); fclose(input);
    struct cg_ini *ini = NULL;
    assert(!voodoo_ini_parse(&memory, 0, text, prefix+bytes, &ini));
    memset(&f, 0, sizeof(f));
    vm_init(&f.model, 1, DAC_TI, 4, 2, 4, 4);
    struct voodoo_io io = {&f.model, vm_cfg_read, vm_cfg_write, vm_read, vm_write,
                          vm_write16, vm_now, vm_delay};
    assert(voodoo_board_init_ini(&f.board, &io, 2, 2, ini) == -95);
    assert(f.board.sli_detected && !f.board.mapped && !strcmp(f.board.reason, "topology"));
    assert(!(f.model.fbi[VR_FBIINIT0] & VD_EN_VGA_PASSTHRU));
    voodoo_ini_destroy(ini); vm_free(&f.model);
    assert(!allocations);
    puts("original configured SLI: one-board owner refuses missing peer authority, safe relay, complete INI retirement PASS");
}
int main(int argc, char **argv)
{
    assert(argc == 2);
    for (int cvg = 0; cvg < 2; cvg++)
        for (unsigned op = 0; op <= (cvg ? 21u : 11u); op++) fault_sweep(cvg, op);
    for (int cvg = 0; cvg < 2; cvg++) fault_sweep(cvg, 22);
    for (int cvg = 0; cvg < 2; cvg++)
        for (unsigned op = 23; op <= 30; op++) fault_sweep(cvg, op);
    for (unsigned op = 31; op <= 34; op++) fault_sweep(1, op);
    waits();
    settings();
    information_settings();
    optional_shutdown_clock();
    unsupported_peer(argv[1]);
    printf("original init: both chips, 56 operations, %u injected access failures PASS\n", faults);
    return 0;
}
