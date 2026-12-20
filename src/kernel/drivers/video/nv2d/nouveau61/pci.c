/* SPDX-License-Identifier: GPL-2.0-only
 * Conventional PCI platform services for the retained NV61 owner.
 * Linux v6.1 pci.c/access.c ordering; no Linux object crosses nv61_io.
 * AGP negotiation and firmware D3cold remain with their OS owners.
 */
#include <ciuki_nv61_linux.h>
#include <linuxdrm.h>
#include "port.h"

struct nv61_peer {
    struct list_head link;
    struct pci_dev dev;
    struct pci_bus bus;
};

static bool bound(const struct ciuki_nv61_env *e, const struct pci_dev *d)
{ return e && d && &d->dev == e->pci_device; }

static bool known(const struct ciuki_nv61_env *e, const struct pci_dev *d)
{
    if (bound(e, d)) return true;
    if (!e || !d || !e->pci_peers.next) return false;
    struct nv61_peer *p;
    list_for_each_entry(p, &e->pci_peers, link) if (&p->dev == d) return true;
    return false;
}

static int fault(struct ciuki_nv61_env *e, const char *why)
{
    if (e && !e->pci_failed) {
        e->pci_failed = true;
        int stopped = e->io.bus_master ? e->io.bus_master(e->io.ctx, 0) : -ENODEV;
        ldrm_record("[nouveau61] PCI owner fault %s dma_disable=%d; backing retained", why, stopped);
        return ldrm_io_fault(why);
    }
    return -EIO;
}

static bool range(int where, int bytes)
{
    return (bytes == 1 || bytes == 2 || bytes == 4) && where >= 0 &&
        where <= 256 - bytes && !(where & (bytes - 1));
}

static int raw_read(struct ciuki_nv61_env *e, const struct pci_dev *d, int where, u32 *v, int bytes)
{
    if (bound(e, d)) return e->io.config_read ? e->io.config_read(e->io.ctx, where, v, bytes) : -ENODEV;
    if (!e->io.peer_read || !d->bus || d->devfn > 255) return -ENODEV;
    return e->io.peer_read(e->io.ctx, (u16)d->bus->number << 8 | d->devfn, where, bytes, v);
}

int ciuki_nv61_pci_read_config(const struct pci_dev *d, int where, u32 *v, int bytes)
{
    struct ciuki_nv61_env *e = ciuki_nv61_env;
    if (!v) return -EINVAL;
    *v = ~0u;
    if (!range(where, bytes)) return -EINVAL;
    if (!known(e, d)) return -ENODEV;
    if (e->pci_failed) return -EIO;
    u32 id = ~0u;
    int ret = raw_read(e, d, 0, &id, 4);
    if (!ret && id != ((u32)d->device << 16 | d->vendor)) ret = -ENODEV;
    if (!ret) ret = raw_read(e, d, where, v, bytes);
    if (ret) {
        *v = ~0u;
        if (bound(e, d)) return fault(e, "pci_config_read");
    }
    return ret;
}

int ciuki_nv61_pci_write_config(const struct pci_dev *d, int where, u32 v, int bytes)
{
    struct ciuki_nv61_env *e = ciuki_nv61_env;
    if (!range(where, bytes)) return -EINVAL;
    if (!bound(e, d) || !e->io.config_write) return -EACCES;
    u32 old;
    int ret = ciuki_nv61_pci_read_config(d, where, &old, bytes);
    if (ret) return ret;
    ret = e->io.config_write(e->io.ctx, where, v, bytes);
    return ret ? fault(e, "pci_config_write") : 0;
}

int ciuki_nv61_pci_find_capability(struct pci_dev *d, int cap)
{
    u32 status, at, header;
    if (pci_read_config_dword(d, 4, &status) || !(status & 0x00100000) ||
        ciuki_nv61_pci_read_config(d, 0x34, &at, 1)) return 0;
    /* __pci_find_next_cap_ttl: mask reserved bits, bound malformed lists. */
    for (unsigned ttl = 48; at >= 0x40 && ttl; ttl--) {
        at &= 0xfc;
        if (ciuki_nv61_pci_read_config(d, at, &header, 2) || (header & 0xff) == 0xff) return 0;
        if ((header & 0xff) == (unsigned)cap) return (int)at;
        at = (header >> 8) & 0xfc;
    }
    return 0;
}

