/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus: platform.h on CiukiOS (docs/design/pccard-cardbus.md 4-5).
 * No Linux header here: the units reach the machine only through these
 * functions.
 *   time, sleep    g_ticks (ms), udelay, task_sleep_ms;
 *   threads, waits task_create_kernel; one kwait for the whole port, woken
 *                  with kwait_wake_all in thread context and kwait_wake_irq
 *                  with interrupts off (an interrupt or an irq_save section);
 *   timers         ktimer in the pcp_timer's storage;
 *   bus access     configuration mechanism #1 (CF8/CFC, PCI Local Bus 3.0
 *                  3.2.2.3.2), port I/O, vmm_map_mmio/vmm_revoke_mmio;
 *   interrupts     one registry IRQ claim and one shared-chain member per
 *                  Linux request_irq, on a line pci_irq_routed qualified;
 *   space          the busy check of Linux's iomem/ioport trees made from
 *                  the e820 map, the kernel, the legacy video and ROM areas
 *                  (arch/x86/kernel/probe_roms.c), [0xfec00000, 4 GiB), every
 *                  inventoried function's BARs and ROM except those the port
 *                  owns, and the registry's claims; the port's own ranges
 *                  become registry claims. */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/registry.h>
#include <ciuki/sync.h>
#include <ciuki/task.h>
#include <ciuki/mm.h>
#include <ciuki/kpages.h>
#include <ciuki/boot_info.h>
#include <ciuki/abi.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <ciuki/security_device.h>
#include "platform.h"
#include "kernel_platform.h"

/* ------------------------------------------------------------ time */
uint64_t pcp_jiffies(void) { return ktime_ticks(); }
uint64_t pcp_now_us(void) { return ktime_ticks() * 1000u; }
void pcp_udelay(unsigned us)
{
    while (us > 1000) { (void)udelay(1000); us -= 1000; }
    if (us) (void)udelay(us);
}
void pcp_msleep(unsigned ms) { task_sleep_ms(ms ? ms : 1); }

/* ---------------------------------------------------------- memory */
struct block { uint32_t bytes, pages; uint32_t pad[2]; };
void *pcp_zalloc(size_t n)
{
    size_t total = n + sizeof(struct block);
    struct block *b;
    if (total <= KHEAP_MAX_REQUEST) {
        b = (kzalloc)(total);
        if (!b) return 0;
        b->pages = 0;
    } else {
        size_t bytes = (total + PAGE_SIZE - 1) & ~(size_t)(PAGE_SIZE - 1);
        b = kpages_alloc(bytes);
        if (!b) return 0;
        memset(b, 0, bytes);
        b->pages = (uint32_t)(bytes / PAGE_SIZE);
    }
    b->bytes = (uint32_t)n;
    return b + 1;
}
void pcp_free(void *p)
{
    if (!p) return;
    struct block *b = (struct block *)p - 1;
    if (b->pages) kpages_free(b, (size_t)b->pages * PAGE_SIZE);
    else kfree(b);
}

/* ---------------------------------------------------- threads, waits */
static struct kwait port_wait;
static bool port_wait_ready;
static void wait_init(void)
{
    if (port_wait_ready) return;
    uint32_t f = irq_save();
    if (!port_wait_ready) { kwait_init(&port_wait); port_wait_ready = true; }
    irq_restore(f);
}
bool pcp_wait(pcp_cond_fn cond, void *arg, uint64_t deadline)
{
    wait_init();
    if (cond(arg)) return true;
    kwait_wait_until(&port_wait, cond, arg, deadline);
    return cond(arg);
}
void pcp_wake(void)
{
    if (!port_wait_ready) return;
    if (!(read_eflags() & 0x200)) kwait_wake_irq(&port_wait, false);
    else kwait_wake_all(&port_wait);
}
void *pcp_thread_start(const char *name, void (*fn)(void *), void *arg)
{
    wait_init();
    struct task *t = task_create_kernel(name, fn, arg, P_DEVICE);
    if (t) task_start(t);
    return t;
}
void *pcp_self(void) { return g_current; }
uint32_t pcp_irq_save(void) { return irq_save(); }
void pcp_irq_restore(uint32_t f) { irq_restore(f); }

