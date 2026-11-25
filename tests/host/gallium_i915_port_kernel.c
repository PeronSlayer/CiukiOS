/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 4 (gen3, P6): the real kernel behind the seam of
 * tests/host/gallium_i915_kernel.h for the end-to-end test
 * (tests/host/test_gallium_i915_e2e.py): the Linux v6.1.100 i915 module port
 * on the shared linuxdrm layer (the host build of tests/host/test_i915_port.py
 * kernel_side), bound to the gen2/gen3 GPU model of i915_gpu_model.h, with
 * one open layer file per kernel.
 *
 * gallium_i915_kernel_open: the model reset for the chip, the layer's
 * platform installed once (the model's PLATFORM), i915_port_create with the
 * model's lease (gen3: the platform-reserved chipset flush page, decision
 * 5), linuxdrm_open. The one ioctl entry is the CiukiOS adapter's path for a
 * client's CONTROL_REF (linuxdrm/adapter.c): the argument copied in
 * (_IOC_SIZE bytes), linuxdrm_ioctl with this process's memory as the user
 * copies, linuxdrm_ioctl_out's bytes copied back (also after an error, as
 * drm_ioctl does). CG_DRM_IOCTL_PRESENT is served as the kernel platform's
 * present hook serves it (intel2d/i915_platform.c): GEM_PREAD of the
 * client's object into the scanout (i915_port_pread), row by row, after
 * which the client touches no plane; with GALLIUM_I915_KERNEL_NO_PRESENT it
 * answers -ENOTTY (a kernel without the request). close: linuxdrm_close,
 * i915_port_destroy (proven idle, every window entry and register put back,
 * every page returned: the model's check_handback). renders = 1: the
 * batches run on the model, so the test checks pixels.
 *
 * A chip the port cannot bind on this model (outside the gen2/gen3 classes
 * it emulates) or the kernel does not admit (945GME: the module binds only
 * the four gen3 chips of lead decision 3, device.c gen3_id) gets a kernel
 * whose every request fails with -ENODEV, which
 * the client's family refuses before any object exists (the test's
 * refused() cases need only that). */
#include "i915_gpu_model.h"
#include "gallium_i915_kernel.h"
#include <drm/i915_drm.h>

#define SHIM_SCAN_BYTES (1024u * 1024u)
struct shim {
    struct i915_port *port;
    struct linuxdrm_file *file;
    uint32_t pci;
    unsigned flags;
    unsigned live, presents;
    bool bound;
};
static unsigned char *shim_scan;            /* the leased scanout the present writes (the platform's fb) */

static int u_read(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes)
{
    (void)ctx;
    if (!address) return -EFAULT;
    memcpy(dst, (const void *)(uintptr_t)address, bytes);
    return 0;
}
static int u_write(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes)
{
    (void)ctx;
    if (!address) return -EFAULT;
    memcpy((void *)(uintptr_t)address, src, bytes);
    return 0;
}
static const struct linuxdrm_user USER = { NULL, u_read, u_write };
/* The present's sink: only addresses inside the scanout (i915_platform.c). */
static int scan_read(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes)
{
    (void)ctx; (void)dst; (void)address; (void)bytes;
    return -EFAULT;
}
static int scan_write(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes)
{
    (void)ctx;
    uintptr_t first = (uintptr_t)shim_scan, end = first + SHIM_SCAN_BYTES;
    if (address < first || address > end || bytes > end - (uintptr_t)address) return -EFAULT;
    memcpy((void *)(uintptr_t)address, src, bytes);
    return 0;
}
static const struct linuxdrm_user SCAN = { NULL, scan_read, scan_write };

/* struct cg_drm_present (sdk/gallium/cg_drm.h), restated: abi.h
 * struct ciuki_drm_present, 6 u32 (test_vmwgfx_port.py present_record
 * checks the two agree). */
struct cg_drm_present_record { uint32_t handle, offset, pitch, width, height, cpp; };
static int present(struct shim *s, const struct cg_drm_present_record *p);

