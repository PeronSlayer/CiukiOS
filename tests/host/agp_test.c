/* fx-agpport host test: the unmodified Linux v6.1.100 agpgart (core,
 * intel-agp/intel-gtt, via-agp, nvidia-agp, drm_agpsupport) over
 * src/kernel/drivers/agp/linux_port.c, on modelled host bridges of the
 * hardware baseline (docs/design/hardware-baseline.md): Intel 830MP with an
 * AGP S3 SuperSavage (trial laptop), 440BX, i815, i845, VIA KT266 and
 * NVIDIA nForce2 desktops, plus the failure paths.
 *
 * The model keeps two copies of RAM: the CPU view (what the code writes
 * through the write-back direct map) and the device view, updated only by
 * the platform's write-back of the CPU caches. A bridge configuration write
 * that hands it a GATT the device view does not yet hold, or AGP data the
 * device cannot see, is a failure: that is the coherence contract that
 * replaces Linux's uncached GATT and pages on CiukiOS.
 *
 * One scenario per process: ./agp_test <scenario>.
 *
 * fx-legacydrm round 6 (docs/design/mesa-drm-port.md L.12.5): an integrated
 * i810 (82810 MCH + its graphics device as the requester) whose GTT is the
 * firmware's table, modelled in the device's MMIO (PGETBL_CTL 0x2020, the
 * PTE window at 0x10000): intel-gtt.c's i81x_gtt_driver with the S1/S2 hunks
 * keeps PGETBL_CTL and every firmware/2D entry, clears and binds only the
 * range the display owner gave. Scenarios i810, i810-no-range, i810-gtt-off. */
#include <ciuki/agp.h>
#include "../../src/kernel/drivers/agp/i81x_owner.h"
#include <ciuki/system_settings.h>
#include "../../src/kernel/drivers/video/xddx/include/services.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* ------------------------------------------------------------ RAM model */
#define RAM_BASE 0x00400000u
#define RAM_PAGES (48u * 256u)   /* 48 MiB */
static unsigned char *cpu_ram, *dev_ram;
static unsigned char used[RAM_PAGES];
/* fx-gq3b: the kernel's page descriptor pins (pmm_free panics on a pinned
 * page): a free of a page the GART still names is a failure. */
static unsigned pins[RAM_PAGES], pinned_total, foreign_pins;
static unsigned live_pages, live_allocs, flushes, alloc_calls;
static int fail_contig, fail_after = -1;
static int fail_heap_after = -1;
static uint64_t clock_us;
static int fail_i81x_map;
static uint32_t *corrupt_on_flush;

static uint32_t m_alloc_pages(void *ctx, unsigned count, bool zero)
{
    (void)ctx;
    alloc_calls++;
    if (fail_after >= 0 && (int)alloc_calls > fail_after) return 0;
    if (count > 1 && fail_contig) return 0;
    for (unsigned i = 0; i + count <= RAM_PAGES; i++) {
        unsigned j = 0;
        while (j < count && !used[i + j]) j++;
        if (j < count) { i += j; continue; }
        for (j = 0; j < count; j++) used[i + j] = 1;
        /* Freed pages keep stale bytes, as real RAM does. */
        if (zero) memset(cpu_ram + (size_t)i * 4096u, 0, (size_t)count * 4096u);
        live_pages += count;
        return RAM_BASE + i * 4096u;
    }
    return 0;
}
static void m_free_pages(void *ctx, uint32_t phys, unsigned count)
{
    (void)ctx;
    CHECK(phys >= RAM_BASE && !(phys & 4095u));
    unsigned i = (phys - RAM_BASE) / 4096u;
    for (unsigned j = 0; j < count; j++) {
        CHECK(i + j < RAM_PAGES && used[i + j]);
        CHECK(!pins[i + j]);   /* fx-gq3b: never free a page the device may still fetch */
        used[i + j] = 0;
    }
    memset(cpu_ram + (size_t)i * 4096u, 0x5a, (size_t)count * 4096u);
    live_pages -= count;
}
static void *m_p2v(void *ctx, uint32_t phys)
{
    (void)ctx;
    CHECK(phys >= RAM_BASE && phys < RAM_BASE + RAM_PAGES * 4096u);
    return cpu_ram + (phys - RAM_BASE);
}
static uint32_t m_v2p(void *ctx, const volatile void *v)
{
    (void)ctx;
    const unsigned char *p = (const unsigned char *)v;
    CHECK(p >= cpu_ram && p < cpu_ram + (size_t)RAM_PAGES * 4096u);
    return RAM_BASE + (uint32_t)(p - cpu_ram);
}
static void m_pin(void *ctx, uint32_t phys, unsigned count)
{
    (void)ctx;
    for (unsigned j = 0; j < count; j++) {
        uint32_t p = phys + j * 4096u;
        if (p < RAM_BASE || p >= RAM_BASE + RAM_PAGES * 4096u) { foreign_pins++; continue; }
        CHECK(!(p & 4095u) && used[(p - RAM_BASE) / 4096u]);   /* only allocated pages */
        pins[(p - RAM_BASE) / 4096u]++; pinned_total++;
    }
}
static void m_unpin(void *ctx, uint32_t phys, unsigned count)
{
    (void)ctx;
    for (unsigned j = 0; j < count; j++) {
        uint32_t p = phys + j * 4096u;
        if (p < RAM_BASE || p >= RAM_BASE + RAM_PAGES * 4096u) continue;
        CHECK(pins[(p - RAM_BASE) / 4096u]);   /* no unbalanced unpin */
        pins[(p - RAM_BASE) / 4096u]--; pinned_total--;
    }
}
static bool page_pinned(uint32_t phys) { return phys >= RAM_BASE && phys < RAM_BASE + RAM_PAGES * 4096u && pins[(phys - RAM_BASE) / 4096u]; }
static void *m_alloc(void *ctx, size_t bytes)
{
    (void)ctx;
    if (fail_heap_after == 0) return NULL;
    if (fail_heap_after > 0) fail_heap_after--;
    void *p = calloc(1, bytes);
    if (p) live_allocs++;
    return p;
}
static void m_free(void *ctx, void *p) { (void)ctx; if (p) { live_allocs--; free(p); } }
/* fx-radeonops (row 4): the ATI host bridge's BAR1 registers (ati-agp.c
 * ATI_GART_*). A write-back marks ATI_GART_CACHE_CNTRL, so a TLB flush
 * request (1) still present after a bind proves no write-back followed it:
 * the GATT was published before the bridge was told. */
#define ATI_CACHE_CNTRL (0x0c / 4)
#define ATI_WRITE_BACK_MARK 0xdeadu
static uint32_t ati_regs[1024], ati_mmadr;
static void m_flush(void *ctx)
{
    (void)ctx; flushes++; memcpy(dev_ram, cpu_ram, (size_t)RAM_PAGES * 4096u);
    if (ati_mmadr) ati_regs[ATI_CACHE_CNTRL] = ATI_WRITE_BACK_MARK;
    if (corrupt_on_flush) *corrupt_on_flush ^= 0x1000u;
}
static uint32_t dev_read32(uint32_t phys) { uint32_t v; memcpy(&v, dev_ram + (phys - RAM_BASE), 4); return v; }
static uint32_t cpu_read32(uint32_t phys) { uint32_t v; memcpy(&v, cpu_ram + (phys - RAM_BASE), 4); return v; }

/* ------------------------------------------------------------ PCI model */
struct fn {
    uint8_t bus, dev, fn;
    uint8_t cfg[256], wmask[256];
    uint32_t bar0_size;
    unsigned reads, writes;
};
static struct fn fns[16];
static unsigned fn_count;
static struct { unsigned fn; uint16_t where; unsigned bytes; uint32_t value; } wlog[4096];
static unsigned wlog_count;
static unsigned stale_gatt_writes;  /* config writes while the device GATT is stale */
static uint32_t gatt_watch_base, gatt_watch_entries;
static uint64_t msr[16]; static uint32_t msr_id[16]; static unsigned msr_count;
static unsigned char aperture_mmio[33 * 4096];
static int claim_error; static unsigned claims, releases;
static char logbuf[1 << 16]; static size_t loglen;

static struct fn *add_fn(uint8_t bus, uint8_t dev, uint8_t f, uint16_t vendor, uint16_t device,
                         uint8_t cls, uint8_t sub, uint8_t hdr)
{
    struct fn *x = &fns[fn_count++];
    memset(x, 0, sizeof(*x));
    x->bus = bus; x->dev = dev; x->fn = f;
    x->cfg[0] = (uint8_t)vendor; x->cfg[1] = (uint8_t)(vendor >> 8);
    x->cfg[2] = (uint8_t)device; x->cfg[3] = (uint8_t)(device >> 8);
    x->cfg[0x0a] = sub; x->cfg[0x0b] = cls; x->cfg[0x0e] = hdr;
    x->cfg[0x04] = 0x06; /* memory + master as the firmware left a bridge */
    memset(x->wmask, 0xff, sizeof(x->wmask));
    for (unsigned i = 0; i < 0x0c; i++) x->wmask[i] = 0;
    x->wmask[4] = 0xff; x->wmask[5] = 0xff; x->wmask[0x0d] = 0xff;
    x->wmask[0x0e] = 0;
    return x;
}
static void put32(struct fn *x, unsigned at, uint32_t v) { memcpy(x->cfg + at, &v, 4); }
static uint32_t get32(const struct fn *x, unsigned at) { uint32_t v; memcpy(&v, x->cfg + at, 4); return v; }
static void set_bar0(struct fn *x, uint32_t base, uint32_t size)
{
    put32(x, 0x10, base | 8u); x->bar0_size = size;
    uint32_t m = ~(size - 1) & ~0xfu;
    memcpy(x->wmask + 0x10, &m, 4);
}
static void add_agp_cap(struct fn *x, uint8_t at, uint32_t version_word, uint32_t status)
{
    x->cfg[0x06] |= 0x10; x->cfg[0x34] = at;
    put32(x, at, version_word); put32(x, at + 4, status); put32(x, at + 8, 0);
    memset(x->wmask + at, 0, 8);
}
static struct fn *find_fn(uint8_t bus, uint8_t devfn)
{
    for (unsigned i = 0; i < fn_count; i++)
        if (fns[i].bus == bus && ((fns[i].dev << 3) | fns[i].fn) == devfn) return &fns[i];
    return NULL;
}
static unsigned m_pci_count(void *ctx) { (void)ctx; return fn_count; }
static bool m_pci_get(void *ctx, unsigned i, struct ciuki_agp_pci *o)
{
    (void)ctx;
    if (i >= fn_count) return false;
    const struct fn *x = &fns[i];
    *o = (struct ciuki_agp_pci){ .bus = x->bus, .dev = x->dev, .fn = x->fn, .header_type = x->cfg[0x0e],
        .vendor = (uint16_t)(x->cfg[0] | x->cfg[1] << 8), .device = (uint16_t)(x->cfg[2] | x->cfg[3] << 8),
        .class_code = x->cfg[0x0b], .subclass = x->cfg[0x0a], .prog_if = x->cfg[0x09], .revision = x->cfg[0x08] };
    for (unsigned b = 0; b < 6; b++) o->bar[b] = get32(x, 0x10 + b * 4);
    return true;
}
static uint32_t m_cfg_read(void *ctx, uint8_t bus, uint8_t devfn, uint16_t where, unsigned bytes)
{
    (void)ctx;
    struct fn *x = find_fn(bus, devfn);
    if (!x) return bytes == 1 ? 0xffu : bytes == 2 ? 0xffffu : 0xffffffffu;
    x->reads++;
    uint32_t v = 0;
    memcpy(&v, x->cfg + where, bytes);
    return v;
}
/* A write naming the GATT to the bridge (base, control or TLB flush) must
 * find the device view up to date. */
static void check_gatt_published(void)
{
    for (uint32_t i = 0; i < gatt_watch_entries; i++)
        if (dev_read32(gatt_watch_base + i * 4) != cpu_read32(gatt_watch_base + i * 4)) { stale_gatt_writes++; return; }
}
static void m_cfg_write(void *ctx, uint8_t bus, uint8_t devfn, uint16_t where, unsigned bytes, uint32_t v)
{
    (void)ctx;
    struct fn *x = find_fn(bus, devfn);
    CHECK(x);
    x->writes++;
    CHECK(wlog_count < 4096);
    wlog[wlog_count++] = (__typeof__(wlog[0])){ (unsigned)(x - fns), where, bytes, v };
    if (gatt_watch_entries) check_gatt_published();
    for (unsigned i = 0; i < bytes; i++) {
        uint8_t m = x->wmask[where + i];
        x->cfg[where + i] = (uint8_t)((x->cfg[where + i] & ~m) | ((v >> (8 * i)) & m));
    }
}
/* fx-legacydrm round 6: the i810 graphics device's MMIO (MMADR, BAR1):
 * registers and the 64 KiB PTE window of a 64 MiB aperture. */
