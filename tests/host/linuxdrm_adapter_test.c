/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: the CiukiOS adapter linuxdrm_ciuki_driver
 * (src/kernel/drivers/video/linuxdrm/adapter.c) behind the real render3d
 * DRM framework (src/kernel/drivers/video/drm/drm.c), on the bound test
 * module of linuxdrm_test.c: QUERY creates nothing, OPEN opens one Linux
 * file, CONTROL_REF with a ciuki_drm_ioctl_ref reaches upstream drm_ioctl
 * with the caller's memory, drm_control_out returns the bytes it copied
 * back, inline CONTROL/UPLOAD and data ranges are refused, poll is the
 * layer's, CLOSE releases the file (drm_release). */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/linuxdrm/adapter.h"
#include <linux/types.h>
#include <asm/ioctl.h>
#include "third_party/linux-drm-6.1.100/include/uapi/drm/drm.h"
#include "tests/host/linuxdrm/ciukitest_drm.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
int ciuki_u_read(void *, void *, uint32_t, uint32_t);
int ciuki_u_write(void *, uint32_t, const void *, uint32_t);
extern unsigned ciuki_test_objects;

static void *allocate(void *x, size_t n) { (void)x; return calloc(1, n); }
static void deallocate(void *x, void *p) { (void)x; free(p); }
static bool qualified(void *x, uint32_t g) { (void)x; return g == 7; }
static unsigned layouts;
static uint32_t layout_kind;   /* fx-drmrender: the kind the owner's layout was asked for */
static unsigned layout_bits = 32;   /* fx-gpuhist round 26: 16 for the converted window scenario */
/* fx-radeonops final round (adapter.h client_closed): the lease holder's
 * file released by ld_close. */
static unsigned client_closes;
static void client_closed(void *ctx) { (void)ctx; client_closes++; }
static int layout_answer;   /* fx-radeonops review Low 3: a refusing layout */
static int layout(void *ctx, const struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                  struct ciuki_drm_info *i)
{
    (void)ctx; (void)s;
    layouts++;
    layout_kind = a->kind;
    if (layout_answer) return layout_answer;
    *i = (struct ciuki_drm_info){ .version = CIUKI_DRM_VERSION, .driver = 0x8002u, .generation = 7,
                                  .width = a->width, .height = a->height, .color_bits = layout_bits, .depth_bits = 24 };
    return 0;
}
/* fx-gpuhist round 26 (lead decision 2): the owner's converted window present, which uses the adapter's helper as the
 * Gallium owners do (after their own wait: here the test module has none). */
static unsigned convert_calls, convert_mode_seen;
static struct linuxdrm_file *convert_file;
static int convert_answer;
static int present_window_convert(void *ctx, struct linuxdrm_file *f, struct drm_gem_object *frame,
                                  const struct ciuki_drm_present *p, const struct ciuki_drm_info *lease,
                                  const struct fb_device *fb, const uint32_t (*rect)[6], unsigned count, unsigned mode)
{
    (void)ctx; (void)lease;
    convert_calls++; convert_mode_seen = mode; convert_file = f;
    if (convert_answer) return convert_answer;
    return linuxdrm_ciuki_convert_frame(f, frame, p, fb, rect, count, mode);
}
static bool live(uint32_t p, uint32_t t, uint32_t g) { (void)p; (void)t; (void)g; return true; }
/* fx-gpunv A9: the transport's service reservation (render3d.h; weak in
 * adapter.c) and the service host's clock and tick for ld_wait_vblank. */
static unsigned reservations;
int w32_render3d_locked(int (*fn)(void *), void *arg) { reservations++; return fn(arg); }
static uint64_t host_us;
static uint64_t now_us(void *x) { (void)x; return host_us; }
static void tick(void *x) { (void)x; host_us += 1000; }
/* fx-svga round 4: the owner's PRESENT hook, recording what it was given. */
static unsigned presents;
static int present_answer;
static struct ciuki_drm_present seen;
static struct ciuki_drm_info seen_lease;
static struct linuxdrm_file *seen_file;
static int present_bo(void *ctx, struct linuxdrm_file *f, const struct ciuki_drm_present *p,
                      const struct ciuki_drm_info *lease)
{
    (void)ctx;
    presents++;
    seen = *p; seen_lease = *lease; seen_file = f;
    return present_answer;
}
/* fx-r300 c21 (adapter.h authenticate): a layout naming a DRI2 back and
 * the owner's authentication of the client's primary file. */
static int layout_back(void *ctx, const struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                       struct ciuki_drm_info *i)
{
    int e = layout(ctx, s, a, i);
    if (!e) { i->back = 77; i->color_pitch = a->width * 4; }
    return e;
}
/* fx-r300 c24 (adapter.c ld_buffers): a layout that names a back only when
 * the buffers are asked again (CIUKI_DRM_BUFFERS), and counts the kinds. */
static unsigned buffer_layouts;
static int layout_back_on_buffers(void *ctx, const struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                                  struct ciuki_drm_info *i)
{
    int e = layout(ctx, s, a, i);
    if (!e && a->kind == CIUKI_DRM_BUFFERS) { buffer_layouts++; i->back = 88; i->color_pitch = a->width * 4; }
    return e;
}
static unsigned auths;
static int auth_answer;
static struct linuxdrm_file *auth_file;
static int authenticate(void *ctx, struct linuxdrm_file *f) { (void)ctx; auths++; auth_file = f; return auth_answer; }
static bool gone(uint32_t p, uint32_t t, uint32_t g) { (void)p; (void)t; (void)g; return false; }
/* fx-gpuhist round 24: the owner's window present, recording its call. */
static unsigned window_calls;
static int window_answer;
static struct ciuki_drm_present window_seen;
static struct linuxdrm_file *window_file;
static const struct fb_device *window_fb;
static uint32_t window_rect[R3D_WINDOW_BOXES][6];
static unsigned window_count;
/* fx-gpuhist round 25 (lead decision 2): the object the adapter holds. */
static struct drm_gem_object *window_frame;
static uint64_t window_frame_size;
static int present_window_bo(void *ctx, struct linuxdrm_file *f, struct drm_gem_object *frame,
                             const struct ciuki_drm_present *p, const struct ciuki_drm_info *lease,
                             const struct fb_device *fb, const uint32_t (*rect)[6], unsigned count)
{
    (void)ctx;
    CHECK(lease->width == 640 && lease->height == 480 && count <= R3D_WINDOW_BOXES && frame);
    window_calls++;
    window_seen = *p; window_file = f; window_fb = fb; window_count = count;
    window_frame = frame; window_frame_size = linuxdrm_bo_size(frame);
    memcpy(window_rect, rect, count * sizeof(rect[0]));
    return window_answer;
}
static int window_present(struct render3d_service *s, struct ciuki_w32_render3d_args *a, uint32_t plane,
                          const struct fb_device *fb, const struct render3d_window *w)
{
    struct ciuki_w32_render3d_args p = *a;
    p.kind = CIUKI_DRM_PRESENT_WINDOW; p.resource = plane; p.bytes = 0;
    return drm_present_window(s, 10, &p, fb, w);
}

