/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-gpuhist round 16): the client frontend of the Utah-GLX NV03 module; see
 * riva_client.h. Freestanding apart from calloc/free/memcpy/memcmp. */
#include <stdlib.h>
#include <string.h>
#include "riva_wire.h"
#include "riva_client.h"

#define PAGE 4096u
#define PLANES 3u /* front, back, depth */

static struct {
    int live;
    struct ciuki_riva_device dev;
    struct ciuki_riva_layout lay;
    unsigned char *shadow;
    unsigned *hash;            /* per 4 KiB page of the texture heap: the last synced content */
    unsigned pages;
    int texture_armed;
    int stale[PLANES];
    int dirty[PLANES];
    unsigned dirty_first[PLANES], dirty_last[PLANES];
    struct ciuki_riva_client_stats st;
} c;

void ciuki_riva_client_stats(struct ciuki_riva_client_stats *out) { *out = c.st; }

static unsigned page_hash(const unsigned char *p, unsigned bytes)
{
    unsigned h = 2166136261u, i;
    for (i = 0; i + 4 <= bytes; i += 4) {
        unsigned w;
        memcpy(&w, p + i, 4);
        h = (h ^ w) * 16777619u;
        h ^= h >> 15;
    }
    for (; i < bytes; ++i) h = (h ^ p[i]) * 16777619u;
    return h;
}
static unsigned plane_offset(unsigned plane)
{
    return plane == 0 ? c.lay.front : plane == 1 ? c.lay.back : c.lay.depth;
}
static unsigned plane_region(unsigned plane)
{
    return plane == 0 ? CIUKI_RIVA_REGION_FRONT : plane == 1 ? CIUKI_RIVA_REGION_BACK : CIUKI_RIVA_REGION_DEPTH;
}
static unsigned plane_bytes(void) { return c.lay.pitch * c.lay.height; }

static int fail(int e)
{
    if (e) ++c.st.errors;
    return e;
}
static int upload(unsigned region, unsigned base, unsigned offset, unsigned bytes)
{
    while (bytes) {
        unsigned n = bytes < CIUKI_RIVA_TRANSFER_BYTES ? bytes : CIUKI_RIVA_TRANSFER_BYTES;
        int e = c.dev.upload(c.dev.ctx, region, offset, c.shadow + base + offset, n);
        if (e) return fail(e);
        ++c.st.uploads;
        c.st.upload_bytes += n;
        offset += n;
        bytes -= n;
    }
    return 0;
}
static int read_back(unsigned region, unsigned base, unsigned offset, unsigned bytes)
{
    while (bytes) {
        unsigned n = bytes < CIUKI_RIVA_TRANSFER_BYTES ? bytes : CIUKI_RIVA_TRANSFER_BYTES;
        int e = c.dev.read(c.dev.ctx, region, offset, c.shadow + base + offset, n);
        if (e) return fail(e);
        ++c.st.reads;
        c.st.read_bytes += n;
        offset += n;
        bytes -= n;
    }
    return 0;
}

/* The texture heap's pages whose content changed since the last sync, in runs. */
static int sync_texture(void)
{
    unsigned page = 0, bytes = c.lay.texture_bytes;
    if (!c.texture_armed) return 0;
    ++c.st.diffs;
    while (page < c.pages) {
        unsigned n = bytes - page * PAGE < PAGE ? bytes - page * PAGE : PAGE;
        unsigned h = page_hash(c.shadow + c.lay.texture + page * PAGE, n);
        if (h != c.hash[page]) {
            unsigned run = page, end, h2;
            int e;
            /* extend the run over the following changed pages (one request per run) */
            for (end = page + 1; end < c.pages; ++end) {
                unsigned m = bytes - end * PAGE < PAGE ? bytes - end * PAGE : PAGE;
                h2 = page_hash(c.shadow + c.lay.texture + end * PAGE, m);
                if (h2 == c.hash[end]) break;
            }
            {
                unsigned off = run * PAGE, len = end * PAGE > bytes ? bytes - off : (end - run) * PAGE;
                e = upload(CIUKI_RIVA_REGION_TEXTURE, c.lay.texture, off, len);
                if (e) return e;
            }
            for (; run < end; ++run) {
                unsigned m = bytes - run * PAGE < PAGE ? bytes - run * PAGE : PAGE;
                c.hash[run] = page_hash(c.shadow + c.lay.texture + run * PAGE, m);
            }
            page = end;
        } else
            ++page;
    }
    c.texture_armed = 0;
    return 0;
}