static uint32_t i810_mmio[0x80000 / 4], i810_mmadr;
static void *m_ioremap(void *ctx, uint32_t phys, uint32_t bytes)
{
    (void)ctx;
    if (fail_i81x_map && bytes == 0x20000u) return NULL;
    if (i810_mmadr && phys >= i810_mmadr && (uint64_t)phys + bytes <= (uint64_t)i810_mmadr + sizeof(i810_mmio))
        return (unsigned char *)i810_mmio + (phys - i810_mmadr);
    if (ati_mmadr && phys == ati_mmadr) { CHECK(bytes == sizeof(ati_regs)); return ati_regs; }
    CHECK(bytes <= sizeof(aperture_mmio)); return aperture_mmio;
}
static void m_iounmap(void *ctx, void *v, uint32_t bytes) { (void)ctx; (void)v; (void)bytes; }
static uint64_t *msr_slot(uint32_t id)
{
    for (unsigned i = 0; i < msr_count; i++) if (msr_id[i] == id) return &msr[i];
    msr_id[msr_count] = id; msr[msr_count] = 0; return &msr[msr_count++];
}
static uint64_t m_rdmsr(void *ctx, uint32_t id) { (void)ctx; return *msr_slot(id); }
static void m_wrmsr(void *ctx, uint32_t id, uint64_t v) { (void)ctx; *msr_slot(id) = v; }
static uint64_t m_now(void *ctx) { (void)ctx; return clock_us += 10; }
static void m_delay(void *ctx, unsigned us) { (void)ctx; clock_us += us; }
static uint32_t m_total(void *ctx) { (void)ctx; return 256u * 256u; } /* 256 MiB, the trial laptop */
static int m_claim(void *ctx, uint32_t base, uint32_t bytes) { (void)ctx; (void)base; (void)bytes; if (!claim_error) claims++; return claim_error; }
static void m_release(void *ctx) { (void)ctx; releases++; }
static void m_log(void *ctx, const char *line)
{
    (void)ctx;
    size_t n = strlen(line);
    if (loglen + n + 2 < sizeof(logbuf)) { memcpy(logbuf + loglen, line, n); loglen += n; logbuf[loglen++] = '\n'; logbuf[loglen] = 0; }
    printf("%s\n", line);
}
static int m_vformat(char *b, size_t n, const char *f, va_list ap) { return vsnprintf(b, n, f, ap); }
static bool no_platform;
/* fx-bootmap: the port's PCI tables, kept for the boot (not live_allocs). */
static void *m_storage(void *ctx, size_t bytes) { (void)ctx; return calloc(1, bytes); }
static struct ciuki_agp_platform model = {
    .pci_count = m_pci_count, .pci_get = m_pci_get, .cfg_read = m_cfg_read, .cfg_write = m_cfg_write,
    .alloc_pages = m_alloc_pages, .free_pages = m_free_pages, .phys_to_virt = m_p2v, .virt_to_phys = m_v2p,
    .alloc = m_alloc, .free = m_free, .flush_caches = m_flush, .ioremap = m_ioremap, .iounmap = m_iounmap,
    .rdmsr = m_rdmsr, .wrmsr = m_wrmsr, .now_us = m_now, .delay_us = m_delay, .total_pages = m_total,
    .claim_aperture = m_claim, .release_aperture = m_release, .vformat = m_vformat, .log = m_log,
    .pin_pages = m_pin, .unpin_pages = m_unpin, .storage = m_storage,
};
const struct ciuki_agp_platform *ciuki_agp_platform_get(void) { return no_platform ? NULL : &model; }

/* ------------------------------------------------------------- helpers */
static bool logged(const char *s) { return strstr(logbuf, s) != NULL; }
static unsigned writes_to(const struct fn *x, uint16_t where, unsigned bytes, uint32_t value)
{
    unsigned n = 0;
    for (unsigned i = 0; i < wlog_count; i++)
        if (&fns[wlog[i].fn] == x && wlog[i].where == where && wlog[i].bytes == bytes && wlog[i].value == value) n++;
    return n;
}
static int last_write(const struct fn *x, uint16_t where)
{
    for (int i = (int)wlog_count - 1; i >= 0; i--) if (&fns[wlog[i].fn] == x && wlog[i].where == where) return i;
    return -1;
}
static struct ciuki_agp_pci requester_of(const struct fn *x)
{
    struct ciuki_agp_pci p; CHECK(m_pci_get(NULL, (unsigned)(x - fns), &p)); return p;
}
static void setup(void)
{
    cpu_ram = calloc(RAM_PAGES, 4096); dev_ram = calloc(RAM_PAGES, 4096);
    CHECK(cpu_ram && dev_ram);
    memset(cpu_ram, 0xa5, (size_t)RAM_PAGES * 4096u);  /* stale RAM */
    memcpy(dev_ram, cpu_ram, (size_t)RAM_PAGES * 4096u);
}
static void teardown_and_check_leaks(void)
{
    ciuki_agp_shutdown();
    CHECK(pinned_total == 0);
    CHECK(live_pages == 0);
    CHECK(live_allocs == 0);
}

/* The full sequence of xf86-video-savage 2.3.9 SAVAGEDRIAgpInit with the
 * SuperSavage defaults (savage_driver.c: AgpDMA, no command/vertex DMA,
 * agpMode SAVAGE_DEFAULT_AGP_MODE 1, agpSize 16 MiB) on any bridge. */
struct client { uint32_t handle, bus, bytes; };
static struct client savage_agp_init(uint32_t expect_base, uint32_t entry_mask)
{
    struct ciuki_agp_info info;
    CHECK(!ciuki_agp_drm_acquire());
    CHECK(!ciuki_agp_drm_info(&info));
    CHECK(info.aperture_base == expect_base);
    uint32_t mode = (info.mode & ~7u) | 1u;   /* SAVAGESetAgpMode, agpMode 1 */
    CHECK(!ciuki_agp_drm_enable(mode));
    CHECK(!ciuki_agp_set_master());
    struct client c = { .bytes = 16u << 20 };
    CHECK(!ciuki_agp_drm_alloc(c.bytes, &c.handle));
    unsigned before = stale_gatt_writes;
    CHECK(!ciuki_agp_drm_bind(c.handle, 0, &c.bus));
    CHECK(stale_gatt_writes == before);
    CHECK(c.bus == expect_base);
    /* Every bound entry, as the device reads it, maps a distinct page. */
    struct ciuki_agp_status st; ciuki_agp_status_get(&st);
    for (uint32_t i = 0; i < c.bytes / 4096u; i++) {
        uint32_t e = dev_read32(st.gatt_phys + i * 4u);
        CHECK((e & 0xfffu) == entry_mask);
        CHECK((e & ~0xfffu) >= RAM_BASE && (e & ~0xfffu) < RAM_BASE + RAM_PAGES * 4096u);
        CHECK(used[((e & ~0xfffu) - RAM_BASE) / 4096u]);
    }
    return c;
}
/* The CPU writes a texture into bound pages; the device must read it. */
static void texture_round_trip(const struct client *c, uint32_t gatt)
{
    static unsigned char tex[3 * 4096 + 77], back[sizeof(tex)];
    for (unsigned i = 0; i < sizeof(tex); i++) tex[i] = (unsigned char)(i * 31u + 7u);
    unsigned f = flushes;
    CHECK(!ciuki_agp_write(c->handle, 4096u - 13u, tex, sizeof(tex)));
    CHECK(flushes == f + 1);
    CHECK(!ciuki_agp_read(c->handle, 4096u - 13u, back, sizeof(back)));
    CHECK(!memcmp(tex, back, sizeof(tex)));
    for (unsigned i = 0; i < sizeof(tex); i++) {
        uint32_t ap = 4096u - 13u + i;  /* aperture offset */
        uint32_t page = dev_read32(gatt + (ap / 4096u) * 4u) & ~0xfffu;
        CHECK(dev_ram[page - RAM_BASE + ap % 4096u] == tex[i]);
    }
    CHECK(ciuki_agp_write(c->handle, c->bytes - 4u, tex, 8) == -22);   /* beyond the region */
    CHECK(ciuki_agp_write(c->handle + 7u, 0, tex, 8) == -22);          /* unknown handle */
}

/* --------------------------------------------------------- scenarios */
static struct fn *t23_bridge, *t23_savage, *t23_igd, *t23_p2p;
static void put16(struct fn *x, unsigned at, uint16_t v) { memcpy(x->cfg + at, &v, 2); }
static void model_t23(uint8_t apsize, uint32_t apbase)
{
    /* 830MP host bridge (82830 MCH, PCI_DEVICE_ID_INTEL_82830_HB), AGP 2.0
     * capability, status 1x/2x/4x + SBA, RQ 31. Registers per
     * intel-agp.h: NBXCFG 0x50, AGPCTRL 0xb0, APSIZE 0xb4, ATTBASE 0xb8,
     * I830_ERRSTS 0x92. */
    t23_bridge = add_fn(0, 0, 0, 0x8086, 0x3575, 0x06, 0x00, 0x00);
    set_bar0(t23_bridge, apbase, 256u << 20);
    add_agp_cap(t23_bridge, 0xa0, 0x00200002u, 0x1f000217u);
    t23_bridge->cfg[0x50] = 0x10; t23_bridge->cfg[0xb4] = apsize;
    /* PCI-to-AGP bridge (82830 device 1): bus 0 -> secondary/subordinate 1,
     * the firmware's I/O, memory (Savage MMIO) and prefetchable (LFB)
     * windows, decode and bus mastering on, as a BIOS leaves it. */
    t23_p2p = add_fn(0, 1, 0, 0x8086, 0x3576, 0x06, 0x04, 0x01);
    t23_p2p->cfg[0x04] = 0x07; t23_p2p->cfg[0x0d] = 0x20;
    t23_p2p->cfg[0x18] = 0; t23_p2p->cfg[0x19] = 1; t23_p2p->cfg[0x1a] = 1;
    t23_p2p->cfg[0x1c] = 0x30; t23_p2p->cfg[0x1d] = 0x30;
    put16(t23_p2p, 0x20, 0xc000); put16(t23_p2p, 0x22, 0xc010);
    put16(t23_p2p, 0x24, 0xe800); put16(t23_p2p, 0x26, 0xeff0);
    t23_igd = add_fn(0, 2, 0, 0x8086, 0x3577, 0x03, 0x00, 0x00); /* a display it must not touch */
    add_fn(0, 31, 0, 0x8086, 0x248c, 0x06, 0x01, 0x80);      /* ICH3-M LPC */
    /* S3 SuperSavage IX/C on the AGP bus: AGP 2.0, 1x/2x + SBA, RQ 31. */
    t23_savage = add_fn(1, 0, 0, 0x5333, 0x8c2e, 0x03, 0x00, 0x00);
    add_agp_cap(t23_savage, 0x80, 0x00200002u, 0x1f000203u);
    t23_savage->cfg[0x04] = 0x03; t23_savage->cfg[0x0d] = 0;
}
static void scenario_t23(void)
{
    setup(); model_t23(0x00, 0xe0000000u);
    struct ciuki_agp_pci req = requester_of(t23_savage);
    struct ciuki_agp_status st;
    CHECK(!ciuki_agp_bringup(&req, &st));
    CHECK(st.up && st.vendor == 0x8086 && st.device == 0x3575 && !strcmp(st.chipset, "intel-agp"));
    CHECK(st.aperture_base == 0xe0000000u && st.aperture_bytes == 256u << 20 && st.gatt_entries == 65536);
    CHECK(st.major == 2 && st.minor == 0 && st.mode == 0x1f000217u);
    CHECK(logged("[agp] linux: info 0000:00:00.0: Intel 830M Chipset"));
    CHECK(logged("[agp] bridge vendor=8086 device=3575 driver=intel-agp aperture=e0000000 aperture_mb=256 gatt="));
    CHECK(claims == 1);
    /* intel_830mp_configure, in order (intel-agp.c v6.1.100). */
    CHECK(writes_to(t23_bridge, 0xb4, 1, 0x00) == 1);
    CHECK(writes_to(t23_bridge, 0xb8, 4, st.gatt_phys) == 1);
    CHECK(writes_to(t23_bridge, 0xb0, 4, 0) == 1);
    CHECK(writes_to(t23_bridge, 0x50, 2, 0x0210) == 1);
    CHECK(writes_to(t23_bridge, 0x92, 2, 0x1c) == 1);
    CHECK(last_write(t23_bridge, 0xb4) < last_write(t23_bridge, 0xb8));
    CHECK(get32(t23_bridge, 0x10) == 0xe0000008u && last_write(t23_bridge, 0x10) < 0);  /* assigned BAR untouched */
    /* The GATT was in device-visible memory before ATTBASE named it. */
    for (uint32_t i = 0; i < st.gatt_entries; i++) CHECK(dev_read32(st.gatt_phys + i * 4u) == cpu_read32(st.gatt_phys + i * 4u));
    uint32_t scratch = dev_read32(st.gatt_phys);
    CHECK((scratch & 0xfffu) == 0x17u && scratch == dev_read32(st.gatt_phys + 4u * 65535u));
    CHECK(t23_igd->reads == 0 && t23_igd->writes == 0);
    gatt_watch_base = st.gatt_phys; gatt_watch_entries = st.gatt_entries;

    struct client c = savage_agp_init(0xe0000000u, 0x17u);
    /* agp_generic_enable: RQ min(31,31,31), SBA on all three, rate 1x,
     * AGP_ENABLE, written to every AGP device (agp_device_command). */
    CHECK(get32(t23_bridge, 0xa8) == 0x1f000301u && get32(t23_savage, 0x88) == 0x1f000301u);
    CHECK(logged("[agp] enable requested=1f000211 bridge_command=1f000301 device_command=1f000301 rate=1x sba=1 fw=0"));
    CHECK((t23_savage->cfg[0x04] & 4) && t23_savage->cfg[0x0d] == 64); /* savage_driver_load pci_set_master */
    /* intel_8xx_tlbflush after the bind: clear bit 7, then set it. */
    int clr = -1, set = -1;
    for (int i = 0; i < (int)wlog_count; i++) if (&fns[wlog[i].fn] == t23_bridge && wlog[i].where == 0xb0) {
        if (!(wlog[i].value & 0x80)) clr = i; else if (clr >= 0) set = i;
    }
    CHECK(clr >= 0 && set > clr);
    CHECK(logged("[agp] bind handle=1 pg_start=0 pages=4096 bus=e0000000 binds=1 unbinds=0"));
    texture_round_trip(&c, st.gatt_phys);

    /* Upstream refusals: double bind, overlapping bind. */
    CHECK(ciuki_agp_drm_bind(c.handle, 0, NULL) == -22);
    uint32_t h2; CHECK(!ciuki_agp_drm_alloc(4096, &h2));
    CHECK(ciuki_agp_drm_bind(h2, 4096, NULL) == -16);
    CHECK(!ciuki_agp_drm_bind(h2, 16u << 20, NULL));
    CHECK(!ciuki_agp_drm_free(h2));
    CHECK(dev_read32(st.gatt_phys + 4096u * 4u) == scratch);

    CHECK(!ciuki_agp_drm_unbind(c.handle));
    for (uint32_t i = 0; i < 4096; i++) CHECK(dev_read32(st.gatt_phys + i * 4u) == scratch);
    CHECK(ciuki_agp_drm_unbind(c.handle) == -22);
    CHECK(!ciuki_agp_drm_free(c.handle));
    CHECK(!ciuki_agp_drm_release());
    struct ciuki_agp_stats s; ciuki_agp_stats_get(&s);
    CHECK(s.allocs == 2 && s.frees == 2 && s.binds == 2 && s.unbinds == 2 && s.bound_pages == 0);
    CHECK(stale_gatt_writes == 0);
    /* Repeat bring-up may only reuse this exact requester's singleton. */
    CHECK(!ciuki_agp_bringup(&req, NULL));
    struct ciuki_agp_pci other = req; other.fn ^= 1;
    CHECK(ciuki_agp_bringup(&other, &st) == -16 && !st.up && !strcmp(st.reason, "requester_mismatch"));
    other = req; other.device ^= 1;
    CHECK(ciuki_agp_bringup(&other, NULL) == -16);
    CHECK(ciuki_agp_bringup(NULL, NULL) == -16);
    CHECK(!ciuki_agp_bringup(&req, NULL));
    gatt_watch_entries = 0;
    teardown_and_check_leaks();
    /* intel_8xx_cleanup: NBXCFG bit 9 off, previous aperture size. */
    CHECK((t23_bridge->cfg[0x50] & 2) == 0 && writes_to(t23_bridge, 0xb4, 1, 0x00) == 2);
    CHECK(releases == 1);
    puts("AGP 830MP + SuperSavage: probe, GATT, enable 1x, 16 MiB bind/flush/unbind, coherence, cleanup PASS");
}
static void scenario_440bx(void)
{
    setup();
    struct fn *b = add_fn(0, 0, 0, 0x8086, 0x7190, 0x06, 0x00, 0x00);
    set_bar0(b, 0xe4000000u, 64u << 20);
    add_agp_cap(b, 0xa0, 0x00100002u, 0x1f000203u);
    b->cfg[0xb4] = 48;                  /* intel_generic_sizes: 64 MiB */
    b->cfg[0x50] = 0x00; b->cfg[0x51] = 0x04;  /* NBXCFG bit 10 set */
    add_fn(0, 1, 0, 0x8086, 0x7191, 0x06, 0x04, 0x01);
    add_fn(0, 7, 0, 0x8086, 0x7110, 0x06, 0x01, 0x80);
    struct fn *card = add_fn(1, 0, 0, 0x10de, 0x0020, 0x03, 0x00, 0x00); /* AGP TNT */
    add_agp_cap(card, 0x44, 0x00100002u, 0x1f000003u);
    struct ciuki_agp_pci req = requester_of(card);
    struct ciuki_agp_status st;
    CHECK(!ciuki_agp_bringup(&req, &st));
    CHECK(st.device == 0x7190 && st.aperture_bytes == 64u << 20 && st.gatt_entries == 16384 && st.major == 1);
    CHECK(logged("Intel 440BX Chipset"));
    /* intel_configure */
    CHECK(writes_to(b, 0xb4, 2, 48) == 1 && writes_to(b, 0xb8, 4, st.gatt_phys) == 1);
    CHECK(writes_to(b, 0xb0, 4, 0x2280) == 1);
    CHECK(writes_to(b, 0x50, 2, 0x0200) == 1);  /* bit 10 cleared, bit 9 set */
    CHECK(writes_to(b, 0x92, 1, 7) == 1);        /* INTEL_ERRSTS + 1 */
    gatt_watch_base = st.gatt_phys; gatt_watch_entries = st.gatt_entries;
    struct client c = savage_agp_init(0xe4000000u, 0x17u);
    CHECK(writes_to(b, 0xb0, 4, 0x2200) == 1 && writes_to(b, 0xb0, 4, 0x2280) == 2); /* intel_tlbflush */
    /* No SBA on the card: SBA dropped; 1x. */
    CHECK(get32(b, 0xa8) == 0x1f000101u && get32(card, 0x4c) == 0x1f000101u);
    texture_round_trip(&c, st.gatt_phys);
    CHECK(!ciuki_agp_drm_free(c.handle));       /* free unbinds first */
    CHECK(!ciuki_agp_drm_release());
    CHECK(stale_gatt_writes == 0);
    gatt_watch_entries = 0;
    teardown_and_check_leaks();
    CHECK((b->cfg[0x51] & 2) == 0);
    puts("AGP 440BX: probe, intel_configure, tlbflush, bind/free, cleanup PASS");
}
/* fx-i740 round 4: an AGP Intel740 (8086:7800) on a 440BX. drm_agp_info carries
 * the requester's own status (device_mode, the CiukiOS addition), and the
 * command Intel's VGARTD.VXD programs (i740_agp_mode: 2x where both report it,
 * SBA where both report it, the smaller RQ, no FW; tests/host/i740_3d_test.c)
 * goes through upstream agp_generic_enable unchanged onto both functions. The
 * owner commits its texture range in 1 MiB pieces bound at their place in the
 * window (owner.c gl3d_agp_commit). The card's status is a model value. */
