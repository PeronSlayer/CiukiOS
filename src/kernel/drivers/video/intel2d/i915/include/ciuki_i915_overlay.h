/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 4: the i915 family overlay on the shared layer's Linux
 * service header (src/kernel/drivers/video/linuxdrm/include/ciuki_linuxdrm.h,
 * fx-gpuplat; docs/design/gpu-platform-complete.md sections 4, 5 and 12).
 *
 * Every unit of the module (the unmodified Linux v6.1.100 i915 and
 * intel-gtt units of ../build.py and the family glue) is compiled with this
 * header forced first (build.py: -include). It includes the layer's header
 * and adds only what the layer does not provide and the i915 module needs
 * for Intel gen2 (830M, 845G, 852GM/855GM, 865G) and gen3 (915G/GM, 945G/GM):
 *  - the PCI functions of the lease (the GPU at 00:02.0, the host bridge at
 *    00:00.0) and their configuration reads (writes are refused);
 *  - the register BAR, the GTT and the aperture through the display owner's
 *    lease: readl/writel and their sized variants are the port's MMIO gate
 *    (glue.c ciuki_i915_mmio_*), which publishes a TAIL write only after the
 *    chipset write-buffer flush was proven (the HIC proof) and refuses every
 *    GTT write outside the leased window;
 *  - the CPU cache operations the GPU's non-snooped reads need on gen2/gen3
 *    (clflush_cache_range, wbinvd_on_all_cpus and drm_cache.c's
 *    drm_clflush_*: the layer's are no-ops because its modules use coherent
 *    pages), through the owner's CLFLUSH/WBINVD services;
 *  - the Linux helpers the i915 units name and the layer has no use for
 *    (hrtimers over the layer's timers, the wait-queue entries of
 *    i915_sw_fence.c, tasklets, pm_qos, EWMA averages, sign_extend64, ...).
 * Semantics are upstream's unless a comment says otherwise; every
 * difference is listed in third_party/linux-i915-6.1.100/PATCHES.md
 * ("linuxdrm module overlay"). The implementations are glue.c.
 *
 * Nothing here re-implements a layer service: memory, pages and DMA, the
 * DRM core, GEM, fences and reservations, waits, time, timers, work items,
 * RCU, user copies, the entry frames and the quarantine are the layer's. */
#ifndef CIUKI_I915_OVERLAY_H
#define CIUKI_I915_OVERLAY_H
#include <ciuki_linuxdrm.h>
#include <linux/list.h>
#include <linux/kref.h>
#include <linux/pci_ids.h>   /* the upstream table (vendored), as linux/pci.h includes it */

/* Kbuild's -DKBUILD_MODNAME for the objects of i915.ko. */
#ifndef KBUILD_MODNAME
#define KBUILD_MODNAME "i915"
#endif

/* ---- configuration: drivers/gpu/drm/i915/Kconfig.profile defaults --------
 * (Linux v6.1.100). Kconfig.debug options stay off, as in a release
 * kernel; CONFIG_DRM_I915_CAPTURE_ERROR, _GVT and the PMU are not part of
 * the port (the units are not compiled, excluded.c). Round 8: USERPTR is
 * (gem/i915_gem_userptr.c with CONFIG_MMU_NOTIFIER, the layer's interval
 * notifiers and pin_user_pages_fast over the platform's user memory). */
#define CONFIG_MMU_NOTIFIER 1
#define CONFIG_DRM_I915 1
#define CONFIG_DRM_I915_REQUEST_TIMEOUT 20000
#define CONFIG_DRM_I915_FENCE_TIMEOUT 10000
#define CONFIG_DRM_I915_HEARTBEAT_INTERVAL 2500
#define CONFIG_DRM_I915_PREEMPT_TIMEOUT 640
#define CONFIG_DRM_I915_MAX_REQUEST_BUSYWAIT 8000
#define CONFIG_DRM_I915_STOP_TIMEOUT 100
#define CONFIG_DRM_I915_TIMESLICE_DURATION 1
#define CONFIG_DRM_I915_USERFAULT_AUTOSUSPEND 250
#define CONFIG_DRM_I915_FORCE_PROBE ""

/* ---- module parameters ----------------------------------------------------
 * i915_params.c is not compiled: i915_modparams keeps the defaults of
 * i915_params.h I915_PARAMS_FOR_EACH (glue.c), as a boot without i915.*
 * parameters has them. */

/* ---- BUILD_BUG_ON with Linux's semantics (include/linux/compiler_types.h
 * compiletime_assert, build_bug.h): diagnosed after inlining and constant
 * folding, so conditions that are constant only after optimisation
 * (typecheck(), inline-function arguments) work as upstream; the layer's
 * _Static_assert form needs an integer constant expression. Needs
 * optimisation (the kernel's -O2, the host tests' -O1). ------------------ */
#undef BUILD_BUG_ON
#undef BUILD_BUG_ON_MSG
#undef BUILD_BUG_ON_NOT_POWER_OF_2
extern void __ciuki_i915_build_bug_on(void) __attribute__((error("BUILD_BUG_ON failed")));
#define BUILD_BUG_ON_MSG(c, msg) do { if (!!(c)) __ciuki_i915_build_bug_on(); } while (0)
#define BUILD_BUG_ON(c) BUILD_BUG_ON_MSG(c, "BUILD_BUG_ON failed: " #c)
#define BUILD_BUG_ON_NOT_POWER_OF_2(n) BUILD_BUG_ON((n) == 0 || (((n) & ((n) - 1)) != 0))
/* linux/typecheck.h */
#define typecheck(type, x) ({ type __dummy; typeof(x) __dummy2; (void)(&__dummy == &__dummy2); 1; })
/* The layer's schedule() is a function-like macro, which also expands at
 * i915's `sched_engine->schedule(rq, attr)` member calls; as a function
 * (Linux's own form) the member name is left alone. */
#undef schedule
static inline void schedule(void) { (void)ldrm_schedule_timeout(MAX_SCHEDULE_TIMEOUT); }
/* seqcount_mutex_t (linux/seqlock.h): the layer's seqcount with the
 * associated lock unused (one CPU, one operation at a time). */
typedef seqcount_t seqcount_mutex_t;
#define seqcount_mutex_init(s, m) seqcount_init(s)
#define seqprop_sequence(s) READ_ONCE((s)->sequence)
#define local_bh_disable() barrier()
#define local_bh_enable() barrier()

/* ---- small Linux helpers the layer has no use for ------------------------ */
static inline s64 sign_extend64(u64 value, int index)   /* linux/bitops.h */
{
    u8 shift = 63 - index;
    return (s64)(value << shift) >> shift;
}
static inline s32 sign_extend32(u32 value, int index)
{
    u8 shift = 31 - index;
    return (s32)(value << shift) >> shift;
}
/* kernel/time/timer.c round_jiffies_up: rounds to a whole second so timers
 * batch; with one CPU and timers run at wait steps the batching has no
 * effect, so the value is upstream's rounding. */
static inline unsigned long round_jiffies_up(unsigned long j)
{
    unsigned long rem = j % HZ;
    return rem ? j - rem + HZ : j;
}
#define round_jiffies_up_relative(j) (round_jiffies_up(jiffies + (j)) - jiffies)
#define round_jiffies_relative(j) round_jiffies_up_relative(j)
/* kernel/sched/clock.c local_clock: the layer's monotonic clock. */
#define local_clock() ktime_get_ns()
#define sched_clock() ktime_get_ns()
#define TIMER_IRQSAFE 0x00200000
#define NOTIFY_DONE 0x0000
#define NOTIFY_OK 0x0001
#define NOTIFY_BAD 0x8002
int ciuki_i915_kstrtouint(const char *, unsigned int, unsigned int *);
int ciuki_i915_kstrtoint(const char *, unsigned int, int *);
int ciuki_i915_kstrtobool(const char *, bool *);
#define kstrtouint(s, b, r) ciuki_i915_kstrtouint((s), (b), (r))
#define kstrtoint(s, b, r) ciuki_i915_kstrtoint((s), (b), (r))
#define kstrtobool(s, r) ciuki_i915_kstrtobool((s), (r))
/* memchr_inv: the layer's (round 6: ciuki_linuxdrm.h ldrm_memchr_inv). */
#define hex_dump_to_buffer(buf, len, rs, gs, lb, lbl, ascii) ((void)(lb), (lbl) ? ((lb)[0] = 0, 0) : 0)
/* lib/dec_and_lock.c, refcount.h: one CPU, the lock taken only for the
 * last reference, as upstream. */