struct pci_dev *pci_get_domain_bus_and_slot(int domain, unsigned bus, unsigned devfn)
{
    struct ciuki_nv61_env *e = ciuki_nv61_env;
    if (!e || e->pci_failed || domain || bus > 255 || devfn > 255 || !e->pci_device) return NULL;
    struct pci_dev *owner = to_pci_dev(e->pci_device);
    if (bus == e->cfg.bus && devfn == e->cfg.devfn) return owner;
    if (!e->io.peer_read) return NULL;
    if (!e->pci_peers.next) INIT_LIST_HEAD(&e->pci_peers);
    struct nv61_peer *p;
    list_for_each_entry(p, &e->pci_peers, link)
        if (p->bus.number == bus && p->dev.devfn == devfn) return &p->dev;
    u32 id, cls, hdr;
    u16 bdf = bus << 8 | devfn;
    if (e->io.peer_read(e->io.ctx, bdf, 0, 4, &id) || !(id & 0xffff) || (id & 0xffff) == 0xffff ||
        e->io.peer_read(e->io.ctx, bdf, 8, 4, &cls) || e->io.peer_read(e->io.ctx, bdf, 12, 4, &hdr)) return NULL;
    p = kzalloc(sizeof(*p), GFP_KERNEL);
    if (!p) return NULL;
    p->bus.number = bus;
    p->bus.max_bus_speed = PCI_SPEED_UNKNOWN;
    p->dev.bus = &p->bus;
    p->dev.devfn = devfn;
    p->dev.vendor = id; p->dev.device = id >> 16;
    p->dev.class = cls >> 8; p->dev.revision = cls;
    p->dev.hdr_type = (hdr >> 16) & 0x7f;
    list_add_tail(&p->link, &e->pci_peers);
    return &p->dev;
}

/* Cached identities belong to the port until clean unbind. A put never
 * invalidates a second original caller's still-live handle. */
void pci_dev_put(struct pci_dev *d) { (void)d; }
void ciuki_nv61_pci_cleanup(void)
{
    struct ciuki_nv61_env *e = ciuki_nv61_env;
    if (!e || !e->pci_peers.next || e->pci_failed) return;
    while (!list_empty(&e->pci_peers)) {
        struct nv61_peer *p = list_first_entry(&e->pci_peers, struct nv61_peer, link);
        list_del(&p->link); kfree(p);
    }
}
int pci_bus_read_config_dword(struct pci_bus *bus, unsigned devfn, int where, u32 *v)
{
    if (!v) return -EINVAL;
    *v = ~0u;
    if (!bus || !range(where, 4)) return -EINVAL;
    struct pci_dev *d = pci_get_domain_bus_and_slot(0, bus->number, devfn);
    return d ? pci_read_config_dword(d, where, v) : -ENODEV;
}

/* Linux access.c pcie_capability_reg_implemented. Absent register reads
 * return zero, as on Linux, without probing another capability's bytes. */
