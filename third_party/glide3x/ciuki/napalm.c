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
void tdfx_napalm_render_write(unsigned offset, uint32_t v)
{
    struct np_context *c = tdfx_napalm_current;
    for (unsigned i = 0; i < c->chips && !c->error; i++) if (c->selected & (1u << i)) {
        if (offset == offsetof(SstRegs, sliCtrl) && c->render_masks) { c->render_masks[i] = v; continue; }
        if (offset == offsetof(SstRegs, aaCtrl) && c->aa_controls) { c->aa_controls[i] = v; continue; }
        if (offset != offsetof(SstRegs, sliCtrl)) { c->error = -22; break; }
        tdfx_napalm_room(i);
        if (!c->error) c->error = c->io->write(c->io->ctx, i, 0x200000u + offsetof(SstRegs, sliCtrl), v);
    }
}
uint32_t tdfx_napalm_jitter(const char *name, uint32_t value)
{
    struct np_context *c = tdfx_napalm_current;
    const struct tdfx_napalm_aa_request *r = c->aa_request;
    if (!c->error && r->jitter) value = r->jitter(r->ctx, name, value);
    if (value > 127u) { c->error = -22; return 0; }
    return value;
}
int tdfx_port_napalm_aa_plan(const struct tdfx_napalm_aa_request *r, struct tdfx_napalm_aa_plan *out)
{
    if (!r || !out || (r->chips != 1 && r->chips != 2 && r->chips != 4) || r->band_log2 > 5 ||
        (r->samples != 1 && r->samples != 2 && r->samples != 4 && r->samples != 8) ||
        r->samples > 2u*r->chips) return -22;
    struct tdfx_napalm_aa_plan p = {0};
    struct np_context c = {.chips = r->chips, .render_masks = p.sli, .aa_controls = p.aa, .aa_request = r};
    c.glide.chipCount = r->chips; c.glide.grPixelSample = r->samples;
    c.glide.sliBandHeight = r->band_log2; c.glide.chipmask = (1u << r->chips)-1;
    c.glide.state.shadow.fbzMode = r->fbz_mode;
    c.environment.forceOldAA = r->force_old;
    if (!context_begin(&c)) return -16;
    if (!tdfx_napalm_up_aa_configure() && !c.error) c.error = -22;
    if (!c.error) {
        p.sli_count = c.glide.sliCount; p.samples_per_chip = c.glide.grSamplesPerChip;
        p.sample_offset_index = c.glide.sampleOffsetIndex; p.secondary = c.glide.enableSecondaryBuffer;
        /* This is the exact grSstWinOpen dispatch after buffer setup. */
        if (r->samples > 1) _grAAOffsetValue(c.environment.aaXOffset[p.sample_offset_index],
            c.environment.aaYOffset[p.sample_offset_index], 0, r->chips-1, FXTRUE, p.secondary);
        if (p.sli_count > 1) _grEnableSliCtrl();
    }
    context_end();
    if (!c.error) *out = p;
    return c.error;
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
static bool mode_valid(const struct tdfx_napalm_mode *m)
{
    if (!m || (m->chips != 1 && m->chips != 2 && m->chips != 4) ||
        (m->bpp != 15 && m->bpp != 16 && m->bpp != 32) || m->band_height < 2 || m->band_height > 128 ||
        (m->band_height & (m->band_height-1)) || m->aa_sample_high > 2 ||
        (m->aa && (m->aa_color >= m->memory_bytes || m->aa_depth >= m->aa_depth_end ||
                    m->aa_depth_end > m->memory_bytes))) return false;
    /* hwcSetSLIAAMode has an explicit mux branch for each supported mode.
     * Reject combinations for which upstream has no branch; returning zero
     * after initializing only the slave would be a false success. */
    if (m->sli || m->aa) {
        bool supported = m->chips == 1 ? (!m->sli && m->aa && !m->aa_sample_high) :
            m->chips == 2 ? ((m->sli && (!m->aa || !m->aa_sample_high)) || (!m->sli && m->aa)) :
            ((m->sli && m->aa_sample_high <= 1) || (!m->sli && m->aa && m->aa_sample_high && m->analog));
        if (!supported || (!m->aa && m->aa_sample_high) || (m->chips == 2 && m->aa_sample_high > 1)) return false;
    }
    return true;
}
int tdfx_port_napalm_mode(const struct tdfx_napalm_io *io, const struct tdfx_napalm_mode *m)
{
    if (!io_valid(io) || !mode_valid(m)) return -22;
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
    if (!io_valid(io) || (chips != 2 && chips != 4) || band_log2 > 5 ||
        (samples != 1 && samples != 2 && samples != 4)) return -22;
    struct np_context c = {.io = io, .chips = chips};
    c.glide.chipCount = chips; c.glide.grPixelSample = samples; c.glide.sliBandHeight = band_log2;
    c.glide.chipmask = (1u << chips)-1; c.glide.state.shadow.fbzMode = fbz_mode;
    if (!context_begin(&c)) return -16;
    if (enabled) _grEnableSliCtrl(); else _grDisableSliCtrl();
    context_end();
    return c.error;
}
int tdfx_port_napalm_masks(unsigned chips, unsigned band_log2, uint32_t fbz, uint32_t masks[4])
{
    if ((chips != 2 && chips != 4) || band_log2 > 5 || !masks) return -22;
    struct np_context c = {.chips = chips, .render_masks = masks};
    c.glide.chipCount = chips; c.glide.grPixelSample = 1; c.glide.sliBandHeight = band_log2;
    c.glide.chipmask = (1u << chips)-1; c.glide.state.shadow.fbzMode = fbz;
    if (!context_begin(&c)) return -16;
    _grEnableSliCtrl();
    context_end();
    return c.error;
}

void *tdfx_napalm_zero(void *p, int value, size_t bytes)
{
    unsigned char *b = p;
    for (size_t i = 0; i < bytes; i++) b[i] = (unsigned char)value;
    return p;
}
uint32_t tdfx_napalm_lfb_read(uintptr_t at, unsigned bytes)
{
    struct np_context *c = tdfx_napalm_current;
    uint32_t value = 0;
    if (!c->error) {
        if ((!c->readback_io && !c->gather && !c->sample_gather) || at > UINT32_MAX ||
            (bytes != 2 && bytes != 4) || (at & (bytes-1))) c->error = -22;
        else if (c->sample_gather) c->error = c->sample_gather->read(c->sample_gather->ctx,
            c->selected, c->sample, (uint32_t)at, bytes, &value);
        else if (c->gather) c->error = c->gather->read(c->gather->ctx, c->selected, (uint32_t)at, bytes, &value);
        else c->error = c->readback_io->read_lfb(c->readback_io->ctx, (uint32_t)at, bytes, &value);
    }
    return value;
}
int tdfx_port_napalm_gather(const struct tdfx_napalm_gather *g, uint16_t *out, size_t bytes)
{
    if (!g || !g->read || !out || (g->chips != 2 && g->chips != 4) ||
        (unsigned)g->format > TDFX_NAPALM_8888 || !g->width || !g->height || !g->read_width || !g->read_height ||
        g->x >= g->width || g->y >= g->height || g->read_width > g->width-g->x ||
        g->read_height > g->height-g->y || (uint64_t)g->read_width*g->read_height > bytes/8u ||
        (uint64_t)g->width*g->height > UINT32_MAX/4u) return -22;
    struct np_context c = {.chips = g->chips, .gather = g};
    if (!context_begin(&c)) return -16;
    tdfx_napalm_zero(out, 0, (size_t)g->read_width*g->read_height*8u);
    hwcBoardInfo b = {0};
    unsigned cpp = g->format == TDFX_NAPALM_8888 ? 4u : 2u;
    for (unsigned chip = 0; chip < g->chips && !c.error; chip++) {
        c.selected = chip;
        if (g->format == TDFX_NAPALM_565)
            tdfx_napalm_up_read565(&b, 0, g->x, g->y, g->read_width, g->read_height,
                g->width*cpp, out, g->chips-1, chip);
        else if (g->format == TDFX_NAPALM_1555)
            tdfx_napalm_up_read1555(&b, 0, g->x, g->y, g->read_width, g->read_height,
                g->width*cpp, out, g->chips-1, chip);
        else tdfx_napalm_up_read8888(&b, 0, g->x, g->y, g->read_width, g->read_height,
                g->width*cpp, out, g->chips-1, chip);
    }
    context_end();
    return c.error;
}
int tdfx_port_napalm_gather_samples(const struct tdfx_napalm_sample_gather *g, uint16_t *out, size_t bytes,
                                   unsigned *shift)
{
    if (!g || !out || !shift || !g->read || ((uintptr_t)out & 1u) ||
        g->format > TDFX_NAPALM_8888 || !g->width || !g->height || !g->read_width || !g->read_height ||
        g->x > g->width || g->read_width > g->width-g->x || g->y > g->height ||
        g->read_height > g->height-g->y || (uint64_t)g->read_width*g->read_height > bytes/8u ||
        (uint64_t)g->width*g->height > UINT32_MAX/4u) return -22;
    struct tdfx_napalm_aa_plan p;
    int e = tdfx_port_napalm_aa_plan(&g->aa, &p);
    if (e) return e;
    /* Compare masks repeat every 256 rows. Count actual contributors,
     * including both buffers, before publishing any output or reading.
     * This exposes upstream's four-chip forceOldAA inconsistency. */
    for (unsigned row = 0; row < g->read_height && row < 256; row++) {
        unsigned y = g->y+row, contributors = 0;
        for (unsigned chip = 0; chip < g->aa.chips; chip++)
            if ((y & (p.sli[chip]&255u)) == ((p.sli[chip] >> 8)&255u))
                contributors += p.samples_per_chip;
        if (contributors != g->aa.samples) return -22;
    }
    struct np_context c = {.chips = g->aa.chips, .sample_gather = g};
    if (!context_begin(&c)) return -16;
    tdfx_napalm_zero(out, 0, (size_t)g->read_width*g->read_height*8u);
    hwcBoardInfo b = {0};
    unsigned cpp = g->format == TDFX_NAPALM_8888 ? 4u : 2u;
    for (unsigned chip = 0; chip < g->aa.chips && !c.error; chip++) {
        c.selected = chip;
        for (unsigned sample = 0; sample < p.samples_per_chip && !c.error; sample++) {
            c.sample = sample;
            unsigned mask = p.sli[chip]&255u, compare = (p.sli[chip] >> 8)&255u;
            if (g->format == TDFX_NAPALM_565)
                tdfx_napalm_up_read565(&b, 0, g->x, g->y, g->read_width, g->read_height,
                    g->width*cpp, out, mask, compare);
            else if (g->format == TDFX_NAPALM_1555)
                tdfx_napalm_up_read1555(&b, 0, g->x, g->y, g->read_width, g->read_height,
                    g->width*cpp, out, mask, compare);
            else tdfx_napalm_up_read8888(&b, 0, g->x, g->y, g->read_width, g->read_height,
                g->width*cpp, out, mask, compare);
        }
    }
    context_end();
    if (!c.error) *shift = g->aa.samples == 8 ? 3 : g->aa.samples == 4 ? 2 : g->aa.samples == 2 ? 1 : 0;
    return c.error;
}
static const unsigned readback_config[] = {0x14, 0x40, 0x48, 0x8c, 0x94, 0x90};
/* Independent restoration: the original routine stops issuing accesses
 * after its first error. A new latch is needed to attempt rollback, never
 * to resume its interrupted read. Restore decode first, then snooping.
 * Read back every control, including on an otherwise successful read. */
static int readback_restore(struct np_context *c, uint32_t saved[4][7])
{
    int error = 0;
    c->error = 0;
    for (unsigned chip = 0; chip < c->chips; chip++) {
        /* Disarm address snooping while BARs return to their owners. */
        uint32_t init = saved[chip][1];
        uint32_t isolated = (init & ~((SST_ADDRESS_SNOOP_ENABLE | SST_MEMBASE0_SNOOP_ENABLE |
            SST_MEMBASE1_SNOOP_ENABLE | SST_ADDRESS_SNOOP_SLAVE) << 8)) | (SST_ENABLE_BASE_ADDR_WRITES << 8);
        int e = c->io->config_write(c->io->ctx, chip, 0x40, isolated);
        if (e && !error) error = e;
    }
    for (unsigned chip = 0; chip < c->chips; chip++) {
        int e = c->io->write(c->io->ctx, chip, offsetof(SstIORegs, lfbMemoryConfig), saved[chip][6]);
        if (e && !error) error = e;
        for (unsigned i = 0; i < 6; i++) if (i != 1) {
            e = c->io->config_write(c->io->ctx, chip, readback_config[i], saved[chip][i]);
            if (e && !error) error = e;
        }
    }
    for (unsigned chip = 0; chip < c->chips; chip++) {
        int e = c->io->config_write(c->io->ctx, chip, 0x40, saved[chip][1]);
        if (e && !error) error = e;
        for (unsigned i = 0; i < 7; i++) {
            uint32_t v = UINT32_MAX;
            e = i == 6 ? c->io->read(c->io->ctx, chip, offsetof(SstIORegs, lfbMemoryConfig), &v) :
                c->io->config_read(c->io->ctx, chip, readback_config[i], &v);
            uint32_t mask = i == 0 ? ~15u : i == 1 ? 0x7fffff00u : UINT32_MAX;
            if ((e || (v & mask) != (saved[chip][i] & mask)) && !error) error = e ? e : -5;
        }
    }
    return error;
}
int tdfx_port_napalm_readback(const struct tdfx_napalm_readback_io *io,
    const struct tdfx_napalm_readback *r, uint16_t *result, uint16_t *scratch,
    size_t scratch_bytes, unsigned *shift, bool *restored)
{
    if (restored) *restored = true; /* no programming until preflight ends */
    if (!io || !io_valid(io->registers) || !io->prepare || !io->read_lfb || !r || !result ||
        !scratch || !shift || !restored || (r->chips != 1 && r->chips != 2 && r->chips != 4) ||
        !r->sli_count || r->sli_count > r->chips || (r->sli_count & (r->sli_count-1)) ||
        (r->samples != 1 && r->samples != 2 && r->samples != 4 && r->samples != 8) ||
        (unsigned)r->format > TDFX_NAPALM_8888 || !r->width || !r->height ||
        !r->read_width || !r->read_height || r->x >= r->width || r->y >= r->height ||
        r->read_width > r->width-r->x || r->read_height > r->height-r->y ||
        !r->tile_stride || r->tile_stride > 127 || (r->color & 4095u) ||
        (r->second_buffer && (r->color_second & 4095u)) ||
        r->lfb_stride < 1024 || r->lfb_stride > 16384 || (r->lfb_stride & (r->lfb_stride-1)) ||
        !r->temporary_bar || (r->temporary_bar & 15u) || !r->memory_bytes) return -22;
    unsigned cpp = r->format == TDFX_NAPALM_8888 ? 4u : 2u;
    uint64_t pixels = (uint64_t)r->read_width * r->read_height;
    if (pixels > SIZE_MAX/8u) return -22;
    size_t bytes = (size_t)pixels * 8u;
    uintptr_t out = (uintptr_t)result, work = (uintptr_t)scratch;
    if (scratch_bytes < bytes || bytes > UINTPTR_MAX-out || bytes > UINTPTR_MAX-work ||
        (out < work+bytes && work < out+bytes) || (out & 1u) || (work & 1u) ||
        (uint64_t)r->width * cpp > r->tile_stride * 128u || (uint64_t)r->width * cpp > r->lfb_stride) return -22;
    struct np_context c = {.io = io->registers, .chips = r->chips, .readback_io = io,
        .temporary_bar = r->temporary_bar};
    static const uint32_t format[] = {SST_OVERLAY_PIXEL_RGB565U, SST_OVERLAY_PIXEL_RGB1555U, SST_OVERLAY_PIXEL_RGB32U};
    c.readback_format = format[r->format];
    for (unsigned stride = r->lfb_stride; stride > 1024; stride >>= 1)
        c.readback_stride_bits += 1u << SST_RAW_LFB_ADDR_STRIDE_SHIFT;
    if (!context_begin(&c)) return -16;
    int error = io->prepare(io->ctx, r);
    uint32_t saved[4][7];
    for (unsigned chip = 0; !error && chip < r->chips; chip++) {
        for (unsigned i = 0; !error && i < 7; i++) {
            uint32_t v = i == 6 ? tdfx_napalm_read(chip, offsetof(SstIORegs, lfbMemoryConfig), false) :
                tdfx_napalm_read(chip, readback_config[i], true);
            error = c.error;
            saved[chip][i] = v;
        }
    }
    if (!error && (saved[0][0] & ~15u) == r->temporary_bar) error = -22;
    /* A claimed sample count must equal the actual read contributors on
     * every row. Otherwise the source's final shift would silently return
     * a dark, doubled or incomplete frame. This is containment preflight,
     * not a second render-mask encoder. */
    uint64_t rows[4] = {0};
    unsigned count = r->samples == 1 && r->sli_count == 1 ? 1u : r->chips;
    /* Render/compare masks have eight bits, so prove one full period and
     * count repeated periods arithmetically. Packed SLI rows, rather than
     * a full-height buffer per chip, define the actual physical extent. */
    for (unsigned y = 0; !error && y < 256u && y < r->height; y++) {
        unsigned contributors = 0;
        for (unsigned chip = 0; chip < count; chip++) {
            uint32_t v = saved[chip][3];
            unsigned mask = v & SST_SLI_LFB_READ_ENABLE ?
                (v & SST_SLI_LFB_RENDERMASK) >> SST_SLI_LFB_RENDERMASK_SHIFT : 0;
            unsigned compare = v & SST_SLI_LFB_READ_ENABLE ?
                (v & SST_SLI_LFB_COMPAREMASK) >> SST_SLI_LFB_COMPAREMASK_SHIFT : 0;
            if ((y & mask) == compare) {
                contributors += r->second_buffer ? 2u : 1u;
                rows[chip] += r->height/256u + (y < r->height%256u);
            }
        }
        if (contributors != r->samples) error = -22;
    }
    for (unsigned chip = 0; !error && chip < count; chip++) {
        uint64_t payload = r->tile_stride * ((rows[chip]+31u)/32u) * 4096u;
        uint32_t last = r->second_buffer && r->color_second > r->color ? r->color_second : r->color;
        if ((uint64_t)last + rows[chip] * r->lfb_stride > UINT32_MAX ||
            (uint64_t)r->color + payload > r->memory_bytes ||
            (r->second_buffer && ((uint64_t)r->color_second + payload > r->memory_bytes ||
             ((uint64_t)r->color < (uint64_t)r->color_second + payload &&
              (uint64_t)r->color_second < (uint64_t)r->color + payload)))) error = -22;
    }
    if (!error) {
        hwcBoardInfo b = {0};
        b.pciInfo.numChips = r->chips;
        b.h3nwaySli = r->sli_count; b.h3pixelSample = r->samples; b.h3pixelSize = cpp;
        b.buffInfo.colBuffStart0[0] = b.buffInfo.lfbBuffAddr0[0] = r->color;
        b.buffInfo.colBuffStart1[0] = r->color_second;
        b.buffInfo.bufStrideInTiles = r->tile_stride; b.buffInfo.bufLfbStride = r->lfb_stride;
        b.buffInfo.enable2ndbuffer = r->second_buffer;
        *restored = false;
        unsigned value = hwcAAReadRegion16(&b, 0, r->x, r->y, r->read_width, r->read_height, scratch);
        error = c.error;
        int rollback = readback_restore(&c, saved);
        *restored = !rollback;
        if (!error) error = rollback;
        if (!error) {
            for (size_t i = 0; i < bytes/2; i++) result[i] = scratch[i];
            *shift = value;
        }
    }
    context_end();
    return error;
}

/* lin_mode.c hwcSetSLIAAMode touches exactly these readable controls.
 * dramCommand/dramData are commands, not state; the source initializes the
 * slave's DRAM and the original timings below are restored on handback. */
#define CONFIG_OFFSET(name) ((unsigned)offsetof(SstPCIConfigRegs, name))
static const unsigned state_config[] = {
    CONFIG_OFFSET(status_command), CONFIG_OFFSET(cfgInitEnable_FabID), CONFIG_OFFSET(cfgPciDecode),
    CONFIG_OFFSET(cfgVideoCtrl0), CONFIG_OFFSET(cfgVideoCtrl1), CONFIG_OFFSET(cfgVideoCtrl2),
    CONFIG_OFFSET(cfgSliLfbCtrl), CONFIG_OFFSET(cfgAADepthBufferAperture), CONFIG_OFFSET(cfgAALfbCtrl),
    CONFIG_OFFSET(cfgSliAAMisc)
};
#undef CONFIG_OFFSET
/* Standard VGA CRTC plus the two VSA extension registers setVideoModeSlave
 * writes. Reserved indices are never written during restoration. */
static bool state_crtc(unsigned index) { return index <= 0x18 || index == 0x1a || index == 0x1b; }
#define IO_OFFSET(name) ((unsigned)offsetof(SstIORegs, name))
static const unsigned state_registers[] = {
    IO_OFFSET(pciInit0), IO_OFFSET(lfbMemoryConfig), IO_OFFSET(miscInit0), IO_OFFSET(miscInit1),
    IO_OFFSET(dramInit0), IO_OFFSET(dramInit1), IO_OFFSET(tmuGbeInit), IO_OFFSET(vgaInit0), IO_OFFSET(vgaInit1),
    IO_OFFSET(pllCtrl0), IO_OFFSET(pllCtrl1), IO_OFFSET(dacMode), IO_OFFSET(vidMaxRGBDelta), IO_OFFSET(vidProcCfg),
    IO_OFFSET(vidScreenSize), IO_OFFSET(vidOverlayStartCoords), IO_OFFSET(vidOverlayEndScreenCoord),
    IO_OFFSET(vidOverlayDudx), IO_OFFSET(vidOverlayDudxOffsetSrcWidth), IO_OFFSET(vidDesktopOverlayStride),
    IO_OFFSET(vidDesktopStartAddr), IO_OFFSET(vidOverlayDvdy),
    0x200000u + offsetof(SstRegs, sliCtrl), 0x200000u + offsetof(SstRegs, aaCtrl),
    0x200000u + offsetof(SstRegs, chipMask)
};
#undef IO_OFFSET
typedef char state_config_count[sizeof(state_config)/sizeof(*state_config) == TDFX_NAPALM_CONFIG_COUNT ? 1 : -1];
typedef char state_register_count[sizeof(state_registers)/sizeof(*state_registers) == TDFX_NAPALM_STATE_REGS ? 1 : -1];
static void keep_error(int *error, int e) { if (!*error && e) *error = e; }
static int state_read(const struct tdfx_napalm_io *io, unsigned chip, unsigned offset, bool config, uint32_t *v)
{
    int e = config ? io->config_read(io->ctx, chip, offset, v) : io->read(io->ctx, chip, offset, v);
    if (e || *v != UINT32_MAX) return e;
    /* chipMask's documented ALL_CHIPS value is all ones. It is not a
     * dead-bus signature when the same owned die's STATUS answers. */
    if (!config && offset == 0x200000u+offsetof(SstRegs, chipMask)) {
        uint32_t status;
        e = io->read(io->ctx, chip, 0, &status);
        return e ? e : status == UINT32_MAX ? -5 : 0;
    }
    return -5;
}
static int state_idle(const struct tdfx_napalm_io *io, unsigned chips)
{
    uint64_t start = io->now(io->ctx), previous = start;
    for (unsigned chip = 0; chip < chips; chip++) {
        unsigned stable = 0;
        for (unsigned n = 0; n < 1000000u; n++) {
            uint32_t status, size0, size1, depth0, depth1;
            int e = state_read(io, chip, 0, false, &status);
            if (!e) e = state_read(io, chip, 0x80024, false, &size0);
            if (!e) e = state_read(io, chip, 0x80054, false, &size1);
            if (!e) e = state_read(io, chip, 0x80044, false, &depth0);
            if (!e) e = state_read(io, chip, 0x80074, false, &depth1);
            if (e) return e;
            /* An enabled ring still belongs to its submitter, even empty. */
            if ((size0 | size1) & 0x100u) return -16;
            if (!(status & (1u << 9)) && !depth0 && !depth1) {
                if (++stable == 3) break;
            } else stable = 0;
            uint64_t now = io->now(io->ctx);
            if (now < previous || now - start > 200000u || n == 999999u) return -110;
            previous = now;
        }
    }
    return 0;
}
int tdfx_port_napalm_idle(const struct tdfx_napalm_io *io, unsigned chips)
{
    if (!io || !io->read || !io->now || (chips != 1 && chips != 2 && chips != 4)) return -22;
    return state_idle(io, chips);
}
/* The BAR2 ports are shared. Enabling one chip without first disabling all
 * others can program two VGA cores at once. PCI STATUS is never written. */
static int state_select(const struct tdfx_napalm_io *io, const struct tdfx_napalm_state *s, unsigned chip)
{
    int e = 0;
    for (unsigned i = 0; i < s->chips; i++)
        keep_error(&e, io->config_write(io->ctx, i, 4, s->config[i][0] & 0xfffeu));
    if (!e) e = io->config_write(io->ctx, chip, 4, (s->config[chip][0] & 0xffffu) | 1u);
    return e;
}
static int state_commands(const struct tdfx_napalm_io *io, const struct tdfx_napalm_state *s)
{
    int e = 0;
    for (unsigned i = 0; i < s->chips; i++)
        keep_error(&e, io->config_write(io->ctx, i, 4, s->config[i][0] & 0xfffeu));
    for (unsigned i = 0; i < s->chips; i++)
        keep_error(&e, io->config_write(io->ctx, i, 4, s->config[i][0] & 0xffffu));
    return e;
}
static int state_port(const struct tdfx_napalm_io *io, unsigned chip, unsigned port, uint8_t *v)
{
    uint32_t value = 0;
    int e = io->port_read(io->ctx, chip, port, 8, &value);
    if (!e) *v = (uint8_t)value;
    return e;
}
static int indexed_read(const struct tdfx_napalm_io *io, unsigned chip, unsigned port,
                        unsigned index, uint8_t *v)
{
    int e = io->port_write(io->ctx, chip, port, 8, index);
    return e ? e : state_port(io, chip, port + 1, v);
}
static int attribute_access(const struct tdfx_napalm_io *io, unsigned chip, unsigned index,
                            uint8_t *value, bool write)
{
    uint8_t ignored;
    int e = state_port(io, chip, 0xda, &ignored); /* reset index/data flip-flop */
    if (!e) e = io->port_write(io->ctx, chip, 0xc0, 8, index);
    if (!e) e = write ? io->port_write(io->ctx, chip, 0xc0, 8, *value) : state_port(io, chip, 0xc1, value);
    return e;
}
static int state_selectors(const struct tdfx_napalm_io *io, const struct tdfx_napalm_state *s, unsigned chip)
{
    int e = 0;
    const uint8_t *v = s->selectors[chip];
    keep_error(&e, io->port_write(io->ctx, chip, 0xd4, 8, v[0]));
    keep_error(&e, io->port_write(io->ctx, chip, 0xc4, 8, v[1]));
    keep_error(&e, io->port_write(io->ctx, chip, 0xce, 8, v[2]));
    uint8_t ignored;
    int reset = state_port(io, chip, 0xda, &ignored);
    keep_error(&e, reset);
    if (!reset) keep_error(&e, io->port_write(io->ctx, chip, 0xc0, 8, v[3]));
    return e;
}
static int state_capture(const struct tdfx_napalm_io *io, struct tdfx_napalm_state *s, bool *restored)
{
    int error = state_idle(io, s->chips);
    if (error) return error;
    for (unsigned chip = 0; chip < s->chips; chip++) {
        for (unsigned i = 0; i < TDFX_NAPALM_CONFIG_COUNT; i++) {
            error = state_read(io, chip, state_config[i], true, &s->config[chip][i]);
            if (error) return error; /* no configuration/selector mutation yet */
        }
        for (unsigned i = 0; i < TDFX_NAPALM_STATE_REGS; i++) {
            error = state_read(io, chip, state_registers[i], false, &s->registers[chip][i]);
            if (error) return error;
        }
    }
    static const unsigned ports[] = {0xd4, 0xc4, 0xce, 0xc0, 0xcc, 0xc3};
    for (unsigned chip = 0; !error && chip < s->chips; chip++) {
        error = state_select(io, s, chip);
        unsigned selectors = 0;
        for (; !error && selectors < sizeof(ports)/sizeof(*ports); selectors++)
            error = state_port(io, chip, ports[selectors], &s->selectors[chip][selectors]);
        /* Selector reads precede index writes. On a read failure there is
         * no selector mutation to undo. */
        if (error) break;
        for (unsigned i = 0; !error && i < 32; i++) if (state_crtc(i))
            error = indexed_read(io, chip, 0xd4, i, &s->crtc[chip][i]);
        for (unsigned i = 0; !error && i < 5; i++) error = indexed_read(io, chip, 0xc4, i, &s->sequencer[chip][i]);
        for (unsigned i = 0; !error && i < 9; i++) error = indexed_read(io, chip, 0xce, i, &s->graphics[chip][i]);
        for (unsigned i = 0; !error && i < 21; i++) error = attribute_access(io, chip, i, &s->attribute[chip][i], false);
        int cleanup = state_selectors(io, s, chip);
        keep_error(&error, cleanup);
        if (cleanup && state_selectors(io, s, chip)) *restored = false;
    }
    int cleanup = state_commands(io, s);
    keep_error(&error, cleanup);
    if (cleanup && state_commands(io, s)) *restored = false;
    if (!error) s->valid = true;
    return error;
}
static int state_vga_verify(const struct tdfx_napalm_io *io, const struct tdfx_napalm_state *s, unsigned chip)
{
    int error = 0;
    uint8_t value;
    for (unsigned i = 0; i < 32; i++) if (state_crtc(i)) {
        int e = indexed_read(io, chip, 0xd4, i, &value);
        keep_error(&error, e ? e : value != s->crtc[chip][i] ? -5 : 0);
    }
    for (unsigned i = 0; i < 5; i++) {
        int e = indexed_read(io, chip, 0xc4, i, &value);
        keep_error(&error, e ? e : value != s->sequencer[chip][i] ? -5 : 0);
    }
    for (unsigned i = 0; i < 9; i++) {
        int e = indexed_read(io, chip, 0xce, i, &value);
        keep_error(&error, e ? e : value != s->graphics[chip][i] ? -5 : 0);
    }
    for (unsigned i = 0; i < 21; i++) {
        int e = attribute_access(io, chip, i, &value, false);
        keep_error(&error, e ? e : value != s->attribute[chip][i] ? -5 : 0);
    }
    static const unsigned ports[] = {0xcc, 0xc3};
    for (unsigned i = 0; i < 2; i++) {
        int e = state_port(io, chip, ports[i], &value);
        keep_error(&error, e ? e : value != s->selectors[chip][4+i] ? -5 : 0);
    }
    keep_error(&error, state_selectors(io, s, chip));
    static const unsigned selectors[] = {0xd4, 0xc4, 0xce, 0xc0};
    for (unsigned i = 0; i < 4; i++) {
        int e = state_port(io, chip, selectors[i], &value);
        keep_error(&error, e ? e : value != s->selectors[chip][i] ? -5 : 0);
    }
    return error;
}
static int state_verify(const struct tdfx_napalm_io *io, const struct tdfx_napalm_state *s)
{
    int error = 0;
    for (unsigned chip = 0; chip < s->chips; chip++) {
        for (unsigned i = 0; i < TDFX_NAPALM_CONFIG_COUNT; i++) {
            uint32_t value = 0, mask = i == 0 ? 0xffffu : i == 1 ? 0xffffff00u : UINT32_MAX;
            int e = state_read(io, chip, state_config[i], true, &value);
            keep_error(&error, e ? e : ((value ^ s->config[chip][i]) & mask) ? -5 : 0);
        }
        for (unsigned i = 0; i < TDFX_NAPALM_STATE_REGS; i++) {
            uint32_t value = 0;
            int e = state_read(io, chip, state_registers[i], false, &value);
            keep_error(&error, e ? e : value != s->registers[chip][i] ? -5 : 0);
        }
    }
    return error;
}
static int state_restore(const struct tdfx_napalm_io *io, struct tdfx_napalm_state *s)
{
    int error = state_idle(io, s->chips);
    if (error) return error; /* no speculative restore over a live writer */
    /* Stop all snooping before selecting the shared VGA ports or restoring
     * chip-local state. The original source's disable mask is retained. */
    const uint32_t snoop = (SST_ADDRESS_SNOOP_ENABLE | SST_MEMBASE0_SNOOP_ENABLE |
        SST_MEMBASE1_SNOOP_ENABLE | SST_ADDRESS_SNOOP_SLAVE | SST_INIT_REGISTER_SNOOP_ENABLE) << 8;
    for (unsigned chip = 0; chip < s->chips; chip++)
        keep_error(&error, io->config_write(io->ctx, chip, 0x40, s->config[chip][1] & ~snoop));
    if (error) return error;
    for (unsigned chip = 0; chip < s->chips; chip++) {
        int selected = state_select(io, s, chip);
        keep_error(&error, selected);
        if (!selected) {
            /* The master was never reset or given another VGA mode. Only
             * its address selectors were used by buildVideoModeData. */
            if (chip) {
                keep_error(&error, io->port_write(io->ctx, chip, 0xc2, 8, s->selectors[chip][4]));
                keep_error(&error, io->port_write(io->ctx, chip, 0xc3, 8, s->selectors[chip][5]));
                keep_error(&error, io->port_write(io->ctx, chip, 0xd4, 16, 0x11)); /* unlock CRTC */
                for (unsigned i = 0; i < 32; i++) if (state_crtc(i) && i != 0x11)
                    keep_error(&error, io->port_write(io->ctx, chip, 0xd4, 16, i | (uint32_t)s->crtc[chip][i] << 8));
                keep_error(&error, io->port_write(io->ctx, chip, 0xd4, 16, 0x11 | (uint32_t)s->crtc[chip][0x11] << 8));
                for (unsigned i = 1; i < 5; i++)
                    keep_error(&error, io->port_write(io->ctx, chip, 0xc4, 16, i | (uint32_t)s->sequencer[chip][i] << 8));
                keep_error(&error, io->port_write(io->ctx, chip, 0xc4, 16, (uint32_t)s->sequencer[chip][0] << 8));
                for (unsigned i = 0; i < 9; i++)
                    keep_error(&error, io->port_write(io->ctx, chip, 0xce, 16, i | (uint32_t)s->graphics[chip][i] << 8));
                for (unsigned i = 0; i < 21; i++) {
                    uint8_t value = s->attribute[chip][i];
                    keep_error(&error, attribute_access(io, chip, i, &value, true));
                }
            }
            keep_error(&error, state_vga_verify(io, s, chip));
        }
        /* Restore output enabling controls last. No FIFO/DRAM/triangle
         * command is ever copied out of a read register and replayed. */
        for (unsigned i = 0; i < TDFX_NAPALM_STATE_REGS; i++) if (i != 13) {
            uint32_t current;
            int e = state_read(io, chip, state_registers[i], false, &current);
            keep_error(&error, e);
            /* In particular, never rewrite the unchanged master's PLL:
             * even the same value may make a CRT resynchronize. */
            if (!e && current != s->registers[chip][i])
                keep_error(&error, io->write(io->ctx, chip, state_registers[i], s->registers[chip][i]));
        }
    }
    for (unsigned chip = 0; chip < s->chips; chip++) for (unsigned i = 2; i < TDFX_NAPALM_CONFIG_COUNT; i++)
        keep_error(&error, io->config_write(io->ctx, chip, state_config[i], s->config[chip][i]));
    for (unsigned chip = 0; chip < s->chips; chip++)
        keep_error(&error, io->config_write(io->ctx, chip, 0x40, s->config[chip][1]));
    for (unsigned chip = 0; chip < s->chips; chip++) {
        uint32_t current;
        int e = state_read(io, chip, state_registers[13], false, &current);
        keep_error(&error, e);
        if (!e && current != s->registers[chip][13])
            keep_error(&error, io->write(io->ctx, chip, state_registers[13], s->registers[chip][13]));
    }
    keep_error(&error, state_commands(io, s));
    keep_error(&error, state_verify(io, s));
    if (!error) error = state_idle(io, s->chips);
    if (!error) s->valid = false;
    return error;
}
int tdfx_port_napalm_begin(const struct tdfx_napalm_io *io, const struct tdfx_napalm_mode *m,
                          struct tdfx_napalm_state *s, bool *restored)
{
    if (restored) *restored = true;
    if (!io_valid(io) || !mode_valid(m) || !s || !restored || s->valid) return -22;
    struct np_context c = {.io = io, .chips = m->chips};
    if (!context_begin(&c)) return -16;
    s->chips = m->chips;
    int error = state_capture(io, s, restored);
    if (!error) {
        /* tdfx_port_napalm_mode owns this same guard, so call its original
         * body here with the same checked parameter contract. */
        hwcBoardInfo b = board(m->chips);
        if (!c.error) hwcSetSLIAAMode(&b, m->sli, m->aa, m->analog, m->band_height,
            m->memory_bytes, m->chips, m->aa_sample_high, m->aa_color, m->aa_depth, m->aa_depth_end, m->bpp);
        error = c.error;
        *restored = false;
        if (error) *restored = state_restore(io, s) == 0;
    }
    context_end();
    return error;
}
int tdfx_port_napalm_end(const struct tdfx_napalm_io *io, struct tdfx_napalm_state *s, bool *restored)
{
    if (restored) *restored = false;
    if (!io_valid(io) || !s || !s->valid || !restored ||
        (s->chips != 1 && s->chips != 2 && s->chips != 4)) return -22;
    struct np_context c = {.io = io, .chips = s->chips};
    if (!context_begin(&c)) return -16;
    int error = state_restore(io, s);
    *restored = error == 0;
    context_end();
    return error;
}
int tdfx_port_napalm_offscreen_begin(const struct tdfx_napalm_io *io, unsigned chips,
                                    struct tdfx_napalm_state *s, bool *restored)
{
    if (restored) *restored = true;
    if (!io_valid(io) || (chips != 1 && chips != 2 && chips != 4) || !s || !restored || s->valid) return -22;
    struct np_context c = {.io = io, .chips = chips};
    if (!context_begin(&c)) return -16;
    s->chips = chips;
    int error = state_capture(io, s, restored);
    if (!error) {
        hwcBoardInfo b = board(chips);
        /* Offscreen rendering has no video mux. Use the complete original
         * slave initializer, keeping scanout and address snooping untouched.
         * The independently submitted FIFOs must never snoop each other. */
        for (unsigned chip = 1; chip < chips && !c.error; chip++) initSlave(&b, chip);
        error = c.error;
        *restored = false;
        if (error) *restored = state_restore(io, s) == 0;
    }
    context_end();
    return error;
}
int tdfx_port_napalm_reset_slaves(const struct tdfx_napalm_io *io, unsigned chips)
{
    if (!io_valid(io) || (chips != 2 && chips != 4)) return -22;
    struct np_context c = {.io = io, .chips = chips};
    if (!context_begin(&c)) return -16;
    for (unsigned chip = 1; chip < chips && !c.error; chip++) {
        h3InitResetAll(chip);
        if (!c.error) c.error = io->write(io->ctx, chip, 0x80024u, 0);
        /* FIFO1 is never lent to this owner. An inherited producer is not
         * silently disabled or its depth forged into an idle answer. */
        uint32_t status = 0;
        for (unsigned n = 0; !c.error && n < 3; n++) {
            c.error = io->read(io->ctx, chip, 0, &status);
            if (!c.error && (status == UINT32_MAX || (status & (1u << 9)))) c.error = -5;
        }
        static const unsigned controls[] = {0x80024u, 0x80044u, 0x80054u, 0x80074u};
        for (unsigned n = 0; !c.error && n < 4; n++) {
            c.error = io->read(io->ctx, chip, controls[n], &status);
            if (!c.error && (status == UINT32_MAX || (n&1u ? status != 0 : (status & 0x100u) != 0))) c.error = -5;
        }
    }
    context_end();
    return c.error;
}
