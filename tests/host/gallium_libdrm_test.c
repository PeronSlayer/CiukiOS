/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 2: the libdrm personality of the Gallium module end to
 * end (docs/design/gpu-platform-complete.md 7.2, 7.4, 4.1, 4.2), built -m32
 * with ASan+UBSan+LSan by tests/host/test_linuxdrm.py.
 *
 * User half (this file): sdk/mesa/device.c with the module's device
 * registry (sdk/gallium/drm_wire.c: buffer-object families, CONTROL_REF
 * wire) and the personality (sdk/gallium/libdrm.c), driven as a Gallium
 * winsys drives libdrm. Kernel half (gallium_libdrm_kernel.c): the system
 * call's transport, V/drm/drm.c, linuxdrm_ciuki_driver, the shared Linux
 * v6.1.100 layer and the ciukitest module. Every libdrm call below goes
 * the whole way: drm* -> display.ioctl -> wire_control -> CONTROL_REF ->
 * drm_dispatch -> adapter -> linuxdrm_ioctl -> upstream drm_ioctl -> the
 * module's handler (or upstream's core ioctl), and its reply back. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <xf86drm.h>
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "tests/host/linuxdrm/ciukitest_drm.h"
#include "tests/host/gallium_libdrm_test.h"

#define CIUKI_TEST_DRM_BACK 3u   /* abi.h CIUKI_DRM_BACK (abi.h shares no unit with <unistd.h>) */
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s (errno %d)\n", __FILE__, __LINE__, #c, errno); exit(1); } } while (0)

static void refusals(void)
{
    /* A classic family number is not in the Gallium module's registry. */
    kernel_layout(1, 0);
    CHECK(!t_device_open(0) && kernel_files_open() == 0 && !kernel_client_open());
    /* A buffer-object family's layout carries no card heap. */
    kernel_layout(CG_FAMILY_SVGA, 4096);
    CHECK(!t_device_open(0) && kernel_files_open() == 0 && !kernel_client_open());
    /* A display without an ioctl path (a software display) has no descriptor. */
    struct cm_display soft = { .driver = CG_FAMILY_SOFTPIPE };
    CHECK(cg_drm_open(&soft) == -EINVAL && cg_drm_open(NULL) == -EINVAL);
    printf("device registry: classic family refused, buffer-object layout with a heap refused (client closed), "
           "software display has no descriptor PASS\n");
}

/* fx-drmrender: a capability device opens a render client (Linux v6.1.100
 * render nodes: drm_file.c drm_open_helper on a DRM_MINOR_RENDER minor, a
 * file that is never master, needs no authentication and holds no lease).
 * Its descriptor's ioctls reach the module under drm_ioctl_permit's render
 * rule: DRM_RENDER_ALLOW requests run, the rest is -EACCES; upload, span
 * and present stay refused before the kernel (sdk/mesa/device.c). */
