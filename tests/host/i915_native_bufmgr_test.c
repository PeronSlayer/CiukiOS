/* Pinned libdrm-intel CPU mappings on the original i915 GEM/file VMA path.
 * This is a caller model, not the production DDX transport or a GTT-map
 * model (the Mesa end-to-end gate already covers the latter).
 * SPDX-License-Identifier: MIT */
#define main i915_ioctl_fixture_main
#include "i915_port_test.c"
#undef main
#include "intel_bufmgr.h"
#include <stdarg.h>
#include <errno.h>

static struct linuxdrm_file *native_client;
static unsigned cpu_maps, cpu_unmaps;

/* The five-unit library also contains the legacy fake bufmgr and its
 * physical PCI aperture discovery. This GEM caller must never reach host
 * hardware discovery. Fail loudly rather than inventing a host bridge. */
struct pci_device;
int pci_system_init(void) { CHECK(false); return -ENODEV; }
void pci_system_cleanup(void) { CHECK(false); }
struct pci_device *pci_device_find_by_slot(unsigned domain, unsigned bus, unsigned slot, unsigned function)
{ (void)domain; (void)bus; (void)slot; (void)function; CHECK(false); return NULL; }
int pci_device_probe(struct pci_device *device) { (void)device; CHECK(false); return -ENODEV; }
void drmMsg(const char *format, ...)
{
    va_list ap;
    va_start(ap, format);
    vfprintf(stderr, format, ap);
    va_end(ap);
}

int drmIoctl(int fd, unsigned long command, void *argument)
{
    CHECK(fd == 88 && command == (uint32_t)command);
    int e;
    if (_IOC_TYPE(command) == DRM_IOCTL_BASE && _IOC_NR(command) == _IOC_NR(DRM_IOCTL_I915_GEM_MMAP)) {
        struct drm_i915_gem_mmap *m = argument;
        /* 2.4.33's record predates flags (32 bytes, not 6.1's 40).
         * Preserve the caller's command/size: original drm_ioctl performs
         * the zero extension and copies only the old record back. */
        unsigned bytes = _IOC_SIZE(command);
        unsigned char copy[sizeof(*m)];
        CHECK(bytes <= sizeof(copy));
        memcpy(copy, m, bytes);
        e = linuxdrm_ioctl_mapped(native_client, command, copy, bytes,
                                 (uintptr_t)m, &USER, &NATIVE_MAPPER);
        unsigned returned = linuxdrm_ioctl_out(linuxdrm_bound(), command, bytes);
        if (returned) memcpy(m, copy, returned);
        if (!e) {
            /* The host fixture explicitly services faults after vm_mmap
             * completed (including any protection update), before the
             * caller touches the alias. No BO byte copy is involved. */
            CHECK(!native_fault_alias(native_alias_at((unsigned long)m->addr_ptr),
                                      LINUXDRM_CACHING_CACHED));
            cpu_maps++;
        }
    } else e = ioc(native_client, command, argument);
    if (!e) return 0;
    errno = -e;
    return -1;
}
int drmCommandWrite(int fd, unsigned long index, void *argument, unsigned long bytes)
{
    unsigned long command = _IOC(_IOC_WRITE, DRM_IOCTL_BASE, DRM_COMMAND_BASE + index, bytes);
    return drmIoctl(fd, command, argument) ? -errno : 0;
}
int drmCommandWriteRead(int fd, unsigned long index, void *argument, unsigned long bytes)
{
    unsigned long command = _IOC(_IOC_WRITE | _IOC_READ, DRM_IOCTL_BASE, DRM_COMMAND_BASE + index, bytes);
    return drmIoctl(fd, command, argument) ? -errno : 0;
}
int i915_native_ioctl(int fd, unsigned long command, ...)
{
    va_list ap;
    va_start(ap, command);
    void *argument = va_arg(ap, void *);
    va_end(ap);
    return drmIoctl(fd, command, argument);
}
int i915_native_munmap(void *address, size_t bytes)
{
    int e = linuxdrm_unmap_address(native_client, (unsigned long)address, bytes);
    if (!e) { cpu_unmaps++; return 0; }
    errno = -e;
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

static void native_bufmgr_chip(const struct display_chip *chip)
{
    cpu_maps = cpu_unmaps = 0;
    model_reset(chip->device, chip->bridge, chip->gen3);
    struct i915_port_config cfg = config(chip->device, chip->bridge, chip->gen3);
    struct i915_port *port;
    CHECK(!i915_port_create(&IO, &cfg, &port));
    CHECK(!linuxdrm_open(i915_port_device(port), 88, 0, &native_client));
    drm_intel_bufmgr *manager = drm_intel_bufmgr_gem_init(88, 4096);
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
    CHECK(!linuxdrm_device_hold(i915_port_device(port)));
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
    CHECK(cpu_maps && cpu_maps == cpu_unmaps);
    CHECK(!linuxdrm_close(native_client) && !i915_port_destroy(port));
    CHECK(!M.error && !M.run_pages && !M.runs_live && M.allocs == M.frees);
    printf("PASS pinned libdrm-intel 2.4.33 %s: actual shmem CPU alias, map failure/retry, nested/cached maps, bidirectional bytes, original reloc/exec/wait into mapped pages, hold/revoke/refault and complete VMA/file cleanup\n", chip->what);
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
