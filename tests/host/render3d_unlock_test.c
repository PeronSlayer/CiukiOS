/* fx-chromerec Part 7 (review r4 finding 1): the DRI1 lock holder's own
 * kernel UNLOCK through the production system call entry and transport
 * (core/render3d_transport.c w32_render3d_call and direct_control) and the
 * DRM framework (drivers/video/drm/drm.c), on the render3d_worker_test.c
 * harness.
 *
 * Linux v6.1.100 drivers/gpu/drm/drm_ioctl.c registers
 * DRM_IOCTL_DEF(DRM_IOCTL_UNLOCK, drm_legacy_unlock, DRM_AUTH): the holder's
 * release needs its file only. Every waiter publishes _DRM_LOCK_CONT
 * (drm_lock.c drm_lock_take), so libdrm's DRM_UNLOCK fast CAS
 * (xf86drm.h, HELD|ctx -> ctx) fails and the release depends on the kernel
 * UNLOCK. Here the holder's word is HELD|CONT|ctx while each transient or
 * lease gate is active; an ordinary control is refused by that gate, the
 * holder's UNLOCK is admitted by its file identity and the word returns to
 * ctx. A foreign process or a wrong context is still refused.
 *
 * The present lease (display_present.c) is modelled by its admission
 * answers only: transfer, composing and blacked refuse -EAGAIN
 * (display_present.c admission), a running frame -EBUSY
 * (display_present_drm_control); the drm.c gates (drm_paused,
 * recovery_pending, admission, qualification) are the real ones.
 * Build: scripts/test/host_kmod_tests.sh (group chromerec-holder-unlock).
 * SPDX-License-Identifier: GPL-2.0-only */
#define main render3d_worker_main
#define RENDER3D_WORKER_OWN_KLOG
#include "render3d_worker_test.c"
#undef main
#include "../../src/kernel/drivers/video/drm/drm.c"

#include <stdarg.h>
void klog(const char *fmt, ...) { (void)fmt; }
static unsigned failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define TEST_UNLOCK 0x4008642bu      /* libdrm 2.4.110 DRM_IOCTL_UNLOCK, DRM_IOW(0x2b, struct drm_lock) */
#define TEST_CONTROL 0x40086440u     /* an ordinary family control */
#define LOCK_HELD 0x80000000u
#define LOCK_CONT 0x40000000u
#define DRI_CONTEXT 2u

/* ---- the family: a SAREA lock word and the holder's release ------------- */
static volatile unsigned lock_word;
static unsigned char uclient;
static unsigned opens, closes, controls, unlocks;
static bool u_qualified_ok = true;
static bool u_qualified(void *ctx, uint32_t g) { (void)ctx; return u_qualified_ok && g == device.generation; }
static int u_open(struct render3d_service *s, const struct ciuki_w32_render3d_args *a, struct ciuki_drm_info *info,
                  void **private)
{
    *info = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = 5, .generation = s->generation,
                                    .width = a->width, .height = a->height, .color_bits = 32};
    if (a->kind == CIUKI_DRM_OPEN) { *private = &uclient; opens++; }
    return 0;
}
static int u_close(void *p) { CHECK(p == &uclient); closes++; return 0; }
/* drm_legacy_lock_free as uc_via_native_unlock: only the holder's context,
 * a racing CONT publication kept out of the released word. */
static int release(const void *record, uint32_t bytes)
{
    uint32_t w[2];
    if (!record || bytes != sizeof(w)) return -EINVAL;
    memcpy(w, record, sizeof(w));
    if (w[1]) return -EINVAL;
    unsigned old = lock_word;
    if ((old & ~LOCK_CONT) != (LOCK_HELD | w[0])) return -EINVAL;
    lock_word = w[0];
    unlocks++;
    return 0;
}
static int u_control(void *p, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes)
{
    CHECK(p == &uclient);
    controls++;
    return a->resource == TEST_UNLOCK ? release(data, bytes) : 0;
}
static int u_control_ref(void *p, struct ciuki_w32_render3d_args *a, const struct drm_control_ref *r)
{
    CHECK(p == &uclient);
    controls++;
    return a->resource == TEST_UNLOCK ? release(r->argument, r->argument_bytes) : 0;
}
static int u_unlock(void *p, const void *record, uint32_t bytes) { CHECK(p == &uclient); return release(record, bytes); }
static const struct drm_driver udrm = {.id = 5, .open = u_open, .close = u_close, .control = u_control,
                                       .control_ref = u_control_ref, .unlock_command = TEST_UNLOCK, .unlock = u_unlock};
static struct render3d_backend ubackend;

