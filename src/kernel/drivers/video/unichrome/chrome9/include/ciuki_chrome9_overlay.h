/* SPDX-License-Identifier: GPL-2.0-only
 * fx-chromeh6 part 2: the VIA Chrome9 HD (VX900, PCI 1106:7122) family
 * overlay on the shared layer's Linux service header (ciuki_linuxdrm.h;
 * docs/design/gpu-platform-complete.md sections 4, 5 and 12).
 *
 * Every unit of the module (the twelve pristine chrome9 units of
 * rxrbln/via-chrome9 f27a5925, the verified helper units of
 * third_party/linux-chrome9-support and the family glue) is compiled with
 * this header forced first (build.py: -include). The upstream module is
 * written for Linux 7.2; the layer is Linux 6.1.100. This header adds only
 * what the layer does not provide and the module needs, each with the
 * upstream definition it follows:
 *  - Linux 7.2 interfaces absent from 6.1.100 (the kzalloc_obj family of
 *    slab.h, drm_gem_is_imported, the *_locked spellings of the shmem
 *    helper, drm_debugfs_add_file, BIN_ATTR_ADMIN_RO, ...);
 *  - the PCI function, its MMIO BARs and the legacy VGA ports through the
 *    display owner (glue.c; the module never scans PCI or touches a port
 *    the owner did not lease);
 *  - uniprocessor answers of the SMP/cpumask interfaces (CONFIG_NR_CPUS 1)
 *    and of kernel threads (the gated snoop self-test's thread runs to its
 *    end on the creator's CPU, the order Linux gives it there);
 *  - recorded refusals of the paths CiukiOS does not run (fbdev emulation,
 *    PRIME import, debugfs files).
 * Semantics are upstream's unless a comment says otherwise; every
 * difference is listed in third_party/via-chrome9-f27a5925/PATCHES.md
 * ("fx-chromeh6 part 2"). The implementations are glue.c. */
#ifndef CIUKI_CHROME9_OVERLAY_H
#define CIUKI_CHROME9_OVERLAY_H
#include <ciuki_linuxdrm.h>
#include <linux/list.h>

/* File-scope tags for the prototypes below (C scopes a tag first named in a
 * parameter list to that prototype). */
struct drm_device;
struct drm_connector;
struct drm_gem_object;
struct drm_file;
struct drm_framebuffer;
struct drm_mode_fb_cmd2;
struct iosys_map;
struct dma_buf;

/* Kbuild's -DKBUILD_MODNAME for the objects of chrome9.ko. */
#ifndef KBUILD_MODNAME
#define KBUILD_MODNAME "chrome9"
#endif

/* ---- Linux 7.2 slab.h typed allocations (include/linux/slab.h 1075-1173,
 * include/linux/gfp.h 17-18): one zeroed/unzeroed object or array of the
 * named type, GFP_KERNEL when no flags are given. size_mul saturates as in
 * linux/overflow.h, so an overflowing count fails the allocation. */
#define __default_gfp(a, b, ...) b
#define default_gfp(...) __default_gfp(, ##__VA_ARGS__, GFP_KERNEL)
#define __alloc_objs(KMALLOC, GFP, TYPE, COUNT) \
    ({ const size_t __obj_size = size_mul(sizeof(TYPE), (COUNT)); (TYPE *)KMALLOC(__obj_size, GFP); })
#define kmalloc_obj(V, ...) __alloc_objs(kmalloc, default_gfp(__VA_ARGS__), typeof(V), 1)
#define kmalloc_objs(V, C, ...) __alloc_objs(kmalloc, default_gfp(__VA_ARGS__), typeof(V), C)
#define kzalloc_obj(P, ...) __alloc_objs(kzalloc, default_gfp(__VA_ARGS__), typeof(P), 1)
#define kzalloc_objs(P, C, ...) __alloc_objs(kzalloc, default_gfp(__VA_ARGS__), typeof(P), C)
#define kvmalloc_obj(P, ...) __alloc_objs(kvmalloc, default_gfp(__VA_ARGS__), typeof(P), 1)
#define kvmalloc_objs(P, C, ...) __alloc_objs(kvmalloc, default_gfp(__VA_ARGS__), typeof(P), C)
#define kvzalloc_obj(P, ...) __alloc_objs(kvzalloc, default_gfp(__VA_ARGS__), typeof(P), 1)
#define kvzalloc_objs(P, C, ...) __alloc_objs(kvzalloc, default_gfp(__VA_ARGS__), typeof(P), C)

