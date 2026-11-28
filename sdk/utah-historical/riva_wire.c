/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-gpuhist round 16): maps the semantic device of riva_client.h onto the CiukiOS
 * render3d DRM exchange (abi.h: CIUKI_R3D_DRM with CIUKI_DRM_OPEN/CONTROL/UPLOAD/READ/CLOSE). */
#include <string.h>
#ifdef CIUKI_UTAH_PE
/* the msvcrt prelude's <fcntl.h> (target_pe.h) and the kernel ABI header both define the O_* flags */
#undef O_ACCMODE
#undef O_APPEND
#undef O_CREAT
#undef O_EXCL
#undef O_RDONLY
#undef O_RDWR
#undef O_TRUNC
#undef O_WRONLY
#endif
#ifdef CIUKI_UTAH_PE
#define _WIN32 1
#endif
#include "../../src/kernel/include/ciuki/abi.h"
#ifdef CIUKI_UTAH_PE
#undef _WIN32
#endif
#include "riva_wire.h"
#include "riva_drm.h"

#define E_INVAL (-22)
#define E_NODEV (-19)
#define E_OPNOTSUPP (-95)

_Static_assert(CIUKI_RIVA_REGION_TEXTURE == CIUKI_DRM_TEXTURE, "texture region");
_Static_assert(CIUKI_RIVA_REGION_FRONT == CIUKI_DRM_FRONT, "front region");
_Static_assert(CIUKI_RIVA_REGION_BACK == CIUKI_DRM_BACK, "back region");
_Static_assert(CIUKI_RIVA_REGION_DEPTH == CIUKI_DRM_DEPTH, "depth region");

static struct {
    ciuki_riva_exchange call;
    void *ctx;
    struct ciuki_w32_render3d_args request; /* token, generation, size, context */
    struct ciuki_riva_layout layout;        /* what the session was built for (rebinding keeps it) */
    int open, lost;
    int windowed;                           /* round 20: opened through a window drawable */
} s;

static int exchange_reply(unsigned kind, unsigned resource, unsigned format, unsigned bytes, void *data,
                          struct ciuki_w32_render3d_args *reply)
{
    struct ciuki_w32_render3d_args a;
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
    /* round 18: a lost session discards everything but its CLOSE; the first -EACCES on a lease-bound
     * request of an open session is the revoke (the kernel ended it) */
    if (s.lost && kind != CIUKI_DRM_CLOSE) return 0;
    {
        int e = s.call(s.ctx, &a, data);
        if (e == -13 && s.open && kind != CIUKI_DRM_CLOSE) {
            s.lost = 1;
            return 0;
        }
        if (reply) *reply = a;
        return e;
    }
}
static int exchange(unsigned kind, unsigned resource, unsigned format, unsigned bytes, void *data)
{
    return exchange_reply(kind, resource, format, bytes, data, 0);
}

static int dev_submit(void *ctx, const void *pairs, unsigned bytes)
{
    (void)ctx;
    return exchange(CIUKI_DRM_CONTROL, CIUKI_RIVA_CMD_SUBMIT, 0, bytes, (void *)pairs);
}
static int dev_idle(void *ctx)
{
    (void)ctx;
    return exchange(CIUKI_DRM_CONTROL, CIUKI_RIVA_CMD_IDLE, 0, 0, 0);
}
static int dev_upload(void *ctx, unsigned region, unsigned offset, const void *data, unsigned bytes)
{
    (void)ctx;
    return exchange(CIUKI_DRM_UPLOAD, offset, region, bytes, (void *)data);
}
static int dev_read(void *ctx, unsigned region, unsigned offset, void *data, unsigned bytes)
{
    (void)ctx;
    return exchange(CIUKI_DRM_READ, offset, region, bytes, data);
}

static void make_device(struct ciuki_riva_device *dev)
{
    memset(dev, 0, sizeof(*dev));
    dev->submit = dev_submit;
    dev->idle = dev_idle;
    dev->upload = dev_upload;
    dev->read = dev_read;
}

/* `width`/`height`: the lease's mode (the planes are exactly that size), or for a window the drawable's size, which
 * the answer's screen layout has to contain (the planes are screen sized, the window sits at their origin). */
