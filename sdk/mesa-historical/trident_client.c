/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-tridentxp round 3): the client library of the Trident 3D session; see trident_client.h. Freestanding
 * apart from calloc/free/memcpy/memcmp/memset. Kernel side: src/kernel/drivers/video/trident/trident_3d_drm.c.
 * Structure from the ViRGE client library of fx-gpuhist round 20 (s3v_session.c), with the Trident layout (16 or
 * 32 bpp, an optional texture heap, the 8 MiB engine range) and the CPU access by page-hash difference. */
#include <stdlib.h>
#include <string.h>
#ifdef CIUKI_MESA_PE
/* the msvcrt prelude's <fcntl.h> (target_pe.h) and the kernel ABI header both define the O_* flags */
#undef O_ACCMODE
#undef O_APPEND
#undef O_CREAT
#undef O_EXCL
#undef O_RDONLY
#undef O_RDWR
#undef O_TRUNC
#undef O_WRONLY
#define _WIN32 1
#endif
#include "../../src/kernel/include/ciuki/abi.h"
#ifdef CIUKI_MESA_PE
#undef _WIN32
#endif
#include "trident_wire.h"
#include "trident_client.h"

#define E_PERM (-1)
#define E_NOMEM (-12)
#define E_ACCES (-13)
#define E_NODEV (-19)
#define E_INVAL (-22)
#define E_OPNOTSUPP (-95)
#define PAGE 4096u
#define REGIONS 4u                  /* texture heap, front, back, depth */
#define LAST_PAGE 4096u             /* the DDX's cursor page: never lent */

_Static_assert(GPUHIST_TRIDENT_REGION_TEXTURE == CIUKI_DRM_TEXTURE, "texture region");
_Static_assert(GPUHIST_TRIDENT_REGION_FRONT == CIUKI_DRM_FRONT, "front region");
_Static_assert(GPUHIST_TRIDENT_REGION_BACK == CIUKI_DRM_BACK, "back region");
_Static_assert(GPUHIST_TRIDENT_REGION_DEPTH == CIUKI_DRM_DEPTH, "depth region");

struct region {
    unsigned kind;                  /* GPUHIST_TRIDENT_REGION_* */
    unsigned base, bytes;           /* in the shadow (= VRAM offsets) */
    unsigned *hash;
    unsigned pages;
    int stale;                      /* the engine may have written it since the CPU last read it */
};
static struct {
    gpuhist_trident_exchange call;
    void *ctx;
    struct ciuki_w32_render3d_args request;
    struct gpuhist_trident_layout layout;
    int open, lost, probe, windowed, error, cpu;
    unsigned char *shadow, *staging[GPUHIST_TRIDENT_BUFFERS];
    unsigned shadow_bytes;
    struct region region[REGIONS];
    struct gpuhist_trident_stats st;
} s;

void gpuhist_trident_wire_stats(struct gpuhist_trident_stats *out) { *out = s.st; }
int gpuhist_trident_wire_error(void) { return s.error; }
int gpuhist_trident_wire_live(void) { return s.shadow != 0; }
int gpuhist_trident_wire_windowed(void) { return s.shadow != 0 && s.windowed; }
int gpuhist_trident_wire_lost(void) { return s.open && s.lost; }
unsigned char *gpuhist_trident_wire_shadow(unsigned *bytes)
{
    if (bytes) *bytes = s.shadow_bytes;
    return s.shadow;
}
unsigned char *gpuhist_trident_wire_staging(unsigned slot)
{
    return slot < GPUHIST_TRIDENT_BUFFERS ? s.staging[slot] : 0;
}
const struct gpuhist_trident_layout *gpuhist_trident_wire_layout(void) { return s.shadow ? &s.layout : 0; }

static int fail(int e)
{
    if (e) {
        ++s.st.errors;
        if (!s.error) s.error = e;
    }
    return e;
}

