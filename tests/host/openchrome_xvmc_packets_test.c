/* Literal MPEG register/framing oracle for both complete upstream packers.
 * Acceptance is packet evidence; no MPEG pixels or decoder completion is faked.
 * SPDX-License-Identifier: MIT */
#include "via_xvmc_packets.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

struct write { uint32_t reg, value; };
struct rig {
    bool pro, fail_alloc, reenter, idle_error, read_error;
    unsigned idles;
    unsigned pci_batches;
    uint32_t control, address, hqv;
    unsigned live, batches, fail_at, count;
    struct chrome_xvmc_packets *encoder;
    struct write *writes;
};
static void *allocate(void *ctx, size_t bytes)
{ struct rig *r = ctx; if (r->fail_alloc) return NULL; void *p = malloc(bytes); if (p) r->live++; return p; }
static void release(void *ctx, void *p)
{ struct rig *r = ctx; assert(p && r->live); r->live--; free(p); }
static void write_word(struct rig *r, uint32_t reg, uint32_t value)
{
    assert(r->count < 100000 && (reg < 0x60 || (reg >= 0xc00 && reg <= 0xcff) ||
        (reg >= 0x3c0 && reg <= 0x3fc) || (reg >= 0x13c0 && reg <= 0x13fc)) && !(reg & 3));
    r->writes[r->count++] = (struct write){reg, value};
    if(reg==(r->pro?0x13c0:0x3c0))r->control=value;
    if(reg==(r->pro?0x13c4:0x3c4))r->address=value;
    if(reg==(r->pro?0x13d0:0x3d0))r->hqv=value;
}
static int submit(void *ctx, const uint32_t *p, unsigned count, unsigned flags, bool pci)
{
    struct rig *r = ctx; assert(count && count <= 8192 && !(flags & ~14u)); r->batches++;
    if (pci) { assert(!r->pro && (flags & 4)); r->pci_batches++; }
    if (r->reenter) {
        struct chrome_xvmc_matrices state;
        chrome_xvmc_matrices_init(&state);
        assert(chrome_xvmc_packets_restore_matrices(r->encoder, &state) == -16);
        assert(chrome_xvmc_packets_save_matrices(r->encoder, &state) == -16);
        assert(chrome_xvmc_packets_reset(r->encoder) == -16);
        assert(chrome_xvmc_packets_video_address(r->encoder,0x100000,0x118000,0x110000,256)==-16);
        assert(chrome_xvmc_packets_video_flip(r->encoder,3,false)==-16);
        assert(chrome_xvmc_packets_flush(r->encoder) == -16);
        assert(chrome_xvmc_packets_slice(r->encoder, p, 4, 0) == -16);
        chrome_xvmc_packets_destroy(r->encoder); assert(r->live == 1);
    }
    if (r->batches == r->fail_at) return -5;
    for (unsigned i = 0; i < count;) {
        if (!r->pro || (p[i] & 0xfffff000u) == 0xf0000000u) {
            assert((p[i] & 0xfffff000u) == 0xf0000000u && count - i >= 2);
            write_word(r, (p[i] & 0xfffu) * 4, p[i+1]); i += 2;
        } else {
            assert(count - i >= 4 && !(i & 3));
            uint32_t head = p[i], words = p[i+1];
            bool five = (head & 0xffff0000u) == 0xfe040000u;
            assert(five || head == 0xfe050000u);
            assert(p[i+2] == (five ? 0x00f50000u : 0x00f60000u) && !p[i+3]);
            i += 4;
            unsigned length = five ? words : words * 2; assert(length <= count - i);
            if (five) {
                assert((head & 65535) == 0xca0);
                for (unsigned j = 0; j < length; j++) write_word(r, 0xca0, p[i+j]);
            } else {
                for (unsigned j = 0; j < length; j += 2) write_word(r, p[i+j], p[i+j+1]);
            }
            i += length;
            while (i & 3) { assert(i < count && !p[i]); i++; }
        }
    }
    return 0;
}
static int idle(void *ctx)
{
    struct rig *r = ctx;r->idles++;
    if (r->reenter) {
        assert(chrome_xvmc_packets_reset(r->encoder)==-16);
        assert(chrome_xvmc_packets_flush(r->encoder)==-16);
        chrome_xvmc_packets_destroy(r->encoder);assert(r->live==1);
    }
    return r->idle_error ? -5 : 0;
}
static int read_register(void *ctx,uint32_t offset,uint32_t *value)
{
    struct rig *r=ctx;
    if(r->reenter) {
        assert(chrome_xvmc_packets_reset(r->encoder)==-16);
        chrome_xvmc_packets_destroy(r->encoder);assert(r->live==1);
    }
    if(r->read_error)return -5;
    assert(offset==(r->pro?0x13c0:0x3c0) || offset==(r->pro?0x13c4:0x3c4) || offset==0x3d0);
    *value=offset==(r->pro?0x13c0:0x3c0)?r->control:offset==0x3d0?r->hqv:r->address;return 0;
}
static void begin(struct rig *r, bool pro)
{
    memset(r, 0, sizeof(*r)); r->pro = pro; r->writes = calloc(100000, sizeof(*r->writes)); assert(r->writes);
    struct chrome_xvmc_packet_io io = {r, allocate, release, submit, idle, read_register};
    r->fail_alloc = true; assert(!chrome_xvmc_packets_create(pro, &io) && !r->live);
    r->fail_alloc = false; r->encoder = chrome_xvmc_packets_create(pro, &io); assert(r->encoder && r->live == 1);
}
static void end(struct rig *r)
{ chrome_xvmc_packets_destroy(r->encoder); assert(!r->live); free(r->writes); }
static void expect(struct rig *r, unsigned *index, uint32_t reg, uint32_t value)
{
    if (*index < r->count && (r->writes[*index].reg != reg || r->writes[*index].value != value))
        fprintf(stderr,"packet %u pro=%u: got %x=%x, expected %x=%x\n",*index,r->pro,
                r->writes[*index].reg,r->writes[*index].value,reg,value);
    assert(*index < r->count && r->writes[*index].reg == reg && r->writes[*index].value == value); (*index)++;
}
static void reset_test(bool pro)
{
    struct rig r; begin(&r, pro); assert(!chrome_xvmc_packets_reset(r.encoder));
    assert(!chrome_xvmc_packets_flush(r.encoder)); unsigned i = 0;
    if (pro) {
        expect(&r, &i, 0xcf0, 0);
        for (unsigned j = 0; j < 6; j++) {
            expect(&r, &i, 0xcc0, 0); expect(&r, &i, 0xc0c, 0x63);
            for (unsigned k = 0xc10; k < 0xc20; k += 4) expect(&r, &i, k, 0);
        }
        expect(&r, &i, 0xc0c, 0x1c3);
        for (unsigned k = 0xc10; k < 0xc20; k += 4) expect(&r, &i, k, 0);
        for (unsigned j = 0; j < 19; j++) expect(&r, &i, 0xc08, 0);
        expect(&r, &i, 0xc98, 0x400000);
        for (unsigned j = 0; j < 6; j++) {
            expect(&r, &i, 0xcc0, 0); expect(&r, &i, 0xc0c, 0x1e3);
            for (unsigned k = 0xc10; k < 0xc20; k += 4) expect(&r, &i, k, 0);
        }
        expect(&r, &i, 0xcf0, 0);
    } else {
        for (unsigned j = 0; j < 14; j++) expect(&r, &i, 0xc08, 0);
        expect(&r, &i, 0xc98, 0x400000);
        for (unsigned j = 0; j < 6; j++) {
            expect(&r, &i, 0xc0c, 0x63);
            for (unsigned k = 0xc10; k < 0xc20; k += 4) expect(&r, &i, k, 0);
        }
        expect(&r, &i, 0xc0c, 0xe3);
        for (unsigned k = 0xc10; k < 0xc20; k += 4) expect(&r, &i, k, 0);
    }
    assert(i == r.count); end(&r);
}
static XvMCMpegControl control(void)
{
    XvMCMpegControl c = {.BVMV_range=7, .BHMV_range=6, .FVMV_range=5, .FHMV_range=4,
        .picture_structure=XVMC_FRAME_PICTURE, .picture_coding_type=XVMC_I_PICTURE,
        .mpeg_coding=XVMC_MPEG_2, .intra_dc_precision=2,
        .flags=XVMC_PROGRESSIVE_SEQUENCE | XVMC_PRED_DCT_FRAME | XVMC_TOP_FIELD_FIRST |
            XVMC_ALTERNATE_SCAN | XVMC_CONCEALMENT_MOTION_VECTORS | XVMC_Q_SCALE_TYPE | XVMC_INTRA_VLC_FORMAT};
    return c;
}
static void fill_test(bool pro)
{
    struct rig r; begin(&r,pro);
    assert(chrome_xvmc_packets_fill(r.encoder,0x180003,64,0,8,0xa5)==-22);
    assert(chrome_xvmc_packets_fill(r.encoder,0x180003,63,9,8,0xa5)==-22);
    assert(chrome_xvmc_packets_fill(r.encoder,0x180003,64,65537,8,0xa5)==-22);
    assert(chrome_xvmc_packets_fill(r.encoder,0xfffffff0u,64,9,8,0xa5)==-22);
    assert(!chrome_xvmc_packets_flush(r.encoder) && !r.batches);
    assert(!chrome_xvmc_packets_fill(r.encoder,0x180003,64,9,8,0xa5));
    assert(!chrome_xvmc_packets_flush(r.encoder));unsigned i=0;
    expect(&r,&i,0x004,0);
    expect(&r,&i,0x018,0xa5);
    expect(&r,&i,0x030,0);
    expect(&r,&i,0x034,0x180000>>3);
    expect(&r,&i,0x038,0x80080008);
    expect(&r,&i,0x008,0);
    expect(&r,&i,0x00c,3);
    expect(&r,&i,0x010,0x00070008);
    expect(&r,&i,0x000,0xf0002001);
    assert(i==r.count && r.batches==1);
    r.fail_at=2;
    assert(!chrome_xvmc_packets_fill(r.encoder,0x180003,64,9,8,0xa5));
    assert(chrome_xvmc_packets_flush(r.encoder)==-5);
    assert(chrome_xvmc_packets_fill(r.encoder,0x180003,64,9,8,0xa5)==-5 && r.batches==2);
    end(&r);
}
static void copy_test(bool pro)
{
    struct rig r; begin(&r,pro);
    assert(chrome_xvmc_packets_copy(r.encoder,0x100003,64,0x180007,96,0,8)==-22);
    assert(chrome_xvmc_packets_copy(r.encoder,0x100003,64,0x180007,95,9,8)==-22);
    assert(chrome_xvmc_packets_copy(r.encoder,0x10003f,64,0x180007,96,40,8)==-22);
    assert(chrome_xvmc_packets_copy(r.encoder,0xfffffff0,64,0x180007,96,9,8)==-22);
    assert(!chrome_xvmc_packets_flush(r.encoder) && !r.batches);
    assert(!chrome_xvmc_packets_copy(r.encoder,0x100003,64,0x180007,96,9,8));
    assert(!chrome_xvmc_packets_flush(r.encoder));unsigned i=0;
    expect(&r,&i,0x004,0); expect(&r,&i,0x02c,0);
    expect(&r,&i,0x030,0x100000>>3); expect(&r,&i,0x034,0x180000>>3);
    expect(&r,&i,0x038,0x800c0008); expect(&r,&i,0x008,3); expect(&r,&i,0x00c,7);
    expect(&r,&i,0x010,0x00070008); expect(&r,&i,0x000,0xcc000001);
    assert(i==r.count && r.batches==1 && !r.pci_batches);end(&r);
}
static void palette_test(bool pro)
{
    for(unsigned ia44=0;ia44<2;ia44++) {
        struct rig r;begin(&r,pro);uint32_t palette[16];
        for(unsigned j=0;j<16;j++)palette[j]=0xfdeca000u+j;
        assert(chrome_xvmc_packets_subpicture(r.encoder,0x180003,64,ia44,palette)==-22);
        assert(chrome_xvmc_packets_subpicture(r.encoder,0x180000,8192,ia44,palette)==-22);
        assert(chrome_xvmc_packets_subpicture(r.encoder,0x180000,63,ia44,palette)==-22);
        assert(chrome_xvmc_packets_subpicture(r.encoder,0x180000,64,ia44,NULL)==-22);
        assert(!chrome_xvmc_packets_flush(r.encoder) && !r.batches && !r.idles);
        r.reenter=true;
        assert(!chrome_xvmc_packets_subpicture(r.encoder,0x180000,64,ia44,palette));
        assert(!chrome_xvmc_packets_flush(r.encoder));unsigned i=0,base=pro?0x1000:0;
        for(unsigned j=0;j<16;j++)expect(&r,&i,base+0x3c8,palette[j]);
        expect(&r,&i,base+0x3c4,0x180000);expect(&r,&i,base+0x3c0,(ia44?0x30000:0x10000)|64);
        assert(i==r.count && r.batches==1 && r.idles==(unsigned)pro && r.pci_batches==(unsigned)!pro);
        r.fail_at=2;
        assert(!chrome_xvmc_packets_subpicture(r.encoder,0x180000,64,ia44,palette));
        assert(chrome_xvmc_packets_flush(r.encoder)==-5);
        assert(chrome_xvmc_packets_subpicture(r.encoder,0x180000,64,ia44,palette)==-5 && r.batches==2);
        end(&r);
    }
    if(pro) {
        struct rig r;begin(&r,true);uint32_t palette[16]={0};r.idle_error=true;
        assert(chrome_xvmc_packets_subpicture(r.encoder,0x180000,64,false,palette)==-5);
        assert(chrome_xvmc_packets_flush(r.encoder)==-5 && !r.batches && !r.count && r.idles==1);
        end(&r);
    }
}
static void subpicture_off_test(bool pro)
{
    struct rig r;begin(&r,pro);r.reenter=true;r.control=0x9a536742;r.address=0x180000;
    bool selected=false;assert(!chrome_xvmc_packets_subpicture_selected(r.encoder,0x180000,&selected) && selected);
    assert(!chrome_xvmc_packets_subpicture_selected(r.encoder,0x190000,&selected) && !selected);
    assert(!chrome_xvmc_packets_subpicture_off(r.encoder));
    assert(!chrome_xvmc_packets_flush(r.encoder));unsigned i=0;
    expect(&r,&i,pro?0x13c0:0x3c0,0x9a526742);
    assert(i==r.count && r.batches==1 && r.pci_batches==(unsigned)!pro);
    assert(!chrome_xvmc_packets_subpicture_selected(r.encoder,0x180000,&selected) && !selected);
    assert(!chrome_xvmc_packets_subpicture_disabled(r.encoder,&selected) && selected);
    end(&r);begin(&r,pro);r.read_error=true;
    assert(chrome_xvmc_packets_subpicture_off(r.encoder)==-5);
    assert(chrome_xvmc_packets_flush(r.encoder)==-5 && !r.batches);end(&r);
}
static void picture_test(bool pro)
{
    struct rig r; begin(&r, pro); unsigned i = 0;
    assert(!chrome_xvmc_packets_stride(r.encoder, 736));
    for (unsigned j = 0; j < 3; j++) assert(!chrome_xvmc_packets_surface(r.encoder, j,
        0x100000 + j*0x100000, 0x158000 + j*0x100000, 0x140000 + j*0x100000));
    XvMCMpegControl c = control();
    assert(!chrome_xvmc_packets_picture(r.encoder, 720, 480, &c, NULL));
    assert(!chrome_xvmc_packets_flush(r.encoder));
    expect(&r, &i, 0xc50, 0x002e005c);
    for (unsigned j = 0; j < 3; j++) {
        if (pro) {
            expect(&r, &i, 0xc28+j*8, (0x100000+j*0x100000)/8);
            expect(&r, &i, 0xc2c+j*8, (0x140000+j*0x100000)/8);
        } else {
            expect(&r, &i, 0xc20+j*12, (0x100000+j*0x100000)/8);
            expect(&r, &i, 0xc24+j*12, (0x158000+j*0x100000)/8);
            expect(&r, &i, 0xc28+j*12, (0x140000+j*0x100000)/8);
        }
    }
    expect(&r, &i, 0xc00, 0x5c); expect(&r, &i, 0xc5c, 0);
    static const unsigned char intra[] = {
        8,16,19,22,26,27,29,34,16,16,22,24,27,29,34,37,19,22,26,27,29,34,34,38,22,22,26,27,29,34,37,40,
        22,26,27,29,32,35,40,48,26,27,29,32,35,40,48,58,26,27,29,34,38,46,56,69,27,29,35,38,46,56,69,83};
    for (unsigned j = 0; j < 64; j += 4) expect(&r, &i, 0xc60,
        (uint32_t)intra[j] | (uint32_t)intra[j+1]<<8 | (uint32_t)intra[j+2]<<16 | (uint32_t)intra[j+3]<<24);
    expect(&r, &i, 0xc5c, 1);
    for (unsigned j = 0; j < 16; j++) expect(&r, &i, 0xc60, 0x10101010);
    expect(&r, &i, 0xc90, 0x00b5c546);
    expect(&r, &i, 0xc94, 0x0105b06b);
    expect(&r, &i, 0xc98, 0x00a67654); assert(i == r.count);
    r.count = 0;
    assert(!chrome_xvmc_packets_picture(r.encoder, 720, 480, &c, NULL));
    assert(!chrome_xvmc_packets_flush(r.encoder)); assert(r.count == 4); /* already loaded */
    XvMCQMatrix matrix; memset(&matrix, 0xff, sizeof(matrix)); r.count = 0;
    assert(!chrome_xvmc_packets_picture(r.encoder, 720, 480, &c, &matrix));
    assert(!chrome_xvmc_packets_flush(r.encoder)); assert(r.count == 72);
    for (unsigned j = 0; j < r.count; j++) if (r.writes[j].reg == 0xc60) assert(r.writes[j].value == UINT32_MAX);
    for(unsigned slot=0;slot<4;slot++) {
        memset(&matrix,0,sizeof(matrix));
        unsigned char *tables[]={matrix.intra_quantiser_matrix,matrix.non_intra_quantiser_matrix,
            matrix.chroma_intra_quantiser_matrix,matrix.chroma_non_intra_quantiser_matrix};
        matrix.load_intra_quantiser_matrix=slot==0;
        matrix.load_non_intra_quantiser_matrix=slot==1;
        matrix.load_chroma_intra_quantiser_matrix=slot==2;
        matrix.load_chroma_non_intra_quantiser_matrix=slot==3;
        for(unsigned j=0;j<64;j++)tables[slot][j]=(unsigned char)(slot*61+j*7+0x81);
        r.count=0;i=0;
        assert(!chrome_xvmc_packets_picture(r.encoder,720,480,&c,&matrix));
        assert(!chrome_xvmc_packets_flush(r.encoder));
        expect(&r,&i,0xc00,0x5c);expect(&r,&i,0xc5c,slot);
        for(unsigned j=0;j<64;j+=4) {
            uint32_t word=0;
            for(unsigned k=0;k<4;k++)word|=(uint32_t)(unsigned char)(slot*61+(j+k)*7+0x81)<<(k*8);
            expect(&r,&i,0xc60,word);
        }
        expect(&r,&i,0xc90,0x00b5c546);expect(&r,&i,0xc94,0x0105b06b);expect(&r,&i,0xc98,0x00a67654);
        assert(i==r.count && i==21);
        memset(&matrix,0,sizeof(matrix));r.count=0;
        assert(!chrome_xvmc_packets_picture(r.encoder,720,480,&c,&matrix));
        assert(!chrome_xvmc_packets_flush(r.encoder) && r.count==4);
    }
    end(&r);
}
static void persistent_matrices(bool pro)
{
    struct chrome_xvmc_matrices state, saved, defaults;
    chrome_xvmc_matrices_init(&state); defaults = state;
    assert(state.intra_quantiser_matrix[0] == 8 && state.intra_quantiser_matrix[63] == 83);
    for (unsigned i = 0; i < 64; i++) assert(state.non_intra_quantiser_matrix[i] == 16 &&
        !state.chroma_intra_quantiser_matrix[i] && !state.chroma_non_intra_quantiser_matrix[i]);
    assert(chrome_xvmc_matrices_load(NULL, NULL) == -22);
    assert(chrome_xvmc_matrices_load(&state, NULL) == -22 && !memcmp(&state, &defaults, sizeof(state)));
    for (unsigned slot = 0; slot < 4; slot++) {
        XvMCQMatrix matrix = {0};
        int *flags[] = {&matrix.load_intra_quantiser_matrix, &matrix.load_non_intra_quantiser_matrix,
            &matrix.load_chroma_intra_quantiser_matrix, &matrix.load_chroma_non_intra_quantiser_matrix};
        unsigned char *tables[] = {matrix.intra_quantiser_matrix, matrix.non_intra_quantiser_matrix,
            matrix.chroma_intra_quantiser_matrix, matrix.chroma_non_intra_quantiser_matrix};
        *flags[slot] = 1;
        for (unsigned i = 0; i < 64; i++) tables[slot][i] = (unsigned char)(0x81 + 7*i + slot*61);
        assert(!chrome_xvmc_matrices_load(&state, &matrix));
    }
    /* Each new encoder starts in another decoder context. It must upload
     * the retained luma tables even when the previous encoder loaded them. */
    for (unsigned cycle = 0; cycle < 3; cycle++) {
        struct rig r; begin(&r, pro);
        assert(chrome_xvmc_packets_restore_matrices(r.encoder, NULL) == -22);
        assert(!chrome_xvmc_packets_save_matrices(r.encoder, &saved));
        assert(!memcmp(&saved, &defaults, sizeof(saved)));
        state.intraLoaded = state.nonIntraLoaded = 1;
        assert(!chrome_xvmc_packets_restore_matrices(r.encoder, &state));
        XvMCMpegControl c = control();
        assert(!chrome_xvmc_packets_picture(r.encoder, 720, 480, &c, NULL));
        assert(chrome_xvmc_packets_restore_matrices(r.encoder, &defaults) == -16);
        r.reenter = true;
        assert(!chrome_xvmc_packets_flush(r.encoder));
        unsigned i = 0;
        expect(&r, &i, 0xc00, 0x5c);
        for (unsigned slot = 0; slot < 4; slot++) {
            expect(&r, &i, 0xc5c, slot);
            for (unsigned j = 0; j < 64; j += 4) {
                uint32_t word = 0;
                for (unsigned k = 0; k < 4; k++) word |=
                    (uint32_t)(unsigned char)(0x81 + (j+k)*7 + slot*61) << (k*8);
                expect(&r, &i, 0xc60, word);
            }
        }
        expect(&r, &i, 0xc90, 0x00b5c546);
        expect(&r, &i, 0xc94, 0x0105b06b);
        expect(&r, &i, 0xc98, 0x00a67654);
        assert(i == r.count);
        assert(!chrome_xvmc_packets_save_matrices(r.encoder, &saved));
        assert(!memcmp(saved.intra_quantiser_matrix, state.intra_quantiser_matrix, 64));
        assert(!memcmp(saved.non_intra_quantiser_matrix, state.non_intra_quantiser_matrix, 64));
        assert(!memcmp(saved.chroma_intra_quantiser_matrix, state.chroma_intra_quantiser_matrix, 64));
        assert(!memcmp(saved.chroma_non_intra_quantiser_matrix, state.chroma_non_intra_quantiser_matrix, 64));
        end(&r);
    }
    struct rig r; begin(&r, pro); r.fail_at = 1;
    assert(!chrome_xvmc_packets_restore_matrices(r.encoder, &state));
    XvMCMpegControl c = control();
    assert(!chrome_xvmc_packets_picture(r.encoder, 720, 480, &c, NULL));
    assert(chrome_xvmc_packets_flush(r.encoder) == -5);
    saved = defaults;
    assert(chrome_xvmc_packets_save_matrices(r.encoder, &saved) == -5 && !memcmp(&saved, &defaults, sizeof(saved)));
    assert(chrome_xvmc_packets_restore_matrices(r.encoder, &state) == -5);
    end(&r);
}
static void slices(bool pro)
{
    static const unsigned sizes[] = {1,2,3,4,5,6,7,8,15,16,32751,32752,32753,32767,32768,32769,65539};
    for (unsigned t = 0; t < sizeof(sizes)/sizeof(sizes[0]); t++) for (unsigned code = 0; code < 2; code++) {
        struct rig r; begin(&r, pro); unsigned n = sizes[t];
        /* Exactly n readable bytes at an unaligned address. ASan redzones
         * catch the original full-word partial-tail read. */
        unsigned char *allocation = malloc(n+1); assert(allocation); unsigned char *data = allocation+1;
        for (unsigned j = 0; j < n; j++) data[j] = (unsigned char)(j*31+0xa5);
        if(n>=16) {
            /* Command-looking words inside a counted slice remain data. */
            const unsigned char opaque[]={0x00,0x00,0x05,0xfe, 0xa0,0x0c,0x04,0xfe,
                0x10,0x03,0x00,0xf0, 0x00,0x00,0xf6,0x00};
            memcpy(data,opaque,sizeof(opaque));
        }
        uint32_t start = code ? 0x17010000 : 0;
        assert(!chrome_xvmc_packets_slice(r.encoder, data, n, start));
        assert(!chrome_xvmc_packets_flush(r.encoder)); unsigned i = 0;
        expect(&r, &i, 0xc9c, ((n+3)&~3u)+8+(code?4:0));
        if (code) expect(&r, &i, 0xca0, start);
        for (unsigned j = 0; j < n; j += 4) {
            uint32_t word = 0;
            for (unsigned k = 0; k < 4 && j+k < n; k++) word |= (uint32_t)data[j+k]<<(k*8);
            expect(&r, &i, 0xca0, word);
        }
        expect(&r, &i, 0xca0, 0); expect(&r, &i, 0xca0, 0); assert(i == r.count);
        free(allocation); end(&r);
    }
}
static void failures(bool pro)
{
    assert(!chrome_xvmc_packets_create(pro, NULL)); chrome_xvmc_packets_destroy(NULL);
    assert(chrome_xvmc_packets_reset(NULL) == -22);
    struct rig r; begin(&r, pro); XvMCMpegControl c = control();
    assert(chrome_xvmc_packets_stride(r.encoder, 0) == -22);
    assert(chrome_xvmc_packets_stride(r.encoder, 33) == -22);
    assert(chrome_xvmc_packets_stride(r.encoder, UINT32_MAX) == -22);
    assert(chrome_xvmc_packets_surface(r.encoder, 3, 0, 0, 0) == -22);
    assert(chrome_xvmc_packets_surface(r.encoder, 0, 1, 0, 0) == -22);
    assert(chrome_xvmc_packets_picture(r.encoder, 0, 480, &c, NULL) == -22);
    assert(chrome_xvmc_packets_picture(r.encoder, UINT32_MAX, 480, &c, NULL) == -22);
    assert(chrome_xvmc_packets_picture(r.encoder, 4096, 480, &c, NULL) == -22);
    assert(chrome_xvmc_packets_picture(r.encoder, 720, UINT32_MAX, &c, NULL) == -22);
    assert(chrome_xvmc_packets_picture(r.encoder, 720, 480, NULL, NULL) == -22);
    c.picture_structure = 0; assert(chrome_xvmc_packets_picture(r.encoder, 720, 480, &c, NULL) == -22);
    c = control(); c.FVMV_range = 16; assert(chrome_xvmc_packets_picture(r.encoder, 720, 480, &c, NULL) == -22);
    assert(chrome_xvmc_packets_slice(r.encoder, NULL, 1, 0) == -22);
    assert(chrome_xvmc_packets_slice(r.encoder, &c, 0, 0) == -22);
    assert(chrome_xvmc_packets_slice(r.encoder, &c, SIZE_MAX, 0) == -22);
    assert(!chrome_xvmc_packets_flush(r.encoder) && !r.batches);
    r.reenter = true; assert(!chrome_xvmc_packets_reset(r.encoder));
    assert(!chrome_xvmc_packets_flush(r.encoder)); r.reenter = false;
    end(&r);
    for (unsigned fail = 1; fail <= 4; fail++) {
        begin(&r, pro); r.fail_at = fail;
        unsigned n = 160003; unsigned char *data = malloc(n); assert(data); memset(data, 0xa5, n);
        int error = chrome_xvmc_packets_slice(r.encoder, data, n, 0x17010000);
        if (!error) error = chrome_xvmc_packets_flush(r.encoder);
        assert(error == -5 && r.batches == fail);
        assert(chrome_xvmc_packets_reset(r.encoder) == -5);
        assert(chrome_xvmc_packets_stride(r.encoder, 736) == -5);
        assert(chrome_xvmc_packets_surface(r.encoder, 0, 0, 0, 0) == -5);
        assert(chrome_xvmc_packets_picture(r.encoder, 720, 480, &c, NULL) == -5);
        assert(chrome_xvmc_packets_slice(r.encoder, data, 1, 0) == -5);
        assert(chrome_xvmc_packets_flush(r.encoder) == -5 && r.batches == fail);
        free(data); end(&r);
    }
}
static void video_test(bool pro)
{
    for (unsigned field=1;field<=3;field++) for (unsigned progressive=0;progressive<2;progressive++) {
        struct rig r;begin(&r,pro);r.reenter=true;
        assert(!chrome_xvmc_packets_video_address(r.encoder,0x100000,0x118000,0x110000,256));
        assert(!chrome_xvmc_packets_video_flip(r.encoder,field,progressive));
        assert(!chrome_xvmc_packets_flush(r.encoder));unsigned i=0;
        if(pro) {
            expect(&r,&i,0x13d4,0x100000);expect(&r,&i,0x13d8,0x110000);expect(&r,&i,0x13f8,256);
            uint32_t mask=field==3?0:field==1?0x170000:0x170020;
            /* Pro's original path ignores progressiveSequence, and enables
             * triple buffering/deblocking for a frame. Literal oracle. */
            if(field==3) {
                expect(&r,&i,0x13d4,0x30100000);expect(&r,&i,0x13d8,0x98110000);
                expect(&r,&i,0x13dc,0x0c080000);
            } else expect(&r,&i,0x13dc,0);
            expect(&r,&i,0x13d0,0xcc008090|mask);assert(r.idles==4);
        } else {
            expect(&r,&i,0x3d4,0x100000);expect(&r,&i,0x3d8,0x118000);expect(&r,&i,0x3dc,0x110000);
            uint32_t mask=field==3?0x8011:field==1?0x178011:0x178031;
            if(progressive)mask&=~0x100000u;
            expect(&r,&i,0x3d0,mask);assert(r.pci_batches==1);
        }
        assert(i==r.count);end(&r);
    }
    struct rig r;begin(&r,pro);
    assert(chrome_xvmc_packets_video_address(r.encoder,1,0,0,256)==-22);
    assert(chrome_xvmc_packets_video_address(r.encoder,0,0,0,0)==-22);
    assert(chrome_xvmc_packets_video_flip(r.encoder,0,false)==-22);
    assert(!r.batches);end(&r);
    begin(&r,pro);r.fail_at=1;
    int error=chrome_xvmc_packets_video_address(r.encoder,0x100000,0x118000,0x110000,256);
    if(!error)error=chrome_xvmc_packets_flush(r.encoder);
    assert(error==-5 && r.batches==1);
    assert(chrome_xvmc_packets_video_flip(r.encoder,3,true)==-5);end(&r);
    if(pro) {
        begin(&r,pro);r.idle_error=true;
        assert(chrome_xvmc_packets_video_address(r.encoder,0x100000,0x118000,0x110000,256)==-5 && !r.batches);
        end(&r);
    } else {
        begin(&r,pro);r.read_error=true;
        assert(!chrome_xvmc_packets_video_address(r.encoder,0x100000,0x118000,0x110000,256));
        assert(chrome_xvmc_packets_video_flip(r.encoder,3,false)==-5 && !r.batches);
        end(&r);
    }
}
int main(void)
{
    for (unsigned pro = 0; pro < 2; pro++) { reset_test(pro); picture_test(pro); persistent_matrices(pro); slices(pro); failures(pro); fill_test(pro); copy_test(pro); palette_test(pro); subpicture_off_test(pro); video_test(pro); }
    puts("OpenChrome MPEG packets: normal/Pro reset, references, matrices, slices, boundaries and failure retention PASS");
    return 0;
}
