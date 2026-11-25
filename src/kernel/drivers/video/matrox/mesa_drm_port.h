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
#include "../drm/dri1_irq.h"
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
struct dri1_device;
/* fx-legacydrm: struct pci_dev's irq for mga_getparam (MGA_PARAM_IRQ_NR);
 * irq_enabled and vbl (the shared DRI1 interrupt and vblank core,
 * src/kernel/drivers/video/drm/dri1_irq.h) for the original mga_irq.c. */
struct pci_dev { unsigned irq; };
struct drm_device { void *dev_private; struct drm_device_dma *dma; struct pci_dev *dev; bool irq_enabled; struct dri1_device *vbl; };
struct drm_clip_rect { uint16_t x1,y1,x2,y2; };
struct drm_tex_region { uint8_t next,prev,in_use,padding; uint32_t age; };
typedef struct { unsigned long offset,size; void *handle; } drm_local_map_t;
#ifndef EBUSY
#define EBUSY 16
#endif
#ifndef EIO
#define EIO 5
#endif
#ifndef EOPNOTSUPP
#define EOPNOTSUPP 95 /* ciuki/abi.h */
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
/* fx-legacydrm: the Linux names the original mga_irq.c and mga_getparam/
 * mga_set_fence/mga_wait_fence (mga_state.c) use. atomic_t is the int of
 * the UP kernel (the handler runs with interrupts masked); wait queues are
 * queues of the shared DRI1 core (cm_mga_* in matrox/mesa_drm.c). */
#define IRQ_NONE 0
#define IRQ_HANDLED 1
#define atomic_read(p) (*(volatile const int *)(p))
#define atomic_inc(p) ((void)++*(volatile int *)(p))
#define to_pci_dev(d) (d)
#define copy_to_user(to,from,n) (memcpy((to),(from),(n)),0)
#define msecs_to_jiffies(ms) (ms)
#define init_waitqueue_head(q) cm_mga_queue_init(q)
#define wake_up(q) cm_mga_wake_up(q)
#define drm_handle_vblank(d,p) ((d)->vbl?dri1_handle_vblank((d)->vbl,(p)):false)
void cm_mga_queue_init(wait_queue_head_t *);
void cm_mga_wake_up(wait_queue_head_t *);
/* wait_event_timeout: the condition is evaluated at least once (the
 * original mga_driver_fence_wait reads cur_fence inside it); with the
 * interrupt installed, DRM_WAIT_ON slices on the core queue until it holds
 * or the timeout passes; without one, nothing can retire a fence later
 * than the owner's poll did, so the condition is evaluated once. */
#define wait_event_timeout(wq,condition,timeout) ({                                  \
        struct dri1_device *cm_v_=cm_mga_queue_device(&(wq));long cm_r_=1;          \
        if(cm_v_) { int cm_e_=0;DRI1_WAIT_ON(cm_e_,cm_v_,(unsigned)(wq),(timeout),(condition)); \
            cm_r_=cm_e_?0:1; }                                                     \
        else if(!(condition)) cm_r_=0;                                              \
        cm_r_; })
struct dri1_device *cm_mga_queue_device(wait_queue_head_t *);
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
/* Included upstream .c files never export Linux names into the kernel.
 * fx-legacydrm round 6 (mesa-drm-port.md L.12.2): the ring unit
 * (matrox/mesa_dma.c, CIUKI_MGA_DRM_FREELIST) compiles mga_dma.c's primary
 * stream and freelist a second time over the real MMIO; its copies get
 * their own names. */
#ifdef CIUKI_MGA_DRM_FREELIST
#define mga_do_wait_for_idle cm_mga_ring_wait_idle
#define mga_do_dma_flush cm_mga_ring_dma_flush
#define mga_do_dma_wrap_start cm_mga_ring_wrap_start
#define mga_do_dma_wrap_end cm_mga_ring_wrap_end
#else
#define mga_do_wait_for_idle cm_mga_linux_wait_idle
#define mga_do_dma_flush cm_mga_linux_dma_flush
#define mga_do_dma_wrap_start cm_mga_linux_wrap_start
#define mga_do_dma_wrap_end cm_mga_linux_wrap_end
#endif
#define mga_warp_install_microcode cm_mga_linux_install_microcode
#define mga_warp_init cm_mga_linux_warp_init
#ifdef CIUKI_MGA_DRM_FREELIST
#define mga_freelist_put cm_mga_ring_freelist_put
#else
#define mga_freelist_put cm_mga_linux_freelist_put
#endif
#define mga_get_vblank_counter cm_mga_linux_get_vblank_counter
#define mga_driver_irq_handler cm_mga_linux_irq_handler
#define mga_enable_vblank cm_mga_linux_enable_vblank
#define mga_disable_vblank cm_mga_linux_disable_vblank
#define mga_driver_fence_wait cm_mga_linux_fence_wait
#define mga_driver_vblank_wait cm_mga_linux_vblank_wait
#define mga_driver_irq_preinstall cm_mga_linux_irq_preinstall
#define mga_driver_irq_postinstall cm_mga_linux_irq_postinstall
#define mga_driver_irq_uninstall cm_mga_linux_irq_uninstall
#define mga_getparam cm_mga_linux_getparam
#include "../../../../../third_party/linux-dri1-drm/mga/mga_drm.h"
#endif
