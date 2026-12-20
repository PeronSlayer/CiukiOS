/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 1-4: platform services of the Linux v6.1.100 radeon KMS
 * port that are specific to the radeon owner. Glue only: no radeon logic.
 * The device identity comes from the upstream drm_pciids.h table itself.
 *
 * Round 3 moved allocation, locks, waits, time, timers, work items, RCU,
 * wake-ups and user copies onto the shared Linux DRM layer
 * (src/kernel/drivers/video/linuxdrm). Round 4 moves the rest: TTM, the
 * page/DMA service, the AGP seam, request_irq (interrupt or polled) and
 * request_firmware are the layer's (gpu-platform-complete.md 12), served by
 * the kernel's struct linuxdrm_platform the owner passes in
 * (radeon_kms_platform.services; radeon_kms_bind initialises the layer with
 * it once per boot). What stays here (include/ciuki_radeon_kms_ldrm.h): the
 * owner's PCI function and configuration space, every access to its lent
 * register BAR through the owner's checked accessors, the expansion ROM,
 * the AGP host bridge identity radeon_agp.c reads, the caller's memory for
 * radeon_kms_ioctl and the fault report. */
#include "include/ciuki_radeon_kms_ldrm.h"
#include "radeon_family.h"
#include <drm/drm_pciids.h>
#include "linuxdrm.h"
#include "ciuki_radeon_kms.h"
#include "include/ciuki_radeon_kms_pm.h"   /* final round: device files, kstrtox */
#include "include/linux/sysfs.h"           /* final round: sysfs_emit */

static struct radeon_kms_platform platform;
static bool bound;
static struct radeon_kms_counters counters;
/* The layer's services, installed by the first bind (linuxdrm_init copies
 * them): one kernel platform per boot (one display owner). */
static const struct linuxdrm_platform *layer_services;

/* ---- binding -------------------------------------------------------------- */
int radeon_kms_bind(const struct radeon_kms_platform *p)
{
    if (bound) return -EBUSY;
    if (!p || !p->services || !p->read || !p->write || !p->fault || !p->register_bytes || !p->register_window)
        return -EINVAL;
    if (layer_services && p->services != layer_services) return -EBUSY;
    platform = *p;
    memset(&counters, 0, sizeof(counters));
    bound = true;
    if (!layer_services) {
        int r = linuxdrm_init(p->services);
        /* Round 5: in the kernel the layer has one platform per boot,
         * installed by linuxdrm_kernel_init (linuxdrm/kernel.c, idempotent,
         * shared by every whole module: fx-svga's vmwgfx owner, radeon2d's
         * kms_owner.c): already initialised is not a refusal. */
        if (r == -EBUSY) r = 0;
        if (r) {
            bound = false;
            memset(&platform, 0, sizeof(platform));
            return r;
        }
        layer_services = p->services;
    }
    return 0;
}

int radeon_kms_unbind(void)
{
    if (!bound) return 0;
    if (linuxdrm_bound()) return -EBUSY;
    bound = false;
    memset(&platform, 0, sizeof(platform));
    return 0;
}

void radeon_kms_counters(struct radeon_kms_counters *out) { *out = counters; }

void ciuki_radeon_kms_fault(const char *what, const char *file, int line_no);
void ciuki_radeon_kms_fault(const char *what, const char *file, int line_no)
{
    counters.faults++;
    if (bound) platform.fault(platform.ctx, what, file, line_no);
}

/* ---- registers: the lent BAR (the layer's ioremap of BAR2 returns the
 * owner's window, radeon_kms_load passes it as owner.bar_map[2]) --------- */
/* 1: inside the lent BAR (*reg set); 0: another kernel mapping; -1: a
 * misaligned or overlapping access to the BAR (fault). */
static int reg_of(const volatile void *addr, unsigned bytes, u32 *reg)
{
    uintptr_t a = (uintptr_t)addr, b = (uintptr_t)platform.register_window;
    if (!bound) return -1;
    if (a + bytes <= b || a >= b + platform.register_bytes) return 0;
    if (a < b || a - b > platform.register_bytes - bytes || ((a - b) & (bytes - 1))) {
        ciuki_radeon_kms_fault("mmio_outside_bar", __FILE__, __LINE__);
        return -1;
    }
    *reg = (u32)(a - b);
    return 1;
}

