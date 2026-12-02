/* SPDX-License-Identifier: MIT. Production queue regression and EMF replay. */
#define _POSIX_C_SOURCE 200809L
#include "../../apps/libprint/print.h"
#include "../../apps/libprint/internal.h"
#include "../../apps/libprint/owner.h"
#include "../../apps/libprint/provider.h"
#include "desktop/metafile_fixture.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
static const char *root;
static unsigned network_offline,network_commit_fail,network_finished,network_cancelled,network_size;
static uint32_t network_token[4];
static char network_data[4096];
static const char *expected_network;
static const char *reconfigure_port;
static unsigned reconfigure_printer;
const int cp_network_provider=1; /* this fixture is the network provider */
int cp_network_write(const struct cp_network_job *job,uint32_t offset,const void *data,size_t n){
    assert(cp_port_network(job->target) && job->id && job->queue && n<=1024 && offset+n<=sizeof(network_data));
    if(expected_network)assert(!strcmp(job->target,expected_network));
    if(reconfigure_port){
        struct cp_config c;assert(!cp_config_load(root,&c));
        strcpy(c.printers[reconfigure_printer].port,reconfigure_port);reconfigure_port=NULL;
        assert(!cp_printer_update(root,reconfigure_printer,&c.printers[reconfigure_printer]));
    }
    if(network_offline){errno=ENETDOWN;return -1;}
    if(!offset)memcpy(network_token,job->token,sizeof(network_token));
    else assert(!memcmp(network_token,job->token,sizeof(network_token)));
    if(n>333)n=333;memcpy(network_data+offset,data,n);if(offset+n>network_size)network_size=(unsigned)(offset+n);return (int)n;
}
int cp_network_finish(const struct cp_network_job *job){
    if(expected_network)assert(!strcmp(job->target,expected_network));
    assert(network_size==job->bytes && !memcmp(network_token,job->token,sizeof(network_token)));
    if(network_commit_fail){errno=EIO;return -1;}network_finished++;return 0;
}
int cp_network_cancel(const struct cp_network_job *job){assert(cp_port_network(job->target));if(expected_network)assert(!strcmp(job->target,expected_network));network_cancelled++;return 0;}
static void path(char out[512],unsigned id,const char *leaf){snprintf(out,512,"%s/j%03u/%s",root,id,leaf);}
static void put(const char *p,const void *b,size_t n){FILE *f=fopen(p,"wb");assert(f);assert(fwrite(b,1,n,f)==n);assert(!fclose(f));}
static void drain(void){for(unsigned i=0;i<2000;i++){int n=cp_service_step(root);assert(n>=0);if(!n)return;}assert(!"stuck");}
static void local_port_changes(unsigned printer,const char *output){
    char next[CP_PATH],payload[2500],actual[5000];snprintf(next,sizeof(next),"%s/next",root);
    for(unsigned i=0;i<sizeof(payload);i++)payload[i]=(char)('a'+i%26);
    for(unsigned whole=0;whole<3;whole++){
        struct cp_page page;cp_page_default(&page);page.copies=2;
        int id=cp_submit_raw(root,printer,"Pinned delivery",payload,sizeof(payload),&page,NULL);assert(id>0);
        assert(cp_service_step(root)==1);struct cp_job j;
        assert(!cp_job_read(root,id,&j) && j.offset==1024);
        assert(!cp_job_control(root,id,CP_PAUSE) && !cp_service_step(root));
        struct cp_config c;assert(!cp_config_load(root,&c));strcpy(c.printers[printer].port,whole==2?"//other/printer":next);
        assert(!(whole?cp_config_save(root,&c):cp_printer_update(root,printer,&c.printers[printer])));
        assert(!cp_job_control(root,id,CP_RESUME));
        /* No process-local route cache can make this pass. */
        pid_t child=fork();assert(child>=0);if(!child){drain();_exit(0);}int status;
        assert(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==0);
        assert(cp_job_read(root,id,&j)<0 && access(next,F_OK)<0);
        FILE *f=fopen(output,"rb");assert(f && fread(actual,1,sizeof(actual),f)==sizeof(actual) && fgetc(f)==EOF && !fclose(f));
        assert(!memcmp(actual,payload,sizeof(payload)) && !memcmp(actual+sizeof(payload),payload,sizeof(payload)));
        assert(!unlink(output));strcpy(c.printers[printer].port,output);assert(!cp_config_save(root,&c));
    }
    puts("PASS native Properties and whole-config port changes preserve paused partial delivery, copies and worker restart");
}
static void legacy_route(unsigned printer,const char *output){
    char next[CP_PATH],p[512],payload[2048],actual[2048];memset(payload,'L',sizeof(payload));
    snprintf(next,sizeof(next),"%s/legacy-next",root);
    int id=cp_submit_raw(root,printer,"Legacy partial",payload,sizeof(payload),NULL,NULL);assert(id>0);
    assert(cp_service_step(root)==1);struct cp_job j;assert(!cp_job_read(root,id,&j) && j.offset==1024);
    j.target[0]=0;path(p,id,"job");put(p,&j,sizeof(j));
    struct cp_config c;assert(!cp_config_load(root,&c));strcpy(c.printers[printer].port,next);assert(!cp_config_save(root,&c));
    assert(!cp_service_step(root) && !cp_job_read(root,id,&j) && j.state==CP_ERROR && j.offset==1024);
    assert(access(next,F_OK)<0);path(p,id,"data");assert(!access(p,F_OK));
    assert(!cp_job_control(root,id,CP_RESUME) && !cp_service_step(root));
    assert(!cp_job_read(root,id,&j) && j.state==CP_ERROR);
    strcpy(c.printers[printer].port,"//unrelated/printer");assert(!cp_config_save(root,&c));
    unsigned cancelled=network_cancelled;
    assert(!cp_job_control(root,id,CP_CANCEL) && !cp_service_step(root));
    assert(!cp_job_read(root,id,&j) && j.state==CP_ERROR && network_cancelled==cancelled);
    strcpy(c.printers[printer].port,next);assert(!cp_config_save(root,&c));
    assert(!cp_job_control(root,id,CP_RESTART));drain();assert(cp_job_read(root,id,&j)<0);
    FILE *f=fopen(next,"rb");assert(f && fread(actual,1,sizeof(actual),f)==sizeof(actual) && fgetc(f)==EOF && !fclose(f) && !memcmp(actual,payload,sizeof(actual)));
    assert(!unlink(next) && !unlink(output));strcpy(c.printers[printer].port,output);assert(!cp_config_save(root,&c));
    /* A never-started job can safely follow a new route; explicit file
     * output stays independent of every subsequent printer port change. */
    id=cp_submit_raw(root,printer,"Queued",payload,sizeof(payload),NULL,NULL);assert(id>0);
    strcpy(c.printers[printer].port,next);assert(!cp_printer_update(root,printer,&c.printers[printer]));drain();
    assert(access(output,F_OK)<0 && !unlink(next));
    id=cp_submit_raw(root,printer,"Explicit file",payload,sizeof(payload),NULL,output);assert(id>0);
    assert(cp_service_step(root)==1);strcpy(c.printers[printer].port,"//other/printer");assert(!cp_config_save(root,&c));drain();
    assert(cp_job_read(root,id,&j)<0 && access(next,F_OK)<0 && !unlink(output));
    strcpy(c.printers[printer].port,output);assert(!cp_config_save(root,&c));
    id=cp_submit_raw(root,printer,"Checkpoint before output",payload,sizeof(payload),NULL,NULL);assert(id>0);
    path(p,id,"job.bak");assert(!mkdir(p,0700));
    assert(cp_service_step(root)<0 && access(output,F_OK)<0);
    assert(!cp_job_read(root,id,&j) && !j.target[0] && !j.offset);
    assert(!rmdir(p));drain();assert(!unlink(output));
    puts("PASS legacy unbound offsets fail closed until Restart, queued jobs follow new ports and explicit output remains pinned");
}
/* Independently encoded sparse text: one character at the end of every
 * row. A 16,428-byte page expands to 83,641 bytes of text and CRLF/formfeed. */