static void scenario_440bx_i740(void)
{
    setup();
    struct fn *b = add_fn(0, 0, 0, 0x8086, 0x7190, 0x06, 0x00, 0x00);
    set_bar0(b, 0xe4000000u, 64u << 20);
    add_agp_cap(b, 0xa0, 0x00100002u, 0x1f000203u);
    b->cfg[0xb4] = 48;
    add_fn(0, 1, 0, 0x8086, 0x7191, 0x06, 0x04, 0x01);
    add_fn(0, 7, 0, 0x8086, 0x7110, 0x06, 0x01, 0x80);
    struct fn *card = add_fn(1, 0, 0, 0x8086, 0x7800, 0x03, 0x00, 0x00);
    add_agp_cap(card, 0x44, 0x00100002u, 0x07000203u);
    struct ciuki_agp_pci req = requester_of(card);
    struct ciuki_agp_status st;
    CHECK(!ciuki_agp_bringup(&req, &st) && st.aperture_bytes == 64u << 20);
    struct ciuki_agp_info info;
    CHECK(!ciuki_agp_drm_acquire() && !ciuki_agp_drm_info(&info));
    CHECK(info.mode == 0x1f000203u && info.device_mode == 0x07000203u && info.aperture_base == 0xe4000000u);
    CHECK(!ciuki_agp_drm_enable(0x07000202u));          /* i740_agp_mode(info.mode, info.device_mode, false) */
    CHECK(get32(b, 0xa8) == 0x07000302u && get32(card, 0x4c) == 0x07000302u);   /* 2x, SBA, enable, RQ 8 */
    gatt_watch_base = st.gatt_phys; gatt_watch_entries = st.gatt_entries;
    uint32_t h1, h3, bus1, bus3;
    CHECK(!ciuki_agp_drm_alloc(1u << 20, &h1) && !ciuki_agp_drm_bind(h1, 1u << 20, &bus1) && bus1 == 0xe4100000u);
    CHECK(!ciuki_agp_drm_alloc(1u << 20, &h3) && !ciuki_agp_drm_bind(h3, 3u << 20, &bus3) && bus3 == 0xe4300000u);
    CHECK(!ciuki_agp_ready(h1) && !ciuki_agp_ready(h3));
    static unsigned char piece[4096], back[4096];
    for (unsigned i = 0; i < sizeof piece; i++) piece[i] = (unsigned char)(i * 7u + 3u);
    CHECK(!ciuki_agp_write(h3, (1u << 20) - sizeof piece, piece, sizeof piece) &&
          !ciuki_agp_read(h3, (1u << 20) - sizeof piece, back, sizeof back) && !memcmp(piece, back, sizeof back));
    CHECK(!ciuki_agp_drm_free(h1) && !ciuki_agp_drm_free(h3) && !ciuki_agp_drm_release());
    CHECK(stale_gatt_writes == 0);
    gatt_watch_entries = 0;
    teardown_and_check_leaks();
    puts("AGP 440BX + i740: device status in drm_agp_info, VGARTD 2x/SBA command, 1 MiB pieces in place PASS");
}
static void scenario_i815(void)
{
    setup();
    struct fn *b = add_fn(0, 0, 0, 0x8086, 0x1130, 0x06, 0x00, 0x00);
    set_bar0(b, 0xe8000000u, 64u << 20);
    add_agp_cap(b, 0x88, 0x00200002u, 0x1f000207u);
    b->cfg[0xb4] = 0x00;                 /* intel_815_sizes: 64 MiB */
    put32(b, 0xb8, 0xa0000000u);         /* reserved ATTBASE bits 29-31 kept */
    struct fn *card = add_fn(1, 0, 0, 0x1002, 0x5246, 0x03, 0x00, 0x00);
    add_agp_cap(card, 0x50, 0x00200002u, 0xff000207u);
    struct ciuki_agp_pci req = requester_of(card);
    struct ciuki_agp_status st;
    CHECK(!ciuki_agp_bringup(&req, &st));
    CHECK(st.device == 0x1130 && st.aperture_bytes == 64u << 20);
    CHECK(writes_to(b, 0xb8, 4, 0xa0000000u | st.gatt_phys) == 1 && writes_to(b, 0x51, 1, 2) == 1);
    gatt_watch_base = st.gatt_phys; gatt_watch_entries = st.gatt_entries;
    struct client c = savage_agp_init(0xe8000000u, 0x17u);
    texture_round_trip(&c, st.gatt_phys);
    CHECK(!ciuki_agp_drm_free(c.handle) && !ciuki_agp_drm_release());
    CHECK(stale_gatt_writes == 0); gatt_watch_entries = 0;
    teardown_and_check_leaks();
    puts("AGP i815: probe, intel_815_configure (ATTBASE mask), bind/flush PASS");
}
static void scenario_i845(void)
{
    setup();
    struct fn *b = add_fn(0, 0, 0, 0x8086, 0x1a30, 0x06, 0x00, 0x00);
    set_bar0(b, 0xf0000000u, 128u << 20);
    add_agp_cap(b, 0xa0, 0x00200002u, 0x1f000217u);
    b->cfg[0xb4] = 32;                   /* intel_8xx_sizes: 128 MiB */
    struct fn *card = add_fn(1, 0, 0, 0x10de, 0x0171, 0x03, 0x00, 0x00);
    add_agp_cap(card, 0x60, 0x00200002u, 0x1f000217u);
    struct ciuki_agp_pci req = requester_of(card);
    struct ciuki_agp_status st;
    CHECK(!ciuki_agp_bringup(&req, &st));
    CHECK(st.device == 0x1a30 && st.aperture_bytes == 128u << 20);
    CHECK(writes_to(b, 0xb0, 4, 0) == 1 && writes_to(b, 0x51, 1, 2) == 1 && writes_to(b, 0xc8, 2, 0x1c) == 1);
    gatt_watch_base = st.gatt_phys; gatt_watch_entries = st.gatt_entries;
    struct client c = savage_agp_init(0xf0000000u, 0x17u);
    CHECK(get32(card, 0x68) == 0x1f000311u || get32(card, 0x68) == 0x1f000301u);
    texture_round_trip(&c, st.gatt_phys);
    CHECK(!ciuki_agp_drm_free(c.handle) && !ciuki_agp_drm_release());
    CHECK(stale_gatt_writes == 0); gatt_watch_entries = 0;
    teardown_and_check_leaks();
    puts("AGP i845: probe, intel_845_configure, bind/flush PASS");
}
static void scenario_via(void)
{
    setup();
    /* VIA KT266 (8367_0): AGP 2.0, registers per via-agp.c. */
    struct fn *b = add_fn(0, 0, 0, 0x1106, 0x3099, 0x06, 0x00, 0x00);
    set_bar0(b, 0xe0000000u, 64u << 20);
    add_agp_cap(b, 0xa0, 0x00200002u, 0x1f000207u);
    b->cfg[0x84] = 192;                  /* via_generic_sizes: 64 MiB */
    add_fn(0, 1, 0, 0x1106, 0xb099, 0x06, 0x04, 0x01);
    struct fn *card = add_fn(1, 0, 0, 0x10de, 0x0200, 0x03, 0x00, 0x00);
    add_agp_cap(card, 0x60, 0x00200002u, 0x1f000207u);
    struct ciuki_agp_pci req = requester_of(card);
    struct ciuki_agp_status st;
    CHECK(!ciuki_agp_bringup(&req, &st));
    CHECK(st.vendor == 0x1106 && st.device == 0x3099 && !strcmp(st.chipset, "via-agp") && st.aperture_bytes == 64u << 20);
    CHECK(logged("Detected VIA KT266/KY266x/KT333 chipset"));
    CHECK(writes_to(b, 0x84, 1, 192) == 1 && writes_to(b, 0x80, 4, 0xf) == 1);
    CHECK(writes_to(b, 0x88, 4, (st.gatt_phys & 0xfffff000u) | 3u) == 1);
    gatt_watch_base = st.gatt_phys; gatt_watch_entries = st.gatt_entries;
    struct client c = savage_agp_init(0xe0000000u, 0u);   /* via_driver: masks NULL */
    CHECK(writes_to(b, 0x80, 4, 0x8f) == 1 && writes_to(b, 0x80, 4, 0xf) == 2);  /* via_tlbflush */
    texture_round_trip(&c, st.gatt_phys);
    CHECK(!ciuki_agp_drm_free(c.handle) && !ciuki_agp_drm_release());
    CHECK(stale_gatt_writes == 0); gatt_watch_entries = 0;
    teardown_and_check_leaks();
    CHECK(writes_to(b, 0x84, 1, 192) == 2);  /* via_cleanup */
    puts("AGP VIA KT266: probe, via_configure, tlbflush, bind/flush, cleanup PASS");
}
static void scenario_nforce2(void)
{
    setup();
    struct fn *b = add_fn(0, 0, 0, 0x10de, 0x01e0, 0x06, 0x00, 0x00);
    set_bar0(b, 0xd0000000u, 128u << 20);
    add_agp_cap(b, 0x44, 0x00200002u, 0x1f000207u);
    b->cfg[0x80] = 12;                   /* nvidia_generic_sizes: 128 MiB */
    struct fn *d1 = add_fn(0, 0, 1, 0x10de, 0x01eb, 0x05, 0x00, 0x80);
    d1->wmask[0xf3] = 0x7f;  /* WBC bit 31 reads back 0 once the write-back completed */
    struct fn *d2 = add_fn(0, 0, 2, 0x10de, 0x01ee, 0x05, 0x00, 0x80);
    struct fn *d3 = add_fn(0, 30, 0, 0x10de, 0x01e8, 0x06, 0x04, 0x01);
    struct fn *card = add_fn(1, 0, 0, 0x10de, 0x0281, 0x03, 0x00, 0x00);
    add_agp_cap(card, 0x60, 0x00200002u, 0x1f000207u);
    struct ciuki_agp_pci req = requester_of(card);
    struct ciuki_agp_status st;
    CHECK(!ciuki_agp_bringup(&req, &st));
    CHECK(!strcmp(st.chipset, "nvidia-agp") && st.aperture_bytes == 128u << 20);
    CHECK(logged("Detected NVIDIA nForce2 chipset"));
    CHECK(get32(d2, 0xd8) == 0xd0000000u && get32(d2, 0xdc) == 0xd7ffffffu && get32(d3, 0x50) == 0xd0000000u);
    CHECK(get32(d2, 0xe0) == (st.gatt_phys | 1u) && get32(d2, 0xe4) == ((st.gatt_phys + 65536u) | 1u));
    CHECK((get32(d2, 0xd0) & 0x11u) == 0x11u && (get32(b, 0x80) & 0x100u));
    /* nvidia_init_iorr: the uppermost free IORR (IORR1 when both are free)
     * gets base/mask, then SYSCFG bit 20 (AMD K7 MSRs). */
    CHECK(*msr_slot(0xC0010018u) == (0xd0000000u | 0x18u));
    CHECK(*msr_slot(0xC0010019u) == (((uint64_t)0xf << 32) | (((~((128u << 20) - 1)) & 0xfffff000u) + 0x800u)));
    CHECK(*msr_slot(0xC0010010u) & 0x00100000u);
    gatt_watch_base = st.gatt_phys; gatt_watch_entries = st.gatt_entries;
    struct client c = savage_agp_init(0xd0000000u, 1u);   /* nvidia_generic_masks */
    CHECK(writes_to(d1, 0xf0, 4, 0x80000000u) >= 1);       /* WBC flush requested */
    texture_round_trip(&c, st.gatt_phys);
    CHECK(!ciuki_agp_drm_free(c.handle) && !ciuki_agp_drm_release());
    CHECK(stale_gatt_writes == 0); gatt_watch_entries = 0;
    teardown_and_check_leaks();
    puts("AGP nForce2: probe (secondary functions), nvidia_configure, IORR, WBC flush, bind PASS");
}
/* nvidia_tlbflush's write-back never completes: the CiukiOS hunk stops
 * waiting after the upstream 3 s warning and disables AGP. */