u32 ciuki_radeon_kms_readl(const volatile void __iomem *addr)
{
    u32 reg;
    int k = reg_of(addr, 4, &reg);
    if (k < 0) return 0xffffffffu;
    if (!k) return *(const volatile u32 *)addr;
    counters.reads++;
    return platform.read(platform.ctx, reg);
}

void ciuki_radeon_kms_writel(u32 value, volatile void __iomem *addr)
{
    u32 reg;
    int k = reg_of(addr, 4, &reg);
    if (k < 0) return;
    if (!k) { *(volatile u32 *)addr = value; return; }
    counters.writes++;
    platform.write(platform.ctx, reg, value);
}

u8 ciuki_radeon_kms_readb(const volatile void __iomem *addr)
{
    u32 reg;
    int k = reg_of(addr, 1, &reg);
    if (k < 0) return 0xff;
    if (!k) return *(const volatile u8 *)addr;
    if (!platform.read8) { ciuki_radeon_kms_fault("read8_unavailable", __FILE__, __LINE__); return 0xff; }
    counters.reads++;
    return platform.read8(platform.ctx, reg);
}

void ciuki_radeon_kms_writeb(u8 value, volatile void __iomem *addr)
{
    u32 reg;
    int k = reg_of(addr, 1, &reg);
    if (k < 0) return;
    if (!k) { *(volatile u8 *)addr = value; return; }
    if (!platform.write8) { ciuki_radeon_kms_fault("write8_unavailable", __FILE__, __LINE__); return; }
    counters.writes++;
    platform.write8(platform.ctx, reg, value);
}

/* Register access for the glue itself (device.c's BIOS scratch save and
 * restore), through the owner's accessors like every other access. */
u32 ciuki_radeon_kms_reg_read(u32 reg);
u32 ciuki_radeon_kms_reg_read(u32 reg)
{
    if (!bound || reg > platform.register_bytes - 4) return 0xffffffffu;
    counters.reads++;
    return platform.read(platform.ctx, reg);
}
void ciuki_radeon_kms_reg_write(u32 reg, u32 value);
void ciuki_radeon_kms_reg_write(u32 reg, u32 value)
{
    if (!bound || reg > platform.register_bytes - 4) return;
    counters.writes++;
    platform.write(platform.ctx, reg, value);
}

/* ---- the caller's memory for radeon_kms_ioctl (device.c) ------------------
 * Round 5: the layer's struct linuxdrm_user carries 64-bit user addresses
 * (fx-svga round 4, lead decision N-S1: upstream's __u64 user pointers; a
 * CiukiOS client's 32-bit address is zero-extended). */
int ciuki_radeon_kms_user_read(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes);
int ciuki_radeon_kms_user_read(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes)
{
    (void)ctx;
    if (!bound || !platform.copy_from_user) return -EFAULT;
    return (platform.copy_from_user)(platform.ctx, dst, address, bytes) ? -EFAULT : 0;
}
int ciuki_radeon_kms_user_write(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes);
int ciuki_radeon_kms_user_write(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes)
{
    (void)ctx;
    if (!bound || !platform.copy_to_user) return -EFAULT;
    return (platform.copy_to_user)(platform.ctx, address, src, bytes) ? -EFAULT : 0;
}

/* ---- PCI configuration space of the owner's function ---------------------- */
static int config(int write, int where, unsigned bytes, u32 *value)
{
    if (!bound || !platform.config || where < 0 || where > 255 || (where & (int)(bytes - 1))) return -EINVAL;
    return platform.config(platform.ctx, write, (unsigned)where, bytes, value);
}
int pci_read_config_byte(const struct pci_dev *p, int where, u8 *v)
{ (void)p; u32 x = 0xff; int e = config(0, where, 1, &x); *v = (u8)x; return e; }
int pci_read_config_word(const struct pci_dev *p, int where, u16 *v)
{ (void)p; u32 x = 0xffff; int e = config(0, where, 2, &x); *v = (u16)x; return e; }
int pci_read_config_dword(const struct pci_dev *p, int where, u32 *v)
{ (void)p; *v = 0xffffffffu; return config(0, where, 4, v); }
int pci_write_config_byte(const struct pci_dev *p, int where, u8 v) { (void)p; u32 x = v; return config(1, where, 1, &x); }
int pci_write_config_word(const struct pci_dev *p, int where, u16 v) { (void)p; u32 x = v; return config(1, where, 2, &x); }
int pci_write_config_dword(const struct pci_dev *p, int where, u32 v) { (void)p; return config(1, where, 4, &v); }