static inline bool ciuki_i915_atomic_dec_and_lock_irqsave(atomic_t *a, spinlock_t *l, unsigned long *f)
{ if (atomic_add_unless(a, -1, 1)) return false; spin_lock_irqsave(l, *f); if (atomic_dec_and_test(a)) return true;
  spin_unlock_irqrestore(l, *f); return false; }
#ifndef atomic_dec_and_lock_irqsave
#define atomic_dec_and_lock_irqsave(a, l, f) ciuki_i915_atomic_dec_and_lock_irqsave((a), (l), &(f))
#endif
#define refcount_dec_and_lock_irqsave(r, l, f) ciuki_i915_atomic_dec_and_lock_irqsave(&(r)->refs, (l), (f))
#define wait_var_event_killable(var, condition) wait_var_event_interruptible(var, condition)
#define IOMEM_ERR_PTR(err) ((void __iomem *)ERR_PTR(err))

/* ---- linux/bitfield.h (v6.1.100; the field helpers the register headers
 * use: FIELD_PREP/FIELD_GET/FIELD_FIT/FIELD_MAX on constant masks) ---------- */
#define __bf_shf(x) (__builtin_ffsll(x) - 1)
#define FIELD_MAX(_mask) ((typeof(_mask))((_mask) >> __bf_shf(_mask)))
#define FIELD_FIT(_mask, _val) (!((((typeof(_mask))(_val)) << __bf_shf(_mask)) & ~(_mask)))
#define FIELD_PREP(_mask, _val) (((typeof(_mask))(_val) << __bf_shf(_mask)) & (_mask))
#define FIELD_GET(_mask, _reg) ((typeof(_mask))(((_reg) & (_mask)) >> __bf_shf(_mask)))

/* ---- linux/hash.h, linux/hashtable.h (v6.1.100 semantics) ---------------- */
#ifndef GOLDEN_RATIO_32
#define GOLDEN_RATIO_32 0x61C88647
#define GOLDEN_RATIO_64 0x61C8864680B583EBull
static inline u32 hash_32(u32 val, unsigned int bits) { return (val * GOLDEN_RATIO_32) >> (32 - bits); }
static inline u32 hash_64(u64 val, unsigned int bits) { return (u32)((val * GOLDEN_RATIO_64) >> (64 - bits)); }
#endif
#ifndef hash_long
#if BITS_PER_LONG == 32
#define hash_long(val, bits) hash_32((u32)(val), bits)
#else
#define hash_long(val, bits) hash_64((u64)(val), bits)
#endif
#endif
#define DEFINE_HASHTABLE(name, bits) struct hlist_head name[1 << (bits)] = { [0 ... ((1 << (bits)) - 1)] = HLIST_HEAD_INIT }
#define DECLARE_HASHTABLE(name, bits) struct hlist_head name[1 << (bits)]
#define HASH_SIZE(name) (ARRAY_SIZE(name))
#define HASH_BITS(name) ilog2(HASH_SIZE(name))
#define hash_min(val, bits) (sizeof(val) <= 4 ? hash_32((u32)(val), bits) : hash_long(val, bits))
static inline void __hash_init(struct hlist_head *ht, unsigned int sz) { for (unsigned int i = 0; i < sz; i++) INIT_HLIST_HEAD(&ht[i]); }
#define hash_init(hashtable) __hash_init(hashtable, HASH_SIZE(hashtable))
#define hash_add(hashtable, node, key) hlist_add_head(node, &hashtable[hash_min(key, HASH_BITS(hashtable))])
#define hash_hashed(node) (!hlist_unhashed(node))
#define hash_del(node) hlist_del_init(node)
#define hash_for_each_possible(name, obj, member, key) \
    hlist_for_each_entry(obj, &name[hash_min(key, HASH_BITS(name))], member)
#define hash_for_each(name, bkt, obj, member) \
    for ((bkt) = 0, obj = NULL; obj == NULL && (bkt) < HASH_SIZE(name); (bkt)++) hlist_for_each_entry(obj, &name[bkt], member)
#define hash_for_each_safe(name, bkt, tmp, obj, member) \
    for ((bkt) = 0, obj = NULL; obj == NULL && (bkt) < HASH_SIZE(name); (bkt)++) \
        hlist_for_each_entry_safe(obj, tmp, &name[bkt], member)

/* ---- linux/average.h DECLARE_EWMA (v6.1.100) ---------------------------- */
#define DECLARE_EWMA(name, _precision, _weight_rcp) \
    struct ewma_##name { unsigned long internal; }; \
    static inline void ewma_##name##_init(struct ewma_##name *e) { e->internal = 0; } \
    static inline unsigned long ewma_##name##_read(struct ewma_##name *e) { return e->internal >> (_precision); } \
    static inline void ewma_##name##_add(struct ewma_##name *e, unsigned long val) \
    { unsigned long internal = READ_ONCE(e->internal); unsigned long weight_rcp = ilog2(_weight_rcp); \
      unsigned long precision = _precision; \
      WRITE_ONCE(e->internal, internal ? (((internal << weight_rcp) - internal) + (val << precision)) >> weight_rcp \
                                       : (val << precision)); }

/* ---- linux/stop_machine.h: one CPU, one layer operation at a time: the
 * function runs at once (stop_machine's effect on a uniprocessor). -------- */
#define stop_machine(fn, data, cpus) (fn)(data)

/* ---- linux/fault-inject.h: no fault injection in a release build -------- */
struct fault_attr { int unused; };
#define should_fail(attr, size) ((void)(attr), false)

/* ---- asm/hypervisor.h, xen/xen.h: no hypervisor is detected on the
 * baseline (hardware-baseline.md); i915_utils.h's checks answer false. ---- */
enum x86_hypervisor_type { X86_HYPER_NATIVE = 0, X86_HYPER_VMWARE, X86_HYPER_MS_HYPERV, X86_HYPER_XEN_PV,
                           X86_HYPER_XEN_HVM, X86_HYPER_KVM };
#define hypervisor_is_type(t) ((t) == X86_HYPER_NATIVE)
#define xen_pv_domain() 0
#define xen_domain() 0

/* ---- linux/iommu.h: no IOMMU (no VT-d on the 2001-2005 chipsets). -------- */
#define device_iommu_mapped(d) ((void)(d), false)

/* ---- linux/debugobjects.h: CONFIG_DEBUG_OBJECTS is off. ------------------ */
struct debug_obj_descr { const char *name; void *(*debug_hint)(void *addr); bool (*is_static_object)(void *addr);
                         bool (*fixup_init)(void *, int); bool (*fixup_activate)(void *, int);
                         bool (*fixup_destroy)(void *, int); bool (*fixup_free)(void *, int);
                         bool (*fixup_assert_init)(void *, int); };
enum debug_obj_state { ODEBUG_STATE_NONE, ODEBUG_STATE_INIT, ODEBUG_STATE_INACTIVE, ODEBUG_STATE_ACTIVE,
                       ODEBUG_STATE_DESTROYED, ODEBUG_STATE_NOTAVAILABLE, ODEBUG_STATE_MAX };

/* ---- power management (linux/pm.h, pm_runtime.h, pm_qos.h, suspend.h):
 * no system suspend and no runtime PM in the port; the leased device stays
 * powered for the port's life (intel_runtime_pm.c is not compiled). ------ */
struct dev_pm_ops { int (*suspend)(struct device *); int (*resume)(struct device *); };
typedef int pci_power_t;
typedef struct pm_message { int event; } pm_message_t;
struct pm_qos_request { int value; };
#define cpu_latency_qos_add_request(r, v) ((r)->value = (v))
#define cpu_latency_qos_update_request(r, v) ((r)->value = (v))
#define cpu_latency_qos_remove_request(r) ((void)(r))
#define cpu_latency_qos_request_active(r) false
#define PM_QOS_DEFAULT_VALUE (-1)
typedef int suspend_state_t;
#define PM_SUSPEND_TO_IDLE 1
#define pm_suspend_target_state 0
#define pm_runtime_get_if_in_use(d) 1
#define pm_runtime_get_sync(d) 0
#define pm_runtime_put_autosuspend(d) ((void)(d))
#define pm_runtime_mark_last_busy(d) ((void)(d))
#define pm_runtime_get_noresume(d) ((void)(d))
#define pm_runtime_put_noidle(d) ((void)(d))
#define pm_runtime_suspended(d) false

/* ---- perf (linux/perf_event.h): the i915 PMU is not part of the port. ---- */
struct perf_event;
/* struct attribute and struct device_attribute: the layer's (round 6,
 * fx-gpuplat round 5: ciuki_linuxdrm.h, dmapool.c's device file). */
