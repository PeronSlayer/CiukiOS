/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 4: host tests of the KMS object core in the shared Linux
 * DRM layer (docs/design/gpu-platform-complete.md 13.2, lead decision D3),
 * built by tests/host/test_linuxdrm.py from the same objects as the
 * kernel layer, with the "ciukikms" module (linuxdrm/round4_kms.c).
 *
 * - PROVIDER: the upstream KMS ioctls as a KMS DDX (the DRM master) uses
 *   them: GETRESOURCES, GETCONNECTOR (the module's probe), the universal
 *   planes, CREATE_DUMB, ADDFB2, SETCRTC (the atomic helpers' legacy
 *   path), ATOMIC TEST_ONLY, PAGE_FLIP, RMFB (the CRTC turned off), and
 *   the CiukiOS owner's in-kernel client (linuxdrm_kms_*: outputs, a mode
 *   with its scanout view, suspend/resume around a DOS session, off), one
 *   owner at a time; hotplug events reach the platform's hook.
 * - OBJECTS: the same module's objects are readable, every commit ioctl
 *   answers -EACCES, its own in-kernel commits (legacy set_config, atomic
 *   disable_all) are refused by the wrapped entry points, the hardware is
 *   never touched, the owner's client is refused.
 * - A record without a policy binds as OBJECTS (the D3 default, recorded);
 *   PROVIDER without LINUXDRM_SVC_KMS and an unknown policy are refused
 *   before the probe; unbind leaves no allocation. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <linux/types.h>
#include <asm/ioctl.h>
#include "third_party/linux-drm-6.1.100/include/uapi/drm/drm.h"
#include "third_party/linux-drm-6.1.100/include/uapi/drm/drm_fourcc.h"
#include "src/kernel/drivers/video/linuxdrm/linuxdrm.h"
#include "tests/host/linuxdrm/round4_kms.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static long long allocs;
static bool fail_next_alloc;
static void *p_alloc(void *c, size_t n) {
    (void)c;
    if (fail_next_alloc) { fail_next_alloc=false; return NULL; }
    void *p = calloc(1, n); if (p) allocs++; return p;
}
static void p_free(void *c, void *p) { (void)c; if (p) allocs--; free(p); }
static uint64_t clock_ns = 1000000000ull;
static linuxdrm_u64 p_now(void *c) { (void)c; return clock_ns; }
static void p_delay(void *c, unsigned us) { (void)c; clock_ns += us * 1000ull; }
static void p_step(void *c) { (void)c; clock_ns += 1000000; }
static char last_log[256];
static unsigned warns_logged, defaults_logged;
static void p_log(void *c, const char *line)
{
    (void)c;
    snprintf(last_log, sizeof(last_log), "%s", line);
    if (strstr(line, "no mode policy declared: OBJECTS (D3 default")) defaults_logged++;
    if (strstr(line, "WARN") || strstr(line, "BUG")) { warns_logged++; printf("  [layer] %s\n", line); }
    else if (getenv("LINUXDRM_TEST_VERBOSE")) printf("  [layer] %s\n", line);
}
static unsigned hotplugs;
static uint32_t hotplug_connector = 0xffffffffu;
static void p_hotplug(void *c, uint32_t connector) { (void)c; hotplugs++; hotplug_connector = connector; }
static const struct linuxdrm_platform platform = {
    .alloc = p_alloc, .free = p_free, .now_ns = p_now, .delay_us = p_delay, .step = p_step, .log = p_log,
    .hotplug = p_hotplug,
};

/* ---- the calling process's memory ----------------------------------------- */
#define UBASE 0x10000000u
static unsigned char umem[1u << 20];
static uint32_t ubrk = UBASE;
/* struct linuxdrm_user carries 64-bit addresses (fx-svga N-S1, merged in
 * round 5): this harness's 32-bit user window. */
static int u_read(void *ctx, void *dst, linuxdrm_u64 a, uint32_t n)
{
    (void)ctx;
    if (a < UBASE || n > sizeof(umem) || a - UBASE > sizeof(umem) - n) return -14;
    memcpy(dst, umem + (a - UBASE), n);
    return 0;
}
static int u_write(void *ctx, linuxdrm_u64 a, const void *src, uint32_t n)
{
    (void)ctx;
    if (a < UBASE || n > sizeof(umem) || a - UBASE > sizeof(umem) - n) return -14;
    memcpy(umem + (a - UBASE), src, n);
    return 0;
}
static const struct linuxdrm_user user = { NULL, u_read, u_write };
static uint32_t ualloc(uint32_t n)
{
    uint32_t a = ubrk;
    ubrk += (n + 15u) & ~15u;
    CHECK(ubrk - UBASE <= sizeof(umem));
    memset(umem + (a - UBASE), 0, n);
    return a;
}
static void *uptr(uint32_t a) { return umem + (a - UBASE); }
static struct linuxdrm_device *dev;
static int xioctl(struct linuxdrm_file *f, uint32_t cmd, uint32_t uaddr)
{
    uint32_t n = _IOC_SIZE(cmd);
    unsigned char k[4096];
    memset(k, 0xa5, sizeof(k));
    if (n && u_read(NULL, k, uaddr, n)) return -14;
    int e = linuxdrm_ioctl(f, cmd, n ? k : NULL, n, n ? uaddr : 0, &user);
    uint32_t out = linuxdrm_ioctl_out(dev, cmd, n);
    if (out) CHECK(!u_write(NULL, uaddr, k, out));
    return e;
}
static struct linuxdrm_stats stats(void) { struct linuxdrm_stats s; linuxdrm_get_stats(dev, &s); return s; }