static int exchange(unsigned kind, unsigned resource, unsigned format, unsigned bytes, void *data)
{
    struct ciuki_w32_render3d_args a;
    int e;
    memset(&a, 0, sizeof(a));
    a.header = (struct ciuki_w32_header){1, sizeof(a), W32_RENDER3D, 0};
    a.action = CIUKI_R3D_DRM;
    a.kind = kind;
    a.context = s.request.context;
    a.token = s.request.token;
    a.generation = s.request.generation;
    a.width = s.request.width;
    a.height = s.request.height;
    a.resource = resource;
    a.format = format;
    a.bytes = bytes;
    /* a lost session discards everything but its CLOSE; the first -EACCES on a lease-bound request of an open
     * session is the revoke (the kernel ended it) */
    if (s.lost && kind != CIUKI_DRM_CLOSE) return 0;
    if (!s.call) return E_ACCES;
    e = s.call(s.ctx, &a, data);
    if (e == E_ACCES && s.open && kind != CIUKI_DRM_CLOSE) {
        s.lost = 1;
        return 0;
    }
    return e;
}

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
static unsigned page_bytes(const struct region *r, unsigned page)
{
    return r->bytes - page * PAGE < PAGE ? r->bytes - page * PAGE : PAGE;
}
/* The front plane of a windowed session is the desktop's: never read, written or tracked. */
static int tracked(const struct region *r)
{
    return r->bytes && r->hash && !(r->kind == GPUHIST_TRIDENT_REGION_FRONT && s.windowed);
}

static int transfer(unsigned kind, const struct region *r, unsigned offset, unsigned bytes, int write)
{
    while (bytes) {
        unsigned n = bytes < GPUHIST_TRIDENT_TRANSFER_BYTES ? bytes : GPUHIST_TRIDENT_TRANSFER_BYTES;
        int e = exchange(kind, offset, r->kind, n, s.shadow + r->base + offset);
        if (e) return fail(e);
        if (write) { ++s.st.uploads; s.st.upload_bytes += n; }
        else { ++s.st.reads; s.st.read_bytes += n; }
        offset += n;
        bytes -= n;
    }
    return 0;
}
static void rehash(struct region *r)
{
    for (unsigned i = 0; i < r->pages; ++i) r->hash[i] = page_hash(s.shadow + r->base + i * PAGE, page_bytes(r, i));
}
/* The pages of a region whose content changed since its last sync, in runs. */
static int sync_region(struct region *r)
{
    unsigned page = 0;
    while (page < r->pages) {
        if (page_hash(s.shadow + r->base + page * PAGE, page_bytes(r, page)) == r->hash[page]) { ++page; continue; }
        unsigned end = page + 1, off = page * PAGE, len;
        while (end < r->pages && page_hash(s.shadow + r->base + end * PAGE, page_bytes(r, end)) != r->hash[end]) ++end;
        len = end * PAGE > r->bytes ? r->bytes - off : (end - page) * PAGE;
        int e = transfer(CIUKI_DRM_UPLOAD, r, off, len, 1);
        if (e) return e;
        for (; page < end; ++page) r->hash[page] = page_hash(s.shadow + r->base + page * PAGE, page_bytes(r, page));
    }
    return 0;
}
static void planes_stale(void)
{
    for (unsigned i = 0; i < REGIONS; ++i)
        if (s.region[i].kind != GPUHIST_TRIDENT_REGION_TEXTURE) s.region[i].stale = 1;
}