struct attribute_group { const char *name; struct attribute **attrs; };
/* i915_pmu.h embeds a struct pmu; i915_pmu.c is not compiled, so nothing
 * registers or reads it. */
struct pmu { int unused_ciuki; };

/* ---- resources (kernel/resource.c) and the PCI functions of the lease ----
 * Round 6: struct resource, its IORESOURCE_* flags and resource_size,
 * struct pci_bus, struct pci_dev, struct device_driver, to_pci_dev and the
 * pci_resource_* accessors are the layer's one PCI vocabulary
 * (ciuki_linuxdrm.h, fx-gpuplat rounds 5-6, "one definition for every
 * whole module"); the module never read the members the round-4 overlay
 * had beyond them (the resource tree links, a private function index). */
#define DEFINE_RES_MEM(_start, _size) { .start = (_start), .end = (_start) + (_size) - 1, .name = NULL, .flags = IORESOURCE_MEM }
#define DEFINE_RES_MEM_NAMED(_start, _size, _name) \
    { .start = (_start), .end = (_start) + (_size) - 1, .name = (_name), .flags = IORESOURCE_MEM }
#define resource_contains(r1, r2) ((r1)->start <= (r2)->start && (r1)->end >= (r2)->end)
extern struct resource iomem_resource;
/* intel-gtt.c intel_alloc_chipset_flush_resource / i9xx_setup_flush: the
 * port never allocates bus space or claims a resource of the firmware's
 * map (PCI configuration writes are refused): request_resource answers
 * -EBUSY and pci_bus_alloc_resource -ENOSPC, the upstream results when the
 * range is taken or no window is free. */
#define request_resource(root, r) ((void)(root), (void)(r), -EBUSY)
#define release_resource(r) ((void)(r), 0)
#define request_mem_region(s, n, name) ((struct resource *)1)
/* Round 9: i915_gem_stolen.c i915_adjust_stolen reserves the stolen range
 * against the rest of the physical map (devm_request_mem_region); the
 * range is the display owner's lease (cfg.stolen_bus, the owner checked it
 * is no PMM memory: intel2d/driver.c stolen_valid), so the request holds. */
#define devm_request_mem_region(dev, s, n, name) ((void)(dev), (struct resource *)1)
#define release_mem_region(s, n) ((void)(s))
#define PCIBIOS_MIN_MEM 0x10000000UL
#define pcibios_align_resource NULL
/* drivers/pci/bus.c pci_bus_alloc_resource: the one bus-space page the
 * platform reserved for the gen3 chipset flush page (cfg.ifp_bus), else
 * -ENOSPC, the upstream result when no window has room (glue.c). */
struct pci_bus;
int ciuki_i915_pci_bus_alloc_resource(struct resource *res, resource_size_t size);
#define pci_bus_alloc_resource(bus, res, size, align, min, flags, alignf, data) \
    ((void)(bus), ciuki_i915_pci_bus_alloc_resource((res), (size)))
struct pci_device_id { u32 vendor, device, subvendor, subdevice, class, class_mask; kernel_ulong_t driver_data; };
/* The leased functions (the layer's struct pci_dev): the GPU at 00:02.0
 * and the host bridge at 00:00.0, told apart by devfn in the
 * configuration reads (glue.c). */
struct pci_error_handlers { int unused; };
struct pci_driver {
    const char *name;
    const struct pci_device_id *id_table;
    int (*probe)(struct pci_dev *, const struct pci_device_id *);
    void (*remove)(struct pci_dev *);
    void (*shutdown)(struct pci_dev *);
    struct device_driver driver;
    const struct pci_error_handlers *err_handler;
};
/* pci_register_driver records the driver (glue.c); the probe glue matches
 * its id_table against the leased function instead of a bus scan. */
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
#define PCI_D0 0
#define PCI_D3hot 3
#define pci_get_drvdata(p) dev_get_drvdata(&(p)->dev)
#define pci_set_drvdata(p, d) dev_set_drvdata(&(p)->dev, (d))
#define pci_bus_address(pdev, bar) ((dma_addr_t)pci_resource_start((pdev), (bar)))
#define pci_domain_nr(bus) 0
int ciuki_i915_pci_read(const struct pci_dev *, int, u32 *, unsigned);
int ciuki_i915_pci_write(const struct pci_dev *, int, u32, unsigned);
static inline int pci_read_config_dword(const struct pci_dev *d, int w, u32 *v) { return ciuki_i915_pci_read(d, w, v, 4); }
static inline int pci_read_config_word(const struct pci_dev *d, int w, u16 *v)
{ u32 x = 0; int e = ciuki_i915_pci_read(d, w, &x, 2); *v = (u16)x; return e; }
static inline int pci_read_config_byte(const struct pci_dev *d, int w, u8 *v)
{ u32 x = 0; int e = ciuki_i915_pci_read(d, w, &x, 1); *v = (u8)x; return e; }
static inline int pci_write_config_dword(const struct pci_dev *d, int w, u32 v) { return ciuki_i915_pci_write(d, w, v, 4); }
static inline int pci_write_config_word(const struct pci_dev *d, int w, u16 v) { return ciuki_i915_pci_write(d, w, v, 2); }
static inline int pci_write_config_byte(const struct pci_dev *d, int w, u8 v) { return ciuki_i915_pci_write(d, w, v, 1); }
int pci_bus_read_config_byte(struct pci_bus *, unsigned int, int, u8 *);
int pci_bus_write_config_byte(struct pci_bus *, unsigned int, int, u8);
/* pci_get_device/pci_get_domain_bus_and_slot: the lease names exactly two
 * functions (glue.c answers the host bridge and the GPU, else NULL). */
struct pci_dev *ciuki_i915_pci_get(unsigned int vendor, unsigned int device, unsigned int bus, unsigned int devfn);
#define pci_get_device(v, d, from) ((from) ? NULL : ciuki_i915_pci_get((v), (d), ~0u, ~0u))
#define pci_get_domain_bus_and_slot(dom, b, devfn) ciuki_i915_pci_get(~0u, ~0u, (b), (devfn))
/* fx-intelops final round: intel_acpi.c intel_dsm_detect walks the VGA
 * functions (glue.c ciuki_i915_pci_get_class). */
struct pci_dev *ciuki_i915_pci_get_class(unsigned int class, struct pci_dev *from);
#define pci_get_class(c, from) ciuki_i915_pci_get_class((c), (from))
#define pci_dev_put(d) ((void)(d))
#define pci_dev_get(d) (d)
#define pci_dev_present(ids) 0
#define pci_set_master(d) ((void)(d))
#define pci_clear_master(d) ((void)(d))
#define pci_is_root_bus(b) 1
#define pci_bus_read_config_word(bus, devfn, where, val) (-ENODEV)
#define pcie_capability_read_word(d, p, v) (-ENODEV)
#undef dev_is_pci
#define dev_is_pci(d) ((void)(d), true)
#define vga_get_uninterruptible(d, r) 0
#define vga_put(d, r) ((void)(d))
#define VGA_RSRC_LEGACY_IO 0x01
#define VGA_RSRC_LEGACY_MEM 0x02

/* ---- MMIO through the lease ----------------------------------------------
 * The register BAR, the gen3 GTTADR BAR and the aperture are "mapped" by
 * ioremap/io_mapping to cookies the gate recognises (glue.c): every access
 * goes through the owner's mmio/pte callbacks, so the gate can refuse a
 * GTT write outside the window, a PCI-side effect, or a TAIL write before
 * the chipset flush was proven. The layer's readl/writel are plain
 * accesses (its modules map their BARs); these replace them for this
 * module only, as the radeon overlay does. */