/* drivers/pci/pci.c __pci_set_master: bit 2 (bus master) of config word 0x04. */
static void set_master(struct pci_dev *p, bool on)
{
    u16 cmd;
    if (pci_read_config_word(p, 0x04, &cmd)) { ciuki_radeon_kms_fault("pci_config", __FILE__, __LINE__); return; }
    u16 next = on ? (u16)(cmd | 0x4) : (u16)(cmd & ~0x4);
    if (next != cmd && pci_write_config_word(p, 0x04, next)) ciuki_radeon_kms_fault("pci_config", __FILE__, __LINE__);
}
void pci_set_master(struct pci_dev *p) { set_master(p, true); }
void pci_clear_master(struct pci_dev *p) { set_master(p, false); }

/* drivers/pci/pci.c __pci_find_next_cap_ttl, bounded at 48 entries. */
int pci_find_capability(struct pci_dev *p, int cap)
{
    u16 status;
    u8 pos;
    if (pci_read_config_word(p, 0x06, &status) || !(status & 0x10)) return 0;
    if (pci_read_config_byte(p, 0x34, &pos)) return 0;
    for (unsigned ttl = 0; ttl < 48 && pos >= 0x40; ttl++) {
        u8 id, next;
        pos &= ~3;
        if (pci_read_config_byte(p, pos, &id) || id == 0xff) return 0;
        if (id == cap) return pos;
        if (pci_read_config_byte(p, pos + 1, &next)) return 0;
        pos = next;
    }
    return 0;
}

/* The owner enabled the function and keeps it powered; the module never
 * changes its power state, saves or restores it (suspend is not admitted). */
int pci_enable_device(struct pci_dev *p) { (void)p; return 0; }
void pci_disable_device(struct pci_dev *p) { (void)p; pr_warn("radeon-kms: pci_disable_device refused\n"); }
int pci_set_power_state(struct pci_dev *p, pci_power_t s) { (void)p; (void)s; return -EOPNOTSUPP; }
int pci_save_state(struct pci_dev *p) { (void)p; return 0; }
void pci_restore_state(struct pci_dev *p) { (void)p; }
/* The I/O BAR is not lent (radeon_device_init continues without rio_mem). */
void __iomem *pci_iomap(struct pci_dev *p, int bar, unsigned long max) { (void)p; (void)bar; (void)max; return NULL; }
void pci_iounmap(struct pci_dev *p, void __iomem *a) { (void)p; (void)a; }
int pci_enable_msi(struct pci_dev *p) { (void)p; return -EINVAL; /* R300/R4xx have no MSI capability in use */ }
void pci_disable_msi(struct pci_dev *p) { (void)p; }

/* ---- the expansion ROM (pci_map_rom) ------------------------------------------ */
void __iomem *pci_map_rom(struct pci_dev *pdev, size_t *size)
{
    const unsigned char *data = NULL;
    size_t bytes = 0;
    (void)pdev;
    *size = 0;
    if (!bound || !platform.rom || platform.rom(platform.ctx, &data, &bytes) || !data) return NULL;
    *size = bytes;
    return (void __iomem *)(uintptr_t)data;
}

void pci_unmap_rom(struct pci_dev *pdev, void __iomem *rom)
{
    (void)pdev;
    if (bound && rom && platform.rom_release) platform.rom_release(platform.ctx, (const unsigned char *)(uintptr_t)rom, 0);
}

/* ---- hooks of device.c: the VRAM heap, the aperture, PRESENT --------------- */
void ciuki_radeon_kms_platform_heap(u64 *first, u64 *end);
void ciuki_radeon_kms_platform_heap(u64 *first, u64 *end)
{
    *first = bound ? platform.vram_heap_first : 0;
    *end = bound ? platform.vram_heap_end : 0;
}

void *ciuki_radeon_kms_platform_windows(u64 *aperture_base, u64 *aperture_bytes, void **register_window,
                                        u64 *register_base);