int gpuhist_trident_wire_cpu_begin(void)
{
    int e;
    if (!s.shadow) return fail(E_INVAL);
    if (s.cpu) return fail(E_INVAL);
    if (!s.probe) {
        e = fail(exchange(CIUKI_DRM_CONTROL, GPUHIST_TRIDENT_CMD_IDLE, 0, 0, 0));
        if (e) return e;
        ++s.st.idles;
        for (unsigned i = 0; i < REGIONS; ++i) {
            struct region *r = &s.region[i];
            if (!tracked(r) || !r->stale) continue;
            e = transfer(CIUKI_DRM_READ, r, 0, r->bytes, 0);
            if (e) return e;
            rehash(r);
            r->stale = 0;
        }
    }
    ++s.st.cpu_accesses;
    s.cpu = 1;
    return 0;
}
int gpuhist_trident_wire_cpu_end(void)
{
    if (!s.shadow || !s.cpu) return fail(E_INVAL);
    s.cpu = 0;
    if (s.probe) return 0;
    for (unsigned i = 0; i < REGIONS; ++i) {
        struct region *r = &s.region[i];
        if (!tracked(r) || r->stale) continue;
        int e = sync_region(r);
        if (e) return e;
    }
    return 0;
}

int gpuhist_trident_wire_submit(unsigned slot, unsigned bytes)
{
    struct gpuhist_trident_wire_submit w;
    const unsigned limit = gpuhist_trident_wire_xp(s.layout.chipset) ? GPUHIST_TRIDENT_BUFFER_BYTES - 16u
                                                                        : GPUHIST_TRIDENT_BUFFER_BYTES;
    int e;
    if (!s.shadow || slot >= GPUHIST_TRIDENT_BUFFERS || !bytes || bytes > limit ||
        (gpuhist_trident_wire_xp(s.layout.chipset) ? (bytes & 3u) : (bytes % 12u)))
        return fail(E_INVAL);
    if (s.probe) return fail(E_ACCES);
    if (s.cpu) return fail(E_INVAL);
    e = exchange(CIUKI_DRM_UPLOAD, 0, GPUHIST_TRIDENT_REGION_STAGING + slot, bytes, s.staging[slot]);
    if (e) return fail(e);
    w.index = s.layout.buffer[slot];
    w.bytes = bytes;
    e = exchange(CIUKI_DRM_CONTROL, GPUHIST_TRIDENT_CMD_SUBMIT, 0, sizeof(w), &w);
    ++s.st.submits;
    s.st.submit_bytes += bytes;
    planes_stale();   /* a failed or accepted stream may have written the planes */
    return fail(e);
}
int gpuhist_trident_wire_idle(void)
{
    if (!s.shadow) return fail(E_INVAL);
    if (s.probe) return 0;
    ++s.st.idles;
    return fail(exchange(CIUKI_DRM_CONTROL, GPUHIST_TRIDENT_CMD_IDLE, 0, 0, 0));
}
int gpuhist_trident_wire_swap(void)
{
    int e;
    if (!s.shadow) return fail(E_INVAL);
    if (s.probe) return fail(E_ACCES);
    if (s.windowed) return fail(E_OPNOTSUPP);       /* a window's swap is PRESENT_WINDOW */
    e = exchange(CIUKI_DRM_CONTROL, GPUHIST_TRIDENT_CMD_SWAP, 0, 0, 0);
    ++s.st.swaps;
    planes_stale();
    return fail(e);
}
int gpuhist_trident_wire_present_window(unsigned plane, unsigned out[4])
{
    struct ciuki_w32_render3d_args a;
    int e;
    if (!s.shadow || !s.windowed || (plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK)) return fail(E_INVAL);
    if (s.probe) return fail(E_ACCES);
    memset(&a, 0, sizeof(a));
    a.header = (struct ciuki_w32_header){1, sizeof(a), W32_RENDER3D, 0};
    a.action = CIUKI_R3D_DRM;
    a.kind = CIUKI_DRM_PRESENT_WINDOW;
    a.context = s.request.context;
    a.token = s.request.token;
    a.generation = s.request.generation;
    a.width = s.request.width;
    a.height = s.request.height;
    a.resource = plane;
    if (s.lost) return 0;
    e = s.call(s.ctx, &a, 0);
    if (e == E_ACCES) { s.lost = 1; return 0; }
    ++s.st.presents;
    if (!e && out) { out[0] = a.levels; out[1] = a.ordinal_lo; out[2] = a.width; out[3] = a.height; }
    return fail(e);
}