/* ---- the present lease (display_present.c), modelled by its answers ----- */
static bool lease_live, gate_transfer, gate_composing, gate_blacked, gate_frame_running;
static unsigned lease_controls;
bool display_present_drm_live(uint32_t pid, uint32_t token, uint32_t generation)
{ return lease_live && pid == 7 && token == 5 && generation == device.generation; }
bool display_present_drm_kept(uint32_t pid, uint32_t key) { (void)pid; (void)key; return false; }
int display_present_drm_control(void *s, uint32_t pid, struct ciuki_w32_render3d_args *a, void *data, uint32_t bytes,
    int (*dispatch)(void *, uint32_t, struct ciuki_w32_render3d_args *, void *, uint32_t, const struct fb_device *))
{
    lease_controls++;
    if (!lease_live || pid != 7 || a->token != 5) return -EACCES;
    if (gate_transfer || gate_composing || gate_blacked) return -EAGAIN;   /* admission() */
    if (gate_frame_running) return -EBUSY;
    struct fb_device f = *fbdev_get();
    return dispatch(s, pid, a, data, bytes, &f);
}
bool display_drawable_live(uint32_t pid, uint32_t handle, uint32_t generation)
{ (void)pid; (void)handle; (void)generation; return false; }
bool display_drawable_kept(uint32_t pid, uint32_t handle) { (void)pid; (void)handle; return false; }
int display_drawable_drm_control(void *s, uint32_t pid, struct ciuki_w32_render3d_args *r, void *data, uint32_t bytes,
    int (*dispatch)(void *, uint32_t, struct ciuki_w32_render3d_args *, void *, uint32_t, const struct fb_device *))
{ (void)s; (void)pid; (void)r; (void)data; (void)bytes; (void)dispatch; return -EACCES; }

/* ---- the client ------------------------------------------------------------ */
static uint32_t client_context, client_generation;
static int answer(const struct ciuki_w32_render3d_args *a) { return a->error ? -(int)a->error : a->result ? 0 : -5; }
static int client_open(void)
{
    struct ciuki_w32_render3d_args a = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_OPEN, .token = 5,
        .generation = device.generation, .width = 320, .height = 240, .format = 32, .address = 1,
        .bytes = sizeof(struct ciuki_drm_info)};
    w32_render3d_call(&thread, &a);
    int e = answer(&a);
    if (!e) { client_context = a.context; client_generation = device.generation; }
    return e;
}
/* The i686 wire (sdk/mesa/drivers/unichrome/unichrome_wire.c): a
 * ciuki_drm_ioctl_ref naming the two-word drm_lock argument. */
static int client_ref(struct proc_thread *t, uint32_t command, uint32_t context)
{
    uint32_t lock[2] = {context, 0};
    struct ciuki_drm_ioctl_ref ref = {.argument_address = 1 + 64, .argument_bytes = sizeof(lock)};
    memcpy(user_memory, &ref, sizeof(ref));
    memcpy(user_memory + 64, lock, sizeof(lock));
    struct ciuki_w32_render3d_args a = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_CONTROL_REF, .token = 5,
        .generation = client_generation, .context = client_context, .address = 1, .bytes = sizeof(ref),
        .resource = command};
    w32_render3d_call(t, &a);
    return answer(&a);
}
/* The 64-bit host model's inline CONTROL record. */
static int client_inline(uint32_t command, uint32_t context)
{
    uint32_t lock[2] = {context, 0};
    memcpy(user_memory, lock, sizeof(lock));
    struct ciuki_w32_render3d_args a = {.action = CIUKI_R3D_DRM, .kind = CIUKI_DRM_CONTROL, .token = 5,
        .generation = client_generation, .context = client_context, .address = 1, .bytes = sizeof(lock),
        .resource = command};
    w32_render3d_call(&thread, &a);
    return answer(&a);
}

static void setup(void)
{
    device.generation = 42;
    device.width = 640; device.height = 480; device.bpp = 32; device.pitch = 2560;
    lease_live = true;
    gate_transfer = gate_composing = gate_blacked = gate_frame_running = false;
    u_qualified_ok = true;
    opens = closes = controls = unlocks = 0;
    ubackend = qualified_backend;
    ubackend.qualified = u_qualified;
    ubackend.drm = &udrm;
    struct ciuki_w32_render3d_args q = query();
    CHECK(!w32_render3d_call(&thread, &q) && !q.error && service);
    struct render3d_host host = service->host;
    render3d_init(service, &host, 42, &ubackend, &uclient, (struct render3d_extent){0});
    CHECK(!client_open() && opens == 1 && client_context && service->drm);
}
static void teardown(void)
{
    lease_live = false;
    if (service) {
        CHECK(!w32_render3d_unbind());
        CHECK(!service);
    }
    idle_trim();
    direct_trim();
}

enum gate { TRANSFER, COMPOSING, BLACKED, FRAME_RUNNING, DRM_PAUSED, RECOVERY_PENDING, RECOVERY_FAILED,
            ADMISSION_CLOSED, UNQUALIFIED, LEASE_REVOKED, GATES };
static const char *const gate_names[GATES] = {"transfer", "composing", "blacked", "frame_running", "drm_paused",
    "recovery_pending", "recovery_failed", "admission_closed", "unqualified", "lease_revoked"};
