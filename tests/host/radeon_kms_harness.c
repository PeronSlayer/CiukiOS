/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 1-4 host harness, Linux side. Compiled with the port's
 * Linux service headers (the shared layer's <ciuki_linuxdrm.h> with the
 * family overlay src/kernel/drivers/video/radeon_kms/include) and linked
 * with the unchanged Linux v6.1.100 radeon units, the shared layer
 * (src/kernel/drivers/video/linuxdrm with the upstream DRM core, GEM, vma
 * manager, dma-fence, dma-resv and, since round 4, TTM units) and the
 * CiukiOS glue (port.c, excluded.c, device.c). Linux code that runs outside an ioctl runs
 * as one layer operation (linuxdrm_call), as the owner's calls do.
 *
 * Round 1 repeated radeon_device_init here; round 2 loads the device with
 * the CiukiOS seam (radeon_kms_load: upstream radeon_device_init, the BIOS
 * units and the TTM/GEM adapters), so this file only builds ioctl
 * arguments in its own memory and reads the device record for the test's
 * structural checks. */
#include "include/ciuki_radeon_kms_ldrm.h"
#include "linuxdrm.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare" /* the upstream TTM headers (ttm_resource.h 312) */
#include "radeon.h"
#include "radeon_drv.h"
#include "atom.h" /* Continuation 17: the SupportedDevicesInfo probe */
#pragma clang diagnostic pop
#include "ciuki_radeon_kms.h"
#include "radeon_kms_harness.h"
#include "ddx_transport.h"
#include <drm/drm_file.h>
#include <drm/drm_auth.h>
#include <drm/drm_framebuffer.h>

struct radeon_device *ciuki_radeon_kms_rdev(void);

int rk_worker_frozen_master(int fd)
{
    /* LeaveVT already dropped this primary's master. A repeated release
     * returns upstream EINVAL; reacquisition must still wait for thaw. */
    if (radeon_kms_ddx_ioctl(fd, DRM_IOCTL_SET_MASTER, NULL) != -EAGAIN) return -1;
    if (radeon_kms_ddx_ioctl(fd, DRM_IOCTL_DROP_MASTER, NULL) != -EINVAL) return -2;
    return 0;
}

/* Independent ownership accounting: the chip's one or two actual CRTCs
 * share one BO with primary/cursor pins and an unrelated owner's pin. The latter must never
 * be consumed by retirement of an already suspended head or cursor. */
static int display_pin_accounting(void *unused)
{
    (void)unused;
    struct radeon_device *rdev = ciuki_radeon_kms_rdev();
    struct drm_crtc *crtc[2], *c;
    unsigned n = 0;
    list_for_each_entry(c, &rdev->ddev->mode_config.crtc_list, head)
        if (n < 2) crtc[n++] = c;
    if (!n) return -EINVAL;
    struct radeon_bo *bo = NULL;
    int e = radeon_bo_create(rdev, PAGE_SIZE, PAGE_SIZE, false, RADEON_GEM_DOMAIN_VRAM, 0, NULL, NULL, &bo);
    if (e) return e;
    e = radeon_bo_reserve(bo, false);
    if (e) { radeon_bo_unref(&bo); return e; }
#define PIN_CHECK(condition) do { if (!(condition)) { e = __LINE__; goto out; } } while (0)
    PIN_CHECK(!radeon_bo_pin(bo, RADEON_GEM_DOMAIN_VRAM, NULL)); /* unrelated */
    for (unsigned i = 0; i < n; i++) {
        PIN_CHECK(!ciuki_radeon_kms_display_pin(crtc[i], bo, 1 << 27, NULL));
        PIN_CHECK(!ciuki_radeon_kms_display_pin(crtc[i], bo, 1 << 27, NULL)); /* force-mode */
        PIN_CHECK(!radeon_bo_pin(bo, RADEON_GEM_DOMAIN_VRAM, NULL)); /* cursor */
        PIN_CHECK(bo->tbo.pin_count == 3 + 2 * i);
    }
    for (unsigned i = 0; i < n; i++) {
        ciuki_radeon_kms_suspend_unpin(crtc[i], bo, false);
        ciuki_radeon_kms_suspend_unpin(crtc[i], bo, true);
        PIN_CHECK(bo->tbo.pin_count == 1 + 2 * (n - i - 1));
    }
    /* A partial close consumes just head zero's primary. A refused BO
     * reservation cannot advance a pin transition (no callback runs). */
    ciuki_radeon_kms_display_unpin(crtc[0], bo, false);
    PIN_CHECK(bo->tbo.pin_count == 1);
    PIN_CHECK(ttm_bo_reserve(&bo->tbo, false, true, NULL) == -EBUSY);
    /* Resume head zero's cursor and head one's primary, then retire them.
     * Head one's cursor remains suspended throughout those operations. */
    PIN_CHECK(!radeon_bo_pin(bo, RADEON_GEM_DOMAIN_VRAM, NULL));
    ciuki_radeon_kms_display_repin(crtc[0], bo, true);
    if (n == 2) {
        PIN_CHECK(!ciuki_radeon_kms_display_pin(crtc[1], bo, 1 << 27, NULL));
        ciuki_radeon_kms_display_repin(crtc[1], bo, false);
    }
    PIN_CHECK(bo->tbo.pin_count == n + 1);
    ciuki_radeon_kms_display_unpin(crtc[0], bo, true);
    if (n == 2) {
        ciuki_radeon_kms_display_unpin(crtc[1], bo, false);
        ciuki_radeon_kms_display_unpin(crtc[1], bo, true);
    }
    PIN_CHECK(bo->tbo.pin_count == 1);
    /* Every role can be pinned/suspended/retired anew after the prior
     * partial close; no stale suspended identity may survive a retry. */
    for (unsigned i = 0; i < n; i++) for (unsigned cursor = 0; cursor < 2; cursor++) {
        PIN_CHECK(!radeon_bo_pin(bo, RADEON_GEM_DOMAIN_VRAM, NULL));
        ciuki_radeon_kms_suspend_unpin(crtc[i], bo, cursor);
        ciuki_radeon_kms_display_unpin(crtc[i], bo, cursor);
        PIN_CHECK(bo->tbo.pin_count == 1);
    }
    /* The upstream page-flip graph commit transfers ownership to a new
     * already-pinned BO before deferred unpin of the old one. Force-mode
     * must then reuse the new pin; the old object's unrelated pin stays. */
    struct radeon_bo *next = NULL;
    PIN_CHECK(!ciuki_radeon_kms_display_pin(crtc[0], bo, 1 << 27, NULL));
    PIN_CHECK(!radeon_bo_create(rdev, PAGE_SIZE, PAGE_SIZE, false, RADEON_GEM_DOMAIN_VRAM, 0, NULL, NULL, &next));
    PIN_CHECK(!radeon_bo_reserve(next, false));
    PIN_CHECK(!radeon_bo_pin(next, RADEON_GEM_DOMAIN_VRAM, NULL));
    ciuki_radeon_kms_display_repin(crtc[0], next, false);
    radeon_bo_unpin(bo); /* upstream deferred release of old scanout */
    PIN_CHECK(bo->tbo.pin_count == 1 && next->tbo.pin_count == 1);
    PIN_CHECK(!ciuki_radeon_kms_display_pin(crtc[0], next, 1 << 27, NULL));
    PIN_CHECK(next->tbo.pin_count == 1);
    ciuki_radeon_kms_suspend_unpin(crtc[0], next, false);
    ciuki_radeon_kms_display_unpin(crtc[0], next, false);
    PIN_CHECK(!next->tbo.pin_count && bo->tbo.pin_count == 1);
    radeon_bo_unreserve(next);
    radeon_bo_unref(&next);
    radeon_bo_unpin(bo); /* unrelated owner */
    PIN_CHECK(!bo->tbo.pin_count);
out:
    radeon_bo_unreserve(bo);
    radeon_bo_unref(&bo);
#undef PIN_CHECK
    return e;
}
int rk_display_pin_accounting(void) { return linuxdrm_call(display_pin_accounting, NULL); }
/* Count real graph pins while frozen, independent of WARN logging. */
static int frozen_pin_check(void *unused)
{
    (void)unused;
    struct radeon_device *rdev = ciuki_radeon_kms_rdev();
    struct drm_crtc *crtc;
    if (!radeon_kms_frozen()) return -EINVAL;
    if (rdev->gart.robj && (rdev->gart.robj->tbo.pin_count || rdev->gart.ptr)) return -EBUSY;
    list_for_each_entry(crtc, &rdev->ddev->mode_config.crtc_list, head) {
        struct radeon_crtc *rc = to_radeon_crtc(crtc);
        if (crtc->primary->fb && gem_to_radeon_bo(crtc->primary->fb->obj[0])->tbo.pin_count) {
            pr_err("frozen primary crtc %d pins %u\n", rc->crtc_id, gem_to_radeon_bo(crtc->primary->fb->obj[0])->tbo.pin_count);
            return 100 + gem_to_radeon_bo(crtc->primary->fb->obj[0])->tbo.pin_count;
        }
        if (rc->cursor_bo && gem_to_radeon_bo(rc->cursor_bo)->tbo.pin_count) {
            pr_err("frozen cursor crtc %d pins %u\n", rc->crtc_id, gem_to_radeon_bo(rc->cursor_bo)->tbo.pin_count);
            return 200 + gem_to_radeon_bo(rc->cursor_bo)->tbo.pin_count;
        }
    }
    return 0;
}
int rk_frozen_pin_check(void) { return linuxdrm_call(frozen_pin_check, NULL); }

