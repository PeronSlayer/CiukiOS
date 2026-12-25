/* SPDX-License-Identifier: GPL-2.0-only
 * fx-nv30 round 4: the Linux kernel services of the whole nouveau module
 * (the unmodified Linux stable v6.1.100 nvkm/nvif units and the nouveau DRM
 * units of third_party/linux-nouveau-6.1.100; docs/design/
 * f7-family-nvidia-nv30.md section 16) on top of the shared GPU platform's
 * service header (src/kernel/drivers/video/linuxdrm/include/
 * ciuki_linuxdrm.h, docs/design/gpu-platform-complete.md section 5).
 *
 * Lead decision 7 of round 4: one Linux service universe for the module.
 * Every unit of the module is compiled with this file forced first
 * (-include, build.py flags()), so every unit sees the same struct mutex,
 * list_head, allocation, wait, time and DRM/TTM types as the shared layer it
 * links against; this file adds only what the nouveau module needs beyond
 * the layer:
 *   - register/BAR access through the display owner (nv61.h struct
 *     nv61_io): ioremap of a BAR returns a cookie inside the owner's
 *     reserved, never dereferenced cookie range, and the MMIO accessors
 *     send a cookie to the owner's read/write callbacks. An address outside
 *     that range is memory the shared layer mapped (TTM kmaps of VRAM and
 *     system pages, io_mapping windows) and is accessed directly, as the
 *     layer's own accessors do;
 *   - the PCI device model of the owner's function (struct pci_dev with an
 *     embedded struct device of the layer), configuration cycles, the
 *     expansion ROM;
 *   - VGA I/O ports, I2C (core entry points and records, i2c-algo-bit),
 *     DMI (no table), the critical-temperature power-off;
 *   - the registration calls the nv2d owner replaces (runtime PM,
 *     vga_switcheroo, VGA arbiter, aperture removal), each a recorded
 *     no-op or refusal (lead decision 7: the device is always active).
 * The layer's semantics apply to everything else (BUG quarantine and
 * unwind, bounded waits, polled interrupts, timers and work at wait steps;
 * header comment of ciuki_linuxdrm.h). Freestanding. */
#ifndef CIUKI_NV61_LINUX_H
#define CIUKI_NV61_LINUX_H
#include <ciuki_linuxdrm.h>

/* ---- configuration ------------------------------------------------------- */
#undef KBUILD_MODNAME
#define KBUILD_MODNAME "nouveau"
/* drivers/gpu/drm/nouveau/Kconfig:47-71 defaults: messages up to "info"
 * compiled in, "warn" shown unless the debug option raises it. */
#define CONFIG_NOUVEAU_DEBUG 5
#define CONFIG_NOUVEAU_DEBUG_DEFAULT 3
/* drivers/gpu/drm/nouveau/Kconfig: DRM_NOUVEAU_BACKLIGHT defaults to y; the
 * backlight units are round 4's display work (excluded until then). */
/* fx-nvops final round: drivers/hwmon/Kconfig HWMON (Linux builds
 * nouveau_hwmon.c with it on every distribution kernel). nouveau_hwmon.c
 * (Kbuild nouveau-y) registers its original sensors with the module's
 * hwmon class core (hwmon.c), whose attributes the owner reads
 * (nv61_attribute_next/read). No other unit of the module or the layer
 * tests this option. */
#define CONFIG_HWMON 1

/* ---- module parameters ----------------------------------------------------
 * Linux sets nouveau.<name>=<value> from the command line before the module
 * initialises (module_param_named, include/linux/moduleparam.h); CiukiOS
 * passes the owner's strings (struct nv61_config cfg = "config", dbg =
 * "debug") the same way, before nouveau_drm_init. Next to each parameter's
 * static variable, module_param_named defines an accessor of its address,
 * ciuki_nv61_param_<name>, for the seam (device.c); every other parameter
 * keeps its upstream default. The trailing declaration takes the
 * semicolon that follows the macro. */
#undef module_param_named
#define CIUKI_NV61_PARAM_T_charp char *
#define CIUKI_NV61_PARAM_T_int int
#define CIUKI_NV61_PARAM_T_bool bool
#ifdef CIUKI_NV61_OTHER_MODULE
/* Round 9 (design 21.5): a unit of another Linux module linked into this
 * one (the drm/i2c encoder drivers, build.py DISPLAY_I2C: ch7006.debug,
 * ch7006.tv_norm, which Linux keeps apart from nouveau.debug by the module
 * name) keeps its upstream default and gets no accessor. */
