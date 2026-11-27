/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 3 (port plan P3): the hardware probe of the port
 * (i915_port.h i915_port_selftest), run by the owner's platform
 * (intel2d/i915_platform.c) by ordinary desktop/first-OPEN bring-up and
 * the optional hardware-check page.
 *
 * It is a client of the module's own device: one layer file (round 4:
 * linuxdrm_open/linuxdrm_ioctl/linuxdrm_close on the bound device, so
 * drm_open, drm_ioctl and the upstream handlers run as for any client) and
 * the upstream
 * ioctls libdrm_intel 2.4.33 issues for a blit (drm_intel_bo_alloc =
 * GEM_CREATE, drm_intel_bo_subdata = PWRITE, drm_intel_gem_bo_exec2 =
 * EXECBUFFER2 with one relocation, drm_intel_gem_bo_wait = GEM_WAIT,
 * drm_intel_bo_get_subdata = PREAD, GEM_CLOSE), so the probe goes through
 * the same Linux code, verifier (D5), window, page runs, publication proof,
 * ring and breadcrumb wait as a GL client. The batch is the 2D COLOR_BLT of
 * the Linux i830 command set (gt/intel_gpu_commands.h COLOR_BLT_CMD,
 * BLT_WRITE_RGBA), 16 pixels of 32 bpp at +0x100 of the target, with a
 * second batch overwriting half of them, both read back. User pointers are
 * kernel addresses (the probe's own buffers). */
#include "port.h"
#include <drm/drm.h>
#include <uapi/drm/i915_drm.h>

static int kread(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes)
{
    (void)ctx;
    memcpy(dst, (const void *)(uintptr_t)address, bytes);
    return 0;
}
static int kwrite(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes)
{
    (void)ctx;
    memcpy((void *)(uintptr_t)address, src, bytes);
    return 0;
}
static const struct linuxdrm_user kernel_user = { NULL, kread, kwrite };

static int ioc(struct linuxdrm_file *f, uint32_t cmd, void *arg)
{
    return linuxdrm_ioctl(f, cmd, arg, _IOC_SIZE(cmd), (linuxdrm_u64)(uintptr_t)arg, &kernel_user);
}
/* COLOR_BLT, 32 bpp, ROP PATCOPY, `pixels` pixels of one row at the
 * relocated address, then MI_BATCH_BUFFER_END and a qword pad. */
static unsigned batch(u32 *b, u32 pixels, u32 color)
{
    unsigned n = 0;
    b[n++] = (2u << 29) | (0x40u << 22) | (3u << 20) | 3u;
    b[n++] = (3u << 24) | (0xf0u << 16) | 64u;
    b[n++] = (1u << 16) | (pixels * 4u);
    b[n++] = 0;                                          /* relocated: target + 0x100 */
    b[n++] = color;
    b[n++] = 0x0au << 23;                                /* MI_BATCH_BUFFER_END */
    if (n & 1) b[n++] = 0;
    return n;
}
static int blit(struct linuxdrm_file *f, u32 target, u32 handle, u32 pixels, u32 color)
{
    u32 words[8];
    unsigned n = batch(words, pixels, color);
    struct drm_i915_gem_pwrite w = { .handle = handle, .size = n * 4u, .data_ptr = (uintptr_t)words };
    int e = ioc(f, DRM_IOCTL_I915_GEM_PWRITE, &w);
    if (e) return e;
    struct drm_i915_gem_relocation_entry reloc = {
        .target_handle = target, .delta = 0x100, .offset = 12, .presumed_offset = (u64)-1,
        .read_domains = I915_GEM_DOMAIN_RENDER, .write_domain = I915_GEM_DOMAIN_RENDER,
    };
    struct drm_i915_gem_exec_object2 objs[2] = {
        { .handle = target },
        { .handle = handle, .relocation_count = 1, .relocs_ptr = (uintptr_t)&reloc },
    };
    struct drm_i915_gem_execbuffer2 eb = {
        .buffers_ptr = (uintptr_t)objs, .buffer_count = 2, .batch_len = n * 4u, .flags = I915_EXEC_RENDER,
    };
    return ioc(f, DRM_IOCTL_I915_GEM_EXECBUFFER2_WR, &eb);
}

int i915_port_selftest(struct i915_port *p, uint32_t pid, uint32_t color)
{
    struct linuxdrm_file *f = NULL;
    if (!p || !p->ldev || p->abandoned) return -ENODEV;
    int e = linuxdrm_open(p->ldev, pid, 0, &f);
    if (e) return e;
    struct drm_i915_gem_create target = { .size = 4096 }, code = { .size = 4096 };
    e = ioc(f, DRM_IOCTL_I915_GEM_CREATE, &target);
    if (!e) e = ioc(f, DRM_IOCTL_I915_GEM_CREATE, &code);
    if (!e) e = blit(f, target.handle, code.handle, 16, color);
    if (!e) e = blit(f, target.handle, code.handle, 8, ~color);
    if (!e) {
        struct drm_i915_gem_wait wait = { .bo_handle = target.handle, .timeout_ns = 1000000000ll };
        e = ioc(f, DRM_IOCTL_I915_GEM_WAIT, &wait);
    }
    u32 got[18];
    if (!e) {
        struct drm_i915_gem_pread r = { .handle = target.handle, .offset = 0x100 - 4, .size = sizeof(got),
                                        .data_ptr = (uintptr_t)got };
        e = ioc(f, DRM_IOCTL_I915_GEM_PREAD, &r);
    }
    /* The object starts zeroed (shmem semantics, region.c): the dword
     * before and after the row stay zero, 8 pixels of the second fill, 8 of
     * the first. */
    if (!e) {
        if (got[0] || got[17]) e = -EIO; /* outside the target: containment fault */
        unsigned differences = 0;
        for (unsigned i = 0; i < 16; i++) differences += got[1 + i] != (i < 8 ? ~color : color);
        if (differences) ciuki_i915_log("[i915] probe colour differences=%u admission=unchanged\n", differences);
    }
    if (target.handle) { struct drm_gem_close c = { .handle = target.handle }; (void)ioc(f, DRM_IOCTL_GEM_CLOSE, &c); }
    if (code.handle) { struct drm_gem_close c = { .handle = code.handle }; (void)ioc(f, DRM_IOCTL_GEM_CLOSE, &c); }
    int c = linuxdrm_close(f);
    return e ? e : c;
}
