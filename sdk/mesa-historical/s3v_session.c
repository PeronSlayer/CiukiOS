/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-gpuhist round 20): the client library of the ViRGE 3D session; see s3v_session.h. Freestanding
 * apart from calloc/free/memcpy/memcmp/memset. Kernel side: src/kernel/drivers/video/s3virge/s3v_3d_drm.c. */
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
#include "s3v_wire.h"
#include "s3v_session.h"

#define E_PERM (-1)
#define E_NOMEM (-12)
#define E_ACCES (-13)
#define E_BUSY (-16)
#define E_NODEV (-19)
#define E_INVAL (-22)
#define E_OPNOTSUPP (-95)
#define PAGE 4096u
#define PLANES 3u
#define CURSOR_TAIL 1024u          /* the original DDX keeps the last 1 KiB of video memory for the cursor */
#define MAX_VRAM 0x800000u

_Static_assert(GPUHIST_S3V_REGION_TEXTURE == CIUKI_DRM_TEXTURE, "texture region");
_Static_assert(GPUHIST_S3V_REGION_FRONT == CIUKI_DRM_FRONT, "front region");
_Static_assert(GPUHIST_S3V_REGION_BACK == CIUKI_DRM_BACK, "back region");
_Static_assert(GPUHIST_S3V_REGION_DEPTH == CIUKI_DRM_DEPTH, "depth region");

static struct {
    gpuhist_s3v_exchange call;
    void *ctx;
    struct ciuki_w32_render3d_args request;       /* token, generation, size, context */
    struct gpuhist_s3v_layout layout;
    int open, lost, probe, windowed, error, refusal;
    unsigned char *shadow, *staging[GPUHIST_S3V_BUFFERS];
    unsigned shadow_bytes;
    unsigned *hash;                                /* per 4 KiB page of the texture heap: the last synced content */
    unsigned pages;
    int texture_armed;
    int stale[PLANES], dirty[PLANES];
    unsigned dirty_lo[PLANES], dirty_hi[PLANES];   /* plane-relative bytes, [lo, hi) */
    struct gpuhist_s3v_stats st;
} s;

void gpuhist_s3v_wire_stats(struct gpuhist_s3v_stats *out) { *out = s.st; }
int gpuhist_s3v_wire_error(void) { return s.error; }
int gpuhist_s3v_wire_take_refusal(void)
{
    int r = s.refusal;
    s.refusal = 0;
    return r;
}
int gpuhist_s3v_wire_live(void) { return s.shadow != 0; }
int gpuhist_s3v_wire_windowed(void) { return s.shadow != 0 && s.windowed; }
int gpuhist_s3v_wire_lost(void) { return s.open && s.lost; }
unsigned char *gpuhist_s3v_wire_shadow(unsigned *bytes)
{
    if (bytes) *bytes = s.shadow_bytes;
    return s.shadow;
}
unsigned char *gpuhist_s3v_wire_staging(unsigned slot)
{
    return slot < GPUHIST_S3V_BUFFERS ? s.staging[slot] : 0;
}
const struct gpuhist_s3v_layout *gpuhist_s3v_wire_layout(void) { return s.shadow ? &s.layout : 0; }

static int fail(int e)
{
    if (e) {
        ++s.st.errors;
        if (!s.error) s.error = e;
    }
    return e;
}
/* fx-gpuhist round 27: a refused or failed presentation (PRESENT_PLANE, PRESENT_WINDOW) fails that request only and is
 * returned to the caller (opengl32: the frame is not shown; DirectDraw reports DDERR_SURFACELOST and the application
 * restores), as the shared classic device does (sdk/mesa/device.c cm_device_present_plane returns the exchange's error
 * and records no device error). It does not become the session's sticky error, which cm_get_cost reports for every
 * later call (opengl32 then raises GL_INVALID_OPERATION after each GL call, glGetError included); a fault that ends
 * the session is seen by the next stream request, which the kernel refuses. */
