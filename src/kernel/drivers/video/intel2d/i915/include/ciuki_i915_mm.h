/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915: memory, pages, scatterlists, DMA, MMIO, PCI and device services
 * for the i915 port (ciuki_i915_linux.h). Allocation goes to the owner's
 * allocator (port.c ciuki_i915_alloc); pages are the leased pinned pages
 * (i915_port.h); MMIO addresses are tokens inside the reserved range
 * CIUKI_I915_MMIO_COOKIE that readl/writel hand to the owner's callbacks. */
#ifndef CIUKI_I915_MM_H
#define CIUKI_I915_MM_H

struct vm_fault;
struct device;
struct file;
struct mm_struct;
struct vm_operations_struct;
struct debugfs_regset32;

/* ---- slab, gfp, vmalloc -------------------------------------------------- */
#define GFP_KERNEL 0x0cc0u
#define GFP_NOWAIT 0x0800u
#define GFP_ATOMIC 0x0a20u
#define GFP_NOIO 0x0c00u
#define GFP_NOFS 0x0c40u
#define GFP_USER 0x0cc4u
#define GFP_DMA32 0x0004u
#define GFP_HIGHUSER 0x0cc6u
#define GFP_TRANSHUGE 0
#define __GFP_ZERO 0x100u
#define __GFP_NOWARN 0x2000u
#define __GFP_RETRY_MAYFAIL 0x4000u
#define __GFP_NORETRY 0x10000u
#define __GFP_NOFAIL 0x8000u
#define __GFP_HIGHMEM 0x02u
#define __GFP_DMA32 0x04u
#define __GFP_RECLAIM 0x400u
#define __GFP_DIRECT_RECLAIM 0x400u
#define __GFP_KSWAPD_RECLAIM 0x800u
#define __GFP_MOVABLE 0x08u
#define __GFP_RECLAIMABLE 0x10u
#define __GFP_IO 0x40u
#define __GFP_FS 0x80u
#define __GFP_COMP 0x40000u
#define __GFP_NOMEMALLOC 0x80000u
#define __GFP_HIGH 0x20u
#define __GFP_ACCOUNT 0x400000u
#define gfpflags_allow_blocking(g) (!!((g) & __GFP_DIRECT_RECLAIM))
#define SLAB_HWCACHE_ALIGN 0x2000u
#define SLAB_RECLAIM_ACCOUNT 0x20000u
#define SLAB_TYPESAFE_BY_RCU 0x80000u
#define ZERO_SIZE_PTR ((void *)16)
#define ZERO_OR_NULL_PTR(x) ((unsigned long)(x) <= (unsigned long)ZERO_SIZE_PTR)
void *ciuki_i915_alloc(size_t bytes, gfp_t gfp);
void ciuki_i915_free(const void *p);
static inline void *kmalloc(size_t n, gfp_t g) { return ciuki_i915_alloc(n, g); }
static inline void *kzalloc(size_t n, gfp_t g) { return ciuki_i915_alloc(n, g | __GFP_ZERO); }
static inline void *kcalloc(size_t c, size_t n, gfp_t g) { size_t b; return __builtin_mul_overflow(c, n, &b) ? NULL : kzalloc(b, g); }
static inline void *kmalloc_array(size_t c, size_t n, gfp_t g) { size_t b; return __builtin_mul_overflow(c, n, &b) ? NULL : kmalloc(b, g); }
#define kvmalloc kmalloc
#define kvzalloc kzalloc
#define kvcalloc kcalloc
#define kvmalloc_array kmalloc_array
#define kmalloc_node(n, g, nid) kmalloc(n, g)
#define kzalloc_node(n, g, nid) kzalloc(n, g)
#define vmalloc(n) kmalloc(n, GFP_KERNEL)
#define vzalloc(n) kzalloc(n, GFP_KERNEL)
#define vfree(p) ciuki_i915_free(p)
#define kvfree(p) ciuki_i915_free(p)
static inline void kfree(const void *p) { ciuki_i915_free(p); }
#define kfree_sensitive kfree
#define kmemdup(src, len, gfp) ({ void *__p = kmalloc(len, gfp); if (__p) memcpy(__p, src, len); __p; })
struct kmem_cache { size_t size; const char *name; void (*ctor)(void *); };
struct kmem_cache *kmem_cache_create(const char *, unsigned int, unsigned int, slab_flags_t, void (*)(void *));
void kmem_cache_destroy(struct kmem_cache *);
#define KMEM_CACHE(__struct, __flags) kmem_cache_create(#__struct, sizeof(struct __struct), __alignof__(struct __struct), (__flags), NULL)
void *kmem_cache_alloc(struct kmem_cache *c, gfp_t g);
static inline void *kmem_cache_zalloc(struct kmem_cache *c, gfp_t g) { return kmem_cache_alloc(c, g | __GFP_ZERO); }
static inline void kmem_cache_free(struct kmem_cache *c, void *p) { (void)c; kfree(p); }
#define kmem_cache_shrink(c) 0

