/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: the seam of the shared Linux v6.1.100 DRM service
 * layer (docs/design/gpu-platform-complete.md, sections 4.1, 4.2 and 5).
 *
 * The layer (the upstream DRM core units of third_party/linux-drm-6.1.100,
 * compiled unchanged against include/ciuki_linuxdrm.h, plus port.c and
 * device.c) is linked into one relocatable object by
 * scripts/linuxdrm_combine.py: the seam below keeps its names; every
 * Linux name the layer defines (drm_gem_*, drm_mm_*, dma_fence_*, idr_*,
 * ...) is renamed into the linuxdrm__ namespace in that object and in each
 * whole-module object that links against it, so no Linux name ever meets
 * a kernel symbol or another port's private copy.
 *
 * This header is freestanding and names no Linux type except as an
 * incomplete struct: it is included by the CiukiOS adapter (adapter.c,
 * the V/drm/drm.h driver) as well as by the Linux side. The Linux
 * struct drm_driver is struct drm_driver_linux here (the shared headers
 * rename it; CiukiOS owns struct drm_driver in V/drm/drm.h).
 *
 * Execution model: one layer operation at a time (the render3d service
 * reservation, or a host test). Every seam function below is an entry: it
 * establishes the unwind frame of BUG()/hung waits, checks the bound
 * device's quarantine, and on leaving runs due timers, work items and RCU
 * callbacks (include/ciuki_linuxdrm.h, header comment). */
#ifndef CIUKI_LINUXDRM_H
#define CIUKI_LINUXDRM_H
#ifndef CIUKI_LINUXDRM_LINUX_H   /* the Linux side has the kernel's uintN_t */
#include <stdint.h>
#endif
#include <stddef.h>

/* 64-bit values of the seam: the same C type on both sides (the Linux
 * side's 64-bit type is unsigned long long, a host libc's may be unsigned
 * long), so calls through the platform pointers match exactly. */
typedef unsigned long long linuxdrm_u64;

/* Platform services, installed once by linuxdrm_init. alloc returns memory
 * aligned to at least 8 bytes or NULL (never sleeps on the frame path);
 * now_ns is monotonic; delay_us busy-waits; step is one wait step of the
 * owner (its polled interrupt service; on the host: the device model
 * advances), may be NULL; log takes one bounded record line. dma_alloc and
 * dma_free (round 3: TTM pages, doc 4.6) give one pinned, coherent 4 KiB
 * page below 4 GiB and its bus address; NULL until the DMA service lands.
 * unmap revokes every client mapping of [offset, offset + bytes) of the
 * address space `mapping` (doc 4.3; drm_vma_node_unmap), may be NULL while
 * no client mapping exists. */
struct linuxdrm_platform {
    void *ctx;
    void *(*alloc)(void *ctx, size_t bytes);
    void (*free)(void *ctx, void *p);
    linuxdrm_u64 (*now_ns)(void *ctx);
    void (*delay_us)(void *ctx, unsigned us);
    void (*step)(void *ctx);
    void (*log)(void *ctx, const char *line);
    void *(*dma_alloc)(void *ctx, uint32_t *bus);
    void (*dma_free)(void *ctx, void *page, uint32_t bus);
    void (*unmap)(void *ctx, const void *mapping, linuxdrm_u64 offset, linuxdrm_u64 bytes);
};

/* The calling process's memory for one ioctl (V/drm/drm.h drm_user_copy,
 * restated so this header needs no framework header): read is
 * copy_from_user, write is copy_to_user, 0 or -EFAULT. */
struct linuxdrm_user {
    void *ctx;
    int (*read)(void *ctx, void *dst, uint32_t address, uint32_t bytes);
    int (*write)(void *ctx, uint32_t address, const void *src, uint32_t bytes);
};