static int presented(int e)
{
    if (e) ++s.st.errors;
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
static unsigned plane_offset(unsigned plane)
{
    return plane == GPUHIST_S3V_PLANE_FRONT ? 0u : plane == GPUHIST_S3V_PLANE_BACK ? s.layout.back : s.layout.depth;
}
static unsigned plane_region(unsigned plane)
{
    return plane == GPUHIST_S3V_PLANE_FRONT ? GPUHIST_S3V_REGION_FRONT :
           plane == GPUHIST_S3V_PLANE_BACK ? GPUHIST_S3V_REGION_BACK : GPUHIST_S3V_REGION_DEPTH;
}
static unsigned plane_bytes(void) { return s.layout.pitch * s.layout.height; }

/* Transfers in records of at most GPUHIST_S3V_TRANSFER_BYTES; `base` is the region's offset in the shadow. */
static int upload(unsigned region, unsigned base, unsigned offset, unsigned bytes)
{
    while (bytes) {
        unsigned n = bytes < GPUHIST_S3V_TRANSFER_BYTES ? bytes : GPUHIST_S3V_TRANSFER_BYTES;
        int e = exchange(CIUKI_DRM_UPLOAD, offset, region, n, s.shadow + base + offset);
        if (e) return fail(e);
        ++s.st.uploads;
        s.st.upload_bytes += n;
        offset += n;
        bytes -= n;
    }
    return 0;
}
static int read_back(unsigned region, unsigned base, unsigned offset, unsigned bytes)
{
    while (bytes) {
        unsigned n = bytes < GPUHIST_S3V_TRANSFER_BYTES ? bytes : GPUHIST_S3V_TRANSFER_BYTES;
        int e = exchange(CIUKI_DRM_READ, offset, region, n, s.shadow + base + offset);
        if (e) return fail(e);
        ++s.st.reads;
        s.st.read_bytes += n;
        offset += n;
        bytes -= n;
    }
    return 0;
}

static void rehash(void)
{
    unsigned i;
    for (i = 0; i < s.pages; ++i) {
        unsigned n = s.layout.texture_bytes - i * PAGE < PAGE ? s.layout.texture_bytes - i * PAGE : PAGE;
        s.hash[i] = page_hash(s.shadow + s.layout.texture + i * PAGE, n);
    }
}

/* The texture heap's pages whose content changed since the last sync, in runs. */
static int sync_texture(void)
{
    unsigned page = 0, bytes = s.layout.texture_bytes;
    if (!s.texture_armed) return 0;
    ++s.st.diffs;
    while (page < s.pages) {
        unsigned n = bytes - page * PAGE < PAGE ? bytes - page * PAGE : PAGE;
        if (page_hash(s.shadow + s.layout.texture + page * PAGE, n) != s.hash[page]) {
            unsigned run = page, end, off, len;
            int e;
            for (end = page + 1; end < s.pages; ++end) {
                unsigned m = bytes - end * PAGE < PAGE ? bytes - end * PAGE : PAGE;
                if (page_hash(s.shadow + s.layout.texture + end * PAGE, m) == s.hash[end]) break;
            }
            off = run * PAGE;
            len = end * PAGE > bytes ? bytes - off : (end - run) * PAGE;
            e = upload(GPUHIST_S3V_REGION_TEXTURE, s.layout.texture, off, len);
            if (e) return e;
            for (; run < end; ++run) {
                unsigned m = bytes - run * PAGE < PAGE ? bytes - run * PAGE : PAGE;
                s.hash[run] = page_hash(s.shadow + s.layout.texture + run * PAGE, m);
            }
            page = end;
        } else
            ++page;
    }
    s.texture_armed = 0;
    return 0;
}
static int sync_planes(void)
{
    unsigned p;
    for (p = 0; p < PLANES; ++p) {
        if (s.dirty[p]) {
            unsigned lo = s.dirty_lo[p] & ~3u, hi = (s.dirty_hi[p] + 3u) & ~3u;
            int e;
            if (hi > plane_bytes()) hi = plane_bytes();
            e = upload(plane_region(p), plane_offset(p), lo, hi - lo);
            if (e) return e;
            s.dirty[p] = 0;
        }
    }
    return 0;
}
/* Everything written by the CPU reaches the card before a stream that may read it. */
static int sync_up(void)
{
    int e;
    if (s.probe) return 0;
    e = sync_texture();
    return e ? e : sync_planes();
}

void gpuhist_s3v_wire_texture_touch(void) { s.texture_armed = 1; }

int gpuhist_s3v_wire_cpu_plane(unsigned plane, unsigned first, unsigned last)
{
    if (!s.shadow || plane >= PLANES || first >= last || last > plane_bytes()) return fail(E_INVAL);
    /* a windowed session never reads or writes the screen plane through the CPU: those pixels are the desktop's
     * and the other windows' (the kernel refuses the transfer) */
    if (plane == GPUHIST_S3V_PLANE_FRONT && s.windowed) return E_PERM;
    if (s.stale[plane] && !s.probe) {
        /* rows the CPU already changed were uploaded by the stream that made the plane stale */
        int e = read_back(plane_region(plane), plane_offset(plane), 0, plane_bytes());
        if (e) return e;
    }
    s.stale[plane] = 0;
    ++s.st.cpu_planes;
    if (!s.dirty[plane]) {
        s.dirty[plane] = 1;
        s.dirty_lo[plane] = first;
        s.dirty_hi[plane] = last;
    } else {
        if (first < s.dirty_lo[plane]) s.dirty_lo[plane] = first;
        if (last > s.dirty_hi[plane]) s.dirty_hi[plane] = last;
    }
    return 0;
}

int gpuhist_s3v_wire_submit(unsigned slot, unsigned bytes, const void *sarea, unsigned sarea_bytes)
{
    struct gpuhist_s3v_wire_submit w;
    unsigned p;
    int e;
    if (!s.shadow || slot >= GPUHIST_S3V_BUFFERS || !bytes || bytes > GPUHIST_S3V_BUFFER_BYTES || (bytes & 3u) ||
        (sarea && sarea_bytes != GPUHIST_S3V_SAREA_BYTES))
        return fail(E_INVAL);
    if (s.probe) return fail(E_ACCES);
    e = sync_up();
    if (e) return e;
    e = exchange(CIUKI_DRM_UPLOAD, 0, GPUHIST_S3V_REGION_STAGING + slot, bytes, s.staging[slot]);
    if (e) return fail(e);
    memset(&w, 0, sizeof(w));
    w.index = s.layout.buffer[slot];
    w.bytes = bytes;
    w.vertex_prim = -1;
    if (sarea) memcpy(w.sarea, sarea, sizeof(w.sarea));
    e = exchange(CIUKI_DRM_CONTROL, GPUHIST_S3V_CMD_SUBMIT, 0, sizeof(w), &w);
    ++s.st.submits;
    s.st.submit_bytes += bytes;
    /* a failed or accepted stream may have written the planes: the CPU copy is stale */
    for (p = 0; p < PLANES; ++p) s.stale[p] = 1;
    /* fx-gpuhist round 28 (lead decision a, C): the kernel refused this stream (-EINVAL: its verifier, before any
     * hardware write, or a malformed request record; shared DRI1 core rule of round 23, as Linux DRM returns -EINVAL to
     * the ioctl and keeps the device). The refusal fails this request only: counted, returned to the transport, which
     * drops the stream and goes on; it is not the session's sticky error (cm_get_cost reports that one after every GL
     * call). A real fault (-EIO: hang, timeout, bus/DMA error) still ends the session as before. */
    if (e == E_INVAL) {
        ++s.st.errors;
        ++s.st.refused;
        s.refusal = 1;
        return e;
    }
    return fail(e);
}
int gpuhist_s3v_wire_idle(void)
{
    int e;
    if (!s.shadow) return fail(E_INVAL);
    if (s.probe) return 0;
    /* what the CPU wrote (texels, software-fallback pixels of a plane) reaches the card before the drain is
     * reported, so a frame that ends without a further stream (software drawing then glFinish) is complete */
    e = sync_up();
    if (e) return e;
    ++s.st.idles;
    return fail(exchange(CIUKI_DRM_CONTROL, GPUHIST_S3V_CMD_IDLE, 0, 0, 0));
}
/* The original driver's lock for CPU access ("simple lock" / "flush lock", ioctl 0x4a/0x4b): the engine is drained
 * so the CPU sees what the stream wrote. Nothing is uploaded: what the CPU wrote reaches the card before the next
 * stream, swap, finish or present, not at every span begin. */
int gpuhist_s3v_wire_drain(void)
{
    if (!s.shadow) return fail(E_INVAL);
    if (s.probe) return 0;
    ++s.st.idles;
    return fail(exchange(CIUKI_DRM_CONTROL, GPUHIST_S3V_CMD_IDLE, 0, 0, 0));
}
int gpuhist_s3v_wire_swap(void)
{
    int e;
    unsigned p;
    if (!s.shadow) return fail(E_INVAL);
    if (s.probe) return fail(E_ACCES);
    if (s.windowed) return fail(E_OPNOTSUPP);       /* a window's swap is PRESENT_WINDOW */
    e = sync_up();
    if (e) return e;
    e = exchange(CIUKI_DRM_CONTROL, GPUHIST_S3V_CMD_SWAP, 0, 0, 0);
    ++s.st.swaps;
    for (p = 0; p < PLANES; ++p) s.stale[p] = 1;
    return fail(e);
}
/* fx-gpuhist round 26: PRESENT_PLANE of the leased screen (WineD3D's DirectDraw Flip through cm_device_present_plane): the
 * kernel shows BACK through its own swap (s3v_3d_drm.c drm_present_plane) and copies nothing for FRONT, the scanout. */
int gpuhist_s3v_wire_present_plane(unsigned plane)
{
    struct ciuki_w32_render3d_args a;
    int e;
    unsigned p;
    if (!s.shadow || (plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK)) return fail(E_INVAL);
    if (s.probe) return fail(E_ACCES);
    if (s.windowed) return fail(E_OPNOTSUPP);       /* a window's present is PRESENT_WINDOW */
    e = sync_up();
    if (e) return e;
    memset(&a, 0, sizeof(a));
    a.header = (struct ciuki_w32_header){1, sizeof(a), W32_RENDER3D, 0};
    a.action = CIUKI_R3D_DRM;
    a.kind = CIUKI_DRM_PRESENT_PLANE;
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
    if (plane == CIUKI_DRM_BACK) {
        ++s.st.swaps;
        for (p = 0; p < PLANES; ++p) s.stale[p] = 1;
    }
    return presented(e);
}
int gpuhist_s3v_wire_present_window(unsigned plane, unsigned out[4])
{
    struct ciuki_w32_render3d_args a;
    int e;
    if (!s.shadow || !s.windowed || (plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK)) return fail(E_INVAL);
    if (s.probe) return fail(E_ACCES);
    e = sync_up();
    if (e) return e;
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
    return presented(e);
}

static void release(void)
{
    unsigned i;
    free(s.shadow);
    free(s.hash);
    for (i = 0; i < GPUHIST_S3V_BUFFERS; ++i) free(s.staging[i]);
    memset(&s, 0, sizeof(s));
}

static int layout_ok(const struct gpuhist_s3v_layout *l)
{
    unsigned long long plane;
    if (!l->width || !l->height || l->pitch < l->width * 2u || (l->pitch & 7u) || !l->texture_bytes ||
        l->texture_bytes < PAGE || l->vram_end > MAX_VRAM || l->vram_end != l->texture + l->texture_bytes ||
        (l->texture & 7u))
        return 0;
    plane = (unsigned long long)l->pitch * l->height;
    /* the front plane is the display's own (offset 0); the back and depth planes lie above it and inside the
     * addressable memory */
    return l->back >= plane && l->depth >= plane && l->back + plane <= l->vram_end && l->depth + plane <= l->vram_end;
}

static int build(const struct gpuhist_s3v_layout *l, int probe)
{
    unsigned i;
    if (!layout_ok(l)) return E_NODEV;
    s.layout = *l;
    s.probe = probe;
    s.shadow_bytes = l->vram_end + CURSOR_TAIL;
    s.shadow = calloc(1, s.shadow_bytes);
    s.pages = (l->texture_bytes + PAGE - 1u) / PAGE;
    s.hash = calloc(s.pages, sizeof(unsigned));
    for (i = 0; i < GPUHIST_S3V_BUFFERS; ++i) s.staging[i] = calloc(1, GPUHIST_S3V_BUFFER_BYTES);
    if (!s.shadow || !s.hash || !s.staging[0] || !s.staging[1]) return E_NOMEM;
    for (i = 0; i < PLANES; ++i) s.stale[i] = !probe; /* nothing of the planes is known yet */
    return 0;
}

static int layout_of(const struct ciuki_drm_info *i, unsigned width, unsigned height, unsigned windowed,
                     struct gpuhist_s3v_layout *out)
{
    unsigned long long end = (unsigned long long)i->heap_first + i->heap_bytes;
    unsigned fits = windowed ? i->width >= width && i->height >= height : i->width == width && i->height == height;
    if (i->version != CIUKI_DRM_VERSION || i->driver != GPUHIST_S3V_DRIVER_ID || i->chipset != GPUHIST_S3V_CHIPSET ||
        !fits || !i->width || !i->height || i->color_bits != 16 || i->depth_bits != 16 ||
        i->color_pitch != i->depth_pitch || i->front != 0 || i->heap_first != i->back || end > MAX_VRAM ||
        end != (unsigned long long)i->texture + i->texture_bytes)
        return E_NODEV;
    memset(out, 0, sizeof(*out));
    out->width = i->width;
    out->height = i->height;
    out->pitch = i->color_pitch;
    out->back = i->back;
    out->depth = i->depth;
    out->texture = i->texture;
    out->texture_bytes = i->texture_bytes;
    out->vram_end = (unsigned)end;
    out->buffer[0] = i->aperture_pitch & 0xffu;
    out->buffer[1] = (i->aperture_pitch >> 8) & 0xffu;
    out->windowed = windowed;
    return 0;
}

int gpuhist_s3v_wire_query(gpuhist_s3v_exchange call, void *ctx, unsigned width, unsigned height, unsigned windowed,
                           struct gpuhist_s3v_layout *out)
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
    e = exchange(CIUKI_DRM_QUERY, windowed ? GPUHIST_S3V_OPEN_WINDOWED : 0, 0, sizeof(info), &info);
    if (!e) e = layout_of(&info, width, height, windowed != 0, out);
    memset(&s, 0, sizeof(s));
    return e;
}