/* ---- pages, scatterlists (linux/mm.h, scatterlist.h) --------------------- */
/* A page is the descriptor of one leased 4 KiB page: its CPU address in the
 * owner's direct map and its bus address (i686: physical address). */
struct page { unsigned long flags; void *virtual; dma_addr_t dma; atomic_t _refcount; struct list_head lru; unsigned long private; struct address_space *mapping; pgoff_t index; };
struct folio { struct page page; };
struct pagevec { unsigned char nr; bool percpu_pvec_drained; struct page *pages[15]; };
struct address_space { void *host; unsigned long nrpages; gfp_t gfp_mask; };
struct vm_area_struct { unsigned long vm_start, vm_end, vm_flags, vm_pgoff; void *vm_private_data; const struct vm_operations_struct *vm_ops; struct file *vm_file; pgprot_t vm_page_prot; struct mm_struct *vm_mm; };
struct vm_operations_struct { void (*open)(struct vm_area_struct *); void (*close)(struct vm_area_struct *); int (*fault)(struct vm_fault *); int (*access)(struct vm_area_struct *, unsigned long, void *, int, int); };
struct vm_fault { struct vm_area_struct *vma; unsigned long address; pgoff_t pgoff; unsigned int flags; struct page *page; };
typedef unsigned int vm_fault_t;
struct mm_struct { int unused; atomic_t mm_count; };
struct mmu_notifier { int unused; };
struct mmu_interval_notifier { int unused; unsigned long invalidate_seq; struct mm_struct *mm; };
struct mmu_notifier_range { unsigned long start, end; };
struct mmu_interval_notifier_ops { bool (*invalidate)(struct mmu_interval_notifier *, const struct mmu_notifier_range *, unsigned long); };
struct shrinker { unsigned long (*count_objects)(struct shrinker *, void *); unsigned long (*scan_objects)(struct shrinker *, void *); long batch; int seeks; unsigned flags; };
struct shrink_control { gfp_t gfp_mask; unsigned long nr_to_scan, nr_scanned; };
#define DEFAULT_SEEKS 2
#define SHRINK_STOP (~0UL)
#define VM_PFNMAP 0x400u
#define VM_IO 0x4000u
#define VM_DONTEXPAND 0x40000u
#define VM_DONTDUMP 0x4000000u
#define VM_WRITE 0x2u
#define VM_MAYWRITE 0x20u
#define VM_FAULT_SIGBUS 0x2u
#define VM_FAULT_NOPAGE 0x100u
#define VM_FAULT_OOM 0x1u
#define VM_FAULT_SIGSEGV 0x40u
#define PAGE_KERNEL ((pgprot_t){ 0x63 })
#define PAGE_KERNEL_IO ((pgprot_t){ 0x63 })
#define pgprot_writecombine(p) (p)
#define pgprot_noncached(p) (p)
#define pgprot_decrypted(p) (p)
#define pgprot_val(p) ((p).pgprot)
#define __pgprot(x) ((pgprot_t){ (x) })
#define page_address(pg) ((pg)->virtual)
/* Page allocation draws from the leased window's backing (port.c): the port
 * never takes pages the owner did not lease. */
struct page *alloc_pages(gfp_t, unsigned int order);
#define alloc_page(gfp) alloc_pages((gfp), 0)
void __free_pages(struct page *, unsigned int order);
#define __free_page(pg) __free_pages((pg), 0)
unsigned long __get_free_pages(gfp_t, unsigned int order);
void free_pages(unsigned long addr, unsigned int order);
#define __get_free_page(gfp) __get_free_pages((gfp), 0)
#define free_page(addr) free_pages((addr), 0)
phys_addr_t ciuki_i915_virt_to_phys(const volatile void *);
#define virt_to_phys(a) ciuki_i915_virt_to_phys(a)
#define set_pages_uc(pg, n) 0
#define set_pages_wb(pg, n) 0
#define set_pages_wc(pg, n) 0
#define page_to_phys(pg) ((phys_addr_t)(pg)->dma)
#define page_to_pfn(pg) ((unsigned long)(pg)->dma >> PAGE_SHIFT)
#define PFN_PHYS(x) ((phys_addr_t)(x) << PAGE_SHIFT)
#define PHYS_PFN(x) ((unsigned long)((x) >> PAGE_SHIFT))
#define PFN_DOWN(x) ((x) >> PAGE_SHIFT)
#define PFN_UP(x) (((x) + PAGE_SIZE - 1) >> PAGE_SHIFT)
#define pfn_to_page(pfn) ciuki_i915_pfn_to_page(pfn)
struct page *ciuki_i915_pfn_to_page(unsigned long pfn);
#define get_page(pg) atomic_inc(&(pg)->_refcount)
#define put_page(pg) atomic_dec(&(pg)->_refcount)
#define page_count(pg) atomic_read(&(pg)->_refcount)
#define set_page_dirty(pg) 0
#define set_page_dirty_lock(pg) 0
#define mark_page_accessed(pg) ((void)(pg))
#define PageHighMem(pg) 0
#define PageDirty(pg) 0
#define nth_page(pg, n) ((pg) + (n))
#define kmap(pg) page_address(pg)
#define kunmap(pg) ((void)(pg))
#define kmap_atomic(pg) page_address(pg)
#define kunmap_atomic(a) ((void)(a))
#define kmap_local_page(pg) page_address(pg)
#define kunmap_local(a) ((void)(a))
/* One virtual range for pages that are consecutive in the leased backing
 * (the window allocator hands out contiguous runs); NULL otherwise, which
 * the upstream callers report as -ENOMEM (port.c). */
