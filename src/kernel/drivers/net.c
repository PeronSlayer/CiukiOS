#include <ciuki/system_settings.h>
/* Bounded NIC ownership, packet queues and thread service.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/task.h>
#include <ciuki/net.h>
#include <ciuki/power_sleep.h>
#include <ciuki/net_control.h>
#include <ciuki/timing.h>
#include <ciuki/net_bridge.h>
#include <ciuki/netlog.h>
#include <ciuki/kpages.h>
#include "net_sis900.h"
#include "netlinux/resource.h"
const struct netif_driver *nlc_extra_match(const struct pci_func *) __attribute__((weak));
void nlc_native_publish_ports(struct netif *) __attribute__((weak));
int nlc_isa_attach(struct netif *,const struct net_io *) __attribute__((weak));
void nlc_isa_mask_fault(struct netif *) __attribute__((weak));

#define NET_EIO 5
#define NET_EBUSY 16
#define NET_ENODEV 19
/* fx-bootmap (Linux driver model): each NIC's record (about 26 KB with its
 * packet queues) is a zeroed NORMAL page run taken when the device is
 * attached or registered, charged to MM_NET as the image's net BSS region
 * was, and kept for the boot (a failed or quarantined device stays listed).
 * A slot is published before device_count covers it, so the IRQ walk never
 * sees an empty slot. Never image storage in the 16 MiB boot map. */
static struct netif *devices[NETIF_MAX];
/* External ISA names belong to the registration table, not the module-facing netif layout. */
static char external_isa_instances[NETIF_MAX][96];
static unsigned device_count;
static bool initialized, shutting_down, net_sleeping;
static struct task *worker;
static bool input_active;
static struct kmutex registration_mutex;
int net_stack_init(void) __attribute__((weak));
void net_stack_driver_start(void) __attribute__((weak));
bool net_stack_driver_service(void) __attribute__((weak)); /* true: frames still queued */
void net_stack_address(unsigned, uint32_t *) __attribute__((weak));
static net_input_fn input;
static void *input_cookie;
/* fx-11: the worker sleeps on this queue. The IRQ handler, a transmit, a
 * new device and shutdown wake it; a deadline bounds every sleep. */
static struct kwait worker_wait;
static bool worker_wait_ready, worker_kicked;
static struct net_worker_stats worker_stats;
/* f6-11 BEGIN: exclusive Ethernet type tap, independent of native ingress.
 * Serialized registration, revocation before waiting, no device mutex held
 * across the callback. The bridge callback must not unregister itself. */
static struct {
    net_bridge_tap_fn fn;
    void (*work)(struct netif *, void *);
    void *cookie; uint16_t type; bool active;
} bridge_tap;
/* Notification only under the NIC mutex: no bridge owner/driver lock cycle. */
static void bridge_tap_changed(struct netif *d) { d->bridge_epoch++; }
int net_bridge_tap_worker_register(void (*work)(struct netif *, void *), void *cookie)
{
    kmutex_lock(&registration_mutex);
    int e = !bridge_tap.fn || bridge_tap.cookie != cookie ? -NET_ENODEV : 0;
    if (!e) { uint32_t flags = irq_save(); bridge_tap.work = work; irq_restore(flags); }
    kmutex_unlock(&registration_mutex); return e;
}
static void bridge_tap_work(struct netif *d)
{
    uint32_t flags = irq_save();
    void (*work)(struct netif *, void *) = bridge_tap.work;
    if (!bridge_tap.fn || !work) { irq_restore(flags); return; }
    void *cookie = bridge_tap.cookie; bridge_tap.active = true; irq_restore(flags);
    work(d, cookie);
    flags = irq_save(); bridge_tap.active = false; irq_restore(flags);
}
int net_bridge_tap_register(uint16_t type, net_bridge_tap_fn fn, void *cookie)
{
    if (type != BRIDGE_IPX_TYPE || !fn) return -EINVAL;
    kmutex_lock(&registration_mutex);
    int e = shutting_down ? -NET_ENODEV : bridge_tap.fn ? -NET_EBUSY : 0;
    if (!e) {
        uint32_t flags = irq_save();
        bridge_tap.cookie = cookie; bridge_tap.type = type; bridge_tap.fn = fn;
        irq_restore(flags);
    }
    kmutex_unlock(&registration_mutex); return e;
}
void net_bridge_tap_unregister(net_bridge_tap_fn fn, void *cookie)
{
    kmutex_lock(&registration_mutex);
    if (bridge_tap.fn == fn && bridge_tap.cookie == cookie) {
        uint32_t flags = irq_save(); bridge_tap.fn = 0; bridge_tap.work = 0; irq_restore(flags);
        while (bridge_tap.active) task_sleep_ms(1);
        bridge_tap.cookie = 0; bridge_tap.type = 0;
    }
    kmutex_unlock(&registration_mutex);
}
static bool bridge_tap_frame(struct netif *d, const struct net_packet *p)
{
    uint32_t flags = irq_save();
    net_bridge_tap_fn fn = bridge_tap.fn;
    /* All four IPX formats share this exclusive protocol tap. Non-IPX 802.3
     * frames continue to the native classifier. Full validation is in bridge. */
    unsigned type=p->length>=14 ? ((unsigned)p->data[12]<<8)|p->data[13] : 0;
    bool ipx=type==bridge_tap.type || (type<=1500 && p->length>=16 &&
        ((p->data[14]==255 && p->data[15]==255) ||
         (p->length>=17 && !memcmp(p->data+14,"\xe0\xe0\x03",3)) ||
         (p->length>=22 && !memcmp(p->data+14,"\xaa\xaa\x03\0\0\0\x81\x37",8))));
    if (!fn || p->length < 14 || !ipx) {
        irq_restore(flags); return false;
    }
    void *cookie = bridge_tap.cookie; bridge_tap.active = true; irq_restore(flags);
    fn(d, p->data, p->length, cookie);
    flags = irq_save(); bridge_tap.active = false; irq_restore(flags);
    return true;
}
/* f6-11 END: bridge tap. */
static bool native_destination(const struct netif *d, const struct net_packet *p)
{
    return !d->promiscuous || (p->length >= 14 &&
        ((p->data[0] & 1) || !memcmp(p->data, d->address, 6)));
}
static struct netif *proof_device;
static const struct netif_driver *const net_drivers[] = {
    &net_e100, &net_rtl8139, &net_ne2000, &net_e1000, &net_pcnet,
    &net_tulip, &net_3c90x, &net_rhine, &net_sis900, &net_forcedeth, &net_r8169
};
static const struct netif_driver *find_driver(const struct pci_func *p)
{
    const struct netif_driver *extra=nlc_extra_match ? nlc_extra_match(p) : 0;
    if(extra && system_admit(system_pci_id(p->bus,p->dev,p->fn),extra->name))return extra;
    for (unsigned i = 0; i < ARRAY_SIZE(net_drivers); i++)
        if (net_drivers[i]->match(p) && system_admit(system_pci_id(p->bus, p->dev, p->fn), net_drivers[i]->name)) return net_drivers[i];
    return 0;
}
/* The installed binary path cannot claim a device handled by native code,
 * including a native owner disabled by the current hardware profile. */
bool net_native_preferred(const struct pci_func *p)
{
    if(!p) return false;
    if(nlc_extra_match && nlc_extra_match(p)) return true;
    for(unsigned i=0;i<ARRAY_SIZE(net_drivers);i++) if(net_drivers[i]->match(p)) return true;
    return false;
}

uint32_t net_read(struct netif *d, unsigned reg, unsigned width)
{
    if (d->mmio) {
        if (width != 4 || (reg & 3) || reg > d->driver->aperture - 4) { d->fault_pending = true; return UINT32_MAX; }
        return d->io.read_mmio(d->io.cookie, d->mmio, reg);
    }
    return d->io.read(d->io.cookie, d->base + reg, width);
}
void net_write(struct netif *d, unsigned reg, uint32_t value, unsigned width)
{
    if (d->mmio) {
        if (width != 4 || (reg & 3) || reg > d->driver->aperture - 4) { d->fault_pending = true; return; }
        d->io.write_mmio(d->io.cookie, d->mmio, reg, value);
    }
    else d->io.write(d->io.cookie, d->base + reg, value, width);
}
void net_dma_barrier(void) { __asm__ volatile("" ::: "memory"); }
unsigned net_take_pending(struct netif *d)
{
    uint32_t f = irq_save(); unsigned pending = d->pending; d->pending = 0;
    irq_restore(f); return pending;
}
bool net_expired(struct netif *d, uint64_t deadline)
{ return (int64_t)(d->io.now(d->io.cookie) - deadline) >= 0; }
void net_tx_complete(struct netif *d, unsigned slot, bool ok)
{
    if (!d->tx_used[slot]) return;
    d->tx_used[slot] = false;
    if (ok) { d->stats.tx_completed++; d->stats.tx_bytes += d->tx_length[slot]; }
    else d->stats.tx_errors++;
}
void net_mac_text(const uint8_t address[6], char text[18])
{
    ksnprintf(text, 18, "%02x:%02x:%02x:%02x:%02x:%02x", address[0], address[1],
              address[2], address[3], address[4], address[5]);
}
const char *net_link_text(enum net_link state)
{ return state == NET_LINK_UP ? "up" : state == NET_LINK_DOWN ? "down" : "unknown"; }
/* fx-idlework2: /dev/net readiness (net_dev.c net_poll_events). Every
 * transition of what NET_GET_STATE reports moves this serial and wakes
 * poll() waiters: the adapter records below (start, link, quarantine,
 * stop, NDIS publication), suspend/resume, the administrative state and
 * the stack's address (lwip/stack.c). Frame counters do not move it. */