struct front_probe_fence { struct dma_fence base; spinlock_t lock; };
int rk_front_mapping_query(const void *address, unsigned long long bytes,
                            unsigned long long *physical, int *applied)
{ return linuxdrm_iomap_query(address, bytes, physical, applied); }
static int iomap_probe(void *argument)
{
    const unsigned long long *q = argument;
    void *mapped = q[1] ? ioremap(q[0], 64) : ioremap_wc(q[0], 64);
    if (!mapped) return -ENOMEM;
    linuxdrm_u64 physical = 0;
    int applied = -1;
    int e = linuxdrm_iomap_query((char *)mapped + 1, 31, &physical, &applied);
    if (!e && physical != q[0] + 1) e = -EINVAL;
    iounmap(mapped);
    if (!e && linuxdrm_iomap_query(mapped, 1, &physical, &applied) != -ENOENT) e = -EINVAL;
    return e ? e : applied;
}
int rk_iomap_probe(unsigned long long physical, int uncached)
{
    unsigned long long q[] = {physical, (unsigned long long)uncached};
    return linuxdrm_call(iomap_probe, q);
}
static struct dma_fence *front_fence;
static u64 saved_visible;
static const char *front_fence_name(struct dma_fence *f) { (void)f; return "front-probe"; }
static void front_fence_free(struct dma_fence *f) { kfree(container_of(f, struct front_probe_fence, base)); }
static const struct dma_fence_ops front_fence_ops = {.get_driver_name = front_fence_name,
    .get_timeline_name = front_fence_name, .release = front_fence_free};
static int front_probe(void *argument)
{
    unsigned int *q = argument;
    struct drm_device *d = linuxdrm_drm_device(radeon_kms_layer_device());
    struct drm_framebuffer *fb = drm_framebuffer_lookup(d, NULL, q[0]);
    if (!fb || !fb->obj[0]) { if (fb) drm_framebuffer_put(fb); return -ENOENT; }
    struct radeon_bo *bo = gem_to_radeon_bo(fb->obj[0]);
    int e = 0;
    switch (q[1]) {
    case 0: e = (int)bo->tbo.pin_count; break;
    case 1: bo->tiling_flags = RADEON_TILING_MACRO; break;
    case 2: bo->tiling_flags = 0; break;
    case 3: e = ttm_bo_reserve(&bo->tbo, false, true, NULL); break;
    case 4: ttm_bo_unreserve(&bo->tbo); break;
    case 5: case 6: {
        if (front_fence) { e = -EBUSY; break; }
        struct front_probe_fence *f = kzalloc(sizeof(*f), GFP_KERNEL);
        if (!f) { e = -ENOMEM; break; }
        spin_lock_init(&f->lock);
        dma_fence_init(&f->base, &front_fence_ops, &f->lock, dma_fence_context_alloc(1), 1);
        e = ttm_bo_reserve(&bo->tbo, false, true, NULL);
        if (!e) {
            e = dma_resv_reserve_fences(bo->tbo.base.resv, 1);
            if (!e) dma_resv_add_fence(bo->tbo.base.resv, &f->base,
                q[1] == 5 ? DMA_RESV_USAGE_READ : DMA_RESV_USAGE_WRITE);
            ttm_bo_unreserve(&bo->tbo);
        }
        if (e) dma_fence_put(&f->base);
        else front_fence = &f->base;
        break;
    }
    case 7:
        if (!front_fence) { e = -EINVAL; break; }
        dma_fence_signal(front_fence); dma_fence_put(front_fence); front_fence = NULL; break;
    case 8:
        saved_visible = bo->rdev->mc.visible_vram_size;
        bo->rdev->mc.visible_vram_size = ((u64)bo->tbo.resource->start << PAGE_SHIFT) + bo->tbo.base.size - 1;
        break;
    case 9: bo->rdev->mc.visible_vram_size = saved_visible; break;
    case 10: bo->flags |= RADEON_GEM_NO_CPU_ACCESS; break;
    case 11: bo->flags &= ~RADEON_GEM_NO_CPU_ACCESS; break;
    default: e = -EINVAL;
    }
    drm_framebuffer_put(fb);
    return e;
}
int rk_front_probe(unsigned int fb, int operation)
{ unsigned int q[] = {fb, (unsigned int)operation}; return linuxdrm_call(front_probe, q); }