u32 ciuki_i915_mmio_read(const volatile void __iomem *, unsigned bytes);
void ciuki_i915_mmio_write(volatile void __iomem *, u32, unsigned bytes);
void __iomem *ciuki_i915_ioremap(resource_size_t bus, unsigned long bytes);
void ciuki_i915_iounmap(const volatile void __iomem *);
#undef readl_relaxed
#undef writel_relaxed
#undef ioread8
#undef ioread16
#undef ioread32
#undef iowrite8
#undef iowrite16
#undef iowrite32
#undef ioremap
#undef ioremap_uc
#undef ioremap_wc
#undef ioremap_cache
#undef ioremap_wt
#undef iounmap
#define readb(a) ((u8)ciuki_i915_mmio_read((a), 1))
#define readw(a) ((u16)ciuki_i915_mmio_read((a), 2))
#define readl(a) ciuki_i915_mmio_read((a), 4)
#define writeb(v, a) ciuki_i915_mmio_write((a), (u8)(v), 1)
#define writew(v, a) ciuki_i915_mmio_write((a), (u16)(v), 2)
#define writel(v, a) ciuki_i915_mmio_write((a), (u32)(v), 4)
#define readl_relaxed(a) readl(a)
#define writel_relaxed(v, a) writel((v), (a))
#define ioread8(a) readb(a)
#define ioread16(a) readw(a)
#define ioread32(a) readl(a)
#define iowrite8(v, a) writeb((v), (a))
#define iowrite16(v, a) writew((v), (a))
#define iowrite32(v, a) writel((v), (a))
#define __raw_readl(a) readl(a)
#define __raw_writel(v, a) writel((v), (a))
#define __raw_readw(a) readw(a)
#define __raw_writew(v, a) writew((v), (a))
#define __raw_readb(a) readb(a)
#define __raw_writeb(v, a) writeb((v), (a))
static inline u64 ciuki_i915_readq(const volatile void __iomem *a)
{ u32 lo = readl(a); u32 hi = readl((const volatile char __iomem *)a + 4); return lo | ((u64)hi << 32); }
#define readq(a) ciuki_i915_readq(a)
#define lo_hi_readq(a) ciuki_i915_readq(a)
#define __raw_readq(a) ciuki_i915_readq(a)
#define writeq(v, a) do { u64 __v = (v); writel((u32)__v, (a)); writel((u32)(__v >> 32), (volatile char __iomem *)(a) + 4); } while (0)
#define ioremap(a, s) ciuki_i915_ioremap((a), (s))
#define ioremap_uc(a, s) ciuki_i915_ioremap((a), (s))
#define ioremap_wc(a, s) ciuki_i915_ioremap((a), (s))
#define ioremap_cache(a, s) ciuki_i915_ioremap((a), (s))
#define ioremap_wt(a, s) ciuki_i915_ioremap((a), (s))
#define iounmap(a) ciuki_i915_iounmap(a)
#define pci_iomap(d, b, m) ciuki_i915_ioremap(pci_resource_start((d), (b)), (m) ? (unsigned long)(m) : \
                                              (unsigned long)pci_resource_len((d), (b)))
#define pci_iounmap(d, a) ciuki_i915_iounmap(a)
/* The aperture (GMADR) as i915_ggtt's io_mapping: never mapped for the
 * CPU (the clients' maps are copies, gpu-platform-complete.md 4.3); the
 * gate answers a mapping of it with a sink page (glue.c), which only the
 * GTT-path pread/pwrite and relocation fallbacks could reach, and those
 * are disabled for these objects (I915_BO_FLAG_STRUCT_PAGE). */
#undef io_mapping_init_wc
#undef io_mapping_fini
#undef io_mapping_map_wc
#undef io_mapping_unmap
#undef io_mapping_map_local_wc
#undef io_mapping_unmap_local
#undef io_mapping_map_atomic_wc
#undef io_mapping_unmap_atomic
#define io_mapping_init_wc ciuki_i915_io_mapping_init_wc
#define io_mapping_fini ciuki_i915_io_mapping_fini
#define io_mapping_map_wc ciuki_i915_io_mapping_map_wc
#define io_mapping_unmap ciuki_i915_io_mapping_unmap
struct io_mapping *ciuki_i915_io_mapping_init_wc(struct io_mapping *, resource_size_t, unsigned long);
void ciuki_i915_io_mapping_fini(struct io_mapping *);
void __iomem *ciuki_i915_io_mapping_map_wc(struct io_mapping *, unsigned long, unsigned long);
void __iomem *ciuki_i915_io_mapping_map_atomic(struct io_mapping *, unsigned long);
void ciuki_i915_io_mapping_unmap(void __iomem *);
#define io_mapping_map_local_wc(m, off) ciuki_i915_io_mapping_map_atomic((m), (off))
#define io_mapping_unmap_local(v) io_mapping_unmap(v)
#define io_mapping_map_atomic_wc(m, off) ciuki_i915_io_mapping_map_atomic((m), (off))
#define io_mapping_unmap_atomic(v) io_mapping_unmap(v)

/* ---- the CPU caches (gen2/gen3 GPUs do not snoop the CPU's caches) ------- */
void ciuki_i915_clflush_range(void *, unsigned long);
void ciuki_i915_wbinvd(void);
#undef clflush_cache_range
#undef wbinvd_on_all_cpus
#define clflush_cache_range(a, s) ciuki_i915_clflush_range((void *)(a), (unsigned long)(s))
#define wbinvd_on_all_cpus() ciuki_i915_wbinvd()
#define X86_FEATURE_CLFLUSH 1
#define static_cpu_has(f) true
#define boot_cpu_has(f) true
/* pat_enabled(): the layer's (ciuki_linuxdrm.h, fx-i915 round 9). */
/* x86 virt_to_phys of the direct map: the layer's pages carry their bus
 * address (no IOMMU: bus = physical). */
phys_addr_t ciuki_i915_virt_to_phys(const volatile void *);
#define virt_to_phys(a) ciuki_i915_virt_to_phys(a)
/* intel-gtt.c's GATT pages on gen2 (i810 only: not reached for 830+). */
#define alloc_gatt_pages(order) ((char *)__get_free_pages(GFP_KERNEL, (order)))
#define free_gatt_pages(table, order) free_pages((unsigned long)(table), (order))

/* ---- scatterlists (lib/scatterlist.c: one chunk, no chaining) ------------ */
#ifndef SG_CHAIN
#define SG_CHAIN 0x01UL
#define SG_END 0x02UL
#define SG_PAGE_LINK_MASK (SG_CHAIN | SG_END)
#endif
struct sg_page_iter { struct scatterlist *sg; unsigned int sg_pgoffset, __nents; int __pg_advance; };
struct sg_dma_page_iter { struct sg_page_iter base; };
static inline void sg_assign_page(struct scatterlist *sg, struct page *pg)
{ sg->page_link = (sg->page_link & SG_PAGE_LINK_MASK) | (unsigned long)pg; }
static inline void sg_set_page(struct scatterlist *sg, struct page *pg, unsigned int len, unsigned int off)
{ sg_assign_page(sg, pg); sg->offset = off; sg->length = len; }
static inline void sg_mark_end(struct scatterlist *sg) { sg->page_link |= SG_END; sg->page_link &= ~SG_CHAIN; }
#define sg_is_chain(sg) ((sg)->page_link & SG_CHAIN)
#define sg_chain_ptr(sg) ((struct scatterlist *)((sg)->page_link & ~SG_PAGE_LINK_MASK))
static inline void sg_unmark_end(struct scatterlist *sg) { sg->page_link &= ~SG_END; }
#define sg_virt(sg) ((char *)page_address(sg_page(sg)) + (sg)->offset)
#define sg_phys(sg) (page_to_phys(sg_page(sg)) + (sg)->offset)
#define for_each_sg(sglist, sg, nr, __i) for (__i = 0, sg = (sglist); __i < (nr); __i++, sg = sg_next(sg))
int ciuki_i915_sg_alloc_table(struct sg_table *, unsigned int, gfp_t);
void ciuki_i915_sg_free_table(struct sg_table *);
void ciuki_i915_sg_init_table(struct scatterlist *, unsigned int);
#define sg_alloc_table(t, n, g) ciuki_i915_sg_alloc_table((t), (n), (g))
int ciuki_i915_sg_alloc_table_from_pages_segment(struct sg_table *, struct page **, unsigned int, unsigned int,
                                                 unsigned long, unsigned int, gfp_t);
#define sg_alloc_table_from_pages_segment(t, p, n, o, s, m, g) \
    ciuki_i915_sg_alloc_table_from_pages_segment((t), (p), (n), (o), (s), (m), (g))
#define sg_free_table(t) ciuki_i915_sg_free_table(t)
#define sg_init_table(s, n) ciuki_i915_sg_init_table((s), (n))
#define sg_init_one(sg, buf, len) (sg_init_table(sg, 1), sg_set_page(sg, virt_to_page(buf), len, offset_in_page(buf)))
#define sg_page_count(sg) (PAGE_ALIGN((sg)->offset + (sg)->length) >> PAGE_SHIFT)
#define sg_dma_page_count(sg) (PAGE_ALIGN((sg)->offset + sg_dma_len(sg)) >> PAGE_SHIFT)
#define for_each_sgtable_sg(sgt, sg, i) for_each_sg((sgt)->sgl, sg, (sgt)->orig_nents, i)
#undef for_each_sgtable_dma_sg
#define for_each_sgtable_dma_sg(sgt, sg, i) for_each_sg((sgt)->sgl, sg, (sgt)->nents, i)
#define dma_map_sg_attrs(dev, sg, n, dir, a) ciuki_i915_dma_map_sg((sg), (n))
#define dma_map_sg(dev, sg, n, dir) ciuki_i915_dma_map_sg((sg), (n))
#define dma_unmap_sg_attrs(dev, sg, n, dir, a) ((void)(sg))
#define dma_unmap_sg(dev, sg, n, dir) ((void)(sg))
int ciuki_i915_dma_map_sg(struct scatterlist *, int nents);

