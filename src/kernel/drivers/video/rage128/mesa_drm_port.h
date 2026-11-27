/* SPDX-License-Identifier: MIT
 * Compatibility personality for the pinned Linux command emitter only. */
#ifndef CIUKI_R128_MESA_DRM_PORT_H
#define CIUKI_R128_MESA_DRM_PORT_H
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
#ifndef __LITTLE_ENDIAN
#define __LITTLE_ENDIAN 1234 /* supported i686 target */
#endif
typedef uint32_t dma_addr_t;
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
typedef uint32_t __be32;
typedef int atomic_t;
typedef int irqreturn_t;
struct drm_clip_rect { uint16_t x1,y1,x2,y2; };
struct drm_tex_region { uint8_t next,prev,in_use,padding;uint32_t age; };
struct drm_ioctl_desc { int unused; };
struct drm_file { int unused; };
struct drm_buf { int idx,total,used,pending;uint32_t offset,bus_address;void *dev_private;struct drm_file *file_priv; };
struct drm_device_dma { struct drm_buf **buflist;int buf_count; };
typedef struct drm_local_map { uintptr_t offset;uint32_t size;void *handle; } drm_local_map_t;
struct drm_sg_mem;
struct pci_dev;
struct dri1_device;
struct drm_device { void *dev_private;struct drm_device_dma *dma;drm_local_map_t *agp_buffer_map;
    /* The device's struct pci_dev (to_pci_dev(dev->dev)): the CCE transport's
     * DMA device, the verifier's pdev->irq for r128_getparam (fx-legacydrm). */
    void *dev;
#ifdef CIUKI_R128_HW_PORT
    struct drm_sg_mem *sg;
    struct r128_mesa *port;
    unsigned irq_enabled;
    uintptr_t agp_buffer_token;
    /* fx-legacydrm: the shared DRI1 interrupt and vblank core of the CCE
     * transport (src/kernel/drivers/video/drm/dri1_irq.h); NULL without an
     * installed interrupt. */
    struct dri1_device *vbl;
#endif
};
#include "../../../../../third_party/linux-dri1-drm/r128/ati_pcigart.h"
struct firmware { const void *data;size_t size; };
struct file;
struct r128_mesa;
uint32_t r128_mesa_read(struct r128_mesa *,unsigned);
void r128_mesa_write(struct r128_mesa *,unsigned,uint32_t);
#ifdef CIUKI_R128_HW_PORT
void r128_cce_mmio_write_byte(struct r128_mesa *,unsigned,uint8_t);
#endif
void *r128_mesa_tmp(struct r128_mesa *,const void *,size_t);
#define DRM_IO(n) (n)
#define DRM_IOW(n,t) (n)
#define DRM_IOWR(n,t) (n)
#define DRM_COMMAND_BASE 0x40
#define DRM_DEBUG(...) ((void)0)
#define DRM_ERROR(...) ((void)0)
#define DRM_INFO(...) ((void)0)
#define pr_err(...) ((void)0)
#define MODULE_FIRMWARE(n)
#define EINVAL 22
#define ENOMEM 12
#define EFAULT 14
#define EBUSY 16
#define EAGAIN 11 /* fx-legacydrm round 3: a suspended transport (CiukiOS errno, abi.h) */
#define EOPNOTSUPP 95
#define EMSGSIZE 90
#define GFP_KERNEL 0
#define LOCK_TEST_WITH_RETURN(d,f) ((void)(d),(void)(f))
#define cpu_to_le32(v) ((uint32_t)(v))
#define atomic_inc(p) (++*(p))
#define udelay(n) ((void)(n))
#define mb() __asm__ volatile("" ::: "memory")
/* fx-q3cpu round 5: copy_from_user reads the caller's memory inside
 * r128_mesa_control_ref (the stipple mask, as Linux r128_cce_stipple), the
 * kernel's own buffers otherwise (depth spans of r128_mesa_transfer). */
struct r128_mesa;
unsigned long r128_mesa_copy_from_user(struct r128_mesa *,void *,const void *,unsigned long);
#define copy_from_user(d,s,n) r128_mesa_copy_from_user(dev_priv->port,(d),(s),(n))
#define memdup_user(p,n) r128_mesa_tmp(dev_priv->port,(p),(n))
#define kmalloc(n,f) r128_mesa_tmp(dev_priv->port,NULL,(n))
#define kfree(p) ((void)(p))
#define IS_ERR(p) ((uintptr_t)(p)>=(uintptr_t)-4095)
#define PTR_ERR(p) ((int)(intptr_t)(p))
#define release_firmware(fw) ((void)(fw))
static inline uint32_t be32_to_cpup(const __be32 *p) {
    const uint8_t *v=(const void *)p;
    return (uint32_t)v[0]<<24|(uint32_t)v[1]<<16|(uint32_t)v[2]<<8|v[3];
}
#include "../../../../../third_party/linux-dri1-drm/r128/r128_drm.h"
#endif
