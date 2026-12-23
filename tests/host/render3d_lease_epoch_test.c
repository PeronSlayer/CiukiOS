/* fx-r300 c23 (docs/design/f7-family-radeon-r300.md 21.37, lead decision 1
 * of 2026-11-29 04:02): a Win32 GL client kept across a display generation
 * change, end to end through the production 3D lease core: the system call's
 * entry and transport (core/render3d_transport.c, its direct CONTROL_REF path
 * and the display worker's jobs and reap), the DRM framework
 * (drivers/video/drm/drm.c) and render3d.c, on the render3d_worker_test.c
 * harness. The client side is opengl32's gate back-off
 * (sdk/win32/opengl32/drm_backoff.h, the code mesa.c's exchange runs) inside
 * the restart loop of libdrm 2.4.110 xf86drm.c drmIoctl (624-632; bounded as
 * sdk/gallium/libdrm.c CG_DRM_RESTARTS).
 *
 * The device is a backend with the c23 lease_epoch hook and a DRM driver
 * that answers EAGAIN while away, as the KMS provider's module does while
 * frozen (c22, radeon_kms/device.c); the window region is the desktop's
 * drawable (core/display_drawable.c contract: live at its generation,
 * kept whatever its generation, its DRM requests and window swap).
 * The sequence is a DOS full screen: the frame moves to the firmware's
 * generation with the device away (same epoch), then back to a new
 * generation with the device thawed, the desktop republishing the window
 * afterwards. Controls: the same sequence without the hook ends the client
 * as before; a new epoch at the return ends it; the window destroyed while
 * away ends it.
 * Build: scripts/test/host_kmod_tests.sh (lane c23-lease-epoch).
 * SPDX-License-Identifier: GPL-2.0-only */
#define main render3d_worker_main
#define RENDER3D_WORKER_OWN_KLOG
#include "render3d_worker_test.c"
#undef main
#include "../../src/kernel/drivers/video/drm/drm.c"
#include "../../sdk/win32/opengl32/drm_backoff.h"

#include <stdarg.h>
void klog(const char *fmt, ...) { (void)fmt; }
static unsigned failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* ---- the device: the provider record (generation, epoch, away) ---------- */
static struct {
    uint32_t generation, epoch;
    bool away, hook;
    unsigned opens, closes, controls, eagains, window_presents, polls;
} kdev;
static unsigned char kclient;
static bool k_qualified(void *ctx, uint32_t g) { (void)ctx; return g && g == kdev.generation; }
static uint32_t k_epoch(void *ctx) { (void)ctx; return kdev.epoch; }
static int k_open(struct render3d_service *s, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *info,
                  void **private)
{
    if (kdev.away) return -EAGAIN;
    *info = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = 11, .generation = s->generation,
                                    .width = a->width, .height = a->height, .color_bits = 32};
    if (a->kind == CIUKI_DRM_OPEN) { *private = &kclient; kdev.opens++; }
    return 0;
}
static int k_close(void *p) { CHECK(p == &kclient); kdev.closes++; return 0; }
static int k_control_ref(void *p, struct ciuki_w32_render3d_args *a, const struct drm_control_ref *r)
{
    (void)a; (void)r;
    CHECK(p == &kclient);
    if (kdev.away) { kdev.eagains++; return -EAGAIN; }
    kdev.controls++;
    return 0;
}
static int k_present_window(void *p, const struct fb_device *fb, uint32_t plane, const struct render3d_window *w)
{
    (void)fb; (void)plane; (void)w;
    CHECK(p == &kclient && !kdev.away);
    kdev.window_presents++;
    return 0;
}
static int k_poll(void *p) { (void)p; kdev.polls++; return 0; }
/* fx-r300 c24 (abi.h CIUKI_DRM_BUFFERS): the client's layout asked again. */
static unsigned k_buffer_queries;
static int k_buffers(void *p, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *info)
{
    CHECK(p == &kclient && a->kind == CIUKI_DRM_BUFFERS);
    if (kdev.away) return -EAGAIN;
    k_buffer_queries++;
    *info = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = 11, .generation = kdev.generation,
                                    .width = a->width, .height = a->height, .color_bits = 32, .back = 0x900 + k_buffer_queries,
                                    .color_pitch = a->width * 4u, .flags = CIUKI_DRM_INFO_PAGE_FLIP};
    return 0;
}
static const struct drm_driver kdrm = {.id = 11, .open = k_open, .close = k_close, .control_ref = k_control_ref,
                                       .present_window = k_present_window, .poll = k_poll, .buffers = k_buffers};
