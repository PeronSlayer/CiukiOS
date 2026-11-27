/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gap61 (G5): implementations of the Linux services declared in
 * include/ciuki_radeon_linux.h for the unmodified Linux v4.4 DRI1 radeon
 * module. Semantics follow the Linux originals named next to each one. */
#include "port.h"
#include <drm/radeon_drm.h>
#include "radeon_drv.h"

static struct ciuki_radeon_port *current_port;

void ciuki_radeon_enter(struct ciuki_radeon_port *p)
{
    current_port = p;
    p->nwindows = 0;
    p->fault = 0;
}

void ciuki_radeon_leave(void)
{
    if (current_port) {
        current_port->nwindows = 0;
        current_port->arena_on = 0;
        current_port->arena_used = 0;
        current_port->user = NULL;
        current_port->user_window = (struct ciuki_radeon_window){0};
    }
    current_port = NULL;
}

void ciuki_radeon_window(const void *base, uint32_t bytes, int writable)
{
    struct ciuki_radeon_port *p = current_port;
    if (!p || p->nwindows >= CIUKI_RADEON_WINDOWS) return;
    p->windows[p->nwindows++] = (struct ciuki_radeon_window){base, bytes, writable};
}

static int inside(const void *at, unsigned long n, int write)
{
    struct ciuki_radeon_port *p = current_port;
    if (!p || !at) return 0;
    uintptr_t a = (uintptr_t)at;
    for (unsigned i = 0; i < p->nwindows; i++) {
        uintptr_t b = (uintptr_t)p->windows[i].base;
        if ((!write || p->windows[i].writable) && a >= b && n <= p->windows[i].bytes &&
            a - b <= p->windows[i].bytes - n) return 1;
    }
    return 0;
}

/* fx-q3cpu round 5: a source inside the caller's data range of the current
 * CONTROL_REF (radeon_mesa_control_ref) is read through the transport. */
static int user_inside(const void *at, unsigned long n)
{
    struct ciuki_radeon_port *p = current_port;
    if (!p || !p->user || !at || !p->user_window.bytes) return 0;
    uintptr_t a = (uintptr_t)at, b = (uintptr_t)p->user_window.base;
    return a >= b && n <= p->user_window.bytes && a - b <= p->user_window.bytes - n;
}

/* arch/x86/lib/usercopy: a fault copies nothing and reports the shortfall. */
unsigned long ciuki_radeon_copy_from(void *d, const void *s, unsigned long n)
{
    struct ciuki_radeon_port *p = current_port;
    if (!n) return 0;
    if (user_inside(s, n)) {
        if (p->user->read(p->user->ctx, d, (uint32_t)(uintptr_t)s, (uint32_t)n)) { p->fault = 1; return n; }
        return 0;
    }
    if (!inside(s, n, 0)) { if (p) p->fault = 1; return n; }
    /* fx-q3cpu round 5: CONTROL_REF stages a command buffer at the very
     * pages drm_buffer_alloc then takes (verifier.c stage_cmdbuf), so
     * drm_buffer_copy_from_user finds source = destination. */
    if (d != s) memcpy(d, s, n);
    else p->staged_bytes += n;
    return 0;
}

unsigned long ciuki_radeon_copy_to(void *d, const void *s, unsigned long n)
{
    if (!n) return 0;
    if (!inside(d, n, 1)) { if (current_port) current_port->fault = 1; return n; }
    memcpy(d, s, n);
    return 0;
}

/* mm/slab: no sleeping allocation. The verifier's command-buffer copies
 * (drm_buffer_alloc) use a per-control bump arena; everything else comes
 * from the owner's allocator. */
/* mm/slab.c: kmalloc(0) returns ZERO_SIZE_PTR, which kfree ignores
 * (drm_buffer_alloc takes a zero-byte last page for a command buffer of a
 * whole number of pages: nr_pages = size / PAGE_SIZE + 1). Returning NULL
 * there refused such a buffer with -ENOMEM (fx-q3cpu round 5). */
