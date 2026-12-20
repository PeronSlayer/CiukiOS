/* SPDX-License-Identifier: GPL-2.0-only
 * Production NV61 PCI/I/O adapters on independent config/W1C fixtures.
 * The shared-layer suite separately tests the real I/O error unwind. */
#include "src/kernel/drivers/video/nv2d/nouveau61/pci.c"
#include "src/kernel/drivers/video/nv2d/nouveau61/port.c"
extern void *malloc(size_t);
extern void free(void *);
extern int puts(const char *);
extern int printf(const char *, ...);
extern void abort(void) __attribute__((noreturn));
#define CHECK(c) do { if (!(c)) { printf("PCI assertion line %u: %s\n", __LINE__, #c); abort(); } } while (0)
static u8 config[256], peer_config[256];
static unsigned reads, writes, allocated, delays, errors, io_calls, ready_calls;
static unsigned offsets[256], widths[256];
static bool oom, dropped, read_error, write_error;
static int ready_result;
static u32 get(const u8 *p, unsigned at, unsigned n)
{ u32 v = 0; for (unsigned i = 0; i < n; i++) v |= (u32)p[at + i] << (8 * i); return v; }
static void put(u8 *p, unsigned at, unsigned n, u32 v)
{ for (unsigned i = 0; i < n; i++) p[at + i] = v >> (8 * i); }
static int cfg_read(void *ctx, int at, u32 *v, int n)
{
    CHECK(ctx == config && range(at, n)); reads++;
    if (read_error) return -EIO;
    *v = get(config, at, n); return 0;
}
static int peer_read(void *ctx, u16 bdf, unsigned at, unsigned n, u32 *v)
{
    CHECK(ctx == config && range(at, n));
    if (bdf != 1) return -ENODEV;
    *v = get(peer_config, at, n); return 0;
}
static int cfg_write(void *ctx, int at, u32 v, int n)
{
    CHECK(ctx == config && range(at, n) && writes < ARRAY_SIZE(offsets));
    offsets[writes] = at; widths[writes++] = n;
    if (write_error) return -EIO;
    if (dropped) return 0;
    if (at == 4) {
        /* Any accidental full-word Status replay clears its W1C bits. */
        u16 status = get(config, 6, 2);
        put(config, at, n, v);
        if (n == 4) put(config, 6, 2, status & ~(v >> 16));
    } else if (at == 0xa4 && n == 2) {
        u16 status = get(config, at, n) & 0x8000;
        put(config, at, n, (v & ~0x8000u) | (status & ~v));
    } else put(config, at, n, v);
    return 0;
}
static int master(void *ctx, int enabled)
{
    u32 command;
    if (cfg_read(ctx, 4, &command, 2)) return -EIO;
    return cfg_write(ctx, 4, enabled ? command | 4u : command & ~4u, 2);
}
static int ready(void *ctx, int state)
{ CHECK(ctx == config && (state == PCI_D0 || state == PCI_D3hot)); ready_calls++; return ready_result; }
void ldrm_record(const char *fmt, ...) { (void)fmt; }
int ldrm_io_fault(const char *reason) { CHECK(reason && *reason); errors++; return -EIO; }
void ldrm_udelay(unsigned long us) { CHECK(us == 10000 || us == 200); delays += us; }
void *ldrm_kmalloc(size_t n, gfp_t flags)
{ if (oom) return NULL; void *p = malloc(n); if (p) { allocated++; if (flags & __GFP_ZERO) memset(p, 0, n); } return p; }
void ldrm_kfree(const void *p) { if (p) { CHECK(allocated); allocated--; free((void *)p); } }
int ldrm_warn(const char *f, int line, const char *why) { (void)f; (void)line; (void)why; abort(); }
void ldrm_bug(const char *f, int line) { (void)f; (void)line; abort(); }
static u32 gpu_read(void *ctx, int bar, u32 off) { (void)ctx; (void)bar; (void)off; io_calls++; return 0x12345678; }
static void gpu_write(void *ctx, int bar, u32 off, u32 value) { (void)ctx; (void)bar; (void)off; (void)value; io_calls++; }
static u16 gpu_read16(void *ctx, int bar, u32 off) { return gpu_read(ctx, bar, off); }
static u8 gpu_read8(void *ctx, int bar, u32 off) { return gpu_read(ctx, bar, off); }
static void gpu_write16(void *ctx, int bar, u32 off, u16 v) { gpu_write(ctx, bar, off, v); }
static void gpu_write8(void *ctx, int bar, u32 off, u8 v) { gpu_write(ctx, bar, off, v); }
static u8 port_read(void *ctx, u16 port) { return gpu_read(ctx, -1, port); }
static void port_write(void *ctx, u16 port, u8 v) { gpu_write(ctx, -1, port, v); }
static struct pci_bus bus;
static struct pci_dev owner, foreign;
static struct ciuki_nv61_env e;
static void setup(void)
{
    CHECK(!allocated);
    memset(config, 0, sizeof(config)); memset(peer_config, 0, sizeof(peer_config));
    put(config, 0, 4, 0x032210de); put(config, 4, 4, 0xf9100007);
    put(config, 0x0c, 4, 0x00004010); put(config, 0x10, 4, 0xe0000000);
    put(config, 0x14, 4, 0xd0000008); put(config, 0x30, 4, 0xc8000001);
    put(config, 0x34, 1, 0x43); put(config, 0x40, 4, 0x00019010);
    put(config, 0x48, 2, 0x1234); put(config, 0x50, 2, 0x0052);
    put(config, 0x90, 2, 0xa007); put(config, 0x92, 2, 0x1357);
    put(config, 0xa0, 2, 0x0001); put(config, 0xa4, 2, 0x8100);
    put(peer_config, 0, 4, 0x01a010de); put(peer_config, 8, 4, 0x060000a1);
    bus = (struct pci_bus){.number = 1};
    owner = (struct pci_dev){.bus = &bus, .devfn = 0, .vendor = 0x10de, .device = 0x0322};
    e = (struct ciuki_nv61_env){.pci_device = &owner.dev, .cfg = {.bus = 1, .devfn = 0},
        .io = {.ctx = config, .config_read = cfg_read, .config_write = cfg_write,
               .peer_read = peer_read, .bus_master = master, .power_ready = ready,
               .read = gpu_read, .write = gpu_write, .read16 = gpu_read16, .write16 = gpu_write16,
               .read8 = gpu_read8, .write8 = gpu_write8, .port_in = port_read, .port_out = port_write}};
    ciuki_nv61_env = &e;
    reads = writes = errors = delays = io_calls = ready_calls = 0;
    dropped = read_error = write_error = oom = false; ready_result = 0;
}
static void peer_and_capabilities(void)
{
    setup(); u32 v; u16 w;
    CHECK(pci_read_config_dword(&owner, 0, &v) == 0 && v == 0x032210de);
    CHECK(ciuki_nv61_pci_read_config(&owner, 0, NULL, 4) == -EINVAL);
    for (int n = 0; n <= 5; n++) if (n != 1 && n != 2 && n != 4)
        CHECK(ciuki_nv61_pci_read_config(&owner, 0, &v, n) == -EINVAL && v == ~0u);
    CHECK(ciuki_nv61_pci_read_config(&owner, 255, &v, 2) == -EINVAL);
    CHECK(pci_read_config_dword(&foreign, 0, &v) == -ENODEV && v == ~0u);
    CHECK(pci_write_config_word(&foreign, 4, 0) == -EACCES && !writes);
    CHECK(pci_get_domain_bus_and_slot(0, 1, 0) == &owner);
    CHECK(!pci_get_domain_bus_and_slot(1, 0, 1) && !pci_get_domain_bus_and_slot(0, 256, 1));
    CHECK(!pci_get_domain_bus_and_slot(0, 0, 2) && !e.pci_failed);
    oom = true; CHECK(!pci_get_domain_bus_and_slot(0, 0, 1)); oom = false;
    struct pci_dev *p = pci_get_domain_bus_and_slot(0, 0, 1);
    CHECK(p && p->class == 0x060000 && p->revision == 0xa1 && allocated == 1);
    CHECK(pci_get_domain_bus_and_slot(0, 0, 1) == p);
    pci_dev_put(p); CHECK(pci_read_config_dword(p, 8, &v) == 0 && v == 0x060000a1);
    CHECK(pci_write_config_dword(p, 8, 0) == -EACCES);
    CHECK(!pci_bus_read_config_dword(p->bus, 1, 8, &v) && v == 0x060000a1);
    put(peer_config, 0, 4, ~0u);
    CHECK(pci_read_config_dword(p, 0, &v) == -ENODEV && !e.pci_failed);
    CHECK(pci_find_capability(&owner, 0x10) == 0x40 && pci_find_capability(&owner, 7) == 0x90);
    CHECK(!pcie_capability_read_word(&owner, 8, &w) && w == 0x1234);
    CHECK(!pcie_capability_read_word(&owner, 24, &w) && !w); /* v1 endpoint: no slot */
    CHECK(pcie_capability_read_word(&owner, 9, &w) == -EINVAL);
    CHECK(!pcie_capability_read_dword(&owner, 4, &v));
    CHECK(!pcie_capability_write_word(&owner, 8, 0x42));
    CHECK(get(config, 0x48, 2) == 0x42);
    for (unsigned type = 0; type < 16; type++) {
        put(config, 0x42, 2, 1 | (type << 4));
        CHECK(!pcie_capability_read_word(&owner, 16, &w));
        bool link = type <= 1 || (type >= 4 && type <= 8);
        CHECK(w == (link ? 0x0052 : 0));
        CHECK(!pcie_capability_read_word(&owner, 26, &w));
        CHECK(w == (type == 4 || type == 6 ? 0x40 : 0));
        put(config, 0x42, 2, 0x101 | (type << 4));
        put(config, 0x58, 2, 0x37);
        CHECK(!pcie_capability_read_word(&owner, 24, &w));
        CHECK(w == (type == 4 || type == 6 ? 0x37 : 0));
    }
    put(config, 0x42, 2, 1);
    put(config, 0x40, 2, 0x40ff); CHECK(!pci_find_capability(&owner, 7));
    put(config, 0x40, 2, 0x4009); unsigned before = reads;
    CHECK(!pci_find_capability(&owner, 7) && reads - before < 110);
    ciuki_nv61_pci_cleanup(); CHECK(!allocated);
}
static void save_restore_and_pm(void)
{
    setup(); CHECK(!pci_save_state(&owner) && e.state_saved && e.saved_control_count == 3);
    e.io.power_ready = NULL; CHECK(pci_set_power_state(&owner, PCI_D3hot) == -EOPNOTSUPP);
    e.io.power_ready = ready; ready_result = -EBUSY;
    /* fx-nvops round A6: the PCI core's preconditions (DMA off, state saved)
     * refuse before the owner's proof is asked, so its boundary stays as it
     * was; then the owner's own refusal changes nothing either. */
    CHECK(pci_set_power_state(&owner, PCI_D3hot) == -EBUSY && !e.pci_d3 && !ready_calls);
    ready_result = 0; CHECK(pci_set_power_state(&owner, PCI_D3hot) == -EBUSY && !ready_calls); /* DMA active */
    ciuki_nv61_pci_disable_device(&owner);
    CHECK(!e.pci_failed && !owner.is_busmaster && (get(config, 4, 2) & 7) == 3);
    e.state_saved = false; CHECK(pci_set_power_state(&owner, PCI_D3hot) == -EBUSY && !ready_calls);
    e.state_saved = true; ready_result = -EBUSY;
    CHECK(pci_set_power_state(&owner, PCI_D3hot) == -EBUSY && ready_calls == 1 && !e.pci_d3 &&
          (get(config, 0xa4, 2) & 3) == 0);
    ready_result = 0;
    CHECK(!pci_set_power_state(&owner, PCI_D3hot) && e.pci_d3 && delays == 10000 && ready_calls == 2);
    CHECK(get(config, 0xa4, 2) == 0x8103); /* PME status survived */
    CHECK(ciuki_nv61_pci_enable_device(&owner) == -EBUSY && pci_save_state(&owner) == -EBUSY);
    CHECK(!pci_set_power_state(&owner, PCI_D0) && !e.pci_d3 && delays == 20000);
    CHECK(get(config, 0xa4, 2) == 0x8000);
    put(config, 0x10, 4, 0); put(config, 0x14, 4, 0); put(config, 0x30, 4, 0);
    put(config, 0x48, 2, 0); put(config, 0x50, 2, 0); put(config, 0x92, 2, 0);
    writes = 0; pci_restore_state(&owner);
    CHECK(!e.state_saved && !e.pci_failed && owner.is_busmaster);
    CHECK(get(config, 0x10, 4) == 0xe0000000 && get(config, 0x14, 4) == 0xd0000008);
    CHECK(get(config, 4, 4) == 0xf9100007 && get(config, 0x48, 2) == 0x1234);
    CHECK(offsets[0] == 4 && widths[0] == 2 && offsets[writes - 1] == 4 && widths[writes - 1] == 2);
    unsigned control_at = 0, bar_at = 0;
    for (unsigned i = 0; i < writes; i++) {
        CHECK(offsets[i] != 6 && offsets[i] != 0 && offsets[i] != 8 && offsets[i] != 0x2c);
        if (offsets[i] == 0x48) control_at = i;
        if (offsets[i] == 0x10) bar_at = i;
    }
    CHECK(control_at && bar_at > control_at);
    unsigned before = writes; pci_restore_state(&owner); CHECK(writes == before);
    ciuki_nv61_pci_disable_device(&owner); ciuki_nv61_pci_set_master(&owner);
    CHECK(!e.pci_failed && owner.is_busmaster && get(config, 4, 4) == 0xf9100007);
    CHECK(!ciuki_nv61_pci_enable_device(&owner));
    CHECK(pci_set_power_state(&owner, 4) == -EINVAL);
    put(config, 0x90, 2, 7); CHECK(pci_set_power_state(&owner, PCI_D3hot) == -ENODEV);
    /* PCIe v2 endpoint: device/link controls and their v2 forms; PCI-X. */
    setup(); put(config, 0x42, 2, 2); CHECK(!pci_save_state(&owner) && e.saved_control_count == 5);
    setup(); put(config, 0x0e, 1, 1); CHECK(pci_save_state(&owner) == -EINVAL && !e.state_saved);
}
static void failure_and_io(void)
{
    setup(); u32 v;
    put(config, 0, 4, ~0u);
    CHECK(pci_read_config_dword(&owner, 8, &v) == -EIO && e.pci_failed && errors == 1);
    unsigned before = reads; CHECK(pci_read_config_dword(&owner, 4, &v) == -EIO && reads == before);
    setup(); write_error = true;
    CHECK(pci_write_config_word(&owner, 4, 3) == -EIO && e.pci_failed && errors == 1);
    setup(); CHECK(!pci_save_state(&owner)); put(config, 0x10, 4, 0); dropped = true;
    pci_restore_state(&owner); CHECK(e.pci_failed && e.state_saved && errors == 1);
    setup(); CHECK(!pci_save_state(&owner)); ciuki_nv61_pci_disable_device(&owner); dropped = true;
    CHECK(pci_set_power_state(&owner, PCI_D3hot) == -EIO && e.pci_d3 && e.pci_failed);
    /* fx-nvops round A6: past the owner's proof a failed PMCSR write is a
     * fault (state unknown), never a plain refusal. */
    setup(); CHECK(!pci_save_state(&owner)); ciuki_nv61_pci_disable_device(&owner); write_error = true;
    CHECK(pci_set_power_state(&owner, PCI_D3hot) == -EIO && e.pci_failed && ready_calls == 1 && errors == 1);
    setup(); read_error = true; ciuki_nv61_pci_set_master(&owner);
    CHECK(owner.is_busmaster && e.pci_failed);
    setup(); dropped = true; ciuki_nv61_pci_disable_device(&owner); CHECK(e.pci_failed);
    setup(); e.pci_d3 = true;
    u32 data = 0xabcdef01, copy = 0;
    CHECK(ciuki_nv61_ioread32(&data) == ~0u);
    CHECK(ciuki_nv61_ioread16(&data) == 0xffff && ciuki_nv61_ioread8(&data) == 0xff);
    ciuki_nv61_iowrite32(0, &data); ciuki_nv61_iowrite16(0, &data); ciuki_nv61_iowrite8(0, &data);
    ciuki_nv61_memcpy_fromio(&copy, &data, sizeof(data));
    ciuki_nv61_memcpy_toio(&data, &copy, sizeof(data)); ciuki_nv61_memset_io(&data, 0, sizeof(data));
    CHECK(ciuki_nv61_inb(0x3c0) == 0xff); ciuki_nv61_outb(0, 0x3c0);
    CHECK(data == 0xabcdef01 && copy == 0 && errors == 11 && !io_calls);
    e.pci_d3 = false; CHECK(ciuki_nv61_ioread32(&data) == data);
}
int main(void)
{
    peer_and_capabilities(); save_restore_and_pm(); failure_and_io();
    ciuki_nv61_env = NULL;
    CHECK(ciuki_nv61_pci_enable_device(&owner) == -ENODEV);
    puts("NV61 PCI: bound identity/ranges, read-only peers, capabilities, W1C/control/BAR ordering, native PM and retained I/O faults PASS");
    return 0;
}