/* ---- linux/sizes.h and linux/limits.h constants the layer has no use for */
#ifndef SZ_1
#define SZ_1 0x00000001
#define SZ_2 0x00000002
#define SZ_4 0x00000004
#define SZ_8 0x00000008
#define SZ_16 0x00000010
#define SZ_32 0x00000020
#define SZ_64 0x00000040
#define SZ_128 0x00000080
#define SZ_256 0x00000100
#define SZ_512 0x00000200
#endif
#ifndef SZ_1K
#define SZ_1K 0x00000400
#define SZ_2K 0x00000800
#define SZ_4K 0x00001000
#define SZ_8K 0x00002000
#define SZ_16K 0x00004000
#define SZ_32K 0x00008000
#define SZ_64K 0x00010000
#define SZ_128K 0x00020000
#define SZ_256K 0x00040000
#define SZ_512K 0x00080000
#define SZ_1M 0x00100000
#define SZ_2M 0x00200000
#define SZ_4M 0x00400000
#define SZ_8M 0x00800000
#define SZ_16M 0x01000000
#define SZ_32M 0x02000000
#define SZ_64M 0x04000000
#define SZ_128M 0x08000000
#define SZ_256M 0x10000000
#define SZ_512M 0x20000000
#define SZ_1G 0x40000000
#define SZ_2G 0x80000000
#endif
#ifndef SIZE_MAX
#define SIZE_MAX (~(size_t)0)
#endif

/* ---- linux/hash.h (Linux 6.1.100, generic hash_32/hash_64) ------------- */
#ifndef GOLDEN_RATIO_32
#define GOLDEN_RATIO_32 0x61C88647
#define GOLDEN_RATIO_64 0x61C8864680B583EBull
static inline u32 __hash_32(u32 val) { return val * GOLDEN_RATIO_32; }
static inline u32 hash_32(u32 val, unsigned int bits) { return __hash_32(val) >> (32 - bits); }
static inline u32 hash_64(u64 val, unsigned int bits) { return (u32)((val * GOLDEN_RATIO_64) >> (64 - bits)); }
#endif

/* ---- random (drivers/char/random.c interfaces) ---------------------------
 * The layer's generator (ldrm_get_random_u32). The module uses it for its
 * program-cache hash seed and the gated snoop self-test's patterns only. */
static inline u64 get_random_u64(void) { return ((u64)get_random_u32() << 32) | get_random_u32(); }
void ciuki_chrome9_get_random_bytes(void *buf, size_t bytes);
#define get_random_bytes(b, n) ciuki_chrome9_get_random_bytes((b), (n))

/* ---- uniprocessor SMP and cpumask answers (include/linux/cpumask.h with
 * NR_CPUS == 1, kernel/up.c smp_call_function_single) ---------------------- */
struct cpumask;
#define cpu_online_mask ((const struct cpumask *)NULL)
#define cpumask_first(m) ((void)(m), 0U)
#define cpumask_any_but(m, cpu) ((void)(m), (cpu) == 0 ? nr_cpu_ids : 0U)
int ciuki_chrome9_smp_call_function_single(int cpu, void (*func)(void *), void *info, int wait);
#define smp_call_function_single(c, f, i, w) ciuki_chrome9_smp_call_function_single((c), (f), (i), (w))

/* ---- kernel threads (kernel/kthread.c) on the uniprocessor kernel ---------
 * The module's only threads are the gated snoop self-test's (chrome9_snoop.c,
 * module parameter selftest_snoop): its probe thread, which the creator binds
 * to the online CPU, wakes at once and waits for (wait_for_completion), and
 * one memcpy load thread per *other* online CPU (none with NR_CPUS == 1:
 * chrome9_snoop_load_start skips the test CPU, the only one). On one CPU the
 * created thread runs to completion before its creator continues, the order
 * Linux gives a thread that its creator wakes and then sleeps on: the glue's
 * kthread_create runs the thread function to its end in the creator's context
 * (only kthread_bind, a no-op here, comes between creation and wake-up in
 * every caller) and returns a finished task, so wake_up_process finds it
 * running and changes nothing; kthread_should_stop answers true (a load
 * thread, never created here, would return at once); kthread_stop returns the
 * thread's result. */
struct task_struct *ciuki_chrome9_kthread_create(int (*fn)(void *), void *data, const char *name);
#define kthread_create(fn, data, fmt, ...) ciuki_chrome9_kthread_create((fn), (data), (fmt))
#define kthread_bind(t, cpu) do { (void)(t); (void)(cpu); } while (0)
bool ciuki_chrome9_kthread_should_stop(void);
#define kthread_should_stop() ciuki_chrome9_kthread_should_stop()
int ciuki_chrome9_kthread_stop(struct task_struct *);
#define kthread_stop(t) ciuki_chrome9_kthread_stop(t)

/* ---- VGA arbitration (drivers/pci/vgaarb.c) through the display owner ----
 * The display owner holds the legacy VGA resources of the device it
 * leases to this module; vga_get answers 0 while the lease grants them and
 * -ENODEV after the owner took them back (DOS/firmware handback, device
 * lost), as vga_get answers for a device the arbiter no longer lists. Nested
 * same-device users are allowed (vgaarb.c __vga_tryget counts io_lock_cnt). */
