/* SPDX-License-Identifier: GPL-2.0-only
 * Native descriptors alias one trusted file on the retained v3.3 device.
 * No PCI bind, Linux-record cast or independent resource acquisition. */
#include <stdbool.h>
#include <string.h>
#include "ddx_vieux.h"
static int open_file(void *ctx, const char *name, const char *busid, void **out)
{
    struct nv2d_vieux_drm *d = ctx;
    if (!out) return -22;
    *out = NULL;
    if (!d || !d->device || d->failed || (name && strcmp(name, "nouveau")) ||
        (busid && strcmp(busid, d->busid))) return -19;
    if (d->references == UINT32_MAX) return -75;
    int ret = d->file ? 0 : nv_mesa_display_open(d->device, 1, &d->file);
    if (ret) return ret;
    d->references++;
    *out = d;
    return 0;
}
static int close_file(void *ctx, void *file)
{
    struct nv2d_vieux_drm *d = ctx;
    if (!d || file != d || !d->references) return -22;
    if (d->references > 1) { d->references--; return 0; }
    if (d->mappings) return -16;
    int ret = nv_mesa_display_close(d->file);
    if (ret) return ret;
    d->file = NULL; d->references = 0;
    return 0;
}
static int ioctl_file(void *ctx, void *file, uint32_t cmd, void *arg, uint32_t bytes)
{
    struct nv2d_vieux_drm *d = ctx;
    if (!d || file != d || !d->references) return -22;
    if (d->failed) return -5;
    int ret = nv_mesa_display_ioctl(d->file, cmd, arg, bytes);
    /* Upstream libdrm's void flush can discard errors. Preserve them at
     * the owner's synchronous drawing boundary, as the NV61 transport. */
    /* v3.3 drm.h: MODE_CURSOR nr 0xa3. Its DDX callbacks are void too. */
    unsigned nr = cmd & 0xff;
    if (ret == -5 || ret == -110 || ((nr == 0x81 || nr == 0xa3) && ret && ret != -4 && ret != -11)) d->failed = true;
    return ret;
}
static int map_file(void *ctx, void *file, uint64_t offset, size_t bytes, void **address, void **lease)
{
    struct nv2d_vieux_drm *d = ctx;
    if (!address || !lease) return -22;
    *address = NULL; *lease = NULL;
    if (!d || file != d || !d->references || d->failed) return -5;
    struct nv_mesa_display_map *map = NULL;
    int ret = nv_mesa_display_map(d->file, offset, bytes, address, &map);
    if (!ret) { d->mappings++; *lease = map; }
    if (ret == -5 || ret == -110) d->failed = true;
    return ret;
}
static int unmap_file(void *ctx, void *lease)
{
    struct nv2d_vieux_drm *d = ctx;
    if (!d || !lease || !d->mappings) return -22;
    int ret = nv_mesa_display_unmap(lease);
    if (!ret) d->mappings--;
    else if (ret == -5 || ret == -110) d->failed = true;
    return ret;
}
static long read_file(void *ctx, void *file, void *buffer, size_t bytes)
{
    struct nv2d_vieux_drm *d = ctx;
    if (!d || file != d || !d->references) return -22;
    return nv_mesa_display_read(d->file, buffer, bytes);
}
const struct xddx_drm_ops nv2d_vieux_drm_ops = {
    .open = open_file, .close = close_file, .ioctl = ioctl_file,
    .map = map_file, .unmap = unmap_file, .read = read_file,
};
