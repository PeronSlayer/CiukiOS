/* Original DDX/agpgart composed with the real Intel display transaction.
 * Only fbdev/registry/VMM and privileged I/O are modelled here.
 * SPDX-License-Identifier: MIT */
#define INTEL_DDX_GTT_FIXTURE_ONLY 1
#include "intel_ddx_gtt_test.c"
#include "../../src/kernel/drivers/video/intelddx/owner.h"
#include <ciuki/timing.h>
#include <ciuki/hw_delay.h>

static struct resource resources[32];
static unsigned resource_count, change_begins, change_ends, commits, windows, host_allocs;
static unsigned fail_claim, fail_mapping, claim_calls, mapping_calls;
static unsigned fail_owner_alloc, owner_alloc_calls;
static bool changing, taken, stopped, fail_stop, fail_restore, lose_config;
static struct fb_device firmware, current;
static struct pci_func gpu, bridge;
static struct fn *igd;

const struct fb_device *fbdev_get(void) { return &current; }
const struct pci_func *display_driver_owner(void) { return &gpu; }
unsigned pci_count(void) { return 1; }
const struct pci_func *pci_get(unsigned i) { CHECK(!i); return &bridge; }
uint32_t i810_aperture_bytes(const struct pci_func *p) { CHECK(p == &gpu); return APERTURE; }
bool video_disjoint(uint32_t a, uint32_t an, uint32_t b, uint32_t bn)
{ return (uint64_t)a + an <= b || (uint64_t)b + bn <= a; }
int intel_owner_config(const struct pci_func *p, unsigned at, uint32_t *v)
{
    CHECK((p == &gpu || p == &bridge) && at < 256 && !(at & 3));
    *v = m_cfg_read(NULL, p->bus, (uint8_t)(p->dev << 3 | p->fn), (uint16_t)at, 4);
    if (p == &gpu && at == 0 && lose_config) *v = UINT32_MAX;
    return *v == UINT32_MAX ? -19 : 0;
}
uint64_t intel_owner_now(void) { return ++chip.now * 100; }
uint32_t intel_owner_read(volatile uint8_t *p, unsigned width)
{ CHECK(changing); return reg_read(&chip, (uint32_t)(p - chip.regs), width); }
void intel_owner_write(volatile uint8_t *p, unsigned width, uint32_t v)
{ CHECK(changing); reg_write(&chip, (uint32_t)(p - chip.regs), width, v); }
uint8_t intel_owner_in(uint16_t port) { CHECK(changing); return vga_in(&chip, port); }
void intel_owner_out(uint16_t port, uint8_t v) { CHECK(changing); vga_out(&chip, port, v); }
void intel_owner_delay(unsigned us) { chip.now += us; }
void *intel_owner_alloc(size_t bytes)
{ if (++owner_alloc_calls == fail_owner_alloc) return NULL; void *p = calloc(1, bytes); if (p) host_allocs++; return p; }
void intel_owner_free(void *p, size_t bytes) { CHECK(p && bytes && host_allocs); host_allocs--; free(p); }
const struct resource *registry_get(unsigned i) { return i < resource_count ? &resources[i] : NULL; }
int registry_activate(int h, gen_t g)
{ CHECK(h >= 0 && (unsigned)h < resource_count && resources[h].generation == g); resources[h].state = RS_ACTIVE; return 0; }
bool xddx_extent(uint32_t p, uint32_t bytes) { return p >= 0x100000 && bytes && p <= UINT32_MAX - bytes; }
bool xddx_resource_valid(const struct xddx_resource *r)
{
    return r && r->handle >= 0 && (unsigned)r->handle < resource_count &&
        resources[r->handle].generation == r->generation && resources[r->handle].state == RS_ACTIVE;
}
int xddx_claim(struct xddx_resource *r, enum res_type type, uint32_t base, uint32_t bytes, const char *name)
{
    CHECK(changing && taken && !stopped && resource_count < 32);
    if (++claim_calls == fail_claim) return -12;
    for (unsigned i = 0; i < resource_count; i++) if (resources[i].state == RS_ACTIVE && resources[i].type == type)
        CHECK(video_disjoint(base, bytes, resources[i].start, resources[i].end - resources[i].start));
    r->handle = (int)resource_count; r->generation = resource_count + 10;
    r->physical = base; r->bytes = bytes;
    resources[resource_count++] = (struct resource){.type = type, .start = base, .end = base + bytes,
        .owner = name, .generation = r->generation, .state = RS_ACTIVE};
    return 0;
}
int xddx_map(struct xddx_resource *r, bool fb)
{
    CHECK(xddx_resource_valid(r) && !fb);
    if (++mapping_calls == fail_mapping) return -12;
    r->window = malloc(1); CHECK(r->window); windows++;
    r->mapped = r->physical == REG_PHYS ? chip.regs : chip.vga;
    return 0;
}
int xddx_release(struct xddx_resource *r, registry_idle_proof_fn proof)
{
    if (r->handle < 0) return 0;
    CHECK(proof(r->handle, r->generation));
    resources[r->handle].state = RS_RELEASED; r->mapped = NULL; r->handle = -1;
    return 0;
}
void *vmm_reserve_mmio(uint32_t bytes)
{
    CHECK(bytes == APERTURE && changing && taken);
    if (++mapping_calls == fail_mapping) return NULL;
    void *p = malloc(1); CHECK(p); windows++; return p;
}
void *vmm_replace_framebuffer(void *window, uint32_t capacity, uint32_t base, uint32_t bytes)
{
    CHECK(window && capacity == APERTURE && base == FB_PHYS && bytes == APERTURE && changing);
    if (++mapping_calls == fail_mapping) return NULL;
    return chip.fb;
}
void vmm_revoke_mmio(void *p, uint32_t bytes)
{ CHECK(p == chip.fb && bytes == APERTURE && changing); }
void vmm_release_mmio(void *p, uint32_t bytes)
{ CHECK(p && windows && bytes); windows--; free(p); }
int fbdev_change_begin(void)
{
    CHECK(!changing); changing = true; change_begins++;
    /* fbdev stops the incumbent and revokes its scanout before returning. */
    current.present = false; current.mapped = NULL;
    return 0;
}
int fbdev_change_take_aperture(uint32_t base, uint32_t bytes, const char *name, struct fbdev_aperture_lease *out)
{
    CHECK(changing && !taken && base == FB_PHYS && bytes == APERTURE);
    if (++claim_calls == fail_claim) return -12;
    CHECK(!resource_count); resource_count = 1;
    resources[0] = (struct resource){.type = RES_MMIO, .start = base, .end = base + bytes,
        .owner = name, .generation = 5, .state = RS_CLAIMED};
    *out = (struct fbdev_aperture_lease){0, 5, base, base + bytes}; taken = true;
    return 0;
}
int fbdev_aperture_quiesce(const struct fbdev_aperture_lease *l, registry_idle_proof_fn proof)
{
    CHECK(changing && taken && !stopped && !windows && !host_allocs && !live_pages);
    if (fail_stop) return -16;
    CHECK(proof(l->handle, l->generation)); stopped = true;
    resources[0].state = RS_QUIESCING; return 0;
}
int fbdev_aperture_restore(const struct fbdev_aperture_lease *l, const struct fb_device *fb)
{
    CHECK(changing && taken && stopped && l->generation == 5 && fb->phys == firmware.phys);
    if (fail_restore) return -12;
    current = *fb; resources[0].state = RS_RELEASED; taken = stopped = false; commits++;
    return 0;
}
int fbdev_change_commit(const struct fb_device *fb)
{ CHECK(changing && !taken); current = *fb; commits++; return 0; }
void fbdev_change_end(void)
{ CHECK(changing && !taken && current.present && current.mapped && !windows); changing = false; change_ends++; }
static void owner_flush(void *ctx)
{
    m_flush(ctx);
    uint32_t pte = I810_PTE(0) & ~4095u;
    if (pte >= RAM_BASE && pte < RAM_BASE + RAM_PAGES * 4096u) aperture_refresh();
}
static void initialize(uint16_t device)
{
    setup(); model.flush_caches = owner_flush;
    ram_fd = memfd_create("i81x-owner-pages", 0);
    CHECK(ram_fd >= 0 && !ftruncate(ram_fd, (off_t)RAM_PAGES * 4096u));
    free(cpu_ram); cpu_ram = mmap(NULL, (size_t)RAM_PAGES * 4096u, PROT_READ | PROT_WRITE, MAP_SHARED, ram_fd, 0);
    CHECK(cpu_ram != MAP_FAILED);
    igd = model_i810(true);
    set_bar0(igd, FB_PHYS, APERTURE);
    put32(&fns[0], 0x70, APERTURE == (32u << 20) ? 0x10000 : 0);
    put16(igd, 2, device);
    put16(&fns[0], 2, device == 0x1132 ? 0x1130 : device - 1);
    init(&chip); free(chip.fb); free(chip.regs);
    chip.fb = mmap(NULL, APERTURE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    chip.regs = (uint8_t *)i810_mmio;
    CHECK(chip.fb != MAP_FAILED);
    wr(chip.regs + 0x2090, 2, 0x7b);
    wr(chip.regs + 0x2030, 4, 0x80); wr(chip.regs + 0x2034, 4, 0x20);
    wr(chip.regs + 0x2040, 4, 0x40); wr(chip.regs + 0x2044, 4, 0x10);
    struct ciuki_agp_pci req = requester_of(igd);
    gpu = (struct pci_func){.bus = req.bus, .dev = req.dev, .fn = req.fn,
        .vendor = req.vendor, .device = req.device, .class_code = 3, .command = 7};
    memcpy(gpu.bar, req.bar, sizeof(gpu.bar)); put16(igd, 4, 7);
    bridge = (struct pci_func){.vendor = 0x8086, .device = 0x7120, .class_code = 6};
    firmware = (struct fb_device){.width = 640, .height = 480, .pitch = 1280, .size = 1280 * 480,
        .phys = FB_PHYS, .mapped = (void *)1, .bpp = 16, .present = true, .handle = 0, .generation = 1};
    current = firmware;
}
static void empty(void)
{
    CHECK(!changing && !taken && !stopped && !host_allocs && !windows && !live_pages && !live_allocs && !pinned_total);
    for (unsigned i = 0; i < resource_count; i++) CHECK(resources[i].state == RS_RELEASED);
    resource_count = claim_calls = mapping_calls = 0;
    CHECK(current.present && current.phys == firmware.phys && current.pitch == firmware.pitch);
}
int main(int argc, char **argv)
{
    initialize(argc == 2 ? (uint16_t)strtoul(argv[1], NULL, 16) : 0x7121);
    const struct xddx_layout layout = {16, 16, 640};
    const struct xddx_mode mode = {640, 480, 60};
    struct intel_ddx_owner owner = {0}, second = {0};
    uint32_t saved[16384]; memcpy(saved, &I810_PTE(0), sizeof(saved));
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    struct xddx *ddx = intel_ddx_owner_port(&owner);
    CHECK(ddx && changing && taken && !current.present);
    void *invalid = NULL;
    CHECK(owner.services.map(&owner, XDDX_MAP_FRAMEBUFFER, FB_PHYS, 0, &invalid) < 0 && !invalid);
    CHECK(owner.services.map(&owner, XDDX_MAP_FRAMEBUFFER, FB_PHYS + 4096, 4096, &invalid) < 0 && !invalid);
    CHECK(intel_ddx_owner_begin(&second, &gpu, &layout, &mode) == -16);
    CHECK(!intel_ddx_fill(ddx, 13, 17, 29, 11, 0x1234));
    for (unsigned y = 17; y < 28; y++) for (unsigned x = 13; x < 42; x++) CHECK(rd(chip.fb + (y * 640 + x) * 2, 2) == 0x1234);
    CHECK(!intel_ddx_copy(ddx, 13, 17, 16, 19, 20, 7));
    CHECK(!intel_ddx_dpms(ddx, 3) && !intel_ddx_dpms(ddx, 0));
    CHECK(!intel_ddx_handoff_3d(ddx));
    CHECK(intel_ddx_fill(ddx, 0, 0, 1, 1, 0xffff) < 0);
    CHECK(!intel_ddx_handback_2d(ddx));
    CHECK(!intel_ddx_fill(ddx, 0, 0, 1, 1, 0xabcd));
    unsigned allocations = owner_alloc_calls;
    /* A completed head/tail alone does not permit release after an engine
     * fault: retain the DDX, its AGP pages and all leases before unbinding. */
    uint32_t live_before = live_pages;
    wr(chip.regs + 0x2090, 2, 0);
    CHECK(intel_ddx_owner_end(&owner) < 0 && owner.ddx && live_pages == live_before && changing && !owner.faulted);
    CHECK(!intel_ddx_owner_port(&owner));
    wr(chip.regs + 0x2090, 2, 0x7b);
    /* A lost device refuses CPU/I/O/AGP cleanup and retains the transaction. */
    lose_config = true;
    CHECK(!intel_ddx_owner_port(&owner));
    CHECK(owner.services.agp_acquire(&owner) < 0);
    CHECK(intel_ddx_owner_end(&owner) < 0 && changing && taken && owner.ddx);
    lose_config = false;
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    for (unsigned fail = 1; fail <= 6; fail++) {
        fail_claim = fail;
        CHECK(intel_ddx_owner_begin(&owner, &gpu, &layout, &mode) < 0);
        empty(); CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    }
    fail_claim = 0;
    for (unsigned fail = 1; fail <= 4; fail++) {
        fail_mapping = fail;
        CHECK(intel_ddx_owner_begin(&owner, &gpu, &layout, &mode) < 0);
        empty(); CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    }
    fail_mapping = 0;
    for (unsigned fail = 1; fail <= allocations; fail++) {
        fail_owner_alloc = fail; owner_alloc_calls = 0;
        int e = intel_ddx_owner_begin(&owner, &gpu, &layout, &mode);
        if (!e || owner.changing) CHECK(!intel_ddx_owner_end(&owner));
        empty(); CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    }
    fail_owner_alloc = 0;
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    corrupt_on_flush = &I810_PTE(7);
    CHECK(intel_ddx_owner_end(&owner) < 0 && !owner.ddx && owner.lent && changing && taken && windows && live_pages);
    corrupt_on_flush = NULL;
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    fail_stop = true;
    CHECK(intel_ddx_owner_end(&owner) == -16 && changing && taken && !owner.ddx && !owner.lent);
    fail_stop = false; fail_restore = true;
    CHECK(intel_ddx_owner_end(&owner) == -12 && owner.stopped && changing && taken);
    fail_restore = false;
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    lose_config = true;
    CHECK(!intel_ddx_owner_port(&owner) && owner.faulted && !owner.closing);
    lose_config = false;
    CHECK(!intel_ddx_owner_port(&owner)); /* recovered reads do not re-admit drawing */
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    chip.hang = true; live_before = live_pages;
    ddx = intel_ddx_owner_port(&owner); CHECK(ddx);
    CHECK(intel_ddx_fill(ddx, 0, 0, 1, 1, 0x55aa) < 0);
    CHECK(!intel_ddx_owner_port(&owner));
    CHECK(intel_ddx_owner_end(&owner) < 0 && owner.ddx && live_pages == live_before && changing);
    chip.hang = false; run_ring(&chip); /* independently observed retirement, no reset */
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    CHECK(change_begins == change_ends && commits == change_ends);
    CHECK(!munmap(chip.fb, APERTURE) && !munmap(cpu_ram, (size_t)RAM_PAGES * 4096u));
    free(dev_ram); CHECK(!close(ram_fd));
    printf("PASS %04x %u MiB i810 candidate display transaction + original DDX/agpgart: exclusive aperture, real pixels, lost-authority/writer retention, every claim/map/%u allocation failure, checked stop/restore retry and fresh session\n", gpu.device, APERTURE >> 20, allocations);
    return 0;
}
