/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 1-3: platform services of the Linux v6.1.100 radeon KMS
 * port, forwarded to the bound struct radeon_kms_platform. Glue only: no
 * radeon logic. The device identity comes from the upstream drm_pciids.h
 * table itself.
 *
 * Round 3: the module runs on the shared Linux DRM layer
 * (src/kernel/drivers/video/linuxdrm). Allocation, locks, waits, time,
 * timers, work items, RCU, wake-ups and user copies are the layer's
 * (<ciuki_linuxdrm.h>, linuxdrm/port.c); this file installs the layer's
 * platform (struct linuxdrm_platform) as forwarders to the radeon platform
 * and keeps only what the layer does not provide yet
 * (include/ciuki_radeon_kms_ldrm.h): the owner's PCI function, its lent
 * register BAR and VRAM aperture, contiguous DMA, firmware, the interrupt
 * line of decision D5 and the expansion ROM. */
#include "include/ciuki_radeon_kms_ldrm.h"
#include "radeon_family.h"
#include <drm/drm_pciids.h>
#include "linuxdrm.h"
#include "ciuki_radeon_kms.h"

static struct radeon_kms_platform platform;
static bool bound;
static struct radeon_kms_counters counters;
static struct { irq_handler_t handler; void *dev; unsigned int irq; bool running, claimed; } line;

/* ---- the shared layer's platform: forwarders to the radeon platform ------ */
static void *ldrm_p_alloc(void *ctx, size_t bytes)
{ (void)ctx; return bound ? platform.alloc(platform.ctx, bytes ? bytes : 1) : NULL; }
static void ldrm_p_free(void *ctx, void *p) { (void)ctx; if (p && bound) platform.free(platform.ctx, p); }
static linuxdrm_u64 ldrm_p_now(void *ctx) { (void)ctx; return bound ? (linuxdrm_u64)platform.now_us(platform.ctx) * 1000u : 0; }
static void ldrm_p_delay(void *ctx, unsigned us) { (void)ctx; if (bound) platform.delay_us(platform.ctx, us); }
/* One wait step: the owner's tick (on the host: the device model runs),
 * then the polled interrupt (decision D5 fallback). */
static void ldrm_p_step(void *ctx)
{
    (void)ctx;
    if (!bound) return;
    (void)platform.tick(platform.ctx);
    radeon_kms_irq_poll();
}
static void ldrm_p_log(void *ctx, const char *text)
{
    (void)ctx;
    if (bound && platform.log) platform.log(platform.ctx, text);
}
/* One pinned page for the layer's DMA service (doc 4.6, used once the
 * layer's TTM lands); the radeon glue's own pages come from dma_alloc too. */
static void *ldrm_p_dma_alloc(void *ctx, uint32_t *bus)
{
    unsigned long long b = 0;
    (void)ctx;
    void *p = bound ? platform.dma_alloc(platform.ctx, PAGE_SIZE, &b) : NULL;
    if (p) { memset(p, 0, PAGE_SIZE); *bus = (uint32_t)b; }
    return p;
}
static void ldrm_p_dma_free(void *ctx, void *page, uint32_t bus)
{ (void)ctx; if (page && bound) platform.dma_free(platform.ctx, page, PAGE_SIZE, bus); }
static const struct linuxdrm_platform layer_platform = {
    .alloc = ldrm_p_alloc, .free = ldrm_p_free, .now_ns = ldrm_p_now, .delay_us = ldrm_p_delay,
    .step = ldrm_p_step, .log = ldrm_p_log, .dma_alloc = ldrm_p_dma_alloc, .dma_free = ldrm_p_dma_free,
};
static bool layer_up;

/* ---- binding -------------------------------------------------------------- */
int radeon_kms_bind(const struct radeon_kms_platform *p)
{
    if (bound) return -EBUSY;
    if (!p || !p->alloc || !p->free || !p->read || !p->write || !p->now_us || !p->delay_us || !p->tick ||
        !p->dma_alloc || !p->dma_free || !p->fault || !p->register_bytes || !p->register_window) return -EINVAL;
    platform = *p;
    memset(&counters, 0, sizeof(counters));
    memset(&line, 0, sizeof(line));
    bound = true;
    /* The layer is initialised once per boot (linuxdrm_init); its platform
     * forwards to whichever radeon platform is bound (one display owner). */
    if (!layer_up) {
        int r = linuxdrm_init(&layer_platform);
        if (r) {
            bound = false;
            memset(&platform, 0, sizeof(platform));
            return r;
        }
        layer_up = true;
    }
    return 0;
}