/* fx-pollherd round 2: /dev/net's own poll head (ciuki/pollwait.h). */
#include <ciuki/pollwait.h>
static struct poll_head state_poll;
struct poll_head *net_state_poll_head(void) { return &state_poll; }
static uint32_t state_serial = 1;
uint32_t net_state_serial(void) { return __atomic_load_n(&state_serial, __ATOMIC_ACQUIRE); }
void net_state_changed(void)
{
    __atomic_add_fetch(&state_serial, 1u, __ATOMIC_RELEASE);
    if (net_poll_publish) net_poll_publish(&state_poll, POLLIN);
}
static void record(struct netif *d)
{
    net_state_changed();
    char mac[18]; net_mac_text(d->address, mac);
    klog("[net] driver=%s mac=%s link=%s irq=%u mode=%s state=%s reason=%s",
         d->driver->name, mac, net_link_text(d->link), d->pci.irq_line,
         d->irq_attached && !d->irq_fallback ? "irq" : "poll", d->quarantined ? "quarantined" :
         d->running ? "running" : "stopped", d->reason);
}
static uint32_t pci_read_config(struct netif *d, const struct pci_func *p, unsigned reg)
{
    uint32_t f = irq_save();
    d->io.write(d->io.cookie, 0xcf8, 0x80000000u | (uint32_t)p->bus << 16 |
                (uint32_t)p->dev << 11 | (uint32_t)p->fn << 8 | (reg & ~3u), 4);
    uint32_t v = d->io.read(d->io.cookie, 0xcfc, 4);
    irq_restore(f); return v;
}
static int pci_command(struct netif *d, uint16_t command)
{
    if(d->isa)return 0;
    uint32_t f = irq_save();
    const struct pci_func *p = &d->pci;
    d->io.write(d->io.cookie, 0xcf8, 0x80000000u | (uint32_t)p->bus << 16 |
                (uint32_t)p->dev << 11 | (uint32_t)p->fn << 8 | 4, 4);
    /* Never echo write-one-to-clear PCI Status. */
    d->io.write(d->io.cookie, 0xcfc, command, 2);
    uint16_t got = d->io.read(d->io.cookie, 0xcfc, 2);
    irq_restore(f); return got == command ? 0 : -NET_EIO;
}
static bool power_d0(struct netif *d)
{
    if (!(pci_read_config(d, &d->pci, 4) & (1u << 20))) return true;
    unsigned pos = pci_read_config(d, &d->pci, 0x34) & 0xff;
    uint64_t seen = 0;
    for (unsigned n = 0; pos && n < 48; n++) {
        if (pos < 0x40 || pos > 0xfc || (pos & 3)) return false;
        uint64_t bit = (uint64_t)1 << ((pos - 0x40) / 4);
        if (seen & bit) return false;
        seen |= bit;
        uint32_t cap = pci_read_config(d, &d->pci, pos);
        if ((cap & 0xff) == 1) return pos <= 0xf8 && !(pci_read_config(d, &d->pci, pos + 4) & 3);
        pos = (cap >> 8) & 0xff;
    }
    return !pos;
}
static struct netif *netif_slot(unsigned slot)
{
    if (slot >= NETIF_MAX) return 0;
    if (!devices[slot]) devices[slot] = kpages_alloc_owner(sizeof(struct netif), MM_NET);
    /* Published before the caller extends device_count (the IRQ walk). */
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
    return devices[slot];
}
static bool routed(struct netif *d)
{
    if(d->isa)return d->pci.irq_line>2 && d->pci.irq_line<16;
    return pci_irq_routed(&d->pci);
}
static bool irq_handler(unsigned irq, const char *owner)
{
    for (unsigned i = 0; i < device_count; i++)
        if (devices[i]->pci.irq_line == irq && !strncmp(devices[i]->owner, owner, sizeof(devices[i]->owner)))
            return netif_irq(devices[i]);
    return false;
}
bool netif_irq(struct netif *d)
{
    if (!d || !d->driver) return false;
    bool active = d->ready && d->running && !d->stopping && !d->quarantined && !d->suspended;
    /* Stop/suspend revoke service before masking the device. An attached
     * member still owns its registers and must drain a pending source. */
    if (!active && !d->irq_attached) return false;
    struct irq_stamp start = irq_budget_stamp();
    bool handled = d->driver->interrupt(d);
    if (handled) { if (active) d->irq_pending = true; d->stats.interrupts++; }
    /* fx-11: the driver masked the NIC; only the worker's pass unmasks it. */
    if (handled && active && worker_wait_ready) kwait_wake_irq(&worker_wait, true);
    struct irq_elapsed elapsed = irq_budget_elapsed(start);
    uint64_t us = elapsed.us;
    if (us > d->stats.max_irq_us) d->stats.max_irq_us = us;
    if (elapsed.smi_attributed) d->stats.smi_attributed++;
    /* Keep isolated samples visible. Three actual work overruns in 100 ms
     * no longer quarantine a working adapter (img34 QEMU end-to-end: a 6 MB
     * scp under host load quarantined the e100 for good): the NIC is masked
     * and serviced by the worker's poll, as for missed interrupts. Windows
     * NDIS never disables an adapter for interrupt latency. Registry, I/O and
     * link faults still quarantine. */
    if (elapsed.work_us > 50) d->stats.budget_violations++;
    if (irq_budget_fault(&d->irq_budget, elapsed, 50)) d->budget_poll = true;
    return handled;
}
/* fx-cardbus round 2: a PC Card NIC's member is the PC Card port's. */
static int irq_detach(struct netif *d)
{
    if (d->pccard) return d->pccard_irq ? d->pccard_irq(d, false) : 0;
    return irq_chain_remove(d->pci.irq_line, irq_handler, d->owner);
}
static bool idle_proof(int handle, gen_t generation)
{
    (void)handle; (void)generation;
    return proof_device && !proof_device->running && !proof_device->irq_attached &&
           !proof_device->servicing && !proof_device->quarantined;
}
static void quarantine_locked(struct netif *d, const char *reason)
{
    if (d->quarantined) return;
    d->quarantined = d->stopping = true; d->ready = d->running = false;
    d->link = NET_LINK_DOWN; d->reason = reason; d->stats.quarantines++;
    bridge_tap_changed(d); /* bounded worker drains after the NIC mutex */
    if(d->external_owner) {
        if(d->external_fault) d->external_fault(d,reason);
        d->queue_count=0;record(d);return;
    }
    /* Mask sources and revoke PCI bus mastering, but never reset or release
     * buffers after fault. Neither write by itself is an idle proof. */
    if (d->touched) {
        d->driver->irq_enable(d, false);
        (void)pci_command(d, (d->saved_command | (d->mmio_phys ? 2u : 1u)) & ~4u);
    }
    if (d->irq_attached && !irq_detach(d)) d->irq_attached = false;
    for (unsigned i = 0; i < 3; i++) if (d->claims[i] >= 0)
        registry_quarantine(d->claims[i], d->claim_generation[i]);
    if(d->isa && nlc_isa_mask_fault)nlc_isa_mask_fault(d);
    if(d->isa)for(unsigned i=0;i<3;i++)if(d->isa_claims[i]>=0)
        registry_quarantine(d->isa_claims[i],d->isa_generations[i]);
    d->queue_count = 0;
    record(d);
}
void netif_quarantine(struct netif *d, const char *reason)
{
    if (!d || !d->driver) return;
    kmutex_lock(&d->mutex); quarantine_locked(d, reason); kmutex_unlock(&d->mutex);
}
static int stop_locked(struct netif *d)
{
    if (d->quarantined) return -NET_EIO;
    d->stopping = true; d->ready = false;
    bridge_tap_changed(d);
    if(d->external_owner) {
        int result=d->driver->stop(d);
        if(result==-EAGAIN || result==-NET_EBUSY) return result;
        if(result) { quarantine_locked(d,"stop_unproved");return result; }
        d->running=false;d->link=NET_LINK_DOWN;d->queue_count=0;record(d);return 0;
    }
    if (d->touched) {
        d->driver->irq_enable(d, false);
        if (d->driver->stop(d)) { quarantine_locked(d, "stop_unproved"); return -NET_EIO; }
    }
    d->running = false;
    for (unsigned i = 0; i < 4; i++) net_tx_complete(d, i, false);
    if (d->irq_attached) {
        if (irq_detach(d)) {
            quarantine_locked(d, "callback_unproved"); return -NET_EIO;
        }
        d->irq_attached = false;
    }
    if (d->touched && pci_command(d, d->saved_command)) {
        quarantine_locked(d, "command_restore"); return -NET_EIO;
    }
    if (d->mmio) {
        vmm_revoke_mmio((void *)d->mmio, d->driver->aperture); d->mmio = 0;
    }
    /* Latch the stop proof while ISA decoding is still active. Restoring
     * firmware's inactive PnP configuration removes the readable aperture. */
    if(d->isa && d->isa_restore) {
        if(d->driver_context || !d->driver->idle(d)) {
            quarantine_locked(d,"isa_stop_unproved");return -NET_EIO;
        }
        d->isa_stopped=true;
    }
    if(d->isa_restore && d->isa_restore(d->isa_cookie)) {
        quarantine_locked(d,"isa_restore_unproved");return -NET_EIO;
    }
    d->isa_restore=0;
    proof_device = d;
    for (unsigned i = 0; i < 3; i++) if (d->claims[i] >= 0) {
        const struct resource *r = registry_get(d->claims[i]);
        int err = !r || r->generation != d->claim_generation[i] ? -EINVAL : 0;
        if (!err && r->state == RS_CLAIMED) err = registry_activate(d->claims[i], d->claim_generation[i]);
        if (!err) err = registry_quiesce(d->claims[i], d->claim_generation[i], idle_proof);
        if (!err) err = registry_release(d->claims[i], d->claim_generation[i]);
        if (err) { proof_device = 0; quarantine_locked(d, "release_unproved"); return err; }
        d->claims[i] = -1;
    }
    proof_device = 0;
    if (d->dma_phys) {
        mm_release(d->dma_phys, d->driver->dma_pages, MM_NET);
        for (unsigned i = 0; i < d->driver->dma_pages; i++) pmm_free(d->dma_phys + i * PAGE_SIZE);
        d->dma_phys = 0; d->dma = 0;
    }
    d->queue_count = 0; d->link = NET_LINK_DOWN;
    net_state_changed();   /* fx-idlework2 */
    return 0;
}
int netif_stop(struct netif *d)
{
    if (!d || !d->driver) return -EINVAL;
    kmutex_lock(&d->mutex); int rc = stop_locked(d); kmutex_unlock(&d->mutex); return rc;
}
static bool valid_mac(const uint8_t mac[6])
{
    unsigned bits = 0; for (unsigned i = 0; i < 6; i++) bits |= mac[i];
    return bits && !(mac[0] & 1);
}
int netif_attach(struct netif *d, const struct pci_func *p, const struct net_io *io)
{
    if (!d || !p || !io || !io->read || !io->write || !io->now || !io->sleep || !io->delay) return -EINVAL;
    if (d->driver) return -NET_EBUSY; /* includes previous failed/quarantined attempts */
    memset(d, 0, sizeof(*d));
    for (unsigned i = 0; i < 3; i++) d->claims[i] = -1;
    kmutex_init(&d->mutex); d->pci = *p; d->io = *io; d->reason = "admission";
    d->driver = find_driver(p);
    if (!d->driver) return -NET_ENODEV;
    if (g_boot.flags & CBI_F_SAFE_MODE) { d->reason = "safe_mode"; return -NET_ENODEV; }
    unsigned bytes = d->driver->aperture;
    /* Intel table 3 specifies 32 bytes. QEMU's eepro100 PCI_IO_SIZE is
     * 64 bytes: retain its complete decoding aperture on validated twins. */
    if (d->driver == &net_e100 && (g_boot.flags & CBI_F_SMBIOS_QEMU)) bytes = 64;
    bool mmio = d->driver == &net_e1000 || d->driver == &net_forcedeth ||
        (d->driver == &net_r8169 && d->driver->bar==1) ||
        (nlc_extra_match && nlc_extra_match(p)==d->driver && !(p->bar[d->driver->bar]&1));
    unsigned decode = mmio ? 2 : 1;
    unsigned bar_index=nlc_netif_bar(d);
    uint32_t bar = bar_index<6 ? p->bar[bar_index] : 0, base = bar & (mmio ? ~15u : ~3u);
    bool valid_bar = mmio ? bar_index<6 && !(bar & 1) && ((bar & 6) == 0 || ((bar & 6) == 4 &&
        bar_index<5 && !p->bar[bar_index+1])) &&
        base >= PMM_MAX_PAGES * PAGE_SIZE && base <= UINT32_MAX - bytes && io->read_mmio && io->write_mmio :
        (bar & 1) && base <= 0x10000u - bytes;
    if ((p->header_type & 0x7f) || !valid_bar || (base & (bytes - 1)) || !base) {
        d->reason = "invalid_bar"; return -NET_ENODEV;
    }
    if (mmio) d->mmio_phys = base; else d->base = base;
    d->saved_command = p->command;
    if ((pci_read_config(d, p, 4) & 0xffff) != p->command || !power_d0(d) ||
        (!(p->command & decode) && (p->command & 4))) { d->reason = "firmware_state"; return -NET_EBUSY; }
    d->generation = gen_alloc(); if (!d->generation) return -ENOMEM;
    ksnprintf(d->owner, sizeof(d->owner), "net-%u", d->generation);
    bool intx = routed(d);
    uint32_t starts[3] = { base, p->irq_line, 0 }, ends[3] = { base + bytes, p->irq_line + 1u, 0 };
    const enum res_type types[3] = { mmio ? RES_MMIO : RES_PORT, RES_IRQ, RES_MMIO };
    int err = 0;
    for (unsigned i = 0; i < 2; i++) {
        if (i == 1 && !intx) continue;
        d->claims[i] = registry_claim(types[i], starts[i], ends[i], d->owner, i == 1);
        if (d->claims[i] < 0) {
            if (i == 1) { d->claims[i] = -1; intx = false; d->reason = "irq_unavailable"; continue; }
            err = d->claims[i]; d->claims[i] = -1; break;
        }
        d->claim_generation[i] = registry_get(d->claims[i])->generation;
    }
    if (!err && mmio) {
        d->mmio = vmm_map_mmio(base, bytes, true);
        if (!d->mmio) err = -ENOMEM;
    }
    if (!err && d->driver->dma_pages) {
        d->dma_phys = pmm_alloc_contig(d->driver->dma_pages);
        if (!d->dma_phys) err = -ENOMEM;
        else {
            mm_claim(d->dma_phys, d->driver->dma_pages, MM_NET);
            d->dma = P2V(d->dma_phys); memset(d->dma, 0, d->driver->dma_pages * PAGE_SIZE);
            d->claims[2] = registry_claim(RES_MMIO, d->dma_phys,
                d->dma_phys + d->driver->dma_pages * PAGE_SIZE, d->owner, false);
            if (d->claims[2] < 0) { err = d->claims[2]; d->claims[2] = -1; }
            else d->claim_generation[2] = registry_get(d->claims[2])->generation;
        }
    }
    /* Indexed/windowed idle probes write selectors, so claims must succeed
     * first. They never reset, start DMA or acknowledge firmware IRQs. */
    if (!err && (p->command & decode) && !d->driver->idle(d)) {
        d->reason = "firmware_active"; err = -NET_EBUSY;
    }
    for (unsigned i = 0; !err && i < 3; i++) if (d->claims[i] >= 0)
        err = registry_activate(d->claims[i], d->claim_generation[i]);
    if (!err) {
        d->touched = true;
        err = pci_command(d, (p->command | decode) & ~4u);
        if (!err) err = d->driver->init(d);
        if (!err) {
            uint8_t address[6]; d->driver->mac(d, address); memcpy(d->address, address, sizeof(address));
            if (!valid_mac(d->address)) err = -NET_EIO;
        }
        if (!err && d->driver->dma_pages) err = pci_command(d, p->command | decode | 4u);
        if (!err) err = d->driver->start(d);
        if (!err) {
            d->ready = d->running = true;
            if (intx) {
                int irq_err = irq_chain_add(p->irq_line, irq_handler, d->owner);
                d->irq_attached = !irq_err;
                if (irq_err) d->reason = "irq_unavailable";
            }
            d->driver->irq_enable(d, d->irq_attached);
        }
    }
    if (err) {
        if (!strncmp(d->reason, "admission", 10)) d->reason = "activation_failed";
        /* An init/start failure may leave unknown device work: retain pins.
         * Admission/allocation failures before touch have a safe rollback. */
        if (d->touched) netif_quarantine(d, "activation_failed");
        else (void)netif_stop(d);
        return err;
    }
    d->link = d->driver->link_state(d); d->link_deadline = io->now(io->cookie) + 1000;
    if (d->fault_pending) { netif_quarantine(d, "link_fault"); return -NET_EIO; }
    record(d); return 0;
}
int netif_attach_isa(struct netif *d,const struct netif_driver *driver,unsigned base,unsigned irq,
                     const struct net_io *io,void *cookie,int (*activate)(void *),int (*restore)(void *))
{
    if(!d || !driver || !io || !io->read || !io->write || !io->now || !io->sleep || !io->delay ||
       !driver->aperture || base<0x100 || base>65536-driver->aperture || irq<=2 || irq>=16 ||
       driver->dma_pages!=7 || !activate || !restore)return -EINVAL;
    if(d->driver)return -NET_EBUSY;
    if(g_boot.flags&CBI_F_SAFE_MODE)return -NET_ENODEV;
    memset(d,0,sizeof(*d));for(unsigned i=0;i<3;i++)d->claims[i]=-1;
    kmutex_init(&d->mutex);d->driver=driver;d->io=*io;d->base=base;d->pci.irq_line=irq;
    for(unsigned i=0;i<3;i++)d->isa_claims[i]=-1;
    d->isa=true;d->isa_cookie=cookie;d->reason="isa_admission";
    d->generation=gen_alloc();if(!d->generation)return -ENOMEM;
    ksnprintf(d->owner,sizeof(d->owner),"net-%u",d->generation);
    unsigned starts[2]={base,irq},ends[2]={base+driver->aperture,irq+1};
    int e=0;
    for(unsigned i=0;i<2 && !e;i++) {
        d->claims[i]=registry_claim(i ? RES_IRQ : RES_PORT,starts[i],ends[i],d->owner,false);
        if(d->claims[i]<0) {e=d->claims[i];d->claims[i]=-1;}
        else d->claim_generation[i]=registry_get(d->claims[i])->generation;
    }
    if(!e) {
        /* ISA bus-master addresses are limited to 24 bits. Prefer the
         * existing constrained allocator; a NORMAL fallback keeps PIO
         * available when the low DMA zone cannot supply this arena. */
        if(!strncmp(driver->name,"3c515",7))d->dma_phys=pmm_alloc_dma_run(driver->dma_pages,1);
        if(!d->dma_phys)d->dma_phys=pmm_alloc_contig(driver->dma_pages);
        if(!d->dma_phys)e=-ENOMEM;
        else {
            mm_claim(d->dma_phys,driver->dma_pages,MM_NET);d->dma=P2V(d->dma_phys);
            memset(d->dma,0,driver->dma_pages*PAGE_SIZE);
            d->claims[2]=registry_claim(RES_MMIO,d->dma_phys,d->dma_phys+driver->dma_pages*PAGE_SIZE,d->owner,false);
            if(d->claims[2]<0) {e=d->claims[2];d->claims[2]=-1;}
            else d->claim_generation[2]=registry_get(d->claims[2])->generation;
        }
    }
    for(unsigned i=0;i<3 && !e;i++)if(d->claims[i]>=0)e=registry_activate(d->claims[i],d->claim_generation[i]);
    if(!e) {
        d->isa_restore=restore;e=activate(cookie);
        /* An unproved activation is retained, including its config lease. */
        if(e) {netif_quarantine(d,"isa_activation_failed");return e;}
        if(!driver->idle(d)) {netif_quarantine(d,"isa_firmware_active");return -NET_EBUSY;}
        if(!e) {d->touched=true;e=driver->init(d);}
        if(!e) {driver->mac(d,d->address);if(!valid_mac(d->address))e=-NET_EIO;}
        if(!e)e=driver->start(d);
        if(!e) {
            d->ready=d->running=true;
            d->irq_attached=!irq_chain_add(irq,irq_handler,d->owner);
            driver->irq_enable(d,d->irq_attached);
            d->link=driver->link_state(d);d->link_deadline=io->now(io->cookie)+1000;
            if(d->fault_pending)e=-NET_EIO;
        }
    }
    if(e) {
        if(d->touched)netif_quarantine(d,"isa_activation_failed");else (void)netif_stop(d);
        return e;
    }
    record(d);return 0;
}
/* fx-cardbus round 2 (net.h): netif_attach_isa for a 16-bit PC Card NIC.
 * The card was powered and reset by its socket and nothing decodes its
 * registers before the driver's probe configures it, so there is no
 * firmware-idle check; the PC Card port holds the I/O window and the
 * interrupt line, this interface its DMA arena (the netlinux buffers). */