static void release(void)
{
    free(s.shadow);
    for (unsigned i = 0; i < REGIONS; ++i) free(s.region[i].hash);
    for (unsigned i = 0; i < GPUHIST_TRIDENT_BUFFERS; ++i) free(s.staging[i]);
    memset(&s, 0, sizeof(s));
}

static int layout_ok(const struct gpuhist_trident_layout *l)
{
    unsigned long long plane;
    if (!l->width || !l->height || (l->cpp != 2 && l->cpp != 4) || l->pitch < l->width * l->cpp ||
        (l->pitch % l->cpp) || (l->depth_bits != 16 && l->depth_bits != 24) ||
        (!gpuhist_trident_wire_blade(l->chipset) && !gpuhist_trident_wire_xp(l->chipset)) ||
        l->vram_end > GPUHIST_TRIDENT_RANGE - LAST_PAGE || (l->texture_bytes && (l->texture & (PAGE - 1u))))
        return 0;
    plane = (unsigned long long)l->pitch * l->height;
    if (l->texture_bytes && (l->texture < plane || (unsigned long long)l->texture + l->texture_bytes > l->back))
        return 0;
    return l->back >= plane && l->depth >= l->back + plane && l->depth + plane == l->vram_end;
}

static int build(const struct gpuhist_trident_layout *l, int probe)
{
    const unsigned plane = l->pitch * l->height;
    const unsigned base[REGIONS] = {l->texture, 0, l->back, l->depth};
    const unsigned bytes[REGIONS] = {l->texture_bytes, plane, plane, plane};
    if (!layout_ok(l)) return E_NODEV;
    s.layout = *l;
    s.probe = probe;
    s.shadow_bytes = l->vram_end + LAST_PAGE;
    s.shadow = calloc(1, s.shadow_bytes);
    if (!s.shadow) return E_NOMEM;
    for (unsigned i = 0; i < GPUHIST_TRIDENT_BUFFERS; ++i) {
        s.staging[i] = calloc(1, GPUHIST_TRIDENT_BUFFER_BYTES);
        if (!s.staging[i]) return E_NOMEM;
    }
    for (unsigned i = 0; i < REGIONS; ++i) {
        struct region *r = &s.region[i];
        r->kind = i + 1u;
        r->base = base[i];
        r->bytes = bytes[i];
        r->pages = (bytes[i] + PAGE - 1u) / PAGE;
        if (r->pages && !(r->hash = calloc(r->pages, sizeof(unsigned)))) return E_NOMEM;
        r->stale = i && !probe; /* nothing of the planes is known yet; the heap is read once at open */
    }
    return 0;
}

