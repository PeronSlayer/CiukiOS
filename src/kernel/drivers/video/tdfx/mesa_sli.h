/* SPDX-License-Identifier: MIT
 * Private virtual DRI screen -> independently owned VSA-100 dies.
 * Glide's original _grEnableSliCtrl supplies every render mask. The
 * platform translates addresses/row ownership, never GL state or geometry.
 * One-line bands also serve odd-sized window drawables without changing
 * their viewport, clipping, vertices or attachment semantics. */
#ifndef CIUKI_TDFX_MESA_SLI_H
#define CIUKI_TDFX_MESA_SLI_H

static unsigned sli_chips(const struct client *c) { return c->owner->chips > 1 ? c->owner->chips : 1; }
static int sli_memory(struct client *c, unsigned chip, uint32_t at, void *p, uint32_t n, int write)
{
    return c->owner->chip_memory(c->owner->ctx, chip, at, p, n, write);
}
/* A complete visible row, possibly unaligned to a 128-byte tile. The
 * physical attachment has the same base/stride on every die, with the
 * interleave bit(s) removed from Y, as Glide's hwcReadRegion* readers. */
static unsigned sli_groups(const struct client *c)
{
    return c->config.sli_count ? c->config.sli_count : sli_chips(c);
}
static unsigned sli_samples(const struct client *c) { return c->config.samples_per_chip ? c->config.samples_per_chip : 1; }
static bool sli_active(const struct client *c) { return sli_chips(c) > 1 || c->config.samples > 1; }
static uint32_t sli_second(const struct tdfx_mesa_config *k, uint32_t base)
{
    return base == k->front ? k->second_front : base == k->back ? k->second_back : k->second_depth;
}
static int sli_row_on(struct client *c, unsigned peer, unsigned sample, bool tiled, uint32_t base,
                     uint32_t x, uint32_t y, void *data, uint32_t bytes, int write)
{
    const struct tdfx_mesa_config *k = &c->config;
    unsigned groups = sli_groups(c), chip = (y%groups)*(sli_chips(c)/groups)+peer;
    uint32_t py = y/groups;
    if (sample) base = sli_second(k, base);
    if (!tiled) return sli_memory(c, chip, base + py*k->color_pitch + x, data, bytes, write);
    uint8_t *p = data;
    for (uint32_t at = 0; at < bytes;) {
        uint32_t n = 128u - ((x+at)&127u);
        if (n > bytes-at) n = bytes-at;
        int e = sli_memory(c, chip, tdfx_tile_address(base, k->tile_stride, x+at, py), p+at, n, write);
        if (e) return e;
        at += n;
    }
    return 0;
}
static int sli_row(struct client *c, bool tiled, uint32_t base, uint32_t x, uint32_t y,
                   void *data, uint32_t bytes, int write)
{
    for (unsigned peer = 0; peer < (write ? sli_chips(c)/sli_groups(c) : 1); peer++)
        for (unsigned sample = 0; sample < (write ? sli_samples(c) : 1); sample++) {
            int e = sli_row_on(c, peer, sample, tiled, base, x, y, data, bytes, write);
            if (e) return e;
        }
    return 0;
}
struct sli_stream {
    struct client *client;
    uint32_t *words[4], count[4], capacity;
    uint32_t masks[2][4], aa[2][4], fbz, render, wax[64];
    uint8_t *row;
};
static int sli_emit(struct sli_stream *s, unsigned chip, const uint32_t *p, uint32_t n)
{
    if (n > s->capacity-s->count[chip]) return -22;
    memcpy(s->words[chip]+s->count[chip], p, (size_t)n*4);
    s->count[chip] += n;
    return 0;
}
static int sli_register(struct sli_stream *s, unsigned chip, unsigned bank, unsigned index, uint32_t value)
{
    uint32_t p[2] = {1u | (index << 3) | (bank << 11) | (1u << 16), value};
    return sli_emit(s, chip, p, 2);
}
static int sli_state(struct sli_stream *s)
{
    unsigned chips = sli_chips(s->client);
    uint32_t height = s->client->config.height;
    bool reverse = !!(s->fbz & (1u << 17)); /* SST_YORIGIN */
    for (unsigned chip = 0; chip < chips; chip++) {
        /* Original Glide assumes a mode divisible by the chip count.
         * Rotate its die assignment for a partial last band, preserving
         * the logical H-1-Y origin of an arbitrary window. */
        unsigned groups = sli_groups(s->client), peers = chips/groups;
        unsigned source = reverse ? ((chip/peers + groups - height%groups)%groups)*peers + chip%peers : chip;
        uint32_t mask = s->masks[reverse][source];
        unsigned compare = (mask >> 8)&255u;
        uint32_t origin = height > compare ? (height-1-compare)/groups : 0;
        uint32_t render = (s->render & ~(0xfffu << 3)) | 4u | (origin << 3);
        int e = sli_register(s, chip, 1, 0x85, UINT32_MAX); /* SST_CHIP_MASK_ALL_CHIPS */
        if (!e) e = sli_register(s, chip, 1, 0x83, mask);
        if (!e) e = sli_register(s, chip, 1, 0x84, s->aa[reverse][chip]);
        if (!e) e = sli_register(s, chip, 1, 0x78, render);
        if (e) return e;
    }
    return 0;
}
static int sli_flush(struct sli_stream *s, bool execute)
{
    bool any = false;
    for (unsigned chip = 0; chip < sli_chips(s->client); chip++) if (s->count[chip]) any = true;
    if (!any) return 0;
    /* A sparse upload can leave another die without words. NOP is a real
     * packet, so all rings participate in the all-die completion proof. */
    for (unsigned chip = 0; chip < sli_chips(s->client); chip++) if (!s->count[chip]) {
        uint32_t nop = 0;
        int e = sli_emit(s, chip, &nop, 1);
        if (e) return e;
    }
    int e = execute ? s->client->owner->sli_submit(s->client->owner->ctx, &s->client->config,
        (const uint32_t *const *)s->words, s->count) : 0;
    for (unsigned chip = 0; chip < 4; chip++) s->count[chip] = 0;
    return e;
}
static int sli_blit(struct sli_stream *s, bool execute)
{
    const struct tdfx_mesa_config *k = &s->client->config;
    uint32_t *g = s->wax, cpp = k->color_bits/8;
    uint32_t w = g[0x1a]&8191u, h = g[0x1a] >> 16;
    uint32_t sx = g[0x17]&8191u, sy = g[0x17] >> 16;
    uint32_t dx = g[0x1b]&8191u, dy = g[0x1b] >> 16;
    bool tiled = !!(g[0x0d] >> 31);
    uint32_t src = g[0x0d]&0x3ffffffu;
    /* This is a second authority check, including the kernel-generated
     * prologue. A malformed tail is rejected in the dry pass, before enter. */
    if (g[0x1c] != 0xcc000101u || (src != k->front && !(tiled && src == k->back)) ||
        g[4] != k->front || sx+w > k->width || dx+w > k->width || sy+h > k->height || dy+h > k->height)
        return -22;
    int e = sli_flush(s, execute);
    if (e || !execute) return e;
    /* As xm_glide's window copy, a copy across independent chips needs
     * CPU staging. Preserve overlap semantics and read a whole row before
     * writing it, including source/destination on different chips. */
    bool backwards = !tiled && dy > sy;
    for (uint32_t i = 0; i < h; i++) {
        uint32_t y = backwards ? h-1-i : i;
        /* Preserve each unresolved sample, including overlap, rather than
         * replacing all samples with the primary or an averaged colour. */
        for (unsigned peer = 0; peer < sli_chips(s->client)/sli_groups(s->client); peer++)
            for (unsigned sample = 0; sample < sli_samples(s->client); sample++) {
                e = sli_row_on(s->client, peer, sample, tiled, src, sx*cpp, sy+y, s->row, w*cpp, 0);
                if (!e) e = sli_row_on(s->client, peer, sample, false, k->front, dx*cpp, dy+y, s->row, w*cpp, 1);
                if (e) return e;
            }
    }
    return 0;
}
static int sli_write(struct sli_stream *s, bool wax, unsigned bank, unsigned index, uint32_t value, bool execute)
{
    if (wax) {
        if (index >= 64) return -22;
        s->wax[index] = value;
        return index == 0x1c && value != 0x100u ? sli_blit(s, execute) : 0;
    }
    /* The verifier admits client SLI/AA=0 only. Physical control belongs
     * to this adapter; a client's full-state restore cannot turn it off. */
    if ((!bank || (bank&1u)) && (index == 0x83 || index == 0x84 || index == 0x85)) return 0;
    if (!bank || (bank&1u)) {
        if (index == 0x44) s->fbz = value;
        if (index == 0x78) s->render = value;
        if (index == 0x44 || index == 0x78) {
            if (index == 0x44) for (unsigned chip = 0; chip < sli_chips(s->client); chip++) {
                int e = sli_register(s, chip, bank, index, value);
                if (e) return e;
            }
            return sli_state(s);
        }
    }
    for (unsigned chip = 0; chip < sli_chips(s->client); chip++) {
        int e = 0;
        if ((!bank || (bank&1u)) && sli_samples(s->client) == 2 && (index == 0x7b || index == 0x7d)) {
            e = sli_register(s, chip, bank, index, sli_second(&s->client->config, value) | (1u << 31));
            /* BASE_SELECT also selects the following stride write, as in
             * original gsst.c's complete secondary buffer group. */
            uint32_t stride = value == s->client->config.front ? s->client->config.color_pitch :
                0x8000u | s->client->config.tile_stride;
            if (!e) e = sli_register(s, chip, bank, index+1, stride);
        }
        if (!e) e = sli_register(s, chip, bank, index, value);
        if (e) return e;
    }
    return 0;
}
static int sli_build(struct sli_stream *s, const uint32_t *w, uint32_t n, bool execute)
{
    s->fbz = 1; s->render = s->client->config.color_bits == 32 ? 2 : 0;
    memset(s->wax, 0, sizeof(s->wax));
    int e = sli_state(s);
    for (uint32_t at = 0; !e && at < n;) {
        uint32_t h = w[at], size = cm_tdfx_packet_words(w+at, n-at);
        if (!size) return -22;
        unsigned type = h&7u, index = (h >> 3)&255u, bank = (h >> 11)&7u;
        bool wax = !!(h&(1u << 14));
        if (type == 1) {
            for (unsigned i = 1; !e && i < size; i++)
                e = sli_write(s, wax, bank, index+((h&(1u << 15)) ? i-1 : 0), w[at+i], execute);
        } else if (type == 4) {
            unsigned i = 1;
            for (unsigned b = 0; !e && b < 14; b++) if (h&(1u << (15+b)))
                e = sli_write(s, wax, bank, index+b, w[at+i++], execute);
        } else if (type == 5 && w[at+1] >= s->client->config.front &&
                   w[at+1] < s->client->config.texture) {
            const struct tdfx_mesa_config *k = &s->client->config;
            for (unsigned i = 2; !e && i < size; i++) {
                uint32_t off = w[at+1]+(i-2)*4-k->front, y = off/k->color_pitch, x = off%k->color_pitch;
                unsigned keep = i == 2 ? (h >> 26)&15u : i+1 == size ? (h >> 22)&15u : 0;
                if (y >= k->height) return -22;
                unsigned groups = sli_groups(s->client), peers = sli_chips(s->client)/groups;
                for (unsigned peer = 0; !e && peer < peers; peer++)
                    for (unsigned sample = 0; !e && sample < sli_samples(s->client); sample++) {
                        uint32_t base = sample ? k->second_front : k->front;
                        uint32_t p[3] = {5u | (1u << 3) | (keep << 26), base+(y/groups)*k->color_pitch+x, w[at+i]};
                        e = sli_emit(s, (y%groups)*peers+peer, p, 3);
                    }
            }
        } else if (type == 0 || type == 3 || type == 5) {
            for (unsigned chip = 0; !e && chip < sli_chips(s->client); chip++) e = sli_emit(s, chip, w+at, size);
        } else return -22;
        at += size;
    }
    return e ? e : sli_flush(s, execute);
}
static int sli_submit_client(struct client *c, const uint32_t *w, uint32_t n)
{
    unsigned chips = sli_chips(c);
    if ((chips != 1 && chips != 2 && chips != 4) || !c->owner->sli_masks || !c->owner->sli_enter || !c->owner->sli_leave ||
        !c->owner->sli_submit || !c->owner->chip_memory || n > CM_TDFX_MAX_WORDS+1024u) return -22;
    /* Worst case is an fbzMode write: original register plus four
     * chip-state writes, each two words. Dry-run the complete stream
     * before hardware entry, including every cross-chip copy. */
    struct sli_stream s = {.client = c, .capacity = 10u*n+64u};
    int e = 0;
    for (unsigned reverse = 0; !e && reverse < 2; reverse++) {
        if (c->config.samples > 1) {
            struct tdfx_napalm_aa_request r = {.chips = chips, .samples = c->config.samples,
                .fbz_mode = reverse << 17, .force_old = c->config.force_old,
                .legacy_offsets = c->config.legacy_offsets,
                .ctx = &c->config.jitter, .jitter = cm_tdfx_jitter_get};
            struct tdfx_napalm_aa_plan p;
            e = c->owner->aa_plan(&r, &p);
            if (!e) { memcpy(s.masks[reverse], p.sli, sizeof p.sli); memcpy(s.aa[reverse], p.aa, sizeof p.aa); }
        } else e = c->owner->sli_masks(chips, 0, reverse << 17, s.masks[reverse]);
    }
    if (e) return e;
    for (unsigned chip = 0; chip < chips; chip++) {
        s.words[chip] = allocate(c, (size_t)s.capacity*4);
        if (!s.words[chip]) { e = -12; break; }
    }
    s.row = allocate(c, c->config.width*4u);
    if (!s.row) e = -12;
    if (!e) e = sli_build(&s, w, n, false);
    if (!e) {
        e = c->owner->sli_enter(c->owner->ctx);
        if (!e) {
            e = sli_build(&s, w, n, true);
            e = c->owner->sli_leave(c->owner->ctx, e);
        }
    }
    for (unsigned chip = 0; chip < chips; chip++) if (s.words[chip]) deallocate(c, s.words[chip]);
    if (s.row) deallocate(c, s.row);
    return e;
}
#endif