/* The transport's CONTROL_REF (render3d_transport.c direct_control). */
static int control_ref(struct render3d_service *s, struct ciuki_w32_render3d_args *a, uint32_t cmd, uint32_t uaddr,
                       const struct fb_device *fb, uint32_t *out)
{
    static const struct drm_user_copy user = { NULL, ciuki_u_read, ciuki_u_write };
    unsigned char k[4096];
    struct drm_control_ref r = { .user = &user, .record_bytes = sizeof(struct ciuki_drm_ioctl_ref) };
    r.ioctl.argument_address = uaddr;
    r.ioctl.argument_bytes = _IOC_SIZE(cmd);
    if (r.ioctl.argument_bytes) CHECK(!ciuki_u_read(NULL, k, uaddr, r.ioctl.argument_bytes));
    r.argument = r.ioctl.argument_bytes ? k : NULL;
    r.argument_bytes = r.ioctl.argument_bytes;
    a->kind = CIUKI_DRM_CONTROL_REF; a->resource = cmd; a->format = 0; a->bytes = sizeof(r.ioctl);
    int e = drm_dispatch(s, 10, a, &r, sizeof(r.ioctl), fb, true);
    *out = drm_control_out(s, cmd, k, r.argument_bytes);
    if (*out) CHECK(!ciuki_u_write(NULL, uaddr, k, *out));
    return e;
}

/* fx-drmrender (abi.h CIUKI_DRM_RENDER_TOKEN, adapter.c ld_open_render): a
 * render client on the bound test module, through the production drm.c and
 * adapter to upstream drm_ioctl. Its file is the render minor's
 * (LINUXDRM_OPEN_RENDER_ONLY): drm_ioctl_permit answers for every request,
 * the CiukiOS name policy does not; the owner's layout is asked as for
 * QUERY and names nothing of the lease; the private PRESENT is refused; the
 * lease holder's CLOSE leaves it; the reap closes it when its process is
 * gone (drm_release frees its objects). */
static void render_client_tests(struct linuxdrm_device *dev)
{
    const struct render3d_backend backend = { .drm = &linuxdrm_ciuki_driver, .qualified = qualified };
    struct render3d_service *s = calloc(1, sizeof(*s));
    CHECK(s);
    s->backend = &backend; s->generation = 7; s->admission = true;
    s->host = (struct render3d_host){ .alloc = allocate, .free = deallocate };
    struct linuxdrm_ciuki_owner owner = { .service = s, .device = dev, .layout = layout_back, .present_bo = present_bo,
                                          .authenticate = authenticate };
    CHECK(!linuxdrm_ciuki_register(&owner));
    struct fb_device fb = { .width = 640, .height = 480, .bpp = 32, .generation = 7 };
    struct ciuki_drm_info info;
    memset(&info, 0xff, sizeof(info));
    struct ciuki_w32_render3d_args r = { .action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_OPEN, .token = CIUKI_DRM_RENDER_TOKEN,
                                         .generation = 7, .width = 640, .height = 480, .format = 32, .levels = 24,
                                         .bytes = sizeof(info) };
    unsigned auths_before = auths;
    CHECK(!drm_dispatch(s, 10, &r, &info, sizeof(info), &fb, true) && r.context && !s->drm && drm_render_count(s) == 1);
    /* The owner's layout ran as for QUERY; the back layout_back names for
     * every request is not the render client's (cleared), and nothing was
     * authenticated: no primary file. */
    CHECK(layout_kind == CIUKI_DRM_QUERY && !info.front && !info.back && !info.color_pitch && !info.flags);
    CHECK(info.width == 640 && info.driver == 0x8002u && auths == auths_before);
    struct linuxdrm_stats st;
    linuxdrm_get_stats(dev, &st);
    CHECK(st.files_open == 1);
    uint32_t out = 0, va = 0x100f4000u, name = va + 0x100, ca = 0x100f5000u;
    struct drm_version v = { .name = (char *)(uintptr_t)name, .name_len = 16 };
    CHECK(!ciuki_u_write(NULL, va, &v, sizeof(v)));
    CHECK(control_ref(s, &r, DRM_IOCTL_VERSION, va, &fb, &out) == 0 && out == sizeof(v));
    struct drm_ciukitest_create c = { .size = 4096 };
    CHECK(!ciuki_u_write(NULL, ca, &c, sizeof(c)));
    CHECK(control_ref(s, &r, DRM_IOCTL_CIUKITEST_CREATE, ca, &fb, &out) == 0);
    CHECK(!ciuki_u_read(NULL, &c, ca, sizeof(c)) && c.handle && ciuki_test_objects == 1);
    /* drm_ioctl_permit: DRM_MASTER and DRM_AUTH requests without
     * DRM_RENDER_ALLOW, the names (GEM_FLINK, GEM_OPEN), mode set, page flip
     * and framebuffers: EACCES. */
    CHECK(control_ref(s, &r, DRM_IOCTL_CIUKITEST_MASTER, 0, &fb, &out) == -EACCES && out == 0);
    CHECK(control_ref(s, &r, DRM_IOCTL_CIUKITEST_AUTH, 0, &fb, &out) == -EACCES);
    struct drm_gem_flink fl = { .handle = c.handle };
    CHECK(!ciuki_u_write(NULL, ca, &fl, sizeof(fl)));
    CHECK(control_ref(s, &r, DRM_IOCTL_GEM_FLINK, ca, &fb, &out) == -EACCES);
    struct drm_gem_open go = { .name = 1 };
    CHECK(!ciuki_u_write(NULL, ca, &go, sizeof(go)));
    CHECK(control_ref(s, &r, DRM_IOCTL_GEM_OPEN, ca, &fb, &out) == -EACCES);
    struct drm_mode_crtc crtc = { .crtc_id = 1 };
    CHECK(!ciuki_u_write(NULL, ca, &crtc, sizeof(crtc)));
    CHECK(control_ref(s, &r, DRM_IOCTL_MODE_SETCRTC, ca, &fb, &out) == -EACCES);
    struct drm_mode_crtc_page_flip flip = { .crtc_id = 1, .fb_id = 1 };
    CHECK(!ciuki_u_write(NULL, ca, &flip, sizeof(flip)));
    CHECK(control_ref(s, &r, DRM_IOCTL_MODE_PAGE_FLIP, ca, &fb, &out) == -EACCES);
    struct drm_mode_fb_cmd addfb = { .width = 64, .height = 64, .pitch = 256, .bpp = 32, .depth = 24, .handle = c.handle };
    CHECK(!ciuki_u_write(NULL, ca, &addfb, sizeof(addfb)));
    CHECK(control_ref(s, &r, DRM_IOCTL_MODE_ADDFB, ca, &fb, &out) == -EACCES);
    CHECK(control_ref(s, &r, DRM_IOCTL_SET_MASTER, 0, &fb, &out) == -EACCES);
    /* The private present (the scanout copy) is the lease holder's. */
    struct ciuki_drm_present pr = { .handle = c.handle, .pitch = 256, .width = 64, .height = 16, .cpp = 4 };
    CHECK(!ciuki_u_write(NULL, ca, &pr, sizeof(pr)));
    unsigned presents_before = presents;
    CHECK(control_ref(s, &r, CIUKI_DRM_IOCTL_PRESENT, ca, &fb, &out) == -EACCES && presents == presents_before);
    /* drm.c: no PRESENT, PRESENT_PLANE or BUFFERS for a render client. */
    r.kind = CIUKI_DRM_PRESENT; r.bytes = 0;
    CHECK(drm_dispatch(s, 10, &r, NULL, 0, &fb, true) == -EACCES && presents == presents_before);
    r.kind = CIUKI_DRM_PRESENT_PLANE; r.resource = CIUKI_DRM_BACK;
    CHECK(drm_dispatch(s, 10, &r, NULL, 0, &fb, true) == -EACCES);
    r.resource = 0;
    /* The lease holder beside it: its own file (a DRI2 back: the primary
     * minor, authenticated), its CLOSE leaves the render client. */
    struct ciuki_w32_render3d_args a = { .action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_OPEN, .token = 4, .generation = 7,
                                         .width = 640, .height = 480, .bytes = sizeof(info) };
    CHECK(!drm_dispatch_lease(s, 10, &a, &info, sizeof(info), &fb) && s->drm && info.back == 77);
    linuxdrm_get_stats(dev, &st);
    CHECK(st.files_open == 2 && auths == auths_before + 1);
    CHECK(control_ref(s, &a, DRM_IOCTL_CIUKITEST_MASTER, 0, &fb, &out) == 0);   /* the lease holder is the master */
    CHECK(control_ref(s, &r, DRM_IOCTL_CIUKITEST_MASTER, 0, &fb, &out) == -EACCES);
    a.kind = CIUKI_DRM_CLOSE; a.bytes = 0;
    CHECK(!drm_dispatch(s, 10, &a, NULL, 0, &fb, true) && !s->drm && drm_render_count(s) == 1);
    linuxdrm_get_stats(dev, &st);
    CHECK(st.files_open == 1 && ciuki_test_objects == 1);
    CHECK(control_ref(s, &r, DRM_IOCTL_VERSION, va, &fb, &out) == 0);
    /* The process is gone: the reap releases its file and objects. */
    drm_reap(s, gone);
    CHECK(!drm_render_count(s) && ciuki_test_objects == 0 && !s->quarantined);
    linuxdrm_get_stats(dev, &st);
    CHECK(st.files_open == 0);
    /* An owner without a bound device refuses before opening anything. */
    owner.device = NULL;
    r.kind = CIUKI_DRM_OPEN; r.bytes = sizeof(info); r.context = 0;
    CHECK(drm_dispatch(s, 10, &r, &info, sizeof(info), &fb, true) == -ENODEV && !drm_render_count(s));
    linuxdrm_ciuki_unregister(&owner);
    free(s);
    puts("PASS fx-drmrender adapter render client: a render-minor file without lease or authentication, the owner's "
         "layout asked as for QUERY with no lease object; VERSION and the module's DRM_RENDER_ALLOW requests admitted; "
         "DRM_MASTER/DRM_AUTH requests, GEM_FLINK/GEM_OPEN, MODE_SETCRTC/PAGE_FLIP/ADDFB, SET_MASTER and the private "
         "PRESENT EACCES (upstream drm_ioctl_permit); drm.c PRESENT/PRESENT_PLANE EACCES; the lease holder's own "
         "authenticated file beside it, its CLOSE leaves the render client; the reap at process exit releases its "
         "file and objects; no bound device ENODEV");
}