/* ------------------------------------------------------------ timers */
_Static_assert(sizeof(struct ktimer) <= sizeof(((struct pcp_timer *)0)->opaque), "pcp_timer storage");
static void timer_fire(void *owner, uint32_t generation, unsigned kind)
{
    (void)kind;
    struct pcp_timer *t = owner;
    if (generation != t->generation || !t->armed) return;
    t->armed = false;
    t->fn(t->arg);
}
void pcp_timer_arm(struct pcp_timer *t, uint64_t expires)
{
    if (t->shutdown) return;
    struct ktimer *k = (struct ktimer *)t->opaque;
    (void)ktimer_cancel(k);
    t->generation++;
    t->armed = true;
    ktimer_arm(k, expires, 0, t, &t->generation, timer_fire);
}
bool pcp_timer_cancel(struct pcp_timer *t)
{
    bool was = t->armed;
    t->armed = false;
    t->generation++;
    (void)ktimer_cancel((struct ktimer *)t->opaque);
    return was;
}
void pcp_timer_shutdown_sync(struct pcp_timer *t)
{
    t->shutdown = true; t->armed = false; t->generation++;
    (void)ktimer_shutdown_sync((struct ktimer *)t->opaque);
}

/* -------------------------------------------------------- bus access */
static uint32_t cf8(unsigned bus, unsigned devfn, unsigned where)
{ return 0x80000000u | (bus & 255) << 16 | (devfn & 255) << 8 | (where & 0xfc); }
uint32_t pcp_config_read(unsigned bus, unsigned devfn, unsigned where, unsigned bytes)
{
    uint32_t f = irq_save();
    outl(0xcf8, cf8(bus, devfn, where));
    uint32_t v = inl(0xcfc);
    irq_restore(f);
    v >>= 8 * (where & 3);
    return bytes == 1 ? (v & 0xff) : bytes == 2 ? (v & 0xffff) : v;
}
void pcp_config_write(unsigned bus, unsigned devfn, unsigned where, unsigned bytes, uint32_t value)
{
    uint32_t f = irq_save();
    outl(0xcf8, cf8(bus, devfn, where));
    if (bytes == 1) outb((uint16_t)(0xcfc + (where & 3)), (uint8_t)value);
    else if (bytes == 2) cpu_outw((uint16_t)(0xcfc + (where & 2)), (uint16_t)value);
    else outl(0xcfc, value);
    irq_restore(f);
}
uint32_t pcp_port_read(unsigned port, unsigned bytes)
{
    return bytes == 1 ? inb((uint16_t)port) : bytes == 2 ? cpu_inw((uint16_t)port) : inl((uint16_t)port);
}
void pcp_port_write(unsigned port, unsigned bytes, uint32_t v)
{
    if (bytes == 1) outb((uint16_t)port, (uint8_t)v);
    else if (bytes == 2) cpu_outw((uint16_t)port, (uint16_t)v);
    else outl((uint16_t)port, v);
}
void *pcp_ioremap(uint64_t phys, size_t bytes)
{
    if (phys > 0xffffffffull || !bytes || bytes > 0x100000) return 0;
    uint32_t base = (uint32_t)phys & ~0xfffu, offset = (uint32_t)phys & 0xfffu;
    uint8_t *v = vmm_map_mmio(base, (uint32_t)((offset + bytes + 0xfff) & ~(size_t)0xfff), true);
    return v ? v + offset : 0;
}
void pcp_iounmap(void *v, size_t bytes)
{
    uintptr_t a = (uintptr_t)v;
    vmm_revoke_mmio((void *)(a & ~(uintptr_t)0xfff), (uint32_t)(((a & 0xfff) + bytes + 0xfff) & ~(size_t)0xfff));
}
uint32_t pcp_mmio_read(const volatile void *a, unsigned bytes)
{
    return bytes == 1 ? *(const volatile uint8_t *)a : bytes == 2 ? *(const volatile uint16_t *)a :
           *(const volatile uint32_t *)a;
}
void pcp_mmio_write(volatile void *a, unsigned bytes, uint32_t v)
{
    if (bytes == 1) *(volatile uint8_t *)a = (uint8_t)v;
    else if (bytes == 2) *(volatile uint16_t *)a = (uint16_t)v;
    else *(volatile uint32_t *)a = v;
}

