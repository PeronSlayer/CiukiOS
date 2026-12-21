// SPDX-License-Identifier: GPL-2.0-only
/* fx-chromeh6 part 2: the family glue of the Chrome9 module (the
 * implementations the overlay include/ciuki_chrome9_overlay.h names).
 * Each block cites the Linux code whose behaviour it gives; differences are
 * listed in third_party/via-chrome9-f27a5925/PATCHES.md ("fx-chromeh6
 * part 2"). Runs inside the layer's operations (single layer thread,
 * interrupt callback excluded by ldrm_irq_save where noted). */
#include "port.h"
#include <drm/drm_drv.h>
#include <drm/drm_edid.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_gem.h>
#include <drm/drm_prime.h>
#include <drm/drm_connector.h>
#include <linux/iosys-map.h>
#include <linux/dma-resv.h>

/* drivers/gpu/drm/drm_internal.h (6.1.100): the core's unlocked pair. */
int drm_gem_vmap(struct drm_gem_object *obj, struct iosys_map *map);
void drm_gem_vunmap(struct drm_gem_object *obj, struct iosys_map *map);

struct chrome9_port *ciuki_chrome9_current;
static unsigned module_refs;   /* the module's references of itself (kernel/module/main.c refcnt) */

void ciuki_chrome9_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    ldrm_vprintk(fmt, ap);
    va_end(ap);
}

bool ciuki_chrome9_lease_ok(struct chrome9_port *p)
{
    if (!p) return false;
    if (p->lost) return false;
    if (p->io.valid && !p->io.valid(p->io.ctx)) {
        p->lost = true;
        p->stats.lease_lost++;
        ciuki_chrome9_log("[chrome9] the owner revoked the lease: device quarantined\n");
        if (p->dev) (void)linuxdrm_quarantine_by_owner(p->dev, "chrome9 lease revoked");
        return false;
    }
    return true;
}

/* ---- random (drivers/char/random.c get_random_bytes) -------------------- */
void ciuki_chrome9_get_random_bytes(void *buf, size_t bytes)
{
    u8 *b = buf;
    while (bytes) {
        u32 r = get_random_u32();
        size_t n = bytes < sizeof(r) ? bytes : sizeof(r);
        memcpy(b, &r, n);
        b += n;
        bytes -= n;
    }
}

/* ---- kernel/up.c smp_call_function_single (NR_CPUS == 1) --------------------
 * WARN_ON(cpu != 0); the function runs at once with interrupts disabled. */
int ciuki_chrome9_smp_call_function_single(int cpu, void (*func)(void *), void *info, int wait)
{
    (void)wait;
    if (cpu != 0) {
        WARN_ON(1);
        return -ENXIO;
    }
    unsigned long flags = ldrm_irq_save();
    func(info);
    ldrm_irq_restore(flags);
    return 0;
}

/* ---- kernel threads on one CPU (overlay "kernel threads") ------------------
 * The thread runs to its end in the creator's context; its task record
 * stays valid for the creator's kthread_bind/wake_up_process/kthread_stop
 * that follow at once (a small pool, reused round-robin: every earlier
 * thread has finished). */
struct ciuki_chrome9_kthread { struct task_struct task; int result; };
static struct ciuki_chrome9_kthread kthreads[4];
static unsigned kthread_next;
struct task_struct *ciuki_chrome9_kthread_create(int (*fn)(void *), void *data, const char *name)
{
    struct ciuki_chrome9_kthread *k = &kthreads[kthread_next++ % ARRAY_SIZE(kthreads)];
    struct chrome9_port *p = ciuki_chrome9_current;
    memset(k, 0, sizeof(*k));
    k->task.state = TASK_RUNNING;
    if (p) p->stats.threads_run++;
    ciuki_chrome9_log("[chrome9] kernel thread %s runs on the creator's CPU\n", name ? name : "?");
    k->result = fn(data);
    return &k->task;
}
bool ciuki_chrome9_kthread_should_stop(void) { return true; }
int ciuki_chrome9_kthread_stop(struct task_struct *t)
{
    return container_of(t, struct ciuki_chrome9_kthread, task)->result;
}

/* ---- module references ---------------------------------------------------- */
void ciuki_chrome9_module_get(void) { module_refs++; }
bool ciuki_chrome9_try_module_get(void) { module_refs++; return true; }
void ciuki_chrome9_module_put(void)
{
    if (WARN_ON(!module_refs)) return;
    module_refs--;
}
unsigned ciuki_chrome9_module_refs(void) { return module_refs; }