int ciuki_adapter_tests(struct linuxdrm_device *dev)
{
    const struct render3d_backend backend = { .drm = &linuxdrm_ciuki_driver, .qualified = qualified };
    struct render3d_service *s = calloc(1, sizeof(*s));
    CHECK(s);
    s->backend = &backend; s->generation = 7; s->admission = true;
    s->host = (struct render3d_host){ .alloc = allocate, .free = deallocate };
    struct linuxdrm_ciuki_owner owner = { .service = s, .device = dev, .layout = layout, .client_closed = client_closed };
    CHECK(linuxdrm_ciuki_register(&(struct linuxdrm_ciuki_owner){ .service = s }) == -EINVAL);
    CHECK(!linuxdrm_ciuki_register(&owner));
    struct linuxdrm_ciuki_owner other = owner;
    CHECK(linuxdrm_ciuki_register(&other) == -EBUSY);
    /* fx-kmod K2 (docs/design/kernel-modules.md KM10.7 rule 2, KM10.7.1): the
     * owner record is the display module's storage; the scanner counts it in
     * the module's range only. */
    uint32_t olo = (uint32_t)(uintptr_t)&owner, ohi = olo + (uint32_t)sizeof(owner);
    CHECK(linuxdrm_references(olo, ohi) == 1 && !linuxdrm_references(ohi, ohi + 64));
    /* fx-d3d89 round 4: the screen at the depth the adapter answers (layout_bits; drm.c checks it at OPEN). */
    struct fb_device fb = { .width = 640, .height = 480, .bpp = 32, .generation = 7 };
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args q = { .action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_QUERY, .width = 640, .height = 480,
                                         .bytes = sizeof(info) };
    CHECK(!drm_dispatch(s, 11, &q, &info, sizeof(info), &fb, false) && info.driver == 0x8002u && !s->drm);
    CHECK(client_closes == 0);   /* a QUERY opens no file */
    struct linuxdrm_stats st0;
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.files_open == 0);
    struct ciuki_w32_render3d_args a = { .action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_OPEN, .token = 4, .generation = 7,
                                         .width = 640, .height = 480, .bytes = sizeof(info) };
    CHECK(!drm_dispatch_lease(s, 10, &a, &info, sizeof(info), &fb) && a.context == 1 && s->drm);
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.files_open == 1 && layouts == 2);
    /* fx-gpuhist round 24: the adapter presents windows (present_window). */
    CHECK(!drm_window_open_refused(s));

    /* VERSION through the framework. */
    uint32_t va = 0x100f0000u, name = va + 0x100;
    struct drm_version v = { .name = (char *)(uintptr_t)name, .name_len = 16 };
    CHECK(!ciuki_u_write(NULL, va, &v, sizeof(v)));
    uint32_t out = 0;
    CHECK(control_ref(s, &a, DRM_IOCTL_VERSION, va, &fb, &out) == 0 && out == sizeof(v));
    char got[16] = {0};
    CHECK(!ciuki_u_read(NULL, &v, va, sizeof(v)) && !ciuki_u_read(NULL, got, name, 9));
    CHECK(v.version_major == 1 && !strcmp(got, "ciukitest"));
    /* DRIVER_RENDER clients use the render minor, including the first
     * client. Mode/master ioctls must remain inaccessible. */
    uint32_t ca = 0x100f1000u;
    struct drm_ciukitest_create c = { .size = 4096 };
    CHECK(!ciuki_u_write(NULL, ca, &c, sizeof(c)));
    CHECK(control_ref(s, &a, DRM_IOCTL_CIUKITEST_CREATE, ca, &fb, &out) == 0 && out == sizeof(c));
    CHECK(!ciuki_u_read(NULL, &c, ca, sizeof(c)) && c.handle && ciuki_test_objects == 1);
    CHECK(control_ref(s, &a, DRM_IOCTL_CIUKITEST_MASTER, 0, &fb, &out) == -EACCES && out == 0);
    struct drm_set_client_cap cap = { .capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES, .value = 1 };
    CHECK(!ciuki_u_write(NULL, ca, &cap, sizeof(cap)));
    CHECK(control_ref(s, &a, DRM_IOCTL_SET_CLIENT_CAP, ca, &fb, &out) == -EACCES && out == 0);
    /* Refusals: data ranges, flags, inline CONTROL, UPLOAD. */
    struct drm_control_ref r = { .user = &(struct drm_user_copy){ NULL, ciuki_u_read, ciuki_u_write },
                                 .record_bytes = sizeof(struct ciuki_drm_ioctl_ref) };
    r.ioctl.data_address = ca; r.ioctl.data_bytes = 4;
    a.kind = CIUKI_DRM_CONTROL_REF; a.resource = DRM_IOCTL_CIUKITEST_MASTER; a.bytes = sizeof(r.ioctl);
    CHECK(drm_dispatch(s, 10, &a, &r, sizeof(r.ioctl), &fb, true) == -EINVAL);
    r.ioctl.data_address = 0; r.ioctl.data_bytes = 0; a.format = 1;
    CHECK(drm_dispatch(s, 10, &a, &r, sizeof(r.ioctl), &fb, true) == -EINVAL);
    a.format = 0;
    a.kind = CIUKI_DRM_CONTROL; a.bytes = 0;
    CHECK(drm_dispatch(s, 10, &a, NULL, 0, &fb, true) == -EOPNOTSUPP);
    unsigned char page[64];
    a.kind = CIUKI_DRM_UPLOAD; a.bytes = sizeof(page);
    CHECK(drm_dispatch(s, 10, &a, page, sizeof(page), &fb, true) == -EOPNOTSUPP);
    a.kind = CIUKI_DRM_PRESENT; a.bytes = 0;
    CHECK(drm_dispatch(s, 10, &a, NULL, 0, &fb, true) == -EOPNOTSUPP);
    /* The display worker's poll while the lease lives. */
    drm_reap(s, live);
    CHECK(s->drm && !s->quarantined);
    /* fx-gpunv A9: WAIT_VBLANK (drm.c drm_wait_vblank -> ld_wait_vblank).
     * Without the service host's clock and tick there is no wait; with
     * them each check takes the reservation and reaches drm_ioctl, whose
     * drm_ioctl_permit refuses the render-minor file of this DRIVER_RENDER
     * module (WAIT_VBLANK is not DRM_RENDER_ALLOW: -EACCES), with no
     * restart. */
    struct ciuki_drm_wait_vblank wv = { .type = 1 /* _DRM_VBLANK_RELATIVE */ };
    CHECK(drm_wait_vblank(s, 10, &a, &wv, NULL, NULL) == -EOPNOTSUPP && !reservations);
    s->host.now_us = now_us; s->host.yield = tick;
    int waited = drm_wait_vblank(s, 10, &a, &wv, NULL, NULL);
    if (waited != -EACCES) printf("wait_vblank answered %d\n", waited);
    CHECK(waited == -EACCES && reservations == 1 && !host_us);
    CHECK(drm_wait_vblank(s, 11, &a, &wv, NULL, NULL) == -EACCES && reservations == 1);
    /* fx-gpunv review r1 finding 4: a device held across its owner's Stand
     * by refuses the wait for now: -EAGAIN at once (one reservation, no
     * restart tick, nothing copied back), never the bound's -EBUSY. */
    CHECK(!linuxdrm_device_hold(dev));
    wv = (struct ciuki_drm_wait_vblank){ .type = 1, .sequence = 7, .tval_sec = 0x5a5a };
    CHECK(drm_wait_vblank(s, 10, &a, &wv, NULL, NULL) == -EAGAIN && reservations == 2 && !host_us &&
          wv.type == 1 && wv.sequence == 7 && wv.tval_sec == 0x5a5a);
    CHECK(!linuxdrm_device_release(dev));
    s->host.now_us = NULL; s->host.yield = NULL;
    /* CLOSE: drm_release drops the handle. */
    a.kind = CIUKI_DRM_CLOSE; a.bytes = 0;
    CHECK(!drm_dispatch(s, 10, &a, NULL, 0, &fb, true) && !s->drm && ciuki_test_objects == 0);
    CHECK(client_closes == 1);   /* fx-radeonops final round: once, after the file's release */
    /* A revoked lease: the reap closes the client. */
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info);
    CHECK(!drm_dispatch_lease(s, 10, &a, &info, sizeof(info), &fb) && s->drm);
    c.size = 8192; c.handle = 0;
    CHECK(!ciuki_u_write(NULL, ca, &c, sizeof(c)));
    CHECK(control_ref(s, &a, DRM_IOCTL_CIUKITEST_CREATE, ca, &fb, &out) == 0 && ciuki_test_objects == 1);
    drm_reap(s, gone);
    CHECK(!s->drm && ciuki_test_objects == 0 && !s->quarantined);
    CHECK(client_closes == 2);   /* the reap's close is the lease holder's too */
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.files_open == 0);
    /* fx-radeonops review Low 3: an OPEN refused after its layout succeeded
     * (here the owner's device is unbound: ENODEV before any file) gives back
     * what the layout took, once; a refusing layout took nothing. */
    owner.device = NULL;
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info);
    CHECK(drm_dispatch_lease(s, 10, &a, &info, sizeof(info), &fb) == -ENODEV && !s->drm);
    CHECK(client_closes == 3);
    owner.device = dev;
    layout_answer = -EAGAIN;
    CHECK(drm_dispatch_lease(s, 10, &a, &info, sizeof(info), &fb) == -EAGAIN && !s->drm);
    CHECK(client_closes == 3);
    layout_answer = 0;
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.files_open == 0);

    /* fx-svga round 4: CIUKI_DRM_IOCTL_PRESENT (abi.h, _IOW('C', 3, 24)).
     * Without the owner's hook it reaches upstream drm_ioctl: a foreign
     * ioctl type, -ENOTTY, nothing copied back (the client's CPU path). */
    CHECK(CIUKI_DRM_IOCTL_PRESENT == _IOW('C', 3, struct ciuki_drm_present));
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info); a.width = 320; a.height = 200;
    CHECK(!drm_dispatch_lease(s, 10, &a, &info, sizeof(info), &fb) && s->drm && info.width == 320);
    uint32_t pa = 0x100f2000u;
    struct ciuki_drm_present pr = { .handle = 5, .offset = 64, .pitch = 1280, .width = 320, .height = 200, .cpp = 4 };
    CHECK(!ciuki_u_write(NULL, pa, &pr, sizeof(pr)));
    CHECK(control_ref(s, &a, CIUKI_DRM_IOCTL_PRESENT, pa, &fb, &out) == -ENOTTY && out == 0 && !presents);
    /* With the hook: the kernel's copy of the record and the lease the
     * owner's layout planned at OPEN (never the client's destination). */
    owner.present_bo = present_bo;
    CHECK(control_ref(s, &a, CIUKI_DRM_IOCTL_PRESENT, pa, &fb, &out) == 0 && out == 0 && presents == 1);
    CHECK(!memcmp(&seen, &pr, sizeof(pr)) && seen_file);
    CHECK(seen_lease.width == 320 && seen_lease.height == 200 && seen_lease.driver == 0x8002u && seen_lease.generation == 7);
    present_answer = -EOPNOTSUPP;
    CHECK(control_ref(s, &a, CIUKI_DRM_IOCTL_PRESENT, pa, &fb, &out) == -EOPNOTSUPP && presents == 2);
    present_answer = 0;
    /* A record of another size never reaches the hook. */
    unsigned char kp[24];
    memcpy(kp, &pr, sizeof(kp));
    struct drm_control_ref rp = { .user = &(struct drm_user_copy){ NULL, ciuki_u_read, ciuki_u_write },
                                  .record_bytes = sizeof(struct ciuki_drm_ioctl_ref), .argument = kp,
                                  .argument_bytes = 16 };
    rp.ioctl.argument_address = pa; rp.ioctl.argument_bytes = 16;
    a.kind = CIUKI_DRM_CONTROL_REF; a.resource = CIUKI_DRM_IOCTL_PRESENT; a.format = 0; a.bytes = sizeof(rp.ioctl);
    CHECK(drm_dispatch(s, 10, &a, &rp, sizeof(rp.ioctl), &fb, true) == -EINVAL && presents == 2);
    a.kind = CIUKI_DRM_CLOSE; a.bytes = 0;
    CHECK(!drm_dispatch(s, 10, &a, NULL, 0, &fb, true) && !s->drm);
    /* fx-r300 c21 (design f7-family-radeon-r300.md 21.34): an OPEN whose
     * layout names a DRI2 back opens the primary node (its first opener is
     * the master, so the master-only ioctl is admitted) and the owner
     * authenticates that file; a refusal closes it and fails the OPEN.
     * Without the hook, or without back, the render node as above.
     * c24: the whole-mode DRI2 client is the present lease's (since
     * fx-gpuhist round 24 drm.c marks a non-lease OPEN as a window
     * drawable's client, which needs the owner's present_window_bo). */
    owner.layout = layout_back; owner.authenticate = authenticate;
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info); a.width = 640; a.height = 480;
    CHECK(!drm_dispatch_lease(s, 10, &a, &info, sizeof(info), &fb) && s->drm && info.back == 77);
    CHECK(auths == 1 && auth_file);
    CHECK(control_ref(s, &a, DRM_IOCTL_CIUKITEST_MASTER, 0, &fb, &out) == 0 && out == 0);
    a.kind = CIUKI_DRM_CLOSE; a.bytes = 0;
    CHECK(!drm_dispatch(s, 10, &a, NULL, 0, &fb, true) && !s->drm);
    auth_answer = -EACCES;
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info);
    CHECK(drm_dispatch_lease(s, 10, &a, &info, sizeof(info), &fb) == -EACCES && !s->drm && auths == 2);
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.files_open == 0);
    auth_answer = 0;
    puts("PASS fx-r300 c21 adapter: a DRI2 back layout opens the primary node, the owner authenticates it, a refusal closes it");
    /* fx-r300 c24 (drm.h buffers, abi.h CIUKI_DRM_BUFFERS): the primary
     * client asks its buffers again: the owner's layout runs with the
     * request's kind and size, the lease (present_bo's) is the new one; a
     * render-node client offered a back is refused (it cannot open names). */
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info); a.width = 640; a.height = 480;
    CHECK(!drm_dispatch_lease(s, 10, &a, &info, sizeof(info), &fb) && s->drm && info.back == 77);
    a.kind = CIUKI_DRM_BUFFERS; a.bytes = sizeof(info); a.width = 320; a.height = 200;
    memset(&info, 0, sizeof(info));
    CHECK(!drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) && info.back == 77 && info.width == 320 &&
          info.color_pitch == 1280);
    a.width = 641;
    CHECK(drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) == -EINVAL);   /* beyond the screen */
    a.kind = CIUKI_DRM_CLOSE; a.bytes = 0; a.width = 640; a.height = 480;
    CHECK(!drm_dispatch(s, 10, &a, NULL, 0, &fb, true) && !s->drm);
    owner.layout = layout_back_on_buffers;
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info);
    CHECK(!drm_dispatch_lease(s, 10, &a, &info, sizeof(info), &fb) && s->drm && !info.back);   /* the render node */
    a.kind = CIUKI_DRM_BUFFERS; a.bytes = sizeof(info);
    CHECK(drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) == -EACCES && buffer_layouts == 1);
    a.kind = CIUKI_DRM_CLOSE; a.bytes = 0;
    CHECK(!drm_dispatch(s, 10, &a, NULL, 0, &fb, true) && !s->drm);
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.files_open == 0);
    owner.layout = layout; owner.authenticate = NULL;
    puts("PASS fx-r300 c24 adapter: BUFFERS re-asks the owner's layout at the new size for the primary client; beyond "
         "the screen EINVAL; a back offered to a render-node client EACCES");

    /* fx-gpuhist round 24 (lead decision 4): a window drawable's client
     * (drm_dispatch's OPEN outside the present lease: drm.c window_open).
     * Without the owner's present_window_bo the OPEN is refused and opens no
     * file. */
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info); a.width = 640; a.height = 480; a.token = 21;
    CHECK(drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) == -EOPNOTSUPP && !s->drm);
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.files_open == 0);
    owner.present_window_bo = present_window_bo;
    presents = 0;
    CHECK(!drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) && s->drm && info.width == 640);
    /* A 1024x768 XRGB8888 screen; the window's client area at 100,50, its
     * lower right part covered (two boxes). */
    struct fb_device screen = { .width = 1024, .height = 768, .bpp = 32, .pitch = 4096, .generation = 7 };
    struct render3d_window w = { .x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                 .box = { { 100, 50, 420, 530 }, { 420, 50, 740, 290 } } };
    /* Nothing recorded yet: refused, the owner not asked. */
    CHECK(window_present(s, &a, CIUKI_DRM_FRONT, &screen, &w) == -EINVAL && !window_calls);
    /* Round 25 (lead decision 2): the record holds the object, looked up
     * once as drm_gem_fb_init_with_funcs does: a handle the file does not
     * hold is refused with its -ENOENT, an object smaller than the record's
     * rows with its -EINVAL (min_size), and neither records anything. */
    unsigned objects0 = ciuki_test_objects;
    struct ciuki_drm_present wp = { .handle = 0x99, .offset = 128, .pitch = 2560, .width = 640, .height = 480, .cpp = 4 };
    CHECK(!ciuki_u_write(NULL, pa, &wp, sizeof(wp)));
    CHECK(control_ref(s, &a, CIUKI_DRM_IOCTL_PRESENT, pa, &fb, &out) == -ENOENT && out == 0);
    struct drm_ciukitest_create small = { .size = 128 + 479u * 2560u + 2560u - 1u };   /* one byte short of the rows */
    CHECK(!ciuki_u_write(NULL, ca, &small, sizeof(small)));
    CHECK(control_ref(s, &a, DRM_IOCTL_CIUKITEST_CREATE, ca, &fb, &out) == 0);
    CHECK(!ciuki_u_read(NULL, &small, ca, sizeof(small)) && small.handle && ciuki_test_objects == objects0 + 1);
    wp.handle = small.handle;
    CHECK(!ciuki_u_write(NULL, pa, &wp, sizeof(wp)));
    /* (the object is page-rounded: 128 + 479 * 2560 + 2560 = 1228928 = 300 pages + 128, so 301 pages hold it) */
    struct drm_ciukitest_create tiny = { .size = 4096 };
    CHECK(!ciuki_u_write(NULL, ca, &tiny, sizeof(tiny)));
    CHECK(control_ref(s, &a, DRM_IOCTL_CIUKITEST_CREATE, ca, &fb, &out) == 0);
    CHECK(!ciuki_u_read(NULL, &tiny, ca, sizeof(tiny)) && tiny.handle && ciuki_test_objects == objects0 + 2);
    wp.handle = tiny.handle;
    CHECK(!ciuki_u_write(NULL, pa, &wp, sizeof(wp)));
    CHECK(control_ref(s, &a, CIUKI_DRM_IOCTL_PRESENT, pa, &fb, &out) == -EINVAL);
    CHECK(window_present(s, &a, CIUKI_DRM_FRONT, &screen, &w) == -EINVAL && !window_calls);
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.bo_holds_ciuki == 0);
    /* PRESENT records the frame (never the lease's present_bo): object A. */
    wp.handle = small.handle;
    CHECK(!ciuki_u_write(NULL, pa, &wp, sizeof(wp)));
    CHECK(control_ref(s, &a, CIUKI_DRM_IOCTL_PRESENT, pa, &fb, &out) == 0 && out == 0 && !presents && !window_calls);
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.bo_holds_ciuki == 1);
    /* A record larger than the drawable or of another depth: refused. */
    struct ciuki_drm_present bad = wp;
    bad.width = 641; bad.pitch = 2564;
    CHECK(!ciuki_u_write(NULL, pa, &bad, sizeof(bad)));
    CHECK(control_ref(s, &a, CIUKI_DRM_IOCTL_PRESENT, pa, &fb, &out) == -EINVAL);
    bad = wp; bad.cpp = 2;
    CHECK(!ciuki_u_write(NULL, pa, &bad, sizeof(bad)));
    CHECK(control_ref(s, &a, CIUKI_DRM_IOCTL_PRESENT, pa, &fb, &out) == -EINVAL);
    /* PRESENT_WINDOW: the recorded object (the refused records did not
     * replace it), one rectangle per box: {source x, y, destination x, y,
     * width, height}. */
    CHECK(!window_present(s, &a, CIUKI_DRM_FRONT, &screen, &w) && window_calls == 1 && window_count == 2);
    CHECK(!memcmp(&window_seen, &wp, sizeof(wp)) && window_file && window_fb == &screen);
    struct drm_gem_object *frame_a = window_frame;
    CHECK(frame_a && window_frame_size == 301u * 4096u);
    static const uint32_t want[2][6] = { { 0, 0, 100, 50, 320, 480 }, { 320, 0, 420, 50, 320, 240 } };
    CHECK(!memcmp(window_rect, want, sizeof(want)));
    /* BACK names the same object (no private front plane). */
    CHECK(!window_present(s, &a, CIUKI_DRM_BACK, &screen, &w) && window_calls == 2 && window_count == 2);
    CHECK(!memcmp(window_rect, want, sizeof(want)) && window_seen.handle == small.handle && window_frame == frame_a);
    /* Refused before the owner: another plane, a screen of another depth,
     * a box outside the screen, outside the window or beyond the recorded
     * object, an empty box. */
    CHECK(window_present(s, &a, 7, &screen, &w) == -EINVAL);
    struct fb_device deep16 = screen;
    deep16.bpp = 16; deep16.pitch = 2048;
    CHECK(window_present(s, &a, CIUKI_DRM_FRONT, &deep16, &w) == -EACCES);
    struct render3d_window wb = w;
    wb.box[1].x2 = 1025;
    CHECK(window_present(s, &a, CIUKI_DRM_FRONT, &screen, &wb) == -EINVAL);
    wb = w; wb.box[0].x1 = 99;
    CHECK(window_present(s, &a, CIUKI_DRM_FRONT, &screen, &wb) == -EINVAL);
    wb = w; wb.box[0].y2 = 531;
    CHECK(window_present(s, &a, CIUKI_DRM_FRONT, &screen, &wb) == -EINVAL);
    wb = w; wb.box[1].x2 = 420;
    CHECK(window_present(s, &a, CIUKI_DRM_FRONT, &screen, &wb) == -EINVAL);
    CHECK(window_calls == 2);
    /* The owner's refusal is the request's answer. */
    window_answer = -ENOENT;
    CHECK(window_present(s, &a, CIUKI_DRM_FRONT, &screen, &w) == -ENOENT && window_calls == 3);
    window_answer = 0;
    /* No box: the owner's idle proof alone. */
    struct render3d_window none = { .x = 100, .y = 50, .count = 0, .flags = R3D_WINDOW_RELEASE };
    CHECK(!window_present(s, &a, CIUKI_DRM_FRONT, &screen, &none) && window_calls == 4 && !window_count);
    /* The desktop's exposure repaint copies the last completed frame while
     * the client sent nothing since its record... */
    struct render3d_window repaint = w;
    repaint.flags = R3D_WINDOW_RELEASE | R3D_WINDOW_REPAINT;
    CHECK(!window_present(s, &a, CIUKI_DRM_FRONT, &screen, &repaint) && window_calls == 5 && window_count == 2);
    /* ...and is refused once a module request followed it (the object may
     * hold a frame being drawn), while the client's own swap still copies;
     * the next record makes the frame repaintable again. */
    uint32_t cb = 0x100f3000u;
    struct drm_ciukitest_create cw = { .size = 4096 };
    CHECK(!ciuki_u_write(NULL, cb, &cw, sizeof(cw)));
    CHECK(control_ref(s, &a, DRM_IOCTL_CIUKITEST_CREATE, cb, &fb, &out) == 0);
    CHECK(window_present(s, &a, CIUKI_DRM_FRONT, &screen, &repaint) == -EAGAIN && window_calls == 5);
    CHECK(!window_present(s, &a, CIUKI_DRM_FRONT, &screen, &w) && window_calls == 6);
    CHECK(!ciuki_u_write(NULL, pa, &wp, sizeof(wp)));
    CHECK(control_ref(s, &a, CIUKI_DRM_IOCTL_PRESENT, pa, &fb, &out) == 0);
    CHECK(!window_present(s, &a, CIUKI_DRM_FRONT, &screen, &repaint) && window_calls == 7);
    /* Another client's request: drm.c refuses it before the adapter. */
    struct ciuki_w32_render3d_args other_client = a;
    other_client.token = 22;
    CHECK(window_present(s, &other_client, CIUKI_DRM_FRONT, &screen, &w) == -EACCES && window_calls == 7);
    /* The lease's PRESENT hook was never used for the window's client. */
    CHECK(!presents);
    /* Round 25: the record re-took A (the same object, one reference: the
     * previous one dropped). GEM_CLOSE of A's handle leaves A alive, held by
     * the record (a Linux framebuffer's objects outlive their handles):
     * PRESENT_WINDOW and the repaint still copy A (GEM_CLOSE no longer
     * refuses the repaint), and a record through the closed handle is
     * refused (-ENOENT) and keeps A. */
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.bo_holds_ciuki == 1 && window_frame == frame_a);
    uint32_t gc = 0x100f4000u;
    struct drm_gem_close close_a = { .handle = small.handle };
    CHECK(!ciuki_u_write(NULL, gc, &close_a, sizeof(close_a)));
    CHECK(control_ref(s, &a, DRM_IOCTL_GEM_CLOSE, gc, &fb, &out) == 0 && out == 0);
    CHECK(ciuki_test_objects == objects0 + 3);                       /* A held; the tiny and cw objects by their handles */
    window_frame = NULL;
    CHECK(!window_present(s, &a, CIUKI_DRM_FRONT, &screen, &w) && window_calls == 8 && window_frame == frame_a);
    CHECK(window_frame_size == 301u * 4096u && !memcmp(window_rect, want, sizeof(want)));
    CHECK(!window_present(s, &a, CIUKI_DRM_FRONT, &screen, &repaint) && window_calls == 9 && window_frame == frame_a);
    CHECK(control_ref(s, &a, CIUKI_DRM_IOCTL_PRESENT, pa, &fb, &out) == -ENOENT);
    CHECK(!window_present(s, &a, CIUKI_DRM_FRONT, &screen, &repaint) && window_calls == 10 && window_frame == frame_a);
    /* A second frame (object B) replaces A: A's last reference goes (it is
     * freed: its handle was closed), B is held once. */
    struct drm_ciukitest_create big = { .size = 2u << 20 };
    CHECK(!ciuki_u_write(NULL, ca, &big, sizeof(big)));
    CHECK(control_ref(s, &a, DRM_IOCTL_CIUKITEST_CREATE, ca, &fb, &out) == 0);
    CHECK(!ciuki_u_read(NULL, &big, ca, sizeof(big)) && big.handle && ciuki_test_objects == objects0 + 4);
    wp.handle = big.handle;
    CHECK(!ciuki_u_write(NULL, pa, &wp, sizeof(wp)));
    CHECK(control_ref(s, &a, CIUKI_DRM_IOCTL_PRESENT, pa, &fb, &out) == 0);
    CHECK(ciuki_test_objects == objects0 + 3);                       /* A freed */
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.bo_holds_ciuki == 1);
    CHECK(!window_present(s, &a, CIUKI_DRM_FRONT, &screen, &repaint) && window_calls == 11);
    CHECK(window_frame && window_frame != frame_a && window_frame_size == (2u << 20) && window_seen.handle == big.handle);
    /* B's handle closed too: the window close drops B's reference exactly
     * once (B freed, nothing held, the file released). */
    close_a.handle = big.handle;
    CHECK(!ciuki_u_write(NULL, gc, &close_a, sizeof(close_a)));
    CHECK(control_ref(s, &a, DRM_IOCTL_GEM_CLOSE, gc, &fb, &out) == 0 && ciuki_test_objects == objects0 + 3);
    a.kind = CIUKI_DRM_CLOSE; a.bytes = 0;
    CHECK(!drm_dispatch(s, 10, &a, NULL, 0, &fb, true) && !s->drm);
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.files_open == 0 && st0.bo_holds_ciuki == 0 && ciuki_test_objects == objects0);
    /* A revoked window client (the reap's close) and a client closed with
     * its frame's handle still open: the reference dropped once each. */
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info);
    CHECK(!drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) && s->drm);
    for (unsigned round = 0; round < 2; round++) {
        struct drm_ciukitest_create rc = { .size = 2u << 20 };
        CHECK(!ciuki_u_write(NULL, ca, &rc, sizeof(rc)));
        CHECK(control_ref(s, &a, DRM_IOCTL_CIUKITEST_CREATE, ca, &fb, &out) == 0);
        CHECK(!ciuki_u_read(NULL, &rc, ca, sizeof(rc)) && rc.handle);
        wp.handle = rc.handle;
        CHECK(!ciuki_u_write(NULL, pa, &wp, sizeof(wp)));
        CHECK(control_ref(s, &a, CIUKI_DRM_IOCTL_PRESENT, pa, &fb, &out) == 0);
        if (!round) {
            close_a.handle = rc.handle;
            CHECK(!ciuki_u_write(NULL, gc, &close_a, sizeof(close_a)));
            CHECK(control_ref(s, &a, DRM_IOCTL_GEM_CLOSE, gc, &fb, &out) == 0);
        }
        CHECK(ciuki_test_objects == objects0 + 1);
        linuxdrm_get_stats(dev, &st0);
        CHECK(st0.bo_holds_ciuki == 1);
        if (!round) {
            drm_reap(s, gone);                                       /* the revoke */
            CHECK(!s->drm && !s->quarantined);
            a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info);
            CHECK(!drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) && s->drm);
        } else {
            a.kind = CIUKI_DRM_CLOSE; a.bytes = 0;
            CHECK(!drm_dispatch(s, 10, &a, NULL, 0, &fb, true) && !s->drm);
        }
        linuxdrm_get_stats(dev, &st0);
        CHECK(st0.bo_holds_ciuki == 0 && ciuki_test_objects == objects0);
    }
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.files_open == 0);
    /* A full-screen lease client keeps present_bo and has no window present. */
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info); a.token = 4;
    CHECK(!drm_dispatch_lease(s, 10, &a, &info, sizeof(info), &fb) && s->drm);
    CHECK(!ciuki_u_write(NULL, pa, &wp, sizeof(wp)));
    CHECK(control_ref(s, &a, CIUKI_DRM_IOCTL_PRESENT, pa, &fb, &out) == 0 && presents == 1);
    CHECK(window_present(s, &a, CIUKI_DRM_FRONT, &screen, &w) == -EOPNOTSUPP && window_calls == 11);
    a.kind = CIUKI_DRM_CLOSE; a.bytes = 0;
    CHECK(!drm_dispatch(s, 10, &a, NULL, 0, &fb, true) && !s->drm);
    /* fx-gpuhist round 26 (lead decision 2): a 16-bit window client on a 5:5:5 desktop (the frame is R5G6B5): the adapter
     * calls the owner's present_window_convert with the mode, never present_window_bo; without the hook the request is
     * refused (-EOPNOTSUPP) and nothing reaches the screen; the helper reads the held object's view once and converts
     * into the screen (every pixel compared); a 5:6:5 desktop keeps present_window_bo. */
    {
        static uint16_t scan[1024 * 768];
        struct fb_device s555 = { .width = 1024, .height = 768, .bpp = 16, .pitch = 2048, .generation = 7, .mapped = (uint8_t *)scan,
                                  .size = 2048u * 768u, .red_size = 5, .green_size = 5, .blue_size = 5, .red_pos = 10, .green_pos = 5 };
        struct fb_device s565 = s555;
        s565.green_size = 6; s565.red_pos = 11;
        layout_bits = 16;
        struct ciuki_w32_render3d_args wa = a;
        wa.kind = CIUKI_DRM_OPEN; wa.bytes = sizeof(info); wa.token = 21; wa.width = 640; wa.height = 480;
        /* fx-d3d89 round 4: a window client opens on its desktop, the 16 bpp one (drm.c checks the depth at OPEN). */
        CHECK(!drm_dispatch(s, 10, &wa, &info, sizeof(info), &s555, true) && s->drm);
        struct drm_ciukitest_create obj = { .size = 640u * 480u * 2u + 4096u, .tag = 7 };
        CHECK(!ciuki_u_write(NULL, ca, &obj, sizeof(obj)));
        CHECK(control_ref(s, &wa, DRM_IOCTL_CIUKITEST_CREATE, ca, &fb, &out) == 0);
        CHECK(!ciuki_u_read(NULL, &obj, ca, sizeof(obj)) && obj.handle);
        struct ciuki_drm_present rec = { .handle = obj.handle, .offset = 128, .pitch = 1280, .width = 640, .height = 480, .cpp = 2 };
        CHECK(!ciuki_u_write(NULL, pa, &rec, sizeof(rec)));
        CHECK(control_ref(s, &wa, CIUKI_DRM_IOCTL_PRESENT, pa, &fb, &out) == 0);
        extern unsigned ciuki_test_vmaps, ciuki_test_vunmaps;
        unsigned calls0 = window_calls, vm0 = ciuki_test_vmaps, vu0 = ciuki_test_vunmaps;
        for (unsigned i = 0; i < 1024 * 768; i++) scan[i] = 0xc0deu;
        owner.present_window_convert = NULL;
        CHECK(window_present(s, &wa, CIUKI_DRM_FRONT, &s555, &w) == -EOPNOTSUPP && window_calls == calls0 && !convert_calls &&
              scan[60 * 1024 + 110] == 0xc0deu);
        owner.present_window_convert = present_window_convert;
        CHECK(!window_present(s, &wa, CIUKI_DRM_FRONT, &s555, &w));
        CHECK(window_calls == calls0 && convert_calls == 1 && convert_mode_seen == DRM_CONVERT_0565_TO_1555 &&
              ciuki_test_vmaps == vm0 + 1 && ciuki_test_vunmaps == vu0 + 1);
        unsigned bad = 0;
        for (unsigned y = 0; y < 768; y++)
            for (unsigned x = 0; x < 1024; x++) {
                bool in1 = x >= 100 && x < 420 && y >= 50 && y < 530, in2 = x >= 420 && x < 740 && y >= 50 && y < 290;
                uint16_t want = 0xc0deu;
                if (in1 || in2) {
                    size_t at = rec.offset + (size_t)(y - 50) * rec.pitch + (size_t)(x - 100) * 2u;
                    uint16_t src = (uint16_t)(CIUKI_TEST_PATTERN(7, at) | (CIUKI_TEST_PATTERN(7, at + 1) << 8));
                    want = drm_pixel_0565_to_1555(src);
                }
                bad += scan[y * 1024 + x] != want;
            }
        CHECK(!bad);
        /* the owner's refusal is the request's answer; a rectangle beyond the record or an object too short is refused by
         * the helper before the screen is written */
        for (unsigned i = 0; i < 1024 * 768; i++) scan[i] = 0xc0deu;
        convert_answer = -EBUSY;
        CHECK(window_present(s, &wa, CIUKI_DRM_FRONT, &s555, &w) == -EBUSY && scan[60 * 1024 + 110] == 0xc0deu);
        convert_answer = 0;
        {
            struct linuxdrm_file *file = convert_file;
            struct drm_gem_object *held = NULL;
            CHECK(!linuxdrm_bo_hold(file, obj.handle, &held) && held);
            static const uint32_t past[1][6] = { { 1, 0, 10, 10, 640, 10 } };        /* 1 + 640 > 640 */
            static const uint32_t ok[1][6] = { { 0, 0, 10, 10, 8, 8 } };
            static const uint32_t off_screen[1][6] = { { 0, 0, 1020, 10, 8, 8 } };    /* 1020 + 8 > 1024 */
            CHECK(linuxdrm_ciuki_convert_frame(file, held, &rec, &s555, past, 1, DRM_CONVERT_0565_TO_1555) == -EINVAL);
            CHECK(linuxdrm_ciuki_convert_frame(file, held, &rec, &s555, off_screen, 1, DRM_CONVERT_0565_TO_1555) == -EINVAL);
            CHECK(linuxdrm_ciuki_convert_frame(file, held, &rec, &s555, ok, 0, DRM_CONVERT_0565_TO_1555) == -EINVAL);
            struct ciuki_drm_present beyond = rec;
            beyond.offset = 2u << 20;                                                 /* rows end past the object */
            CHECK(linuxdrm_ciuki_convert_frame(file, held, &beyond, &s555, ok, 1, DRM_CONVERT_0565_TO_1555) == -EINVAL);
            CHECK(linuxdrm_ciuki_convert_frame(file, held, &rec, &s565, ok, 1, DRM_CONVERT_0565_TO_1555) == 0);   /* mode as told */
            struct fb_device nomap = s555;
            nomap.mapped = NULL;
            CHECK(linuxdrm_ciuki_convert_frame(file, held, &rec, &nomap, ok, 1, DRM_CONVERT_0565_TO_1555) == -EOPNOTSUPP);
            CHECK(linuxdrm_ciuki_convert_frame(file, NULL, &rec, &s555, ok, 1, DRM_CONVERT_0565_TO_1555) == 0);    /* by the handle */
            CHECK(scan[10 * 1024 + 1020] == 0xc0deu && ciuki_test_vmaps == ciuki_test_vunmaps);
            linuxdrm_bo_put(file, held);
        }
        /* a 5:6:5 desktop is the frame's layout: present_window_bo, not the converted copy */
        CHECK(!window_present(s, &wa, CIUKI_DRM_FRONT, &s565, &w) && window_calls == calls0 + 1 && convert_calls == 2 + 0 * 1);
        owner.present_window_convert = NULL;
        wa.kind = CIUKI_DRM_CLOSE; wa.bytes = 0;
        CHECK(!drm_dispatch(s, 10, &wa, NULL, 0, &fb, true) && !s->drm);
        layout_bits = 32;
        puts("PASS fx-gpuhist round 26 adapter converted window present: a 5:6:5 frame on a 5:5:5 desktop goes to the owner's "
             "present_window_convert with the mode (never present_window_bo; without the hook EOPNOTSUPP, nothing on the screen), "
             "the helper reads the held object's view once and converts into the screen (every pixel compared), refuses "
             "a rectangle beyond the record or the screen, rows past the object and a screen without a mapping; a 5:6:5 "
             "desktop keeps present_window_bo");
    }
    owner.present_window_bo = NULL;
    puts("PASS fx-gpuhist round 24 adapter window present: a window drawable's OPEN needs the owner's present_window_bo; "
         "its PRESENT records the object (refused beyond the drawable or of another depth); PRESENT_WINDOW FRONT and BACK "
         "copy the record through the owner, one rectangle per box; no record, another depth, boxes outside screen, window "
         "or object refused before the owner; count 0 the owner's idle proof; the repaint refused (EAGAIN) after a module "
         "request until the next record; a lease client keeps present_bo");
    puts("PASS fx-gpuhist round 25 adapter window frame held: PRESENT looks the handle up once and holds the object "
         "(unknown handle ENOENT, object smaller than the rows EINVAL, neither recorded); after GEM_CLOSE of the handle "
         "PRESENT_WINDOW and the repaint still get the held object (GEM_CLOSE does not refuse the repaint), a record "
         "through the closed handle ENOENT keeps it; a second frame drops the first (freed), the window close, the "
         "revoke's reap and a close with the handle open drop the reference exactly once (holds 0, objects freed)");
    linuxdrm_ciuki_unregister(&owner);
    /* An owner registered before its module is bound (device NULL): QUERY
     * plans the layout, OPEN answers ENODEV and publishes no client. */
    struct linuxdrm_ciuki_owner early = { .service = s, .layout = layout };
    CHECK(!linuxdrm_ciuki_register(&early));
    q.width = 320; q.height = 200;
    CHECK(!drm_dispatch(s, 11, &q, &info, sizeof(info), &fb, false) && info.width == 320 && !s->drm);
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info);
    CHECK(drm_dispatch_lease(s, 10, &a, &info, sizeof(info), &fb) == -ENODEV && !s->drm);
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.files_open == 0);
    /* fx-kmod K2: the display binding's end forgets a record left registered,
     * so nothing points into the unloaded module and the module loaded again
     * (at any address) registers. */
    uint32_t elo = (uint32_t)(uintptr_t)&early, ehi = elo + (uint32_t)sizeof(early);
    CHECK(linuxdrm_references(elo, ehi) == 1 && !linuxdrm_ciuki_maps_live());
    linuxdrm_ciuki_unbind_clear();
    CHECK(!linuxdrm_references(elo, ehi));
    CHECK(!linuxdrm_ciuki_register(&early) && linuxdrm_references(elo, ehi) == 1);
    linuxdrm_ciuki_unregister(&early);
    CHECK(!linuxdrm_references(elo, ehi));
    puts("PASS fx-kmod K2 adapter: the owner record counted in the module range, forgotten at the binding end, registered again");
    render_client_tests(dev);   /* fx-drmrender */
    free(s);
    printf("adapter: linuxdrm_ciuki_driver behind V/drm/drm.c: QUERY/OPEN/CONTROL_REF/control_out/refusals/poll/CLOSE/reap, "
           "PRESENT to the owner with its lease (ENOTTY without), owner before its module PASS\n");
    return 0;
}
