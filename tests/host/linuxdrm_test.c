/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: host tests of the shared Linux v6.1.100 DRM layer
 * (src/kernel/drivers/video/linuxdrm), built by tests/host/test_linuxdrm.py
 * from the same upstream units and glue as the kernel object.
 *
 * - the vendored upstream suites (KUnit drm_mm_test.c, lib/test_xarray.c,
 *   the dma-buf selftests) through runner.c;
 * - the seam with the Linux 6.1 test driver "ciukitest"
 *   (linuxdrm/test_driver.c): bind/unbind (generic and devm probe),
 *   service refusals, files (master, authentication, render node),
 *   the ioctl dispatch of upstream drm_ioctl with the transport's
 *   argument copy (sizes, zero extension, reply bytes after errors,
 *   flag checks, unknown commands), core ioctls (VERSION strings through
 *   user pointers, GET_CAP truthful answers, GEM_CLOSE, refused FLINK and
 *   PRIME), GEM handles and mmap offsets (drm_vma_manager), dma_resv
 *   fences signalled by polled steps, timed waits, user copies, handle
 *   release at close, leak accounting;
 * - the CiukiOS adapter (linuxdrm_adapter_test.c, V/drm/drm.c);
 * - failure paths, each in its own process (the device stays quarantined):
 *   "bug" (BUG() under a mutex: quarantine, unwind, lock released, every
 *   later request -EIO, unbind refused, resources retained) and "hang" (an
 *   untimed fence wait: bounded, -ETIMEDOUT, quarantine). */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <linux/types.h>
#include <asm/ioctl.h>
#include "third_party/linux-drm-6.1.100/include/uapi/drm/drm.h"
#include "src/kernel/drivers/video/linuxdrm/linuxdrm.h"
#include "tests/host/linuxdrm/ciukitest_drm.h"

extern const struct linuxdrm_module ciuki_test_module, ciuki_test_module_devm, ciuki_test_module_ttm,
    ciuki_test_module_legacy;
extern unsigned ciuki_test_objects, ciuki_test_postcloses, ciuki_test_fences_released;
void ciuki_test_gpu_step(void);
unsigned ciuki_test_fences_pending(void);
int ciuki_run_kunit(unsigned *passed, unsigned *failed);
int ciuki_run_xarray(void);
int ciuki_run_dmabuf(unsigned *refused);
const char *ciuki_dmabuf_filter(void);
int ciuki_adapter_tests(struct linuxdrm_device *);
int ciuki_workqueue_tests(void);
int ciuki_test_kmod_callbacks(void);
int ciuki_test_io_fault(void *);
int ciuki_test_io_outside(void);
extern unsigned ciuki_test_io_after;
int ciuki_test_current_pid_is(void *);
int ciuki_test_same_pid(void *);

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* ---- platform: fake clock, malloc, polled "GPU" ---------------------------- */
static uint64_t clock_ns = 1000000000ull;
static uint64_t steps;
static char last_log[256];
const char *ciuki_last_log(void);
const char *ciuki_last_log(void) { return last_log; }
static unsigned logs;
static unsigned fail_alloc;
unsigned ciuki_dmi_alloc_count, ciuki_dmi_fail_at;
int ciuki_dmi_tests(void);
int ciuki_dmi_read(void *, linuxdrm_u64, void *, size_t);
/* fx-intelops final round: firmware memremap and the ACPI video facts
 * (linuxdrm/acpi_test.c). */
int ciuki_acpi_tests(void);
void *ciuki_fw_map(void *, linuxdrm_u64, size_t);
void ciuki_fw_unmap(void *, void *, size_t);
unsigned ciuki_acpi_video(void *);
/* fx-intelops round 2: the kernel's ACPI device nodes, WMI blocks,
 * evaluation and PCI functions (linuxdrm/acpi_test.c fixtures); modes
 * acpi-none (never settled) and acpi-quirk (video_detect.c DMI table). */
int ciuki_acpi_node_tests(void), ciuki_acpi_none_tests(void), ciuki_acpi_quirk_tests(void);
int ciuki_acpi_nodes(void *, unsigned *, unsigned *);
int ciuki_acpi_node(void *, unsigned, struct linuxdrm_acpi_node *);
int ciuki_acpi_wmi(void *, unsigned, struct linuxdrm_acpi_wmi *);
int ciuki_acpi_evaluate(void *, unsigned, const char[4], const void *, size_t, unsigned, size_t, void *, size_t, size_t *,
                        uint32_t *);
int ciuki_pci_function(void *, unsigned, struct linuxdrm_pci_function *);
/* fx-intelops round 2, addendum 2: the layer's backlight class and its
 * publication (linuxdrm/backlight_test.c). */