/* ---- lib/kstrtox.c kstrtobool (6.1.100 lines 375-410) ----------------------- */
int ciuki_chrome9_kstrtobool(const char *s, bool *res)
{
    if (!s) return -EINVAL;
    switch (s[0]) {
    case 'y': case 'Y': case 't': case 'T': case '1':
        *res = true;
        return 0;
    case 'n': case 'N': case 'f': case 'F': case '0':
        *res = false;
        return 0;
    case 'o': case 'O':
        switch (s[1]) {
        case 'n': case 'N':
            *res = true;
            return 0;
        case 'f': case 'F':
            *res = false;
            return 0;
        default:
            break;
        }
        break;
    default:
        break;
    }
    return -EINVAL;
}

/* ---- VGA arbitration and ports ----------------------------------------------
 * vgaarb.c vga_get: the owner's lease grants the legacy resources of this
 * device; nested users count (io_lock_cnt). A revoked lease answers
 * -ENODEV as for a device the arbiter no longer lists. */
int ciuki_chrome9_vga_get(struct pci_dev *pdev, unsigned int rsrc, int interruptible)
{
    (void)rsrc; (void)interruptible;
    struct chrome9_port *p = ciuki_chrome9_current;
    if (!p || pdev != &p->gpu || !ciuki_chrome9_lease_ok(p)) return -ENODEV;
    p->vga_nesting++;
    return 0;
}

void ciuki_chrome9_vga_put(struct pci_dev *pdev, unsigned int rsrc)
{
    (void)rsrc;
    struct chrome9_port *p = ciuki_chrome9_current;
    if (!p || pdev != &p->gpu) return;
    if (WARN_ON(!p->vga_nesting)) return;
    p->vga_nesting--;
}

static bool vga_port(unsigned long port, unsigned bytes) { return port >= 0x3b0 && port + bytes - 1 <= 0x3df; }

u8 ciuki_chrome9_inb(unsigned long port)
{
    struct chrome9_port *p = ciuki_chrome9_current;
    if (!p || !p->io.port_read || !vga_port(port, 1)) {
        if (p) p->stats.port_refused++;
        ciuki_chrome9_log("[chrome9] inb %#lx refused\n", port);
        return 0xff;
    }
    if (!ciuki_chrome9_lease_ok(p)) return 0xff;
    p->stats.port_reads++;
    return (u8)p->io.port_read(p->io.ctx, (u16)port, 1);
}

static void port_write(unsigned long port, u32 value, unsigned bytes)
{
    struct chrome9_port *p = ciuki_chrome9_current;
    if (!p || !p->io.port_write || !vga_port(port, bytes)) {
        if (p) p->stats.port_refused++;
        ciuki_chrome9_log("[chrome9] out %#lx refused\n", port);
        return;
    }
    if (!ciuki_chrome9_lease_ok(p)) return;
    p->stats.port_writes++;
    p->io.port_write(p->io.ctx, (u16)port, value, bytes);
}
void ciuki_chrome9_outb(u8 value, unsigned long port) { port_write(port, value, 1); }
void ciuki_chrome9_outw(u16 value, unsigned long port) { port_write(port, value, 2); }

/* ---- x86 clflush_cache_range through the owner ------------------------------ */
void ciuki_chrome9_clflush_cache_range(const void *address, unsigned int size)
{
    struct chrome9_port *p = ciuki_chrome9_current;
    if (!p || !size) return;
    p->stats.clflushes++;
    if (p->io.clflush) p->io.clflush(p->io.ctx, address, size);
}

/* ---- PCI ------------------------------------------------------------------- */
int ciuki_chrome9_pci_register_driver(struct pci_driver *d)
{
    struct chrome9_port *p = ciuki_chrome9_current;
    if (!p) return -ENODEV;
    if (p->pci_driver) return -EBUSY;
    p->pci_driver = d;
    return 0;
}

void ciuki_chrome9_pci_unregister_driver(struct pci_driver *d)
{
    struct chrome9_port *p = ciuki_chrome9_current;
    if (p && p->pci_driver == d) p->pci_driver = NULL;
}

static unsigned devfn_of(const struct chrome9_port *p, const struct pci_dev *d)
{
    return d == &p->gpu ? PCI_DEVFN(p->cfg.slot, p->cfg.function) : d->devfn;
}

/* The functions of bus 0 the module reads (chrome9_detect_vram: D0F3;
 * chrome9_cbu.c: D0F0, D0F2, D0F3): struct pci_devs the PCI core would
 * have enumerated, with the identity their configuration space reports;
 * NULL for any other slot or an absent function (vendor 0xffff), as
 * pci_get_domain_bus_and_slot answers for no device. */
