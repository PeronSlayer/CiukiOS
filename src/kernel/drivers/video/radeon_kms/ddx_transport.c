/* Native primary-file transport for libdrm/DDX. No chip programming.
 * SPDX-License-Identifier: MIT */
#include "include/ciuki_radeon_kms_ldrm.h"
#include "ddx_transport.h"
#include "ciuki_radeon_kms.h"
#include "linuxdrm.h"
#include <drm/drm.h>
#include <drm/radeon_drm.h>

#define DDX_FILES 8
#define DDX_MAPS 128
static struct {
    struct linuxdrm_file *file;
    int token;
    unsigned int generation;
} files[DDX_FILES];
static struct {
    struct linuxdrm_file *file;
    unsigned int handle;
    unsigned int lease;
    int closed;
    unsigned long long offset, bytes;
    struct linuxdrm_bo_view view;
} maps[DDX_MAPS];
static unsigned int serial, map_serial, current_generation;

static struct linuxdrm_file *file_of(int fd)
{
    for (unsigned int i = 0; i < DDX_FILES; i++)
        if (files[i].file && files[i].generation == current_generation && files[i].token == fd)
            return files[i].file;
    return NULL;
}
/* fx-r300 c22 (design 21.35): the layer file behind a transport fd of the
 * current generation (the server's own clients), for the 3D backend's
 * checks on a file (radeon_kms_handle_name, the authentication). */
struct linuxdrm_file *radeon_kms_ddx_layer_file(int fd) { return file_of(fd); }
static int copy_read(void *ctx, void *dst, linuxdrm_u64 address, unsigned int bytes)
{
    (void)ctx;
    if (!address || address > (unsigned long)-1 || bytes > (unsigned long)-1 - (unsigned long)address)
        return -14;
    memcpy(dst, (const void *)(unsigned long)address, bytes);
    return 0;
}
static int copy_write(void *ctx, linuxdrm_u64 address, const void *src, unsigned int bytes)
{
    (void)ctx;
    if (!address || address > (unsigned long)-1 || bytes > (unsigned long)-1 - (unsigned long)address)
        return -14;
    memcpy((void *)(unsigned long)address, src, bytes);
    return 0;
}

int radeon_kms_ddx_open(unsigned int pid, unsigned int generation)
{
    if (radeon_kms_front_accessing()) return -16;
    struct linuxdrm_device *dev = radeon_kms_layer_device();
    struct linuxdrm_stats stats;
    if (!dev || !generation) return -19;
    linuxdrm_get_stats(dev, &stats);
    if (stats.kms_policy != LINUXDRM_KMS_PROVIDER) return -13;
    if (current_generation && current_generation != generation) return -16;
    if (serial == 0x7fffffffU) return -28;
    for (unsigned int i = 0; i < DDX_FILES; i++) if (!files[i].file) {
        struct linuxdrm_file *file = NULL;
        int e = linuxdrm_open(dev, pid, 0, &file);
        if (e) return e;
        files[i].file = file;
        files[i].token = (int)++serial;
        files[i].generation = current_generation = generation;
        return files[i].token;
    }
    return -24;
}

int radeon_kms_ddx_close(int fd)
{
    struct linuxdrm_file *file = file_of(fd);
    if (!file) return -9;
    if (radeon_kms_front_accessing() || radeon_kms_front_file_busy(file)) return -16;
    for (unsigned int i = 0; i < DDX_MAPS; i++)
        if (maps[i].file == file && maps[i].view.pixels) return -16;
    int e = linuxdrm_close(file);
    if (e) return e;
    for (unsigned int i = 0; i < DDX_MAPS; i++)
        if (maps[i].file == file) memset(&maps[i], 0, sizeof(maps[i]));
    for (unsigned int i = 0; i < DDX_FILES; i++)
        if (files[i].file == file) memset(&files[i], 0, sizeof(files[i]));
    return 0;
}