int netif_attach_pccard(struct netif *d,const struct netif_driver *driver,unsigned irq,const struct net_io *io,
                        void *pccard,int (*pccard_irq)(struct netif *,bool))
{
    if(!d || !driver || !io || !io->read || !io->write || !io->now || !io->sleep || !io->delay ||
       !driver->aperture || irq<=2 || irq>=16 || driver->dma_pages!=7 || !pccard || !pccard_irq)return -EINVAL;
    if(d->driver)return -NET_EBUSY;
    if(g_boot.flags&CBI_F_SAFE_MODE)return -NET_ENODEV;
    memset(d,0,sizeof(*d));for(unsigned i=0;i<3;i++)d->claims[i]=d->isa_claims[i]=-1;
    kmutex_init(&d->mutex);d->driver=driver;d->io=*io;d->pci.irq_line=irq;
    d->isa=true;d->pccard=pccard;d->pccard_irq=pccard_irq;d->reason="pccard_admission";
    d->generation=gen_alloc();if(!d->generation)return -ENOMEM;
    ksnprintf(d->owner,sizeof(d->owner),"net-%u",d->generation);
    int e=0;
    d->dma_phys=pmm_alloc_contig(driver->dma_pages);
    if(!d->dma_phys)e=-ENOMEM;
    else {
        mm_claim(d->dma_phys,driver->dma_pages,MM_NET);d->dma=P2V(d->dma_phys);
        memset(d->dma,0,driver->dma_pages*PAGE_SIZE);
        d->claims[2]=registry_claim(RES_MMIO,d->dma_phys,d->dma_phys+driver->dma_pages*PAGE_SIZE,d->owner,false);
        if(d->claims[2]<0) {e=d->claims[2];d->claims[2]=-1;}
        else d->claim_generation[2]=registry_get(d->claims[2])->generation;
    }
    if(!e)e=registry_activate(d->claims[2],d->claim_generation[2]);
    if(!e) {d->touched=true;e=driver->init(d);}
    if(!e) {driver->mac(d,d->address);if(!valid_mac(d->address))e=-NET_EIO;}
    if(!e)e=driver->start(d);
    if(!e) {
        d->ready=d->running=true;
        d->irq_attached=!pccard_irq(d,true);
        if(!d->irq_attached)d->reason="irq_unavailable";
        driver->irq_enable(d,d->irq_attached);
        d->link=driver->link_state(d);d->link_deadline=io->now(io->cookie)+1000;
        if(d->fault_pending)e=-NET_EIO;
    }
    if(e) {
        /* A probe the Linux driver refused (not its card, no usable port
         * range) left the card unconfigured, as its error path released it:
         * the interface stops cleanly and the slot stays vacant. A fault or
         * an unproved stop keeps the quarantine and the record. */
        if(d->touched && !d->fault_pending && !d->quarantined && !netif_stop(d)) {
            d->vacant=true;d->pccard=0;d->pccard_irq=0;d->reason="pccard_probe_refused";record(d);return e;
        }
        if(d->touched)netif_quarantine(d,"pccard_activation_failed");else (void)netif_stop(d);
        return e;
    }
    record(d);return 0;
}
int netif_transmit(struct netif *d, gen_t generation, const void *frame, unsigned length)
{
    if (!d || !frame || length < 14 || length > NET_FRAME_MAX) return -EINVAL;
    kmutex_lock(&d->mutex);
    int err = !d->ready || !d->running || d->stopping || d->quarantined || d->administratively_down || generation != d->generation ? -NET_ENODEV : 0;
    if (!err) err = d->driver->transmit(d, frame, length);
    /* RFC 2233 ifOut*Pkts counts accepted requests; octets count completed
     * packets. Do not confuse a driver's completion during submit with the
     * destination of the new frame, or count a retried busy request twice. */
    if(!err&&(((const uint8_t *)frame)[0]&1))d->stats.tx_nonunicast++;
    if (err == -NET_EBUSY || err == -EAGAIN) d->stats.tx_busy++;
    else if (err && err != -NET_ENODEV) quarantine_locked(d, "transmit_fault");
    else if (!err) d->stats.tx_submitted++;
    kmutex_unlock(&d->mutex); return err;
}
/* fx-ota netlog: the panic path's polled transmit (Linux netconsole uses
 * netpoll the same way: the driver's start_xmit with interrupts off, and
 * its poll routine to retire descriptors). Interrupts are off and nothing
 * else runs, so the device is used only when no thread owns its mutex
 * (a trylock); an external (NDIS) owner is never entered. A busy ring is
 * retired through receive_poll (the frames it returns are discarded), with
 * a bounded number of attempts: the PIT does not advance with interrupts
 * off, so no driver deadline expires here. */