static void probe_device(void)
{
    kernel_layout(CG_FAMILY_SVGA, 0);
    struct cm_device *p = t_device_open(1);
    CHECK(p && kernel_files_open() == 1 && !kernel_client_open() && kernel_render_clients() == 1);
    const struct cm_display *d = t_device_context(p, 1, 0, 0);
    CHECK(d && d->read_only && d->render && d->ioctl && !d->framebuffer && !d->aperture && !d->upload && !d->span &&
          !d->buffers && !d->front && !d->back && !d->color_pitch && d->width == 640 && d->height == 480);
    int fd = cg_drm_open(d);
    CHECK(fd >= 0);
    unsigned before = kernel_controls();
    drmVersionPtr v = drmGetVersion(fd);                  /* DRM_IOCTL_VERSION: DRM_RENDER_ALLOW */
    CHECK(v && !strcmp(v->name, "ciukitest") && kernel_controls() == before + 2);
    drmFreeVersion(v);
    struct drm_ciukitest_info info;
    memset(&info, 0xff, sizeof(info));
    CHECK(drmCommandRead(fd, DRM_CIUKITEST_INFO, &info, sizeof(info)) == 0);
    CHECK(info.render && !info.is_master && !info.authenticated && info.objects == 0);
    struct drm_ciukitest_create c = { .size = 4096 };   /* the module's buffer-object request: admitted */
    CHECK(drmCommandWriteRead(fd, DRM_CIUKITEST_CREATE, &c, sizeof(c)) == 0 && c.handle && kernel_objects() == 1);
    /* DRM_MASTER and DRM_AUTH requests, global names, master, mode set and
     * page flip: drm_ioctl_permit's -EACCES (the core table's flags). */
    CHECK(drmCommandNone(fd, DRM_CIUKITEST_MASTER) == -EACCES);
    CHECK(drmCommandNone(fd, DRM_CIUKITEST_AUTH) == -EACCES);
    struct drm_gem_flink flink = { .handle = c.handle };
    errno = 0;
    CHECK(drmIoctl(fd, DRM_IOCTL_GEM_FLINK, &flink) == -1 && errno == EACCES && !flink.name);
    errno = 0;
    CHECK(drmIoctl(fd, DRM_IOCTL_SET_MASTER, NULL) == -1 && errno == EACCES);
    struct drm_mode_crtc crtc = { .crtc_id = 1 };
    errno = 0;
    CHECK(drmIoctl(fd, DRM_IOCTL_MODE_SETCRTC, &crtc) == -1 && errno == EACCES);
    struct drm_mode_crtc_page_flip flip = { .crtc_id = 1, .fb_id = 1 };
    errno = 0;
    CHECK(drmIoctl(fd, DRM_IOCTL_MODE_PAGE_FLIP, &flip) == -1 && errno == EACCES);
    /* Present on a probe: refused before the kernel (no request sent). */
    before = kernel_controls();
    CHECK(t_device_present_window(p, CIUKI_TEST_DRM_BACK) == -EACCES && kernel_controls() == before);
    printf("capability device: a render client (no lease, never master, unauthenticated, one Linux file), "
           "VERSION and the module's DRM_RENDER_ALLOW requests admitted; DRM_MASTER/DRM_AUTH requests, "
           "GEM_FLINK, SET_MASTER, MODE_SETCRTC and PAGE_FLIP EACCES (drm_ioctl_permit); present refused "
           "before the kernel PASS\n");

    /* The lease holder beside it: its own file, its CLOSE leaves the render
     * client and its object. */
    struct cm_device *dev = t_device_open(0);
    CHECK(dev && kernel_files_open() == 2 && kernel_client_open() && kernel_render_clients() == 1);
    t_device_close(dev);
    CHECK(kernel_files_open() == 1 && !kernel_client_open() && kernel_render_clients() == 1 && kernel_objects() == 1);
    info.objects = 0;
    CHECK(drmCommandRead(fd, DRM_CIUKITEST_INFO, &info, sizeof(info)) == 0 && info.objects == 1);
    cg_drm_close(fd);
    /* The capability device's close: CLOSE -> drm_release drops its object. */
    t_device_close(p);
    CHECK(kernel_files_open() == 0 && kernel_render_clients() == 0 && kernel_objects() == 0);
    printf("capability device beside the lease holder: two Linux files, the holder's close leaves the render "
           "client and its object, cm_device_close -> CLOSE -> drm_release frees them PASS\n");
}