void *ciuki_radeon_kms_platform_windows(u64 *aperture_base, u64 *aperture_bytes, void **register_window,
                                        u64 *register_base)
{
    *aperture_base = bound ? platform.aperture_base : 0;
    *aperture_bytes = bound ? platform.aperture_bytes : 0;
    *register_window = bound ? platform.register_window : NULL;
    *register_base = bound ? platform.register_base : 0;
    return bound ? platform.aperture_window : NULL;
}

/* Round 7: the owner's on-demand aperture mappings (radeon_kms_platform
 * io_map/io_unmap) for the layer's ioremap (device.c, linuxdrm_owner). */
void *ciuki_radeon_kms_platform_io_map(unsigned int offset, unsigned int bytes, int caching);
void *ciuki_radeon_kms_platform_io_map(unsigned int offset, unsigned int bytes, int caching)
{
    return bound && platform.io_map ? platform.io_map(platform.ctx, offset, bytes, caching) : NULL;
}
void ciuki_radeon_kms_platform_io_unmap(void *address, unsigned int bytes);
void ciuki_radeon_kms_platform_io_unmap(void *address, unsigned int bytes)
{
    if (bound && platform.io_unmap) platform.io_unmap(platform.ctx, address, bytes);
}
void ciuki_radeon_kms_platform_scanout(unsigned int *width, unsigned int *height, unsigned int *pitch,
                                       unsigned int *cpp);
void ciuki_radeon_kms_platform_scanout(unsigned int *width, unsigned int *height, unsigned int *pitch,
                                       unsigned int *cpp)
{
    *width = bound ? platform.scanout_width : 0;
    *height = bound ? platform.scanout_height : 0;
    *pitch = bound ? platform.scanout_pitch : 0;
    *cpp = bound ? platform.scanout_cpp : 0;
}
int ciuki_radeon_kms_platform_has_io(void);
int ciuki_radeon_kms_platform_has_io(void) { return bound && platform.io_map && platform.io_unmap; }

int ciuki_radeon_kms_platform_io_query(const void *address, unsigned int bytes,
                                      unsigned long long *physical, int *applied);
int ciuki_radeon_kms_platform_io_query(const void *address, unsigned int bytes,
                                      unsigned long long *physical, int *applied)
{
    return bound && platform.io_query ? platform.io_query(platform.ctx, address, bytes, physical, applied)
                                     : -EOPNOTSUPP;
}

int ciuki_radeon_kms_platform_present(void *client, const struct radeon_kms_image *image);
int ciuki_radeon_kms_platform_present(void *client, const struct radeon_kms_image *image)
{
    if (!bound || !platform.present) return -EOPNOTSUPP;
    return platform.present(platform.ctx, client, image);
}

/* Round 5: the owner's engine section around a CS (radeon_kms_platform.engine);
 * 0 without the hook. */
int ciuki_radeon_kms_platform_engine(int begin);
int ciuki_radeon_kms_platform_engine(int begin)
{
    return bound && platform.engine ? platform.engine(platform.ctx, begin) : 0;
}

const struct linuxdrm_platform *ciuki_radeon_kms_services(void);
const struct linuxdrm_platform *ciuki_radeon_kms_services(void) { return bound ? platform.services : NULL; }

/* radeon_agp.c's agp_copy_info and lib/list_sort.c are the layer's since
 * gpuplat rounds 4-5 (agp_kern_info.device is the seam's host bridge, D17;
 * list_sort is upstream's merge sort, stable as the insertion sort this
 * glue carried): their round-4 stand-ins are gone (round 6). */

/* ---- identity: the Linux v6.1.100 table, filtered to the frozen families --- */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-field-initializers" /* the table's {0, 0, 0} terminator */
static const struct pci_device_id ids[] = { radeon_PCI_IDS };
#pragma clang diagnostic pop

/* r100.c r100_cp_init_microcode (lines 1012-1040): the file per family. */
const char *radeon_kms_firmware_name(unsigned int family)
{
    switch (family) {
    case CHIP_R100: case CHIP_RV100: case CHIP_RV200: case CHIP_RS100: case CHIP_RS200:
        return "radeon/R100_cp.bin";
    case CHIP_R200: case CHIP_RV250: case CHIP_RV280: case CHIP_RS300:
        return "radeon/R200_cp.bin";
    case CHIP_R300: case CHIP_R350: case CHIP_RV350: case CHIP_RV380: return "radeon/R300_cp.bin";
    case CHIP_R420: case CHIP_R423: case CHIP_RV410: return "radeon/R420_cp.bin";
    default: return NULL;
    }
}