/* The display owner's view of the device the module drives (doc 4.1).
 * size is sizeof(struct linuxdrm_owner) of the caller (later rounds only
 * append fields). bar[]/bar_bytes[] are the PCI bus addresses and sizes,
 * bar_map[] the owner's CPU mappings of them (NULL: not mapped; the
 * module's ioremap of a BAR returns this mapping). vram_first/vram_bytes
 * is the VRAM range the owner reserved for 3D (render3d heap_first ..
 * heap_end, TTM_PL_VRAM, doc 4.4); scanout, cursor and 2D reservations stay
 * outside it. ram_budget bounds the module's system/TT pages. irq is the
 * PCI INTx line (0: none; polled mode is a full mode, doc 4.7). */
struct linuxdrm_owner {
    uint32_t size;
    const char *name;
    uint16_t vendor, device, subsystem_vendor, subsystem_device;
    uint8_t revision, bus, slot, function;
    uint32_t pci_class;
    uint32_t bar[6], bar_bytes[6];
    void *bar_map[6];
    uint32_t irq;
    uint32_t vram_first, vram_bytes;
    uint32_t ram_budget;
};

/* Services a module needs (struct linuxdrm_module.services). Round 2
 * provides GEM, files, ioctl dispatch, fences and the KUnit-tested core
 * libraries; a bind that names a service still missing fails with
 * -EOPNOTSUPP and a record, never a partial bind. */
#define LINUXDRM_SVC_GEM     0x0001u
#define LINUXDRM_SVC_FENCE   0x0002u
#define LINUXDRM_SVC_TTM     0x0004u   /* round 3 */
#define LINUXDRM_SVC_AGP     0x0008u   /* round 3 */
#define LINUXDRM_SVC_IRQ     0x0010u   /* round 3 */
#define LINUXDRM_SVC_VBLANK  0x0020u   /* round 3 */
#define LINUXDRM_SVC_KMS     0x0040u   /* decision D3, lanes */
#define LINUXDRM_SVC_FIRMWARE 0x0080u  /* round 3 */
#define LINUXDRM_SVC_ROUND2  (LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE)

struct drm_driver_linux;   /* upstream struct drm_driver (6.1.100) */
struct drm_device;
struct linuxdrm_device;
struct linuxdrm_file;

/* One whole Linux module (doc 4.1). family is ciuki_drm_info.driver
 * (CG_FAMILY_* of sdk/gallium/ciuki_gallium.h). probe is the module's
 * own probe for the owner's function, through the family lane's glue
 * (radeon_pci_probe, vmw_probe, ...): it allocates and registers its
 * drm_device with the upstream drm_dev_alloc/devm_drm_dev_alloc and
 * drm_dev_register, which the layer runs unchanged (drm_drv.c); remove
 * undoes it (drm_dev_unregister, drm_dev_put). A NULL probe makes the
 * layer allocate and register a device for `driver` itself, for modules
 * whose probe is only that. */
struct linuxdrm_module {
    const char *name;
    uint32_t family;
    const struct drm_driver_linux *driver;
    const char *const *firmware;
    uint32_t services;
    int (*probe)(struct linuxdrm_device *, const struct linuxdrm_owner *);
    void (*remove)(struct linuxdrm_device *);
};

/* Once, before the first bind: installs the platform and runs the core's
 * own initialisation (radix_tree_init, drm_core_init). 0 or -errno. */
int linuxdrm_init(const struct linuxdrm_platform *);
/* Binds the module to the owner's device: the module's probe (or the
 * generic device), which must leave exactly one registered drm_device.
 * One bound device at a time (one display owner per boot). */
int linuxdrm_bind(const struct linuxdrm_module *, const struct linuxdrm_owner *, struct linuxdrm_device **);
/* -EBUSY while a file is open; otherwise remove, devres release, the
 * device's last reference and every allocation of the bind. */