static int queue_native_event(void *arg)
{
    unsigned int type = *(unsigned int *)arg;
    struct drm_device *dev = linuxdrm_drm_device(radeon_kms_layer_device());
    struct drm_file *file;
    list_for_each_entry(file, &dev->filelist, lhead) if (drm_is_current_master(file)) {
        struct event {
            struct drm_pending_event pending;
            union { struct drm_event_vblank vblank; struct drm_event_crtc_sequence sequence; } data;
        } *event = kzalloc(sizeof(*event), GFP_KERNEL);
        if (!event) return -ENOMEM;
        struct drm_event *base = &event->data.vblank.base;
        base->type = type & 0x7fffffffU;
        base->length = sizeof(event->data.vblank);
        event->data.vblank.sequence = 123;
        event->data.vblank.tv_sec = 9;
        event->data.vblank.tv_usec = 10;
        event->data.vblank.user_data = 0x1234;
        if (type == DRM_EVENT_CRTC_SEQUENCE) {
            base->length = sizeof(event->data.sequence);
            event->data.sequence.sequence = 123;
            event->data.sequence.time_ns = 9000000010ULL;
            event->data.sequence.user_data = 0x1234;
        }
        if (type & 0x80000000U) base->length = sizeof(*base);
        int e = drm_event_reserve_init(dev, file, &event->pending, base);
        if (e) { kfree(event); return e; }
        drm_send_event(dev, &event->pending);
        return 0;
    }
    return -ENOENT;
}
int rk_ddx_queue_event(unsigned int type) { return linuxdrm_call(queue_native_event, &type); }
static int probe_pid_alloc(void *arg)
{
    (void)arg;
    struct pid *pid = kmalloc(sizeof(*pid), GFP_KERNEL);
    if (!pid) return -ENOMEM;
    kfree(pid);
    return 0;
}
int rk_pid_probe_alloc(void) { return linuxdrm_call(probe_pid_alloc, NULL); }

/* Exercise the native transport against actual upstream files/ioctls,
 * not a modeled master bit or BO table. Return the failing source line. */