/* -------------------------------------------------------- interrupts */
#define MEMBERS 12
static struct member {
    pcp_irq_fn fn; void *cookie; unsigned irq; int claim; gen_t generation; char owner[24]; bool used;
} members[MEMBERS];
/* Chain callback: the member is found by its owner name (each Linux
 * request_irq has its own); interrupts are off, as Linux handlers expect. */
static bool chain_member(unsigned irq, const char *owner)
{
    for (unsigned i = 0; i < MEMBERS; i++) {
        struct member *m = &members[i];
        if (m->used && m->irq == irq && !strncmp(m->owner, owner, sizeof(m->owner)))
            return m->fn(irq, m->cookie);
    }
    return false;
}
static bool proof_idle(int h, gen_t g) { (void)h; (void)g; return true; }
int pcp_irq_attach(unsigned irq, pcp_irq_fn fn, void *cookie, const char *owner, bool shared)
{
    if (!shared || !irq || irq >= 16) return -EINVAL;
    unsigned slot = 0;
    while (slot < MEMBERS && members[slot].used) slot++;
    if (slot == MEMBERS) return -ENOMEM;
    struct member *m = &members[slot];
    *m = (struct member){ .fn = fn, .cookie = cookie, .irq = irq, .claim = -1 };
    ksnprintf(m->owner, sizeof(m->owner), "pccard-%s", owner);   /* devices.c: the port's leases */
    int h = registry_claim(RES_IRQ, irq, irq + 1, m->owner, true);
    if (h < 0) return h;
    const struct resource *r = registry_get((unsigned)h);
    m->claim = h; m->generation = r ? r->generation : 0;
    int e = registry_activate(h, m->generation);
    if (!e) { m->used = true; e = irq_chain_add(irq, chain_member, m->owner); }
    if (e) {
        m->used = false;
        if (!registry_quiesce(h, m->generation, proof_idle)) (void)registry_release(h, m->generation);
        else (void)registry_release(h, m->generation);
        klog("[pccard] irq %u member %s refused error=%d", irq, m->owner, e);
        return e;
    }
    return 0;
}
void pcp_irq_detach(unsigned irq, void *cookie)
{
    for (unsigned i = 0; i < MEMBERS; i++) {
        struct member *m = &members[i];
        if (!m->used || m->irq != irq || m->cookie != cookie) continue;
        int e = irq_chain_remove(irq, chain_member, m->owner);
        if (e && e != -ENOENT) klog("[pccard] irq %u member %s removal error=%d", irq, m->owner, e);
        m->used = false;
        if (!registry_quiesce(m->claim, m->generation, proof_idle)) (void)registry_release(m->claim, m->generation);
        return;
    }
}
static const struct pci_func *inventory(unsigned bus, unsigned devfn)
{
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (p && p->bus == bus && p->dev == (devfn >> 3) && p->fn == (devfn & 7) && p->vendor != 0xffff) return p;
    }
    return 0;
}
/* A CardBus bridge's own line when its firmware route qualifies; a card
 * function's line is its bridge's (the card's CINT# reaches the host
 * through the bridge's INTA; cardbus.c writes the bridge's line). */
unsigned pcp_pci_irq(unsigned bus, unsigned devfn)
{
    const struct pci_func *p = inventory(bus, devfn);
    if (p && p->irq_pin && pci_irq_routed(p)) return p->irq_line;
    for (unsigned i = 0; !p && i < pci_count(); i++) {
        const struct pci_func *b = pci_get(i);
        if (!b || (b->header_type & 0x7f) != 2) continue;
        uint32_t buses = pcp_config_read(b->bus, (unsigned)b->dev << 3 | b->fn, 0x18, 4);
        unsigned sec = (buses >> 8) & 255, sub = (buses >> 16) & 255;
        if (sec && bus >= sec && bus <= sub && b->irq_pin && pci_irq_routed(b)) return b->irq_line;
    }
    return 0;
}

