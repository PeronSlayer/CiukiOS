/* SPDX-License-Identifier: MIT. Original shipped DAC programs on the
 * independent register model, including the actual copied owner boundary. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "voodoo_model.h"
#include "src/kernel/drivers/video/voodoo/voodoo_owner.h"
#include "sdk/voodoo/glide/glue_internal.h"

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
struct hardware { struct vm *model; unsigned calls, fail, settle_first, settle_last; };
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
static struct cg_ini_hardware hardware(struct hardware *h)
{
    return (struct cg_ini_hardware){h, read_reg, write_reg, read_config, write_config, idle};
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
    if (command == CM_VOODOO_QUERY_INI || command == CM_VOODOO_OPEN_INI)
        return voodoo_owner_control_ini(&owner, 7, command, data, bytes, &memory);
    return voodoo_owner_control(&owner, 7, command, data, bytes);
}
static void production(const char *text, size_t bytes, const char *path)
{
    struct vm m; vm_init(&m, 1, DAC_TI, 4, 2, 4, 4);
    m.fbi[VR_FBIINIT7] = 0; /* documented 50 MHz strap, matching shipped INI */
    const struct voodoo_io io = {&m, vm_cfg_read, vm_cfg_write, vm_read, vm_write, vm_write16, vm_now, vm_delay};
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
    unsigned char *window = calloc(1, CM_VOODOO_GLIDE_WINDOW_BYTES);
    struct cm_voodoo_glide_io client = {exchange, window, CM_VOODOO_OPEN_FULLSCREEN, NULL};
    cm_voodoo_glide_bind(&client);
    assert(!cm_voodoo_glide_board());
    assert(cm_voodoo_glide_info()->dac == VOODOO_DAC_INI);
    assert(!cm_voodoo_glide_open(640, 480, 60, 2, 1));
    assert(owner.ini && owner.fullscreen);
    assert(!cm_voodoo_glide_close());
    cm_voodoo_glide_bind(NULL); free(window); assert(!unsetenv("VOODOO2_FILE"));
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
    assert(argc == 2);
    builtin_detection();
    FILE *f = fopen(argv[1], "rb"); assert(f);
    char text[32768]; size_t bytes = fread(text, 1, sizeof(text), f); assert(bytes && bytes < sizeof(text)); fclose(f);
    transactions(text, bytes);
    production(text, bytes, argv[1]);
    return 0;
}