static int exp_register(struct pci_dev *d, int pos, int bytes, int *base)
{
    if (!range(pos, bytes) || pos > 0x3c) return -EINVAL;
    int cap = pci_find_capability(d, 0x10);
    if (!cap) return ciuki_nv61_env && ciuki_nv61_env->pci_failed ? -EIO : 0;
    u16 flags;
    if (pci_read_config_word(d, cap + 2, &flags)) return -EIO;
    unsigned type = (flags >> 4) & 15, version = flags & 15;
    bool implemented = false;
    switch (pos) {
    case 2: case 4: case 8: case 10:
        implemented = true; break;
    case 12: case 16: case 18:
        implemented = type == 0 || type == 1 || type == 4 || type == 5 ||
            type == 6 || type == 7 || type == 8; break;
    case 20: case 24: case 26:
        implemented = (type == 4 || type == 6) && (flags & 0x100); break;
    case 28: case 30: case 32:
        implemented = type == 4 || type == 10; break;
    case 36: case 40: case 44: case 48: case 50:
        implemented = version > 1; break;
    default: break;
    }
    if (!implemented) return 0;
    if (cap + pos > 256 - bytes) return -EINVAL;
    *base = cap;
    return 1;
}
int pcie_capability_read_word(struct pci_dev *d, int pos, u16 *v)
{
    if (!v) return -EINVAL;
    *v = 0;
    int base = 0, ret = exp_register(d, pos, 2, &base);
    if (ret > 0) {
        ret = pci_read_config_word(d, base + pos, v);
        if (ret) *v = 0;
    } else if (!ret && pos == 26) {
        int cap = pci_find_capability(d, 0x10);
        u16 flags;
        if (cap && !pci_read_config_word(d, cap + 2, &flags) &&
            (((flags >> 4) & 15) == 4 || ((flags >> 4) & 15) == 6)) *v = 0x40;
    }
    return ret;
}
int pcie_capability_read_dword(struct pci_dev *d, int pos, u32 *v)
{
    if (!v) return -EINVAL;
    *v = 0;
    int base = 0, ret = exp_register(d, pos, 4, &base);
    if (ret > 0) {
        ret = pci_read_config_dword(d, base + pos, v);
        if (ret) *v = 0;
    }
    return ret;
}
int pcie_capability_write_word(struct pci_dev *d, int pos, u16 v)
{
    int base = 0, ret = exp_register(d, pos, 2, &base);
    return ret > 0 ? pci_write_config_word(d, base + pos, v) : ret;
}

static int restore(struct pci_dev *d, int offset, int width, u32 value)
{
    u32 got;
    int ret = ciuki_nv61_pci_read_config(d, offset, &got, width);
    if (!ret && got != value) ret = ciuki_nv61_pci_write_config(d, offset, value, width);
    if (!ret) ret = ciuki_nv61_pci_read_config(d, offset, &got, width);
    return ret ? ret : got != value ? fault(ciuki_nv61_env, "pci_restore_readback") : 0;
}

int ciuki_nv61_pci_enable_device(struct pci_dev *d)
{
    struct ciuki_nv61_env *e = ciuki_nv61_env;
    if (!bound(e, d)) return -ENODEV;
    if (e->pci_d3) return -EBUSY;
    u16 command;
    int ret = pci_read_config_word(d, 4, &command);
    return ret ? ret : restore(d, 4, 2, command | 2u);
}
void ciuki_nv61_pci_disable_device(struct pci_dev *d)
{
    struct ciuki_nv61_env *e = ciuki_nv61_env;
    if (!bound(e, d) || e->pci_failed) return;
    int ret = e->io.bus_master ? e->io.bus_master(e->io.ctx, 0) : -ENODEV;
    u16 command;
    if (ret || pci_read_config_word(d, 4, &command) || (command & 4)) {
        (void)fault(e, "pci_disable_master"); return;
    }
    d->is_busmaster = 0;
}
void ciuki_nv61_pci_set_master(struct pci_dev *d)
{
    struct ciuki_nv61_env *e = ciuki_nv61_env;
    if (!bound(e, d) || e->pci_failed || e->pci_d3) return;
    /* A failed enable can have reached hardware. Keep possible ownership. */
    d->is_busmaster = 1;
    int ret = e->io.bus_master ? e->io.bus_master(e->io.ctx, 1) : -ENODEV;
    u16 command;
    if (ret || pci_read_config_word(d, 4, &command) || !(command & 4)) (void)fault(e, "pci_enable_master");
}