/* ---- kernel/time/hrtimer.c over the layer's timers ------------------------
 * An armed hrtimer is a layer timer due at the first jiffy at or after its
 * expiry (HZ 1000: millisecond resolution, the i915 users' watchdogs and
 * busy-wait timeouts are milliseconds); it runs where the layer runs its
 * timers (wait steps, the end of the outermost operation). hrtimer_cancel
 * reports whether the timer was still armed, as upstream
 * (i915_request.c __rq_cancel_watchdog drops the watchdog's request
 * reference only then). */
enum hrtimer_restart { HRTIMER_NORESTART, HRTIMER_RESTART };
enum hrtimer_mode { HRTIMER_MODE_ABS = 0x00, HRTIMER_MODE_REL = 0x01, HRTIMER_MODE_PINNED = 0x02,
                    HRTIMER_MODE_SOFT = 0x04, HRTIMER_MODE_HARD = 0x08 };
#define HRTIMER_MODE_REL_PINNED (HRTIMER_MODE_REL | HRTIMER_MODE_PINNED)
#define HRTIMER_MODE_ABS_PINNED (HRTIMER_MODE_ABS | HRTIMER_MODE_PINNED)
#ifndef CLOCK_MONOTONIC
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#endif
struct hrtimer { struct timer_list timer_ciuki; ktime_t expires; enum hrtimer_restart (*function)(struct hrtimer *); };
void ciuki_i915_hrtimer_init(struct hrtimer *);
void ciuki_i915_hrtimer_start(struct hrtimer *, ktime_t, int mode);
int ciuki_i915_hrtimer_try_to_cancel(struct hrtimer *);
#define hrtimer_init(t, clock, mode) ciuki_i915_hrtimer_init(t)
#define hrtimer_start(t, e, m) ciuki_i915_hrtimer_start((t), (e), (m))
#define hrtimer_start_range_ns(t, e, d, m) ciuki_i915_hrtimer_start((t), (e), (m))
#define hrtimer_try_to_cancel(t) ciuki_i915_hrtimer_try_to_cancel(t)
#define hrtimer_cancel(t) ciuki_i915_hrtimer_try_to_cancel(t)
#define hrtimer_active(t) timer_pending(&(t)->timer_ciuki)
#define hrtimer_set_expires(t, e) ((t)->expires = (e))
#define hrtimer_get_expires(t) ((t)->expires)

/* ---- tasklets (kernel/softirq.c): run at once in the caller, which is
 * the layer's thread or interrupt frame (one CPU; the execlists users are
 * gen8+, the gen2/gen3 ring submission has none). ------------------------- */
struct tasklet_struct { void (*callback)(struct tasklet_struct *); unsigned long data; atomic_t count;
                        unsigned long state; void (*func)(unsigned long); bool use_callback; };
enum { TASKLET_STATE_SCHED, TASKLET_STATE_RUN };
#define tasklet_setup(t, cb) ((t)->callback = (cb), (t)->use_callback = true)
#define tasklet_init(t, f, d) ((t)->func = (f), (t)->data = (d), (t)->use_callback = false)
#define tasklet_hi_schedule(t) ((t)->use_callback ? (t)->callback(t) : (t)->func((t)->data))
#define tasklet_schedule(t) tasklet_hi_schedule(t)
#define tasklet_kill(t) ((void)(t))
#define tasklet_disable(t) ((void)(t))
#define tasklet_disable_nosync(t) ((void)(t))
#define tasklet_enable(t) ((void)(t))
#define tasklet_unlock(t) clear_bit(TASKLET_STATE_RUN, &(t)->state)
#define tasklet_trylock(t) !test_and_set_bit(TASKLET_STATE_RUN, &(t)->state)
#define tasklet_unlock_wait(t) ((void)(t))
#define tasklet_unlock_spin_wait(t) ((void)(t))
#define from_tasklet(var, callback_tasklet, tasklet_fieldname) container_of(callback_tasklet, typeof(*var), tasklet_fieldname)

/* ---- wait-queue entries (kernel/sched/wait.c), for i915_sw_fence.c --------
 * i915_sw_fence queues its own entries on a fence's wait queue and wakes
 * them through their func (__wake_up_common semantics). The layer's
 * ldrm_wake_up runs every queued entry's func (default_wake_function,
 * autoremove_wake_function, or the unit's own). */
#define __init_waitqueue_head(wq, name, key) init_waitqueue_head(wq)
static inline void __add_wait_queue_entry_tail(struct wait_queue_head *wq_head, struct wait_queue_entry *wq_entry)
{ list_add_tail(&wq_entry->entry, &wq_head->head); }
static inline void __add_wait_queue(struct wait_queue_head *wq_head, struct wait_queue_entry *wq_entry)
{ list_add(&wq_entry->entry, &wq_head->head); }
static inline void __remove_wait_queue(struct wait_queue_head *wq_head, struct wait_queue_entry *wq_entry)
{ (void)wq_head; list_del(&wq_entry->entry); }
#ifndef WQ_FLAG_EXCLUSIVE
#define WQ_FLAG_EXCLUSIVE 0x01
#define WQ_FLAG_WOKEN 0x02
#endif

/* ---- the DRM cache helpers (drivers/gpu/drm/drm_cache.c; the layer does
 * not compile drm_cache.c, gpu-platform-complete.md 12.9) ------------------- */
void drm_clflush_virt_range(void *addr, unsigned long length);
void drm_clflush_sg(struct sg_table *st);
void drm_clflush_pages(struct page *pages[], unsigned long num_pages);

/* ---- file descriptors: none to give (sync_file out-fences are refused
 * before one would be installed). Round 6: struct sync_file,
 * sync_file_create and sync_file_get_fence are the layer's (ciuki_linuxdrm.h,
 * fx-gpuplat round 6: NULL, upstream's own error paths), and
 * linux/sync_file.h is the layer's redirect; the round-4 family header is
 * gone. ------------------------------------------------------------------- */
#ifndef O_CLOEXEC
#define O_CLOEXEC 02000000
#endif
#define get_unused_fd_flags(f) (-EOPNOTSUPP)
#define fd_install(fd, f) ((void)(fd))
#define put_unused_fd(fd) ((void)(fd))

/* lib/list_sort.c: the layer's unit, upstream's linux/list_sort.h (round 6). */

/* ---- lockdep pin cookies (CONFIG_LOCKDEP is off: linux/lockdep.h) ------- */
struct pin_cookie { unsigned int val; };
#define NIL_COOKIE (struct pin_cookie){ .val = 0U, }
#define lockdep_pin_lock(l) ((void)(l), NIL_COOKIE)
#define lockdep_repin_lock(l, c) do { (void)(l); (void)(c); } while (0)
#define lockdep_unpin_lock(l, c) do { (void)(l); (void)(c); } while (0)
#ifndef __deprecated
#define __deprecated
#endif

/* ---- notifier heads (kernel/notifier.c): the i915 units only embed them;
 * the port registers no notifier chain with them. ------------------------- */
struct atomic_notifier_head { spinlock_t lock; struct notifier_block *head; };
struct blocking_notifier_head { struct rw_semaphore rwsem; struct notifier_block *head; };
#define ATOMIC_INIT_NOTIFIER_HEAD(name) do { spin_lock_init(&(name)->lock); (name)->head = NULL; } while (0)
#define BLOCKING_INIT_NOTIFIER_HEAD(name) do { init_rwsem(&(name)->rwsem); (name)->head = NULL; } while (0)

/* ---- linux/relay.h: the GuC log relay (gen9+) is not part of the port. -- */
struct rchan { int unused_ciuki; };

/* ---- get_order (asm-generic/getorder.h) ---------------------------------- */
#ifndef get_order
static inline int ciuki_i915_get_order(unsigned long size)
{ int order = 0; size = (size - 1) >> PAGE_SHIFT; while (size) { order++; size >>= 1; } return order; }
#define get_order(s) ciuki_i915_get_order(s)
#endif

/* ---- linux/tracepoint.h without CONFIG_TRACEPOINTS (Linux v6.1.100):
 * every event is an empty static inline function (i915_trace.h). -------- */