static void device_paths(void)
{
    kernel_layout(CG_FAMILY_SVGA, 0);
    struct cm_device *dev = t_device_open(0);
    CHECK(dev && kernel_files_open() == 1 && t_device_driver(dev) == CG_FAMILY_SVGA);
    const struct cm_display *d = t_device_context(dev, 1, 8, 8);
    CHECK(d && d->driver == CG_FAMILY_SVGA && !d->read_only && d->opaque == dev && d->ioctl && d->width == 640 &&
          d->height == 480 && d->color_bits == 32 && d->depth_bits == 24 && d->double_buffer && d->alpha_bits == 8);
    CHECK(!d->framebuffer && !d->aperture && !d->framebuffer_bytes && !d->upload && !d->span && !d->span_planes);
    printf("buffer-object device: OPEN opened one Linux file; no RAM images, no upload/span path PASS\n");

    /* Descriptors: a real file; a duplicate names the same display. Round 5
     * (F-G1): the personality keeps its own copy of the display, so the
     * caller's cm_display need not outlive the descriptor. */
    struct cm_display *caller = malloc(sizeof(*caller));
    CHECK(caller);
    *caller = *d;
    int fd = cg_drm_open(caller);
    CHECK(fd >= 0 && cg_drm_display(fd) && cg_drm_display(fd) != caller &&
          !memcmp(cg_drm_display(fd), d, sizeof(*d)));
    memset(caller, 0xA5, sizeof(*caller));                /* the caller's display is gone */
    free(caller);
    const struct cm_display *copy = cg_drm_display(fd);
    CHECK(copy->opaque == dev && copy->ioctl == d->ioctl && copy->width == 640);
    /* util/os_file.c os_dupfd_cloexec is fcntl(F_DUPFD_CLOEXEC): the same
     * open file description, as dup gives. */
    int dupfd = dup(fd);
    CHECK(dupfd >= 0 && dupfd != fd && cg_drm_display(dupfd) == copy);
    struct stat a, b;
    CHECK(!fstat(fd, &a) && !fstat(dupfd, &b) && a.st_ino == b.st_ino && a.st_dev == b.st_dev);
    int other = cg_drm_open(d);                           /* a second descriptor: another file */
    CHECK(other >= 0 && !fstat(other, &b) && b.st_ino != a.st_ino && cg_drm_display(other) &&
          cg_drm_display(other) != copy && cg_drm_display(other)->opaque == dev);
    cg_drm_close(other);
    CHECK(cg_drm_display(other) == NULL);

    /* drmGetVersion: two DRM_IOCTL_VERSION round trips, strings through
     * user pointers the module's copy_to_user writes. */
    drmVersionPtr v = drmGetVersion(dupfd);
    CHECK(v && v->version_major == 1 && v->version_minor == 2 && v->version_patchlevel == 3);
    CHECK(!strcmp(v->name, "ciukitest") && v->name_len == 9 && !strcmp(v->date, "20261125"));
    CHECK(!strcmp(v->desc, "CiukiOS shared DRM layer test driver"));
    drmFreeVersion(v);
    printf("libdrm: drmGetVersion (two VERSION ioctls, strings copied to user buffers) through a dup'd descriptor PASS\n");

    /* Capabilities: upstream answers, truthful refusals. */
    uint64_t value = 7;
    CHECK(drmGetCap(fd, DRM_CAP_TIMESTAMP_MONOTONIC, &value) == 0 && value == 1);
    CHECK(drmGetCap(fd, DRM_CAP_PRIME, &value) == 0 && value == 0);
    CHECK(drmGetCap(fd, DRM_CAP_SYNCOBJ, &value) == 0 && value == 0);
    value = 9;
    CHECK(drmGetCap(fd, DRM_CAP_DUMB_BUFFER, &value) == -1 && errno == EOPNOTSUPP && value == 9);
    /* fx-gpuhist round 24: the client's Linux file is on the render minor
     * (adapter.c ld_open, DRIVER_RENDER; fx-r300 round 9). Linux v6.1
     * drm_ioctl.c declares DRM_IOCTL_SET_CLIENT_CAP with flags 0, so
     * drm_ioctl_permit answers -EACCES to a render client for every cap
     * before drm_setclientcap runs (the primary-file answers are in
     * linuxdrm_test.c and linuxdrm_kms_test.c). */
    static const uint64_t client_caps[] = {
        DRM_CLIENT_CAP_STEREO_3D, DRM_CLIENT_CAP_UNIVERSAL_PLANES, DRM_CLIENT_CAP_ATOMIC,
        DRM_CLIENT_CAP_ASPECT_RATIO, DRM_CLIENT_CAP_WRITEBACK_CONNECTORS, 0x7f,
    };
    for (unsigned n = 0; n < sizeof(client_caps) / sizeof(client_caps[0]); n++) {
        errno = 0;
        CHECK(drmSetClientCap(fd, client_caps[n], 1) == -1 && errno == EACCES);
        errno = 0;
        CHECK(drmSetClientCap(dupfd, client_caps[n], 0) == -1 && errno == EACCES);
    }
    printf("libdrm: drmGetCap (monotonic 1, PRIME 0, syncobj 0, KMS -EOPNOTSUPP), drmSetClientCap on the render "
           "minor -EACCES for every cap (drm_ioctl_permit) PASS\n");

    /* The module's own ioctls through drmCommand*. */
    struct drm_ciukitest_create c = { .size = 5000 };
    CHECK(drmCommandWriteRead(fd, DRM_CIUKITEST_CREATE, &c, sizeof(c)) == 0 && c.handle && kernel_objects() == 1);
    struct drm_ciukitest_create bad = { .size = 4096, .flags = 1, .handle = 77 };
    CHECK(drmCommandWriteRead(fd, DRM_CIUKITEST_CREATE, &bad, sizeof(bad)) == -EINVAL && bad.handle == 77);
    struct drm_ciukitest_offset off = { .handle = c.handle };
    CHECK(drmCommandWriteRead(dupfd, DRM_CIUKITEST_OFFSET, &off, sizeof(off)) == 0);
    /* drm_vma_manager: DRM_FILE_PAGE_OFFSET_START on 32-bit is 0x10000000. */
    CHECK(off.offset >= 0x10000000ull && !(off.offset & 4095));
    struct drm_ciukitest_info info;
    memset(&info, 0xff, sizeof(info));
    CHECK(drmCommandRead(fd, DRM_CIUKITEST_INFO, &info, sizeof(info)) == 0);
    /* A render client (drm_file.c: never master, authenticated only as
     * CAP_SYS_ADMIN, which CiukiOS clients never hold); DRM_MASTER ioctls
     * are refused by drm_ioctl_permit. */
    CHECK(info.objects == 1 && !info.is_master && !info.authenticated && info.render);
    CHECK(drmCommandNone(fd, DRM_CIUKITEST_MASTER) == -EACCES && errno == EACCES);
    CHECK(drmCommandNone(fd, 0x30) == -EINVAL);           /* no such driver ioctl */
    printf("libdrm: drmCommand{WriteRead,Read,None} reach the module's drm_ioctl_desc table (GEM create, "
           "mmap offset, render client, master -EACCES, -EINVAL replies copied back) PASS\n");

    /* User pointers inside an argument: the module's copy_from_user and
     * copy_to_user read and write this process's memory. */
    unsigned char src[64], dst[64];
    for (int n = 0; n < 64; n++) src[n] = (unsigned char)n;
    memset(dst, 0, sizeof(dst));
    struct drm_ciukitest_copy cp = { .src = (uintptr_t)src, .dst = (uintptr_t)dst, .bytes = 64 };
    CHECK(drmCommandWriteRead(fd, DRM_CIUKITEST_COPY, &cp, sizeof(cp)) == 0 && cp.sum);
    for (int n = 0; n < 64; n++) CHECK(dst[n] == 63 - n);
    cp.src = 0x100;
    CHECK(drmCommandWriteRead(fd, DRM_CIUKITEST_COPY, &cp, sizeof(cp)) == -EFAULT);
    printf("libdrm: user pointers inside the argument copied by the module through the caller's memory, -EFAULT PASS\n");

    /* Fences through the whole path: a polled GPU, timed waits. */
    struct drm_ciukitest_fence fe = { .handle = c.handle, .steps = 5 };
    CHECK(drmCommandWriteRead(fd, DRM_CIUKITEST_FENCE, &fe, sizeof(fe)) == 0 && fe.seqno == 1);
    struct drm_ciukitest_wait w = { .handle = c.handle, .timeout_ms = 100, .result = 1 };
    CHECK(drmCommandWriteRead(fd, DRM_CIUKITEST_WAIT, &w, sizeof(w)) == 0 && w.result == 0);
    fe.steps = 1000000;
    CHECK(drmCommandWriteRead(fd, DRM_CIUKITEST_FENCE, &fe, sizeof(fe)) == 0 && fe.seqno == 2);
    w.timeout_ms = 2; w.result = 1;
    CHECK(drmCommandWriteRead(fd, DRM_CIUKITEST_WAIT, &w, sizeof(w)) == 0 && w.result == -ETIME);
    printf("libdrm: dma_resv fence signalled by polled steps, bounded -ETIME wait PASS\n");

    /* GEM handles, global names and PRIME. */
    struct drm_gem_flink flink = { .handle = c.handle };
    /* A module without GEM names (no KMS provider): the layer refuses
     * FLINK before upstream dispatch (linuxdrm/device.c), as before. */
    CHECK(drmIoctl(fd, DRM_IOCTL_GEM_FLINK, &flink) == -1 && errno == EOPNOTSUPP && !flink.name);
    int prime = -5;
    CHECK(drmPrimeHandleToFD(fd, c.handle, 0, &prime) == -1 && errno == EOPNOTSUPP && prime == -5);
    uint32_t handle = 0;
    CHECK(drmPrimeFDToHandle(fd, 3, &handle) == -1 && errno == EOPNOTSUPP && handle == 0);
    printf("libdrm: GEM_FLINK and PRIME refused by the kernel (EOPNOTSUPP), nothing returned PASS\n");

    /* Mappings: a DRM descriptor's map is the kernel's; every other
     * mapping is the C library's. Round 4: this owner registers no
     * client-mapping hooks, so the adapter answers MAP with EOPNOTSUPP
     * (gallium_map_test.c covers the mapping itself). */
    void *m = cg_drm_mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, off.offset);
    CHECK(m == MAP_FAILED && errno == EOPNOTSUPP);
    CHECK(cg_drm_mmap((void *)0x1000, 4096, PROT_READ, MAP_SHARED, fd, off.offset) == MAP_FAILED && errno == EINVAL);
    unsigned char *anon = cg_drm_mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(anon != MAP_FAILED);
    anon[0] = 1; anon[8191] = 2;
    CHECK(cg_drm_munmap(anon, 8192) == 0);
    printf("mappings: MAP of a GEM offset answered EOPNOTSUPP by an owner without mapping hooks; anonymous "
           "mmap/munmap pass through to the C library PASS\n");

    /* Descriptor errors, drmOpen. */
    CHECK(drmIoctl(-1, DRM_IOCTL_VERSION, &(drm_version_t){0}) == -1 && errno == EBADF);
    FILE *null = fopen("/dev/null", "r+");
    CHECK(null && drmIoctl(fileno(null), DRM_IOCTL_VERSION, &(drm_version_t){0}) == -1 && errno == EBADF);
    fclose(null);
    CHECK(drmIoctl(fd, DRM_IOCTL_VERSION, NULL) == -1 && errno == EFAULT);
    CHECK(drmOpen("vmwgfx", NULL) == -1 && errno == ENODEV);

    /* drmCloseBufferHandle: upstream GEM_CLOSE, unknown handle -EINVAL. */
    CHECK(drmCloseBufferHandle(fd, c.handle) == 0 && kernel_objects() == 0);
    CHECK(drmCloseBufferHandle(fd, c.handle) == -1 && errno == EINVAL);
    printf("libdrm: drmCloseBufferHandle (GEM_CLOSE), EBADF for foreign descriptors, EFAULT, drmOpen finds nothing PASS\n");

    /* A second object kept for the close path. */
    c = (struct drm_ciukitest_create){ .size = 4096 };
    CHECK(drmCommandWriteRead(fd, DRM_CIUKITEST_CREATE, &c, sizeof(c)) == 0 && kernel_objects() == 1);
    cg_drm_close(fd);
    CHECK(cg_drm_display(dupfd) == NULL);                 /* the display was forgotten with its descriptor */
    CHECK(drmIoctl(dupfd, DRM_IOCTL_VERSION, &(drm_version_t){0}) == -1 && errno == EBADF);
    close(dupfd);
    /* The context's device closes: CLOSE, drm_release drops every handle. */
    t_device_close(dev);
    CHECK(kernel_files_open() == 0 && kernel_objects() == 0 && !kernel_client_open());
    printf("close: cg_drm_close forgets the display (duplicates too); cm_device_close -> CLOSE -> drm_release "
           "freed the remaining object PASS\n");
}