#define CIUKI_RADEON_ZERO_SIZE_PTR ((void *)16)
void *ciuki_radeon_kmalloc(size_t n)
{
    struct ciuki_radeon_port *p = current_port;
    if (!p) return NULL;
    if (!n) return CIUKI_RADEON_ZERO_SIZE_PTR;
    if (p->arena_on) {
        uint32_t need = (uint32_t)((n + 15u) & ~(size_t)15u);
        if (n > CIUKI_RADEON_ARENA_BYTES || need > CIUKI_RADEON_ARENA_BYTES - p->arena_used) return NULL;
        void *out = p->arena + p->arena_used;
        p->arena_used += need;
        return out;
    }
    return p->alloc(p->ctx, n);
}

void ciuki_radeon_kfree(const void *ptr)
{
    struct ciuki_radeon_port *p = current_port;
    if (!p || !ptr || ptr == CIUKI_RADEON_ZERO_SIZE_PTR) return;
    if (p->arena && (const unsigned char *)ptr >= p->arena &&
        (const unsigned char *)ptr < p->arena + CIUKI_RADEON_ARENA_BYTES) return;
    p->free(p->ctx, (void *)ptr);
}

void ciuki_radeon_udelay(unsigned us)
{
    struct ciuki_radeon_port *p = current_port;
    if (p && p->io && p->io->delay_us) p->io->delay_us(p->io->ctx, us);
}

void ciuki_radeon_wbinvd(void)
{
    struct ciuki_radeon_port *p = current_port;
    if (!p || !p->io) return; /* the verifier's GART table is never fetched */
    if (p->io->barrier) p->io->barrier(p->io->ctx);
#if !__STDC_HOSTED__
    __asm__ volatile("wbinvd" ::: "memory");
#endif
}

/* drm_legacy maps: the register map's port selects the register file or
 * the owner's MMIO; RADEON_WRITE's MM_INDEX path reaches the same hooks. */
u32 ciuki_radeon_read32(struct drm_local_map *map, u32 reg)
{
    struct ciuki_radeon_port *p = map ? map->port : NULL;
    if (!p) return 0;
    if (p->regs) return reg < CIUKI_RADEON_REGFILE_BYTES && !(reg & 3u) ? p->regs[reg / 4] : 0;
    return p->io->read(p->io->ctx, reg);
}

void ciuki_radeon_write32(struct drm_local_map *map, u32 reg, u32 value)
{
    struct ciuki_radeon_port *p = map ? map->port : NULL;
    if (!p) return;
    if (p->regs) {
        /* A staging ring that wraps inside one control would overwrite its
         * own head: every COMMIT_RING writes the tail, which only grows. */
        if (reg == 0x0714u) { /* RADEON_CP_RB_WPTR */
            if (value < p->wptr_last) p->wrapped = 1;
            p->wptr_last = value;
        }
        if (reg < CIUKI_RADEON_REGFILE_BYTES && !(reg & 3u)) p->regs[reg / 4] = value;
        return;
    }
    p->io->write(p->io->ctx, reg, value);
}

u8 ciuki_radeon_read8(struct drm_local_map *map, u32 reg)
{
    return (u8)(ciuki_radeon_read32(map, reg & ~3u) >> ((reg & 3u) * 8));
}

void ciuki_radeon_write8(struct drm_local_map *map, u32 reg, u8 value)
{
    struct ciuki_radeon_port *p = map ? map->port : NULL;
    if (!p) return;
    if (p->regs) {
        if (reg < CIUKI_RADEON_REGFILE_BYTES)
            ((u8 *)p->regs)[reg] = value;
        return;
    }
    p->io->write8(p->io->ctx, reg, value);
}

drm_local_map_t *ciuki_radeon_map(struct ciuki_radeon_port *p, resource_size_t offset, unsigned long size,
                                  enum drm_map_type type, void *handle)
{
    if (p->nmaps >= CIUKI_RADEON_MAPS) return NULL;
    drm_local_map_t *m = &p->maps[p->nmaps++];
    *m = (drm_local_map_t){.offset = offset, .size = size, .type = type, .handle = handle, .port = p};
    return m;
}

/* drm_bufs.c drm_legacy_addmap: registers, the SAREA (SHM) and the frame
 * buffer record. The SAREA is private kernel RAM, never shared memory. */