#define VGA_RSRC_NONE 0x00
#define VGA_RSRC_LEGACY_IO 0x01
#define VGA_RSRC_LEGACY_MEM 0x02
#define VGA_RSRC_LEGACY_MASK (VGA_RSRC_LEGACY_IO | VGA_RSRC_LEGACY_MEM)
#define VGA_RSRC_NORMAL_IO 0x04
#define VGA_RSRC_NORMAL_MEM 0x08
int ciuki_chrome9_vga_get(struct pci_dev *, unsigned int rsrc, int interruptible);
void ciuki_chrome9_vga_put(struct pci_dev *, unsigned int rsrc);
#define vga_get_uninterruptible(p, r) ciuki_chrome9_vga_get((p), (r), 0)
#define vga_get_interruptible(p, r) ciuki_chrome9_vga_get((p), (r), 1)
#define vga_put(p, r) ciuki_chrome9_vga_put((p), (r))

/* ---- legacy VGA ports (arch/x86 inb/outb) --------------------------------
 * video/vga.h's vga_io_* accessors use inb_p/outb_p; they reach the owner's
 * port lease (glue.c, chrome9_port_io.port_read/port_write), which refuses
 * a port outside the VGA range (0x3b0-0x3df) with a record and 0xff. */
u8 ciuki_chrome9_inb(unsigned long port);
void ciuki_chrome9_outb(u8 value, unsigned long port);
void ciuki_chrome9_outw(u16 value, unsigned long port);
#undef inb
#undef outb
#undef outw
#undef inb_p
#undef outb_p
#define inb(port) ciuki_chrome9_inb(port)
#define outb(value, port) ciuki_chrome9_outb((value), (port))
#define outw(value, port) ciuki_chrome9_outw((value), (port))   /* VGA_OUTW_WRITE index/data pairs */
#define inb_p(port) ciuki_chrome9_inb(port)
#define outb_p(value, port) ciuki_chrome9_outb((value), (port))

/* ---- small 7.2/6.1 kernel helpers the layer has no use for --------------- */
#define noinline_for_stack noinline                       /* linux/compiler_types.h */
#define pr_info_ratelimited(fmt, ...) printk_ratelimited(KERN_INFO pr_fmt(fmt), ##__VA_ARGS__)
/* atomic64_cmpxchg (include/linux/atomic/atomic-instrumented.h): the
 * layer's 64-bit atomics are plain arithmetic of the uniprocessor (an i686
 * has no 8-byte compare-exchange without CMPXCHG8B, which the kernel does
 * not assume); the compare-exchange runs with the interrupt callback
 * excluded (ldrm_irq_save, local_irq_save of the uniprocessor), so the
 * module's interrupt handler never sees half of it. */
static inline s64 atomic64_cmpxchg(atomic64_t *v, s64 old, s64 new_value)
{
    unsigned long flags = ldrm_irq_save();
    s64 cur = v->counter;
    if (cur == old) v->counter = new_value;
    ldrm_irq_restore(flags);
    return cur;
}
/* ---- module references (kernel/module/main.c) -----------------------------
 * The layer counts nothing (THIS_MODULE is NULL). This module takes
 * references of itself while its persistent engine or a quarantined engine
 * is live (chrome9_engine_init __module_get, chrome9_take_quarantine_hold
 * try_module_get, chrome9_engine_fini module_put): rmmod refuses a module
 * in use, so the port's destroy keeps a module that still holds itself
 * (glue.c counts, device.c retains: chrome9_port.h "Lifecycle"). */
void ciuki_chrome9_module_get(void);
bool ciuki_chrome9_try_module_get(void);
void ciuki_chrome9_module_put(void);
#undef __module_get
#undef try_module_get
#undef module_put
#define __module_get(m) ((void)(m), ciuki_chrome9_module_get())
#define try_module_get(m) ((void)(m), ciuki_chrome9_try_module_get())
#define module_put(m) ((void)(m), ciuki_chrome9_module_put())

/* ---- x86 CLFLUSH (arch/x86/mm/pat/set_memory.c clflush_cache_range): the
 * module flushes the pages its non-snooped GART entries name before the
 * engine reads them; the layer's no-op is for snooping modules. The owner
 * executes it (chrome9_port_io.clflush). */
void ciuki_chrome9_clflush_cache_range(const void *address, unsigned int size);
#undef clflush_cache_range
#define clflush_cache_range(a, s) ciuki_chrome9_clflush_cache_range((a), (s))

/* ---- module parameters (kernel/params.c) ----------------------------------
 * The layer's module_param_named records nothing. Each of the module's
 * parameters gets a descriptor accessor ciuki_chrome9_param_<name>() so the
 * seam sets it as the command line `chrome9.<name>=<value>` would
 * (device.c chrome9_port_param; tests/host/test_chrome9_port.py checks
 * that device.c names every module_param_named of the upstream units). */