static uint32_t stuck_read(void *ctx, uint8_t bus, uint8_t devfn, uint16_t where, unsigned bytes)
{
    uint32_t v = m_cfg_read(ctx, bus, devfn, where, bytes);
    return bus == 0 && devfn == 1 && where == 0xf0 ? v | 0x80000000u : v;
}
static void scenario_nforce2_stuck(void)
{
    setup();
    struct fn *b = add_fn(0, 0, 0, 0x10de, 0x01e0, 0x06, 0x00, 0x00);
    set_bar0(b, 0xd0000000u, 64u << 20);
    add_agp_cap(b, 0x44, 0x00200002u, 0x1f000207u);
    b->cfg[0x80] = 14;
    add_fn(0, 0, 1, 0x10de, 0x01eb, 0x05, 0x00, 0x80)->wmask[0xf3] = 0x7f;
    add_fn(0, 0, 2, 0x10de, 0x01ee, 0x05, 0x00, 0x80);
    add_fn(0, 30, 0, 0x10de, 0x01e8, 0x06, 0x04, 0x01);
    struct fn *card = add_fn(1, 0, 0, 0x10de, 0x0281, 0x03, 0x00, 0x00);
    add_agp_cap(card, 0x60, 0x00200002u, 0x1f000207u);
    struct ciuki_agp_pci req = requester_of(card);
    CHECK(!ciuki_agp_bringup(&req, NULL));
    model.cfg_read = stuck_read;
    struct ciuki_agp_info info; CHECK(!ciuki_agp_drm_acquire() && !ciuki_agp_drm_info(&info));
    CHECK(!ciuki_agp_drm_enable((info.mode & ~7u) | 1u));
    uint32_t h; CHECK(!ciuki_agp_drm_alloc(1u << 20, &h));
    uint64_t t0 = clock_us;
    CHECK(ciuki_agp_drm_bind(h, 0, NULL) == -5);
    CHECK(clock_us - t0 < 20000000u);    /* bounded */
    CHECK(logged("TLB flush took more than 3 seconds") && logged("[agp] error op=bug condition=nforce_wbc_timeout"));
    struct ciuki_agp_status st; ciuki_agp_status_get(&st);
    CHECK(!st.up && !strcmp(st.reason, "nforce_wbc_timeout"));
    CHECK(ciuki_agp_drm_alloc(4096, &h) == -19);  /* no new AGP memory */
    model.cfg_read = m_cfg_read;
    CHECK(!ciuki_agp_drm_free(1));
    CHECK(!ciuki_agp_drm_release());
    teardown_and_check_leaks();
    puts("AGP nForce2 stuck write-back: bounded, bind refused, AGP disabled PASS");
}
static void expect_disabled(const struct fn *requester, const char *reason)
{
    struct ciuki_agp_pci req = requester_of(requester);
    struct ciuki_agp_status st;
    CHECK(ciuki_agp_bringup(&req, &st) == -19);
    CHECK(!st.up && !strcmp(st.reason, reason));
    char line[96]; snprintf(line, sizeof(line), "[agp] disabled reason=%s", reason);
    CHECK(logged(line));
    CHECK(live_pages == 0 && live_allocs == 0);
    /* Never retried, no further hardware access. */
    unsigned w = wlog_count, r = 0; for (unsigned i = 0; i < fn_count; i++) r += fns[i].reads;
    CHECK(ciuki_agp_bringup(&req, &st) == -19);
    unsigned r2 = 0; for (unsigned i = 0; i < fn_count; i++) r2 += fns[i].reads;
    CHECK(wlog_count == w && r2 == r);
    CHECK(ciuki_agp_drm_acquire() == -19);
    uint32_t h; CHECK(ciuki_agp_drm_alloc(4096, &h) == -19);
}
static void scenario_unknown_bridge(void)
{
    setup();
    struct fn *sis = add_fn(0, 0, 0, 0x1039, 0x0740, 0x06, 0x00, 0x00);   /* SiS 740: sis-agp is not in the baseline */
    set_bar0(sis, 0xe0000000u, 64u << 20);
    add_agp_cap(sis, 0xc0, 0x00300002u, 0x1f000a0bu);
    struct fn *card = add_fn(1, 0, 0, 0x5333, 0x8c2e, 0x03, 0x00, 0x00);
    add_agp_cap(card, 0x80, 0x00200002u, 0x1f000203u);
    expect_disabled(card, "no_bridge");
    CHECK(wlog_count == 0);
    puts("AGP unknown bridge: no driver, no write, disabled once PASS");
}
static void scenario_bad_apsize(void)
{
    setup(); model_t23(0x3f, 0xe0000000u);       /* not in intel_830mp_sizes */
    expect_disabled(t23_savage, "no_bridge");
    CHECK(logged("can't determine aperture size"));
    CHECK(writes_to(t23_bridge, 0xb8, 4, 0) == 0 && last_write(t23_bridge, 0xb8) < 0);
    puts("AGP unknown aperture size: backend init refused, scratch page freed PASS");
}
static void scenario_no_gatt_memory(void)
{
    setup(); model_t23(0x00, 0xe0000000u); fail_contig = 1;
    expect_disabled(t23_savage, "no_bridge");
    CHECK(logged("can't get memory for graphics translation table"));
    CHECK(last_write(t23_bridge, 0xb8) < 0);
    puts("AGP GATT allocation failure at every aperture size: disabled, no leak PASS");
}
static void scenario_no_scratch(void)
{
    setup(); model_t23(0x00, 0xe0000000u); fail_after = 0;
    expect_disabled(t23_savage, "no_bridge");
    CHECK(logged("can't get memory for scratch page"));
    puts("AGP scratch page allocation failure: disabled PASS");
}
static void scenario_bios_forgot(void)
{
    setup(); model_t23(0x00, 0);              /* aperture BAR left unassigned */
    expect_disabled(t23_savage, "no_bridge");
    CHECK(logged("can't assign resource 0"));
    CHECK(writes_to(t23_bridge, 0x10, 4, 0xffffffffu) == 1 && get32(t23_bridge, 0x10) == 8u); /* sized, restored */
    CHECK(last_write(t23_bridge, 0xb8) < 0 && last_write(t23_bridge, 0x50) < 0);  /* never configured */
    puts("AGP unassigned aperture BAR: no allocator, disabled PASS");
}
static void scenario_conflict(void)
{
    setup(); model_t23(0x00, 0xe0000000u); claim_error = -16;
    expect_disabled(t23_savage, "aperture_conflict");
    /* The bridge was configured, then given back: intel_8xx_cleanup. */
    CHECK((t23_bridge->cfg[0x50] & 2) == 0 && writes_to(t23_bridge, 0xb4, 1, 0) == 2);
    puts("AGP aperture refused by the resource registry: bridge cleaned up, disabled PASS");
}
static void scenario_pci_card(void)
{
    setup(); model_t23(0x00, 0xe0000000u);
    struct fn *pci = add_fn(2, 3, 0, 0x5333, 0x8a22, 0x03, 0x00, 0x00);  /* PCI Savage4, no AGP cap */
    expect_disabled(pci, "requester_not_agp");
    CHECK(wlog_count == 0);
    puts("AGP requested by a PCI card: refused (savage_driver.c IsPCI) PASS");
}
static void scenario_no_platform(void)
{
    setup(); model_t23(0x00, 0xe0000000u); no_platform = true;
    struct ciuki_agp_pci req = requester_of(t23_savage);
    struct ciuki_agp_status st;
    CHECK(ciuki_agp_bringup(&req, &st) == -19 && !strcmp(st.reason, "no_platform"));
    CHECK(wlog_count == 0);
    puts("AGP without a platform: disabled PASS");
}
static void scenario_runtime_fault(void)
{
    setup(); model_t23(0x00, 0xe0000000u);
    struct ciuki_agp_pci req = requester_of(t23_savage);
    CHECK(!ciuki_agp_bringup(&req, NULL));
    struct client c = savage_agp_init(0xe0000000u, 0x17u);
    ciuki_agp_disable("gpu_fault");
    CHECK(logged("[agp] disabled reason=gpu_fault binds=1 unbinds=0"));
    uint32_t h; CHECK(ciuki_agp_drm_alloc(4096, &h) == -19);
    CHECK(ciuki_agp_bringup(&req, NULL) == -19);
    /* The owner still frees what it holds after its idle proof. */
    CHECK(!ciuki_agp_drm_free(c.handle) && !ciuki_agp_drm_release());
    teardown_and_check_leaks();
    puts("AGP runtime fault: new allocations refused, owner frees bound memory PASS");
}

/* fx-gq3b: every page the device can fetch through the GART is pinned for
 * as long as the GATT (or ATTBASE) names it, and only for that long: the
 * GATT and the scratch page from bring-up to shutdown, a client's pages
 * from bind to unbind/free. m_free_pages refuses a pinned page, so every
 * scenario also proves the seam unpins only on its own release paths. */
static void expect_client_pins(const struct client *c, uint32_t gatt, bool pinned)
{
    for (uint32_t i = 0; i < c->bytes / 4096u; i++) {
        uint32_t page = cpu_read32(gatt + i * 4u) & ~0xfffu;
        if (pinned) CHECK(page_pinned(page));
    }
}
static void scenario_gpu_pins(void)
{
    setup(); model_t23(0x00, 0xe0000000u);
    struct ciuki_agp_pci req = requester_of(t23_savage);
    struct ciuki_agp_status st;
    CHECK(!ciuki_agp_bringup(&req, &st));
    uint32_t scratch = dev_read32(st.gatt_phys) & ~0xfffu;
    /* Bring-up: the whole GATT (64 pages for 65536 entries) and the scratch page. */
    for (uint32_t i = 0; i < 64; i++) CHECK(page_pinned(st.gatt_phys + i * 4096u));
    CHECK(page_pinned(scratch) && pinned_total == 65);
    struct ciuki_agp_stats s; ciuki_agp_stats_get(&s); CHECK(s.pinned_pages == 65);

    /* Bind: every page the GATT names for the client. */
    struct client c = savage_agp_init(0xe0000000u, 0x17u);
    expect_client_pins(&c, st.gatt_phys, true);
    CHECK(pinned_total == 65 + 4096);
    CHECK(logged("[agp] bind handle=1 pg_start=0 pages=4096 bus=e0000000 binds=1 unbinds=0 flushes="));
    CHECK(logged(" pinned=4161"));   /* the T23 record: GATT 64 + scratch 1 + 4096 */
    /* An allocated, never bound buffer is not the device's. */
    uint32_t h2; CHECK(!ciuki_agp_drm_alloc(8192, &h2));
    CHECK(pinned_total == 65 + 4096);
    CHECK(!ciuki_agp_drm_free(h2));
    /* Unbind: the entries are the scratch page again; the pages are the owner's. */
    uint32_t first = cpu_read32(st.gatt_phys) & ~0xfffu;
    CHECK(!ciuki_agp_drm_unbind(c.handle));
    CHECK(!page_pinned(first) && pinned_total == 65 && page_pinned(scratch));
    /* Rebind, then free while bound (drm_legacy_agp_free unbinds and frees
     * in one call: the pins go first, m_free_pages checks it). */
    CHECK(!ciuki_agp_drm_bind(c.handle, 0, NULL));
    CHECK(pinned_total == 65 + 4096);
    CHECK(!ciuki_agp_drm_free(c.handle));
    CHECK(pinned_total == 65);
    /* A bound client at shutdown: drm_legacy_agp_clear and modules_exit free
     * the client, the GATT and the scratch page; all unpinned first. */
    CHECK(!ciuki_agp_drm_release());
    struct client d = savage_agp_init(0xe0000000u, 0x17u);
    (void)d;
    CHECK(pinned_total == 65 + 4096);
    teardown_and_check_leaks();
    CHECK(foreign_pins == 0);
    puts("AGP device-read pins: GATT+scratch from bring-up to shutdown, client pages from bind to unbind/free, no free while pinned PASS");
}