static void text_emf_file(const char *name,unsigned pages){
    unsigned char b[16428]={0};mf32(b,1);mf32(b+4,88);mf32(b+40,0x464d4520);
    mf32(b+44,0x10000);mf32(b+48,sizeof(b));mf32(b+52,206);
    mf32(b+72,3264);mf32(b+76,3264);mf32(b+80,864);mf32(b+84,864);
    for(unsigned row=0;row<204;row++){
        unsigned char *r=b+88+row*80;mf32(r,83);mf32(r+4,80);
        mf32(r+24,1);mf32(r+28,0x3f800000);mf32(r+32,0x3f800000);
        mf32(r+36,3256);mf32(r+40,row*16);mf32(r+44,1);mf32(r+48,76);r[76]='X';
    }
    mf32(b+sizeof(b)-20,14);mf32(b+sizeof(b)-16,20);mf32(b+sizeof(b)-4,20);
    FILE *f=fopen(name,"wb");assert(f);
    for(unsigned i=0;i<pages;i++)assert(fwrite(b,1,sizeof(b),f)==sizeof(b));
    assert(!fclose(f));
}
static void invalid_render_case(unsigned printer,const char *output,int cached){
    struct cp_config c;assert(!cp_config_load(root,&c));c.printers[printer].driver=CP_TEXT;assert(!cp_config_save(root,&c));
    char input[512],converted[512];snprintf(input,sizeof(input),"%s/text.emf",root);
    snprintf(converted,sizeof(converted),"%s/replayed",root);text_emf_file(input,250);
    struct cp_page page;cp_page_default(&page);struct stat st;
    if(!cached){
        errno=0;assert(cp_emf_replay(input,converted,CP_TEXT,&page)<0 && errno==EFBIG);
        assert(access(converted,F_OK)<0); /* no incomplete publication */
        page.last=200;assert(!cp_emf_replay(input,converted,CP_TEXT,&page));
        assert(!stat(converted,&st) && st.st_size==16728200 && !unlink(converted));
        page.last=201;assert(cp_emf_replay(input,converted,CP_TEXT,&page)<0 && errno==EFBIG && access(converted,F_OK)<0);
        page.first=page.last=250;assert(!cp_emf_replay(input,converted,CP_TEXT,&page));
        assert(!stat(converted,&st) && st.st_size==83641 && !unlink(converted));
        page.first=251;page.last=0;assert(!cp_emf_replay(input,converted,CP_TEXT,&page));
        assert(!stat(converted,&st) && !st.st_size && !unlink(converted));
        puts("PASS text EMF expansion bound, below/above boundary, selected and excluded pages");
    }
    int id=cp_submit_file(root,printer,"Oversized text EMF",input,NULL,NULL);assert(id>0);
    char p[512];path(p,id,"type");put(p,"E",1);
    if(cached){
        path(p,id,"render");int fd=open(p,O_WRONLY|O_CREAT,0600);assert(fd>=0 && !ftruncate(fd,cached==1?CP_MAX_BYTES+1:0) && !close(fd));
        path(p,id,"render.tmp");put(p,"stale",5);
        if(cached==2){
            struct cp_job j;assert(!cp_job_read(root,id,&j));j.offset=1;
            snprintf(j.target,sizeof(j.target),"%s",output);path(p,id,"job");put(p,&j,sizeof(j));
        }
    }
    int later=cp_submit_raw(root,printer,"Later job","ok",2,NULL,NULL);assert(later>id);
    assert(cp_service_step(root)==1);struct cp_job j;
    assert(!cp_job_read(root,id,&j) && j.state==CP_ERROR && j.offset==(cached==2?1u:0u));
    assert(cp_job_read(root,later,&j)<0);
    FILE *f=fopen(output,"rb");assert(f && fgetc(f)=='o' && fgetc(f)=='k' && fgetc(f)==EOF && !fclose(f));
    path(p,id,"render");assert(access(p,F_OK)<0);path(p,id,"render.tmp");assert(access(p,F_OK)<0);
    path(p,id,"data");assert(!stat(p,&st) && st.st_size==4107000);
    assert(!cp_service_step(root));assert(!cp_job_control(root,id,CP_CANCEL));drain();
    assert(cp_job_read(root,id,&j)<0 && !unlink(output) && !unlink(input));
    puts("PASS oversized render becomes Error, removes cached/temp output, retains input and delivers later job");
}
int main(int argc,char **argv){
    assert(argc==2 || argc==3);setbuf(stdout,NULL);root=argv[1];assert(!cp_init(root));
    char output[512];snprintf(output,sizeof(output),"%s/output",root);
    unsigned printer;assert(!cp_add_printer(root,"EMF PostScript",output,CP_POSTSCRIPT,&printer));
    if(argc==3){
        invalid_render_case(printer,output,!strcmp(argv[2],"cached")?1:!strcmp(argv[2],"truncated")?2:0);
        snprintf(output,sizeof(output),"%s/printers",root);assert(!unlink(output) && !rmdir(root));return 0;
    }
    assert(!cp_printer_offline(root,printer,1));
    int id=cp_submit_raw(root,printer,"Deferred","abc",3,NULL,NULL);assert(id>0);
    assert(!cp_service_step(root));struct cp_job j;assert(!cp_job_read(root,id,&j) && j.state==CP_OFFLINE && !j.offset);
    assert(access(output,F_OK)<0);assert(cp_printer_is_offline(root,printer)==1);
    assert(!cp_printer_pause(root,printer,1) && !cp_printer_offline(root,printer,0));assert(!cp_service_step(root));
    assert(!cp_printer_pause(root,printer,0));drain();assert(!unlink(output));
    puts("PASS explicit offline persists, retains data, and is independent of pause");
    local_port_changes(printer,output);
    legacy_route(printer,output);
    struct mf_fixture em=mf_emf();unsigned char pages[8192];memcpy(pages,em.b,em.n);memcpy(pages+em.n,em.b,em.n);
    struct cp_page page;cp_page_default(&page);page.copies=2;
    id=cp_submit_emf(root,printer,"Two EMF pages",pages,em.n*2,&page,NULL);assert(id>0);
    assert(!cp_job_control(root,id,CP_PAUSE));assert(!cp_service_step(root));assert(access(output,F_OK)<0);
    assert(!cp_job_control(root,id,CP_RESUME));drain();assert(cp_job_read(root,id,&j)<0);
    FILE *f=fopen(output,"rb");assert(f);char b[32000];size_t n=fread(b,1,sizeof(b)-1,f);b[n]=0;assert(!fclose(f));
    unsigned shows=0;for(char *s=b;(s=strstr(s,"showpage"));s+=8)shows++;assert(shows==4);assert(strstr(b,"colorimage"));assert(!unlink(output));
    puts("PASS consecutive standard EMF pages, pause/resume, background replay and copies");
    unsigned char bad[128]={0};
    id=cp_submit_emf(root,printer,"Bad EMF",bad,sizeof(bad),NULL,NULL);assert(id>0);assert(!cp_service_step(root));
    assert(!cp_job_read(root,id,&j) && j.state==CP_ERROR && !j.offset && access(output,F_OK)<0);
    assert(!cp_job_control(root,id,CP_CANCEL));drain();
    memset(pages+em.n,0,88);
    id=cp_submit_emf(root,printer,"Bad second page",pages,em.n+88,NULL,NULL);assert(id>0);assert(!cp_service_step(root));
    assert(!cp_job_read(root,id,&j) && j.state==CP_ERROR && access(output,F_OK)<0);
    assert(!cp_job_control(root,id,CP_CANCEL));drain();
    puts("PASS malformed EMF retains source, reports Error, produces no partial output and can be cancelled");
    /* A producer dies immediately before the final metadata rename. */
    pid_t child=fork();assert(child>=0);if(!child)_exit(0);int status;assert(waitpid(child,&status,0)==child);
    id=cp_submit_raw(root,printer,"Recovered","safe",4,NULL,NULL);assert(id>0);
    char a[512],tmp[512];path(a,id,"job");path(tmp,id,"job.tmp");assert(!rename(a,tmp));
    path(a,id,"owner");uint32_t owner=(uint32_t)getpid();put(a,&owner,4);
    assert(!cp_recover_queue(root));assert(cp_job_read(root,id,&j)<0); /* live owner stays private */
    owner=(uint32_t)child;put(a,&owner,4);assert(cp_recover_queue(root)==1);assert(!cp_job_read(root,id,&j));drain();assert(!unlink(output));
    id=cp_submit_raw(root,printer,"Incomplete","data",4,NULL,NULL);assert(id>0);
    path(a,id,"owner");put(a,&owner,4);path(a,id,"job");assert(!unlink(a));
    path(tmp,id,"job.tmp");put(tmp,"short",5);assert(cp_recover_queue(root)==1);
    unsigned ids[CP_JOBS];assert(cp_job_ids(root,ids)==0);
    char rendered[352];FILE *orphan=cp_tempfile(root,rendered,sizeof(rendered));assert(orphan);fputs("snapshot",orphan);assert(!fclose(orphan));
    snprintf(a,sizeof(a),"%s",rendered);char *leaf=strrchr(a,'/');assert(leaf);strcpy(leaf+1,"owner");put(a,&owner,4);
    assert(cp_recover_queue(root)==1 && access(rendered,F_OK)<0);
    /* A previous boot reused this live PID. Epoch identity, not PID alone,
     * decides whether its private reservation is still active. */
    id=cp_submit_raw(root,printer,"Prior boot","epoch",5,NULL,NULL);assert(id>0);
    path(a,id,"job");path(tmp,id,"job.tmp");assert(!rename(a,tmp));
    struct cp_owner old={.pid=(uint32_t)getpid(),.magic=CP_OWNER_MAGIC,.boot="prior-boot"};
    path(a,id,"owner");put(a,&old,sizeof(old));assert(cp_recover_queue(root)==1);drain();assert(!unlink(output));
    id=cp_submit_raw(root,printer,"DOS orphan","raw",3,NULL,NULL);assert(id>0);
    path(a,id,"job");assert(!unlink(a));old.flags=CP_OWNER_DOS;old.printer=printer;path(a,id,"owner");put(a,&old,sizeof(old));
    assert(cp_recover_queue(root)==1 && !cp_job_read(root,id,&j) && j.bytes==3 && strstr(j.title,"Recovered DOS"));drain();assert(!unlink(output));
    assert(!cp_set_default(root,printer));id=cp_submit_raw(root,printer,"Legacy DOS","old",3,NULL,NULL);assert(id>0);
    path(a,id,"job");assert(!unlink(a));path(a,id,"owner");assert(!unlink(a));path(a,id,"");
    struct timespec aged[2]={{.tv_sec=time(NULL)-120},{.tv_sec=time(NULL)-120}};assert(!utimensat(AT_FDCWD,a,aged,0));
    assert(cp_recover_queue(root)==1 && !cp_job_read(root,id,&j));drain();
    char legacy_output[512];snprintf(legacy_output,sizeof(legacy_output),"%s",output);assert(!unlink(legacy_output));
    puts("PASS prior-boot PID reuse, captured DOS and owner-less legacy RAW reservations recover safely");
    assert(cp_port_valid("\\\\server\\printer") && cp_port_valid("//server/printer"));
    assert(!cp_port_valid("//server/../printer") && !cp_port_valid("//server/") && !cp_port_valid("//server/printer/file"));
    unsigned remote;assert(!cp_add_printer(root,"Network Laser","//server/printer",CP_POSTSCRIPT,&remote));
    char payload[2048];for(unsigned i=0;i<sizeof(payload);i++)payload[i]=(char)('A'+i%26);
    network_offline=1;id=cp_submit_raw(root,remote,"Offline network",payload,sizeof(payload),NULL,NULL);assert(id>0);
    int local=cp_submit_raw(root,printer,"Available local","ok",2,NULL,NULL);assert(local>0);
    assert(cp_service_step(root)==1 && cp_job_read(root,local,&j)<0);assert(!unlink(output));
    assert(!cp_job_read(root,id,&j) && j.state==CP_OFFLINE && !j.offset && !network_size);
    network_offline=0;network_commit_fail=1;
    for(unsigned i=0;i<10;i++){int progress=cp_service_step(root);assert(progress>=0);if(!progress)break;}
    assert(!cp_job_read(root,id,&j) && j.offset==sizeof(payload) && j.state==CP_OFFLINE && !network_finished);
    assert(network_size==sizeof(payload) && !memcmp(network_data,payload,sizeof(payload)));
    uint32_t token[4];memcpy(token,network_token,sizeof(token));
    network_commit_fail=0;drain();assert(network_finished==1 && cp_job_read(root,id,&j)<0);
    id=cp_submit_raw(root,remote,"Next job",payload,sizeof(payload),NULL,NULL);assert(id>0);
    assert(cp_service_step(root)==1 && memcmp(token,network_token,sizeof(token)));
    assert(!cp_job_control(root,id,CP_CANCEL));drain();assert(network_cancelled==1 && cp_job_read(root,id,&j)<0);
    puts("PASS UNC validation, offline network retention, bounded partial writes, local progress, durable tokens, completion barrier and remote cancellation");
    expected_network="//server/printer";reconfigure_printer=remote;reconfigure_port=output;
    id=cp_submit_raw(root,remote,"Port change during provider write",payload,sizeof(payload),NULL,NULL);assert(id>0);
    assert(cp_service_step(root)==1 && !reconfigure_port);
    struct cp_config c;assert(!cp_config_load(root,&c));strcpy(c.printers[remote].port,"//new/printer");assert(!cp_config_save(root,&c));
    assert(!cp_job_control(root,id,CP_RESTART));drain();
    assert(cp_job_read(root,id,&j)<0 && network_finished==2 && network_cancelled==2 && access(output,F_OK)<0);
    strcpy(c.printers[remote].port,expected_network);assert(!cp_config_save(root,&c));
    id=cp_submit_raw(root,remote,"Cancel original provider",payload,sizeof(payload),NULL,NULL);assert(id>0 && cp_service_step(root)==1);
    strcpy(c.printers[remote].port,output);assert(!cp_printer_update(root,remote,&c.printers[remote]));
    assert(!cp_job_control(root,id,CP_CANCEL));drain();assert(network_cancelled==3 && access(output,F_OK)<0);
    expected_network=NULL;
    puts("PASS active-write network-to-file/UNC port changes preserve provider target, Restart and Cancel");
    path(a,0,"");snprintf(a,sizeof(a),"%s/connections",root);(void)unlink(a);snprintf(a,sizeof(a),"%s/printers",root);assert(!unlink(a));assert(!rmdir(root));
    puts("PASS dead-producer recovery publishes complete jobs and reclaims partial jobs; live owners are retained");
    return 0;
}
