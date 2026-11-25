/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 1-2: platform services of the Linux v6.1.100 radeon KMS
 * port (the functions include/ciuki_radeon_kms_linux.h declares), forwarded
 * to the bound struct radeon_kms_platform. Glue only: no radeon logic. The
 * device identity comes from the upstream drm_pciids.h table itself. Round
 * 2: the VRAM aperture mapping, the expansion ROM, the interrupt line of
 * decision D5, wait-queue wake-ups that run their entries, the D3 revoke
 * and the D7 quarantine hooks. */
#include "include/ciuki_radeon_kms_linux.h"
#include "radeon_family.h"
#include <drm/drm_pciids.h>
#include "ciuki_radeon_kms.h"

static struct radeon_kms_platform platform;
static bool bound;
static struct radeon_kms_counters counters;
struct task_struct ciuki_radeon_kms_current;
static struct workqueue_struct queue;
struct workqueue_struct *system_wq = &queue;
struct workqueue_struct *system_power_efficient_wq = &queue;

/* ---- binding -------------------------------------------------------------- */
#define WORK_SLOTS 16
static struct { struct work_struct *work; u64 due_us; } pending[WORK_SLOTS];
static struct { irq_handler_t handler; void *dev; unsigned int irq; bool running, claimed; } line;

int radeon_kms_bind(const struct radeon_kms_platform *p)
{
    if (bound) return -EBUSY;
    if (!p || !p->alloc || !p->free || !p->read || !p->write || !p->now_us || !p->delay_us || !p->tick ||
        !p->dma_alloc || !p->dma_free || !p->fault || !p->register_bytes || !p->register_window) return -EINVAL;
    platform = *p;
    memset(&counters, 0, sizeof(counters));
    memset(pending, 0, sizeof(pending));
    memset(&line, 0, sizeof(line));
    bound = true;
    return 0;
}

int radeon_kms_unbind(void)
{
    if (!bound) return 0;
    if (line.handler) return -EBUSY;
    for (unsigned i = 0; i < WORK_SLOTS; i++) if (pending[i].work) return -EBUSY;
    bound = false;
    memset(&platform, 0, sizeof(platform));
    return 0;
}

void radeon_kms_counters(struct radeon_kms_counters *out) { *out = counters; }

/* ---- log, faults ---------------------------------------------------------- */
void ciuki_radeon_kms_log(int level, const char *fmt, ...)
{
    if (!bound || !platform.vlog) return;
    va_list ap;
    va_start(ap, fmt);
    platform.vlog(platform.ctx, level, fmt, ap);
    va_end(ap);
}

static void fault(const char *what, const char *file, int line_no)
{
    counters.faults++;
    if (bound) platform.fault(platform.ctx, what, file, line_no);
}

void ciuki_radeon_kms_bug(const char *file, int line_no) { fault("bug", file, line_no); }

/* ---- memory --------------------------------------------------------------- */
void *ciuki_radeon_kms_alloc(size_t bytes, bool zero)
{
    if (!bound) return NULL;
    void *p = platform.alloc(platform.ctx, bytes ? bytes : 1);
    if (p && zero) memset(p, 0, bytes);
    return p;
}

void ciuki_radeon_kms_free(const void *p)
{
    if (p && bound) platform.free(platform.ctx, (void *)(uintptr_t)p);
}

void *ciuki_radeon_kms_dma_alloc(size_t bytes, dma_addr_t *bus)
{
    unsigned long long b = 0;
    void *p = bound ? platform.dma_alloc(platform.ctx, bytes, &b) : NULL;
    if (p) { memset(p, 0, bytes); *bus = b; }
    return p;
}

void ciuki_radeon_kms_dma_free(void *cpu, size_t bytes, dma_addr_t bus)
{
    if (cpu && bound) platform.dma_free(platform.ctx, cpu, bytes, bus);
}

struct page *alloc_page(gfp_t f)
{
    (void)f;
    struct page *p = ciuki_radeon_kms_alloc(sizeof(*p), true);
    if (!p) return NULL;
    p->virtual = ciuki_radeon_kms_dma_alloc(PAGE_SIZE, &p->bus);
    if (!p->virtual) { ciuki_radeon_kms_free(p); return NULL; }
    return p;
}

void __free_page(struct page *p)
{
    if (!p) return;
    ciuki_radeon_kms_dma_free(p->virtual, PAGE_SIZE, p->bus);
    ciuki_radeon_kms_free(p);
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
        ciuki_radeon_kms_log(0, "radeon-kms: ioremap of %llx+%lx refused (only the owner's register BAR)\n",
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
        fault("mmio_outside_bar", __FILE__, __LINE__);
        return -1;
    }
    *reg = (u32)(a - b);
    return 1;
}