static int layout_of(const struct ciuki_drm_info *i, unsigned width, unsigned height, int windowed,
                     struct ciuki_riva_layout *out)
{
    unsigned long long end = (unsigned long long)i->heap_first + i->heap_bytes;
    if (i->version != CIUKI_DRM_VERSION || i->driver != CIUKI_RIVA_DRIVER_ID ||
        i->chipset != CIUKI_RIVA_CHIPSET || !width || !height ||
        (windowed ? (width > i->width || height > i->height) : (i->width != width || i->height != height)) ||
        i->color_bits != 16 || i->depth_bits != 16 || i->color_pitch != i->depth_pitch ||
        end > 0x1000000ull)
        return E_NODEV;
    out->width = i->width;
    out->height = i->height;
    out->bpp = 15;
    out->pitch = i->color_pitch;
    /* Round 22 (front-buffer drawing in a window context): a window's front plane is the SCREEN, which the client may neither
     * draw on (those pixels are the desktop's) nor read; the family has one picture per window, the back plane, which the
     * kernel's PRESENT_WINDOW copies into the desktop's boxes. The client's layout therefore names that plane for its front
     * buffer too: a context that draws or reads the front buffer (a single-buffered one, or glDrawBuffer(GL_FRONT) of a double
     * buffered one) works on the picture the next present shows, which is what a Windows 98 window of this class showed after
     * glFlush (opengl32 presents a front-buffer flush through the same PRESENT_WINDOW). The lease layout is untouched. */
    out->front = windowed ? i->back : i->front;
    out->back = i->back;
    out->depth = i->depth;
    out->texture = i->texture;
    out->texture_bytes = i->texture_bytes;
    out->usable_bytes = (unsigned)end;
    return 0;
}

int ciuki_riva_drm_query(ciuki_riva_exchange call, void *ctx, unsigned width, unsigned height,
                         struct ciuki_riva_layout *out)
{
    struct ciuki_drm_info info;
    int e;
    if (!call || !out || s.open) return E_INVAL;
    memset(&info, 0, sizeof(info));
    memset(&s, 0, sizeof(s));
    s.call = call;
    s.ctx = ctx;
    s.request.width = width;
    s.request.height = height;
    e = exchange(CIUKI_DRM_QUERY, 0, 0, sizeof(info), &info);
    if (!e) e = layout_of(&info, width, height, 0, out);
    memset(&s, 0, sizeof(s));
    return e;
}

static int open_session(ciuki_riva_exchange call, void *ctx, unsigned token, unsigned generation,
                        unsigned width, unsigned height, int windowed, struct ciuki_riva_config *out)
{
    struct ciuki_drm_info info;
    struct ciuki_riva_layout layout;
    struct ciuki_riva_device dev;
    struct ciuki_w32_render3d_args a;
    int e;
    if (!call || !out || s.open) return E_INVAL;
    memset(&s, 0, sizeof(s));
    s.call = call;
    s.ctx = ctx;
    s.request.token = token;
    s.request.generation = generation;
    s.request.width = width;
    s.request.height = height;
    s.windowed = windowed;
    memset(&info, 0, sizeof(info));
    memset(&a, 0, sizeof(a));
    a.header = (struct ciuki_w32_header){1, sizeof(a), W32_RENDER3D, 0};
    a.action = CIUKI_R3D_DRM;
    a.kind = CIUKI_DRM_OPEN;
    a.token = token;
    a.generation = generation;
    a.width = width;
    a.height = height;
    a.format = 16;
    a.levels = 16;
    a.resource = windowed ? CIUKI_RIVA_OPEN_WINDOWED : 0;
    a.bytes = sizeof(info);
    e = call(ctx, &a, &info);
    if (e) { memset(&s, 0, sizeof(s)); return e; }
    s.request.context = a.context;
    s.open = 1;
    e = layout_of(&info, width, height, windowed, &layout);
    if (!e && info.generation != generation) e = E_NODEV;
    if (!e) {
        make_device(&dev);
        s.layout = layout;
        e = ciuki_riva_client_create(&dev, &layout, out);
        if (!e) out->windowed = windowed != 0;
    }
    if (e) (void)ciuki_riva_drm_close();
    return e;
}