/* ------------------------------------------------------------- space */
static uint32_t managed_bus_lo[8], managed_bus_hi[8];
static uint32_t managed_bridge[8];
static unsigned managed_count;
void pck_managed_bridge(unsigned bus, unsigned devfn, unsigned secondary, unsigned subordinate)
{
    for (unsigned i = 0; i < managed_count; i++)
        if (managed_bridge[i] == (bus << 8 | devfn)) { managed_bus_lo[i] = secondary; managed_bus_hi[i] = subordinate; return; }
    if (managed_count == 8) return;
    managed_bridge[managed_count] = bus << 8 | devfn;
    managed_bus_lo[managed_count] = secondary; managed_bus_hi[managed_count++] = subordinate;
}
static bool managed(const struct pci_func *p)
{
    for (unsigned i = 0; i < managed_count; i++) {
        if (managed_bridge[i] == ((unsigned)p->bus << 8 | (unsigned)p->dev << 3 | p->fn)) return true;
        if (managed_bus_lo[i] && p->bus >= managed_bus_lo[i] && p->bus <= managed_bus_hi[i]) return true;
    }
    return false;
}
/* arch/x86/kernel/probe_roms.c: the video ROM at 0xc0000 and adapter ROMs
 * (0x55 0xaa, length in 512-byte units) on 2 KiB boundaries up to 0xe0000;
 * the legacy VGA window and the system ROM are always reserved. */
static bool rom_at(uint32_t a, uint32_t *bytes)
{
    const uint8_t *p = vmm_map_physical_ro(a, 4096);
    if (!p) return false;
    bool sig = p[0] == 0x55 && p[1] == 0xaa;
    *bytes = sig ? (uint32_t)p[2] * 512u : 0;
    vmm_revoke_mmio((void *)p, 4096);
    return sig && *bytes;
}
/* The option ROMs do not change while the system runs: scanned once, as
 * probe_roms() does at boot. */
#define ROMS 16
static uint32_t rom_start[ROMS], rom_end[ROMS];
static unsigned rom_count;
static bool roms_scanned;
static void scan_roms(void)
{
    if (roms_scanned) return;
    roms_scanned = true;
    for (uint32_t a = 0xc0000; a < 0xe0000 && rom_count < ROMS; a += 2048) {
        uint32_t bytes;
        if (!rom_at(a, &bytes)) continue;
        rom_start[rom_count] = a; rom_end[rom_count++] = a + bytes - 1;
        a += ((bytes + 2047) & ~2047u) - 2048;
    }
}
bool pcp_space_busy(unsigned type, uint64_t start, uint64_t end, uint64_t *next)
{
    uint64_t found = 0;
#define HOLDS(b, e) do { uint64_t b_ = (b), e_ = (e); if (start <= e_ && b_ <= end && e_ + 1 > found) found = e_ + 1; } while (0)
    if (type == PCP_SPACE_MEM) {
        const struct ciuki_boot_info *bi = bootinfo_get();
        unsigned n = bi->e820_count < ARRAY_SIZE(bi->e820) ? bi->e820_count : ARRAY_SIZE(bi->e820);
        for (unsigned i = 0; i < n; i++)
            if (bi->e820[i].length && bi->e820[i].base <= UINT64_MAX - bi->e820[i].length)
                HOLDS(bi->e820[i].base, bi->e820[i].base + bi->e820[i].length - 1);
        HOLDS(bi->kernel_start, bi->kernel_end - 1);
        HOLDS(0, 0xfff);
        HOLDS(0xa0000, 0xbffff);                        /* legacy video RAM */
        HOLDS(0xf0000, 0xfffff);                        /* system ROM */
        if (start < 0xe0000 && end >= 0xc0000) {
            scan_roms();
            for (unsigned i = 0; i < rom_count; i++) HOLDS(rom_start[i], rom_end[i]);
        }
        HOLDS(0xfec00000u, 0xffffffffull);
    } else {
        HOLDS(0, 0xff);                                 /* rsrc_nonstatic adjust_io: x86 keeps < 0x100 */
        HOLDS(0xcf8, 0xcff);
    }
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (!p || p->vendor == 0xffff || managed(p)) continue;
        unsigned kind = p->header_type & 0x7f, bars = kind == 1 ? 2 : kind == 2 ? 1 : 6;
        for (unsigned b = 0; b < bars; b++) {
            uint32_t bytes = pci_bar_bytes(p, b), flags = pci_bar_flags(p, b);
            uint32_t v = kind == 0 ? p->bar[b] : pcp_config_read(p->bus, (unsigned)p->dev << 3 | p->fn, 0x10 + 4 * b, 4);
            if (!bytes || !v) continue;
            bool io = (flags & PCI_RES_IO) != 0;
            if ((type == PCP_SPACE_IO) != io) continue;
            uint32_t base = v & (io ? ~3u : ~15u);
            if (base) HOLDS(base, (uint64_t)base + bytes - 1);
            if (!io && (v & 6) == 4) b++;
        }
        if (type == PCP_SPACE_MEM && kind <= 1) {
            uint32_t rom = pcp_config_read(p->bus, (unsigned)p->dev << 3 | p->fn, kind ? 0x38 : 0x30, 4) & 0xfffff800u;
            uint32_t bytes = pci_bar_bytes(p, PCI_BAR_ROM);
            if (rom && bytes) HOLDS(rom, (uint64_t)rom + bytes - 1);
        }
    }
    for (unsigned i = 0; i < registry_count(); i++) {
        const struct resource *r = registry_get(i);
        if (!r || r->state == RS_RELEASED || r->end <= r->start) continue;
        if ((type == PCP_SPACE_IO && r->type == RES_PORT) || (type == PCP_SPACE_MEM && r->type == RES_MMIO))
            HOLDS(r->start, (uint64_t)r->end - 1);
    }
