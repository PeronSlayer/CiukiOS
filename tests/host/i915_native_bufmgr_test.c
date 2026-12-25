/* Pinned libdrm-intel CPU mappings on the original i915 GEM/file VMA path.
 * The production native file transport runs on a shared-page host VM model.
 * The kernel VM adapter and DDX lifecycle remain separate gates.
 * SPDX-License-Identifier: MIT */
#define main i915_ioctl_fixture_main
#include "i915_port_test.c"
#undef main
#include "intel_bufmgr.h"
#include <stdarg.h>
#include <errno.h>
#include "../../src/kernel/drivers/video/linuxdrm/native_ddx.h"

static struct linuxdrm_file *native_client;
static unsigned cpu_maps, cpu_unmaps;
static struct linuxdrm_native native_owner;
static void *native_token, *native_context;
static int native_fd, result_error;
static int native_result(void *ctx,int error) { CHECK(ctx==&native_owner); return error ? error : result_error; }
int i915_core_begin(const struct xddx_drm_ops *, void *);
void *i915_core_file(int);
int i915_core_ioctl(int, unsigned long, void *);
int i915_core_unmap(void *, size_t);
int i915_core_error(void);
int i915_core_close(int);
int i915_core_end(void);
static unsigned generation = 7, allocations, allocation_fail_at, native_live;
static linuxdrm_u64 last_map_offset;
static int native_owner_map(void *ctx,struct linuxdrm_mapping *mapping,const void *space,
                            linuxdrm_u64 offset,uint32_t pages,int writable,unsigned long *address)
{
    last_map_offset=offset;
    return NATIVE_MAPPER.map(ctx,mapping,space,offset,pages,writable,address);
}
static int native_owner_access(void *ctx, struct linuxdrm_device *dev, uint32_t gen)
{ CHECK(ctx == &native_owner); return dev == linuxdrm_bound() && gen == generation ? 0 : -ENODEV; }
static void *native_allocate(void *ctx, size_t bytes)
{
    CHECK(ctx == &native_owner);
    if (++allocations == allocation_fail_at) return NULL;
    void *p=calloc(1,bytes);
    if (p) native_live++;
    return p;
}
static void native_free(void *ctx, void *p)
{ CHECK(ctx == &native_owner && native_live); native_live--; free(p); }

/* The five-unit library also contains the legacy fake bufmgr and its
 * physical PCI aperture discovery. This GEM caller must never reach host
 * hardware discovery. Fail loudly rather than inventing a host bridge. */
struct pci_device;
int pci_system_init(void) { CHECK(false); return -ENODEV; }
void pci_system_cleanup(void) { CHECK(false); }
/* Exact-slot lookup is the real unified server catalogue; no catalogue
 * is installed for this GEM-only caller. */
int pci_device_probe(struct pci_device *device) { (void)device; CHECK(false); return -ENODEV; }
int i915_native_drm_ioctl(int fd, unsigned long command, void *argument)
{
    CHECK(fd == native_fd && command == (uint32_t)command);
    int e = i915_core_ioctl(fd, command, argument);
    if (!e && _IOC_TYPE(command) == DRM_IOCTL_BASE && _IOC_NR(command) == _IOC_NR(DRM_IOCTL_I915_GEM_MMAP)) {
        /* The shared core records the implicit alias. The VM model faults
         * its real pages only after upstream's final protection update. */
        struct drm_i915_gem_mmap *m = argument;
        CHECK(!native_fault_alias(native_alias_at((unsigned long)m->addr_ptr), LINUXDRM_CACHING_CACHED));
        cpu_maps++;
    }
    if (e) errno = i915_core_error();
    return e;
}
int i915_native_ioctl(int fd, unsigned long command, ...)
{
    va_list ap;
    va_start(ap, command);
    void *argument = va_arg(ap, void *);
    va_end(ap);
    return i915_native_drm_ioctl(fd, command, argument);
}
int i915_native_munmap(void *address, size_t bytes)
{
    int e = i915_core_unmap(address, bytes);
    if (!e) { cpu_unmaps++; return 0; }
    errno = i915_core_error();
    return -1;
}
void *i915_native_mmap(void *address, size_t bytes, int prot, int flags, int fd, off_t offset)
{
    /* A GTT request must not silently become an anonymous byte buffer.
     * This CPU-file test does not request that separate mapping path. */
    (void)address; (void)bytes; (void)prot; (void)flags; (void)fd; (void)offset;
    CHECK(false);
    return (void *)(intptr_t)-1;
}

