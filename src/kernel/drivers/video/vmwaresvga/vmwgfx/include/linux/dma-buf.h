/* SPDX-License-Identifier: GPL-2.0-only
 * dma-buf (Linux v6.1.100 include/linux/dma-buf.h): the types ttm_object.c's
 * PRIME paths use. CiukiOS has no dma-buf file descriptors shared between
 * processes (the copied DEVCTL boundary passes no fds), so export and fd
 * lookup refuse in port.c (dma_buf_export -ENOSYS, dma_buf_get -EBADF);
 * the PRIME ioctls therefore fail as on a kernel without CONFIG_DMA_SHARED_BUFFER
 * users, and the base-object paths are unaffected. */
#ifndef CIUKI_VMW_DMA_BUF_H
#define CIUKI_VMW_DMA_BUF_H
#include <ciuki_vmwgfx_linux.h>
#include <linux/iosys-map.h>
struct file { atomic_long_t f_count; void *private_data; };
struct dma_buf_ops {
    bool cache_sgt_mapping;
    int (*attach)(struct dma_buf *, struct dma_buf_attachment *);
    void (*detach)(struct dma_buf *, struct dma_buf_attachment *);
    int (*pin)(struct dma_buf_attachment *);
    void (*unpin)(struct dma_buf_attachment *);
    struct sg_table *(*map_dma_buf)(struct dma_buf_attachment *, enum dma_data_direction);
    void (*unmap_dma_buf)(struct dma_buf_attachment *, struct sg_table *, enum dma_data_direction);
    void (*release)(struct dma_buf *);
    int (*begin_cpu_access)(struct dma_buf *, enum dma_data_direction);
    int (*end_cpu_access)(struct dma_buf *, enum dma_data_direction);
    int (*mmap)(struct dma_buf *, struct vm_area_struct *);
    int (*vmap)(struct dma_buf *, struct iosys_map *);
    void (*vunmap)(struct dma_buf *, struct iosys_map *);
};
struct dma_buf {
    size_t size;
    struct file *file;
    const struct dma_buf_ops *ops;
    void *priv;
    struct dma_resv *resv;
};
struct dma_buf_attachment { struct dma_buf *dmabuf; struct device *dev; void *priv; };
struct dma_buf_export_info {
    const char *exp_name;
    struct module *owner;
    const struct dma_buf_ops *ops;
    size_t size;
    int flags;
    struct dma_resv *resv;
    void *priv;
};
#define DEFINE_DMA_BUF_EXPORT_INFO(name) struct dma_buf_export_info name = { .exp_name = KBUILD_MODNAME, .owner = THIS_MODULE }
static inline long atomic_long_inc_not_zero(atomic_long_t *v) { if (!v->counter) return 0; return ++v->counter; }
struct dma_buf *dma_buf_export(const struct dma_buf_export_info *);
int dma_buf_fd(struct dma_buf *, int);
struct dma_buf *dma_buf_get(int);
void dma_buf_put(struct dma_buf *);
static inline void get_dma_buf(struct dma_buf *d) { d->file->f_count.counter++; }
#endif