int rk_ddx_transport(void)
{
#define DDX_CHECK(condition) do { if (!(condition)) return __LINE__; } while (0)
    const unsigned int generation = 17;
    int fd = radeon_kms_ddx_open(1001, generation);
    DDX_CHECK(fd > 0 && radeon_kms_ddx_master(fd) == 1);
    DDX_CHECK(radeon_kms_ddx_open(1002, generation + 1) == -EBUSY);
    DDX_CHECK(radeon_kms_ddx_end(generation) == -EBUSY);
    char name[16] = {0};
    struct drm_version version = {.name_len = sizeof(name), .name = name};
    DDX_CHECK(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_VERSION, &version));
    DDX_CHECK(!strcmp(name, "radeon") && version.version_major == 2);
    struct drm_mode_card_res res = {0};
    DDX_CHECK(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res));
    DDX_CHECK(res.count_crtcs == (unsigned)((struct radeon_device *)linuxdrm_drm_device(radeon_kms_layer_device())->dev_private)->num_crtc);
    unsigned char event[128];
    DDX_CHECK(radeon_kms_ddx_read(fd, event, sizeof(event)) == -EAGAIN);
    DDX_CHECK(radeon_kms_ddx_read(fd, NULL, sizeof(event)) == -EINVAL);
    struct drm_radeon_gem_create bo = {.size = PAGE_SIZE, .initial_domain = RADEON_GEM_DOMAIN_VRAM};
    DDX_CHECK(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_RADEON_GEM_CREATE, &bo));
    struct drm_gem_flink flink = {.handle = bo.handle};
    DDX_CHECK(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_GEM_FLINK, &flink) && flink.name);
    int other = radeon_kms_ddx_open(1002, generation);
    DDX_CHECK(other > fd && radeon_kms_ddx_master(other) == 0);
    struct drm_gem_open imported = {.name = flink.name};
    DDX_CHECK(radeon_kms_ddx_ioctl(other, DRM_IOCTL_GEM_OPEN, &imported) == -EACCES);
    DDX_CHECK(radeon_kms_ddx_ioctl(other, DRM_IOCTL_SET_MASTER, NULL) == -EACCES);
    struct drm_auth auth = {0};
    DDX_CHECK(!radeon_kms_ddx_ioctl(other, DRM_IOCTL_GET_MAGIC, &auth));
    DDX_CHECK(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_AUTH_MAGIC, &auth));
    DDX_CHECK(!radeon_kms_ddx_ioctl(other, DRM_IOCTL_GEM_OPEN, &imported));
    DDX_CHECK(imported.size == PAGE_SIZE && imported.handle);
    struct drm_radeon_gem_mmap map = {.handle = bo.handle, .size = PAGE_SIZE};
    DDX_CHECK(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_RADEON_GEM_MMAP, &map) && map.addr_ptr);
    int error = 0;
    DDX_CHECK(!radeon_kms_ddx_map(other, map.addr_ptr, PAGE_SIZE, &error) && error == -EINVAL);
    DDX_CHECK(!radeon_kms_ddx_map(fd, map.addr_ptr, PAGE_SIZE - 1, &error) && error == -EINVAL);
    unsigned int *pixels = radeon_kms_ddx_map(fd, map.addr_ptr, PAGE_SIZE, &error);
    DDX_CHECK(pixels && !error);
    pixels[0] = 0x12345678;
    struct drm_radeon_gem_mmap alias = {.handle = imported.handle, .size = PAGE_SIZE};
    DDX_CHECK(!radeon_kms_ddx_ioctl(other, DRM_IOCTL_RADEON_GEM_MMAP, &alias));
    DDX_CHECK(!radeon_kms_ddx_map(other, alias.addr_ptr, PAGE_SIZE, &error) && error == -EBUSY);
    DDX_CHECK(pixels[0] == 0x12345678);
    DDX_CHECK(!radeon_kms_ddx_map(fd, map.addr_ptr, PAGE_SIZE, &error) && error == -EBUSY);
    DDX_CHECK(radeon_kms_ddx_close(fd) == -EBUSY);
    DDX_CHECK(radeon_kms_ddx_unmap(pixels, PAGE_SIZE - 1) == -EINVAL);
    DDX_CHECK(!radeon_kms_ddx_unmap(pixels, PAGE_SIZE));
    unsigned int lease = 0, alias_lease = 0, nested_lease = 0;
    DDX_CHECK(!radeon_kms_ddx_map_bo(fd, bo.handle + 99, map.addr_ptr, PAGE_SIZE, &lease, &error));
    DDX_CHECK(!lease && error == -EINVAL);
    pixels = radeon_kms_ddx_map_bo(fd, bo.handle, map.addr_ptr, PAGE_SIZE, &lease, &error);
    DDX_CHECK(pixels && !error && lease && pixels[0] == 0x12345678);
    unsigned int *alias_pixels = radeon_kms_ddx_map_bo(other, imported.handle, alias.addr_ptr,
                                                     PAGE_SIZE, &alias_lease, &error);
    DDX_CHECK(alias_pixels && !error && alias_lease && alias_lease != lease);
    DDX_CHECK(alias_pixels == pixels && alias_pixels[0] == 0x12345678);
    DDX_CHECK(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_RADEON_GEM_MMAP, &map));
    unsigned int *nested_pixels = radeon_kms_ddx_map_bo(fd, bo.handle, map.addr_ptr,
                                                      PAGE_SIZE, &nested_lease, &error);
    DDX_CHECK(nested_pixels == pixels && nested_lease && nested_lease != lease);
    DDX_CHECK(radeon_kms_ddx_unmap(pixels, PAGE_SIZE) == -EINVAL);
    DDX_CHECK(radeon_kms_ddx_unmap_bo(lease, pixels, PAGE_SIZE - 1) == -EINVAL);
    DDX_CHECK(radeon_kms_ddx_unmap_bo(lease, (char *)pixels + 4, PAGE_SIZE) == -EINVAL);
    DDX_CHECK(!radeon_kms_ddx_unmap_bo(lease, pixels, PAGE_SIZE));
    DDX_CHECK(radeon_kms_ddx_unmap_bo(lease, pixels, PAGE_SIZE) == -EINVAL);
    DDX_CHECK(alias_pixels[0] == 0x12345678 && nested_pixels[0] == 0x12345678);
    DDX_CHECK(!radeon_kms_ddx_unmap_bo(alias_lease, alias_pixels, PAGE_SIZE));
    DDX_CHECK(!radeon_kms_ddx_unmap_bo(nested_lease, nested_pixels, PAGE_SIZE));
    pixels = radeon_kms_ddx_map(fd, map.addr_ptr, PAGE_SIZE, &error);
    DDX_CHECK(pixels && !error && pixels[0] == 0x12345678);
    alias_pixels = radeon_kms_ddx_map_bo(other, imported.handle, alias.addr_ptr, PAGE_SIZE, &alias_lease, &error);
    DDX_CHECK(alias_pixels == pixels && alias_lease && !error);
    /* A mapping retains its GEM object after the last handles close. */
    struct drm_gem_close close = {.handle = bo.handle};
    DDX_CHECK(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_GEM_CLOSE, &close));
    close.handle = imported.handle;
    DDX_CHECK(!radeon_kms_ddx_ioctl(other, DRM_IOCTL_GEM_CLOSE, &close));
    DDX_CHECK(!radeon_kms_ddx_map(fd, map.addr_ptr, PAGE_SIZE, &error) && error == -EINVAL);
    /* A reused handle must not retarget a cached mapping of the closed
     * object. The old view remains valid independently of the new BO. */
    bo.handle = 0;
    DDX_CHECK(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_RADEON_GEM_CREATE, &bo));
    struct drm_radeon_gem_mmap replacement = {.handle = bo.handle, .size = PAGE_SIZE};
    DDX_CHECK(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_RADEON_GEM_MMAP, &replacement));
    unsigned int *new_pixels = radeon_kms_ddx_map(fd, replacement.addr_ptr, PAGE_SIZE, &error);
    DDX_CHECK(new_pixels && !error && new_pixels != pixels);
    new_pixels[0] = 0x87654321;
    DDX_CHECK(pixels[0] == 0x12345678);
    DDX_CHECK(!radeon_kms_ddx_unmap(new_pixels, PAGE_SIZE));
    close.handle = bo.handle;
    DDX_CHECK(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_GEM_CLOSE, &close));
    DDX_CHECK(pixels[0] == 0x12345678 && !radeon_kms_ddx_unmap(pixels, PAGE_SIZE));
    DDX_CHECK(alias_pixels[0] == 0x12345678 && radeon_kms_ddx_close(other) == -EBUSY);
    DDX_CHECK(!radeon_kms_ddx_unmap_bo(alias_lease, alias_pixels, PAGE_SIZE));
    DDX_CHECK(radeon_kms_ddx_unmap_bo(alias_lease, alias_pixels, PAGE_SIZE) == -EINVAL);
    DDX_CHECK(!radeon_kms_ddx_map(fd, map.addr_ptr, PAGE_SIZE, &error) && error == -EINVAL);
    DDX_CHECK(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_DROP_MASTER, NULL));
    DDX_CHECK(!radeon_kms_ddx_master(fd));
    DDX_CHECK(radeon_kms_ddx_ioctl(other, DRM_IOCTL_SET_MASTER, NULL) == -EACCES);
    DDX_CHECK(!radeon_kms_ddx_ioctl(fd, DRM_IOCTL_SET_MASTER, NULL));
    DDX_CHECK(radeon_kms_ddx_master(fd) == 1);
    DDX_CHECK(!radeon_kms_ddx_close(other) && !radeon_kms_ddx_close(fd));
    DDX_CHECK(radeon_kms_ddx_close(fd) == -EBADF && radeon_kms_ddx_master(fd) == -EBADF);
    DDX_CHECK(radeon_kms_ddx_ioctl(fd, DRM_IOCTL_VERSION, &version) == -EBADF);
    DDX_CHECK(radeon_kms_ddx_read(fd, event, sizeof(event)) == -EBADF);
    DDX_CHECK(radeon_kms_ddx_ready(fd) == -EBADF);
    DDX_CHECK(!radeon_kms_ddx_end(generation));
    other = radeon_kms_ddx_open(1001, generation + 1);
    DDX_CHECK(other > fd && !radeon_kms_ddx_close(other));
    DDX_CHECK(!radeon_kms_ddx_end(generation + 1));
    return 0;
#undef DDX_CHECK
}


int rk_identify(unsigned int device, unsigned int *family, unsigned int *flags)
{
    return radeon_kms_identify(PCI_VENDOR_ID_ATI, device, family, flags);
}

/* Fault injection runs the complete original optional entry points on the
 * already initialized device, under the same serialized Linux frame. */
static int diagnostic_call(void *opaque)
{
    const int *options = opaque;
    struct radeon_device *rdev = ciuki_radeon_kms_rdev();
    if (!rdev || !rdev->accel_working) return -ENODEV;
    if (options[0] & 1) radeon_test_moves(rdev);
    if (options[0] & 2) radeon_test_syncing(rdev);
    if (options[1]) radeon_benchmark(rdev, options[1]);
    return 0;
}
int rk_diagnostics(unsigned int testing, int benchmarking)
{
    int options[2] = {(int)testing, benchmarking};
    return linuxdrm_call(diagnostic_call, options);
}
void rk_diagnostic_options(int *testing, int *benchmarking)
{
    *testing = radeon_testing;
    *benchmarking = radeon_benchmarking;
}