int radeon_kms_unbind(void)
{
    if (!bound) return 0;
    if (line.handler || linuxdrm_bound()) return -EBUSY;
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

/* ---- contiguous DMA memory ---------------------------------------------- */
void *ciuki_radeon_kms_dma_alloc(size_t bytes, dma_addr_t *bus)
{
    unsigned long long b = 0;
    void *p = bound ? platform.dma_alloc(platform.ctx, bytes, &b) : NULL;
    if (p) { memset(p, 0, bytes); *bus = (dma_addr_t)b; }
    return p;
}

void ciuki_radeon_kms_dma_free(void *cpu, size_t bytes, dma_addr_t bus)
{
    if (cpu && bound) platform.dma_free(platform.ctx, cpu, bytes, bus);
}

struct page *ciuki_radeon_kms_alloc_page(gfp_t f)
{
    (void)f;
    struct page *p = kzalloc(sizeof(*p), GFP_KERNEL);
    if (!p) return NULL;
    p->virtual_ciuki = ciuki_radeon_kms_dma_alloc(PAGE_SIZE, &p->bus_ciuki);
    if (!p->virtual_ciuki) { kfree(p); return NULL; }
    return p;
}

void ciuki_radeon_kms_free_page(struct page *p)
{
    if (!p) return;
    ciuki_radeon_kms_dma_free(p->virtual_ciuki, PAGE_SIZE, p->bus_ciuki);
    kfree(p);
}

int dma_set_mask_and_coherent(struct device *d, u64 mask)
{
    (void)d;
    /* dma_alloc pages are below 1 GiB: every mask of 30 bits or more holds. */
    return mask >= DMA_BIT_MASK(30) ? 0 : -EIO;
}
int dma_set_mask(struct device *d, u64 mask) { return dma_set_mask_and_coherent(d, mask); }
int dma_set_coherent_mask(struct device *d, u64 mask) { return dma_set_mask_and_coherent(d, mask); }

/* ---- registers (the lent BAR) and other kernel I/O mappings --------------- */
void __iomem *ciuki_radeon_kms_ioremap(resource_size_t base, unsigned long size)
{
    /* The VRAM aperture (BAR0): the owner's CPU mapping of it, any range
     * inside (TTM kmaps and copies, the PCIE GART table, the BIOS probe). */
    if (bound && platform.aperture_window && base >= platform.aperture_base &&
        base - platform.aperture_base < platform.aperture_bytes &&
        size <= platform.aperture_bytes - (base - platform.aperture_base))
        return (void __iomem *)((u8 *)platform.aperture_window + (base - platform.aperture_base));
    if (!bound || !base || base != platform.register_base || size > platform.register_bytes) {
        pr_err("radeon-kms: ioremap of %llx+%lx refused (only the owner's register BAR)\n",
               (unsigned long long)base, size);
        return NULL;
    }
    return (void __iomem *)platform.register_window;
}

void ciuki_radeon_kms_iounmap(volatile void __iomem *addr) { (void)addr; }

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

/* ---- the caller's memory for radeon_kms_ioctl (device.c) ------------------ */
int ciuki_radeon_kms_user_read(void *ctx, void *dst, uint32_t address, uint32_t bytes);
int ciuki_radeon_kms_user_read(void *ctx, void *dst, uint32_t address, uint32_t bytes)
{
    (void)ctx;
    if (!bound || !platform.copy_from_user) return -EFAULT;
    return (platform.copy_from_user)(platform.ctx, dst, address, bytes) ? -EFAULT : 0;
}
int ciuki_radeon_kms_user_write(void *ctx, uint32_t address, const void *src, uint32_t bytes);
int ciuki_radeon_kms_user_write(void *ctx, uint32_t address, const void *src, uint32_t bytes)
{
    (void)ctx;
    if (!bound || !platform.copy_to_user) return -EFAULT;
    return (platform.copy_to_user)(platform.ctx, address, src, bytes) ? -EFAULT : 0;
}

/* ---- firmware (the FIRMWARE folder; doc 4.9 until the layer's loader) ----- */
#undef request_firmware
#undef release_firmware
int ciuki_radeon_kms_request_firmware(const struct firmware **fw, const char *name, struct device *dev)
{
    (void)dev;
    *fw = NULL;
    if (!bound || !platform.firmware || !name) return -ENOENT;
    const unsigned char *data = NULL;
    size_t bytes = 0;
    int e = platform.firmware(platform.ctx, name, &data, &bytes);
    if (e) return e < 0 ? e : -ENOENT;
    struct firmware *f = kzalloc(sizeof(*f), GFP_KERNEL);
    if (!f) {
        if (platform.firmware_release) platform.firmware_release(platform.ctx, data, bytes);
        return -ENOMEM;
    }
    f->data = data;
    f->size = bytes;
    counters.firmware_loads++;
    *fw = f;
    return 0;
}

void ciuki_radeon_kms_release_firmware(const struct firmware *fw)
{
    if (!fw) return;
    if (bound && platform.firmware_release) platform.firmware_release(platform.ctx, fw->data, fw->size);
    kfree(fw);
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

/* ---- interrupt (decision D5) ----------------------------------------------
 * The PCI line through the shared IRQ service when the platform offers a
 * claim: its contract (gpu-platform-complete.md 4.7, decision D10, threaded
 * delivery) is that the handler runs serialized with every other entry into
 * the module. Round 3: a claimed delivery runs as one layer operation
 * (linuxdrm_call: the layer's entry frame, deferred work afterwards), since
 * the handler runs Linux code. Without a claim, or when it fails, the
 * handler is delivered at every wait step of the layer and by the owner's
 * poll (polled mode). */
static int line_call(void *arg)
{
    (void)arg;
    return line.handler((int)line.irq, line.dev) == IRQ_HANDLED;
}

static int line_entry(void *arg)
{
    int r;
    (void)arg;
    if (!line.handler || line.running) return 0;
    line.running = true;
    counters.irq_lines++;
    r = linuxdrm_call(line_call, NULL);
    line.running = false;
    return r == 1;
}

int ciuki_radeon_kms_request_irq(unsigned int irq, irq_handler_t handler, unsigned long flags, const char *name,
                                 void *dev)
{
    (void)flags; (void)name;
    if (!bound || line.handler) return -EBUSY;
    line.handler = handler;
    line.dev = dev;
    line.irq = irq;
    line.claimed = false;
    if (irq && platform.irq_claim) {
        int r = platform.irq_claim(platform.ctx, irq, line_entry, NULL);
        line.claimed = r == 0;
        if (r) pr_warn("radeon-kms: claim of line %u failed (%d), polled delivery\n", irq, r);
    }
    if (!line.claimed) pr_info("radeon-kms: interrupt handler for line %u delivered by the owner's poll\n", irq);
    return 0;
}

void ciuki_radeon_kms_free_irq(unsigned int irq, void *dev)
{
    if (!line.handler || line.irq != irq || line.dev != dev) return;
    if (line.claimed && platform.irq_release) platform.irq_release(platform.ctx, irq);
    memset(&line, 0, sizeof(line));
}

bool ciuki_radeon_kms_irq_claimed(void);
bool ciuki_radeon_kms_irq_claimed(void) { return line.claimed; }

/* The polled delivery: inside a layer operation (a wait step, or the
 * owner's poll through linuxdrm_poll). */
void radeon_kms_irq_poll(void)
{
    if (!bound || !line.handler || line.claimed || line.running) return;
    line.running = true;
    counters.irq_polls++;
    (void)line.handler((int)line.irq, line.dev);
    line.running = false;
}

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

/* No platform ROM copy exists (pdev->rom is 0); memremap is never reached. */
void *memremap(resource_size_t offset, size_t size, unsigned long flags) { (void)offset; (void)size; (void)flags; return NULL; }
void memunmap(void *addr) { (void)addr; }

/* ---- hooks of device.c and ttm.c: VRAM heap, D3 revoke ---------------------- */
void ciuki_radeon_kms_platform_heap(u64 *first, u64 *end);
void ciuki_radeon_kms_platform_heap(u64 *first, u64 *end)
{
    *first = bound ? platform.vram_heap_first : 0;
    *end = bound ? platform.vram_heap_end : 0;
}

void ciuki_radeon_kms_unmap_client(void *client, u64 offset, unsigned int pages);
void ciuki_radeon_kms_unmap_client(void *client, u64 offset, unsigned int pages)
{
    if (bound && platform.unmap_client) platform.unmap_client(platform.ctx, client, offset, pages);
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
