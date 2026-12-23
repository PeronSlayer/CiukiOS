#include "boot_buffers_fixture.h"
/* Production console with counted row claims and a RAM framebuffer.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/fbdev.h>
#include <ciuki/biosvm.h>
#define CIUKI_CPU_H
static uint16_t text_cells[80*25];
#define P2V(p) ((p)==0xB8000 ? (void *)text_cells : (void *)(uintptr_t)(p))
#define CHECK(c) do { if (!(c)) { fprintf(stderr,"console:%d: %s\n",__LINE__,#c);exit(1); } } while (0)
struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
static uint8_t pixels[640*480*4];
#ifndef CONSOLE_REAL_FONTS
const uint8_t font_cfn_latin1[96+96*32]={0};
const uint8_t font_cfn_regular[95+95*32]={0};
#endif
static uint32_t flags=0x200;
static unsigned claims,moves,points,locks;
static bool take_display, claim_held, deny_claim;
static bool allow_irq_off;
static unsigned unmaps;
static uint8_t emergency[65536+32], reference[sizeof(pixels)];
static bool emergency_available=true;
void *biosvm_video_window_panic(uint32_t *bytes) { CHECK(!flags);*bytes=65536;return emergency_available ? emergency+16 : NULL; }
static uint32_t irq_save(void) { uint32_t f=flags;flags=0;locks++;return f; }
static void irq_restore(uint32_t f) { flags=f; }
static struct fb_device device;
const struct fb_device *fbdev_get(void) { CHECK((flags & 0x200) || allow_irq_off); return &device; }
bool fbdev_console_begin(void) { CHECK(!claim_held); claims++; if (deny_claim) return false; claim_held=true; return true; }
void fbdev_console_end(void) { CHECK((flags & 0x200) && claim_held); claim_held=false; }
void fbdev_console_region(uint32_t bytes) { (void)bytes; }
void *vmm_map_framebuffer(uint32_t p,uint32_t n) { (void)p;CHECK(n<=sizeof(pixels));return pixels; }
void vmm_revoke_mmio(void *p,uint32_t n) { (void)p;(void)n;unmaps++; }
uint64_t ktime_cycles(void) { return g_ticks*1000; }
void kpreempt_point(void) { CHECK(!claim_held); points++; if (take_display) { take_display=false;console_display_owned(true); } }
void serial_write(const char *s,size_t n) { (void)s;(void)n; }
struct task *task_create_kernel(const char *n,void (*fn)(void *),void *arg,enum task_prio p)
{ (void)n;(void)fn;(void)arg;(void)p;return 0; }
void task_start(struct task *t) { (void)t; }
void task_sleep_ms(uint32_t n) { (void)n; }
__attribute__((noreturn)) void panic(const char *s,...) { fprintf(stderr,"%s\n",s);exit(1); }
static void *move_pixels(void *d,const void *s,size_t n) { moves++;return memmove(d,s,n); }
#define memmove move_pixels
#include "../../src/kernel/core/console.c"
#undef memmove
#include "../../src/kernel/core/recovery_text.h"
/* fx-chromerec Part 10: the font layout console.c renders (95 ASCII widths
 * then 16 rows of 2 bytes per glyph; Latin-1 A0h-FFh after 96 widths). */
