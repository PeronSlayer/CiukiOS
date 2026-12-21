/* SPDX-License-Identifier: MIT. Complete Mesa/Glide/DRM paired sessions.
 * Independent chip memories/registers, real all-die transport and original
 * Glide masks/readers/packers. No substitute software GL implementation. */
#include "third_party/glide3x/ciuki/napalm_pack.h"
static struct chip *sli_dies[4];
static unsigned sli_test_chips = 2;
/* fx-tdfxfin Part 12: the texture extent of the last group submission (its
 * base and carved size), and whether the session under test compared it.
 * Every submission is checked against its own mode's layout, because later
 * sessions on the same board (the H1 Half-Life states in another colour
 * depth) submit a different layout. */
static uint32_t sli_texture_at, sli_texture_bytes;
static bool sli_textures_checked;
/* fx-tdfxfin Part 13 (review r1 finding 17): a later session on the same
 * board (the H1 sessions) starts its own comparison; sli_check_textures at
 * its end then covers that session's submissions. */
static void sli_session_start(void)
{
    sli_texture_at = sli_texture_bytes = 0;
    sli_textures_checked = false;
}
static void sli_jitter_environment(void)
{
    /* A negative fractional input distinguishes truncation toward zero,
     * the +8 bias, and preserving seven bits from default nibble values. */
    for (unsigned i = 0; i < CM_TDFX_JITTER_COUNT; i++)
        assert(!setenv(cm_tdfx_jitter_name(i), "-0.46875", 1));
}
static bool sli_inside;
static unsigned sli_stall_die = 4;
static const struct tdfx_mesa_config *sli_read_config;
static uint32_t sli_read_plane;
static uint32_t sli_rd(void *ctx, uint32_t r) {
    chip_model = sli_dies[(uintptr_t)ctx];
    if ((uintptr_t)ctx == sli_stall_die && chip_model->enabled) chip_model->stall = 1;
    return chip_read(0, r);
}
static void sli_wr(void *ctx, uint32_t r, uint32_t v) { chip_model = sli_dies[(uintptr_t)ctx]; chip_write(0, r, v); }
static void sli_store(void *ctx, uint32_t at, uint32_t v) { chip_model = sli_dies[(uintptr_t)ctx]; chip_vram_write(0, at, v); }
static uint64_t sli_now(void *ctx) { chip_model = sli_dies[(uintptr_t)ctx]; return chip_now(0); }
static void sli_barrier(void *ctx) { (void)ctx; }
static int sli_enter_fixture(void *ctx) { (void)ctx; assert(!sli_inside); sli_inside = true; return 0; }
static int sli_leave_fixture(void *ctx, int e)
{
    (void)ctx; assert(sli_inside); sli_inside = false;
    if (!e) for (unsigned chip = 0; chip < owner.chips; chip++) assert(!sli_dies[chip]->enabled);
    chip_model = chip;
    return e;
}
static int sli_group_fixture(void *ctx, const struct tdfx_mesa_config *k,
                            const uint32_t *const w[4], const uint32_t count[4])
{
    (void)ctx; assert(sli_inside);
    /* CONFIGURE_AA carves the secondary attachments from the end of the
     * mode's texture extent (mesa_owner.c): the base stays, the size only
     * shrinks. */
    struct tdfx_mesa_config mode;
    assert(!tdfx_mesa_layout((uint16_t)k->device, k->width, k->height, k->color_bits, k->depth_bits,
                             heap_first, heap_end, &mode));
    assert(k->texture == mode.texture && k->texture_bytes && k->texture_bytes <= mode.texture_bytes);
    sli_texture_at = k->texture;
    sli_texture_bytes = k->texture_bytes;
    struct tdfx_mesa_config physical = *k;
    unsigned groups = k->sli_count ? k->sli_count : owner.chips;
    physical.height = (k->height+groups-1)/groups;
    struct tdfx_fifo_io io[4]; struct tdfx_fifo_submission group[4];
    for (unsigned chip = 0; chip < owner.chips; chip++) {
        io[chip] = (struct tdfx_fifo_io){(void *)(uintptr_t)chip, sli_rd, sli_wr, sli_store, 0, sli_now, sli_barrier};
        group[chip] = (struct tdfx_fifo_submission){&io[chip], &physical, w[chip], count[chip], &fifo_stats};
    }
    submits++;
    int e = tdfx_fifo_submit_group(group, owner.chips);
    chip_model = chip;
    return e;
}
static int sli_memory_fixture(void *ctx, unsigned die, uint32_t at, void *data, uint32_t n, int write)
{
    (void)ctx;
    assert(die < owner.chips && at >= heap_first && at+n <= heap_end && !sli_dies[die]->enabled);
    if (write) memcpy(sli_dies[die]->vram+at, data, n);
    else memcpy(data, sli_dies[die]->vram+at, n);
    if (!sli_inside) {
        if (plane_depth && at >= plane_depth) moved_depth += n;
        else if (plane_depth && at >= plane_back) moved_back += n;
        else if (at >= plane_front && at < plane_front_end) moved_front += n;
    }
    return 0;
}
static int sli_sample_fixture(void *ctx, unsigned die, unsigned sample, uint32_t off, unsigned n, uint32_t *out)
{
    (void)ctx;
    const struct tdfx_mesa_config *k = sli_read_config;
    unsigned row = k->width*(k->color_bits/8), y = off/row, x = off%row;
    uint32_t base = sample ? (sli_read_plane == CIUKI_DRM_FRONT ? k->second_front : k->second_back) :
        (sli_read_plane == CIUKI_DRM_FRONT ? k->front : k->back);
    uint32_t at = sli_read_plane == CIUKI_DRM_FRONT ? base+y*k->color_pitch+x :
        chip_tile(base, k->tile_stride, x, y);
    assert(at+n <= heap_end && die < owner.chips && !sli_dies[die]->enabled);
    *out = 0; memcpy(out, sli_dies[die]->vram+at, n);
    return 0;
}
static int sli_read_fixture(void *ctx, unsigned die, uint32_t off, unsigned n, uint32_t *out)
{
    return sli_sample_fixture(ctx, die, 0, off, n, out);
}
static int sli_resolve_fixture(void *ctx, const struct tdfx_mesa_config *k, uint32_t plane,
    uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint16_t *components, size_t bytes, void *out, uint32_t pitch)
{
    (void)ctx;
    sli_read_config = k; sli_read_plane = plane;
    enum tdfx_napalm_format format = k->color_bits == 32 ? TDFX_NAPALM_8888 : TDFX_NAPALM_565;
    struct tdfx_napalm_gather g = {0, sli_read_fixture, owner.chips, format, k->width, k->height, x, y, width, height};
    unsigned shift = 0;
    int e;
    if (k->samples > 1) {
        struct tdfx_napalm_sample_gather sg = {.aa = {.chips = owner.chips, .samples = k->samples,
            .force_old = k->force_old, .legacy_offsets = k->legacy_offsets}, .ctx = ctx, .read = sli_sample_fixture,
            .format = format, .width = k->width, .height = k->height, .x = x, .y = y,
            .read_width = width, .read_height = height};
        e = tdfx_port_napalm_gather_samples(&sg, components, bytes, &shift);
    } else e = tdfx_port_napalm_gather(&g, components, bytes);
    struct tdfx_napalm_pixels p = {components, bytes, width, height, shift, format};
    return e ? e : tdfx_port_napalm_pack(&p, format, false, out, pitch, (size_t)pitch*height);
}
static void sli_start_fixture(void)
{
    sli_session_start();
    sli_stall_die = 4;
    sli_dies[0] = chip;
    for (unsigned i = 1; i < sli_test_chips; i++) sli_dies[i] = chip_new();
    chip_model = chip;
    owner.chips = sli_test_chips;
    owner.sli_masks = tdfx_port_napalm_masks;
    owner.sli_enter = sli_enter_fixture; owner.sli_leave = sli_leave_fixture;
    owner.sli_submit = sli_group_fixture; owner.chip_memory = sli_memory_fixture;
    owner.resolve = sli_resolve_fixture; owner.aa_plan = tdfx_port_napalm_aa_plan;
}
/* The session under test (layout k) replicated its textures on every die.
 * Called when that session's last submission is the last one: at its end,
 * before any later session on the board. */