#ifndef TP_PROTO
#define PARAMS(args...) args
#define TP_PROTO(args...) args
#define TP_ARGS(args...) args
#define TP_CONDITION(args...) args
#endif
#ifndef DECLARE_TRACE
#define DECLARE_TRACE(name, proto, args) \
    static inline void trace_##name(proto) { } \
    static inline bool trace_##name##_enabled(void) { return false; }
#define DECLARE_TRACE_CONDITION(name, proto, args, cond) DECLARE_TRACE(name, PARAMS(proto), PARAMS(args))
#define TRACE_EVENT(name, proto, args, struct, assign, print) DECLARE_TRACE(name, PARAMS(proto), PARAMS(args))
#define TRACE_EVENT_CONDITION(name, proto, args, cond, struct, assign, print) DECLARE_TRACE(name, PARAMS(proto), PARAMS(args))
#define DECLARE_EVENT_CLASS(name, proto, args, tstruct, assign, print)
#define DEFINE_EVENT(template, name, proto, args) DECLARE_TRACE(name, PARAMS(proto), PARAMS(args))
#define DEFINE_EVENT_CONDITION(template, name, proto, args, cond) DECLARE_TRACE(name, PARAMS(proto), PARAMS(args))
#define DEFINE_EVENT_PRINT(template, name, proto, args, print) DECLARE_TRACE(name, PARAMS(proto), PARAMS(args))
#define TRACE_DEFINE_ENUM(x)
#endif
#ifndef trace_printk
#define trace_printk(fmt...) ((void)0)
#endif
#define tracing_off() ((void)0)
#define ftrace_dump(m) ((void)0)

/* ---- linux/sizes.h (v6.1.100) -------------------------------------------- */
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
#define SZ_4G _AC(0x100000000, ULL)
#define SZ_8G _AC(0x200000000, ULL)
#define SZ_16G _AC(0x400000000, ULL)
#define SZ_32G _AC(0x800000000, ULL)
#define SZ_64T _AC(0x400000000000, ULL)

/* ---- linux/rculist.h: the layer runs one operation at a time and defers
 * RCU callbacks to its grace points, so a reader never runs concurrently
 * with a writer and the plain list operations are the RCU ones' effect
 * (as the vmwgfx overlay states for its hash lists). list_del_rcu keeps
 * next valid for a reader that still holds the entry, as upstream. ------ */
#define list_add_rcu(n, h) list_add((n), (h))
#define list_add_tail_rcu(n, h) list_add_tail((n), (h))
static inline void list_del_rcu(struct list_head *e) { __list_del_entry(e); e->prev = LIST_POISON2; }
#define list_replace_rcu(o, n) list_replace((o), (n))
#define list_for_each_entry_rcu(pos, head, member, ...) list_for_each_entry(pos, head, member)
#define list_for_each_entry_continue_rcu(pos, head, member) list_for_each_entry_continue(pos, head, member)
#define list_first_or_null_rcu(ptr, type, member) list_first_entry_or_null(ptr, type, member)
#define list_next_or_null_rcu(head, ptr, type, member) \
    ((ptr)->next != (head) ? container_of((ptr)->next, type, member) : NULL)
#define list_entry_rcu(ptr, type, member) container_of(READ_ONCE(ptr), type, member)
#define hlist_add_head_rcu(n, h) hlist_add_head((n), (h))
#define hlist_del_rcu(n) hlist_del(n)
#define hlist_for_each_entry_rcu(pos, head, member, ...) hlist_for_each_entry(pos, head, member)
#define hash_add_rcu(hashtable, node, key) hash_add(hashtable, node, key)
#define hash_del_rcu(node) hash_del(node)
#define hash_for_each_possible_rcu(name, obj, member, key, ...) hash_for_each_possible(name, obj, member, key)

/* ---- pages by frame number (include/asm-generic/memory_model.h) ----------
 * The layer's pages are runs of consecutive struct pages (linuxdrm/mem.c):
 * the module's own allocations (alloc_pages and friends below) are recorded
 * by the glue, so pfn_to_page finds the page of every frame the module
 * holds; a frame it does not hold is a BUG (Linux would hand back an
 * unrelated struct page). Resident file pages and DMA pages also live in
 * the shared page service; nth_page resolves their PFN across runs. */
struct page *ciuki_i915_alloc_pages(gfp_t, unsigned int order);
void ciuki_i915_free_pages(struct page *, unsigned int order);
struct page *ciuki_i915_pfn_to_page(unsigned long pfn);
struct page *ciuki_i915_pfn_lookup(unsigned long pfn);   /* NULL for a frame the module does not hold */
#undef alloc_pages
#undef alloc_page
#undef alloc_pages_node
#undef __free_pages
#undef __free_page
#define alloc_pages(g, o) ciuki_i915_alloc_pages((g), (o))
#define alloc_page(g) ciuki_i915_alloc_pages((g), 0)
#define alloc_pages_node(n, g, o) ciuki_i915_alloc_pages((g), (o))
#define __free_pages(p, o) ciuki_i915_free_pages((p), (o))
#define __free_page(p) ciuki_i915_free_pages((p), 0)
#define pfn_to_page(pfn) ciuki_i915_pfn_to_page(pfn)
#define nth_page(page, n) pfn_to_page(page_to_pfn(page) + (n))
#define vmap_pfn(pfns, n, prot) ((void *)NULL)
#define PAGE_KERNEL_IO PAGE_KERNEL

/* ---- the x86 CPU record: the layer's plus x86_clflush_size, the CLFLUSH
 * line size (CPUID.1:EBX[15:8] x 8; 64 bytes on the Pentium 4 and Pentium M
 * of the gen2/gen3 platforms, 32 on the Pentium III whose CLFLUSH is
 * absent: the owner's clflush service then writes back with WBINVD). ---- */
struct ciuki_i915_cpuinfo { u8 x86; u8 x86_vendor; u8 x86_model; u16 x86_clflush_size; };
extern const struct ciuki_i915_cpuinfo ciuki_i915_boot_cpu_data;
#undef boot_cpu_data
#define boot_cpu_data ciuki_i915_boot_cpu_data

/* ---- ratelimit (lib/ratelimit.c): every message passes (the records are
 * bounded by the layer's log). -------------------------------------------- */
struct ratelimit_state { int interval, burst, printed, missed; unsigned long begin; unsigned long flags; };
#define RATELIMIT_STATE_INIT(name, interval_init, burst_init) { .interval = (interval_init), .burst = (burst_init) }
#define DEFINE_RATELIMIT_STATE(name, interval_init, burst_init) \
    struct ratelimit_state name = RATELIMIT_STATE_INIT(name, interval_init, burst_init)
#define ratelimit_state_init(rs, i, b) do { (rs)->interval = (i); (rs)->burst = (b); } while (0)
#define ratelimit_set_flags(rs, f) ((rs)->flags = (f))
#define RATELIMIT_MSG_ON_RELEASE 1
#define __ratelimit(rs) ((void)(rs), 1)
#define DEFAULT_RATELIMIT_INTERVAL (5 * HZ)
#define DEFAULT_RATELIMIT_BURST 10

/* ---- misc -------------------------------------------------------------- */
#define UUID_STRING_LEN 36
/* include/linux/kobject.h 143-149 (v6.1.100); fx-intelops round 2: the
 * show/store members i915_perf.c fills for its sysfs metrics files. */
struct kobj_attribute {
    struct attribute attr;
    ssize_t (*show)(struct kobject *kobj, struct kobj_attribute *attr, char *buf);
    ssize_t (*store)(struct kobject *kobj, struct kobj_attribute *attr, const char *buf, size_t count);
};
#define _RET_IP_ ((unsigned long)__builtin_return_address(0))
#define _THIS_IP_ ({ __label__ __here; __here: (unsigned long)&&__here; })
#define spin_trylock_irq(l) ({ local_irq_disable(); spin_trylock(l) ? 1 : ({ local_irq_enable(); 0; }); })
int ciuki_i915_kstrtou16(const char *, unsigned int, u16 *);
#define kstrtou16(s, b, r) ciuki_i915_kstrtou16((s), (b), (r))
#define prandom_u32_max(n) ((u32)(((u64)get_random_u32() * (n)) >> 32))
#define get_random_u32_below(n) prandom_u32_max(n)

/* ---- lockdep annotations (CONFIG_DEBUG_LOCK_ALLOC is off): the arguments
 * are not evaluated, as Linux's no-op lock_acquire leaves them (struct
 * mutex has no dep_map then). --------------------------------------------- */