int ciuki_riva_drm_open(ciuki_riva_exchange call, void *ctx, unsigned token, unsigned generation,
                        unsigned width, unsigned height, struct ciuki_riva_config *out)
{
    return open_session(call, ctx, token, generation, width, height, 0, out);
}
int ciuki_riva_drm_open_window(ciuki_riva_exchange call, void *ctx, unsigned token, unsigned generation,
                               unsigned width, unsigned height, struct ciuki_riva_config *out)
{
    return open_session(call, ctx, token, generation, width, height, 1, out);
}
int ciuki_riva_drm_windowed(void) { return s.open && s.windowed; }

int ciuki_riva_drm_present_window(unsigned plane, unsigned out[4])
{
    struct ciuki_w32_render3d_args reply;
    int e;
    if (out) out[0] = out[1] = out[2] = out[3] = 0;
    if (!s.open || !s.windowed || (plane != CIUKI_DRM_FRONT && plane != CIUKI_DRM_BACK)) return E_INVAL;
    memset(&reply, 0, sizeof(reply));
    e = exchange_reply(CIUKI_DRM_PRESENT_WINDOW, plane, 0, 0, 0, &reply);
    if (!e && out && !s.lost) {
        out[0] = reply.levels;       /* boxes copied */
        out[1] = reply.ordinal_lo;   /* the drawable's stamp */
        out[2] = reply.width;        /* the drawable's size now */
        out[3] = reply.height;
    }
    return e;
}

int ciuki_riva_drm_lost(void) { return s.open && s.lost; }

int ciuki_riva_drm_rebind(unsigned token, unsigned generation, unsigned long long *replayed)
{
    struct ciuki_drm_info info;
    struct ciuki_riva_layout layout;
    struct ciuki_riva_device dev;
    struct ciuki_w32_render3d_args a, c;
    int e;
    if (!s.open) return E_INVAL;
    memset(&info, 0, sizeof(info));
    memset(&a, 0, sizeof(a));
    a.header = (struct ciuki_w32_header){1, sizeof(a), W32_RENDER3D, 0};
    a.action = CIUKI_R3D_DRM;
    a.kind = CIUKI_DRM_OPEN;
    a.token = token;
    a.generation = generation;
    a.width = s.request.width;
    a.height = s.request.height;
    a.format = 16;
    a.levels = 16;
    a.resource = s.windowed ? CIUKI_RIVA_OPEN_WINDOWED : 0;
    a.bytes = sizeof(info);
    e = s.call(s.ctx, &a, &info);          /* not exchange(): the old session's lost flag must not hide it */
    if (e) return e;
    c = a;
    c.kind = CIUKI_DRM_CLOSE;
    c.bytes = 0;
    e = layout_of(&info, s.request.width, s.request.height, s.windowed, &layout);
    if (!e && info.generation != generation) e = E_NODEV;
    if (!e && memcmp(&layout, &s.layout, sizeof(layout))) e = E_NODEV;
    if (e) {
        (void)s.call(s.ctx, &c, 0);
        return E_NODEV;
    }
    make_device(&dev);
    {
        int saved = s.lost;
        unsigned long long bytes = 0;
        unsigned oldtoken = s.request.token, oldgen = s.request.generation, oldctx = s.request.context;
        s.request.token = token;
        s.request.generation = generation;
        s.request.context = a.context;
        s.lost = 0;
        e = ciuki_riva_client_rebind(&dev, &layout, &bytes);
        if (e) {
            /* nothing half-bound: the new session goes back and the old tuple (lost) stays */
            (void)s.call(s.ctx, &c, 0);
            s.request.token = oldtoken;
            s.request.generation = oldgen;
            s.request.context = oldctx;
            s.lost = saved;
            return e;
        }
        if (replayed) *replayed = bytes;
    }
    return 0;
}

int ciuki_riva_drm_close(void)
{
    int e;
    if (!s.open) return 0;
    ciuki_riva_client_destroy();
    e = exchange(CIUKI_DRM_CLOSE, 0, 0, 0, 0);
    memset(&s, 0, sizeof(s));
    return e;
}