static struct render3d_backend kbackend;
static int k_window_clip(void *p,const struct render3d_window *w)
{ (void)p;(void)w;CHECK(false);return -EIO; } /* kept requests must never set a clip */
static bool k_clip_wanted(const struct ciuki_w32_render3d_args *a)
{ return a->resource==0x1234; }

/* ---- the desktop's window region (core/display_drawable.c contract) ----- */
struct window_region { bool live; uint32_t handle, owner, generation, width, height; };
static struct window_region win;
static bool fullscreen_file_live;
bool display_present_drm_kept(uint32_t pid,uint32_t key)
{ return fullscreen_file_live && pid==7 && key==77; }
bool display_drawable_live(uint32_t pid, uint32_t handle, uint32_t generation)
{
    return win.live && win.handle == handle && win.owner == pid && win.generation == generation &&
           generation == device.generation;
}
bool display_drawable_kept(uint32_t pid, uint32_t handle)
{
    return win.live && win.handle == handle && win.owner == pid;
}
int display_drawable_drm_control(void *s, uint32_t pid, struct ciuki_w32_render3d_args *r, void *data, uint32_t bytes,
    int (*dispatch)(void *, uint32_t, struct ciuki_w32_render3d_args *, void *, uint32_t, const struct fb_device *))
{
    int e = !win.live || win.handle != r->token || win.owner != pid ? -EACCES :
            win.generation != r->generation ? -ENODEV : 0;
    if (!e && r->kind == CIUKI_DRM_OPEN && (r->width != win.width || r->height != win.height)) e = -EOPNOTSUPP;
    if (e) return e;
    struct fb_device f = *fbdev_get();
    if (r->kind != CIUKI_DRM_PRESENT_WINDOW) return dispatch(s, pid, r, data, bytes, &f);
    struct render3d_window w = {.x = 100, .y = 50, .count = 1, .box = {{100, 50, 100 + 320, 50 + 240}}};
    return drm_present_window(s, pid, r, &f, &w);
}

/* ---- the client ------------------------------------------------------------ */
static struct gl_drm_backoff backoff;
static uint32_t client_context, client_generation;   /* what the client's device keeps from its OPEN */
static unsigned calls, slept_ms;
static void (*returns_at_call)(void);
static unsigned return_call;
#define CG_DRM_RESTARTS 65536u
static int answer(const struct ciuki_w32_render3d_args *a) { return a->error ? -(int)a->error : a->result ? 0 : -5; }
/* One libdrm drmIoctl of a CONTROL_REF through opengl32's gate: the request
 * always names the client's OPEN (token, generation, context), as
 * sdk/mesa/device.c exchange fills it. */
