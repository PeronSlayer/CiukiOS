/* SPDX-License-Identifier: MIT
 * fx-drmrender: the DRM framework's client table (V/drm/drm.c, drm.h
 * "client table", abi.h CIUKI_DRM_RENDER_TOKEN) with a model family:
 * render clients beside the primary (the lease holder), their permission,
 * the device reserved once for all clients (Linux v6.1.100 drm_open's first
 * open, drm_release's last close), process exit, lease revoke, the
 * exclusive full-screen lease, concurrency with the lease holder's
 * transactions, the table's bound, quarantine, teardown and carry. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "tests/host/drm_render_allow.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static struct fb_device fb = { .width = 1024, .height = 768, .bpp = 32, .generation = 7 };
struct model {
    unsigned reserves, unreserves, opens, render_opens, closes, controls, control_refs, presents, transfers, polls;
    unsigned live;              /* open private states */
    int close_answer, poll_answer, render_open_answer;
    uint32_t epoch;             /* the backend's lease epoch (0: none) */
    struct render3d_service *service;
    void (*during_render_open)(void);
};
static struct model m;
struct priv { int render; unsigned id; };
static unsigned next_id;

static void *allocate(void *x, size_t n) { (void)x; return calloc(1, n); }
static void deallocate(void *x, void *p) { (void)x; free(p); }
static bool qualified(void *x, uint32_t g) { (void)x; return g == m.service->generation || g == fb.generation; }
static int reserve(void *x) { (void)x; m.reserves++; return 0; }
static void unreserve(void *x) { (void)x; m.unreserves++; }
static uint32_t lease_epoch(void *x) { (void)x; return m.epoch; }

static int layout(const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *i)
{
    *i = (struct ciuki_drm_info){ .version = CIUKI_DRM_VERSION, .driver = 0x8002u, .generation = m.service->generation,
                                  .width = a->width, .height = a->height, .color_bits = 32, .depth_bits = 24,
                                  .front = 5, .back = 6, .color_pitch = a->width * 4,
                                  .flags = CIUKI_DRM_INFO_PRESENT_PLANE };
    return 0;
}
static int open_device(struct render3d_service *s, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *i,
                       void **p)
{
    (void)s;
    layout(a, i);
    if (a->kind == CIUKI_DRM_QUERY) { *p = NULL; return 0; }
    struct priv *c = calloc(1, sizeof(*c));
    CHECK(c);
    c->id = ++next_id;
    m.opens++; m.live++; *p = c;
    return 0;
}
static int open_render(struct render3d_service *s, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *i,
                       void **p)
{
    (void)s;
    CHECK(a->kind == CIUKI_DRM_OPEN && a->token == CIUKI_DRM_RENDER_TOKEN);
    if (m.during_render_open) { void (*other)(void) = m.during_render_open; m.during_render_open = NULL; other(); }
    if (m.render_open_answer) return m.render_open_answer;
    layout(a, i);
    struct priv *c = calloc(1, sizeof(*c));
    CHECK(c);
    c->render = 1; c->id = ++next_id;
    m.render_opens++; m.live++; *p = c;
    return 0;
}
static int close_device(void *p)
{
    if (m.close_answer) return m.close_answer;
    m.closes++; m.live--; free(p);
    return 0;
}
static int control(void *p, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    (void)p; (void)a; (void)data; (void)bytes; m.controls++; return 0;
}
static int control_ref(void *p, struct ciuki_w32_render3d_args *a, const struct drm_control_ref *r)
{
    (void)a; (void)r;
    m.control_refs++;
    return ((struct priv *)p)->render ? 1000 + (int)((struct priv *)p)->id : (int)((struct priv *)p)->id;
}
static int transfer(void *p, uint32_t f, uint32_t at, void *data, uint32_t n, bool w)
{
    (void)p; (void)f; (void)at; (void)data; (void)n; (void)w; m.transfers++; return 0;
}
static int present(void *p, const struct fb_device *fb) { (void)p; (void)fb; m.presents++; return 0; }
static int present_plane(void *p, const struct fb_device *fb, uint32_t plane) { (void)plane; return present(p, fb); }
static int present_window(void *p, const struct fb_device *fb, uint32_t plane, const struct render3d_window *w)
{
    (void)w; return present_plane(p, fb, plane);
}
static int buffers(void *p, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *i)
{
    (void)p; return layout(a, i);
}
static int wait_vblank(void *p, struct ciuki_drm_wait_vblank *w) { (void)p; (void)w; return 0; }
static int ages(void *p, struct ciuki_drm_ages *g) { (void)p; g->count = 1; return 0; }
static int poll(void *p) { (void)p; m.polls++; return m.poll_answer; }