struct res { uint32_t crtc, connector, encoder; };
static struct res resources(struct linuxdrm_file *f)
{
    uint32_t a = ualloc(sizeof(struct drm_mode_card_res));
    struct drm_mode_card_res *r = uptr(a);
    CHECK(!xioctl(f, DRM_IOCTL_MODE_GETRESOURCES, a));
    CHECK(r->count_crtcs == 1 && r->count_connectors == 1 && r->count_encoders == 1 && r->count_fbs == 0);
    CHECK(r->max_width == 2048 && r->min_width == 320);
    uint32_t ids = ualloc(3 * 4);
    r->crtc_id_ptr = ids; r->connector_id_ptr = ids + 4; r->encoder_id_ptr = ids + 8;
    CHECK(!xioctl(f, DRM_IOCTL_MODE_GETRESOURCES, a));
    uint32_t *v = uptr(ids);
    struct res out = { v[0], v[1], v[2] };
    CHECK(out.crtc && out.connector && out.encoder);
    return out;
}

/* GETCONNECTOR as the master: the first call probes (fill_modes). */
static struct drm_mode_modeinfo find_mode(struct linuxdrm_file *f, uint32_t connector, unsigned w, unsigned h,
                                          uint32_t *count, uint32_t *connection)
{
    uint32_t a = ualloc(sizeof(struct drm_mode_get_connector));
    struct drm_mode_get_connector *c = uptr(a);
    c->connector_id = connector;
    CHECK(!xioctl(f, DRM_IOCTL_MODE_GETCONNECTOR, a));
    *connection = c->connection;
    *count = c->count_modes;
    struct drm_mode_modeinfo found = { 0 };
    if (!c->count_modes) return found;
    uint32_t modes = ualloc(c->count_modes * sizeof(struct drm_mode_modeinfo));
    uint32_t n = c->count_modes;
    memset(c, 0, sizeof(*c));
    c->connector_id = connector; c->modes_ptr = modes; c->count_modes = n;
    CHECK(!xioctl(f, DRM_IOCTL_MODE_GETCONNECTOR, a));
    struct drm_mode_modeinfo *m = uptr(modes);
    for (uint32_t i = 0; i < c->count_modes; i++)
        if (m[i].hdisplay == w && m[i].vdisplay == h && !found.clock) found = m[i];
    return found;
}

static uint32_t dumb_fb(struct linuxdrm_file *f, unsigned w, unsigned h, uint32_t *handle)
{
    uint32_t a = ualloc(sizeof(struct drm_mode_create_dumb));
    struct drm_mode_create_dumb *d = uptr(a);
    d->width = w; d->height = h; d->bpp = 32;
    CHECK(!xioctl(f, DRM_IOCTL_MODE_CREATE_DUMB, a) && d->handle && d->pitch == w * 4);
    uint32_t b = ualloc(sizeof(struct drm_mode_fb_cmd2));
    struct drm_mode_fb_cmd2 *fb = uptr(b);
    fb->width = w; fb->height = h; fb->pixel_format = DRM_FORMAT_XRGB8888;
    fb->handles[0] = d->handle; fb->pitches[0] = d->pitch;
    CHECK(!xioctl(f, DRM_IOCTL_MODE_ADDFB2, b) && fb->fb_id);
    *handle = d->handle;
    return fb->fb_id;
}

static int setcrtc(struct linuxdrm_file *f, struct res r, uint32_t fb, const struct drm_mode_modeinfo *mode)
{
    uint32_t conns = ualloc(4);
    *(uint32_t *)uptr(conns) = r.connector;
    uint32_t a = ualloc(sizeof(struct drm_mode_crtc));
    struct drm_mode_crtc *c = uptr(a);
    c->crtc_id = r.crtc; c->fb_id = fb;
    if (mode) { c->set_connectors_ptr = conns; c->count_connectors = 1; c->mode = *mode; c->mode_valid = 1; }
    return xioctl(f, DRM_IOCTL_MODE_SETCRTC, a);
}

/* SET_CLIENT_CAP (drm_setclientcap): ATOMIC also sets universal planes. */
static int try_cap(struct linuxdrm_file *f, uint64_t capability, uint64_t value)
{
    uint32_t a = ualloc(sizeof(struct drm_set_client_cap));
    ((struct drm_set_client_cap *)uptr(a))->capability = capability;
    ((struct drm_set_client_cap *)uptr(a))->value = value;
    return xioctl(f, DRM_IOCTL_SET_CLIENT_CAP, a);
}
static void set_cap(struct linuxdrm_file *f, uint64_t capability, uint64_t value)
{
    CHECK(!try_cap(f, capability, value));
}

