/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gap61 (G5): the Linux kernel services that the unmodified Linux v4.4
 * DRI1 radeon module (drivers/gpu/drm/radeon/radeon_{cp,state,mem,irq}.c,
 * radeon_drv.h, drm_buffer.[ch]) and drivers/gpu/drm/ati_pcigart.c call.
 * Every <linux/...> and <drm/...> header those files include resolves to a
 * one-line header in this directory that includes this file, except the
 * vendored upstream headers (drm/radeon_drm.h, drm/ati_pcigart.h).
 *
 * Register access goes through the map's private port (verifier register
 * file or the owner's bounded MMIO callbacks); memory services (kmalloc,
 * DMA pages, firmware) are implemented by ../port.c. No PCI discovery,
 * Linux fd or user mapping is provided. Since fx-legacydrm the transport's
 * interrupt (request_irq, wait queues, vblank) is the shared DRI1 core of
 * src/kernel/drivers/video/drm/dri1_irq.h. Freestanding: only compiler
 * headers, never the host or kernel libc headers.
 * Semantics follow Linux v4.4; differences are stated next to each item and
 * in docs/validation/fx-gap61-gpufam.md. */
#ifndef CIUKI_RADEON_LINUX_H
#define CIUKI_RADEON_LINUX_H
#ifndef __KERNEL__
#define __KERNEL__ 1
#endif
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <limits.h>

/* ---- linux/types.h, linux/compiler.h ------------------------------------ */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
typedef signed char s8; typedef short s16; typedef int s32; typedef long long s64;
typedef u8 __u8; typedef u16 __u16; typedef u32 __u32; typedef u64 __u64;
typedef s8 __s8; typedef s16 __s16; typedef s32 __s32; typedef s64 __s64;
typedef uint32_t __le32;
typedef uint32_t __be32;
/* i686 kernel ABI: 32-bit DMA, bus and resource addresses. */
typedef uint32_t dma_addr_t;
typedef uintptr_t resource_size_t; /* map offsets are kernel virtual addresses (PCI GART) */
typedef unsigned int gfp_t;
typedef struct { int counter; } atomic_t;
typedef int irqreturn_t;
#define IRQ_NONE 0
#define IRQ_HANDLED 1
#define __iomem
#define __user
#define __force
#define __init
#define __exit
#define __must_check
#define __maybe_unused __attribute__((unused))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#ifndef __LITTLE_ENDIAN
#define __LITTLE_ENDIAN 1234 /* i686 only */
#endif
#define IS_ENABLED(option) 0 /* CONFIG_AGP and friends: the port forces PCI GART */
#define CONFIG_DRM_RADEON_UMS 1

/* ---- errno ---------------------------------------------------------------- */
#ifndef EPERM
#define EPERM 1
#endif
#ifndef EINTR
#define EINTR 4
#endif
#ifndef EIO
#define EIO 5
#endif
#ifndef EAGAIN
#define EAGAIN 11
#endif
#ifndef ENOMEM
#define ENOMEM 12
#endif
#ifndef EFAULT
#define EFAULT 14
#endif
#ifndef EBUSY
#define EBUSY 16
#endif
#ifndef ENODEV
#define ENODEV 19
#endif
#ifndef EINVAL
#define EINVAL 22
#endif
#ifndef ENOSPC
#define ENOSPC 28
#endif
#ifndef EOPNOTSUPP
#define EOPNOTSUPP 95
#endif
#define MAX_ERRNO 4095
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-MAX_ERRNO)
#define PTR_ERR(p) ((long)(intptr_t)(p))
#define ERR_PTR(e) ((void *)(intptr_t)(e))