/* fx-savageagp: Linux enables the requester through pci_enable_device
 * (drm_pci.c drm_legacy_get_pci_dev), whose pci_enable_device_flags first
 * runs pci_enable_bridge on the upstream PCI-to-AGP bridge: decode for its
 * open windows and bus mastering (pci.c v6.1.100), before savage_driver_load
 * sets bus mastering on the card. A firmware that left the bridge's bus
 * master enable off must not keep the card's AGP/PCI master cycles from
 * being forwarded. The old glue set bus mastering on the card only. */
static void scenario_t23_bridge_master(void)
{
    setup(); model_t23(0x00, 0xe0000000u);
    t23_p2p->cfg[0x04] = 0x00; t23_p2p->cfg[0x0d] = 0x00;  /* firmware: decode and master off */
    struct ciuki_agp_pci req = requester_of(t23_savage);
    CHECK(!ciuki_agp_bringup(&req, NULL));
    unsigned before = wlog_count;
    struct client c = savage_agp_init(0xe0000000u, 0x17u);
    /* The bridge: I/O + memory (its open windows), bus master, latency 64. */
    CHECK(t23_p2p->cfg[0x04] == 0x07 && t23_p2p->cfg[0x0d] == 64);
    CHECK((t23_savage->cfg[0x04] & 0x07) == 0x07 && t23_savage->cfg[0x0d] == 64);
    int bridge_cmd = last_write(t23_p2p, 0x04), card_cmd = last_write(t23_savage, 0x04);
    CHECK(bridge_cmd >= (int)before && card_cmd > bridge_cmd);   /* the bridge first, as pci_enable_device_flags */
    CHECK(logged("[agp] linux: info 0000:00:01.0: enabling device (0000 -> 0003)"));
    CHECK(logged("[agp] master device=0000:01:00.0 command=0007 bridge=0000:00:01.0 bridge_command=0007"));
    /* The host bridge (bus 0, no upstream bridge) and the IGD are untouched. */
    CHECK(t23_igd->writes == 0);
    /* A second enable is counted, not repeated (pci_enable_device_flags). */
    unsigned writes = t23_p2p->writes;
    CHECK(!ciuki_agp_set_master() && t23_p2p->writes == writes);
    CHECK(!ciuki_agp_drm_free(c.handle) && !ciuki_agp_drm_release());
    teardown_and_check_leaks();
    puts("AGP 830MP: upstream PCI-to-AGP bridge enabled and bus-mastered before the card (Linux pci_enable_bridge) PASS");
}
/* fx-q3cpu round 6: the same driver load with AGP off (display3d.cfg agp=0)
 * or failed. Linux enables the card and its upstream bridge and sets bus
 * mastering at DRM load on any bus (drm_legacy_get_pci_dev ->
 * pci_enable_device, savage_driver_load -> pci_set_master), and X enables the
 * DRI shadow status page in PCI mode too (savage_dri.c 649-686, 986-997).
 * Without a bring-up the port enumerates the functions itself and touches
 * nothing else: no chipset probe, no GATT, no aperture, no AGP command. */
static void scenario_t23_pci_master(void)
{
    setup(); model_t23(0x00, 0xe0000000u);
    t23_p2p->cfg[0x04] = 0x00; t23_p2p->cfg[0x0d] = 0x00;  /* firmware: decode and master off */
    struct ciuki_agp_pci req = requester_of(t23_savage);
    unsigned host_writes = t23_bridge->writes;
    CHECK(!ciuki_agp_pci_master(&req));
    CHECK(t23_p2p->cfg[0x04] == 0x07 && t23_p2p->cfg[0x0d] == 64);
    CHECK((t23_savage->cfg[0x04] & 0x07) == 0x07 && t23_savage->cfg[0x0d] == 64);
    int bridge_cmd = last_write(t23_p2p, 0x04), card_cmd = last_write(t23_savage, 0x04);
    CHECK(bridge_cmd >= 0 && card_cmd > bridge_cmd);       /* the bridge first */
    CHECK(logged("[pci] master device=0000:01:00.0 command=0007 bridge=0000:00:01.0 bridge_command=0007 agp=off"));
    /* No AGP: the host bridge (APSIZE, ATTBASE, AGPCTRL, AGP command) and the
     * IGD are untouched, no page was allocated, AGP is still not started. */
    CHECK(t23_bridge->writes == host_writes && t23_igd->writes == 0 && live_pages == 0 && pinned_total == 0);
    struct ciuki_agp_status st; ciuki_agp_status_get(&st);
    CHECK(!st.up && !strcmp(st.reason, "not_started"));
    CHECK(ciuki_agp_drm_acquire() == -19 && ciuki_agp_set_master() == -19);
    /* A second driver load is counted, not repeated. */
    unsigned writes = t23_p2p->writes + t23_savage->writes;
    CHECK(!ciuki_agp_pci_master(&req) && t23_p2p->writes + t23_savage->writes == writes);
    /* Another function than the enumerated requester is refused. */
    struct ciuki_agp_pci other = req; other.fn = 1;
    CHECK(ciuki_agp_pci_master(&other) == -19 && ciuki_agp_pci_master(NULL) == -22);
    teardown_and_check_leaks();
    puts("PCI driver load without AGP (agp=0): T23 PCI-to-AGP bridge then the card enabled and bus-mastered, no chipset probe, GATT or aperture PASS");
}
/* After a bring-up that found no AGP bridge driver, the driver load uses the
 * functions that bring-up enumerated. */
static void scenario_pci_master_after_failed_bringup(void)
{
    setup(); model_t23(0x3f, 0xe0000000u);                 /* not in intel_830mp_sizes: no bridge */
    t23_p2p->cfg[0x04] = 0x00;
    struct ciuki_agp_pci req = requester_of(t23_savage);
    CHECK(ciuki_agp_bringup(&req, NULL) != 0);
    CHECK(!ciuki_agp_pci_master(&req));
    CHECK((t23_p2p->cfg[0x04] & 0x04) && (t23_savage->cfg[0x04] & 0x04));
    CHECK(logged("[pci] master device=0000:01:00.0 command=0007 bridge=0000:00:01.0 bridge_command=0007 agp=off"));
    teardown_and_check_leaks();
    puts("PCI driver load after a refused AGP bring-up: same devices, bridge and card bus-mastered PASS");
}
/* fx-savageagp: the gate before a command buffer can make the device fetch
 * a texture from AGP: bound, pinned, published. */
static void scenario_agp_ready(void)
{
    setup(); model_t23(0x00, 0xe0000000u);
    struct ciuki_agp_pci req = requester_of(t23_savage);
    CHECK(ciuki_agp_ready(1) == -19);                      /* nothing brought up */
    CHECK(!ciuki_agp_bringup(&req, NULL));
    CHECK(!ciuki_agp_drm_acquire());
    struct ciuki_agp_info info; CHECK(!ciuki_agp_drm_info(&info));
    CHECK(!ciuki_agp_drm_enable((info.mode & ~7u) | 1u));
    CHECK(!ciuki_agp_set_master());
    uint32_t h; CHECK(!ciuki_agp_drm_alloc(16u << 20, &h));
    CHECK(ciuki_agp_ready(h) == -5);                       /* allocated, not bound */
    CHECK(ciuki_agp_ready(h + 9) == -22);                  /* unknown handle */
    CHECK(!ciuki_agp_drm_bind(h, 0, NULL));
    CHECK(ciuki_agp_ready(h) == 0);                        /* bound, pinned, published */
    static unsigned char tex[4096];
    memset(tex, 0x5a, sizeof(tex));
    CHECK(!ciuki_agp_write(h, 8192, tex, sizeof(tex)));
    CHECK(ciuki_agp_ready(h) == 0);                        /* the write was written back */
    CHECK(!ciuki_agp_drm_unbind(h));
    CHECK(ciuki_agp_ready(h) == -5);                       /* scratch entries again */
    CHECK(!ciuki_agp_drm_bind(h, 0, NULL) && !ciuki_agp_ready(h));
    ciuki_agp_disable("savage_fault");
    CHECK(ciuki_agp_ready(h) == -19);                      /* AGP off: no fetch admitted */
    CHECK(!ciuki_agp_drm_free(h) && !ciuki_agp_drm_release());
    teardown_and_check_leaks();
    puts("AGP fetch gate: refused unless bound, pinned and written back; refused after a fault PASS");
}

/* fx-gpuplat round 3: the user-memory entry points the shared Linux DRM
 * layer's AGP seam calls for ttm_agp_backend.c (agp.h ciuki_agp_user_*):
 * the caller's pages (here the model's RAM, as TTM's pool gives them)
 * enter the GATT through agp_bind_memory with a cache write-back first,
 * are pinned while bound, go back to the scratch page at unbind, and are
 * never freed by the port; the bridge must be acquired; shutdown frees an
 * object still bound. */
static void scenario_linuxdrm_user(void)
{
    setup(); model_t23(0x00, 0xe0000000u);
    struct ciuki_agp_pci req = requester_of(t23_savage);
    struct ciuki_agp_status st;
    uint32_t h = 0, h2 = 0;
    CHECK(!ciuki_agp_bringup(&req, &st));
    CHECK(ciuki_agp_user_alloc(4, false, &h) == -22);          /* bridge not acquired */
    CHECK(!ciuki_agp_drm_acquire());
    struct ciuki_agp_info info; CHECK(!ciuki_agp_drm_info(&info));
    CHECK(!ciuki_agp_drm_enable((info.mode & ~7u) | 1u));
    CHECK(!ciuki_agp_set_master());
    CHECK(!ciuki_agp_user_alloc(8, false, &h) && h >= 0x40000000u);
    uint32_t phys[8];
    unsigned live_before = live_pages;
    for (unsigned i = 0; i < 8; i++) { phys[i] = m_alloc_pages(NULL, 1, true); CHECK(phys[i]); }
    /* CPU writes into the pages, not yet visible to the device. */
    for (unsigned i = 0; i < 8; i++) cpu_ram[phys[i] - RAM_BASE] = (unsigned char)(0x30 + i);
    unsigned flushes_before = flushes;
    CHECK(ciuki_agp_user_bind(h, 16, phys, 9) == -22);          /* more pages than slots */
    CHECK(!ciuki_agp_user_bind(h, 16, phys, 8));
    CHECK(flushes > flushes_before);                            /* written back before the GATT names them */
    for (unsigned i = 0; i < 8; i++) {
        uint32_t e = dev_read32(st.gatt_phys + (16u + i) * 4u);
        CHECK((e & ~0xfffu) == phys[i] && (e & 0xfffu) == 0x17u);
        CHECK(dev_ram[phys[i] - RAM_BASE] == 0x30 + i);
        CHECK(page_pinned(phys[i]));
    }
    CHECK(ciuki_agp_user_bind(h, 32, phys, 8) == -22);          /* already bound */
    CHECK(logged("[agp] user bind handle=40000000 pg_start=16 pages=8"));
    /* A CPU write after the bind: visible to the device after the flush. */
    cpu_ram[phys[3] - RAM_BASE + 1] = 0x77;
    CHECK(!ciuki_agp_flush());
    CHECK(dev_ram[phys[3] - RAM_BASE + 1] == 0x77);
    CHECK(!ciuki_agp_user_unbind(h));
    uint32_t scratch = dev_read32(st.gatt_phys);
    for (unsigned i = 0; i < 8; i++) {
        CHECK(dev_read32(st.gatt_phys + (16u + i) * 4u) == scratch);
        CHECK(!page_pinned(phys[i]));
    }
    CHECK(ciuki_agp_user_unbind(h) == -22);                     /* not bound */
    CHECK(!ciuki_agp_user_free(h) && ciuki_agp_user_free(h) == -22);
    CHECK(live_pages == live_before + 8);                       /* the caller's pages are the caller's */
    /* An object still bound at shutdown: unpinned and freed by the port. */
    CHECK(!ciuki_agp_user_alloc(2, true, &h2) && !ciuki_agp_user_bind(h2, 100, phys, 2));
    CHECK(page_pinned(phys[0]));
    CHECK(!ciuki_agp_drm_release());
    ciuki_agp_shutdown();
    CHECK(!page_pinned(phys[0]) && !page_pinned(phys[1]));
    for (unsigned i = 0; i < 8; i++) m_free_pages(NULL, phys[i], 1);
    CHECK(pinned_total == 0 && live_pages == 0 && live_allocs == 0);
    puts("linuxdrm AGP seam: user objects (agp_generic_alloc_user) bound from the caller's pages with a write-back, "
         "pinned while bound, scratch at unbind, caller's pages kept, acquire required, freed at shutdown PASS");
}

/* display3d.cfg (system_settings.h): AGP defaults to the family's auto
 * policy, overlap defaults off; unknown keys/values invalidate the file. */