/* fx-gpuhist round 24: Linux v6.1 drm_ioctl.c drm_setclientcap, every
 * branch on a DRIVER_MODESET | DRIVER_ATOMIC module's primary file (the
 * unmodified upstream function answers; nothing in the layer filters it):
 * a value past each cap's range is -EINVAL, an unknown cap -EINVAL,
 * WRITEBACK_CONNECTORS -EINVAL until ATOMIC is set. Stereo and aspect
 * ratio are set back to 0 (they filter the modes GETCONNECTOR lists). */
static void client_caps_modeset(struct linuxdrm_file *f)
{
    CHECK(try_cap(f, DRM_CLIENT_CAP_STEREO_3D, 2) == -EINVAL);
    CHECK(!try_cap(f, DRM_CLIENT_CAP_STEREO_3D, 1) && !try_cap(f, DRM_CLIENT_CAP_STEREO_3D, 0));
    CHECK(try_cap(f, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 2) == -EINVAL);
    CHECK(try_cap(f, DRM_CLIENT_CAP_ASPECT_RATIO, 2) == -EINVAL);
    CHECK(!try_cap(f, DRM_CLIENT_CAP_ASPECT_RATIO, 1) && !try_cap(f, DRM_CLIENT_CAP_ASPECT_RATIO, 0));
    CHECK(try_cap(f, DRM_CLIENT_CAP_WRITEBACK_CONNECTORS, 1) == -EINVAL);   /* not atomic yet */
    CHECK(try_cap(f, DRM_CLIENT_CAP_ATOMIC, 3) == -EINVAL);
    CHECK(try_cap(f, 0x7f, 1) == -EINVAL && try_cap(f, 0, 1) == -EINVAL);   /* default: */
}

static int atomic(struct linuxdrm_file *f, uint32_t flags)
{
    uint32_t a = ualloc(sizeof(struct drm_mode_atomic));
    ((struct drm_mode_atomic *)uptr(a))->flags = flags;
    return xioctl(f, DRM_IOCTL_MODE_ATOMIC, a);
}
static int page_flip(struct linuxdrm_file *f, uint32_t crtc, uint32_t fb)
{
    uint32_t a = ualloc(sizeof(struct drm_mode_crtc_page_flip));
    struct drm_mode_crtc_page_flip *p = uptr(a);
    p->crtc_id = crtc; p->fb_id = fb;
    return xioctl(f, DRM_IOCTL_MODE_PAGE_FLIP, a);
}
static int rmfb(struct linuxdrm_file *f, uint32_t fb)
{
    uint32_t a = ualloc(4);
    *(uint32_t *)uptr(a) = fb;
    return xioctl(f, DRM_IOCTL_MODE_RMFB, a);
}
static void destroy_dumb(struct linuxdrm_file *f, uint32_t handle)
{
    uint32_t a = ualloc(sizeof(struct drm_mode_destroy_dumb));
    ((struct drm_mode_destroy_dumb *)uptr(a))->handle = handle;
    CHECK(!xioctl(f, DRM_IOCTL_MODE_DESTROY_DUMB, a));
}