/* ---- string, kernel.h ----------------------------------------------------- */
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
#define PAGE_SIZE 4096u
#define PAGE_SHIFT 12
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define max_t(t, a, b) ((t)(a) > (t)(b) ? (t)(a) : (t)(b))
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
/* linux/list.h iteration over the intrusive next/prev lists radeon_mem.c keeps. */
#define list_for_each(pos, head) for ((pos) = (head)->next; (pos) != (head); (pos) = (pos)->next)
struct file;
#define BUG_ON(c) ((void)(c))
#define WARN_ON(c) (c)
#define KERN_ERR ""
#define KERN_INFO ""
#define printk(...) ((void)0)
#define pr_err(...) ((void)0)
#define DRM_DEBUG(...) ((void)0)
#define DRM_ERROR(...) ((void)0)
#define DRM_INFO(...) ((void)0)
#define DRM_CURRENTPID 0
#define EXPORT_SYMBOL(s)
#define MODULE_FIRMWARE(n)
#define GFP_KERNEL 0u
#define HZ 1000
/* linux/log2.h for the power-of-two ring sizes the port passes. */
static inline unsigned long order_base_2(unsigned long n)
{
    unsigned long bits = 0;
    while ((1ul << bits) < n) bits++;
    return bits;
}
/* 32-bit dma_addr_t: the 32-bit mask is the only one the port passes. */
#define DMA_BIT_MASK(n) ((n) >= 32 ? 0xffffffffu : ((1u << (n)) - 1u))
#define upper_32_bits(n) ((u32)(((u64)(n)) >> 32))
#define lower_32_bits(n) ((u32)(n))

/* ---- byte order ------------------------------------------------------------ */
#define cpu_to_le32(v) ((u32)(v))
#define le32_to_cpu(v) ((u32)(v))
static inline u32 be32_to_cpup(const __be32 *p)
{
    const u8 *v = (const void *)p;
    return (u32)v[0] << 24 | (u32)v[1] << 16 | (u32)v[2] << 8 | v[3];
}

/* ---- atomics, barriers, delays -------------------------------------------- */
#define atomic_inc(a) (++(a)->counter)
#define atomic_read(a) ((a)->counter)
#define atomic_set(a, v) ((a)->counter = (v))
#define mb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define wmb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define DRM_MEMORYBARRIER() mb()
struct ciuki_radeon_port;
void ciuki_radeon_udelay(unsigned);
#define udelay(n) ciuki_radeon_udelay(n)
#define DRM_UDELAY(n) ciuki_radeon_udelay(n)
/* x86 ati_pcigart.c flushes the CPU caches after writing the table. */
void ciuki_radeon_wbinvd(void);
#define wbinvd() ciuki_radeon_wbinvd()

/* ---- memory ---------------------------------------------------------------- */
/* kmalloc/kfree are the owner's bounded allocator (ciuki_radeon_kmalloc in
 * port.c); allocations fail cleanly instead of sleeping. */
void *ciuki_radeon_kmalloc(size_t);
void ciuki_radeon_kfree(const void *);
#define kmalloc(n, f) ciuki_radeon_kmalloc(n)
static inline void *ciuki_radeon_kzalloc(size_t n)
{
    void *p = ciuki_radeon_kmalloc(n);
    if (p) memset(p, 0, n);
    return p;
}
#define kzalloc(n, f) ciuki_radeon_kzalloc(n)
#define kcalloc(n, s, f) ciuki_radeon_kzalloc((n) * (s))
#define kfree(p) ciuki_radeon_kfree(p)
/* Every "user" pointer of the port points into a copied wire record or a
 * result record the glue registered as a copy window; anything else faults
 * like an unmapped user address (bytes not copied returned). */
unsigned long ciuki_radeon_copy_from(void *, const void *, unsigned long);
unsigned long ciuki_radeon_copy_to(void *, const void *, unsigned long);
#define copy_from_user(d, s, n) ciuki_radeon_copy_from((d), (s), (n))
#define copy_to_user(d, s, n) ciuki_radeon_copy_to((d), (s), (n))
#define DRM_COPY_FROM_USER(d, s, n) copy_from_user(d, s, n)
#define DRM_COPY_TO_USER(d, s, n) copy_to_user(d, s, n)
#define access_ok(type, p, n) 1
#define VERIFY_READ 0
#define VERIFY_WRITE 1