struct pci_dev *ciuki_chrome9_pci_get_slot(unsigned int bus, unsigned int devfn)
{
    struct chrome9_port *p = ciuki_chrome9_current;
    static const unsigned bridge_devfn[CIUKI_CHROME9_BRIDGES] = { PCI_DEVFN(0, 0), PCI_DEVFN(0, 2), PCI_DEVFN(0, 3) };
    if (!p || bus != 0) return NULL;
    if (devfn == (unsigned int)PCI_DEVFN(p->cfg.slot, p->cfg.function)) return &p->gpu;
    for (unsigned i = 0; i < CIUKI_CHROME9_BRIDGES; i++) {
        if (devfn != bridge_devfn[i]) continue;
        struct pci_dev *d = &p->bridge[i];
        if (!d->vendor) {
            u32 id = 0xffffffffu;
            if (!p->io.pci_read || p->io.pci_read(p->io.ctx, devfn, 0, &id, 4) || (id & 0xffff) == 0xffff) return NULL;
            d->vendor = (unsigned short)id;
            d->device = (unsigned short)(id >> 16);
            d->devfn = devfn;
            d->bus = &p->bus0;
        }
        return d;
    }
    return NULL;
}

static bool known_function(const struct chrome9_port *p, const struct pci_dev *d)
{
    if (d == &p->gpu) return true;
    for (unsigned i = 0; i < CIUKI_CHROME9_BRIDGES; i++)
        if (d == &p->bridge[i] && d->vendor) return true;
    return false;
}

int ciuki_chrome9_pci_read(const struct pci_dev *d, int where, u32 *value, unsigned bytes)
{
    struct chrome9_port *p = ciuki_chrome9_current;
    *value = bytes == 4 ? 0xffffffffu : bytes == 2 ? 0xffffu : 0xffu;
    if (!p || !d || !known_function(p, d) || where < 0 || where > 0xff || ((unsigned)where & (bytes - 1)))
        return PCIBIOS_BAD_REGISTER_NUMBER;
    if (!ciuki_chrome9_lease_ok(p) || !p->io.pci_read) return PCIBIOS_DEVICE_NOT_FOUND;
    p->stats.pci_reads++;
    return p->io.pci_read(p->io.ctx, devfn_of(p, d), (unsigned)where, value, bytes) ? PCIBIOS_DEVICE_NOT_FOUND
                                                                                    : PCIBIOS_SUCCESSFUL;
}

/* Configuration writes the module performs and the owner admits:
 * PCI_COMMAND bus mastering of the GPU (pci_set_master/pci_clear_master,
 * drivers/pci/pci.c __pci_set_master), the GPU's CBU routing registers
 * B0, B8 and B9 and the north bridge's D0F2 9E (chrome9_cbu.c
 * chrome9_cbu_route_*, chrome9_cbu_restore). Any other write is refused
 * with a record, as the owner's gate would. */
static bool admitted_write(const struct chrome9_port *p, const struct pci_dev *d, int where, unsigned bytes)
{
    if (d == &p->gpu)
        return (where == PCI_COMMAND && bytes == 2) || (where == 0xb0 && bytes == 1) ||
               (where == 0xb8 && bytes == 4) || (where == 0xb9 && bytes == 1);
    return d == &p->bridge[1] && where == 0x9e && bytes == 1;
}

int ciuki_chrome9_pci_write(const struct pci_dev *d, int where, u32 value, unsigned bytes)
{
    struct chrome9_port *p = ciuki_chrome9_current;
    if (!p || !d || !known_function(p, d) || where < 0 || where > 0xff || ((unsigned)where & (bytes - 1)))
        return PCIBIOS_BAD_REGISTER_NUMBER;
    if (!ciuki_chrome9_lease_ok(p) || !p->io.pci_write) return PCIBIOS_DEVICE_NOT_FOUND;
    if (!admitted_write(p, d, where, bytes)) {
        p->stats.pci_refused++;
        ciuki_chrome9_log("[chrome9] PCI config write %02x:%02x=%x refused\n", devfn_of(p, d), (unsigned)where,
                          (unsigned)value);
        return PCIBIOS_BAD_REGISTER_NUMBER;
    }
    p->stats.pci_writes++;
    return p->io.pci_write(p->io.ctx, devfn_of(p, d), (unsigned)where, value, bytes) ? PCIBIOS_DEVICE_NOT_FOUND
                                                                                    : PCIBIOS_SUCCESSFUL;
}

/* drivers/pci/pci.c __pci_set_master: PCI_COMMAND's master bit, read,
 * changed only when it differs, is_busmaster follows. */
