/* SPDX-License-Identifier: MIT
 * Append-only install record. A torn final line is ignored; the next append
 * starts with LF so a crash cannot turn two records into one valid result. */
#include "firstboot.h"
#include "l10n.h"
#include "../libdeskui/internal.h"     /* du_button_text_at */
#include "../logon/look.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int fb_accel_outcome(unsigned caps,unsigned quarantined,int marker,char *text,size_t cap)
{
    int on=caps && !quarantined && !marker;
    snprintf(text,cap,on?_("Hardware acceleration is on"):_("Software rendering is in use; you can retry from Control Panel > Display"));
    return on?0:1;
}
const char *const fb_names[FB_STEPS]={"accel","sound","network","games","entropy","clock","summary"};
const char *const fb_results[5]={"pending","ok","skipped","failed","deferred"};
int fb_begin(struct firstboot *f,const struct fb_host *h)
{
    memset(f,0,sizeof(*f)); f->host=*h;
    char *text=malloc(FB_STATE_BYTES); size_t n=0;
    if(!text)return f->error=-ENOMEM;
    int r=h->read(h->ctx,text,FB_STATE_BYTES,&n);
    if(r==-ENOENT){free(text);return 0;}
    if(r){free(text);return f->error=r;}
    if(n>=FB_STATE_BYTES || memchr(text,0,n)){free(text);return f->error=-EFBIG;}
    int installed=0,pending=0;
    for(size_t at=0;at<n;){
        char *end=memchr(text+at,'\n',n-at);if(!end)break;
        *end=0;char *line=text+at;size_t len=(size_t)(end-line);
        if(len && line[len-1]=='\r')line[--len]=0;
        if(!strcmp(line,"phase=installed"))installed=1;
        else if(!strncmp(line,"phase=",6))installed=0;
        if(!strcmp(line,"firstboot=pending"))pending=1;
        else if(!strncmp(line,"firstboot=",10))pending=0;
        for(unsigned s=0;s<FB_STEPS;s++)for(unsigned k=FB_OK;k<=FB_DEFERRED;k++){
            char expected[64];snprintf(expected,sizeof(expected),"step=%s result=%s",fb_names[s],fb_results[k]);
            if(!strcmp(line,expected))f->result[s]=(enum fb_result)k;
        }
        at=(size_t)(end-text)+1;
    }
    free(text);
    if(!installed || !pending)return 0;
    /* sec-user-02: a Standard or Guest session leaves the install record
     * pending for the first administrator logon (it cannot write it anyway). */
    if(h->administrator){
        int admin=h->administrator(h->ctx);
        if(admin<=0){
            if(h->record)h->record(h->ctx,admin<0?"[firstboot] credential=unreadable result=deferred":"[firstboot] credential=standard result=deferred");
            return 0;
        }
    }
    f->active=1;
    for(unsigned i=0;i<FB_STEPS;i++)if(f->result[i])snprintf(f->detail[i],sizeof(f->detail[i]),_("Recorded on a previous run."));
    while(f->step<FB_STEPS && f->result[f->step])f->step++;
    return 1;
}
unsigned fb_step_limit_ms(unsigned s)
{
    static const unsigned limits[FB_STEPS]={
#define FB_STEP(name, ms) [FB_##name] = FB_##name##_WAIT_MS,
#define FB_TIMING(name, ms)
#include "firstboot_limits.def"
#undef FB_STEP
#undef FB_TIMING
    };
    return s<FB_STEPS?limits[s]:0;
}
static int commit(struct firstboot *f,unsigned s,enum fb_result result,uint64_t elapsed)
{
    char line[160];int n=snprintf(line,sizeof(line),"\nstep=%s result=%s\n",fb_names[s],fb_results[result]);
    int r=f->host.append(f->host.ctx,line,(size_t)n);
    if(r){f->error=r;return r;}
    f->result[s]=result;
    snprintf(line,sizeof(line),"[firstboot] step=%s result=%s ms=%llu",fb_names[s],fb_results[result],(unsigned long long)elapsed);
    if(f->host.record)f->host.record(f->host.ctx,line);
    return 0;
}
void fb_tick(struct firstboot *f,uint64_t ms)
{
    if(!f->active || f->done || f->error)return;
    while(f->step<FB_STEPS && f->result[f->step])f->step++;
    if(f->step==FB_STEPS){
        if(!f->finish)return;
        const char line[]="\nfirstboot=done\n";
        int r=f->host.append(f->host.ctx,line,sizeof(line)-1);
        if(r)f->error=r;else {f->done=1;f->active=0;}
        return;
    }
    unsigned s=f->step;
    int start=!f->started;
    if(start){f->began=ms;f->polls=0;f->started=1;}
    if(s==FB_SUMMARY){
        snprintf(f->detail[s],sizeof(f->detail[s]),_("Installation complete. Records: SETUP.LOG and HARDWARE.TXT in the system folder. Choose Finish to start the desktop."));
    }
    uint64_t elapsed=ms>=f->began?ms-f->began:0;
    unsigned bound=fb_step_limit_ms(s);
    /* Finite polls also cover a dead clock. Only FB_GAMES_BUSY can keep the
     * games step pending, so its own deadline expires on catalogue contention.
     * A service timeout is a different failure source, regardless of errno. */
    int expired=s!=FB_SUMMARY && (elapsed>=bound || f->polls++>=bound/FB_TICK_MS+1);
    int r=expired?-ETIMEDOUT:
        f->host.service(f->host.ctx,s,start,f->detail[s],sizeof(f->detail[s]));
    if((s==FB_GAMES && r==FB_GAMES_BUSY) || (s!=FB_GAMES && r==-EAGAIN)){
        if(s==FB_GAMES)snprintf(f->detail[s],sizeof(f->detail[s]),_("Waiting for the bundled games catalogue... (%u s elapsed)"),(unsigned)(elapsed/1000));
        return;
    }
    if(f->host.cancel)f->host.cancel(f->host.ctx,s);
    if(expired && s!=FB_ENTROPY)snprintf(f->detail[s],sizeof(f->detail[s]),s==FB_GAMES?_("Game registration is deferred. The desktop will finish when the catalogue is ready."):s==FB_NETWORK?_("No network; you can configure it later."):_("Check timed out; you can try again from Control Panel."));
    if(r<0 && !f->detail[s][0])snprintf(f->detail[s],sizeof(f->detail[s]),_("Check failed (error %d). You can configure this later."),-r);
    enum fb_result result=s==FB_GAMES && expired?FB_DEFERRED:r==0?FB_OK:r==1 || (s==FB_NETWORK && expired)?FB_SKIPPED:FB_FAILED;
    if(!commit(f,s,result,elapsed)){f->step++;f->started=0;}
}
void fb_finish(struct firstboot *f){if(f->step>=FB_SUMMARY)f->finish=1;}
void fb_action(struct firstboot *f,unsigned action)
{if(f->active && action<=FB_CHANGE_CLOCK && f->host.action)f->host.action(f->host.ctx,action);}
static void button(struct du_canvas *c,int x,int y,int w,const char *label,int focus)
{
    struct du_rect b={x,y,w,30};int tx,ty;
    du_raised(c,b,0,0);
    if(focus)du_focus_ring(c,(struct du_rect){x+3,y+3,w-6,24});
    /* fx-vmpolish: centred by the toolkit's push button rule, whatever the
     * font and the language; before, 7 pixels from the top was the capitals'
     * top of another font size. */
    du_button_text_at(b,label,0,&tx,&ty);du_label(c,tx,ty,label,0x182638,0);
}
enum { FB_PORTRAIT=132 };
/* The approved portrait as the session screens show it (logon/look.h: mean
 * of the covered pixels, the asset itself unchanged), in Setup's frame. The
 * asset is XRGB with a zero high byte: it carries no transparency. */