unsigned int radeon_kms_renderer(unsigned int vendor, unsigned int device)
{
    unsigned int family = 0, flags = 0;
    if (radeon_kms_identify(vendor, device, &family, &flags)) return 0;
    return family < CHIP_R300 ? RADEON_KMS_CLASSIC_FAMILY : RADEON_KMS_R300_FAMILY;
}

_Static_assert(RADEON_KMS_FLAG_IGP == RADEON_IS_IGP, "ciuki_radeon_kms.h mirrors radeon_family.h");
int radeon_kms_identify(unsigned int vendor, unsigned int device, unsigned int *family, unsigned int *flags)
{
    for (unsigned i = 0; i < ARRAY_SIZE(ids) && ids[i].vendor; i++) {
        if (ids[i].vendor != vendor || ids[i].device != device) continue;
        unsigned f = (unsigned)(ids[i].driver_data & RADEON_FAMILY_MASK);
        /* fx-radeonops round after the final round (lead decision
         * 2026-12-19, row 4): the RS100/RS200/RS300 IGPs (Radeon IGP
         * 320/340/345/7000/9000/9100) run as Linux radeon runs them: VRAM
         * is the system RAM range NB_TOM names (r100.c r100_vram_init_sizes,
         * r100_mc_init), which device.c proves the platform never lends
         * before the bind (linuxdrm_stolen_memory), and the GART is the
         * host bridge's (ati-agp.c) or the PCI GART. RS400/RS480 (own
         * IGP GART) and R500+ stay outside the frozen families. */
        bool igp = ids[i].driver_data & RADEON_IS_IGP;
        if (f > CHIP_RV410 || f == CHIP_RS400 || f == CHIP_RS480 || (ids[i].driver_data & RADEON_IS_IGPGART) ||
            (igp && f != CHIP_RS100 && f != CHIP_RS200 && f != CHIP_RS300)) return -EOPNOTSUPP;
        *family = f;
        *flags = (unsigned)(ids[i].driver_data & RADEON_FLAGS_MASK);
        return 0;
    }
    return -EOPNOTSUPP;
}


/* Linux mm/gup.c get_user_pages: the CiukiOS memory core pins the whole
 * range and exposes real frames; release_pages/put_page end these pins. */
long get_user_pages(unsigned long start, unsigned long nr, unsigned int flags,
                    struct page **pages, struct vm_area_struct **vmas)
{
    if (vmas || nr > INT_MAX) return -EINVAL;
    return ldrm_pin_user_pages_fast(start, (int)nr, flags, pages);
}
void release_pages(struct page **pages, int nr)
{
    if (nr > 0) ldrm_unpin_user_pages(pages, (unsigned long)nr);
}
struct vm_area_struct *find_vma(struct mm_struct *mm, unsigned long addr)
{
    /* Radeon immediately checks vm_end against the entire BO. Return the
     * exact notifier interval only if the platform validates every byte
     * as ordinary anonymous process memory. */
    static struct vma_iterator vmi;
    if (!mm) return NULL;
    struct mmu_interval_notifier *s;
    unsigned long end = addr;
    list_for_each_entry(s, &mm->notifiers_ciuki, link_ciuki) {
        if (s->start > addr || s->last < addr || s->last == ULONG_MAX || s->last + 1 <= end) continue;
        struct vma_iterator candidate = { .mm = mm, .index = addr };
        if (ldrm_vma_find_plain(&candidate, s->last + 1)) { vmi = candidate; end = s->last + 1; }
    }
    if (end != addr) return &vmi.vma_ciuki;
    return NULL;
}
int sg_alloc_table_from_pages(struct sg_table *t, struct page **pages, unsigned int n,
                              unsigned int offset, unsigned long size, gfp_t mask)
{
    if (!n || offset >= PAGE_SIZE || !size || size > (u64)n * PAGE_SIZE - offset) return -EINVAL;
    t->sgl = kcalloc(n, sizeof(*t->sgl), mask);
    if (!t->sgl) return -ENOMEM;
    t->orig_nents = t->nents = n;
    for (unsigned int i = 0; i < n; i++) {
        struct scatterlist *sg = &t->sgl[i];
        sg->page_link = (unsigned long)pages[i] | (i + 1 == n ? 2ul : 0);
        sg->offset = offset;
        sg->length = min_t(unsigned long, size, PAGE_SIZE - offset);
        size -= sg->length;
        offset = 0;
    }
    return 0;
}
void sg_free_table(struct sg_table *t)
{
    kfree(t->sgl);
    t->sgl = NULL;
    t->nents = t->orig_nents = 0;
}
void __sg_page_iter_start(struct sg_page_iter *it, struct scatterlist *sg, unsigned int n, unsigned long off)
{
    *it = (struct sg_page_iter){ .sg = sg, .__nents = n, .sg_pgoffset = (unsigned int)off };
}
bool __sg_page_iter_next(struct sg_page_iter *it)
{
    if (it->__pg_advance && it->sg) { it->sg = sg_next(it->sg); it->__nents--; }
    while (it->sg && it->__nents && it->sg_pgoffset) {
        it->sg_pgoffset--;
        it->sg = sg_next(it->sg);
        it->__nents--;
    }
    it->__pg_advance = 1;
    return it->sg && it->__nents;
}
struct page *sg_page_iter_page(struct sg_page_iter *it) { return sg_page(it->sg); }

