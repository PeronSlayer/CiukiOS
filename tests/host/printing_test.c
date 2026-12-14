/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "../../apps/libprint/print.h"
#include "../../apps/libprint/internal.h"   /* fx-pointprint c30: cp_tech_get/cp_tech_put */
#include "../../apps/libprint/drvtech.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
static char root[128],out[256];
/* Linked with -Wl,--wrap=open: every open the library makes is counted. */
static unsigned opens;
int __real_open(const char *,int,...);
int __wrap_open(const char *p,int flags,...)
{
    unsigned mode=0;if(flags&O_CREAT){va_list a;va_start(a,flags);mode=va_arg(a,unsigned);va_end(a);}
    opens++;return __real_open(p,flags,mode);
}
static void makepath(char *p,size_t cap,unsigned id,const char *leaf){snprintf(p,cap,"%s/j%03u/%s",root,id,leaf);}
static size_t slurp(const char *path,char *outbuf,size_t cap)
{FILE *f=fopen(path,"rb");assert(f);size_t n=fread(outbuf,1,cap-1,f);outbuf[n]=0;fclose(f);return n;}
static void drain(void){for(unsigned i=0;i<2000;i++){int r=cp_service_step(root);assert(r>=0);if(!r)return;}assert(!"queue stuck");}
static void raw_and_controls(void)
{
    struct cp_config c;assert(!cp_config_load(root,&c));assert(c.default_printer==0 && c.printers[0].driver==CP_TEXT);
    assert(!cp_add_printer(root,"PostScript",out,CP_POSTSCRIPT,NULL));assert(!cp_set_default(root,1));assert(!cp_config_load(root,&c) && c.default_printer==1);
    assert(cp_set_default(root,CP_PRINTERS)==-1);
    int id=cp_submit_raw(root,CP_PRINTERS,"Raw","abc",3,NULL,NULL);assert(id>0);
    struct cp_job j;assert(!cp_job_read(root,(unsigned)id,&j) && j.bytes==3 && j.printer==1);
    assert(!cp_job_control(root,id,CP_PAUSE));assert(cp_service_step(root)==0);assert(!cp_job_read(root,id,&j) && j.state==CP_PAUSED);
    assert(!cp_job_control(root,id,CP_RESUME));drain();assert(cp_job_read(root,id,&j)==-1);
    char b[128];assert(slurp(out,b,sizeof(b))==3 && !memcmp(b,"abc",3));
    id=cp_submit_raw(root,1,"cancel","discard",7,NULL,NULL);assert(id>0);assert(!cp_job_control(root,id,CP_CANCEL));drain();assert(cp_job_read(root,id,&j)==-1);
    assert(!cp_printer_pause(root,1,1));id=cp_submit_raw(root,1,"purge","discard",7,NULL,NULL);assert(id>0);assert(cp_service_step(root)==0);assert(!cp_purge(root,1));drain();assert(cp_job_read(root,id,&j)==-1);assert(!cp_printer_pause(root,1,0));
}
static void offline_and_restart(void)
{
    char offline[256];snprintf(offline,sizeof(offline),"%s/missing/output",root);
    char text[2500];memset(text,'X',sizeof(text));int id=cp_submit_raw(root,1,"Offline",text,sizeof(text),NULL,offline);assert(id>0);assert(cp_service_step(root)==0);
    struct cp_job j;assert(!cp_job_read(root,id,&j) && j.state==CP_OFFLINE && !j.offset);
    char dir[256];snprintf(dir,sizeof(dir),"%s/missing",root);assert(!mkdir(dir,0700));assert(cp_service_step(root)==1);assert(!cp_job_read(root,id,&j) && j.offset==1024);
    /* A fresh service call restores offset from disk, without retained buffers. */
    assert(cp_service_step(root)==1);assert(!cp_job_read(root,id,&j) && j.offset==2048);drain();assert(cp_job_read(root,id,&j)==-1);
    char b[2600];assert(slurp(offline,b,sizeof(b))==sizeof(text) && !memcmp(b,text,sizeof(text)));unlink(offline);rmdir(dir);
}
static void rendering(void)
{
    struct cp_page p;cp_page_default(&p);p.copies=2;
    int id=cp_submit_text(root,1,"Escapes","a(b)\\\nend",10,&p,NULL);assert(id>0);
    char path[256],b[32000];makepath(path,sizeof(path),id,"data");slurp(path,b,sizeof(b));assert(strstr(b,"%!PS-Adobe") && strstr(b,"a\\(b\\)\\\\") && strstr(b,"showpage"));drain();size_t n=slurp(out,b,sizeof(b));assert(n>100);
    unsigned pcl;assert(!cp_add_printer(root,"PCL",out,CP_PCL,&pcl));
    uint32_t pixels[]={0,0xffffff,0xff0000,0};id=cp_submit_image(root,pcl,"Image",pixels,2,2,NULL,NULL);assert(id>0);makepath(path,sizeof(path),id,"data");n=slurp(path,b,sizeof(b));assert(n>100 && strstr(b,"\033*r1A") && strstr(b,"\033*b0M"));drain();
    id=cp_submit_image(root,1,"Colour",pixels,2,2,NULL,NULL);assert(id>0);makepath(path,sizeof(path),id,"data");slurp(path,b,sizeof(b));assert(strstr(b,"colorimage") && strstr(b,"000000ffffff"));drain();
    assert(cp_submit_image(root,0,"Text only",pixels,2,2,NULL,NULL)==-1 && errno==EINVAL);
    cp_page_default(&p);p.height=1008;
    id=cp_submit_text(root,pcl,"Legal","legal",5,&p,NULL);assert(id>0);
    makepath(path,sizeof(path),id,"data");slurp(path,b,sizeof(b));assert(strstr(b,"\033&l3A"));drain();
    p.width=600;assert(cp_submit_text(root,pcl,"Custom","x",1,&p,NULL)==-1 && errno==EINVAL);
    cp_page_default(&p);p.height=144;p.top=12;p.bottom=12;p.first=2;p.last=2;
    char lines[300];size_t at=0;for(unsigned i=0;i<20;i++)at+=(size_t)snprintf(lines+at,sizeof(lines)-at,"line%u\n",i);
    id=cp_submit_text(root,1,"Range",lines,at,&p,NULL);assert(id>0);makepath(path,sizeof(path),id,"data");slurp(path,b,sizeof(b));assert(!strstr(b,"(line0)") && strstr(b,"(line10)"));drain();
    id=cp_submit_text(root,0,"Text","a\nb",3,NULL,out);assert(id>0);makepath(path,sizeof(path),id,"data");slurp(path,b,sizeof(b));assert(strstr(b,"a\r\n") && strchr(b,'\f'));drain();
    assert(cp_submit_raw(root,1,"Oversize","x",CP_MAX_BYTES+1,NULL,NULL)==-1);
    cp_page_default(&p);p.copies=0;assert(cp_submit_raw(root,1,"Invalid","x",1,&p,NULL)==-1);
}
static void full_and_corrupt(void)
{
    for(unsigned i=1;i<=CP_JOBS;i++){int id=cp_submit_raw(root,1,"Full","x",1,NULL,NULL);assert(id==(int)i);}
    assert(cp_submit_raw(root,1,"Full","x",1,NULL,NULL)==-1 && errno==ENOSPC);assert(!cp_purge(root,1));drain();
    char p[256],bak[256],tmp[256];snprintf(p,sizeof(p),"%s/printers",root);snprintf(bak,sizeof(bak),"%s/printers.bak",root);snprintf(tmp,sizeof(tmp),"%s/printers.tmp",root);
    assert(!rename(p,bak));struct cp_config c;assert(!cp_config_load(root,&c) && c.default_printer==1);assert(!rename(bak,p));
    int id=cp_submit_raw(root,1,"Recovery","x",1,NULL,NULL);assert(id>0);makepath(p,sizeof(p),id,"job");makepath(bak,sizeof(bak),id,"job.bak");assert(!rename(p,bak));struct cp_job j;assert(!cp_job_read(root,id,&j));drain();
    /* An unpublished directory and partial metadata cannot become output. */
    makepath(p,sizeof(p),1,"");assert(!mkdir(p,0700));makepath(tmp,sizeof(tmp),1,"job.tmp");FILE *f=fopen(tmp,"wb");assert(f);fputs("bad",f);fclose(f);assert(cp_job_read(root,1,&j)==-1);assert(cp_service_step(root)==0);unlink(tmp);makepath(p,sizeof(p),1,"");rmdir(p);
}
static void producers_and_lock(void)
{
    pid_t child=fork();assert(child>=0);
    if(!child){assert(!cp_service_lock(root));_exit(0);}
    int status;assert(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));
    assert(!cp_service_lock(root));assert(cp_service_lock(root)==-1 && errno==EBUSY);cp_service_unlock(root);
    pid_t producers[4];
    for(unsigned i=0;i<4;i++){
        producers[i]=fork();assert(producers[i]>=0);
        if(!producers[i]){char text[32];snprintf(text,sizeof(text),"producer%u",i);int id=cp_submit_raw(root,1,text,text,strlen(text),NULL,NULL);_exit(id>0?0:1);}
    }
    for(unsigned i=0;i<4;i++)assert(waitpid(producers[i],&status,0)==producers[i] && WIFEXITED(status) && !WEXITSTATUS(status));
    unsigned seen=0;for(unsigned id=1;id<=4;id++){struct cp_job j;assert(!cp_job_read(root,id,&j));assert(!strncmp(j.title,"producer",8));unsigned n=(unsigned)(j.title[8]-'0');assert(n<4 && !(seen&(1u<<n)));seen|=1u<<n;}assert(seen==15);
    assert(!cp_purge(root,1));drain();
}
/* The background worker's idle pass reads the spool folder once; it no
 * longer opens job and job.bak in all 128 slots (256 failed path walks a
 * second on the image). A pass with one published job reads only that slot. */