static void revoked_lease(void)
{
    kernel_layout(CG_FAMILY_SVGA, 0);
    struct cm_device *dev = t_device_open(0);
    const struct cm_display *d = dev ? t_device_context(dev, 1, 0, 0) : NULL;
    CHECK(d);
    int fd = cg_drm_open(d);
    CHECK(fd >= 0);
    struct drm_ciukitest_create c = { .size = 8192 };
    CHECK(drmCommandWriteRead(fd, DRM_CIUKITEST_CREATE, &c, sizeof(c)) == 0 && kernel_objects() == 1);
    kernel_revoke();
    /* A family without device-memory replay (no cm_driver.rebound) keeps
     * the kernel's answer: the lease is gone. */
    CHECK(drmCommandWriteRead(fd, DRM_CIUKITEST_CREATE, &c, sizeof(c)) == -EACCES);
    CHECK(kernel_client_open() && kernel_objects() == 1);
    kernel_reap();
    CHECK(!kernel_client_open() && kernel_files_open() == 0 && kernel_objects() == 0);
    cg_drm_close(fd);
    t_device_close(dev);
    printf("revoked lease: requests refused EACCES, the display worker's reap released the Linux file and its "
           "objects PASS\n");
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    kernel_up();
    refusals();
    probe_device();
    device_paths();
    revoked_lease();
    kernel_down();
    printf("gallium libdrm personality end to end (-m32): %u CONTROL_REF calls PASS\n", kernel_controls());
    return 0;
}