/* ---- device files (fx-radeonops final round) -------------------------------
 * drivers/base/core.c device_create_file/device_remove_file for the unit
 * build.py interposes them in (radeon_pm.c, UNIT_DEFINES). Linux makes a
 * sysfs file of the device's kobject (fs/sysfs/file.c sysfs_create_file;
 * kernfs refuses a second file of the same name in one directory with
 * -EEXIST) and removes it by name; the module keeps the (device,
 * attribute) pair, and device.c's radeon_kms_device_file serves it to the
 * native owner. radeon_pm_late_init creates at most four files
 * (power_dpm_state and power_dpm_force_performance_level on the DPM path,
 * power_profile and power_method), the table's size. */
#define RADEON_KMS_DEVICE_FILES 4
static struct {
    struct device *dev;
    const struct device_attribute *attr;
} device_files[RADEON_KMS_DEVICE_FILES];

int ciuki_radeon_kms_device_create_file(struct device *dev, const struct device_attribute *attr)
{
    unsigned int free_slot = RADEON_KMS_DEVICE_FILES;
    if (!dev) return 0;                             /* core.c: no device, no file */
    if (WARN_ON(!attr || !attr->attr.name)) return -EINVAL;   /* sysfs_create_file */
    WARN((attr->attr.mode & 0222) && !attr->store, "Attribute %s: write permission without 'store'\n",
         attr->attr.name);
    WARN((attr->attr.mode & 0444) && !attr->show, "Attribute %s: read permission without 'show'\n",
         attr->attr.name);
    for (unsigned int i = 0; i < RADEON_KMS_DEVICE_FILES; i++) {
        if (!device_files[i].dev) {
            if (free_slot == RADEON_KMS_DEVICE_FILES) free_slot = i;
            continue;
        }
        if (device_files[i].dev == dev && !strcmp(device_files[i].attr->attr.name, attr->attr.name))
            return -EEXIST;
    }
    if (free_slot == RADEON_KMS_DEVICE_FILES) return -ENOMEM;
    device_files[free_slot].dev = dev;
    device_files[free_slot].attr = attr;
    return 0;
}
void ciuki_radeon_kms_device_remove_file(struct device *dev, const struct device_attribute *attr)
{
    if (!dev || !attr || !attr->attr.name) return;
    for (unsigned int i = 0; i < RADEON_KMS_DEVICE_FILES; i++)
        if (device_files[i].dev == dev && !strcmp(device_files[i].attr->attr.name, attr->attr.name))
            device_files[i].dev = NULL, device_files[i].attr = NULL;
}
/* The file a unit created for the device, by name (NULL: none). */
const struct device_attribute *ciuki_radeon_kms_device_file_find(struct device *dev, const char *name)
{
    if (!dev || !name) return NULL;
    for (unsigned int i = 0; i < RADEON_KMS_DEVICE_FILES; i++)
        if (device_files[i].dev == dev && !strcmp(device_files[i].attr->attr.name, name))
            return device_files[i].attr;
    return NULL;
}
/* A load starts without files and an unload leaves none (a quarantined
 * device's unwind may skip radeon_pm_fini's removals). */