void *vmap(struct page **pages, unsigned int count, unsigned long flags, pgprot_t prot);
#define vunmap(a) ((void)(a))
#define VM_MAP 4
#define is_vmalloc_addr(a) 0
#define virt_to_page(a) ciuki_i915_virt_to_page(a)
struct page *ciuki_i915_virt_to_page(const void *);
#define offset_in_folio(f, p) offset_in_page(p)
#define pagevec_init(pv) ((pv)->nr = 0)
#define pagevec_count(pv) ((pv)->nr)
#define pagevec_space(pv) (15 - (pv)->nr)
#define pagevec_add(pv, pg) ((pv)->pages[(pv)->nr++] = (pg), pagevec_space(pv))
#define check_move_unevictable_pages(pv) ((void)(pv))
#define __pagevec_release(pv) ((pv)->nr = 0)
#define mapping_set_unevictable(m) ((void)(m))
#define unmap_mapping_range(m, s, l, e) ((void)(m))
#define mapping_clear_unevictable(m) ((void)(m))
#define mapping_gfp_mask(m) ((m)->gfp_mask)
#define mapping_gfp_constraint(m, g) ((m)->gfp_mask & (g))
#define mapping_set_gfp_mask(m, g) ((m)->gfp_mask = (g))
#define totalram_pages() 65536UL
#define si_meminfo(i) ((void)(i))
struct scatterlist { unsigned long page_link; unsigned int offset, length; dma_addr_t dma_address; unsigned int dma_length; };
struct sg_table { struct scatterlist *sgl; unsigned int nents, orig_nents; };
struct sg_page_iter { struct scatterlist *sg; unsigned int sg_pgoffset, __nents; int __pg_advance; };
struct sg_dma_page_iter { struct sg_page_iter base; };
#define SG_CHAIN 0x01UL
#define SG_END 0x02UL
#define SG_PAGE_LINK_MASK (SG_CHAIN | SG_END)
#define sg_is_chain(sg) ((sg)->page_link & SG_CHAIN)
#define sg_is_last(sg) ((sg)->page_link & SG_END)
#define sg_chain_ptr(sg) ((struct scatterlist *)((sg)->page_link & ~SG_PAGE_LINK_MASK))
static inline struct page *sg_page(struct scatterlist *sg) { return (struct page *)(sg->page_link & ~SG_PAGE_LINK_MASK); }
static inline void sg_assign_page(struct scatterlist *sg, struct page *pg) { sg->page_link = (sg->page_link & SG_PAGE_LINK_MASK) | (unsigned long)pg; }
static inline void sg_set_page(struct scatterlist *sg, struct page *pg, unsigned int len, unsigned int off) { sg_assign_page(sg, pg); sg->offset = off; sg->length = len; }
static inline void sg_mark_end(struct scatterlist *sg) { sg->page_link |= SG_END; sg->page_link &= ~SG_CHAIN; }
static inline void sg_unmark_end(struct scatterlist *sg) { sg->page_link &= ~SG_END; }
static inline struct scatterlist *sg_next(struct scatterlist *sg) { if (sg_is_last(sg)) return NULL; sg++; if (sg_is_chain(sg)) sg = sg_chain_ptr(sg); return sg; }
#define sg_dma_address(sg) ((sg)->dma_address)
#define sg_dma_len(sg) ((sg)->dma_length)
#define sg_virt(sg) ((char *)page_address(sg_page(sg)) + (sg)->offset)
#define sg_phys(sg) (page_to_phys(sg_page(sg)) + (sg)->offset)
#define for_each_sg(sglist, sg, nr, __i) for (__i = 0, sg = (sglist); __i < (nr); __i++, sg = sg_next(sg))
int sg_alloc_table(struct sg_table *, unsigned int, gfp_t);
void sg_free_table(struct sg_table *);
void sg_init_table(struct scatterlist *, unsigned int);
#define sg_init_one(sg, buf, len) (sg_init_table(sg, 1), sg_set_page(sg, virt_to_page(buf), len, offset_in_page(buf)))
#define sg_page_count(sg) (PAGE_ALIGN((sg)->offset + (sg)->length) >> PAGE_SHIFT)
#define sg_dma_page_count(sg) (PAGE_ALIGN((sg)->offset + sg_dma_len(sg)) >> PAGE_SHIFT)
#define for_each_sgtable_page(sgt, piter, pgoffset) for ((void)(piter); 0; )
#define for_each_sgtable_dma_page(sgt, dma_iter, pgoffset) for ((void)(dma_iter); 0; )
#define for_each_sgtable_sg(sgt, sg, i) for_each_sg((sgt)->sgl, sg, (sgt)->orig_nents, i)
#define for_each_sgtable_dma_sg(sgt, sg, i) for_each_sg((sgt)->sgl, sg, (sgt)->nents, i)
#define sg_page_iter_page(piter) ((struct page *)0)
#define sg_page_iter_dma_address(iter) ((dma_addr_t)0)