#undef HOLDS
    if (!found) return false;
    *next = found;
    return true;
}
#define CLAIMS 32
static gen_t claim_generation[CLAIMS];
static int claim_handle[CLAIMS];
int pcp_space_claim(unsigned type, uint64_t start, uint64_t end, const char *owner)
{
    if (end < start || end > 0xffffffffull) return -EINVAL;
    uint32_t stop = end == 0xffffffffull ? 0xffffffffu : (uint32_t)end + 1;
    char name[32];
    ksnprintf(name, sizeof(name), "pccard-%s", owner ? owner : "pcmcia");
    int h = registry_claim(type == PCP_SPACE_IO ? RES_PORT : RES_MMIO, (uint32_t)start, stop, name, false);
    if (h < 0) return h;
    const struct resource *r = registry_get((unsigned)h);
    gen_t g = r ? r->generation : 0;
    if (registry_activate(h, g)) { (void)registry_release(h, g); return -EINVAL; }
    for (unsigned i = 0; i < CLAIMS; i++)
        if (!claim_generation[i]) { claim_generation[i] = g; claim_handle[i] = h; return (int)i; }
    if (!registry_quiesce(h, g, proof_idle)) (void)registry_release(h, g);
    return -ENOMEM;
}
void pcp_space_release(int slot)
{
    if (slot < 0 || slot >= CLAIMS || !claim_generation[slot]) return;
    int h = claim_handle[slot]; gen_t g = claim_generation[slot];
    claim_generation[slot] = 0;
    if (!registry_quiesce(h, g, proof_idle)) (void)registry_release(h, g);
}
/* arch/x86/kernel/e820.c e820__setup_pci_gap: the largest gap below 4 GiB,
 * at least 4 MiB; 0x10000000 on a 32-bit kernel when there is none. */