static int layout_of(const struct ciuki_drm_info *i, unsigned width, unsigned height, unsigned bits,
                     unsigned windowed, struct gpuhist_trident_layout *out)
{
    unsigned fits = windowed ? i->width >= width && i->height >= height : i->width == width && i->height == height;
    if (i->version != CIUKI_DRM_VERSION || i->driver != GPUHIST_TRIDENT_DRIVER_ID || !fits || !i->width ||
        !i->height || (i->color_bits != 16 && i->color_bits != 32) || (bits && bits != i->color_bits) ||
        i->color_pitch != i->depth_pitch || i->front != 0 ||
        /* round 9: bits 0-15 the staging indices, bit 16 the 5:5:5 desktop (a 16-bit mode only), nothing else */
        (i->aperture_pitch & ~(GPUHIST_TRIDENT_INFO_FRONT_X1R5G5B5 | 0xffffu)) ||
        ((i->aperture_pitch & GPUHIST_TRIDENT_INFO_FRONT_X1R5G5B5) && i->color_bits != 16))
        return E_NODEV;
    memset(out, 0, sizeof(*out));
    out->chipset = i->chipset;
    out->width = i->width;
    out->height = i->height;
    out->pitch = i->color_pitch;
    out->cpp = i->color_bits / 8u;
    out->depth_bits = i->depth_bits;
    out->back = i->back;
    out->depth = i->depth;
    out->texture = i->texture_bytes ? i->texture : 0;
    out->texture_bytes = i->texture_bytes;
    out->vram_end = i->depth + i->color_pitch * i->height;
    out->buffer[0] = i->aperture_pitch & 0xffu;
    out->buffer[1] = (i->aperture_pitch >> 8) & 0xffu;
    out->windowed = windowed;
    out->front_x1r5g5b5 = (i->aperture_pitch & GPUHIST_TRIDENT_INFO_FRONT_X1R5G5B5) != 0;
    {
        unsigned first = i->texture_bytes ? i->texture : i->back;
        if (i->heap_first != first || (unsigned long long)i->heap_first + i->heap_bytes != out->vram_end)
            return E_NODEV;
    }
    return layout_ok(out) ? 0 : E_NODEV;
}

int gpuhist_trident_wire_query(gpuhist_trident_exchange call, void *ctx, unsigned width, unsigned height,
                               unsigned bits, unsigned windowed, struct gpuhist_trident_layout *out)
{
    struct ciuki_drm_info info;
    int e;
    if (!call || !out || s.open || s.shadow) return E_INVAL;
    memset(&info, 0, sizeof(info));
    memset(&s, 0, sizeof(s));
    s.call = call;
    s.ctx = ctx;
    s.request.width = width;
    s.request.height = height;
    e = exchange(CIUKI_DRM_QUERY, windowed ? GPUHIST_TRIDENT_OPEN_WINDOWED : 0, 0, sizeof(info), &info);
    if (!e) e = layout_of(&info, width, height, bits, windowed != 0, out);
    memset(&s, 0, sizeof(s));
    return e;
}

static int open_once(unsigned token, unsigned generation, unsigned width, unsigned height, unsigned bits,
                     unsigned resource, struct ciuki_drm_info *info, struct ciuki_w32_render3d_args *a)
{
    memset(info, 0, sizeof(*info));
    memset(a, 0, sizeof(*a));
    a->header = (struct ciuki_w32_header){1, sizeof(*a), W32_RENDER3D, 0};
    a->action = CIUKI_R3D_DRM;
    a->kind = CIUKI_DRM_OPEN;
    a->token = token;
    a->generation = generation;
    a->width = width;
    a->height = height;
    a->resource = resource;
    a->format = bits;
    a->levels = bits == 32 ? 24 : 16;
    a->bytes = sizeof(*info);
    return s.call(s.ctx, a, info);
}

int gpuhist_trident_wire_open(gpuhist_trident_exchange call, void *ctx, unsigned token, unsigned generation,
                              unsigned width, unsigned height, unsigned bits, unsigned windowed,
                              struct gpuhist_trident_layout *out)
{
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a;
    struct gpuhist_trident_layout layout;
    unsigned want = windowed == 1;
    int e;
    if (!call || !out || s.open || s.shadow) return E_INVAL;
    memset(&s, 0, sizeof(s));
    s.call = call;
    s.ctx = ctx;
    s.request.token = token;
    s.request.generation = generation;
    s.request.width = width;
    s.request.height = height;
    e = open_once(token, generation, width, height, bits, want ? GPUHIST_TRIDENT_OPEN_WINDOWED : 0, &info, &a);
    if (e == E_OPNOTSUPP && windowed == 2) {
        want = 1;
        e = open_once(token, generation, width, height, bits, GPUHIST_TRIDENT_OPEN_WINDOWED, &info, &a);
    }
    if (e) { memset(&s, 0, sizeof(s)); return e; }
    s.request.context = a.context;
    s.open = 1;
    s.windowed = (int)want;
    e = layout_of(&info, width, height, bits, want, &layout);
    if (!e && info.generation != generation) e = E_NODEV;
    if (!e && layout.buffer[0] == layout.buffer[1]) e = E_NODEV;
    if (!e) e = build(&layout, 0);
    if (!e && layout.texture_bytes) {
        /* the first difference is exact only if the shadow equals the card's heap */
        e = transfer(CIUKI_DRM_READ, &s.region[0], 0, layout.texture_bytes, 0);
        if (!e) rehash(&s.region[0]);
    }
    if (e) {
        (void)gpuhist_trident_wire_close();
        return e;
    }
    *out = layout;
    return 0;
}