/* ---- DMA (linux/dma-mapping.h): bus address = physical address ---------- */
enum dma_data_direction { DMA_BIDIRECTIONAL = 0, DMA_TO_DEVICE = 1, DMA_FROM_DEVICE = 2, DMA_NONE = 3 };
#define DMA_BIT_MASK(n) (((n) == 64) ? ~0ULL : ((1ULL << (n)) - 1))
#define DMA_MAPPING_ERROR (~(dma_addr_t)0)
#define DMA_ATTR_SKIP_CPU_SYNC (1UL << 5)
#define DMA_ATTR_NO_WARN (1UL << 8)
#define dma_map_page(dev, pg, off, sz, dir) (page_to_phys(pg) + (off))
#define dma_map_page_attrs(dev, pg, off, sz, dir, a) dma_map_page(dev, pg, off, sz, dir)
#define dma_unmap_page(dev, a, sz, dir) ((void)(a))
#define dma_unmap_page_attrs(dev, a, sz, dir, at) ((void)(a))
#define dma_mapping_error(dev, a) ((a) == DMA_MAPPING_ERROR)
#define dma_map_sgtable(dev, sgt, dir, a) (ciuki_i915_dma_map_sg((sgt)->sgl, (sgt)->orig_nents) > 0 ? ((sgt)->nents = (sgt)->orig_nents, 0) : -ENOMEM)
#define dma_unmap_sgtable(dev, sgt, dir, a) ((void)(sgt))
/* kernel/dma/direct.c dma_direct_map_sg on a machine without an IOMMU:
 * every entry's bus address is its page's physical address (port.c). */
int ciuki_i915_dma_map_sg(struct scatterlist *sg, int nents);
#define dma_map_sg_attrs(dev, sg, n, dir, a) ciuki_i915_dma_map_sg((sg), (n))
#define dma_map_sg(dev, sg, n, dir) ciuki_i915_dma_map_sg((sg), (n))
#define dma_unmap_sg_attrs(dev, sg, n, dir, a) ((void)(sg))
#define dma_map_resource(dev, a, sz, dir, at) ((dma_addr_t)(a))
#define dma_unmap_resource(dev, a, sz, dir, at) ((void)(a))
#define dma_set_mask_and_coherent(dev, m) 0
#define dma_set_mask(dev, m) 0
#define dma_set_coherent_mask(dev, m) 0
#define dma_set_max_seg_size(dev, s) 0
#define dma_max_mapping_size(dev) ((size_t)-1)
#define dma_get_max_seg_size(dev) 0x10000u