int ciuki_backlight_tests(void);
int ciuki_bl_publish(void *, uint32_t, uint32_t, uint32_t);
void ciuki_bl_report(void *, uint32_t, uint32_t, int);
void ciuki_bl_withdraw(void *);
static void *p_alloc(void *c, size_t n)
{
    (void)c;
    if (++ciuki_dmi_alloc_count == ciuki_dmi_fail_at) return NULL;
    if (fail_alloc) { fail_alloc--; return NULL; }
    return malloc(n);
}
static void p_free(void *c, void *p) { (void)c; free(p); }
static linuxdrm_u64 p_now(void *c) { (void)c; return clock_ns; }
static void p_delay(void *c, unsigned us) { (void)c; clock_ns += us * 1000ull; }
static void p_step(void *c) { (void)c; clock_ns += 50000; steps++; ciuki_test_gpu_step(); }
static unsigned owner_steps;
static void owner_step(void *c) { CHECK(c == &owner_steps); owner_steps++; p_step(NULL); }
static void p_log(void *c, const char *line)
{
    (void)c;
    logs++;
    snprintf(last_log, sizeof(last_log), "%s", line);
    if (getenv("LINUXDRM_TEST_VERBOSE") || strstr(line, "FAIL") || strstr(line, "not ok") ||
        strstr(line, "BUG") || strstr(line, "WARN") || strstr(line, "XArray") || strstr(line, "not run") ||
        strstr(line, "failed"))
        printf("  [layer] %s\n", line);
}
/* fx-patwc: x86 arch_phys_wc_add/del through the platform. */
static unsigned wc_adds, wc_dels;
static int wc_deleted;
static int p_phys_wc_add(void *c, linuxdrm_u64 base, linuxdrm_u64 size)
{ (void)c; wc_adds++; return base == 0xa0000000u && size == (64u << 20) ? 1002 : -28; }
static void p_phys_wc_del(void *c, int handle) { (void)c; wc_dels++; wc_deleted = handle; }
/* fx-radeonops row 4: the IGP stolen-memory proof through the platform. */
static int stolen_answer;
static const char *stolen_reason;
static unsigned stolen_calls;
static linuxdrm_u64 stolen_base, stolen_bytes;
static int p_stolen_memory(void *c, linuxdrm_u64 base, linuxdrm_u64 bytes, const char **reason)
{
    (void)c;
    stolen_calls++;
    stolen_base = base;
    stolen_bytes = bytes;
    *reason = stolen_reason;
    return stolen_answer;
}
static const struct linuxdrm_platform platform = {
    .alloc = p_alloc, .free = p_free, .now_ns = p_now, .delay_us = p_delay, .step = p_step, .log = p_log,
    .dmi_read = ciuki_dmi_read,
    .phys_wc_add = p_phys_wc_add, .phys_wc_del = p_phys_wc_del, .stolen_memory = p_stolen_memory,
    .firmware_map = ciuki_fw_map, .firmware_unmap = ciuki_fw_unmap, .acpi_video = ciuki_acpi_video,
    .acpi_nodes = ciuki_acpi_nodes, .acpi_node = ciuki_acpi_node, .acpi_wmi = ciuki_acpi_wmi,
    .acpi_evaluate = ciuki_acpi_evaluate, .pci_function = ciuki_pci_function,
    .backlight_publish = ciuki_bl_publish, .backlight_report = ciuki_bl_report, .backlight_withdraw = ciuki_bl_withdraw,
};

/* ---- the calling process's memory (the transport's ua_read/ua_write) ----- */
#define UBASE 0x10000000u
static unsigned char umem[1u << 20];
static uint32_t ubrk = UBASE;
int ciuki_u_read(void *ctx, void *dst, uint32_t a, uint32_t n)
{
    (void)ctx;
    if (a < UBASE || n > sizeof(umem) || a - UBASE > sizeof(umem) - n) return -14;
    memcpy(dst, umem + (a - UBASE), n);
    return 0;
}
int ciuki_u_write(void *ctx, uint32_t a, const void *src, uint32_t n)
{
    (void)ctx;
    if (a < UBASE || n > sizeof(umem) || a - UBASE > sizeof(umem) - n) return -14;
    memcpy(umem + (a - UBASE), src, n);
    return 0;
}
/* struct linuxdrm_user carries 64-bit addresses (N-S1); the transport's
 * (drm_user_copy, linuxdrm_adapter_test.c) are 32-bit. */
static int u_read64(void *ctx, void *dst, linuxdrm_u64 a, uint32_t n)
{ return a > UINT32_MAX ? -14 : ciuki_u_read(ctx, dst, (uint32_t)a, n); }
static int u_write64(void *ctx, linuxdrm_u64 a, const void *src, uint32_t n)
{ return a > UINT32_MAX ? -14 : ciuki_u_write(ctx, (uint32_t)a, src, n); }
static const struct linuxdrm_user user = { NULL, u_read64, u_write64 };
static uint32_t ualloc(uint32_t n)
{
    uint32_t a = ubrk;
    ubrk += (n + 15u) & ~15u;
    CHECK(ubrk - UBASE <= sizeof(umem));
    memset(umem + (a - UBASE), 0, n);
    return a;
}
static void *uptr(uint32_t a) { return umem + (a - UBASE); }

/* The transport (core/render3d_transport.c direct_control): the argument
 * copied once into kernel memory, the ioctl, the reply bytes copied back. */
static struct linuxdrm_device *dev;
static uint32_t last_out;
static int xioctl_sized(struct linuxdrm_file *f, uint32_t cmd, uint32_t uaddr)
{
    uint32_t n = _IOC_SIZE(cmd);
    unsigned char k[4096];
    memset(k, 0xa5, sizeof(k));
    if (n && ciuki_u_read(NULL, k, uaddr, n)) return -14;
    int e = linuxdrm_ioctl(f, cmd, n ? k : NULL, n, n ? uaddr : 0, &user);
    last_out = linuxdrm_ioctl_out(dev, cmd, n);
    if (last_out) CHECK(!ciuki_u_write(NULL, uaddr, k, last_out));
    return e;
}
#define XIOCTL(f, cmd, uaddr) xioctl_sized((f), (cmd), (uaddr))
/* The same ioctl with the argument size the caller encodes (an older or
 * newer userspace struct): Linux zero-extends or truncates. */
#define RESIZE(cmd, bytes) (((cmd) & ~((uint32_t)_IOC_SIZEMASK << _IOC_SIZESHIFT)) | ((uint32_t)(bytes) << _IOC_SIZESHIFT))