static struct drm_driver driver = {
    .id = 1, .open = open_device, .close = close_device, .control = control, .transfer = transfer,
    .present = present, .present_plane = present_plane, .poll = poll, .present_window = present_window,
    .control_ref = control_ref, .buffers = buffers, .wait_vblank = wait_vblank, .ages = ages,
    .open_render = open_render,
};
static struct render3d_backend backend = {
    .drm = &driver, .qualified = qualified, .reserve = reserve, .unreserve = unreserve,
};

static struct render3d_service *service_new(void)
{
    struct render3d_service *s = calloc(1, sizeof(*s));
    CHECK(s);
    s->backend = &backend; s->device = &m; s->generation = 7; s->admission = true;
    s->host = (struct render3d_host){ .alloc = allocate, .free = deallocate };
    m = (struct model){ .service = s };
    next_id = 0;
    return s;
}

/* The wire records the transport hands drm.c. */
static struct ciuki_w32_render3d_args render_args(uint32_t kind, uint32_t context)
{
    return (struct ciuki_w32_render3d_args){ .action = CIUKI_R3D_DRM, .kind = kind, .token = CIUKI_DRM_RENDER_TOKEN,
                                             .generation = m.service->generation, .context = context,
                                             .width = 640, .height = 480, .format = 32, .levels = 24 };
}
static int render_open_as(struct render3d_service *s, uint32_t pid, uint32_t *context)
{
    struct ciuki_drm_info info;
    memset(&info, 0xff, sizeof(info));
    struct ciuki_w32_render3d_args a = render_args(CIUKI_DRM_OPEN, 0);
    a.bytes = sizeof(info);
    int e = drm_dispatch(s, pid, &a, &info, sizeof(info), &fb, true);
    if (!e) {
        /* abi.h: the QUERY layout with no lease object named. */
        CHECK(info.version == CIUKI_DRM_VERSION && info.driver == 0x8002u && info.width == 640 && info.height == 480);
        CHECK(!info.front && !info.back && !info.color_pitch && !info.flags && a.context);
        *context = a.context;
    }
    return e;
}
static int render_close_as(struct render3d_service *s, uint32_t pid, uint32_t context)
{
    struct ciuki_w32_render3d_args a = render_args(CIUKI_DRM_CLOSE, context);
    return drm_dispatch(s, pid, &a, NULL, 0, &fb, true);
}
/* A CONTROL_REF as the transport's direct_control sends it. */
static int render_ioctl_as(struct render3d_service *s, uint32_t pid, uint32_t context)
{
    static const struct drm_user_copy user = { 0 };
    struct drm_control_ref r = { .user = &user, .record_bytes = sizeof(struct ciuki_drm_ioctl_ref) };
    struct ciuki_w32_render3d_args a = render_args(CIUKI_DRM_CONTROL_REF, context);
    a.resource = 0xC0106440u; a.bytes = sizeof(r.ioctl);
    return drm_dispatch(s, pid, &a, &r, sizeof(r.ioctl), &fb, true);
}
static int lease_open(struct render3d_service *s, uint32_t pid, uint32_t token, uint32_t *context)
{
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a = { .action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_OPEN, .token = token,
                                         .generation = s->generation, .width = 1024, .height = 768, .format = 32,
                                         .levels = 24, .bytes = sizeof(info) };
    int e = drm_dispatch_lease(s, pid, &a, &info, sizeof(info), &fb);
    if (!e) *context = a.context;
    return e;
}
static int lease_request(struct render3d_service *s, uint32_t pid, uint32_t token, uint32_t context, uint32_t kind)
{
    struct ciuki_w32_render3d_args a = { .action = CIUKI_R3D_DRM, .kind = kind, .token = token,
                                         .generation = s->generation, .context = context };
    if (kind == CIUKI_DRM_CONTROL_REF) {
        static const struct drm_user_copy user = { 0 };
        struct drm_control_ref r = { .user = &user, .record_bytes = sizeof(struct ciuki_drm_ioctl_ref) };
        a.bytes = sizeof(r.ioctl);
        return drm_dispatch(s, pid, &a, &r, sizeof(r.ioctl), &fb, true);
    }
    return drm_dispatch(s, pid, &a, NULL, 0, &fb, true);
}