static int save_control(struct pci_dev *d, unsigned offset)
{
    struct ciuki_nv61_env *e = ciuki_nv61_env;
    if (offset > 254 || e->saved_control_count >= ARRAY_SIZE(e->saved_controls)) return -EINVAL;
    unsigned i = e->saved_control_count;
    int ret = pci_read_config_word(d, offset, &e->saved_controls[i].value);
    if (!ret) { e->saved_controls[i].offset = offset; e->saved_control_count++; }
    return ret;
}
int pci_save_state(struct pci_dev *d)
{
    struct ciuki_nv61_env *e = ciuki_nv61_env;
    if (!bound(e, d)) return -ENODEV;
    if (e->pci_d3) return -EBUSY;
    e->state_saved = false; e->saved_control_count = 0;
    for (unsigned i = 0; i < 16; i++) {
        int ret = pci_read_config_dword(d, i * 4, &e->saved_config[i]);
        if (ret) return ret;
    }
    if ((e->saved_config[3] >> 16) & 0x7f) return -EINVAL;
    int cap = pci_find_capability(d, 0x10);
    if (cap) {
        static const unsigned offsets[] = {8, 16, 24, 28, 40, 48, 56};
        for (unsigned i = 0; i < ARRAY_SIZE(offsets); i++) {
            int base = 0, ret = exp_register(d, offsets[i], 2, &base);
            if (ret < 0) return ret;
            if (ret && (ret = save_control(d, base + offsets[i]))) return ret;
        }
    }
    cap = pci_find_capability(d, 7);
    if (cap && save_control(d, cap + 2)) return -EIO;
    if (e->pci_failed) return -EIO;
    e->state_saved = true;
    return 0;
}
void pci_restore_state(struct pci_dev *d)
{
    struct ciuki_nv61_env *e = ciuki_nv61_env;
    if (!bound(e, d) || !e->state_saved || e->pci_failed || e->pci_d3) return;
    u16 command;
    if (pci_read_config_word(d, 4, &command) || restore(d, 4, 2, command & ~7u)) return;
    for (unsigned i = 0; i < e->saved_control_count; i++)
        if (restore(d, e->saved_controls[i].offset, 2, e->saved_controls[i].value)) return;
    if (restore(d, 0x30, 4, e->saved_config[12])) return;
    for (int i = 9; i >= 4; i--) if (restore(d, i * 4, 4, e->saved_config[i])) return;
    if (restore(d, 0x0c, 2, e->saved_config[3] & 0xffff) ||
        restore(d, 0x3c, 1, e->saved_config[15] & 0xff) ||
        restore(d, 4, 2, e->saved_config[1] & 0xffff)) return;
    d->is_busmaster = !!(e->saved_config[1] & 4);
    e->state_saved = false;
}
int pci_set_power_state(struct pci_dev *d, pci_power_t state)
{
    struct ciuki_nv61_env *e = ciuki_nv61_env;
    if (!bound(e, d) || (state != PCI_D0 && state != PCI_D3hot)) return -EINVAL;
    int cap = pci_find_capability(d, 1);
    if (!cap || cap > 248) return e->pci_failed ? -EIO : -ENODEV;
    u16 csr, command;
    if (pci_read_config_word(d, cap + 4, &csr)) return -EIO;
    unsigned old = csr & 3;
    if (old == (unsigned)state) { e->pci_d3 = state != PCI_D0; return 0; }
    if (!e->io.power_ready) return -EOPNOTSUPP;
    /* fx-nvops round A6: the PCI core's own preconditions come before the
     * owner's proof, so a refusal leaves the owner's boundary untouched
     * (power_ready suspends the function's interrupt dispatch and revokes
     * its CPU views; nothing would give them back after a later -EBUSY). */
    if (state == PCI_D3hot && (pci_read_config_word(d, 4, &command) ||
        (command & 4) || !e->state_saved)) return -EBUSY;
    int ret = e->io.power_ready(e->io.ctx, state);
    if (ret) return ret;
    /* PME Status is W1C. D0 clears PME enable as in pci_power_up. Past the
     * owner's proof a failed write leaves the state unknown: a fault. */
    u16 next = state == PCI_D0 ? 0 : (csr & ~0x8003u) | state;
    if (pci_write_config_word(d, cap + 4, next)) return fault(e, "pci_power_write");
    e->pci_d3 = true;
    if (old == PCI_D3hot || state == PCI_D3hot) udelay(10000);
    else if (old == 2) udelay(200);
    if (pci_read_config_word(d, cap + 4, &csr)) return -EIO;
    if ((csr & 3) != (unsigned)state) return fault(e, "pci_power_readback");
    e->pci_d3 = state != PCI_D0;
    return 0;
}