static void scenario_switches(void)
{
    static const struct { const char *text; bool ok; unsigned agp; bool overlap; } cases[] = {
        {"", true, SYSTEM_AGP_AUTO, false},
        {"# fx-agpport switches\r\n", true, SYSTEM_AGP_AUTO, false},
        {"agp=1\n", true, true, false},
        {"present_overlap=1\n", true, SYSTEM_AGP_AUTO, true},
        {"agp=auto\n", true, SYSTEM_AGP_AUTO, false},
        {"agp=0\nagp=auto\npresent_overlap=1\n", true, SYSTEM_AGP_AUTO, true},
        {"agp=auto\nagp=0\n", true, false, false},
        {"agp=1\r\npresent_overlap=1\r\n", true, true, true},
        {"  agp=1  \n; comment\npresent_overlap=0\n", true, true, false},
        {"agp=1\npresent_overlap=0\nagp=0", true, false, false},
        {"agp=2\n", false, false, false},
        {"agp=1\nssh=1\n", false, false, false},
        {"agp\n", false, false, false},
        {"agp=10\n", false, false, false},
        {"AGP=1\n", false, false, false},
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        struct system_display3d d = {true, true, 7, 9, 5};
        bool ok = system_display3d_parse(cases[i].text, strlen(cases[i].text), &d);
        CHECK(ok == cases[i].ok);
        if (ok) CHECK(d.agp == cases[i].agp && d.present_overlap == cases[i].overlap && d.shadow == SYSTEM_SHADOW_AUTO);
        else CHECK(d.agp && d.present_overlap && d.shadow == 7 && d.agp_rate == 9);  /* untouched: the caller keeps its defaults */
    }
    /* fx-q3cpu round 6: shadow=auto|0|1 (X.Org Option "ShadowStatus"), auto by
     * default; any other value invalidates the file like the other keys. */
    static const struct { const char *text; bool ok; unsigned shadow; } shadow_cases[] = {
        {"shadow=auto\n", true, SYSTEM_SHADOW_AUTO}, {"shadow=0\r\n", true, SYSTEM_SHADOW_OFF},
        {"agp=1\npresent_overlap=0\nshadow=1\n", true, SYSTEM_SHADOW_ON}, {" shadow=1 \n", true, SYSTEM_SHADOW_ON},
        {"shadow=1\nshadow=auto\n", true, SYSTEM_SHADOW_AUTO},
        {"shadow=2\n", false, 0}, {"shadow=\n", false, 0}, {"shadow=AUTO\n", false, 0}, {"shadow=on\n", false, 0},
        {"shadow\n", false, 0}, {"SHADOW=1\n", false, 0}, {"agp=1\nshadow=yes\n", false, 0},
    };
    for (unsigned i = 0; i < sizeof(shadow_cases) / sizeof(shadow_cases[0]); i++) {
        struct system_display3d d = system_display3d_default();
        bool ok = system_display3d_parse(shadow_cases[i].text, strlen(shadow_cases[i].text), &d);
        CHECK(ok == shadow_cases[i].ok);
        if (ok) CHECK(d.shadow == shadow_cases[i].shadow);
    }
    static const char *const capture_bad[]={"capture=121\n","capture=-1\n","capture=1x\n","capture=\n"};
    struct system_display3d capture;
    CHECK(system_display3d_parse("agp=0\n capture=120 \r\n",strlen("agp=0\n capture=120 \r\n"),&capture));
    CHECK(system_capture_request("capture=120\n",12)==120);
    CHECK(system_capture_request("capture=1\ncapture=0\n",20)==0);
    for (unsigned i=0;i<sizeof(capture_bad)/sizeof(capture_bad[0]);i++)
        CHECK(!system_display3d_parse(capture_bad[i],strlen(capture_bad[i]),&capture));
    /* fx-upd13d: the trial capture request and Intel's rate override coexist. */
    const char *combined = "agp=auto\npresent_overlap=1\nshadow=1\nagp_rate=1x\ncapture=120\n";
    CHECK(system_display3d_parse(combined,strlen(combined),&capture));
    CHECK(capture.agp==SYSTEM_AGP_AUTO && capture.present_overlap &&
        capture.shadow==SYSTEM_SHADOW_ON && capture.agp_rate==SYSTEM_AGP_RATE_1X);
    CHECK(system_capture_request(combined,strlen(combined))==120);
    /* fx-i740 round 5: agp_rate=auto|1x (Intel's Force1XRate, vgartd.vxd),
     * auto by default; any other value invalidates the file. */
    static const struct { const char *text; bool ok; unsigned rate; } rate_cases[] = {
        {"agp_rate=auto\n", true, SYSTEM_AGP_RATE_AUTO}, {"agp_rate=1x\r\n", true, SYSTEM_AGP_RATE_1X},
        {"agp=auto\npresent_overlap=0\nshadow=1\nagp_rate=1x\n", true, SYSTEM_AGP_RATE_1X},
        {"agp_rate=1x\nagp_rate=auto\n", true, SYSTEM_AGP_RATE_AUTO}, {"agp=1\n", true, SYSTEM_AGP_RATE_AUTO},
        {"agp_rate=2x\n", false, 0}, {"agp_rate=1X\n", false, 0}, {"agp_rate=1\n", false, 0},
        {"agp_rate=\n", false, 0}, {"agp_rate\n", false, 0}, {"AGP_RATE=1x\n", false, 0}, {"agp_rate=4x\n", false, 0},
    };
    for (unsigned i = 0; i < sizeof(rate_cases) / sizeof(rate_cases[0]); i++) {
        struct system_display3d d = system_display3d_default();
        bool ok = system_display3d_parse(rate_cases[i].text, strlen(rate_cases[i].text), &d);
        CHECK(ok == rate_cases[i].ok);
        if (ok) CHECK(d.agp_rate == rate_cases[i].rate);
    }
    CHECK(system_display3d_default().agp_rate == SYSTEM_AGP_RATE_AUTO);
    /* The writers' text: shadow and agp_rate only when not auto, parsed back unchanged. */
    for (unsigned agp = 0; agp <= SYSTEM_AGP_AUTO; agp++)
    for (unsigned bits = 0; bits < 12; bits++)
    for (unsigned style = 0; style < 8; style++) {
        struct system_display3d d = {agp, (bits & 1) != 0, (bits >> 1) % 3, bits / 6, style >> 2}, back = {true, true, 7, 9, 5};
        char text[160];
        size_t n = system_display3d_format(&d, style & 1 ? "written by a test" : NULL, style & 2, text, sizeof(text));
        CHECK(n == strlen(text) && n <= 127 && system_display3d_parse(text, n, &back));
        CHECK(back.agp == d.agp && back.present_overlap == d.present_overlap && back.shadow == d.shadow && back.agp_rate == d.agp_rate);
        CHECK((strstr(text, "shadow=") != NULL) == (d.shadow != SYSTEM_SHADOW_AUTO));
        CHECK((strstr(text, "agp_rate=") != NULL) == (d.agp_rate != SYSTEM_AGP_RATE_AUTO));
        CHECK(back.panel == d.panel && (strstr(text, "panel=") != NULL) == (d.panel != SYSTEM_PANEL_EXPAND));
    }
    /* fx-hlshell: panel=expand|center, expand by default, anything else rejects the file. */
    {
        static const struct { const char *text; bool ok; unsigned panel; } panel_cases[] = {
            {"", true, SYSTEM_PANEL_EXPAND}, {"panel=center\r\n", true, SYSTEM_PANEL_CENTER},
            {"  panel=expand  \n", true, SYSTEM_PANEL_EXPAND}, {"agp=1\npanel=center\nshadow=0\n", true, SYSTEM_PANEL_CENTER},
            {"panel=stretch\n", false, 0}, {"panel=\n", false, 0}, {"panel=1\n", false, 0},
        };
        for (size_t i = 0; i < sizeof(panel_cases) / sizeof(panel_cases[0]); i++) {
            struct system_display3d d = system_display3d_default();
            bool ok = system_display3d_parse(panel_cases[i].text, strlen(panel_cases[i].text), &d);
            CHECK(ok == panel_cases[i].ok);
            if (ok) CHECK(d.panel == panel_cases[i].panel);
        }
        CHECK(system_display3d_default().panel == SYSTEM_PANEL_EXPAND && !strcmp(system_panel_name(SYSTEM_PANEL_CENTER), "center"));
    }
    struct system_display3d off = {false, true, SYSTEM_SHADOW_OFF, SYSTEM_AGP_RATE_AUTO, SYSTEM_PANEL_EXPAND};
    char text[128];
    CHECK(system_display3d_format(&off, "x", true, text, sizeof(text)) && !strcmp(text, "# x\r\nagp=0\r\npresent_overlap=1\r\nshadow=0\r\n"));
    CHECK(!system_display3d_format(&off, NULL, false, text, 20) && !text[0]);   /* too small: empty */
    /* Without the kernel's settings (weak, absent): agp/present_overlap off, shadow auto. */
    CHECK(!system_agp_switch() && !system_present_overlap_switch() && system_shadow_switch() == SYSTEM_SHADOW_AUTO);
    CHECK(!system_agp_force_1x());   /* agp_rate auto without the kernel's settings */
    CHECK(!system_panel_center_switch());   /* panel expand without the kernel's settings */
    puts("display3d.cfg switches: AGP auto default, overlap off, agp/shadow auto|0|1, agp_rate auto|1x, comments/CRLF, invalid file keeps the defaults, all three AGP states round-trip PASS");
    puts("fx-hlshell display3d.cfg panel=expand|center: expand default and absent, center round-trips, invalid values reject PASS");
}
/* --------------------------------- fx-legacydrm round 6: i810 GTT --- */
#define I810_PGETBL 0x2020u
#define I810_PTE(i) i810_mmio[0x10000u / 4u + (i)]
#define I810_FW_TABLE 0x07ff0000u          /* the firmware's table, outside the RAM model */
#define I810_FW_FB 0x07000000u             /* its VBE framebuffer pages */
#define I810_FB_ENTRIES 256u               /* 1 MiB visible framebuffer */
#define I810_2D_FIRST (16384u - 32u)       /* the 2D owner's private pages (driver.c gtt_first) */
static struct fn *model_i810(bool enabled)
{
    /* 82810 MCH (PCI_DEVICE_ID_INTEL_82810_MC1) and its graphics device
     * (82810_IG1): GMADR BAR0 64 MiB, MMADR BAR1 512 KiB; SMRAM_MISCC
     * (0x70) bit 16 clear: a 64 MiB window (intel_gtt_mappable_entries). */
    struct fn *b = add_fn(0, 0, 0, 0x8086, 0x7120, 0x06, 0x00, 0x00);
    put32(b, 0x70, 0);
    struct fn *igd = add_fn(0, 1, 0, 0x8086, 0x7121, 0x03, 0x00, 0x00);
    set_bar0(igd, 0xd0000000u, 64u << 20);
    i810_mmadr = 0xffa80000u; put32(igd, 0x14, i810_mmadr);
    add_fn(0, 31, 0, 0x8086, 0x2410, 0x06, 0x01, 0x80);   /* ICH LPC */
    memset(i810_mmio, 0, sizeof(i810_mmio));
    i810_mmio[I810_PGETBL / 4] = I810_FW_TABLE | (enabled ? 1u : 0u);
    for (uint32_t i = 0; i < 16384u; i++) I810_PTE(i) = 0x5a5a5000u;   /* stale, invalid */
    for (uint32_t i = 0; i < I810_FB_ENTRIES; i++) I810_PTE(i) = (I810_FW_FB + i * 4096u) | 1u;
    for (uint32_t i = I810_2D_FIRST; i < 16384u; i++) I810_PTE(i) = (0x00300000u + (i - I810_2D_FIRST) * 4096u) | 1u;
    return igd;
}
static void i810_firmware_kept(void)
{
    CHECK(i810_mmio[I810_PGETBL / 4] == (I810_FW_TABLE | 1u));
    for (uint32_t i = 0; i < I810_FB_ENTRIES; i++) CHECK(I810_PTE(i) == ((I810_FW_FB + i * 4096u) | 1u));
    for (uint32_t i = I810_2D_FIRST; i < 16384u; i++) CHECK(I810_PTE(i) == ((0x00300000u + (i - I810_2D_FIRST) * 4096u) | 1u));
}
static void scenario_i810(void)
{
    setup();
    struct fn *igd = model_i810(true);
    struct ciuki_agp_pci req = requester_of(igd);
    struct ciuki_agp_status st;
    CHECK(ciuki_agp_i81x_range(0, 0) == -22);
    CHECK(!ciuki_agp_i81x_range(I810_FB_ENTRIES, I810_2D_FIRST - I810_FB_ENTRIES));
    CHECK(!ciuki_agp_bringup(&req, &st));
    CHECK(st.up && st.device == 0x7120 && !strcmp(st.chipset, "intel-agp") && st.aperture_base == 0xd0000000u &&
          st.aperture_bytes == 64u << 20 && st.gatt_phys == I810_FW_TABLE);
    CHECK(logged("[agp] i81x firmware gtt=07ff0000 owned_first=256 owned_entries=16096"));
    CHECK(!claims);                       /* the aperture is the display owner's BAR */
    CHECK(ciuki_agp_i81x_range(0, 8) == -16);
    i810_firmware_kept();
    /* xf86-video-intel 2.21.15 legacy i810_dri.c: drmAgpAcquire, drmAgpEnable(0),
     * then allocations bound at aperture offsets. */
    struct ciuki_agp_info info;
    CHECK(!ciuki_agp_drm_acquire() && !ciuki_agp_drm_info(&info) && info.aperture_base == 0xd0000000u);
    CHECK(!ciuki_agp_drm_enable(0));
    uint32_t handle = 0, bus = 0, other = 0;
    CHECK(!ciuki_agp_drm_alloc(16u * 4096u, &handle) && !ciuki_agp_drm_alloc(4096u, &other));
    /* A bind over the firmware's framebuffer or the 2D owner's pages is
     * refused before agpgart writes anything. */
    CHECK(ciuki_agp_drm_bind(handle, 0, &bus) == -22);
    CHECK(ciuki_agp_drm_bind(handle, (I810_2D_FIRST - 8u) * 4096u, &bus) == -22);
    i810_firmware_kept();
    for (uint32_t i = I810_FB_ENTRIES; i < I810_2D_FIRST; i++) CHECK(I810_PTE(i) == 0x5a5a5000u);   /* nothing cleared yet */
    CHECK(!ciuki_agp_drm_bind(handle, I810_FB_ENTRIES * 4096u, &bus) && bus == 0xd0000000u + I810_FB_ENTRIES * 4096u);
    CHECK(logged("[agp] i81x clear first=256 entries=16096"));
    /* intel_fake_agp_insert_entries: the owned range on the scratch page,
     * then i810_write_entry (phys | I810_PTE_VALID) for each bound page. */
    uint32_t scratch = I810_PTE(I810_FB_ENTRIES + 16u);
    CHECK((scratch & 0xfffu) == 1u && (scratch & ~0xfffu) >= RAM_BASE && used[((scratch & ~0xfffu) - RAM_BASE) / 4096u]);
    for (uint32_t i = I810_FB_ENTRIES + 16u; i < I810_2D_FIRST; i++) CHECK(I810_PTE(i) == scratch);
    for (uint32_t i = 0; i < 16u; i++) {
        uint32_t e = I810_PTE(I810_FB_ENTRIES + i);
        CHECK((e & 0xfffu) == 1u && e != scratch && used[((e & ~0xfffu) - RAM_BASE) / 4096u] && page_pinned(e & ~0xfffu));
    }
    i810_firmware_kept();
    CHECK(!ciuki_agp_drm_bind(other, (I810_2D_FIRST - 1u) * 4096u, &bus));   /* the last owned entry */
    CHECK(I810_PTE(I810_2D_FIRST - 1u) != scratch);
    /* Unbind: back on the scratch page; the firmware's entries stay. */
    CHECK(!ciuki_agp_drm_unbind(handle));
    for (uint32_t i = 0; i < 16u; i++) CHECK(I810_PTE(I810_FB_ENTRIES + i) == scratch);
    CHECK(!ciuki_agp_drm_free(handle) && !ciuki_agp_drm_free(other) && !ciuki_agp_drm_release());
    i810_firmware_kept();
    teardown_and_check_leaks();
    /* Shutdown ran i810_cleanup: PGETBL_CTL neither cleared nor freed. */
    i810_firmware_kept();
    puts("AGP i810 GTT (fx-legacydrm round 6): intel-gtt i81x_gtt_driver on the firmware's table, PGETBL_CTL and the framebuffer/2D entries kept through bring-up, binds and shutdown, only the owned range cleared and bound (i810_write_entry), out-of-range binds refused PASS");
}
static void scenario_i810_no_range(void)
{
    setup();
    struct fn *igd = model_i810(true);
    struct ciuki_agp_pci req = requester_of(igd);
    struct ciuki_agp_status st;
    CHECK(ciuki_agp_bringup(&req, &st) == -19 && !st.up && !strcmp(st.reason, "i81x_range_missing"));
    i810_firmware_kept();
    teardown_and_check_leaks();
    puts("AGP i810 without its owner's range: refused before any probe, firmware GTT untouched PASS");
}
static void scenario_i810_typed(void)
{
    setup();
    struct fn *igd = model_i810(true);
    struct ciuki_agp_pci req = requester_of(igd);
    struct ciuki_agp_status st;
    CHECK(!ciuki_agp_i81x_range(I810_FB_ENTRIES, I810_2D_FIRST - I810_FB_ENTRIES));
    CHECK(!ciuki_agp_bringup(&req, &st));
    uint32_t key = 0xdeadbeefu, phys = 0xcafebabeu, bus = 0;
    CHECK(ciuki_agp_drm_alloc_typed(4096, 2, &key, &phys) == -22); /* not acquired */
    CHECK(key == 0xdeadbeefu && phys == 0xcafebabeu);
    CHECK(!ciuki_agp_drm_acquire());
    CHECK(ciuki_agp_drm_alloc_typed(0, 0, &key, &phys) == -22);
    CHECK(ciuki_agp_drm_alloc_typed(UINT32_MAX, 0, &key, &phys) == -22);
    CHECK(ciuki_agp_drm_alloc_typed(4096, 0, NULL, &phys) == -22);
    CHECK(ciuki_agp_drm_alloc_typed(8192, 2, &key, &phys) == -12); /* upstream: 1 or 4 pages */
    CHECK(ciuki_agp_drm_alloc_typed(4096, 1, &key, &phys) == -12); /* no local dcache */
    CHECK(key == 0xdeadbeefu && phys == 0xcafebabeu);
    CHECK(!ciuki_agp_drm_alloc_typed(4097, 0, &key, &phys) && !phys); /* DRM page rounding */
    CHECK(!ciuki_agp_drm_free(key));
    for (unsigned pages = 1; pages <= 4; pages += 3) {
        /* Fail physical allocation, then each allocation inside DRM and
         * agp_create_memory. Every failure must return the physical run. */
        unsigned before_pages = live_pages, before_allocs = live_allocs;
        fail_after = (int)alloc_calls;
        CHECK(ciuki_agp_drm_alloc_typed(pages * 4096, 2, &key, &phys) == -12);
        fail_after = -1;
        CHECK(live_pages == before_pages && live_allocs == before_allocs);
        for (int ordinal = 0; ordinal < 3; ordinal++) {
            key = 0xdeadbeefu; phys = 0xcafebabeu;
            fail_heap_after = ordinal;
            CHECK(ciuki_agp_drm_alloc_typed(pages * 4096, 2, &key, &phys) == -12);
            fail_heap_after = -1;
            CHECK(key == 0xdeadbeefu && phys == 0xcafebabeu);
            CHECK(live_pages == before_pages && live_allocs == before_allocs);
        }
        CHECK(!ciuki_agp_drm_alloc_typed(pages * 4096, 2, &key, &phys));
        CHECK(key == 1u); /* the first DRM handle: failed allocations lost no AGP key */
        CHECK(phys >= RAM_BASE && !(phys & 4095u) && live_pages == before_pages + pages);
        CHECK(!ciuki_agp_drm_bind(key, I810_FB_ENTRIES * 4096u, &bus));
        for (unsigned j = 0; j < pages; j++) {
            CHECK(I810_PTE(I810_FB_ENTRIES + j) == ((phys + j * 4096u) | 1u));
            CHECK(page_pinned(phys + j * 4096u));
        }
        uint32_t written = 0x739ab12eu, readback = 0;
        CHECK(!ciuki_agp_write(key, pages * 4096u - 4u, &written, sizeof(written)));
        CHECK(!ciuki_agp_read(key, pages * 4096u - 4u, &readback, sizeof(readback)) && readback == written);
        struct ciuki_agp_stats pins_before, pins_after;
        ciuki_agp_stats_get(&pins_before);
        CHECK(ciuki_agp_drm_bind(key, 0, &bus) == -22); /* failed operation keeps pins */
        ciuki_agp_stats_get(&pins_after);
        CHECK(pins_before.pinned_pages == pins_after.pinned_pages);
        CHECK(!ciuki_agp_drm_unbind(key));
        CHECK(!ciuki_agp_drm_free(key));
        CHECK(live_pages == before_pages && live_allocs == before_allocs);
        i810_firmware_kept();
    }
    CHECK(!ciuki_agp_drm_release());
    teardown_and_check_leaks();
    puts("AGP i810 typed: normal rounding, upstream 1/4-page physical cursor allocation, exact contiguous PTEs, pins, every allocation failure and retry PASS");
}
static void scenario_i810_dcache(void)
{
    setup();
    struct fn *igd = model_i810(true);
    /* A provider lease covering a local-dcache mapping, with no inherited
     * framebuffer there. Linux's i810_insert_dcache_entries only accepts
     * the 1024-entry dcache interval. Entries outside it stay firmware-owned. */
    i810_mmio[0x3000u / 4u] = 1; /* I810_DRAM_ROW_0_SDRAM */
    for (unsigned j = 0; j < 1024; j++) I810_PTE(j) = 0;
    struct ciuki_agp_pci req = requester_of(igd);
    struct ciuki_agp_status st;
    CHECK(!ciuki_agp_i81x_range(0, 1024));
    CHECK(!ciuki_agp_bringup(&req, &st) && !ciuki_agp_drm_acquire());
    uint32_t key = 0, phys = 1, bus = 0;
    unsigned before_pages = live_pages;
    CHECK(ciuki_agp_drm_alloc_typed(1023u * 4096u, 1, &key, &phys) == -12);
    CHECK(!ciuki_agp_drm_alloc_typed(1024u * 4096u, 1, &key, &phys) && !phys);
    CHECK(live_pages == before_pages); /* local memory, no PMM backing */
    CHECK(!ciuki_agp_drm_bind(key, 0, &bus) && bus == 0xd0000000u);
    CHECK(!ciuki_agp_ready(key)); /* local memory needs no system-page pin */
    uint32_t sentinel = 0x16b329acu;
    CHECK(ciuki_agp_read(key, 0, &sentinel, sizeof(sentinel)) == -95 && sentinel == 0x16b329acu);
    CHECK(ciuki_agp_write(key, 0, &sentinel, sizeof(sentinel)) == -95);
    for (unsigned j = 0; j < 1024; j++) CHECK(I810_PTE(j) == ((j << 12) | 3u));
    for (unsigned j = 1024; j < I810_2D_FIRST; j++) CHECK(I810_PTE(j) == 0x5a5a5000u);
    CHECK(!ciuki_agp_drm_unbind(key) && !ciuki_agp_drm_free(key) && !ciuki_agp_drm_release());
    teardown_and_check_leaks();
    puts("AGP i810 dcache: upstream local allocation without RAM pages, exact LOCAL PTEs inside the owner's lease PASS");
}
static void scenario_i810_xddx(void)
{
    setup();
    struct xddx_services sv = {.ctx = (void *)(uintptr_t)0x83u};
    struct xddx_services saved = sv;
    CHECK(xddx_kernel_agp_services(NULL) == -22);
    CHECK(xddx_kernel_agp_services(&sv) == -19 && !memcmp(&sv, &saved, sizeof(sv)));
    struct fn *igd = model_i810(true);
    struct ciuki_agp_pci req = requester_of(igd);
    struct ciuki_agp_status st;
    CHECK(!ciuki_agp_i81x_range(I810_FB_ENTRIES, I810_2D_FIRST - I810_FB_ENTRIES));
    CHECK(!ciuki_agp_bringup(&req, &st));
    struct ciuki_agp_info info;
    CHECK(ciuki_agp_gart_info(NULL) == -22 && !ciuki_agp_gart_info(&info));
    CHECK(ciuki_agp_drm_info(&info) == -22); /* the query did not acquire */
    CHECK(!xddx_kernel_agp_services(&sv) && sv.ctx == saved.ctx);
    saved = sv;
    CHECK(xddx_kernel_agp_services(&sv) == -16 && !memcmp(&sv, &saved, sizeof(sv)));
    struct xddx_services partial = {.ctx = sv.ctx, .agp_free = sv.agp_free}, old = partial;
    CHECK(xddx_kernel_agp_services(&partial) == -16 && !memcmp(&partial, &old, sizeof(old)));
    struct xddx_agp_info xinfo;
    CHECK(sv.agp_info(sv.ctx, NULL) == -22);
    CHECK(!sv.agp_info(sv.ctx, &xinfo));
    CHECK(xinfo.bridge_id == 0x71208086u && xinfo.size == 64u << 20 && xinfo.base == 0xd0000000u &&
          xinfo.total_pages == xinfo.system_pages && !xinfo.used_pages);
    CHECK(!sv.agp_acquire(sv.ctx));
    uint32_t physical = 0;
    int key = sv.agp_alloc(sv.ctx, 4096, 2, &physical);
    CHECK(key > 0 && physical >= RAM_BASE);
    CHECK(!sv.agp_info(sv.ctx, &xinfo) && xinfo.used_pages == 1); /* live, not cached */
    CHECK(sv.agp_bind(sv.ctx, key, I810_FB_ENTRIES * 4096u + 1u) == -22);
    CHECK(sv.agp_bind(sv.ctx, -1, 0) == -22 && sv.agp_unbind(sv.ctx, -1) == -22 && sv.agp_free(sv.ctx, -1) == -22);
    CHECK(!sv.agp_bind(sv.ctx, key, I810_FB_ENTRIES * 4096u));
    CHECK(I810_PTE(I810_FB_ENTRIES) == (physical | 1u) && page_pinned(physical));
    ciuki_agp_disable("typed_fixture_fault");
    CHECK(sv.agp_info(sv.ctx, &xinfo) == -19 && sv.agp_alloc(sv.ctx, 4096, 2, &physical) == -19);
    CHECK(page_pinned(physical)); /* no fault may recycle a possible writer */
    CHECK(!sv.agp_unbind(sv.ctx, key) && !sv.agp_free(sv.ctx, key) && !sv.agp_release(sv.ctx));
    i810_firmware_kept();
    teardown_and_check_leaks();
    puts("XDDX kernel AGP: all seven real-provider callbacks, read-only live info, atomic install/refusal, typed cursor, fault retention and cleanup PASS");
}
static void scenario_i810_gtt_off(void)
{
    setup();
    struct fn *igd = model_i810(false);
    struct ciuki_agp_pci req = requester_of(igd);
    struct ciuki_agp_status st;
    CHECK(!ciuki_agp_i81x_range(I810_FB_ENTRIES, I810_2D_FIRST - I810_FB_ENTRIES));
    /* intel_gmch_probe fails (the S1 table check), so agp_intel_probe tries
     * the bridge as a plain AGP bridge, which has no aperture size: upstream
     * stops there, before any write (no_bridge). */
    CHECK(ciuki_agp_bringup(&req, &st) == -19 && !st.up && !strcmp(st.reason, "no_bridge"));
    CHECK(logged("can't determine aperture size"));
    CHECK(logged("[agp] i81x refused pgetbl_ctl=07ff0000"));
    CHECK(i810_mmio[I810_PGETBL / 4] == I810_FW_TABLE);   /* never written */
    for (uint32_t i = 0; i < I810_FB_ENTRIES; i++) CHECK(I810_PTE(i) == ((I810_FW_FB + i * 4096u) | 1u));
    teardown_and_check_leaks();
    puts("AGP i810 with the firmware's GTT disabled: refused, PGETBL_CTL and entries untouched PASS");
}
/* fx-radeonops (row 4, lead decision 2026-12-19): the Radeon IGP 340M
 * (RS200M, 1002:4337) behind the ATI RS200 host bridge (1002:cab2), as
 * Linux radeon runs it: RADEON_IS_AGP from the IGP's AGP capability
 * (radeon_kms.c), the GART on the host bridge (ati-agp.c v6.1.100,
 * unmodified). Two-level table: a directory page whose entry per 4 MiB of
 * the aperture names a GATT page; ATI_GART_BASE (BAR1 + 4) receives the
 * directory, ATI_GART_CACHE_CNTRL (BAR1 + 0x0c) flushes the TLB. */