static int client_ioctl(void)
{
    struct ciuki_drm_ioctl_ref ref = {0};
    for (unsigned n = 0;; n++) {
        memcpy(user_memory, &ref, sizeof(ref));
        struct ciuki_w32_render3d_args a = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_CONTROL_REF, .token = 77,
            .generation = client_generation, .context = client_context, .address = 1, .bytes = sizeof(ref),
            .resource = 0x40086440u};
        w32_render3d_call(&thread, &a);
        int e = answer(&a);
        calls++;
        unsigned ms = gl_drm_backoff_ms(&backoff, &a, e);
        if (ms) { g_ticks += ms; slept_ms += ms; }
        if (returns_at_call && calls == return_call) { void (*r)(void) = returns_at_call; returns_at_call = 0; r(); }
        if (e != -EAGAIN || n + 1 >= CG_DRM_RESTARTS) return e;
    }
}
static int client_swap(void)
{
    struct ciuki_w32_render3d_args a = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_PRESENT_WINDOW, .token = 77,
        .generation = client_generation, .context = client_context, .resource = CIUKI_DRM_BACK};
    w32_render3d_call(&thread, &a);
    return answer(&a);
}
static int client_open(void)
{
    struct ciuki_w32_render3d_args a = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_OPEN, .token = 77,
        .generation = device.generation, .width = 320, .height = 240, .format = 32, .address = 1,
        .bytes = sizeof(struct ciuki_drm_info)};
    w32_render3d_call(&thread, &a);
    int e = answer(&a);
    if (!e) {
        struct ciuki_drm_info info;
        memcpy(&info, user_memory, sizeof(info));
        CHECK(info.generation == device.generation && info.width == 320);
        client_context = a.context;
        client_generation = info.generation;
    }
    return e;
}

/* ---- one scenario ---------------------------------------------------------- */
static void setup(bool hook)
{
    fullscreen_file_live=false;
    memset(&kdev, 0, sizeof(kdev));
    backoff = (struct gl_drm_backoff){0};
    calls = slept_ms = 0;
    device.generation = 42;
    device.width = 640; device.height = 480; device.bpp = 32; device.pitch = 2560;
    kdev.generation = 42;
    kdev.epoch = 5;
    kdev.hook = hook;
    kbackend = qualified_backend;
    kbackend.qualified = k_qualified;
    kbackend.drm = &kdrm;
    kbackend.lease_epoch = hook ? k_epoch : NULL;
    win = (struct window_region){.live = true, .handle = 77, .owner = 7, .generation = 42, .width = 320, .height = 240};
    struct ciuki_w32_render3d_args q = query();
    CHECK(!w32_render3d_call(&thread, &q) && !q.error && service);
    struct render3d_host host = service->host;
    render3d_init(service, &host, 42, &kbackend, &kdev, (struct render3d_extent){0});
    CHECK(!client_open() && kdev.opens == 1 && client_context && service->drm);
    CHECK(!client_ioctl() && kdev.controls == 1 && !slept_ms);
    CHECK(!client_swap() && kdev.window_presents == 1);
}
/* The DOS full screen: the frame at the firmware's generation, the device
 * away (frozen, its provider record kept: it still qualifies only 42). */
static void away(void)
{
    device.generation = 43;
    kdev.away = true;
}
/* The return: a new frame generation, the device thawed under the same
 * provider record (same epoch) that now qualifies it. */