static int shim_ioctl(void *ctx, unsigned long request, void *arg)
{
    struct shim *s = ctx;
    uint32_t cmd = (uint32_t)request, n = _IOC_SIZE(cmd);
    if (!s->bound) return -ENODEV;
    if (cmd == 0x40184303u) {                                  /* CG_DRM_IOCTL_PRESENT (cg_drm.h, abi.h) */
        if (s->flags & GALLIUM_I915_KERNEL_NO_PRESENT) return -ENOTTY;
        return present(s, arg);
    }
    unsigned char *copy = calloc(1, n ? n : 1);
    if (!copy) return -ENOMEM;
    if (n) memcpy(copy, arg, n);
    int e = linuxdrm_ioctl(s->file, cmd, copy, n, (linuxdrm_u64)(uintptr_t)arg, &USER);
    uint32_t out = linuxdrm_ioctl_out(linuxdrm_bound(), cmd, n);
    if (out) memcpy(arg, copy, out);
    if (!e && cmd == DRM_IOCTL_I915_GEM_CREATE) s->live++;
    if (!e && cmd == DRM_IOCTL_GEM_CLOSE) s->live--;
    free(copy);
    if (M.error) { fprintf(stderr, "gallium e2e: model error %s after request %08x\n", M.error, cmd); exit(1); }
    return e;
}

static int present(struct shim *s, const struct cg_drm_present_record *p)
{
    if (!p->width || !p->height || !p->cpp || (uint64_t)p->width * p->cpp > p->pitch) return -EINVAL;
    uint32_t row = p->width * p->cpp;
    if ((uint64_t)row * p->height > SHIM_SCAN_BYTES) return -EINVAL;
    for (uint32_t y = 0; y < p->height; y++) {
        int e = i915_port_pread(s->file, p->handle, (uint64_t)p->offset + (uint64_t)y * p->pitch, row,
                                (uint64_t)(uintptr_t)(shim_scan + (size_t)y * row), &SCAN);
        if (e) return e;
    }
    s->presents++;
    return 0;
}

static unsigned shim_live(void *ctx) { return ((struct shim *)ctx)->live; }

static void shim_close(void *ctx)
{
    struct shim *s = ctx;
    if (s->bound) {
        CHECK(!linuxdrm_close(s->file));
        int e = i915_port_destroy(s->port);
        if (e) { fprintf(stderr, "gallium e2e: destroy %04x: %d %s %s\n", s->pci, e, M.error ? M.error : "-", M.lastlog); exit(1); }
        if (M.allocs != M.frees) model_dump_live();     /* diagnosis before check_handback's verdict */
        check_handback();
    }
    free(s);
}

static uint16_t bridge_of(uint32_t pci)
{
    switch (pci) {
    case 0x2582: return 0x2580;   /* 915G */
    case 0x2592: return 0x2590;   /* 915GM */
    case 0x2772: return 0x2770;   /* 945G */
    case 0x27a2: return 0x27a0;   /* 945GM */
    case 0x27ae: return 0x27ac;   /* 945GME */
    case 0x3582: return 0x3580;   /* 855GM */
    default: return 0;
    }
}

int gallium_i915_kernel_open(struct gallium_i915_kernel *k, uint32_t pci_device, unsigned flags)
{
    struct shim *s = calloc(1, sizeof(*s));
    if (!s) return -ENOMEM;
    s->pci = pci_device;
    s->flags = flags;
    k->ioctl = shim_ioctl;
    k->live_objects = shim_live;
    k->close = shim_close;
    k->ctx = s;
    k->renders = 1;
    if (!M.window) {
        M.window = aligned_alloc(4096, (WINDOW_PAGES + OWNER_PAGES) * 4096u);
        M.scan = aligned_alloc(4096, SCAN_BYTES);
        shim_scan = aligned_alloc(4096, SHIM_SCAN_BYTES);
        CHECK(M.window && M.scan && shim_scan);
    }
    uint16_t bridge = bridge_of(pci_device);
    if (!bridge) return 0;                                      /* not a chip the model emulates: unbound */
    bool gen3 = pci_device != 0x3582;
    model_platform_init();                                      /* once, before the counters of model_reset */
    model_reset((uint16_t)pci_device, bridge, gen3);
    struct i915_port_config cfg = config((uint16_t)pci_device, bridge, gen3);
    int e = i915_port_create(&IO, &cfg, &s->port);
    /* The kernel admits the gen3 chips of lead decision 3 only (device.c
     * gen3_id): a 945GME (0x27ae) is refused before the bind, -ENODEV, with
     * nothing touched; it then is an unbound kernel, as for G33. */
    if (e == -ENODEV && pci_device == 0x27ae && !M.pte_writes && !M.error) { s->port = NULL; return 0; }
    if (e) { fprintf(stderr, "gallium e2e: create %04x: %d (%s) %s\n", pci_device, e, M.error ? M.error : "-", M.lastlog); exit(1); }
    e = linuxdrm_open(i915_port_device(s->port), 77, 0, &s->file);
    if (e) { fprintf(stderr, "gallium e2e: open %04x: %d %s\n", pci_device, e, M.lastlog); exit(1); }
    s->bound = true;
    return 0;
}