static struct linuxdrm_stats stats(void) { struct linuxdrm_stats s; linuxdrm_get_stats(dev, &s); return s; }

static uint32_t create(struct linuxdrm_file *f, uint64_t size)
{
    uint32_t a = ualloc(sizeof(struct drm_ciukitest_create));
    struct drm_ciukitest_create *c = uptr(a);
    c->size = size;
    CHECK(XIOCTL(f, DRM_IOCTL_CIUKITEST_CREATE, a) == 0);
    CHECK(last_out == sizeof(*c) && c->handle);
    return c->handle;
}

static struct drm_ciukitest_info info(struct linuxdrm_file *f)
{
    uint32_t a = ualloc(sizeof(struct drm_ciukitest_info));
    CHECK(XIOCTL(f, DRM_IOCTL_CIUKITEST_INFO, a) == 0);
    return *(struct drm_ciukitest_info *)uptr(a);
}

static void upstream_suites(void)
{
    unsigned passed, failed, refused;
    CHECK(!ciuki_workqueue_tests());
    printf("workqueues: distinct identities, queue-local flush, explicit pre-entry deferral, nested flush once PASS\n");
    int e = ciuki_run_kunit(&passed, &failed);
    printf("KUnit drm_mm (drivers/gpu/drm/tests/drm_mm_test.c, unchanged): %u passed, %u failed %s\n",
           passed, failed, !e && passed == 19 ? "PASS" : "FAIL");
    CHECK(!e && passed == 19 && !failed);
    e = ciuki_run_xarray();
    printf("lib/test_xarray.c (unchanged): %s (%s)\n", e ? "FAIL" : "PASS", last_log);
    CHECK(!e && strstr(last_log, "XArray: ") && strstr(last_log, "tests passed"));
    e = ciuki_run_dmabuf(&refused);
    printf("dma-buf selftests (sanitycheck, dma_fence, dma_fence_chain, dma_fence_unwrap, dma_resv; unchanged): %s; "
           "not run (kernel threads): %s; kthread_run refusals %u\n", e ? "FAIL" : "PASS", ciuki_dmabuf_filter(), refused);
    CHECK(!e && !refused);
}

static void bind_refusals(void)
{
    struct linuxdrm_owner owner = { .size = sizeof(owner), .name = "0000:01:00.0", .vendor = 0x1234, .device = 0x5678 };
    struct linuxdrm_device *d = (void *)1;
    /* Round 3 provides TTM and round 4 the KMS object core; this
     * process's platform has no AGP seam and no firmware hook, so a module
     * asking for AGP is refused (the KMS bit is provided now). */
    CHECK(linuxdrm_bind(&ciuki_test_module_ttm, &owner, &d) == -95 && !d);
    CHECK(strstr(last_log, "services 0x8 not provided"));
    CHECK(linuxdrm_bind(&ciuki_test_module_legacy, &owner, &d) == -95 && !d);
    CHECK(strstr(last_log, "legacy (DRI1) driver refused"));
    owner.size = 8;
    CHECK(linuxdrm_bind(&ciuki_test_module, &owner, &d) == -22);
    printf("bind refusals: missing services (AGP without the platform seam), DRI1 driver, short owner record PASS\n");
}

