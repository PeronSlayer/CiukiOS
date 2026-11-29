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
static int layout(void *ctx, const struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                  struct ciuki_drm_info *i)
{
    (void)ctx; (void)s;
    layouts++;
    *i = (struct ciuki_drm_info){ .version = CIUKI_DRM_VERSION, .driver = 0x8002u, .generation = 7,
                                  .width = a->width, .height = a->height, .color_bits = 32, .depth_bits = 24 };
    return 0;
}
static bool live(uint32_t p, uint32_t t, uint32_t g) { (void)p; (void)t; (void)g; return true; }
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
static unsigned auths;
static int auth_answer;
static struct linuxdrm_file *auth_file;
static int authenticate(void *ctx, struct linuxdrm_file *f) { (void)ctx; auths++; auth_file = f; return auth_answer; }
static bool gone(uint32_t p, uint32_t t, uint32_t g) { (void)p; (void)t; (void)g; return false; }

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

int ciuki_adapter_tests(struct linuxdrm_device *dev)
{
    const struct render3d_backend backend = { .drm = &linuxdrm_ciuki_driver, .qualified = qualified };
    struct render3d_service *s = calloc(1, sizeof(*s));
    CHECK(s);
    s->backend = &backend; s->generation = 7; s->admission = true;
    s->host = (struct render3d_host){ .alloc = allocate, .free = deallocate };
    struct linuxdrm_ciuki_owner owner = { .service = s, .device = dev, .layout = layout };
    CHECK(linuxdrm_ciuki_register(&(struct linuxdrm_ciuki_owner){ .service = s }) == -EINVAL);
    CHECK(!linuxdrm_ciuki_register(&owner));
    struct linuxdrm_ciuki_owner other = owner;
    CHECK(linuxdrm_ciuki_register(&other) == -EBUSY);
    /* fx-kmod K2 (docs/design/kernel-modules.md KM10.7 rule 2, KM10.7.1): the
     * owner record is the display module's storage; the scanner counts it in
     * the module's range only. */
    uint32_t olo = (uint32_t)(uintptr_t)&owner, ohi = olo + (uint32_t)sizeof(owner);
    CHECK(linuxdrm_references(olo, ohi) == 1 && !linuxdrm_references(ohi, ohi + 64));
    struct fb_device fb = { .width = 640, .height = 480, .generation = 7 };
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args q = { .action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_QUERY, .width = 640, .height = 480,
                                         .bytes = sizeof(info) };
    CHECK(!drm_dispatch(s, 11, &q, &info, sizeof(info), &fb, false) && info.driver == 0x8002u && !s->drm);
    struct linuxdrm_stats st0;
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.files_open == 0);
    struct ciuki_w32_render3d_args a = { .action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_OPEN, .token = 4, .generation = 7,
                                         .width = 640, .height = 480, .bytes = sizeof(info) };
    CHECK(!drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) && a.context == 1 && s->drm);
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.files_open == 1 && layouts == 2);
    CHECK(drm_window_open_refused(s));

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
    /* CLOSE: drm_release drops the handle. */
    a.kind = CIUKI_DRM_CLOSE; a.bytes = 0;
    CHECK(!drm_dispatch(s, 10, &a, NULL, 0, &fb, true) && !s->drm && ciuki_test_objects == 0);
    /* A revoked lease: the reap closes the client. */
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info);
    CHECK(!drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) && s->drm);
    c.size = 8192; c.handle = 0;
    CHECK(!ciuki_u_write(NULL, ca, &c, sizeof(c)));
    CHECK(control_ref(s, &a, DRM_IOCTL_CIUKITEST_CREATE, ca, &fb, &out) == 0 && ciuki_test_objects == 1);
    drm_reap(s, gone);
    CHECK(!s->drm && ciuki_test_objects == 0 && !s->quarantined);
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.files_open == 0);

    /* fx-svga round 4: CIUKI_DRM_IOCTL_PRESENT (abi.h, _IOW('C', 3, 24)).
     * Without the owner's hook it reaches upstream drm_ioctl: a foreign
     * ioctl type, -ENOTTY, nothing copied back (the client's CPU path). */
    CHECK(CIUKI_DRM_IOCTL_PRESENT == _IOW('C', 3, struct ciuki_drm_present));
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info); a.width = 320; a.height = 200;
    CHECK(!drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) && s->drm && info.width == 320);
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
     * Without the hook, or without back, the render node as above. */
    owner.layout = layout_back; owner.authenticate = authenticate;
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info); a.width = 640; a.height = 480;
    CHECK(!drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) && s->drm && info.back == 77);
    CHECK(auths == 1 && auth_file);
    CHECK(control_ref(s, &a, DRM_IOCTL_CIUKITEST_MASTER, 0, &fb, &out) == 0 && out == 0);
    a.kind = CIUKI_DRM_CLOSE; a.bytes = 0;
    CHECK(!drm_dispatch(s, 10, &a, NULL, 0, &fb, true) && !s->drm);
    auth_answer = -EACCES;
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info);
    CHECK(drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) == -EACCES && !s->drm && auths == 2);
    linuxdrm_get_stats(dev, &st0);
    CHECK(st0.files_open == 0);
    auth_answer = 0;
    owner.layout = layout; owner.authenticate = NULL;
    puts("PASS fx-r300 c21 adapter: a DRI2 back layout opens the primary node, the owner authenticates it, a refusal closes it");
    linuxdrm_ciuki_unregister(&owner);
    /* An owner registered before its module is bound (device NULL): QUERY
     * plans the layout, OPEN answers ENODEV and publishes no client. */
    struct linuxdrm_ciuki_owner early = { .service = s, .layout = layout };
    CHECK(!linuxdrm_ciuki_register(&early));
    q.width = 320; q.height = 200;
    CHECK(!drm_dispatch(s, 11, &q, &info, sizeof(info), &fb, false) && info.width == 320 && !s->drm);
    a.kind = CIUKI_DRM_OPEN; a.bytes = sizeof(info);
    CHECK(drm_dispatch(s, 10, &a, &info, sizeof(info), &fb, true) == -ENODEV && !s->drm);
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
    free(s);
    printf("adapter: linuxdrm_ciuki_driver behind V/drm/drm.c: QUERY/OPEN/CONTROL_REF/control_out/refusals/poll/CLOSE/reap, "
           "PRESENT to the owner with its lease (ENOTTY without), owner before its module PASS\n");
    return 0;
}