static int open_once(unsigned token, unsigned generation, unsigned width, unsigned height, unsigned resource,
                     struct ciuki_drm_info *info, struct ciuki_w32_render3d_args *a)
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
    a->format = 16;
    a->levels = 16;
    a->bytes = sizeof(*info);
    return s.call(s.ctx, a, info);
}

int gpuhist_s3v_wire_open(gpuhist_s3v_exchange call, void *ctx, unsigned token, unsigned generation, unsigned width,
                          unsigned height, unsigned windowed, struct gpuhist_s3v_layout *out)
{
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a;
    struct gpuhist_s3v_layout layout;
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
    e = open_once(token, generation, width, height, want ? GPUHIST_S3V_OPEN_WINDOWED : 0, &info, &a);
    if (e == E_OPNOTSUPP && windowed == 2) {
        want = 1;
        e = open_once(token, generation, width, height, GPUHIST_S3V_OPEN_WINDOWED, &info, &a);
    }
    if (e) { memset(&s, 0, sizeof(s)); return e; }
    s.request.context = a.context;
    s.open = 1;
    s.windowed = (int)want;
    e = layout_of(&info, width, height, want, &layout);
    if (!e && info.generation != generation) e = E_NODEV;
    if (!e && (!layout.buffer[0] && !layout.buffer[1])) e = E_NODEV;
    if (!e && layout.buffer[0] == layout.buffer[1]) e = E_NODEV;
    if (!e) e = build(&layout, 0);
    if (!e) {
        /* the first diff is exact only if the shadow equals the card's heap */
        e = read_back(GPUHIST_S3V_REGION_TEXTURE, layout.texture, 0, layout.texture_bytes);
        if (!e) rehash();
    }
    if (e) {
        (void)gpuhist_s3v_wire_close();
        return e;
    }
    *out = layout;
    return 0;
}