static void generic_device(void)
{
    struct linuxdrm_owner owner = { .size = sizeof(owner), .name = "0000:01:00.0", .vendor = 0x1234, .device = 0x5678,
                                    .vram_first = 1u << 20, .vram_bytes = 8u << 20,
                                    .step = owner_step, .step_ctx = &owner_steps };
    uint64_t live0 = stats().allocations_live;
    CHECK(!linuxdrm_bind(&ciuki_test_module, &owner, &dev) && dev && linuxdrm_bound() == dev);
    unsigned before_steps = owner_steps;
    CHECK(!linuxdrm_poll(dev) && owner_steps > before_steps);
    struct linuxdrm_device *other;
    CHECK(linuxdrm_bind(&ciuki_test_module, &owner, &other) == -16);
    CHECK(linuxdrm_owner_of(dev)->vram_bytes == 8u << 20 && linuxdrm_drm_device(dev));

    struct linuxdrm_file *primary, *second, *render;
    CHECK(!linuxdrm_open(dev, 41, 0, &primary));
    CHECK(!linuxdrm_call(ciuki_test_current_pid_is, primary));
    struct linuxdrm_file *refused = (void *)1;
    struct linuxdrm_stats before_oom = stats();
    fail_alloc = 1;
    CHECK(linuxdrm_open(dev, 4242, 0, &refused) == -12 && !refused && !fail_alloc);
    CHECK(!linuxdrm_call(ciuki_test_current_pid_is, primary));
    CHECK(!linuxdrm_quarantined(dev) && stats().allocations_live == before_oom.allocations_live);
    CHECK(!linuxdrm_open(dev, 42, 0, &second));
    CHECK(!linuxdrm_open(dev, 43, 1, &render));
    CHECK(linuxdrm_unbind(dev) == -16);
    struct drm_ciukitest_info i = info(primary);
    CHECK(i.is_master && i.authenticated && !i.render);
    i = info(second);
    CHECK(!i.is_master && !i.authenticated && !i.render);
    i = info(render);
    CHECK(!i.is_master && i.render);
    struct linuxdrm_file *same_pid;
    CHECK(!linuxdrm_open(dev, 41, 0, &same_pid));
    CHECK(!linuxdrm_call(ciuki_test_same_pid, (struct linuxdrm_file *[]){ primary, same_pid }));
    CHECK(!linuxdrm_close(same_pid));
    CHECK(!XIOCTL(primary, DRM_IOCTL_DROP_MASTER, 0));
    (void)info(second);                    /* another process used the layer */
    CHECK(!XIOCTL(primary, DRM_IOCTL_SET_MASTER, 0));
    CHECK(!linuxdrm_call(ciuki_test_current_pid_is, primary));
    puts("PID identity: shared live object, former master after another client, OOM refuses without identity change PASS");
    printf("files: first primary open is master and authenticated, second is neither, render node is a render client PASS\n");

    /* Flag checks of drm_ioctl_permit. */
    CHECK(XIOCTL(primary, DRM_IOCTL_CIUKITEST_MASTER, 0) == 0);
    CHECK(XIOCTL(second, DRM_IOCTL_CIUKITEST_MASTER, 0) == -13);
    CHECK(XIOCTL(render, DRM_IOCTL_CIUKITEST_MASTER, 0) == -13);
    CHECK(XIOCTL(primary, DRM_IOCTL_CIUKITEST_AUTH, 0) == 0);
    CHECK(XIOCTL(second, DRM_IOCTL_CIUKITEST_AUTH, 0) == -13);
    CHECK(XIOCTL(render, DRM_IOCTL_CIUKITEST_AUTH, 0) == -13);   /* no DRM_RENDER_ALLOW */
    printf("ioctl permissions: DRM_MASTER, DRM_AUTH, DRM_RENDER_ALLOW as drm_ioctl_permit PASS\n");

    /* VERSION: strings copied into the caller's buffers through user. */
    uint32_t va = ualloc(sizeof(struct drm_version)), name = ualloc(32), date = ualloc(32), desc = ualloc(8);
    struct drm_version *v = uptr(va);
    v->name = (char *)(uintptr_t)name; v->name_len = 32;
    v->date = (char *)(uintptr_t)date; v->date_len = 32;
    v->desc = (char *)(uintptr_t)desc; v->desc_len = 8;
    CHECK(XIOCTL(render, DRM_IOCTL_VERSION, va) == 0 && last_out == sizeof(*v));
    CHECK(v->version_major == 1 && v->version_minor == 2 && v->version_patchlevel == 3);
    CHECK(!strcmp(uptr(name), "ciukitest") && v->name_len == 9 && !strcmp(uptr(date), "20261125"));
    CHECK(!memcmp(uptr(desc), "CiukiOS ", 8) && v->desc_len == strlen("CiukiOS shared DRM layer test driver"));
    v->name = (char *)(uintptr_t)0x100;    /* not the caller's memory */
    CHECK(XIOCTL(render, DRM_IOCTL_VERSION, va) == -14 && last_out == sizeof(*v));
    printf("DRM_IOCTL_VERSION: numbers, strings through user pointers (truncated desc, full lengths), -EFAULT PASS\n");

    /* GET_CAP: upstream answers; PRIME and syncobj truthful (refused). */
    uint32_t ca = ualloc(sizeof(struct drm_get_cap));
    struct drm_get_cap *cap = uptr(ca);
    cap->capability = DRM_CAP_TIMESTAMP_MONOTONIC;
    CHECK(XIOCTL(primary, DRM_IOCTL_GET_CAP, ca) == 0 && cap->value == 1 && last_out == sizeof(*cap));
    cap->capability = DRM_CAP_PRIME;
    CHECK(XIOCTL(primary, DRM_IOCTL_GET_CAP, ca) == 0 && cap->value == 0);
    cap->capability = DRM_CAP_SYNCOBJ;
    CHECK(XIOCTL(primary, DRM_IOCTL_GET_CAP, ca) == 0 && cap->value == 0);
    cap->capability = DRM_CAP_DUMB_BUFFER;   /* KMS-only caps: not a modeset driver */
    CHECK(XIOCTL(primary, DRM_IOCTL_GET_CAP, ca) == -95 && cap->value == 0 && last_out == sizeof(*cap));
    uint32_t sa = ualloc(sizeof(struct drm_set_client_cap));
    ((struct drm_set_client_cap *)uptr(sa))->capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES;
    ((struct drm_set_client_cap *)uptr(sa))->value = 1;
    CHECK(XIOCTL(primary, DRM_IOCTL_SET_CLIENT_CAP, sa) == -95 && last_out == 0);
    /* fx-gpuhist round 24, Linux v6.1 drm_ioctl.c: on a primary file of a
     * driver without DRIVER_MODESET drm_setclientcap answers -EOPNOTSUPP
     * for every cap, before its switch (unknown caps included); on the
     * render minor drm_ioctl_permit refuses first, -EACCES for every cap
     * (DRM_IOCTL_SET_CLIENT_CAP is declared with flags 0, no
     * DRM_RENDER_ALLOW). */
    static const uint64_t client_caps[] = {
        DRM_CLIENT_CAP_STEREO_3D, DRM_CLIENT_CAP_UNIVERSAL_PLANES, DRM_CLIENT_CAP_ATOMIC,
        DRM_CLIENT_CAP_ASPECT_RATIO, DRM_CLIENT_CAP_WRITEBACK_CONNECTORS, 0x7f,
    };
    for (unsigned n = 0; n < sizeof(client_caps) / sizeof(client_caps[0]); n++)
        for (uint64_t value = 0; value <= 3; value++) {
            ((struct drm_set_client_cap *)uptr(sa))->capability = client_caps[n];
            ((struct drm_set_client_cap *)uptr(sa))->value = value;
            CHECK(XIOCTL(primary, DRM_IOCTL_SET_CLIENT_CAP, sa) == -95 && last_out == 0);
            CHECK(XIOCTL(second, DRM_IOCTL_SET_CLIENT_CAP, sa) == -95 && last_out == 0);
            CHECK(XIOCTL(render, DRM_IOCTL_SET_CLIENT_CAP, sa) == -13 && last_out == 0);
        }
    printf("GET_CAP/SET_CLIENT_CAP: monotonic 1, PRIME 0, syncobj 0, KMS caps -EOPNOTSUPP (reply copied after the error); "
           "SET_CLIENT_CAP every cap -EOPNOTSUPP on primary files of a non-modeset driver, -EACCES on its render minor PASS\n");

    /* GEM objects, handles, mmap offsets. */
    uint32_t h1 = create(primary, 4096), h2 = create(primary, 5000);
    CHECK(h1 != h2 && ciuki_test_objects == 2);
    uint32_t oa = ualloc(sizeof(struct drm_ciukitest_offset));
    struct drm_ciukitest_offset *off = uptr(oa);
    off->handle = h1;
    CHECK(XIOCTL(primary, DRM_IOCTL_CIUKITEST_OFFSET, oa) == 0);
    uint64_t o1 = off->offset;
    CHECK(o1 && !(o1 & 4095) && o1 >= 0x100000000ull);     /* DRM_FILE_PAGE_OFFSET_START on 64-bit */
    off->handle = h2; off->offset = 0;
    CHECK(XIOCTL(primary, DRM_IOCTL_CIUKITEST_OFFSET, oa) == 0 && off->offset && off->offset != o1);
    CHECK(off->offset - o1 >= 4096);
    uint64_t o2 = off->offset;
    off->offset = 0;
    CHECK(XIOCTL(primary, DRM_IOCTL_CIUKITEST_OFFSET, oa) == 0 && off->offset == o2);
    off->handle = 999;
    CHECK(XIOCTL(primary, DRM_IOCTL_CIUKITEST_OFFSET, oa) == -2);
    off->handle = h1;
    CHECK(XIOCTL(second, DRM_IOCTL_CIUKITEST_OFFSET, oa) == -2);   /* handles are per file */
    printf("GEM: handles per file, drm_vma_manager offsets page-aligned/distinct/stable, unknown handle -ENOENT PASS\n");

    /* Argument sizes: an older (shorter) struct is zero-extended; the reply
     * is the caller's size; a handler error still copies the reply back. */
    uint32_t ca2 = ualloc(16);
    memset(uptr(ca2), 0, 16);
    *(uint64_t *)uptr(ca2) = 8192;
    CHECK(XIOCTL(primary, RESIZE(DRM_IOCTL_CIUKITEST_CREATE, 16), ca2) == 0 && last_out == 16);
    CHECK(*(uint32_t *)((char *)uptr(ca2) + 8) != 0 && ciuki_test_objects == 3);
    uint32_t ca3 = ualloc(sizeof(struct drm_ciukitest_create));
    struct drm_ciukitest_create *bad = uptr(ca3);
    bad->size = 4096; bad->flags = 1; bad->handle = 77;
    CHECK(XIOCTL(primary, DRM_IOCTL_CIUKITEST_CREATE, ca3) == -22 && last_out == sizeof(*bad) && bad->handle == 77);
    /* The kernel copy's size must be the command's. */
    unsigned char k[64] = {0};
    CHECK(linuxdrm_ioctl(primary, DRM_IOCTL_CIUKITEST_CREATE, k, 8, ca3, &user) == -22);
    CHECK(linuxdrm_ioctl_out(dev, DRM_IOCTL_CIUKITEST_CREATE, 8) == 0);
    /* Unknown driver command, unknown core command, wrong type. */
    CHECK(XIOCTL(primary, DRM_IO(DRM_COMMAND_BASE + 0x30), 0) == -22 && last_out == 0);
    CHECK(XIOCTL(primary, DRM_IO(0x3e), 0) == -22);           /* a hole in drm_ioctls[]: no function */
    /* DRM_IOCTL_UPDATE_DRAW (0x3f): drm_noop, DRM_ROOT_ONLY; no client is
     * capable(CAP_SYS_ADMIN), so even the master gets -EACCES. */
    CHECK(XIOCTL(primary, DRM_IOCTL_UPDATE_DRAW, ualloc(sizeof(struct drm_update_draw))) == -13);
    CHECK(XIOCTL(primary, _IO('x', 1), 0) == -25 && last_out == 0);
    printf("ioctl dispatch: zero extension, reply bytes (also after an error), size check, unknown commands -EINVAL, "
           "DRM_ROOT_ONLY -EACCES, foreign type -ENOTTY PASS\n");

    /* GEM_CLOSE (upstream), FLINK/OPEN and PRIME refused. */
    uint32_t ga = ualloc(sizeof(struct drm_gem_close));
    ((struct drm_gem_close *)uptr(ga))->handle = h2;
    CHECK(XIOCTL(primary, DRM_IOCTL_GEM_CLOSE, ga) == 0 && ciuki_test_objects == 2);
    CHECK(XIOCTL(primary, DRM_IOCTL_GEM_CLOSE, ga) == -22);
    uint32_t fa = ualloc(sizeof(struct drm_gem_flink));
    ((struct drm_gem_flink *)uptr(fa))->handle = h1;
    CHECK(XIOCTL(primary, DRM_IOCTL_GEM_FLINK, fa) == -95 && last_out == 0 && !((struct drm_gem_flink *)uptr(fa))->name);
    uint32_t pa = ualloc(sizeof(struct drm_prime_handle));
    ((struct drm_prime_handle *)uptr(pa))->handle = h1;
    CHECK(XIOCTL(primary, DRM_IOCTL_PRIME_HANDLE_TO_FD, pa) == -95);
    CHECK(XIOCTL(primary, DRM_IOCTL_MODE_GETRESOURCES, ualloc(sizeof(struct drm_mode_card_res))) == -95);
    printf("core ioctls: GEM_CLOSE, FLINK/PRIME/KMS refused -EOPNOTSUPP PASS\n");

    /* User copies of pointers inside the argument. */
    uint32_t src = ualloc(64), dst = ualloc(64), cp = ualloc(sizeof(struct drm_ciukitest_copy));
    for (int n = 0; n < 64; n++) ((unsigned char *)uptr(src))[n] = (unsigned char)n;
    struct drm_ciukitest_copy *c = uptr(cp);
    c->src = src; c->dst = dst; c->bytes = 64;
    CHECK(XIOCTL(render, DRM_IOCTL_CIUKITEST_COPY, cp) == 0 && c->sum);
    for (int n = 0; n < 64; n++) CHECK(((unsigned char *)uptr(dst))[n] == 63 - n);
    c->src = 0x2000;
    CHECK(XIOCTL(render, DRM_IOCTL_CIUKITEST_COPY, cp) == -14);
    c->src = src; c->dst = UBASE + sizeof(umem) - 32;
    CHECK(XIOCTL(render, DRM_IOCTL_CIUKITEST_COPY, cp) == -14);
    printf("user pointers in arguments: copy_from_user/copy_to_user through the caller, -EFAULT outside PASS\n");

    /* Fences: dma_resv, polled signalling, timed waits. */
    uint32_t fe = ualloc(sizeof(struct drm_ciukitest_fence)), wa = ualloc(sizeof(struct drm_ciukitest_wait));
    struct drm_ciukitest_fence *fn = uptr(fe);
    struct drm_ciukitest_wait *w = uptr(wa);
    fn->handle = h1; fn->steps = 5;
    CHECK(XIOCTL(primary, DRM_IOCTL_CIUKITEST_FENCE, fe) == 0 && fn->seqno == 1 && ciuki_test_fences_pending() == 1);
    uint64_t s0 = steps;
    w->handle = h1; w->timeout_ms = 100;
    CHECK(XIOCTL(primary, DRM_IOCTL_CIUKITEST_WAIT, wa) == 0 && w->result == 0);
    CHECK(steps - s0 >= 4 && steps - s0 < 100 && ciuki_test_fences_pending() == 0);
    fn->steps = 1000000;
    CHECK(XIOCTL(primary, DRM_IOCTL_CIUKITEST_FENCE, fe) == 0 && fn->seqno == 2);
    uint64_t t0 = clock_ns;
    w->timeout_ms = 3; w->result = 1;
    CHECK(XIOCTL(primary, DRM_IOCTL_CIUKITEST_WAIT, wa) == 0 && w->result == -62);   /* -ETIME */
    /* schedule_timeout(3) sleeps until jiffies has advanced by 3 (the timer
     * expires at jiffies + 3, kernel/time/timer.c), i.e. more than 2 and at
     * most 3 ms of real time at HZ=1000 from inside a jiffy. */
    CHECK(clock_ns - t0 > 2000000ull && clock_ns - t0 < 10000000ull);
    w->timeout_ms = 0;
    CHECK(XIOCTL(primary, DRM_IOCTL_CIUKITEST_WAIT, wa) == 0 && w->result == -62);
    printf("fences: dma_resv write fence signalled by polled steps, timed wait completes, bounded -ETIME, zero-timeout poll PASS\n");

    /* Polled progress with a pending fence. */
    for (int n = 0; n < 3; n++) CHECK(linuxdrm_poll(dev) == 0);

    /* Release at close: handles dropped, postclose ran. */
    unsigned postcloses = ciuki_test_postcloses;
    CHECK(!linuxdrm_close(second) && ciuki_test_postcloses == postcloses + 1);
    CHECK(!linuxdrm_close(primary) && ciuki_test_objects == 0);
    CHECK(info(render).objects == 0);
    CHECK(!linuxdrm_close(render));
    CHECK(ciuki_test_fences_pending() == 1);       /* the GPU still owns it */
    printf("close: drm_release dropped every handle (objects freed), postclose per file PASS\n");
    while (ciuki_test_fences_pending()) {
        for (int n = 0; n < 1000; n++) CHECK(linuxdrm_poll(dev) == 0);
        if (steps > 2000000) break;
    }
    CHECK(!ciuki_test_fences_pending() && linuxdrm_poll(dev) == 0);

    CHECK(ciuki_adapter_tests(dev) == 0);

    struct linuxdrm_stats st = stats();
    CHECK(st.files_open == 0 && st.bugs == 0 && st.hangs == 0 && st.quarantined == 0);
    CHECK(!linuxdrm_unbind(dev) && !linuxdrm_bound());
    dev = NULL;                   /* freed by the unbind */
    uint64_t live1 = stats().allocations_live;
    printf("unbind: drm_dev_unregister/put, devres, no allocation left (%llu before bind, %llu after) %s\n",
           (unsigned long long)live0, (unsigned long long)live1, live1 <= live0 + 1 ? "PASS" : "FAIL");
    CHECK(live1 <= live0 + 1);    /* + the current pid object, which the task keeps */
}

