/* Original Glide read/resolve on independent PCI-decode and LFB fixtures. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "third_party/glide3x/ciuki/napalm.h"
#define MASTER 0xe0000000u
#define TEMP 0xe4000000u
#define W 53u
#define H 83u
#define PIXELS (W*H*4u)
struct fixture {
    uint32_t cfg[4][64], lfb[4], saved_cfg[4][64], saved_lfb[4];
    struct tdfx_napalm_readback region;
    unsigned operations, fail_at, reads, writes, reads_by_chip[4], calls;
    bool persistent, prepared, failed, reverse;
};
static int access(struct fixture *f)
{
    if (++f->operations == f->fail_at || (f->failed && f->persistent)) { f->failed = true; return -5; }
    return 0;
}
static int cr(void *ctx, unsigned chip, unsigned off, uint32_t *v)
{
    struct fixture *f = ctx;
    assert(chip < f->region.chips && !(off & 3) && off < 256);
    if (access(f)) return -5;
    *v = f->cfg[chip][off/4]; return 0;
}
static int cw(void *ctx, unsigned chip, unsigned off, uint32_t v)
{
    struct fixture *f = ctx;
    assert(f->prepared && chip < f->region.chips && !(off & 3) && off < 256);
    assert(off == 0x14 || off == 0x40 || off == 0x48 || off == 0x8c || off == 0x94 || off == 0x90);
    if (access(f)) return -5;
    f->writes++; f->cfg[chip][off/4] = v; return 0;
}
static int rr(void *ctx, unsigned chip, unsigned off, uint32_t *v)
{
    struct fixture *f = ctx;
    assert(chip < f->region.chips && (off == 0x0c || off == 0x5c));
    if (access(f)) return -5;
    /* Desktop overlay is deliberately a different format. */
    *v = off == 0x0c ? f->lfb[chip] : 0; return 0;
}
static int rw(void *ctx, unsigned chip, unsigned off, uint32_t v)
{
    struct fixture *f = ctx;
    assert(f->prepared && chip < f->region.chips && off == 0x0c);
    if (access(f)) return -5;
    f->writes++; f->lfb[chip] = v; return 0;
}
static int pr(void *c, unsigned chip, unsigned off, unsigned n, uint32_t *v)
{ (void)c; (void)chip; (void)off; (void)n; (void)v; assert(0); return -1; }
static int pw(void *c, unsigned chip, unsigned off, unsigned n, uint32_t v)
{ (void)c; (void)chip; (void)off; (void)n; (void)v; assert(0); return -1; }
static uint64_t now(void *c) { (void)c; return 0; }
static int prepare(void *ctx, const struct tdfx_napalm_readback *r)
{
    struct fixture *f = ctx;
    assert(r->temporary_bar == TEMP);
    if (access(f)) return -5;
    f->prepared = true; f->calls++; return 0;
}
static uint32_t pixel(unsigned chip, unsigned sample, unsigned x, unsigned packed_y)
{
    /* Distinct components on each die and secondary sample. */
    return (0xa0u + chip) << 24 | ((x + 37u*chip + 11u*sample) & 255u) << 16 |
        ((packed_y + 19u*chip + 23u*sample) & 255u) << 8 | ((x + packed_y + sample*7u) & 255u);
}
static int lfb(void *ctx, uint32_t off, unsigned bytes, uint32_t *v)
{
    struct fixture *f = ctx;
    if (access(f)) return -5;
    assert(!f->failed && f->prepared);
    unsigned found = 0, selected = 0;
    for (unsigned i = 0; i < f->region.chips; i++) if ((f->cfg[i][0x14/4] & ~15u) == MASTER) {
        selected = i; found++;
    }
    assert(found == 1); /* overlapping slave decodes must never be read */
    assert(!f->cfg[selected][0x8c/4] && !f->cfg[selected][0x94/4] && !f->cfg[selected][0x90/4]);
    unsigned page = (f->lfb[selected] & 0x1fffu) | ((f->lfb[selected] & (3u << 23)) >> 10);
    uint32_t base = page << 12;
    unsigned sample = base == f->region.color ? 0u : 1u;
    assert(base == (sample ? f->region.color_second : f->region.color));
    assert(off >= base);
    unsigned stride = 1024u << ((f->lfb[selected] >> 13) & 7u);
    assert(stride==f->region.lfb_stride && ((f->lfb[selected]>>16)&127u)==f->region.tile_stride);
    unsigned x = ((off-base) % stride) / bytes;
    unsigned y = (off-base) / stride;
    assert(x < f->region.width && y < f->region.height);
    uint32_t p = pixel(selected, sample, x, y);
    *v = bytes == 4 ? p : f->region.format == TDFX_NAPALM_565 ?
        ((p >> 8) & 0xf800u) | ((p >> 5) & 0x7e0u) | ((p >> 3) & 31u) :
        ((p >> 9) & 0x7c00u) | ((p >> 6) & 0x3e0u) | ((p >> 3) & 31u);
    f->reads++; f->reads_by_chip[selected]++;
    return 0;
}
static void init(struct fixture *f, unsigned chips, unsigned sli, unsigned samples, bool second,
                 enum tdfx_napalm_format format)
{
    memset(f, 0, sizeof(*f));
    f->region = (struct tdfx_napalm_readback){.chips=chips, .sli_count=sli, .samples=samples,
        .format=format, .width=W, .height=H, .read_width=W-7, .read_height=H-21, .x=7, .y=21,
        .color=0x200000, .color_second=0x600000, .tile_stride=2, .lfb_stride=8192,
        .memory_bytes=32u<<20, .temporary_bar=TEMP, .second_buffer=second};
    for (unsigned i = 0; i < chips; i++) {
        f->cfg[i][0x14/4] = (i ? TEMP : MASTER) | 8u;
        f->cfg[i][0x40/4] = 0x43007800u | (i << 8);
        f->cfg[i][0x48/4] = 0x45;
        f->cfg[i][0x8c/4] = sli > 1 ? 0x100f0000u | ((sli-1)*16u) |
            ((i / (chips/sli)) * 16u << 8) : 0;
        f->cfg[i][0x94/4] = 0x10000000u;
        f->cfg[i][0x90/4] = 0x1234;
        f->lfb[i] = 0x123456u+i;
    }
    memcpy(f->saved_cfg, f->cfg, sizeof(f->cfg)); memcpy(f->saved_lfb, f->lfb, sizeof(f->lfb));
}
static int run(struct fixture *f, uint16_t *out, uint16_t *scratch, unsigned *shift, bool *restored)
{
    struct tdfx_napalm_io reg = {f, cr, cw, rr, rw, pr, pw, 0, now};
    struct tdfx_napalm_readback_io io = {&reg, f, prepare, lfb};
    return tdfx_port_napalm_readback(&io, &f->region, out, scratch, PIXELS*2u, shift, restored);
}
static uint16_t output[PIXELS], scratch[PIXELS];
static void colours(void)
{
    for (unsigned format=0; format<3; format++) for (unsigned chips=1; chips<=4; chips*=2)
        for (unsigned sli=1; sli<=chips; sli*=2) for (unsigned second=0; second<2; second++)
        for (unsigned stride=1024; stride<=16384; stride*=2) for (unsigned reverse=0;reverse<2;reverse++) {
        unsigned samples = chips/sli * (second ? 2u : 1u);
        struct fixture f; init(&f, chips, sli, samples, second, format);
        f.region.lfb_stride=stride; f.reverse=reverse;
        if (reverse && sli>1) for (unsigned i=0;i<chips;i++) {
            f.cfg[i][0x8c/4] &= ~0xff00u;
            f.cfg[i][0x8c/4] |= (sli-1u-i/(chips/sli))*16u << 8;
        }
        memcpy(f.saved_cfg,f.cfg,sizeof(f.cfg));
        unsigned shift=99; bool restored=false;
        assert(!run(&f, output, scratch, &shift, &restored) && restored);
        assert((1u<<shift) == samples);
        assert(!memcmp(f.cfg, f.saved_cfg, sizeof(f.cfg)) && !memcmp(f.lfb, f.saved_lfb, sizeof(f.lfb)));
        unsigned at=0;
        for (unsigned y=f.region.y; y<f.region.y+f.region.read_height; y++)
            for (unsigned x=f.region.x; x<f.region.x+f.region.read_width; x++) {
            unsigned expect[4]={0};
            for (unsigned c=0; c<chips; c++) if (sli == 1 || (y & ((sli-1)*16u)) ==
                (reverse ? sli-1u-c/(chips/sli) : c/(chips/sli))*16u)
                for (unsigned s=0; s<=second; s++) {
                unsigned packed_y = (y/(sli*16u))*16u + (y%16u);
                uint32_t p=pixel(c,s,x,packed_y);
                for (unsigned k=0; k<4; k++) {
                    unsigned v=(p>>(k*8))&255u;
                    if (format<2) v = k==3 ? 0 : v & ((format==0 && k==1) ? 252u : 248u);
                    expect[k]+=v;
                }
            }
            for (unsigned k=0; k<4; k++) {
                if (output[at] != expect[k]) fprintf(stderr, "format=%u chips=%u sli=%u samples=%u second=%u xy=%u,%u channel=%u got=%u expected=%u\n",format,chips,sli,samples,second,x,y,k,output[at],expect[k]);
                assert(output[at++] == expect[k]);
            }
        }
        if (sli>1) for (unsigned c=0;c<chips;c++) assert(f.reads_by_chip[c]);
    }
}
static void failures(void)
{
    struct fixture baseline; init(&baseline,2,2,1,false,TDFX_NAPALM_565);
    unsigned shift=99; bool restored=false;
    assert(!run(&baseline,output,scratch,&shift,&restored));
    /* Includes errors after BAR remapping and while sampling each chip,
     * plus every rollback access. All outputs stay unpublished on error. */
    for (unsigned i=1;i<=baseline.operations;i++) {
        struct fixture f; init(&f,2,2,1,false,TDFX_NAPALM_565); f.fail_at=i;
        memset(output,0x77,sizeof(output)); shift=99;
        assert(run(&f,output,scratch,&shift,&restored));
        assert(shift==99);
        for (unsigned j=0;j<PIXELS;j++) assert(output[j]==0x7777);
        if (restored) {
            assert(!memcmp(f.cfg,f.saved_cfg,sizeof(f.cfg)) && !memcmp(f.lfb,f.saved_lfb,sizeof(f.lfb)));
        }
    }
    struct fixture f; init(&f,2,2,1,false,TDFX_NAPALM_8888);
    f.fail_at=40; f.persistent=true;
    assert(run(&f,output,scratch,&shift,&restored) && !restored);
    init(&f,2,2,1,false,TDFX_NAPALM_565); f.region.samples=2;
    assert(run(&f,output,scratch,&shift,&restored)==-22 && restored && !f.writes);
    init(&f,2,2,1,false,TDFX_NAPALM_565); f.region.color=f.region.memory_bytes-4096;
    assert(run(&f,output,scratch,&shift,&restored)==-22 && restored && !f.writes);
    init(&f,2,2,1,false,TDFX_NAPALM_565); f.region.memory_bytes=f.region.color+16384;
    assert(!run(&f,output,scratch,&shift,&restored) && restored); /* packed rows fit; full-height rows would not */
    init(&f,2,2,1,false,TDFX_NAPALM_565); f.region.height=UINT32_MAX;
    assert(run(&f,output,scratch,&shift,&restored)==-22 && restored && !f.writes); /* bounded period proof, no overflow */
    init(&f,2,2,1,false,TDFX_NAPALM_565);
    assert(run(&f,output,output,&shift,&restored)==-22 && restored && !f.operations);
    printf("%u readback access fault positions checked\n",baseline.operations);
}
int main(void)
{
    colours(); failures();
    puts("tdfx original individual-chip SLI/AA readback: exact components, subrectangles, rollback PASS");
    return 0;
}
