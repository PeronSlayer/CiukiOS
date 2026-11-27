/* SPDX-License-Identifier: MIT; Windows 9x RAP print queue provider. */
#include "share.h"
#include "../libprint/print.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
static unsigned rd(const uint8_t *p) { return p[0]|(unsigned)p[1]<<8; }
static void w16(uint8_t *p,unsigned n) { p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8); }
static void w32(uint8_t *p,uint32_t n) { w16(p,n);w16(p+2,n>>16); }
static int string(uint8_t *out,size_t cap,size_t *used,uint8_t *field,const char *text)
{ size_t n=strlen(text)+1;if (*used>cap || n>cap-*used) return -1;w32(field,(uint32_t)*used);memcpy(out+*used,text,n);*used+=n;return 0; }
static const struct ns_share *published(const struct ns_config *c,unsigned printer)
{ for (unsigned i=0;i<NS_SHARES;i++) if (c->printers && c->shares[i].present && c->shares[i].type==NS_PRINTER && c->shares[i].printer==printer) return &c->shares[i];return NULL; }
static int writable(const struct ns_config *c,const struct ns_session *s,unsigned printer)
{
    for (unsigned i=0;i<NS_TREES;i++) { const struct ns_tree *t=&s->trees[i];if (t->id && t->write && t->share<NS_SHARES && c->shares[t->share].type==NS_PRINTER && c->shares[t->share].printer==printer) return 1; }return 0;
}
static int job(uint8_t *out,size_t cap,size_t *used,uint8_t *r,const struct cp_job *j,unsigned level,const char *queue)
{
    unsigned status=j->state==CP_PAUSED ? 1 : j->state==CP_PRINTING ? 3 : j->state>=CP_OFFLINE ? 0x10 : 0;
    w16(r,j->id);if (!level) return 0;
    if (level==1) {
        memcpy(r+2,"Network",8);memcpy(r+40,"RAW",4);w16(r+54,1);w16(r+56,status);w32(r+66,j->bytes); /* l10n-ignore: SMB/RAP protocol data or stored defaults */
        return string(out,cap,used,r+50,"") || string(out,cap,used,r+58,j->state==CP_OFFLINE ? "Offline" : "") || string(out,cap,used,r+70,j->title); /* l10n-ignore: SMB/RAP protocol data or stored defaults */
    }
    w16(r+8,1);w16(r+10,status);w32(r+16,j->bytes);
    if (string(out,cap,used,r+4,"Network") || string(out,cap,used,r+20,j->title) || string(out,cap,used,r+24,j->title)) return -1; /* l10n-ignore: SMB/RAP protocol data or stored defaults */
    if (level==3) {
        const char *values[]={"","RAW","",j->state==CP_OFFLINE ? "Offline" : "",queue,"RAW","","",NULL,queue}; /* l10n-ignore: SMB/RAP protocol data or stored defaults */
        for (unsigned i=0;i<10;i++) if (values[i] && string(out,cap,used,r+28+4*i,values[i])) return -1;
    }return 0;
}
int ns_rap_print(const struct ns_config *c,const struct ns_session *s,unsigned api,const char *desc,const char *format,const uint8_t *args,size_t an,const uint8_t *data,size_t dn,uint8_t *out,size_t cap,uint8_t result[8],size_t *rn,size_t *used)
{
    if (api!=69 && api!=70 && api!=74 && api!=75 && api!=77 && api!=81 && api!=82 && api!=83 && api!=103 && api!=147) return 0;
    *rn=4;*used=0;memset(result,0,8);memset(out,0,cap);unsigned error=0;
    struct cp_config *config=malloc(sizeof(*config));if (!config) { w16(result,8);return 1; }
    if (cp_config_load(NULL,config)) { free(config);w16(result,5);return 1; }
    if (api==77 || api==81 || api==82 || api==83 || api==147) {
        struct cp_job j;
        if (an<2 || cp_job_read(NULL,rd(args),&j) || !published(c,j.printer)) error=2151;
        else if (api==77) {
            if (strcmp(desc,"WWrLh") || an!=6) error=87;
            else {
                unsigned level=rd(args+2);static const char *formats[]={"W","WB21BB16B10zWWzDDz","WWzWWDDzz","WWzWWDDzzzzzzzzzzlz"};
                if (level>3 || (strcmp(format,formats[level]) && strcmp(format,formats[3]))) error=124;
                else {
                    size_t fixed=level==0 ? 2 : level==1 ? 74 : level==2 ? 28 : 68;size_t limit=rd(args+4);*used=fixed;
                    if (fixed>cap || job(out,cap,used,out,&j,level,published(c,j.printer)->name)) error=234;
                    *rn=6;w16(result+4,(unsigned)*used);if (*used>limit) error=234;
                }
            }
        } else if (!writable(c,s,j.printer)) error=5;
        else if (api==147) {
            if (strcmp(desc,"WWsTP") || an!=8 || (rd(args+2)!=1 && rd(args+2)!=3) || rd(args+4)!=dn || rd(args+6)!=11 || !dn || !memchr(data,0,dn)) error=87;
            else if (cp_job_comment(NULL,j.id,(const char *)data)) error=87;
        } else if (strcmp(desc,"W") || *format || an!=2) error=87;
        else if (cp_job_control(NULL,j.id,api==81 ? CP_CANCEL : api==82 ? CP_PAUSE : CP_RESUME)) error=5;
    } else {
        const char *name=NULL;size_t offset=0;
        if (api!=69) { const uint8_t *end=memchr(args,0,an);if (!end) error=87;else { name=(const char *)args;offset=(size_t)(end-args)+1; } }
        if (!error && (api==74 || api==75 || api==103)) {
            int index=ns_share_find(c,name);if (strcmp(desc,"z") || *format || offset!=an) error=87;
            else if (index<0 || !c->printers || c->shares[index].type!=NS_PRINTER) error=2150;
            else if (!writable(c,s,c->shares[index].printer)) error=5;
            else if (api==103 ? cp_purge(NULL,c->shares[index].printer) : cp_printer_pause(NULL,c->shares[index].printer,api==74)) error=5;
        } else if (!error) {
            unsigned level=0;size_t limit=0;
            if (strcmp(desc,api==69 ? "WrLeh" : "zWrLh") || an-offset<4) error=87;
            else { level=rd(args+offset);limit=rd(args+offset+2); }
            static const char *formats[]={"B13","B13BWWWzzzzzWW","B13BWWWzzzzzWN","zWWWVzzzzWWzzl","zWWWVzzzzWNzzl","z"};
            if (!error && (level>5 || strcmp(format,formats[level]))) error=124;
            unsigned ids[CP_JOBS];int jobs=error ? 0 : cp_job_ids(NULL,ids);if (jobs<0) jobs=0;
            unsigned counts[NS_SHARES]={0},total=0;size_t fixed=0,record=level==0 ? 13 : level<3 ? 44 : level<5 ? 44 : 4,js=level==2 ? 74 : level==4 ? 28 : 0;
            if (!error) for (unsigned i=0;i<NS_SHARES;i++) {
                const struct ns_share *q=&c->shares[i];if (!c->printers || !q->present || q->type!=NS_PRINTER || !config->printers[q->printer].present || (name ? !ns_equal(name,q->name) : q->name[strlen(q->name)-1]=='$')) continue;
                for (int k=0;k<jobs;k++) { struct cp_job j;if (!cp_job_read(NULL,ids[k],&j) && j.printer==q->printer) counts[i]++; }
                fixed+=record+counts[i]*js;total++;
            }
            if (!error && name && !total) error=2150;
            *used=fixed;unsigned at=0;
            if (!error && fixed>cap) error=234;
            if (!error) for (unsigned i=0;i<NS_SHARES;i++) {
                const struct ns_share *q=&c->shares[i];if (!c->printers || !q->present || q->type!=NS_PRINTER || !config->printers[q->printer].present || (name ? !ns_equal(name,q->name) : q->name[strlen(q->name)-1]=='$')) continue;
                uint8_t *r=out+at;at+=(unsigned)record;
                if (level<3) memcpy(r,q->name,strlen(q->name));
                if (level==1 || level==2) {
                    w16(r+14,5);w16(r+18,1439);w16(r+40,config->printers[q->printer].paused ? 1 : 0);w16(r+42,counts[i]);
                    if (string(out,cap,used,r+20,"") || string(out,cap,used,r+24,"RAW") || string(out,cap,used,r+28,q->name) || string(out,cap,used,r+32,"") || string(out,cap,used,r+36,q->comment)) error=234;
                } else if (level==3 || level==4) {
                    w16(r+4,5);w16(r+8,1439);w16(r+28,config->printers[q->printer].paused ? 1 : 0);w16(r+30,counts[i]);
                    if (string(out,cap,used,r,q->name) || string(out,cap,used,r+12,"") || string(out,cap,used,r+16,"RAW") || string(out,cap,used,r+20,"") || string(out,cap,used,r+24,q->comment) || string(out,cap,used,r+32,q->name)) error=234;
                } else if (level==5 && string(out,cap,used,r,q->name)) error=234;
                if (js) for (int k=0;k<jobs;k++) { struct cp_job j;if (cp_job_read(NULL,ids[k],&j) || j.printer!=q->printer) continue;
                    if (at+js>fixed || job(out,cap,used,out+at,&j,level==2 ? 1 : 2,q->name)) { error=234;break; }at+=(unsigned)js;
                }
                if (error) break;
            }
            if (*used>limit) error=234;
            *rn=api==69 ? 8 : 6;
            if (api==69) { w16(result+4,error ? 0 : total);w16(result+6,total); }else w16(result+4,(unsigned)*used);
        }
    }
    if (error) *used=0;w16(result,error);free(config);return 1;
}