/* ---- DRM UAPI subset (include/uapi/drm/drm.h) ----------------------------- */
typedef unsigned int drm_handle_t;
typedef unsigned int drm_context_t;
#define DRM_IOCTL_BASE 'd'
#define DRM_IO(nr) (nr)
#define DRM_IOR(nr, type) (nr)
#define DRM_IOW(nr, type) (nr)
#define DRM_IOWR(nr, type) (nr)
#define DRM_COMMAND_BASE 0x40
struct drm_clip_rect { unsigned short x1, y1, x2, y2; };
typedef struct drm_clip_rect drm_clip_rect_t;
struct drm_tex_region { unsigned char next, prev, in_use, padding; unsigned int age; };
typedef struct drm_tex_region drm_tex_region_t;
struct drm_hw_lock { volatile unsigned int lock; char padding[60]; };
struct drm_sarea_frame { unsigned int x, y, width, height, fullscreen; };
struct drm_sarea { struct drm_hw_lock lock; struct drm_hw_lock drawable_lock; char drawable_table[2048]; struct drm_sarea_frame frame; drm_context_t dummy_context; };
#define SAREA_MAX 0x2000u
struct drm_dma {
    int context, send_count;
    int __user *send_indices, *send_sizes;
    int flags, request_count, request_size;
    int __user *request_indices, *request_sizes;
    int granted_count;
};

/* ---- DRM legacy core (drm_legacy.h, drmP.h) -------------------------------- */
enum drm_map_type { _DRM_FRAME_BUFFER, _DRM_REGISTERS, _DRM_SHM, _DRM_AGP, _DRM_SCATTER_GATHER, _DRM_CONSISTENT };
enum drm_map_flags { _DRM_RESTRICTED = 1, _DRM_READ_ONLY = 2, _DRM_LOCKED = 4, _DRM_KERNEL = 8,
    _DRM_WRITE_COMBINING = 16, _DRM_CONTAINS_LOCK = 32, _DRM_REMOVABLE = 64, _DRM_DRIVER = 128 };
/* A map's port selects the verifier register file or the owner's MMIO
 * callbacks; handle is the private RAM a non-register map describes. */