static void set_master(struct pci_dev *dev, bool enable)
{
    u16 old_cmd, cmd;
    if (pci_read_config_word(dev, PCI_COMMAND, &old_cmd)) return;
    cmd = enable ? (old_cmd | PCI_COMMAND_MASTER) : (old_cmd & ~PCI_COMMAND_MASTER);
    if (cmd != old_cmd) pci_write_config_word(dev, PCI_COMMAND, cmd);
    dev->is_busmaster = enable;
}
void ciuki_chrome9_pci_set_master(struct pci_dev *dev) { set_master(dev, true); }
void ciuki_chrome9_pci_clear_master(struct pci_dev *dev) { set_master(dev, false); }

/* ---- BAR mappings ------------------------------------------------------------
 * drivers/pci/devres.c pcim_iomap: one mapping per BAR, kept in the
 * function's table until the devres release. BAR0/BAR1 are the owner's
 * accessor windows (cookies, port.h); BAR2 is the owner's CPU mapping
 * through the layer's ioremap (its bar_map), maxlen bytes (0: the BAR). */
void __iomem *ciuki_chrome9_pcim_iomap(struct pci_dev *pdev, int bar, unsigned long maxlen)
{
    struct chrome9_port *p = ciuki_chrome9_current;
    if (!p || pdev != &p->gpu || bar < 0 || bar >= DEVICE_COUNT_RESOURCE) return NULL;
    if (p->iomap[bar]) return NULL;          /* pcim_iomap: a BAR is mapped once (WARN_ON(table[bar])) */
    resource_size_t len = pci_resource_len(pdev, bar);
    if (!len) return NULL;
    if (maxlen && maxlen < len) len = maxlen;
    void __iomem *m = NULL;
    if (bar <= 1) {
        if (len > CIUKI_CHROME9_REG_BYTES) return NULL;
        m = (void __iomem *)(CIUKI_CHROME9_COOKIE + (uintptr_t)bar * CIUKI_CHROME9_REG_BYTES);
    } else if (bar == 2) {
        m = ioremap(pci_resource_start(pdev, bar), len);
    }
    p->iomap[bar] = m;
    return m;
}

void __iomem *const *ciuki_chrome9_pcim_iomap_table(struct pci_dev *pdev)
{
    struct chrome9_port *p = ciuki_chrome9_current;
    return p && pdev == &p->gpu ? p->iomap : NULL;
}

/* lib/devres.c devm_ioremap: an uncached mapping of a range of BAR2 (the
 * engine's tail pages when BAR2 is mapped only in part), released with the
 * device's devres (devm_ioremap_release: iounmap) when the owner unbinds
 * the module. fx-chromeh6 part 3: the mapping was never released before,
 * hidden while the owner supplied a whole BAR2 mapping (the layer's ioremap
 * then returned a slice of it); with the kernel owner's on-demand platform
 * ioremap the 72 KiB tail stayed mapped after each unbind. */
static void devm_ioremap_release(void *addr) { iounmap((void __iomem *)addr); }
void __iomem *ciuki_chrome9_devm_ioremap(struct device *dev, resource_size_t offset, resource_size_t size)
{
    void __iomem *addr = ioremap(offset, size);
    if (addr && devm_add_action_or_reset(dev, devm_ioremap_release, (void *)addr)) return NULL;
    return addr;
}

static bool reg_window(const volatile void __iomem *a, unsigned bytes, unsigned *bar, u32 *offset)
{
    uintptr_t v = (uintptr_t)a;
    if (v < CIUKI_CHROME9_COOKIE || v - CIUKI_CHROME9_COOKIE >= 2 * CIUKI_CHROME9_REG_BYTES) return false;
    *bar = (unsigned)((v - CIUKI_CHROME9_COOKIE) / CIUKI_CHROME9_REG_BYTES);
    *offset = (u32)((v - CIUKI_CHROME9_COOKIE) % CIUKI_CHROME9_REG_BYTES);
    (void)bytes;            /* an access crossing the window's end is refused by the accessor */
    return true;
}

u32 ciuki_chrome9_mmio_read(const volatile void __iomem *a, unsigned bytes)
{
    unsigned bar;
    u32 off;
    if (!reg_window(a, bytes, &bar, &off)) {
        if (bytes == 1) return *(const volatile u8 *)a;
        if (bytes == 2) return *(const volatile u16 *)a;
        return *(const volatile u32 *)a;
    }
    struct chrome9_port *p = ciuki_chrome9_current;
    u32 ones = bytes == 4 ? 0xffffffffu : bytes == 2 ? 0xffffu : 0xffu;
    if (!p || !p->io.mmio_read || !p->iomap[bar] || off + bytes > CIUKI_CHROME9_REG_BYTES) {
        if (p) p->stats.mmio_refused++;
        return ones;
    }
    if (!ciuki_chrome9_lease_ok(p)) return ones;
    p->stats.mmio_reads++;
    return p->io.mmio_read(p->io.ctx, bar, off, bytes);
}