#define NET_EMERGENCY_ATTEMPTS 4000u
int netif_emergency_transmit(unsigned index, const void *frame, unsigned length)
{
    static uint8_t discard[NET_FRAME_MAX];
    struct netif *d = index < device_count ? devices[index] : 0;
    if (!d || !d->driver || !frame || length < 14 || length > NET_FRAME_MAX) return -EINVAL;
    if (read_eflags() & 0x200) return -EBUSY;
    if (d->mutex.owner || d->external_owner || !d->ready || !d->running || d->stopping || d->quarantined ||
        d->administratively_down || d->link == NET_LINK_DOWN || !d->driver->transmit || !d->driver->receive_poll) return -ENODEV;
    for (unsigned attempt = 0; attempt < NET_EMERGENCY_ATTEMPTS; attempt++) {
        int e = d->driver->transmit(d, frame, length);
        if (!e) { d->stats.tx_submitted++; return 0; }
        if (e != -NET_EBUSY && e != -EAGAIN) return e;
        if (d->driver->receive_poll(d, discard) < 0) return -EIO;
        for (unsigned i = 0; i < 4; i++) outb(0x80, 0); /* ~1 us each on ISA timing */
    }
    return -ETIMEDOUT;
}
int netif_promiscuous(struct netif *d, gen_t generation, bool on)
{
    if (!d || !d->driver) return -EINVAL;
    kmutex_lock(&d->mutex);
    int err = generation != d->generation || !d->ready || !d->running ||
        d->stopping || d->quarantined ? -NET_ENODEV : 0;
    if (!err && d->promiscuous != on) {
        err = d->driver->promiscuous ? d->driver->promiscuous(d, on) : -ENOSYS;
        if (!err && d->fault_pending) err = -NET_EIO;
        if (!err) d->promiscuous = on;
        else if (err != -NET_EBUSY && err != -ENOSYS) quarantine_locked(d, "receive_mode_fault");
    }
    kmutex_unlock(&d->mutex); return err;
}
bool netif_poll(struct netif *d)
{
    if (!d || !d->driver) return false;
    kmutex_lock(&d->mutex);
    if (!d->running || d->stopping || d->quarantined) { kmutex_unlock(&d->mutex); return false; }
    if (d->smi_reported != d->stats.smi_attributed) {
        d->smi_reported = d->stats.smi_attributed;
        klog("[net] smi_attributed owner=%s count=%llu", d->owner, d->smi_reported);
    }
    for (unsigned i = 0; i < 3; i++) if (d->claims[i] >= 0 && !registry_valid(d->claims[i], d->claim_generation[i])) d->fault_pending = true;
    if (d->fault_pending) { quarantine_locked(d, "irq_or_registry_fault"); kmutex_unlock(&d->mutex); return false; }
    d->servicing = true;
    int len = d->driver->receive_poll(d, d->scratch.data);
    bool received = len > 0 && len <= (int)NET_FRAME_MAX;
    d->servicing = false;
    if (len < 0 || len > (int)NET_FRAME_MAX) quarantine_locked(d, "receive_fault");
    else if (len) {
        d->stats.rx_packets++; d->stats.rx_bytes += len; d->rx_activity = d->io.now(d->io.cookie);
        if(d->scratch.data[0]&1)d->stats.rx_nonunicast++;
        if(len>=14) {
            unsigned type=(unsigned)d->scratch.data[12]*256+d->scratch.data[13];
            if(type>1500&&type!=0x800&&type!=0x806&&type!=0x8137)d->stats.rx_unknown++;
        }
        if (d->administratively_down || d->queue_count == NET_QUEUE_MAX) d->stats.rx_dropped++;
        else {
            unsigned at = (d->queue_head + d->queue_count) % NET_QUEUE_MAX;
            d->queue[at].length = len; memcpy(d->queue[at].data, d->scratch.data, len);
            d->queue_count++;
            if (d->queue_count > d->stats.queue_peak) d->stats.queue_peak = d->queue_count;
        }
    }
    if (d->running && d->fault_pending) quarantine_locked(d, "irq_or_registry_fault");
    if (d->running && d->budget_poll && !d->irq_fallback) {
        d->irq_fallback = true; worker_stats.fallbacks++;
        klog("[net] irq_fallback owner=%s irq=%u reason=irq_budget violations=%llu max_irq_us=%llu",
             d->owner, d->pci.irq_line, (unsigned long long)d->stats.budget_violations,
             (unsigned long long)d->stats.max_irq_us);
        record(d);
    }
    if (d->running) {
        d->irq_pending = false;
        d->driver->irq_enable(d, d->irq_attached && !d->budget_poll);
        if (net_expired(d, d->link_deadline)) {
            enum net_link link = d->driver->link_state(d);
            if (d->fault_pending) quarantine_locked(d, "link_fault");
            else if (link != d->link) {
                d->link = link;
                if (link == NET_LINK_DOWN) bridge_tap_changed(d);
                record(d);
            }
            d->link_deadline = d->io.now(d->io.cookie) + 1000;
        }
    }
    kmutex_unlock(&d->mutex);
    return received;
}
bool netif_pop(struct netif *d, struct net_packet *out)
{
    if (!d || !out) return false;
    kmutex_lock(&d->mutex);
    bool available = d->queue_count && !d->quarantined && !d->administratively_down;
    if (available) {
        *out = d->queue[d->queue_head]; d->queue_head = (d->queue_head + 1) % NET_QUEUE_MAX; d->queue_count--;
    }
    kmutex_unlock(&d->mutex); return available;
}
void netif_snapshot(struct netif *d, struct net_stats *out)
{
    if (!d || !out) return;
    uint32_t f = irq_save(); *out = d->stats; out->queued = d->queue_count; irq_restore(f);
}
void net_state_snapshot(struct ciuki_net_state *out)
{
    *out = (struct ciuki_net_state){ .version = CIUKI_NET_VERSION, .size = sizeof(*out),
                                   .state = CIUKI_NET_STOPPED };
    struct netif *d = NULL;
    for (unsigned i = 0; i < net_count(); i++) {
        struct netif *candidate = net_get(i);
        if(!candidate || candidate->vacant || !candidate->driver) continue;
        if(!d) d=candidate;
        if (candidate->running && !candidate->quarantined && !candidate->administratively_down) { d = candidate; break; }
    }
    if (!d) {
        ksnprintf(out->reason, sizeof(out->reason), "%s", g_boot.flags & CBI_F_SAFE_MODE ? "safe_mode" : "no_adapter");
        return;
    }
    kmutex_lock(&d->mutex);
    if(d->vacant || !d->driver) {
        kmutex_unlock(&d->mutex);ksnprintf(out->reason,sizeof(out->reason),"%s","no_adapter");return;
    }
    out->present = 1;
    ksnprintf(out->driver, sizeof(out->driver), "%s", d->driver->name);
    memcpy(out->mac, d->address, sizeof(out->mac));
    out->link = d->link;
    out->state = d->quarantined ? CIUKI_NET_QUARANTINED : d->running && !d->administratively_down ? CIUKI_NET_RUNNING : CIUKI_NET_STOPPED;
    ksnprintf(out->reason, sizeof(out->reason), "%s", d->administratively_down ? "disabled" : d->reason ? d->reason : "unknown");
    out->rx_frames = d->stats.rx_packets;
    out->tx_frames = d->stats.tx_completed;
    if (net_stack_address) {
        uint32_t address = 0;
        for (unsigned i = 0; i < net_count(); i++) if (net_get(i) == d) net_stack_address(i, &address);
        memcpy(out->ipv4, &address, 4); out->address_configured = address != 0;
    }
    kmutex_unlock(&d->mutex);
}
void net_set_input(net_input_fn fn, void *cookie)
{
    /* UP, non-preemptible kernel: publish callback revocation before a wait.
     * No mutex spans the stack callback, which may submit a response. */
    kmutex_lock(&registration_mutex);
    input = 0;
    while (input_active) task_sleep_ms(1);
    input_cookie = cookie; input = fn;
    kmutex_unlock(&registration_mutex);
}
/* fx-11, T23 trial 423b803a (fx-9 analysis): this worker polled every 1 ms
 * with three yields per pass even with a working IRQ, about 9.5 % of the
 * T23's CPU at an idle desktop, and took one frame per pass and millisecond.
 * A pass still makes one receive_poll per device (netif_poll unmasks the NIC
 * afterwards; the register sequence is unchanged) and returns how long to
 * sleep: 0 after a received frame (the next pass follows at once, see
 * worker_sleep), 1 ms while transmit frames wait for ring space,
 * NET_WORKER_IDLE_MS (the stack watch cadence; link checks are every 1 s)
 * when every device has a working IRQ, and the bounded fallback poll
 * (NET_FALLBACK_ACTIVE_MS for NET_FALLBACK_WINDOW_MS after a frame, else
 * NET_FALLBACK_IDLE_MS) for a device without one: not attached, external, or
 * found missing interrupts (frames waiting without a signal, three passes in
 * a row). */