/* ---- MMIO (asm/io.h, linux/io-mapping.h, linux/iosys-map.h) ------------- */
#define CIUKI_I915_MMIO_COOKIE 0x40000000ul   /* never dereferenced */
#define CIUKI_I915_MMIO_BYTES 0x00080000ul
u32 ciuki_i915_mmio_read(const volatile void __iomem *, unsigned bytes);
void ciuki_i915_mmio_write(volatile void __iomem *, u32, unsigned bytes);
#define readl(a) ciuki_i915_mmio_read((a), 4)
#define readw(a) ((u16)ciuki_i915_mmio_read((a), 2))
#define readb(a) ((u8)ciuki_i915_mmio_read((a), 1))
#define writel(v, a) ciuki_i915_mmio_write((a), (u32)(v), 4)
#define writew(v, a) ciuki_i915_mmio_write((a), (u16)(v), 2)
#define writeb(v, a) ciuki_i915_mmio_write((a), (u8)(v), 1)
#define readl_relaxed readl
#define writel_relaxed writel
#define ioread32 readl
#define iowrite32 writel
#define ioread16 readw
#define iowrite16 writew
#define ioread8 readb
#define iowrite8 writeb
static inline u64 readq(const volatile void __iomem *a) { u32 lo = readl(a); u32 hi = readl((const volatile char __iomem *)a + 4); return lo | ((u64)hi << 32); }
static inline void writeq(u64 v, volatile void __iomem *a) { writel((u32)v, a); writel((u32)(v >> 32), (volatile char __iomem *)a + 4); }
#define lo_hi_readq readq
#define lo_hi_writeq writeq
#define memcpy_fromio(d, s, n) memcpy((d), (const void *)(s), (n))
#define memcpy_toio(d, s, n) memcpy((void *)(d), (s), (n))
#define memset_io(d, c, n) memset((void *)(d), (c), (n))
void __iomem *ciuki_i915_ioremap(resource_size_t bus, unsigned long bytes);
#define ioremap(a, s) ciuki_i915_ioremap((a), (s))
#define ioremap_wc(a, s) ciuki_i915_ioremap((a), (s))
#define iounmap(a) ((void)(a))
#define wbinvd_on_all_cpus() ciuki_i915_wbinvd()
void ciuki_i915_wbinvd(void);
void ciuki_i915_clflush_range(void *, unsigned long);
#define clflush_cache_range(a, n) ciuki_i915_clflush_range((a), (n))
#define arch_has_clflush_ciuki() 1
struct io_mapping { resource_size_t base; unsigned long size; pgprot_t prot; void __iomem *iomem; };
/* The aperture (GMADR) mapping of the GGTT: an offset is resolved through
 * the PTE the GTT holds for it to the leased backing page it maps (every
 * page the port binds is one); a range must map consecutive backing pages.
 * NULL (or the fault sink for the atomic forms, which upstream does not
 * check) when an entry maps no backing page (port.c). */
#define io_mapping_init_wc(iomap, base_, size_) ((iomap)->base = (base_), (iomap)->size = (size_), (iomap))
#define io_mapping_fini(iomap) ((void)(iomap))
void __iomem *ciuki_i915_aperture_map(struct io_mapping *, unsigned long offset, unsigned long size, bool atomic);
#define io_mapping_map_wc(m, off, sz) ciuki_i915_aperture_map((m), (off), (sz), false)
#define io_mapping_map_atomic_wc(m, off) ciuki_i915_aperture_map((m), (off), PAGE_SIZE, true)
#define io_mapping_unmap_atomic(a) ((void)(a))
#define io_mapping_unmap(a) ((void)(a))
#define io_mapping_map_local_wc(m, off) ciuki_i915_aperture_map((m), (off), PAGE_SIZE, true)
#define io_mapping_unmap_local(a) ((void)(a))
struct iosys_map { union { void __iomem *vaddr_iomem; void *vaddr; }; bool is_iomem; };
#define IOSYS_MAP_INIT_VADDR(v) { .vaddr = (v), .is_iomem = false }
#define iosys_map_set_vaddr(m, v) ((m)->vaddr = (v), (m)->is_iomem = false)
#define iosys_map_set_vaddr_iomem(m, v) ((m)->vaddr_iomem = (v), (m)->is_iomem = true)
#define iosys_map_is_null(m) (!(m)->vaddr)
#define iosys_map_clear(m) ((m)->vaddr = NULL, (m)->is_iomem = false)
#define iosys_map_memcpy_to(m, off, src, len) memcpy((char *)(m)->vaddr + (off), (src), (len))
#define iosys_map_memcpy_from(dst, m, off, len) memcpy((dst), (char *)(m)->vaddr + (off), (len))
#define iosys_map_rd(m, off, type) (*(type *)((char *)(m)->vaddr + (off)))
#define iosys_map_wr(m, off, type, val) (*(type *)((char *)(m)->vaddr + (off)) = (val))
#define iosys_map_memset(m, off, v, len) memset((char *)(m)->vaddr + (off), (v), (len))
#define iosys_map_incr(m, inc) ((m)->vaddr = (char *)(m)->vaddr + (inc))
#define iosys_map_rd_field(m, off, st, f) (((st *)((char *)(m)->vaddr + (off)))->f)
#define iosys_map_wr_field(m, off, st, f, v) (((st *)((char *)(m)->vaddr + (off)))->f = (v))
int ciuki_i915_set_pages_wb(struct page *, int);
#define set_pages_array_wb(pg, n) 0
#define set_pages_array_uc(pg, n) 0
#define set_pages_array_wc(pg, n) 0
#define set_memory_wb(a, n) 0
#define set_memory_uc(a, n) 0
#define set_memory_wc(a, n) 0
#define arch_phys_wc_add(b, s) 0
#define arch_phys_wc_del(h) ((void)(h))
#define arch_io_reserve_memtype_wc(b, s) 0
#define arch_io_free_memtype_wc(b, s) ((void)0)

