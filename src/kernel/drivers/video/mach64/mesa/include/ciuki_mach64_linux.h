/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5) Mach64: the Linux DRM core services that the unmodified
 * drm.git mach64 module (libdrm-2.4.14 shared-core/mach64_dma.c,
 * mach64_state.c, mach64_irq.c, mach64_drv.h, mach64_drm.h; the
 * drm.git DRM API of 2008-2009) calls. "drmP.h" and "drm.h" resolve to
 * one-line headers in this directory that include this file.
 *
 * Register access goes through the map's private port (the owner's bounded
 * MMIO callbacks, or a host register model); memory, copies, delays and
 * log lines are implemented by ../port.c. No PCI discovery, Linux fd, user
 * mapping, bus-master DMA memory or interrupt line is provided: the port
 * runs the module in its MACH64_MODE_MMIO (pseudo-DMA) mode. Freestanding:
 * only compiler headers. Differences from Linux are stated next to each
 * item and in docs/validation/fx-mesamach64.md. */
#ifndef CIUKI_MACH64_LINUX_H
#define CIUKI_MACH64_LINUX_H
#ifndef __KERNEL__
#define __KERNEL__ 1
#endif
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* ---- linux/types.h ------------------------------------------------------- */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
typedef signed char s8; typedef short s16; typedef int s32; typedef long long s64;
typedef uint32_t dma_addr_t;
typedef struct { int counter; } atomic_t;
typedef int irqreturn_t;
#define IRQ_NONE 0
#define IRQ_HANDLED 1
#define __iomem
#ifndef __user
#define __user
#endif
#ifndef __LITTLE_ENDIAN
#define __LITTLE_ENDIAN 1234 /* i686 only */
#endif

/* ---- errno ---------------------------------------------------------------- */
#ifndef EIO
#define EIO 5
#endif
#ifndef EAGAIN
#define EAGAIN 11
#endif
#ifndef ENOMEM
#define ENOMEM 12
#endif
#ifndef EACCES
#define EACCES 13
#endif
#ifndef EFAULT
#define EFAULT 14
#endif
#ifndef EBUSY
#define EBUSY 16
#endif
#ifndef EINVAL
#define EINVAL 22
#endif
#ifndef EOPNOTSUPP
#define EOPNOTSUPP 95
#endif

/* ---- string --------------------------------------------------------------- */
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);

/* ---- byte order, barriers, atomics ---------------------------------------- */
#define cpu_to_le32(v) ((u32)(v))
#define le32_to_cpu(v) ((u32)(v))
#define DRM_MEMORYBARRIER() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define atomic_inc(a) (++(a)->counter)
#define atomic_read(a) ((a)->counter)

/* ---- linux/list.h (the subset mach64_dma.c and mach64_drv.h use) ---------- */
struct list_head { struct list_head *next, *prev; };
static inline void INIT_LIST_HEAD(struct list_head *h) { h->next = h; h->prev = h; }
static inline void ciuki_list_insert(struct list_head *n, struct list_head *prev, struct list_head *next)
{ next->prev = n; n->next = next; n->prev = prev; prev->next = n; }
static inline void list_add_tail(struct list_head *n, struct list_head *h) { ciuki_list_insert(n, h->prev, h); }
static inline void list_del(struct list_head *e)
{ e->next->prev = e->prev; e->prev->next = e->next; e->next = e->prev = e; }
static inline int list_empty(const struct list_head *h) { return h->next == h; }
#define list_entry(p, type, member) ((type *)((char *)(p) - offsetof(type, member)))
#define list_for_each(p, h) for ((p) = (h)->next; (p) != (h); (p) = (p)->next)
#define list_for_each_safe(p, n, h) for ((p) = (h)->next, (n) = (p)->next; (p) != (h); (p) = (n), (n) = (p)->next)

/* ---- DRM UAPI subset (drm.h) ---------------------------------------------- */
typedef unsigned int drm_handle_t;
#define DRM_IOCTL_BASE 'd'
#define DRM_IO(nr) (nr)
#define DRM_IOR(nr, type) (nr)
#define DRM_IOW(nr, type) (nr)
#define DRM_IOWR(nr, type) (nr)
#define DRM_COMMAND_BASE 0x40
struct drm_clip_rect { unsigned short x1, y1, x2, y2; };
struct drm_tex_region { unsigned char next, prev, in_use, padding; unsigned int age; };
struct drm_hw_lock { volatile unsigned int lock; char padding[60]; };
struct drm_dma {
    int context, send_count;
    int __user *send_indices, *send_sizes;
    int flags, request_count, request_size;
    int __user *request_indices, *request_sizes;
    int granted_count;
};

/* ---- drmP.h: logging ------------------------------------------------------ */
/* Linux prints DRM_INFO as "[drm] ..." and DRM_ERROR as
 * "[drm:function] *ERROR* ..."; the port forwards both to the owner's log
 * with the same prefixes, so the original lines reach the serial log. */