static void provider(void)
{
    memset(&ciuki_kms_hw, 0, sizeof(ciuki_kms_hw));
    ciuki_kms_hw.connected = 1;
    CHECK(!linuxdrm_bind(&ciuki_kms_provider, &(struct linuxdrm_owner){ .size = sizeof(struct linuxdrm_owner),
                                                                          .name = "0000:01:00.0" }, &dev));
    CHECK(stats().kms_policy == LINUXDRM_KMS_PROVIDER);
    struct linuxdrm_file *f;
    CHECK(!linuxdrm_open_display(dev, 7, &f));
    struct linuxdrm_file *duplicate = NULL;
    CHECK(linuxdrm_open_display(dev, 8, &duplicate) == -EBUSY && !duplicate);
    struct res r = resources(f);
    uint32_t count, connection;
    struct drm_mode_modeinfo m1024 = find_mode(f, r.connector, 1024, 768, &count, &connection);
    CHECK(connection == 1 && count >= 8 && m1024.clock);
    CHECK(m1024.type & DRM_MODE_TYPE_PREFERRED);
    /* Universal planes: one primary plane on the CRTC; atomic for the
     * TEST_ONLY commit below (drm_mode_atomic_ioctl needs the cap). */
    client_caps_modeset(f);
    set_cap(f, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1);
    set_cap(f, DRM_CLIENT_CAP_ATOMIC, 1);
    CHECK(try_cap(f, DRM_CLIENT_CAP_WRITEBACK_CONNECTORS, 2) == -EINVAL);
    CHECK(!try_cap(f, DRM_CLIENT_CAP_WRITEBACK_CONNECTORS, 1) && !try_cap(f, DRM_CLIENT_CAP_WRITEBACK_CONNECTORS, 0));
    printf("SET_CLIENT_CAP on a modeset+atomic driver (drm_setclientcap): stereo, universal planes, aspect ratio "
           "0/1 accepted and 2 -EINVAL, atomic 3 -EINVAL, writeback -EINVAL before atomic and accepted after, "
           "unknown caps -EINVAL PASS\n");
    uint32_t pr = ualloc(sizeof(struct drm_mode_get_plane_res));
    CHECK(!xioctl(f, DRM_IOCTL_MODE_GETPLANERESOURCES, pr) && ((struct drm_mode_get_plane_res *)uptr(pr))->count_planes == 1);
    printf("KMS objects (PROVIDER): GETRESOURCES 1 CRTC/encoder/connector, GETCONNECTOR probed %u modes (connected, "
           "1024x768 preferred), one primary plane PASS\n", count);

    /* A KMS DDX's modeset: dumb buffer, framebuffer, SETCRTC through the
     * atomic helpers' legacy entry, a test-only atomic commit, a flip, RMFB. */
    uint32_t h1, h2;
    uint32_t fb1 = dumb_fb(f, 1024, 768, &h1), fb2 = dumb_fb(f, 1024, 768, &h2);
    /* A live kernel view excludes an i915 hold. While held, even a retained
     * view record must be refused without entering GEM or being cleared. */
    struct linuxdrm_bo_view view, saved;
    CHECK(!linuxdrm_bo_vmap(f, h1, &view) && view.pixels && view.bytes >= 1024u * 768u * 4u);
    CHECK(linuxdrm_device_hold(dev) == -EBUSY);
    saved = view;
    CHECK(!linuxdrm_bo_vunmap(f, &view) && !view.pixels && !view.priv[0]);
    CHECK(!linuxdrm_device_hold(dev));
    CHECK(linuxdrm_read(f, ualloc(64), 64, &user) == -EBUSY);
    CHECK(linuxdrm_bo_vmap(f, h1, &saved) == -EBUSY);
    CHECK(saved.pixels && saved.priv[0]);
    view = saved;
    CHECK(linuxdrm_bo_vunmap_checked(f, &saved) == -EBUSY && !memcmp(&saved, &view, sizeof(view)));
    CHECK(linuxdrm_bo_vunmap(f, &saved) == -EBUSY && !memcmp(&saved, &view, sizeof(view)));
    CHECK(!linuxdrm_device_release(dev));
    CHECK(!linuxdrm_bo_vmap(f, h1, &view) && !linuxdrm_bo_vunmap_checked(f, &view));
    puts("kernel views: live view excludes hold, held vmap/vunmap retain record and return EBUSY, release/retry PASS");
    /* Real DRM GEM names and authentication, not a test name registry.
     * Only the trusted current display master may create names. */
    struct linuxdrm_file *client;
    CHECK(!linuxdrm_open(dev, 8, 0, &client));
    uint32_t fl = ualloc(sizeof(struct drm_gem_flink));
    ((struct drm_gem_flink *)uptr(fl))->handle = h1;
    CHECK(!xioctl(f, DRM_IOCTL_GEM_FLINK, fl));
    uint32_t name = ((struct drm_gem_flink *)uptr(fl))->name;
    CHECK(name);
    uint32_t go = ualloc(sizeof(struct drm_gem_open));
    ((struct drm_gem_open *)uptr(go))->name = name;
    CHECK(xioctl(client, DRM_IOCTL_GEM_OPEN, go) == -EOPNOTSUPP);
    uint32_t auth = ualloc(sizeof(struct drm_auth));
    CHECK(!xioctl(client, DRM_IOCTL_GET_MAGIC, auth));
    CHECK(!xioctl(f, DRM_IOCTL_AUTH_MAGIC, auth));
    CHECK(!xioctl(client, DRM_IOCTL_GEM_OPEN, go));
    uint32_t imported = ((struct drm_gem_open *)uptr(go))->handle;
    CHECK(imported && ((struct drm_gem_open *)uptr(go))->size >= 1024u * 768u * 4u);
    ((struct drm_gem_flink *)uptr(fl))->handle = imported;
    CHECK(xioctl(client, DRM_IOCTL_GEM_FLINK, fl) == -EOPNOTSUPP);
    CHECK(!xioctl(f, DRM_IOCTL_DROP_MASTER, 0));
    CHECK(xioctl(f, DRM_IOCTL_GEM_FLINK, fl) == -EOPNOTSUPP);
    CHECK(xioctl(client, DRM_IOCTL_GEM_OPEN, go) == -EOPNOTSUPP);
    CHECK(!xioctl(f, DRM_IOCTL_SET_MASTER, 0));
    ((struct drm_gem_open *)uptr(go))->name = 0xffffffffu;
    CHECK(xioctl(client, DRM_IOCTL_GEM_OPEN, go) == -ENOENT);
    uint32_t close = ualloc(sizeof(struct drm_gem_close));
    ((struct drm_gem_close *)uptr(close))->handle = imported;
    CHECK(!xioctl(client, DRM_IOCTL_GEM_CLOSE, close));
    CHECK(!linuxdrm_close(client));
    CHECK(linuxdrm_read(f, ualloc(64), 64, &user) == -EAGAIN);
    puts("DRI2: trusted display export, authenticated same-master import, client export refusal, drop-master revocation, unknown names and nonblocking read PASS");
    CHECK(!setcrtc(f, r, fb1, &m1024));
    CHECK(ciuki_kms_hw.enabled && ciuki_kms_hw.width == 1024 && ciuki_kms_hw.height == 768 && ciuki_kms_hw.fb_id == fb1);
    CHECK(ciuki_kms_hw.scanout && ciuki_kms_hw.enables == 1);
    CHECK(!atomic(f, DRM_MODE_ATOMIC_TEST_ONLY));
    unsigned updates = ciuki_kms_hw.updates;
    CHECK(!page_flip(f, r.crtc, fb2) && ciuki_kms_hw.fb_id == fb2 && ciuki_kms_hw.updates > updates);
    CHECK(!rmfb(f, fb2) && !ciuki_kms_hw.enabled && ciuki_kms_hw.disables == 1);   /* the scanned-out fb removed */
    CHECK(!rmfb(f, fb1));
    destroy_dumb(f, h1); destroy_dumb(f, h2);
    printf("KMS DDX path: CREATE_DUMB, ADDFB2, SETCRTC (mode on the module's pipe), ATOMIC TEST_ONLY, PAGE_FLIP, "
           "RMFB of the scanned-out framebuffer turns the CRTC off PASS\n");
    CHECK(!linuxdrm_close(f));

    /* The CiukiOS owner as the mode provider's in-kernel client. */
    struct linuxdrm_kms *k, *k2;
    CHECK(!linuxdrm_kms_open(dev, &k));
    CHECK(linuxdrm_kms_open(dev, &k2) == -EBUSY);                  /* one display owner */
    struct linuxdrm_kms_output out;
    struct linuxdrm_kms_mode modes[32];
    CHECK(!linuxdrm_kms_output(k, 0, &out, modes, 32) && out.status == 1 && out.modes >= 8 && out.connector_id == r.connector);
    bool preferred = false;
    for (unsigned i = 0; i < out.modes && i < 32; i++)
        preferred |= modes[i].hdisplay == 1024 && modes[i].vdisplay == 768 && (modes[i].type & DRM_MODE_TYPE_PREFERRED);
    CHECK(preferred && linuxdrm_kms_output(k, 1, &out, modes, 32) == -ENOENT);
    void *pixels; uint32_t pitch;
    CHECK(!linuxdrm_kms_set(k, 800, 600, &pixels, &pitch));
    CHECK(ciuki_kms_hw.enabled && ciuki_kms_hw.width == 800 && ciuki_kms_hw.height == 600 && pitch == 3200);
    CHECK(pixels == ciuki_kms_hw.scanout);                         /* the owner writes the scanned-out memory */
    ((uint32_t *)pixels)[600 * 800 - 1] = 0x00c1u;
    CHECK(((uint32_t *)ciuki_kms_hw.scanout)[600 * 800 - 1] == 0x00c1u);
    CHECK(!linuxdrm_kms_set(k, 1024, 768, &pixels, &pitch) && ciuki_kms_hw.width == 1024 && pitch == 4096);
    /* A DOS session takes VGA: the display state is saved off and restored. */
    unsigned enables = ciuki_kms_hw.enables;
    CHECK(!linuxdrm_kms_suspend(dev) && !ciuki_kms_hw.enabled);
    CHECK(!linuxdrm_kms_resume(dev) && ciuki_kms_hw.enabled && ciuki_kms_hw.width == 1024 && ciuki_kms_hw.enables == enables + 1);
    /* A KMS DDX takes the display as the DRM master: the owner's commits
     * answer -EBUSY meanwhile; when its last file closes (drm_lastclose),
     * the owner's client restores its mode (drm_client_dev_restore). */
    void *owner_scanout = ciuki_kms_hw.scanout;
    struct linuxdrm_file *ddx;
    CHECK(!linuxdrm_open(dev, 9, 0, &ddx));
    uint32_t hd;
    uint32_t fbd = dumb_fb(ddx, 800, 600, &hd);
    uint32_t c2, conn2;
    struct drm_mode_modeinfo m800 = find_mode(ddx, r.connector, 800, 600, &c2, &conn2);
    CHECK(m800.clock && !setcrtc(ddx, r, fbd, &m800) && ciuki_kms_hw.width == 800 && ciuki_kms_hw.fb_id == fbd);
    CHECK(linuxdrm_kms_set(k, 1024, 768, NULL, NULL) == -EBUSY && ciuki_kms_hw.width == 800);
    CHECK(!linuxdrm_close(ddx));                                   /* its framebuffers go, then lastclose */
    CHECK(ciuki_kms_hw.enabled && ciuki_kms_hw.width == 1024 && ciuki_kms_hw.scanout == owner_scanout);
    CHECK(stats().kms_restores == 1);
    /* Hotplug: the module's event reaches the platform's hook. */
    ciuki_kms_hw.connected = 0;
    unsigned before = hotplugs;
    CHECK(!linuxdrm_call(ciuki_kms_hotplug, NULL) && hotplugs == before + 1 && hotplug_connector == 0);
    CHECK(!linuxdrm_kms_output(k, 0, &out, NULL, 0) && out.status == 2);
    ciuki_kms_hw.connected = 1;
    CHECK(!linuxdrm_kms_off(k) && !ciuki_kms_hw.enabled);
    CHECK(linuxdrm_unbind(dev) == -EBUSY);                         /* the owner's client is open */
    linuxdrm_kms_close(k);
    CHECK(stats().kms_commits == 2 && stats().warns == 0);
    printf("mode provider (linuxdrm_kms_*): outputs with the probed modes, 800x600 then 1024x768 on one XRGB8888 "
           "dumb scanout written through its kernel view, suspend/resume around a DOS session, a KMS DDX master "
           "takes the display (owner -EBUSY) and its close restores the owner's mode, hotplug hook, off, one owner PASS\n");
    CHECK(!linuxdrm_unbind(dev));
    dev = NULL;
}

