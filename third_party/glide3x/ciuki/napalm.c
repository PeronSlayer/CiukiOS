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
        if (!c->readback_io || at > UINT32_MAX || (bytes != 2 && bytes != 4) || (at & (bytes-1))) c->error = -22;
        else c->error = c->readback_io->read_lfb(c->readback_io->ctx, (uint32_t)at, bytes, &value);
    }
    return value;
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
