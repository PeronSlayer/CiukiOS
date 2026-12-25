/* SPDX-License-Identifier: MIT -- case-insensitive FAT record model with
 * separately committed bytes. The production native adapter is checked by
 * the companion target compilation and native fixtures. */
#include "../../../apps/desktop/firstboot.h"
#include "../../../apps/desktop/catalog.h"
#include "../../../apps/desktop/theme.h"
#include "../../../apps/desktop/l10n.h"
#include "../../../apps/logon/look.h"
#include "../../../sdk/sysroot-overlay/include/ciuki/devices.h"
#include "../../../sdk/sysroot-overlay/include/ciuki/registry.h"
#include "../../../sdk/sysroot-overlay/include/ciuki/intl.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static struct {
    char bytes[FB_STATE_BYTES], durable[FB_STATE_BYTES];
    int absent, commit_error, hang_sound, hang_network, hang_entropy, hang_games, games_error;
    unsigned commits, calls[FB_STEPS], records, actions[2], games, accel_state;
    uint64_t started[FB_STEPS], ended[FB_STEPS];
    char log[4096];
} fat;
static int rd(void *ctx,char *out,size_t cap,size_t *n)
{(void)ctx;if(fat.absent)return -ENOENT;*n=strlen(fat.bytes);assert(*n<cap);memcpy(out,fat.bytes,*n);return 0;}
static int append(void *ctx,const char *text,size_t n)
{
    (void)ctx;assert(strlen(fat.bytes)+n<sizeof(fat.bytes));
    strncat(fat.bytes,text,n);if(fat.commit_error)return -EIO;
    strcpy(fat.durable,fat.bytes);fat.commits++;return 0;
}
static int step(void *ctx,unsigned s,int start,char *text,size_t cap)
{
    (void)ctx;fat.calls[s]++;(void)start;
    if(s==FB_GAMES&&fat.games_error){
        snprintf(text,cap,"Cannot register bundled game 1 (error %d).",fat.games_error);
        return -fat.games_error;
    }
    if(s==FB_ACCEL)return fb_accel_outcome(fat.accel_state==0,0,fat.accel_state==2,text,cap);
    if((s==FB_SOUND&&fat.hang_sound)||(s==FB_NETWORK&&fat.hang_network)||(s==FB_ENTROPY&&fat.hang_entropy)||(s==FB_GAMES&&fat.hang_games)){
        snprintf(text,cap,"Waiting for service; HTTPS needs ready entropy and a valid clock.");return s==FB_GAMES?FB_GAMES_BUSY:-EAGAIN;
    }
    if(s==FB_GAMES)fat.games|=7;
    if(s==FB_SUMMARY)return 0; /* native service retains the engine's summary */
    snprintf(text,cap,"%s complete",fb_names[s]);return 0;
}
static void record(void *ctx,const char *line)
{(void)ctx;fat.records++;assert(strstr(fat.durable,"step="));strcat(fat.log,line);strcat(fat.log,"\n");}
static void action(void *ctx,unsigned a){(void)ctx;assert(a<2);fat.actions[a]++;}
static struct fb_host host={NULL,rd,append,step,NULL,record,action,NULL};
static void reset(const char *fixture){memset(&fat,0,sizeof(fat));if(fixture)strcpy(fat.bytes,fixture);else fat.absent=1;strcpy(fat.durable,fat.bytes);}
static const char pending[]="phase=installed\nrelease=fixture\nfirstboot=pending\n";
static void run(struct firstboot *f)
{
    for(uint64_t ms=0;ms<40000&&!f->done&&!f->error;ms+=20){
        unsigned s=f->step;
        if(s<FB_STEPS&&!fat.started[s])fat.started[s]=ms+1;
        if(s>=FB_SUMMARY)fb_finish(f);
        fb_tick(f,ms);
        if(s<FB_STEPS&&f->result[s]&&!fat.ended[s])fat.ended[s]=ms+1;
    }
    assert(f->done);assert(strstr(fat.durable,"firstboot=done\n"));
}
static unsigned occurrences(const char *s,const char *needle)
{unsigned n=0;for(; (s=strstr(s,needle));s+=strlen(needle))n++;return n;}
static void engine_tests(void)
{
    struct firstboot f;
    reset(NULL);assert(fb_begin(&f,&host)==0&&!fat.commits);
    reset("phase=installed\nfirstboot=done\n");assert(!fb_begin(&f,&host)&&!fat.commits);
    reset("phase=copy\nfirstboot=pending\n");assert(!fb_begin(&f,&host));
    reset(pending);assert(fb_begin(&f,&host)==1&&f.step==0);
    strcat(fat.bytes,"step=accel result=ok\nstep=sound result=skipped\nstep=network result=failed\n");
    assert(fb_begin(&f,&host)==1&&f.step==3);
    strcat(fat.bytes,"step=games started\nstep=games result=");
    assert(fb_begin(&f,&host)==1&&f.step==3);run(&f);
    assert(fat.calls[0]==0&&fat.calls[1]==0&&fat.calls[2]==0);
    assert(occurrences(fat.bytes,"step=games result=ok\n")==1);
    assert(!fb_begin(&f,&host));
    reset(pending);assert(fb_begin(&f,&host)==1);run(&f);
    assert(fat.records==FB_STEPS&&fat.commits==FB_STEPS+1&&fat.games==7);
    assert(strstr(fat.log,"[firstboot] step=summary result=ok ms="));
    for(unsigned i=0;i<FB_STEPS;i++){char token[64];snprintf(token,sizeof(token),"step=%s result=ok\n",fb_names[i]);assert(occurrences(fat.bytes,token)==1);}
    /* Explicit reinstall/run fixtures: every result is once in each run. */
    reset(pending);assert(fb_begin(&f,&host)==1);run(&f);assert(fat.games==7);
    reset(pending);fat.hang_sound=fat.hang_network=fat.hang_entropy=1;
    assert(fb_begin(&f,&host)==1);run(&f);
    assert(f.result[FB_SOUND]==FB_FAILED&&f.result[FB_NETWORK]==FB_SKIPPED&&f.result[FB_ENTROPY]==FB_FAILED);
    assert(fat.ended[FB_SOUND]-fat.started[FB_SOUND]<=10000);
    assert(fat.ended[FB_NETWORK]-fat.started[FB_NETWORK]<=10000);
    assert(fat.ended[FB_ENTROPY]-fat.started[FB_ENTROPY]<=5000);
    /* A dead time source cannot turn a never-answering service into a spin. */
    reset(pending);fat.hang_sound=1;assert(fb_begin(&f,&host)==1);
    for(unsigned i=0;i<600;i++)fb_tick(&f,0);
    assert(f.result[FB_SOUND]==FB_FAILED);
    reset(pending);fat.hang_games=1;assert(fb_begin(&f,&host)==1);
    for(unsigned i=0;i<FB_GAMES_WAIT_MS/20+10;i++)fb_tick(&f,0);
    assert(f.result[FB_GAMES]==FB_DEFERRED&&!strstr(fat.bytes,"result=failed"));
    assert(fb_begin(&f,&host)==1&&f.step>=FB_SUMMARY);run(&f);
    assert(f.result[FB_GAMES]==FB_DEFERRED&&!fb_begin(&f,&host));
    /* A service's error must retain its explanation and normal failure
     * marker, even when its errno is also used for the wizard deadline. */
    const int errors[]={ETIMEDOUT,EIO,EAGAIN,EBUSY};
    for(unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++){
        reset(pending);fat.games_error=errors[i];assert(fb_begin(&f,&host)==1);run(&f);
        char expected[96];snprintf(expected,sizeof(expected),"Cannot register bundled game 1 (error %d).",errors[i]);
        assert(f.result[FB_GAMES]==FB_FAILED&&!strcmp(f.detail[FB_GAMES],expected));
        assert(strstr(fat.durable,"step=games result=failed\n"));
        assert(strstr(fat.log,"[firstboot] step=games result=failed ms="));
        assert(!strstr(fat.durable,"step=games result=deferred"));
    }
    reset(pending);assert(fb_begin(&f,&host)==1);fat.commit_error=1;fb_tick(&f,0);
    assert(f.error==-EIO&&!fat.records&&!strstr(fat.durable,"step="));
    strcpy(fat.bytes,fat.durable);fat.commit_error=0;assert(fb_begin(&f,&host)==1&&f.step==0);
    reset(pending);assert(fb_begin(&f,&host)==1);fb_action(&f,FB_DISPLAY);fb_action(&f,FB_CHANGE_CLOCK);
    assert(fat.actions[0]==1&&fat.actions[1]==1);
    /* Already completed summary, interrupted before done: only final commit. */
    for(unsigned i=0;i<FB_STEPS;i++)f.result[i]=FB_OK;
    fb_tick(&f,0);assert(!f.done&&!fat.commits);
    fb_finish(&f);fb_tick(&f,20);assert(f.done&&fat.commits==1);
    puts("PASS firstboot triggers, crash/resume, durability, idempotence, time bounds, actions");
}
static unsigned present=31,queries;
static int query_error;
static int game(void *ctx,unsigned id,int remove,uint32_t *bytes)
{(void)ctx;assert(!remove&&id>=1&&id<=5);queries++;*bytes=4096;return query_error?query_error:!!(present&(1u<<(id-1)));}
int ciuki_devices(struct ciuki_devices_info *v){(void)v;errno=ENOSYS;return -1;}
static void games_test(const char *directory)
{
    char text[192];assert(!fb_register_games(directory,game,NULL,text,sizeof(text)));
    struct reg_root *r=reg_open_root_at("Programs",directory);assert(r);
    char before[96];snprintf(before,sizeof(before),"%llu",(unsigned long long)reg_generation(r));
    assert(!fb_register_games(directory,game,NULL,text,sizeof(text)));
    char after[96];snprintf(after,sizeof(after),"%llu",(unsigned long long)reg_generation(r));assert(!strcmp(before,after));
    unsigned keys=0;char key[257];while(!reg_enum_keys(r,"Programs\\BundledGames",keys,key,sizeof(key)))keys++;
    assert(keys==DESK_GAME_COUNT&&queries==2*DESK_GAME_COUNT);reg_close_root(r);
    present=0;assert(fb_register_games(directory,game,NULL,text,sizeof(text))==1);
    assert(strstr(text,"No bundled games are installed")&&strstr(text,"skipped"));
    /* No title means no registry I/O, even if its directory is unavailable. */
    char missing[1024];snprintf(missing,sizeof(missing),"%s/missing/registry",directory);
    assert(fb_register_games(missing,game,NULL,text,sizeof(text))==1);
    present=31;query_error=-EIO;
    assert(fb_register_games(directory,game,NULL,text,sizeof(text))==-EIO);
    assert(strstr(text,"query failed (error 5)"));
    query_error=-EBUSY;
    assert(fb_register_games(directory,game,NULL,text,sizeof(text))==FB_GAMES_BUSY);
    assert(strstr(text,"Waiting"));
    query_error=-EAGAIN;
    assert(fb_register_games(directory,game,NULL,text,sizeof(text))==-EAGAIN&&strstr(text,"query failed"));
    query_error=-ETIMEDOUT;
    assert(fb_register_games(directory,game,NULL,text,sizeof(text))==-ETIMEDOUT&&strstr(text,"query failed"));
    query_error=0;
    assert(!fb_register_games(directory,game,NULL,text,sizeof(text)));
    assert(fb_register_games(missing,game,NULL,text,sizeof(text))==-ENOENT);
    assert(strstr(text,"Cannot register"));
    assert(fb_register_games("relative",game,NULL,text,sizeof(text))==-EINVAL);
    assert(strstr(text,"open the games registry"));
    puts("PASS catalogue registrations: exact identities, unchanged generation on second run, no resurrection");
}
static void frames(const char *directory,const uint32_t *portrait)
{
    struct firstboot f;reset(pending);assert(fb_begin(&f,&host)==1);
    uint32_t *pixels=malloc(640*480*4);assert(pixels);
    struct du_canvas c={pixels,640,480,{0,0,640,480}};
    const char *names[]={"pending","accelerated","failed-attempt","previous-hang","sound-timeout","summary","commit-error"};
    for(unsigned k=0;k<7;k++){
        memset(f.detail,0,sizeof(f.detail));
        if(k>=1&&k<=3){fb_accel_outcome(k==1,0,k==3,f.detail[0],sizeof(f.detail[0]));f.result[0]=k==1?FB_OK:FB_SKIPPED;f.step=1;}
        if(k==4){f.step=FB_SOUND;f.result[1]=FB_FAILED;strcpy(f.detail[1],"Audio check timed out; setup will continue.");}
        if(k==5){for(unsigned s=0;s<FB_SUMMARY;s++)f.result[s]=FB_OK;f.step=FB_SUMMARY;fb_tick(&f,0);}
        if(k==6)f.error=-EIO;
        fb_draw(&f,&c,portrait);
        char path[1024];snprintf(path,sizeof(path),"%s/%s.frame",directory,names[k]);
        FILE *out=fopen(path,"wb");assert(out);assert(fwrite(pixels,4,640*480,out)==640*480);assert(!fclose(out));
    }
    free(pixels);
}
/* The glyphs are antialiased: ink is a pixel clearly darker than the button's
 * own face in the same row. */
