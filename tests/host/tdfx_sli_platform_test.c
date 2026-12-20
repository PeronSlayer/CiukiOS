/* SPDX-License-Identifier: MIT. Actual owner + platform + FIFO transport
 * over independent VSA register/aperture fixtures, with presenter checks. */
#include "mesa_tdfx_mock.h"
#include "src/kernel/drivers/video/tdfx/tdfx3d.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "third_party/glide3x/ciuki/napalm_pack.h"
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>

static struct chip *dies[4];
static struct tdfx_engine engine;
static struct tdfx3d_experiment experiment;
static struct pci_func pci = {.vendor = 0x121a, .device = 9};
static unsigned held, lent, begins, ends, losses, epoch, stall_chip = 4;
static bool refuse;
static const uint32_t first = 0x200000u, end = 0x1f00000u;
void klog(const char *format, ...) { (void)format; }
const struct pci_func *display_driver_owner(void) { return &pci; }
int fbdev_render3d_enter(uint32_t generation)
{
    if (refuse || generation != 12) return -16;
    assert(!held); held = 1; return 0;
}
void fbdev_render3d_leave(void) { assert(held); held = 0; }
volatile uint8_t *tdfx3d_owner_linear(const void *p, uint32_t generation, uint32_t *start, uint32_t *bytes,
                                    struct tdfx_engine **out)
{
    assert(held);
    if (p != &experiment || generation != 12) return 0;
    *start = first; *bytes = end-first; *out = &engine;
    return dies[0]->vram+first;
}
void tdfx_engine_quarantine(struct tdfx_engine *e, const char *reason)
{
    (void)reason; assert(held && e == &engine); losses++;
    e->quarantined = true; e->cpu_safe = false;
}
bool tdfx_linux_device(uint16_t vendor, uint16_t device) { return vendor == 0x121a && device == 9; }
/* Ordinary kernel stores to the aperture do not call the model's store
 * callback. Discover complete FIFO packets up to the actual NOP trailer
 * when MMIO progress is read, as a hardware FIFO reader does. */