int gpuhist_trident_wire_probe(const struct gpuhist_trident_layout *l)
{
    int e;
    if (!l || s.open || s.shadow) return E_INVAL;
    memset(&s, 0, sizeof(s));
    e = build(l, 1);
    if (e) { release(); return e; }
    s.windowed = (int)l->windowed;
    return 0;
}

int gpuhist_trident_wire_close(void)
{
    int e = 0;
    if (s.open) e = exchange(CIUKI_DRM_CLOSE, 0, 0, 0, 0);
    release();
    return e;
}

int gpuhist_trident_wire_rebind(unsigned token, unsigned generation, unsigned long long *replayed)
{
    struct ciuki_drm_info info;
    struct gpuhist_trident_layout layout;
    struct ciuki_w32_render3d_args a, c;
    unsigned before;
    int e;
    if (!s.open || !s.shadow || s.probe || s.cpu) return E_INVAL;
    e = open_once(token, generation, s.request.width, s.request.height, s.layout.cpp * 8u,
                  s.windowed ? GPUHIST_TRIDENT_OPEN_WINDOWED : 0, &info, &a); /* not exchange(): lost must not hide it */
    if (e) return e;
    c = a;
    c.kind = CIUKI_DRM_CLOSE;
    c.bytes = 0;
    e = layout_of(&info, s.request.width, s.request.height, s.layout.cpp * 8u, (unsigned)s.windowed, &layout);
    if (!e && info.generation != generation) e = E_NODEV;
    if (!e && (layout.chipset != s.layout.chipset || layout.width != s.layout.width ||
               layout.height != s.layout.height || layout.pitch != s.layout.pitch || layout.back != s.layout.back ||
               layout.depth != s.layout.depth || layout.texture != s.layout.texture ||
               layout.texture_bytes != s.layout.texture_bytes || layout.buffer[0] == layout.buffer[1] ||
               layout.front_x1r5g5b5 != s.layout.front_x1r5g5b5))
        e = E_NODEV;
    if (e) {
        (void)s.call(s.ctx, &c, 0);
        return E_NODEV;
    }
    const struct ciuki_w32_render3d_args old = s.request;
    const unsigned old0 = s.layout.buffer[0], old1 = s.layout.buffer[1];
    const int saved_lost = s.lost;
    s.request.token = token;
    s.request.generation = generation;
    s.request.context = a.context;
    s.layout.buffer[0] = layout.buffer[0];
    s.layout.buffer[1] = layout.buffer[1];
    s.lost = 0;
    before = s.st.upload_bytes;
    /* the shadow is the authority for the texture heap: send all of it */
    e = s.layout.texture_bytes ? transfer(CIUKI_DRM_UPLOAD, &s.region[0], 0, s.layout.texture_bytes, 1) : 0;
    if (e) {
        (void)s.call(s.ctx, &c, 0);
        s.request = old;
        s.layout.buffer[0] = old0;
        s.layout.buffer[1] = old1;
        s.lost = saved_lost;
        return e;
    }
    if (s.layout.texture_bytes) rehash(&s.region[0]);
    planes_stale();
    ++s.st.rebinds;
    if (replayed) *replayed = s.st.upload_bytes - before;
    return 0;
}