static int ink(uint32_t p,uint32_t face)
{ return (int)(face>>8&255)-(int)(p>>8&255)>40; }
/* fx-vmpolish: each button's label is centred in its box (both languages, the
 * capitals vertically), and the sidebar holds the approved portrait: the
 * session screens' conversion of the asset, pixel for pixel. */
static void polish_frame(const uint32_t *pixels,int w,int h,const uint32_t *portrait)
{
    static const struct { int x,w; const char *label; } buttons[3]={{184,148,N_("Display settings")},{344,134,N_("Change clock")},{492,116,N_("Finish")}};
    int ox=(w-640)/2,oy=(h-480)/2;
    for(unsigned b=0;b<3;b++){
        const char *label=_(buttons[b].label);
        int left=buttons[b].w,right=-1,top=30,bottom=-1;
        for(int y=6;y<24;y++)for(int x=6;x<buttons[b].w-6;x++)
            if(ink(pixels[(oy+396+y)*w+ox+buttons[b].x+x],pixels[(oy+396+y)*w+ox+buttons[b].x+6])){
                if(x<left)left=x;
                if(x>right)right=x;
                if(y<top)top=y;
                if(y>bottom)bottom=y;
            }
        assert(right>left&&right-left<=du_label_width(label));
        int side=left-(buttons[b].w-1-right),cap=(30-DU_GLYPH_H)/2;
        if(abs(side)>3||top<cap-1||top>cap+1)fprintf(stderr,"button '%s': left=%d right=%d top=%d, capitals expected at %d\n",label,left,buttons[b].w-1-right,top,cap);
        assert(abs(side)<=3&&top>=cap-1&&top<=cap+1);
        if(b==2)assert(abs(top-(29-bottom))<=1); /* no descender in Finish and Fine */
    }
    static uint32_t scaled[132*132];
    look_scale_portrait(portrait,scaled,132);
    for(int y=0;y<132;y++)assert(!memcmp(pixels+(size_t)(oy+32+y)*w+ox+16,scaled+y*132,132*4));
    assert(scaled[0]==0x375564&&scaled[66*132+66]!=scaled[0]);
}
static void setupui_frames(const char *directory,const uint32_t *portrait)
{
    static const unsigned modes[][2]={{640,480},{800,600},{1024,768}};
    static const char *const labels[2][FB_STEPS]={
        {"3D acceleration","Sound","Network","Bundled games","Secure random numbers","Clock","Installation summary"},
        {"Accelerazione 3D","Audio","Rete","Giochi inclusi","Numeri casuali sicuri","Orologio","Riepilogo dell'installazione"}
    };
    for(unsigned it=0;it<2;it++)for(unsigned mode=0;mode<3;mode++){
        assert(ciuki_intl_set_language(it?"it":"en")>=0);
        unsigned w=modes[mode][0],h=modes[mode][1];
        uint32_t *pixels=malloc((size_t)w*h*4);assert(pixels);
        struct du_canvas c={pixels,(int)w,(int)h,{0,0,(int)w,(int)h}};
        for(unsigned active=0;active<FB_STEPS;active++){
            struct firstboot f;reset(pending);assert(fb_begin(&f,&host)==1);
            for(unsigned s=0;s<active;s++)f.result[s]=s==FB_ACCEL?FB_SKIPPED:FB_OK;
            f.step=active;
            if(active==FB_SUMMARY){
                fb_draw(&f,&c,portrait);
                unsigned x=(w-640)/2+188,y=(h-480)/2+68+FB_SUMMARY*28;
                uint32_t before[432*28];
                for(unsigned r=0;r<28;r++)memcpy(before+r*432,pixels+(size_t)(y+r)*w+x,432*4);
                fb_tick(&f,100);assert(f.result[FB_SUMMARY]==FB_OK&&!f.done&&!f.finish);
                fb_draw(&f,&c,portrait);
                int changed=0;for(unsigned r=0;r<28;r++)changed|=memcmp(before+r*432,pixels+(size_t)(y+r)*w+x,432*4)!=0;
                assert(changed && strstr(fat.durable,"step=summary result=ok")&&!strstr(fat.durable,"firstboot=done"));
                fb_tick(&f,120);assert(!f.done);fb_finish(&f);fb_tick(&f,140);assert(f.done);
            }else fb_draw(&f,&c,portrait);
            polish_frame(pixels,(int)w,(int)h,portrait);
            for(unsigned s=0;s<FB_STEPS;s++){
                char text[192];fb_row_text(&f,s,text,sizeof(text));
                assert(strstr(text,labels[it][s])&&!strstr(text,"skipped")&&!strstr(text,"checking..."));
                assert(du_text_width(text)<=432);
                assert(!strstr(text,"Pronto")&&!strstr(text,"Ready"));
                if(s==FB_ACCEL && active)assert(strstr(text,it?"Rendering software in uso":"Software rendering in use"));
                if(s==FB_SUMMARY && active==FB_SUMMARY)assert(strstr(text,it?"Installazione completata":"Installation complete"));
            }
            char path[1024];snprintf(path,sizeof(path),"%s/setupui-%s-%s-%ux%u.xrgb",directory,it?"it":"en",fb_names[active],w,h);
            FILE *out=fopen(path,"wb");assert(out);assert(fwrite(pixels,4,(size_t)w*h,out)==(size_t)w*h);assert(!fclose(out));
        }
        free(pixels);
    }
    assert(ciuki_intl_set_language("en")>=0);
    puts("PASS fx-setupui firstboot: 42 English/Italian mode/step fixtures, localized labels/results fit, summary completion repaints before Finish; fx-vmpolish: centred button labels and the approved portrait in each");
}
int main(int argc,char **argv)
{
    for(unsigned s=0;s<FB_STEPS;s++)printf("FIRSTBOOT_LIMIT %s %u\n",fb_names[s],fb_step_limit_ms(s));
    printf("FIRSTBOOT_TIMING tick_ms %u\n",FB_TICK_MS);
    printf("FIRSTBOOT_TIMING runner_margin_ms %u\n",FB_RUNNER_MARGIN_MS);
    assert(argc==3);engine_tests();games_test(argv[1]);
    uint32_t *portrait=malloc(256*256*4);assert(portrait);FILE *p=fopen(argv[2],"rb");assert(p);assert(fread(portrait,4,256*256,p)==256*256);fclose(p);
    frames(argv[1],portrait);setupui_frames(argv[1],portrait);free(portrait);return 0;
}