static void back(void)
{
    device.generation = 44;
    kdev.generation = 44;
    kdev.away = false;
}
static void teardown(void)
{
    if (service) {
        CHECK(!w32_render3d_unbind());
        CHECK(!service);
    }
    /* The retained wire arena and control buffer go with the service. */
    idle_trim();
    direct_trim();
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    unsigned base_allocations = allocations;

    /* 1. The kept client: waits through the absence, resumes, no reopen. */
    setup(true);
    struct drm_client *c = service->drm;
    CHECK(c->origin == 42 && c->epoch == 5);
    away();
    w32_render3d_poll();   /* the reap: the window still exists, the epoch holds */
    CHECK(service && service->drm == c && service->generation == 42 && !kdev.closes && kdev.polls);
    /* Review r2 #3: a kept CONTROL/CONTROL_REF needing a window snapshot
     * must return through the drawable module, never inherit an old clip.
     * This exercises the actual kept route at the syscall boundary. */
    kbackend.drm_window_clip=k_window_clip;kbackend.drm_window_clip_wanted=k_clip_wanted;
    for(unsigned i=0;i<2;i++) {
        struct ciuki_drm_ioctl_ref ref={0};memcpy(user_memory,&ref,sizeof(ref));
        struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,
            .kind=i?CIUKI_DRM_CONTROL_REF:CIUKI_DRM_CONTROL,.token=77,
            .generation=client_generation,.context=client_context,.address=1,
            .bytes=i?sizeof(ref):0,.resource=0x1234};
        unsigned before=kdev.eagains,controls=kdev.controls;
        w32_render3d_call(&thread,&a);
        CHECK(answer(&a)==-EAGAIN && kdev.eagains==before && kdev.controls==controls);
    }
    kbackend.drm_window_clip=NULL;kbackend.drm_window_clip_wanted=NULL;
    /* While away the device answers for itself (EAGAIN), the gate backs off,
     * libdrm repeats; the device returns at the 12th answer and the next
     * repeat completes. */
    calls = slept_ms = 0;
    returns_at_call = back; return_call = 12;
    int e = client_ioctl();
    CHECK(!e && calls == 13 && kdev.eagains == 12 && kdev.controls == 2);
    CHECK(backoff.pauses == 11 && slept_ms == 1 + 2 + 4 + 8 + 16 + 32 * 6 && !backoff.streak);
    /* The service and the client moved to the new generation; the client's
     * own records still name its OPEN (42): no reopen, same context. */
    CHECK(service->generation == 44 && c->generation == 44 && c->origin == 42 && service->drm == c);
    CHECK(kdev.opens == 1 && !kdev.closes);
    puts("PASS c23 lease epoch: a kept Win32 GL client waits while its device is away (EAGAIN from the device, "
         "opengl32's gate backs off 1..32 ms, libdrm repeats), then its next request completes on the same file "
         "(service and client carried 42 -> 44, no reopen)");
    /* Before the desktop republished the window: device requests work, the
     * window swap reports the mode change (opengl32 waits for USER's new
     * generation) and the reap keeps the client. */
    CHECK(!client_ioctl() && kdev.controls == 3);
    CHECK(client_swap() == -ENODEV && kdev.window_presents == 1);
    w32_render3d_poll();
    CHECK(service->drm == c && !kdev.closes);
    /* The desktop republishes the window at 44: the swap reaches the screen. */
    win.generation = 44;
    CHECK(!client_swap() && kdev.window_presents == 2);
    w32_render3d_poll();
    CHECK(service->drm == c && !kdev.closes);
    /* A second DOS session: carried again (44 -> 46), the client still names 42. */
    device.generation = 45; kdev.away = true;
    CHECK(client_swap() == -ENODEV);   /* no window swap while away */
    w32_render3d_poll();
    CHECK(service->drm == c && service->generation == 44);
    device.generation = 46; kdev.generation = 46; kdev.away = false; win.generation = 46;
    CHECK(!client_ioctl() && !client_swap() && service->generation == 46 && c->generation == 46 && c->origin == 42);
    /* Another client of the same process cannot open while the service is
     * parked, nor take the kept client's file. */
    device.generation = 47; kdev.away = true;
    {
        struct ciuki_w32_render3d_args a = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_CONTROL_REF, .token = 78,
            .generation = 42, .context = client_context, .address = 1, .bytes = sizeof(struct ciuki_drm_ioctl_ref)};
        w32_render3d_call(&thread, &a);
        CHECK(a.error == EACCES);
        a = (struct ciuki_w32_render3d_args){.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_CONTROL_REF, .token = 77,
            .generation = 42, .context = client_context + 1, .address = 1, .bytes = sizeof(struct ciuki_drm_ioctl_ref)};
        w32_render3d_call(&thread, &a);
        CHECK(a.error == EACCES);
    }
    device.generation = 48; kdev.generation = 48; kdev.away = false; win.generation = 48;
    /* The client's close ends it as Linux's last close of the file. */
    {
        struct ciuki_w32_render3d_args a = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_CLOSE, .token = 77,
            .generation = client_generation, .context = client_context};
        w32_render3d_call(&thread, &a);
        CHECK(!a.error && a.result && kdev.closes == 1 && !service->drm);
    }
    teardown();
    puts("PASS c23 lease epoch: before the desktop republishes the window device requests work, the swap waits "
         "(-ENODEV) and the reap keeps the client; after it the swap reaches the screen; two more DOS sessions "
         "carry it again; another token or context never reaches its file; its CLOSE ends it");

    /* 2. Control: the same sequence without the hook ends the client at the
     * first generation change, as before c23. */
    setup(false);
    CHECK(((struct drm_client *)service->drm)->epoch == 0);
    away();
    w32_render3d_poll();
    CHECK(kdev.closes == 1 && !service->drm);
    back();
    CHECK(client_ioctl() == -EACCES && kdev.eagains == 0 && kdev.controls == 1);
    teardown();
    puts("PASS c23 lease epoch: without the hook the reap closes the client at the first change and its next "
         "request is refused (EACCES), as before");

    /* 3. A new epoch at the return (another server screen): the client ends. */
    setup(true);
    away();
    w32_render3d_poll();
    CHECK(!kdev.closes && service->drm);
    back(); kdev.epoch = 6;
    CHECK(client_ioctl() == -EACCES && kdev.controls == 1);
    w32_render3d_poll();
    CHECK(kdev.closes == 1 && !service->drm);
    teardown();
    puts("PASS c23 lease epoch: a new epoch at the return (another screen) ends the kept client (EACCES, reaped)");

    /* 4. The window destroyed while away (the program closed it, or exited):
     * the reap ends the client. */
    setup(true);
    away();
    w32_render3d_poll();
    CHECK(!kdev.closes);
    win.live = false;
    w32_render3d_poll();
    CHECK(kdev.closes == 1 && !service->drm);
    back();
    CHECK(client_ioctl() == -EACCES);
    teardown();
    puts("PASS c23 lease epoch: the window destroyed while the device is away ends the kept client at the next "
         "reap");

    /* 5. A device lost while away (quarantine): the client is not kept. */
    setup(true);
    away();
    service->quarantined = true;
    CHECK(!drm_client_kept(service) && drm_carry(service, 44) == DRM_CARRY_NONE);
    service->quarantined = false;
    CHECK(drm_client_kept(service) && drm_carry(service, 43) == DRM_CARRY_PARKED && service->generation == 42);
    /* A live render3d context is never carried. */
    uint32_t id = 0;
    CHECK(!render3d_create_context(service, 7, R3D_SOFTWARE, &id) && id);
    back();
    CHECK(drm_carry(service, 44) == DRM_CARRY_NONE && service->generation == 42);
    CHECK(!render3d_destroy_context(service, 7, id));
    CHECK(drm_carry(service, 44) == DRM_CARRY_MOVED && service->generation == 44);
    teardown();
    puts("PASS c23 lease epoch: a quarantined service or a live render3d context is never carried");

    /* 6. fx-r300 c24 (abi.h CIUKI_DRM_BUFFERS, design 21.42): the kept
     * client asks its buffers again through the transport after a carry:
     * the record is accepted at OPEN's sizes only, copied back (an output
     * kind), filled by the driver at the drawable's new size; flags the
     * OPEN was not laid out for are dropped; beyond the screen refused by
     * drm.c; EAGAIN while the device is away; a family without the hook
     * answers EOPNOTSUPP. */
    setup(true);
    away();
    back();
    CHECK(!client_ioctl());   /* the request carried the kept client to the new generation */
    {
        struct ciuki_w32_render3d_args a = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_BUFFERS, .token = 77,
            .generation = client_generation, .context = client_context, .width = 300, .height = 200, .format = 32,
            .address = 1, .bytes = sizeof(struct ciuki_drm_info)};
        memset(user_memory, 0xcc, sizeof(struct ciuki_drm_info));
        w32_render3d_call(&thread, &a);
        CHECK(!answer(&a) && k_buffer_queries == 1);
        struct ciuki_drm_info info;
        memcpy(&info, user_memory, sizeof(info));
        CHECK(info.width == 300 && info.height == 200 && info.back == 0x901 && info.color_pitch == 1200 && !info.flags);
        a = (struct ciuki_w32_render3d_args){.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_BUFFERS, .token = 77,
            .generation = client_generation, .context = client_context, .width = 300, .height = 200, .format = 32,
            .address = 1, .bytes = CIUKI_DRM_INFO_V1_BYTES};
        w32_render3d_call(&thread, &a);
        CHECK(!answer(&a) && k_buffer_queries == 2);
        a = (struct ciuki_w32_render3d_args){.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_BUFFERS, .token = 77,
            .generation = client_generation, .context = client_context, .width = 300, .height = 200, .format = 32,
            .address = 1, .bytes = 4};
        w32_render3d_call(&thread, &a);
        CHECK(answer(&a) == -EINVAL && k_buffer_queries == 2);   /* render3d_wire_valid */
        a = (struct ciuki_w32_render3d_args){.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_BUFFERS, .token = 77,
            .generation = client_generation, .context = client_context, .width = 641, .height = 200, .format = 32,
            .address = 1, .bytes = sizeof(struct ciuki_drm_info)};
        w32_render3d_call(&thread, &a);
        CHECK(answer(&a) == -EINVAL && k_buffer_queries == 2);   /* beyond the screen */
        away();
        a = (struct ciuki_w32_render3d_args){.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_BUFFERS, .token = 77,
            .generation = client_generation, .context = client_context, .width = 300, .height = 200, .format = 32,
            .address = 1, .bytes = sizeof(struct ciuki_drm_info)};
        w32_render3d_call(&thread, &a);
        CHECK(answer(&a) == -EAGAIN && k_buffer_queries == 2);
        back();
    }
    teardown();
    setup(true);
    {
        static struct drm_driver plain;
        plain = kdrm;
        plain.buffers = NULL;
        kbackend.drm = &plain;
        struct ciuki_w32_render3d_args a = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_BUFFERS, .token = 77,
            .generation = client_generation, .context = client_context, .width = 320, .height = 240, .format = 32,
            .address = 1, .bytes = sizeof(struct ciuki_drm_info)};
        ((struct drm_client *)service->drm)->driver = &plain;
        w32_render3d_call(&thread, &a);
        CHECK(answer(&a) == -EOPNOTSUPP);
        ((struct drm_client *)service->drm)->driver = &kdrm;
        kbackend.drm = &kdrm;
    }
    teardown();
    puts("PASS c24 BUFFERS: the kept client's layout asked again through the transport (OPEN's record sizes, copied "
         "back, the drawable's new size, no flag the OPEN lacked); beyond the screen EINVAL, EAGAIN while away, "
         "EOPNOTSUPP without the family's hook");

    /* A fullscreen file has the same retained device lifetime, with its
     * identity supplied by the actual presentation lease boundary instead
     * of a window region. It receives no screen authority while away. */
    setup(true);
    win.live=false;fullscreen_file_live=true;
    struct drm_client *full_client=service->drm;
    away();w32_render3d_poll();
    CHECK(service && service->drm==full_client && !kdev.closes);
    calls=slept_ms=0;returns_at_call=back;return_call=3;
    CHECK(!client_ioctl() && calls==4 && service->generation==44 && service->drm==full_client && kdev.opens==1);
    fullscreen_file_live=false;w32_render3d_poll();
    CHECK(!service->drm && kdev.closes==1);
    teardown();
    puts("PASS retained fullscreen file: original token/context/epoch through actual shared worker/DRM and opengl32 backoff; no window needed; lease retirement ends the file");

    CHECK(allocations == base_allocations);
    printf("c23 lease epoch: %u failures\n", failures);
    return failures ? 1 : 0;
}