void ciuki_chrome9_mmio_write(volatile void __iomem *a, u32 value, unsigned bytes)
{
    unsigned bar;
    u32 off;
    if (!reg_window(a, bytes, &bar, &off)) {
        if (bytes == 1) *(volatile u8 *)a = (u8)value;
        else if (bytes == 2) *(volatile u16 *)a = (u16)value;
        else *(volatile u32 *)a = value;
        return;
    }
    struct chrome9_port *p = ciuki_chrome9_current;
    if (!p || !p->io.mmio_write || !p->iomap[bar] || off + bytes > CIUKI_CHROME9_REG_BYTES) {
        if (p) p->stats.mmio_refused++;
        return;
    }
    if (!ciuki_chrome9_lease_ok(p)) return;
    p->stats.mmio_writes++;
    p->io.mmio_write(p->io.ctx, bar, off, value, bytes);
}

#ifdef CONFIG_64BIT
/* writeq/readq (overlay): movq of plain memory, lo_hi in a register window. */
void ciuki_chrome9_mmio_write64(volatile void __iomem *a, u64 value)
{
    unsigned bar;
    u32 off;
    if (!reg_window(a, 8, &bar, &off)) {
        *(volatile u64 *)a = value;
        return;
    }
    ciuki_chrome9_mmio_write(a, (u32)value, 4);
    ciuki_chrome9_mmio_write((volatile u8 __iomem *)a + 4, (u32)(value >> 32), 4);
}
u64 ciuki_chrome9_mmio_read64(const volatile void __iomem *a)
{
    unsigned bar;
    u32 off;
    if (!reg_window(a, 8, &bar, &off)) return *(const volatile u64 *)a;
    u64 lo = ciuki_chrome9_mmio_read(a, 4);
    return lo | (u64)ciuki_chrome9_mmio_read((const volatile u8 __iomem *)a + 4, 4) << 32;
}
#endif

/* memcpy_fromio/toio, memset_io (arch/x86/lib/iomem.c): byte-exact copies;
 * inside a register window one access per dword (bytes at the edges). */
void ciuki_chrome9_memcpy_fromio(void *d, const volatile void __iomem *s, size_t n)
{
    unsigned bar;
    u32 off;
    if (!reg_window(s, 1, &bar, &off)) {
        memcpy(d, (const void *)s, n);
        return;
    }
    u8 *out = d;
    const volatile u8 __iomem *in = s;
    for (size_t i = 0; i < n;) {
        if (!(((uintptr_t)(in + i)) & 3) && n - i >= 4) {
            u32 v = ciuki_chrome9_mmio_read(in + i, 4);
            memcpy(out + i, &v, 4);
            i += 4;
        } else {
            out[i] = (u8)ciuki_chrome9_mmio_read(in + i, 1);
            i++;
        }
    }
}

void ciuki_chrome9_memcpy_toio(volatile void __iomem *d, const void *s, size_t n)
{
    unsigned bar;
    u32 off;
    if (!reg_window(d, 1, &bar, &off)) {
        memcpy((void *)d, s, n);
        return;
    }
    const u8 *in = s;
    volatile u8 __iomem *out = d;
    for (size_t i = 0; i < n;) {
        if (!(((uintptr_t)(out + i)) & 3) && n - i >= 4) {
            u32 v;
            memcpy(&v, in + i, 4);
            ciuki_chrome9_mmio_write(out + i, v, 4);
            i += 4;
        } else {
            ciuki_chrome9_mmio_write(out + i, in[i], 1);
            i++;
        }
    }
}

void ciuki_chrome9_memset_io(volatile void __iomem *d, int c, size_t n)
{
    unsigned bar;
    u32 off;
    if (!reg_window(d, 1, &bar, &off)) {
        memset((void *)d, c, n);
        return;
    }
    volatile u8 __iomem *out = d;
    for (size_t i = 0; i < n; i++) ciuki_chrome9_mmio_write(out + i, (u8)c, 1);
}