static void sidebar_portrait(struct du_canvas *c,int x,int y,const uint32_t *portrait)
{
    static uint32_t scaled[FB_PORTRAIT*FB_PORTRAIT];
    static const uint32_t *source;
    if(!portrait)return;
    if(source!=portrait){look_scale_portrait(portrait,scaled,FB_PORTRAIT);source=portrait;}
    du_fill(c,(struct du_rect){x-2,y-2,FB_PORTRAIT+4,FB_PORTRAIT+4},0xc0c0c0);
    for(int row=0;row<FB_PORTRAIT;row++)for(int col=0;col<FB_PORTRAIT;col++)
        du_fill(c,(struct du_rect){x+col,y+row,1,1},scaled[row*FB_PORTRAIT+col]);
}
void fb_row_text(const struct firstboot *f,unsigned s,char *out,size_t cap)
{
    static const char *const labels[FB_STEPS]={
        N_("3D acceleration"), N_("Sound"), N_("Network"), N_("Bundled games"),
        N_("Secure random numbers"), N_("Clock"), N_("Installation summary")
    };
    static const char *const results[5]={
        N_("Waiting"), N_("Check complete"), N_("Not available"), N_("Needs attention"), N_("Deferred")
    };
    if(s>=FB_STEPS){if(cap)out[0]=0;return;}
    const char *result=(unsigned)f->result[s]<=FB_DEFERRED?_(results[f->result[s]]):_("Needs attention");
    if(!f->result[s] && s==f->step)result=_("Checking...");
    static const char *const success[FB_STEPS]={
        N_("Hardware acceleration enabled"), N_("Sound check complete"), N_("Connected"),
        N_("Registration complete"), N_("Available"), N_("Clock check complete"), N_("Installation complete")
    };
    if(f->result[s]==FB_OK)result=_(success[s]);
    if(s==FB_ACCEL && f->result[s]==FB_SKIPPED)result=_("Software rendering in use");
    snprintf(out,cap,_("%s: %s"),_(labels[s]),result);
}
void fb_draw(const struct firstboot *f,struct du_canvas *c,const uint32_t *portrait)
{
    int ox=(c->width-640)/2,oy=(c->height-480)/2;
    du_fill(c,(struct du_rect){0,0,c->width,c->height},0x0a3d62);
    du_fill(c,(struct du_rect){ox,oy,640,480},0xf5f7fa);
    du_fill(c,(struct du_rect){ox,oy,164,480},0x1b2a5a);
    sidebar_portrait(c,ox+16,oy+32,portrait);
    du_text(c,ox+20,oy+185,"CiukiOS",0xffffff);
    du_text_wrap(c,(struct du_rect){ox+16,oy+216,132,90},"Classic computing, one woof at a time.",0xffffff); /* l10n-ignore */
    du_text_font(c,DESK_FONT_BOLD,ox+184,oy+26,_("Finishing your installation"),0x182638);
    for(unsigned s=0;s<FB_STEPS;s++){
        char line[192];fb_row_text(f,s,line,sizeof(line));
        du_text(c,ox+188,oy+68+(int)s*28,line,f->result[s]==FB_FAILED?0x9c271d:0x182638);
    }
    unsigned show=f->step<FB_STEPS?f->step:FB_SUMMARY;
    if(show && !f->detail[show][0])show--;
    du_text_wrap(c,(struct du_rect){ox+184,oy+272,432,48},f->detail[FB_ACCEL],0x182638);
    du_text_wrap(c,(struct du_rect){ox+184,oy+322,432,52},f->detail[show],0x182638);
    if(f->error)du_text(c,ox+184,oy+376,_("Cannot commit SETUP.STATE. Restart to resume."),0x9c271d);
    
    button(c,ox+184,oy+396,148,_("Display settings"),f->focus==0);
    button(c,ox+344,oy+396,134,_("Change clock"),f->focus==1);
    button(c,ox+492,oy+396,116,_("Finish"),f->focus==2);
    du_text(c,ox+184,oy+448,_("Tab: choose   Enter: open   F10: Finish"),0x45586b);
}