int ciuki_radeon_addmap(struct drm_device *dev, resource_size_t offset, unsigned long size, int type, int flags,
                        drm_local_map_t **out)
{
    struct ciuki_radeon_port *p = dev->port;
    void *handle = NULL;
    if (type == _DRM_SHM) {
        handle = ciuki_radeon_kzalloc(size);
        if (!handle) return -ENOMEM;
        offset = (resource_size_t)(uintptr_t)handle;
    }
    drm_local_map_t *m = ciuki_radeon_map(p, offset, size, (enum drm_map_type)type, handle);
    if (!m) { if (handle) ciuki_radeon_kfree(handle); return -ENOMEM; }
    m->flags = (enum drm_map_flags)flags;
    *out = m;
    return 0;
}

drm_local_map_t *ciuki_radeon_getsarea(struct drm_device *dev)
{
    struct ciuki_radeon_port *p = dev->port;
    for (unsigned i = 0; i < p->nmaps; i++)
        if (p->maps[i].type == _DRM_SHM && (p->maps[i].flags & _DRM_CONTAINS_LOCK)) return &p->maps[i];
    return NULL;
}

drm_local_map_t *ciuki_radeon_findmap(struct drm_device *dev, resource_size_t offset)
{
    struct ciuki_radeon_port *p = dev->port;
    for (unsigned i = 0; i < p->nmaps; i++)
        if (p->maps[i].offset == offset) return &p->maps[i];
    return NULL;
}

/* drm_pci.c drm_pci_alloc: coherent pages from the owner (transport) or
 * private RAM for the verifier's never-fetched GART table. */
drm_dma_handle_t *ciuki_radeon_pci_alloc(struct drm_device *dev, size_t size, size_t align)
{
    struct ciuki_radeon_port *p = dev->port;
    (void)align;
    drm_dma_handle_t *h = ciuki_radeon_kzalloc(sizeof(*h));
    if (!h) return NULL;
    size = (size + PAGE_SIZE - 1) & ~(size_t)(PAGE_SIZE - 1);
    h->size = size;
    if (p->io) {
        uint32_t bus = 0;
        h->vaddr = p->io->dma_alloc(p->io->ctx, (uint32_t)size, &bus);
        h->busaddr = bus;
        if (h->vaddr && (!bus || (bus & (PAGE_SIZE - 1)))) {
            p->io->dma_free(p->io->ctx, h->vaddr, (uint32_t)size, bus);
            h->vaddr = NULL;
        }
    } else {
        h->vaddr = ciuki_radeon_kmalloc(size);
        h->busaddr = 0x1000u;
    }
    if (!h->vaddr) { ciuki_radeon_kfree(h); return NULL; }
    memset(h->vaddr, 0, size);
    return h;
}

void ciuki_radeon_pci_free(struct drm_device *dev, drm_dma_handle_t *h)
{
    struct ciuki_radeon_port *p = dev->port;
    if (!h) return;
    if (p->io) p->io->dma_free(p->io->ctx, h->vaddr, (uint32_t)h->size, h->busaddr);
    else ciuki_radeon_kfree(h->vaddr);
    ciuki_radeon_kfree(h);
}

/* drivers/base/firmware_class.c request_firmware: the owner supplies the
 * exact linux-firmware file the original names (radeon/R100_cp.bin or
 * radeon/R200_cp.bin), read once from C:/System/firmware. */
int ciuki_radeon_request_firmware(const struct firmware **out, const char *name)
{
    struct ciuki_radeon_port *p = current_port;
    *out = NULL;
    if (!p || !p->firmware.data || !p->firmware_name || !name) return -2; /* -ENOENT */
    const char *a = p->firmware_name, *b = name;
    while (*a && *a == *b) { a++; b++; }
    if (*a || *b) return -2;
    *out = &p->firmware;
    return 0;
}

struct platform_device *ciuki_radeon_platform_device(void)
{
    static struct platform_device device;
    return &device;
}

/* fx-legacydrm: the module's wait queues, vblank and interrupt teardown on
 * the shared DRI1 core (include/ciuki_radeon_linux.h). init_waitqueue_head
 * runs in radeon_driver_irq_postinstall, inside the transport's
 * dri1_irq_install (current_port is the transport's): the queue becomes a
 * core queue. Elsewhere (the verifier) it stays unbound. */
void ciuki_radeon_init_waitqueue(wait_queue_head_t *q)
{
    struct ciuki_radeon_port *p = current_port;
    q->dev = NULL;
    q->index = -1;
    if (!p || !p->vbl) return;
    int n = dri1_queue_init(p->vbl);
    if (n >= 0) { q->dev = p->vbl; q->index = n; }
}