/* ---- debugfs: recorded, never shown (CiukiOS has no debugfs) ----------------- */
void ciuki_chrome9_debugfs_add_file(struct drm_device *dev, const char *name,
                                    int (*show)(struct seq_file *, void *), void *data)
{
    (void)dev; (void)show; (void)data;
    struct chrome9_port *p = ciuki_chrome9_current;
    if (p) p->stats.debugfs_files++;
    ciuki_chrome9_log("[chrome9] debugfs file %s recorded (no debugfs)\n", name);
}

/* ---- GEM ------------------------------------------------------------------- */
/* drm_gem.c (Linux 7.2) drm_gem_vmap/drm_gem_vunmap: the reservation lock
 * around the 6.1.100 core's unlocked pair (drm_internal.h). */
int ciuki_chrome9_gem_vmap(struct drm_gem_object *obj, struct iosys_map *map)
{
    int ret;
    dma_resv_lock(obj->resv, NULL);
    ret = drm_gem_vmap(obj, map);
    dma_resv_unlock(obj->resv);
    return ret;
}

void ciuki_chrome9_gem_vunmap(struct drm_gem_object *obj, struct iosys_map *map)
{
    dma_resv_lock(obj->resv, NULL);
    drm_gem_vunmap(obj, map);
    dma_resv_unlock(obj->resv);
}

/* drm_gem_shmem_helper.c (Linux 7.2) drm_gem_shmem_prime_import_no_map:
 * PRIME import is refused by the layer (doc 4.2: no cross-process buffer
 * sharing; drm_prime_fd_to_handle_ioctl answers -EOPNOTSUPP before any
 * driver import runs), so this entry is never reached; it refuses as the
 * layer does. */
struct drm_gem_object *drm_gem_shmem_prime_import_no_map(struct drm_device *dev, struct dma_buf *buf)
{
    (void)dev; (void)buf;
    return ERR_PTR(-EOPNOTSUPP);
}

/* drm_prime.c (6.1.100) drm_prime_pages_to_sg: the sg table of an object's
 * pages (the shmem helper's drm_gem_shmem_get_sg_table), max_segment the
 * device's dma_max_mapping_size, else UINT_MAX. */
struct sg_table *drm_prime_pages_to_sg(struct drm_device *dev, struct page **pages, unsigned int nr_pages)
{
    struct sg_table *sg;
    size_t max_segment = 0;
    int err;
    sg = kmalloc(sizeof(struct sg_table), GFP_KERNEL);
    if (!sg) return ERR_PTR(-ENOMEM);
    if (dev) max_segment = dma_max_mapping_size(dev->dev);
    if (max_segment == 0 || max_segment > UINT_MAX) max_segment = UINT_MAX;
    err = sg_alloc_table_from_pages_segment(sg, pages, nr_pages, 0, (unsigned long)nr_pages << PAGE_SHIFT,
                                            (unsigned int)max_segment, GFP_KERNEL);
    if (err) {
        kfree(sg);
        sg = ERR_PTR(err);
    }
    return sg;
}

/* The PRIME/dma-buf entries of the 6.1.100 shmem and DMA helpers that run
 * only for an imported object (obj->import_attach), which the layer's
 * PRIME refusal never creates: reaching one is a module bug, recorded with
 * a warning, the request refused. */
void drm_prime_gem_destroy(struct drm_gem_object *obj, struct sg_table *sg)
{
    (void)obj; (void)sg;
    WARN_ONCE(1, "chrome9: drm_prime_gem_destroy without PRIME import");
}
unsigned long drm_prime_get_contiguous_size(struct sg_table *sgt)
{
    (void)sgt;
    WARN_ONCE(1, "chrome9: drm_prime_get_contiguous_size without PRIME import");
    return 0;
}
struct dma_buf *drm_gem_prime_export(struct drm_gem_object *obj, int flags)
{
    (void)obj; (void)flags;
    return ERR_PTR(-EOPNOTSUPP);
}
int dma_buf_mmap(struct dma_buf *buf, struct vm_area_struct *vma, unsigned long pgoff)
{
    (void)buf; (void)vma; (void)pgoff;
    WARN_ONCE(1, "chrome9: dma_buf_mmap without PRIME import");
    return -EOPNOTSUPP;
}
int dma_buf_vmap(struct dma_buf *buf, struct iosys_map *map)
{
    (void)buf; (void)map;
    WARN_ONCE(1, "chrome9: dma_buf_vmap without PRIME import");
    return -EOPNOTSUPP;
}
void dma_buf_vunmap(struct dma_buf *buf, struct iosys_map *map)
{
    (void)buf; (void)map;
    WARN_ONCE(1, "chrome9: dma_buf_vunmap without PRIME import");
}

