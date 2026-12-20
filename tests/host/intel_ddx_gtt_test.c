/* Original legacy DDX + original agpgart, on one shared-memory aperture.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE 1
#include <sys/mman.h>
#include <unistd.h>
#define main agp_fixture_main
#include "agp_test.c"
#undef main
#define FB_PHYS 0xd0000000u
#define REG_PHYS 0xffa80000u
#ifndef APERTURE
#define APERTURE (64u << 20)
#endif
#include "intel_ddx_model.h"

static struct model chip;
static int ram_fd;
static int real_host(void *ctx, unsigned offset, uint32_t *value)
{
    (void)ctx;
    *value = m_cfg_read(NULL, 0, 0, (uint16_t)offset, 4);
    return 0;
}
static void aperture_refresh(void)
{
    /* A real CPU aperture view, not a byte-copy drawing oracle. Every
     * bound RAM frame aliases the provider's page, including scratch. */
    for (unsigned i = 0; i < APERTURE / 4096u; i++) {
        uint32_t pte = I810_PTE(i), frame = pte & ~4095u;
        CHECK((pte & 1u) && !(pte & 2u));
        CHECK(frame >= RAM_BASE && frame < RAM_BASE + RAM_PAGES * 4096u);
        void *v = mmap(chip.fb + (size_t)i * 4096u, 4096, PROT_READ | PROT_WRITE,
                       MAP_SHARED | MAP_FIXED, ram_fd, frame - RAM_BASE);
        CHECK(v == chip.fb + (size_t)i * 4096u);
    }
}
static int real_bind(void *ctx, int key, uint32_t offset)
{
    (void)ctx;
    int e = ciuki_agp_drm_bind((uint32_t)key, offset, NULL);
    if (!e) aperture_refresh();
    return e;
}
static int access_owner(void *ctx) { CHECK(ctx == &chip); return 0; }
static int stop_owner(void *ctx)
{
    CHECK(ctx == &chip);
    /* The incumbent is stopped before begin; before end the original
     * DDX LeaveVT has restored its disabled firmware LP/HP rings. */
    CHECK(!(rd(chip.regs + 0x203c, 4) & 1u));
    CHECK(!(rd(chip.regs + 0x204c, 4) & 1u));
    return 0;
}
#ifndef INTEL_DDX_GTT_FIXTURE_ONLY
int main(void)
{
    setup();
    ram_fd = memfd_create("i81x-ddx-pages", 0);
    CHECK(ram_fd >= 0 && !ftruncate(ram_fd, (off_t)RAM_PAGES * 4096u));
    free(cpu_ram);
    cpu_ram = mmap(NULL, (size_t)RAM_PAGES * 4096u, PROT_READ | PROT_WRITE, MAP_SHARED, ram_fd, 0);
    CHECK(cpu_ram != MAP_FAILED);
    struct fn *igd = model_i810(true);
    struct ciuki_agp_pci req = requester_of(igd);
    uint32_t saved[16384]; memcpy(saved, &I810_PTE(0), sizeof(saved));
    init(&chip); free(chip.fb); free(chip.regs);
    chip.fb = mmap(NULL, APERTURE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    chip.regs = (uint8_t *)i810_mmio;
    CHECK(chip.fb != MAP_FAILED);
    const struct ciuki_agp_i81x_owner owner = {.ctx = &chip, .access = access_owner, .quiesce = stop_owner};
    struct ciuki_agp_status st;
    CHECK(!ciuki_agp_i81x_handover_begin(&req, &owner, &st));
    struct xddx_services sv = services(&chip);
    sv.agp_info = NULL; sv.agp_acquire = sv.agp_release = NULL;
    sv.agp_alloc = NULL; sv.agp_free = sv.agp_unbind = NULL; sv.agp_bind = NULL;
    CHECK(!xddx_kernel_agp_services(&sv));
    sv.agp_bind = real_bind; sv.host_config_read = real_host;
    struct xddx_pci xp = {.vendor = 0x8086, .device = req.device, .primary = true, .bar0 = FB_PHYS};
    xp.bar[0] = FB_PHYS; xp.bar_bytes[0] = APERTURE;
    xp.bar[1] = REG_PHYS; xp.bar_bytes[1] = REGS;
    struct xddx *ddx = NULL;
    CHECK(!intel_ddx_open(&xp, &sv, NULL, 0, &ddx));
    const struct xddx_layout layout = {16, 16, 640};
    const struct xddx_mode mode = {640, 480, 60};
    int e = intel_ddx_enter(ddx, &layout, &mode);
    if (e) fprintf(stderr, "DDX enter: %d %s\n", e, intel_ddx_fault(ddx));
    CHECK(!e);
    /* fx-intelops round 6: the DRI1 build's pitch list rounds the 640
     * virtual width to 1024 (i810_driver.c 516-520, xf86Mode.c 1366-1372). */
    const unsigned stride = intel_ddx_display_width(ddx);
    CHECK(stride == 1024);
    CHECK(!intel_ddx_fill(ddx, 13, 17, 29, 11, 0x1234));
    for (unsigned y = 17; y < 28; y++) for (unsigned x = 13; x < 42; x++) {
        unsigned off = (y * stride + x) * 2;
        uint32_t phys = (I810_PTE(off / 4096u) & ~4095u) + off % 4096u;
        uint16_t pixel; memcpy(&pixel, m_p2v(NULL, phys), 2);
        CHECK(pixel == 0x1234);
    }
    CHECK(!intel_ddx_copy(ddx, 13, 17, 16, 19, 20, 7));
    CHECK(!intel_ddx_dpms(ddx, 3) && !intel_ddx_dpms(ddx, 0));
    CHECK(!intel_ddx_leave(ddx));
    CHECK(!intel_ddx_destroy(ddx));
    CHECK(!ciuki_agp_i81x_handover_end());
    CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    CHECK(!chip.live && !live_pages && !live_allocs && !pinned_total);
    for (unsigned i = 0; i < 3; i++) CHECK(chip.maps[i] == chip.unmaps[i]);
    CHECK(!munmap(chip.fb, APERTURE));
    CHECK(!munmap(cpu_ram, (size_t)RAM_PAGES * 4096u));
    free(dev_ram); CHECK(!close(ram_fd));
    puts("PASS original i810 DDX + kernel agpgart: one GTT, actual front at zero, shared physical pixels, fill/copy/DPMS/LeaveVT and complete firmware translation restore");
    return 0;
}
#endif