static void missed_irq(struct netif *d, unsigned frames, bool signalled)
{
    if (!frames || !d->irq_attached || d->irq_fallback) return;
    if (signalled) { d->irq_missed = 0; return; }
    if (++d->irq_missed < 3) return;
    d->irq_fallback = true; worker_stats.fallbacks++;
    klog("[net] irq_fallback owner=%s irq=%u reason=missed frames=%u interrupts=%llu",
         d->owner, d->pci.irq_line, frames, (unsigned long long)d->stats.interrupts);
    record(d);
}
unsigned net_worker_step(void)
{
    struct net_packet packet;
    uint32_t flags = irq_save(); worker_kicked = false; worker_stats.passes++; irq_restore(flags);
    unsigned wait = NET_WORKER_IDLE_MS; bool more = false;
    if (net_stack_driver_service) {
        if (net_stack_driver_service()) wait = 1; /* transmit frames wait for ring space */
        task_yield();
    }
    for (unsigned i = 0; i < device_count; i++) {
        if (shutting_down) break;
        struct netif *d = devices[i];
        /* The rest of a burst whose first frame was signalled was signalled too. */
        flags = irq_save(); bool signalled = d->irq_pending || d->rx_more; uint64_t interrupts = d->stats.interrupts; irq_restore(flags);
        bool received = netif_poll(d); unsigned frames = received;
        bridge_tap_work(d); /* no VM scheduling or incoming frame needed */
        task_yield();
        if ((input || bridge_tap.fn) && netif_pop(d, &packet) &&
            !bridge_tap_frame(d, &packet)) { /* f6-11 type tap before native ingress */
            net_input_fn fn = input; void *cookie = input_cookie;
            if (fn && native_destination(d, &packet)) {
                input_active = true; fn(d, packet.data, packet.length, cookie); input_active = false;
            }
        }
        flags = irq_save(); worker_stats.frames += frames;
        signalled = signalled || d->stats.interrupts != interrupts; irq_restore(flags);
        missed_irq(d, frames, signalled);
        d->rx_more = received;
        if (received) more = true;
        if (d->running && !d->quarantined && (!d->irq_attached || d->irq_fallback)) {
            uint64_t now = d->io.now ? d->io.now(d->io.cookie) : g_ticks;
            bool recent = d->rx_activity && now - d->rx_activity < NET_FALLBACK_WINDOW_MS;
            unsigned poll = recent ? NET_FALLBACK_ACTIVE_MS : NET_FALLBACK_IDLE_MS;
            if (poll < wait) wait = poll;
        }
    }
    return more ? 0 : wait;
}
static bool worker_wanted(void *arg)
{
    (void)arg;
    if (worker_kicked || shutting_down) return true;
    for (unsigned i = 0; i < device_count; i++) if (devices[i]->irq_pending) return true;
    return false;
}
static void worker_wait_init(void)
{
    if (!worker_wait_ready) { kwait_init(&worker_wait); worker_wait_ready = true; }
}
void net_worker_kick(void)
{
    uint32_t flags = irq_save(); worker_kicked = true; worker_stats.kicks++; irq_restore(flags);
    if (worker_wait_ready) kwait_wake_all(&worker_wait);
}
void net_worker_snapshot(struct net_worker_stats *out)
{
    uint32_t flags = irq_save(); *out = worker_stats; irq_restore(flags);
}
/* The sleep after a pass: back-to-back passes while frames arrive, but after
 * NET_WORKER_BATCH of them 1 ms, so a flood cannot hold the CPU at device
 * priority (16 frames per ms, above 100 Mbit/s of full frames). */
