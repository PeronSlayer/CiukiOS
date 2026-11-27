/* SPDX-License-Identifier: MIT
 * Linux compatibility declarations only. Owner supplies all I/O/lifetime. */
#ifndef CIUKI_I810_DRM_PORT_H
#define CIUKI_I810_DRM_PORT_H
#include <stdint.h>
#ifndef __user
#define __user
#endif
#define CIUKI_DRM_PORT 1
#include "../../../../../third_party/linux-dri1-drm/i810/i810_drm.h"
typedef uint32_t u32;
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t dma_addr_t;
typedef int wait_queue_head_t;
typedef int atomic_t;
typedef struct drm_local_map { void *handle; } drm_local_map_t;
struct drm_device { void *dev_private; struct { unsigned long base; } *agp; };
struct drm_buf { void *dev_private; unsigned long bus_address; };
struct file;
struct drm_file;
struct drm_ioctl_desc { unsigned unused; };
#include "../../../../../third_party/linux-dri1-drm/i810/i810_drv.h"
#undef RING_LOCALS
#undef BEGIN_LP_RING
#undef ADVANCE_LP_RING
#undef OUT_RING
#define RING_LOCALS
#define BEGIN_LP_RING(n) do { (void)dev_priv; (void)(n); } while(0)
#define ADVANCE_LP_RING() do {} while(0)
#define OUT_RING(n) i810_mesa_emit(dev_priv->port,(uint32_t)(n))
#define DRM_DEBUG(...) do {} while(0)
#define printk(...) do {} while(0)
#define cmpxchg(p,a,b) ((*(p)==(a)) ? (*(p)=(b),(a)) : *(p))
static void i810_kernel_lost_context(struct drm_device *dev) { (void)dev; }
static int i810_unmap_buffer(struct drm_buf *buf) { (void)buf; return 0; }
#endif