int radeon_kms_ddx_ioctl(int fd, unsigned long command, void *argument)
{
    struct linuxdrm_file *file = file_of(fd);
    if (!file) return -9;
    if (radeon_kms_front_accessing()) return -16;
    if (command > 0xffffffffUL) return -22;
    unsigned int bytes = _IOC_SIZE(command), slot = DDX_MAPS;
    if (bytes && !argument) return -22;
    if (command == DRM_IOCTL_RADEON_GEM_MMAP) {
        const struct drm_radeon_gem_mmap *q = argument;
        if (q->offset || !q->size) return -22; /* only complete BO mappings, page-rounded storage */
        /* Reserve bookkeeping before a successful ioctl can publish an
         * offset. A cached record may be reused only while unmapped. */
        for (unsigned int i = 0; i < DDX_MAPS; i++) {
            if (maps[i].file == file && maps[i].handle == q->handle && !maps[i].closed) {
                if (maps[i].view.pixels && !maps[i].lease) return -16;
                if (!maps[i].view.pixels) { slot = i; break; }
            }
            if (!maps[i].file && slot == DDX_MAPS) slot = i;
        }
        if (slot == DDX_MAPS) return -28;
    }
    const struct linuxdrm_user user = {.read = copy_read, .write = copy_write};
    int e = linuxdrm_ioctl(file, (unsigned int)command, argument, bytes,
                         (unsigned long)argument, &user);
    if (!e && command == DRM_IOCTL_RADEON_GEM_MMAP) {
        const struct drm_radeon_gem_mmap *q = argument;
        maps[slot].file = file;
        maps[slot].handle = q->handle;
        maps[slot].offset = q->addr_ptr;
        maps[slot].bytes = q->size;
    }
    if (!e && command == DRM_IOCTL_GEM_CLOSE) {
        const struct drm_gem_close *q = argument;
        for (unsigned int i = 0; i < DDX_MAPS; i++)
            if (maps[i].file == file && maps[i].handle == q->handle) {
                if (maps[i].view.pixels) maps[i].closed = 1;
                else memset(&maps[i], 0, sizeof(maps[i]));
            }
    }
    return e;
}