static unsigned worker_sleep(unsigned wait, unsigned *burst)
{
    if (wait) { *burst = 0; return wait; }
    if (++*burst < NET_WORKER_BATCH) return 0;
    *burst = 0; return 1;
}
static void worker_main(void *arg)
{
    (void)arg; unsigned burst = 0;
    while (!shutting_down) {
        unsigned wait = worker_sleep(net_worker_step(), &burst);
        if (shutting_down) break;
        if (!wait) { task_yield(); continue; }
        if (kwait_wait_until(&worker_wait, worker_wanted, 0, deadline_after_ms(wait))) {
            uint32_t flags = irq_save(); bool irq = false;
            for (unsigned i = 0; i < device_count; i++) if (devices[i]->irq_pending) irq = true;
            if (irq) worker_stats.irq_wakes++;
            irq_restore(flags);
        }
    }
    task_exit(0);
}
static uint32_t port_read(void *cookie, uint16_t port, unsigned width)
{
    (void)cookie;
    if (width == 1) return inb(port);
    if (width == 4) return inl(port);
    uint16_t v; __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(port)); return v;
}
static void port_write(void *cookie, uint16_t port, uint32_t value, unsigned width)
{
    (void)cookie;
    if (width == 1) outb(port, value);
    else if (width == 4) outl(port, value);
    else __asm__ volatile("outw %0,%1" :: "a"((uint16_t)value), "Nd"(port));
}
static uint64_t port_now(void *cookie) { (void)cookie; return g_ticks; }
static void port_sleep(void *cookie, uint32_t ms) { (void)cookie; task_sleep_ms(ms); }
static int port_delay(void *cookie, uint32_t us) { (void)cookie; return udelay(us); }
static uint32_t mmio_read(void *cookie, volatile void *mapping, unsigned reg)
{ (void)cookie; return *(volatile uint32_t *)((volatile uint8_t *)mapping + reg); }
static void mmio_write(void *cookie, volatile void *mapping, unsigned reg, uint32_t value)
{ (void)cookie; *(volatile uint32_t *)((volatile uint8_t *)mapping + reg) = value; }
/* fx-cardbus (docs/design/pccard-cardbus.md 7): a CardBus NIC comes and
 * goes with its card (registry.c registry_pci_hotplug_register). An added
 * function gets what net_init gives a function present at boot (a native
 * driver if one matches, netif_attach), in a free slot of the same
 * function or a new one, as netif_publish_external does for the NDIS
 * host; a function about to leave has its interface stopped first, the
 * orderly shutdown Windows 98 performs (RK wrkc15_7.htm: "Windows 98
 * notifies applications that the network is no longer available and
 * automatically unloads any related drivers"). The NDIS host stops its own
 * adapter (ndis_native_pci_hotplug). Task context (the PC Card thread). */
void ndis_native_pci_hotplug(const struct pci_func *p, bool added) __attribute__((weak));
void nlc_pccard_net_ready(void) __attribute__((weak));
void nlc_pccard_net_resumed(void) __attribute__((weak));
static void net_pci_hotplug(const struct pci_func *p, bool added)
{
    if (!p || !initialized || shutting_down || net_sleeping) return;
    if (!added) {
        for (unsigned i = 0; i < device_count; i++) {
            struct netif *d = devices[i];
            if (!d || !d->driver || d->external_owner || d->pccard || d->vacant ||
                d->pci.bus != p->bus || d->pci.dev != p->dev || d->pci.fn != p->fn) continue;
            int e = netif_stop(d);
            /* fx-cardbus round 2: the slot of a function that left is vacant
             * (standby skips it, the next card may take it), as a PC Card
             * interface's (net_pccard_remove). */
            kmutex_lock(&d->mutex);
            if (!e && !d->quarantined) { d->vacant = true; d->reason = "removed"; }
            kmutex_unlock(&d->mutex);
            klog("[net] hot-plug remove %02x:%02x.%u owner=%s stop=%d", p->bus, p->dev, p->fn, d->owner, e);
        }
        net_state_changed();
        return;
    }
    if (!find_driver(p) || (g_boot.flags & CBI_F_SAFE_MODE)) return;
    kmutex_lock(&registration_mutex);
    if (shutting_down || net_sleeping) { kmutex_unlock(&registration_mutex); return; }
    unsigned slot = device_count;
    for (unsigned pass = 0; pass < 2 && slot == device_count; pass++)
    for (unsigned i = 0; i < device_count; i++) {
        struct netif *d = devices[i];
        bool free = d && !d->running && !d->quarantined && !d->irq_attached && !d->dma_phys && !d->servicing && !d->mmio &&
                    !d->driver_context && d->claims[0] < 0 && d->claims[1] < 0 && d->claims[2] < 0;
        /* the same function's stopped slot first, then any vacant one */
        if (free && (pass ? d->vacant : d->pci.bus == p->bus && d->pci.dev == p->dev && d->pci.fn == p->fn && !d->pccard))
            { slot = i; break; }
    }
    struct netif *d = slot < NETIF_MAX ? netif_slot(slot) : 0;
    if (!d) {
        kmutex_unlock(&registration_mutex);
        klog("[net] hot-plug refused reason=no_slot pci=%02x:%02x.%u", p->bus, p->dev, p->fn);
        return;
    }
    if (slot < device_count) memset(d, 0, sizeof(*d));
    else device_count++;
    bool start_worker = false;
    if (!worker) {
        worker_wait_init();
        worker = task_create_kernel("net-input", worker_main, 0, P_DEVICE);
        start_worker = worker != 0;
    }
    struct net_io io = { 0, port_read, port_write, port_now, port_sleep, port_delay, mmio_read, mmio_write };
    int err = netif_attach(d, p, &io);
    if (err && !d->quarantined) record(d);
    if (!err && nlc_native_publish_ports) nlc_native_publish_ports(d);
    if (start_worker) task_start(worker);
    kmutex_unlock(&registration_mutex);
    net_worker_kick();
    klog("[net] hot-plug add %02x:%02x.%u result=%d", p->bus, p->dev, p->fn, err);
}
/* fx-cardbus round 2 (net.h): a 16-bit PC Card NIC arrives through the PC
 * Card port's client bridge (netlinux/pccard.c), in the PC Card thread. */
int net_pccard_add(const struct netif_driver *driver,const struct net_io *io,unsigned irq,void *pccard,
                   int (*pccard_irq)(struct netif *,bool),struct netif **out)
{
    if(out)*out=0;
    if(!driver || !io || !pccard || !pccard_irq)return -EINVAL;
    if(!initialized || shutting_down)return -NET_EBUSY;
    if(net_sleeping)return -EAGAIN;      /* PC Card bridge retains it until resume */
    if(g_boot.flags&CBI_F_SAFE_MODE)return -NET_ENODEV;
    kmutex_lock(&registration_mutex);
    if(shutting_down || net_sleeping) {int e=net_sleeping ? -EAGAIN : -NET_EBUSY;kmutex_unlock(&registration_mutex);return e;}
    unsigned slot=device_count;
    for(unsigned i=0;i<device_count;i++)if(devices[i] && devices[i]->vacant && !devices[i]->running &&
        !devices[i]->quarantined && !devices[i]->irq_attached && !devices[i]->dma_phys && !devices[i]->driver_context &&
        devices[i]->claims[0]<0 && devices[i]->claims[1]<0 && devices[i]->claims[2]<0) {slot=i;break;}
    struct netif *d=slot<NETIF_MAX ? netif_slot(slot) : 0;
    if(!d) {
        kmutex_unlock(&registration_mutex);
        klog("[net] pccard refused reason=no_slot driver=%s",driver->name);return -NET_EBUSY;
    }
    if(slot<device_count)memset(d,0,sizeof(*d));
    else device_count++;
    bool start_worker=false;
    if(!worker) {
        worker_wait_init();
        worker=task_create_kernel("net-input",worker_main,0,P_DEVICE);
        start_worker=worker!=0;
    }
    if(out)*out=d;
    int err=netif_attach_pccard(d,driver,irq,io,pccard,pccard_irq);
    if(err && !d->quarantined && !d->vacant)record(d);
    if(!err && nlc_native_publish_ports)nlc_native_publish_ports(d);
    if(start_worker)task_start(worker);
    kmutex_unlock(&registration_mutex);
    net_worker_kick();
    klog("[net] pccard add driver=%s irq=%u result=%d",driver->name,irq,err);
    return err;
}
/* The card is stopped (Windows 98's Stop) or gone: the interface stops as
 * on a hot-plug removal (the driver's remove runs inside the stop, with the
 * card still configured when it was a Stop) and the slot becomes vacant.
 * While the system sleeps (a card changed during standby) the stop runs
 * the same way: the worker is parked and the interface is masked. */
