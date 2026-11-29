/* Real upstream restoration on the independent register model. No DMA or
 * physical-idle claim: the separate owner fixture tests that requirement.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include "xddx.h"
#include "s3v.h"
#include "s3virge_ddx_model.h"

int main(void)
{
    struct chip c;
    chip_init(&c, 0x5631, 4u << 20, 0);
    c.tracing = true;
    struct xddx_services sv = chip_services_template;
    sv.ctx = &c;
    struct xddx_pci pci = {.vendor=0x5333, .device=0x5631, .bar0=CHIP_BAR0, .primary=true};
    struct xddx *p = NULL;
    assert(s3v_port_restore2d(NULL) == -22);
    assert(!s3v_port_open(&pci, &sv, NULL, 0, &p));
    assert(s3v_port_restore2d(p) == -22 && !c.events);
    const struct xddx_layout layout = {16, 16, 800};
    const struct xddx_mode mode = {800, 600, 60};
    assert(!s3v_port_enter(p, &layout, &mode));
    struct xddx_screen *screen = p->current;
    S3VPtr s = S3VPTR(screen->scrn);
    unsigned before = c.events;
    p->pci.device = 0x8904;
    assert(s3v_port_restore2d(p) == -95 && c.events == before);
    p->pci.device = 0x5631;
    xddx_current = NULL;
    assert(s3v_port_restore2d(p) == -22 && c.events == before);
    xddx_current = p;
    XAAInfoRecPtr xaa = screen->xaa;
    screen->xaa = NULL;
    assert(s3v_port_restore2d(p) == -95 && c.events == before);
    screen->xaa = xaa;
    p->fault = "engine_timeout";
    assert(s3v_port_restore2d(p) == -5 && c.events == before);
    p->fault = NULL;
    p->engine_timeouts = 1;
    assert(s3v_port_restore2d(p) == -5 && c.events == before);
    p->engine_timeouts = 0;

    /* DRI may change these registers while the 2D row-base cache still
     * remembers a prior tall blit. The reset must make BOTH agree. */
    s->SrcBaseY = s->DestBaseY = 2048;
    c.mmio[0xa4d4/4] = c.mmio[0xa4d8/4] = 0x200000;
    c.mmio[0xa4e4/4] = 0xdeadbeef;
    c.mmio[0xa4dc/4] = c.mmio[0xa4e0/4] = 0;
    assert(!s3v_port_restore2d(p));
    assert(!s->SrcBaseY && !s->DestBaseY);
    assert(!c.mmio[0xa4d4/4] && !c.mmio[0xa4d8/4]);
    assert(c.mmio[0xa4e4/4] == (1600u << 16 | 1600u));
    assert(c.mmio[0xa4dc/4] == (unsigned)s->Width);
    assert(c.mmio[0xa4e0/4] == (unsigned)s->ScissB);
    assert(!s3v_port_restore2d(p)); /* idempotent retry */
    assert(!s3v_port_fill(p, 3, 5, 9, 7, 0x1234));
    uint16_t pixel;
    memcpy(&pixel, c.vram + 5u * 1600 + 3u * 2, sizeof(pixel));
    assert(pixel == 0x1234);
    assert(!s3v_port_leave(p));
    before = c.events;
    assert(s3v_port_restore2d(p) == -22 && c.events == before);
    assert(!s3v_port_enter(p, &layout, &mode));
    c.hang_engine = true;
    uint64_t began = c.now_us;
    assert(s3v_port_restore2d(p) == -5 && p->fault && p->engine_timeouts);
    assert(c.now_us - began < 30000000u); /* original waits remain bounded */
    before = c.events;
    assert(s3v_port_restore2d(p) == -5 && c.events == before); /* fault stays latched */
    c.hang_engine = false;
    s3v_port_destroy(p);
    assert(!c.live_allocs && !c.bad_access && !c.bad_map && !c.out_of_bounds);
    for (unsigned i = 0; i < 3; ++i) assert(c.maps[i] == c.unmaps[i]);
    chip_free_all(&c);
    puts("ViRGE original 2D restore: exact screen, bases/cache/stride/clip, pixel hand-back, retry/refusal PASS");
    return 0;
}
