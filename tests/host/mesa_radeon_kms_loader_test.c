/* SPDX-License-Identifier: MIT
 * Real classic Mesa DRI2 contexts over a scripted GEM process transport.
 * This checks the loader and BO/CS protocol, not GPU pixels. */
#include "ciuki_mesa.h"
#include "drivers/radeon/kms.h"
#include "../../sdk/gallium/cg_drm.h"
#include <xf86drm.h>
#include <radeon_drm.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef NDEBUG
#include <assert.h>

static struct {
    unsigned device, next, name, server_name, pitch, presents, imports, cs, maps, unmaps, queries;
    unsigned stale, refuse_unmap, creates, closes, vblank, ioctls;
    unsigned width, height, fail_create, fail_import;
    int present_error, buffers_error;
    struct { unsigned handle, name, tiling, pitch; size_t bytes; void *data; } bo[1024];
} k;
static unsigned find(unsigned handle)
{
    for (unsigned i = 1; i < 1024; i++) if (k.bo[i].handle == handle) return i;
    assert(!"unknown handle"); return 0;
}
static unsigned new_bo(size_t bytes, unsigned name)
{
    unsigned i = ++k.next;
    assert(i < 1024 && bytes && bytes < 16u * 1024u * 1024u);
    k.bo[i].handle = i; k.bo[i].name = name; k.bo[i].bytes = bytes;
    k.bo[i].data = calloc(1, bytes); assert(k.bo[i].data);
    k.creates++; return i;
}
static int transport(void *opaque, unsigned request, void *data, size_t bytes)
{
    assert(opaque == &k && bytes == CG_DRM_IOC_SIZE(request));
    k.ioctls++;
    switch (request & 255u) {
    case DRM_COMMAND_BASE + DRM_RADEON_INFO: {
        struct drm_radeon_info *q = data;
        assert(q->request == RADEON_INFO_DEVICE_ID);
        *(uint32_t *)(uintptr_t)q->value = k.device; return 0;
    }
    case DRM_COMMAND_BASE + DRM_RADEON_GEM_INFO: {
        struct drm_radeon_gem_info *q = data;
        q->gart_size = q->vram_size = q->vram_visible = 64u * 1024u * 1024u; return 0;
    }
    case DRM_COMMAND_BASE + DRM_RADEON_GEM_CREATE: {
        struct drm_radeon_gem_create *q = data;
        if (k.fail_create) { k.fail_create--; return -ENOMEM; }
        q->handle = new_bo((size_t)q->size, 0); return 0;
    }
    case DRM_COMMAND_BASE + DRM_RADEON_GEM_MMAP: {
        struct drm_radeon_gem_mmap *q = data;
        unsigned i = find(q->handle); q->addr_ptr = (uint64_t)i << 24; return 0;
    }
    case DRM_COMMAND_BASE + DRM_RADEON_GEM_WAIT_IDLE:
    case DRM_COMMAND_BASE + DRM_RADEON_GEM_SET_DOMAIN:
    case DRM_COMMAND_BASE + DRM_RADEON_GEM_BUSY:
    case DRM_COMMAND_BASE + DRM_RADEON_GEM_OP:
        return 0;
    case DRM_COMMAND_BASE + DRM_RADEON_GEM_GET_TILING: {
        struct drm_radeon_gem_get_tiling *q = data;
        unsigned i = find(q->handle);
        q->tiling_flags = k.bo[i].tiling; q->pitch = k.bo[i].pitch; return 0;
    }
    case DRM_COMMAND_BASE + DRM_RADEON_GEM_SET_TILING: {
        struct drm_radeon_gem_set_tiling *q = data;
        unsigned i = find(q->handle);
        assert(q->pitch && !(q->pitch & 255u));
        k.bo[i].tiling = q->tiling_flags; k.bo[i].pitch = q->pitch; return 0;
    }
    case DRM_COMMAND_BASE + DRM_RADEON_CS: {
        struct drm_radeon_cs *q = data;
        assert(q->num_chunks >= 2 && q->chunks); k.cs++; return 0;
    }
    case DRM_IOCTL_WAIT_VBLANK & 255u: {
        drmVBlank *q = data;
        unsigned sequence = q->request.sequence;
        if (q->request.type & DRM_VBLANK_RELATIVE) sequence += k.vblank;
        if (sequence > k.vblank) k.vblank = sequence;
        q->reply.sequence = k.vblank; q->reply.type = DRM_VBLANK_ABSOLUTE;
        q->reply.tval_sec = 1; q->reply.tval_usec = 0; return 0;
    }
    case DRM_IOCTL_GEM_CLOSE & 255u: { /* GEM_CLOSE keeps the model's backing until the end,
                   like an mmap reference after handle close. */
        struct drm_gem_close *q = data;
        (void)find(q->handle); k.closes++; return 0;
    }
    case DRM_IOCTL_GEM_FLINK & 255u: {
        struct drm_gem_flink *q = data;
        unsigned i = find(q->handle);
        if (!k.bo[i].name) k.bo[i].name = ++k.name;
        q->name = k.bo[i].name; return 0;
    }
    case DRM_IOCTL_GEM_OPEN & 255u: {
        struct drm_gem_open *q = data;
        if (k.fail_import) { k.fail_import--; return -ENOMEM; }
        for (unsigned i = 1; i <= k.next; i++) if (q->name == k.bo[i].name) {
            q->handle = i; q->size = k.bo[i].bytes; k.imports++; return 0;
        }
        return -ENOENT;
    }
    default: break;
    }
    if (request == CG_DRM_IOCTL_MAP) {
        struct cg_drm_map *q = data;
        unsigned i = find((unsigned)(q->offset >> 24));
        assert(q->bytes <= k.bo[i].bytes);
        q->address = (uintptr_t)k.bo[i].data; k.maps++; return 0;
    }
    if (request == CG_DRM_IOCTL_UNMAP) {
        if (k.refuse_unmap) return -EBUSY;
        k.unmaps++; return 0;
    }
    if (request == CG_DRM_IOCTL_PRESENT) {
        struct cg_drm_present *q = data;
        unsigned i = find(q->handle);
        assert(q->width == k.width && q->height == k.height && !q->offset && q->pitch == k.pitch);
        k.presents++;
        if (k.present_error) { int e = k.present_error; k.present_error = 0; return e; }
        if (k.stale) { k.stale = 0; return -116; }
        assert(k.bo[i].name == k.server_name); return 0;
    }
    fprintf(stderr, "unknown loader request %#x\n", request); abort();
}
static int buffers(void *opaque, uint32_t w, uint32_t h, uint32_t *front, uint32_t *back, uint32_t *pitch)
{
    assert(opaque == &k && w && h);
    k.queries++;
    if (k.buffers_error) return k.buffers_error;
    k.width = w; k.height = h; k.pitch = (w * 4 + 255) & ~255u;
    k.server_name = ++k.name;
    (void)new_bo(k.pitch * h, k.server_name);
    *front = 0; *back = k.server_name; *pitch = k.pitch; return 0;
}
#ifndef RADEON_KMS_LOADER_TRANSPORT_ONLY
static int forbidden_transport(void *opaque, unsigned request, void *data, size_t bytes)
{
    (void)opaque; (void)request; (void)data; (void)bytes;
    assert(!"capability context attempted a device operation"); return -EACCES;
}
static void capability(unsigned device, unsigned bits, int double_buffer, unsigned depth)
{
    struct cm_display d = {.driver = CM_RADEON_KMS_DRIVER_ID, .chipset = device, .width = 64, .height = 32,
        .color_bits = bits, .depth_bits = depth, .double_buffer = double_buffer,
        .read_only = 1, .ioctl = forbidden_transport};
    struct cm_context *c = cm_create(&d, NULL); assert(c && cm_make_current(c));
    const unsigned char *(*get_string)(unsigned) = cm_get_proc("glGetString");
    void (*get_integer)(unsigned, int *) = cm_get_proc("glGetIntegerv");
    void (*flush)(void) = cm_get_proc("glFlush");
    void (*finish)(void) = cm_get_proc("glFinish");
    unsigned (*get_error)(void) = cm_get_proc("glGetError");
    int size = 0;
    assert(get_string && get_integer && flush && finish && get_error);
    assert(strstr((const char *)get_string(0x1f01), "R100") ||
           strstr((const char *)get_string(0x1f01), "R200"));
    assert(get_string(0x1f02) && get_string(0x1f03));
    get_integer(0x0d33, &size); assert(size >= 1024);
    flush(); finish(); assert(!cm_finish(c) && !get_error());
    assert(cm_swap(c) == -EACCES && !cm_swap_control(c));
    struct cm_context *shared = cm_create(&d, c); assert(shared && cm_share(shared, c));
    assert(cm_make_current(c)); cm_destroy(shared);
    assert(cm_make_current(NULL) && cm_make_current(c));
    flush(); finish(); assert(!get_error());
    cm_destroy(c);
    puts("classic KMS: real capability context/query/flush/finish/share/rebind, no device operation PASS");
}
static void run(unsigned device, unsigned bits, int double_buffer, unsigned depth)
{
    memset(&k, 0, sizeof(k)); k.device = device; k.name = 100; k.server_name = 99; k.pitch = 64 * bits / 8;
    k.width = 64; k.height = 32;
    (void)new_bo(k.pitch * 32, k.server_name);
    struct cm_display d = {.driver = CM_RADEON_KMS_DRIVER_ID, .chipset = device, .width = 64, .height = 32,
        .color_bits = bits, .depth_bits = depth, .double_buffer = double_buffer,
        .back = k.server_name, .color_pitch = k.pitch, .opaque = &k, .ioctl = transport, .buffers = buffers};
    struct cm_context *c = cm_create(&d, NULL); assert(c && cm_make_current(c));
    struct cm_display query = d; query.read_only = 1; query.back = 0;
    unsigned ioctls = k.ioctls;
    struct cm_context *probe = cm_create(&query, NULL); assert(probe && k.ioctls == ioctls);
    assert(!cm_create(&query, c) && k.ioctls == ioctls); /* separate screen/authority */
    assert(cm_make_current(c));
    if (double_buffer) {
        assert(cm_swap_control(c) && !cm_set_swap_interval(c, 1));
        unsigned sequence = k.vblank;
        assert(!cm_wait_swap(c) && k.vblank == sequence + 1);
        assert(!cm_set_swap_interval(c, 0));
    } else assert(!cm_swap_control(c));
    cm_destroy(probe); /* must not unbind the live rendering context */
    void (*clear_color)(float, float, float, float) = cm_get_proc("glClearColor");
    void (*clear)(unsigned) = cm_get_proc("glClear");
    unsigned (*get_error)(void) = cm_get_proc("glGetError");
    assert(clear_color && clear && get_error);
    clear_color(1, 0, 0, 1); clear(0x4000); assert(!get_error());
    assert(!cm_swap(c) && cm_flipped(c) && k.presents && k.cs);
    unsigned presented = k.presents;
    k.stale = 1;
    assert(!cm_swap(c) && k.queries == 1 && k.presents == presented + 2);
    k.present_error = -EAGAIN;
    assert(cm_swap(c) == -EAGAIN);
    struct cm_cost cost;
    cm_get_cost(c, &cost); assert(cost.error == -EAGAIN);
    assert(!cm_swap(c));
    cm_get_cost(c, &cost); assert(!cost.error);
    void (*viewport)(int, int, int, int) = cm_get_proc("glViewport");
    void (*get_integer)(unsigned, int *) = cm_get_proc("glGetIntegerv");
    void (*gen_textures)(int, unsigned *) = cm_get_proc("glGenTextures");
    void (*bind_texture)(unsigned, unsigned) = cm_get_proc("glBindTexture");
    unsigned char (*is_texture)(unsigned) = cm_get_proc("glIsTexture");
    unsigned (*gen_lists)(int) = cm_get_proc("glGenLists");
    void (*new_list)(unsigned, unsigned) = cm_get_proc("glNewList");
    void (*end_list)(void) = cm_get_proc("glEndList");
    unsigned char (*is_list)(unsigned) = cm_get_proc("glIsList");
    unsigned texture, list;
    gen_textures(1, &texture); bind_texture(0x0de1, texture); assert(is_texture(texture));
    list = gen_lists(1); assert(list); new_list(list, 0x1300); end_list(); assert(is_list(list));
    viewport(1, 2, 61, 29);
    struct cm_context *shared = cm_create(&d, c); assert(shared && cm_share(shared, c));
    /* One context changes its drawable; its screen and shared objects stay.
     * Allocation and server-query refusals retain a drawable we can draw. */
    unsigned queries = k.queries;
    k.fail_create = 1;
    assert(cm_resize(c, 130, 70) == -ENOMEM && k.queries == queries);
    assert(!cm_swap(c));
    k.buffers_error = -EBUSY;
    assert(cm_resize(c, 130, 70) == -EBUSY && k.width == 64);
    k.buffers_error = 0;
    k.fail_import = 1;
    assert(cm_resize(c, 130, 70) == -EIO && !cm_make_current(c));
    assert(!cm_resize(c, 132, 72)); /* recover even if the window changed size again */
    assert(!cm_resize(c, 130, 70));
    int view[4] = {0}; get_integer(0x0ba2, view);
    assert(view[0] == 1 && view[1] == 2 && view[2] == 61 && view[3] == 29 &&
           is_texture(texture) && is_list(list));
    assert(cm_resize(c, 0, 70) == -EINVAL && cm_resize(c, 2049, 70) == -EINVAL);
    assert(!cm_resize(c, 130, 70));
    clear(0x4000); assert(!get_error() && !cm_swap(c));
    assert(cm_make_current(shared) && is_texture(texture) && is_list(list));
    assert(cm_make_current(c) && cm_share(shared, c));
    assert(!cm_resize(c, 64, 32));
    assert(is_texture(texture) && is_list(list));
    clear(0x4000); assert(!get_error() && !cm_swap(c));
    assert(cm_make_current(c)); cm_destroy(shared);
    assert(cm_make_current(NULL)); cm_destroy(c);
    assert(!cm_radeon_gem_retire(&k) && k.maps == k.unmaps);
    for (unsigned i = 1; i <= k.next; i++) free(k.bo[i].data);
    printf("classic KMS %04x %u-bit depth %u %s: real contexts/share, GEM attachments, CS/blit, DDX back PRESENT, ESTALE requery PASS\n",
           device, bits, depth, double_buffer ? "double" : "single");
}
int main(void)
{
    capability(0x5144, 32, 1, 24); capability(0x514c, 32, 1, 24);
    capability(0x5159, 16, 0, 16); capability(0x5960, 32, 0, 0);
    run(0x5144, 32, 1, 24); run(0x514c, 32, 1, 24);
    run(0x5159, 16, 1, 16); run(0x5960, 16, 1, 16);
    run(0x5144, 32, 0, 24); run(0x514c, 32, 0, 24);
    run(0x5144, 32, 1, 0); run(0x514c, 32, 0, 0);
    return 0;
}
#endif
