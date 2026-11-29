/* fx-r300 c24 (docs/design/f7-family-radeon-r300.md 21.41): a window
 * drawable's GL client through the real shared 3D DRM framework
 * (src/kernel/drivers/video/drm/drm.c) and the real Linux DRM adapter
 * (src/kernel/drivers/video/linuxdrm/adapter.c, fx-gpuhist round 24/25's
 * window record and present_window_bo) to radeon2d's KMS owner
 * (kms_owner.c), the module and the activated X server, in the radeon host
 * tier. The glue (radeon_kms_backend_glue.c) keeps its own render3d stubs;
 * this file swaps the service's DRM table for the real adapter's for the
 * duration of a case (rke_begin/rke_end). The adapter is compiled with its
 * three registration names prefixed e2e_ (test_radeon_kms.py) because the
 * glue defines the unprefixed ones; the glue forwards every owner
 * registration to e2e_linuxdrm_ciuki_register, so the adapter sees exactly
 * the owner record kms_owner.c registered.
 *
 * Every request is the transport's shape: CONTROL_REF with a
 * ciuki_drm_ioctl_ref whose argument the transport copied
 * (render3d_transport.c direct_control), user memory a bounded arena at a
 * 32-bit address, PRESENT_WINDOW a render3d_window of screen boxes as
 * core/display_drawable.c places them. Plain-C entry points for
 * radeon_kms_cp_test.c (declared there).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/linuxdrm/adapter.h"
#include <linux/types.h>
#include <asm/ioctl.h>
#include "third_party/linux-drm-6.1.100/include/uapi/drm/drm.h"

extern const struct drm_driver e2e_linuxdrm_ciuki_driver;
struct render3d_service *rkb_service(void);
const struct fb_device *rkb_screen(void);

enum { RKE_PID = 4242, RKE_TOKEN = 31 };
#define RKE_BASE 0x20000000u
#define RKE_BYTES 4096u

static struct render3d_backend backend;
static const struct render3d_backend *saved_backend;
static struct render3d_host saved_host;
static struct ciuki_w32_render3d_args client;   /* the client's identity: token, generation, context */
static unsigned char arena[RKE_BYTES];
static unsigned arena_reads, arena_writes;

static int u_read(void *ctx, void *dst, uint32_t address, uint32_t bytes)
{
    (void)ctx;
    if (address < RKE_BASE || bytes > RKE_BYTES || address - RKE_BASE > RKE_BYTES - bytes) return -EFAULT;
    memcpy(dst, arena + (address - RKE_BASE), bytes);
    arena_reads++;
    return 0;
}
static int u_write(void *ctx, uint32_t address, const void *src, uint32_t bytes)
{
    (void)ctx;
    if (address < RKE_BASE || bytes > RKE_BYTES || address - RKE_BASE > RKE_BYTES - bytes) return -EFAULT;
    memcpy(arena + (address - RKE_BASE), src, bytes);
    arena_writes++;
    return 0;
}
static const struct drm_user_copy user = { NULL, u_read, u_write };
static unsigned live_allocations;
static void *h_alloc(void *ctx, size_t n) { (void)ctx; void *p = calloc(1, n); live_allocations += p != NULL; return p; }
static void h_free(void *ctx, void *p) { (void)ctx; if (p) live_allocations--; free(p); }

/* The service under the real adapter's table; the glue's backend otherwise
 * unchanged (reserve, unreserve, qualified, lease_epoch are kms_owner's). */
int rke_begin(void);
int rke_begin(void)
{
    struct render3d_service *s = rkb_service();
    if (!s || !s->backend || saved_backend) return -EINVAL;
    saved_backend = s->backend;
    saved_host = s->host;
    backend = *s->backend;
    backend.drm = &e2e_linuxdrm_ciuki_driver;
    s->backend = &backend;
    s->host = (struct render3d_host){ .alloc = h_alloc, .free = h_free };
    memset(&client, 0, sizeof(client));
    return 0;
}
/* Restores the glue's table; -EBUSY while a client is still open there. */
int rke_end(void);
int rke_end(void)
{
    struct render3d_service *s = rkb_service();
    if (!saved_backend) return 0;
    if (s->drm) return -EBUSY;
    s->backend = saved_backend;
    s->host = saved_host;
    saved_backend = NULL;
    return live_allocations ? -ENOMEM : 0;
}

