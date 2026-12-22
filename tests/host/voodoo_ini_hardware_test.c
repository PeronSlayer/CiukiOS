/* SPDX-License-Identifier: MIT. Original shipped DAC programs on the
 * independent register model, including the actual copied owner boundary. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "voodoo_model.h"
#include "voodoo_native_window.h"
#include "src/kernel/drivers/video/voodoo/voodoo_owner.h"
#include "sdk/voodoo/glide/glue_internal.h"
#include "sdk/mesa/ciuki_mesa.h"

static unsigned live_allocations;
static unsigned allocation_calls, fail_allocation;
static void *allocate(void *ctx, size_t bytes)
{
    (void)ctx;
    if (++allocation_calls == fail_allocation) return NULL;
    void *p = malloc(bytes); if (p) live_allocations++; return p;
}
static void release(void *ctx, void *p)
{
    (void)ctx; assert(p && live_allocations); live_allocations--; free(p);
}
static const struct cg_ini_memory memory = {NULL, allocate, release};
struct hardware {
    struct vm *model;
    unsigned calls, fail, settle_first, settle_last;
    unsigned clock_calls, clock_step, reverse_clock;
};
static int access(struct hardware *h) { return ++h->calls == h->fail ? -5 : 0; }
static int read_reg(void *ctx, unsigned offset, uint32_t *value)
{
    struct hardware *h = ctx;
    int e = access(h); if (e) return e;
    assert(offset == 0 || offset == 0x210 || offset == 0x214 || offset == 0x218);
    if (!offset) { if (!h->settle_first) h->settle_first = h->calls; h->settle_last = h->calls; }
    *value = vm_read(h->model, offset); return 0;
}
static int write_reg(void *ctx, unsigned offset, uint32_t value)
{
    struct hardware *h = ctx;
    int e = access(h); if (e) return e;
    assert(offset == 0x210 || offset == 0x214 || offset == 0x218 || offset == 0x22c);
    if (offset == 0x22c) {
        assert(vm_enable(h->model) & VD_FBIINIT23_REMAP);
        assert(h->model->fbi[VR_FBIINIT1] & VD_VIDEO_RESET);
        assert(!(h->model->fbi[VR_FBIINIT2] & VD_EN_DRAM_REFRESH));
    }
    vm_write(h->model, offset, value); return 0;
}
static int read_config(void *ctx, unsigned offset, uint32_t *value)
{
    struct hardware *h = ctx;
    int e = access(h); if (e) return e;
    assert(offset == 0x40); *value = vm_cfg_read(h->model, offset); return 0;
}
static int write_config(void *ctx, unsigned offset, uint32_t value)
{
    struct hardware *h = ctx;
    int e = access(h); if (e) return e;
    assert(offset == 0x40 && !(value & ~VD_INIT_ENABLE_OWNED));
    vm_cfg_write(h->model, offset, value); return 0;
}
static int idle(void *ctx)
{
    struct hardware *h = ctx;
    int e = access(h); if (e) return e;
    return 0;
}
static uint64_t clock_now(void *ctx)
{
    struct hardware *h = ctx;
    h->clock_calls++;
    if (h->reverse_clock && h->clock_calls == 3) return 0;
    return (uint64_t)h->clock_calls * h->clock_step;
}
static struct cg_ini_hardware hardware(struct hardware *h)
{
    return (struct cg_ini_hardware){h, read_reg, write_reg, read_config, write_config, idle, clock_now};
}
static void prepare(struct vm *m, int chip, int dac)
{
    vm_init(m, chip, dac, 4, 2, 4, 4);
    vm_cfg_write(m, VD_PCI_INIT_ENABLE, VD_INITWR_EN | VD_PCI_FIFOWR_EN);
    m->fbi[VR_FBIINIT1] = VD_LFB_READ_EN;
    m->fbi[VR_FBIINIT2] = VD_EN_DRAM_REFRESH | VD_EN_DRAM_RD_AHEAD_FIFO;
}
static void restored(const struct vm *m)
{
    assert(vm_enable(m) == (VD_INITWR_EN | VD_PCI_FIFOWR_EN));
    assert(m->fbi[VR_FBIINIT1] == VD_LFB_READ_EN);
    assert(m->fbi[VR_FBIINIT2] == (VD_EN_DRAM_REFRESH | VD_EN_DRAM_RD_AHEAD_FIFO));
    assert(!(m->fbi[VR_FBIINIT0] & (VD_GRX_RESET | VD_PCI_FIFO_RESET)));
    assert(!m->init_violations);
}
static void builtin_detection(void)
{
    for (int chip = 0; chip < 2; chip++) for (int dac = DAC_ICS; dac <= DAC_TI; dac++) {
        struct vm m; prepare(&m, chip, dac);
        struct hardware h = {.model = &m}; struct cg_ini_hardware hw = hardware(&h);
        unsigned type = 99;
        assert(!cg_ini_hardware_default_detect(!chip, &hw, &type));
        assert(type == (dac == DAC_ICS ? 1u : dac == DAC_ATT ? 0u : 2u));
        restored(&m);
        unsigned calls = h.calls;
        for (unsigned fail = 1; fail <= calls; fail++) {
            vm_free(&m); prepare(&m, chip, dac);
            h.calls = 0; h.fail = fail; type = 99;
            assert(cg_ini_hardware_default_detect(!chip, &hw, &type) == -5);
            assert(h.calls == fail && type == 99);
        }
        vm_free(&m);
    }
    struct vm m; prepare(&m, 1, 0); /* no DAC responds to a known identity */
    struct hardware h = {.model = &m}; struct cg_ini_hardware hw = hardware(&h);
    unsigned type = 99;
    assert(cg_ini_hardware_default_detect(0, &hw, &type) == -19 && type == 99);
    restored(&m);
    assert(cg_ini_hardware_default_detect(0, &hw, NULL) == -22);
    vm_free(&m);
    puts("original built-in DAC detection: both chips, ICS/ATT/TI, unknown DAC, reset/remap/refresh restore, every callback fault and unchanged error output PASS");
}
static void builtin_programming(void)
{
    const struct cg_ini_clock clock = {65, 2, 3, 10, 6};
    for (int chip = 0; chip < 2; chip++) for (int dac = DAC_ICS; dac <= DAC_TI; dac++) {
        unsigned type = dac == DAC_ICS ? 1u : dac == DAC_ATT ? 0u : 2u;
        for (int kind = 0; kind < 3; kind++) for (unsigned v16 = 0; v16 < 2; v16++) {
            struct vm m; prepare(&m, chip, dac);
            struct hardware h = {.model = &m}; struct cg_ini_hardware hw = hardware(&h);
            assert(!cg_ini_hardware_default_program(!chip, &hw, type, (enum cg_ini_program)kind, &clock, v16));
            restored(&m);
            if (kind == CG_INI_VIDEOMODE) {
                if (dac == DAC_ICS) assert(m.ics_cmd == (v16 ? VD_ICS_CMD_16BPP : VD_ICS_CMD_24BPP));
                else assert((m.dac_cr0 & VD_DACREG_CR0_COLOR_MODE) == (v16 ? VD_CR0_16BPP : VD_CR0_24BPP));
            } else {
                const struct vm_pll *p = kind == CG_INI_VIDEO ? &m.vid : &m.grx;
                assert(p->m == clock.m && p->n == clock.n && p->p == clock.p);
                if (dac != DAC_ICS) assert(p->l == clock.l && p->ib == clock.ib);
            }
            if (kind == CG_INI_MEMCLOCK) assert(h.settle_last - h.settle_first + 1 == 200000);
            unsigned total = h.calls, first = h.settle_first, last = h.settle_last;
            for (unsigned fail = 1; fail <= total; fail++) {
                /* The same status-read callback repeats 200000 times. Cover
                 * its first, middle and last access and every other seam. */
                if (first && fail > first && fail < last) fail = fail <= (first + last) / 2 ? (first + last) / 2 : last;
                vm_free(&m); prepare(&m, chip, dac);
                h.calls = 0; h.fail = fail;
                assert(cg_ini_hardware_default_program(!chip, &hw, type, (enum cg_ini_program)kind, &clock, v16) == -5);
                assert(h.calls == fail); /* no callback after a failed access */
            }
            vm_free(&m);
        }
        /* Indexed mode used zero as "not saved" upstream, but zero is a
         * valid register snapshot. Both values must return exactly. */
        struct vm m; prepare(&m, chip, dac);
        m.fbi[VR_FBIINIT1] = m.fbi[VR_FBIINIT2] = 0;
        struct hardware h = {.model = &m}; struct cg_ini_hardware hw = hardware(&h);
        assert(!cg_ini_hardware_default_program(!chip, &hw, type, CG_INI_VIDEO, &clock, 0));
        assert(!m.fbi[VR_FBIINIT1] && !m.fbi[VR_FBIINIT2]);
        h.calls = 0;
        assert(cg_ini_hardware_default_program(!chip, &hw, 3, CG_INI_VIDEO, &clock, 0) == -22);
        assert(cg_ini_hardware_default_program(!chip, &hw, type, (enum cg_ini_program)99, &clock, 0) == -22);
        assert(cg_ini_hardware_default_program(!chip, &hw, type, CG_INI_VIDEO, NULL, 0) == -22);
        assert(cg_ini_hardware_default_program(!chip, &hw, type, CG_INI_VIDEO, &clock, 2) == -22);
        struct cg_ini_clock invalid = clock; invalid.m = 128;
        assert(cg_ini_hardware_default_program(!chip, &hw, type, CG_INI_VIDEO, &invalid, 0) == -22);
        assert(!h.calls);
        vm_free(&m);
    }
    puts("original built-in programming: both chips, ICS/ATT/TI, video/graphics PLL, 16/24-bit mode, zero/nonzero restore, bounded settling, seam faults and atomic input rejection PASS");
}
static void settling_deadlines(void)
{
    const struct cg_ini_clock clock = {65, 2, 3, 10, 6};
    for (int chip = 0; chip < 2; chip++) for (int dac = DAC_ICS; dac <= DAC_TI; dac++) {
        for (int mode = 0; mode < 3; mode++) {
            struct vm m; prepare(&m, chip, dac);
            struct hardware h = {.model = &m, .clock_step = mode == 1 ? 300001u : mode == 2 ? 1u : 0u,
                                 .reverse_clock = mode == 2};
            struct cg_ini_hardware hw = hardware(&h);
            unsigned type = dac == DAC_ICS ? 1u : dac == DAC_ATT ? 0u : 2u;
            int e = cg_ini_hardware_default_program(!chip, &hw, type, CG_INI_MEMCLOCK, &clock, 0);
            if (!mode) {
                assert(!e && h.settle_last - h.settle_first + 1 == 200000);
                assert(h.clock_calls > 0 && h.clock_calls <= 200); /* bounded frozen-time cap, budgeted timer reads */
                restored(&m);
            } else {
                assert(e == -110 && h.clock_calls == 3 && h.calls == h.settle_last);
                assert((m.fbi[VR_FBIINIT0] & (VD_GRX_RESET | VD_PCI_FIFO_RESET)) ==
                       (VD_GRX_RESET | VD_PCI_FIFO_RESET)); /* no post-failure unreset */
            }
            vm_free(&m);
        }
    }
    puts("original settling: both chips/all DACs, 500 ms deadline, clock reversal, frozen-time read cap and no post-failure access PASS");
}
static void transactions(const char *text, size_t bytes)
{
    for (int chip = 0; chip < 2; chip++) for (int dac = DAC_ATT; dac <= DAC_TI; dac++) {
        struct cg_ini *c = NULL;
        assert(!cg_ini_parse(&memory, !chip, text, bytes, &c));
        struct vm m; prepare(&m, chip, dac);
        struct hardware h = {.model = &m}; struct cg_ini_hardware hw = hardware(&h);
        assert(!cg_ini_hardware_detect(c, &hw)); restored(&m);
        assert(!strcmp(cg_ini_manufacturer(c), dac == DAC_TI ? "TI" : "ATT"));
        assert(!cg_ini_hardware_run(c, &hw, CG_INI_MEMCLOCK, 16, 0, 0, 0)); restored(&m);
        assert(m.grx.m == 0x7b && m.grx.n == 12 && m.grx.p == 3 && m.grx.l == 10 && m.grx.ib == 6);
        assert(!cg_ini_hardware_run(c, &hw, CG_INI_MEMCLOCK, 50, 0, 0, 0)); restored(&m);
        assert(m.grx.m == 0x28 && m.grx.n == 1 && m.grx.p == 2 && m.grx.l == 8 && m.grx.ib == 4);
        assert(!cg_ini_hardware_run(c, &hw, CG_INI_VIDEO, 640, 480, 60, 0)); restored(&m);
        assert(m.vid.m == 0x7d && m.vid.n == 7 && m.vid.p == 2 && m.vid.l == 8 && m.vid.ib == 4);
        assert(!cg_ini_hardware_run(c, &hw, CG_INI_VIDEOMODE, 1, 0, 0, 0)); restored(&m);
        assert((m.dac_cr0 & VD_DACREG_CR0_COLOR_MODE) == VD_CR0_16BPP);
        assert(!cg_ini_hardware_run(c, &hw, CG_INI_VIDEOMODE, 0, 0, 0, 0)); restored(&m);
        assert((m.dac_cr0 & VD_DACREG_CR0_COLOR_MODE) == VD_CR0_24BPP);
        assert(cg_ini_hardware_run(c, &hw, CG_INI_MEMCLOCK, 30, 0, 0, 0) == -19); restored(&m);
        assert(cg_ini_hardware_run(c, &hw, CG_INI_VIDEO, 640, 480, 61, 0) == -19); restored(&m);
        h.calls = h.settle_first = h.settle_last = h.clock_calls = 0;
        h.clock_step = 300001;
        assert(cg_ini_hardware_run(c, &hw, CG_INI_MEMCLOCK, 16, 0, 0, 0) == -110);
        assert(h.clock_calls == 3 && h.calls == h.settle_last);
        vm_free(&m); prepare(&m, chip, dac);
        h = (struct hardware){.model = &m};
        assert(!cg_ini_hardware_detect(c, &hw));
        /* Fail every callback in detection and each clock/mode transaction.
         * The settling reads repeat the same status access 200000 times:
         * inject at its first/last read, and every structural access. */
        for (int kind = -1; kind < 3; kind++) {
            h.calls = h.settle_first = h.settle_last = 0;
            int e = kind < 0 ? cg_ini_hardware_detect(c, &hw) :
                cg_ini_hardware_run(c, &hw, (enum cg_ini_program)kind,
                                    kind == CG_INI_VIDEO ? 640 : kind == CG_INI_MEMCLOCK ? 16 : 1, 480, 60, 0);
            assert(!e); unsigned total = h.calls, first = h.settle_first, last = h.settle_last;
            for (unsigned fail = 1; fail <= total; fail++) {
                if (first && fail > first && fail < last) fail = last;
                vm_free(&m); prepare(&m, chip, dac);
                h.calls = 0; h.fail = 0;
                assert(!cg_ini_hardware_detect(c, &hw));
                h.calls = 0; h.fail = fail;
                e = kind < 0 ? cg_ini_hardware_detect(c, &hw) :
                    cg_ini_hardware_run(c, &hw, (enum cg_ini_program)kind,
                                        kind == CG_INI_VIDEO ? 640 : kind == CG_INI_MEMCLOCK ? 16 : 1, 480, 60, 0);
                assert(e == -5 && h.calls == fail);
                h.fail = 0;
            }
            vm_free(&m); prepare(&m, chip, dac); h.calls = h.fail = 0;
            assert(!cg_ini_hardware_detect(c, &hw));
        }
        cg_ini_destroy(c); vm_free(&m); assert(!live_allocations);
    }
    puts("original DAC transactions: both chips, TI/ATT, exact PLLs/mode, reset/remap/refresh restore and access faults PASS");
}
static int acquire(void *ctx) { (void)ctx; return 0; }
static void relinquish(void *ctx) { (void)ctx; }
static struct voodoo_owner owner;
static int exchange(unsigned command, void *data, uint32_t bytes)
{
    if (command == CM_VOODOO_QUERY_VIDEO)
        return voodoo_owner_query_video(&owner, 7, data, bytes, &memory);
    if (command == CM_VOODOO_OPEN_VIDEO)
        return voodoo_owner_control_video(&owner, 7, data, bytes, &memory);
    if (command == CM_VOODOO_QUERY_INI || command == CM_VOODOO_OPEN_INI)
        return voodoo_owner_control_ini(&owner, 7, command, data, bytes, &memory);
    return voodoo_owner_control(&owner, 7, command, data, bytes);
}
static int module_exchange(void *ctx, unsigned command, void *data, size_t bytes)
{
    (void)ctx; return exchange(command, data, (uint32_t)bytes);
}
static void custom_selection(const char *path)
{
#ifdef CIUKI_GLIDE_SST1
    const unsigned chip = 0, device = 1;
    const char *file_key = "VOODOO_FILE";
#else
    const unsigned chip = 1, device = 2;
    const char *file_key = "VOODOO2_FILE";
#endif
    struct vm m; vm_init(&m, chip, DAC_ATT, 4, 2, 4, 4);
    m.dac_mir_override = 0x56; /* DAC requires the custom manufacturer's ID. */
    m.fbi[VR_FBIINIT7] = 0; /* 50 MHz, provided by the original sample file. */
    struct voodoo_io io = {&m, vm_cfg_read, vm_cfg_write, vm_read, vm_write, vm_write16, vm_now, vm_delay, vm_lfb};
    const struct voodoo_display display_owner = {NULL, acquire, relinquish};
    assert(!voodoo_owner_claim(&owner, &io, device, 3, &display_owner));
    unsigned writes = m.init_enable_writes;
    struct cm_voodoo_info info = {0};
    assert(!exchange(CM_VOODOO_IDENTITY, &info, sizeof(info)) && info.device == device && info.revision == 3);
    assert(!info.fbi_mb && !info.tmus && !owner.detected && writes == m.init_enable_writes);
    assert(exchange(CM_VOODOO_QUERY, &info, sizeof(info)) == -19);
    assert(!setenv(file_key, path, 1));
    int (*query)(const struct cm_display *, struct cm_voodoo_info *, size_t) = cm_get_proc("glCiukiVoodooQuery");
    assert(query);
    struct cm_display display = {.driver = CM_VOODOO_FAMILY, .chipset = device, .ioctl = module_exchange};
    assert(!query(&display, &info, sizeof(info)));
    assert(info.dac == VOODOO_DAC_INI && info.fbi_mb == 4 && info.tmus == 2);
    assert(!owner.ini && !owner.board.ini && owner.state == VOODOO_IDLE && !owner.fullscreen && !live_allocations);
    assert(!vm_enable(&m));
    /* The sample deliberately has no 30 MHz low-power entry. A completed
     * platform handback must not claim that absent PLL was programmed. */
    assert(owner.board.grx_pll.khz == 16000u);
    writes = m.init_enable_writes;
    assert(query(&display, &info, sizeof(info) - 1) == -22 && writes == m.init_enable_writes);
    assert(!cm_voodoo_glide_window());
    assert(!unsetenv(file_key));
    m.dac_mir_override = 0;
    assert(!query(&display, &info, sizeof(info)) && info.dac == VOODOO_DAC_ATT);
    assert(!owner.board.mapped && !cm_voodoo_glide_window() && !live_allocations);
    vm_free(&m);
    puts("custom-only DAC preselection: identity without I/O, default search refused, actual module procedure configured QUERY and complete cleanup PASS");
}
static void production(const char *text, size_t bytes, const char *path)
{
    struct vm m; vm_init(&m, 1, DAC_TI, 4, 2, 4, 4);
    m.fbi[VR_FBIINIT7] = 0; /* documented 50 MHz strap, matching shipped INI */
    const struct voodoo_io io = {&m, vm_cfg_read, vm_cfg_write, vm_read, vm_write, vm_write16, vm_now, vm_delay, vm_lfb};
    const struct voodoo_display display = {NULL, acquire, relinquish};
    assert(!voodoo_owner_claim(&owner, &io, 2, 2, &display));
    size_t size = sizeof(struct cm_voodoo_ini) + bytes;
    struct cm_voodoo_ini *request = calloc(1, size);
    request->text_bytes = (uint32_t)bytes; memcpy(request->text, text, bytes);
    request->open = (struct cm_voodoo_open){640, 480, 60, 2, 1, CM_VOODOO_OPEN_FULLSCREEN};
    allocation_calls = 0;
    assert(!voodoo_owner_control_ini(&owner, 7, CM_VOODOO_QUERY_INI, request, (uint32_t)size, &memory));
    unsigned allocations = allocation_calls;
    assert(request->info.dac == VOODOO_DAC_INI && request->info.fbi_mb == 4 && request->info.tmus == 2);
    assert(!owner.ini && !owner.board.ini && !live_allocations && !vm_enable(&m));
    for (unsigned fail = 1; fail <= allocations; fail++) {
        unsigned writes = m.init_enable_writes;
        allocation_calls = 0; fail_allocation = fail;
        assert(voodoo_owner_control_ini(&owner, 7, CM_VOODOO_OPEN_INI, request, (uint32_t)size, &memory) == -12);
        assert(!owner.ini && !live_allocations && writes == m.init_enable_writes);
    }
    fail_allocation = 0;
    assert(!voodoo_owner_control_ini(&owner, 7, CM_VOODOO_OPEN_INI, request, (uint32_t)size, &memory));
    assert(owner.ini && owner.board.ini && owner.fullscreen && owner.board.grx_mhz == 50);
    assert(m.grx.m == 0x28 && m.vid.m == 0x7d);
    assert(voodoo_owner_control_ini(&owner, 8, CM_VOODOO_QUERY_INI, request, (uint32_t)size, &memory) == -16);
    assert(!voodoo_owner_close(&owner, 7));
    assert(!owner.ini && !owner.board.ini && !live_allocations && !vm_enable(&m));
    request->open.refresh = 75; /* no matching shipped custom video program */
    assert(voodoo_owner_control_ini(&owner, 7, CM_VOODOO_OPEN_INI, request, (uint32_t)size, &memory) == -19);
    assert(!owner.ini && !owner.board.ini && !live_allocations && !owner.fullscreen);
    assert(!(m.fbi[VR_FBIINIT0] & VD_EN_VGA_PASSTHRU));
    request->open.refresh = 60;
    /* Actual native client bind/discovery/request selection; no i386 draw
     * instruction or returned-pointer access is executed by this fixture. */
    assert(!setenv("VOODOO2_FILE", path, 1));
    unsigned char *window = voodoo_native_window(CM_VOODOO_GLIDE_WINDOW_BYTES);
    struct cm_voodoo_glide_io client = {exchange, window, CM_VOODOO_OPEN_FULLSCREEN, NULL};
    cm_voodoo_glide_bind(&client);
    assert(!cm_voodoo_glide_board());
    assert(cm_voodoo_glide_info()->dac == VOODOO_DAC_INI);
    assert(!cm_voodoo_glide_video(7, 0, 2, 1, NULL));
    assert(owner.ini && owner.video && owner.fullscreen);
    assert(!cm_voodoo_glide_close());
    cm_voodoo_glide_bind(NULL); munmap(window, CM_VOODOO_GLIDE_WINDOW_BYTES); assert(!unsetenv("VOODOO2_FILE"));
    assert(!owner.ini && !live_allocations && !vm_enable(&m));
    request->text_bytes--;
    unsigned writes = m.init_enable_writes;
    assert(voodoo_owner_control_ini(&owner, 7, CM_VOODOO_OPEN_INI, request, (uint32_t)size, &memory) == -22);
    assert(writes == m.init_enable_writes && !live_allocations);
    free(request); vm_free(&m);
    puts("production copied INI: detection, shutdown, session, foreign refusal, close, all allocation failures, missing-program cleanup, actual client selection and malformed-size refusal PASS");
}
int main(int argc, char **argv)
{
    assert(argc == 3);
#ifdef PROBE_ONLY
    custom_selection(argv[2]);
#else
    builtin_detection();
    builtin_programming();
    settling_deadlines();
    FILE *f = fopen(argv[1], "rb"); assert(f);
    char text[32768]; size_t bytes = fread(text, 1, sizeof(text), f); assert(bytes && bytes < sizeof(text)); fclose(f);
    transactions(text, bytes);
    production(text, bytes, argv[1]);
    custom_selection(argv[2]);
#endif
    return 0;
}