/* drm_fourcc.c (Linux 7.2 lines 158-168) drm_driver_color_mode_format. */
u32 drm_driver_color_mode_format(struct drm_device *dev, unsigned int color_mode)
{
    switch (color_mode) {
    case 15:
        return drm_driver_legacy_fb_format(dev, 16, 15);
    case 32:
        return drm_driver_legacy_fb_format(dev, 32, 24);
    default:
        return drm_driver_legacy_fb_format(dev, color_mode, color_mode);
    }
}

/* drm_edid.c (Linux 6.3+) drm_edid_connector_add_modes: the modes of the
 * EDID the connector's last drm_edid_connector_update stored (6.1.100
 * keeps it in edid_blob_ptr), through drm_add_edid_modes as
 * _drm_edid_connector_add_modes does; 0 without an EDID. */
int ciuki_chrome9_edid_connector_add_modes(struct drm_connector *connector)
{
    const struct drm_property_blob *blob = connector->edid_blob_ptr;
    if (!blob || !blob->data || blob->length < EDID_LENGTH) return 0;
    return drm_add_edid_modes(connector, (struct edid *)blob->data);
}

/* ---- scatterlists (lib/scatterlist.c 6.1.100) ------------------------------- */
int ciuki_chrome9_sg_alloc_table(struct sg_table *t, unsigned int nents, gfp_t g)
{
    memset(t, 0, sizeof(*t));
    if (!nents) return -EINVAL;
    t->sgl = kcalloc(nents, sizeof(*t->sgl), g);
    if (!t->sgl) return -ENOMEM;
    sg_mark_end(&t->sgl[nents - 1]);
    t->nents = t->orig_nents = nents;
    return 0;
}

void ciuki_chrome9_sg_free_table(struct sg_table *t)
{
    kfree(t->sgl);
    t->sgl = NULL;
    t->nents = t->orig_nents = 0;
}

/* sg_alloc_table_from_pages_segment (6.1.100 lines 565-581 over
 * sg_alloc_append_table_from_pages 442-535, no table to append to):
 * physically contiguous pages squashed into one entry up to max_segment
 * (rounded down to pages, at least one page). */
int ciuki_chrome9_sg_alloc_table_from_pages_segment(struct sg_table *sgt, struct page **pages, unsigned int n_pages,
                                                    unsigned int offset, unsigned long size,
                                                    unsigned int max_segment, gfp_t gfp)
{
    unsigned int chunks = 1, seg_len = 0, cur = 0;
    max_segment = ALIGN_DOWN(max_segment, PAGE_SIZE);
    if (WARN_ON(max_segment < PAGE_SIZE)) return -EINVAL;
    if (!n_pages) return -EINVAL;
    for (unsigned int i = 1; i < n_pages; i++) {
        seg_len += PAGE_SIZE;
        if (seg_len >= max_segment || page_to_pfn(pages[i]) != page_to_pfn(pages[i - 1]) + 1) {
            chunks++;
            seg_len = 0;
        }
    }
    int err = ciuki_chrome9_sg_alloc_table(sgt, chunks, gfp);
    if (err) return err;
    struct scatterlist *s = sgt->sgl;
    for (unsigned int i = 0; i < chunks; i++, s = sg_next(s)) {
        unsigned int j;
        seg_len = 0;
        for (j = cur + 1; j < n_pages; j++) {
            seg_len += PAGE_SIZE;
            if (seg_len >= max_segment || page_to_pfn(pages[j]) != page_to_pfn(pages[j - 1]) + 1) break;
        }
        unsigned long chunk_size = ((unsigned long)(j - cur) << PAGE_SHIFT) - offset;
        sg_set_page(s, pages[cur], (unsigned int)min_t(unsigned long, size, chunk_size), offset);
        size -= min_t(unsigned long, size, chunk_size);
        offset = 0;
        cur = j;
    }
    return 0;
}

/* ---- client mappings of frames (mm/memory.c remap_pfn_range) -----------------
 * Linux fills the page tables at mmap time. The layer gives a client a
 * frame only from a fault handler during a mapping request (map.c
 * linuxdrm_map_pages: a mapping without vm_ops->fault is refused, D2), so
 * the frames are recorded on the vma and its fault handler inserts the
 * frame of the faulting page (vmf_insert_pfn_prot with the vma's
 * protection). The vma keeps the driver's own vm_ops when it has a fault
 * handler; this module's local and DMA objects set none. */
struct remap_record { unsigned long start, pfn, pages; pgprot_t prot; const struct vm_operations_struct *driver_ops; };