#define module_param_named(name, value, type, perm) extern int ciuki_nv61_param_semicolon_##name
#else
#define module_param_named(name, value, type, perm) \
    CIUKI_NV61_PARAM_T_##type *ciuki_nv61_param_##name(void); \
    CIUKI_NV61_PARAM_T_##type *ciuki_nv61_param_##name(void) { return &(value); } \
    extern int ciuki_nv61_param_semicolon_##name
#endif

/* ---- what nvkm reaches through headers the layer does not include -------- */
#include <linux/kref.h>
#include <linux/rbtree.h>
/* linux/string.h beyond the layer's subset (port.c, lib/string.c and
 * lib/kstrtox.c semantics). */
int ciuki_nv61_strncasecmp(const char *, const char *, size_t);
int ciuki_nv61_strcasecmp(const char *, const char *);
size_t ciuki_nv61_strcspn(const char *, const char *);
size_t ciuki_nv61_strlcpy(char *, const char *, size_t);
char *ciuki_nv61_kstrndup(const char *, size_t, gfp_t);
int ciuki_nv61_kstrtol(const char *, unsigned int, long *);
int ciuki_nv61_kstrtoul(const char *, unsigned int, unsigned long *);
#define strncasecmp ciuki_nv61_strncasecmp
#define strcasecmp ciuki_nv61_strcasecmp
#define strcspn ciuki_nv61_strcspn
#ifndef strlcpy
#define strlcpy ciuki_nv61_strlcpy
#endif
/* strcpy: the layer's (ciuki_linuxdrm.h, lib/string.c semantics), round 7 */
#define kstrndup ciuki_nv61_kstrndup
#ifndef kstrtol
#define kstrtol ciuki_nv61_kstrtol
#endif
#ifndef kstrtoul
#define kstrtoul ciuki_nv61_kstrtoul
#endif
/* include/linux/dev_printk.h dev_WARN: WARN with the device's name. */
#ifndef dev_WARN
#define dev_WARN(dev, format, arg...) WARN(1, "%s: " format, dev_name(dev), ##arg)
#endif
/* asm/unaligned.h (x86: unaligned accesses are architectural). */
static inline u16 get_unaligned_le16(const void *p) { const u8 *b = p; return (u16)(b[0] | b[1] << 8); }
static inline u32 get_unaligned_le32(const void *p) { const u8 *b = p; return (u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24; }
static inline u16 get_unaligned_be16(const void *p) { const u8 *b = p; return (u16)(b[0] << 8 | b[1]); }
static inline u32 get_unaligned_be32(const void *p) { const u8 *b = p; return (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | (u32)b[3]; }
static inline void put_unaligned_le16(u16 v, void *p) { u8 *b = p; b[0] = (u8)v; b[1] = (u8)(v >> 8); }
static inline void put_unaligned_le32(u32 v, void *p) { u8 *b = p; b[0] = (u8)v; b[1] = (u8)(v >> 8); b[2] = (u8)(v >> 16); b[3] = (u8)(v >> 24); }
#ifndef get_unaligned
#define get_unaligned(ptr) ({ __typeof__(*(ptr)) __v; __builtin_memcpy(&__v, (ptr), sizeof(__v)); __v; })
#define put_unaligned(val, ptr) do { __typeof__(*(ptr)) __v = (val); __builtin_memcpy((ptr), &__v, sizeof(__v)); } while (0)
#endif

/* ---- what the nouveau DRM units reach beyond the layer -------------------- */
/* include/linux/dynamic_debug.h (6.1): the class map only names the
 * drm.debug categories for dyndbg; CiukiOS has no dynamic debug. */
#ifndef DECLARE_DYNDBG_CLASSMAP
#define DECLARE_DYNDBG_CLASSMAP(_var, _maptype, _base, ...) \
    static const char *const _var[] __attribute__((unused)) = { __VA_ARGS__ }
#endif
/* include/linux/fb.h: fbdev emulation is off (CONFIG_DRM_FBDEV_EMULATION
 * unset), so drm_fb_helper.h only names these records in prototypes. */
struct fb_info;
struct fb_var_screeninfo;
struct fb_fix_screeninfo;
struct fb_fillrect;
struct fb_copyarea;
struct fb_image;
struct fb_cmap;
struct fb_ops;
/* include/linux/mmu_notifier.h: shared virtual memory (nouveau_svm.c,
 * CONFIG_DRM_NOUVEAU_SVM, NV60+ only) is not built; nouveau_svm.h embeds
 * the record in a structure that is never allocated. */
struct mmu_notifier { const void *ops_ciuki; };
/* include/linux/sysfs.h v6.1.100:84-92 and 101-106 (fx-nvops final round):
 * the attribute groups and attribute initializer of nouveau_hwmon.c's
 * SENSOR_DEVICE_ATTR tables (include/linux/hwmon-sysfs.h). The module's
 * hwmon class core (hwmon.c) keeps them; there is no sysfs, the owner reads
 * them through nv61_attribute_next/read. VERIFY_OCTAL_PERMISSIONS is
 * include/linux/kernel.h's compile-time mode check, the mode itself. */
struct bin_attribute;
struct attribute_group {
	const char		*name;
	umode_t			(*is_visible)(struct kobject *,
					      struct attribute *, int);
	umode_t			(*is_bin_visible)(struct kobject *,
						  struct bin_attribute *, int);
	struct attribute	**attrs;
	struct bin_attribute	**bin_attrs;
};
#ifndef VERIFY_OCTAL_PERMISSIONS
#define VERIFY_OCTAL_PERMISSIONS(perms) (perms)
#endif
#define __ATTR(_name, _mode, _show, _store) {				\
	.attr = {.name = __stringify(_name),				\
		 .mode = VERIFY_OCTAL_PERMISSIONS(_mode) },		\
	.show	= _show,						\
	.store	= _store,						\
}
static inline void mmu_notifier_synchronize(void) { }
/* include/linux/leds.h: the GeForce Titan logo LED (nouveau_led.c, NV100+)
 * is not built; nouveau_led.h embeds the record. */
struct led_classdev { const char *name; int brightness, max_brightness;
                      void (*brightness_set)(struct led_classdev *, int);
                      int (*brightness_get)(struct led_classdev *); };
/* include/linux/sched.h get_task_comm (fs/exec.c __get_task_comm). */
#ifndef get_task_comm
#define get_task_comm(buf, tsk) ({ strscpy((buf), (tsk)->comm, sizeof(buf)); (buf); })
#endif
/* include/linux/hrtimer.h: the legacy fence wait (nouveau_fence.c
 * nouveau_fence_wait_legacy) sleeps with schedule_hrtimeout; the layer's
 * timed sleep (jiffies, HZ 1000, at least one tick) stands for it. */
enum hrtimer_mode { HRTIMER_MODE_ABS = 0, HRTIMER_MODE_REL = 1 };
static inline int schedule_hrtimeout(ktime_t *expires, const enum hrtimer_mode mode)
{ (void)mode; long t = (long)nsecs_to_jiffies(*expires > 0 ? (u64)*expires : 1); return ldrm_schedule_timeout(t ? t : 1) ? -EINTR : 0; }
/* include/linux/swiotlb.h: no bounce buffering on CiukiOS (32-bit DMA,
 * no IOMMU); nouveau_ttm.c then uses the DMA-coherent pool only when the
 * DMA mask requires it. */
static inline bool is_swiotlb_active(struct device *d) { (void)d; return false; }

/* ---- MMIO through the owner (port.c) ------------------------------------- */
void __iomem *ciuki_nv61_ioremap(resource_size_t offset, resource_size_t size, int caching);
void ciuki_nv61_iounmap(volatile void __iomem *addr);
u8 ciuki_nv61_ioread8(const volatile void __iomem *addr);
u16 ciuki_nv61_ioread16(const volatile void __iomem *addr);
u32 ciuki_nv61_ioread32(const volatile void __iomem *addr);
void ciuki_nv61_iowrite8(u8 v, volatile void __iomem *addr);
void ciuki_nv61_iowrite16(u16 v, volatile void __iomem *addr);
void ciuki_nv61_iowrite32(u32 v, volatile void __iomem *addr);
void ciuki_nv61_memcpy_fromio(void *dst, const volatile void __iomem *src, size_t n);
void ciuki_nv61_memcpy_toio(volatile void __iomem *dst, const void *src, size_t n);
void ciuki_nv61_memset_io(volatile void __iomem *dst, int c, size_t n);
#undef ioremap
#undef ioremap_wc
#undef ioremap_uc
#undef ioremap_cache
#undef ioremap_wt
#undef iounmap
#undef ioread8
#undef ioread16
#undef ioread32
#undef iowrite8
#undef iowrite16
#undef iowrite32
#undef ioread16be
#undef ioread32be
#undef iowrite16be
#undef iowrite32be
#undef readb
#undef readw
#undef readl
#undef writeb
#undef writew
#undef writel
#undef readb_relaxed
#undef readw_relaxed
#undef readl_relaxed
#undef writeb_relaxed
#undef writew_relaxed
#undef writel_relaxed
#undef memcpy_fromio
#undef memcpy_toio
#undef memset_io
/* Round 9: the caching each variant asks for (the layer's ioremap macros,
 * ciuki_linuxdrm.h: 0 cached, 1 write-combined, 2 uncached), which the
 * port passes on to the layer's io_map for BAR1 (port.c). */
#define ioremap(o, s) ciuki_nv61_ioremap((o), (s), 2)
#define ioremap_wc(o, s) ciuki_nv61_ioremap((o), (s), 1)
#define ioremap_uc(o, s) ciuki_nv61_ioremap((o), (s), 2)
#define ioremap_cache(o, s) ciuki_nv61_ioremap((o), (s), 0)
#define ioremap_wt(o, s) ciuki_nv61_ioremap((o), (s), 2)
#define iounmap(a) ciuki_nv61_iounmap(a)
#define ioread8(a) ciuki_nv61_ioread8(a)
#define ioread16(a) ciuki_nv61_ioread16(a)
#define ioread32(a) ciuki_nv61_ioread32(a)
#define iowrite8(v, a) ciuki_nv61_iowrite8((v), (a))
#define iowrite16(v, a) ciuki_nv61_iowrite16((v), (a))
#define iowrite32(v, a) ciuki_nv61_iowrite32((v), (a))
#define ioread16be(a) swab16(ciuki_nv61_ioread16(a))
#define ioread32be(a) swab32(ciuki_nv61_ioread32(a))
#define iowrite16be(v, a) ciuki_nv61_iowrite16(swab16(v), (a))
#define iowrite32be(v, a) ciuki_nv61_iowrite32(swab32(v), (a))
#define readb(a) ciuki_nv61_ioread8(a)
#define readw(a) ciuki_nv61_ioread16(a)
#define readl(a) ciuki_nv61_ioread32(a)
#define writeb(v, a) ciuki_nv61_iowrite8((v), (a))
#define writew(v, a) ciuki_nv61_iowrite16((v), (a))
#define writel(v, a) ciuki_nv61_iowrite32((v), (a))
#define readb_relaxed readb
#define readw_relaxed readw
#define readl_relaxed readl
#define writeb_relaxed writeb
#define writew_relaxed writew
#define writel_relaxed writel
#define memcpy_fromio(d, s, n) ciuki_nv61_memcpy_fromio((d), (s), (n))
#define memcpy_toio(d, s, n) ciuki_nv61_memcpy_toio((d), (s), (n))
#define memset_io(d, c, n) ciuki_nv61_memset_io((d), (c), (n))
/* VGA I/O ports (nvkm_rdport/wrport for VGA CRTC/sequencer state). */
u8 ciuki_nv61_inb(unsigned long port);
void ciuki_nv61_outb(u8 v, unsigned long port);
#undef inb
#undef outb
#define inb(p) ciuki_nv61_inb(p)
#define outb(v, p) ciuki_nv61_outb((v), (p))

/* ---- linux/pci.h: the owner's PCI function -------------------------------- */
#ifndef PCI_ANY_ID
#define PCI_ANY_ID (~0)
#endif
#define PCI_SLOT(devfn) (((devfn) >> 3) & 0x1f)
#define PCI_FUNC(devfn) ((devfn) & 0x07)
#define PCI_DEVFN(slot, func) ((((slot) & 0x1f) << 3) | ((func) & 0x07))
#define PCI_VENDOR_ID_NVIDIA 0x10de
#define PCI_VENDOR_ID_NVIDIA_SGS 0x12d2
/* include/linux/pci_ids.h: the AGP bridge vendors of nvkm/subdev/pci/agp.c's
 * quirk table, and include/uapi/linux/pci_regs.h AGP command bits. */
#define PCI_VENDOR_ID_SI 0x1039
#define PCI_VENDOR_ID_VIA 0x1106
#define PCI_VENDOR_ID_INTEL 0x8086
#define PCI_VENDOR_ID_AMD 0x1022
#define PCI_AGP_COMMAND 8
#define PCI_AGP_COMMAND_RQ_MASK 0xff000000
#define PCI_AGP_COMMAND_SBA 0x0200
#define PCI_AGP_COMMAND_AGP 0x0100
#define PCI_AGP_COMMAND_64BIT 0x0020
#define PCI_AGP_COMMAND_FW 0x0010
#define PCI_AGP_COMMAND_RATE4 0x0004
#define PCI_AGP_COMMAND_RATE2 0x0002
#define PCI_AGP_COMMAND_RATE1 0x0001
#define PCI_BASE_CLASS_DISPLAY 0x03
#define PCI_CLASS_DISPLAY_VGA 0x0300
#define PCI_CLASS_DISPLAY_3D 0x0302
#define PCI_CAP_ID_AGP 0x02
#define PCI_CAP_ID_EXP 0x10
#define PCI_CAP_ID_MSI 0x05
#define PCI_COMMAND 0x04
#define PCI_COMMAND_IO 0x1
#define PCI_COMMAND_MEMORY 0x2
#define PCI_COMMAND_MASTER 0x4
#define PCI_EXP_LNKCAP 12
#define PCI_EXP_LNKCAP_SLS 0x0000000f
#define PCI_EXP_LNKCTL2 48
#define PCI_EXP_LNKSTA 18
#define PCI_EXP_LNKSTA_CLS 0x000f
#define PCI_EXP_LNKCAP2 44
#define PCI_EXP_LNKCAP2_SLS_2_5GB 0x00000002
#define PCI_EXP_LNKCAP2_SLS_5_0GB 0x00000004
#define PCI_EXP_LNKCAP2_SLS_8_0GB 0x00000008
#define PCI_D0 0
#define PCI_D3hot 3
#define PCI_D3cold 4
typedef int pci_power_t;
/* Round 7 (fx-gpuplat round 5, doc 14.3 and 14.12): struct resource, the
 * IORESOURCE_* flags, struct pci_bus, struct pci_dev, to_pci_dev and the
 * pci_resource_* accessors are the layer's PCI function vocabulary
 * (ciuki_linuxdrm.h); this header keeps only what nouveau needs beyond it.
 * The layer's struct pci_bus carries max_bus_speed (nvkm/subdev/pci/pcie.c:137
 * reads it) with Linux's whole enum pci_bus_speed: the text fx-gpuplat round
 * 6 put on the integration (8adc8d4e2), adopted verbatim (this lane's
 * amendment request 16, gpu-platform-complete.md section 21). */
struct pci_device_id {
    u32 vendor, device, subvendor, subdevice, class, class_mask;
    kernel_ulong_t driver_data;
};
#define PCI_DEVICE(vend, dev) .vendor = (vend), .device = (dev), .subvendor = PCI_ANY_ID, .subdevice = PCI_ANY_ID
#define PCI_DEVICE_CLASS(dev_class, dev_class_mask) .class = (dev_class), .class_mask = (dev_class_mask), \
    .vendor = PCI_ANY_ID, .device = PCI_ANY_ID, .subvendor = PCI_ANY_ID, .subdevice = PCI_ANY_ID
struct pci_driver {
    const char *name;
    const struct pci_device_id *id_table;
    int (*probe)(struct pci_dev *, const struct pci_device_id *);
    void (*remove)(struct pci_dev *);
    struct { const struct dev_pm_ops *pm; } driver;
};
#undef dev_is_pci
/* The module's only devices are the owner's function (struct pci_dev) and
 * its I2C adapters; ciuki_nv61_is_pci tells them apart. */
bool ciuki_nv61_is_pci(const struct device *);
#define dev_is_pci(d) ciuki_nv61_is_pci(d)
static inline int pci_domain_nr(const struct pci_bus *b) { (void)b; return 0; }
/* include/linux/pci.h pci_is_pcie (!!pci_pcie_cap): the owner's capability
 * walk (struct nv61_config pcie) answers for the owner's function. */
bool ciuki_nv61_pci_is_pcie(const struct pci_dev *p);
#define pci_is_pcie(p) ciuki_nv61_pci_is_pcie(p)
int ciuki_nv61_pci_read_config(const struct pci_dev *p, int where, u32 *val, int bytes);
int ciuki_nv61_pci_write_config(const struct pci_dev *p, int where, u32 val, int bytes);
static inline int pci_read_config_byte(const struct pci_dev *p, int w, u8 *v) { u32 x = 0; int r = ciuki_nv61_pci_read_config(p, w, &x, 1); *v = (u8)x; return r; }
static inline int pci_read_config_word(const struct pci_dev *p, int w, u16 *v) { u32 x = 0; int r = ciuki_nv61_pci_read_config(p, w, &x, 2); *v = (u16)x; return r; }
static inline int pci_read_config_dword(const struct pci_dev *p, int w, u32 *v) { return ciuki_nv61_pci_read_config(p, w, v, 4); }
static inline int pci_write_config_byte(const struct pci_dev *p, int w, u8 v) { return ciuki_nv61_pci_write_config(p, w, v, 1); }
static inline int pci_write_config_word(const struct pci_dev *p, int w, u16 v) { return ciuki_nv61_pci_write_config(p, w, v, 2); }
static inline int pci_write_config_dword(const struct pci_dev *p, int w, u32 v) { return ciuki_nv61_pci_write_config(p, w, v, 4); }
int ciuki_nv61_pci_find_capability(struct pci_dev *p, int cap);
#define pci_find_capability(p, c) ciuki_nv61_pci_find_capability((p), (c))
/* The owner enabled memory decoding before handing the function over;
 * bus mastering is the owner's decision (struct nv61_io bus_master). */
int ciuki_nv61_pci_enable_device(struct pci_dev *p);
void ciuki_nv61_pci_disable_device(struct pci_dev *p);
void ciuki_nv61_pci_set_master(struct pci_dev *p);
#define pci_enable_device(p) ciuki_nv61_pci_enable_device(p)
#define pci_disable_device(p) ciuki_nv61_pci_disable_device(p)
#define pci_set_master(p) ciuki_nv61_pci_set_master(p)
int pcie_capability_read_word(struct pci_dev *, int, u16 *);
int pcie_capability_read_dword(struct pci_dev *, int, u32 *);
int pcie_capability_write_word(struct pci_dev *, int, u16);
static inline int pci_enable_msi(struct pci_dev *p) { (void)p; return -ENOSYS; }
static inline void pci_disable_msi(struct pci_dev *p) { (void)p; }
static inline struct pci_dev *pci_upstream_bridge(struct pci_dev *p) { (void)p; return NULL; }
static inline void *pci_get_drvdata(struct pci_dev *p) { return p->dev.driver_data; }
static inline void pci_set_drvdata(struct pci_dev *p, void *d) { p->dev.driver_data = d; }
int pci_bus_read_config_dword(struct pci_bus *, unsigned int, int, u32 *);
struct pci_dev *pci_get_domain_bus_and_slot(int, unsigned int, unsigned int);
void pci_dev_put(struct pci_dev *);
/* Native conventional PCI PM. No successful state-changing placeholder. */
void ciuki_nv61_pm_call(const char *what);
int pci_save_state(struct pci_dev *);
void pci_restore_state(struct pci_dev *);
int pci_set_power_state(struct pci_dev *, pci_power_t);
static inline void pci_ignore_hotplug(struct pci_dev *p) { (void)p; }
static inline bool pci_is_thunderbolt_attached(struct pci_dev *p) { (void)p; return false; }
/* drivers/pci/pci-driver.c: the driver is recorded; the owner's function is
 * the only one it can be probed for (device.c). */
int ciuki_nv61_pci_register_driver(struct pci_driver *d);
void ciuki_nv61_pci_unregister_driver(struct pci_driver *d);
#define pci_register_driver(d) ciuki_nv61_pci_register_driver(d)
#define pci_unregister_driver(d) ciuki_nv61_pci_unregister_driver(d)
/* drivers/pci/rom.c, over the owner's copy of the expansion ROM (struct
 * nv61_io rom); the mapping is a read-only cookie window. */
int ciuki_nv61_pci_enable_rom(struct pci_dev *p);
void ciuki_nv61_pci_disable_rom(struct pci_dev *p);
void __iomem *ciuki_nv61_pci_map_rom(struct pci_dev *p, size_t *size);
void ciuki_nv61_pci_unmap_rom(struct pci_dev *p, void __iomem *rom);
#define pci_enable_rom(p) ciuki_nv61_pci_enable_rom(p)
#define pci_disable_rom(p) ciuki_nv61_pci_disable_rom(p)
#define pci_map_rom(p, s) ciuki_nv61_pci_map_rom((p), (s))
#define pci_unmap_rom(p, r) ciuki_nv61_pci_unmap_rom((p), (r))

/* ---- registration the owner replaces (lead decision 7) -------------------- */
/* linux/pm_runtime.h: the device is always active (no runtime D3). Every
 * call is a recorded no-op returning what Linux returns for an active
 * device with runtime PM disabled. */
#define RPM_ACTIVE 0
static inline int pm_runtime_get_sync(struct device *d) { (void)d; ciuki_nv61_pm_call("pm_runtime_get_sync"); return 1; }
static inline int pm_runtime_resume_and_get(struct device *d) { (void)d; return 0; }
static inline int pm_runtime_get_if_in_use(struct device *d) { (void)d; return 1; }
static inline int pm_runtime_get_noresume(struct device *d) { (void)d; return 0; }
static inline int pm_runtime_put(struct device *d) { (void)d; return 0; }
static inline int pm_runtime_put_sync(struct device *d) { (void)d; return 0; }
static inline int pm_runtime_put_noidle(struct device *d) { (void)d; return 0; }
static inline int pm_runtime_put_autosuspend(struct device *d) { (void)d; return 0; }
static inline void pm_runtime_mark_last_busy(struct device *d) { (void)d; }
static inline void pm_runtime_use_autosuspend(struct device *d) { (void)d; }
static inline void pm_runtime_dont_use_autosuspend(struct device *d) { (void)d; }
static inline void pm_runtime_set_autosuspend_delay(struct device *d, int ms) { (void)d; (void)ms; }
static inline int pm_runtime_set_active(struct device *d) { (void)d; return 0; }
static inline void pm_runtime_allow(struct device *d) { (void)d; ciuki_nv61_pm_call("pm_runtime_allow"); }
static inline void pm_runtime_forbid(struct device *d) { (void)d; }
static inline void pm_runtime_enable(struct device *d) { (void)d; }
static inline void pm_runtime_disable(struct device *d) { (void)d; }
static inline bool pm_runtime_active(struct device *d) { (void)d; return true; }
static inline bool pm_runtime_suspended(struct device *d) { (void)d; return false; }
static inline int pm_runtime_idle(struct device *d) { (void)d; return -EAGAIN; }
static inline int pm_runtime_autosuspend(struct device *d) { (void)d; return -EAGAIN; }
struct dev_pm_ops {
    int (*suspend)(struct device *); int (*resume)(struct device *); int (*freeze)(struct device *);
    int (*thaw)(struct device *); int (*poweroff)(struct device *); int (*restore)(struct device *);
    int (*runtime_suspend)(struct device *); int (*runtime_resume)(struct device *); int (*runtime_idle)(struct device *);
};
struct dev_pm_domain { struct dev_pm_ops ops; };
static inline void device_link_del(void *l) { (void)l; }
/* include/linux/vga_switcheroo.h: no hybrid graphics on the baseline
 * (CONFIG_VGA_SWITCHEROO off). fx-nvops final round: the module includes
 * Linux v6.1.100's own header (third_party/linux-drm-6.1.100, vendored
 * byte-identical by the shared layer), whose !CONFIG_VGA_SWITCHEROO inline
 * functions replace the hand-written answers kept here before: the
 * display units' DDC switching (nouveau_connector.c:435-447, 583-585) sees
 * no handler flag and a refused DDC lock, nouveau_vga.c registers no
 * client, and vga_switcheroo_process_delayed_switch returns 0 as upstream
 * does (the earlier local answer was -EINVAL; nouveau_vga_lastclose
 * ignores it). */
#include <linux/vga_switcheroo.h>
/* include/linux/platform_device.h: the module binds only to PCI. */
struct platform_device { int id; struct device dev; };
#define to_platform_device(d) container_of((d), struct platform_device, dev)
static inline void platform_set_drvdata(struct platform_device *p, void *d) { p->dev.driver_data = d; }
static inline void *platform_get_drvdata(struct platform_device *p) { return p->dev.driver_data; }

/* ---- linux/dmi.h (gpio/base.c quirk table) --------------------------------
 * include/linux/mod_devicetable.h records. The port sees no SMBIOS table:
 * dmi_check_system matches nothing (the only table, gpio_reset_ids, names
 * an Apple MacBookPro10,1, outside the hardware baseline). */
enum dmi_field { DMI_NONE, DMI_BIOS_VENDOR, DMI_BIOS_VERSION, DMI_BIOS_DATE, DMI_BIOS_RELEASE,
                 DMI_EC_FIRMWARE_RELEASE, DMI_SYS_VENDOR, DMI_PRODUCT_NAME, DMI_PRODUCT_VERSION,
                 DMI_PRODUCT_SERIAL, DMI_PRODUCT_UUID, DMI_PRODUCT_SKU, DMI_PRODUCT_FAMILY, DMI_BOARD_VENDOR,
                 DMI_BOARD_NAME, DMI_BOARD_VERSION, DMI_BOARD_SERIAL, DMI_BOARD_ASSET_TAG };
struct dmi_strmatch { unsigned char slot:7; unsigned char exact_match:1; char substr[79]; };
struct dmi_system_id {
    int (*callback)(const struct dmi_system_id *);
    const char *ident;
    struct dmi_strmatch matches[4];
    void *driver_data;
};
#define DMI_MATCH(a, b) { .slot = a, .substr = b }
static inline int dmi_check_system(const struct dmi_system_id *list) { (void)list; return 0; }
/* ---- acpi (bios/shadowacpi.c without CONFIG_ACPI) ------------------------- */
typedef void *acpi_handle;
struct acpi_device;
/* The original connector selects CONFIG_ACPI_BUTTON for its lid test.
 * CONFIG_ACPI stays common to all units, preserving nouveau_drm layout.
 * The kernel owns AML and the cached LCD/lid facts. */
int ciuki_nv61_acpi_lid_open(void);
static inline int acpi_lid_open(void) { return ciuki_nv61_acpi_lid_open(); }
/* ---- lib/string_helpers.c (dispnv04/tvnv17.c:653 TV norm option) --------- */
int match_string(const char *const *array, size_t n, const char *string);
/* ---- linux/reboot.h (therm/temp.c critical temperature) ------------------- */
void ciuki_nv61_orderly_poweroff(bool force);
#define orderly_poweroff(f) ciuki_nv61_orderly_poweroff(f)
/* ---- linux/kmod.h: CiukiOS loads no kernel modules ------------------------ */
#define request_module(...) (-ENOENT)
#define request_module_nowait(...) (-ENOENT)
/* ---- linux/power_supply.h -------------------------------------------------- */
int ciuki_nv61_system_supplied(void);
#define power_supply_is_system_supplied ciuki_nv61_system_supplied

/* ---- linux/i2c.h, linux/i2c-algo-bit.h ------------------------------------
 * Round 7: the I2C core is the layer's (fx-gpuplat round 4, ciuki_linuxdrm.h
 * and linuxdrm/kms.c: i2c_add_adapter, i2c_del_adapter, i2c_transfer as
 * drivers/i2c/i2c-core-base.c, no client drivers: i2c_new_client_device
 * answers ERR_PTR(-ENODEV), so therm/ic.c keeps nvkm's internal sensor as
 * before), and so is drivers/i2c/algos/i2c-algo-bit.c (compiled once in the
 * layer, its header the vendored include/linux/i2c-algo-bit.h). The module's
 * own copies are gone. nvkm/subdev/therm/ic.c:76 reads
 * to_i2c_driver(...)->detect: the layer's struct i2c_driver carries Linux's
 * detect member since this lane's amendment request 17 (doc section 21). */
struct clk;
struct regulator;
struct reset_control;
struct iommu_domain;
struct agp_bridge_data;
#endif
