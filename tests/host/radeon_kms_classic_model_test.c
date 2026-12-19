/* SPDX-License-Identifier: GPL-2.0-only
 * Independent known geometry/colour and bad-packet tests for the host
 * classic pipeline. The fixture never invokes Mesa's packet producer. */
#include "radeon_kms_classic_model.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint32_t framebuffer[8192], texture[8192], depthbuffer[8192];
static void configure(struct r1d *, int);
static void texture_replace(struct r1d *m, int r200)
{
    r1d_write(m,0x1c38,0x1010);
    if(r200) {
        r1d_write(m,0x2f00,10u<<10); r1d_write(m,0x2f08,10u<<10);
        r1d_write(m,0x2f04,0x11000); r1d_write(m,0x2f0c,0x11000);
    } else {
        r1d_write(m,0x1c60,0x800000 | 10u<<10);
        r1d_write(m,0x1c64,0x800000 | 5u<<8);
    }
}
static void *gpu(void *opaque, uint64_t address, size_t bytes)
{
    (void)opaque;
    if (address >= 0x100000 && address - 0x100000 + bytes <= sizeof(framebuffer))
        return (unsigned char *)framebuffer + (size_t)(address - 0x100000);
    if (address >= 0x200000 && address - 0x200000 + bytes <= sizeof(texture))
        return (unsigned char *)texture + (size_t)(address - 0x200000);
    if (address >= 0x300000 && address - 0x300000 + bytes <= sizeof(depthbuffer))
        return (unsigned char *)depthbuffer + (size_t)(address - 0x300000);
    return NULL;
}
static void solid(struct r1d *m, int r200, uint32_t color, uint32_t z)
{
    const struct r3d_mem mem = {NULL, gpu};
    uint32_t p[] = {0x80000008, 0x00030034,
        0, 0, z, color, 0x41000000, 0, z, color, 0, 0x41000000, z, color};
    if (r200) {
        r1d_write(m, 0x2088, (1 << 11) | 1);
        assert(!r1d_packet(m, 0x35, p + 1, 13, &mem));
    } else assert(!r1d_packet(m, 0x29, p, 14, &mem));
}
static void fragments(struct r1d *m, int r200)
{
    /* Each test uses a constant interior fragment; coverage/interpolation
     * cannot account for the expected compare, mask or arithmetic result. */
    const unsigned xy = 9;
    for (unsigned fmt = 0; fmt < 4; fmt++) {
        static const unsigned formats[] = {3, 4, 6, 15};
        static const uint32_t expected[] = {0xfc10, 0xf810, 0xffff0080, 0xff08};
        configure(m, r200); r1d_write(m, 0x1c3c, formats[fmt] << 10);
        solid(m, r200, 0xffff0080, 0);
        if (fmt == 2) assert(framebuffer[xy] == expected[fmt]);
        else assert(((uint16_t *)framebuffer)[xy] == expected[fmt]);
    }
    /* Each compare function sees less/equal/greater. Z24 writes retain S8,
     * Z16 never touches its neighbour. R200 depth uses its independent
     * tiled address even when the colour target is linear. */
    static const unsigned accepts[][3] = {{0,0,0},{1,0,0},{1,1,0},{0,1,0},
                                          {0,1,1},{0,0,1},{1,0,1},{1,1,1}};
    for (unsigned zcpp = 2; zcpp <= 4; zcpp += 2) {
        unsigned pitch = 256, offset = (unsigned)r1d_surface_offset(zcpp, pitch, 0, 1, r200, 1, 1);
        unsigned old = zcpp == 2 ? 0x8000 : 0x5a800000;
        for (unsigned function = 0; function < 8; function++) for (unsigned relation = 0; relation < 3; relation++) {
            configure(m, r200); memset(depthbuffer, 0xcd, sizeof(depthbuffer));
            memcpy((unsigned char *)depthbuffer + offset, &old, zcpp);
            r1d_write(m, 0x1c3c, (6 << 10) | 0x100);
            r1d_write(m, 0x1c24, 0x300000); r1d_write(m, 0x1c28, pitch / zcpp);
            r1d_write(m, 0x1c2c, (zcpp == 2 ? 0 : 2) | (function << 4) | (1u << 30));
            solid(m, r200, 0xff112233, relation == 0 ? 0x3e800000 : relation == 1 ? 0x3f000000 : 0x3f400000);
            assert(framebuffer[xy] == (accepts[function][relation] ? 0xff112233 : 0x7a7a7a7a));
            unsigned got = 0; memcpy(&got, (unsigned char *)depthbuffer + offset, zcpp);
            static const unsigned z16[] = {0x4000, 0x8000, 0xbfff}, z24[] = {0x400000, 0x800000, 0xbfffff};
            unsigned want = zcpp == 2 ? z16[relation] : 0x5a000000 | z24[relation];
            assert(got == (accepts[function][relation] ? want : old));
            /* Disable depth writes with a passing compare. */
            r1d_write(m, 0x1c2c, (zcpp == 2 ? 0 : 2) | (7 << 4));
            solid(m, r200, 0xff445566, 0);
            unsigned kept = 0; memcpy(&kept, (unsigned char *)depthbuffer + offset, zcpp);
            assert(kept == got && framebuffer[xy] == 0xff445566);
        }
    }
    /* All alpha compares, with equal and unequal values. Alpha discard
     * precedes depth/stencil updates and must leave the colour untouched. */
    for (unsigned function = 0; function < 8; function++) for (unsigned relation = 0; relation < 3; relation++) {
        configure(m, r200); r1d_write(m, 0x1c38, 1u << 23);
        r1d_write(m, 0x1c14, 128 | (function << 8));
        unsigned alpha = relation == 0 ? 64 : relation == 1 ? 128 : 192;
        solid(m, r200, alpha << 24 | 0x112233, 0);
        assert(framebuffer[xy] == (accepts[function][relation] ? alpha << 24 | 0x112233 : 0x7a7a7a7a));
    }
    for (unsigned broken = 0; broken < (r200 ? 1u : 2u); broken++)
      for (unsigned zero = 0; zero < 2; zero++)
       for (unsigned op = 0; op < 8; op++) for (unsigned branch = 0; branch < 3; branch++) {
        configure(m, r200); memset(depthbuffer, 0, sizeof(depthbuffer));
        r1d_broken_stencil(m, broken);
        unsigned offset = (unsigned)r1d_surface_offset(4, 256, 0, 1, r200, 1, 1);
        unsigned old = zero ? 0x00800000 : 0xff800000; memcpy((unsigned char *)depthbuffer + offset, &old, 4);
        r1d_write(m, 0x1c3c, (6 << 10) | 0x180);
        r1d_write(m, 0x1c24, 0x300000); r1d_write(m, 0x1c28, 64);
        r1d_write(m, 0x1d7c, 0x0fff003c); /* partial write mask, full compare mask */
        r1d_write(m, 0x1c2c, 2 | ((branch == 1 ? 0u : 7u) << 4) |
            ((branch == 0 ? 0u : 7u) << 12) | (op << (branch == 0 ? 16 : branch == 1 ? 24 : 20)));
        solid(m, r200, 0xff112233, 0);
        static const unsigned expected[2][2][8] = {
            {{255,240,252,255,254,240,240,254}, {0,0,12,1,0,15,1,15}},
            {{255,240,252,255,254,240,254,240}, {0,0,12,1,15,15,15,15}}
        };
        unsigned got; memcpy(&got, (unsigned char *)depthbuffer + offset, 4);
        assert(got == (expected[broken][zero][op] << 24 | 0x800000));
        assert(framebuffer[xy] == (branch == 2 ? 0xff112233 : 0x7a7a7a7a));
    }
    /* GL_SRC_ALPHA / ONE_MINUS_SRC_ALPHA, additive saturation, subtract;
     * values chosen so the unquantized result is independently obvious. */
    static const struct { unsigned ctl; uint32_t s, d, expected; } blends[] = {
        {(38u << 16) | (39u << 24), 0x80ff0000, 0x400000ff, 0x6080007f},
        {(33u << 16) | (33u << 24), 0x80a04010, 0x4090e080, 0xc0ffff90},
        {(33u << 16) | (33u << 24) | (2u << 12), 0x80a04010, 0x4090e080, 0x40100000},
        {(32u << 16) | (33u << 24), 0x80ff0000, 0x406080a0, 0x406080a0},
        {(33u << 16) | (32u << 24), 0x80ff0000, 0x406080a0, 0x80ff0000}
    };
    for (unsigned i = 0; i < sizeof(blends) / sizeof(blends[0]); i++) {
        configure(m, r200); framebuffer[xy] = blends[i].d;
        r1d_write(m, 0x1c3c, (6 << 10) | 1); r1d_write(m, 0x1c20, blends[i].ctl);
        solid(m, r200, blends[i].s, 0); assert(framebuffer[xy] == blends[i].expected);
    }
    /* Multiplying an all-one source by each factor exposes that factor
     * exactly. These are literal channel values, not the model's helper. */
    static const uint32_t factors[] = {0,0xffffffff,0xffffffff,0,0x406080a0,0xbf9f7f5f,
        0xffffffff,0,0x40404040,0xbfbfbfbf,0xffbfbfbf,0x20305070,0xdfcfaf8f,0x20202020,0xdfdfdfdf};
    for (unsigned f = 32; f <= (r200 ? 46u : 42u); f++) {
        configure(m, r200); framebuffer[xy] = 0x406080a0;
        r1d_write(m, 0x1c3c, (6 << 10) | 1); r1d_write(m, 0x3218, 0x20305070);
        r1d_write(m, 0x1c20, (f << 16) | (32u << 24));
        solid(m, r200, 0xffffffff, 0); assert(framebuffer[xy] == factors[f - 32]);
    }
    if (r200) {
        static const uint32_t equations[] = {0x40904010,0x80a0e080,0x0000a070};
        for (unsigned i = 0; i < 3; i++) {
            configure(m, 1); framebuffer[xy] = 0x4090e080;
            r1d_write(m, 0x1c3c, (6 << 10) | 1);
            r1d_write(m, 0x1c20, (33u << 16) | (33u << 24) | ((i + 4u) << 12));
            solid(m, 1, 0x80a04010, 0); assert(framebuffer[xy] == equations[i]);
        }
        configure(m, 1); framebuffer[xy] = 0x406080a0;
        r1d_write(m, 0x1c3c, (6 << 10) | 1 | (1u << 16));
        r1d_write(m, 0x3220, (33u << 16) | (33u << 24) | (4u << 12)); /* RGB min */
        r1d_write(m, 0x321c, (33u << 16) | (33u << 24) | (5u << 12)); /* alpha max */
        solid(m, 1, 0x80402010, 0); assert(framebuffer[xy] == 0x80402010);
    }
    configure(m, r200); framebuffer[xy] = 0xa5a5a5a5;
    r1d_write(m, 0x1c3c, (6 << 10) | 0x40); r1d_write(m, 0x1d80, 6 << 8);
    r1d_write(m, 0x1d84, 0x00ff00ff);
    solid(m, r200, 0x3c3c3c3c, 0); assert(framebuffer[xy] == 0xa599a599);
}
static void configure(struct r1d *m, int r200)
{
    r1d_reset(m, r200); memset(framebuffer, 0x7a, sizeof(framebuffer));
    r1d_write(m, 0x1c3c, 6 << 10); r1d_write(m, 0x1c40, 0x100000);
    r1d_write(m, 0x1c48, 8); r1d_write(m, 0x1c44, 0x00070007);
    r1d_write(m, 0x1d84, 0xffffffff); r1d_write(m, 0x1c4c, 0x48000a1e);
}
static uint32_t float_bits(float x) { uint32_t bits; memcpy(&bits, &x, 4); return bits; }
static int texture_draw(struct r1d *m, int r200, unsigned units, const float tc[6][3][4],
                         const float reciprocal_w[3], uint32_t color)
{
    const struct r3d_mem mem={NULL,gpu};
    uint32_t packet[128]={0}; unsigned fmt=r200?2u|(1u<<11):9u, tex=0, at=2;
    for(unsigned unit=0;unit<units;unit++) {
        if(r200) tex|=4u<<(3*unit);
        else fmt|=(unit?1u<<(6+unit*2):0x80) | (unit?1u<<(7+unit*2):0x4000);
    }
    packet[0]=fmt; packet[1]=0x30034;
    for(unsigned v=0;v<3;v++) {
        packet[at++]=float_bits(v==1?8:0); packet[at++]=float_bits(v==2?8:0);
        packet[at++]=float_bits(reciprocal_w[v]); packet[at++]=color;
        for(unsigned unit=0;unit<units;unit++) {
            packet[at++]=float_bits(tc[unit][v][0]); packet[at++]=float_bits(tc[unit][v][1]);
            if(r200) packet[at++]=float_bits(tc[unit][v][2]);
            packet[at++]=float_bits(tc[unit][v][3]);
        }
    }
    /* A single protected sample: bad state must not partially draw. */
    if(r200) r1d_write(m,0x1c50,2);
    r1d_write(m,0x26c0,0x00010001); r1d_write(m,0x1c44,0x00010001);
    if(r200) {
        r1d_write(m,0x2088,fmt); r1d_write(m,0x208c,tex);
        return r1d_packet(m,0x35,packet+1,at-1,&mem);
    }
    return r1d_packet(m,0x29,packet,at,&mem);
}
static void texture_state(struct r1d *m, int r200)
{
    configure(m,r200); texture_replace(m,r200);
    if(!r200) r1d_write(m,0x1c38,0x1012);
    memset(texture,0x5c,sizeof(texture));
    texture[0]=0xffff0000; texture[1]=0xff00ff00;
    texture[8]=0xff0000ff; texture[9]=0xffffffff;
    for(unsigned unit=0;unit<(r200?6u:3u);unit++) {
        unsigned base=r200?0x2c00+unit*32:0x1c54+unit*24;
        r1d_write(m,base,0); r1d_write(m,base+4,0xc6);
        r1d_write(m,r200?base+12:0x1d04+unit*8,0x00010001);
        r1d_write(m,r200?base+16:0x1d08+unit*8,0);
        r1d_write(m,r200?0x2d00+unit*24:base+8,0x200000);
        r1d_write(m,r200?base+20:0x1d40+unit*4,0xff000000);
    }
}
static void texture_precision(struct r1d *m, int r200)
{
    float tc[6][3][4]={{{0}}}; const float one[3]={1,1,1};
    static const struct { float s,t; unsigned mode,linear; uint32_t color; } samples[]={
        {.25f,.25f,0,0,0xffff0000}, {.75f,.25f,0,0,0xff00ff00},
        {-.25f,.25f,0,0,0xff00ff00}, {1.25f,.75f,0,0,0xff0000ff},
        {-.25f,.25f,1,0,0xffff0000}, {1.25f,.25f,1,0,0xff00ff00},
        {-.25f,.25f,2,0,0xffff0000}, {1.25f,.75f,2,0,0xffffffff},
        {-.25f,.25f,3,0,0xffff0000}, {-.25f,.25f,4,0,0xff000000},
        {-.25f,.25f,5,0,0xffff0000}, {-.25f,.25f,6,0,0xffff0000},
        {-.25f,.25f,7,0,0xffff0000}, {.5f,.5f,0,1,0xff808080},
        {.375f,.25f,0,1,0xffbf4000}, {0,.25f,0,1,0xff808000},
        {0,.25f,2,1,0xffff0000}, {0,.25f,4,1,0xff800000},
        {-.25f,.25f,6,1,0xff800000}, {-.25f,.25f,7,1,0xffff0000}
    };
    for(unsigned i=0;i<sizeof(samples)/sizeof(*samples);i++) {
        texture_state(m,r200);
        for(unsigned v=0;v<3;v++) { tc[0][v][0]=samples[i].s;tc[0][v][1]=samples[i].t;tc[0][v][3]=1; }
        r1d_write(m,r200?0x2c00:0x1c54,(samples[i].mode<<23)|(samples[i].mode<<27)|samples[i].linear);
        assert(!texture_draw(m,r200,1,tc,one,0xffffffff));
        if(framebuffer[9]!=samples[i].color) fprintf(stderr,"sample %u/%d: %08x != %08x\n",i,r200,framebuffer[9],samples[i].color);
        assert(framebuffer[9]==samples[i].color && framebuffer[8]==0x7a7a7a7a);
    }
    /* POT uses log2 fields, not stale NPOT size/pitch. */
    texture_state(m,r200); r1d_write(m,r200?0x2c04:0x1c58,0x1146);
    for(unsigned v=0;v<3;v++) {tc[0][v][0]=.75f;tc[0][v][1]=.25f;}
    assert(!texture_draw(m,r200,1,tc,one,0xffffffff) && framebuffer[9]==0xff00ff00);
    /* Perspective correction must move this sample across the s=.5
     * texel boundary; projective Q independently moves it back. */
    texture_state(m,r200);
    for(unsigned v=0;v<3;v++) {tc[0][v][0]=v==1?1:0;tc[0][v][1]=.25f;tc[0][v][3]=1;}
    const float reciprocal[3]={1,8,1};
    r1d_write(m,r200?0x2c04:0x1c58,0xc6 | (r200?0:0x80000000u));
    assert(!texture_draw(m,r200,1,tc,reciprocal,0xffffffff) && framebuffer[9]==0xff00ff00);
    assert(r1d_states(m)&R1D_PERSPECTIVE);
    texture_state(m,r200); r1d_write(m,r200?0x2c08:0x1c58,r200?3u<<16:0x800000c6u);
    for(unsigned v=0;v<3;v++) {tc[0][v][0]=.75f;tc[0][v][1]=.25f;tc[0][v][3]=2;}
    assert(!texture_draw(m,r200,1,tc,one,0xffffffff) && framebuffer[9]==0xffff0000);
    assert(r1d_states(m)&R1D_PROJECTIVE);
    /* A two-texel-per-pixel derivative selects MIN independently of MAG;
     * the affine coordinate at (1.5,1.5) is 1.5, exactly between red/green. */
    for(unsigned min_linear=0;min_linear<2;min_linear++) {
        texture_state(m,r200);
        for(unsigned v=0;v<3;v++) {tc[0][v][0]=v==1?8:0;tc[0][v][1]=.25f;tc[0][v][3]=1;}
        r1d_write(m,r200?0x2c00:0x1c54,min_linear?2:1);
        assert(!texture_draw(m,r200,1,tc,one,0xffffffff));
        assert(framebuffer[9]==(min_linear?0xff808000:0xff00ff00));
    }
    /* Every implemented texture/temporary register and ST route. */
    for(unsigned unit=0;unit<(r200?6u:3u);unit++) {
        texture_state(m,r200);
        for(unsigned u=0;u<=unit;u++) for(unsigned v=0;v<3;v++) {
            tc[u][v][0]=u==unit?.75f:.25f;tc[u][v][1]=.25f;tc[u][v][3]=1;
        }
        r1d_write(m,0x1c38,0x1000|(0x10u<<unit)|(r200?0:2));
        if(r200) {r1d_write(m,0x2f00,(10u+unit*2)<<10);r1d_write(m,0x2f08,(10u+unit*2)<<10);}
        else {r1d_write(m,0x1c60,0x800000|(10u+unit*2)<<10);r1d_write(m,0x1c64,0x800000|(5u+unit)<<8);}
        r1d_write(m,r200?0x2c04+unit*32:0x1c58+unit*24,0xc6|(unit<<24));
        assert(!texture_draw(m,r200,unit+1,tc,one,0xffffffff) && framebuffer[9]==0xff00ff00);
    }
    /* Format bytes are literal independent expected colour words. */
    static const struct {unsigned format;uint32_t raw,expected;} formats[]={
        {0,0x80,0x80808080},{1,0x4080,0x40808080},{2,0xe3,0xffff00ff},
        {3,0xfc1f,0xffff00ff},{4,0xf81f,0xffff00ff},{5,0xf0f0,0xff00ff00},
        {6,0x40802010,0x40802010},{7,0x80201040,0x40802010},{8,0x80,0xff808080}
    };
    for(unsigned i=0;i<sizeof(formats)/sizeof(*formats);i++) {
        texture_state(m,r200);texture[0]=formats[i].raw;
        r1d_write(m,r200?0x2c04:0x1c58,0xc0|formats[i].format);
        for(unsigned v=0;v<3;v++) {tc[0][v][0]=tc[0][v][1]=0;tc[0][v][3]=1;}
        assert(!texture_draw(m,r200,1,tc,one,0xffffffff) && framebuffer[9]==formats[i].expected);
    }
    /* Explicit refusal of unsupported sampler state must not write even
     * the first protected sample. Missing coverage cannot look successful. */
    static const unsigned bad_filter[]={1u<<16,8u<<1,1u<<5,1u<<20};
    for(unsigned i=0;i<sizeof(bad_filter)/sizeof(*bad_filter);i++) {
        texture_state(m,r200);r1d_write(m,r200?0x2c00:0x1c54,bad_filter[i]);
        assert(texture_draw(m,r200,1,tc,one,0xffffffff)<0 && framebuffer[9]==0x7a7a7a7a);
    }
}
static void texture_combiners(struct r1d *m, int r200)
{
    float tc[6][3][4]={{{0}}}; const float one[3]={1,1,1};
    for(unsigned unit=0;unit<6;unit++) for(unsigned v=0;v<3;v++) tc[unit][v][3]=1;
    /* Literal instruction words: REPLACE, MODULATE, ADD, ADD_SIGNED,
     * SUBTRACT, INTERPOLATE. Texture/primary/constant have independent
     * channels; the alpha program is independently selected too. */
    static const struct {uint32_t r100c,r100a,r200c,r200a,expected;} cases[]={
        {10u<<10,5u<<8,10u<<10,10u<<10,0x80804020},
        {10u|4u<<5,5u|2u<<4,10u|4u<<5,10u|4u<<5,0x40200802},
        {10u|1u<<16|4u<<10,5u|1u<<16|2u<<8,10u|1u<<20|4u<<10,10u|1u<<20|4u<<10,0xffc06030},
        {10u|1u<<16|4u<<10|2u<<18,5u|1u<<16|2u<<8|2u<<18,
         10u|1u<<20|4u<<10|1u<<25,10u|1u<<20|4u<<10|1u<<25,0x80400000},
        {10u|1u<<16|4u<<10|1u<<18,5u|1u<<16|2u<<8|1u<<18,
         10u|1u<<20|4u<<10|1u<<27,10u|1u<<20|4u<<10|1u<<27,0x00402010},
        {4u|10u<<5|9u<<10|3u<<18,2u|5u<<4|4u<<8|3u<<18,
         4u|10u<<5|9u<<10|3u<<28,4u|10u<<5|8u<<10|3u<<28,0x80502814}
    };
    for(unsigned i=0;i<sizeof(cases)/sizeof(*cases);i++) {
        texture_state(m,r200);texture[0]=0x80804020;
        if(r200) {
            r1d_write(m,0x2ee0,0x40404040);r1d_write(m,0x2f00,cases[i].r200c);r1d_write(m,0x2f08,cases[i].r200a);
        } else {
            r1d_write(m,0x1c68,0x40404040);r1d_write(m,0x1c60,0x800000|cases[i].r100c);
            r1d_write(m,0x1c64,0x800000|cases[i].r100a);
        }
        assert(!texture_draw(m,r200,1,tc,one,0x80402010));
        if(framebuffer[9]!=cases[i].expected) fprintf(stderr,"combiner %u/%d: %08x != %08x\n",i,r200,framebuffer[9],cases[i].expected);
        assert(framebuffer[9]==cases[i].expected);
    }
    /* Scale, complement and constant selectors, with saturation. */
    for(unsigned scale=0;scale<3;scale++) {
        texture_state(m,r200);texture[0]=0x80804020;
        if(r200) {
            r1d_write(m,0x2f00,10u<<10|1u<<24);r1d_write(m,0x2f08,10u<<10|1u<<24);
            r1d_write(m,0x2f04,0x11000|scale<<8);r1d_write(m,0x2f0c,0x11000|scale<<8);
        } else {
            r1d_write(m,0x1c60,0x800000|10u<<10|1u<<17|scale<<21);
            r1d_write(m,0x1c64,0x800000|5u<<8|1u<<17|scale<<21);
        }
        assert(!texture_draw(m,r200,1,tc,one,0xffffffff));
        static const uint32_t complement[]={0x7f7fbfdf,0xfefeffff,0xffffffff};
        assert(framebuffer[9]==complement[scale]);
    }
    /* A second stage consumes the preceding result. R200 writes a
     * temporary which held a texture, so both instructions must read
     * their inputs before either RGB or alpha write is published. */
    texture_state(m,r200);texture[0]=0x80804020;
    r1d_write(m,0x1c38,0x3010|(r200?0:2));
    if(r200) {
        r1d_write(m,0x2f00,10u<<10);r1d_write(m,0x2f08,10u<<10);
        r1d_write(m,0x2f10,10u|4u<<5);r1d_write(m,0x2f18,10u|4u<<5);
        r1d_write(m,0x2f14,0x11000);r1d_write(m,0x2f1c,0x11000);
    } else {
        r1d_write(m,0x1c78,0x800000|2u|4u<<5);r1d_write(m,0x1c7c,0x800000|1u|2u<<4);
    }
    assert(!texture_draw(m,r200,1,tc,one,0x80402010) && framebuffer[9]==0x40200802);
}
static void clip_matrix(struct r1d *m, int r200)
{
    r1d_write(m, 0x2200, 0x10000 | (r200 ? 0x80 : 0));
    for (unsigned row = 0; row < 4; row++) for (unsigned col = 0; col < 4; col++)
        r1d_write(m, 0x2204, float_bits(row == col ? 1 : 0));
    for (unsigned axis = 0; axis < 3; axis++) {
        r1d_write(m, 0x1d98 + axis * 8, float_bits(axis == 2 ? .5f : 4));
        r1d_write(m, 0x1d9c + axis * 8, float_bits(axis == 2 ? .5f : 4));
    }
}
static void clip_setup(struct r1d *m, int r200)
{
    configure(m, r200);
    clip_matrix(m, r200);
}
static void r200_texture_passthrough(struct r1d *m)
{
    static const unsigned controls[][4] = {
        {1,15,0,0}, /* enabled block, all original components */
        {0,0,0,0},  /* disabled block */
        {1,14,0,1}, /* S generated */
        {257,15,0,1}, /* texture matrix */
        {1,15,1,1} /* another source requires routing support */
    };
    const struct r3d_mem mem={NULL,gpu};
    for(unsigned test=0;test<sizeof(controls)/sizeof(*controls);test++) {
        texture_state(m,1);clip_matrix(m,1);
        r1d_write(m,0x22b0,controls[test][0]);r1d_write(m,0x22a8,controls[test][1]);
        r1d_write(m,0x22ac,controls[test][2]);
        r1d_write(m,0x2088,3u|(1u<<11));r1d_write(m,0x208c,4);
        uint32_t packet[28]={0x30234};
        for(unsigned v=0;v<3;v++) {
            unsigned at=1+9*v;
            packet[at]=float_bits(v==1?1:-1);packet[at+1]=float_bits(v==2?1:-1);
            packet[at+3]=float_bits(1);packet[at+4]=0xffffffff;
            packet[at+5]=float_bits(.75f);packet[at+6]=float_bits(.25f);packet[at+8]=float_bits(1);
        }
        int e=r1d_packet(m,0x35,packet,28,&mem);
        assert((e<0)==(controls[test][3]!=0));
        assert(framebuffer[9]==(controls[test][3]?0x7a7a7a7a:0xff00ff00));
    }
}
static void clip_draw(struct r1d *m, int r200, float xyz[3][4], unsigned kind)
{
    const struct r3d_mem mem = {NULL, gpu};
    uint32_t p[17] = {0x80000009, 0x00030230 | kind};
    for (unsigned i = 0; i < 3; i++) {
        for (unsigned j = 0; j < 4; j++) p[2 + i * 5 + j] = float_bits(xyz[i][j]);
        p[6 + i * 5] = 0xffabcdef;
    }
    if (r200) { r1d_write(m, 0x2088, (1 << 11) | 3); assert(!r1d_packet(m, 0x35, p + 1, 16, &mem)); }
    else assert(!r1d_packet(m, 0x29, p, 17, &mem));
}
static void clipping_and_primitives(struct r1d *m, int r200)
{
    /* Each clip plane: an on-plane triangle stays, moving the entire
     * triangle past that plane discards it. No model helpers form masks. */
    for (unsigned plane = 0; plane < 6; plane++) {
        clip_setup(m, r200);
        float v[3][4] = {{-1,-1,0,1}, {1,-1,0,1}, {-1,1,0,1}};
        unsigned axis = plane / 2;
        if (axis == 2) for (unsigned i = 0; i < 3; i++) v[i][axis] = plane & 1 ? 1 : -1;
        clip_draw(m, r200, v, 4);
        for (unsigned y = 0; y < 8; y++) for (unsigned x = 0; x < 8; x++)
            assert(framebuffer[y * 8 + x] == (x + y < 7 ? 0xffabcdef : 0x7a7a7a7a));
        clip_setup(m, r200);
        for (unsigned i = 0; i < 3; i++) v[i][axis] += plane & 1 ? 4 : -4;
        clip_draw(m, r200, v, 4);
        for (unsigned i = 0; i < 64; i++) assert(framebuffer[i] == 0x7a7a7a7a);
        assert(r1d_states(m) & R1D_CLIP);
    }
    /* Extending two corners past the clip volume preserves the same
     * analytically known window triangle, including all boundary pixels. */
    clip_setup(m, r200);
    float extended[3][4] = {{-3,-1,0,1}, {1,-1,0,1}, {-3,3,0,1}};
    clip_draw(m, r200, extended, 4);
    for (unsigned y = 0; y < 8; y++) for (unsigned x = 0; x < 8; x++)
        assert(framebuffer[y * 8 + x] == (x + y < 7 ? 0xffabcdef : 0x7a7a7a7a));
    /* Crossing near/far cuts off the first three diagonals. At sample
     * centers z is -2.5+(x+y)/2 (near), or its negation (far).
     * Thus exactly 3 <= x+y < 7 survives, not a clamped full triangle. */
    for(unsigned far=0;far<2;far++) {
        clip_setup(m,r200);
        float cut[3][4]={{-1,-1,far?3:-3,1},{1,-1,far?-1:1,1},{-1,1,far?-1:1,1}};
        clip_draw(m,r200,cut,4);
        for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++)
            assert(framebuffer[y*8+x]==(x+y>=3 && x+y<7?0xffabcdef:0x7a7a7a7a));
    }
    /* Smooth colour and depth must survive generated clip vertices.
     * At (1.5,1.5), the original window triangle (-8,0),(8,0),(-8,16)
     * has weights 10/32,19/32,3/32: red=151, green=24, depth=5/8.
     * Expected integer words are independent of clip triangulation. */
    for (unsigned zcpp = 2; zcpp <= 4; zcpp += 2) {
        clip_setup(m, r200); memset(depthbuffer, 0, sizeof(depthbuffer));
        r1d_write(m,0x1c3c,(6<<10)|0x100); r1d_write(m,0x1c24,0x300000);
        r1d_write(m,0x1c28,256/zcpp); r1d_write(m,0x1c2c,(zcpp==2?0:2)|(7<<4)|(1u<<30));
        const struct r3d_mem mem = {NULL, gpu};
        uint32_t p[] = {0x80000009,0x00030234,
            0xc0400000,0xbf800000,0,0x3f800000,0xff000000,
            0x3f800000,0xbf800000,0x3f000000,0x3f800000,0xffff0000,
            0xc0400000,0x40400000,0xbf000000,0x3f800000,0xff00ff00};
        if (r200) {r1d_write(m,0x2088,(1<<11)|3);assert(!r1d_packet(m,0x35,p+1,16,&mem));}
        else assert(!r1d_packet(m,0x29,p,17,&mem));
        assert(framebuffer[9]==0xff971800);
        unsigned value=0, at=(unsigned)r1d_surface_offset(zcpp,256,0,1,r200,1,1);
        memcpy(&value,(unsigned char*)depthbuffer+at,zcpp);
        assert(value==(zcpp==2?40959u:10485759u));
    }
    /* A behind-eye vertex is clipped before division; the visible result
     * is the entire 8x8 viewport (the two far corners bound a wide wedge). */
    clip_setup(m, r200);
    float eye[3][4] = {{-2,-2,0,1}, {2,-2,0,1}, {0,3,0,-1}};
    clip_draw(m, r200, eye, 4);
    unsigned pixels, errors; r1d_stats(m, &pixels, &errors);
    assert(pixels == 64 && !errors);
    for (unsigned i = 0; i < 64; i++) assert(framebuffer[i] == 0xffabcdef);
    clip_setup(m, r200);
    float origin[3][4] = {{-1,-1,0,1}, {1,-1,0,1}, {0,0,0,0}};
    clip_draw(m, r200, origin, 4);
    r1d_stats(m, &pixels, &errors); assert(!pixels && !errors);
    clip_setup(m, r200);
    float negative[3][4] = {{-1,-1,0,-1}, {1,-1,0,-1}, {-1,1,0,-1}};
    clip_draw(m, r200, negative, 4);
    r1d_stats(m, &pixels, &errors); assert(!pixels && !errors);

    /* Triangle strip parity: both triangles must survive a common facing
     * selection and visit each pixel exactly once, including the seam.
     * Flat LAST must use the original last vertex after the parity swap. */
    const struct r3d_mem mem = {NULL, gpu};
    for (unsigned kind = 5; kind <= 6; kind++) for (unsigned flat = 0; flat < 2; flat++) {
        configure(m, r200);
        r1d_write(m, 0x1c4c, flat ? 0x480005d8 : 0x48000ad8);
        uint32_t p[] = {8, (4u << 16) | 0x30 | kind,
            0,0,0xff0000ff, 0x41000000,0,0xff0000ff,
            0,0x41000000,0xff0000ff, 0x41000000,0x41000000,0xff0000ff};
        if (kind == 5) { p[8] = 0x41000000; p[11] = 0; } /* fan around rectangle */
        if (flat) { p[4]=p[7]=0xffff0000; p[10]=0xff00ff00; }
        if (r200) { r1d_write(m, 0x2088, 1 << 11); assert(!r1d_packet(m,0x35,p+1,13,&mem)); }
        else assert(!r1d_packet(m,0x29,p,14,&mem));
        r1d_stats(m, &pixels, &errors); assert(pixels == 64 && !errors);
        for (unsigned y=0;y<8;y++) for(unsigned x=0;x<8;x++) {
            int first = kind==5 ? y<=x : x+y<7;
            assert(framebuffer[y*8+x] == (flat && first ? 0xff00ff00 : 0xff0000ff));
        }
    }
    /* No floating-to-integer operation may see a nonfinite value, either
     * directly in the packet, in the matrix, or in the viewport. All
     * failures precede a write to colour/depth storage. */
    for(unsigned tcl=0;tcl<2;tcl++) for(unsigned field=0;field<4;field++)
      for(unsigned special=0;special<3;special++) {
        clip_setup(m,r200);
        const uint32_t bad[]={0x7fc00000,0x7f800000,0xff800000};
        uint32_t p[]={0x80000009,0x00030034|(tcl?0x200:0),
            0,0,0,0x3f800000,0xffffffff,0x3f800000,0,0,0x3f800000,0xffffffff,
            0,0x3f800000,0,0x3f800000,0xffffffff};
        p[2+field]=bad[special];
        if(r200){r1d_write(m,0x2088,(1<<11)|3);assert(r1d_packet(m,0x35,p+1,16,&mem)<0);}
        else assert(r1d_packet(m,0x29,p,17,&mem)<0);
        r1d_stats(m,&pixels,&errors);assert(!pixels && errors==1);
    }
    /* Literal complete records, including inactive attributes that Mesa's
     * general glVertex4f producer keeps. Nonzero normals/secondary colour
     * and two different texture layouts must not move primary colour. */
    for(unsigned truncated=0;truncated<2;truncated++) {
        configure(m,r200);
        unsigned stride=r200?18:15, fmt=r200?0x6843:0x800443c9;
        uint32_t p[56]={0}; p[0]=fmt; p[1]=0x00030034;
        for(unsigned i=0;i<3;i++) {
            uint32_t *v=p+2+i*stride;
            for(unsigned j=0;j<stride;j++)v[j]=0x3f800000;
            v[0]=i==1?0x41000000:0;v[1]=i==2?0x41000000:0;v[2]=0;
            v[7]=0xff123456; /* XYZW, N[3], packed colour */
        }
        int result;
        if(r200){r1d_write(m,0x2088,fmt);r1d_write(m,0x208c,0x22);
            result=r1d_packet(m,0x35,p+1,1+3*stride-truncated,&mem);}
        else result=r1d_packet(m,0x29,p,2+3*stride-truncated,&mem);
        r1d_stats(m,&pixels,&errors);
        assert(truncated ? result<0 && !pixels && errors==1 : !result && pixels==28 && !errors);
        assert(framebuffer[9]==(truncated?0x7a7a7a7a:0xff123456));
    }
    for(unsigned bad_state=0;bad_state<2;bad_state++) {
        clip_setup(m,r200);
        if(bad_state) r1d_write(m,0x1d98,0x7f800000); /* viewport scale */
        else {r1d_write(m,0x2200,r200?0x80:0);r1d_write(m,0x2204,0x7fc00000);}
        uint32_t p[]={0x80000009,0x00030234,
            0xbf800000,0xbf800000,0,0x3f800000,0xffffffff,
            0x3f800000,0xbf800000,0,0x3f800000,0xffffffff,
            0xbf800000,0x3f800000,0,0x3f800000,0xffffffff};
        if(r200){r1d_write(m,0x2088,(1<<11)|3);assert(r1d_packet(m,0x35,p+1,16,&mem)<0);}
        else assert(r1d_packet(m,0x29,p,17,&mem)<0);
        r1d_stats(m,&pixels,&errors);assert(!pixels && errors==1);
    }
}
static void raster_precision(struct r1d *m, int r200)
{
    const struct r3d_mem mem = {NULL, gpu};
    /* Raw vertices straddle the eighth-pixel truncation boundary. Literal
     * row masks are hand derived from pixel centers and the open diagonal,
     * independent of the model's edge or coordinate conversion routines. */
    static const unsigned masks[][8] = {
        {0x7f,0x3f,0x1f,0x0f,0x07,0x03,0x01,0},
        {0,0x7e,0x3e,0x1e,0x0e,0x06,0x02,0}
    };
    for (unsigned side = 0; side < 2; side++) for (unsigned reverse = 0; reverse < 2; reverse++) {
        configure(m, r200);
        float origin = side ? .6875f : .5625f;
        uint32_t p[] = {8, 0x00030034,
            float_bits(origin),float_bits(origin),0xffabcdef,
            float_bits(origin+7),float_bits(origin),0xffabcdef,
            float_bits(origin),float_bits(origin+7),0xffabcdef};
        if (reverse) for (unsigned k = 0; k < 3; k++) { uint32_t t=p[5+k]; p[5+k]=p[8+k]; p[8+k]=t; }
        if (r200) { r1d_write(m,0x2088,1u<<11); assert(!r1d_packet(m,0x35,p+1,10,&mem)); }
        else assert(!r1d_packet(m,0x29,p,11,&mem));
        for (unsigned y=0;y<8;y++) for (unsigned x=0;x<8;x++)
            assert(framebuffer[y*8+x] == ((masks[side][y] & (1u<<x)) ? 0xffabcdef : 0x7a7a7a7a));
        assert(r1d_states(m) & R1D_RASTER);
    }
    /* Every named setup precision and rounding selector, exactly halfway
     * between two representable X values. Independently known parity at
     * x=1.5 determines whether the left-edge pixel is included. */
    for (unsigned precision=0;precision<4;precision++) for(unsigned rounding=0;rounding<4;rounding++) {
        configure(m,r200);
        r1d_write(m,0x1c4c,0x08000a1e|(precision<<30)|(rounding<<28));
        float x=1.5f+(float)(1u<<precision)/32;
        uint32_t p[]={8,0x00030034,float_bits(x),0,0xff123456,0x40e00000,0,0xff123456,
                      float_bits(x),0x40e00000,0xff123456};
        if(r200){r1d_write(m,0x2088,1u<<11);assert(!r1d_packet(m,0x35,p+1,10,&mem));}
        else assert(!r1d_packet(m,0x29,p,11,&mem));
        int included=rounding==0 || (rounding==2 && precision!=3) || (rounding==3 && precision==3);
        assert(framebuffer[9]==(included?0xff123456:0x7a7a7a7a));
    }
    /* Culling, flat last-vertex colour and inclusive scissor endpoints.
     * Reverse winding must choose the opposite cull result. */
    for (unsigned reverse=0;reverse<2;reverse++) for (unsigned face=0;face<2;face++) {
        configure(m,r200);
        unsigned setup=0x480005de; /* no cull, flat RGB/alpha, last vertex */
        setup &= ~(3u << (face ? 3 : 1));
        r1d_write(m,0x1c4c,setup);
        uint32_t p[]={8,0x00030034,0,0,0xffff0000,0x41000000,0,0xff00ff00,0,0x41000000,0xff0000ff};
        if(reverse) for(unsigned k=0;k<3;k++){uint32_t t=p[5+k];p[5+k]=p[8+k];p[8+k]=t;}
        if(r200){r1d_write(m,0x2088,1u<<11);assert(!r1d_packet(m,0x35,p+1,10,&mem));}
        else assert(!r1d_packet(m,0x29,p,11,&mem));
        assert(framebuffer[9] == (reverse!=face ? 0x7a7a7a7a : reverse ? 0xff00ff00 : 0xff0000ff));
    }
    configure(m,r200);
    r1d_write(m,r200?0x1c50:0x1c38,2);
    r1d_write(m,0x26c0,0x00020002);r1d_write(m,0x1c44,0x00040004);
    solid(m,r200,0xff112233,0);
    for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++)
        assert(framebuffer[y*8+x] == (x>=2 && y>=2 && x<=4 && y<=4 && x+y<7 ? 0xff112233:0x7a7a7a7a));
    assert(r1d_states(m)&R1D_SCISSOR);
    /* Exact tie and its adjacent binary32 values around half depth. The
     * stored low integer, not a normalized float tolerance, is the oracle. */
    static const uint32_t z[]={0x3effffff,0x3f000000,0x3f000001};
    static const unsigned values[][3]={{32767,32768,32768},{8388607,8388608,8388608}};
    for(unsigned zcpp=2;zcpp<=4;zcpp+=2)for(unsigned i=0;i<3;i++){
        configure(m,r200);memset(depthbuffer,0,sizeof(depthbuffer));
        r1d_write(m,0x1c3c,(6<<10)|0x100);r1d_write(m,0x1c24,0x300000);r1d_write(m,0x1c28,256/zcpp);
        r1d_write(m,0x1c2c,(zcpp==2?0:2)|(7<<4)|(1u<<30));
        solid(m,r200,0xffabcdef,z[i]);
        unsigned at=(unsigned)r1d_surface_offset(zcpp,256,0,1,r200,1,1),got=0;
        memcpy(&got,(unsigned char*)depthbuffer+at,zcpp);
        assert(got==values[zcpp==4][i]);
    }
}
static void surface_addresses(void)
{
    /* Manually expanded XOR address bits, including macro row/bank flips.
     * Expected addresses are not obtained from the imported helper. */
    static const unsigned samples[][5] = {
        /* x, y, linear, macro, macro+micro (pitch 512, cpp 4) */
        {0, 0, 0, 0, 0}, {1, 0, 4, 4, 4}, {16, 0, 64, 128, 768},
        {32, 0, 128, 768, 3072}, {64, 0, 256, 3072, 4096},
        {0, 1, 512, 64, 16}, {0, 2, 1024, 256, 64},
        {0, 4, 2048, 1152, 256}, {0, 8, 4096, 4608, 1152},
        {0, 16, 8192, 8192, 8704}
    };
    for (unsigned i = 0; i < sizeof(samples) / sizeof(samples[0]); i++) {
        const unsigned *s = samples[i];
        assert(r1d_surface_offset(4, 512, 0, 0, 0, s[0], s[1]) == s[2]);
        assert(r1d_surface_offset(4, 512, 1, 0, 0, s[0], s[1]) == s[3]);
        assert(r1d_surface_offset(4, 512, 3, 0, 1, s[0], s[1]) == s[4]);
    }
    for (unsigned flags = 0; flags < 4; flags++) {
        unsigned char seen[8192] = {0};
        for (unsigned y = 0; y < 64; y++) for (unsigned x = 0; x < 128; x++) {
            int64_t at = r1d_surface_offset(4, 512, flags, 0, 0, x, y);
            assert(at >= 0 && at < 32768 && !(at & 3) && !seen[at / 4]++);
        }
    }
    /* Two-byte pixels: each low X bit must select a distinct halfword.
     * Independent golden addresses include both previously colliding pairs,
     * both bank XORs and row/tile boundaries (pitch 256). */
    static const unsigned halfwords[][4] = {
        /* x, y, macro, macro+micro */
        {0, 0, 0, 0}, {1, 0, 2, 2}, {4, 0, 8, 8}, {8, 0, 16, 32},
        {15, 0, 30, 46}, {16, 0, 32, 128}, {31, 0, 62, 174},
        {32, 0, 128, 768}, {64, 0, 768, 3072},
        {0, 1, 64, 16}, {0, 2, 256, 64}, {0, 4, 1152, 256},
        {0, 8, 2560, 1152}, {0, 16, 4096, 4608}
    };
    for (unsigned i = 0; i < sizeof(halfwords) / sizeof(halfwords[0]); i++) {
        const unsigned *s = halfwords[i];
        assert(r1d_surface_offset(2, 256, 1, 0, 0, s[0], s[1]) == s[2]);
        assert(r1d_surface_offset(2, 256, 3, 0, 0, s[0], s[1]) == s[3]);
    }
    for (unsigned cpp = 2; cpp <= 4; cpp += 2)
        for (unsigned pitch = 256; pitch <= 2048; pitch *= 2)
            for (unsigned flags = 0; flags < 4; flags++)
                for (unsigned depth = 0; depth < 2; depth++)
                    for (unsigned r200 = 0; r200 < 2; r200++) {
                        unsigned char seen[131072] = {0};
                        for (unsigned y = 0; y < 64; y++) for (unsigned x = 0; x < pitch / cpp; x++) {
                            int64_t at = r1d_surface_offset(cpp, pitch, flags, depth, r200, x, y);
                            assert(at >= 0 && at + cpp <= pitch * 64 && !(at % cpp));
                            for (unsigned byte = 0; byte < cpp; byte++) {
                                if (seen[at + byte]) fprintf(stderr, "alias cpp=%u pitch=%u flags=%u depth=%u r200=%u x=%u y=%u at=%lld\n",
                                    cpp, pitch, flags, depth, r200, x, y, (long long)at);
                                assert(!seen[at + byte]++);
                            }
                        }
                    }
    assert(r1d_surface_offset(4, 512, 3, 1, 1, 1, 1) == 12);
    assert(r1d_surface_offset(2, 512, 3, 1, 1, 1, 1) == 6);
    assert(r1d_surface_offset(2, 256, 3, 1, 1, 64, 0) == 2048);
    assert(r1d_surface_offset(2, 256, 3, 1, 1, 0, 16) == 6144);
    assert(r1d_surface_offset(2, 512, 3, 1, 1, 0, 16) == 10240);
    /* Odd numbers of 128-byte depth tiles take the other bank-parity
     * branch. Check those independently of the DDX's 256-byte alignment. */
    assert(r1d_surface_offset(2, 128, 3, 1, 1, 0, 16) == 2048);
    assert(r1d_surface_offset(2, 128, 3, 1, 1, 0, 32) == 4096);
    assert(r1d_surface_offset(2, 384, 3, 1, 1, 0, 16) == 6144);
    for (unsigned cpp = 2; cpp <= 4; cpp += 2)
        for (unsigned pitch = 128; pitch < 1024; pitch += 256) {
            unsigned char seen[65536] = {0};
            for (unsigned y = 0; y < 64; y++) for (unsigned x = 0; x < pitch / cpp; x++) {
                int64_t at = r1d_surface_offset(cpp, pitch, 3, 1, 1, x, y);
                assert(at >= 0 && at + cpp <= pitch * 64 && !(at % cpp));
                for (unsigned byte = 0; byte < cpp; byte++) assert(!seen[at + byte]++);
            }
        }
    assert(r1d_surface_offset(4, 511, 1, 0, 0, 0, 0) < 0);
    assert(r1d_surface_offset(4, 512, 1, 0, 0, 128, 0) < 0);
}
int main(void)
{
    surface_addresses();
    struct r1d *m = r1d_create(); assert(m);
    r200_texture_passthrough(m);
    const struct r3d_mem mem = {NULL, gpu};
    for (int r200 = 0; r200 < 2; r200++) {
        fragments(m, r200);
        raster_precision(m, r200);
        texture_precision(m, r200);
        texture_combiners(m, r200);
        clipping_and_primitives(m, r200);
        configure(m, r200);
        uint32_t p[] = {8, 0x00030034,
            0, 0, 0xffff0000, 0x41000000, 0, 0xff00ff00, 0, 0x41000000, 0xff0000ff};
        if (r200) {
            r1d_write(m, 0x2088, 1 << 11);
            assert(!r1d_packet(m, 0x35, p + 1, 10, &mem));
        } else assert(!r1d_packet(m, 0x29, p, 11, &mem));
        assert(framebuffer[1 * 8 + 1] == 0xff9f3030 && framebuffer[7 * 8 + 7] == 0x7a7a7a7a);
        configure(m, r200); r1d_write(m, 0x1c48, 64 | (1u << 16));
        if (r200) { r1d_write(m, 0x2088, 1 << 11); assert(!r1d_packet(m, 0x35, p + 1, 10, &mem)); }
        else assert(!r1d_packet(m, 0x29, p, 11, &mem));
        assert(framebuffer[17] == 0xff9f3030 && framebuffer[9] == 0x7a7a7a7a);
        unsigned pixels, errors; r1d_stats(m, &pixels, &errors); assert(pixels && !errors);
        configure(m, r200); p[1] |= 0x40; /* packed RGBA order swaps R/B */
        if (r200) {
            r1d_write(m, 0x2088, 1 << 11);
            assert(!r1d_packet(m, 0x35, p + 1, 10, &mem));
        } else assert(!r1d_packet(m, 0x29, p, 11, &mem));
        assert(framebuffer[1 * 8 + 1] == 0xff30309f);
        if (!r200) {
            configure(m, 0); p[1] &= ~0x40u;
            p[2] = p[3] = p[6] = p[8] = 0xbf800000; p[5] = p[9] = 0x3f800000;
            r1d_write(m, 0x1c4c, 0x49000a1e);
            r1d_write(m, 0x1d98, 0x40800000); r1d_write(m, 0x1d9c, 0x40800000);
            r1d_write(m, 0x1da0, 0x40800000); r1d_write(m, 0x1da4, 0x40800000);
            assert(!r1d_packet(m, 0x29, p, 11, &mem) && framebuffer[1 * 8 + 1] == 0xff9f3030);
        }
        configure(m, r200);
        for (unsigned i = 0; i < 64; i++) texture[i] = 0xff000000u | (i * 197);
        texture_replace(m,r200);
        r1d_write(m, r200 ? 0x2c04 : 0x1c58, 0x86);
        r1d_write(m, r200 ? 0x2c0c : 0x1d04, 0x00070007);
        r1d_write(m, r200 ? 0x2c10 : 0x1d08, 0);
        r1d_write(m, r200 ? 0x2d00 : 0x1c5c, 0x200000);
        uint32_t rectangle[] = {0x80, 0x00030038,
            0, 0x41000000, 0, 0x3f800000,
            0x41000000, 0x41000000, 0x3f800000, 0x3f800000,
            0x41000000, 0, 0x3f800000, 0};
        if (r200) {
            r1d_write(m, 0x2088, 0); r1d_write(m, 0x208c, 2);
            assert(!r1d_packet(m, 0x35, rectangle + 1, 13, &mem));
        } else assert(!r1d_packet(m, 0x29, rectangle, 14, &mem));
        assert(!memcmp(framebuffer, texture, 64 * 4));
        r1d_stats(m, &pixels, &errors); assert(pixels == 64 && !errors); /* shared edge once */
        /* Raw macro-tiled source, known row offsets; linear destination. */
        static const unsigned rows[] = {0, 64, 256, 320, 1152, 1216, 1408, 1472};
        uint32_t expected[64];
        for (unsigned i = 0; i < 64; i++) expected[i] = 0xff000000u | (i * 197);
        memset(texture, 0x6b, sizeof(texture));
        for (unsigned y = 0; y < 8; y++) memcpy((unsigned char *)texture + rows[y], expected + y * 8, 32);
        r1d_write(m, r200 ? 0x2c10 : 0x1d08, 224);
        r1d_write(m, r200 ? 0x2d00 : 0x1c5c, 0x200004);
        if (r200) assert(!r1d_packet(m, 0x35, rectangle + 1, 13, &mem));
        else assert(!r1d_packet(m, 0x29, rectangle, 14, &mem));
        assert(!memcmp(framebuffer, expected, sizeof(expected)));
        /* Texture format 5 is ARGB4444; colour format 15 is ARGB4444.
         * Texture format 15 is compressed DXT45 and must never be treated
         * as an uncompressed halfword. Copy all three 16-bit formats with
         * independent packed inputs and padded source rows. */
        for (unsigned tf = 3; tf <= 5; tf++) {
            configure(m, r200); memset(texture, 0x6b, sizeof(texture));
            for (unsigned y = 0; y < 8; y++) for (unsigned x = 0; x < 8; x++)
                ((uint16_t *)texture)[y * 16 + x] = (uint16_t)((y * 8 + x) * 317 + 19);
            r1d_write(m, 0x1c3c, (tf == 5 ? 15 : tf) << 10);
            texture_replace(m,r200);
            r1d_write(m, r200 ? 0x2c04 : 0x1c58, 0xc0 | tf);
            r1d_write(m, r200 ? 0x2c0c : 0x1d04, 0x00070007);
            r1d_write(m, r200 ? 0x2c10 : 0x1d08, 0);
            r1d_write(m, r200 ? 0x2d00 : 0x1c5c, 0x200000);
            if (r200) { r1d_write(m, 0x208c, 2); assert(!r1d_packet(m, 0x35, rectangle + 1, 13, &mem)); }
            else assert(!r1d_packet(m, 0x29, rectangle, 14, &mem));
            for (unsigned y = 0; y < 8; y++) for (unsigned x = 0; x < 8; x++)
                assert(((uint16_t *)framebuffer)[y * 8 + x] == (uint16_t)((y * 8 + x) * 317 + 19));
        }
        assert(r1d_packet(m, 0x99, p, 1, &mem) < 0);
        r1d_stats(m, &pixels, &errors); assert(errors == 1);
        configure(m, r200);
        r1d_write(m, 0x1c48, 0);
        uint32_t bad_pitch[] = {8, 0x00030034, 0,0,0xffffffff,0x41000000,0,0xffffffff,0,0x41000000,0xffffffff};
        if (r200) { r1d_write(m,0x2088,1u<<11); assert(r1d_packet(m,0x35,bad_pitch+1,10,&mem)<0); }
        else assert(r1d_packet(m,0x29,bad_pitch,11,&mem)<0);
        configure(m,r200);
        uint32_t short_array = 2;
        assert(r1d_packet(m, 0x2f, &short_array, 1, &mem) < 0);
    }
    r1d_destroy(m);
    puts("classic model: RGB565/1555/4444/8888, Z16/Z24 compare/write mask, S8 fail/zfail/zpass ops, alpha compare, blend/logic masks; fixed-grid coverage/rounding, cull/flat/scissor and exact depth ties; six-plane/negative-W clipping, clipped varyings, fan/strip winding; texture wrap/border/linear/MIN-MAG/STRQ, all units/routes, nine formats, six combiners/complement/scale/stages; raw tiling, shared edges and bad packets PASS");
    return 0;
}