#include "include/ciuki_radeon_kms_pm.h"
#include "include/linux/sysfs.h"
static ssize_t rk_file_show(struct device *d, struct device_attribute *a, char *buf)
{ (void)d; return sysfs_emit(buf, "%s\n", a->attr.name); }
static ssize_t rk_file_store(struct device *d, struct device_attribute *a, const char *buf, size_t n)
{ (void)d; (void)a; (void)buf; return (ssize_t)n; }
int rk_device_file_glue(void)
{
#define RK_EXPECT(c) do { if (!(c)) return __LINE__; } while (0)
    static struct device one, two;
    static struct device_attribute files[5] = {
        __ATTR(alpha, 0644, rk_file_show, rk_file_store), __ATTR(beta, 0444, rk_file_show, NULL),
        __ATTR(gamma, 0200, NULL, rk_file_store), __ATTR(delta, 0644, rk_file_show, rk_file_store),
        __ATTR(epsilon, 0644, rk_file_show, rk_file_store),
    };
    struct device_attribute same = __ATTR(alpha, 0444, rk_file_show, NULL);
    int v = 7;
    unsigned int u = 7;
    ciuki_radeon_kms_device_files_reset();
    /* device_create_file: no device is no file and no error (core.c). */
    RK_EXPECT(ciuki_radeon_kms_device_create_file(NULL, &files[0]) == 0);
    RK_EXPECT(!ciuki_radeon_kms_device_file_find(NULL, "alpha"));
    RK_EXPECT(ciuki_radeon_kms_device_create_file(&one, NULL) == -EINVAL);
    RK_EXPECT(ciuki_radeon_kms_device_create_file(&one, &files[0]) == 0);
    /* kernfs: one name per directory (-EEXIST), another device's directory
     * is separate. */
    RK_EXPECT(ciuki_radeon_kms_device_create_file(&one, &same) == -EEXIST);
    RK_EXPECT(ciuki_radeon_kms_device_create_file(&two, &same) == 0);
    RK_EXPECT(ciuki_radeon_kms_device_file_find(&one, "alpha") == &files[0]);
    RK_EXPECT(ciuki_radeon_kms_device_file_find(&two, "alpha") == &same);
    RK_EXPECT(ciuki_radeon_kms_device_create_file(&one, &files[1]) == 0);
    RK_EXPECT(ciuki_radeon_kms_device_create_file(&one, &files[2]) == 0);
    /* The table holds radeon_pm_late_init's four files. */
    RK_EXPECT(ciuki_radeon_kms_device_create_file(&one, &files[3]) == -ENOMEM);
    /* sysfs_remove_file removes by name. */
    ciuki_radeon_kms_device_remove_file(&two, &files[0]);
    RK_EXPECT(!ciuki_radeon_kms_device_file_find(&two, "alpha"));
    RK_EXPECT(ciuki_radeon_kms_device_file_find(&one, "alpha") == &files[0]);
    RK_EXPECT(ciuki_radeon_kms_device_create_file(&one, &files[3]) == 0);
    RK_EXPECT(ciuki_radeon_kms_device_create_file(&one, &files[4]) == -ENOMEM);
    ciuki_radeon_kms_device_remove_file(&one, &files[1]);
    ciuki_radeon_kms_device_remove_file(&one, &files[1]);   /* a second removal finds nothing */
    RK_EXPECT(!ciuki_radeon_kms_device_file_find(&one, "beta"));
    RK_EXPECT(ciuki_radeon_kms_device_create_file(&one, &files[4]) == 0);
    ciuki_radeon_kms_device_files_reset();
    for (unsigned i = 0; i < 5; i++) RK_EXPECT(!ciuki_radeon_kms_device_file_find(&one, files[i].attr.name));
    /* sysfs_emit: the start of a page only; PAGE_SIZE - 1 characters at most. */
    char *page = (char *)get_zeroed_page(GFP_KERNEL);
    RK_EXPECT(page);
    RK_EXPECT(sysfs_emit(page, "%s\n", "profile") == 8 && !strcmp(page, "profile\n"));
    RK_EXPECT(sysfs_emit(page + 1, "x") == 0 && page[1] == 'r');
    RK_EXPECT(sysfs_emit(NULL, "x") == 0);
    RK_EXPECT(sysfs_emit(page, "%*s", (int)PAGE_SIZE + 10, "") == (int)PAGE_SIZE - 1 && !page[PAGE_SIZE - 1]);
    free_page((unsigned long)page);
    /* lib/kstrtox.c: base 0 prefixes, one newline, signs, ranges. */
    RK_EXPECT(kstrtoint("123", 10, &v) == 0 && v == 123);
    RK_EXPECT(kstrtoint("-2147483648", 10, &v) == 0 && v == INT_MIN);
    RK_EXPECT(kstrtoint("2147483648", 10, &v) == -ERANGE && v == INT_MIN);
    RK_EXPECT(kstrtoint("-2147483649", 10, &v) == -ERANGE);
    RK_EXPECT(kstrtoint("+42\n", 10, &v) == 0 && v == 42);
    RK_EXPECT(kstrtoint("42\n\n", 10, &v) == -EINVAL && v == 42);
    RK_EXPECT(kstrtoint("", 10, &v) == -EINVAL);
    RK_EXPECT(kstrtoint("-", 10, &v) == -EINVAL);
    RK_EXPECT(kstrtoint(" 1", 10, &v) == -EINVAL);
    RK_EXPECT(kstrtoint("0x1f", 0, &v) == 0 && v == 31);
    RK_EXPECT(kstrtoint("017", 0, &v) == 0 && v == 15);
    /* "0x" without a hex digit is octal 0 followed by text. */
    RK_EXPECT(kstrtoint("0x", 0, &v) == -EINVAL && v == 15);
    RK_EXPECT(kstrtoint("08", 0, &v) == -EINVAL);
    RK_EXPECT(kstrtou32("0x1F", 16, &u) == 0 && u == 31);
    RK_EXPECT(kstrtou32("4294967295", 10, &u) == 0 && u == 4294967295u);
    RK_EXPECT(kstrtou32("4294967296", 10, &u) == -ERANGE && u == 4294967295u);
    RK_EXPECT(kstrtou32("99999999999999999999", 10, &u) == -ERANGE);
    RK_EXPECT(kstrtou32("-1", 10, &u) == -EINVAL);
    RK_EXPECT(kstrtou32("+7\n", 0, &u) == 0 && u == 7);
    return 0;
#undef RK_EXPECT
}

static u64 vram_offset_of(struct radeon_bo *bo)
{
    return bo && bo->tbo.resource && bo->tbo.resource->mem_type == TTM_PL_VRAM ? (u64)bo->tbo.resource->start << PAGE_SHIFT
                                                                                 : ~0ULL;
}

