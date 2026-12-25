/* Original libdrm 2.4.110 legacy routines on a checked ioctl transport.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "xddx_drm_legacy.h"

static int native_errno, first_count, second_count, second_error, lock_error;
static unsigned calls, live, ordinal, fail_at, marks, unmaps;
static int fail_unmap_at;
static int unmap_error;
static int ioctl_error;
static unsigned char drawable_data[16];
static int freed_indices[] = {7, 8};
static unsigned long expected_command;
static drm_lock_t captured_lock;
static unsigned char pixels[8192];
int *xddx_errno_location(void) { return &native_errno; }
void *drmMalloc(int bytes)
{
    assert(bytes > 0);
    if (++ordinal == fail_at) return NULL;
    void *p = calloc(1, bytes);
    assert(p); live++; return p;
}
void drmFree(void *p) { if (p) { assert(live); live--; free(p); } }
void *xddx_mmap(void *address, size_t bytes, int prot, int flags, int fd, int64_t offset)
{
    assert(!address && bytes == 8192 && prot == 3 && flags == 1 && fd == 32 && offset == 4096);
    return pixels;
}
int xddx_munmap(void *address, size_t bytes)
{
    assert((address == pixels || address == pixels + 4096) && bytes == 4096);
    unmaps++;
    if (unmap_error && (!fail_unmap_at || unmaps == (unsigned)fail_unmap_at)) {
        native_errno = unmap_error; return -1;
    }
    return 0;
}
int drmIoctl(int fd, unsigned long command, void *argument)
{
    assert(fd == 32 && (command == expected_command ||
           (expected_command == DRM_IOCTL_INFO_BUFS && command == DRM_IOCTL_MARK_BUFS)));
    calls++;
    if (ioctl_error) { native_errno = ioctl_error; return -1; }
    if (command == DRM_IOCTL_INFO_BUFS) {
        drm_buf_info_t *info = argument;
        int capacity = info->count;
        info->count = info->list ? second_count : first_count;
        if (info->list) {
            if (second_error) { native_errno = second_error; return -1; }
            for (int i = 0; i < capacity && i < info->count; i++)
                info->list[i] = (drm_buf_desc_t){.count = 8, .size = 4096, .low_mark = 2, .high_mark = 6};
        }
    } else if (command == DRM_IOCTL_MAP_BUFS) {
        drm_buf_map_t *map = argument;
        int capacity = map->count;
        map->count = map->list ? second_count : first_count;
        if (map->list) {
            if (second_error) { native_errno = second_error; return -1; }
            for (int i = 0; i < capacity && i < map->count; i++)
                map->list[i] = (drm_buf_pub_t){.idx = i + 7, .total = 4096, .address = pixels + i * 4096};
        }
    } else if (command == DRM_IOCTL_RES_CTX) {
        drm_ctx_res_t *res = argument;
        int capacity = res->count;
        res->count = res->contexts ? second_count : first_count;
        if (res->contexts) {
            if (second_error) { native_errno = second_error; return -1; }
            for (int i = 0; i < capacity && i < res->count; i++) res->contexts[i].handle = 40 + i;
        }
    } else if (command == DRM_IOCTL_LOCK || command == DRM_IOCTL_FINISH || command == DRM_IOCTL_UNLOCK) {
        captured_lock = *(drm_lock_t *)argument;
        if (lock_error) { native_errno = lock_error; return -1; }
    } else if (command == DRM_IOCTL_ADD_CTX) {
        ((drm_ctx_t *)argument)->handle = 73;
    } else if (command == DRM_IOCTL_GET_CTX) {
        assert(((drm_ctx_t *)argument)->handle == 73);
        ((drm_ctx_t *)argument)->flags = _DRM_CONTEXT_PRESERVED | _DRM_CONTEXT_2DONLY;
    } else if (command == DRM_IOCTL_MARK_BUFS) {
        drm_buf_desc_t *d = argument;
        assert(d->count == 8 && d->low_mark == 2 && d->high_mark == 6); marks++;
    } else if (command == DRM_IOCTL_ADD_DRAW) {
        assert(!((drm_draw_t *)argument)->handle);
        ((drm_draw_t *)argument)->handle = 91;
    } else if (command == DRM_IOCTL_RM_DRAW) {
        assert(((drm_draw_t *)argument)->handle == 91);
    } else if (command == DRM_IOCTL_UPDATE_DRAW) {
        drm_update_draw_t *draw = argument;
        assert(draw->handle == 91 && draw->type == DRM_DRAWABLE_CLIPRECTS && draw->num == 2 &&
               draw->data == (uintptr_t)drawable_data);
    } else if (command == DRM_IOCTL_SET_SAREA_CTX || command == DRM_IOCTL_GET_SAREA_CTX) {
        drm_ctx_priv_map_t *map = argument;
        assert(map->ctx_id == 73);
        if (command == DRM_IOCTL_SET_SAREA_CTX) assert(map->handle == (void *)0x1234000);
        else map->handle = (void *)0x1234000;
    } else if (command == DRM_IOCTL_GET_MAP) {
        drm_map_t *map = argument; assert(map->offset == 4);
        *map = (drm_map_t){.offset = 0x9000, .size = 8192, .type = _DRM_SHM,
                          .flags = _DRM_CONTAINS_LOCK, .handle = (void *)0x1234000, .mtrr = 3};
    } else if (command == DRM_IOCTL_GET_CLIENT) {
        drm_client_t *client = argument; assert(client->idx == 4);
        *client = (drm_client_t){.auth = 1, .pid = 25, .uid = 26, .magic = 27, .iocs = 28};
    } else if (command == DRM_IOCTL_AGP_INFO) {
        *(drm_agp_info_t *)argument = (drm_agp_info_t){.agp_version_major = 3, .agp_version_minor = 5,
            .mode = 7, .aperture_base = 0xa0000000, .aperture_size = 64ul << 20,
            .memory_allowed = 32ul << 20, .memory_used = 8ul << 20, .id_vendor = 0x8086, .id_device = 0x7120};
    } else if (command == DRM_IOCTL_SET_UNIQUE) {
        drm_unique_t *unique = argument;
        assert(unique->unique_len == strlen("pci:0000:00:02.0") && !strcmp(unique->unique, "pci:0000:00:02.0"));
    } else if (command == DRM_IOCTL_RM_MAP) {
        assert(((drm_map_t *)argument)->handle == (void *)0x1234000);
    } else if (command == DRM_IOCTL_FREE_BUFS) {
        drm_buf_free_t *buffers = argument;
        assert(buffers->count == 2 && buffers->list == freed_indices);
    } else {
        assert(command == DRM_IOCTL_MOD_CTX || command == DRM_IOCTL_SWITCH_CTX || command == DRM_IOCTL_RM_CTX);
        assert(((drm_ctx_t *)argument)->handle == 73);
    }
    return 0;
}
static void reset(unsigned long command)
{
    assert(!live);
    expected_command = command; first_count = second_count = 2;
    calls = ordinal = fail_at = 0; second_error = ioctl_error = lock_error = 0;
}
static void buffer_info(void)
{
    reset(DRM_IOCTL_INFO_BUFS);
    drmBufInfoPtr info = drmGetBufInfo(32);
    assert(info && info->count == 2 && info->list[1].size == 4096 && info->list[0].high_mark == 6);
    drmFree(info->list); drmFree(info);
    for (unsigned n = 1; n <= 3; n++) {
        reset(DRM_IOCTL_INFO_BUFS); fail_at = n;
        assert(!drmGetBufInfo(32) && !live);
    }
    const int invalid[] = {-1, 0, 0x7fffffff};
    for (unsigned n = 0; n < sizeof(invalid)/sizeof(*invalid); n++) {
        reset(DRM_IOCTL_INFO_BUFS); first_count = invalid[n];
        assert(!drmGetBufInfo(32) && calls == 1 && !ordinal);
    }
    reset(DRM_IOCTL_INFO_BUFS); second_count = 3; assert(!drmGetBufInfo(32) && !live);
    reset(DRM_IOCTL_INFO_BUFS); second_count = -1; assert(!drmGetBufInfo(32) && !live);
    reset(DRM_IOCTL_INFO_BUFS); second_error = EIO; assert(!drmGetBufInfo(32) && !live);
    reset(DRM_IOCTL_INFO_BUFS); second_count = 1;
    info = drmGetBufInfo(32); assert(info && info->count == 1); drmFree(info->list); drmFree(info);
}
static void buffer_maps(void)
{
    reset(DRM_IOCTL_MAP_BUFS);
    drmBufMapPtr map = drmMapBufs(32);
    assert(map && map->count == 2 && map->list[1].idx == 8 && map->list[0].address == pixels);
    unmaps = 0; unmap_error = EBUSY;
    assert(drmUnmapBufs(map) == -EBUSY && unmaps == 1 && live == 2 && map->list[0].address == pixels);
    unmap_error = 0; assert(!drmUnmapBufs(map) && unmaps == 3 && !live);
    for (unsigned n = 1; n <= 3; n++) {
        reset(DRM_IOCTL_MAP_BUFS); fail_at = n; assert(!drmMapBufs(32) && !live);
    }
    const int invalid[] = {-1, 0, 0x7fffffff};
    for (unsigned n = 0; n < sizeof(invalid)/sizeof(*invalid); n++) {
        reset(DRM_IOCTL_MAP_BUFS); first_count = invalid[n];
        assert(!drmMapBufs(32) && calls == 1 && !ordinal);
    }
    reset(DRM_IOCTL_MAP_BUFS); second_count = 3; assert(!drmMapBufs(32) && !live);
    reset(DRM_IOCTL_MAP_BUFS); second_count = -1; assert(!drmMapBufs(32) && !live);
    reset(DRM_IOCTL_MAP_BUFS); second_error = EIO; assert(!drmMapBufs(32) && !live);
    reset(DRM_IOCTL_MAP_BUFS); map = drmMapBufs(32); assert(map);
    unmaps = 0; fail_unmap_at = 2; unmap_error = EBUSY;
    assert(drmUnmapBufs(map) == -EBUSY && unmaps == 2 && !map->list[0].address && map->list[1].address);
    unmap_error = 0; fail_unmap_at = 0;
    assert(!drmUnmapBufs(map) && unmaps == 3 && !live);
    assert(drmUnmapBufs(NULL) == -EINVAL);
    void *address = NULL; assert(!drmMap(32, 4096, 4097, &address) && address == pixels);
    assert(drmMap(32, 0, (drmSize)-1, &address) == -EINVAL);
}
static void watermarks(void)
{
    reset(DRM_IOCTL_INFO_BUFS); marks = 0;
    assert(!drmMarkBufs(32, 0.25, 0.75) && marks == 2 && !live);
    for (unsigned n = 0; n < 3; n++) {
        reset(DRM_IOCTL_INFO_BUFS); first_count = n == 0 ? -1 : n == 1 ? 0 : 0x7fffffff;
        assert(drmMarkBufs(32, 0.25, 0.75) == -EINVAL && !ordinal);
    }
    reset(DRM_IOCTL_INFO_BUFS); second_count = 3;
    assert(drmMarkBufs(32, 0.25, 0.75) == -EINVAL && !live);
    reset(DRM_IOCTL_INFO_BUFS); second_error = EIO;
    assert(drmMarkBufs(32, 0.25, 0.75) == -EIO && !live);
    reset(DRM_IOCTL_INFO_BUFS); fail_at = 1;
    assert(drmMarkBufs(32, 0.25, 0.75) == -ENOMEM && !live);
    reset(DRM_IOCTL_INFO_BUFS);
    assert(drmMarkBufs(32, NAN, 0.75) == -EINVAL && !calls);
    assert(drmMarkBufs(32, 0.25, INFINITY) == -EINVAL && !calls);
}
static void context_lists(void)
{
    reset(DRM_IOCTL_RES_CTX);
    int count = 99; drm_context_t *list = drmGetReservedContextList(32, &count);
    assert(list && count == 2 && list[0] == 40 && list[1] == 41); drmFreeReservedContextList(list);
    for (unsigned n = 1; n <= 2; n++) {
        reset(DRM_IOCTL_RES_CTX); fail_at = n; count = 99;
        assert(!drmGetReservedContextList(32, &count) && count == 0 && !live);
    }
    const int invalid[] = {-1, 0, 0x7fffffff};
    for (unsigned n = 0; n < sizeof(invalid)/sizeof(*invalid); n++) {
        reset(DRM_IOCTL_RES_CTX); first_count = invalid[n]; count = 99;
        assert(!drmGetReservedContextList(32, &count) && !count && calls == 1 && !ordinal);
    }
    reset(DRM_IOCTL_RES_CTX); second_count = 3; assert(!drmGetReservedContextList(32, &count) && !live);
    reset(DRM_IOCTL_RES_CTX); second_count = -1; assert(!drmGetReservedContextList(32, &count) && !live);
    reset(DRM_IOCTL_RES_CTX); second_error = EIO; assert(!drmGetReservedContextList(32, &count) && !live);
    reset(DRM_IOCTL_RES_CTX); assert(!drmGetReservedContextList(32, NULL) && !calls);
    reset(DRM_IOCTL_ADD_CTX); drm_context_t context;
    assert(!drmCreateContext(32, &context) && context == 73);
    reset(DRM_IOCTL_GET_CTX); drm_context_tFlags flags;
    assert(!drmGetContextFlags(32, context, &flags) && flags == (DRM_CONTEXT_PRESERVED | DRM_CONTEXT_2DONLY));
    reset(DRM_IOCTL_MOD_CTX); assert(!drmSetContextFlags(32, context, flags));
    reset(DRM_IOCTL_SWITCH_CTX); assert(!drmSwitchToContext(32, context));
    reset(DRM_IOCTL_RM_CTX); assert(!drmDestroyContext(32, context));
}
static void locks(void)
{
    reset(DRM_IOCTL_LOCK);
    assert(!drmGetLock(32, 73, DRM_LOCK_READY | DRM_LOCK_QUIESCENT | DRM_LOCK_FLUSH | DRM_HALT_ALL_QUEUES));
    assert(calls == 1 && captured_lock.context == 73);
    assert(captured_lock.flags == (_DRM_LOCK_READY | _DRM_LOCK_QUIESCENT | _DRM_LOCK_FLUSH | _DRM_HALT_ALL_QUEUES));
    lock_error = ETIMEDOUT; calls = 0;
    assert(drmGetLock(32, 73, 0) == -ETIMEDOUT && calls == 1);
    reset(DRM_IOCTL_FINISH);
    assert(!drmFinish(32, 73, DRM_LOCK_QUIESCENT | DRM_LOCK_FLUSH_ALL | DRM_HALT_CUR_QUEUES));
    assert(captured_lock.context == 73 && captured_lock.flags ==
           (_DRM_LOCK_QUIESCENT | _DRM_LOCK_FLUSH_ALL | _DRM_HALT_CUR_QUEUES));
    reset(DRM_IOCTL_UNLOCK); assert(!drmUnlock(32, 73) && captured_lock.context == 73 && !captured_lock.flags);
}
static void queries(void)
{
    drm_drawable_t drawable;
    reset(DRM_IOCTL_ADD_DRAW); assert(!drmCreateDrawable(32, &drawable) && drawable == 91);
    reset(DRM_IOCTL_UPDATE_DRAW); assert(!drmUpdateDrawableInfo(32, drawable, DRM_DRAWABLE_CLIPRECTS, 2, drawable_data));
    reset(DRM_IOCTL_RM_DRAW); assert(!drmDestroyDrawable(32, drawable));
    reset(DRM_IOCTL_SET_SAREA_CTX); assert(!drmAddContextPrivateMapping(32, 73, 0x1234000));
    drm_handle_t handle;
    reset(DRM_IOCTL_GET_SAREA_CTX); assert(!drmGetContextPrivateMapping(32, 73, &handle) && handle == 0x1234000);
    drm_handle_t offset; drmSize size; drmMapType type; drmMapFlags flags; int mtrr;
    reset(DRM_IOCTL_GET_MAP); assert(!drmGetMap(32, 4, &offset, &size, &type, &flags, &handle, &mtrr));
    assert(offset == 0x9000 && size == 8192 && type == DRM_SHM && flags == DRM_CONTAINS_LOCK &&
           handle == 0x1234000 && mtrr == 3);
    int auth, pid, uid; unsigned long magic, iocs;
    reset(DRM_IOCTL_GET_CLIENT); assert(!drmGetClient(32, 4, &auth, &pid, &uid, &magic, &iocs));
    assert(auth == 1 && pid == 25 && uid == 26 && magic == 27 && iocs == 28);
    reset(DRM_IOCTL_AGP_INFO);
    assert(drmAgpVersionMajor(32) == 3 && drmAgpVersionMinor(32) == 5 && drmAgpGetMode(32) == 7);
    assert(drmAgpBase(32) == 0xa0000000 && drmAgpSize(32) == (64ul << 20));
    assert(drmAgpMemoryUsed(32) == (8ul << 20) && drmAgpMemoryAvail(32) == (32ul << 20));
    assert(drmAgpVendorId(32) == 0x8086 && drmAgpDeviceId(32) == 0x7120);
    ioctl_error = EIO;
    assert(drmAgpVersionMajor(32) == -EIO && drmAgpVersionMinor(32) == -EIO && !drmAgpSize(32));
    reset(DRM_IOCTL_ADD_CTX); ioctl_error = EIO; drm_context_t context = 99;
    assert(drmCreateContext(32, &context) == -EIO && context == 99);
    reset(DRM_IOCTL_SET_UNIQUE); assert(!drmSetBusid(32, "pci:0000:00:02.0"));
    reset(DRM_IOCTL_RM_MAP); assert(!drmRmMap(32, 0x1234000));
    reset(DRM_IOCTL_FREE_BUFS); assert(!drmFreeBufs(32, 2, freed_indices));
}
int main(void)
{
    buffer_info(); buffer_maps(); context_lists(); watermarks(); locks(); queries(); assert(!live);
    puts("PASS original legacy libdrm: context/flags/lock wire, two-pass lists/count changes, allocation ordinals, retained failed unmap and map bounds");
    return 0;
}
