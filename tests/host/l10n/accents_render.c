/* SPDX-License-Identifier: MIT
 * Catalogue UTF-8/Unicode oracle supplied by Python, production painters,
 * independent placement/composition from the actual compiled atlas. */
#include "../../../apps/libdeskui/deskui.h"
#include "../../../apps/desktop/caption.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 768
#define H 64
static uint32_t expected[W*H],actual[W*H];
static int index_of(unsigned cp)
{
    if(cp>=32 && cp<=126)return (int)cp-32;
    if(cp>=160 && cp<=255)return 95+(int)cp-160;
    for(unsigned i=0;i<sizeof(desk_font_extra_codes)/sizeof(*desk_font_extra_codes);i++)
        if(cp==desk_font_extra_codes[i])return 191+(int)i;
    return -1;
}
static int reference(int font,const unsigned *cp,unsigned count,int aa)
{
    const struct desk_font *f=desk_font(font);int x=16;
    memset(expected,0,sizeof(expected));
    for(unsigned k=0;k<count;k++) {
        int index=index_of(cp[k]);
        if(index<0)fprintf(stderr,"missing U+%04X in %s\n",cp[k],f->name);
        assert(index>=0 && cp[k]!=0xfffd);
        const struct desk_glyph *g=&f->glyphs[index];
        unsigned ink=0;
        for(int y=0;y<g->h;y++)for(int col=0;col<g->w;col++) {
            unsigned a=f->alpha[g->offset+y*g->w+col];
            if(!aa)a=a>=104 ? 255 : 0;
            int dx=x+g->left+col,dy=36+g->top+y;
            assert(dx>=0 && dx<W && dy>=0 && dy<H);
            uint32_t old=expected[dy*W+dx];
            unsigned value=(255*a+(old&255)*(255-a)+127)/255;
            expected[dy*W+dx]=value*0x010101u;ink+=a;
        }
        assert(ink || cp[k]==32 || cp[k]==160 || cp[k]==173);
        x+=g->advance;
    }
    return x-16;
}
static void render(const char *text,const unsigned *cp,unsigned count)
{
    char caption[128];snprintf(caption,sizeof(caption),"%s",text);
    desk_caption_clean(caption);assert(!strcmp(caption,text));
    const struct desk_theme *saved=desk_theme;
    struct desk_theme theme=*saved;desk_theme=&theme;
    for(int aa=0;aa<=1;aa++)for(int font=0;font<DESK_FONTS;font++) {
        theme.text_aa=aa;
        int width=reference(font,cp,count,aa);
        assert(desk_text_measure(font,text)==width);
        struct desk_paint p={actual,W,H,0,0,W,H};
        memset(actual,0,sizeof(actual));
        assert(desk_paint_text(&p,font,16,36,text,0xffffff)==width);
        assert(!memcmp(expected,actual,sizeof(actual)));
        struct du_canvas c={actual,W,H,{0,0,W,H}};
        memset(actual,0,sizeof(actual));
        du_text_font(&c,font,16,36-desk_font_cap(font),text,0xffffff);
        assert(!memcmp(expected,actual,sizeof(actual)));
    }
    /* theme is a temporary test configuration. */
    desk_theme=saved;
}
static unsigned word(FILE *f)
{
    unsigned char b[4];assert(fread(b,1,4,f)==4);
    return b[0]|(unsigned)b[1]<<8|(unsigned)b[2]<<16|(unsigned)b[3]<<24;
}
int main(int argc,char **argv)
{
    assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);
    const char *title="Proprietà - attività È «città» ’";
    for(size_t cut=0;cut<=strlen(title);cut++) {
        char caption[128];memcpy(caption,title,cut);caption[cut]=0;desk_caption_clean(caption);
        size_t boundary=cut;
        while(boundary && ((unsigned char)title[boundary]&0xc0)==0x80)boundary--;
        assert(strlen(caption)==boundary && !memcmp(caption,title,boundary));
    }
    char bad[]="a\n\xc2\x85\xff";desk_caption_clean(bad);assert(!strcmp(bad,"a???"));
    /* An atlas entry that was silently transliterated would still have ink.
     * Accented letters must also differ from their unaccented bases. */
    const unsigned vowels[]={0xe0,0xe8,0xe9,0xec,0xed,0xf2,0xf3,0xf9,0xfa,
                             0xc0,0xc8,0xc9,0xcc,0xd2,0xd9};
    const char bases[]="aeeiioouuAEEIOU";
    /* Inspect the full coverage here: monochrome thresholding at a small
     * size can make an acute look like a dot (Inter Semibold 12, í). */
    for(int font=0;font<DESK_FONTS;font++)
        for(unsigned i=0;i<sizeof(vowels)/sizeof(*vowels);i++) {
            reference(font,&vowels[i],1,1);memcpy(actual,expected,sizeof(actual));
            unsigned base=(unsigned char)bases[i];reference(font,&base,1,1);
            if(!memcmp(actual,expected,sizeof(actual)))
                fprintf(stderr,"accent indistinguishable from %c: U+%04X font=%s\n",bases[i],vowels[i],desk_font(font)->name);
            assert(memcmp(actual,expected,sizeof(actual)));
        }
    unsigned entries=word(f),runs=0;
    for(unsigned entry=0;entry<entries;entry++) {
        unsigned bytes=word(f),count=word(f);assert(bytes<65536 && count<=bytes);
        char *text=malloc(bytes+1);unsigned *cp=malloc((count+1)*sizeof(*cp));assert(text && cp);
        assert(fread(text,1,bytes,f)==bytes);text[bytes]=0;
        for(unsigned i=0;i<count;i++)cp[i]=word(f);
        const char *s=text;char run[128];unsigned codes[24],n=0,len=0;
        for(unsigned i=0;i<count;i++) {
            size_t used;assert(desk_utf8_decode(s,&used)==cp[i] && used && cp[i]!=0xfffd);
            if(cp[i]<32) {
                assert(cp[i]=='\n' || cp[i]=='\r' || cp[i]=='\t' || cp[i]==1);
                if(n) { run[len]=0;render(run,codes,n);runs++;n=len=0; }
            } else {
                assert(len+used<sizeof(run));memcpy(run+len,s,used);len+=(unsigned)used;codes[n++]=cp[i];
                if(n==24) { run[len]=0;render(run,codes,n);runs++;n=len=0; }
            }
            s+=used;
        }
        assert(s==text+bytes);
        if(n) { run[len]=0;render(run,codes,n);runs++; }
        free(cp);free(text);
    }
    assert(fgetc(f)==EOF);fclose(f);
    printf("PASS accents: %u catalogue forms, %u runs, %d faces, 2 AA modes, 2 production painters\n",entries,runs,DESK_FONTS);
    fflush(stdout);
    return 0;
}