struct drm_local_map {
    resource_size_t offset;
    unsigned long size;
    enum drm_map_type type;
    enum drm_map_flags flags;
    void *handle;
    int mtrr;
    struct ciuki_radeon_port *port;
};
typedef struct drm_local_map drm_local_map_t;
u32 ciuki_radeon_read32(struct drm_local_map *, u32);
void ciuki_radeon_write32(struct drm_local_map *, u32, u32);
u8 ciuki_radeon_read8(struct drm_local_map *, u32);
void ciuki_radeon_write8(struct drm_local_map *, u32, u8);
#define DRM_READ32(map, off) ciuki_radeon_read32((map), (u32)(off))
#define DRM_WRITE32(map, off, v) ciuki_radeon_write32((map), (u32)(off), (u32)(v))
#define DRM_READ8(map, off) ciuki_radeon_read8((map), (u32)(off))
#define DRM_WRITE8(map, off, v) ciuki_radeon_write8((map), (u32)(off), (u8)(v))
#define memset_io(d, v, n) memset((d), (v), (n))
struct drm_file;
struct drm_master { void *driver_priv; };
struct drm_file { struct drm_master *master; void *driver_priv; };
struct drm_buf {
    int idx, total, order, used;
    unsigned long offset;
    void *address;
    unsigned long bus_address;
    struct drm_buf *next;
    volatile int waiting, pending;
    struct drm_file *file_priv;
    int context, while_locked;
    int list;
    int dev_priv_size;
    void *dev_private;
};
struct drm_device_dma { struct drm_buf **buflist; int buf_count; };
struct page { dma_addr_t phys; };
struct drm_sg_mem {
    unsigned long handle;
    void *virtual;
    int pages;
    struct page **pagelist;
    dma_addr_t *busaddr;
};
struct drm_dma_handle { dma_addr_t busaddr; void *vaddr; size_t size; };
typedef struct drm_dma_handle drm_dma_handle_t;
struct pci_dev { unsigned short vendor, device; int irq; };
struct dri1_device;
struct drm_device {
    void *dev_private;
    struct drm_device_dma *dma;
    drm_local_map_t *agp_buffer_map;
    unsigned long agp_buffer_token;
    struct drm_sg_mem *sg;
    struct pci_dev *pdev;
    struct drm_master *master;
    int irq_enabled;
    unsigned int max_vblank_count;
    struct ciuki_radeon_port *port;
    /* fx-legacydrm: the shared DRI1 interrupt and vblank core of the
     * transport instance (drm_vblank_init's and drm_legacy_irq_install's
     * state); NULL on the verifier, which has no interrupt. */
    struct dri1_device *vbl;
};
struct drm_ioctl_desc { unsigned int cmd; int flags; int (*func)(struct drm_device *, void *, struct drm_file *); const char *name; };
#define DRM_AUTH 1
#define DRM_MASTER 2
#define DRM_ROOT_ONLY 4
#define DRM_IOCTL_NR(n) (n)
#define DRM_IOCTL_DEF_DRV(ioctl, f, fl) { DRM_##ioctl, fl, f, #ioctl }
/* The port admits one locked client; the dispatcher holds the lease. */
#define LOCK_TEST_WITH_RETURN(dev, file_priv) do { (void)(dev); (void)(file_priv); } while (0)
drm_local_map_t *ciuki_radeon_getsarea(struct drm_device *);
drm_local_map_t *ciuki_radeon_findmap(struct drm_device *, resource_size_t);
#define drm_legacy_getsarea(dev) ciuki_radeon_getsarea(dev)
#define drm_legacy_findmap(dev, off) ciuki_radeon_findmap((dev), (off))
#define drm_legacy_ioremap_wc(map, dev) ((void)(map), (void)(dev))
#define drm_legacy_ioremapfree(map, dev) ((void)(map), (void)(dev))
#define drm_legacy_rmmap(dev, map) ((void)(dev), (void)(map), 0)
#define drm_legacy_rmmap_locked(dev, map) ((void)(dev), (void)(map), 0)
int ciuki_radeon_addmap(struct drm_device *, resource_size_t, unsigned long, int, int, drm_local_map_t **);
#define drm_legacy_addmap(dev, off, size, type, flags, out) ciuki_radeon_addmap((dev), (off), (size), (type), (flags), (out))
#define drm_core_ioremap(map, dev) ((void)(map), (void)(dev))

/* ---- PCI and DMA: one coherent 32-bit x86 owner --------------------------- */
#define PCI_DMA_BIDIRECTIONAL 0
drm_dma_handle_t *ciuki_radeon_pci_alloc(struct drm_device *, size_t, size_t);
void ciuki_radeon_pci_free(struct drm_device *, drm_dma_handle_t *);
#define drm_pci_alloc(dev, n, align) ciuki_radeon_pci_alloc((dev), (n), (align))
#define drm_pci_free(dev, h) ciuki_radeon_pci_free((dev), (h))
/* ati_pcigart.c passes dev->pdev; the page list belongs to dev->sg. */
#define pci_set_dma_mask(pdev, mask) ((void)(pdev), (mask) != 0xffffffffu)
#define pci_map_page(pdev, page, off, n, dir) ((void)(pdev), (page)->phys)
#define pci_dma_mapping_error(pdev, addr) ((void)(pdev), !(addr))
#define pci_unmap_page(pdev, addr, n, dir) ((void)(pdev), (void)(addr))
#define pci_set_master(pdev) ((void)(pdev))
#define drm_pci_device_is_agp(dev) 0
#define pci_is_pcie(pdev) 0
#define pci_resource_start(pdev, bar) 0u
#define pci_resource_len(pdev, bar) 0u