/* fx-gpunv A9: a render client's WAIT_VBLANK (linuxdrm_wait_vblank) is
 * answered on the display server's file, as the X server's DRI2 scheduler
 * waits on its own primary file for its clients (xserver 1.11.0 dri2.c
 * DRI2SwapBuffers -> the DDX's ScheduleSwap): the DDX master's file first,
 * else the owner's in-kernel client; alone, the render file's own answer
 * (drm_ioctl_permit: WAIT_VBLANK is not DRM_RENDER_ALLOW, -EACCES). This
 * display has no vblank interrupt (drm_vblank_init never ran), so a routed
 * wait answers drm_wait_vblank_ioctl's -EOPNOTSUPP. */
static void render_vblank(void)
{
    memset(&ciuki_kms_hw, 0, sizeof(ciuki_kms_hw));
    ciuki_kms_hw.connected = 1;
    CHECK(!linuxdrm_bind(&ciuki_kms_render_provider, &(struct linuxdrm_owner){ .size = sizeof(struct linuxdrm_owner),
                                                                                 .name = "0000:01:00.0" }, &dev));
    struct linuxdrm_file *rf, *f;
    CHECK(!linuxdrm_open(dev, 10, 1, &rf));
    struct linuxdrm_vblank w = {_DRM_VBLANK_RELATIVE, 0, 0, 0};
    CHECK(linuxdrm_wait_vblank(rf, &w, 0) == -EACCES);               /* its own file: not DRM_RENDER_ALLOW */
    CHECK(!linuxdrm_open_display(dev, 7, &f));
    w = (struct linuxdrm_vblank){_DRM_VBLANK_RELATIVE, 0, 0, 0};
    CHECK(linuxdrm_wait_vblank(rf, &w, 1) == -EOPNOTSUPP);           /* the DDX master's file answers */
    w = (struct linuxdrm_vblank){_DRM_VBLANK_RELATIVE | _DRM_VBLANK_EVENT, 0, 0, 0};
    CHECK(linuxdrm_wait_vblank(rf, &w, 1) == -EINVAL && linuxdrm_wait_vblank(f, &w, 0) == -EINVAL);  /* abi.h */
    w = (struct linuxdrm_vblank){_DRM_VBLANK_RELATIVE, 0, 0, 0};
    CHECK(linuxdrm_wait_vblank(f, &w, 0) == -EOPNOTSUPP);
    CHECK(!linuxdrm_device_hold(dev));
    CHECK(linuxdrm_wait_vblank(rf, &w, 1) == -EAGAIN);               /* held: transient, nothing entered (review r1 4) */
    CHECK(linuxdrm_wait_vblank(rf, &w, 2) == -EAGAIN && linuxdrm_wait_vblank(f, &w, 0) == -EAGAIN);
    CHECK(!linuxdrm_device_release(dev));
    CHECK(linuxdrm_wait_vblank(rf, &w, 3) == -EINVAL && linuxdrm_wait_vblank(NULL, &w, 0) == -EINVAL);
    CHECK(!linuxdrm_close(f));
    CHECK(linuxdrm_wait_vblank(rf, &w, 0) == -EACCES);
    struct linuxdrm_kms *k;
    CHECK(!linuxdrm_kms_open(dev, &k));
    CHECK(linuxdrm_wait_vblank(rf, &w, 2) == -EOPNOTSUPP);           /* the owner's in-kernel client answers */
    CHECK(!linuxdrm_close(rf));
    linuxdrm_kms_close(k);
    CHECK(stats().warns == 0);
    CHECK(!linuxdrm_unbind(dev));
    dev = NULL;
    printf("WAIT_VBLANK of a render client (DRIVER_RENDER module): -EACCES on its own file, answered on the DDX "
           "master's file, then on the owner's in-kernel client; EVENT -EINVAL (abi.h); held -EBUSY; restart 3 -EINVAL "
           "PASS\n");
}