/* A window drawable's OPEN (drm_dispatch, not the present lease: drm.c sets
 * window_open), of width x height at 32 bpp; the layout's back name and
 * pitch. query: the QUERY instead (plans, creates nothing). */
int rke_open(int query, unsigned width, unsigned height, unsigned *back, unsigned *pitch);
int rke_open_as(int query, int lease, unsigned width, unsigned height, unsigned *back, unsigned *pitch);
int rke_open(int query, unsigned width, unsigned height, unsigned *back, unsigned *pitch)
{
    return rke_open_as(query, 0, width, height, back, pitch);
}
/* lease: the present lease's own OPEN (drm_dispatch_lease: a full-screen
 * client, not a window drawable's). */
int rke_open_as(int query, int lease, unsigned width, unsigned height, unsigned *back, unsigned *pitch)
{
    struct render3d_service *s = rkb_service();
    struct ciuki_w32_render3d_args a = { .action = CIUKI_R3D_DRM, .kind = query ? CIUKI_DRM_QUERY : CIUKI_DRM_OPEN,
                                         .token = RKE_TOKEN, .generation = s->generation, .width = width,
                                         .height = height, .format = 32, .levels = 24,
                                         .bytes = sizeof(struct ciuki_drm_info) };
    struct ciuki_drm_info info;
    memset(&info, 0, sizeof(info));
    int e = lease && !query ? drm_dispatch_lease(s, RKE_PID, &a, &info, sizeof(info), rkb_screen())
                            : drm_dispatch(s, RKE_PID, &a, &info, sizeof(info), rkb_screen(), true);
    if (e) return e;
    if (back) *back = info.back;
    if (pitch) *pitch = info.color_pitch;
    if (!query) client = a;
    return 0;
}
/* The client's generation as the transport sends it: its own while it is
 * current, the carried one (drm_kept_generation) after a carry. */
static uint32_t generation(void)
{
    struct render3d_service *s = rkb_service();
    uint32_t g = drm_kept_generation(s, RKE_PID, &client);
    return g ? g : client.generation;
}
/* CONTROL_REF of a DRM ioctl (or CiukiOS' private PRESENT) with `bytes` of
 * argument, copied in and out as the transport does. */
static int control_ref(uint32_t command, void *argument, uint32_t bytes)
{
    struct render3d_service *s = rkb_service();
    unsigned char k[256];
    if (bytes > sizeof(k)) return -EINVAL;
    if (bytes && u_write(NULL, RKE_BASE, argument, bytes)) return -EFAULT;
    struct drm_control_ref r = { .user = &user, .record_bytes = sizeof(struct ciuki_drm_ioctl_ref) };
    r.ioctl.argument_address = RKE_BASE;
    r.ioctl.argument_bytes = bytes;
    if (bytes && u_read(NULL, k, RKE_BASE, bytes)) return -EFAULT;
    r.argument = bytes ? k : NULL;
    r.argument_bytes = bytes;
    struct ciuki_w32_render3d_args a = client;
    a.kind = CIUKI_DRM_CONTROL_REF; a.resource = command; a.format = 0; a.bytes = sizeof(r.ioctl);
    a.generation = generation();
    int e = drm_dispatch(s, RKE_PID, &a, &r, sizeof(r.ioctl), rkb_screen(), true);
    uint32_t out = drm_control_out(s, command, k, bytes);
    if (out) memcpy(argument, k, out);
    return e;
}
/* fx-r300 c24 (abi.h CIUKI_DRM_BUFFERS): the client's layout asked again
 * at its drawable's current size after ESTALE, as the transport sends it
 * (the OPEN's record, the client's identity and carried generation). */
