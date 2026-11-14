/* fx-pif Font page "TrueType": the production glyph builder and text
 * composer (apps/dosbox/textfont.h) with the production libfont, the pinned
 * FreeType and the shipped Liberation Mono (assets/fonts/liberation).
 * argv[1]: the face; argv[2]: an optional folder for the composed frame.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../apps/dosbox/textfont.h"
#include "../../../apps/dosbox/oem.h"

/* Code page 437, 80h-FFh (apps/dosbox/clipboard.h db_cp437). */
static const uint16_t upper[128]={
    0x00c7,0x00fc,0x00e9,0x00e2,0x00e4,0x00e0,0x00e5,0x00e7,0x00ea,0x00eb,0x00e8,0x00ef,0x00ee,0x00ec,0x00c4,0x00c5,
    0x00c9,0x00e6,0x00c6,0x00f4,0x00f6,0x00f2,0x00fb,0x00f9,0x00ff,0x00d6,0x00dc,0x00a2,0x00a3,0x00a5,0x20a7,0x0192,
    0x00e1,0x00ed,0x00f3,0x00fa,0x00f1,0x00d1,0x00aa,0x00ba,0x00bf,0x2310,0x00ac,0x00bd,0x00bc,0x00a1,0x00ab,0x00bb,
    0x2591,0x2592,0x2593,0x2502,0x2524,0x2561,0x2562,0x2556,0x2555,0x2563,0x2551,0x2557,0x255d,0x255c,0x255b,0x2510,
    0x2514,0x2534,0x252c,0x251c,0x2500,0x253c,0x255e,0x255f,0x255a,0x2554,0x2569,0x2566,0x2560,0x2550,0x256c,0x2567,
    0x2568,0x2564,0x2565,0x2559,0x2558,0x2552,0x2553,0x256b,0x256a,0x2518,0x250c,0x2588,0x2584,0x258c,0x2590,0x2580,
    0x03b1,0x00df,0x0393,0x03c0,0x03a3,0x03c3,0x00b5,0x03c4,0x03a6,0x0398,0x03a9,0x03b4,0x221e,0x03c6,0x03b5,0x2229,
    0x2261,0x00b1,0x2265,0x2264,0x2320,0x2321,0x00f7,0x2248,0x00b0,0x2219,0x00b7,0x221a,0x207f,0x00b2,0x25a0,0x00a0};