static void objects(const struct linuxdrm_module *module)
{
    memset(&ciuki_kms_hw, 0, sizeof(ciuki_kms_hw));
    ciuki_kms_hw.connected = 1;
    CHECK(!linuxdrm_bind(module, &(struct linuxdrm_owner){ .size = sizeof(struct linuxdrm_owner),
                                                            .name = "0000:01:00.0" }, &dev));
    CHECK(stats().kms_policy == LINUXDRM_KMS_OBJECTS);
    struct linuxdrm_file *f;
    CHECK(!linuxdrm_open(dev, 7, 0, &f));
    struct res r = resources(f);
    uint32_t count, connection;
    struct drm_mode_modeinfo m = find_mode(f, r.connector, 1024, 768, &count, &connection);
    CHECK(connection == 1 && m.clock);                            /* objects readable, the probe runs */
    set_cap(f, DRM_CLIENT_CAP_ATOMIC, 1);
    uint32_t h;
    uint32_t fb = dumb_fb(f, 1024, 768, &h);                      /* buffers and framebuffers allowed */
    CHECK(setcrtc(f, r, fb, &m) == -EACCES && atomic(f, 0) == -EACCES && page_flip(f, r.crtc, fb) == -EACCES);
    CHECK(!atomic(f, DRM_MODE_ATOMIC_TEST_ONLY));
    uint32_t cur = ualloc(sizeof(struct drm_mode_cursor));
    ((struct drm_mode_cursor *)uptr(cur))->crtc_id = r.crtc;
    CHECK(xioctl(f, DRM_IOCTL_MODE_CURSOR, cur) == -EACCES);
    int answers[2] = { 0, 0 };
    (void)linuxdrm_call(ciuki_kms_misbehave, answers);
    CHECK(answers[0] == -EACCES && answers[1] == -EACCES);
    CHECK(!ciuki_kms_hw.enabled && !ciuki_kms_hw.enables && !ciuki_kms_hw.disables && !ciuki_kms_hw.updates);
    struct linuxdrm_kms *k;
    CHECK(linuxdrm_kms_open(dev, &k) == -EACCES && linuxdrm_kms_suspend(dev) == -EACCES);
    CHECK(stats().kms_refused >= 6 && stats().warns == 0);
    CHECK(!rmfb(f, fb));
    destroy_dumb(f, h);
    CHECK(!linuxdrm_close(f));
    printf("KMS objects (%s): resources/probe/framebuffers allowed; SETCRTC, ATOMIC, PAGE_FLIP, CURSOR "
           "-EACCES (TEST_ONLY allowed); the module's own set_config and atomic disable_all refused by the wrapped "
           "entry points; hardware untouched; the owner's client refused PASS\n",
           module->kms ? "OBJECTS declared, D3 UMS" : "no policy declared: OBJECTS by default");
    CHECK(!linuxdrm_unbind(dev));
    dev = NULL;
}