/* wake_up: IRQ context from radeon_driver_irq_handler; no current_port. */
void ciuki_radeon_wake_up(wait_queue_head_t *q)
{
    if (q && q->dev && q->index >= 0) dri1_wake_up(q->dev, (unsigned)q->index);
}

bool ciuki_radeon_handle_vblank(struct drm_device *dev, unsigned crtc)
{
    return dev && dev->vbl ? dri1_handle_vblank(dev->vbl, crtc) : false;
}

u32 ciuki_radeon_vblank_count(struct drm_device *dev, unsigned crtc)
{
    return dev && dev->vbl ? (u32)dri1_vblank_count(dev->vbl, crtc) : 0u;
}

/* drm_vblank_init(dev, num_crtcs): the count the transport's dri1_init uses. */
int ciuki_radeon_vblank_init(struct drm_device *dev, unsigned crtcs)
{
    if (!dev || !crtcs || crtcs > DRI1_CRTCS) return -EINVAL;
    if (dev->port) dev->port->vblank_crtcs = crtcs;
    return 0;
}

/* radeon_do_cleanup_cp: "if (dev->irq_enabled) drm_irq_uninstall(dev)".
 * Without a core (the verifier) only the flag existed to clear. A refused
 * free_irq leaves only a gated chain member (the core no longer enters the
 * module once radeon_driver_irq_uninstall masked GEN_INT_CNTL), so the
 * module's cleanup continues as in Linux; the platform retries the removal
 * when it releases the line (dri1_kernel_release). */
int ciuki_radeon_irq_uninstall(struct drm_device *dev)
{
    if (!dev->vbl) { dev->irq_enabled = 0; return 0; }
    return dri1_irq_uninstall(dev->vbl);
}

/* drivers/gpu/drm/radeon/radeon_drv.c module parameter radeon_no_wb. */
int radeon_no_wb;

/* R300 and R600 families are outside this port (Linux r300_cmdbuf.c,
 * r600_cp.c, r600_blit.c are not vendored); their entry points from the
 * shared R100/R200 paths are refused like an unsupported chip. */
void r300_init_reg_flags(struct drm_device *dev) { (void)dev; }
int r300_do_cp_cmdbuf(struct drm_device *dev, struct drm_file *f, drm_radeon_kcmd_buffer_t *c)
{ (void)dev; (void)f; (void)c; return -EINVAL; }
int r600_do_engine_reset(struct drm_device *dev) { (void)dev; return -EINVAL; }
int r600_do_cleanup_cp(struct drm_device *dev) { (void)dev; return -EINVAL; }
int r600_do_init_cp(struct drm_device *dev, drm_radeon_init_t *i, struct drm_file *f)
{ (void)dev; (void)i; (void)f; return -EINVAL; }
int r600_do_resume_cp(struct drm_device *dev, struct drm_file *f) { (void)dev; (void)f; return -EINVAL; }
int r600_do_cp_idle(drm_radeon_private_t *d) { (void)d; return -EINVAL; }
void r600_do_cp_start(drm_radeon_private_t *d) { (void)d; }
void r600_do_cp_reset(drm_radeon_private_t *d) { (void)d; }
void r600_do_cp_stop(drm_radeon_private_t *d) { (void)d; }
int r600_cp_dispatch_indirect(struct drm_device *dev, struct drm_buf *b, int s, int e)
{ (void)dev; (void)b; (void)s; (void)e; return -EINVAL; }
int r600_page_table_init(struct drm_device *dev) { (void)dev; return 0; }
void r600_page_table_cleanup(struct drm_device *dev, struct drm_ati_pcigart_info *g) { (void)dev; (void)g; }
int r600_cs_legacy_ioctl(struct drm_device *dev, void *d, struct drm_file *f) { (void)dev; (void)d; (void)f; return -EINVAL; }
void r600_cp_dispatch_swap(struct drm_device *dev, struct drm_file *f) { (void)dev; (void)f; }
int r600_cp_dispatch_texture(struct drm_device *dev, struct drm_file *f, drm_radeon_texture_t *t,
                             drm_radeon_tex_image_t *i) { (void)dev; (void)f; (void)t; (void)i; return -EINVAL; }