#define lock_acquire(l, s, t, r, c, n, i) do { } while (0)
/* lock_release: the layer's (round 6). */
#define mutex_acquire(l, s, t, i) do { } while (0)
#define mutex_acquire_nest(l, s, t, n, i) do { } while (0)
#define mutex_release(l, i) do { } while (0)
/* lock_map_acquire/release, lockdep_init_map and STATIC_LOCKDEP_MAP_INIT
 * are the layer's (ciuki_linuxdrm.h). */
#define lock_map_acquire_read(l) do { } while (0)
#define might_lock_nested(l, s) do { } while (0)
#ifndef TAINT_WARN
#define TAINT_WARN 9
#define LOCKDEP_STILL_OK 1
#endif

/* ---- atomics the layer does not name (one CPU: plain read-modify-write
 * under the compiler's atomic builtins, as the layer's own) -------------- */
static inline void atomic_and(int i, atomic_t *v) { __atomic_and_fetch(&v->counter, i, __ATOMIC_SEQ_CST); }
/* asm/cmpxchg_32.h cmpxchg64 (cmpxchg8b): an 8-byte compare-and-store
 * whose operand may be 4-byte aligned on i686 (i915_active.c 263, the
 * timeline cache), where the compiler's 8-byte atomic builtin would become
 * a libatomic call the kernel does not have. One CPU: the compare and the
 * store run with interrupts excluded, as the layer's atomic64_* (plain
 * read-modify-write) are. */
#define cmpxchg64(p, o, n) ({ __typeof__(*(p)) *__p = (p); __typeof__(*(p)) __o = (o), __n = (n), __r; \
        unsigned long __f; local_irq_save(__f); __r = *__p; if (__r == __o) *__p = __n; local_irq_restore(__f); __r; })
#ifndef SIZE_MAX
#define SIZE_MAX (~(size_t)0)
#endif
#define PFN_PHYS(x) ((phys_addr_t)(x) << PAGE_SHIFT)
#define ktime_get_raw_fast_ns() ktime_get_ns()
/* ktime_get_mono_fast_ns: the layer's (ciuki_linuxdrm.h). */
u64 ciuki_i915_get_random_u64(void);
#define get_random_u64() ciuki_i915_get_random_u64()
int ciuki_i915_vscnprintf(char *, size_t, const char *, va_list);
#define vscnprintf(b, s, f, a) ciuki_i915_vscnprintf((b), (s), (f), (a))
#define write_seqcount_invalidate(s) do { (s)->sequence += 2; } while (0)

/* ---- RCU and scheduling helpers (the layer's single-CPU grace period) ---- */
#define init_rcu_head(h) ((void)(h))
#define destroy_rcu_head(h) ((void)(h))
#define get_state_synchronize_rcu() 0UL
#define cond_synchronize_rcu(cookie) ((void)(cookie))
#define need_resched() false
#define cond_resched_lock(l) 0
#define io_schedule_timeout(t) schedule_timeout(t)
#define init_srcu_struct(s) ((s)->readers = 0, 0)
#define cleanup_srcu_struct(s) ((void)(s))
#define synchronize_srcu_expedited(s) synchronize_srcu(s)

/* ---- kobject uevents: native transport for upstream GPU error events. --- */
enum kobject_action { KOBJ_ADD, KOBJ_REMOVE, KOBJ_CHANGE, KOBJ_MOVE, KOBJ_ONLINE, KOBJ_OFFLINE, KOBJ_BIND, KOBJ_UNBIND };
int ciuki_i915_uevent(struct kobject *, enum kobject_action, char **);
#define kobject_uevent_env(k, a, e) ciuki_i915_uevent((k), (a), (e))
#define kobject_uevent(k, a) ((void)(k), 0)

/* ---- user memory: the layer's copies (doc 4.2); the inatomic and
 * write-access variants are the same copies (the layer's user copy never
 * faults into the caller's page tables), and get_user of a const pointer
 * keeps its qualifier out of the copy's destination. -------------------- */
#undef get_user
#undef __get_user
#define get_user(x, ptr) ({ __typeof__(*(ptr) + 0) __gu_v; \
        int __gu_e = ldrm_copy_from_user(&__gu_v, (ptr), sizeof(*(ptr))) ? -EFAULT : 0; \
        (x) = __gu_e ? 0 : __gu_v; __gu_e; })
#define __get_user(x, ptr) get_user(x, ptr)
#define __copy_to_user_inatomic(to, from, n) ldrm_copy_to_user((to), (from), (n))
#define __copy_from_user_inatomic_nocache(to, from, n) ldrm_copy_from_user((to), (from), (n))
#define user_write_access_begin(p, s) true
#define user_write_access_end() do { } while (0)
#define user_read_access_begin(p, s) true
#define user_read_access_end() do { } while (0)
#define pagefault_disable() barrier()
#define pagefault_enable() barrier()

/* ---- wait queues by address (kernel/sched/wait_bit.c) -------------------
 * __var_waitqueue hashes an address to one of the glue's queues and
 * wake_up_var wakes it, so the entries i915_active.c queues there
 * (__await_barrier's barrier_wake) run as upstream; the layer's own
 * wait_var_event keeps polling its condition. Bit waits poll the bit at
 * the layer's wait steps. -------------------------------------------------- */
struct wait_queue_head *ciuki_i915_var_waitqueue(void *var);
void ciuki_i915_wake_up_var(void *var);
#define __var_waitqueue(v) ciuki_i915_var_waitqueue((void *)(v))
#undef wake_up_var
#define wake_up_var(v) ciuki_i915_wake_up_var((void *)(v))
static inline void add_wait_queue(struct wait_queue_head *wq_head, struct wait_queue_entry *wq_entry)
{ wq_entry->flags &= ~WQ_FLAG_EXCLUSIVE; __add_wait_queue(wq_head, wq_entry); }
static inline void remove_wait_queue(struct wait_queue_head *wq_head, struct wait_queue_entry *wq_entry)
{ __remove_wait_queue(wq_head, wq_entry); }
/* linux/wait_bit.h ___wait_var_event: `cmd` (schedule) becomes the
 * layer's bounded wait step; no signal reaches a layer thread, so the
 * result is the initial `ret` (an untimed wait past the layer's bound is a
 * hung device: quarantine and unwind). */
#define ___wait_var_event(var, condition, state, exclusive, ret, cmd) \
    ({ (void)(var); (void)(state); (void)(exclusive); \
       ldrm_wait_cond(condition, LINUXDRM_UNBOUNDED_WAIT_MS, true); (long)(ret); })
#define wait_on_bit(word, bit, mode) \
    ({ ldrm_wait_cond(!test_bit((bit), (word)), LINUXDRM_UNBOUNDED_WAIT_MS, true); 0; })
#define clear_and_wake_up_bit(bit, word) clear_bit((bit), (word))

/* irq_work_queue as a function: i915_request.c passes it by name
 * (__notify_execute_cb(rq, irq_work_queue)). */
#undef irq_work_queue
static inline bool irq_work_queue(struct irq_work *w) { return ldrm_irq_work_queue(w); }

/* ---- round 8: gem/i915_gem_mman.c ------------------------------------------
 * i915_gem_mmap_ioctl (the legacy CPU mmap, I915_GEM_MMAP) maps the
 * object's shmem file with vm_mmap. The shared VMA service requires an
 * explicit caller-owned mapping transport; ordinary process ioctls never
 * receive a kernel pointer. Explicit mmap
 * offsets (I915_GEM_MMAP_GTT/MMAP_OFFSET) keep using the real fault and
 * revocation service in linuxdrm/map.c. */
#define PROT_READ 0x1
#define PROT_WRITE 0x2
#define MAP_SHARED 0x01
#define vm_mmap ldrm_vm_mmap
#define mmap_write_lock_killable ldrm_mmap_write_lock_killable
static inline void mmap_write_unlock(struct mm_struct *mm) { (void)mm; }
#define find_vma ldrm_find_vma

/* ---- fx-intelops round 2: what i915_perf.c, i915_query.c and gt/intel_sseu.c
 * need (the complete units behind the I915_PERF_* and I915_QUERY ioctls;
 * PATCHES.md "fx-intelops round 2"). Linux v6.1.100 semantics throughout. */
/* lib/bitmap.c and include/linux/bitmap.h: bitmap_from_arr32 (32-bit:
 * bitmap.h 274-280 and 295-302; 64-bit: bitmap.c 1457-1471),
 * bitmap_intersects (bitmap.h 399-407, bitmap.c 306-318), bitmap_shift_right
 * (bitmap.h 483-490, bitmap.c 103-132), for gt/intel_sseu.c. */
