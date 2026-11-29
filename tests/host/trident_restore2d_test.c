/* Real upstream restoration on the independent register model. No DMA or
 * physical-idle claim: the separate owner fixture tests that requirement.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#define HAVE_XAA_H 1 /* exact native driver's conditional private layout */
#include "xddx.h"
#include "trident.h"
#include "trident_ddx_model.h"

int main(void)
{
    static const unsigned devices[] = {0x8500, 0x9910};
    assert(trident_port_restore2d(NULL) == -22);
    for (unsigned index = 0; index < 2; ++index) {
        struct chip c;
        chip_init(&c, devices[index]);
        struct xddx_services sv = chip_services(&c);
        struct xddx_pci pci = {.vendor=0x1023, .device=devices[index], .bar0=CHIP_BAR0,
            .primary=true, .bar={CHIP_BAR0,CHIP_BAR1}, .bar_bytes={c.vram_bytes,0x20000}};
        struct xddx *p = NULL;
        assert(!trident_port_open(&pci, &sv, NULL, 0, &p));
        assert(trident_port_restore2d(p) == -22 && !c.writes);
        const struct xddx_layout layout = {16, 16, 1024};
        const struct xddx_mode mode = {800, 600, 60};
        assert(!trident_port_enter(p, &layout, &mode));
        struct xddx_screen *screen = p->current;
        TRIDENTPtr t = TRIDENTPTR(screen->scrn);
        unsigned before = c.writes;
        p->pci.device = 0x9880;
        assert(trident_port_restore2d(p) == -95 && c.writes == before);
        p->pci.device = devices[index];
        xddx_current = NULL;
        assert(trident_port_restore2d(p) == -22 && c.writes == before);
        xddx_current = p;
        void (*initialize)(ScrnInfoPtr) = t->InitializeAccelerator;
        t->InitializeAccelerator = NULL;
        assert(trident_port_restore2d(p) == -95 && c.writes == before);
        t->InitializeAccelerator = initialize;
        p->fault = "engine_timeout";
        assert(trident_port_restore2d(p) == -5 && c.writes == before);
        p->fault = NULL;
        p->engine_timeouts = 1;
        assert(trident_port_restore2d(p) == -5 && c.writes == before);
        p->engine_timeouts = 0;
        t->Clipping = TRUE;
        c.mmio[0x21b8/4] = c.mmio[0x2150/4] = 0xdeadbeef;
        assert(!trident_port_restore2d(p) && !t->Clipping);
        if (devices[index] == 0x8500) {
            assert(c.mmio[0x21b8/4] == ((1u << 29) | (128u << 20)));
            assert(c.mmio[0x21c8/4] == (128u << 20));
        } else {
            assert(c.mmio[0x2150/4] == (1024u << 19));
            assert(c.mmio[0x2154/4] == (1024u << 19));
        }
        assert(!trident_port_restore2d(p));
        assert(!trident_port_fill(p, 3, 5, 9, 7, 0x1234));
        assert(pixel_read(&c, 3, 5, 2048, 2) == 0x1234);
        assert(!trident_port_leave(p));
        before = c.writes;
        assert(trident_port_restore2d(p) == -22 && c.writes == before);
        trident_port_destroy(p);
        assert(!c.live_allocs && !c.bad_access && !c.bad_map);
        for (unsigned i = 0; i < 3; ++i) assert(c.maps[i] == c.unmaps[i]);
        chip_free_all(&c);
    }
    puts("Trident original 2D restore: exact screen, i1/XP initializer, clip cache, pixel hand-back, retry/refusal PASS");
    return 0;
}