u32 ciuki_radeon_kms_readl(const volatile void *addr)
{
    u32 reg;
    int k = reg_of(addr, 4, &reg);
    if (k < 0) return 0xffffffffu;
    if (!k) return *(const volatile u32 *)addr;
    counters.reads++;
    return platform.read(platform.ctx, reg);
}

void ciuki_radeon_kms_writel(u32 value, volatile void *addr)
{
    u32 reg;
    int k = reg_of(addr, 4, &reg);
    if (k < 0) return;
    if (!k) { *(volatile u32 *)addr = value; return; }
    counters.writes++;
    platform.write(platform.ctx, reg, value);
}

u8 ciuki_radeon_kms_readb(const volatile void *addr)
{
    u32 reg;
    int k = reg_of(addr, 1, &reg);
    if (k < 0) return 0xff;
    if (!k) return *(const volatile u8 *)addr;
    if (!platform.read8) { fault("read8_unavailable", __FILE__, __LINE__); return 0xff; }
    counters.reads++;
    return platform.read8(platform.ctx, reg);
}

void ciuki_radeon_kms_writeb(u8 value, volatile void *addr)
{
    u32 reg;
    int k = reg_of(addr, 1, &reg);
    if (k < 0) return;
    if (!k) { *(volatile u8 *)addr = value; return; }
    if (!platform.write8) { fault("write8_unavailable", __FILE__, __LINE__); return; }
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

/* ---- time, waits ---------------------------------------------------------- */
u64 ciuki_radeon_kms_now_us(void) { return bound ? platform.now_us(platform.ctx) : 0; }
void ciuki_radeon_kms_udelay(unsigned long us) { if (bound) platform.delay_us(platform.ctx, us); }

int ciuki_radeon_kms_wait_tick(void)
{
    if (!bound) return 1;
    int stop = platform.tick(platform.ctx);
    radeon_kms_poll();
    return stop;
}

/* ---- user copies ---------------------------------------------------------- */
unsigned long ciuki_radeon_kms_copy_from_user(void *to, const void __user *from, unsigned long n)
{
    if (!bound || !platform.copy_from_user) return n;
    return platform.copy_from_user(platform.ctx, to, (unsigned long long)(uintptr_t)from, n);
}

unsigned long ciuki_radeon_kms_copy_to_user(void __user *to, const void *from, unsigned long n)
{
    if (!bound || !platform.copy_to_user) return n;
    return platform.copy_to_user(platform.ctx, (unsigned long long)(uintptr_t)to, from, n);
}

/* ---- firmware (the FIRMWARE folder) --------------------------------------- */
int request_firmware(const struct firmware **fw, const char *name, struct device *dev)
{
    (void)dev;
    *fw = NULL;
    if (!bound || !platform.firmware || !name) return -ENOENT;
    const unsigned char *data = NULL;
    size_t bytes = 0;
    int e = platform.firmware(platform.ctx, name, &data, &bytes);
    if (e) return e < 0 ? e : -ENOENT;
    struct firmware *f = ciuki_radeon_kms_alloc(sizeof(*f), true);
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

void release_firmware(const struct firmware *fw)
{
    if (!fw) return;
    if (bound && platform.firmware_release) platform.firmware_release(platform.ctx, fw->data, fw->size);
    ciuki_radeon_kms_free(fw);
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
    if (pci_read_config_word(p, 0x04, &cmd)) { fault("pci_config", __FILE__, __LINE__); return; }
    u16 next = on ? (u16)(cmd | 0x4) : (u16)(cmd & ~0x4);
    if (next != cmd && pci_write_config_word(p, 0x04, next)) fault("pci_config", __FILE__, __LINE__);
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
void pci_disable_device(struct pci_dev *p) { (void)p; ciuki_radeon_kms_log(1, "radeon-kms: pci_disable_device refused\n"); }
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
 * claim: its contract (gpu-platform-complete.md 4.7, threaded delivery) is
 * that the handler runs serialized with every other entry into the module
 * (the service masks the level-triggered line until the handler acked the
 * device, as Linux's IRQF_ONESHOT threaded handlers), so the module stays
 * single-threaded. Without a claim, or when it fails, the handler is
 * delivered by the owner's poll and every wait tick (polled mode). */
static int line_entry(void *arg)
{
    irqreturn_t r;
    (void)arg;
    if (!line.handler || line.running) return 0;
    line.running = true;
    counters.irq_lines++;
    r = line.handler((int)line.irq, line.dev);
    line.running = false;
    return r == IRQ_HANDLED;
}

int request_irq(unsigned int irq, irq_handler_t handler, unsigned long flags, const char *name, void *dev)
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
        if (r) ciuki_radeon_kms_log(1, "radeon-kms: claim of line %u failed (%d), polled delivery\n", irq, r);
    }
    if (!line.claimed)
        ciuki_radeon_kms_log(2, "radeon-kms: interrupt handler for line %u delivered by the owner's poll\n", irq);
    return 0;
}

void free_irq(unsigned int irq, void *dev)
{
    if (!line.handler || line.irq != irq || line.dev != dev) return;
    if (line.claimed && platform.irq_release) platform.irq_release(platform.ctx, irq);
    memset(&line, 0, sizeof(line));
}

bool ciuki_radeon_kms_irq_claimed(void);
bool ciuki_radeon_kms_irq_claimed(void) { return line.claimed; }

/* include/linux/wait.h __wake_up_common for every entry (nr_exclusive 0):
 * each entry's function runs (radeon_fence_check_signaled removes its
 * own entry), so fences enabled for signalling are signalled. */
void ciuki_radeon_kms_wake_up(struct wait_queue_head *q)
{
    struct wait_queue_entry *curr, *next;
    q->wakes++;
    list_for_each_entry_safe(curr, next, &q->head, entry)
        if (curr->func(curr, TASK_NORMAL, 0, NULL) < 0) break;
}

/* ---- work items (run by the owner's poll, never concurrently) ------------- */
static int slot_of(struct work_struct *w)
{
    for (int i = 0; i < WORK_SLOTS; i++) if (pending[i].work == w) return i;
    return -1;
}

static bool queue_at(struct work_struct *w, u64 due)
{
    if (slot_of(w) >= 0) return false; /* already pending: Linux returns false */
    for (int i = 0; i < WORK_SLOTS; i++)
        if (!pending[i].work) { pending[i].work = w; pending[i].due_us = due; w->pending = 1; return true; }
    fault("work_slots", __FILE__, __LINE__);
    return false;
}

bool schedule_work(struct work_struct *w) { return queue_at(w, ciuki_radeon_kms_now_us()); }
bool queue_work(struct workqueue_struct *q, struct work_struct *w) { (void)q; return schedule_work(w); }
bool schedule_delayed_work(struct delayed_work *w, unsigned long delay)
{ return queue_at(&w->work, ciuki_radeon_kms_now_us() + (u64)delay * 1000u); }
bool queue_delayed_work(struct workqueue_struct *q, struct delayed_work *w, unsigned long delay)
{ (void)q; return schedule_delayed_work(w, delay); }

static bool cancel(struct work_struct *w)
{
    int i = slot_of(w);
    if (i < 0) return false;
    pending[i].work = NULL;
    w->pending = 0;
    return true;
}
bool cancel_delayed_work(struct delayed_work *w) { return cancel(&w->work); }
bool cancel_delayed_work_sync(struct delayed_work *w) { return cancel(&w->work); }
bool cancel_work_sync(struct work_struct *w) { return cancel(w); }

static void run(int i)
{
    struct work_struct *w = pending[i].work;
    pending[i].work = NULL;
    w->pending = 0;
    counters.work_runs++;
    w->func(w);
}

void flush_work(struct work_struct *w)
{
    int i = slot_of(w);
    if (i >= 0) run(i);
}

void radeon_kms_poll(void)
{
    if (!bound) return;
    if (line.handler && !line.claimed && !line.running) {
        line.running = true;
        counters.irq_polls++;
        (void)line.handler((int)line.irq, line.dev);
        line.running = false;
    }
    u64 now = ciuki_radeon_kms_now_us();
    for (int i = 0; i < WORK_SLOTS; i++)
        if (pending[i].work && pending[i].due_us <= now) run(i);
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

/* ---- round 2 hooks: VRAM heap, D3 revoke, D7 quarantine -------------------------- */
void ciuki_radeon_kms_platform_heap(u64 *first, u64 *end);
void ciuki_radeon_kms_platform_heap(u64 *first, u64 *end)
{
    *first = bound ? platform.vram_heap_first : 0;
    *end = bound ? platform.vram_heap_end : 0;
}

void ciuki_radeon_kms_unmap_client(void *client, u64 offset, unsigned int pages)
{
    if (bound && platform.unmap_client) platform.unmap_client(platform.ctx, client, offset, pages);
}

void ciuki_radeon_kms_quarantine(const char *why);
void ciuki_radeon_kms_quarantine(const char *why) { fault(why, __FILE__, __LINE__); }

/* ---- lib/list_sort.c semantics: a stable sort (insertion; CS lists are
 * bounded by RADEON_CS_MAX_RELOCS... in practice tens of buffers). -------- */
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

/* ---- seq_file: debugfs files are never created ---------------------------- */
void seq_printf(struct seq_file *m, const char *fmt, ...) { (void)m; (void)fmt; }
void seq_puts(struct seq_file *m, const char *s) { (void)m; (void)s; }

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