static void transport_mappings(void)
{
    const struct xddx_drm_ops *ops = &linuxdrm_native_ddx_ops;
    uint32_t handle = bo_create(native_client, 8192);
    struct drm_i915_gem_mmap request = {.handle = handle, .size = 8192};
    struct xddx_drm_ioctl_map alias = {0};
    allocation_fail_at = allocations + 1;
    CHECK(ops->ioctl_mapped(native_context, native_token, DRM_IOCTL_I915_GEM_MMAP,
                           &request, sizeof(request), &alias) == -ENOMEM && !alias.lease);
    allocation_fail_at = 0;
    CHECK(!ops->ioctl_mapped(native_context, native_token, DRM_IOCTL_I915_GEM_MMAP,
                            &request, sizeof(request), &alias));
    CHECK(alias.lease && alias.bytes == 8192 && request.addr_ptr == (uintptr_t)alias.address);
    CHECK(!native_fault_alias(native_alias_at((unsigned long)alias.address), LINUXDRM_CACHING_CACHED));
    struct drm_i915_gem_mmap_gtt gtt = {.handle = handle};
    CHECK(!ops->ioctl(native_context, native_token, DRM_IOCTL_I915_GEM_MMAP_GTT, &gtt, sizeof(gtt)));
    void *address = NULL, *lease = NULL;
    CHECK(!ops->map(native_context, native_token, gtt.offset, 8192, &address, &lease));
    CHECK(last_map_offset==gtt.offset);
    if (sizeof(unsigned long)==8) CHECK(gtt.offset>UINT32_MAX);
    CHECK(lease && lease != alias.lease && address != alias.address);
    struct native_alias *gtt_alias = native_alias_at((unsigned long)address);
    struct linuxdrm_map_page page;
    CHECK(!linuxdrm_map_pages(gtt_alias->mapping, 0, 1, &page));
    CHECK(page.valid && !page.ram && page.caching == LINUXDRM_CACHING_WC);
    CHECK(ops->close(native_context, native_token) == -EBUSY);
    native_release_error = -EBUSY;
    CHECK(ops->unmap(native_context, lease) == -EBUSY);
    CHECK(ops->unmap(native_context, alias.lease) == -EBUSY);
    native_release_error = 0;
    CHECK(!ops->unmap(native_context, lease));
    CHECK(ops->unmap(native_context, lease) == -EINVAL);
    bo_close(native_client, handle); /* The CPU VMA still owns its backing. */
    ((unsigned char *)alias.address)[4096] = 0x7c;
    result_error=-ENOSPC;
    CHECK(ops->unmap(native_context, alias.lease)==-ENOSPC);
    CHECK(ops->close(native_context,native_token)==-EBUSY);
    result_error=0;
    CHECK(!ops->unmap(native_context, alias.lease));
}