/* The same display as a legacy (non-atomic) KMS driver: radeon's and
 * nouveau nv04's model (drm_crtc_helper_set_config, helper DPMS). */
static void legacy(void)
{
    struct linuxdrm_owner owner = { .size = sizeof(owner), .name = "0000:01:00.0" };
    memset(&ciuki_kms_hw, 0, sizeof(ciuki_kms_hw));
    ciuki_kms_hw.connected = 1;
    CHECK(!linuxdrm_bind(&ciuki_kms_legacy_provider, &owner, &dev) && stats().kms_policy == LINUXDRM_KMS_PROVIDER);
    /* fx-gpuhist round 24: drm_setclientcap on a modeset driver without
     * DRIVER_ATOMIC: ATOMIC is -EOPNOTSUPP, the other caps answer. */
    struct linuxdrm_file *cf;
    CHECK(!linuxdrm_open(dev, 7, 0, &cf));
    CHECK(try_cap(cf, DRM_CLIENT_CAP_ATOMIC, 1) == -EOPNOTSUPP && try_cap(cf, DRM_CLIENT_CAP_ATOMIC, 3) == -EOPNOTSUPP);
    CHECK(!try_cap(cf, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1) && try_cap(cf, DRM_CLIENT_CAP_WRITEBACK_CONNECTORS, 1) == -EINVAL);
    CHECK(!linuxdrm_close(cf));
    printf("SET_CLIENT_CAP on a modeset driver without DRIVER_ATOMIC: ATOMIC -EOPNOTSUPP, universal planes "
           "accepted, writeback -EINVAL PASS\n");
    struct linuxdrm_kms *k;
    struct linuxdrm_kms_output out;
    struct linuxdrm_kms_mode modes[4];
    CHECK(!linuxdrm_kms_open(dev, &k) && !linuxdrm_kms_output(k, 0, &out, modes, 4) && out.status == 1 && out.modes >= 8);
    void *pixels; uint32_t pitch;
    CHECK(!linuxdrm_kms_set(k, 1024, 768, &pixels, &pitch) && pitch == 4096);
    CHECK(ciuki_kms_hw.enabled && ciuki_kms_hw.width == 1024 && ciuki_kms_hw.mode_sets == 1 && pixels == ciuki_kms_hw.scanout);
    CHECK(!linuxdrm_kms_suspend(dev) && !ciuki_kms_hw.enabled);
    CHECK(!linuxdrm_kms_resume(dev) && ciuki_kms_hw.enabled && ciuki_kms_hw.mode_sets == 2 && ciuki_kms_hw.width == 1024);
    CHECK(!linuxdrm_kms_off(k) && !ciuki_kms_hw.enabled);
    linuxdrm_kms_close(k);
    CHECK(!linuxdrm_unbind(dev));
    dev = NULL;
    printf("legacy KMS module (drm_crtc_helper_set_config) as the mode provider: 1024x768 through the helper "
           "vtables, suspend (connector DPMS off) and resume (drm_helper_resume_force_mode programs the mode "
           "again), off PASS\n");
    memset(&ciuki_kms_hw, 0, sizeof(ciuki_kms_hw));
    ciuki_kms_hw.connected = 1;
    CHECK(!linuxdrm_bind(&ciuki_kms_legacy_objects, &owner, &dev) && stats().kms_policy == LINUXDRM_KMS_OBJECTS);
    struct linuxdrm_file *f;
    CHECK(!linuxdrm_open(dev, 7, 0, &f));
    struct res r = resources(f);
    uint32_t count, connection, h;
    struct drm_mode_modeinfo m = find_mode(f, r.connector, 1024, 768, &count, &connection);
    uint32_t fb = dumb_fb(f, 1024, 768, &h);
    CHECK(setcrtc(f, r, fb, &m) == -EACCES);
    int answer = 0;
    (void)linuxdrm_call(ciuki_kms_legacy_misbehave, &answer);
    CHECK(answer == -EACCES && !ciuki_kms_hw.mode_sets && !ciuki_kms_hw.enables);
    CHECK(!rmfb(f, fb));
    destroy_dumb(f, h);
    CHECK(!linuxdrm_close(f) && !linuxdrm_unbind(dev));
    dev = NULL;
    printf("legacy KMS module with OBJECTS (radeon with a UMS DDX): SETCRTC -EACCES, its own set_config refused, "
           "no mode programmed PASS\n");
}