static void sli_check_textures(const struct tdfx_mesa_config *k)
{
    /* CONFIGURE_AA carves secondary attachments out of the texture
     * extent. Those row-packed images deliberately differ by chip. */
    assert(sli_texture_bytes && sli_texture_at == k->texture && sli_texture_bytes <= k->texture_bytes);
    for (unsigned i = 1; i < owner.chips; i++)
        assert(!memcmp(sli_dies[i]->vram+sli_texture_at, chip->vram+sli_texture_at, sli_texture_bytes));
    sli_textures_checked = true;
}
static void sli_check_fixture(const struct tdfx_mesa_config *k)
{
    if (!sli_textures_checked) sli_check_textures(k);
    for (unsigned i = 1; i < owner.chips; i++) {
        assert(sli_dies[i]->triangles == chip->triangles && sli_dies[i]->triangles >= 10);
        assert(sli_dies[i]->texture_words == chip->texture_words);
        assert(sli_dies[i]->register_writes[0][0x83]);
        if (!getenv("FX_GLIDE_AA_SAMPLE")) assert(sli_dies[i]->fbi[0x83] != chip->fbi[0x83]);
        else assert(sli_dies[i]->register_writes[0][0x84]);
        chip_free(sli_dies[i]);
    }
    printf("SLI %u dies: original complementary masks, replicated textures, packed colour/depth, swap, resolved present PASS\n", owner.chips);
    chip_model = chip;
}