void net_pccard_remove(struct netif *d)
{
    if(!d || !d->pccard)return;
    kmutex_lock(&registration_mutex);
    int e=netif_stop(d);
    kmutex_lock(&d->mutex);
    if(!e && !d->quarantined) {
        d->suspended=false;d->vacant=true;d->pccard=0;d->pccard_irq=0;d->reason="pccard_removed";
    }
    kmutex_unlock(&d->mutex);
    kmutex_unlock(&registration_mutex);
    net_state_changed();net_worker_kick();
    klog("[net] pccard remove owner=%s stop=%d",d->owner,e);
}
int net_init(void)
{
    if (net_sleeping) return -NET_EBUSY;
    if (initialized) return shutting_down ? -NET_ENODEV : 0;
    initialized = true; kmutex_init(&registration_mutex);
    (void)registry_pci_hotplug_register(net_pci_hotplug);
    if (ndis_native_pci_hotplug) (void)registry_pci_hotplug_register(ndis_native_pci_hotplug);
    if (g_boot.flags & CBI_F_SAFE_MODE) {
        if (net_stack_init && net_stack_init()) { klog("[net] disabled reason=stack_no_memory"); return -ENOMEM; }
        klog("[net] disabled reason=safe_mode"); return 0;
    }
    for (unsigned i = 0; i < pci_count() && device_count < NETIF_MAX; i++) {
        const struct pci_func *p = pci_get(i);
        if (!find_driver(p)) continue;
        struct netif *d = netif_slot(device_count);
        if (!d) { klog("[net] device refused reason=no_memory pci=%02x:%02x.%u",p->bus,p->dev,p->fn); break; }
        device_count++;
        struct net_io io = { 0, port_read, port_write, port_now, port_sleep, port_delay, mmio_read, mmio_write };
        int err = netif_attach(d, p, &io);
        if (err && !d->quarantined) record(d);
    }
    while(nlc_isa_attach && device_count<NETIF_MAX) {
        struct netif *d=netif_slot(device_count);if(!d)break;
        struct net_io io={0,port_read,port_write,port_now,port_sleep,port_delay,mmio_read,mmio_write};
        device_count++;
        int e=nlc_isa_attach(d,&io);
        if(!d->driver) {device_count--;break;}
        if(e && !d->quarantined)record(d);
    }
    /* All physical endpoints have their slots before siblings are published.
     * A sibling consumes the ordinary interface limit, without another PCI
     * claim, DMA arena, IRQ handler or worker. */
    unsigned physical_count=device_count;
    for(unsigned i=0;i<physical_count;i++)
        if(devices[i]->running && nlc_native_publish_ports)nlc_native_publish_ports(devices[i]);
    bool active = false;
    for (unsigned i = 0; i < device_count; i++) if (devices[i]->running) active = true;
    if (net_stack_init && net_stack_init()) {
        net_shutdown(); klog("[net] disabled reason=stack_no_memory"); return -ENOMEM;
    }
    if (net_stack_driver_start) net_stack_driver_start();
    if (active) {
        worker_wait_init();
        worker = task_create_kernel("net-input", worker_main, 0, P_DEVICE);
        if (!worker) { net_shutdown(); return -ENOMEM; }
        task_start(worker);
    }
    /* fx-cardbus round 2: 16-bit PC Card NICs bound before now attach now,
     * as hot-plugged interfaces (netlinux/pccard.c; the PC Card port starts
     * before this layer): after the stack and the worker exist, so
     * net_pccard_add finds the worker (or starts the only one). */
    if (nlc_pccard_net_ready) nlc_pccard_net_ready();
    return 0;
}
void net_shutdown(void)
{
    shutting_down = true; net_worker_kick(); net_set_input(0, 0);
    net_bridge_tap_unregister(bridge_tap.fn, bridge_tap.cookie); /* f6-11 tap revocation */
    for (unsigned i = 0; i < device_count; i++) (void)netif_stop(devices[i]);
    if (worker && worker != g_current) {
        while (task_alive(worker)) task_sleep_ms(1);
        task_reap(worker); worker = 0;
    }
}
/* fx-ndis round 10: \\Callback\\PowerState of the hosted NDIS miniports
 * (ndis/native.c), before the system leaves S0 and after it re-enters S0.
 * Weak for kernels and harnesses without the NDIS host. */
extern void ndis_power_state_change(bool entering_s0) __attribute__((weak));
int net_power_quiesce(void)
{
    /* The general shutdown API is also used at initialization failure. S5
     * needs a bounded barrier and must observe every driver's stop result. */
    if (ndis_power_state_change) ndis_power_state_change(false);
    uint64_t end = deadline_after_ms(2000);
    shutting_down = true; net_worker_kick();
    if (!kmutex_lock_until(&registration_mutex,end)) return -NET_EBUSY;
    uint32_t flags = irq_save();
    input = 0; bridge_tap.fn = 0; bridge_tap.work = 0;
    irq_restore(flags);
    unsigned waits = 0;
    while (input_active || bridge_tap.active) {
        if (waits++ == 2000 || deadline_passed(end)) { kmutex_unlock(&registration_mutex); return -NET_EBUSY; }
        task_sleep_ms(1);
    }
    input_cookie = 0; bridge_tap.cookie = 0; bridge_tap.type = 0;
    kmutex_unlock(&registration_mutex);
    for (unsigned i = 0; i < device_count; i++) {
        struct netif *d = devices[i];
        if (deadline_passed(end)) return -NET_EBUSY;
        if (!kmutex_lock_until(&d->mutex,end)) return -NET_EBUSY;
        if (d->stopping && !d->ready && !d->running && !d->quarantined && !d->dma_phys && !d->mmio &&
            d->claims[0] < 0 && d->claims[1] < 0 && d->claims[2] < 0) { kmutex_unlock(&d->mutex); continue; }
        int e = stop_locked(d); kmutex_unlock(&d->mutex);
        if (e) return e;
    }
    waits = 0;
    while (worker && task_alive(worker)) {
        if (worker == g_current || waits++ == 2000 || deadline_passed(end)) return -NET_EBUSY;
        task_sleep_ms(1);
    }
    if (worker) { task_reap(worker); worker = 0; }
    return 0;
}
/* fx-hlautorun: read-only preflight of net_power_quiesce for call 73, run
 * while the boot log still reaches the disk: a quarantined interface makes
 * stop_locked refuse (-NET_EIO). No lock, no state change. */
int net_power_quiesce_blocked(void)
{
    extern int net_dialup_busy(void) __attribute__((weak));
    if(net_dialup_busy && net_dialup_busy()) return -EBUSY;
    for (unsigned i = 0; i < device_count; i++) if (devices[i]->quarantined) return -NET_EIO;
    return 0;
}
/* Reversible stop: retain netif identity, stack callbacks, claims, rings and
 * IRQ membership. No frame is replayed after stop/init. */
bool net_power_resume_ready(void)
{
    if (shutting_down) return false;
    for (unsigned i = 0; i < device_count; i++) {
        struct netif *d = devices[i];
        if (d->vacant) continue;            /* fx-cardbus round 2: its card left */
        if (!d->driver || d->quarantined || d->stopping || !d->ready) return false;
        if (d->external_owner && (!d->power_ready || !d->power_suspend ||
            !d->power_resume || !d->power_ready(d))) return false;
        if (!d->external_owner && (!d->driver->stop || !d->driver->init ||
            !d->driver->start || !d->driver->idle)) return false;
    }
    return true;
}
int net_power_resume(void)
{
    int first = 0;
    for (unsigned i = 0; i < device_count; i++) {
        struct netif *d = devices[i];
        kmutex_lock(&d->mutex);
        if (!d->suspended) { kmutex_unlock(&d->mutex); continue; }
        int e = 0;
        if (d->external_owner) e = d->power_resume(d);
        else if (d->pccard) e = 0;      /* fx-cardbus round 2: resumed by its card's resume (PC Card stage) */
        else {
            e = pci_command(d, d->sleep_command & ~4u);
            if (!e) e = d->driver->init(d);
            if (!e) e = pci_command(d, d->sleep_command);
            if (!e && d->configured_speed && d->driver==&net_e100)
                e=net_e100_media(d,d->configured_speed,d->configured_duplex);
            if (!e && d->configured_speed && d->driver==&net_e1000)
                e=net_e1000_media(d,d->configured_speed,d->configured_duplex);
            if (!e && d->sleep_running) e = d->driver->start(d);
            if (!e && d->promiscuous) e = d->driver->promiscuous ? d->driver->promiscuous(d, true) : -ENOTSUP;
        }
        d->suspended = false;
        if (e) { quarantine_locked(d, "resume_failed"); if (!first) first = e; }
        else {
            d->ready = true; d->running = d->sleep_running;
            d->link = d->driver->link_state(d);
            d->link_deadline = d->io.now(d->io.cookie) + 1000;
            d->driver->irq_enable(d, d->irq_attached);
        }
        kmutex_unlock(&d->mutex);
    }
    if (initialized) kmutex_lock(&registration_mutex);
    net_sleeping=false;
    if (initialized) kmutex_unlock(&registration_mutex);
    /* Socket resume can discover replacements before this stage. Retry
     * their retained records only after admission is open, without holding
     * registration_mutex (the bridge takes it while attaching). */
    if (initialized && nlc_pccard_net_resumed) nlc_pccard_net_resumed();
    net_state_changed();   /* fx-idlework2 */
    net_worker_kick();
    if (ndis_power_state_change) ndis_power_state_change(true);
    return first;
}
int net_power_suspend(void)
{
    if (net_sleeping) return -NET_EBUSY;
    if (!net_power_resume_ready()) return -ENOTSUP;
    if (ndis_power_state_change) ndis_power_state_change(false);
    if (initialized) kmutex_lock(&registration_mutex);
    net_sleeping=true;
    if (initialized) kmutex_unlock(&registration_mutex);
    /* A publication already holding registration_mutex is now visible. */
    if (!net_power_resume_ready()) { (void)net_power_resume();return -ENOTSUP; }
    int e = 0;
    for (unsigned i = 0; i < device_count; i++) {
        struct netif *d = devices[i];
        kmutex_lock(&d->mutex);
        if (d->vacant) { kmutex_unlock(&d->mutex); continue; }
        d->sleep_running = d->running;
        d->ready = d->running = false; d->suspended = true;
        if (d->external_owner) e = d->power_suspend(d);
        else if (d->pccard) {
            /* fx-cardbus round 2: Linux's order: the interface is masked
             * now; the PC Card stage runs the driver's suspend (pcnet_suspend,
             * tc589_suspend: netif_device_detach) and powers the card off;
             * at resume the card's configuration is requested again and the
             * driver's resume reinitializes it before this layer resumes. */
            d->driver->irq_enable(d, false);
            for (unsigned k = 0; k < 4; k++) net_tx_complete(d, k, false);
        }
        else {
            d->sleep_command = d->isa ? 0 : pci_read_config(d, &d->pci, 4) & 0xffff;
            d->driver->irq_enable(d, false);
            e = d->driver->stop(d);
            if (!e && !d->driver->idle(d)) e = -EIO;
            if (!e) e = pci_command(d, d->sleep_command & ~4u);
            if (!e) for (unsigned k = 0; k < 4; k++) net_tx_complete(d, k, false);
        }
        if (e && !d->external_owner) {
            d->suspended = false; quarantine_locked(d, "suspend_stop_unproved");
        }
        kmutex_unlock(&d->mutex);
        if (e) break;
    }
    if (e) { int r = net_power_resume(); return r ? r : e; }
    net_state_changed();   /* fx-idlework2 */
    return 0;
}
unsigned net_count(void) { return device_count; }
struct netif *net_get(unsigned i) { return i < device_count ? devices[i] : 0; }

