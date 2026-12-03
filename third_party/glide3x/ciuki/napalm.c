/* CiukiOS authority adapter for Glide's original VSA-100 routines.
 * Register programming is in napalm_upstream.c. SPDX-License-Identifier: MIT */
#include "napalm_platform.h"
struct np_context *tdfx_napalm_current;
static bool context_begin(struct np_context *c)
{
    struct np_context *expected = 0;
    return __atomic_compare_exchange_n(&tdfx_napalm_current, &expected, c, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}
static void context_end(void) { __atomic_store_n(&tdfx_napalm_current, 0, __ATOMIC_RELEASE); }

static bool io_valid(const struct tdfx_napalm_io *io)
{
    return io && io->config_read && io->config_write && io->read && io->write &&
        io->port_read && io->port_write && io->now;
}
uint32_t tdfx_napalm_read(unsigned chip, unsigned offset, bool config)
{
    struct np_context *c = tdfx_napalm_current;
    uint32_t v = UINT32_MAX;
    if (c->error) return v;
    if (chip >= c->chips || offset > 252u || (offset & 3u)) { c->error = -22; return v; }
    int e = config ? c->io->config_read(c->io->ctx, chip, offset, &v) : c->io->read(c->io->ctx, chip, offset, &v);
    if (e || v == UINT32_MAX) c->error = e ? e : -5;
    return v;
}
void tdfx_napalm_write(unsigned chip, unsigned offset, uint32_t v, bool config)
{
    struct np_context *c = tdfx_napalm_current;
    if (c->error) return;
    if (chip >= c->chips || offset > 252u || (offset & 3u)) { c->error = -22; return; }
    int e = config ? c->io->config_write(c->io->ctx, chip, offset, v) : c->io->write(c->io->ctx, chip, offset, v);
    if (e) c->error = e;
}
uint32_t tdfx_napalm_port_read(unsigned chip, unsigned offset, unsigned width)
{
    struct np_context *c = tdfx_napalm_current;
    uint32_t v = UINT32_MAX;
    if (!c->error) {
        if (chip >= c->chips || offset > 255u) c->error = -22;
        else c->error = c->io->port_read(c->io->ctx, chip, offset, width, &v);
    }
    return v;
}
void tdfx_napalm_port_write(unsigned chip, unsigned offset, unsigned width, uint32_t v)
{
    struct np_context *c = tdfx_napalm_current;
    if (!c->error) {
        if (chip >= c->chips || offset > 255u || (width != 8 && width != 16)) c->error = -22;
        else c->error = c->io->port_write(c->io->ctx, chip, offset, width, v);
    }
}
void tdfx_napalm_room(unsigned chip)
{
    struct np_context *c = tdfx_napalm_current;
    if (c->error) return;
    uint64_t start = c->io->now(c->io->ctx), previous = start;
    for (unsigned n = 0; n < 1000000u && !c->error; n++) {
        uint32_t status = tdfx_napalm_read(chip, 0, false);
        if (status != UINT32_MAX && (status & 31u)) return;
        uint64_t now = c->io->now(c->io->ctx);
        if (now < previous || now - start > 200000u) { c->error = -110; return; }
        previous = now;
    }
    if (!c->error) c->error = -110;
}
void tdfx_napalm_render_write(uint32_t v)
{
    struct np_context *c = tdfx_napalm_current;
    for (unsigned i = 0; i < c->chips && !c->error; i++) if (c->selected & (1u << i)) {
        tdfx_napalm_room(i);
        if (!c->error) c->error = c->io->write(c->io->ctx, i, 0x200000u + offsetof(SstRegs, sliCtrl), v);
    }
}
static hwcBoardInfo board(unsigned chips)
{
    hwcBoardInfo b = {0};
    for (unsigned i = 1; i < chips; i++) b.regInfo.slaveIOBase[i-1] = b.regInfo.slaveIOPortBase[i-1] = i;
    b.pciInfo.pciBaseAddr[0] = tdfx_napalm_read(0, 0x10, true);
    b.pciInfo.pciBaseAddr[1] = tdfx_napalm_read(0, 0x14, true);
    return b;
}
int tdfx_port_napalm_map(const struct tdfx_napalm_io *io, unsigned chips)
{
    if (!io_valid(io) || !io->reserve || (chips != 2 && chips != 4)) return -22;
    struct np_context c = {.io = io, .chips = chips};
    if (!context_begin(&c)) return -16;
    hwcBoardInfo b = board(chips);
    uint32_t decode = tdfx_napalm_read(0, 0x48, true), io_base = tdfx_napalm_read(0, 0x18, true);
    static const uint32_t sizes[16] = {128u<<20, 256u<<20, 512u<<20, 1024u<<20, 64u<<20, 32u<<20,
                                      16u<<20, 8u<<20, 4u<<20};
    uint32_t fb_size = sizes[(decode & SST_PCI_MEMBASE1_DECODE) >> SST_PCI_MEMBASE1_DECODE_SHIFT];
    if ((decode & SST_PCI_MEMBASE0_DECODE) != SST_PCI_MEMBASE0_DECODE_32MB) fb_size = 64u << 20;
    uint64_t regs_end = (uint64_t)(b.pciInfo.pciBaseAddr[0] & ~15u) + (uint64_t)chips * (32u << 20);
    uint64_t fb_end = (uint64_t)(b.pciInfo.pciBaseAddr[1] & ~15u) + 2ull * fb_size;
    if (!c.error && (!fb_size || regs_end > UINT32_MAX || fb_end > UINT32_MAX)) c.error = -22;
    if (!c.error) c.error = io->reserve(io->ctx, chips, b.pciInfo.pciBaseAddr[0] & ~15u,
        b.pciInfo.pciBaseAddr[1] & ~15u, (b.pciInfo.pciBaseAddr[1] & ~15u) + fb_size, io_base & ~15u);
    for (unsigned i = 1; i < chips && !c.error; i++) mapSlavePhysical(&b, i);
    context_end();
    return c.error;
}
int tdfx_port_napalm_mode(const struct tdfx_napalm_io *io, const struct tdfx_napalm_mode *m)
{
    if (!io_valid(io) || !m || (m->chips != 1 && m->chips != 2 && m->chips != 4) ||
        (m->bpp != 15 && m->bpp != 16 && m->bpp != 32) || m->band_height < 2 || m->band_height > 128 ||
        (m->band_height & (m->band_height-1)) || m->aa_sample_high > 2 ||
        (m->aa && (m->aa_color >= m->memory_bytes || m->aa_depth >= m->aa_depth_end ||
                    m->aa_depth_end > m->memory_bytes))) return -22;
    /* hwcSetSLIAAMode has an explicit mux branch for each supported mode.
     * Reject combinations for which upstream has no branch; returning zero
     * after initializing only the slave would be a false success. */
    if (m->sli || m->aa) {
        bool supported = m->chips == 1 ? (!m->sli && m->aa && !m->aa_sample_high) :
            m->chips == 2 ? ((m->sli && (!m->aa || !m->aa_sample_high)) || (!m->sli && m->aa)) :
            ((m->sli && m->aa_sample_high <= 1) || (!m->sli && m->aa && m->aa_sample_high && m->analog));
        if (!supported || (!m->aa && m->aa_sample_high) || (m->chips == 2 && m->aa_sample_high > 1)) return -22;
    }
    struct np_context c = {.io = io, .chips = m->chips};
    if (!context_begin(&c)) return -16;
    hwcBoardInfo b = board(m->chips);
    if (!c.error) hwcSetSLIAAMode(&b, m->sli, m->aa, m->analog, m->band_height, m->memory_bytes,
        m->chips, m->aa_sample_high, m->aa_color, m->aa_depth, m->aa_depth_end, m->bpp);
    context_end();
    return c.error;
}
int tdfx_port_napalm_render(const struct tdfx_napalm_io *io, unsigned chips, unsigned band_log2,
                            unsigned samples, uint32_t fbz_mode, bool enabled)
{
    if (!io_valid(io) || (chips != 2 && chips != 4) || band_log2 < 1 || band_log2 > 5 ||
        (samples != 1 && samples != 2 && samples != 4)) return -22;
    struct np_context c = {.io = io, .chips = chips};
    c.glide.chipCount = chips; c.glide.grPixelSample = samples; c.glide.sliBandHeight = band_log2;
    c.glide.chipmask = (1u << chips)-1; c.glide.state.shadow.fbzMode = fbz_mode;
    if (!context_begin(&c)) return -16;
    if (enabled) _grEnableSliCtrl(); else _grDisableSliCtrl();
    context_end();
    return c.error;
}
