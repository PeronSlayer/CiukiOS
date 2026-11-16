/* Literal golden sequence from RE046-B/Mesa/DRM, not producer helpers.
 * The fixed fixture allocates color=801000, Z=807000, texture=fc0000,
 * linear=80b000. Completion WAIT/event words are checked by transport tests.
 * SPDX-License-Identifier: GPL-2.0-only */
static void probe2_destination3d(void)
{
    /* Literal physical offsets, independent of production/model helpers.
     * Include all four probe points and both sides of subtile/tile edges. */
    static const struct { unsigned bytes,pitch,x,y,offset; } points[]={
        {4,256,0,0,0x0000}, {4,256,7,7,0x00fc},
        {4,256,8,0,0x0100}, {4,256,0,8,0x0400},
        {4,256,8,8,0x0500}, {4,256,31,15,0x07fc},
        {4,256,32,0,0x0800}, {4,256,0,16,0x1000},
        {4,256,16,16,0x1200}, {4,256,48,12,0x0e80},
        {4,256,12,48,0x3110}, {4,256,63,63,0x3ffc},
        /* The old probe's first three offsets address these other pixels. */
        {4,256,0,18,0x1040}, {4,256,48,10,0x0e40},
        {4,256,4,49,0x3030},
        {2,128,7,7,0x007e}, {2,128,8,0,0x0080},
        {2,128,0,8,0x0400}, {2,128,63,15,0x07fe},
        {2,128,0,16,0x0800}, {2,128,16,16,0x0900},
        {2,128,48,12,0x0740}, {2,128,12,48,0x1888},
        {2,256,64,0,0x0800}, {2,256,0,16,0x1000},
    };
    for (unsigned i=0;i<ARRAY_SIZE(points);i++)
        CHECK(destination3d(0x801000,points[i].pitch,points[i].bytes,
            points[i].x,points[i].y)==0x801000+points[i].offset);

    /* Walk physical storage sequentially rather than recomputing an
     * address expression: tile rows/columns, subtile rows/columns, pixels.
     * Cover every destination pixel at 16/32 bpp and two physical pitches. */
    for (unsigned bytes=2;bytes<=4;bytes+=2) for (unsigned tiles=2;tiles<=4;tiles+=2) {
        unsigned offset=0,tile_width=128/bytes;
        for (unsigned ty=0;ty<4;ty++) for (unsigned tx=0;tx<tiles;tx++)
            for (unsigned sy=0;sy<2;sy++) for (unsigned sx=0;sx<tile_width/8;sx++)
                for (unsigned y=0;y<8;y++) for (unsigned x=0;x<8;x++) {
                    CHECK(destination3d(0x801000,tiles*128,bytes,
                        tx*tile_width+sx*8+x,ty*16+sy*8+y)==0x801000+offset);
                    offset+=bytes;
                }
        CHECK(offset==tiles*4*2048);
    }
    puts("probe2 destination subtiles: 25 literal offsets, 16/32-bpp physical traversal at two pitches PASS");
}
static void probe2_copy_roles3d(void)
{
    /* Both img20/img23 payloads put destination first. The vendor puts
     * source first. Compare both old headers with a literal EXA stream. */
    for (unsigned bytes=2;bytes<=4;bytes+=2) {
        prepare(bytes*8);
        gpu3d=(struct savage3d_device){.heap={0x800000,sizeof(ram3d)}};
        probe_capture3d=false; probe_fault3d=corruption3d=0;
        memset(ram3d,0,sizeof(ram3d));
        uint32_t legacy[]={0x4bcc14c0,0x80b000,bytes==2 ? 0x10100040 : 0x10200040,
            0x801000,bytes==2 ? 0x11100040 : 0x11200040,0,0,0x00400040};
        store3d(0x807000,0xbfff,2);
        for (unsigned round=0;round<3;round++) {
            for (unsigned y=0;y<64;y++) for (unsigned x=0;x<64;x++) {
                uint32_t value=bytes==2 ? 0x8000u|(y<<7)|x : 0xff000000u|(y<<16)|(x<<8)|(x^y);
                store3d(destination3d(0x801000,64*bytes,bytes,x,y),value,bytes);
            }
            if (round<2) {
                legacy[0]=round ? 0x4bcc0d40 : 0x4bcc14c0;
                memcpy(batch3d,legacy,sizeof(legacy)); need3d=8;
                interpret3d();
            } else {
                uint32_t regs[]={0x960400e2,legacy[1],legacy[2],legacy[3],legacy[4]};
                memcpy(batch3d,regs,sizeof(regs)); need3d=5; interpret3d();
                uint32_t copy[]={0x4bcc0900,0,0,0x00400040};
                memcpy(batch3d,copy,sizeof(copy)); need3d=4; interpret3d();
                CHECK(m.reg[0x8170/4]==0x80b000 && m.reg[0x8174/4]==legacy[2] &&
                    m.reg[0x8178/4]==0x801000 && m.reg[0x817c/4]==legacy[4]);
            }
            for (unsigned y=0;y<64;y++) for (unsigned x=0;x<64;x++) {
                uint32_t value=round==2 ? (bytes==2 ? 0x8000u|(y<<7)|x : 0xff000000u|(y<<16)|(x<<8)|(x^y)) : 0;
                CHECK(load3d(destination3d(0x801000,64*bytes,bytes,x,y),bytes)==value);
                CHECK(load3d(0x80b000+(y*64+x)*bytes,bytes)==value);
            }
            CHECK(load3d(0x807000,2)==0xbfff);
        }
        finish();
    }
    puts("BCI copy roles: img20 and img23 erase source; explicit EXA descriptors preserve/copy all 4096 asymmetric pixels at 16/32 bpp, depth unchanged PASS");
}
static void probe2_no_texture3d(void)
{
    struct render3d_resource *r[R3D_REFS]={0};
    r[0]=&scratch3d.contexts[0].resources[0]; r[3]=&scratch3d.contexts[0].resources[3];
    struct render3d_request q={.flags=R3D_CLEAR_COLOR|R3D_COPY,.count=3};
    q.vertices[0]=(struct render3d_vertex){8<<16,8<<16,16384,65536,0xff4080c0,0,0};
    q.vertices[1]=(struct render3d_vertex){56<<16,8<<16,16384,65536,0xff4080c0,0,0};
    q.vertices[2]=(struct render3d_vertex){8<<16,56<<16,16384,65536,0xff4080c0,0,0};
    const struct render3d_backend *b=savage3d_backend();
    CHECK(!b->enter(&gpu3d));
    CHECK(!b->execute(&gpu3d,&q,r));
    b->leave(&gpu3d);
    CHECK(m.reg[0x485a8/4]==0x60000000); /* both units and blend loop off */
    CHECK(m.reg[0x4859c/4]==0x00850405 && m.reg[0x485a0/4]==0x00870407);
    CHECK(m.reg[0x48584/4]==0xc4000010 && m.reg[0x485d4/4]==0x80000007);
    CHECK(m.reg[0x485dc/4]==0x80100202); /* XRGB8888, bit 7 clear */
    CHECK(load3d(destination3d(0x801000,256,4,16,16),4)==0xff4080c0);
    CHECK(load3d(0x80b000+(16*64+16)*4,4)==0xff4080c0);
    puts("probe2 texture/depth disable: literal NoTexMap selectors and untextured color/copy PASS");
    r[0]->kind=R3D_COLOR565; r[3]->kind=R3D_LINEAR565;
    /* A different physical layout needs fresh guards, as a newly created
     * production resource would. The canonical shadows stay ARGB8888. */
    r[0]->resident=r[3]->resident=false;
    gpu3d.color565_qualified=true;
    CHECK(!b->layout(&gpu3d,r[0]) && !b->layout(&gpu3d,r[3]));
    CHECK(!b->enter(&gpu3d));
    CHECK(!b->execute(&gpu3d,&q,r));
    b->leave(&gpu3d);
    CHECK(m.reg[0x485dc/4]==0x00100201); /* bit 31 clear, width 1 tile */
    CHECK(load3d(destination3d(0x801000,128,2,16,16),2)==0x4418);
    CHECK(load3d(0x80b000+(16*64+16)*2,2)==0x4418);
    r[0]->kind=R3D_COLOR; r[3]->kind=R3D_LINEAR_COLOR;
    gpu3d.color565_qualified=false;
    CHECK(!b->layout(&gpu3d,r[0]) && !b->layout(&gpu3d,r[3]));
    puts("probe2 RGB565 draw: literal DPF=0, 64-pixel tile, packed 4418 color/copy PASS");
}
static void probe2_golden3d(void)
{
    probe2_copy_roles3d();
    static const unsigned sizes[25]={[0]=2,[1]=6,[2]=6,[20]=22,[21]=5,[22]=4,[23]=2,[24]=5};
    static const uint32_t golden[][22]={
        {0x960100d7,0xffffffff},
        {0x4bcc8c00,0x801000,0x11200040,0,0,0x00400040},
        {0x4bcc8c00,0x807000,0x11100040,0,0,0x00400040},
        {0x9601001e,0xcc000010},
        {0x96010020,0x00250040}, /* fx-t34: dMax 0 for a non-mipmapped sampler (Mesa texmem.c 1267-1271) */
        {0x96010021,0x0025f040},
        {0x96010022,0x00fc0002},
        {0x96010023,0x00801002},
        {0x96010024,0x00110011},
        {0x96010025,0x00870407},
        {0x96010027,0x62000345},
        {0x96010030,0},
        {0x96010031,0x000ffff7},
        {0x96010032,0x80000024},
        {0x96010033,0x0200100e},
        {0x96010034,0x80100202},
        {0x96010035,0x00000800},
        {0x96010036,0x0403f03f},
        {0x96010037,0x00001818},
        {0x96010038,0x4f000000},
        {0x800300c8,0x40f00000,0x40f40000,0x3f3fffc0,0x3f800000,0xffffffff,0,0,
                    0x425e0000,0x40f40000,0x3f3fffc0,0x3f800000,0xffffffff,0x3f800000,0,
                    0x40f00000,0x425e8000,0x3f3fffc0,0x3f800000,0xffffffff,0,0x3f800000},
        {0x960400e2,0x80b000,0x10200040,0x801000,0x11200040},
        {0x4bcc0900,0,0,0x00400040},
        {0x960100d7,0xffffffff},
        /* Upstream SetGBD_PM: linear/block-write disabled (0x10),
         * Bpp=32, stride=128, offset=0; PBD/SBD have no GBD bit 0. */
        {0x960400e2,0,0x10200080,0,0x10200080},
    };
    CHECK(ARRAY_SIZE(sizes)==ARRAY_SIZE(golden));
    probe_capture3d=true;
    backend3d(0,false);
    probe_capture3d=false;
    CHECK(probe_packets3d==ARRAY_SIZE(golden));
    for (unsigned i=0;i<ARRAY_SIZE(golden);i++) {
        unsigned size=sizes[i] ? sizes[i] : 2;
        CHECK(probe_sizes3d[i]==size);
        for (unsigned j=0;j<size;j++) {
            if (probe_stream3d[i][j]!=golden[i][j])
                fprintf(stderr,"probe2 golden packet=%u word=%u expected=%08x actual=%08x\n",
                    i,j,golden[i][j],probe_stream3d[i][j]);
            CHECK(probe_stream3d[i][j]==golden[i][j]);
        }
    }
    const struct savage3d_evidence *v=&gpu3d.evidence;
    CHECK(!memcmp(v->copy_words,golden[21],5*4) && !memcmp(v->copy_words+5,golden[22],4*4));
    CHECK(v->state_count==17 && v->vertex_count==22 && v->sample_count==4);
    for (unsigned i=0;i<17;i++) CHECK(v->state[i]==golden[i+3][1]);
    CHECK(!memcmp(v->vertex,golden[20],sizeof(v->vertex)));
    CHECK(v->bases[0]==0x801000 && v->bases[1]==0x807000 && v->bases[2]==0xfc0000 && v->bases[3]==0x80b000);
    CHECK(v->texture[0]==0xff4080c0 && v->texture[1]==0xff4080c0 && v->texture[2]==0xffc04080 && v->texture[3]==0xffc04080);
    static const char *const stages[]={"before_clear","after_clear","after_draw","after_copy"};
    for (unsigned i=0;i<4;i++) {
        const struct savage3d_probe_sample *s=&v->samples[i];
        CHECK(!strcmp(s->stage,stages[i]) && s->valid==7 && !s->error && s->us<1000);
        CHECK((s->status&test_engine.fifo_mask)==0);
        /* DDX attachment proves idle without emitting the old owner's
         * qualification event. Later samples follow actual 3D fences. */
        CHECK(i ? s->event!=0 : s->event==0);
        CHECK(s->tile_color==0xc0220040 && s->tile_depth==0x801201c0);
        for (unsigned j=0;j<4;j++) CHECK(s->color[j]==s->physical_color[j]);
    }
    CHECK(v->samples[1].color[0]==0 && v->samples[1].depth[0]==0);
    CHECK(v->samples[2].color[0]==0xff4080c0 && v->samples[2].depth[0]==49151);
    CHECK(v->samples[2].copy[0]==v->samples[0].copy[0]);
    CHECK(v->samples[3].copy[0]==0xff4080c0 && v->samples[3].copy[1]==0xffc04080);
    CHECK(!v->samples[3].color[3] && !v->samples[3].copy[3] && !v->samples[3].depth[3]);
    for (unsigned i=0;i<3;i++) CHECK(v->results[i].valid && !v->results[i].failures && v->results[i].depth==16384);
    puts("probe2 literal 25-packet minimum, 17 states, 22 vertex words, four idle staged samples PASS");
}
static void probe2_decisions3d(void)
{
    probe_color_bias3d=1; backend3d(0,false);
    probe_color_bias3d=-1; backend3d(0,false);
    probe_color_bias3d=2; backend3d(0,false);
    probe_color_bias3d=-2; backend3d(0,false);
    probe_color_bias3d=0;
    probe_color_bias3d=3; backend3d(0,false);
    probe_color_bias3d=-3; backend3d(0,false);
    probe_color_bias3d=0; probe_img23_colors3d=true; backend3d(0,false);
    probe_img23_colors3d=false;
    puts("minimum precision: +/-1/2/3 and img23 4181c3/c34082 admitted, three rounds and exact COPY PASS");
    probe_color_bias3d=4; backend3d(0,false);
    probe_color_bias3d=-4; backend3d(0,false);
    probe_color_bias3d=0;
    puts("minimum precision: +/-4 refused despite exact COPY; zero-colour regressions follow PASS");
    black_texture3d=true;
    backend3d(0,false);
    sweep_expire3d=true;
    backend3d(0,false);
    sweep_expire3d=false; sweep_seed_expire3d=true;
    backend3d(0,false);
    sweep_seed_expire3d=black_texture3d=false;
    black_texture3d=sweep_bit7_works3d=true;
    backend3d(0,false);
    sweep_bit7_expire3d=true;
    backend3d(0,false);
    sweep_bit7_expire3d=false; sweep_reset_fail3d=true;
    backend3d(0,false);
    sweep_reset_fail3d=false;
    black_texture3d=sweep_bit7_works3d=sweep_bit7_expire3d=false;
    static const struct { unsigned fault,round,mask; } table[]={
        {7,1,SAVAGE3D_CHECK_COLOR|SAVAGE3D_CHECK_COPY},
        {8,1,SAVAGE3D_CHECK_COPY|SAVAGE3D_CHECK_FULL_COPY},
        {9,1,SAVAGE3D_CHECK_DEPTH},
        {10,1,SAVAGE3D_CHECK_OUTSIDE_COLOR},
        {11,1,SAVAGE3D_CHECK_OUTSIDE_DEPTH},
        {12,1,SAVAGE3D_CHECK_EDGE},
        {13,1,SAVAGE3D_CHECK_FULL_COPY},
        {14,1,SAVAGE3D_CHECK_COLOR|SAVAGE3D_CHECK_FULL_COPY},
        {15,2,SAVAGE3D_CHECK_DEPTH},
        {16,3,SAVAGE3D_CHECK_GOURAUD},
    };
    for (unsigned n=0;n<ARRAY_SIZE(table);n++) {
        backend3d(table[n].fault,false);
        const struct savage3d_evidence *v=&gpu3d.evidence;
        for (unsigned i=0;i<3;i++) {
            CHECK(v->results[i].valid==(i<table[n].round));
            CHECK(v->results[i].failures==(i+1==table[n].round ? table[n].mask : 0));
        }
        CHECK(!gpu3d.qualified && !gpu3d.minimum_round && gpu3d.refused && gpu3d.contained && gpu3d.failed_phase==7);
        if (table[n].fault==8) {
            CHECK(v->samples[2].color[0]==0xff4080c0 && v->samples[3].color[0]==0xff4080c0 && !v->samples[3].copy[0]);
            CHECK(v->results[0].color==0x4080c0 && !v->results[0].copy);
            CHECK(gpu3d.expected==0x4080c0 && !gpu3d.actual);
        }
        if (table[n].fault==14) {
            CHECK(v->samples[2].color[0]==0xff4080c0 && !v->samples[3].color[0] && v->samples[3].copy[0]==0xff4080c0);
            CHECK(!v->results[0].color && v->results[0].copy==0x4080c0);
            CHECK(gpu3d.expected==0x4080c0 && !gpu3d.actual);
        }
    }
    puts("probe2 decision table: color/copy/depth/edge/outside/full-copy/LESS/Gouraud failures, independent stages and containment PASS");
    for (unsigned fault=17;fault<=18;fault++) {
        backend3d(fault,false);
        const struct savage3d_evidence *v=&gpu3d.evidence;
        CHECK(v->sample_count==1 && v->samples[0].error==(fault==17 ? -ETIMEDOUT : -EIO));
        CHECK(!v->results[0].valid && !gpu3d.dirty && !gpu3d.qualified && !gpu3d.minimum_round);
        CHECK(gpu3d.failed_phase==2 && !v->state_count && !v->vertex_count && !count3d);
    }
    puts("probe2 sample deadline/tile-write refusal: partial validity, restored mapping, no draw or admission PASS");
}
static void probe2_subtiles3d(void)
{
    /* Every texel of a 64x32 ARGB image: two by two 32x16 tiles,
     * each with four by two row-major 8x8 subtiles (Mesa tileInfo_pro). */
    for (unsigned y=0;y<32;y++) for (unsigned x=0;x<64;x++) {
        unsigned tile=(y/16)*2+x/32,subtile=(y/8%2)*4+x/8%4;
        uint32_t off=UINT32_MAX;
        CHECK(!savage3d_texture_offset(64,32,x,y,&off));
        CHECK(off==tile*2048+subtile*256+(y%8)*32+(x%8)*4);
    }
    puts("probe2 SuperSavage 8x8 texture subtiles: all 2048 offsets and tile boundaries PASS");
}