/* ---- resources, devices, PCI --------------------------------------------- */
struct resource { resource_size_t start, end; const char *name; unsigned long flags; struct resource *parent, *sibling, *child; };
#define IORESOURCE_MEM 0x00000200
#define IORESOURCE_UNSET 0x20000000
#define DEFINE_RES_MEM(_start, _size) { .start = (_start), .end = (_start) + (_size) - 1, .name = NULL, .flags = IORESOURCE_MEM }
#define DEFINE_RES_MEM_NAMED(_start, _size, _name) { .start = (_start), .end = (_start) + (_size) - 1, .name = (_name), .flags = IORESOURCE_MEM }
static inline resource_size_t resource_size(const struct resource *r) { return r->end - r->start + 1; }
#define resource_contains(r1, r2) ((r1)->start <= (r2)->start && (r1)->end >= (r2)->end)
#define request_mem_region(s, n, name) ((struct resource *)1)
extern struct resource iomem_resource;
#define request_resource(root, r) (-EBUSY)
#define release_resource(r) 0
#define PCIBIOS_MIN_MEM 0x10000000UL
#define pcibios_align_resource NULL
#define pci_bus_alloc_resource(bus, res, size, align, min, flags, alignf, data) (-ENOSPC)
#define pci_bus_address(pdev, bar) ((dma_addr_t)pci_resource_start((pdev), (bar)))
#define device_iommu_mapped(d) false
#define release_mem_region(s, n) ((void)(s))
struct kobject { const char *name; struct kref kref; };
struct attribute { const char *name; umode_t mode; };
struct attribute_group { const char *name; struct attribute **attrs; };
struct bin_attribute { struct attribute attr; size_t size; };
struct device_attribute { struct attribute attr; };
struct kobj_attribute { struct attribute attr; };
struct dev_pm_ops;
struct device_driver { const char *name; const struct dev_pm_ops *pm; };
struct dev_pm_ops { int (*suspend)(struct device *); int (*resume)(struct device *); };
struct device { struct device *parent; struct kobject kobj; const char *init_name; void *driver_data; struct device_driver *driver; void *platform_data; u64 *dma_mask; u64 coherent_dma_mask; struct dev_pm_info_ciuki { int unused; } power; };
#define dev_name(d) "i915"
#define dev_driver_string(d) "i915"
#define dev_get_drvdata(d) ((d)->driver_data)
#define dev_set_drvdata(d, p) ((d)->driver_data = (p))
#define get_device(d) (d)
#define put_device(d) ((void)(d))
#define dev_err(d, fmt...) ciuki_i915_log(fmt)
#define dev_warn(d, fmt...) ciuki_i915_log(fmt)
#define dev_notice(d, fmt...) ciuki_i915_log(fmt)
#define dev_info(d, fmt...) ciuki_i915_log(fmt)
#define dev_dbg(d, fmt...) ((void)0)
#define dev_err_once(d, fmt...) ciuki_i915_log(fmt)
#define dev_warn_once(d, fmt...) ciuki_i915_log(fmt)
#define dev_info_once(d, fmt...) ciuki_i915_log(fmt)
#define dev_err_ratelimited(d, fmt...) ciuki_i915_log(fmt)
#define dev_printk(l, d, fmt...) ciuki_i915_log(fmt)
#define dev_WARN(d, fmt...) WARN(1, fmt)
#define dev_WARN_ONCE(d, c, fmt...) WARN(c, fmt)
#define dev_to_node(d) 0
#define NUMA_NO_NODE (-1)
#define device_link_add(a, b, f) NULL
#define device_link_del(l) ((void)(l))
struct pci_bus { unsigned char number; struct pci_dev *self; };
struct pci_device_id { u32 vendor, device, subvendor, subdevice, class, class_mask; kernel_ulong_t driver_data; };
struct pci_dev {
    struct device dev; struct pci_bus *bus; unsigned int devfn; unsigned short vendor, device;
    unsigned short subsystem_vendor, subsystem_device; unsigned int class; u8 revision; u8 hdr_type;
    unsigned int irq; struct resource resource[17]; int msi_enabled; u64 dma_mask; void *ciuki;
};
struct pci_error_handlers { int unused; };
struct pci_driver {
    const char *name; const struct pci_device_id *id_table;
    int (*probe)(struct pci_dev *, const struct pci_device_id *);
    void (*remove)(struct pci_dev *); void (*shutdown)(struct pci_dev *);
    struct device_driver driver; const struct pci_error_handlers *err_handler;
};
/* pci_register_driver records the driver (port.c); the port matches its
 * id_table against the leased function instead of a bus scan. */