static void idle_scan(void)
{
    drain();opens=0;assert(cp_service_step(root)==0);assert(opens==0);
    char p[256];makepath(p,sizeof(p),77,"");assert(!mkdir(p,0700));          /* an unpublished reservation */
    opens=0;assert(cp_service_step(root)==0);assert(opens<=6);   /* the config load reads the machine list and tries the absent user list and its backup */
    int id=cp_submit_raw(root,1,"Scan","x",1,NULL,NULL);assert(id>0 && id!=77);
    assert(!cp_printer_pause(root,1,1));opens=0;assert(cp_service_step(root)==0);assert(opens<=10);
    unsigned ids[CP_JOBS];assert(cp_job_ids(root,ids)==2 && ids[0]==(unsigned)id && ids[1]==77);
    assert(!cp_printer_pause(root,1,0));drain();assert(cp_job_ids(root,ids)==1 && ids[0]==77);
    assert(!rmdir(p));assert(cp_job_ids(root,ids)==0);
}
static unsigned host_calls;static int host_result;
static int bound_host(const char *r,unsigned printer,const struct cp_binding *b){(void)r;(void)printer;(void)b;host_calls++;if(host_result)errno=host_result;return host_result?-1:0;}
static size_t lines_of(const char *file)
{
    char path[256],b[4096];snprintf(path,sizeof(path),"%s/%s",root,file);FILE *f=fopen(path,"rb");if(!f)return 0;
    size_t n=fread(b,1,sizeof(b)-1,f);fclose(f);b[n]=0;size_t k=0;for(size_t i=0;i<n;i++)k+=b[i]=='\n';return k;
}
/* fx-pointprint c29: the records of a queued EMF job (the spool framing: consecutive EMFs). pages, the count of each record type
 * up to 128, and the first EXTTEXTOUTW's text (ASCII) and STRETCHDIBITS's first pixel (BGR). */