static uint32_t ati_dev_entry(uint32_t dir, uint32_t aperture, uint32_t page)
{
    uint32_t addr = aperture + page * 4096u, pde = dev_read32(dir + (addr >> 22) * 4u);
    CHECK(pde & 1u);
    return dev_read32((pde & ~0xfffu) + ((addr & 0x3ff000u) >> 12) * 4u);
}
static void scenario_ati_igp(void)
{
    setup();
    memset(ati_regs, 0, sizeof(ati_regs));
    struct fn *b = add_fn(0, 0, 0, 0x1002, 0xcab2, 0x06, 0x00, 0x00);
    set_bar0(b, 0xe0000000u, 64u << 20);
    ati_mmadr = 0xe8000000u; put32(b, 0x14, ati_mmadr);   /* BAR1: ATI_GART_MMBASE_BAR */
    add_agp_cap(b, 0xa0, 0x00200002u, 0x1f000203u);
    put32(b, 0xac, 0x2u);                /* ATI_RS100_APSIZE: ati_generic_sizes 64 MiB */
    struct fn *p2p = add_fn(0, 1, 0, 0x1002, 0x700f, 0x06, 0x04, 0x01);
    p2p->cfg[0x19] = 1; p2p->cfg[0x1a] = 1;
    struct fn *igp = add_fn(1, 5, 0, 0x1002, 0x4337, 0x03, 0x00, 0x00);
    add_agp_cap(igp, 0x58, 0x00200002u, 0x1f000203u);
    struct ciuki_agp_pci req = requester_of(igp);
    struct ciuki_agp_status st;
    CHECK(!ciuki_agp_bringup(&req, &st));
    CHECK(!strcmp(st.chipset, "ati-agp") && st.vendor == 0x1002 && st.device == 0xcab2);
    CHECK(st.aperture_base == 0xe0000000u && st.aperture_bytes == 64u << 20 && st.gatt_entries == 16384u);
    CHECK(logged("Ati IGP330/340/345/350/M chipset"));
    /* ati_create_gatt_table: size | enable; ati_configure: IG_AGPMODE,
     * FEATURE_ID, NB_STATUS error bit, the directory to ATI_GART_BASE. */
    CHECK(writes_to(b, 0xac, 4, 0x3u) == 1 && writes_to(b, 0xb0, 4, 0x20000u) == 1);
    CHECK(ati_regs[0] == 0x60000u && ati_regs[1] == st.gatt_phys && st.gatt_phys >= RAM_BASE);
    /* The bridge's view: every directory entry of the aperture present,
     * every entry the scratch page (agp_generic_mask_memory: phys | 1). */
    uint32_t scratch = ati_dev_entry(st.gatt_phys, st.aperture_base, 0);
    CHECK((scratch & 0xfffu) == 1u && used[((scratch & ~0xfffu) - RAM_BASE) / 4096u]);
    for (uint32_t i = 0; i < st.gatt_entries; i++) CHECK(ati_dev_entry(st.gatt_phys, st.aperture_base, i) == scratch);
    /* Pins: the directory, its sixteen GATT pages, the scratch page. */
    CHECK(page_pinned(st.gatt_phys) && page_pinned(scratch & ~0xfffu) && pinned_total == 18);
    for (uint32_t t = 0; t < 16; t++)
        CHECK(page_pinned(dev_read32(st.gatt_phys + ((st.aperture_base >> 22) + t) * 4u) & ~0xfffu));
    struct ciuki_agp_info info;
    CHECK(!ciuki_agp_drm_acquire() && !ciuki_agp_drm_info(&info) && info.aperture_base == 0xe0000000u);
    CHECK(!ciuki_agp_drm_enable((info.mode & ~7u) | 1u));
    CHECK(!ciuki_agp_set_master());
    uint32_t h, bus;
    CHECK(!ciuki_agp_drm_alloc(1u << 20, &h));
    unsigned f = flushes;
    CHECK(!ciuki_agp_drm_bind(h, 4u << 20, &bus));   /* the second GATT page */
    CHECK(bus == 0xe0000000u + (4u << 20) && flushes > f);
    CHECK(ati_regs[ATI_CACHE_CNTRL] == 1u);           /* ati_tlbflush after the write-back */
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t e = ati_dev_entry(st.gatt_phys, st.aperture_base, 1024u + i);
        CHECK((e & 0xfffu) == 1u && e != scratch && used[((e & ~0xfffu) - RAM_BASE) / 4096u] && page_pinned(e & ~0xfffu));
    }
    CHECK(ati_dev_entry(st.gatt_phys, st.aperture_base, 1023u) == scratch);
    CHECK(ati_dev_entry(st.gatt_phys, st.aperture_base, 1024u + 256u) == scratch);
    CHECK(!ciuki_agp_drm_unbind(h));
    CHECK(ati_regs[ATI_CACHE_CNTRL] == 1u);           /* ati_remove_memory's flush, after the write-back */
    for (uint32_t i = 0; i < 256; i++) CHECK(ati_dev_entry(st.gatt_phys, st.aperture_base, 1024u + i) == scratch);
    CHECK(!ciuki_agp_drm_free(h) && !ciuki_agp_drm_release());
    teardown_and_check_leaks();
    CHECK(writes_to(b, 0xac, 4, 0x2u) == 1);         /* ati_cleanup: the previous size, translation off */
    ati_mmadr = 0;
    puts("AGP ATI IGP 340M (RS200 host bridge, fx-radeonops row 4): ati-agp.c two-level GATT, ATI_GART_BASE and TLB flush through BAR1 after the write-back, directory and GATT pages pinned, cleanup PASS");
}
/* Review r2 finding 8: the same machine with the host bridge's BAR1
 * (ATI_GART_MMBASE_BAR) left unassigned by the BIOS. ati_configure maps
 * pci_resource_start(dev, 1) unchecked; the port's ioremap refuses an
 * address below 1 MiB, so the bridge fails with -ENOMEM before IG_AGPMODE
 * or any BAR1 store (Linux would store through physical 0), and the
 * backend gives everything back. */