int ciuki_i915_pci_register_driver(struct pci_driver *);
void ciuki_i915_pci_unregister_driver(struct pci_driver *);
#define pci_register_driver(d) ciuki_i915_pci_register_driver(d)
#define pci_unregister_driver(d) ciuki_i915_pci_unregister_driver(d)
#define PCI_DEVFN(slot, func) ((((slot) & 0x1f) << 3) | ((func) & 0x07))
#define PCI_SLOT(devfn) (((devfn) >> 3) & 0x1f)
#define PCI_FUNC(devfn) ((devfn) & 0x07)
#define PCI_ANY_ID (~0)
#define PCI_VENDOR_ID_INTEL 0x8086
#define PCI_BASE_CLASS_DISPLAY 0x03
#define PCI_CLASS_DISPLAY_VGA 0x0300
#define PCI_CLASS_DISPLAY_OTHER 0x0380
#define PCI_COMMAND 0x04
#define PCI_COMMAND_MEMORY 0x2
#define PCI_COMMAND_MASTER 0x4
#define PCI_ROM_RESOURCE 6
#define PCI_D0 0
#define PCI_D3hot 3
#define to_pci_dev(n) container_of(n, struct pci_dev, dev)
#define pci_get_drvdata(p) dev_get_drvdata(&(p)->dev)
#define pci_set_drvdata(p, d) dev_set_drvdata(&(p)->dev, (d))
#define pci_resource_start(dev, bar) ((dev)->resource[(bar)].start)
#define pci_resource_end(dev, bar) ((dev)->resource[(bar)].end)
#define pci_resource_len(dev, bar) ((dev)->resource[(bar)].end ? resource_size(&(dev)->resource[(bar)]) : 0)
#define pci_resource_flags(dev, bar) ((dev)->resource[(bar)].flags)
#define pci_domain_nr(bus) 0
int ciuki_i915_pci_read(struct pci_dev *, int, u32 *, unsigned);
int ciuki_i915_pci_write(struct pci_dev *, int, u32, unsigned);
static inline int pci_read_config_dword(const struct pci_dev *d, int w, u32 *v) { return ciuki_i915_pci_read((struct pci_dev *)d, w, v, 4); }
static inline int pci_read_config_word(const struct pci_dev *d, int w, u16 *v) { u32 x = 0; int e = ciuki_i915_pci_read((struct pci_dev *)d, w, &x, 2); *v = (u16)x; return e; }
static inline int pci_read_config_byte(const struct pci_dev *d, int w, u8 *v) { u32 x = 0; int e = ciuki_i915_pci_read((struct pci_dev *)d, w, &x, 1); *v = (u8)x; return e; }
static inline int pci_write_config_dword(const struct pci_dev *d, int w, u32 v) { return ciuki_i915_pci_write((struct pci_dev *)d, w, v, 4); }
static inline int pci_write_config_word(const struct pci_dev *d, int w, u16 v) { return ciuki_i915_pci_write((struct pci_dev *)d, w, v, 2); }
static inline int pci_write_config_byte(const struct pci_dev *d, int w, u8 v) { return ciuki_i915_pci_write((struct pci_dev *)d, w, v, 1); }
#define pci_bus_read_config_word(bus, devfn, where, val) (-ENODEV)
#define pci_get_domain_bus_and_slot(dom, bus, devfn) ((struct pci_dev *)NULL)
#define pci_get_class(c, from) ((struct pci_dev *)NULL)
#define pci_get_device(v, d, from) ((struct pci_dev *)NULL)
#define pci_dev_put(d) ((void)(d))
#define pci_dev_get(d) (d)
#define pci_set_master(d) ((void)(d))
#define pci_clear_master(d) ((void)(d))
#define pci_iomap(d, b, m) ((void __iomem *)0)
#define pci_iounmap(d, a) ((void)(a))
#define pci_enable_device(d) 0
#define pci_disable_device(d) ((void)(d))
#define pci_enable_msi(d) (-ENODEV)
#define pci_disable_msi(d) ((void)(d))
#define pci_is_root_bus(b) 1
#define pci_dev_present(ids) 0
#define pci_power_name(s) "D0"
#define pci_set_power_state(d, s) 0
#define pci_save_state(d) 0
#define pci_restore_state(d) ((void)(d))
#define pci_d3cold_enable(d) ((void)(d))
#define pci_d3cold_disable(d) ((void)(d))
#define pci_map_rom(d, s) ((void __iomem *)0)
#define pci_unmap_rom(d, r) ((void)(r))
#define pcie_capability_read_word(d, p, v) (-ENODEV)
#define dev_is_pci(d) 1
#define vga_get_uninterruptible(d, r) 0
#define vga_put(d, r) ((void)(d))
#define VGA_RSRC_LEGACY_IO 0x01
#define VGA_RSRC_LEGACY_MEM 0x02