static void gate_set(enum gate g, bool on)
{
    switch (g) {
    case TRANSFER: gate_transfer = on; break;
    case COMPOSING: gate_composing = on; break;
    case BLACKED: gate_blacked = on; break;
    case FRAME_RUNNING: gate_frame_running = on; break;
    case DRM_PAUSED: service->drm_paused = on; service->admission = !on; break;
    case RECOVERY_PENDING: service->recovery_pending = service->recovery_attempting = on; break;
    case RECOVERY_FAILED: service->recovery_pending = service->recovery_failed = on; break;
    case ADMISSION_CLOSED: service->admission = !on; break;
    case UNQUALIFIED: u_qualified_ok = !on; break;
    case LEASE_REVOKED: lease_live = !on; break;
    default: break;
    }
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    unsigned base_allocations = allocations;
    setup();
    /* Ungated: the ordinary path and the holder's UNLOCK both work. */
    lock_word = LOCK_HELD | DRI_CONTEXT;
    unsigned opened = lease_controls;   /* the OPEN went through the lease too */
    CHECK(!client_ref(&thread, TEST_CONTROL, DRI_CONTEXT) && controls == 1 && lease_controls == opened + 1);
    CHECK(!client_ref(&thread, TEST_UNLOCK, DRI_CONTEXT) && lock_word == DRI_CONTEXT && unlocks == 1);
    for (unsigned g = 0; g < GATES; g++) {
        gate_set((enum gate)g, true);
        unsigned before = controls;
        int refused = client_ref(&thread, TEST_CONTROL, DRI_CONTEXT);
        if (!refused) printf("FAIL gate %s did not refuse the ordinary control\n", gate_names[g]);
        CHECK(refused && controls == before);
        /* A waiter (the server's DRILock) published CONT on the held word. */
        lock_word = LOCK_HELD | LOCK_CONT | DRI_CONTEXT;
        unsigned released = unlocks, leased = lease_controls;
        int e = client_ref(&thread, TEST_UNLOCK, DRI_CONTEXT);
        if (e || lock_word != DRI_CONTEXT)
            printf("FAIL gate %s: holder UNLOCK=%d word=%#x (ordinary=%d)\n", gate_names[g], e, lock_word, refused);
        CHECK(!e && lock_word == DRI_CONTEXT && unlocks == released + 1 && controls == before);
        lock_word = LOCK_HELD | LOCK_CONT | DRI_CONTEXT;
        e = client_inline(TEST_UNLOCK, DRI_CONTEXT);
        CHECK(!e && lock_word == DRI_CONTEXT && unlocks == released + 2);
        CHECK(lease_controls == leased);   /* the present lease's admission never saw it */
        gate_set((enum gate)g, false);
    }
    puts("PASS holder UNLOCK admitted by file identity ahead of transfer/composing/blacked/frame_running, drm_paused, "
         "recovery pending/failed, admission, qualification and lease gates (CONTROL_REF and CONTROL); the word returns to ctx");

    /* Identity: another process, token, file or lock context is refused and
     * the word stays held; another request kind keeps every gate. */
    gate_transfer = true;
    lock_word = LOCK_HELD | LOCK_CONT | DRI_CONTEXT;
    static struct process stranger = {.pid = 8, .state = PROC_LIVE};
    struct proc_thread foreign = {.process = &stranger};
    CHECK(client_ref(&foreign, TEST_UNLOCK, DRI_CONTEXT) == -EACCES && lock_word == (LOCK_HELD | LOCK_CONT | DRI_CONTEXT));
    CHECK(client_ref(&thread, TEST_UNLOCK, DRI_CONTEXT + 1) == -EINVAL && lock_word == (LOCK_HELD | LOCK_CONT | DRI_CONTEXT));
    client_context++;
    CHECK(client_ref(&thread, TEST_UNLOCK, DRI_CONTEXT) == -EACCES && lock_word == (LOCK_HELD | LOCK_CONT | DRI_CONTEXT));
    client_context--;
    client_generation++;
    CHECK(client_ref(&thread, TEST_UNLOCK, DRI_CONTEXT) == -EACCES && lock_word == (LOCK_HELD | LOCK_CONT | DRI_CONTEXT));
    client_generation--;
    CHECK(client_ref(&thread, TEST_CONTROL, DRI_CONTEXT) == -EAGAIN);
    /* A teardown holding the exclusion: a transient refusal the SDK retries. */
    service->drm_exclusive = true;
    CHECK(client_ref(&thread, TEST_UNLOCK, DRI_CONTEXT) == -EBUSY && lock_word == (LOCK_HELD | LOCK_CONT | DRI_CONTEXT));
    service->drm_exclusive = false;
    CHECK(!client_ref(&thread, TEST_UNLOCK, DRI_CONTEXT) && lock_word == DRI_CONTEXT);
    gate_transfer = false;
    puts("PASS holder UNLOCK identity: another process, file, generation or lock context refused with the word held; "
         "ordinary controls still gated; a teardown's exclusion is a transient EBUSY");
    teardown();
    CHECK(allocations == base_allocations);
    printf("chromerec holder unlock: %u failures\n", failures);
    return failures ? 1 : 0;
}