/* The transport's liveness (render3d_transport.c drm_live, reap_live). */
static uint32_t dead_pid, lease_dead_token;
static bool reap_live(uint32_t pid, uint32_t token, uint32_t generation)
{
    (void)generation;
    if (pid == dead_pid) return false;
    return token != lease_dead_token;
}

static void permission(void)
{
    struct render3d_service *s = service_new();
    uint32_t r = 0;
    CHECK(!render_open_as(s, 20, &r) && drm_render_count(s) == 1 && !s->drm && drm_clients_open(s));
    CHECK(m.reserves == 1 && m.render_opens == 1 && !m.opens);
    /* CONTROL_REF and CONTROL reach the family's driver (its upstream
     * permission decides there). */
    CHECK(render_ioctl_as(s, 20, r) == 1000 + 1 && m.control_refs == 1);
    struct ciuki_w32_render3d_args a = render_args(CIUKI_DRM_CONTROL, r);
    CHECK(!drm_dispatch(s, 20, &a, NULL, 0, &fb, true) && m.controls == 1);
    /* Everything of the lease holder: EACCES before the driver. */
    static const uint32_t refused[] = { CIUKI_DRM_UPLOAD, CIUKI_DRM_READ, CIUKI_DRM_PRESENT, CIUKI_DRM_PRESENT_PLANE,
                                        CIUKI_DRM_BUFFERS, CIUKI_DRM_PRESENT_WINDOW, CIUKI_DRM_PRESENT_BOXES,
                                        CIUKI_DRM_WAIT_VBLANK, CIUKI_DRM_AGES };
    unsigned char page[sizeof(struct ciuki_drm_info)];
    for (unsigned i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        a = render_args(refused[i], r);
        a.resource = CIUKI_DRM_FRONT;
        bool record = refused[i] == CIUKI_DRM_UPLOAD || refused[i] == CIUKI_DRM_READ || refused[i] == CIUKI_DRM_BUFFERS;
        a.bytes = record ? sizeof(page) : 0;
        CHECK(drm_dispatch(s, 20, &a, record ? page : NULL, a.bytes, &fb, true) == -EACCES);
    }
    /* The entry points of the lease holder's other requests. */
    a = render_args(CIUKI_DRM_PRESENT_WINDOW, r); a.resource = CIUKI_DRM_BACK;
    struct render3d_window w = { .count = 0 };
    CHECK(drm_present_window(s, 20, &a, &fb, &w) == -EACCES);
    CHECK(drm_window_clip(s, 20, &a, &w) == -EACCES);
    struct ciuki_drm_wait_vblank v = { 0 };
    a = render_args(CIUKI_DRM_WAIT_VBLANK, r);
    CHECK(drm_wait_vblank(s, 20, &a, &v, NULL, NULL) == -EACCES);
    struct ciuki_drm_ages g;
    a = render_args(CIUKI_DRM_AGES, r);
    CHECK(drm_ages(s, 20, &a, &g) == -EACCES);
    CHECK(!m.presents && !m.transfers && m.control_refs == 1 && m.controls == 1);
    /* Another process, handle or generation: not its client. */
    CHECK(render_ioctl_as(s, 21, r) == -EACCES && render_ioctl_as(s, 20, r + 1) == -EACCES);
    a = render_args(CIUKI_DRM_CONTROL_REF, r); a.generation = 8;
    CHECK(drm_dispatch(s, 20, &a, NULL, 0, &fb, true) == -EACCES);
    CHECK(render_close_as(s, 21, r) == -EACCES && drm_render_count(s) == 1);
    /* An OPEN beyond the screen, of a family without render node, or of a
     * quarantined or closed service. */
    a = render_args(CIUKI_DRM_OPEN, 0); a.width = 2048; a.bytes = sizeof(page);
    CHECK(drm_dispatch(s, 20, &a, page, sizeof(page), &fb, true) == -EINVAL);
    driver.open_render = NULL;
    uint32_t r2 = 0;
    CHECK(render_open_as(s, 20, &r2) == -EOPNOTSUPP && drm_render_count(s) == 1);
    driver.open_render = open_render;
    s->quarantined = true;
    CHECK(render_open_as(s, 20, &r2) == -EACCES && render_ioctl_as(s, 20, r) == -EACCES);
    s->quarantined = false;
    s->admission = false;
    CHECK(render_open_as(s, 20, &r2) == -EACCES);
    s->admission = true;
    /* Without the caller's authority (the transport passes lease_verified
     * only after display_render_drm_live). */
    a = render_args(CIUKI_DRM_OPEN, 0); a.bytes = sizeof(page);
    CHECK(drm_dispatch(s, 20, &a, page, sizeof(page), &fb, false) == -EACCES);
    /* A render client is an application's: the module unbind is refused. */
    CHECK(drm_client_foreign(s));
    uint32_t lo = (uint32_t)(uintptr_t)&driver, hi = lo + (uint32_t)sizeof(driver);
    CHECK(drm_client_references(s, lo, hi) == 1);
    CHECK(!render_close_as(s, 20, r) && !drm_clients_open(s) && m.unreserves == 1 && !m.live);
    CHECK(render_ioctl_as(s, 20, r) == -EACCES && !drm_client_foreign(s));
    free(s);
    puts("fx-drmrender client table: a render client without a lease (no front, back, pitch or flags), CONTROL and "
         "CONTROL_REF to the driver, UPLOAD/READ/PRESENT/PRESENT_PLANE/PRESENT_WINDOW/PRESENT_BOXES/BUFFERS/"
         "WAIT_VBLANK/AGES and the window clip EACCES before the driver, another process/handle/generation EACCES, "
         "no render node EOPNOTSUPP, quarantine and closed admission EACCES, foreign for the unbind PASS");
}