#define CIUKI_CHROME9_PARAM_bool 1
#define CIUKI_CHROME9_PARAM_uint 2
#define CIUKI_CHROME9_PARAM_ulong 3
#define CIUKI_CHROME9_PARAM_int 4
struct ciuki_chrome9_param { const char *name; void *value; unsigned type; unsigned perm; };
#undef module_param_named
#define module_param_named(name, value, type, perm) \
    const struct ciuki_chrome9_param *ciuki_chrome9_param_##name(void); \
    const struct ciuki_chrome9_param *ciuki_chrome9_param_##name(void) \
    { static const struct ciuki_chrome9_param p = { #name, &(value), CIUKI_CHROME9_PARAM_##type, (perm) }; return &p; }

/* lib/kstrtox.c kstrtobool (Linux 6.1.100 lines 375-410). */
int ciuki_chrome9_kstrtobool(const char *s, bool *res);
#define kstrtobool(s, r) ciuki_chrome9_kstrtobool((s), (r))

/* ---- GEM: Linux 7.2 interfaces on the 6.1.100 GEM core -------------------
 * include/drm/drm_gem.h (Linux 7.2 lines 638-647): an imported object has
 * import_attach, the same test as 6.1.100's open-coded checks. */
#define drm_gem_is_imported(obj) (!!(obj)->import_attach)
/* drm_gem_shmem_helper.c: Linux 7.2 calls the vmap pair *_locked and
 * requires the reservation lock (held by every chrome9 caller); the
 * 6.1.100 helper compiled here (third_party/linux-chrome9-support)
 * serializes the same pair with its own vmap_lock/pages_lock, which nest
 * inside the reservation lock (no 6.1.100 helper path takes the
 * reservation while holding them). Same use counts, same mapping. */
#ifdef CIUKI_CHROME9_UPSTREAM_72
#define drm_gem_shmem_vmap_locked(shmem, map) drm_gem_shmem_vmap((shmem), (map))
#define drm_gem_shmem_vunmap_locked(shmem, map) drm_gem_shmem_vunmap((shmem), (map))
/* include/drm/drm_gem_shmem_helper.h (Linux 7.2 lines 293-302): the driver
 * operations of a shmem driver. 6.1.100's macro also names the PRIME
 * fd/handle and sg-import entry points of drm_prime.c, which the layer
 * refuses (PRIME, doc 4.2); 7.2's names only the no-map import, which
 * glue.c refuses the same way. */
#include <drm/drm_gem_shmem_helper.h>     /* its 6.1.100 definition first, then 7.2's */
#undef DRM_GEM_SHMEM_DRIVER_OPS
#define DRM_GEM_SHMEM_DRIVER_OPS \
    .gem_prime_import = drm_gem_shmem_prime_import_no_map, \
    .dumb_create = drm_gem_shmem_dumb_create
struct drm_gem_object *drm_gem_shmem_prime_import_no_map(struct drm_device *dev, struct dma_buf *buf);
/* mm/util.c kvrealloc (Linux 7.2: kvrealloc(p, size, flags)); the layer's
 * kvmalloc is kmalloc, so krealloc keeps the contents (6.1.100 spelling
 * kvrealloc(p, oldsize, newsize, flags) in the layer's units). */
#undef kvrealloc
#define kvrealloc(p, n, f) krealloc((p), (n), (f))
/* mm/util.c vmemdup_array_user (Linux 6.7+): vmemdup_user of n * size,
 * -EOVERFLOW when the product overflows. */
#define vmemdup_array_user(src, n, size) \
    ({ size_t __vb; __builtin_mul_overflow((size_t)(n), (size_t)(size), &__vb) ? ERR_PTR(-EOVERFLOW) : \
       vmemdup_user((src), __vb); })
/* include/linux/wait.h wait_event_hrtimeout (uninterruptible): 0 when the
 * condition holds, -ETIME when the high-resolution timeout expires. The
 * layer's waits are jiffy based (1 ms); the timeout is rounded up to whole
 * jiffies, never down, so the wait is never shorter. */
#define wait_event_hrtimeout(wq, condition, timeout) \
    ({ u64 __ns = (u64)ktime_to_ns(timeout); \
       long __j = (long)((__ns + (NSEC_PER_SEC / HZ) - 1) / (NSEC_PER_SEC / HZ)); \
       (condition) ? 0 : (wait_event_timeout((wq), (condition), __j ? __j : 1) ? 0 : -ETIME); })
/* drivers/gpu/drm/drm_edid.c drm_edid_connector_add_modes (Linux 6.3+):
 * the modes of the EDID the last drm_edid_connector_update stored; on
 * 6.1.100 that EDID is the connector's edid_blob_ptr (glue.c runs
 * drm_add_edid_modes on it, as _drm_edid_connector_add_modes does). */
int ciuki_chrome9_edid_connector_add_modes(struct drm_connector *connector);
#define drm_edid_connector_add_modes(c) ciuki_chrome9_edid_connector_add_modes(c)
/* drivers/gpu/drm/drm_gem.c (Linux 7.2): drm_gem_vmap/drm_gem_vunmap are
 * public and take the object's reservation lock around the *_locked pair;
 * 6.1.100's (drm_internal.h) are the unlocked core of the same calls
 * (glue.c takes the lock and calls them). */
int ciuki_chrome9_gem_vmap(struct drm_gem_object *obj, struct iosys_map *map);
void ciuki_chrome9_gem_vunmap(struct drm_gem_object *obj, struct iosys_map *map);
#ifdef CIUKI_CHROME9_DRIVER_UNIT     /* not the core units that include drm_internal.h */
#define drm_gem_vmap(o, m) ciuki_chrome9_gem_vmap((o), (m))
#define drm_gem_vunmap(o, m) ciuki_chrome9_gem_vunmap((o), (m))
#endif
/* drivers/gpu/drm/drm_gem_framebuffer_helper.c (Linux 6.17+): the caller
 * passes the format info the 6.1.100 helper looks up itself
 * (drm_get_format_info of the same mode_cmd, which
 * drm_internal_framebuffer_create already validated). */
#include <drm/drm_gem_framebuffer_helper.h>
#define drm_gem_fb_init_with_funcs(dev, fb, file, info, cmd, funcs) \
    ((void)(info), drm_gem_fb_init_with_funcs((dev), (fb), (file), (cmd), (funcs)))
#endif
/* drivers/gpu/drm/drm_fourcc.c drm_driver_color_mode_format (Linux 6.10+;
 * 7.2 lines 158-168), used by the 7.2 drm_mode_size_dumb. */
u32 drm_driver_color_mode_format(struct drm_device *dev, unsigned int color_mode);

/* ---- mm (include/linux/mm.h): vm_flags_set/clear (Linux 6.3+) write the
 * flags the 6.1.100 vma carries; io_remap_pfn_range/remap_pfn_range of a
 * buffer object's frames (mm/memory.c) reach a client's mapping through the
 * layer's fault service (glue.c: the frames are recorded on the vma and
 * inserted by its fault handler, map.c linuxdrm_map_pages), the layer's
 * only way to give a client a frame. */
static inline void vm_flags_set(struct vm_area_struct *vma, unsigned long flags) { vma->vm_flags |= flags; }
static inline void vm_flags_clear(struct vm_area_struct *vma, unsigned long flags) { vma->vm_flags &= ~flags; }
int ciuki_chrome9_remap_pfn_range(struct vm_area_struct *vma, unsigned long addr, unsigned long pfn,
                                  unsigned long size, pgprot_t prot);
#define remap_pfn_range(v, a, p, s, prot) ciuki_chrome9_remap_pfn_range((v), (a), (p), (s), (prot))
#define io_remap_pfn_range(v, a, p, s, prot) ciuki_chrome9_remap_pfn_range((v), (a), (p), (s), (prot))

/* ---- scatterlists (lib/scatterlist.c, Linux 6.1.100) on the layer's flat
 * tables (ciuki_linuxdrm.h: one array, sg_next = the following entry, the
 * last one marked SG_END). Physically contiguous pages are squashed into
 * one entry up to max_segment as sg_alloc_append_table_from_pages does. */
#ifndef SG_CHAIN
#define SG_CHAIN 0x01UL
#define SG_END 0x02UL
#define SG_PAGE_LINK_MASK (SG_CHAIN | SG_END)
#endif
static inline void sg_assign_page(struct scatterlist *sg, struct page *pg)
{ sg->page_link = (sg->page_link & SG_PAGE_LINK_MASK) | (unsigned long)pg; }
static inline void sg_set_page(struct scatterlist *sg, struct page *pg, unsigned int len, unsigned int off)
{ sg_assign_page(sg, pg); sg->offset = off; sg->length = len; }
static inline void sg_mark_end(struct scatterlist *sg) { sg->page_link |= SG_END; sg->page_link &= ~SG_CHAIN; }
#define for_each_sg(sglist, sg, nr, __i) for (__i = 0, sg = (sglist); __i < (nr); __i++, sg = sg_next(sg))
#define for_each_sgtable_sg(sgt, sg, i) for_each_sg((sgt)->sgl, sg, (sgt)->orig_nents, i)
int ciuki_chrome9_sg_alloc_table(struct sg_table *, unsigned int nents, gfp_t);
void ciuki_chrome9_sg_free_table(struct sg_table *);
int ciuki_chrome9_sg_alloc_table_from_pages_segment(struct sg_table *, struct page **, unsigned int n_pages,
                                                    unsigned int offset, unsigned long size,
                                                    unsigned int max_segment, gfp_t);
#define sg_alloc_table(t, n, g) ciuki_chrome9_sg_alloc_table((t), (n), (g))
#define sg_free_table(t) ciuki_chrome9_sg_free_table(t)
#define sg_alloc_table_from_pages_segment(t, p, n, o, s, m, g) \
    ciuki_chrome9_sg_alloc_table_from_pages_segment((t), (p), (n), (o), (s), (m), (g))

/* ---- DMA (kernel/dma/mapping.c, kernel/dma/direct.c, kernel/dma/ops_helpers.c)
 * for the 6.1.100 GEM DMA helper. On coherent x86 without an IOMMU the
 * non-coherent allocation is dma-direct's: write-back pages below the
 * mask, the same as the coherent one. dma_get_sgtable is
 * dma_common_get_sgtable (one entry of the allocation's pages);
 * dma_mmap_pages/dma_mmap_wc are dma_direct_mmap over the fault service. */
#define dma_alloc_noncoherent(d, s, h, dir, g) ((void)(dir), ldrm_dma_alloc_attrs((d), (s), (h), (g), 0))
#define dma_free_noncoherent(d, s, v, h, dir) ((void)(dir), ldrm_dma_free_attrs((d), (s), (v), (h), 0))
int ciuki_chrome9_dma_get_sgtable(struct device *, struct sg_table *, void *cpu_addr, dma_addr_t, size_t);
int ciuki_chrome9_dma_mmap(struct device *, struct vm_area_struct *, void *cpu_addr, dma_addr_t, size_t,
                           unsigned long attrs);
int ciuki_chrome9_dma_mmap_pages(struct device *, struct vm_area_struct *, size_t, struct page *);
#define dma_get_sgtable(d, t, v, h, s) ciuki_chrome9_dma_get_sgtable((d), (t), (v), (h), (s))
#define dma_mmap_wc(d, vma, v, h, s) ciuki_chrome9_dma_mmap((d), (vma), (v), (h), (s), DMA_ATTR_WRITE_COMBINE)
#define dma_mmap_pages(d, vma, s, p) ciuki_chrome9_dma_mmap_pages((d), (vma), (s), (p))

/* include/drm/drm_atomic.h: Linux commit 5164f7e7ff8e (2026-04-27, in
 * 7.2) renamed struct drm_atomic_state to struct drm_atomic_commit with no
 * other change; the 6.1.100 KMS core keeps the old name. */
#define drm_atomic_commit drm_atomic_state

/* ---- DMA: streaming syncs of a scatter table (include/linux/dma-mapping.h,
 * kernel/dma/direct.c). x86 is DMA-coherent and CiukiOS has no bounce
 * buffers (linux/swiotlb.h here), so dma_direct_sync_sg_for_{cpu,device}
 * do nothing on x86 (arch_sync_dma_* are not selected): the same answer.
 * The module's own clflush paths for its non-snooping GART stay upstream's. */
#define dma_sync_sgtable_for_cpu(d, sgt, dir) do { (void)(d); (void)(sgt); (void)(dir); } while (0)
#define dma_sync_sgtable_for_device(d, sgt, dir) do { (void)(d); (void)(sgt); (void)(dir); } while (0)
/* kernel/dma/mapping.c dma_need_sync: dma-direct on a coherent device
 * without bounce buffering needs no sync (dma_direct_need_sync). */
#define dma_need_sync(d, addr) ((void)(d), (void)(addr), false)

/* ---- debugfs (drm_debugfs.c, Linux 6.3+ drm_debugfs_add_file) ------------
 * CiukiOS has no debugfs (the layer records and refuses node creation):
 * the entry is recorded once, never shown. Layout of include/drm/
 * drm_debugfs.h (Linux 7.2 lines 99-139). */
struct seq_file;
struct drm_debugfs_info { const char *name; int (*show)(struct seq_file *, void *); u32 driver_features; void *data; };
struct drm_debugfs_entry { struct drm_device *dev; struct drm_debugfs_info file; struct list_head list; };
void ciuki_chrome9_debugfs_add_file(struct drm_device *dev, const char *name,
                                    int (*show)(struct seq_file *, void *), void *data);
#define drm_debugfs_add_file(dev, name, show, data) ciuki_chrome9_debugfs_add_file((dev), (name), (show), (data))

/* ---- sysfs attribute groups of the PCI driver (include/linux/sysfs.h,
 * device.h). CiukiOS has no sysfs: dev_groups are compiled and reach the
 * owner's diagnostics through chrome9_port (device.c), never a file. */
struct kobject;
struct bin_attribute {
    struct attribute attr;
    size_t size;
    void *private;
    ssize_t (*read)(struct file *, struct kobject *, const struct bin_attribute *, char *, loff_t, size_t);
    ssize_t (*write)(struct file *, struct kobject *, const struct bin_attribute *, char *, loff_t, size_t);
};
struct attribute_group {
    const char *name;
    struct attribute **attrs;
    const struct bin_attribute *const *bin_attrs;
};
#define __ATTR_WO(_name) { .attr = { .name = __stringify(_name), .mode = 0200 }, .store = _name##_store }
#define DEVICE_ATTR_WO(_name) struct device_attribute dev_attr_##_name = __ATTR_WO(_name)
#define __BIN_ATTR(_name, _mode, _read, _write, _size) \
    { .attr = { .name = __stringify(_name), .mode = _mode }, .read = _read, .write = _write, .size = _size }
#define BIN_ATTR_ADMIN_RO(_name, _size) \
    const struct bin_attribute bin_attr_##_name = __BIN_ATTR(_name, 0400, _name##_read, NULL, _size)
/* include/linux/device.h kobj_to_dev: the layer's struct device embeds
 * its kobject as Linux's does. */
#define kobj_to_dev(k) container_of((k), struct device, kobj)

/* ---- the PCI function (the owner's view; the module never scans PCI) ------
 * Registration is CiukiOS's (gpu-platform-complete.md section 3):
 * pci_register_driver records the module's pci_driver for the probe glue
 * (device.c), which calls its probe once with the owner's pci_dev and the
 * matching id_table entry, as drivers/pci/pci-driver.c pci_device_probe
 * would. Configuration space reaches the owner (chrome9_port_io.pci_read/
 * pci_write): the GPU function and the north-bridge functions 00:00.0,
 * 00:00.2 and 00:00.3 that the module reads (memory size, CBU routing),
 * nothing else (pci_get_domain_bus_and_slot answers NULL for any other). */
#define PCI_ANY_ID (~0U)
#define PCI_VENDOR_ID_VIA 0x1106                   /* include/linux/pci_ids.h */
#define PCI_DEVFN(slot, func) ((((slot) & 0x1f) << 3) | ((func) & 0x07))
#define PCI_SLOT(devfn) (((devfn) >> 3) & 0x1f)
#define PCI_FUNC(devfn) ((devfn) & 0x07)
#define PCI_COMMAND 0x04
#define PCI_COMMAND_IO 0x1
#define PCI_COMMAND_MEMORY 0x2
#define PCI_COMMAND_MASTER 0x4
#define PCIBIOS_SUCCESSFUL 0x00
#define PCIBIOS_DEVICE_NOT_FOUND 0x86
#define PCIBIOS_BAD_REGISTER_NUMBER 0x87
static inline int pcibios_err_to_errno(int err)   /* include/linux/pci.h */
{
    if (err <= PCIBIOS_SUCCESSFUL) return err;
    switch (err) {
    case PCIBIOS_DEVICE_NOT_FOUND: return -ENODEV;
    case PCIBIOS_BAD_REGISTER_NUMBER: return -EFAULT;
    default: return -ERANGE;
    }
}
struct pci_device_id { u32 vendor, device, subvendor, subdevice, class_, class_mask; unsigned long driver_data; };
#define PCI_DEVICE(vend, dev) .vendor = (vend), .device = (dev), .subvendor = PCI_ANY_ID, .subdevice = PCI_ANY_ID
struct pci_driver {
    const char *name;
    const struct pci_device_id *id_table;
    int (*probe)(struct pci_dev *, const struct pci_device_id *);
    void (*remove)(struct pci_dev *);
    const struct attribute_group **dev_groups;
    struct device_driver driver;
};
int ciuki_chrome9_pci_register_driver(struct pci_driver *);
void ciuki_chrome9_pci_unregister_driver(struct pci_driver *);
#define pci_register_driver(d) ciuki_chrome9_pci_register_driver(d)
#define pci_unregister_driver(d) ciuki_chrome9_pci_unregister_driver(d)
/* linux/device/driver.h module_driver and linux/pci.h module_pci_driver. */
#define module_driver(__driver, __register, __unregister, ...) \
    static int __init __driver##_init(void) { return __register(&(__driver), ##__VA_ARGS__); } \
    module_init(__driver##_init); \
    static void __exit __driver##_exit(void) { __unregister(&(__driver), ##__VA_ARGS__); } \
    module_exit(__driver##_exit);
#define module_pci_driver(__pci_driver) module_driver(__pci_driver, pci_register_driver, pci_unregister_driver)
#define pci_get_drvdata(d) dev_get_drvdata(&(d)->dev)
#define pci_set_drvdata(d, p) dev_set_drvdata(&(d)->dev, (p))
#define pci_domain_nr(bus) ((void)(bus), 0)
struct pci_dev *ciuki_chrome9_pci_get_slot(unsigned int bus, unsigned int devfn);
#define pci_get_domain_bus_and_slot(dom, b, devfn) ((void)(dom), ciuki_chrome9_pci_get_slot((b), (devfn)))
#define pci_dev_put(d) ((void)(d))
int ciuki_chrome9_pci_read(const struct pci_dev *, int where, u32 *value, unsigned bytes);
int ciuki_chrome9_pci_write(const struct pci_dev *, int where, u32 value, unsigned bytes);
static inline int pci_read_config_dword(const struct pci_dev *d, int w, u32 *v) { return ciuki_chrome9_pci_read(d, w, v, 4); }
static inline int pci_read_config_word(const struct pci_dev *d, int w, u16 *v)
{ u32 x = 0; int e = ciuki_chrome9_pci_read(d, w, &x, 2); *v = (u16)x; return e; }
static inline int pci_read_config_byte(const struct pci_dev *d, int w, u8 *v)
{ u32 x = 0; int e = ciuki_chrome9_pci_read(d, w, &x, 1); *v = (u8)x; return e; }
static inline int pci_write_config_dword(const struct pci_dev *d, int w, u32 v) { return ciuki_chrome9_pci_write(d, w, v, 4); }
static inline int pci_write_config_word(const struct pci_dev *d, int w, u16 v) { return ciuki_chrome9_pci_write(d, w, v, 2); }
static inline int pci_write_config_byte(const struct pci_dev *d, int w, u8 v) { return ciuki_chrome9_pci_write(d, w, v, 1); }
/* Bus mastering is the owner's (it grants the module DMA with the lease;
 * drivers/pci/pci.c pci_set_master sets PCI_COMMAND_MASTER, which the owner
 * performs and records). */
void ciuki_chrome9_pci_set_master(struct pci_dev *);
#define pci_set_master(d) ciuki_chrome9_pci_set_master(d)
void ciuki_chrome9_pci_clear_master(struct pci_dev *);
#define pci_clear_master(d) ciuki_chrome9_pci_clear_master(d)
/* pcim_enable_device (drivers/pci/devres.c): the owner enabled the function
 * before the lease. */
#define pcim_enable_device(d) ((void)(d), 0)
/* pcim_iomap/pcim_iomap_table and devm_ioremap (drivers/pci/devres.c,
 * lib/devres.c): mappings of the owner's BARs (glue.c). BAR0 and BAR1 (the
 * 16 MiB register apertures; the module writes the engine through BAR1) are
 * accessor windows: every access goes through the owner's
 * mmio_read/mmio_write (below), so the owner's gate sees each register
 * access and a lost device answers all-ones. BAR2 (the UMA frame
 * buffer aperture) is the owner's write-combined/uncached mapping, whose
 * ranges outside the module's lease the owner keeps. The mappings are the
 * owner's and outlive the module (the devres of the function release only
 * the module's table). */
void __iomem *ciuki_chrome9_pcim_iomap(struct pci_dev *, int bar, unsigned long maxlen);
void __iomem *const *ciuki_chrome9_pcim_iomap_table(struct pci_dev *);
void __iomem *ciuki_chrome9_devm_ioremap(struct device *, resource_size_t offset, resource_size_t size);
#define pcim_iomap(d, b, m) ciuki_chrome9_pcim_iomap((d), (b), (m))
#define pcim_iomap_table(d) ciuki_chrome9_pcim_iomap_table(d)
#define devm_ioremap(dev, a, n) ciuki_chrome9_devm_ioremap((dev), (a), (n))

/* ---- register accesses (arch/x86 readb/readw/readl, writeb/w/l) ----------
 * The layer's accessors are plain accesses (its modules map their BARs);
 * for this module an address inside the BAR0/BAR1 accessor windows reaches
 * the owner's mmio_read/mmio_write (an access crossing a window's end is
 * refused: all-ones, counted), every other address (BAR2 frame buffer,
 * coherent pages) stays a plain volatile access. */
u32 ciuki_chrome9_mmio_read(const volatile void __iomem *, unsigned bytes);
void ciuki_chrome9_mmio_write(volatile void __iomem *, u32, unsigned bytes);
void ciuki_chrome9_memcpy_fromio(void *, const volatile void __iomem *, size_t);
void ciuki_chrome9_memcpy_toio(volatile void __iomem *, const void *, size_t);
void ciuki_chrome9_memset_io(volatile void __iomem *, int, size_t);
#undef readb
#undef readw
#undef readl
#undef writeb
#undef writew
#undef writel
#undef readl_relaxed
#undef writel_relaxed
#undef ioread8
#undef ioread16
#undef ioread32
#undef iowrite8
#undef iowrite16
#undef iowrite32
#undef memcpy_fromio
#undef memcpy_toio
#undef memset_io
#define readb(a) ((u8)ciuki_chrome9_mmio_read((a), 1))
#define readw(a) ((u16)ciuki_chrome9_mmio_read((a), 2))
#define readl(a) ciuki_chrome9_mmio_read((a), 4)
#define writeb(v, a) ciuki_chrome9_mmio_write((a), (u8)(v), 1)
#define writew(v, a) ciuki_chrome9_mmio_write((a), (u16)(v), 2)
#define writel(v, a) ciuki_chrome9_mmio_write((a), (u32)(v), 4)
#define readl_relaxed(a) readl(a)
#define writel_relaxed(v, a) writel((v), (a))
#define ioread8(a) readb(a)
#define ioread16(a) readw(a)
#define ioread32(a) readl(a)
#define iowrite8(v, a) writeb((v), (a))
#define iowrite16(v, a) writew((v), (a))
#define iowrite32(v, a) writel((v), (a))
#define memcpy_fromio(d, s, n) ciuki_chrome9_memcpy_fromio((d), (s), (n))
#define memcpy_toio(d, s, n) ciuki_chrome9_memcpy_toio((d), (s), (n))
#define memset_io(d, c, n) ciuki_chrome9_memset_io((d), (c), (n))
#ifdef CONFIG_64BIT
/* x86-64 writeq/readq (arch/x86/include/asm/io.h build_mmio_write, movq):
 * one 64-bit access of plain device memory; inside a register window the
 * owner's 32-bit accessor takes the low then the high dword, as
 * include/linux/io-64-nonatomic-lo-hi.h lo_hi_writeq/lo_hi_readq do. Only
 * a 64-bit build reaches it (chrome9_cbu.c CHROME9_CBU_WRITE_QWORD is under
 * CONFIG_64BIT); the i686 kernel compiles it out. */
void ciuki_chrome9_mmio_write64(volatile void __iomem *, u64);
u64 ciuki_chrome9_mmio_read64(const volatile void __iomem *);
#undef writeq
#undef readq
#define writeq(v, a) ciuki_chrome9_mmio_write64((a), (u64)(v))
#define readq(a) ciuki_chrome9_mmio_read64(a)
#endif

#endif
