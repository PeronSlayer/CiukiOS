/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 3: the radeon family's additions to the shared Linux
 * v6.1.100 service layer (src/kernel/drivers/video/linuxdrm,
 * docs/design/gpu-platform-complete.md sections 4-5).
 *
 * Since round 3 the radeon units compile against the shared headers:
 * <ciuki_linuxdrm.h> (types, allocation, locks, waits, time, work, RCU,
 * user copies, files, the DRM core's mm declarations) and the upstream
 * DRM, dma-fence and dma-resv headers vendored in
 * third_party/linux-drm-6.1.100/include. The DRM core (drm_drv.c,
 * drm_file.c, drm_ioctl.c, drm_gem.c, drm_vma_manager.c, drm_mm.c) and the
 * fences (dma-fence.c, dma-resv.c) are the layer's compiled upstream units;
 * round 2's thin adapters gem.c and fence.c and the drm_ioctl copy in
 * device.c are gone (design f7-family-radeon-r300.md section 11).
 *
 * What this header adds is what the layer does not provide (yet), each
 * implemented by the radeon glue (../port.c, ../ttm.c, ../excluded.c):
 *  - PCI: the owner's function as struct pci_dev, configuration space,
 *    ROM image, MSI refusal (doc 4.1: the owner's identity, no discovery);
 *  - register access: ioremap of the register BAR returns the owner's
 *    lent mapping and every access inside it goes through the owner's
 *    validity-checked accessors (design section 3.2), so readl/writel are
 *    redirected below; other ioremaps (the VRAM aperture) are plain;
 *  - contiguous coherent DMA (the PCI GART table, the dummy and write-back
 *    pages: dma_alloc_coherent) and DMA pages (alloc_page), until the
 *    layer's DMA service (doc 4.6, gpuplat round 3) exists;
 *  - request_firmware and request_irq (doc 4.9, 4.7: gpuplat round 3);
 *  - TTM: the declarations of the thin adapter ../ttm.c (doc 4.4: the
 *    layer compiles drivers/gpu/drm/ttm in its round 3);
 *  - declarations of the display, I2C, ACPI, switcheroo and PM paths that
 *    radeon_mode.h and the BIOS units name (decision D4: never run; their
 *    functions are bound to the not-admitted trap).
 * Nothing here redefines a service of the shared header. */
#ifndef CIUKI_RADEON_KMS_LDRM_H
#define CIUKI_RADEON_KMS_LDRM_H
#include <ciuki_linuxdrm.h>
#include <linux/kref.h>
#include <linux/list.h>
#include <linux/dma-fence.h>
#include <linux/dma-resv.h>
#include <linux/iosys-map.h>
#include <drm/drm_gem.h>
#include <drm/drm_vma_manager.h>

/* ---- small services of linux/ the shared header does not carry yet; each
 * is the upstream definition (single CPU, little-endian x86) ------------- */
/* include/linux/byteorder/generic.h on a little-endian CPU */
#define cpu_to_le16(x) ((__le16)(u16)(x))
#define cpu_to_le32(x) ((__le32)(u32)(x))
#define cpu_to_le64(x) ((__le64)(u64)(x))
#define le16_to_cpu(x) ((u16)(__le16)(x))
#define le32_to_cpu(x) ((u32)(__le32)(x))
#define le64_to_cpu(x) ((u64)(__le64)(x))
#define le16_to_cpup(p) (*(const u16 *)(p))
#define le32_to_cpup(p) (*(const u32 *)(p))
#define cpu_to_be32(x) __builtin_bswap32(x)
#define be32_to_cpu(x) __builtin_bswap32(x)
#define cpu_to_be16(x) __builtin_bswap16(x)
#define be16_to_cpu(x) __builtin_bswap16(x)
static inline u32 be32_to_cpup(const __be32 *p)
{ const u8 *v = (const void *)p; return (u32)v[0] << 24 | (u32)v[1] << 16 | (u32)v[2] << 8 | v[3]; }
/* lib/string.c strlcpy: copies at most size-1 bytes, always terminates,
 * returns strlen(src). */
static inline size_t strlcpy(char *dest, const char *src, size_t size)
{
    size_t ret = strlen(src);
    if (size) { size_t len = ret >= size ? size - 1 : ret; memcpy(dest, src, len); dest[len] = '\0'; }
    return ret;
}
/* sprintf: only the display path names it (connector names); bound to
 * the not-admitted trap (../build.py). */
int sprintf(char *, const char *, ...) __printf(2, 3);
/* include/linux/mmap_lock.h: the userptr paths that take it are refused
 * at dispatch (GEM_USERPTR, design 10.4). */
static inline void mmap_read_lock(struct mm_struct *mm) { (void)mm; }
static inline void mmap_read_unlock(struct mm_struct *mm) { (void)mm; }
/* asm/cpufeature.h: radeon_device_is_virtual (radeon_device.c) asks for
 * the hypervisor bit. The baseline machines are bare metal and QEMU has no
 * R300/R4xx device (design section 7), so the answer is "no". */
#define X86_FEATURE_HYPERVISOR (4 * 32 + 31)
static inline bool boot_cpu_has(int feature) { (void)feature; return false; }
/* drm_probe_helper.h (hot-plug: display path, not admitted) */
struct drm_device;
void drm_helper_hpd_irq_event(struct drm_device *dev);
/* kernel/workqueue.c: without CONFIG_WQ_POWER_EFFICIENT the power-efficient
 * queues are the ordinary system queues. */
#define system_power_efficient_wq system_wq
#define system_freezable_power_efficient_wq system_wq
/* include/linux/wait.h */
static inline void __add_wait_queue(struct wait_queue_head *wq_head, struct wait_queue_entry *wq_entry)
{ list_add(&wq_entry->entry, &wq_head->head); }
static inline void __remove_wait_queue(struct wait_queue_head *wq_head, struct wait_queue_entry *wq_entry)
{ (void)wq_head; list_del(&wq_entry->entry); }
/* asm-generic atomic64 on one CPU */
static inline s64 atomic64_xchg(atomic64_t *v, s64 n) { s64 o = v->counter; v->counter = n; return o; }
/* kernel/locking/rwsem.c trylocks on the layer's rwsem record: a held
 * writer fails them (on one thread that writer is the caller). */
static inline int down_read_trylock(struct rw_semaphore *s) { if (s->writer) return 0; s->readers++; return 1; }
static inline int down_write_trylock(struct rw_semaphore *s)
{ if (s->writer || s->readers) return 0; s->writer = 1; return 1; }

/* ---- the radeon platform (../port.c, ../ciuki_radeon_kms.h) -------------- */
u32 ciuki_radeon_kms_readl(const volatile void __iomem *addr);
void ciuki_radeon_kms_writel(u32 value, volatile void __iomem *addr);
u8 ciuki_radeon_kms_readb(const volatile void __iomem *addr);
void ciuki_radeon_kms_writeb(u8 value, volatile void __iomem *addr);
/* Pinned, coherent, physically contiguous pages below 1 GiB (the GART
 * table, the dummy page, the write-back page); *bus is the bus address. */
void *ciuki_radeon_kms_dma_alloc(size_t bytes, dma_addr_t *bus);
void ciuki_radeon_kms_dma_free(void *cpu, size_t bytes, dma_addr_t bus);
void __iomem *ciuki_radeon_kms_ioremap(resource_size_t base, unsigned long size);
void ciuki_radeon_kms_iounmap(volatile void __iomem *addr);

/* ---- MMIO: the owner's lent register mapping (design section 3.2) -------- */
#undef readl_relaxed
#undef writel_relaxed
#undef ioread32
#undef iowrite32
#define readl(a) ciuki_radeon_kms_readl(a)
#define writel(v, a) ciuki_radeon_kms_writel((v), (a))
#define readb(a) ciuki_radeon_kms_readb(a)
#define writeb(v, a) ciuki_radeon_kms_writeb((v), (a))
#define readl_relaxed(a) ciuki_radeon_kms_readl(a)
#define writel_relaxed(v, a) ciuki_radeon_kms_writel((v), (a))
#define ioread32(a) ciuki_radeon_kms_readl(a)
#define iowrite32(v, a) ciuki_radeon_kms_writel((v), (a))
#define ioremap(b, s) ciuki_radeon_kms_ioremap((b), (s))
#define ioremap_wc(b, s) ciuki_radeon_kms_ioremap((b), (s))
#define iounmap(a) ciuki_radeon_kms_iounmap(a)
#define mmiowb() wmb()
/* The i686 kernel maps the lent BARs itself; the module adds no MTRR or
 * PAT entry (arch_phys_wc_add 0 is "no handle", Linux without MTRR). */
static inline int arch_phys_wc_add(unsigned long base, unsigned long size) { (void)base; (void)size; return 0; }
static inline void arch_phys_wc_del(int handle) { (void)handle; }
static inline int arch_io_reserve_memtype_wc(resource_size_t start, resource_size_t size) { (void)start; (void)size; return 0; }
static inline void arch_io_free_memtype_wc(resource_size_t start, resource_size_t size) { (void)start; (void)size; }
#define MEMREMAP_WB 1
void *memremap(resource_size_t offset, size_t size, unsigned long flags);
void memunmap(void *addr);

/* ---- DMA (dma-mapping.h): pages of ../port.c until doc 4.6 lands --------- */
struct page *ciuki_radeon_kms_alloc_page(gfp_t f);
void ciuki_radeon_kms_free_page(struct page *p);
#define alloc_page(f) ciuki_radeon_kms_alloc_page(f)
#define __free_page(p) ciuki_radeon_kms_free_page(p)
static inline dma_addr_t dma_map_page(struct device *d, struct page *p, size_t off, size_t size,
                                      enum dma_data_direction dir)
{ (void)d; (void)size; (void)dir; return p->bus_ciuki + (dma_addr_t)off; }
static inline void dma_unmap_page(struct device *d, dma_addr_t a, size_t size, enum dma_data_direction dir)
{ (void)d; (void)a; (void)size; (void)dir; }
static inline int dma_mapping_error(struct device *d, dma_addr_t a) { (void)d; (void)a; return 0; }
static inline void *dma_alloc_coherent(struct device *d, size_t size, dma_addr_t *bus, gfp_t f)
{ (void)d; (void)f; return ciuki_radeon_kms_dma_alloc(size, bus); }
static inline void dma_free_coherent(struct device *d, size_t size, void *cpu, dma_addr_t bus)
{ (void)d; ciuki_radeon_kms_dma_free(cpu, size, bus); }
int dma_set_mask(struct device *d, u64 mask);
int dma_set_coherent_mask(struct device *d, u64 mask);
int dma_set_mask_and_coherent(struct device *d, u64 mask);
static inline bool dma_addressing_limited(struct device *dev) { (void)dev; return false; }
#ifndef DMA_BIT_MASK
#define DMA_BIT_MASK(n) (((n) == 64) ? ~0ULL : ((1ULL << (n)) - 1))
#endif
/* EFI: the 1998-2004 baseline boots by BIOS only. */
#define EFI_BOOT 0
static inline bool efi_enabled(int feature) { (void)feature; return false; }
/* swiotlb, IOMMU: none on the baseline. */
static inline bool is_swiotlb_active(struct device *dev) { (void)dev; return false; }
static inline unsigned int swiotlb_max_segment(void) { return 0; }
struct iommu_domain;
static inline struct iommu_domain *iommu_get_domain_for_dev(struct device *dev) { (void)dev; return NULL; }
/* asm/set_memory.h: the page attributes of TT pages are left to the i686
 * kernel's PAT-less mapping (write-back), as Linux on x86 without PAT. */
static inline int set_memory_wc(unsigned long addr, int numpages) { (void)addr; (void)numpages; return 0; }
static inline int set_memory_wb(unsigned long addr, int numpages) { (void)addr; (void)numpages; return 0; }
static inline int set_memory_uc(unsigned long addr, int numpages) { (void)addr; (void)numpages; return 0; }
static inline int set_pages_array_wb(struct page **pages, int addrinarray) { (void)pages; (void)addrinarray; return 0; }

/* ---- the userptr helpers (GEM_USERPTR is refused at dispatch: no MMU
 * notifier, design 10.4); declared so radeon_ttm.c/radeon_gem.c compile
 * unchanged, bound to the not-admitted trap. ---------------------------- */
#define FOLL_WRITE 0x01
#define FAULT_FLAG_RETRY_NOWAIT 0x04
struct scatterlist { unsigned long page_link; unsigned int offset, length; dma_addr_t dma_address; };
struct sg_table { struct scatterlist *sgl; unsigned int nents, orig_nents; };
struct sg_page_iter { struct scatterlist *sg; unsigned int sg_pgoffset, __nents; int __pg_advance; };
struct vm_area_struct *find_vma(struct mm_struct *mm, unsigned long addr);
long get_user_pages(unsigned long start, unsigned long nr_pages, unsigned int gup_flags, struct page **pages,
                    struct vm_area_struct **vmas);
int sg_alloc_table_from_pages(struct sg_table *sgt, struct page **pages, unsigned int n_pages, unsigned int offset,
                              unsigned long size, gfp_t gfp_mask);
void sg_free_table(struct sg_table *table);
int dma_map_sgtable(struct device *dev, struct sg_table *sgt, enum dma_data_direction dir, unsigned long attrs);
void dma_unmap_sgtable(struct device *dev, struct sg_table *sgt, enum dma_data_direction dir, unsigned long attrs);
void release_pages(struct page **pages, int nr);
bool __sg_page_iter_next(struct sg_page_iter *piter);
void __sg_page_iter_start(struct sg_page_iter *piter, struct scatterlist *sglist, unsigned int nents,
                          unsigned long pgoffset);
struct page *sg_page_iter_page(struct sg_page_iter *piter);
#define for_each_sgtable_page(sgt, piter, pgoffset) \
    for (__sg_page_iter_start((piter), (sgt)->sgl, (sgt)->orig_nents, pgoffset); __sg_page_iter_next(piter);)
#ifndef untagged_addr
static inline unsigned long untagged_addr(unsigned long addr) { return addr; }
#endif
struct mmu_interval_notifier;
static inline void mmu_notifier_synchronize(void) {}

/* ---- firmware (doc 4.9; ../port.c until the layer's loader lands) -------- */
struct firmware { size_t size; const u8 *data; void *priv; };
int ciuki_radeon_kms_request_firmware(const struct firmware **fw, const char *name, struct device *dev);
void ciuki_radeon_kms_release_firmware(const struct firmware *fw);
#define request_firmware(fw, n, d) ciuki_radeon_kms_request_firmware((fw), (n), (d))
#define release_firmware(fw) ciuki_radeon_kms_release_firmware(fw)

/* ---- interrupts (doc 4.7, decision D5; ../port.c until the layer's IRQ
 * service lands): the owner's claim, polled delivery otherwise ---------- */
#define IRQF_SHARED 0x80
#define IRQ_NOTCONNECTED (1U << 31)
typedef irqreturn_t (*irq_handler_t)(int, void *);
int ciuki_radeon_kms_request_irq(unsigned int irq, irq_handler_t handler, unsigned long flags, const char *name,
                                 void *dev);
void ciuki_radeon_kms_free_irq(unsigned int irq, void *dev);
#define request_irq(i, h, f, n, d) ciuki_radeon_kms_request_irq((i), (h), (f), (n), (d))
#define free_irq(i, d) ciuki_radeon_kms_free_irq((i), (d))
static inline void synchronize_irq(unsigned int irq) { (void)irq; }

/* ---- PCI: the owner's function (no discovery) ----------------------------- */
struct dev_pm_ops {
    int (*suspend)(struct device *); int (*resume)(struct device *); int (*freeze)(struct device *);
    int (*thaw)(struct device *); int (*poweroff)(struct device *); int (*restore)(struct device *);
    int (*runtime_suspend)(struct device *); int (*runtime_resume)(struct device *); int (*runtime_idle)(struct device *);
};
struct dev_pm_domain { struct dev_pm_ops ops; };
struct pci_bus { unsigned char number; struct pci_dev *self; };
struct pci_dev {
    struct device dev;
    struct pci_bus *bus;
    unsigned int devfn;
    unsigned short vendor, device, subsystem_vendor, subsystem_device;
    u8 revision;
    unsigned int irq;
    unsigned int class;
    u64 dma_mask;
    resource_size_t resource_start[6], resource_len[6];
    bool msi_enabled, no_64bit_msi;
    phys_addr_t rom;     /* platform ROM copy (none: 0), radeon_read_platform_bios */
    size_t romlen;
};
#define PCI_ANY_ID (~0u)
#define PCI_VENDOR_ID_ATI 0x1002
#define PCI_VENDOR_ID_APPLE 0x106b
#define PCI_FUNC(devfn) ((devfn) & 0x07)
#define PCI_SLOT(devfn) (((devfn) >> 3) & 0x1f)
#define PCI_DEVFN(s, f) ((((s) & 0x1f) << 3) | ((f) & 0x07))
#define PCI_CAP_ID_AGP 0x02
#define PCI_CAP_ID_EXP 0x10
struct pci_device_id { u32 vendor, device, subvendor, subdevice, class, class_mask; kernel_ulong_t driver_data; };
static inline void *pci_get_drvdata(struct pci_dev *p) { return p->dev.driver_data; }
static inline void pci_set_drvdata(struct pci_dev *p, void *d) { p->dev.driver_data = d; }
static inline resource_size_t pci_resource_start(struct pci_dev *p, int bar) { return p->resource_start[bar]; }
static inline resource_size_t pci_resource_len(struct pci_dev *p, int bar) { return p->resource_len[bar]; }
void pci_set_master(struct pci_dev *p);
void pci_clear_master(struct pci_dev *p);
int pci_save_state(struct pci_dev *p);
void pci_restore_state(struct pci_dev *p);
int pci_find_capability(struct pci_dev *p, int cap);
int pci_read_config_byte(const struct pci_dev *p, int where, u8 *v);
int pci_read_config_word(const struct pci_dev *p, int where, u16 *v);
int pci_read_config_dword(const struct pci_dev *p, int where, u32 *v);
int pci_write_config_byte(const struct pci_dev *p, int where, u8 v);
int pci_write_config_word(const struct pci_dev *p, int where, u16 v);
int pci_write_config_dword(const struct pci_dev *p, int where, u32 v);
static inline int pci_is_pcie(struct pci_dev *p) { return pci_find_capability(p, PCI_CAP_ID_EXP) != 0; }
static inline int pci_domain_nr(struct pci_bus *b) { (void)b; return 0; }
#define to_pci_dev(d) container_of(d, struct pci_dev, dev)
#define DEVICE_COUNT_RESOURCE 6
#define IORESOURCE_IO 0x00000100
#define IORESOURCE_MEM 0x00000200
typedef int pci_power_t;
#define PCI_D0 ((pci_power_t)0)
#define PCI_D3hot ((pci_power_t)3)
#define PCI_D3cold ((pci_power_t)4)
unsigned long pci_resource_flags(struct pci_dev *p, int bar);
void __iomem *pci_iomap(struct pci_dev *p, int bar, unsigned long max);
void pci_iounmap(struct pci_dev *p, void __iomem *addr);
int pci_enable_device(struct pci_dev *p);
void pci_disable_device(struct pci_dev *p);
int pci_set_power_state(struct pci_dev *p, pci_power_t state);
static inline bool pci_is_thunderbolt_attached(struct pci_dev *p) { (void)p; return false; }
int pci_enable_msi(struct pci_dev *p);
void pci_disable_msi(struct pci_dev *p);
#define PCI_DEVICE_ID_ATI_RADEON_QY 0x5159
/* The expansion ROM image of the owner's function (pci_map_rom, the
 * platform's rom service: the legacy VGA shadow or the ROM BAR copy). */
void __iomem *pci_map_rom(struct pci_dev *pdev, size_t *size);
void pci_unmap_rom(struct pci_dev *pdev, void __iomem *rom);
/* Registration (replaced by the layer's bind, doc 4.1): declared so
 * radeon_drv.c compiles unchanged; module_init/module_exit reference
 * nothing, so the pci_driver path is never emitted. */
struct pci_driver {
    const char *name;
    const struct pci_device_id *id_table;
    int (*probe)(struct pci_dev *dev, const struct pci_device_id *id);
    void (*remove)(struct pci_dev *dev);
    void (*shutdown)(struct pci_dev *dev);
    struct { const struct dev_pm_ops *pm; } driver;
};
int pci_register_driver(struct pci_driver *drv);
void pci_unregister_driver(struct pci_driver *drv);
static inline void pci_ignore_hotplug(struct pci_dev *dev) { (void)dev; }
#ifndef module_init
#define module_init(fn)
#define module_exit(fn)
#endif
/* linux/pm_runtime.h, linux/console.h: no runtime PM, no fbcon. */
static inline void pm_runtime_put_noidle(struct device *d) { (void)d; }
static inline void pm_runtime_get_noresume(struct device *d) { (void)d; }
static inline int pm_runtime_get_sync(struct device *d) { (void)d; return 0; }
static inline void pm_runtime_mark_last_busy(struct device *d) { (void)d; }
static inline int pm_runtime_put_autosuspend(struct device *d) { (void)d; return 0; }
static inline void pm_runtime_forbid(struct device *d) { (void)d; }
static inline void pm_runtime_allow(struct device *d) { (void)d; }
static inline void pm_runtime_use_autosuspend(struct device *d) { (void)d; }
static inline void pm_runtime_set_autosuspend_delay(struct device *d, int delay) { (void)d; (void)delay; }
static inline int pm_runtime_set_active(struct device *d) { (void)d; return 0; }
static inline void pm_runtime_enable(struct device *d) { (void)d; }
static inline void pm_runtime_disable(struct device *d) { (void)d; }
static inline int pm_runtime_autosuspend(struct device *d) { (void)d; return 0; }
#define DPM_FLAG_NO_DIRECT_COMPLETE (1u << 1)
static inline void dev_pm_set_driver_flags(struct device *d, u32 flags) { (void)d; (void)flags; }
static inline void console_lock(void) {}
static inline void console_unlock(void) {}
/* VGA arbiter and switcheroo: one legacy GPU per machine in the baseline. */
#define VGA_RSRC_NONE 0x00
#define VGA_RSRC_LEGACY_IO 0x01
#define VGA_RSRC_LEGACY_MEM 0x02
#define VGA_RSRC_LEGACY_MASK (VGA_RSRC_LEGACY_IO | VGA_RSRC_LEGACY_MEM)
#define VGA_RSRC_NORMAL_IO 0x04
#define VGA_RSRC_NORMAL_MEM 0x08
enum vga_switcheroo_state { VGA_SWITCHEROO_OFF, VGA_SWITCHEROO_ON, VGA_SWITCHEROO_NOT_FOUND };
struct vga_switcheroo_client_ops {
    void (*set_gpu_state)(struct pci_dev *dev, enum vga_switcheroo_state);
    void (*reprobe)(struct pci_dev *dev);
    bool (*can_switch)(struct pci_dev *dev);
    void (*gpu_bound)(struct pci_dev *dev, int id);
};
int vga_client_register(struct pci_dev *pdev, unsigned int (*set_decode)(struct pci_dev *pdev, bool state));
static inline void vga_client_unregister(struct pci_dev *pdev) { (void)pdev; }
int vga_switcheroo_register_client(struct pci_dev *dev, const struct vga_switcheroo_client_ops *ops,
                                   bool driver_power_control);
void vga_switcheroo_unregister_client(struct pci_dev *dev);
int vga_switcheroo_init_domain_pm_ops(struct device *dev, struct dev_pm_domain *domain);
void vga_switcheroo_fini_domain_pm_ops(struct device *dev);
static inline bool vga_switcheroo_handler_flags(void) { return false; }
static inline int vga_switcheroo_process_delayed_switch(void) { return 0; }
static inline bool vga_switcheroo_client_probe_defer(struct pci_dev *pdev) { (void)pdev; return false; }
static inline bool vga_default_device_unused(void) { return false; }

/* ---- tracepoints: compiled out (the layer's CONFIG_TRACEPOINTS=n) -------- */
#ifndef TRACE_EVENT
#define TP_PROTO(args...) args
#define TP_ARGS(args...) args
#define TP_STRUCT__entry(args...)
#define TP_fast_assign(args...)
#define TP_printk(args...)
#define TRACE_EVENT(name, proto, args, tstruct, assign, print) static inline void trace_##name(proto) {}
#define DECLARE_EVENT_CLASS(name, proto, args, tstruct, assign, print)
#define DEFINE_EVENT(template, name, proto, args) static inline void trace_##name(proto) {}
#endif

/* ---- asm/unaligned.h (x86: unaligned loads are plain) -------------------- */
static inline u16 get_unaligned_le16(const void *p) { u16 v; memcpy(&v, p, 2); return v; }
static inline u32 get_unaligned_le32(const void *p) { u32 v; memcpy(&v, p, 4); return v; }
static inline void put_unaligned_le16(u16 v, void *p) { memcpy(p, &v, 2); }
static inline void put_unaligned_le32(u32 v, void *p) { memcpy(p, &v, 4); }

/* ---- list_sort (lib/list_sort.c: a stable merge sort) --------------------- */
typedef int (*list_cmp_func_t)(void *, const struct list_head *, const struct list_head *);
void list_sort(void *priv, struct list_head *head, list_cmp_func_t cmp);

/* ---- hashtable.h, interval_tree.h (types only: radeon_vm.c and the
 * userptr notifier are excluded) ----------------------------------------- */
struct interval_tree_node { struct rb_node rb; unsigned long start, last, __subtree_last; };
#define DECLARE_HASHTABLE(name, bits) struct hlist_head name[1 << (bits)]

/* ---- AGP (radeon.agpmode=-1, the v6.1.100 default; CONFIG_AGP not set) --- */
#include <linux/agp_backend.h>

/* ---- I2C, backlight, ACPI, misc device types the display paths embed ----- */
struct i2c_adapter { struct device dev; void *algo_data; char name[48]; int class; };
struct i2c_algo_bit_data {
    void *data;
    void (*setsda)(void *, int);
    void (*setscl)(void *, int);
    int (*getsda)(void *);
    int (*getscl)(void *);
    int (*pre_xfer)(struct i2c_adapter *);
    void (*post_xfer)(struct i2c_adapter *);
    int udelay, timeout;
};
struct i2c_msg { u16 addr, flags, len; u8 *buf; };
struct i2c_client;
#define I2C_NAME_SIZE 20
struct i2c_board_info { char type[I2C_NAME_SIZE]; unsigned short flags; unsigned short addr; void *platform_data; int irq; };
struct i2c_client *i2c_new_client_device(struct i2c_adapter *adap, struct i2c_board_info const *info);
struct backlight_device;
struct card_info;
struct cs_section_def;
struct platform_device;
struct acpi_bus_event;

#include "ciuki_radeon_kms_kms.h"
#include "ciuki_radeon_kms_ttm.h"
#endif