static void beside_the_lease(void)
{
    struct render3d_service *s = service_new();
    uint32_t r1 = 0, r2 = 0, lease = 0;
    /* A render client first: the device is reserved once. */
    CHECK(!render_open_as(s, 20, &r1) && m.reserves == 1);
    /* The exclusive full-screen lease of another process opens beside it:
     * nothing reserved again, the render client untouched. */
    CHECK(!lease_open(s, 30, 4, &lease) && s->drm && m.reserves == 1 && m.opens == 1);
    CHECK(lease_request(s, 30, 4, lease, CIUKI_DRM_PRESENT) == 0 && m.presents == 1);
    CHECK(render_ioctl_as(s, 20, r1) == 1001 && lease_request(s, 30, 4, lease, CIUKI_DRM_CONTROL_REF) == 2);
    /* The lease holder's process opens a render client of its own too. */
    CHECK(!render_open_as(s, 30, &r2) && drm_render_count(s) == 2 && m.reserves == 1);
    /* A render client cannot present, nor reach the lease holder's client. */
    struct ciuki_w32_render3d_args a = render_args(CIUKI_DRM_PRESENT, r2);
    CHECK(drm_dispatch(s, 30, &a, NULL, 0, &fb, true) == -EACCES && m.presents == 1);
    a = render_args(CIUKI_DRM_CONTROL_REF, lease);
    CHECK(drm_dispatch(s, 30, &a, NULL, 0, &fb, true) == -EACCES);
    CHECK(lease_request(s, 30, 4, r2, CIUKI_DRM_PRESENT) == -EACCES);
    /* The lease holder's CLOSE leaves the render clients and the device. */
    CHECK(!lease_request(s, 30, 4, lease, CIUKI_DRM_CLOSE) && !s->drm && m.unreserves == 0);
    CHECK(drm_render_count(s) == 2 && render_ioctl_as(s, 20, r1) == 1001);
    /* A revoked lease: the reap closes the primary only. */
    CHECK(!lease_open(s, 30, 4, &lease) && m.reserves == 1);
    lease_dead_token = 4;
    drm_reap(s, reap_live);
    lease_dead_token = 0;
    CHECK(!s->drm && drm_render_count(s) == 2 && !s->quarantined && m.unreserves == 0);
    /* The desktop's animation client yields to anything and leaves them. */
    uint32_t desk = 0;
    CHECK(!lease_open(s, 30, CIUKI_DRM_DESKTOP_TOKEN, &desk) && s->drm);
    CHECK(!drm_yield_desktop(s, "test") && !s->drm && drm_render_count(s) == 2);
    /* With render clients only, the reap polls the family on the first. */
    unsigned polls = m.polls;
    drm_reap(s, reap_live);
    CHECK(m.polls == polls + 1 && !s->quarantined);
    /* Process exit (drm_release of its files): only that process's client. */
    dead_pid = 30;
    s->recovery_pending=true;s->recovery_attempting=true;
    drm_reap(s,reap_live);CHECK(drm_render_count(s)==2);
    s->recovery_attempting=false;
    drm_reap(s, reap_live);
    s->recovery_pending=false;
    dead_pid = 0;
    CHECK(drm_render_count(s) == 1 && render_ioctl_as(s, 20, r1) == 1001 && render_ioctl_as(s, 30, r2) == -EACCES);
    CHECK(m.unreserves == 0);
    /* A failed-attempt CLOSE is CPU teardown even without render admission
     * or a display lease. Wrong file identity still cannot close it. */
    s->recovery_pending=s->recovery_failed=true;s->admission=false;s->quarantined=true;
    a=render_args(CIUKI_DRM_CLOSE,r1);
    CHECK(drm_dispatch(s,30,&a,NULL,0,NULL,false)==-EACCES && drm_render_count(s)==1);
    CHECK(!drm_dispatch(s,20,&a,NULL,0,NULL,false));
    s->recovery_pending=s->recovery_failed=s->quarantined=false;s->admission=true;
    CHECK(!drm_clients_open(s) && m.unreserves == 1 && !m.live);
    /* A failed poll with render clients only quarantines as the primary's. */
    CHECK(!render_open_as(s, 20, &r1));
    m.poll_answer = -EIO;
    drm_reap(s, reap_live);
    CHECK(s->quarantined && s->faulted && !s->admission && drm_render_count(s) == 1);
    m.poll_answer = 0;
    CHECK(!drm_close_service(s) && !drm_clients_open(s) && m.unreserves == 2);
    free(s);
    puts("fx-drmrender client table: render clients beside the exclusive full-screen lease (device reserved once, "
         "the lease presents, a render client never), the lease holder's CLOSE, revoke reap and the desktop yield "
         "leave them, the reap polls the family with render clients only, process exit closes only that process's "
         "client, the last close releases the device once, a failed poll quarantines PASS");
}

