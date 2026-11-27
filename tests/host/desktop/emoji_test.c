/* SPDX-License-Identifier: MIT */
#include "../../../apps/libdeskui/internal.h"
#include "../../../apps/libdeskui/textarea.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static unsigned opens;
static int corrupt;
FILE *__real_fopen(const char *, const char *);
FILE *__wrap_fopen(const char *path, const char *mode)
{
    if(strstr(path,"emoji-") && strstr(path,".eca")) {
        opens++;
        if(corrupt==1) return NULL;
        if(corrupt>1 && corrupt<5) {
            FILE *source=__real_fopen(path,mode);assert(source);
            assert(!fseek(source,0,SEEK_END));long bytes=ftell(source);assert(bytes>16);
            rewind(source);unsigned char *data=malloc((size_t)bytes);assert(data);
            assert(fread(data,1,(size_t)bytes,source)==(size_t)bytes);fclose(source);
            if(corrupt==2) bytes=15;
            if(corrupt==3) memset(data+16,0,4);
            if(corrupt==4) {
                unsigned first=(unsigned)data[16]|(unsigned)data[17]<<8|(unsigned)data[18]<<16|(unsigned)data[19]<<24;
                assert(first<(unsigned)bytes);data[first]=0;
            }
            FILE *fixture=tmpfile();assert(fixture);
            assert(fwrite(data,1,(size_t)bytes,fixture)==(size_t)bytes);free(data);rewind(fixture);return fixture;
        }
    }
    return __real_fopen(path,mode);
}
static unsigned encode(unsigned cp, char *s)
{
    if(cp<128){s[0]=(char)cp;return 1;}
    if(cp<2048){s[0]=(char)(0xc0|(cp>>6));s[1]=(char)(0x80|(cp&63));return 2;}
    if(cp<65536){s[0]=(char)(0xe0|(cp>>12));s[1]=(char)(0x80|((cp>>6)&63));s[2]=(char)(0x80|(cp&63));return 3;}
    s[0]=(char)(0xf0|(cp>>18));s[1]=(char)(0x80|((cp>>12)&63));s[2]=(char)(0x80|((cp>>6)&63));s[3]=(char)(0x80|(cp&63));return 4;
}
static void corpus(const char *path)
{
    FILE *f=fopen(path,"r");assert(f);
    char line[2048];unsigned tested=0,qualified=0;
    while(fgets(line,sizeof(line),f)) {
        char *semi=strchr(line,';');if(!semi || line[0]=='#')continue;
        *semi=0;char text[256];size_t n=0;char *cp=line;
        while(cp<semi) {char *end;unsigned v=(unsigned)strtoul(cp,&end,16);if(end==cp)break;n+=encode(v,text+n);cp=end;}
        text[n]=0;assert(n);
        size_t used;
        int cell=du_emoji_lookup(text,n,&used);
        if(used!=n || du_emoji_previous(text,n)!=0) {
            fprintf(stderr,"bad cluster: %s; %s",line,semi+1);abort();
        }
        if(strstr(semi+1," fully-qualified")) {assert(cell>=0);qualified++;}
        assert(du_cells(text)==1);
        assert(du_utf8_next(text,0)==n && du_utf8_prev(text,n)==0);
        text[n]='X';text[n+1]=0;
        assert(du_emoji_cluster(text,n+1)==n && du_emoji_cluster(text+n,1)==1);
        assert(du_emoji_previous(text,n+1)==n);
        if(cell>=0) {
            assert(desk_text_measure_n(DESK_FONT_UI,text,1)==desk_emoji_size(DESK_FONT_UI));
            assert(desk_text_fit_chars(DESK_FONT_UI,text,desk_emoji_size(DESK_FONT_UI)-1)==0);
        }
        tested++;
    }
    assert(!ferror(f));fclose(f);
    assert(tested>5000 && qualified>3700);
    printf("PASS Unicode Emoji 16.0: %u sequences, %u fully-qualified lookups\n",tested,qualified);
}
static void boundaries(void)
{
    const char *skin="👍🏽", *family="👨‍👩‍👧‍👦", *flags="🇮🇹🇺🇸🇦", *keycap="1️⃣";
    assert(du_cells(flags)==3 && du_emoji_cluster(flags,strlen(flags))==8);
    assert(du_emoji_previous(flags,strlen(flags))==16);
    assert(du_emoji_previous(flags,16)==8 && du_emoji_previous(flags,8)==0);
    assert(du_emoji_lookup("©",2,NULL)==-1);
    assert(du_emoji_lookup("©️",5,NULL)>=0);
    assert(du_emoji_lookup("😀︎",7,NULL)==-1);
    assert(du_emoji_lookup("😀‍🐕",11,NULL)==du_emoji_lookup("😀",4,NULL));
    assert(du_emoji_cluster("😀‍A",8)==7);
    assert(du_emoji_cluster("😀‍\ufe0f🐕",14)==10);
    assert(du_cells(keycap)==1 && du_cells(skin)==1 && du_cells(family)==1);
    assert(du_text_wrap(NULL,(struct du_rect){0,0,16,0},"A😀B",0)==3);
    char broken[]={(char)0xf0,(char)0x9f};
    assert(du_emoji_cluster(broken,sizeof(broken))==1);
    assert(du_emoji_cluster("\xc0\xaf",2)==1 && du_emoji_cluster("\xed\xa0\x80",3)==1);
    struct appearance appearance; ap_default(&appearance,0);
    const unsigned dpi[]={48,96,120,144,192};
    for(unsigned k=0;k<sizeof(dpi)/sizeof(*dpi);k++) {
        appearance.dpi=(uint16_t)dpi[k];desk_appearance_apply(&appearance);
        int font=desk_theme->font_ui, width=desk_text_measure(font,"👍🏽");
        assert(width==desk_emoji_size(font));
        assert(desk_text_fit_chars(font,"👍🏽",width)==1);
        assert(desk_text_fit_chars(font,"👍🏽",width-1)==0);
    }
    desk_appearance_apply(NULL);
    char huge[4096];size_t n=encode(0x1f600,huge);
    for(unsigned k=0;k<700;k++)n+=encode(0xfe0f,huge+n);
    huge[n]=0;
    assert(du_emoji_cluster(huge,n)==n && du_cells(huge)==1);
    assert(du_emoji_lookup(huge,n,NULL)==du_emoji_lookup("😀",4,NULL));
    assert(du_text_wrap(NULL,(struct du_rect){0,0,16,0},huge,0)==1);
    struct du_widget w={0};struct du_ui ui={0};
    strcpy(w.text,"A👨‍👩‍👧‍👦B");w.cursor=w.anchor=strlen(w.text)-1;
    du_edit_key(&ui,&w,DU_KEY_LEFT);assert(w.cursor==1);
    du_edit_key(&ui,&w,DU_KEY_RIGHT);assert(w.cursor==strlen(w.text)-1);
    du_edit_key(&ui,&w,DU_KEY_BACKSPACE);assert(!strcmp(w.text,"AB"));
    strcpy(w.text,"A👍🏽B");w.cursor=w.anchor=1;
    du_edit_press(&w,5+desk_text_measure(DESK_FONT_UI,"A")+12,0);
    assert(w.cursor==strlen(w.text)-1);
    struct du_textarea ta;assert(!du_ta_init(&ta,4096));
    assert(!du_ta_insert(&ta,"A👍🏽B",10,DU_TA_EDIT_OTHER));
    du_ta_select(&ta,4,4);assert(ta.cursor==1 && ta.anchor==1);
    du_ta_select(&ta,6,6);assert(ta.cursor==1);
    du_ta_select(&ta,9,9);du_ta_move(&ta,DU_TA_LEFT,0);assert(ta.cursor==1);
    assert(du_ta_find(&ta,"🏽",4,0,1,0)==-1);
    du_ta_move(&ta,DU_TA_RIGHT,1);assert(ta.anchor==1 && ta.cursor==9);
    assert(!du_ta_delete_selection(&ta) && !strcmp(ta.text,"AB"));
    du_ta_free(&ta);
    assert(!du_ta_init(&ta,32));assert(!du_ta_set_text(&ta,"a\0b",3));
    du_ta_move(&ta,DU_TA_DOC_END,0);assert(ta.cursor==3);
    du_ta_move(&ta,DU_TA_LEFT,0);assert(ta.cursor==2);
    du_ta_move(&ta,DU_TA_LEFT,0);assert(ta.cursor==1);du_ta_free(&ta);
    puts("PASS presentation, fallback, malformed/long input, wrapping, edit caret/selection/deletion");
}
static uint32_t pixels[640*200], full[640*200];
static void frame(const char *path, int size)
{
    for(unsigned k=0;k<640*200;k++) pixels[k]=0xf5f5f5;
    struct du_canvas c={pixels,640,200,{0,0,640,200}};
    du_text(&c,12,12,"Twemoji: inline colour, mixed UTF-8 and presentation",0x202020);
    du_text(&c,12,42,"Hello 😀  café 👍🏽  family 👨‍👩‍👧‍👦  flag 🇮🇹  key 1️⃣",0x202020);
    du_text(&c,12,72,"Text ©  Emoji ©️  VS15 😀︎  Missing sequence 😀‍🐕",0x202020);
    struct desk_paint p={pixels,640,200,0,0,640,200};
    const char *samples[]={"😀","👍🏽","👩‍💻","🇮🇹","1️⃣","🏳️‍🌈","🐕","❤️","🫩"};
    for(unsigned k=0;k<sizeof(samples)/sizeof(*samples);k++)desk_emoji_paint(&p,du_emoji_lookup(samples[k],strlen(samples[k]),NULL),12+(int)k*(size+10),110+size,size,0x202020);
    struct du_widget w={.box={12,150,600,32}};
    strcpy(w.text,"Selection: A👨‍👩‍👧‍👦👍🏽🇮🇹1️⃣B");w.anchor=12;w.cursor=strlen(w.text)-1;
    du_draw_edit(&c,&w,1);
    FILE *f=fopen(path,"wb");assert(f);assert(fwrite(pixels,sizeof(pixels),1,f)==1);assert(!fclose(f));
}
static double now(void)
{struct timespec ts;assert(!clock_gettime(CLOCK_MONOTONIC,&ts));return (double)ts.tv_sec+(double)ts.tv_nsec/1e9;}
int main(int argc,char **argv)
{
    assert(argc==3 || argc==4);assert(!desk_theme_use(DESK_THEME_DEFAULT));
    setvbuf(stdout,NULL,_IONBF,0);
    if(argc==4) {
        corrupt=atoi(argv[3]);assert(corrupt>=1 && corrupt<=5);
        struct desk_paint p={pixels,640,200,0,0,640,200};
        int cell=du_emoji_lookup("😀",4,NULL);
        if(corrupt==5) {
            for(int size=8;size<=32;size+=4) {
                for(unsigned k=0;k<640*200;k++)pixels[k]=0xabcdef;
                desk_emoji_paint(&p,cell,2,2+size-2,size,0);
                for(int y=0;y<40;y++)for(int x=0;x<40;x++) {
                    uint32_t expected=x>=2 && x<2+size && y>=2 && y<2+size ? 0x112233 : 0xabcdef;
                    assert(pixels[y*640+x]==expected);
                }
            }
            assert(opens==3);
            puts("PASS independent ECA1 colour/clip/scale fixture: 8..32 px, three lazy opens");return 0;
        }
        for(int k=0;k<20;k++) desk_emoji_paint(&p,cell,2,20,16,0xffffff);
        assert(opens==1);
        assert(desk_text_measure(DESK_FONT_UI,"😀")==desk_emoji_size(DESK_FONT_UI));
        printf("PASS missing/corrupt atlas mode %d: stable advance and one open attempt\n",corrupt);return 0;
    }
    double start=now();
    struct du_emoji_entry en,it;unsigned translated=0;
    for(unsigned k=0;k<du_emoji_count();k++) {
        assert(du_emoji_get(k,"en",&en) && du_emoji_get(k,"it",&it));
        assert(en.cell==(unsigned)du_emoji_lookup(en.sequence,strlen(en.sequence),NULL));
        assert(en.name[0] && en.keywords[0] && it.name[0] && it.keywords[0]);
        assert(en.category<du_emoji_category_count());
        translated+=strcmp(en.name,it.name)!=0;
    }
    assert(translated>3000 && du_emoji_count()>3700);
    assert(!du_emoji_get(du_emoji_count(),"en",&en));
    assert(!du_emoji_get(0,"en",NULL));
    assert(!du_emoji_category_name(du_emoji_category_count()));
    printf("PASS metadata: %u entries (%u Italian names differ), %.3f ms, %u atlas opens\n",du_emoji_count(),translated,(now()-start)*1000,opens);
    assert(!opens);corpus(argv[1]);boundaries();assert(!opens);
    struct desk_paint invisible={pixels,640,200,0,0,640,200};
    desk_emoji_paint(&invisible,0,-1000,-1000,16,0);assert(!opens);
    if(!strcmp(argv[2],"--model")) return 0;
    start=now();
    for(int size=16;size<=24;size+=4) {char path[512];snprintf(path,sizeof(path),"%s/emoji-%d.xrgb",argv[2],size);frame(path,size);}
    printf("PASS first paint at three sizes: %.3f ms including atlas validation and frame output\n",(now()-start)*1000);
    assert(opens==3);
    /* Every clipped repaint must agree with the same pixels of a full draw. */
    int cell=du_emoji_lookup("👩🏽‍💻",15,NULL);
    memset(full,0,sizeof(full));struct desk_paint p={full,640,200,0,0,640,200};desk_emoji_paint(&p,cell,-3,22,24,0);
    for(int x=0;x<30;x++) {
        memset(pixels,0,sizeof(pixels));p.pixels=pixels;p.cx=x;p.cw=1;desk_emoji_paint(&p,cell,-3,22,24,0);
        for(int y=0;y<200;y++)assert(pixels[y*640+x]==full[y*640+x]);
    }
    p=(struct desk_paint){pixels,640,200,0,0,640,200};
    char repeated[512]={0};for(unsigned k=0;k<20;k++)strcat(repeated,"👩🏽‍💻");
    start=now();
    for(unsigned f=0;f<100;f++)for(unsigned row=0;row<10;row++)
        desk_paint_text(&p,DESK_FONT_UI,2,18+(int)row*18,repeated,0);
    double ms=(now()-start)*10;
    assert(opens==3 && ms<16.667);
    printf("PASS cached frame: 200 emoji/frame, %.3f ms mean, 16.667 ms limit, %u total atlas opens\n",ms,opens);
    return 0;
}