static int sync_planes(void)
{
    unsigned p;
    for (p = 0; p < PLANES; ++p) {
        if (c.dirty[p]) {
            unsigned off = c.dirty_first[p] * c.lay.pitch;
            unsigned len = (c.dirty_last[p] - c.dirty_first[p] + 1u) * c.lay.pitch;
            int e = upload(plane_region(p), plane_offset(p), off, len);
            if (e) return e;
            c.dirty[p] = 0;
        }
    }
    return 0;
}

/* Everything written by the CPU reaches the card before a stream that may read it. */
static int sync_up(void)
{
    int e = sync_texture();
    return e ? e : sync_planes();
}

static int client_submit(void *ctx, const struct ciuki_riva_pair *pairs, unsigned count)
{
    unsigned p;
    int e;
    (void)ctx;
    if (!c.live || !c.dev.submit || !count || count > CIUKI_RIVA_MAX_PAIRS) return fail(-22);
    e = sync_up();
    if (e) return e;
    e = c.dev.submit(c.dev.ctx, pairs, count * 8u);
    ++c.st.streams;
    /* a failed or accepted stream may have written the planes: the CPU copy is stale */
    for (p = 0; p < PLANES; ++p) c.stale[p] = 1;
    return fail(e);
}
static int client_idle(void *ctx)
{
    int e;
    (void)ctx;
    if (!c.live || !c.dev.idle) return fail(-22);
    /* fx-gpuhist round 17: what the CPU wrote (texels, software-fallback pixels of a plane) reaches the
     * card before the drain is reported, so a frame that ends without a further stream (front-buffer
     * software drawing followed by glFinish) is complete on the card */
    e = sync_up();
    if (e) return e;
    return fail(c.dev.idle(c.dev.ctx));
}
static int client_cpu_plane(void *ctx, unsigned plane, unsigned y)
{
    (void)ctx;
    if (!c.live || plane >= PLANES || y >= c.lay.height) return fail(-22);
    /* round 22: a window's front buffer is its back plane (riva_wire.c layout_of): one picture, one shadow, one set of dirty
     * rows. Two plane records over the same bytes would let the refresh of one overwrite rows the other's CPU stores have not
     * reached the card yet. */
    if (plane == 0 && c.lay.front == c.lay.back) plane = 1;
    if (c.stale[plane]) {
        int e;
        /* rows the CPU already changed were uploaded by the stream that made the plane stale */
        e = read_back(plane_region(plane), plane_offset(plane), 0, plane_bytes());
        if (e) return e;
        c.stale[plane] = 0;
    }
    if (!c.dirty[plane]) { c.dirty[plane] = 1; c.dirty_first[plane] = c.dirty_last[plane] = y; }
    else {
        if (y < c.dirty_first[plane]) c.dirty_first[plane] = y;
        if (y > c.dirty_last[plane]) c.dirty_last[plane] = y;
    }
    return 0;
}
static void client_texture_touch(void *ctx)
{
    (void)ctx;
    c.texture_armed = 1;
}