/* Another thread's transaction: a client OPEN or CLOSE holds the lifetime
 * exclusion (drm.c transaction_begin), here seen from inside it. */
static struct render3d_service *nested;
static uint32_t nested_render, nested_lease;
static int nested_ioctl = 1, nested_open = 1, nested_close = 1, nested_lease_open = 1;
static void inside_render_open(void)
{
    uint32_t r = 0;
    nested_ioctl = render_ioctl_as(nested, 20, nested_render);
    nested_open = render_open_as(nested, 21, &r);
    nested_close = render_close_as(nested, 20, nested_render);
    nested_lease_open = lease_open(nested, 30, 4, &nested_lease);
}
static void concurrency(void)
{
    struct render3d_service *s = service_new();
    nested = s;
    CHECK(!render_open_as(s, 20, &nested_render));
    /* While another client's OPEN holds the exclusion: a render request is
     * refused transiently (EAGAIN, libdrm's drmIoctl asks again), an OPEN or
     * CLOSE EBUSY, the lease holder's OPEN EBUSY; nothing reaches the driver. */
    m.during_render_open = inside_render_open;
    uint32_t r = 0;
    CHECK(!render_open_as(s, 22, &r) && drm_render_count(s) == 2);
    CHECK(nested_ioctl == -EACCES && nested_open == -EBUSY && nested_close == -EBUSY && nested_lease_open == -EBUSY);
    CHECK(m.control_refs == 0 && !s->drm);
    /* A close while a render request is in its driver (a user): refused
     * EBUSY, as any close beside a user. */
    s->drm_users++;
    CHECK(render_close_as(s, 20, nested_render) == -EBUSY && drm_render_count(s) == 2);
    CHECK(drm_close_service(s) == -EBUSY && drm_render_count(s) == 2);
    s->drm_users--;
    /* A driver open that fails releases nothing it did not take. */
    m.during_render_open = NULL;
    unsigned unreserves = m.unreserves;
    driver.open_render = open_render;
    m.render_open_answer = -ENOMEM;
    CHECK(render_open_as(s, 23, &r) == -ENOMEM && drm_render_count(s) == 2 && m.unreserves == unreserves);
    m.render_open_answer = 0;
    /* The teardown (render3d_close) closes every client, render first; a
     * refused driver close keeps the client and fails the teardown. */
    uint32_t lease = 0;
    CHECK(!lease_open(s, 30, 4, &lease) && s->drm);
    m.close_answer = -EIO;
    CHECK(render3d_close(s) == -EIO && drm_clients_open(s));
    m.close_answer = 0;
    CHECK(!render3d_close(s) && !drm_clients_open(s) && !m.live && m.unreserves == unreserves + 1);
    free(s);
    puts("fx-drmrender client table: during another client's OPEN a render request EAGAIN, OPEN/CLOSE and the lease "
         "holder's OPEN EBUSY; a close beside a user EBUSY; a failed render open releases nothing it did not take; "
         "the teardown closes every client (a refused close keeps it) and releases the device once PASS");
}