int main(void)
{
    CHECK(!linuxdrm_init(&platform));
    /* fx-radeonops row 4: a platform without the stolen-memory member
     * refuses every IGP range (linuxdrm.h; the kernel always supplies it). */
    CHECK(linuxdrm_stolen_memory("radeon", 0x0c000000u, 64u << 20) == -ENODEV &&
          strstr(last_log, "[linuxdrm] stolen memory refused module=radeon base=0xc000000 bytes=67108864 "
                           "reason=no_platform_check error=-19"));
    long long base = allocs;
    CHECK(!linuxdrm_call(ciuki_kms_i2c_test,NULL) && allocs == base);
    fail_next_alloc=true;
    CHECK(!linuxdrm_call(ciuki_kms_i2c_oom,NULL) && !fail_next_alloc && allocs == base);
    CHECK(!linuxdrm_call(ciuki_kms_i2c_test,NULL) && allocs == base);
    printf("I2C explicit devices: late binding, probe/refusal/devres, detach/rebind, address modes, refs and OOM PASS\n");
    struct linuxdrm_device *d = NULL;
    struct linuxdrm_owner owner = { .size = sizeof(owner), .name = "0000:01:00.0" };
    unsigned enables = ciuki_kms_hw.enables;
    CHECK(linuxdrm_bind(&ciuki_kms_badpolicy, &owner, &d) == -EINVAL && !d &&
          strstr(last_log, "mode provider without LINUXDRM_SVC_KMS"));
    CHECK(linuxdrm_bind(&ciuki_kms_unknownpolicy, &owner, &d) == -EINVAL && !d && strstr(last_log, "mode policy 7 refused"));
    struct linuxdrm_module bad_names = ciuki_kms_objects;
    bad_names.gem_names = 1;
    CHECK(linuxdrm_bind(&bad_names, &owner, &d) == -EINVAL && !d);
    CHECK(allocs == base && ciuki_kms_hw.enables == enables);     /* refused before the probe: nothing touched */
    printf("policy refusals before the probe: PROVIDER without LINUXDRM_SVC_KMS, an unknown policy PASS\n");
    provider();
    long long after_provider = allocs;
    render_vblank();
    CHECK(allocs == after_provider);
    objects(&ciuki_kms_objects);
    CHECK(!defaults_logged);
    objects(&ciuki_kms_nopolicy);
    CHECK(defaults_logged == 1 && allocs == after_provider);
    legacy();
    CHECK(allocs == after_provider);
    provider();                                                   /* a second cycle: nothing kept */
    CHECK(allocs == after_provider && warns_logged == 0);
    printf("unbind: no allocation left between cycles (%lld before the first bind, %lld after each cycle) PASS\n",
           base, allocs);
    printf("linuxdrm KMS core PASS\n");
    return 0;
}