int linuxdrm_unbind(struct linuxdrm_device *);
/* The bound device (NULL: none), for the adapter's control_out. */
struct linuxdrm_device *linuxdrm_bound(void);
/* For the module's probe glue: the drm_device it registered (NULL before). */
struct drm_device *linuxdrm_drm_device(const struct linuxdrm_device *);
/* The owner's function as Linux's struct device (the probe's &pdev->dev:
 * the parent of devm_drm_dev_alloc/drm_dev_alloc; its devres actions run
 * at unbind). */
struct device;
struct device *linuxdrm_parent_device(struct linuxdrm_device *);
/* The owner the device was bound with (for the module's probe glue). */
const struct linuxdrm_owner *linuxdrm_owner_of(const struct linuxdrm_device *);

/* A client file: the chrdev open of Linux (drm_stub_open: the minor, the
 * driver's file_operations, their open, i.e. drm_open) on the primary
 * minor, or on the render minor when render is nonzero and the driver has
 * DRIVER_RENDER. pid names the client in drm_file.pid. */
int linuxdrm_open(struct linuxdrm_device *, uint32_t pid, int render, struct linuxdrm_file **);
/* The file's release (fops->release, i.e. drm_release: postclose, GEM
 * handles, master). A failure (an unwound release) keeps the file. */
int linuxdrm_close(struct linuxdrm_file *);
/* One ioctl on the file through the driver's file_operations
 * (unlocked_ioctl, i.e. drm_ioctl or the driver's wrapper of it), with
 * Linux v6.1.100 semantics. argument is the kernel's copy of the caller's
 * argument (argument_bytes, which must equal _IOC_SIZE(cmd)) taken from
 * argument_address; upstream drm_ioctl's copy_from_user/copy_to_user of
 * the argument use that copy, every other user pointer goes through user.
 * 0 or -errno (upstream's). GEM_FLINK and GEM_OPEN (global buffer names)
 * are refused with -EOPNOTSUPP before dispatch, and GET_CAP answers 0 for
 * PRIME and syncobj, which the layer refuses (doc 4.2, section 3). */
int linuxdrm_ioctl(struct linuxdrm_file *, uint32_t cmd, void *argument, uint32_t argument_bytes,
                   uint32_t argument_address, const struct linuxdrm_user *user);
/* The bytes of the argument the last linuxdrm_ioctl of cmd wrote back:
 * upstream drm_ioctl's copy_to_user of out_size bytes of its kdata after
 * the handler (also after a handler error), which lands in the transport's
 * copy; 0 when the call never reached drm_ioctl's copy, for another
 * command, or when argument_bytes is not _IOC_SIZE(cmd). Consumed by the
 * call (the transport asks once, right after the ioctl, under the same
 * service reservation); no entry frame. */
uint32_t linuxdrm_ioctl_out(const struct linuxdrm_device *, uint32_t cmd, uint32_t argument_bytes);
/* Runs fn(arg) as one layer operation (entry frame, deferred work and RCU
 * callbacks at the end), for module glue that runs Linux code outside a
 * bind (a library unit's module_init) and for host tests. Returns fn's
 * result, or -EIO/-ETIMEDOUT when it was unwound (BUG, hung wait). */
int linuxdrm_call(int (*fn)(void *), void *arg);
/* Polled progress: the owner's step, due timers, irq work and work items.
 * Nonzero (-EIO) once the device is quarantined. */
int linuxdrm_poll(struct linuxdrm_device *);
int linuxdrm_quarantined(const struct linuxdrm_device *);

struct linuxdrm_stats {
    linuxdrm_u64 operations, ioctls, opens, closes, polls;
    linuxdrm_u64 allocations_live, bytes_live, allocation_failures;
    uint32_t bugs, warns, hangs, records, records_dropped;
    uint32_t files_open, quarantined;
    char last_bug[64];
};
/* Process-wide counters of the layer, plus the device's (may be NULL). */
void linuxdrm_get_stats(const struct linuxdrm_device *, struct linuxdrm_stats *);
#endif