static void lost_admission(void) { m.service->admission = false; }
static void table_bound(void)
{
    struct render3d_service *s = service_new();
    uint32_t r[CIUKI_DRM_RENDER_CLIENTS + 1];
    for (unsigned i = 0; i < CIUKI_DRM_RENDER_CLIENTS; i++) CHECK(!render_open_as(s, 20 + i, &r[i]));
    CHECK(drm_render_count(s) == CIUKI_DRM_RENDER_CLIENTS && m.reserves == 1);
    CHECK(render_open_as(s, 40, &r[CIUKI_DRM_RENDER_CLIENTS]) == -ENFILE && m.render_opens == CIUKI_DRM_RENDER_CLIENTS);
    /* The handles are unique; a closed slot is taken again. */
    for (unsigned i = 1; i < CIUKI_DRM_RENDER_CLIENTS; i++) CHECK(r[i] != r[i - 1]);
    CHECK(!render_close_as(s, 23, r[3]) && drm_render_count(s) == CIUKI_DRM_RENDER_CLIENTS - 1);
    CHECK(!render_open_as(s, 40, &r[3]) && drm_render_count(s) == CIUKI_DRM_RENDER_CLIENTS);
    /* A lost admission during an OPEN: rolled back, nothing published. */
    CHECK(!render_close_as(s, 40, r[3]));
    m.during_render_open = lost_admission;
    CHECK(render_open_as(s, 41, &r[3]) == -EACCES && drm_render_count(s) == CIUKI_DRM_RENDER_CLIENTS - 1);
    s->admission = true;
    /* The handle counter's end. */
    uint32_t saved = s->next_handle;
    s->next_handle = UINT32_MAX;
    CHECK(render_open_as(s, 41, &r[3]) == -ENOSPC);
    s->next_handle = saved;
    CHECK(!drm_close_service(s) && !drm_clients_open(s) && m.unreserves == 1 && !m.live);
    free(s);
    puts("fx-drmrender client table: CIUKI_DRM_RENDER_CLIENTS render clients, the next ENFILE, unique handles, a "
         "closed slot reused, a lost admission rolled back, the handle counter's end ENOSPC PASS");
}

static void carry(void)
{
    struct render3d_service *s = service_new();
    uint32_t r = 0, lease = 0;
    /* No lease epoch: a generation change carries nothing (the service closes). */
    CHECK(!render_open_as(s, 20, &r));
    CHECK(drm_carry(s, 8) == DRM_CARRY_NONE);
    CHECK(!drm_close_service(s));
    /* With the backend's lease epoch every client moves, render ones too. */
    backend.lease_epoch = lease_epoch;
    m.epoch = 3;
    CHECK(!render_open_as(s, 20, &r) && !lease_open(s, 30, 4, &lease));
    fb.generation = 8;
    CHECK(drm_carry(s, 8) == DRM_CARRY_MOVED && s->generation == 8);
    struct ciuki_w32_render3d_args a = render_args(CIUKI_DRM_CONTROL_REF, r);
    a.generation = 7;   /* the OPEN's generation: the kept route renames it */
    CHECK(drm_kept_generation(s, 20, &a) == 8);
    CHECK(render_ioctl_as(s, 20, r) == 1002 && lease_request(s, 30, 4, lease, CIUKI_DRM_CONTROL_REF) == 3);
    /* A client opened under another epoch: nothing moves. */
    m.epoch = 4;
    CHECK(drm_carry(s, 9) == DRM_CARRY_NONE && s->generation == 8);
    CHECK(!drm_close_service(s) && !drm_clients_open(s));
    backend.lease_epoch = NULL;
    fb.generation = 7;
    free(s);
    puts("fx-drmrender client table: a generation change carries render clients only with the backend's lease epoch "
         "(every client kept, their requests renamed to the new generation), otherwise nothing PASS");
}