/* ---- files, seq_file, debugfs, sysfs, user copies ------------------------ */
struct inode { struct address_space *i_mapping; };
struct file_operations { struct module *owner; };
struct file { void *private_data; const struct file_operations *f_op; struct address_space *f_mapping; fmode_t f_mode; struct inode *f_inode; unsigned int f_flags; };
#define file_inode(f) ((f)->f_inode)
struct seq_file { void *private; };
#define seq_printf(m, fmt...) ((void)(m))
#define seq_puts(m, s) ((void)(m))
#define seq_putc(m, c) ((void)(m))
struct dentry { int unused; };
#define debugfs_create_file(n, m, p, d, f) ((struct dentry *)NULL)
#define debugfs_create_dir(n, p) ((struct dentry *)NULL)
#define debugfs_remove(d) ((void)(d))
#define debugfs_remove_recursive(d) ((void)(d))
#define DEFINE_SHOW_ATTRIBUTE(name) /* debugfs: not exported by CiukiOS */
#define DEFINE_SIMPLE_ATTRIBUTE(name, g, s, f) /* debugfs: not exported */
#define DEFINE_DEBUGFS_ATTRIBUTE(name, g, s, f) /* debugfs: not exported */
#define sysfs_create_group(k, g) 0
#define sysfs_remove_group(k, g) ((void)(k))
#define sysfs_create_file(k, a) 0
#define sysfs_remove_file(k, a) ((void)(k))
#define kobject_put(k) ((void)(k))
#define kobject_get(k) (k)
#define kobject_uevent_env(k, a, e) 0
#define S_IRUGO 0444
#define S_IWUSR 0200
#define S_IRUSR 0400
#define S_IWUGO 0222
#define S_IRWXU 0700
int ciuki_i915_copy_from_user(void *, const void __user *, unsigned long);
int ciuki_i915_copy_to_user(void __user *, const void *, unsigned long);
#define copy_from_user(d, s, n) ciuki_i915_copy_from_user((d), (s), (n))
#define copy_to_user(d, s, n) ciuki_i915_copy_to_user((d), (s), (n))
#define __copy_from_user(d, s, n) copy_from_user(d, s, n)
#define __copy_to_user(d, s, n) copy_to_user(d, s, n)
#define __copy_from_user_inatomic(d, s, n) copy_from_user(d, s, n)
#define __copy_from_user_inatomic_nocache(d, s, n) copy_from_user(d, s, n)
#define __copy_to_user_inatomic(d, s, n) copy_to_user(d, s, n)
#define copy_from_user_inatomic(d, s, n) copy_from_user(d, s, n)
#define clear_user(d, n) ({ (void)(d); (unsigned long)(n); })
#define access_ok(a, n) 1
#define u64_to_user_ptr(x) ((void __user *)(uintptr_t)(x))
#define user_access_begin(p, n) 0
#define user_access_end() ((void)0)
#define user_read_access_begin(p, n) 0
#define user_read_access_end() ((void)0)
#define user_write_access_begin(p, n) 0
#define user_write_access_end() ((void)0)
#define unsafe_put_user(x, p, label) do { __typeof__(*(p)) __upu = (x); if (copy_to_user((p), &__upu, sizeof(*(p)))) goto label; } while (0)
#define unsafe_get_user(x, p, label) do { if (copy_from_user(&(x), (p), sizeof(*(p)))) goto label; } while (0)
#define get_user(x, p) ({ unsigned long long __gu = 0; _Static_assert(sizeof(*(p)) <= sizeof(__gu), "get_user size"); \
    int __e = copy_from_user(&__gu, (p), sizeof(*(p))) ? -EFAULT : 0; (x) = *(__typeof__(*(p)) *)&__gu; __e; })
#define put_user(x, p) ({ typeof(*(p)) __pu = (x); copy_to_user((p), &__pu, sizeof(*(p))) ? -EFAULT : 0; })
#define __get_user get_user
#define __put_user put_user
#define pagefault_disable() barrier()
#define pagefault_enable() barrier()
#define fault_in_readable(p, n) 0
#define fault_in_writeable(p, n) 0
struct uuid_ciuki_unused { int unused; };
#define uuid_is_null(u) 1
#define guid_is_null(u) 1
struct va_format { const char *fmt; va_list *va; };
#endif
