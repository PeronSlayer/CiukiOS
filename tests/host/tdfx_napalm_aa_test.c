/* Original Glide FSAA selection and register capture, with independent
 * topology and 3.4-field arithmetic. Host evidence only. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../third_party/glide3x/ciuki/napalm.h"

static unsigned calls;
static uint32_t jitter(void *ctx, const char *name, uint32_t value)
{
    (void)value;
    assert(strstr(name, "FX_GLIDE_AA"));
    calls++;
    return *(const uint32_t *)ctx;
}
static uint32_t control(unsigned px, unsigned py, unsigned sx, unsigned sy, bool secondary)
{
    return px | (py << 7) | (sx << 14) | (sy << 21) | (secondary ? 1u << 28 : 0);
}
struct memory {
    unsigned width, height, cpp, format, reads, fail_at;
};
static uint32_t pixel(unsigned chip, unsigned sample, unsigned x, unsigned y)
{
    return (0x80u+chip+sample) << 24 | ((x+chip*23u+sample*17u)&255u) << 16 |
        ((y+chip*11u+sample*31u)&255u) << 8 | ((x+y+chip*37u+sample*13u)&255u);
}
static int read_sample(void *ctx, unsigned chip, unsigned sample, uint32_t offset, unsigned bytes, uint32_t *v)
{
    struct memory *m = ctx;
    if (++m->reads == m->fail_at) return -5;
    assert(chip < 4 && sample < 2 && bytes == m->cpp && !(offset%bytes));
    unsigned x = offset/bytes%m->width, y = offset/(bytes*m->width);
    assert(y < m->height);
    uint32_t p = pixel(chip,sample,x,y);
    *v = bytes == 4 ? p : m->format == TDFX_NAPALM_565 ?
        ((p >> 8)&0xf800u) | ((p >> 5)&0x7e0u) | ((p >> 3)&31u) :
        ((p >> 9)&0x7c00u) | ((p >> 6)&0x3e0u) | ((p >> 3)&31u);
    return 0;
}
static void gather(void)
{
    static uint16_t result[53u*83u*4u];
    unsigned cases = 0;
    for (unsigned chips=1; chips<=4; chips*=2) for (unsigned samples=1; samples<=chips*2; samples*=2)
        for (unsigned format=0; format<3; format++) for (unsigned band=0; band<=4; band+=4)
        for (unsigned reverse=0; reverse<2; reverse++)
        for (unsigned old=0; old<(chips >= 2 && samples == 2 ? 2u : 1u); old++) {
        struct memory m = {53,83,format == 2 ? 4u : 2u,format,0,0};
        struct tdfx_napalm_sample_gather g = {.aa = {.chips=chips,.samples=samples,.band_log2=band,
            .fbz_mode=reverse ? 1u << 17 : 0, .force_old=old}, .ctx=&m, .read=read_sample, .format=format,
            .width=m.width,.height=m.height,.x=3,.y=5,.read_width=41,.read_height=71};
        unsigned per = old || samples > chips ? 2 : 1, groups = chips*per/samples;
        unsigned shift=99;
        memset(result,0xcd,sizeof result);
        assert(!tdfx_port_napalm_gather_samples(&g,result,sizeof result,&shift));
        assert((1u << shift) == samples && m.reads == 41u*71u*samples*(format == 2 ? 4u : 3u));
        unsigned at=0, lines=1u << band;
        for (unsigned y=g.y; y<g.y+g.read_height; y++) for (unsigned x=g.x; x<g.x+g.read_width; x++) {
            unsigned expected[4] = {0};
            for (unsigned chip=0; chip<chips; chip++) {
                unsigned group = chip/(chips/groups);
                if (reverse) group = groups-1-group;
                if (y% (groups*lines)/lines != group) continue;
                for (unsigned sample=0; sample<per; sample++) {
                    uint32_t p = pixel(chip,sample,x,y/(groups*lines)*lines+y%lines);
                    for (unsigned k=0; k<4; k++) {
                        unsigned value = (p >> (k*8))&255u;
                        if (format<2) value = k == 3 ? 0 : value & ((format == 0 && k == 1) ? 252u : 248u);
                        expected[k] += value;
                    }
                }
            }
            for (unsigned k=0; k<4; k++) assert(result[at++] == expected[k]);
        }
        for (; at<sizeof result/sizeof result[0]; at++) assert(result[at] == 0xcdcdu);
        m.reads=0; g.aa.chips=3; shift=99;
        assert(tdfx_port_napalm_gather_samples(&g,result,sizeof result,&shift) == -22 && !m.reads && shift == 99);
        g.aa.chips=chips; g.read_width=g.width;
        assert(tdfx_port_napalm_gather_samples(&g,result,sizeof result,&shift) == -22 && !m.reads);
        g.read_width=41; m.fail_at=17;
        assert(tdfx_port_napalm_gather_samples(&g,result,sizeof result,&shift) == -5 && m.reads == 17 && shift == 99);
        cases++;
    }
    /* Unsupported sample topology makes no callback. */
    struct memory m = {53,83,4,2,0,0};
    struct tdfx_napalm_sample_gather g = {.aa={.chips=2,.samples=8,.force_old=true},
        .ctx=&m,.read=read_sample,.format=TDFX_NAPALM_8888,.width=53,.height=83,.read_width=53,.read_height=83};
    unsigned shift=99;
    assert(tdfx_port_napalm_gather_samples(&g,result,sizeof result,&shift) == -22 && !m.reads && shift == 99);
    printf("PASS original FSAA independent-aperture gather: %u exact format/topology/band/origin cases, read faults\n", cases);
}
static void check(unsigned chips, unsigned samples, bool old, unsigned groups, unsigned per, unsigned index)
{
    struct tdfx_napalm_aa_request r = {.chips = chips, .samples = samples, .force_old = old};
    struct tdfx_napalm_aa_plan p;
    assert(!tdfx_port_napalm_aa_plan(&r, &p));
    assert(p.sli_count == groups && p.samples_per_chip == per && p.sample_offset_index == index);
    assert(p.secondary == (per == 2));
    for (unsigned chip = 0; chip < chips; chip++) {
        assert(!!(p.aa[chip] & (1u << 28)) == (samples > 1 && per == 2));
        assert(!(p.aa[chip] & (1u << 30)));
        assert(!!p.sli[chip] == (groups > 1));
        if (groups > 1) {
            unsigned mask_groups = groups;
            unsigned divisor = chips/mask_groups;
            unsigned log2 = mask_groups == 4 ? 2 : 1;
            assert(p.sli[chip] == (mask_groups-1) + ((chip/divisor) << 8) + (log2 << 24) + (1u << 26));
        }
    }
    for (unsigned i = chips; i < 4; i++) assert(!p.aa[i] && !p.sli[i]);
    /* Explicit FX_GLIDE_AA_SAMPLE retains the original index (no +3).
     * The same source block includes every four-chip table remapping. */
    r.legacy_offsets = true;
    assert(!tdfx_port_napalm_aa_plan(&r, &p));
    assert(p.sample_offset_index == (index ? index-3 : 0));
}
int main(void)
{
    check(1,1,0,1,1,0); check(1,2,0,1,2,4);
    check(2,1,0,2,1,0); check(2,2,0,1,1,5); check(2,2,1,2,2,4); check(2,4,0,1,2,6);
    check(4,1,0,4,1,0); check(4,2,0,2,1,10); check(4,2,1,4,2,4);
    check(4,4,0,1,1,11); check(4,8,0,1,2,12);
    struct tdfx_napalm_aa_request r = {.chips = 2, .samples = 2};
    struct tdfx_napalm_aa_plan p;
    assert(!tdfx_port_napalm_aa_plan(&r, &p));
    assert(p.aa[0] == control(4,4,4,4,0));
    assert(p.aa[1] == control(12,12,12,12,0));
    r.samples = 4;
    assert(!tdfx_port_napalm_aa_plan(&r, &p));
    assert(p.aa[0] == control(6,2,2,10,1));
    assert(p.aa[1] == control(10,14,14,6,1));
    r.chips = 4; r.samples = 2; r.force_old = true;
    assert(!tdfx_port_napalm_aa_plan(&r, &p));
    for (unsigned i = 0; i < 4; i++) assert(p.aa[i] == control(4,4,12,12,1));
    r.legacy_offsets = true;
    assert(!tdfx_port_napalm_aa_plan(&r, &p));
    for (unsigned i = 0; i < 4; i++) assert(p.aa[i] == control(124,124,4,4,1));
    r.chips = 2; r.samples = 4; r.force_old = false; r.legacy_offsets = false;
    uint32_t override = 127;
    r.ctx = &override; r.jitter = jitter;
    assert(!tdfx_port_napalm_aa_plan(&r, &p) && calls);
    for (unsigned i = 0; i < 2; i++) assert(p.aa[i] == control(127,127,127,127,1));
    struct tdfx_napalm_aa_plan saved = p;
    override = 128;
    assert(tdfx_port_napalm_aa_plan(&r, &p) == -22 && !memcmp(&p, &saved, sizeof p));
    r.jitter = 0; r.chips = 1;
    assert(tdfx_port_napalm_aa_plan(&r, &p) == -22 && !memcmp(&p, &saved, sizeof p));
    r.chips = 2; r.samples = 8;
    assert(tdfx_port_napalm_aa_plan(&r, &p) == -22);
    r.samples = 3;
    assert(tdfx_port_napalm_aa_plan(&r, &p) == -22);
    r.samples = 1; r.chips = 3;
    assert(tdfx_port_napalm_aa_plan(&r, &p) == -22);
    r.chips = 4; r.band_log2 = 6;
    assert(tdfx_port_napalm_aa_plan(&r, &p) == -22);
    gather();
    puts("PASS original FSAA topology, jitter tables, aaCtrl/sliCtrl and atomic refusals");
}