static void devm_device(void)
{
    struct linuxdrm_owner owner = { .size = sizeof(owner), .name = "0000:01:00.0" };
    uint64_t live0 = stats().allocations_live;
    CHECK(!linuxdrm_bind(&ciuki_test_module_devm, &owner, &dev));
    struct linuxdrm_file *f;
    CHECK(!linuxdrm_open(dev, 50, 0, &f));
    uint32_t h = create(f, 65536);
    (void)h;
    CHECK(info(f).is_master && ciuki_test_objects == 1);
    CHECK(!linuxdrm_close(f) && ciuki_test_objects == 0);
    CHECK(!linuxdrm_unbind(dev));
    dev = NULL;
    CHECK(stats().allocations_live <= live0 + 1);
    printf("devm probe: devm_drm_dev_alloc + drm_dev_register in the module's probe, devres frees the device at unbind PASS\n");
}

static void bug_path(void)
{
    struct linuxdrm_owner owner = { .size = sizeof(owner), .name = "0000:01:00.0" };
    CHECK(!linuxdrm_bind(&ciuki_test_module, &owner, &dev));
    struct linuxdrm_file *f;
    CHECK(!linuxdrm_open(dev, 60, 0, &f));
    uint32_t h = create(f, 4096);
    (void)h;
    CHECK(XIOCTL(f, DRM_IOCTL_CIUKITEST_BUG, 0) == -5);
    struct linuxdrm_stats st = stats();
    CHECK(st.bugs == 1 && st.quarantined == 1 && linuxdrm_quarantined(dev) && strstr(st.last_bug, "test_driver.c"));
    CHECK(strstr(last_log, "BUG at test_driver.c"));
    CHECK(XIOCTL(f, DRM_IOCTL_CIUKITEST_INFO, ualloc(64)) == -5);
    CHECK(linuxdrm_poll(dev) == -5 && linuxdrm_close(f) == -5 && linuxdrm_unbind(dev) == -16);
    struct linuxdrm_file *g;
    CHECK(linuxdrm_open(dev, 61, 0, &g) == -5);
    CHECK(ciuki_test_objects == 1);      /* retained */
    /* The unwind released the mutex the handler held: the layer still
     * runs other operations. */
    unsigned passed, failed;
    CHECK(!ciuki_run_kunit(&passed, &failed) && passed == 19);
    printf("BUG(): quarantine + unwind (-EIO), mutex released, later requests -EIO, close/unbind refused, objects retained, layer usable PASS\n");
}

