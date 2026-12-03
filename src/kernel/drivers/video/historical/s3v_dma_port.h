/* SPDX-License-Identifier: MIT
 * Private compilation vocabulary for the complete original s3v_dma.c.
 * No Linux template, hardware mapping or interrupt implementation here. */
#ifndef CIUKI_S3V_DMA_PORT_H
#define CIUKI_S3V_DMA_PORT_H
#include "../drm/dri1_dma.h"
#include <ciuki/abi.h>
#include <ciuki/kernel.h>
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
typedef struct { int counter; } atomic_t;
typedef dri1_dma_wait wait_queue_head_t;
struct tq_struct { void (*routine)(void *); void *data; };
struct semaphore { int count; unsigned owner; };
typedef struct { drm_device_t *dev; } drm_file_t;
struct inode { int unused; };
struct file { drm_file_t *private_data; };
struct vm_area_struct;
extern drm_device_t *gpuhist_s3v_active_dma;
#define DRM_MEM_DRIVER 0
#define KERN_ERR ""
#define KERN_DEBUG ""
#define DRM_DEBUG(...) ((void)0)
#define DRM_ERROR(...) gpuhist_s3v_printk(__VA_ARGS__)
#define printk(...) gpuhist_s3v_printk(__VA_ARGS__)
void gpuhist_s3v_printk(const char *, ...);
#define ERESTARTSYS EINTR
#define _DRM_DMA_PRIORITY 4
#define _DRM_SHM 2
#define _DRM_CONTAINS_LOCK 0x20
#define list_for_each(pos, head_) for ((pos) = (head_)->next; (pos) != (head_); (pos) = (pos)->next)
#define DRM_FIND_MAP(map_, offset_) do { \
    (map_) = NULL; \
    for (unsigned ciuki_map_ = 0; ciuki_map_ < 2; ++ciuki_map_) \
        if (dev->maps[ciuki_map_].offset == (offset_)) (map_) = &dev->maps[ciuki_map_]; \
} while (0)
#define readl(token) dri1_dma_read(dev, (uintptr_t)(token))
#define writel(value, token) dri1_dma_write(dev, (uintptr_t)(token), (value))
#define wmb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define udelay(us) dri1_dma_delay(dev, (us))
#define init_waitqueue_head(q) ((q)->sequence = 0)
#define wake_up_interruptible(q) (++(q)->sequence)
#define interruptible_sleep_on(q) dri1_dma_sleep(dev)
#define queue_task(task_, unused) do { dev->task.routine = (task_)->routine; dev->task.data = (task_)->data; } while (0)
#define sema_init(s, n) (*(s) = (struct semaphore){.count = (n)})
int gpuhist_s3v_sem_down(struct semaphore *);
void gpuhist_s3v_sem_up(struct semaphore *);
#define down_interruptible(s) gpuhist_s3v_sem_down(s)
#define up(s) gpuhist_s3v_sem_up(s)
void *s3v_alloc(size_t, int);
void s3v_free(void *, size_t, int);
uint32_t gpuhist_s3v_bus(const void *);
#define virt_to_phys(p) gpuhist_s3v_bus(p)
int s3v_dma_get_buffers(drm_device_t *, drm_dma_t *);
/* The wrapper has copied every outer and nested record to kernel storage;
 * upstream sees only those copies. Client access is in the wrapper. */
static inline int gpuhist_s3v_kernel_copy(void *to, const void *from, size_t bytes)
{ memcpy(to, from, bytes); return 0; }
#define copy_from_user(to, from, n) gpuhist_s3v_kernel_copy((to), (from), (n))
#define copy_to_user(to, from, n) gpuhist_s3v_kernel_copy((to), (from), (n))
uint8_t gpuhist_s3v_in8(uint16_t);
void gpuhist_s3v_out8(uint8_t, uint16_t);
#define inb_p(port) gpuhist_s3v_in8(port)
#define outb_p(value, port) gpuhist_s3v_out8((value), (port))
#endif