static void discover(struct chip *c)
{
    if (!c->enabled || c->top) return;
    const uint32_t *w = (const uint32_t *)(void *)(c->vram+c->fifo_base*4u);
    unsigned at = 0;
    while (at+4 < CM_TDFX_MAX_WORDS) {
        if (w[at] == 0x20000002u && w[at+1] == 0x100u && w[at+2] == 0x8244u && !w[at+3]) {
            c->top = at+4; return;
        }
        unsigned n = chip_packet(w+at, CM_TDFX_MAX_WORDS-at); assert(n); at += n;
    }
    assert(!"missing FIFO completion trailer");
}
static int board_read(void *ctx, unsigned chip, unsigned r, uint32_t *value)
{
    (void)ctx; assert(held && chip < engine.dies);
    chip_model = dies[chip]; discover(chip_model);
    if (chip == stall_chip && chip_model->enabled) chip_model->stall = 1;
    *value = chip_read(0, r); return 0;
}
static int board_write(void *ctx, unsigned chip, unsigned r, uint32_t value)
{
    (void)ctx; assert(held && chip < engine.dies);
    chip_model = dies[chip]; chip_write(0, r, value); return 0;
}
static uint32_t rd(void *ctx, uint32_t r) { uint32_t v; (void)ctx; assert(!board_read(0, 0, r, &v)); return v; }
static void wr(void *ctx, uint32_t r, uint32_t v) { (void)ctx; assert(!board_write(0, 0, r, v)); }
static uint64_t tm(void *ctx) { (void)ctx; return ++dies[0]->now*100; }
static void barrier(void *ctx) { (void)ctx; assert(held); }
static int release_fifo(struct tdfx_engine *e) { assert(held && e == &engine && !lent); lent = 1; return 0; }
static int reclaim_fifo(struct tdfx_engine *e) { assert(held && e == &engine && lent); lent = 0; return 0; }
static int begin(struct tdfx_engine *e) { assert(held && lent && e == &engine); begins++; return 0; }
static int idle(struct tdfx_engine *e)
{
    assert(held && e == &engine);
    for (unsigned chip = 0; chip < e->dies; chip++) if (dies[chip]->enabled || dies[chip]->stall) return -5;
    return 0;
}
static int finish(struct tdfx_engine *e) { assert(!idle(e)); ends++; return 0; }
static const struct tdfx_napalm_io board = {.read = board_read, .write = board_write};
static int control(void *client, const uint32_t *words, unsigned n)
{
    struct { uint32_t words, flags, data[32]; } p = {.words = n};
    assert(n <= 32); memcpy(p.data, words, n*4);
    struct ciuki_w32_render3d_args a = {.resource = CM_TDFX_SUBMIT};
    return tdfx_mesa_drm_driver.control(client, &a, &p, 8+n*4);
}
static void test(unsigned chips, unsigned bits, unsigned samples)
{
    const unsigned width = 129, height = 65, cpp = bits/8;
    for (unsigned chip = 0; chip < chips; chip++) dies[chip] = chip_new();
    engine = (struct tdfx_engine){.active = true, .cpu_safe = true, .dies = chips, .reset_epoch = ++epoch,
        .fb = {.generation = 12, .pitch = width*cpp}, .io = {.read = rd, .write = wr, .now = tm, .drain = barrier},
        .fifo_release = release_fifo, .fifo_reclaim = reclaim_fifo, .board_io = &board,
        .sli_begin = begin, .sli_end = finish, .sli_idle = idle, .sli_masks = tdfx_port_napalm_masks,
        .sli_gather = tdfx_port_napalm_gather, .sli_pack = tdfx_port_napalm_pack,
        .aa_plan = tdfx_port_napalm_aa_plan, .aa_gather = tdfx_port_napalm_gather_samples};
    for (unsigned chip = 1; chip < chips; chip++) engine.die_vram[chip] = dies[chip]->vram;
    experiment.generation = 12; experiment.claimed = true; lent = losses = 0; stall_chip = 4;
    const struct render3d_backend backend = {.drm = &tdfx_mesa_drm_driver};
    struct render3d_service srv = {.host = {.alloc = allocate, .free = deallocate}, .backend = &backend, .device = &experiment,
        .generation = 12, .heap_first = first, .heap_end = end, .admission = true};
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_OPEN, .width = width, .height = height,
        .format = bits, .levels = bits == 32 ? 24 : 16};
    struct ciuki_drm_info info; void *client;
    assert(!tdfx_mesa_drm_driver.open(&srv, &a, &info, &client));
    if (samples > 1) {
        struct cm_tdfx_aa aa = {.version = 1, .samples = samples};
        struct ciuki_w32_render3d_args set = {.resource = CM_TDFX_CONFIGURE_AA};
        assert(!tdfx_mesa_drm_driver.control(client,&set,&aa,sizeof aa));
    }
    uint32_t words[] = {1u | (0x44u << 3) | (1u << 16), 1u | (1u << 9) | (1u << 17),
        1u | (0x52u << 3) | (1u << 16), 0xff336699u, 1u | (0x49u << 3) | (1u << 16), 0};
    refuse = true;
    assert(control(client, words, 6) == -16 && !begins && !held && !losses);
    refuse = false;
    assert(!control(client, words, 6) && !held && !lent && begins == ends);
    for (unsigned chip = 0; chip < chips; chip++) {
        assert(dies[chip]->filled_pixels);
        chip_assert_restored(dies[chip]);
    }
    uint8_t *image = malloc(width*height*cpp); assert(image);
    for (unsigned y = 0; y < height; y++) for (unsigned x = 0; x < width; x++) {
        uint32_t v = bits == 32 ? 0xff000000u | (x << 16) | y : (x << 8) | y;
        memcpy(image+(y*width+x)*cpp, &v, cpp);
    }
    assert(!tdfx_mesa_drm_driver.transfer(client, CIUKI_DRM_BACK, 0, image, width*height*cpp, true));
    struct fb_device fb = {.generation = 12, .width = width, .height = height, .pitch = width*cpp,
        .size = width*height*cpp, .mapped = dies[0]->vram, .bpp = bits, .green_size = 6};
    struct render3d_window w = {.count = 1, .box = {{0, 0, width, height}}};
    assert(!tdfx_mesa_drm_driver.present_window(client, &fb, CIUKI_DRM_BACK, &w));
    assert(!memcmp(fb.mapped, image, fb.size) && !held && !lent);
    stall_chip = chips-1;
    assert(control(client, words, 6) == -110 && losses == 1 && !held && lent && !engine.cpu_safe);
    for (unsigned chip = 0; chip < chips; chip++) assert(dies[chip]->enabled);
    assert(control(client, words, 6) == -13 && losses == 1);
    assert(!tdfx_mesa_drm_driver.close(client));
    free(image);
    for (unsigned chip = 0; chip < chips; chip++) chip_free(dies[chip]);
    begins = ends = 0;
}
int main(void)
{
    for (unsigned chips = 2; chips <= 4; chips += 2) for (unsigned bits = 16; bits <= 32; bits += 16) test(chips, bits, 1);
    for (unsigned chips=1;chips<=4;chips*=2) for (unsigned samples=2;samples<=chips*2;samples*=2)
        for (unsigned bits=16;bits<=32;bits+=16) test(chips,bits,samples);
    puts("SLI production platform: presenter/FIFO authority, independent apertures, actual per-die fills, original resolve, "
         "refused entry, retained slave fault and closed admission PASS");
    return 0;
}
