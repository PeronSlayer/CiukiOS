/* SPDX-License-Identifier: MIT; private Linux execution personality. */
#ifndef CIUKI_MGA_DRM_PORT_H
#define CIUKI_MGA_DRM_PORT_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#if __STDC_HOSTED__
#include <string.h>
#include <errno.h>
#else
#include <ciuki/kernel.h>
#endif
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint8_t __u8;
typedef uint32_t __u32;
typedef unsigned long resource_size_t;
typedef unsigned long drm_handle_t;
typedef int atomic_t;
typedef int wait_queue_head_t;
typedef int irqreturn_t;
struct file;
struct drm_ioctl_desc { int unused; };
struct drm_file { int unused; };
struct drm_buf { int idx,used,pending; unsigned long bus_address; void *dev_private; };
struct drm_device_dma { struct drm_buf **buflist; int buf_count; };
struct drm_device { void *dev_private; struct drm_device_dma *dma; };
struct drm_clip_rect { uint16_t x1,y1,x2,y2; };
struct drm_tex_region { uint8_t next,prev,in_use,padding; uint32_t age; };
typedef struct { unsigned long offset,size; void *handle; } drm_local_map_t;
#ifndef EBUSY
#define EBUSY 16
#endif
#define __user
#define __iomem
#ifndef __struct_group
#define __struct_group(tag,name,attrs,...) union { struct { __VA_ARGS__ }; struct { __VA_ARGS__ } name; }
#endif
#define DRM_IOW(n,t) (n)
#define DRM_IOWR(n,t) (n)
#define DRM_COMMAND_BASE 0x40
#define DRM_DEBUG(...) ((void)0)
#define DRM_INFO(...) ((void)0)
#define DRM_ERROR(...) ((void)0)
#define LOCK_TEST_WITH_RETURN(d,f) ((void)(d),(void)(f))
#define wmb() __asm__ volatile("" ::: "memory")
#define udelay(n) ((void)(n))
#define test_bit(n,p) ((*(p)>>(n))&1)
#define set_bit(n,p) (*(p)|=1L<<(n))
#define clear_bit(n,p) (*(p)&=~(1L<<(n)))
#define ALIGN(v,a) (((v)+(a)-1)&~((a)-1))
#ifndef PAGE_ALIGN
#define PAGE_ALIGN(v) ALIGN(v,4096u)
#endif
#define IS_ERR(p) ((uintptr_t)(p)>=(uintptr_t)-4095)
#define PTR_ERR(p) ((int)(intptr_t)(p))
#define MODULE_FIRMWARE(s)
struct mga_mesa_drm;
uint32_t mga_port_read(struct mga_mesa_drm *,unsigned);
void mga_port_write(struct mga_mesa_drm *,unsigned,uint32_t);
#define ihex_next_binrec cm_mga_ihex_next_binrec
#define platform_device_register_simple cm_mga_firmware_register
#define platform_device_unregister cm_mga_firmware_unregister
#define request_ihex_firmware cm_mga_request_firmware
#define release_firmware cm_mga_release_firmware
struct platform_device { int dev; };
struct firmware { size_t size; const unsigned char *data; };
struct ihex_binrec { unsigned char addr[4],len[2],data[]; } __attribute__((packed));
#define be16_to_cpu(v) mga_be16(v)
static inline unsigned mga_be16(const unsigned char *v) { return ((unsigned)v[0]<<8)|v[1]; }
const struct ihex_binrec *ihex_next_binrec(const struct ihex_binrec *);
struct platform_device *platform_device_register_simple(const char *,int,void *,int);
void platform_device_unregister(struct platform_device *);
int request_ihex_firmware(const struct firmware **,const char *,void *);
void release_firmware(const struct firmware *);
/* Included upstream .c files never export Linux names into the kernel. */
#define mga_do_wait_for_idle cm_mga_linux_wait_idle
#define mga_do_dma_flush cm_mga_linux_dma_flush
#define mga_do_dma_wrap_start cm_mga_linux_wrap_start
#define mga_do_dma_wrap_end cm_mga_linux_wrap_end
#define mga_warp_install_microcode cm_mga_linux_install_microcode
#define mga_warp_init cm_mga_linux_warp_init
#define mga_freelist_put cm_mga_linux_freelist_put
#include "../../../../../third_party/linux-dri1-drm/mga/mga_drm.h"
#endif