static uint16_t test_glyph_row(uint8_t c,unsigned y)
{
    const uint8_t *base=font_cfn_regular+95;
    unsigned index=c>=32 && c<=126 ? c-32u : (unsigned)('?'-32);
    if (c>=160) { base=font_cfn_latin1+96;index=c-160u; }
    return (uint16_t)(base[(index*16+y)*2] | base[(index*16+y)*2+1]<<8);
}
static unsigned finish_frame(void)
{
    unsigned calls=0;
    do {
        unsigned before=claims;
        console_service();
        CHECK(claims-before<=1 && !claim_held && flags==0x200);
        CHECK(++calls<2000);
    } while (paint.active);
    return calls;
}
int main(void)
{
    /* The screen history stores Latin-1, but a ROM VGA cell takes CP437. */
    con_kind=CON_TEXT; cols=80; rows=25;
    console_write("\xc3\xa8\xc3\xa0\xc3\xa9\xc3\xac\xc3\xb2\xc3\xb9\xc3\x89\xc3\x80",16);
    CHECK(linelen==8 && (uint8_t)linebuf[0]==0xe8);
    for (unsigned i=0;i<linelen;i++) draw_cell(i,0,linebuf[i]);
    static const uint8_t expected[]={0x8a,0x85,0x82,0x8d,0x95,0x97,0x90,'?'};
    for (unsigned i=0;i<sizeof(expected);i++) CHECK(text_cells[i]==(0x1f00|expected[i]));
    memset(text_cells,0,sizeof(text_cells));
    linelen=cur_col=cur_row=0; linebuf[0]=0;
    g_boot=(struct ciuki_boot_info){.fb_phys=1,.fb_pitch=640*4,.fb_width=640,.fb_height=480,.fb_bpp=32,
        .fb_red_pos=16,.fb_green_pos=8,.fb_blue_pos=0,.fb_red_size=8,.fb_green_size=8,.fb_blue_size=8};
    CHECK(console_init_lfb());claims=points=0;
    console_write("\xc3",1); CHECK(!linelen);
    console_write("\xa8 \xc3\x80\xc3\x89\xc3\x8c\xc3\x92\xc3\x99",12);
    CHECK(linelen==7 && !memcmp(linebuf,"\xe8 \xc0\xc9\xcc\xd2\xd9",7));
#ifdef CONSOLE_REAL_FONTS
    /* Real CFN, through draw_cell: Italian accents use their own ink. */
    bool different=false,ink=false;
    draw_enabled=true;
    for(unsigned c=0;c<7;c++) draw_cell(c,0,linebuf[c]);
    for(unsigned y=0;y<CELL_H;y++) for(unsigned x=0;x<CELL_W;x++) {
        unsigned at=y*640*4+x*4; uint32_t pixel; memcpy(&pixel,pixels+at,4);
        const uint8_t *g=font_cfn_latin1+96+(0xe8-160)*32+2*y;
        uint16_t bits=(uint16_t)(g[0]|g[1]<<8);
        CHECK(pixel==pack((bits&(0x8000u>>x)) ? fg : bg));
        ink|=!!bits;
        const uint8_t *q=font_cfn_regular+95+('?' -32)*32+2*y;
        different|=g[0]!=q[0] || g[1]!=q[1];
    }
    CHECK(ink && different);
#endif
    console_write("\n",1); CHECK(!linelen);
    char cr[257];memset(cr,'\r',sizeof(cr));
    unsigned before_cr=locks;console_write(cr,sizeof(cr));
    CHECK(locks-before_cr>=5 && !linelen && flags==0x200);
    for(unsigned i=0;i<500;i++) console_write("one line\n",9);
    CHECK(!claims);
    CHECK(finish_frame()==rows*((cols+PAINT_CELLS-1)/PAINT_CELLS));
    CHECK(points==claims && paint_valid);
    unsigned old=claims;
    for(unsigned i=0;i<500;i++) console_write("more lines\n",11);
    g_ticks=99;console_service();CHECK(claims==old);
    g_ticks=100;finish_frame();CHECK(claims>old && !repaint_pending);
    old=claims;moves=0;console_write("new row\n",8);g_ticks=200;finish_frame();
    CHECK(moves && claims-old-moves==2*((cols+PAINT_CELLS-1)/PAINT_CELLS));
    console_display_owned(true);old=claims;
    console_write("owned\n",6);g_ticks=300;console_service();CHECK(claims==old);
    console_display_owned(false);take_display=true;console_service();CHECK(claims==old+1 && display_owned);
    take_display=false;console_display_owned(false);g_ticks=400;
    console_pin_page("Hardware check complete\nPASS timer\n");
    finish_frame();CHECK(pinned_page && !repaint_pending);
    old=claims;console_write("background log\n",15);g_ticks=500;console_service();
    CHECK(pinned_page && !repaint_pending && claims==old);
    /* A busy presenter retries the same chunk; no pixels are skipped. */
    console_pin_page("new page\n");deny_claim=true;console_service();
    CHECK(paint.active && !paint.col && !paint.row);
    deny_claim=false;finish_frame();
    /* Geometry/grant changes abort partial frames before the next store. */
    console_pin_page("partial\n");g_ticks=600;console_service();CHECK(paint.active);
    console_display_owned(true);CHECK(!paint.active);console_display_owned(false);
    g_ticks=700;finish_frame();
    old=claims;console_reclaim();console_write("panic\n",6);
    CHECK(claims==old+rows*((cols+PAINT_CELLS-1)/PAINT_CELLS) && !pinned_page);
    CHECK(flags==0x200 && !claim_held);
    /* Actual console.c on a banked desktop; guard both the shadow and the
     * aperture. Normal service draws RAM; panic writes the parked bank
     * directly, even when the interrupted presenter holds its claim. */
    for (unsigned bits=8;bits<=32;bits+=8) {
        panic_drawing=panic_window=false;allow_irq_off=false;flags=0x200;
        device=(struct fb_device){.present=true,.windowed=true,.mapped=pixels,.width=640,.height=480,
            .bpp=bits,.pitch=640*(bits/8),.size=640*480*(bits/8),
            .red_size=bits==8 ? 3 : bits==16 ? 5 : 8,.red_pos=bits==8 ? 5 : bits==16 ? 11 : 16,
            .green_size=bits==8 ? 3 : bits==16 ? 6 : 8,.green_pos=bits<=16 ? (bits==8 ? 2 : 5) : 8,
            .blue_size=bits==8 ? 2 : bits==16 ? 5 : 8};
        memset(pixels,0xa5,sizeof(pixels));memset(emergency,0xa5,sizeof(emergency));
        console_framebuffer_changed(&device);
        console_write("windowed console\n",17);g_ticks+=100;finish_frame();
        CHECK(pixels[0]!=0xa5 || pixels[1]!=0xa5); /* includes the 8-bit store */
        memcpy(reference,pixels,sizeof(pixels));
        unsigned old_unmaps=unmaps;console_framebuffer_revoke();CHECK(unmaps==old_unmaps && !fb);
        console_framebuffer_changed(&device);
        flags=0;allow_irq_off=true;deny_claim=claim_held=true;
        old=claims;unsigned old_points=points;
        console_reclaim();console_write("panic on banked adapter\n",24);
        CHECK(!flags && claims==old && points==old_points && fb==emergency+16 && panic_window);
        CHECK(rows==65536/device.pitch/CELL_H && !memcmp(reference,pixels,sizeof(pixels)));
        CHECK(emergency[16]!=0xa5 || emergency[17]!=0xa5);
        for (unsigned i=0;i<16;i++) CHECK(emergency[i]==0xa5 && emergency[sizeof(emergency)-1-i]==0xa5);
        /* A complete row is visible, including the last committed line
         * when only one text row fits (640x480x32). */
        CHECK(!memcmp(hist[(hist_head+HIST_LINES-1)%HIST_LINES],"panic on banked adapter",22));
        emergency_available=false;panic_window=false;fb_shadow=true;
        console_reclaim();CHECK(!fb && !panic_window);emergency_available=true;
        deny_claim=claim_held=false;
    }
    flags=0x200;allow_irq_off=false;
    /* fx-chromerec Part 9 (review r6 finding 2): a kernel recovery text step
     * runs while the desktop holds its grant (display_owned). console_write
     * only commits history then and repaint draws nothing, so the notice
     * never reaches the VGA text cells; console_text_neutral writes every
     * cell and reads it back regardless of the grant. */
    {
        static const char notice[]="CiukiOS display recovery\n\nGraphics could not be restored. Your session is still running.\n"
                                   "Press F5 to retry graphics. Keyboard input and SSH remain active.\n";
        console_display_owned(true);
        console_init_text();
        CHECK(con_kind==CON_TEXT && cols==80 && rows==25 && display_owned);
        console_write(notice,sizeof(notice)-1);
        for (unsigned i=0;i<200;i++) { g_ticks+=10;console_service(); }
        CHECK(text_cells[2*80]==(0x1f00|' ') && text_cells[3*80]==(0x1f00|' '));
        CHECK(!console_text_neutral(notice) && display_owned);
        const char *line=notice;
        for (unsigned r=0;r<rows;r++) {
            const char *end=strchr(line,'\n');
            if (!end) end=line+strlen(line);
            for (unsigned c=0;c<cols;c++)
                CHECK(text_cells[r*cols+c]==(line+c<end ? (uint16_t)(text_character((uint8_t)line[c])|0x0700) : 0x0720));
            line=*end ? end+1 : end;
        }
        CHECK(text_cells[2*80]==(0x0700|'G') && text_cells[3*80]==(0x0700|'P'));
        static uint16_t shown[80*25];
        memcpy(shown,text_cells,sizeof(shown));
        for (unsigned i=0;i<200;i++) { console_write("background log\n",15);g_ticks+=10;console_service(); }
        CHECK(!memcmp(shown,text_cells,sizeof(shown)) && flags==0x200);
        console_display_owned(false);
    }
    puts("PASS recovery notice: console_text_neutral writes and reads back every text cell while the desktop holds its grant; console_write alone leaves the rows blank");
    /* fx-chromerec Part 10 (owner decision 2026-12-22): the exact texts and
     * the exact VGA cells of the held session's notice in English and
     * Italian, and of the bilingual orphan notice. Latin-1 bytes; the only
     * accented letter is e grave (E8h), cell 8Ah in code page 437; no cell
     * is '?' (3Fh), which an unmapped byte (a UTF-8 sequence, a capital
     * accented letter absent from CP437) would become. */
    {
        CHECK(!strcmp(recovery_text_english,"CiukiOS display recovery\n\nGraphics could not be restored. Your session is still running.\n"
                                             "Press F5 to retry graphics. Keyboard input and SSH remain active.\n"));
        CHECK(!strcmp(recovery_text_italian,"CiukiOS - Ripristino dello schermo\n\n"
                                             "Impossibile ripristinare la grafica. La sessione \xe8 ancora in esecuzione.\n"
                                             "Premere F5 per riprovare. La tastiera e le connessioni SSH restano attive.\n"));
        const char *const notices[]={recovery_text_english,recovery_text_italian,recovery_text_orphan};
        const unsigned graves[]={0,1,2};
        for (unsigned k=0;k<3;k++) {
            console_display_owned(true);
            console_init_text();
            memset(text_cells,0,sizeof(text_cells));
            CHECK(!console_text_neutral(notices[k]) && display_owned);
            const char *line=notices[k];
            unsigned accented=0;
            for (unsigned r=0;r<rows;r++) {
                const char *end=strchr(line,'\n');
                if (!end) end=line+strlen(line);
                CHECK(end-line<=80);
                for (unsigned c=0;c<cols;c++) {
                    uint16_t want=0x0720;
                    if (line+c<end) {
                        uint8_t ch=(uint8_t)line[c];
                        CHECK(ch>=0x20 && (ch<0x7f || ch==0xe8) && ch!='?');
                        if (ch==0xe8) accented++;
                        want=(uint16_t)(0x0700|(ch==0xe8 ? 0x8a : ch));
                    }
                    CHECK(text_cells[r*cols+c]==want && (text_cells[r*cols+c]&0xff)!=0x3f);
                }
                line=*end ? end+1 : end;
            }
            CHECK(accented==graves[k]);
            console_display_owned(false);
        }
        /* The Italian e grave's cell: row 2, column 49. */
        console_display_owned(true);console_init_text();
        CHECK(!console_text_neutral(recovery_text_italian));
        CHECK(text_cells[2*80+49]==0x078a && text_cells[2*80+48]==0x0720 && text_cells[2*80+50]==0x0720);
        CHECK(text_cells[0]==(0x0700|'C') && text_cells[2*80]==(0x0700|'I') && text_cells[3*80]==(0x0700|'P'));
        console_display_owned(false);
    }
    puts("PASS recovery notice languages: exact English, Italian and orphan texts, exact VGA cells (e grave = 8Ah in CP437, no 3Fh cell, lines of at most 80 columns)");
    /* fx-chromerec Part 10 (review r7 finding 2): console_frame_neutral draws
     * the notice with the console font into a linear frame of every depth,
     * independent of the console's grant and kind: the whole frame black,
     * each glyph pixel grey (AAAAAAh packed for the layout, index 7 at 8 bpp
     * without a colour layout), nothing written past the frame. Malformed
     * frames and notices that do not fit are refused. */
    {
        static const struct { unsigned bpp,bytes,rp,rs,gp,gs,bp,bs; uint32_t ink; } depths[]={
            {8,1,0,0,0,0,0,0,7},{15,2,10,5,5,5,0,5,0x56b5},{16,2,11,5,5,6,0,5,0xad55},
            {24,3,16,8,8,8,0,8,0xaaaaaa},{32,4,16,8,8,8,0,8,0xaaaaaa}};
        const char *const notices[]={recovery_text_english,recovery_text_italian};
        console_display_owned(true);console_init_text();
        for (unsigned k=0;k<2;k++) for (unsigned i=0;i<sizeof(depths)/sizeof(depths[0]);i++) {
            struct fb_device d={.present=true,.mapped=pixels,.width=640,.height=400,.bpp=depths[i].bpp,
                .pitch=640*depths[i].bytes+8,.red_pos=depths[i].rp,.red_size=depths[i].rs,.green_pos=depths[i].gp,
                .green_size=depths[i].gs,.blue_pos=depths[i].bp,.blue_size=depths[i].bs};
            d.size=d.pitch*d.height;
            memset(pixels,0x5a,sizeof(pixels));
            CHECK(!console_frame_neutral(&d,notices[k]) && display_owned && con_kind==CON_TEXT);
            unsigned lit=0;
            for (unsigned y=0;y<d.height;y++) {
                const char *line=notices[k];
                for (unsigned r=0;r<y/16 && *line;r++) { const char *n=strchr(line,'\n'); line=n ? n+1 : line+strlen(line); }
                const char *end=strchr(line,'\n');
                if (!end) end=line+strlen(line);
                for (unsigned x=0;x<d.width;x++) {
                    uint32_t want=0;
                    if (line+x/8<end && (test_glyph_row((uint8_t)line[x/8],y%16)&(0x8000u>>(x%8)))) { want=depths[i].ink;lit++; }
                    uint32_t got=0;
                    memcpy(&got,pixels+y*d.pitch+x*depths[i].bytes,depths[i].bytes);
                    CHECK(got==want);
                }
                for (unsigned x=640*depths[i].bytes;x<d.pitch;x++) CHECK(pixels[y*d.pitch+x]==0x5a);   /* past the width */
            }
#ifdef CONSOLE_REAL_FONTS
            CHECK(lit>1000);   /* the stub fonts of the other compositions draw no ink */
#else
            (void)lit;
#endif
            CHECK(pixels[d.size]==0x5a);
        }
        /* The e grave cell uses the Latin-1 glyph, not '?'. */
        bool differs=false;
        for (unsigned y=0;y<16;y++) differs|=test_glyph_row(0xe8,y)!=test_glyph_row('?',y);
#ifdef CONSOLE_REAL_FONTS
        CHECK(differs);
#else
        (void)differs;
#endif
        struct fb_device bad={.present=true,.mapped=pixels,.width=640,.height=400,.bpp=32,.pitch=2560,.size=2560*400,
            .red_pos=16,.red_size=8,.green_pos=8,.green_size=8,.blue_size=8};
        bad.bpp=12;CHECK(console_frame_neutral(&bad,recovery_text_english)==-EINVAL);bad.bpp=32;
        bad.size=2560*399;CHECK(console_frame_neutral(&bad,recovery_text_english)==-EINVAL);bad.size=2560*400;
        bad.width=320;bad.pitch=1280;CHECK(console_frame_neutral(&bad,recovery_text_italian)==-EINVAL);
        bad.width=640;bad.pitch=2560;bad.height=32;bad.size=2560*32;
        CHECK(console_frame_neutral(&bad,recovery_text_english)==-EINVAL);   /* five lines do not fit in two */
        bad.mapped=NULL;bad.height=400;bad.size=2560*400;CHECK(console_frame_neutral(&bad,recovery_text_english)==-EINVAL);
        console_display_owned(false);
    }
    puts("PASS frame notice: console_frame_neutral draws English and Italian notices with the console font at 8/15/16/24/32 bpp into the whole frame (black paper, grey glyphs, Latin-1 e grave glyph), nothing past the width or the frame, independent of the grant and the text console; malformed frames and notices that do not fit are refused");
    puts("PASS windowed console: 8/16/24/32-bit RAM rendering, no RAM unmap, IF-clear panic to bank zero without claim/yield/BIOS, guarded aperture and unavailable-bank refusal");
    puts("console latency: <=8 cells/one scanline per call, IF enabled, claim released before yield, scroll, busy/grant retry, pinned-page silence and panic PASS");
    return 0;
}