static void hang_path(void)
{
    struct linuxdrm_owner owner = { .size = sizeof(owner), .name = "0000:01:00.0" };
    CHECK(!linuxdrm_bind(&ciuki_test_module, &owner, &dev));
    struct linuxdrm_file *f;
    CHECK(!linuxdrm_open(dev, 70, 0, &f));
    uint32_t h = create(f, 4096);
    uint32_t fe = ualloc(sizeof(struct drm_ciukitest_fence)), wa = ualloc(sizeof(struct drm_ciukitest_wait));
    ((struct drm_ciukitest_fence *)uptr(fe))->handle = h;
    ((struct drm_ciukitest_fence *)uptr(fe))->steps = 100000000;
    CHECK(XIOCTL(f, DRM_IOCTL_CIUKITEST_FENCE, fe) == 0);
    ((struct drm_ciukitest_wait *)uptr(wa))->handle = h;
    uint64_t t0 = clock_ns;
    CHECK(XIOCTL(f, DRM_IOCTL_CIUKITEST_HANG, wa) == -110);
    uint64_t waited = clock_ns - t0;
    if (!(waited >= 10000000000ull && waited < 11000000000ull)) fprintf(stderr,"hung fence wait: actual=%llu ns\n",(unsigned long long)waited);
    CHECK(waited >= 10000000000ull && waited < 11000000000ull);
    struct linuxdrm_stats st = stats();
    CHECK(st.hangs == 1 && linuxdrm_quarantined(dev) && strstr(last_log, "hung wait"));
    CHECK(XIOCTL(f, DRM_IOCTL_CIUKITEST_INFO, ualloc(64)) == -5);
    printf("untimed wait on a fence that never signals: bounded to %llu ms, -ETIMEDOUT, device quarantined PASS\n",
           (unsigned long long)(waited / 1000000ull));
}

