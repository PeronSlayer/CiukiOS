/* SPDX-License-Identifier: MIT
 * The production FIFO transport over independent per-die register/VRAM
 * fixtures. Sources: xf86-video-tdfx 1.5.0 tdfx_priv.c and Glide h5 fifo.c
 * (completion samples every slave read pointer as well as the master).
 * These tests verify transport/ownership, not triangle rasterization. */
#undef NDEBUG
#include "mesa_tdfx_mock.h"

struct die {
    struct chip *chip;
    unsigned writes, stores, barriers;
    uint32_t dead_register;
    bool dead, freeze, reverse, stall, dead_active, ignore_restore;
    unsigned clocks;
};
static struct die dies[4];
static unsigned count;
static bool armed, saw_fault;
static unsigned writes_at_fault, stores_at_fault;
static unsigned total_writes(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < count; i++) n += dies[i].writes;
    return n;
}
static unsigned total_stores(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < count; i++) n += dies[i].stores;
    return n;
}
static void record_fault(void)
{
    if (!saw_fault) { writes_at_fault = total_writes(); stores_at_fault = total_stores(); }
    saw_fault = true;
}
static uint32_t rd(void *ctx, uint32_t reg)
{
    struct die *d = ctx;
    chip_model = d->chip;
    if (d->stall && d->chip->enabled) d->chip->stall = true;
    if ((d->dead || (d->dead_active && d->chip->enabled)) && reg == d->dead_register) {
        record_fault(); return UINT32_MAX;
    }
    return chip_read(0, reg);
}
static void wr(void *ctx, uint32_t reg, uint32_t value)
{
    struct die *d = ctx;
    chip_model = d->chip;
    d->writes++;
    /* The board must complete every ring before shutting any of them down
     * or restoring any desktop context. */
    if (armed && reg == 0x80024u && !value) {
        for (unsigned i = 0; i < count; i++) {
            struct chip *c = dies[i].chip;
            if (c->enabled) assert(c->consumed == c->top && !c->stall);
        }
    }
    if (!(d->ignore_restore && reg == 0x10 && value == 0x123)) chip_write(0, reg, value);
    if (reg == 0x80024u && (value & 0x100u)) d->clocks = 0;
}
static void store(void *ctx, uint32_t at, uint32_t value)
{
    struct die *d = ctx;
    if (armed) for (unsigned i = 0; i < count; i++) assert(dies[i].chip->enabled);
    chip_model = d->chip;
    d->stores++;
    chip_vram_write(0, at, value);
}
static uint64_t tm(void *ctx)
{
    struct die *d = ctx;
    d->clocks++;
    if (d->reverse && d->chip->enabled) {
        if (d->clocks > 1) record_fault();
        return d->clocks == 1 ? 1000 : 999;
    }
    if (d->freeze) { if (d->clocks > TDFX_FIFO_POLL_LIMIT) record_fault(); return 1000; }
    chip_model = d->chip;
    return chip_now(0);
}
static void barrier(void *ctx) { ((struct die *)ctx)->barriers++; }
static void init(unsigned chips, struct tdfx_fifo_submission s[4], struct tdfx_fifo_io io[4],
                  struct tdfx_mesa_config config[4], struct tdfx_fifo_stats stats[4],
                  uint32_t words[4][2])
{
    count = chips;
    armed = saw_fault = false;
    memset(dies, 0, sizeof(dies));
    memset(stats, 0, 4 * sizeof(*stats));
    for (unsigned i = 0; i < chips; i++) {
        dies[i].chip = chip_new();
        io[i] = (struct tdfx_fifo_io){&dies[i], rd, wr, store, 0, tm, barrier};
        config[i] = (struct tdfx_mesa_config){.device = 9, .width = 640, .height = 480, .fifo = 0x200000 + i * 0x20000};
        words[i][0] = 1u | (0x4bu << 3) | (1u << 16); /* original fogColor packet */
        words[i][1] = 0x123450u + i;
        s[i] = (struct tdfx_fifo_submission){&io[i], &config[i], words[i], 2, &stats[i]};
    }
}
static void finish(void) { for (unsigned i = 0; i < count; i++) chip_free(dies[i].chip); }
static void test(unsigned chips)
{
    struct tdfx_fifo_submission s[4]; struct tdfx_fifo_io io[4];
    struct tdfx_mesa_config config[4]; struct tdfx_fifo_stats stats[4]; uint32_t words[4][2];
    init(chips, s, io, config, stats, words);
    armed = true;
    assert(!tdfx_fifo_submit_group(s, chips));
    for (unsigned i = 0; i < chips; i++) {
        assert(dies[i].chip->fbi[0x4b] == words[i][1]);
        assert(stats[i].chunks == 1 && stats[i].words == 2 && dies[i].barriers == 1);
        chip_assert_restored(dies[i].chip);
    }
    finish();
    if (chips > 1) {
        init(chips, s, io, config, stats, words);
        io[1] = io[0]; /* distinct records, same physical aperture authority */
        assert(tdfx_fifo_submit_group(s, chips) == -22 && !total_writes() && !total_stores());
        finish();
    }
    for (unsigned failed_chip = 0; failed_chip < chips; failed_chip++) {
        /* A malformed late member, an owned FIFO1, or an inaccessible
         * saved register on any die must cause zero writes on all dies. */
        for (unsigned kind = 0; kind < 3; kind++) {
            init(chips, s, io, config, stats, words);
            if (!kind) words[failed_chip][0] = 7;
            if (kind == 1) dies[failed_chip].chip->mmio[0x80054u/4] = 0x100u;
            if (kind == 2) { dies[failed_chip].dead = true; dies[failed_chip].dead_register = 0x100064; }
            assert(tdfx_fifo_submit_group(s, chips) == (!kind ? -22 : kind == 1 ? -16 : -5));
            assert(!total_writes() && !total_stores());
            finish();
        }
        /* An initialized but stuck die retains every installed FIFO and
         * prevents shutdown/restore even when all other dies completed. */
        for (unsigned clock = 0; clock < 3; clock++) {
            init(chips, s, io, config, stats, words);
            dies[failed_chip].stall = true;
            dies[failed_chip].freeze = clock == 1;
            dies[failed_chip].reverse = clock == 2;
            armed = true;
            assert(tdfx_fifo_submit_group(s, chips) == -110);
            for (unsigned i = 0; i < chips; i++) {
                assert(dies[i].chip->enabled);
                assert(dies[i].chip->mmio[0x10/4] != 0x123u);
            }
            if (clock == 2) {
                assert(saw_fault && total_writes() == writes_at_fault && total_stores() == stores_at_fault);
            }
            unsigned before = total_writes(), stores = total_stores();
            assert(tdfx_fifo_submit_group(s, chips) == -16);
            assert(total_writes() == before && total_stores() == stores);
            finish();
        }
        init(chips, s, io, config, stats, words);
        dies[failed_chip].dead_active = true; dies[failed_chip].dead_register = 0x8002c;
        assert(tdfx_fifo_submit_group(s, chips) == -5 && saw_fault);
        assert(total_writes() == writes_at_fault && total_stores() == stores_at_fault);
        for (unsigned i = 0; i < chips; i++) assert(dies[i].chip->enabled);
        finish();
        init(chips, s, io, config, stats, words);
        dies[failed_chip].ignore_restore = true;
        assert(tdfx_fifo_submit_group(s, chips) == -5); /* failed readback is not a successful handback */
        for (unsigned i = 0; i < chips; i++) assert(!dies[i].chip->enabled);
        finish();
    }
    /* The grammar check covers an invalid tail after more than one ring.
     * It cannot execute the valid prefix of a rejected stream. */
    init(chips, s, io, config, stats, words);
    uint32_t n = CM_TDFX_FIFO_BYTES / 4u + 1u;
    uint32_t *large = calloc(n, sizeof(*large)); assert(large);
    large[n-1] = 7;
    s[chips-1].words = large; s[chips-1].count = n;
    assert(tdfx_fifo_submit_group(s, chips) == -22 && !total_writes() && !total_stores());
    free(large); finish();
    init(chips, s, io, config, stats, words);
    uint32_t height = config[chips-1].height, fifo = config[chips-1].fifo;
    for (unsigned invalid = 0; invalid < 5; invalid++) {
        config[chips-1].height = invalid == 0 ? 0 : invalid == 1 ? 4097 : height;
        config[chips-1].fifo = invalid == 2 ? 0 : invalid == 3 ? fifo+1 : invalid == 4 ? 0xfffff000u : fifo;
        assert(tdfx_fifo_submit_group(s, chips) == -22 && !total_writes() && !total_stores());
    }
    finish();
    init(chips, s, io, config, stats, words);
    n = CM_TDFX_FIFO_BYTES / 4u - 4u - 8u + 1u;
    large = calloc(n, sizeof(*large)); assert(large);
    large[0] = 1u | (0x4bu << 3) | ((n-1) << 16); /* one packet larger than the usable ring */
    s[chips-1].words = large; s[chips-1].count = n;
    assert(tdfx_fifo_submit_group(s, chips) == -22 && !total_writes() && !total_stores());
    free(large); finish();
    /* Different valid stream lengths require independent cursors/chunks. */
    init(chips, s, io, config, stats, words);
    n = CM_TDFX_FIFO_BYTES / 4u + 2u;
    large = calloc(n, sizeof(*large)); assert(large);
    large[n-2] = words[0][0]; large[n-1] = 0xabcdef;
    s[0].words = large; s[0].count = n;
    assert(!tdfx_fifo_submit_group(s, chips));
    assert(stats[0].chunks == 2 && stats[0].words == n && dies[0].chip->fbi[0x4b] == 0xabcdef);
    for (unsigned i = 0; i < chips; i++) chip_assert_restored(dies[i].chip);
    free(large); finish();
}
int main(void)
{
    test(1); test(2); test(4);
    assert(tdfx_fifo_submit_group(0, 2) == -22);
    puts("tdfx FIFO group: per-die streams, all-die completion, retained rings, FIFO1, dead save, preflight, unequal chunking PASS");
    return 0;
}