int ciuki_riva_client_create(const struct ciuki_riva_device *dev, const struct ciuki_riva_layout *lay,
                             struct ciuki_riva_config *out)
{
    unsigned i;
    if (c.live) return -16;
    if (!dev || !lay || !out || !dev->submit || !dev->idle || !dev->upload || !dev->read) return -22;
    if (lay->bpp != 15 || !lay->width || !lay->height || !lay->pitch || lay->pitch < lay->width * 2u ||
        !lay->usable_bytes || lay->texture_bytes < PAGE || lay->texture > lay->usable_bytes ||
        lay->texture_bytes > lay->usable_bytes - lay->texture)
        return -22;
    {
        unsigned long long plane = (unsigned long long)lay->pitch * lay->height;
        if (lay->front + plane > lay->usable_bytes || lay->back + plane > lay->usable_bytes ||
            lay->depth + plane > lay->usable_bytes)
            return -22;
    }
    memset(&c, 0, sizeof(c));
    c.dev = *dev;
    c.lay = *lay;
    c.shadow = calloc(1, lay->usable_bytes);
    c.pages = (lay->texture_bytes + PAGE - 1u) / PAGE;
    c.hash = calloc(c.pages, sizeof(unsigned));
    if (!c.shadow || !c.hash) {
        free(c.shadow);
        free(c.hash);
        memset(&c, 0, sizeof(c));
        return -12;
    }
    c.live = 1;
    /* the first diff is exact only if the shadow equals the card's heap */
    {
        int e = read_back(CIUKI_RIVA_REGION_TEXTURE, lay->texture, 0, lay->texture_bytes);
        if (e) {
            ciuki_riva_client_destroy();
            return e;
        }
    }
    for (i = 0; i < c.pages; ++i) {
        unsigned n = lay->texture_bytes - i * PAGE < PAGE ? lay->texture_bytes - i * PAGE : PAGE;
        c.hash[i] = page_hash(c.shadow + lay->texture + i * PAGE, n);
    }
    for (i = 0; i < PLANES; ++i) c.stale[i] = 1; /* nothing of the planes is known yet */
    memset(out, 0, sizeof(*out));
    out->ram_kbytes = lay->usable_bytes / 1024u;
    out->bpp = 15;
    out->width = lay->width;
    out->height = lay->height;
    out->pitch_colour = out->pitch_depth = lay->pitch;
    out->buffer_offset[0] = lay->front;
    out->buffer_offset[1] = lay->back;
    out->buffer_offset[2] = lay->depth;
    out->buffer_offset[3] = out->buffer_offset[4] = lay->texture;
    out->linear_base = c.shadow;
    out->linear_size = lay->usable_bytes;
    out->transport.ctx = &c;
    out->transport.submit = client_submit;
    out->transport.idle = client_idle;
    out->transport.cpu_plane = client_cpu_plane;
    out->transport.texture_touch = client_texture_touch;
    return 0;
}

int ciuki_riva_client_rebind(const struct ciuki_riva_device *dev, const struct ciuki_riva_layout *lay,
                             unsigned long long *replayed)
{
    unsigned i, before;
    int e;
    if (!c.live || !dev || !lay || !dev->submit || !dev->idle || !dev->upload || !dev->read) return fail(-22);
    if (memcmp(&c.lay, lay, sizeof(c.lay))) return fail(-22);      /* the same layout, or it is not this client's */
    c.dev = *dev;
    before = c.st.upload_bytes;
    /* The shadow is the authority for the texture heap: send all of it, then the diff baseline is the shadow. */
    e = upload(CIUKI_RIVA_REGION_TEXTURE, c.lay.texture, 0, c.lay.texture_bytes);
    if (e) return e;
    for (i = 0; i < c.pages; ++i) {
        unsigned n = c.lay.texture_bytes - i * PAGE < PAGE ? c.lay.texture_bytes - i * PAGE : PAGE;
        c.hash[i] = page_hash(c.shadow + c.lay.texture + i * PAGE, n);
    }
    c.texture_armed = 0;
    /* CPU-written plane rows that never reached the old card are real pixels: send them now, then the
     * planes are the new card's (every plane is read back at its next CPU access). */
    e = sync_planes();
    if (e) return e;
    for (i = 0; i < PLANES; ++i) c.stale[i] = 1;
    ++c.st.rebinds;
    if (replayed) *replayed = c.st.upload_bytes - before;
    return 0;
}

void ciuki_riva_client_destroy(void)
{
    free(c.shadow);
    free(c.hash);
    memset(&c, 0, sizeof(c));
}