static void io_fault_path(void)
{
    CHECK(ciuki_test_io_outside() == -5); /* no entry frame: error, no trap */
    CHECK(!linuxdrm_bind(&ciuki_test_module,
                        &(struct linuxdrm_owner){.size = sizeof(struct linuxdrm_owner)}, &dev));
    struct linuxdrm_file *f;
    CHECK(!linuxdrm_open(dev, 60, 0, &f));
    (void)create(f, 4096);
    CHECK(linuxdrm_call(ciuki_test_io_fault, f) == -5);
    struct linuxdrm_stats st = stats();
    CHECK(!st.bugs && !st.hangs && st.quarantined == 1 && linuxdrm_quarantined(dev));
    CHECK(!ciuki_test_io_after && ciuki_test_objects == 1 && strstr(st.last_bug, "pci_config_read"));
    CHECK(linuxdrm_poll(dev) == -5 && linuxdrm_close(f) == -5 && linuxdrm_unbind(dev) == -16);
    unsigned passed, failed;
    CHECK(!ciuki_run_kunit(&passed, &failed) && passed == 19);
    puts("I/O fault: non-panicking EIO unwind, no continued driver access, locks released, backing retained PASS");
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "main";
    setvbuf(stdout, NULL, _IONBF, 0);
    CHECK(linuxdrm_bind(&ciuki_test_module, &(struct linuxdrm_owner){ .size = sizeof(struct linuxdrm_owner) }, &dev) == -19);
    CHECK(!linuxdrm_init(&platform));
    CHECK(linuxdrm_init(&platform) == -16);
    int callback_result=ciuki_test_kmod_callbacks();
    if(callback_result)fprintf(stderr,"callback scan failed at line %d\n",-callback_result);
    CHECK(!callback_result);
    /* The new completion tests advance two 50 us steps. Align this fake
     * clock to a jiffy before the existing exact 10 s hang measurement. */
    clock_ns=(clock_ns+999999)/1000000*1000000;
    puts("layer callbacks: queued/active scans, sync cancellation, no-rearm shutdown, device lifetime PASS");
    /* fx-patwc: the modules' arch_phys_wc_add/del reach the platform; del
     * forwards only handles >= 1 (Linux: 0 and errors do nothing). */
    CHECK(linuxdrm_phys_wc_add(0xa0000000u, 64u << 20) == 1002 && linuxdrm_phys_wc_add(0xa0100000u, 4096) == -28);
    linuxdrm_phys_wc_del(0); linuxdrm_phys_wc_del(-28);
    CHECK(wc_adds == 2 && wc_dels == 0);
    linuxdrm_phys_wc_del(1002);
    CHECK(wc_dels == 1 && wc_deleted == 1002);
    puts("layer arch_phys_wc_add/del (fx-patwc): forwarded, 0 and errors not deleted PASS");
    /* fx-radeonops row 4: linuxdrm_stolen_memory forwards the range, records
     * the class or the reason, and accepts only a 0 answer. */
    stolen_answer = 0; stolen_reason = "e820_reserved";
    CHECK(linuxdrm_stolen_memory("radeon", 0x0c000000u, 64u << 20) == 0 && stolen_calls == 1 &&
          stolen_base == 0x0c000000u && stolen_bytes == (64u << 20) &&
          !strcmp(last_log, "[linuxdrm] stolen memory accepted module=radeon base=0xc000000 bytes=67108864 "
                            "class=e820_reserved"));
    stolen_answer = -13; stolen_reason = "e820_ram";
    CHECK(linuxdrm_stolen_memory("nouveau", 0x1c000000u, 32u << 20) == -13 && stolen_calls == 2 &&
          !strcmp(last_log, "[linuxdrm] stolen memory refused module=nouveau base=0x1c000000 bytes=33554432 "
                            "reason=e820_ram error=-13"));
    stolen_answer = 1; stolen_reason = NULL;
    CHECK(linuxdrm_stolen_memory(NULL, 0x0c000000u, 4096) == -22 && stolen_calls == 3 &&
          !strcmp(last_log, "[linuxdrm] stolen memory refused module=? base=0xc000000 bytes=4096 "
                            "reason=unknown error=-22"));
    puts("layer stolen memory (fx-radeonops row 4): range forwarded, class/reason recorded, positive answers "
         "refused -EINVAL PASS");
    if (!strcmp(mode, "main")) {
        int dmi_result = ciuki_dmi_tests();
        if (dmi_result) fprintf(stderr, "DMI fixture failed at line %d\n", -dmi_result);
        CHECK(!dmi_result);
        int acpi_result = ciuki_acpi_tests();
        if (acpi_result) fprintf(stderr, "ACPI services failed at line %d\n", -acpi_result);
        CHECK(!acpi_result);
        puts("layer ACPI (fx-intelops): firmware memremap, notifier chain order/stop/queue bound PASS");
        acpi_result = ciuki_acpi_node_tests();
        if (acpi_result) fprintf(stderr, "ACPI device nodes failed at line %d\n", -acpi_result);
        CHECK(!acpi_result);
        puts("layer ACPI nodes (fx-intelops round 2): AcpiWalkNamespace order/depth/terminate/refusals, acpi_device ids "
             "and LNXVIDEO, PCI companions (_STA scoring, root-bus _HID, behind a bridge), video_detect.c video/native, "
             "_DSM and WMI evaluation with relocation PASS");
        int bl_result = ciuki_backlight_tests();
        if (bl_result) fprintf(stderr, "backlight class failed at line %d\n", -bl_result);
        CHECK(!bl_result);
        puts("layer backlight class (fx-intelops round 2, addendum 2): register/notifier/get_by_name/get_by_type, first "
             "device published, requests applied at the owner's deferred work (newest wins, held binding waits, no held "
             "mutex), range answer, force_update report, unregister publishes the next, refused publication, "
             "quarantine -EIO, release of module leftovers PASS");
        upstream_suites();
        bind_refusals();
        generic_device();
        devm_device();
    } else if (!strcmp(mode, "acpi-none")) {
        int r = ciuki_acpi_none_tests();
        if (r) fprintf(stderr, "ACPI acpi-none failed at line %d\n", -r);
        CHECK(!r);
        puts("layer ACPI nodes never settled: empty namespace recorded once, video_detect.c vendor then native PASS");
    } else if (!strcmp(mode, "acpi-quirk")) {
        int r = ciuki_acpi_quirk_tests();
        if (r) fprintf(stderr, "ACPI acpi-quirk failed at line %d\n", -r);
        CHECK(!r);
        puts("layer ACPI video_detect.c DMI quirk (force vendor) over ACPI video and Windows 8 PASS");
    } else if (!strcmp(mode, "bug")) {
        bug_path();
    } else if (!strcmp(mode, "hang")) {
        hang_path();
    } else if (!strcmp(mode, "iofault")) {
        io_fault_path();
    } else {
        fprintf(stderr, "unknown mode %s\n", mode);
        return 2;
    }
    printf("linuxdrm %s: %llu wait steps, %u records PASS\n", mode, (unsigned long long)steps, logs);
    return 0;
}