int gpuhist_s3v_wire_probe(const struct gpuhist_s3v_layout *l)
{
    int e;
    if (!l || s.open || s.shadow) return E_INVAL;
    memset(&s, 0, sizeof(s));
    e = build(l, 1);
    if (e) { release(); return e; }
    s.windowed = (int)l->windowed;
    rehash();
    return 0;
}

int gpuhist_s3v_wire_close(void)
{
    int e = 0;
    if (s.open) e = exchange(CIUKI_DRM_CLOSE, 0, 0, 0, 0);
    release();
    return e;
}

int gpuhist_s3v_wire_rebind(unsigned token, unsigned generation, unsigned long long *replayed)
{
    struct ciuki_drm_info info;
    struct gpuhist_s3v_layout layout;
    struct ciuki_w32_render3d_args a, c;
    unsigned i, before;
    int e;
    if (!s.open || !s.shadow || s.probe) return E_INVAL;
    e = open_once(token, generation, s.request.width, s.request.height,
                  s.windowed ? GPUHIST_S3V_OPEN_WINDOWED : 0, &info, &a);   /* not exchange(): the lost flag must not hide it */
    if (e) return e;
    c = a;
    c.kind = CIUKI_DRM_CLOSE;
    c.bytes = 0;
    e = layout_of(&info, s.request.width, s.request.height, (unsigned)s.windowed, &layout);
    if (!e && info.generation != generation) e = E_NODEV;
    if (!e) {
        /* the same geometry and heap; the buffer indices are the new session's */
        if (layout.width != s.layout.width || layout.height != s.layout.height || layout.pitch != s.layout.pitch ||
            layout.back != s.layout.back || layout.depth != s.layout.depth || layout.texture != s.layout.texture ||
            layout.texture_bytes != s.layout.texture_bytes || layout.vram_end != s.layout.vram_end ||
            layout.buffer[0] == layout.buffer[1])
            e = E_NODEV;
    }
    if (e) {
        (void)s.call(s.ctx, &c, 0);
        return E_NODEV;
    }
    {
        int saved_lost = s.lost;
        unsigned old_token = s.request.token, old_gen = s.request.generation, old_ctx = s.request.context;
        unsigned old_buf0 = s.layout.buffer[0], old_buf1 = s.layout.buffer[1];
        s.request.token = token;
        s.request.generation = generation;
        s.request.context = a.context;
        s.layout.buffer[0] = layout.buffer[0];
        s.layout.buffer[1] = layout.buffer[1];
        s.lost = 0;
        before = s.st.upload_bytes;
        /* The shadow is the authority for the texture heap: send all of it, then the diff baseline is the shadow. */
        e = upload(GPUHIST_S3V_REGION_TEXTURE, s.layout.texture, 0, s.layout.texture_bytes);
        if (!e) {
            rehash();
            s.texture_armed = 0;
            /* CPU-written plane rows that never reached the old card are real pixels: send them now, then the
             * planes are the new card's (every plane is read back at its next CPU access). */
            e = sync_planes();
        }
        if (e) {
            /* nothing half-bound: the new session goes back and the old tuple (lost) stays */
            (void)s.call(s.ctx, &c, 0);
            s.request.token = old_token;
            s.request.generation = old_gen;
            s.request.context = old_ctx;
            s.layout.buffer[0] = old_buf0;
            s.layout.buffer[1] = old_buf1;
            s.lost = saved_lost;
            return e;
        }
    }
    for (i = 0; i < PLANES; ++i) s.stale[i] = 1;
    ++s.st.rebinds;
    if (replayed) *replayed = s.st.upload_bytes - before;
    return 0;
}
