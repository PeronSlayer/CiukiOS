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
 *                  on an ISA line (round 2) one exclusive claim per line
 *                  and the port's handler; the autoprobe's line states
 *                  (arch/irq_autoprobe.c);
 *   space          the busy check of Linux's iomem/ioport trees made from
 *                  the e820 map, the kernel, the legacy video and ROM areas
 *                  (arch/x86/kernel/probe_roms.c), [0xfec00000, 4 GiB), every
 *                  inventoried function's BARs and ROM except those the port
 *                  owns, and the registry's claims; the port's own ranges
 *                  become registry claims. */
#include "../../../shared/device_text.h"
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/arch.h>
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
#include <ciuki/system_settings.h>
#include <ciuki/com.h>
#include <ciuki/ata.h>
#include <ciuki/storage.h>
#include <ciuki/timing.h>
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
    pcp_irq_fn fn; void *cookie; unsigned irq; int claim; gen_t generation; char owner[24]; bool used, isa, shared;
} members[MEMBERS];
/* The qualified PCI lines pcp_pci_irq handed out: their members are
 * shared-chain members. Every other line is an ISA line (round 2). */
static uint16_t pci_lines;
/* Chain callback: the member is found by its owner name (each Linux
 * request_irq has its own); interrupts are off, as Linux handlers expect. */
static bool chain_member(unsigned irq, const char *owner)
{
    for (unsigned i = 0; i < MEMBERS; i++) {
        struct member *m = &members[i];
        if (m->used && !m->isa && m->irq == irq && !strncmp(m->owner, owner, sizeof(m->owner)))
            return m->fn(irq, m->cookie);
    }
    return false;
}
static bool proof_idle(int h, gen_t g) { (void)h; (void)g; return true; }
/* ISA lines (round 2): one exclusive registry claim per line for as long
 * as the port has members on it, the port's dispatcher as the line's
 * handler (irq_set_handler, as the ISA drivers com.c and audio/backend.c
 * install theirs), unmasked while held (Linux __setup_irq ->
 * irq_startup), masked when the last member leaves (free_irq ->
 * irq_shutdown). Edge lines: trap.c sends the EOI after the handler. */
static struct isa_line { int claim; gen_t generation; unsigned members; } isa_lines[16];
static void isa_dispatch(struct trap_frame *tf)
{
    unsigned irq = tf->vector - 0x20;
    for (unsigned i = 0; i < MEMBERS; i++) {
        struct member *m = &members[i];
        if (m->used && m->isa && m->irq == irq) (void)m->fn(irq, m->cookie);
    }
}
static int isa_attach(struct member *m)
{
    struct isa_line *l = &isa_lines[m->irq];
    if (l->members) {
        for (unsigned i = 0; i < MEMBERS; i++)
            if (members[i].used && members[i].isa && members[i].irq == m->irq && !members[i].shared) return -EBUSY;
        if (!m->shared) return -EBUSY;
        m->used = true; l->members++;
        return 0;
    }
    if (m->irq == 2 || irq_handler_present(m->irq)) return -EBUSY;
    char name[24];
    ksnprintf(name, sizeof(name), "pccard-isa%u", m->irq);
    int h = registry_claim(RES_IRQ, m->irq, m->irq + 1, name, false);
    if (h < 0) return -EBUSY;
    const struct resource *r = registry_get((unsigned)h);
    gen_t g = r ? r->generation : 0;
    if (registry_activate(h, g)) { (void)registry_release(h, g); return -EBUSY; }
    l->claim = h; l->generation = g; l->members = 1;
    m->used = true;
    irq_set_handler(m->irq, isa_dispatch);
    pic_unmask(m->irq);
    return 0;
}
static void isa_detach(struct member *m)
{
    struct isa_line *l = &isa_lines[m->irq];
    uint32_t f = irq_save();
    m->used = false;
    bool last = l->members && !--l->members;
    if (last) { pic_mask(m->irq); irq_set_handler(m->irq, 0); }
    irq_restore(f);
    if (last && !registry_quiesce(l->claim, l->generation, proof_idle)) (void)registry_release(l->claim, l->generation);
}
int pcp_irq_attach(unsigned irq, pcp_irq_fn fn, void *cookie, const char *owner, bool shared)
{
    if (!irq || irq >= 16) return -EINVAL;
    unsigned slot = 0;
    while (slot < MEMBERS && members[slot].used) slot++;
    if (slot == MEMBERS) return -ENOMEM;
    struct member *m = &members[slot];
    *m = (struct member){ .fn = fn, .cookie = cookie, .irq = irq, .claim = -1, .shared = shared,
                          .isa = !(pci_lines & (1u << irq)) };
    ksnprintf(m->owner, sizeof(m->owner), "pccard-%s", owner);   /* devices.c: the port's leases */
    if (m->isa) {
        int e = isa_attach(m);
        if (e) klog("[pccard] isa irq %u member %s refused error=%d", irq, m->owner, e);
        return e;
    }
    if (!shared) return -EBUSY;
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
        if (m->isa) { isa_detach(m); return; }
        int e = irq_chain_remove(irq, chain_member, m->owner);
        if (e && e != -ENOENT) klog("[pccard] irq %u member %s removal error=%d", irq, m->owner, e);
        m->used = false;
        if (!registry_quiesce(m->claim, m->generation, proof_idle)) (void)registry_release(m->claim, m->generation);
        return;
    }
}
/* The autoprobe's lines (Linux "!desc->action"): no handler and no live
 * registry claim, so a line a driver reserved but has not opened yet is
 * left alone too. */