/* Device mutex protects registers and the counters. No lwIP callback or disk
 * operation runs while this mutex is held. Unsupported drivers expose auto. */
int net_control_driver(unsigned index, struct ciuki_net_control *out, bool apply)
{
    struct netif *d = net_get(index); out->count = net_count();
    if (!d) return -ENODEV;
    kmutex_lock(&d->mutex);
    bool media = d->driver == &net_e100 || (d->driver == &net_e1000 && !d->media_control);
    int e = 0;
    if (apply) {
        if (!d->running || d->quarantined) e = -ENETDOWN;
        else if (!media && out->config.speed) e = -EOPNOTSUPP;
        else if (d->configured_speed != out->config.speed || d->configured_duplex != out->config.duplex) {
            e = d->driver == &net_e100 ? net_e100_media(d, out->config.speed, out->config.duplex) :
                d->driver == &net_e1000 ? net_e1000_media(d, out->config.speed, out->config.duplex) : 0;
            if (!e) { d->configured_speed = out->config.speed; d->configured_duplex = out->config.duplex; }
        }
        if (!e && d->administratively_down != !out->config.enabled) {
            d->administratively_down = !out->config.enabled;
            d->queue_head = d->queue_count = 0; bridge_tap_changed(d);
            net_state_changed();   /* fx-idlework2 */
        }
        if (!e) d->config_epoch++;
    } else {
        ksnprintf(out->name, sizeof(out->name), "en%u", index);
        ksnprintf(out->driver, sizeof(out->driver), "%s", d->driver?d->driver->name:"");
        memcpy(out->mac, d->address, 6);
        out->generation = d->generation;
        out->pci_vendor = d->pci.vendor; out->pci_device = d->pci.device; out->irq = d->pci.irq_line;
        out->io_base = d->base; out->mmio_base = d->mmio_phys;
        out->link = d->link; out->state = d->quarantined ? CIUKI_NET_QUARANTINED : d->running && !d->administratively_down ? CIUKI_NET_RUNNING : CIUKI_NET_STOPPED;
        out->media_caps = CIUKI_NET_MEDIA_AUTO | (media ? CIUKI_NET_MEDIA_10 | CIUKI_NET_MEDIA_100 : 0);
        out->speed = d->speed; out->duplex = d->duplex;
        out->rx_packets = d->stats.rx_packets; out->tx_packets = d->stats.tx_completed;
        out->rx_errors = d->stats.rx_errors; out->tx_errors = d->stats.tx_errors;
    }
    kmutex_unlock(&d->mutex); return e;
}

struct netif *netif_publish_sibling(struct netif *parent,const struct netif_driver *driver,
                                   const uint8_t mac[6],void (*fault)(struct netif *,const char *))
{
    if(!initialized || shutting_down || !parent || !parent->running || !driver || !fault ||
       !valid_mac(mac) || parent->external_owner || parent->sibling)return 0;
    kmutex_lock(&registration_mutex);
    struct netif *d=device_count<NETIF_MAX ? netif_slot(device_count) : 0;
    if(d) {
        memset(d,0,sizeof(*d));kmutex_init(&d->mutex);
        d->driver=driver;d->pci=parent->pci;d->io=parent->io;d->external_owner=true;
        d->driver_context=parent;d->external_fault=fault;
        d->generation=parent->generation;d->ready=d->running=true;d->link=NET_LINK_DOWN;
        d->reason="shared_port";memcpy(d->address,mac,6);
        ksnprintf(d->owner,sizeof(d->owner),"%s.1",parent->owner);
        for(unsigned i=0;i<3;i++)d->claims[i]=-1;
        parent->sibling=d;device_count++;record(d);
    }
    kmutex_unlock(&registration_mutex);return d;
}

static bool external_slot_free(const struct netif *d)
{
    if(!d || d->running || d->quarantined || d->irq_attached || d->dma_phys || d->servicing || d->mmio) return false;
    for(unsigned i=0;i<3;i++) if(d->claims[i]>=0) return false;
    return true;
}
bool netif_retire_external(struct netif *d,void *context,gen_t generation)
{
    if(!initialized || !d || !context || !generation) return false;
    kmutex_lock(&registration_mutex);kmutex_lock(&d->mutex);
    bool retired=d->external_owner && d->vacant && !d->driver && !d->driver_context && external_slot_free(d);
    if(!retired && d->external_owner && d->driver_context==context && d->generation==generation && external_slot_free(d)) {
        d->ready=d->running=false;d->vacant=true;d->stopping=true;d->link=NET_LINK_DOWN;
        d->driver=NULL;d->driver_context=NULL;d->external_fault=NULL;d->queue_count=0;
        /* Zero revokes this published generation. Incrementing here could
         * expose the very generation assigned to the next host insertion. */
        d->generation=0;d->reason="removed";retired=true;
    }
    kmutex_unlock(&d->mutex);kmutex_unlock(&registration_mutex);
    if(retired) net_state_changed();
    return retired;
}
static struct netif *publish_external(const struct pci_func *p,const char *instance,const struct netif_driver *driver,
                                      void *context,const uint8_t mac[6],gen_t generation,bool carrier,
                                      void (*fault)(struct netif *,const char *))
{
    if(!initialized || shutting_down || net_sleeping || !p || !driver || !context || !fault || !generation ||
       !valid_mac(mac) || (g_boot.flags&CBI_F_SAFE_MODE)) return 0;
    if (!instance && !system_admit(system_pci_id(p->bus,p->dev,p->fn), NULL)) return 0;
    if(instance && (!*instance || strlen(instance)>=sizeof(external_isa_instances[0]))) return 0;
    kmutex_lock(&registration_mutex);
    if (shutting_down || net_sleeping) {kmutex_unlock(&registration_mutex);return 0;}
    unsigned slot=device_count;
    for(unsigned i=0;i<device_count;i++) {
        const struct netif *d=devices[i];
        bool match=instance?d->external_owner && d->isa && !strncmp(external_isa_instances[i],instance,sizeof(external_isa_instances[i])):
            !d->isa && d->pci.bus==p->bus && d->pci.dev==p->dev && d->pci.fn==p->fn;
        if(match) { slot=i;break; }
    }
    if(slot==device_count) for(unsigned i=0;i<device_count;i++)
        if(devices[i] && devices[i]->vacant && external_slot_free(devices[i])) { slot=i;break; }
    struct netif *d=slot<NETIF_MAX?netif_slot(slot):0;
    if(d && slot<device_count && !external_slot_free(d)) d=0;
    if(d && slot<device_count && g_current && d->mutex.owner==g_current) d=0;
    bool start_worker=false;
    if(d && !worker) {
        worker_wait_init();
        worker=task_create_kernel("net-input",worker_main,0,P_DEVICE);
        if(worker) start_worker=true;else d=0;
    }
    if(d) {
        /* Queries/controls can still hold a retired row's mutex. Keep that
         * live lock (and the sync subsystem's owner/list links) intact while
         * reinitializing the rest of the row under both locks. */
        if(slot==device_count) kmutex_init(&d->mutex);
        kmutex_lock(&d->mutex);
        const size_t lock_at=offsetof(struct netif,mutex),after_lock=lock_at+sizeof(d->mutex);
        memset(d,0,lock_at);memset((uint8_t *)d+after_lock,0,sizeof(*d)-after_lock);
        d->pci=*p;d->driver=driver;d->driver_context=context;d->external_owner=true;d->external_fault=fault;
        d->generation=generation;d->ready=d->running=true;d->link=carrier?NET_LINK_UP:NET_LINK_DOWN;
        d->reason="ndis_running";memcpy(d->address,mac,6);
        if(instance) {
            d->isa=true;memcpy(external_isa_instances[slot],instance,strlen(instance)+1);
            ksnprintf(d->owner,sizeof(d->owner),"ndis-isa%u",slot);
            for(unsigned i=0;i<3;i++) d->isa_claims[i]=-1;
        } else ksnprintf(d->owner,sizeof(d->owner),"ndis-%u:%u.%u",p->bus,p->dev,p->fn);
        for(unsigned i=0;i<3;i++) d->claims[i]=-1;
        d->io=(struct net_io){0,port_read,port_write,port_now,port_sleep,port_delay,mmio_read,mmio_write};
        if(slot==device_count) device_count++;
        if(start_worker) task_start(worker);
        if(d) record(d);
        kmutex_unlock(&d->mutex);
    }
    kmutex_unlock(&registration_mutex);
    if(d) net_worker_kick(); /* fx-11: an external device without an IRQ needs the fallback poll */
    return d;
}

struct netif *netif_publish_external(const struct pci_func *p,const struct netif_driver *driver,
                                    void *context,const uint8_t mac[6],gen_t generation,bool carrier,
                                    void (*fault)(struct netif *,const char *))
{ return publish_external(p,NULL,driver,context,mac,generation,carrier,fault); }
struct netif *netif_publish_external_isa(const char *instance,unsigned irq,const struct netif_driver *driver,
                                        void *context,const uint8_t mac[6],gen_t generation,bool carrier,
                                        void (*fault)(struct netif *,const char *))
{
    if(!instance || !*instance || irq>=16) return NULL;
    struct pci_func none={.irq_line=(uint8_t)irq};
    return publish_external(&none,instance,driver,context,mac,generation,carrier,fault);
}