/* ---- firmware, platform devices ------------------------------------------- */
struct firmware { size_t size; const u8 *data; };
struct device { int unused; };
struct platform_device { struct device dev; };
int ciuki_radeon_request_firmware(const struct firmware **, const char *);
#define request_firmware(fw, name, dev) ciuki_radeon_request_firmware((fw), (name))
#define release_firmware(fw) ((void)(fw))
struct platform_device *ciuki_radeon_platform_device(void);
#define platform_device_register_simple(name, id, res, n) ciuki_radeon_platform_device()
#define platform_device_unregister(pdev) ((void)(pdev))

/* ---- wait queues, interrupts, vblank: the shared DRI1 core (fx-legacydrm) -- */
#include "../../../drm/dri1_irq.h"
/* A queue the module initialises (init_waitqueue_head, in its
 * irq_postinstall) on the transport, whose interrupt is installed, is a
 * queue of the shared core (wake_up from radeon_driver_irq_handler,
 * DRM_WAIT_ON: Linux v4.4 drm_os_linux.h, HZ/100 slices until the
 * condition, the timeout -EBUSY or a signal -EINTR). The verifier never
 * installs an interrupt and keeps an unbound queue, on which the port stays
 * synchronous: every accepted submission has completed (idle proof) before
 * control returns, so a condition false now stays false. */
typedef struct { struct dri1_device *dev; int index; } wait_queue_head_t;
struct mutex { int unused; };
void ciuki_radeon_init_waitqueue(wait_queue_head_t *);
void ciuki_radeon_wake_up(wait_queue_head_t *);
#define init_waitqueue_head(q) ciuki_radeon_init_waitqueue(q)
#define wake_up(q) ciuki_radeon_wake_up(q)
#define mutex_init(m) ((void)(m))
#define DRM_WAIT_ON(ret, queue, timeout, condition)                                              \
    do {                                                                                     \
        if (!(queue).dev) { (ret) = (condition) ? 0 : -EBUSY; break; }                      \
        DRI1_WAIT_ON(ret, (queue).dev, (unsigned)(queue).index, (uint32_t)(timeout) * 1000u / HZ, \
                     condition);                                                             \
    } while (0)
/* drm_handle_vblank / drm_vblank_count / drm_vblank_init (drm_vblank.c) and
 * drm_legacy_irq_uninstall (drm_irq.c, the v4.4 drm_irq_uninstall) on the
 * device's core; drm_vblank_init records the module's CRTC count for the
 * transport's dri1_init (radeon_driver_load passes 2). */
bool ciuki_radeon_handle_vblank(struct drm_device *, unsigned);
u32 ciuki_radeon_vblank_count(struct drm_device *, unsigned);
int ciuki_radeon_vblank_init(struct drm_device *, unsigned);
int ciuki_radeon_irq_uninstall(struct drm_device *);
#define drm_handle_vblank(dev, crtc) ciuki_radeon_handle_vblank((dev), (unsigned)(crtc))
#define drm_vblank_count(dev, crtc) ciuki_radeon_vblank_count((dev), (unsigned)(crtc))
#define drm_vblank_init(dev, n) ciuki_radeon_vblank_init((dev), (unsigned)(n))
#define drm_irq_uninstall(dev) ciuki_radeon_irq_uninstall(dev)
/* radeon_do_release spins on an idle CP; the port never re-enters it busy. */
#define schedule() ((void)0)
#define tsleep(chan, pri, name, ticks) ((void)(chan), 0)
#define PZERO 0
#define printk_once(...) ((void)0)

#endif
