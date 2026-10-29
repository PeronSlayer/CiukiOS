/* fx-pif Font page: the DOS window's text screens drawn with a TrueType face
 * (Windows 98 Font tab "TrueType" types; CiukiOS ships Liberation Mono,
 * metric-compatible with Courier New). The visible text cells come from the
 * VM (CIUKI_DOSVM_TEXT, OEM code page 437); the colours of each cell come
 * from the VM's own raster of that cell, so attributes, palette, blinking and
 * the cursor follow the guest. Graphics modes stay raster.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_TEXTFONT_H
#define CIUKI_DOSBOX_TEXTFONT_H
#include <ciuki/font.h>
#include <stdint.h>
#include <string.h>

#define DB_TEXTFONT_PATH "/System/fonts/LiberationMono-Regular.ttf"
#define DB_GLYPH_W 16u
#define DB_GLYPH_H 32u
struct db_glyphs { unsigned cw, ch; int ready; uint8_t coverage[256][DB_GLYPH_W*DB_GLYPH_H]; };
/* Code page 437 graphic characters 00h-1Fh and 7Fh (the upper half is
 * db_cp437 in clipboard.h, also used for copying text). */
static const uint16_t db_cp437_low[33]={
    0x0020,0x263a,0x263b,0x2665,0x2666,0x2663,0x2660,0x2022,0x25d8,0x25cb,0x25d9,0x2642,0x2640,0x266a,0x266b,0x263c,
    0x25ba,0x25c4,0x2195,0x203c,0x00b6,0x00a7,0x25ac,0x21a8,0x2191,0x2193,0x2192,0x2190,0x221f,0x2194,0x25b2,0x25bc,
    0x2302};
/* Rasterise the 256 OEM glyphs for cw x ch cells: the em size that fits the
 * face's advance in cw and its line height in ch, the line centred. 0, or
 * -1 errno (the caller keeps the raster). */
static inline int db_glyphs_build(struct db_glyphs *g, struct ciuki_font_face *face, unsigned cw, unsigned ch,
                                  const uint16_t upper[128])
{
    struct ciuki_font_metrics m; unsigned zero; int advance=0, bearing=0;
    if (!cw || !ch || cw>DB_GLYPH_W || ch>DB_GLYPH_H) { errno=EINVAL; return -1; }
    if (ciuki_font_get_metrics(face,&m) || ciuki_font_lookup(face,'0',&zero) || ciuki_font_hmetrics(face,zero,&advance,&bearing) ||
        advance<=0 || !m.units_per_em || m.ascent-m.descent<=0) { errno=EINVAL; return -1; }
    uint64_t by_width=(uint64_t)cw*64u*m.units_per_em/(unsigned)advance;
    uint64_t by_height=(uint64_t)ch*64u*m.units_per_em/(unsigned)(m.ascent-m.descent);
    unsigned em=(unsigned)(by_width<by_height ? by_width : by_height);
    if (em<64) em=64;
    int line=(int)((int64_t)(m.ascent-m.descent)*em/m.units_per_em/64);
    int baseline=((int)ch-line)/2+(int)((int64_t)m.ascent*em/m.units_per_em/64);
    /* A cell wider than the face's advance (40-column modes) centres it. */
    int pad=((int)cw-(int)((int64_t)advance*em/m.units_per_em/64))/2;
    if (pad<0) pad=0;
    memset(g,0,sizeof(*g)); g->cw=cw; g->ch=ch;
    for (unsigned b=0;b<256;b++) {
        uint32_t code=b<32 ? db_cp437_low[b] : b==127 ? db_cp437_low[32] : b<128 ? b : upper[b-128];
        unsigned glyph; struct ciuki_font_bitmap bitmap;
        if (code==0x20 || ciuki_font_lookup(face,code,&glyph) || !glyph) continue;
        if (ciuki_font_raster(face,glyph,em,&bitmap)) continue;
        for (unsigned y=0;y<bitmap.height;y++) for (unsigned x=0;x<bitmap.width;x++) {
            int cx=pad+bitmap.left+(int)x, cy=baseline+bitmap.top+(int)y;   /* top: the first row from the baseline (negative above) */
            if (cx<0 || cy<0 || cx>=(int)cw || cy>=(int)ch) continue;
            uint8_t a=bitmap.coverage[(size_t)y*bitmap.stride+x];
            uint8_t *dst=&g->coverage[b][(unsigned)cy*DB_GLYPH_W+(unsigned)cx];
            if (a>*dst) *dst=a;
        }
        ciuki_font_bitmap_free(&bitmap);
    }
    g->ready=1; return 0;
}
static inline uint32_t db_glyph_blend(uint32_t bg, uint32_t fg, unsigned a)
{
    uint32_t out=0;
    for (unsigned shift=0;shift<24;shift+=8)
        out|=((((bg>>shift)&255u)*(255u-a)+((fg>>shift)&255u)*a+127u)/255u)<<shift;
    return out;
}
/* The most frequent colour of one class of a cell's pixels (glyph or
 * background coverage of the TrueType glyph), other than skip. */