void ciuki_mach64_log(int error, const char *function, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
#define DRM_INFO(...) ciuki_mach64_log(0, __func__, __VA_ARGS__)
#define DRM_ERROR(...) ciuki_mach64_log(1, __func__, __VA_ARGS__)
#define DRM_DEBUG(...) ((void)0)
#define DRM_CURRENTPID 0
#define DRM_ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define DRM_MIN(a, b) ((a) < (b) ? (a) : (b))

/* ---- drmP.h: memory, copies, delays --------------------------------------- */
#define DRM_MEM_DRIVER 2
#define DRM_MEM_BUFLISTS 9
void *ciuki_mach64_alloc(size_t);
void ciuki_mach64_free(void *);
#define drm_alloc(size, area) ciuki_mach64_alloc(size)
#define drm_free(p, size, area) ciuki_mach64_free(p)
/* Every "user" pointer the port passes points into the copied wire record
 * or the port's result word; anything else faults like an unmapped user
 * address (a nonzero return). */
int ciuki_mach64_copy_from(void *, const void *, unsigned long);
int ciuki_mach64_copy_to(void *, const void *, unsigned long);
#define DRM_COPY_FROM_USER(d, s, n) ciuki_mach64_copy_from((d), (s), (n))
#define DRM_COPY_TO_USER(d, s, n) ciuki_mach64_copy_to((d), (s), (n))
void ciuki_mach64_udelay(unsigned);
#define DRM_UDELAY(n) ciuki_mach64_udelay(n)

/* ---- drmP.h: maps, buffers, device ---------------------------------------- */
enum drm_map_type { _DRM_FRAME_BUFFER, _DRM_REGISTERS, _DRM_SHM, _DRM_AGP, _DRM_SCATTER_GATHER, _DRM_CONSISTENT };
struct ciuki_mach64_port;
/* offset is the bus address Linux would store; token is the map handle the
 * DDX passed in drm_mach64_init_t (drm_core_findmap matches user_token). */
typedef struct drm_local_map {
    unsigned long offset;
    unsigned long size;
    enum drm_map_type type;
    int flags;
    void *handle;
    unsigned long token;
    struct ciuki_mach64_port *port;
} drm_local_map_t;
u32 ciuki_mach64_read32(drm_local_map_t *, u32);
void ciuki_mach64_write32(drm_local_map_t *, u32, u32);
#define DRM_READ32(map, off) ciuki_mach64_read32((map), (u32)(off))
#define DRM_WRITE32(map, off, v) ciuki_mach64_write32((map), (u32)(off), (u32)(v))
struct drm_file { int unused; };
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
typedef struct drm_dma_handle { dma_addr_t busaddr; void *vaddr; size_t size; } drm_dma_handle_t;
struct drm_device {
    void *dev_private;
    struct drm_device_dma *dma;
    drm_local_map_t *agp_buffer_map;
    unsigned long agp_buffer_token;
    int irq;
    struct ciuki_mach64_port *port;
    /* fx-legacydrm: the shared DRI1 interrupt and vblank core of the device
     * instance (src/kernel/drivers/video/drm/dri1_irq.h); NULL for clients. */
    struct dri1_device *vbl;
    int irq_enabled;
};
struct drm_ioctl_desc { unsigned int cmd; int (*func)(struct drm_device *, void *, struct drm_file *); int flags; };
#define DRM_AUTH 1
#define DRM_MASTER 2
#define DRM_ROOT_ONLY 4
#define DRM_IOCTL_NR(n) (n)
#define DRM_IOCTL_DEF(ioctl, f, fl) [DRM_IOCTL_NR(ioctl)] = { ioctl, f, fl }
/* The port admits one client per drm_device; the dispatcher holds the lease. */
#define LOCK_TEST_WITH_RETURN(dev, file_priv) do { (void)(dev); (void)(file_priv); } while (0)
drm_local_map_t *ciuki_mach64_getsarea(struct drm_device *);
drm_local_map_t *ciuki_mach64_findmap(struct drm_device *, unsigned long);
#define drm_getsarea(dev) ciuki_mach64_getsarea(dev)
#define drm_core_findmap(dev, token) ciuki_mach64_findmap((dev), (token))
/* The AGP descriptor-ring and buffer mappings (is_pci == 0) are not used:
 * the port initializes the module with is_pci set, as the DDX's
 * ForcePCIMode / PCI-bus path (atidri.c ATIDRIPciInit). */
#define drm_core_ioremap(map, dev) ((void)(map), (void)(dev))
#define drm_core_ioremapfree(map, dev) ((void)(map), (void)(dev))
/* mach64_bm_dma_test's data page (fx-legacydrm round 6, L.12.4): the host's
 * pinned DMA memory; a pseudo-DMA instance never reaches it. */
drm_dma_handle_t *ciuki_mach64_pci_alloc(struct drm_device *, size_t, size_t, unsigned long);
void ciuki_mach64_pci_free(struct drm_device *, drm_dma_handle_t *);
#define drm_pci_alloc(dev, size, align, maxaddr) ciuki_mach64_pci_alloc((dev), (size), (align), (maxaddr))
#define drm_pci_free(dev, h) ciuki_mach64_pci_free((dev), (h))
#define DRM_LOCK() ((void)0)
#define DRM_UNLOCK() ((void)0)

/* ---- interrupts and vblank ---------------------------------------------------
 * fx-legacydrm: mach64_irq.c runs on the shared DRI1 core through the port's
 * device instance (mach64_mesa_irq_*); a client instance never installs one:
 * its dev->irq is the device's line only while the original mach64_getparam
 * reads it, so mach64_do_cleanup_dma's "if (dev->irq) drm_irq_uninstall"
 * never applies to a client. */
#include "../../../drm/dri1_irq.h"
#define DRM_IRQ_ARGS int irq, void *arg
#define drm_handle_vblank(dev, crtc) ((dev)->vbl ? (void)dri1_handle_vblank((dev)->vbl, (unsigned)(crtc)) : (void)0)
#define drm_irq_uninstall(dev) ((void)((dev)->irq = 0))

#endif
