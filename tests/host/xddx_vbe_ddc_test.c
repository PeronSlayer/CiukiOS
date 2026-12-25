/* Actual pinned native VBE/DDC/parser path through a fake firmware broker.
 * Firmware protocol and failure evidence only. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "vbe.h"
#include "xddx_modes.h"
#include "intel_ddx_model.h"
static struct model chip;
static uint8_t low[4096], edid[128], installed[128];
static unsigned pages, calls, fail_call, notices;
static bool bad_address, refuse, no_page;
static uint16_t vbe_version;
static void checksum(void)
{
    unsigned sum = 0;
    for (unsigned i = 0; i < 127; i++) sum += edid[i];
    edid[127] = (uint8_t)-sum;
}
static void reset(void)
{
    init(&chip); memset(low, 0, sizeof(low)); memset(edid, 0, sizeof(edid));
    memset(installed, 0, sizeof(installed)); pages = calls = fail_call = notices = 0;
    bad_address = refuse = no_page = false; vbe_version = 0x200;
    memset(edid + 1, 255, 6); edid[18] = 1; edid[19] = 3;
    edid[21] = 32; edid[22] = 24; edid[23] = 120;
    edid[35] = 0x20; /* established 640x480@60, alongside any optional DTD */
    memset(edid + 38, 1, 16); /* unused standard timing entries */
    checksum();
}
static void *real_alloc(void *ctx, unsigned n, uint32_t *linear)
{
    (void)ctx; assert(!pages && n == 1); if (no_page) return NULL; pages = n;
    *linear = bad_address ? 0xffff0 : 0x80000; memset(low, 0, sizeof(low)); return low;
}
static void real_free(void *ctx, void *base, unsigned n)
{ (void)ctx; assert(base == low && n == pages); pages = 0; }
static const void *real_view(void *ctx, uint32_t linear)
{ (void)ctx; (void)linear; return "fixture"; }
static int interrupt(void *ctx, struct xddx_regs *r)
{
    (void)ctx; calls++;
    if (calls == fail_call) return -5;
    assert(r->num == 0x10);
    if (r->ax == 0x4f00) {
        assert((uint32_t)r->es * 16 + r->di == 0x80000 && pages == 1);
        assert(!memcmp(low, "VBE2", 4)); memcpy(low, "VESA", 4);
        low[4] = (uint8_t)vbe_version; low[5] = (uint8_t)(vbe_version >> 8); low[18] = 0; low[19] = 1; r->dx = 0xbeef; /* unused by DDC capabilities */
    } else {
        assert(r->ax == 0x4f15 && !r->cx);
        if (!r->bx) r->bx = 2;
        else { assert(r->bx == 1 && !r->dx && (uint32_t)r->es * 16 + r->di == 0x80000); memcpy(low, edid, 128); }
    }
    r->ax = 0x004f; return 0;
}
static int monitor(void *ctx, const uint8_t base[128])
{ (void)ctx; notices++; if (refuse) return -22; memcpy(installed, base, 128); return 0; }
static bool allowed(void *ctx, unsigned w, unsigned h)
{ (void)ctx; return w <= 640 && h <= 480; }
static bool timing(void *ctx, uint32_t clock, unsigned ht, unsigned vt)
{ (void)ctx; return clock == 25175000 && ht == 800 && vt == 525; }
static struct xddx_services ddc_services(void)
{
    struct xddx_services sv = services(&chip);
    sv.int10 = interrupt; sv.real_alloc = real_alloc; sv.real_free = real_free; sv.real_view = real_view;
    sv.monitor_edid = monitor; sv.mode_allowed = allowed; sv.timing_allowed = timing;
    return sv;
}
static struct xddx *open_port(struct xddx_services *sv, const struct xddx_option *options, unsigned n)
{
    struct xddx_pci pci = {.vendor=0x8086, .device=0x7121, .bar0=FB_PHYS, .primary=true};
    pci.bar[0]=FB_PHYS; pci.bar_bytes[0]=APERTURE; pci.bar[1]=REG_PHYS; pci.bar_bytes[1]=REGS;
    struct xddx *p = NULL;
    assert(intel_ddx_open(&pci, sv, options, n, &p) == 0); return p;
}
static int enter(struct xddx *p)
{
    const struct xddx_layout layout = {16,16,640}; const struct xddx_mode mode = {640,480,60};
    return intel_ddx_enter(p, &layout, &mode);
}
static void finish(struct xddx *p)
{ assert(intel_ddx_destroy(p) == 0); assert(!pages); fini(&chip); }
static void protocol(void)
{
    reset(); struct xddx_services sv = ddc_services(); struct xddx *p = open_port(&sv, NULL, 0);
    assert(enter(p) == 0 && calls == 3 && notices == 1 && !pages);
    xf86MonPtr m = p->current->monitor.DDC;
    assert(m && m->ver.version == 1 && m->features.hsize == 32 && m->features.vsize == 24);
    assert(p->current->monitor.widthmm == 320 && !memcmp(installed, edid, 128));
    assert(intel_ddx_leave(p) == 0 && enter(p) == 0 && calls == 3); /* PreInit once per layout */
    assert(intel_ddx_enter(p, &(struct xddx_layout){16,16,832}, &(struct xddx_mode){800,600,60}) == -22);
    finish(p);
    reset(); sv = ddc_services(); edid[21] = 16; edid[22] = 9;
    /* A real 16:9 DTD with 480x270 mm physical size exercises the upstream
     * aspect-ratio quirk and its binary32 arithmetic. */
    const uint8_t dtd[18] = {2,58,128,24,113,56,45,64,88,44,69,0,224,14,17,0,0,30};
    memcpy(edid + 54, dtd, sizeof(dtd)); checksum();
    p = open_port(&sv, NULL, 0); assert(enter(p) == 0);
    assert(p->current->monitor.widthmm == 480 && p->current->monitor.heightmm == 270);
    finish(p);
    for (unsigned i = 0; i < 10; i++) {
        reset(); sv = ddc_services();
        if (i == 0) edid[0] = 1;
        if (i == 1) edid[127]++;
        if (i == 2) { edid[18] = 2; checksum(); }
        if (i == 3) refuse = true;
        if (i >= 4 && i <= 6) fail_call = i - 3;
        if (i == 7) bad_address = true;
        if (i == 8) no_page = true;
        if (i == 9) vbe_version = 0x102;
        p = open_port(&sv, NULL, 0);
        assert(enter(p) == 0); /* optional DDC failure never destroys CRT support */
        assert(!p->current->monitor.DDC && !pages);
        assert(notices == (i == 3 ? 1u : 0u));
        if (fail_call) assert(calls == fail_call); /* failed transport stops this probe */
        finish(p);
    }
    for (unsigned i = 0; i < 6; i++) {
        reset(); sv = ddc_services(); struct xddx_option option = {i == 0 ? "NoDDC" : "NoVBE", "true"};
        if (i == 2) sv.int10 = NULL;
        if (i == 3) sv.real_alloc = NULL;
        if (i == 4) sv.real_free = NULL;
        if (i == 5) sv.real_view = NULL;
        p = open_port(&sv, &option, 1); assert(enter(p) == 0 && !notices && !pages);
        assert(calls == (i == 1 ? 1u : 0u)); finish(p);
    }
}
static void allocation_failures(void)
{
    unsigned count = 0;
    for (unsigned ordinal = 0; ordinal <= count; ordinal++) {
        reset(); chip.fail_alloc = (int)ordinal; struct xddx_services sv = ddc_services();
        struct xddx_pci pci = {.vendor=0x8086,.device=0x7121,.bar0=FB_PHYS,.primary=true};
        pci.bar[0]=FB_PHYS; pci.bar_bytes[0]=APERTURE; pci.bar[1]=REG_PHYS; pci.bar_bytes[1]=REGS;
        struct xddx *p = NULL; int e = intel_ddx_open(&pci,&sv,NULL,0,&p);
        if (!e) e = enter(p);
        if (!ordinal) { assert(!e); count = chip.allocations; }
        chip.fail_alloc = 0;
        if (p) assert(intel_ddx_destroy(p) == 0);
        assert(!pages); fini(&chip);
    }
    assert(count > 20);
    fprintf(stderr, "DDC allocation ordinals swept: %u\n", count);
}
static void detailed(unsigned offset, unsigned width, unsigned height,
                     unsigned clock, unsigned hb, unsigned vb)
{
    uint8_t *d = edid + offset;
    memset(d, 0, 18);
    clock /= 10; d[0] = (uint8_t)clock; d[1] = (uint8_t)(clock >> 8);
    d[2] = (uint8_t)width; d[3] = (uint8_t)hb;
    d[4] = (uint8_t)((width >> 8) << 4 | (hb >> 8));
    d[5] = (uint8_t)height; d[6] = (uint8_t)vb;
    d[7] = (uint8_t)((height >> 8) << 4 | (vb >> 8));
    d[8] = 24; d[9] = 80; d[10] = 0x35; d[17] = 0x1e;
}
static void catalogue_fixture(unsigned kind, struct xddx_layout *l, struct xddx_mode *m)
{
    reset(); *l = (struct xddx_layout){16,16,896}; *m = (struct xddx_mode){848,480,60};
    detailed(54, 848, 480, 33750, 240, 37); edid[24] = 2;
    if (kind == 1 || kind == 2) {
        memset(edid + 54, 0, 18); edid[38] = 89; edid[39] = 0x40; /* 960x720@60 */
        l->pitch_pixels = 960; m->width = 960; m->height = 720;
        if (kind == 2) { edid[19] = 4; edid[24] = 1; } /* prefer CVT over GTF */
    }
    if (kind == 3) {
        memset(edid + 54, 0, 18); edid[38] = 129; edid[39] = 0; /* DMT 1280x800@60 */
        l->pitch_pixels = 1280; m->width = 1280; m->height = 800;
    }
    if (kind == 4) {
        memset(edid + 54, 0, 18); edid[38] = 140; edid[39] = 0xc0; /* HDTV 1368x769 ->1366x768 */
        l->pitch_pixels = 1408; m->width = 1366; m->height = 768;
    }
    if (kind == 5) detailed(72, 848, 480, 33750, 240, 37); /* duplicate is pruned */
    if (kind == 6) edid[57] = 20; /* hsync ends outside the blanking interval */
    if (kind == 7) {
        detailed(54, 640, 480, 25200, 160, 45);
        l->pitch_pixels = 640; m->width = 640; /* prefer DTD over default 25175 */
    }
    if (kind >= 8 && kind <= 11) {
        uint8_t *r = edid + 72; r[3] = 0xfd; r[5] = 50; r[6] = 75;
        r[7] = 30; r[8] = 90; r[9] = 20;
        if (kind == 8) r[9] = 3; /* parser raises rounded max to fit its DTD */
        if (kind == 9) r[5] = 70; /* 60Hz refused */
        if (kind == 10) r[7] = 40; /* 31kHz refused */
        if (kind == 11) {
            memset(edid + 54, 0, 18); edid[38] = 89; edid[39] = 0x40;
            l->pitch_pixels = 960; m->width = 960; m->height = 720; r[9] = 3;
        }
    }
    if (kind >= 12) {
        memset(edid + 54, 0, 72); /* place descriptor in last base-block slot */
        uint8_t *d = edid + 108;
        if (kind == 12) {
            d[3] = 0xfa; memset(d + 5, 1, 12);
            d[15] = 89; d[16] = 0x40; /* sixth standard timing, 960x720@60 */
            l->pitch_pixels = 960; m->width = 960; m->height = 720;
        }
        if (kind == 13 || kind == 17) {
            d[3] = 0xf8; d[5] = 1;
            d[9] = 0x67; d[10] = kind == 13 ? 0x10 : 0x14; d[11] = 0x28;
            /* Second CVT code after an unused entry: high height bits plus
             * both 4:3 and 16:9 aspect encodings. */
            l->pitch_pixels = kind == 13 ? 960 : 1280;
            m->width = l->pitch_pixels; m->height = 720;
        }
        if (kind == 14) {
            d[3] = 0xf7; d[5] = 0x0a; d[6] = 1; /* established-III bit zero */
            l->pitch_pixels = 1152; m->width = 1152; m->height = 864; m->refresh = 75;
        }
        if (kind == 15 || kind == 16) {
            d[3] = 0xf7; d[5] = 0x0a;
            if (kind == 15) d[11] = 0x0f; /* reserved tail bits must not index beyond DMT */
            else memset(d + 6, 255, 6);
            l->pitch_pixels = 640; m->width = 640;
        }
    }
    checksum();
}
static void catalogue(void)
{
    for (unsigned kind = 0; kind < 18; kind++) {
        struct xddx_layout l; struct xddx_mode mode;
        catalogue_fixture(kind, &l, &mode);
        struct xddx_services sv = ddc_services(); sv.mode_allowed = NULL; sv.timing_allowed = NULL;
        struct xddx *p = open_port(&sv, NULL, 0);
        int e = intel_ddx_enter(p, &l, &mode);
        if (kind == 6 || (kind >= 9 && kind <= 11)) {
            if (e >= 0 || chip.writes) fprintf(stderr, "catalogue refusal %u: error %d writes %u maxclock %d ranges %d %d\n", kind, e, chip.writes,
                p->current ? p->current->monitor.maxPixClock : -1,
                p->current ? p->current->monitor.nHsync : -1, p->current ? p->current->monitor.nVrefresh : -1);
            assert(e < 0 && !chip.writes); finish(p); continue;
        }
        if (e) fprintf(stderr, "catalogue %u enter: %d\n", kind, e);
        assert(!e);
        DisplayModePtr used = p->current->scrn->currentMode;
        if (!(used->type & M_T_DRIVER)) fprintf(stderr, "catalogue %u used default type %x\n", kind, used->type);
        assert(used->type & M_T_DRIVER);
        assert(used->HDisplay == (int)mode.width && used->VDisplay == (int)mode.height);
        if (kind == 0 || kind == 5) {
            assert(used->Clock == 33750 && used->HTotal == 1088 && used->VTotal == 517);
            assert(used->type & M_T_PREFERRED);
        }
        if (kind == 7) assert(used->Clock == 25200);
        if (kind == 8) assert(p->current->monitor.maxPixClock == 34000);
        if (kind == 5) {
            DisplayModePtr modes = xf86DDCGetModes(0, p->current->monitor.DDC);
            unsigned found = 0;
            for (DisplayModePtr d = modes; d; d = d->next) if (d->HDisplay == 848) found++;
            assert(found == 1);
        }
        /* Actual PLL/CRTC programming and engine remain usable at these
         * non-default sizes, including a leave/enter firmware cycle. */
        assert(intel_ddx_fill(p, (int)mode.width - 1, (int)mode.height - 1, 1, 1, 0x1234) == 0);
        /* fx-intelops round 6 (R5-3): with HAVE_DRI1 the DDX's pitch is the
         * first member of i810_pitches holding the virtual width (xf86Mode.c
         * 1366-1372), which may exceed the layout's. */
        const unsigned stride = intel_ddx_display_width(p);
        assert(stride >= l.pitch_pixels);
        assert(rd(chip.fb + ((mode.height - 1) * stride + mode.width - 1) * 2, 2) == 0x1234);
        assert(intel_ddx_leave(p) == 0 && intel_ddx_enter(p, &l, &mode) == 0);
        finish(p);
    }
}
static void catalogue_allocations(void)
{
    const unsigned kinds[] = {0, 1, 2, 3, 4, 12, 13, 14, 17};
    for (unsigned k = 0; k < sizeof(kinds)/sizeof(*kinds); k++) {
        unsigned kind = kinds[k];
        unsigned count = 0;
        for (unsigned ordinal = 0; ordinal <= count; ordinal++) {
            struct xddx_layout l; struct xddx_mode mode;
            catalogue_fixture(kind, &l, &mode); chip.fail_alloc = (int)ordinal;
            struct xddx_services sv = ddc_services(); sv.mode_allowed = NULL; sv.timing_allowed = NULL;
            struct xddx *p = NULL;
            struct xddx_pci pci = {.vendor=0x8086,.device=0x7121,.bar0=FB_PHYS,.primary=true};
            pci.bar[0]=FB_PHYS; pci.bar_bytes[0]=APERTURE; pci.bar[1]=REG_PHYS; pci.bar_bytes[1]=REGS;
            int e = intel_ddx_open(&pci, &sv, NULL, 0, &p);
            if (!e) e = intel_ddx_enter(p, &l, &mode);
            if (!ordinal) { assert(!e); count = chip.allocations; }
            chip.fail_alloc = 0;
            if (p) assert(intel_ddx_destroy(p) == 0);
            assert(!pages); fini(&chip);
        }
        fprintf(stderr, "EDID catalogue %u allocation ordinals swept: %u\n", kind, count);
    }
}
int main(void)
{
    protocol(); catalogue(); allocation_failures(); catalogue_allocations();
    puts("xddx native VBE/DDC, full base catalogue, parser, policy and OOM PASS"); return 0;
}