int radeon_kms_ddx_master(int fd)
{
    struct linuxdrm_file *file = file_of(fd);
    return file ? linuxdrm_file_is_master(file) : -9;
}
int radeon_kms_ddx_read(int fd, void *buffer, unsigned int bytes)
{
    struct linuxdrm_file *file = file_of(fd);
    return file ? linuxdrm_read_events(file, buffer, bytes) : -9;
}
int radeon_kms_ddx_ready(int fd)
{
    struct linuxdrm_file *file = file_of(fd);
    return file ? linuxdrm_events_ready(file) : -9;
}
static void *map_view(int fd, unsigned int handle, unsigned long long offset, size_t bytes,
                      unsigned int *lease, int *error)
{
    struct linuxdrm_file *file = file_of(fd);
    if (!error) return NULL;
    *error = file ? -22 : -9;
    if (lease) *lease = 0;
    if (!file || !bytes) return NULL;
    if (radeon_kms_front_accessing()) { *error = -16; return NULL; }
    if (lease && map_serial == 0xffffffffU) { *error = -28; return NULL; }
    for (unsigned int i = 0; i < DDX_MAPS; i++) {
        if (maps[i].file != file || maps[i].offset != offset || maps[i].bytes != bytes || maps[i].closed) continue;
        if (lease && handle && maps[i].handle != handle) continue;
        if (maps[i].view.pixels) { if (lease) continue; *error = -16; return NULL; }
        int e = linuxdrm_bo_vmap(file, maps[i].handle, &maps[i].view);
        if (e) { *error = e; return NULL; }
        struct linuxdrm_device *dev = radeon_kms_layer_device();
        if (linuxdrm_quarantined(dev) || linuxdrm_owner_lost(dev)) {
            *error = -5; /* keep the view and file with the quarantined device */
            return NULL;
        }
        /* Unscoped munmap has no identity. Scoped BO releases use a
         * separate lease token and never select another view by address. */
        for (unsigned int j = 0; !lease && j < DDX_MAPS; j++) if (j != i && maps[j].view.pixels &&
                maps[j].view.pixels == maps[i].view.pixels) {
            linuxdrm_bo_vunmap(file, &maps[i].view);
            *error = -16;
            return NULL;
        }
        /* GEM storage is rounded to pages; libdrm retains its requested
         * subpage object size. Require exactly the same page extent,
         * retaining the original length for unmap identity below. */
        if (!maps[i].view.pixels || bytes > maps[i].view.bytes || maps[i].view.bytes - bytes >= 4096) {
            linuxdrm_bo_vunmap(file, &maps[i].view);
            *error = -22;
            return NULL;
        }
        if (lease) *lease = maps[i].lease = ++map_serial;
        *error = 0;
        return (void *)maps[i].view.pixels;
    }
    return NULL;
}
void *radeon_kms_ddx_map(int fd, unsigned long long offset, size_t bytes, int *error)
{ return map_view(fd, 0, offset, bytes, NULL, error); }
void *radeon_kms_ddx_map_bo(int fd, unsigned int handle, unsigned long long offset, size_t bytes,
                          unsigned int *lease, int *error)
{
    if (!lease) { if (error) *error = -22; return NULL; }
    return map_view(fd, handle, offset, bytes, lease, error);
}
static int unmap_view(unsigned int index)
{
    if (radeon_kms_front_accessing()) return -16;
    struct linuxdrm_device *dev = radeon_kms_layer_device();
    if (!dev || linuxdrm_quarantined(dev)) return -5;
    linuxdrm_bo_vunmap(maps[index].file, &maps[index].view);
    if (linuxdrm_quarantined(dev)) return -5;
    maps[index].lease = 0;
    if (maps[index].closed) memset(&maps[index], 0, sizeof(maps[index]));
    return 0;
}
int radeon_kms_ddx_unmap(void *address, size_t bytes)
{
    if (!address || !bytes) return -22;
    for (unsigned int i = 0; i < DDX_MAPS; i++) {
        if (maps[i].lease || maps[i].view.pixels != address || maps[i].bytes != bytes) continue;
        return unmap_view(i);
    }
    return -22;
}
int radeon_kms_ddx_unmap_bo(unsigned int lease, void *address, size_t bytes)
{
    if (!lease || !address || !bytes) return -22;
    for (unsigned int i = 0; i < DDX_MAPS; i++)
        if (maps[i].lease == lease && maps[i].view.pixels == address && maps[i].bytes == bytes)
            return unmap_view(i);
    return -22;
}
int radeon_kms_ddx_end(unsigned int generation)
{
    if (!generation || generation != current_generation) return -22;
    for (unsigned int i = 0; i < DDX_FILES; i++) if (files[i].file) return -16;
    current_generation = 0;
    return 0;
}

int radeon_kms_ddx_front_acquire(int fd, unsigned int fb, unsigned int crtc,
                                struct radeon_kms_front *out)
{
    struct linuxdrm_file *file = file_of(fd);
    return file ? radeon_kms_front_acquire_file(file, fb, crtc, out) : -9;
}
int radeon_kms_ddx_front_access(int fd, const struct radeon_kms_front *info,
                               radeon_kms_front_access_fn fn, void *ctx)
{
    struct linuxdrm_file *file = file_of(fd);
    return file ? radeon_kms_front_access_file(file, info, fn, ctx) : -9;
}
int radeon_kms_ddx_front_release(int fd, const struct radeon_kms_front *info)
{
    struct linuxdrm_file *file = file_of(fd);
    return file ? radeon_kms_front_release_file(file, info) : -9;
}