static void native_bufmgr_chip(const struct display_chip *chip)
{
    cpu_maps = cpu_unmaps = 0;
    struct i915_port_config cfg = display_config(chip, true, 2048);
    struct i915_port *port;
    CHECK(!i915_port_create(&IO_DISPLAY, &cfg, &port));
    struct linuxdrm_native owner = {.device = i915_port_device(port), .driver = "i915",
        .busid = "pci:0000:00:02.0", .pid = 88, .generation = generation, .ctx = &native_owner,
        .access = native_owner_access, .result = native_result, .alloc = native_allocate, .free = native_free, .mapper = NATIVE_MAPPER};
    owner.mapper.map=native_owner_map;
    CHECK(!linuxdrm_native_init(&native_owner, &owner));
    native_context=linuxdrm_native_context(&native_owner); CHECK(native_context);
    CHECK(linuxdrm_native_ddx_ops.open(native_context, "nouveau", NULL, &native_token) == -ENODEV);
    CHECK(linuxdrm_native_ddx_ops.open(native_context, "i915", "pci:0000:01:00.0", &native_token) == -ENODEV);
    allocation_fail_at = allocations + 1;
    CHECK(linuxdrm_native_ddx_ops.open(native_context, "i915", NULL, &native_token) == -ENOMEM);
    allocation_fail_at = 0;
    CHECK(!linuxdrm_native_ddx_ops.open(native_context, "i915", owner.busid, &native_token));
    native_client = linuxdrm_native_layer_file(&native_owner, native_token);
    CHECK(native_client && linuxdrm_file_is_master(native_client) == 1);
    CHECK(linuxdrm_native_init(&native_owner, &owner) == -EBUSY);
    CHECK(linuxdrm_native_fini(&native_owner) == -EBUSY);
    unsigned char event[64];
    CHECK(!linuxdrm_native_ready(&native_owner, native_token));
    CHECK(linuxdrm_native_ddx_ops.read(native_context, native_token, event, sizeof(event)) == -EAGAIN);
    generation++;
    CHECK(linuxdrm_native_ready(&native_owner, native_token) == -ENODEV);
    CHECK(!linuxdrm_native_layer_file(&native_owner, native_token));
    generation--;
    /* Real master authentication, drop and reacquire on the same device. */
    void *client;
    CHECK(!linuxdrm_native_ddx_ops.open(native_context, "i915", NULL, &client));
    struct linuxdrm_file *client_file = linuxdrm_native_layer_file(&native_owner, client);
    CHECK(client_file && !linuxdrm_file_is_master(client_file));
    struct drm_auth magic = {0};
    CHECK(!linuxdrm_native_ddx_ops.ioctl(native_context, client, DRM_IOCTL_GET_MAGIC, &magic, sizeof(magic)));
    CHECK(magic.magic);
    CHECK(!linuxdrm_native_ddx_ops.ioctl(native_context, native_token, DRM_IOCTL_AUTH_MAGIC, &magic, sizeof(magic)));
    CHECK(!linuxdrm_native_ddx_ops.close(native_context, client));
    CHECK(!linuxdrm_native_ddx_ops.ioctl(native_context, native_token, DRM_IOCTL_DROP_MASTER, NULL, 0));
    CHECK(!linuxdrm_file_is_master(native_client));
    CHECK(!linuxdrm_native_ddx_ops.ioctl(native_context, native_token, DRM_IOCTL_SET_MASTER, NULL, 0));
    CHECK(linuxdrm_file_is_master(native_client) == 1);
    transport_mappings();
    union drm_wait_vblank wait={.request={.type=_DRM_VBLANK_RELATIVE|_DRM_VBLANK_EVENT|
        (chip->lvds ? _DRM_VBLANK_SECONDARY : 0),.sequence=1,.signal=0x1234}};
    CHECK(!linuxdrm_native_ddx_ops.ioctl(native_context,native_token,DRM_IOCTL_WAIT_VBLANK,&wait,sizeof(wait)));
    display_settle(port,50000000u);
    CHECK(linuxdrm_native_ready(&native_owner,native_token)==1);
    struct drm_event_vblank vblank;
    /* drm_file.c:605 puts back an event that does not fit, returning the
     * bytes already copied (zero here) and leaving poll readable. */
    CHECK(linuxdrm_native_ddx_ops.read(native_context,native_token,&vblank,sizeof(vblank)-1)==0);
    CHECK(linuxdrm_native_ready(&native_owner,native_token)==1);
    CHECK(linuxdrm_native_ddx_ops.read(native_context,native_token,&vblank,sizeof(vblank))==sizeof(vblank));
    CHECK(vblank.base.type==DRM_EVENT_VBLANK && vblank.base.length==sizeof(vblank) && vblank.user_data==0x1234);
    CHECK(!linuxdrm_native_ready(&native_owner,native_token));
    CHECK(!linuxdrm_native_ddx_ops.close(native_context,native_token));
    result_error=-ENOSPC;
    CHECK(i915_core_begin(&linuxdrm_native_ddx_ops,native_context)==-1 && i915_core_error()==ENOSPC);
    result_error=0;
    CHECK(!i915_core_end() && !native_owner.files);
    native_fd=i915_core_begin(&linuxdrm_native_ddx_ops,native_context);
    CHECK(native_fd>=32);
    native_token=i915_core_file(native_fd);
    native_client=linuxdrm_native_layer_file(&native_owner,native_token);
    CHECK(native_client && linuxdrm_file_is_master(native_client)==1);
    drm_intel_bufmgr *manager = drm_intel_bufmgr_gem_init(native_fd, 4096);
    CHECK(manager);
    drm_intel_bo *target = drm_intel_bo_alloc(manager, "native target", 8192, 4096);
    drm_intel_bo *batch = drm_intel_bo_alloc(manager, "native batch", 4096, 4096);
    CHECK(target && batch);
    native_map_error = -ENOMEM;
    CHECK(drm_intel_bo_map(target, 1) == -ENOMEM && !target->virtual && !cpu_maps);
    native_map_error = 0;
    CHECK(!drm_intel_bo_map(target, 1) && target->virtual && cpu_maps == 1);
    unsigned char *pixels = target->virtual;
    pixels[0] = 0x37; pixels[8191] = 0x59;
    unsigned char readback[8192];
    CHECK(!drm_intel_bo_get_subdata(target, 0, sizeof(readback), readback));
    CHECK(readback[0] == 0x37 && readback[8191] == 0x59);
    CHECK(!drm_intel_bo_map(target, 0) && target->virtual == pixels && cpu_maps == 1);
    CHECK(!drm_intel_bo_unmap(target) && !drm_intel_bo_unmap(target));
    /* The upstream buffer manager caches its CPU VMA across unmap, so a
     * second map observes the same actual shmem pages, without a new VMA. */
    CHECK(!drm_intel_bo_map(target, 0) && target->virtual == pixels && cpu_maps == 1);
    CHECK(pixels[0] == 0x37 && pixels[8191] == 0x59);
    CHECK(!drm_intel_bo_unmap(target));
    uint32_t words[8];
    unsigned n = batch_words(words, 0x5a193c27);
    CHECK(!drm_intel_bo_subdata(batch, 0, n * sizeof(*words), words));
    CHECK(!drm_intel_bo_emit_reloc(batch, 12, target, 0x100,
                                  I915_GEM_DOMAIN_RENDER, I915_GEM_DOMAIN_RENDER));
    CHECK(!drm_intel_bo_exec(batch, n * sizeof(*words), NULL, 0, 0));
    drm_intel_bo_wait_rendering(target);
    CHECK(!drm_intel_bo_map(target, 0) && target->virtual == pixels);
    for (unsigned i = 0; i < 16; i++) {
        uint32_t color;
        memcpy(&color, pixels + 0x100 + i * sizeof(color), sizeof(color));
        CHECK(color == 0x5a193c27);
    }
    CHECK(!drm_intel_bo_unmap(target));
    CHECK(linuxdrm_native_ddx_ops.close(native_context, native_token) == -EBUSY);
    CHECK(!linuxdrm_device_hold(i915_port_device(port)));
    CHECK(linuxdrm_native_ready(&native_owner, native_token) == -EBUSY);
    CHECK(linuxdrm_native_ddx_ops.read(native_context, native_token, event, sizeof(event)) == -EBUSY);
    CHECK(linuxdrm_native_ddx_ops.close(native_context, native_token) == -EBUSY);
    for (unsigned i = 0; i < 8; i++)
        if (native_aliases[i].mapping) CHECK(native_aliases[i].revokes);
    CHECK(!linuxdrm_device_release(i915_port_device(port)));
    for (unsigned i = 0; i < 8; i++)
        if (native_aliases[i].mapping)
            CHECK(!native_fault_alias(&native_aliases[i], LINUXDRM_CACHING_CACHED));
    CHECK(pixels[0] == 0x37 && pixels[8191] == 0x59);
    drm_intel_bo_unreference(batch);
    drm_intel_bo_unreference(target);
    drm_intel_bufmgr_destroy(manager);
#ifdef NATIVE_FREESTANDING
    CHECK(cpu_maps);
    for (unsigned i = 0; i < 8; i++) CHECK(!native_aliases[i].mapping);
#else
    CHECK(cpu_maps && cpu_maps == cpu_unmaps);
#endif
    result_error=-ENOSPC;
    CHECK(i915_core_close(native_fd)==-1 && i915_core_error()==ENOSPC);
    CHECK(!linuxdrm_native_layer_file(&native_owner,native_token));
    CHECK(linuxdrm_native_fini(&native_owner)==-EBUSY);
    result_error=0;
    CHECK(!i915_core_close(native_fd));
    CHECK(!i915_core_end());
    CHECK(linuxdrm_native_ddx_ops.close(native_context, native_token) == -EBADF);
    CHECK(!linuxdrm_native_fini(&native_owner));
    CHECK(!linuxdrm_native_context(&native_owner));
    CHECK(!linuxdrm_native_init(&native_owner,&owner));
    CHECK(linuxdrm_native_context(&native_owner)!=native_context);
    CHECK(linuxdrm_native_ddx_ops.open(native_context,"i915",NULL,&native_token)==-ENODEV && !native_token);
    CHECK(!linuxdrm_native_fini(&native_owner) && !i915_port_destroy(port));
    CHECK(!native_live);
    CHECK(!M.error && !M.run_pages && !M.runs_live && M.allocs == M.frees + (chip->gen3 ? 0u : 1u));
    printf("PASS pinned libdrm-intel 2.4.33 %s: unified xddx libdrm core, native primary/master/auth/events/generation and actual shmem CPU alias, map failure/retry, nested/cached maps, bidirectional bytes, original reloc/exec/wait into mapped pages, hold/revoke/refault and complete VMA/file cleanup\n", chip->what);
}
int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    model_memory_alloc();
    model_platform_init();
    for (unsigned i = 0; i < sizeof(display_gen2) / sizeof(*display_gen2); i++) native_bufmgr_chip(&display_gen2[i]);
    for (unsigned i = 0; i < sizeof(display_gen3) / sizeof(*display_gen3); i++) native_bufmgr_chip(&display_gen3[i]);
    model_memory_free();
    return 0;
}