void ciuki_radeon_kms_device_files_reset(void) { memset(device_files, 0, sizeof(device_files)); }

/* fs/sysfs/file.c sysfs_emit: the show callback's text, formatted into its
 * PAGE_SIZE page; a buffer that is not the start of a page is refused with
 * the upstream warning and 0 bytes. */
int ciuki_radeon_kms_sysfs_emit(char *buf, const char *fmt, ...)
{
    va_list args;
    int len;
    if (WARN(!buf || offset_in_page(buf), "invalid sysfs_emit: buf:%p\n", buf)) return 0;
    va_start(args, fmt);
    len = vsnprintf(buf, PAGE_SIZE, fmt, args);     /* vscnprintf: what was written */
    va_end(args);
    if (len < 0) return 0;
    return len < (int)PAGE_SIZE ? len : (int)PAGE_SIZE - 1;
}

/* lib/kstrtox.c (v6.1.100): _parse_integer_fixup_radix, _parse_integer,
 * _kstrtoull, kstrtoull, kstrtoll, kstrtoint and kstrtouint (kstrtou32 in
 * include/linux/kstrtox.h), with their results: -EINVAL for no digits or
 * trailing text other than one newline, -ERANGE on overflow, *res written
 * only on success. */
static int radeon_kms_kstrtoull_body(const char *s, unsigned int base, unsigned long long *res)
{
    unsigned long long value = 0;
    unsigned int digits = 0;
    bool overflow = false;
    if (base == 0) {
        if (s[0] == '0') {
            char x = (char)(s[1] | 0x20);
            char d = s[2];
            bool hex = (d >= '0' && d <= '9') || ((d | 0x20) >= 'a' && (d | 0x20) <= 'f');
            base = x == 'x' && hex ? 16 : 8;
        } else {
            base = 10;
        }
    }
    if (base == 16 && s[0] == '0' && (s[1] | 0x20) == 'x') s += 2;
    for (;; s++, digits++) {
        unsigned int c = (unsigned char)*s, lc = c | 0x20, val;
        if (c >= '0' && c <= '9') val = c - '0';
        else if (lc >= 'a' && lc <= 'f') val = lc - 'a' + 10;
        else break;
        if (val >= base) break;
        if (value & (~0ull << 60))
            if (value > (ULLONG_MAX - val) / base) overflow = true;
        value = value * base + val;
    }
    if (overflow) return -ERANGE;
    if (!digits) return -EINVAL;
    if (*s == '\n') s++;
    if (*s) return -EINVAL;
    *res = value;
    return 0;
}
static int radeon_kms_kstrtoll(const char *s, unsigned int base, long long *res)
{
    unsigned long long tmp;
    int rv;
    if (s[0] == '-') {
        rv = radeon_kms_kstrtoull_body(s + 1, base, &tmp);
        if (rv < 0) return rv;
        if ((long long)(0ull - tmp) > 0) return -ERANGE;
        *res = (long long)(0ull - tmp);
    } else {
        rv = radeon_kms_kstrtoull_body(s[0] == '+' ? s + 1 : s, base, &tmp);
        if (rv < 0) return rv;
        if ((long long)tmp < 0) return -ERANGE;
        *res = (long long)tmp;
    }
    return 0;
}
int ciuki_radeon_kms_kstrtoint(const char *s, unsigned int base, int *res)
{
    long long tmp;
    int rv = radeon_kms_kstrtoll(s, base, &tmp);
    if (rv < 0) return rv;
    if (tmp != (int)tmp) return -ERANGE;
    *res = (int)tmp;
    return 0;
}
int ciuki_radeon_kms_kstrtou32(const char *s, unsigned int base, unsigned int *res)
{
    unsigned long long tmp;
    int rv = radeon_kms_kstrtoull_body(s[0] == '+' ? s + 1 : s, base, &tmp);
    if (rv < 0) return rv;
    if (tmp != (unsigned int)tmp) return -ERANGE;
    *res = (unsigned int)tmp;
    return 0;
}