/* The generated upstream permission (drm_render_allow.h): drm_ioctl's type
 * and number decide, so a request is (type << 8) | nr here. */
#define REQ(type, nr) ((unsigned long)(((unsigned)(type) << 8) | (unsigned)(nr)))
static void permission_tables(void)
{
    /* Core: mode set, page flip, cursor, gamma, framebuffers, master and
     * names are the lease holder's; version, caps, GEM_CLOSE, PRIME and
     * syncobjs are a render node's (drm_ioctl.c drm_ioctls[]). */
    static const struct { unsigned nr; int answer; const char *name; } core[] = {
        { 0x00, 0, "VERSION" }, { 0x0c, 0, "GET_CAP" }, { 0x09, 0, "GEM_CLOSE" },
        { 0x0a, -EACCES, "GEM_FLINK" }, { 0x0b, -EACCES, "GEM_OPEN" }, { 0x02, -EACCES, "GET_MAGIC" },
        { 0x11, -EACCES, "AUTH_MAGIC" }, { 0x1e, -EACCES, "SET_MASTER" }, { 0x0d, -EACCES, "SET_CLIENT_CAP" },
        { 0x3a, -EACCES, "WAIT_VBLANK" }, { 0xa2, -EACCES, "MODE_SETCRTC" }, { 0xb0, -EACCES, "MODE_PAGE_FLIP" },
        { 0xae, -EACCES, "MODE_ADDFB" }, { 0xa3, -EACCES, "MODE_CURSOR" }, { 0xa5, -EACCES, "MODE_SETGAMMA" },
        { 0xa0, -EACCES, "MODE_GETRESOURCES" }, { 0xbc, -EACCES, "MODE_ATOMIC" }, { 0xb1, -EACCES, "MODE_DIRTYFB" },
        { 0x2d, 0, "PRIME_HANDLE_TO_FD" }, { 0xbf, 0, "SYNCOBJ_CREATE" }, { 0x30, -EACCES, "AGP_ACQUIRE" },
        { 0xcf, -EINVAL, "beyond the table" },
    };
    for (unsigned i = 0; i < sizeof(core) / sizeof(core[0]); i++) {
        int e = dra_render_permit(&dra_radeon_table, REQ('d', core[i].nr));
        if (e != core[i].answer) { fprintf(stderr, "core %s: %d\n", core[i].name, e); exit(1); }
    }
    /* Families: command submission and buffer objects are render-allowed;
     * the legacy DRI1 requests, PREAD/PWRITE (radeon), SETPARAM (nouveau),
     * cursor, overlay, present and layout (vmwgfx), the DRI1 and pin
     * requests (i915) are not. */
    CHECK(!dra_render_permit(&dra_radeon_table, REQ('d', 0x40 + 0x26)));            /* RADEON_CS */
    CHECK(!dra_render_permit(&dra_radeon_table, REQ('d', 0x40 + 0x1d)));            /* RADEON_GEM_CREATE */
    CHECK(!dra_render_permit(&dra_radeon_table, REQ('d', 0x40 + 0x27)));            /* RADEON_INFO */
    CHECK(dra_render_permit(&dra_radeon_table, REQ('d', 0x40 + 0x21)) == -EACCES);  /* RADEON_GEM_PREAD */
    CHECK(dra_render_permit(&dra_radeon_table, REQ('d', 0x40 + 0x00)) == -EACCES);  /* RADEON_CP_INIT */
    CHECK(dra_render_permit(&dra_radeon_table, REQ('d', 0x40 + 0x0d)) == -EACCES);  /* RADEON_INDIRECT */
    CHECK(!dra_render_permit(&dra_nouveau_table, REQ('d', 0x40 + 0x00)));           /* NOUVEAU_GETPARAM */
    CHECK(!dra_render_permit(&dra_nouveau_table, REQ('d', 0x40 + 0x02)));           /* NOUVEAU_CHANNEL_ALLOC */
    CHECK(!dra_render_permit(&dra_nouveau_table, REQ('d', 0x40 + 0x41)));           /* NOUVEAU_GEM_PUSHBUF */
    CHECK(dra_render_permit(&dra_nouveau_table, REQ('d', 0x40 + 0x01)) == -EACCES); /* NOUVEAU_SETPARAM */
    /* nouveau_drm.c 1213-1216: nouveau_drm_ioctl sends NVIF to usif_ioctl
     * before drm_ioctl, for every file. */
    CHECK(!dra_render_permit(&dra_nouveau_table, REQ('d', 0x40 + 0x07)));           /* NOUVEAU_NVIF */
    CHECK(dra_render_permit(&dra_nouveau_table, REQ('d', 0x40 + 0x10)) == -EINVAL); /* no entry */
    CHECK(!dra_render_permit(&dra_vmwgfx_table, REQ('d', 0x40 + 0x00)));            /* VMW_GET_PARAM */
    CHECK(!dra_render_permit(&dra_vmwgfx_table, REQ('d', 0x40 + 0x0c)));            /* VMW_EXECBUF */
    CHECK(dra_render_permit(&dra_vmwgfx_table, REQ('d', 0x40 + 0x03)) == -EACCES);  /* VMW_CURSOR_BYPASS */
    CHECK(dra_render_permit(&dra_vmwgfx_table, REQ('d', 0x40 + 0x12)) == -EACCES);  /* VMW_PRESENT */
    CHECK(dra_render_permit(&dra_vmwgfx_table, REQ('d', 0x40 + 0x13)) == -EACCES);  /* VMW_PRESENT_READBACK */
    CHECK(dra_render_permit(&dra_vmwgfx_table, REQ('d', 0x40 + 0x14)) == -EACCES);  /* VMW_UPDATE_LAYOUT (wrapper) */
    CHECK(!dra_render_permit(&dra_i915_table, REQ('d', 0x40 + 0x29)));              /* I915_GEM_EXECBUFFER2_WR */
    CHECK(!dra_render_permit(&dra_i915_table, REQ('d', 0x40 + 0x1b)));              /* I915_GEM_CREATE */
    CHECK(!dra_render_permit(&dra_i915_table, REQ('d', 0x40 + 0x06)));              /* I915_GETPARAM */
    CHECK(dra_render_permit(&dra_i915_table, REQ('d', 0x40 + 0x00)) == -EACCES);   /* I915_INIT */
    CHECK(dra_render_permit(&dra_i915_table, REQ('d', 0x40 + 0x15)) == -EACCES);   /* I915_GEM_PIN */
    CHECK(dra_render_permit(&dra_i915_table, REQ('d', 0x40 + 0x2b)) == -EACCES);   /* I915_SET_SPRITE_COLORKEY */
    /* The CiukiOS private requests (abi.h): the present is the lease holder's. */
    CHECK(!dra_render_permit(&dra_i915_table, CIUKI_DRM_IOCTL_MAP));
    CHECK(!dra_render_permit(&dra_i915_table, CIUKI_DRM_IOCTL_UNMAP));
    CHECK(dra_render_permit(&dra_i915_table, CIUKI_DRM_IOCTL_PRESENT) == -EACCES);
    CHECK(dra_render_permit(&dra_i915_table, REQ('x', 1)) == -ENOTTY);
    puts("fx-drmrender upstream permission tables (Linux v6.1.100): mode set, page flip, cursor, gamma, framebuffers, "
         "master, names and WAIT_VBLANK EACCES; VERSION, GET_CAP, GEM_CLOSE, PRIME, syncobjs admitted; per family the "
         "submission and buffer-object requests admitted (nouveau's NVIF by its unlocked_ioctl), DRI1, PREAD/PWRITE, SETPARAM, cursor/present/layout and pin "
         "EACCES; the private PRESENT EACCES, MAP/UNMAP admitted PASS");
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    permission_tables();
    permission();
    beside_the_lease();
    concurrency();
    table_bound();
    carry();
    puts("fx-drmrender DRM client table PASS");
    return 0;
}
