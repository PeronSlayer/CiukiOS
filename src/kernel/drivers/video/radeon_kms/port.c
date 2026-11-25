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
unsigned long pci_resource_flags(struct pci_dev *p, int bar)
{
    if (bar < 0 || bar >= DEVICE_COUNT_RESOURCE || !p->resource_len[bar]) return 0;
    return bar == 1 ? IORESOURCE_IO : IORESOURCE_MEM; /* R300/R4xx: BAR0 VRAM, BAR1 I/O, BAR2 registers */
}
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

/* ---- radeon_agp.c's agp_copy_info (build.py UNIT_DEFINES) -----------------
 * drivers/char/agp/backend.c agp_copy_info sets info->device to the host
 * bridge's pci_dev; radeon_agp_head_info (radeon_agp.c 210-211) reads its
 * vendor and device for the host-bridge quirk table of radeon_agp_init
 * (radeon_agp.c 275-284). The layer's agp_copy_info fills every other field
 * and leaves device NULL (its struct pci_dev is opaque); this fills it with
 * the host bridge the platform's AGP seam reports (struct linuxdrm_agp_info
 * vendor/device; the seam reports no subsystem ids, so a quirk keyed by a
 * subsystem does not match and the upstream default mode applies). */
static struct pci_dev host_bridge;
int ciuki_radeon_kms_agp_copy_info(struct agp_bridge_data *bridge, struct agp_kern_info *info)
{
    const struct linuxdrm_platform *s = bound ? platform.services : NULL;
    struct linuxdrm_agp_info i;
    int r = agp_copy_info(bridge, info);
    if (r) return r;
    memset(&host_bridge, 0, sizeof(host_bridge));
    if (s && s->agp && !s->agp->info(s->agp->ctx, &i)) {
        host_bridge.vendor = i.vendor;
        host_bridge.device = i.device;
    }
    info->device = &host_bridge;
    return 0;
}

/* ---- lib/list_sort.c semantics: a stable sort (insertion; CS lists are
 * bounded by the relocation count, in practice tens of buffers). --------- */
void list_sort(void *priv, struct list_head *head, list_cmp_func_t cmp)
{
    LIST_HEAD(sorted);
    while (!list_empty(head)) {
        struct list_head *e = head->next, *at;
        list_del(e);
        /* insert after the last element that is <= e (stability) */
        for (at = sorted.prev; at != &sorted && cmp(priv, at, e) > 0; at = at->prev) {}
        __list_add(e, at, at->next);
    }
    list_splice(&sorted, head);
}

/* ---- identity: the Linux v6.1.100 table, filtered to the frozen families --- */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-field-initializers" /* the table's {0, 0, 0} terminator */
static const struct pci_device_id ids[] = { radeon_PCI_IDS };
#pragma clang diagnostic pop

/* r100.c r100_cp_init_microcode (lines 1012-1040): the file per family. */
const char *radeon_kms_firmware_name(unsigned int family)
{
    switch (family) {
    case CHIP_R300: case CHIP_R350: case CHIP_RV350: case CHIP_RV380: return "radeon/R300_cp.bin";
    case CHIP_R420: case CHIP_R423: case CHIP_RV410: return "radeon/R420_cp.bin";
    default: return NULL;
    }
}

int radeon_kms_identify(unsigned int vendor, unsigned int device, unsigned int *family, unsigned int *flags)
{
    for (unsigned i = 0; i < ARRAY_SIZE(ids) && ids[i].vendor; i++) {
        if (ids[i].vendor != vendor || ids[i].device != device) continue;
        unsigned f = (unsigned)(ids[i].driver_data & RADEON_FAMILY_MASK);
        if (f < CHIP_R300 || f > CHIP_RV410 || f == CHIP_RS400 || f == CHIP_RS480 ||
            (ids[i].driver_data & (RADEON_IS_IGP | RADEON_IS_IGPGART))) return -EOPNOTSUPP;
        *family = f;
        *flags = (unsigned)(ids[i].driver_data & RADEON_FLAGS_MASK);
        return 0;
    }
    return -EOPNOTSUPP;
}