struct emf_seen { unsigned pages, types[128]; char text[64]; unsigned pixel; int32_t text_x, text_y; char face[32]; };
static uint32_t le32(const unsigned char *b){return (uint32_t)b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;}
static void emf_job(int id,struct emf_seen *e)
{
    memset(e,0,sizeof(*e));char p[256];makepath(p,sizeof(p),(unsigned)id,"type");
    FILE *f=fopen(p,"rb");assert(f && fgetc(f)=='E');fclose(f);
    makepath(p,sizeof(p),(unsigned)id,"data");f=fopen(p,"rb");assert(f);
    static unsigned char b[1<<20];size_t n=fread(b,1,sizeof(b),f);fclose(f);assert(n>=88 && n<sizeof(b));
    for(size_t at=0;at<n;){
        assert(n-at>=88 && le32(b+at)==1 && le32(b+at+40)==0x464d4520u);
        uint32_t bytes=le32(b+at+48),records=le32(b+at+52),count=0;assert(bytes>=88 && bytes<=n-at);e->pages++;
        for(uint32_t r=0;r<bytes;){
            uint32_t type=le32(b+at+r),size=le32(b+at+r+4);assert(size>=8 && !(size&3) && size<=bytes-r);count++;
            if(type<128)e->types[type]++;
            const unsigned char *q=b+at+r;
            if(type==84 && !e->text[0]){uint32_t k,chars=le32(q+44),off=le32(q+48);e->text_x=(int32_t)le32(q+36);e->text_y=(int32_t)le32(q+40);
                for(k=0;k<chars && k<63;k++)e->text[k]=(char)q[off+2*k];e->text[k]=0;}
            if(type==81 && !e->pixel){uint32_t bits=le32(q+56);e->pixel=(uint32_t)q[bits]|(uint32_t)q[bits+1]<<8|(uint32_t)q[bits+2]<<16|0x1000000u;
                assert(le32(q+48)==80 && le32(q+80)==40 && (q[80+14]|q[80+15]<<8)==24 && le32(q+68)==0x00cc0020u);}
            if(type==82 && !e->face[0]){for(unsigned k=0;k<31 && q[40+2*k];k++)e->face[k]=(char)q[40+2*k];}
            if(type==14){assert(r+size==bytes);}
            r+=size;
        }
        assert(count==records);at+=bytes;
    }
}
static void cancel_job(int id){assert(!cp_job_control(root,(unsigned)id,CP_CANCEL));drain();}
/* fx-pointprint continuation 18: the driver binding sidecar, the print path's refusal of a bound printer, Delete Printer. */
static void binding_and_removal(void)
{
    unsigned a=0;uint8_t d1[32],d2[32];struct cp_binding g;memset(d1,0x11,32);memset(d2,0xab,32);
    assert(!cp_add_printer(root,"Bound Laser",out,CP_PCL,&a));
    assert(cp_binding_get(root,a,"Bound Laser",&g)==-1 && errno==ENOENT);
    assert(!cp_binding_set(root,a,"Bound Laser",d1,"HP LaserJet 4"));
    assert(!cp_binding_get(root,a,"Bound Laser",&g) && !memcmp(g.digest,d1,32) && !strcmp(g.model,"HP LaserJet 4"));
    assert(cp_binding_get(root,a,"Another name",&g)==-1 && errno==ENOENT);          /* a line never follows a slot to another printer */
    assert(!cp_binding_set(root,a,"Bound Laser",d2,"HP LaserJet 4"));
    assert(lines_of("pointprint.bind")==1 && !cp_binding_get(root,a,"Bound Laser",&g) && !memcmp(g.digest,d2,32));
    assert(cp_binding_set(root,a,"Bound Laser",d1,"bad\tmodel")==-1 && errno==EINVAL);
    assert(cp_binding_set(root,a,"Bound Laser",d1,"")==-1 && errno==EINVAL);
    assert(cp_binding_set(root,CP_PRINTERS,"x",d1,"m")==-1 && errno==EINVAL);
    assert(cp_binding_set(root,a,"bad\nname",d1,"m")==-1 && errno==EINVAL);
    /* fx-pointprint c29: a native producer's text, picture or formatted document for a bound printer is drawn as EMF pages
     * for the driver to render (as every GDI application's output reaches a Windows 98 printer driver); RAW passes. Without
     * the spooler's renderer (w16render.c is not linked here) such a job ends in Error and nothing is sent. */
    uint32_t pixels[]={0x00102030,0xffffff,0xff0000,0};
    struct emf_seen seen;
    int t=cp_submit_text(root,a,"t","one\ftwo\nthree",13,NULL,NULL);assert(t>0);emf_job(t,&seen);
    assert(seen.pages==2 && seen.types[84]==3 && seen.types[82]==2 && seen.types[18]==2 && !strcmp(seen.text,"one") && !strcmp(seen.face,"Courier New"));
    struct cp_page pg;cp_page_default(&pg);assert(seen.text_x==(int32_t)(pg.left*20) && seen.text_y==(int32_t)(pg.top*20));
    drain();{struct cp_job j;assert(!cp_job_read(root,(unsigned)t,&j) && j.state==CP_ERROR);}cancel_job(t);
    int im=cp_submit_image(root,a,"i",pixels,2,2,NULL,NULL);assert(im>0);emf_job(im,&seen);
    assert(seen.pages==1 && seen.types[81]==1 && seen.pixel==0x1102030u);                         /* BGR of 0x00102030 */
    cancel_job(im);
    struct cp_doc d;memset(&d,0,sizeof(d));d.pages=2;d.ops=calloc(3,sizeof(*d.ops));d.text=strdup("Ciao \xe2\x82\xac");d.text_bytes=strlen(d.text);d.nops=3;
    d.ops[0]=(struct cp_op){.kind=CP_OP_TEXT,.family=1,.flags=1,.size=24,.page=1,.x=1440,.y=2880,.offset=0,.length=(uint32_t)d.text_bytes};
    d.ops[1]=(struct cp_op){.kind=CP_OP_RULE,.page=1,.x=1440,.y=3000,.w=7200,.h=20,.rgb=0xff0000};
    d.ops[2]=(struct cp_op){.kind=CP_OP_TEXT,.family=2,.size=20,.page=2,.x=100,.y=200,.offset=0,.length=4};
    int doc=cp_submit_doc(root,a,"d",&d,NULL,NULL);assert(doc>0);emf_job(doc,&seen);
    assert(seen.pages==2 && seen.types[22]==2 && seen.types[39]==1 && seen.types[43]==1 && seen.types[84]==2 && !strcmp(seen.face,"Times New Roman"));
    assert(!strncmp(seen.text,"Ciao ",5) && seen.text_x==1440 && seen.text_y==2880);
    cancel_job(doc);
    pg.first=pg.last=5;assert(cp_submit_text(root,a,"t","x",1,&pg,NULL)==-1 && errno==EINVAL);   /* nothing selected */
    cp_doc_free(&d);
    /* fx-pointprint c28: EMF is accepted (the spooler renders it with the driver); without the spooler's renderer (w16render.c
     * is not linked here) the job ends in Error and nothing is sent. */
    {int e=cp_submit_emf(root,a,"e","\1\0\0\0",4,NULL,NULL);assert(e>0);drain();struct cp_job j;assert(!cp_job_read(root,(unsigned)e,&j) && j.state==CP_ERROR);
     assert(!cp_job_control(root,(unsigned)e,CP_CANCEL));drain();}
    int id=cp_submit_raw(root,a,"raw","abc",3,NULL,NULL);assert(id>0);drain();
    cp_bound_driver_host=bound_host;
    /* fx-pointprint c30 decision 3: the hook is consulted once per native document (not again for the EMF it becomes). */
    id=cp_submit_text(root,a,"t","x",1,NULL,NULL);assert(id>0 && host_calls==1);drain();cancel_job(id);
    host_result=EIO;assert(cp_submit_text(root,a,"t","x",1,NULL,NULL)==-1 && errno==EIO && host_calls==2);
    host_result=0;assert(cp_submit_emf(root,a,"e","\1\0\0\0",4,NULL,NULL)>0 && host_calls==3);drain();   /* a direct EMF asks it once too */
    {struct cp_job j;for(unsigned k=1;k<CP_JOBS;k++)if(!cp_job_read(root,k,&j) && j.printer==a)cancel_job((int)k);}
    host_result=0;cp_bound_driver_host=NULL;
    assert(cp_submit_text(root,1,"other printer","x",1,NULL,NULL)>0);drain();           /* unbound printers are untouched */
    /* A damaged binding file means the binding is unknown: refused, never rendered as text; a rewrite repairs it. */
    char file[256];snprintf(file,sizeof(file),"%s/pointprint.bind",root);
    FILE *f=fopen(file,"ab");assert(f && fputs("garbage\n",f)>=0 && !fclose(f));
    assert(cp_binding_get(root,a,"Bound Laser",&g)==-1 && errno==EILSEQ);
    assert(cp_submit_text(root,a,"t","x",1,NULL,NULL)==-1 && errno==EILSEQ);
    assert(!cp_binding_set(root,a,"Bound Laser",d1,"HP LaserJet 4") && lines_of("pointprint.bind")==1 && !cp_binding_get(root,a,"Bound Laser",&g));
    /* fx-pointprint c30: the printer's default DEVMODE (Windows' "Default DevMode"): validated, named after its printer. */
    {
        unsigned char dm[72]={0},got[CP_DEVMODE_MAX];size_t n=0;int per_user=-1;
        strcpy((char *)dm,"HP LaserJet 4");dm[32]=0x0a;dm[33]=3;dm[36]=68;dm[38]=4;dm[40]=1;dm[44]=2;dm[70]=9;
        assert(cp_devmode_get(root,a,"Bound Laser",got,sizeof(got),&n)==-1 && errno==ENOENT);
        assert(!cp_devmode_set(root,a,"Bound Laser",dm,sizeof(dm),&per_user) && per_user==0);
        assert(!cp_devmode_get(root,a,"Bound Laser",got,sizeof(got),&n) && n==72 && !memcmp(got,dm,72));
        assert(cp_devmode_get(root,a,"Another name",got,sizeof(got),&n)==-1 && errno==ENOENT);   /* never follows the slot */
        assert(cp_devmode_get(root,a,"Bound Laser",got,10,&n)==-1 && errno==ENOSPC);
        dm[38]=5;assert(cp_devmode_set(root,a,"Bound Laser",dm,sizeof(dm),NULL)==-1 && errno==EINVAL);dm[38]=4;   /* dmSize + extra != length */
        assert(cp_devmode_set(root,a,"Bound Laser",dm,40,NULL)==-1 && errno==EINVAL);
        assert(cp_devmode_set(root,CP_PRINTERS,"Bound Laser",dm,sizeof(dm),NULL)==-1 && errno==EINVAL);
        struct cp_page pg;cp_page_default(&pg);assert(cp_devmode_page(got,n,&pg)==1 && pg.landscape==1 && pg.width==612);
        char dmfile[256];snprintf(dmfile,sizeof(dmfile),"%s/devmode%u",root,a);
        FILE *d=fopen(dmfile,"r+b");assert(d && !fseek(d,0,SEEK_SET) && fputc('X',d)!=EOF && !fclose(d));
        assert(cp_devmode_get(root,a,"Bound Laser",got,sizeof(got),&n)==-1 && errno==EILSEQ);
        dm[70]=10;assert(!cp_devmode_set(root,a,"Bound Laser",dm,sizeof(dm),NULL) && !cp_devmode_get(root,a,"Bound Laser",got,sizeof(got),&n) && got[70]==10);
    }
    /* fx-pointprint c30 decision 2: the cached PostScript answer (drvtech.h): per generation and model, newest kept, damaged lines
     * ignored and dropped. */
    {
        static char buf[CP_TECH_BYTES],next[CP_TECH_BYTES];uint8_t g1[32],g2[32];memset(g1,0x11,32);memset(g2,0x22,32);
        size_t n=cp_tech_update(NULL,0,g1,"HP LaserJet 4",0,buf);assert(n && cp_tech_lookup(buf,n,g1,"HP LaserJet 4")==0);
        assert(cp_tech_lookup(buf,n,g2,"HP LaserJet 4")==-1 && cp_tech_lookup(buf,n,g1,"Other")==-1);   /* another driver: unknown */
        n=cp_tech_update(buf,n,g1,"HP LaserJet 4",1,next);assert(cp_tech_lookup(next,n,g1,"HP LaserJet 4")==1);
        assert(n==67+13+1);                                                                   /* one line per (generation, model) */
        memcpy(buf,"garbage\n",8);memcpy(buf+8,next,n);n+=8;assert(cp_tech_lookup(buf,n,g1,"HP LaserJet 4")==1);
        n=cp_tech_update(buf,n,g2,"PS",1,next);assert(!memchr(next,'g',8) && cp_tech_lookup(next,n,g2,"PS")==1 && cp_tech_lookup(next,n,g1,"HP LaserJet 4")==1);
        assert(!cp_tech_update(buf,n,g1,"bad\nmodel",1,next) && !cp_tech_update(buf,n,g1,"",1,next));
        memcpy(buf,next,n);
        for(unsigned k=0;k<CP_TECH_ENTRIES+5;k++){uint8_t g[32];memset(g,(int)k,32);g[31]=0xee;n=cp_tech_update(buf,n,g,"M",(int)(k&1),next);assert(n<=CP_TECH_BYTES);memcpy(buf,next,n);}
        unsigned lines=0;for(size_t i=0;i<n;i++)lines+=buf[i]=='\n';assert(lines==CP_TECH_ENTRIES);
        uint8_t newest[32];memset(newest,CP_TECH_ENTRIES+4,32);newest[31]=0xee;assert(cp_tech_lookup(buf,n,newest,"M")==((CP_TECH_ENTRIES+4)&1));
        assert(cp_tech_lookup(buf,n,g2,"PS")==-1);                                            /* the oldest went first */
        struct cp_binding bb;memset(&bb,0,sizeof(bb));memcpy(bb.digest,g1,32);strcpy(bb.model,"HP LaserJet 4");
        assert(cp_tech_get(root,&bb)==-1 && !cp_tech_put(root,&bb,0) && cp_tech_get(root,&bb)==0 && !cp_tech_put(root,&bb,1) && cp_tech_get(root,&bb)==1);
        memcpy(bb.digest,g2,32);assert(cp_tech_get(root,&bb)==-1);
    }
    /* Delete Printer. */
    assert(!cp_set_default(root,a) && !cp_capture_set(root,0,a) && !cp_printer_offline(root,a,1));
    assert(!cp_printer_pause(root,a,1));id=cp_submit_raw(root,a,"queued","zz",2,NULL,NULL);assert(id>0);
    assert(cp_remove_printer(root,a)==-1 && errno==EBUSY);                              /* a document is still queued */
    assert(!cp_purge(root,a));assert(!cp_printer_pause(root,a,0));drain();
    assert(cp_remove_printer(root,CP_PRINTERS)==-1 && errno==EINVAL);
    assert(!cp_remove_printer(root,a));
    struct cp_config c;assert(!cp_config_load(root,&c) && !c.printers[a].present && c.printers[c.default_printer].present && c.default_printer!=a);
    unsigned owner;assert(!cp_capture_get(root,0,&owner) && owner==CP_PRINTERS && cp_printer_is_offline(root,a)==0);
    assert(lines_of("pointprint.bind")==0 && cp_binding_get(root,a,"Bound Laser",&g)==-1 && errno==ENOENT);
    {unsigned char got[128];size_t n;assert(cp_devmode_get(root,a,"Bound Laser",got,sizeof(got),&n)==-1 && errno==ENOENT);}   /* c30: its DEVMODE went with it */
    assert(cp_remove_printer(root,a)==-1 && errno==EINVAL);                             /* already gone */
    /* The slot is reused with nothing of the former printer; a stale binding line and capture are dropped by the add. */
    unsigned b=0;assert(!cp_add_printer(root,"Bound Laser",out,CP_PCL,&b) && b==a);
    f=fopen(file,"wb");assert(f && fprintf(f,"%u %02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x %s\t%s\n",a,
        0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,"Old","Bound Laser")>0 && !fclose(f));
    assert(!cp_remove_printer(root,a) && !cp_add_printer(root,"Bound Laser",out,CP_PCL,&b) && b==a);
    assert(cp_binding_get(root,a,"Bound Laser",&g)==-1 && errno==ENOENT && !cp_capture_get(root,0,&owner) && owner==CP_PRINTERS);
    /* Default replacement picks the first remaining printer; Windows lets the user delete every printer (continuation 19). */
    assert(!cp_set_default(root,a) && !cp_remove_printer(root,a) && !cp_config_load(root,&c) && c.default_printer==0 && c.printers[0].present);
    for(unsigned k=1;k<CP_PRINTERS;k++)if(c.printers[k].present)assert(!cp_remove_printer(root,k));
    assert(!cp_remove_printer(root,0) && !cp_config_load(root,&c));
    for(unsigned k=0;k<CP_PRINTERS;k++)assert(!c.printers[k].present);
    assert(!cp_config_has_default(&c) && c.default_printer==0);                        /* no printer installed, no default */
    assert(cp_submit_text(root,CP_PRINTERS,"t","x",1,NULL,NULL)==-1 && errno==ENODEV);   /* "print to the default" has nothing to use */
    assert(cp_submit_raw(root,CP_PRINTERS,"raw","x",1,NULL,NULL)==-1 && errno==ENODEV);
    assert(cp_submit_text(root,0,"t","x",1,NULL,NULL)==-1 && errno==EINVAL);
    assert(cp_set_default(root,0)==-1 && errno==EINVAL && cp_remove_printer(root,0)==-1 && errno==EINVAL);
    unsigned again=CP_PRINTERS;assert(!cp_add_printer(root,"Back again",out,CP_TEXT,&again) && again==0 && !cp_config_load(root,&c) && c.default_printer==0 && cp_config_has_default(&c));
    snprintf(file,sizeof(file),"%s/capture",root);unlink(file);snprintf(file,sizeof(file),"%s/pointprint.bind",root);unlink(file);snprintf(file,sizeof(file),"%s/connections",root);unlink(file);
    snprintf(file,sizeof(file),"%s/" CP_TECH_FILE,root);unlink(file);   /* c30: the cached PostScript answers */
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    char tmp[]="/tmp/ciuki-print-XXXXXX";char *p=mkdtemp(tmp);assert(p);snprintf(root,sizeof(root),"%s",p);snprintf(out,sizeof(out),"%s/output.prn",root);
    assert(sizeof(struct cp_job)==424 && sizeof(struct cp_page)==40 && sizeof(struct cp_config_file)==2988 && sizeof(struct cp_config)==5972);assert(offsetof(struct cp_job,page)==32 && offsetof(struct cp_job,title)==72 && offsetof(struct cp_job,target)==168);assert(!cp_init(root));assert(!cp_service_lock(root));assert(cp_service_lock(root)==-1 && errno==EBUSY);cp_service_unlock(root);raw_and_controls();offline_and_restart();rendering();full_and_corrupt();producers_and_lock();idle_scan();binding_and_removal();
    char path[256];snprintf(path,sizeof(path),"%s/printers",root);unlink(path);unlink(out);assert(!rmdir(root));puts("printing: PASS (queue, controls, recovery, drivers, offline, copies, range, full, idle scan, driver binding, printer removal)");return 0;
}