int rk_status(struct rk_status *s)
{
    struct radeon_device *rdev = ciuki_radeon_kms_rdev();
    struct radeon_ring *ring;
    memset(s, 0, sizeof(*s));
    if (!rdev) return -ENODEV;
    ring = &rdev->ring[RADEON_RING_TYPE_GFX_INDEX];
    s->accel_working = rdev->accel_working;
    s->ring_ready = ring->ready;
    s->wb_enabled = rdev->wb.enabled;
    s->irq_installed = rdev->irq.installed;
    s->msi_enabled = rdev->msi_enabled;
    s->family = rdev->family;
    s->flags = rdev->flags;
    s->num_gb_pipes = rdev->num_gb_pipes;
    s->scratch_reg_fence = rdev->fence_drv[RADEON_RING_TYPE_GFX_INDEX].scratch_reg;
    s->ring_gpu = ring->gpu_addr;
    s->wb_gpu = rdev->wb.gpu_addr;
    s->gtt_start = rdev->mc.gtt_start;
    s->gtt_end = rdev->mc.gtt_end;
    s->gtt_size = rdev->mc.gtt_size;
    s->vram_start = rdev->mc.vram_start;
    s->vram_end = rdev->mc.vram_end;
    s->gart_table = rdev->gart.table_addr;
    s->stolen_vga_offset = vram_offset_of(rdev->stolen_vga_memory);
    s->gart_table_offset = vram_offset_of(rdev->gart.robj);
    s->last_fence_seq = (unsigned long long)atomic64_read(&rdev->fence_drv[RADEON_RING_TYPE_GFX_INDEX].last_seq);
    s->gart_pcie = (rdev->flags & RADEON_IS_PCIE) != 0;
    s->is_atom_bios = rdev->is_atom_bios;
    s->have_bios = rdev->bios != NULL;
    s->needs_reset = rdev->needs_reset;
    s->agp_head = rdev->agp != NULL;
    s->default_sclk = rdev->clock.default_sclk;
    s->default_mclk = rdev->clock.default_mclk;
    s->asic = rdev->asic == NULL ? "none" : (rdev->family <= CHIP_RS200 ? "r100_asic" :
              rdev->family <= CHIP_RV280 ? "r200_asic" : rdev->family >= CHIP_R420 ? "r420_asic" :
              (rdev->flags & RADEON_IS_PCIE) ? "r300_asic_pcie" : "r300_asic");
    return 0;
}

int rk_raw(struct radeon_kms_file *f, unsigned int cmd, void *arg)
{
    return (int)radeon_kms_ioctl(f, cmd, (unsigned long)(uintptr_t)arg);
}

int rk_version(struct radeon_kms_file *f, int *major, int *minor, int *patch, char *name, size_t name_bytes)
{
    char date[32], desc[64];
    struct drm_version v = {.name = name, .name_len = name_bytes, .date = date, .date_len = sizeof(date),
                            .desc = desc, .desc_len = sizeof(desc)};
    int r = rk_raw(f, DRM_IOCTL_VERSION, &v);
    *major = v.version_major;
    *minor = v.version_minor;
    *patch = v.version_patchlevel;
    if (!r && v.name_len < name_bytes) name[v.name_len] = 0;
    return r;
}

int rk_info(struct radeon_kms_file *f, unsigned int request, unsigned long long *value)
{
    /* RADEON_INFO: value is a user pointer the handler writes through. */
    u64 out = 0;
    struct drm_radeon_info info = {.request = request, .value = (u64)(uintptr_t)&out};
    int r = rk_raw(f, DRM_IOCTL_RADEON_INFO, &info);
    *value = out;
    return r;
}

int rk_gem_info(struct radeon_kms_file *f, unsigned long long *gart, unsigned long long *vram, unsigned long long *visible)
{
    struct drm_radeon_gem_info a = {0};
    int r = rk_raw(f, DRM_IOCTL_RADEON_GEM_INFO, &a);
    *gart = a.gart_size;
    *vram = a.vram_size;
    *visible = a.vram_visible;
    return r;
}

int rk_gem_create(struct radeon_kms_file *f, unsigned long long bytes, unsigned int domain, unsigned int flags,
                  unsigned int *handle)
{
    struct drm_radeon_gem_create a = {.size = bytes, .alignment = 4096, .initial_domain = domain, .flags = flags};
    int r = rk_raw(f, DRM_IOCTL_RADEON_GEM_CREATE, &a);
    *handle = a.handle;
    return r;
}

int rk_gem_mmap(struct radeon_kms_file *f, unsigned int handle, unsigned long long *offset)
{
    struct drm_radeon_gem_mmap a = {.handle = handle};
    int r = rk_raw(f, DRM_IOCTL_RADEON_GEM_MMAP, &a);
    *offset = a.addr_ptr;
    return r;
}

int rk_gem_set_domain(struct radeon_kms_file *f, unsigned int handle, unsigned int read, unsigned int write)
{
    struct drm_radeon_gem_set_domain a = {.handle = handle, .read_domains = read, .write_domain = write};
    return rk_raw(f, DRM_IOCTL_RADEON_GEM_SET_DOMAIN, &a);
}

int rk_gem_wait_idle(struct radeon_kms_file *f, unsigned int handle)
{
    struct drm_radeon_gem_wait_idle a = {.handle = handle};
    return rk_raw(f, DRM_IOCTL_RADEON_GEM_WAIT_IDLE, &a);
}

int rk_gem_busy(struct radeon_kms_file *f, unsigned int handle, unsigned int *domain)
{
    struct drm_radeon_gem_busy a = {.handle = handle};
    int r = rk_raw(f, DRM_IOCTL_RADEON_GEM_BUSY, &a);
    *domain = a.domain;
    return r;
}

int rk_gem_close(struct radeon_kms_file *f, unsigned int handle)
{
    struct drm_gem_close a = {.handle = handle};
    return rk_raw(f, DRM_IOCTL_GEM_CLOSE, &a);
}

int rk_gem_userptr(struct radeon_kms_file *f)
{
    /* Model user VA, not an LP64 host pointer; process frames are supplied
     * by the platform's user-memory hooks. */
    struct drm_radeon_gem_userptr a = {.addr = 0x40000000u, .size = 4096,
                                       .flags = RADEON_GEM_USERPTR_ANONONLY | RADEON_GEM_USERPTR_REGISTER};
    int r = rk_raw(f, DRM_IOCTL_RADEON_GEM_USERPTR, &a);
    if (!r) rk_gem_close(f, a.handle);
    return r;
}

int rk_gem_flink(struct radeon_kms_file *f, unsigned int handle)
{
    struct drm_gem_flink a = {.handle = handle};
    return rk_raw(f, DRM_IOCTL_GEM_FLINK, &a);
}

int rk_prime_export(struct radeon_kms_file *f, unsigned int handle)
{
    struct drm_prime_handle a = {.handle = handle, .fd = -1};
    return rk_raw(f, DRM_IOCTL_PRIME_HANDLE_TO_FD, &a);
}

int rk_cp_init(struct radeon_kms_file *f)
{
    drm_radeon_init_t a = {0};
    return rk_raw(f, DRM_IOCTL_RADEON_CP_INIT, &a);
}

int rk_cp_idle(struct radeon_kms_file *f) { return rk_raw(f, DRM_IOCTL_RADEON_CP_IDLE, NULL); }

int rk_gem_set_tiling(struct radeon_kms_file *f, unsigned int handle, unsigned int tiling_flags, unsigned int pitch)
{
    struct drm_radeon_gem_set_tiling a = {.handle = handle, .tiling_flags = tiling_flags, .pitch = pitch};
    return rk_raw(f, DRM_IOCTL_RADEON_GEM_SET_TILING, &a);
}

int rk_cs(struct radeon_kms_file *f, const unsigned int *ib, unsigned int ib_dw, const struct rk_reloc *relocs,
          unsigned int nrelocs)
{
    return rk_cs_flags(f, ib, ib_dw, relocs, nrelocs, 0, RADEON_CS_RING_GFX);
}