int rke_buffers(unsigned width, unsigned height, unsigned *back, unsigned *pitch);
int rke_buffers(unsigned width, unsigned height, unsigned *back, unsigned *pitch)
{
    struct render3d_service *s = rkb_service();
    struct ciuki_w32_render3d_args a = client;
    a.kind = CIUKI_DRM_BUFFERS; a.width = width; a.height = height; a.bytes = sizeof(struct ciuki_drm_info);
    a.generation = generation();
    struct ciuki_drm_info info;
    memset(&info, 0, sizeof(info));
    int e = drm_dispatch(s, RKE_PID, &a, &info, sizeof(info), rkb_screen(), true);
    if (e) return e;
    if (info.width != width || info.height != height) return -EPROTO;
    if (back) *back = info.back;
    if (pitch) *pitch = info.color_pitch;
    return 0;
}
/* DRM_IOCTL_GEM_OPEN (drm_gem_open_ioctl, DRM_AUTH): the back by name. */
int rke_gem_open(unsigned name, unsigned *handle, unsigned long long *size);
int rke_gem_open(unsigned name, unsigned *handle, unsigned long long *size)
{
    struct drm_gem_open o = { .name = name };
    int e = control_ref(DRM_IOCTL_GEM_OPEN, &o, sizeof(o));
    if (!e) { *handle = o.handle; if (size) *size = o.size; }
    return e;
}
int rke_gem_close(unsigned handle);
int rke_gem_close(unsigned handle)
{
    struct drm_gem_close c = { .handle = handle };
    return control_ref(DRM_IOCTL_GEM_CLOSE, &c, sizeof(c));
}
/* CIUKI_DRM_IOCTL_PRESENT: the window client's record (the adapter holds
 * the object). */
int rke_present(unsigned handle, unsigned pitch, unsigned width, unsigned height);
int rke_present(unsigned handle, unsigned pitch, unsigned width, unsigned height)
{
    struct ciuki_drm_present p = { .handle = handle, .offset = 0, .pitch = pitch, .width = width, .height = height,
                                   .cpp = 4 };
    return control_ref(CIUKI_DRM_IOCTL_PRESENT, &p, sizeof(p));
}
/* PRESENT_WINDOW: the window at (x, y), its visible boxes in screen pixels
 * box[i] = {x1, y1, x2, y2}, a synchronous swap (R3D_WINDOW_RELEASE) as
 * every windowed DRM client's. */
int rke_present_window(int x, int y, const int (*box)[4], unsigned count);
int rke_present_window(int x, int y, const int (*box)[4], unsigned count)
{
    struct render3d_service *s = rkb_service();
    if (count > R3D_WINDOW_BOXES) return -EINVAL;
    struct render3d_window w = { .x = x, .y = y, .count = count, .flags = R3D_WINDOW_RELEASE };
    for (unsigned i = 0; i < count; i++) {
        w.box[i].x1 = box[i][0]; w.box[i].y1 = box[i][1]; w.box[i].x2 = box[i][2]; w.box[i].y2 = box[i][3];
    }
    struct ciuki_w32_render3d_args a = client;
    a.kind = CIUKI_DRM_PRESENT_WINDOW; a.resource = CIUKI_DRM_BACK; a.bytes = 0;
    a.generation = generation();
    return drm_present_window(s, RKE_PID, &a, rkb_screen(), &w);
}
/* The transport's carry at a display generation change (drm_carry):
 * DRM_CARRY_NONE / MOVED / PARKED, or -EBUSY. */
_Static_assert(DRM_CARRY_NONE == 0 && DRM_CARRY_PARKED == 1 && DRM_CARRY_MOVED == 2, "radeon_kms_cp_test.c RKE_CARRY_*");
int rke_carry(unsigned new_generation);
int rke_carry(unsigned new_generation) { return drm_carry(rkb_service(), new_generation); }
/* Whether the service still holds this client, and whether drm.c keeps it. */
int rke_client(int *kept);
int rke_client(int *kept)
{
    struct render3d_service *s = rkb_service();
    if (kept) *kept = drm_client_kept(s);
    return s->drm != NULL;
}
int rke_close(void);
int rke_close(void)
{
    struct render3d_service *s = rkb_service();
    if (!s->drm) return 0;
    struct ciuki_w32_render3d_args a = client;
    a.kind = CIUKI_DRM_CLOSE; a.bytes = 0;
    a.generation = generation();
    int e = drm_dispatch(s, RKE_PID, &a, NULL, 0, rkb_screen(), true);
    if (!e) memset(&client, 0, sizeof(client));
    return e;
}
/* drm_reap with a lease no longer live (the revoke's close), as the
 * display worker reaps a client whose window is gone. */
static bool gone(uint32_t pid, uint32_t token, uint32_t g) { (void)pid; (void)token; (void)g; return false; }
void rke_reap(void);
void rke_reap(void) { drm_reap(rkb_service(), gone); if (!rkb_service()->drm) memset(&client, 0, sizeof(client)); }
unsigned rke_arena_uses(void);
unsigned rke_arena_uses(void) { return arena_reads + arena_writes; }
