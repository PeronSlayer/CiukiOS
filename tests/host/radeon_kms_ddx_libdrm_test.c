/* The native libdrm personality on the real KMS module's transport.
 * This fixture does not run DDX PreInit/ScreenInit or claim a scanout.
 * SPDX-License-Identifier: MIT */
#include "radeon_drm_platform.h"
#include "radeon_drm_native.h"
#include "xf86drmMode.h"
#include "radeon_bo_gem.h"
#include "radeon_cs_gem.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#undef mmap
#undef munmap
#undef fprintf
#include <stdlib.h>

static struct xddx instance;
static unsigned int live;
static unsigned int delivered;
int rk_ddx_queue_event(unsigned int type);
static void event_handler(int fd, unsigned int sequence, unsigned int sec, unsigned int usec, void *data)
{
    if (fd > 0 && sequence == 123 && sec == 9 && usec == 10 && data == (void *)0x1234) delivered++;
}
static void flip_handler2(int fd, unsigned int sequence, unsigned int sec, unsigned int usec,
                          unsigned int crtc, void *data)
{ if (!crtc) event_handler(fd, sequence, sec, usec, data); }
static void sequence_handler(int fd, uint64_t sequence, uint64_t ns, uint64_t data)
{ if (fd > 0 && sequence == 123 && ns == 9000000010ULL && data == 0x1234) delivered++; }
static void *allocate(void *ctx, size_t bytes)
{ (void)ctx; void *p = calloc(1, bytes); if (p) live++; return p; }
static void release(void *ctx, void *p, size_t bytes)
{ (void)ctx; (void)bytes; if (p) { live--; free(p); } }
static const struct xddx_services services = {.alloc = allocate, .free = release};

int rk_ddx_libdrm(void)
{
#define REQUIRE(c) do { if (!(c)) return __LINE__; } while (0)
    memset(&instance, 0, sizeof(instance));
    instance.sv = &services;
    instance.state = XDDX_ACTIVE;
    instance.pci.vendor = 0x1002;
    xddx_current = &instance;
    REQUIRE(!ciuki_radeon_drm_begin(1001, 91));
    REQUIRE(ciuki_radeon_drm_begin(1001, 91) == -16);
    REQUIRE(drmOpen("other", "pci:0000:00:00.0") == -1);
    REQUIRE(drmOpen("radeon", "pci:0000:01:00.0") == -1);
    REQUIRE(!drmCheckModesettingSupported("pci:0000:00:00.0"));
    int fd = drmOpen("radeon", "pci:0000:00:00.0");
    REQUIRE(fd > 0 && drmIsMaster(fd) == 1);
    char *device_name = drmGetDeviceNameFromFd(fd);
    REQUIRE(device_name && !strcmp(device_name, "/dev/dri/card0"));
    drmFree(device_name);
    REQUIRE(ciuki_radeon_drm_end() == -16);
    drmVersionPtr version = drmGetVersion(fd);
    REQUIRE(version && version->version_major == 2 && !strcmp(version->name, "radeon"));
    drmFreeVersion(version);
    version = drmGetLibVersion(fd);
    REQUIRE(version && version->version_major == 1 && version->version_minor == 3 && !version->version_patchlevel);
    drmFreeVersion(version);
    drmModeResPtr modes = drmModeGetResources(fd);
    REQUIRE(modes && modes->count_crtcs == 2);
    drmModeFreeResources(modes);
    struct radeon_bo_manager *manager = radeon_bo_manager_gem_ctor(fd);
    REQUIRE(manager);
    struct radeon_bo *bo = radeon_bo_open(manager, 0, 8192, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    REQUIRE(bo && bo->handle && bo->size == 8192);
    uint32_t name = 0;
    REQUIRE(!radeon_gem_get_kernel_name(bo, &name) && name);
    struct radeon_bo *imported = radeon_bo_open(manager, name, 8192, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    REQUIRE(imported && imported->handle);
    REQUIRE(!radeon_bo_map(bo, 1) && bo->ptr);
    ((unsigned int *)bo->ptr)[0] = 0x31415926;
    REQUIRE(!radeon_bo_unmap(bo));
    REQUIRE(!radeon_bo_map(bo, 1) && ((unsigned int *)bo->ptr)[0] == 0x31415926);
    REQUIRE(!radeon_bo_unmap(bo));
    REQUIRE(drmClose(fd) == -1 && *xddx_errno_location() == 16);
    /* Both handles retain the same GEM storage independently. */
    radeon_bo_unref(imported);
    radeon_bo_unref(bo);
    radeon_bo_manager_gem_dtor(manager);
    struct radeon_cs_manager *csm = radeon_cs_manager_gem_ctor(fd);
    REQUIRE(csm);
    struct radeon_cs *cs = radeon_cs_create(csm, 1024);
    REQUIRE(cs && !radeon_cs_destroy(cs));
    radeon_cs_manager_gem_dtor(csm);
    drmEventContext events = {.version = 2};
    REQUIRE(drmHandleEvent(fd, &events) == -1 && *xddx_errno_location() == 11);
    delivered = 0;
    events.vblank_handler = event_handler;
    events.page_flip_handler = event_handler;
    REQUIRE(!rk_ddx_queue_event(DRM_EVENT_VBLANK));
    REQUIRE(!rk_ddx_queue_event(DRM_EVENT_FLIP_COMPLETE));
    REQUIRE(!drmHandleEvent(fd, &events) && delivered == 2);
    events.version = 3;
    events.page_flip_handler2 = flip_handler2;
    REQUIRE(!rk_ddx_queue_event(DRM_EVENT_FLIP_COMPLETE));
    REQUIRE(!drmHandleEvent(fd, &events) && delivered == 3);
    events.version = 4;
    events.sequence_handler = sequence_handler;
    REQUIRE(!rk_ddx_queue_event(DRM_EVENT_CRTC_SEQUENCE));
    REQUIRE(!drmHandleEvent(fd, &events) && delivered == 4);
    REQUIRE(!rk_ddx_queue_event(99));
    REQUIRE(!drmHandleEvent(fd, &events) && delivered == 4);
    REQUIRE(!rk_ddx_queue_event(DRM_EVENT_VBLANK | 0x80000000U));
    REQUIRE(drmHandleEvent(fd, &events) == -1 && *xddx_errno_location() == 22 && delivered == 4);
    REQUIRE(!drmDropMaster(fd) && !drmIsMaster(fd));
    REQUIRE(!drmSetMaster(fd) && drmIsMaster(fd) == 1);
    REQUIRE(!drmClose(fd) && !ciuki_radeon_drm_end());
    REQUIRE(!live);
    xddx_current = NULL;
    return 0;
#undef REQUIRE
}