int rk_cs_flags(struct radeon_kms_file *f, const unsigned int *ib, unsigned int ib_dw, const struct rk_reloc *relocs,
                unsigned int nrelocs, unsigned int flags0, unsigned int flags1)
{
    struct drm_radeon_cs_chunk chunks[3];
    u64 chunk_ptrs[3];
    u32 cs_flags[2] = {flags0, flags1};
    unsigned n = 0;
    chunks[n] = (struct drm_radeon_cs_chunk){.chunk_id = RADEON_CHUNK_ID_IB, .length_dw = ib_dw, .chunk_data = (u64)(uintptr_t)ib};
    chunk_ptrs[n] = (u64)(uintptr_t)&chunks[n]; n++;
    if (nrelocs) {
        chunks[n] = (struct drm_radeon_cs_chunk){.chunk_id = RADEON_CHUNK_ID_RELOCS, .length_dw = nrelocs * 4,
                                                 .chunk_data = (u64)(uintptr_t)relocs};
        chunk_ptrs[n] = (u64)(uintptr_t)&chunks[n]; n++;
    }
    chunks[n] = (struct drm_radeon_cs_chunk){.chunk_id = RADEON_CHUNK_ID_FLAGS, .length_dw = 2, .chunk_data = (u64)(uintptr_t)cs_flags};
    chunk_ptrs[n] = (u64)(uintptr_t)&chunks[n]; n++;
    struct drm_radeon_cs cs = {.num_chunks = n, .chunks = (u64)(uintptr_t)chunk_ptrs};
    return rk_raw(f, DRM_IOCTL_RADEON_CS, &cs);
}

/* The client's object (as drm_gem_object_lookup sees it): where it lives. */
struct drm_file *ciuki_radeon_kms_file_drm(struct radeon_kms_file *f);
struct where { struct radeon_kms_file *f; unsigned int handle, mem_type; unsigned long long gpu; int pinned; };
static int where_call(void *arg)
{
    struct where *w = arg;
    struct drm_gem_object *obj = drm_gem_object_lookup(ciuki_radeon_kms_file_drm(w->f), w->handle);
    struct radeon_bo *bo;
    if (!obj) return -ENOENT;
    bo = gem_to_radeon_bo(obj);
    w->mem_type = bo->tbo.resource->mem_type;
    w->gpu = radeon_bo_gpu_offset(bo);
    w->pinned = bo->tbo.pin_count != 0;
    drm_gem_object_put(obj);
    return 0;
}
int rk_bo_where(struct radeon_kms_file *f, unsigned int handle, unsigned int *mem_type, unsigned long long *gpu, int *pinned)
{
    struct where w = {f, handle, 0, 0, 0};
    int r = linuxdrm_call(where_call, &w);
    *mem_type = w.mem_type;
    *gpu = w.gpu;
    *pinned = w.pinned;
    return r;
}

/* Round 7: DRM_IOCTL_GEM_OPEN (drm_gem_open_ioctl, DRM_AUTH: a client of
 * the primary minor, as the adapter opens them). */
int rk_gem_open(struct radeon_kms_file *f, unsigned int name, unsigned int *handle, unsigned long long *size)
{
    struct drm_gem_open o = {.name = name};
    int r = rk_raw(f, DRM_IOCTL_GEM_OPEN, &o);
    if (!r) { *handle = o.handle; *size = o.size; }
    return r;
}

/* fx-r300 c21 (design 21.34): a 3D client's ioctl as the CiukiOS adapter
 * issues it (linuxdrm_ioctl with the transport's own user accessors; the
 * KMS provider's platform has no user copies of its own). Host addresses
 * stand for the client's. */
static int layer_read(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes)
{ (void)ctx; memcpy(dst, (const void *)(uintptr_t)address, bytes); return 0; }
static int layer_write(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes)
{ (void)ctx; memcpy((void *)(uintptr_t)address, src, bytes); return 0; }
static int layer_ioctl(struct linuxdrm_file *lf, unsigned int cmd, void *arg)
{
    static const struct linuxdrm_user user = {NULL, layer_read, layer_write};
    unsigned int bytes = _IOC_SIZE(cmd);
    unsigned char k[256];
    if (bytes > sizeof(k)) return -EINVAL;
    memcpy(k, arg, bytes);
    int r = linuxdrm_ioctl(lf, cmd, k, bytes, (linuxdrm_u64)(uintptr_t)arg, &user);
    unsigned int out = linuxdrm_ioctl_out(radeon_kms_layer_device(), cmd, bytes);
    if (out) memcpy(arg, k, out);
    return r;
}
int rk_layer_gem_open(struct linuxdrm_file *lf, unsigned int name, unsigned int *handle, unsigned long long *size)
{
    struct drm_gem_open o = {.name = name};
    int r = layer_ioctl(lf, DRM_IOCTL_GEM_OPEN, &o);
    if (!r) { *handle = o.handle; *size = o.size; }
    return r;
}
int rk_layer_gem_mmap(struct linuxdrm_file *lf, unsigned int handle, unsigned long long *offset)
{
    struct drm_radeon_gem_mmap m = {.handle = handle, .size = 4096};
    int r = layer_ioctl(lf, DRM_IOCTL_RADEON_GEM_MMAP, &m);
    if (!r) *offset = m.addr_ptr;
    return r;
}
int rk_layer_gem_close(struct linuxdrm_file *lf, unsigned int handle)
{
    struct drm_gem_close c = {.handle = handle};
    return layer_ioctl(lf, DRM_IOCTL_GEM_CLOSE, &c);
}
/* DROP_MASTER/SET_MASTER carry no argument (_IO); a byte stands for it. */
int rk_layer_drop_master(struct linuxdrm_file *lf) { unsigned char none = 0; return layer_ioctl(lf, DRM_IOCTL_DROP_MASTER, &none); }
int rk_layer_set_master(struct linuxdrm_file *lf) { unsigned char none = 0; return layer_ioctl(lf, DRM_IOCTL_SET_MASTER, &none); }
int rk_layer_create_lease(struct linuxdrm_file *lf)
{
    struct drm_mode_create_lease l = {0};
    return layer_ioctl(lf, DRM_IOCTL_MODE_CREATE_LEASE, &l);
}

/* Round 7 (the AGP re-bind of fx-gpuplat N8): the object validated into
 * the placement of `domain` (radeon_ttm_placement_from_domain +
 * ttm_bo_validate, as radeon_bo_pin_restricted moves an object), e.g.
 * RADEON_GEM_DOMAIN_CPU = TTM_PL_SYSTEM: a TT object is unbound
 * (radeon_bo_move -> radeon_ttm_tt_unbind) with its pages kept. */