static unsigned covered(const struct db_glyphs *g, unsigned b)
{ unsigned n=0; for (unsigned y=0;y<g->ch;y++) for (unsigned x=0;x<g->cw;x++) n+=g->coverage[b][y*DB_GLYPH_W+x]>=128; return n; }
static unsigned inked(const struct db_glyphs *g, unsigned b)
{ unsigned n=0; for (unsigned y=0;y<g->ch;y++) for (unsigned x=0;x<g->cw;x++) n+=g->coverage[b][y*DB_GLYPH_W+x]>=32; return n; }
static int row_full(const struct db_glyphs *g, unsigned b)
{
    for (unsigned y=0;y<g->ch;y++) { unsigned x=0; while (x<g->cw && g->coverage[b][y*DB_GLYPH_W+x]>=64) x++; if (x==g->cw) return 1; }
    return 0;
}
static uint32_t guest[640*480], out[640*480];
static uint8_t cells[80*25];
int main(int argc, char **argv)
{
    assert(argc>=2);
    struct ciuki_font_face *face; assert(!ciuki_font_open(argv[1],&face));
    static struct db_glyphs g;
    /* 80 x 25 with the VGA's 16 scan lines, 80 x 50 (8), 40 x 25 (16 wide). */
    static const unsigned sizes[][2]={{8,16},{8,8},{16,16},{8,14}};
    for (unsigned s=0;s<4;s++) {
        assert(!db_glyphs_build(&g,face,sizes[s][0],sizes[s][1],upper) && g.ready);
        for (unsigned b='A';b<='Z';b++) assert(sizes[s][1]>=14 ? covered(&g,b)>=8u : inked(&g,b)>=4u);
        assert(!covered(&g,' ') && !covered(&g,0) && !covered(&g,0xFF));          /* blanks */
        for (unsigned b=0;b<256;b++) assert(covered(&g,0xDB)>=covered(&g,b));       /* the full block covers the most */
        if (g.cw==8 && g.ch>=14) assert(covered(&g,0xDB)>=g.cw*g.ch*3/4);
        /* Where the face's advance fills the cell (80 columns, 16 lines: the VGA),
         * horizontal lines meet their neighbours; narrower faces are centred. */
        if (g.cw==8 && g.ch==16) assert(row_full(&g,0xC4) && row_full(&g,0xC2) && row_full(&g,0xC5));
        assert(inked(&g,0x01) && inked(&g,0x03) && inked(&g,0x7F) && inked(&g,0xE1) && inked(&g,0xB0));   /* light shade is faint */
        /* The upper half block covers the top of the cell, the lower half its foot. */
        unsigned top=0,bottom=0;
        for (unsigned y=0;y<g.ch;y++) for (unsigned x=0;x<g.cw;x++) {
            if (g.coverage[0xDF][y*DB_GLYPH_W+x]>=128) top+=y<g.ch/2;
            if (g.coverage[0xDC][y*DB_GLYPH_W+x]>=128) bottom+=y>=g.ch/2;
        }
        assert(top && bottom && top>=covered(&g,0xDF)*3/4 && bottom>=covered(&g,0xDC)*3/4);
    }
    /* Italian CP850-only uppercase vowels select their real glyphs too.
     * CP437 deliberately has box-drawing glyphs at these byte positions. */
    assert(!db_glyphs_build(&g,face,8,16,db_cp850));
    const unsigned char italian[]={0x85,0x8a,0x82,0x8d,0xa1,0x95,0xa2,0x97,0xa3,
                                   0xb7,0xd4,0x90,0xde,0xe3,0xeb,0xae,0xaf};
    for(unsigned i=0;i<sizeof(italian);i++) {
        unsigned code=italian[i],glyph;
        assert(!ciuki_font_lookup(face,db_cp850[code-128],&glyph) && glyph);
        assert(inked(&g,code));
    }
    /* A text screen: grey on blue, a yellow word on red, the cursor. */
    assert(!db_glyphs_build(&g,face,8,16,upper));
    for (unsigned i=0;i<640*480;i++) guest[i]=0x0000AA;
    for (unsigned y=0;y<40;y++) for (unsigned x=0;x<640;x++) guest[y*640+x]=0;   /* the margins of a 400-line mode */
    memset(cells,' ',sizeof(cells));
    const char *line="C:\\>DIR /W  \xC9\xCD\xCD\xBB Ciuki \x03";
    memcpy(cells,line,strlen(line));
    for (unsigned c=0;c<16;c++) for (unsigned y=0;y<16;y++) for (unsigned x=0;x<8;x++)
        guest[(40+y)*640+c*8+x]=(y>=3 && y<13 && (x+y)%3==0) ? 0xAAAAAA : 0x0000AA;   /* some raster ink per cell */
    for (unsigned c=17;c<22;c++) for (unsigned y=0;y<16;y++) for (unsigned x=0;x<8;x++)
        guest[(40+y)*640+c*8+x]=(y>=4 && y<12 && x%2) ? 0xFFFF55 : 0xAA0000;
    for (unsigned y=14;y<16;y++) for (unsigned x=0;x<8;x++) guest[(40+y)*640+23*8+x]=0xAAAAAA;   /* cursor after the text */
    assert(!db_text_compose(&g,guest,cells,80,25,out));
    unsigned ink=0,bad=0;
    for (unsigned y=40;y<56;y++) for (unsigned x=0;x<16*8;x++) {
        uint32_t c=out[y*640+x]; if (c==0x0000AA) continue;
        unsigned r=(c>>16)&255,gr=(c>>8)&255,b=c&255; ink++;
        if (!(r==gr && b>=r)) bad++;            /* grey blended over blue only */
    }
    assert(ink>100 && !bad);
    for (unsigned c=17;c<22;c++) { unsigned yellow=0; for (unsigned y=40;y<56;y++) for (unsigned x=0;x<8;x++) {
        uint32_t px=out[y*640+c*8+x]; yellow+=((px>>8)&255)>=0xC0; assert(((px>>16)&255)>=0xAA && (px&255)<=0x55); }
        assert(cells[c]==' ' || yellow); }
    for (unsigned x=0;x<8;x++) assert(out[55*640+23*8+x]==0xAAAAAA && out[54*640+23*8+x]==0xAAAAAA);
    for (unsigned i=0;i<40*640;i++) assert(!out[i]);
    if (argc>2) {
        char path[512]; snprintf(path,sizeof(path),"%s/textfont.xrgb",argv[2]);
        FILE *f=fopen(path,"wb"); assert(f && fwrite(out,4,640*480,f)==640*480 && !fclose(f));
    }
    ciuki_font_close(face);
    puts("PASS fx-pif TrueType glyphs: Liberation Mono for 8x16, 8x8, 16x16 and 8x14 cells, code page 437 symbols, box lines meet, half blocks, VM colours and cursor kept");
    return 0;
}
