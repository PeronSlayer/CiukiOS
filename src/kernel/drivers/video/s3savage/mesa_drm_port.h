/* SPDX-License-Identifier: MIT
 * Linux compatibility types used only by the pinned Savage verifier/PIO
 * implementation. No Linux lifecycle, PCI, AGP, DMA or userspace mapping. */
#ifndef CIUKI_MESA_DRM_PORT_H
#define CIUKI_MESA_DRM_PORT_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#if __STDC_HOSTED__
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif
#define __user
#define __iomem
#define DRM_IOW(n,t) (n)
#define DRM_IOWR(n,t) (n)
#define DRM_COMMAND_BASE 0x40
struct drm_clip_rect { uint16_t x1,y1,x2,y2; };
struct drm_tex_region { uint8_t next,prev,in_use,padding; uint32_t age; };
struct drm_ioctl_desc { int unused; };
struct drm_file { int unused; };
struct drm_buf { unsigned total,bus_address; void *dev_private; };
struct drm_device_dma { struct drm_buf **buflist; unsigned buf_count; };
struct drm_device { void *dev_private; struct drm_device_dma *dma; };
typedef struct { uint32_t offset,size; void *handle; } drm_local_map_t;
struct mesa_drm;
void mesa_drm_bci_write(struct mesa_drm *,uint32_t);
void *mesa_drm_tmp_alloc(struct mesa_drm *,size_t,size_t);
void *mesa_drm_memdup(struct mesa_drm *,const void *,size_t);
void mesa_drm_copy(struct mesa_drm *,void *,const void *,size_t);
uint32_t mesa_drm_read(struct mesa_drm *,uint32_t);
#define readl(p) (0u) /* No direct MMIO is reachable in the port. */
#define writel(v,p) ((void)0)
#define udelay(n) ((void)0)
#define mb() __asm__ volatile("" ::: "memory")
#define DRM_DEBUG(...) ((void)0)
/* fx-hlstep: upstream's refusal text reaches the port's refusal record
 * (mesa_drm.h mesa_drm_refusal) instead of the Linux kernel log. Every
 * DRM_ERROR of the compiled upstream code has dev_priv in scope. */
void mesa_drm_error(struct mesa_drm *,const char *,unsigned,const char *,...) __attribute__((format(printf,4,5)));
#define DRM_ERROR(...) mesa_drm_error(dev_priv->port,__func__,(unsigned)__LINE__,__VA_ARGS__)
#define DRM_INFO(...) ((void)0)
#define GFP_KERNEL 0
#define EINVAL 22
#define ENOMEM 12
#define EFAULT 14
#define EBUSY 16
#define LOCK_TEST_WITH_RETURN(d,f) ((void)(d),(void)(f))
#define kmalloc_array(n,s,f) mesa_drm_tmp_alloc(dev_priv->port,(n),(s))
#define memdup_user(p,n) mesa_drm_memdup(dev_priv->port,(p),(n))
#define copy_from_user(d,s,n) (mesa_drm_copy(dev_priv->port,(d),(s),(n)),0)
#define kfree(p) ((void)(p)) /* All copies belong to the submission arena. */
#define IS_ERR(p) ((uintptr_t)(p)>=(uintptr_t)-4095)
#define PTR_ERR(p) ((int)(intptr_t)(p))
#define fallthrough __attribute__((fallthrough))
static inline void savage_freelist_put(struct drm_device *d,struct drm_buf *b) { (void)d; (void)b; }
#include "../../../../../third_party/linux-savage-drm/savage_drm.h"
#endif