uint32_t pcp_irq_probe_lines(void)
{
    uint16_t lines = irq_probe_unused();
    for (unsigned i = 0; i < registry_count(); i++) {
        const struct resource *r = registry_get(i);
        if (r && r->type == RES_IRQ && r->state != RS_RELEASED && r->start < 16)
            for (uint32_t l = r->start; l < r->end && l < 16; l++) lines &= (uint16_t)~(1u << l);
    }
    return lines;
}
void pcp_irq_probe_startup(uint32_t lines, bool autodetect) { irq_probe_start((uint16_t)lines, autodetect); }
uint32_t pcp_irq_probe_autodetect(void) { return irq_probe_autodetect(); }
uint32_t pcp_irq_probe_waiting(void) { return irq_probe_waiting(); }
void pcp_irq_probe_shutdown(uint32_t lines) { irq_probe_stop((uint16_t)lines); }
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
    if (p && p->irq_pin && pci_irq_routed(p)) { if (p->irq_line < 16) pci_lines |= (uint16_t)(1u << p->irq_line); return p->irq_line; }
    for (unsigned i = 0; !p && i < pci_count(); i++) {
        const struct pci_func *b = pci_get(i);
        if (!b || (b->header_type & 0x7f) != 2) continue;
        uint32_t buses = pcp_config_read(b->bus, (unsigned)b->dev << 3 | b->fn, 0x18, 4);
        unsigned sec = (buses >> 8) & 255, sub = (buses >> 16) & 255;
        if (sec && bus >= sec && bus <= sub && b->irq_pin && pci_irq_routed(b)) {
            if (b->irq_line < 16) pci_lines |= (uint16_t)(1u << b->irq_line);
            return b->irq_line;
        }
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
/* arch/sleep.c (round 2): a bus behind a CardBus bridge the port drives. */
bool pccard_card_bus(unsigned bus)
{
    for (unsigned i = 0; i < managed_count; i++)
        if (managed_bus_lo[i] && bus >= managed_bus_lo[i] && bus <= managed_bus_hi[i]) return true;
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
bool pcp_space_lease(int slot,int *claim,uint32_t *generation)
{
    if(!claim || !generation || slot<0 || slot>=CLAIMS || !claim_generation[slot] ||
       !registry_valid(claim_handle[slot],claim_generation[slot])) return false;
    *claim=claim_handle[slot];*generation=claim_generation[slot];return true;
}
void pcp_space_release(int slot)
{
    if (slot < 0 || slot >= CLAIMS || !claim_generation[slot]) return;
    int h = claim_handle[slot]; gen_t g = claim_generation[slot];
    claim_generation[slot] = 0;
    if (!registry_quiesce(h, g, proof_idle)) (void)registry_release(h, g);
}
/* ------------------------------------------ 16-bit card UARTs (round 2) */
/* serial8250.c: serial_cs's UARTs on the COM driver, borrowing the claim
 * of the I/O window the port holds for the card (pcp_space_claim slot). */
int pcp_serial_add(unsigned iobase, unsigned irq, bool pci, unsigned clock, int lease)
{
    if (lease < 0 || lease >= CLAIMS || !claim_generation[lease]) return -EBUSY;
    return com_pccard_add(iobase, irq, pci, clock, claim_handle[lease], claim_generation[lease]);
}
void pcp_serial_remove(int line) { com_pccard_remove((unsigned)line); }
void pcp_serial_suspend(int line) { com_pccard_suspend((unsigned)line); }
void pcp_serial_resume(int line) { (void)com_pccard_resume((unsigned)line); }
/* --------------------------------------------- PC Card ATA (round 2) */
/* platform.h pcp_ata_*: pata_pcmcia's ports as a channel of the ATA layer
 * (drivers/ata.c ata_hotplug_*), its units removable drives of the storage
 * layer (as USB mass storage: storage_add_removable). The command block and
 * the control register lie in the card's I/O windows, which this port
 * holds; the line is the card's, a member through pcp_irq_attach. An 8-bit
 * card (pata_pcmcia's pcmcia_8bit_port_ops) moves each data word as two
 * byte cycles of the data register (ata_data_xfer_8bit). */
struct pck_ata { struct ata_channel *c; uint16_t base; unsigned irq; bool bits8, member, published[ATA_DEVICES]; };
static uint8_t pa_in8(void *x, uint16_t p) { (void)x; return (uint8_t)pcp_port_read(p, 1); }
static void pa_out8(void *x, uint16_t p, uint8_t v) { (void)x; pcp_port_write(p, 1, v); }
static uint16_t pa_in16(void *x, uint16_t p)
{
    struct pck_ata *a = x;
    if (a->bits8 && p == a->base) { uint16_t lo = (uint16_t)pcp_port_read(p, 1); return (uint16_t)(lo | pcp_port_read(p, 1) << 8); }
    return (uint16_t)pcp_port_read(p, 2);
}
static void pa_out16(void *x, uint16_t p, uint16_t v)
{
    struct pck_ata *a = x;
    if (a->bits8 && p == a->base) { pcp_port_write(p, 1, v & 0xff); pcp_port_write(p, 1, v >> 8); return; }
    pcp_port_write(p, 2, v);
}
static uint64_t pa_now(void *x) { (void)x; return deadline_after_ms(0); }
static uint64_t pa_deadline(void *x, uint64_t d) { (void)x; return d; }
static int pa_delay(void *x, uint32_t us) { (void)x; return udelay(us); }
static void pa_insw(void *x, uint16_t p, void *b, uint32_t words) { for (uint32_t i = 0; i < words; i++) ((uint16_t *)b)[i] = pa_in16(x, p); }
static void pa_outsw(void *x, uint16_t p, const void *b, uint32_t words) { for (uint32_t i = 0; i < words; i++) pa_out16(x, p, ((const uint16_t *)b)[i]); }
static const struct ata_port_ops pa_ops = { pa_in8, pa_out8, pa_in16, pa_out16, pa_now, pa_deadline, pa_delay, pa_insw, pa_outsw };
static bool pa_member(unsigned irq, void *cookie) { (void)irq; return ata_hotplug_irq(((struct pck_ata *)cookie)->c); }
/* IDENTIFY's ATA strings again (word = two characters, the first in the
 * high byte, space padded) from what the layer keeps of them. */
static void ata_string(uint16_t *words, unsigned count, const char *text)
{
    for (unsigned i = 0; i < count; i++) {
        char hi = text && text[2 * i] ? text[2 * i] : ' ';
        char lo = text && text[2 * i] && text[2 * i + 1] ? text[2 * i + 1] : ' ';
        words[i] = (uint16_t)((uint8_t)hi << 8 | (uint8_t)lo);
    }
}
void *pcp_ata_add(unsigned cmd, unsigned ctl, unsigned irq, bool bits8, struct pcp_ata_unit units[2], int *error)
{
    *error = 0;
    if (!cmd || cmd > 0xfff8 || !ctl || ctl > 0xffff || !irq || irq >= 16) { *error = -EINVAL; return 0; }
    struct pck_ata *a = kpages_alloc(sizeof(*a));
    if (!a) { *error = -ENOMEM; return 0; }
    int slot = ata_hotplug_slot();
    if (slot < 0) { kpages_free(a, sizeof(*a)); klog("[pccard] ata: no free channel"); *error = -EBUSY; return 0; }
    struct ata_channel *c = ata_hotplug_channel((unsigned)slot);
    if (!a || !c) { if (a) kpages_free(a, sizeof(*a)); *error = -ENOMEM; return 0; }
    memset(a, 0, sizeof(*a));
    a->c = c; a->base = (uint16_t)cmd; a->irq = irq; a->bits8 = bits8;
    int e = ata_hotplug_init(c, (unsigned)slot, &pa_ops, a, (uint16_t)cmd, (uint16_t)ctl, irq);
    char owner[12];
    ksnprintf(owner, sizeof(owner), "ata%d", slot);
    if (!e) { e = pcp_irq_attach(irq, pa_member, a, owner, true); a->member = !e; }
    int found = e ? e : ata_hotplug_discover(c);
    if (found <= 0) {
        *error = found < 0 ? -EIO : -ENODEV;
        pcp_ata_remove(a, true);
        return 0;
    }
    for (unsigned u = 0; u < 2; u++) {
        const struct ata_device *d = &c->devices[u];
        units[u].present = d->identified; units[u].atapi = d->atapi;
        memset(units[u].id, 0, sizeof(units[u].id));
        if (!d->identified) continue;
        ata_string(units[u].id + 10, 10, d->serial);
        ata_string(units[u].id + 23, 4, d->firmware);
        ata_string(units[u].id + 27, 20, d->model);
    }
    return a;
}
int pcp_ata_start(void *channel, const bool keep[2])
{
    struct pck_ata *a = channel;
    int e = ata_hotplug_start(a->c, keep);
    if (e) return e;
    struct storage *s = storage_get();
    for (unsigned u = 0; u < ATA_DEVICES; u++) {
        struct ata_device *d = &a->c->devices[u];
        if (!keep[u] || !d->identified || d->block.quarantined) continue;
        if (d->atapi) { klog("[pccard] ata%u unit=%u packet device not published", a->c->index, u); continue; }
        int r = s ? storage_add_removable(s, &d->block) : -ENODEV;
        if (!r) { (void)storage_activate_removable(s, &d->block); a->published[u] = true; }
        char model[41]; device_text_token(model, sizeof(model), d->model, 40);
        klog("[pccard] ata%u unit=%u model=%s removable drive=%d", a->c->index, u, model, r);
    }
    return 0;
}
int pcp_ata_prepare_stop(void *const *channels, unsigned count)
{
    struct storage *s = storage_get();
    if (!s) return 0;                  /* no published devices without storage */
    vfs_lock(&s->vfs, 0);
    int e = 0;
    uint32_t mask = 0;
    /* VFS cannot wait for an additional drive after retaining an earlier
     * reservation. Collect ALL units/channels before acquiring any drive. */
    for (unsigned d = 0; d < 26; d++) if (s->volumes[d].removable)
        for (unsigned i = 0; i < count; i++) {
            struct pck_ata *a = channels[i];
            for (unsigned u = 0; u < ATA_DEVICES; u++)
                if (a->published[u] && s->volumes[d].part.parent == &a->c->devices[u].block) mask |= 1u << d;
        }
    vfs_tag_locked(&s->vfs, "mount"); vfs_site_locked(&s->vfs, "mount");
    vfs_reserve_locked(&s->vfs, mask);
    /* Every reference check, then every flush/clean flag, before the first
     * withdrawal. The full reservation set excludes new readers/mutations
     * through the unlocked I/O phases and the no-refusal commit. */
    for (unsigned i = 0; i < count && !e; i++) {
        struct pck_ata *a = channels[i];
        for (unsigned u = 0; u < ATA_DEVICES && !e; u++)
            if (a->published[u]) e = storage_preflight_removable_locked(s, &a->c->devices[u].block);
    }
    for (unsigned i = 0; i < count && !e; i++) {
        struct pck_ata *a = channels[i];
        for (unsigned u = 0; u < ATA_DEVICES && !e; u++) if (a->published[u]) {
            e = storage_prepare_removable_locked(s, &a->c->devices[u].block);
        }
    }
    if (!e) for (unsigned i = 0; i < count; i++) {
        struct pck_ata *a = channels[i];
        for (unsigned u = 0; u < ATA_DEVICES; u++) if (a->published[u]) {
            storage_commit_removable_locked(s, &a->c->devices[u].block);
            a->published[u] = false;
        }
    }
    vfs_unlock(&s->vfs);
    return e;
}
void pcp_ata_remove(void *channel, bool surprise)
{
    struct pck_ata *a = channel;
    if (!a) return;
    /* The void libata remove callback has committed to freeing its host.
     * Only pccard_stop may veto, before reaching this point. A published
     * device here was not prepared: expire it even when SS_DETECT belongs
     * to a newly inserted replacement. Never issue old-media writes. */
    (void)surprise;
    struct storage *s = storage_get();
    for (unsigned u = 0; u < ATA_DEVICES; u++) if (a->published[u]) {
        if (s) (void)storage_remove_removable(s, &a->c->devices[u].block, true);
        a->published[u] = false;
    }
    /* Stop preparation already flushed every device. The low-level true
     * mode cancels/drains without another command, for orderly teardown
     * as well as loss. It does not generate a user-visible removal reason. */
    ata_hotplug_remove(a->c, true);
    if (a->member) pcp_irq_detach(a->irq, a);
    a->member = false;
    /* ata_hotplug_remove retains a channel whose request queue did not
     * drain. Its port_ctx still points at this object (including the
     * 8-bit data accessors); keep both alive until the next boot. */
    if (!a->c->hotplug_free) {
        klog("[pccard] ata%u: busy removal retains platform context", a->c->index);
        return;
    }
    kpages_free(a, sizeof(*a));
}
int pcp_ata_suspend(void *channel) { return ata_hotplug_suspend(((struct pck_ata *)channel)->c); }
int pcp_ata_resume(void *channel) { return ata_hotplug_resume(((struct pck_ata *)channel)->c); }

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

/* ---------------------------------------------- Global Settings */
bool pcp_memory_window(uint32_t *start, uint32_t *end)
{
    const struct system_pccard *c = system_pccard_settings ? system_pccard_settings() : 0;
    if (!c || !c->manual) return false;
    *start = c->start; *end = c->end;
    return true;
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