struct move { struct radeon_kms_file *f; unsigned int handle, domain; };
static int move_call(void *arg)
{
    struct move *mv = arg;
    struct ttm_operation_ctx ctx = { false, false };
    struct drm_gem_object *obj = drm_gem_object_lookup(ciuki_radeon_kms_file_drm(mv->f), mv->handle);
    struct radeon_bo *bo;
    int r;
    if (!obj) return -ENOENT;
    bo = gem_to_radeon_bo(obj);
    r = radeon_bo_reserve(bo, false);
    if (!r) {
        radeon_ttm_placement_from_domain(bo, mv->domain);
        r = ttm_bo_validate(&bo->tbo, &bo->placement, &ctx);
        radeon_bo_unreserve(bo);
    }
    drm_gem_object_put(obj);
    return r;
}
int rk_bo_move(struct radeon_kms_file *f, unsigned int handle, unsigned int domain)
{
    struct move mv = {f, handle, domain};
    return linuxdrm_call(move_call, &mv);
}

static int idle_call(void *arg)
{
    return radeon_fence_wait_empty(arg, RADEON_RING_TYPE_GFX_INDEX);
}
int rk_idle(void)
{
    struct radeon_device *rdev = ciuki_radeon_kms_rdev();
    return rdev ? linuxdrm_call(idle_call, rdev) : -ENODEV;
}

unsigned int rk_irq_line(void)
{
    struct radeon_device *rdev = ciuki_radeon_kms_rdev();
    return rdev ? rdev->pdev->irq : 0;
}

int rk_gem_userptr_at(struct radeon_kms_file *f, unsigned long long addr, unsigned long long size,
                      unsigned flags, unsigned *handle)
{
    struct drm_radeon_gem_userptr a = {.addr=addr,.size=size,.flags=flags};
    int r=rk_raw(f,DRM_IOCTL_RADEON_GEM_USERPTR,&a);
    if (!r) *handle=a.handle;
    return r;
}

int rk_display_counts(unsigned *crtcs, unsigned *encoders, unsigned *connectors)
{
    struct radeon_device *rdev = ciuki_radeon_kms_rdev();
    if (!rdev || !rdev->mode_info.mode_config_initialized) return -ENODEV;
    *crtcs = rdev->ddev->mode_config.num_crtc;
    *encoders = rdev->ddev->mode_config.num_encoder;
    *connectors = rdev->ddev->mode_config.num_connector;
    return 0;
}
int rk_display_resources(struct radeon_kms_file *f, unsigned *crtcs, unsigned *encoders, unsigned *connectors)
{
    struct drm_mode_card_res args = {0};
    int r = rk_raw(f, DRM_IOCTL_MODE_GETRESOURCES, &args);
    if (!r) { *crtcs=args.count_crtcs; *encoders=args.count_encoders; *connectors=args.count_connectors; }
    return r;
}

int rk_display_master(struct radeon_kms_file *f, int set)
{ return rk_raw(f, set ? DRM_IOCTL_SET_MASTER : DRM_IOCTL_DROP_MASTER, NULL); }
int rk_display_disable(struct radeon_kms_file *f)
{
    struct radeon_device *rdev = ciuki_radeon_kms_rdev();
    struct drm_crtc *crtc;
    if (!rdev) return -ENODEV;
    list_for_each_entry(crtc, &rdev->ddev->mode_config.crtc_list, head) {
        struct drm_mode_crtc args = {.crtc_id = crtc->base.id};
        return rk_raw(f, DRM_IOCTL_MODE_SETCRTC, &args);
    }
    return -ENOENT;
}

/* Continuation 17 (design 21.26, listed patch 0003): drive the "coherent"
 * range property through DRM_IOCTL_MODE_OBJ_SETPROPERTY as ATI 6.14.6's
 * drmmode_output_set_property does, and check what it reaches. The encoder
 * kind is derived independently of the patched predicate, from upstream's
 * creation rule: radeon_setup_enc_conn (radeon_display.c 849-853) uses the
 * SupportedDevicesInfo table first, and radeon_get_atom_connector_info_from_
 * supported_devices_table creates legacy encoders on a pre-AVIVO ASIC
 * unless radeon.r4xx_atom is set (radeon_atombios.c 1007-1015). A legacy
 * TMDS encoder's enc_priv (struct radeon_encoder_int_tmds,
 * radeon_legacy_encoders.c 1698) must not change; an ATOM dig's
 * coherent_mode must follow the value. Returns 0 or the failing line. */
int rk_display_coherent(struct radeon_kms_file *f, unsigned *legacy, unsigned *atom)
{
    struct radeon_device *rdev = ciuki_radeon_kms_rdev();
    struct drm_connector *connector;
    struct drm_property *prop;
    uint8_t frev, crev;
    uint16_t data;
    bool legacy_kind;
    if (!rdev || !rdev->mode_info.mode_config_initialized) return __LINE__;
    prop = rdev->mode_info.coherent_mode_property;
    *legacy = *atom = 0;
    if (!prop) return 0; /* COMBIOS: radeon_modeset_create_props creates it for ATOM only */
    legacy_kind = !ASIC_IS_AVIVO(rdev) && !radeon_r4xx_atom &&
                  atom_parse_data_header(rdev->mode_info.atom_context,
                                         GetIndexIntoMasterTable(DATA, SupportedDevicesInfo),
                                         NULL, &frev, &crev, &data);
    list_for_each_entry(connector, &rdev->ddev->mode_config.connector_list, head) {
        struct drm_encoder *encoder = NULL, *e;
        struct radeon_encoder *radeon_encoder;
        uint64_t initial;
        if (drm_object_property_get_value(&connector->base, prop, &initial)) continue;
        drm_connector_for_each_possible_encoder(connector, e) {
            if (e->encoder_type == DRM_MODE_ENCODER_TMDS) { encoder = e; break; }
        }
        if (!encoder) continue;
        radeon_encoder = to_radeon_encoder(encoder);
        if (!radeon_encoder->enc_priv) return __LINE__;
        struct radeon_encoder_int_tmds before;
        if (legacy_kind) memcpy(&before, radeon_encoder->enc_priv, sizeof(before));
        for (int pass = 0; pass < 3; pass++) {
            uint64_t value = pass == 2 ? initial : (uint64_t)(pass == 0 ? !initial : initial);
            struct drm_mode_obj_set_property args = {.value = value, .prop_id = prop->base.id,
                                                     .obj_id = connector->base.id,
                                                     .obj_type = DRM_MODE_OBJECT_CONNECTOR};
            if (rk_raw(f, DRM_IOCTL_MODE_OBJ_SETPROPERTY, &args)) return __LINE__;
            if (legacy_kind) {
                if (memcmp(&before, radeon_encoder->enc_priv, sizeof(before))) return __LINE__;
            } else {
                struct radeon_encoder_atom_dig *dig = radeon_encoder->enc_priv;
                if (dig->coherent_mode != !!value) return __LINE__;
            }
        }
        if (legacy_kind) ++*legacy; else ++*atom;
    }
    return 0;
}

int rk_display_probe_crtc_alloc(int gamma)
{
    size_t bytes = gamma ? 256u * 3u * sizeof(u16) : sizeof(struct radeon_crtc);
    void *p = kzalloc(bytes, GFP_KERNEL);
    if (!p) return -ENOMEM;
    kfree(p);
    return 0;
}