static inline int db_cell_colour(const uint32_t *guest, const uint8_t *coverage, unsigned x0, unsigned y0, unsigned cw,
                                 unsigned ch, int glyph, int have_skip, uint32_t skip, uint32_t *out)
{
    uint32_t colour[8]; unsigned count[8], used=0;
    for (unsigned y=0;y<ch;y++) for (unsigned x=0;x<cw;x++) {
        unsigned a=coverage[y*DB_GLYPH_W+x];
        if (glyph ? a<128u : a>=64u) continue;
        uint32_t c=guest[(y0+y)*640u+x0+x]&0xFFFFFFu;
        if (have_skip && c==skip) continue;
        unsigned k=0; while (k<used && colour[k]!=c) k++;
        if (k==used) { if (used==8) continue; colour[used]=c; count[used++]=0; }
        count[k]++;
    }
    if (!used) return 0;
    unsigned best=0; for (unsigned k=1;k<used;k++) if (count[k]>count[best]) best=k;
    *out=colour[best]; return 1;
}
/* Compose the text screen: cells (columns x rows OEM bytes) laid out as the
 * VM rasters them (cw=640/columns, ch the cell height, centred vertically).
 * out receives the guest frame with every cell redrawn. 0, or -1 when the
 * geometry does not match the glyphs (the caller shows the raster). */
static inline int db_text_compose(const struct db_glyphs *g, const uint32_t *guest, const uint8_t *cells,
                                  unsigned columns, unsigned rows, uint32_t *out)
{
    if (!g->ready || !columns || !rows || 640u%columns || 640u/columns!=g->cw || rows*g->ch>480u) return -1;
    unsigned cw=g->cw, ch=g->ch, top=(480u-rows*ch)/2u;
    memcpy(out,guest,640u*480u*sizeof(*out));
    for (unsigned row=0;row<rows;row++) for (unsigned col=0;col<columns;col++) {
        const uint8_t *coverage=g->coverage[cells[row*columns+col]];
        unsigned x0=col*cw, y0=top+row*ch;
        uint32_t bg=guest[y0*640u+x0]&0xFFFFFFu, fg;
        (void)db_cell_colour(guest,coverage,x0,y0,cw,ch,0,0,0,&bg);
        if (!db_cell_colour(guest,coverage,x0,y0,cw,ch,1,1,bg,&fg) &&
            !db_cell_colour(guest,coverage,x0,y0,cw,ch,0,1,bg,&fg)) fg=bg;
        for (unsigned y=0;y<ch;y++) for (unsigned x=0;x<cw;x++)
            out[(y0+y)*640u+x0+x]=db_glyph_blend(bg,fg,coverage[y*DB_GLYPH_W+x]);
        /* The cursor: a full-width line of the guest's own cell in its lower
         * quarter (BIOS cursor scan lines) is kept as the guest drew it. */
        for (unsigned y=ch-ch/4u;y<ch;y++) {
            const uint32_t *line=guest+(y0+y)*640u+x0; uint32_t c=line[0]&0xFFFFFFu; unsigned x=1;
            while (x<cw && (line[x]&0xFFFFFFu)==c) x++;
            if (x==cw && c!=bg) memcpy(out+(y0+y)*640u+x0,line,cw*sizeof(*out));
        }
    }
    return 0;
}
#endif
