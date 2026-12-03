/* SPDX-License-Identifier: MIT
 * The production FIFO transport over the h5/DDX register fixture. The
 * InstallFifo/NOP/shutdown order is xf86-video-tdfx 1.5.0 tdfx_priv.c;
 * a failed completion must retain that FIFO, never manufacture idle. */
#undef NDEBUG
#include "mesa_tdfx_mock.h"

enum clock_fault { RUNNING, FROZEN, REVERSED };
static enum clock_fault clock_fault;
static unsigned reads, writes, stores, clock_reads;
static bool no_slots, dead_bus, failed;
static unsigned writes_at_failure, stores_at_failure;

static void failure(void)
{
    if (!failed) { writes_at_failure = writes; stores_at_failure = stores; }
    failed = true;
}
static uint32_t read_reg(void *ctx, uint32_t reg)
{
    reads++;
    if (reg == 0 && no_slots) return 1u << 9; /* no free PCI entries */
    if (reg == 0 && chip_model->stall) return (1u << 9) | 31u; /* command engine stuck, PCI FIFO free */
    if (dead_bus && chip_model->enabled && reg == 0x8002cu) {
        failure();
        return UINT32_MAX;
    }
    return chip_read(ctx, reg);
}
static void write_reg(void *ctx, uint32_t reg, uint32_t value)
{
    writes++;
    chip_write(ctx, reg, value);
}
static void write_vram(void *ctx, uint32_t at, uint32_t value)
{
    stores++;
    chip_vram_write(ctx, at, value);
}
static uint64_t now(void *ctx)
{
    (void)ctx;
    if (!no_slots && !chip_model->enabled) return 1000;
    clock_reads++;
    if (clock_fault == FROZEN) {
        if (clock_reads > TDFX_FIFO_POLL_LIMIT) failure();
        return 1000;
    }
    if (clock_fault == REVERSED) {
        if (clock_reads > 1) failure();
        return clock_reads == 1 ? 1000 : 999;
    }
    return chip_now(ctx);
}
static const struct tdfx_fifo_io io = {
    0, read_reg, write_reg, write_vram, chip_vram_read, now, chip_barrier
};

static void run(enum clock_fault clock, bool slots, bool bus)
{
    struct chip *chip = chip_new();
    const struct tdfx_mesa_config config = {.device = 5, .width = 640, .height = 480, .fifo = 0x200000};
    struct tdfx_fifo_stats stats = {0};
    /* Packet 1: fogColor, no drawing. Same grammar as Glide's state upload. */
    const uint32_t words[] = {1u | (0x4bu << 3) | (1u << 16), 0x123456u};
    clock_fault = clock; no_slots = slots; dead_bus = bus;
    reads = writes = stores = clock_reads = 0;
    failed = false;
    chip->stall = !slots;
    int error = tdfx_fifo_submit(&io, &config, words, 2, &stats);
    assert(error == (bus ? -5 : -110));
    if (clock != RUNNING || bus) {
        assert(failed);
        assert(writes == writes_at_failure && stores == stores_at_failure);
    }
    /* Each drain poll has two stable read-pointer reads, depth and status.
     * The PCI-room wait has one read per iteration. */
    assert(reads <= 4u * TDFX_FIFO_POLL_LIMIT + 64u);
    if (slots) {
        assert(!writes && !stores && !chip->enabled && !stats.chunks);
    } else {
        assert(chip->enabled && (chip->mmio[0x80024u / 4] & (1u << 8)));
        assert(stats.chunks == 1 && stats.words == 2);
        unsigned old_writes = writes, old_stores = stores;
        /* Retained hardware ownership refuses another submit before writes. */
        assert(tdfx_fifo_submit(&io, &config, words, 2, &stats) == -16);
        assert(writes == old_writes && stores == old_stores);
    }
    chip_free(chip);
}

int main(void)
{
    for (unsigned clock = RUNNING; clock <= REVERSED; clock++) {
        run((enum clock_fault)clock, true, false);
        run((enum clock_fault)clock, false, false);
    }
    run(RUNNING, false, true);
    puts("tdfx FIFO: PCI room/drain deadlines, frozen/reversed clocks, dead MMIO, retained ring, no post-fault writes PASS");
    return 0;
}