static inline void bitmap_copy_clear_tail(unsigned long *dst, const unsigned long *src, unsigned int nbits)
{
    bitmap_copy(dst, src, nbits);
    if (nbits % BITS_PER_LONG)
        dst[nbits / BITS_PER_LONG] &= BITMAP_LAST_WORD_MASK(nbits);
}
#if BITS_PER_LONG == 64
static inline void bitmap_from_arr32(unsigned long *bitmap, const u32 *buf, unsigned int nbits)
{
    unsigned int i, halfwords = DIV_ROUND_UP(nbits, 32);
    for (i = 0; i < halfwords; i++) {
        bitmap[i / 2] = (unsigned long)buf[i];
        if (++i < halfwords)
            bitmap[i / 2] |= ((unsigned long)buf[i]) << 32;
    }
    if (nbits % BITS_PER_LONG)
        bitmap[(halfwords - 1) / 2] &= BITMAP_LAST_WORD_MASK(nbits);
}
#else
#define bitmap_from_arr32(bitmap, buf, nbits) \
    bitmap_copy_clear_tail((unsigned long *)(bitmap), (const unsigned long *)(buf), (nbits))
#endif
static inline bool __bitmap_intersects(const unsigned long *bitmap1, const unsigned long *bitmap2, unsigned int bits)
{
    unsigned int k, lim = bits / BITS_PER_LONG;
    for (k = 0; k < lim; ++k)
        if (bitmap1[k] & bitmap2[k])
            return true;
    if (bits % BITS_PER_LONG)
        if ((bitmap1[k] & bitmap2[k]) & BITMAP_LAST_WORD_MASK(bits))
            return true;
    return false;
}
static inline bool bitmap_intersects(const unsigned long *src1, const unsigned long *src2, unsigned int nbits)
{
    if (small_const_nbits(nbits))
        return ((*src1 & *src2) & BITMAP_LAST_WORD_MASK(nbits)) != 0;
    return __bitmap_intersects(src1, src2, nbits);
}
static inline void __bitmap_shift_right(unsigned long *dst, const unsigned long *src, unsigned shift, unsigned nbits)
{
    unsigned k, lim = BITS_TO_LONGS(nbits);
    unsigned off = shift / BITS_PER_LONG, rem = shift % BITS_PER_LONG;
    unsigned long mask = BITMAP_LAST_WORD_MASK(nbits);
    for (k = 0; off + k < lim; ++k) {
        unsigned long upper, lower;
        if (!rem || off + k + 1 >= lim)
            upper = 0;
        else {
            upper = src[off + k + 1];
            if (off + k + 1 == lim - 1)
                upper &= mask;
            upper <<= (BITS_PER_LONG - rem);
        }
        lower = src[off + k];
        if (off + k == lim - 1)
            lower &= mask;
        lower >>= rem;
        dst[k] = lower | upper;
    }
    if (off)
        memset(&dst[lim - off], 0, off * sizeof(unsigned long));
}
static inline void bitmap_shift_right(unsigned long *dst, const unsigned long *src, unsigned int shift,
                                      unsigned int nbits)
{
    if (small_const_nbits(nbits))
        *dst = (*src & BITMAP_LAST_WORD_MASK(nbits)) >> shift;
    else
        __bitmap_shift_right(dst, src, shift, nbits);
}
/* kernel/time/hrtimer.c hrtimer_forward (1037-1069) and include/linux/
 * hrtimer.h hrtimer_forward_now (505-509) on the overlay's hrtimers: the
 * timer's clock is ktime_get; without CONFIG_HIGH_RES_TIMERS the resolution
 * is LOW_RES_NSEC, one tick (hrtimer.h 327, include/vdso/jiffies.h 9: the
 * layer's timers run at jiffies). "Enqueued" is the layer timer pending. */
static inline u64 hrtimer_forward(struct hrtimer *timer, ktime_t now, ktime_t interval)
{
    u64 orun = 1;
    ktime_t delta = now - timer->expires;
    const ktime_t resolution = (NSEC_PER_SEC + HZ / 2) / HZ;
    if (delta < 0)
        return 0;
    if (WARN_ON(timer_pending(&timer->timer_ciuki)))
        return 0;
    if (interval < resolution)
        interval = resolution;
    if (unlikely(delta >= interval)) {
        s64 incr = interval;
        orun = div64_u64((u64)delta, (u64)incr);
        timer->expires += incr * (s64)orun;
        if (timer->expires > now)
            return orun;
        orun++;
    }
    timer->expires += interval;
    return orun;
}
#define hrtimer_forward_now(t, i) hrtimer_forward((t), (ktime_t)ktime_get_ns(), (i))
/* include/linux/poll.h 42-46: poll_wait is a function (i915_perf.c calls
 * a stream operation of that name, stream->ops->poll_wait(...), which the
 * layer's function-like macro would expand). The layer's poll_table queues
 * nothing (its drm_poll is the layer's), as its macro did. */
#undef poll_wait
static inline void poll_wait(struct file *filp, wait_queue_head_t *wait_address, poll_table *p)
{ (void)filp; (void)wait_address; (void)p; }
/* fs/anon_inodes.c __anon_inode_getfd (180-207) and anon_inode_getfd
 * (226-230), over the descriptors this module gives (none: the overlay's
 * get_unused_fd_flags above) and the layer's anon_inode_getfile. */
static inline int anon_inode_getfd(const char *name, const struct file_operations *fops, void *priv, int flags)
{
    int error, fd;
    struct file *file;
    error = get_unused_fd_flags(flags);
    if (error < 0)
        return error;
    fd = error;
    file = anon_inode_getfile(name, fops, priv, flags);
    if (IS_ERR(file)) {
        error = PTR_ERR(file);
        goto err_put_unused_fd;
    }
    fd_install(fd, file);
    return fd;
err_put_unused_fd:
    put_unused_fd(fd);
    return error;
}
/* lib/kobject.c (not compiled: excluded.c) and, without CONFIG_SYSFS (the
 * layer's sysfs_create_link and device_create_file are the same
 * configuration), include/linux/sysfs.h 58, 483-510; include/linux/stat.h
 * 11 and include/uapi/linux/stat.h 30-40. */
struct kobject *kobject_create_and_add(const char *name, struct kobject *parent);
void kobject_put(struct kobject *kobj);
#define sysfs_attr_init(attr) do {} while (0)
static inline int sysfs_create_group(struct kobject *kobj, const struct attribute_group *grp) { return 0; }
static inline void sysfs_remove_group(struct kobject *kobj, const struct attribute_group *grp) { }
#ifndef S_IRUSR
#define S_IRUSR 00400
#define S_IRGRP 00040
#define S_IROTH 00004
#endif
#ifndef S_IRUGO
#define S_IRUGO (S_IRUSR | S_IRGRP | S_IROTH)
#endif
/* lib/uuid.c uuid_is_valid (88-102). */
static inline bool uuid_is_valid(const char *uuid)
{
    unsigned int i;
    for (i = 0; i < UUID_STRING_LEN; i++) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (uuid[i] != '-')
                return false;
        } else if (!isxdigit(uuid[i])) {
            return false;
        }
    }
    return true;
}
/* include/linux/sysctl.h (v6.1.100) without CONFIG_SYSCTL: CiukiOS has no
 * /proc/sys. The table type (135-145, without __randomize_layout, which
 * CONFIG_RANDSTRUCT leaves empty), the shared bounds (41-56) and
 * proc_dointvec_minmax (72) are kernel/sysctl.c's (excluded.c: its
 * definitions without CONFIG_PROC_SYSCTL); register_sysctl and
 * unregister_sysctl_table are the header's own inline functions (287-294). */
struct ctl_table_header;
struct ctl_table_poll;
struct ctl_table;
typedef int proc_handler(struct ctl_table *ctl, int write, void *buffer, size_t *lenp, loff_t *ppos);
struct ctl_table {
    const char *procname;
    void *data;
    int maxlen;
    umode_t mode;
    struct ctl_table *child;
    proc_handler *proc_handler;
    struct ctl_table_poll *poll;
    void *extra1;
    void *extra2;
};
extern const int sysctl_vals[];
#define SYSCTL_ZERO ((void *)&sysctl_vals[0])
#define SYSCTL_ONE ((void *)&sysctl_vals[1])
int proc_dointvec_minmax(struct ctl_table *, int, void *, size_t *, loff_t *);
static inline struct ctl_table_header *register_sysctl(const char *path, struct ctl_table *table) { return NULL; }
static inline void unregister_sysctl_table(struct ctl_table_header *table) { }

/* ---- the port's own seam into this header (glue.c) ----------------------- */
void ciuki_i915_fault(const char *why);
/* Round 11 (port plan P4a): the display units' services. */
#include <ciuki_i915_display.h>
#endif