uint64_t pcp_min_mem(void)
{
    static uint64_t cached;
    if (cached) return cached;
    const struct ciuki_boot_info *bi = bootinfo_get();
    unsigned n = bi->e820_count < ARRAY_SIZE(bi->e820) ? bi->e820_count : ARRAY_SIZE(bi->e820);
    uint8_t order[ARRAY_SIZE(bi->e820)];
    for (unsigned i = 0; i < n; i++) {
        unsigned j = i;
        while (j && bi->e820[order[j - 1]].base > bi->e820[i].base) { order[j] = order[j - 1]; j--; }
        order[j] = (uint8_t)i;
    }
    uint64_t last = 0x100000000ull, gap_start = 0, gap_size = 0x400000u;
    bool found = false;
    for (unsigned k = n; k--;) {
        const struct ciuki_e820 *e = &bi->e820[order[k]];
        uint64_t s = e->base, t = e->length <= UINT64_MAX - e->base ? e->base + e->length : UINT64_MAX;
        if (last > t && last - t >= gap_size) { gap_size = last - t; gap_start = t; found = true; }
        if (s < last) last = s;
    }
    cached = found ? gap_start : 0x10000000u;
    return cached;
}

/* --------------------------------------------------------------- log */
void pcp_log(int level, const char *text)
{
    if (level <= 6) klog("[pccard] %s", text);
}

/* ------------------------------------------------ the device inventory */
int pck_pci_add(const struct pck_pci_record *r)
{
    struct pci_func f = {
        .bus = (uint8_t)r->bus, .dev = (uint8_t)r->dev, .fn = (uint8_t)r->fn,
        .vendor = (uint16_t)r->vendor, .device = (uint16_t)r->device,
        .sub_vendor = (uint16_t)r->sub_vendor, .sub_device = (uint16_t)r->sub_device,
        .class_code = (uint8_t)r->class_code, .subclass = (uint8_t)r->subclass, .prog_if = (uint8_t)r->prog_if,
        .revision = (uint8_t)r->revision, .header_type = (uint8_t)r->header_type,
        .irq_line = (uint8_t)r->irq_line, .irq_pin = (uint8_t)r->irq_pin, .command = (uint16_t)r->command,
    };
    for (unsigned b = 0; b < 6; b++) f.bar[b] = r->bar[b];
    return registry_pci_add(&f, r->size, r->flags);
}
void pck_pci_remove(unsigned bus, unsigned dev, unsigned fn) { (void)registry_pci_remove((uint8_t)bus, (uint8_t)dev, (uint8_t)fn); }
void pck_pci_remove_bus(unsigned first, unsigned last) { registry_pci_remove_bus((uint8_t)first, (uint8_t)last); }
void pck_inventory_changed(void) { registry_inventory_changed(); }
const char *pck_claim_owner(bool io, uint32_t address)
{
    for (unsigned i = 0; i < registry_count(); i++) {
        const struct resource *r = registry_get(i);
        if (!r || r->state == RS_RELEASED || r->state == RS_DISCOVERED || r->state == RS_FIRMWARE || !r->owner) continue;
        if (r->type != (io ? RES_PORT : RES_MMIO)) continue;
        if (r->start <= address && address < r->end) return r->owner;
    }
    return 0;
}

/* --------------------------------------------------------- call 107 */
static struct ciuki_pccard_control *control_buffer;
int pccard_syscall(uint32_t address, uint32_t bytes)
{
    struct process *p = proc_current();
    if (bytes != sizeof(struct ciuki_pccard_control)) return -EINVAL;
    if (!p || address > UINT32_MAX - bytes || !ua_range(p->memory, address, bytes, PROT_READ | PROT_WRITE)) return -EFAULT;
    if (!control_buffer && !(control_buffer = kpages_alloc(sizeof(*control_buffer)))) return -ENOMEM;
    struct ciuki_pccard_control *c = control_buffer;
    int e = copy_from_user(c, address, 6 * sizeof(uint32_t));
    if (e) return e;
    if (c->version != CIUKI_PCCARD_VERSION || c->size != bytes) return -EINVAL;
    if (c->operation == CIUKI_PCCARD_STOP) {
        /* As USB safe removal (media_dev.c MEDIA_SAFE_REMOVE): the
         * interactive session or SYSTEM. */
        if (!security_device_session(p) && !security_device_system(p)) return -EACCES;
        c->result = pccard_kernel_stop(c->socket);
    } else if (c->operation != CIUKI_PCCARD_QUERY) {
        return -EINVAL;
    } else c->result = 0;
    pccard_kernel_query(&c->info);
    return copy_to_user(address, c, sizeof(*c));
}