static vm_fault_t remap_fault(struct vm_fault *vmf)
{
    struct vm_area_struct *vma = vmf->vma;
    struct remap_record *r = vma->vm_private_data;
    if (!r || vmf->address < r->start) return VM_FAULT_SIGBUS;
    unsigned long page = (vmf->address - r->start) >> PAGE_SHIFT;
    if (page >= r->pages) return VM_FAULT_SIGBUS;
    return vmf_insert_pfn_prot(vma, vmf->address, r->pfn + page, r->prot);
}

static void remap_close(struct vm_area_struct *vma)
{
    struct remap_record *r = vma->vm_private_data;
    const struct vm_operations_struct *ops = r ? r->driver_ops : NULL;
    kfree(r);
    vma->vm_private_data = NULL;
    if (ops && ops->close) ops->close(vma);
}

static const struct vm_operations_struct remap_vm_ops = { .fault = remap_fault, .close = remap_close };

int ciuki_chrome9_remap_pfn_range(struct vm_area_struct *vma, unsigned long addr, unsigned long pfn,
                                  unsigned long size, pgprot_t prot)
{
    /* mm/memory.c remap_pfn_range_notrack: the whole vma for a COW-less
     * mapping, page-aligned; VM_IO | VM_PFNMAP | VM_DONTEXPAND | VM_DONTDUMP. */
    if (addr != vma->vm_start || addr + PAGE_ALIGN(size) != vma->vm_end || (addr & ~PAGE_MASK)) return -EINVAL;
    if (vma->vm_ops && vma->vm_ops->fault) return -EINVAL;   /* a driver fault handler maps its own frames */
    if (vma->vm_private_data) return -EINVAL;
    struct remap_record *r = kzalloc(sizeof(*r), GFP_KERNEL);
    if (!r) return -ENOMEM;
    r->start = addr;
    r->pfn = pfn;
    r->pages = PAGE_ALIGN(size) >> PAGE_SHIFT;
    r->prot = prot;
    r->driver_ops = vma->vm_ops;
    vma->vm_private_data = r;
    vma->vm_ops = &remap_vm_ops;
    vma->vm_flags |= VM_IO | VM_PFNMAP | VM_DONTEXPAND | VM_DONTDUMP;
    return 0;
}

/* ---- DMA (kernel/dma/ops_helpers.c, kernel/dma/direct.c) -------------------- */
/* dma_common_get_sgtable: one entry of the allocation's pages. */
int ciuki_chrome9_dma_get_sgtable(struct device *dev, struct sg_table *sgt, void *cpu_addr, dma_addr_t dma_addr,
                                  size_t size)
{
    (void)dev; (void)dma_addr;
    struct page *page = virt_to_page(cpu_addr);
    if (!page) return -ENXIO;
    int ret = sg_alloc_table(sgt, 1, GFP_KERNEL);
    if (!ret) sg_set_page(sgt->sgl, page, PAGE_ALIGN(size), 0);
    return ret;
}

/* dma_direct_mmap: the frames of the allocation from vm_pgoff, the
 * protection dma_pgprot gives (write-combined for DMA_ATTR_WRITE_COMBINE,
 * the vma's otherwise on coherent x86). */
int ciuki_chrome9_dma_mmap(struct device *dev, struct vm_area_struct *vma, void *cpu_addr, dma_addr_t dma_addr,
                           size_t size, unsigned long attrs)
{
    (void)dev;
    unsigned long user_count = vma_pages(vma);
    unsigned long count = PAGE_ALIGN(size) >> PAGE_SHIFT;
    unsigned long pfn = (unsigned long)(dma_addr >> PAGE_SHIFT);
    (void)cpu_addr;
    if (attrs & DMA_ATTR_WRITE_COMBINE) vma->vm_page_prot = pgprot_writecombine(vma->vm_page_prot);
    if (vma->vm_pgoff >= count || user_count > count - vma->vm_pgoff) return -ENXIO;
    return remap_pfn_range(vma, vma->vm_start, pfn + vma->vm_pgoff, user_count << PAGE_SHIFT, vma->vm_page_prot);
}

/* dma_mmap_pages (kernel/dma/mapping.c). */
int ciuki_chrome9_dma_mmap_pages(struct device *dev, struct vm_area_struct *vma, size_t size, struct page *page)
{
    (void)dev;
    unsigned long count = PAGE_ALIGN(size) >> PAGE_SHIFT;
    if (vma->vm_pgoff >= count || vma_pages(vma) > count - vma->vm_pgoff) return -ENXIO;
    return remap_pfn_range(vma, vma->vm_start, page_to_pfn(page) + vma->vm_pgoff, vma_pages(vma) << PAGE_SHIFT,
                           vma->vm_page_prot);
}