static void scenario_ati_igp_no_bar1(void)
{
    setup();
    memset(ati_regs, 0, sizeof(ati_regs));
    struct fn *b = add_fn(0, 0, 0, 0x1002, 0xcab2, 0x06, 0x00, 0x00);
    set_bar0(b, 0xe0000000u, 64u << 20);
    ati_mmadr = 0; put32(b, 0x14, 0);
    add_agp_cap(b, 0xa0, 0x00200002u, 0x1f000203u);
    put32(b, 0xac, 0x2u);
    struct fn *p2p = add_fn(0, 1, 0, 0x1002, 0x700f, 0x06, 0x04, 0x01);
    p2p->cfg[0x19] = 1; p2p->cfg[0x1a] = 1;
    struct fn *igp = add_fn(1, 5, 0, 0x1002, 0x4337, 0x03, 0x00, 0x00);
    add_agp_cap(igp, 0x58, 0x00200002u, 0x1f000203u);
    memset(aperture_mmio, 0, sizeof(aperture_mmio));
    expect_disabled(igp, "no_bridge");
    CHECK(logged("register window 0x0 bytes=4096 refused"));
    CHECK(writes_to(b, 0xb0, 4, 0x20000u) == 0);    /* ati_configure stopped before IG_AGPMODE */
    for (unsigned i = 0; i < sizeof(ati_regs) / sizeof(ati_regs[0]); i++) CHECK(!ati_regs[i]);
    for (unsigned i = 0; i < sizeof(aperture_mmio); i++) CHECK(!aperture_mmio[i]);
    CHECK(pinned_total == 0);
    teardown_and_check_leaks();
    puts("AGP ATI RS200 host bridge with BAR1 unassigned (review r2 finding 8): ioremap refused, -ENOMEM before "
         "IG_AGPMODE or any register store, everything given back PASS");
}

static int handover_access_error, handover_stop_error;
static unsigned handover_stops;
static int handover_access(void *ctx) { CHECK(ctx == &handover_stops); return handover_access_error; }
static int handover_stop(void *ctx) { CHECK(ctx == &handover_stops); handover_stops++; return handover_stop_error; }
static void scenario_i81x_handover(void)
{
    setup();
    struct fn *igd = model_i810(true);
    struct ciuki_agp_pci req = requester_of(igd);
    const struct ciuki_agp_i81x_owner owner = {
        .ctx = &handover_stops, .access = handover_access, .quiesce = handover_stop
    };
    struct ciuki_agp_status st;
    uint32_t saved[16384]; memcpy(saved, &I810_PTE(0), sizeof(saved));
    CHECK(ciuki_agp_i81x_handover_end() == -19);
    CHECK(ciuki_agp_i81x_handover_begin(&req, NULL, &st) == -22);
    handover_access_error = -5;
    CHECK(ciuki_agp_i81x_handover_begin(&req, &owner, &st) == -5 && !handover_stops);
    handover_access_error = 0; handover_stop_error = -16;
    CHECK(ciuki_agp_i81x_handover_begin(&req, &owner, &st) == -16);
    handover_stop_error = 0;
    fail_heap_after = 0;
    CHECK(ciuki_agp_i81x_handover_begin(&req, &owner, &st) == -12 && !live_allocs);
    fail_heap_after = -1; fail_i81x_map = 1;
    CHECK(ciuki_agp_i81x_handover_begin(&req, &owner, &st) == -12 && !live_allocs);
    fail_i81x_map = 0;
    /* All four upstream IDs and both SMRAM aperture sizes, without a new
     * provider or per-board policy. Repeated lifetimes restore ALL PTE bits. */
    const uint16_t ids[] = {0x7121, 0x7123, 0x7125, 0x1132};
    for (unsigned chip = 0; chip < 4; chip++) {
        igd->cfg[2] = ids[chip] & 255; igd->cfg[3] = ids[chip] >> 8;
        uint16_t bridge = chip == 3 ? 0x1130 : chip == 2 ? 0x7124 : chip == 1 ? 0x7122 : 0x7120;
        fns[0].cfg[2] = bridge & 255; fns[0].cfg[3] = bridge >> 8;
        unsigned aperture_mb = (chip & 1) ? 32 : 64;
        put32(&fns[0], 0x70, aperture_mb == 32 ? 1u << 16 : 0);
        set_bar0(igd, 0xd0000000u, aperture_mb << 20);
        req = requester_of(igd);
        CHECK(!ciuki_agp_i81x_handover_begin(&req, &owner, &st));
        CHECK(st.up && st.aperture_bytes == aperture_mb << 20 && !claims);
        CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
        CHECK(ciuki_agp_i81x_handover_begin(&req, &owner, &st) == -16);
        CHECK(ciuki_agp_i81x_range(1, 2) == -16);
        CHECK(!ciuki_agp_drm_acquire() && !ciuki_agp_drm_enable(0));
        uint32_t front = 0, cursor = 0, physical = 0;
        CHECK(!ciuki_agp_drm_alloc(1024u * 1024u, &front));
        CHECK(!ciuki_agp_drm_bind(front, 0, NULL)); /* original DDX front */
        CHECK(I810_PTE(0) != saved[0]);
        CHECK(!ciuki_agp_drm_alloc_typed(4096, 2, &cursor, &physical));
        CHECK(!ciuki_agp_drm_bind(cursor, (aperture_mb << 20) - 4096u, NULL));
        CHECK(I810_PTE((aperture_mb << 8) - 1) == (physical | 1u));
        CHECK(ciuki_agp_i81x_handover_end() == -16); /* DDX still owns objects */
        unsigned pages = live_pages, heap = live_allocs, pins_before = pinned_total;
        ciuki_agp_shutdown(); /* unchecked release retains everything */
        CHECK(pages == live_pages && heap == live_allocs && pins_before == pinned_total);
        handover_stop_error = -110;
        CHECK(ciuki_agp_i81x_handover_end() == -110);
        CHECK(pages == live_pages && heap == live_allocs && pins_before == pinned_total);
        handover_stop_error = 0;
        CHECK(!ciuki_agp_drm_unbind(front) && !ciuki_agp_drm_free(front));
        CHECK(!ciuki_agp_drm_unbind(cursor) && !ciuki_agp_drm_free(cursor) && !ciuki_agp_drm_release());
        handover_access_error = -5;
        CHECK(ciuki_agp_i81x_handover_end() == -5);
        handover_access_error = 0;
        i810_mmio[I810_PGETBL / 4] ^= 0x10000u;
        CHECK(ciuki_agp_i81x_handover_end() == -5);
        i810_mmio[I810_PGETBL / 4] ^= 0x10000u;
        pages = live_pages; heap = live_allocs; pins_before = pinned_total;
        corrupt_on_flush = &I810_PTE(7);
        CHECK(ciuki_agp_i81x_handover_end() == -5 && live_pages && live_allocs);
        CHECK(pages == live_pages && heap == live_allocs && pins_before == pinned_total);
        corrupt_on_flush = NULL;
        CHECK(!ciuki_agp_i81x_handover_end());
        CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
        CHECK(i810_mmio[I810_PGETBL / 4] == (I810_FW_TABLE | 1u));
        CHECK(!live_pages && !live_allocs && !pinned_total);
    }
    teardown_and_check_leaks();
    puts("i81x whole-display handover: four chips, 32/64 MiB, front at zero, final-page cursor, complete firmware GTT restore, failed stop/access/map/allocation/readback retention and repeated lifetime PASS");
}
int main(int argc, char **argv)
{
    static const struct { const char *name; void (*run)(void); } cases[] = {
        {"t23", scenario_t23}, {"440bx", scenario_440bx}, {"440bx-i740", scenario_440bx_i740}, {"i815", scenario_i815}, {"i845", scenario_i845},
        {"via", scenario_via}, {"nforce2", scenario_nforce2}, {"nforce2-stuck", scenario_nforce2_stuck},
        {"unknown", scenario_unknown_bridge}, {"bad-apsize", scenario_bad_apsize},
        {"no-gatt", scenario_no_gatt_memory}, {"no-scratch", scenario_no_scratch},
        {"bios-forgot", scenario_bios_forgot}, {"conflict", scenario_conflict},
        {"pci-card", scenario_pci_card}, {"no-platform", scenario_no_platform},
        {"runtime-fault", scenario_runtime_fault}, {"switches", scenario_switches},
        {"gpu-pins", scenario_gpu_pins},
        {"t23-bridge-master", scenario_t23_bridge_master}, {"agp-ready", scenario_agp_ready},
        {"t23-pci-master", scenario_t23_pci_master}, {"pci-master-failed-bringup", scenario_pci_master_after_failed_bringup},
        {"linuxdrm-user", scenario_linuxdrm_user},
        {"i810", scenario_i810}, {"i810-no-range", scenario_i810_no_range}, {"i810-gtt-off", scenario_i810_gtt_off},
        {"ati-igp", scenario_ati_igp}, {"ati-igp-no-bar1", scenario_ati_igp_no_bar1},
        {"i810-typed", scenario_i810_typed}, {"i810-dcache", scenario_i810_dcache},
        {"i810-xddx", scenario_i810_xddx},
        {"i81x-handover", scenario_i81x_handover},
    };
    if (argc == 2 && !strcmp(argv[1], "list")) {
        for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) puts(cases[i].name);
        return 0;
    }
    for (unsigned i = 0; argc == 2 && i < sizeof(cases) / sizeof(cases[0]); i++)
        if (!strcmp(argv[1], cases[i].name)) { cases[i].run(); return 0; }
    fprintf(stderr, "usage: agp_test <scenario>|list\n");
    return 2;
}
