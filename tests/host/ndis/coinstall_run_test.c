/* fx-ndis round 13: Device Manager's co-installer run (dp_coinstall) over
 * scripted broker/spawn seams, ndhelper.exe's command line (shared parser
 * and formatter), the Win32 path form and the verified extraction into the
 * private folder. Authored INF and payloads only.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "apps/control/driver_pack.h"
#include "apps/ndhelper/command.h"
#include "sdk/private/registry_protocol.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static unsigned checks;
/* ---- command line ---- */
static void command_line(void)
{
    struct ndh_command c,d;memset(&c,0,sizeof(c));
    for(unsigned i=0;i<NDH_TOKEN;i++) c.token[i]=(uint8_t)(0xa0+i);
    strcpy(c.instance,"PCI\\VEN_8086&DEV_100E&SUBSYS_001E8086&REV_02\\3&2411E6FE&0&18");
    strcpy(c.inf,"C:\\Users\\Ann\\Temp\\ndha0a1a2a3\\e1000.inf");
    strcpy(c.dll[0],"C:\\Users\\Ann\\Temp\\ndha0a1a2a3\\Intel Nic.dll");strcpy(c.entry[0],"IntelNicCoInstaller");
    strcpy(c.dll[1],"C:\\Users\\Ann\\Temp\\ndha0a1a2a3\\NicCo.dll");strcpy(c.entry[1],"CoDeviceInstall");c.count=2;
    c.phase[0]=3;c.phase[1]=2;   /* round 14: registered and installed; AddReg only */
    char line[NDH_COMMAND];
    size_t n=ndh_format("C:\\System\\Win32\\ndhelper.exe",&c,line,sizeof(line));
    assert(n && n==strlen(line));
    assert(strstr(line,"C:\\System\\Win32\\ndhelper.exe install a0a1a2a3a4a5a6a7a8a9aaabacadaeaf PCI\\VEN_8086"));
    assert(strstr(line,"\"C:\\Users\\Ann\\Temp\\ndha0a1a2a3\\Intel Nic.dll\" IntelNicCoInstaller 3"));
    assert(strstr(line,"NicCo.dll CoDeviceInstall 2"));
    assert(!ndh_parse(line,&d) && !memcmp(&c,&d,sizeof(c)));checks++;
    /* A quoted program and tabs parse the same way. */
    char quoted[NDH_COMMAND];snprintf(quoted,sizeof(quoted),"\"C:\\Program Files\\x.exe\"\t%s",strchr(line,' ')+1);
    assert(!ndh_parse(quoted,&d) && !memcmp(&c,&d,sizeof(c)));checks++;
    /* Refusals. */
    static const struct { const char *line; int why; } bad[]={
        {"",NDH_BAD_SYNTAX},{"x.exe",NDH_BAD_SYNTAX},
        {"x.exe uninstall a0a1a2a3a4a5a6a7a8a9aaabacadaeaf I C:\\a.inf C:\\a.dll E 1",NDH_BAD_VERB},
        {"x.exe install A0a1a2a3a4a5a6a7a8a9aaabacadaeaf I C:\\a.inf C:\\a.dll E 1",NDH_BAD_TOKEN},
        {"x.exe install a0a1a2a3 I C:\\a.inf C:\\a.dll E 1",NDH_BAD_TOKEN},
        {"x.exe install a0a1a2a3a4a5a6a7a8a9aaabacadaeaf I a.inf C:\\a.dll E 1",NDH_BAD_ARGUMENT},
        {"x.exe install a0a1a2a3a4a5a6a7a8a9aaabacadaeaf I C:\\a.inf C:\\a.dll",NDH_BAD_ARGUMENT},
        {"x.exe install a0a1a2a3a4a5a6a7a8a9aaabacadaeaf I C:\\a.inf C:\\a.dll E,F 1",NDH_BAD_ARGUMENT},
        {"x.exe install a0a1a2a3a4a5a6a7a8a9aaabacadaeaf I C:\\a.inf \"C:\\a.dll E 1",NDH_BAD_ARGUMENT},
        {"x.exe install a0a1a2a3a4a5a6a7a8a9aaabacadaeaf I C:\\a.inf C:\\dir\\ E 1",NDH_BAD_ARGUMENT},
        {"x.exe install a0a1a2a3a4a5a6a7a8a9aaabacadaeaf I C:\\a.inf",NDH_BAD_COUNT},
        /* round 14: each helper's phase digit, 1-3 */
        {"x.exe install a0a1a2a3a4a5a6a7a8a9aaabacadaeaf I C:\\a.inf C:\\a.dll E",NDH_BAD_ARGUMENT},
        {"x.exe install a0a1a2a3a4a5a6a7a8a9aaabacadaeaf I C:\\a.inf C:\\a.dll E 0",NDH_BAD_ARGUMENT},
        {"x.exe install a0a1a2a3a4a5a6a7a8a9aaabacadaeaf I C:\\a.inf C:\\a.dll E 4",NDH_BAD_ARGUMENT},
        {"x.exe install a0a1a2a3a4a5a6a7a8a9aaabacadaeaf I C:\\a.inf C:\\a.dll E 12",NDH_BAD_ARGUMENT},
        {"x.exe remove a0a1a2a3a4a5a6a7a8a9aaabacadaeaf I",NDH_BAD_COUNT},
    };
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
        int r=ndh_parse(bad[i].line,&d);
        if(r!=bad[i].why) { fprintf(stderr,"command case %u: %d\n",i,r);assert(0); }
        checks++;
    }
    /* Nine helpers exceed NDH_HELPERS; the formatter refuses what the parser would. */
    char many[NDH_COMMAND]="x.exe install a0a1a2a3a4a5a6a7a8a9aaabacadaeaf I C:\\a.inf";
    for(unsigned i=0;i<9;i++) strcat(many," C:\\a.dll E 1");
    assert(ndh_parse(many,&d)==NDH_BAD_COUNT);
    d=c;strcpy(d.entry[0],"a b");assert(!ndh_format("C:\\x.exe",&d,line,sizeof(line)) && !line[0]);
    d=c;strcpy(d.dll[1],"C:\\a\"b.dll");assert(!ndh_format("C:\\x.exe",&d,line,sizeof(line)));
    d=c;d.count=0;assert(!ndh_format("C:\\x.exe",&d,line,sizeof(line)));
    d=c;d.phase[1]=0;assert(!ndh_format("C:\\x.exe",&d,line,sizeof(line)));
    /* round 14 (lead decision 5): remove carries no INF. */
    d=c;d.removal=1;memset(d.inf,0,sizeof(d.inf));
    n=ndh_format("C:\\System\\Win32\\ndhelper.exe",&d,line,sizeof(line));
    struct ndh_command e;assert(n && strstr(line,"ndhelper.exe remove a0a1") && !strstr(line,".inf") && !ndh_parse(line,&e) && !memcmp(&d,&e,sizeof(d)));
    assert(!ndh_format("C:\\System\\Win32\\ndhelper.exe",&c,line,40));checks+=7;
    /* Win32 path form. */
    char w[260];
    assert(!dp_win32_path("/Users/Ann/Temp/ndh01020304/e1000.inf",w,sizeof(w)) && !strcmp(w,"C:\\Users\\Ann\\Temp\\ndh01020304\\e1000.inf"));
    assert(!dp_win32_path("/Users/Andr\xc3\xa9/x.dll",w,sizeof(w)) && !strcmp(w,"C:\\Users\\Andr\xe9\\x.dll"));   /* UTF-8 to CP1252 */
    assert(dp_win32_path("/Users/\xe4\xb8\x80/x.dll",w,sizeof(w))==-EINVAL);   /* not in the ANSI page */
    assert(dp_win32_path("Users/x.dll",w,sizeof(w))==-EINVAL);
    char longer[300];memset(longer,'a',sizeof(longer));longer[0]='/';longer[299]=0;
    assert(dp_win32_path(longer,w,sizeof(w))==-EINVAL || dp_win32_path(longer,w,sizeof(w))==-ENAMETOOLONG);checks+=5;
}
/* ---- orchestration over scripted seams ---- */
static const char inf_text[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nProvider=Model\nDriverVer=1,1\n"
    "[Manufacturer]\nModel=Models,NTx86\n[Models.NTx86]\nModel=Card,PCI\\VEN_1234&DEV_5678\n"
    "[Card.NTx86]\nCopyFiles=@mini.sys\nAddReg=Values\n[Values]\nHKR,,Speed,0,auto\n"
    "[Card.NTx86.CoInstallers]\nAddReg=CoAdd\nCopyFiles=CoCopy\n"
    "[CoAdd]\nHKR,,CoInstallers32,0x00010000,\"coinst.dll,CoEntry\",\"coinst.dll,Second\",\"other.dll\"\n"
    "[CoCopy]\ncoinst.dll\nother.dll\n[DestinationDirs]\nCoCopy=11\n"
    "[Card.NTx86.Services]\nAddService=Model,2,Service\n[Service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n";
static int fetch(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{
    (void)ctx;if(strcmp(name,"model.inf")) return -ENOENT;
    *bytes=sizeof(inf_text)-1;*out=malloc(*bytes);assert(*out);memcpy(*out,inf_text,*bytes);return 0;
}
static const char *payload(const char *name)
{ return !strcmp(name,"model.inf")?inf_text:!strcmp(name,"mini.sys")?"MZmini":!strcmp(name,"coinst.dll")?"MZco":"MZother"; }
struct script {
    char log[2048];unsigned at;
    int capture,end,spawn,wait,extract_fail;int status;unsigned helpers;uint8_t seal[32];
    char command[NDH_COMMAND];unsigned extracted,removed,dirs,removed_dirs,kills;
    char made[256];
};
static void note(struct script *s,const char *text)
{ size_t n=strlen(text);assert(s->at+n<sizeof(s->log));memcpy(s->log+s->at,text,n+1);s->at+=(unsigned)n; }
static int request(void *ctx,unsigned op,int upload,uint8_t reply[64])
{
    struct script *s=ctx;char text[32];snprintf(text,sizeof(text),"R%u%s ",op,upload?"+":"");note(s,text);
    memset(reply,0,64);rb_put32(reply,1);
    if(op==RB_NDP_CAPTURE) {
        assert(upload);if(s->capture) return s->capture;
        rb_put32(reply+8,s->helpers);for(unsigned i=0;i<16;i++) reply[16+i]=(uint8_t)(0x10+i);memcpy(reply+32,s->seal,32);return 0;
    }
    assert(!upload);
    return op==RB_NDP_CAPTURE_END?s->end:0;
}
static int extract(void *ctx,const struct dp_plan *plan,unsigned file,const char *root,const char *dir,const char *name)
{
    struct script *s=ctx;(void)plan;(void)file;
    assert(!strcmp(root,"/media/pack") && !strcmp(dir,s->made));
    char text[96];snprintf(text,sizeof(text),"X%s ",name);note(s,text);s->extracted++;
    return s->extract_fail && s->extracted==(unsigned)s->extract_fail?-EILSEQ:0;
}
static int make_dir(void *ctx,const char *dir)
{ struct script *s=ctx;snprintf(s->made,sizeof(s->made),"%s",dir);note(s,"M ");s->dirs++;return 0; }
static int remove_path(void *ctx,const char *path,int directory)
{
    struct script *s=ctx;assert(!strncmp(path,s->made,strlen(s->made)));
    if(directory) { s->removed_dirs++;note(s,"D "); } else { s->removed++;note(s,"U "); }
    return 0;
}
static int spawn(void *ctx,const char *command,intptr_t *child)
{ struct script *s=ctx;note(s,"S ");snprintf(s->command,sizeof(s->command),"%s",command);*child=77;return s->spawn; }
/* Round 14 (lead decision 2): no deadline; the first wait is cancellable
 * (the installer UI's Cancel), the wait after the kill only reaps. */
static int wait_child(void *ctx,intptr_t child,int cancellable,int *status)
{
    struct script *s=ctx;assert(child==77);note(s,cancellable?"W ":"w ");
    assert(cancellable==!s->kills);
    if(!cancellable) { *status=1;return 0; }        /* reaped after the kill */
    *status=s->status;return s->wait;
}
static void kill_child(void *ctx,intptr_t child) { struct script *s=ctx;assert(child==77);note(s,"K ");s->kills++; }
static void orchestration(void)
{
    struct dp_plan *plan=calloc(1,sizeof(*plan));assert(plan);char reason[160];
    const struct ndp_device dev={.bus=2,.slot=3,.function=0,.vendor=0x1234,.device=0x5678};
    assert(!dp_parse(plan,"model.inf",&dev,2,fetch,NULL,reason));
    struct ndp_manifest *m=&plan->manifest;
    for(unsigned i=0;i<m->file_count;i++) { const char *p=payload(m->files[i].name);m->files[i].bytes=(uint32_t)strlen(p);sha256(p,strlen(p),m->files[i].hash); }
    ndp_seal(m);assert(ndp_manifest_valid(m) && m->helper_count==3);
    struct script s;struct dp_coinst_ops o={&s,request,extract,make_dir,remove_path,spawn,wait_child,kill_child};
#define RESET() do { memset(&s,0,sizeof(s));s.helpers=m->helper_count;memcpy(s.seal,m->seal,32); } while(0)
    /* Success: capture, files once each, helper, END; no ABORT. */
    RESET();
    assert(!dp_coinstall(&o,plan,"/media/pack","/Users/Ann/Temp",reason) && !reason[0]);
    assert(!strcmp(s.log,"R57+ M Xmodel.inf Xcoinst.dll Xother.dll S W R58 U U U D "));
    assert(!strcmp(s.made,"/Users/Ann/Temp/ndh10111213") && s.removed==3 && s.removed_dirs==1);
    char instance[96];dp_instance_id(&dev,instance);
    struct ndh_command c;assert(!ndh_parse(s.command,&c) && c.count==3 && !strcmp(c.instance,instance));
    assert(!strcmp(c.inf,"C:\\Users\\Ann\\Temp\\ndh10111213\\model.inf") && !strcmp(c.dll[0],"C:\\Users\\Ann\\Temp\\ndh10111213\\coinst.dll"));
    assert(!strcmp(c.entry[0],"CoEntry") && !strcmp(c.entry[1],"Second") && !strcmp(c.dll[2],"C:\\Users\\Ann\\Temp\\ndh10111213\\other.dll") &&
           !strcmp(c.entry[2],"CoDeviceInstall"));
    for(unsigned i=0;i<16;i++) assert(c.token[i]==0x10+i);
    assert(!strncmp(instance,"PCI\\VEN_1234&DEV_5678&SUBSYS_00000000&REV_00\\3&",46) && !strcmp(instance+strlen(instance)-3,"&18"));checks+=4;
    /* The root folder as the temporary directory. */
    RESET();assert(!dp_coinstall(&o,plan,"/media/pack","/",reason) && !strcmp(s.made,"/ndh10111213"));checks++;
    /* Failures: each aborts the capture and removes the folder. */
    static const struct { int capture,end,spawn,wait,status,extract,helpers,seal;const char *log,*why;int e; } bad[]={
        {-EBUSY,0,0,0,0,0,0,0,"R57+ ","Another device installation",-EBUSY},
        {-EACCES,0,0,0,0,0,0,0,"R57+ ","could not be prepared",-EACCES},
        {0,0,0,0,0,0,2,0,"R57+ R59 ","could not be prepared",-EPROTO},
        {0,0,0,0,0,0,0,1,"R57+ R59 ","could not be prepared",-EPROTO},
        {0,0,0,0,0,2,0,0,"R57+ M Xmodel.inf Xcoinst.dll U D R59 ","could not be read",-EILSEQ},
        {0,0,-ENOENT,0,0,0,0,0,"R57+ M Xmodel.inf Xcoinst.dll Xother.dll S U U U D R59 ","could not be started",-ENOENT},
        {0,0,0,0,1,0,0,0,"R57+ M Xmodel.inf Xcoinst.dll Xother.dll S W U U U D R59 ","co-installer failed",-EIO},
        {0,0,0,-ECANCELED,0,0,0,0,"R57+ M Xmodel.inf Xcoinst.dll Xother.dll S W K w U U U D R59 ","was cancelled",-ECANCELED},
        {0,-E2BIG,0,0,0,0,0,0,"R57+ M Xmodel.inf Xcoinst.dll Xother.dll S W R58 U U U D R59 ","more registry values",-E2BIG},
        {0,-EPROTO,0,0,0,0,0,0,"R57+ M Xmodel.inf Xcoinst.dll Xother.dll S W R58 U U U D R59 ","did not complete",-EPROTO},
    };
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
        RESET();s.capture=bad[i].capture;s.end=bad[i].end;s.spawn=bad[i].spawn;s.wait=bad[i].wait;s.status=bad[i].status;
        s.extract_fail=bad[i].extract;if(bad[i].helpers) s.helpers=bad[i].helpers;if(bad[i].seal) s.seal[5]^=1;
        int e=dp_coinstall(&o,plan,"/media/pack","/Users/Ann/Temp",reason);
        if(e!=bad[i].e || strcmp(s.log,bad[i].log) || !strstr(reason,bad[i].why)) {
            fprintf(stderr,"orchestration case %u: %d '%s' '%s'\n",i,e,s.log,reason);assert(0);
        }
        assert(s.dirs==s.removed_dirs);checks++;
    }
    /* fx-ndis round 14 (lead decision 5): the installed package's
     * co-installers for DIF_REMOVE, from their installed copies, only those
     * in the installed CoInstallers32 list; nothing is extracted. */
    {
        struct ndp_tail *tail=(struct ndp_tail *)NDP_TAIL_MUT(m);uint32_t saved=tail->helper_phases;
        tail->helper_phases=(saved&~(3u<<2))|(NDP_HELPER_REGISTERED<<2);ndp_seal(m);   /* helper 1: replaced by DDInstall's AddReg */
        RESET();assert(!dp_coinstall_remove(&o,m,reason) && !reason[0]);
        assert(!strcmp(s.log,"R57+ S W R58 ") && !s.dirs && !s.extracted);
        struct ndh_command rc;assert(!ndh_parse(s.command,&rc) && rc.removal && rc.count==2 && !rc.inf[0]);
        assert(!strcmp(rc.dll[0],"C:\\WINDOWS\\SYSTEM\\coinst.dll") && !strcmp(rc.entry[0],"CoEntry") &&
               !strcmp(rc.dll[1],"C:\\WINDOWS\\SYSTEM\\other.dll") && rc.phase[0]==3 && rc.phase[1]==3);
        RESET();s.wait=-ECANCELED;assert(dp_coinstall_remove(&o,m,reason)==-ECANCELED && strstr(reason,"removal was cancelled"));
        assert(!strcmp(s.log,"R57+ S W K w R59 "));
        RESET();s.status=1;assert(dp_coinstall_remove(&o,m,reason)==-EIO && !strcmp(s.log,"R57+ S W R59 "));
        RESET();s.end=-EPROTO;assert(dp_coinstall_remove(&o,m,reason)==-EPROTO && strstr(reason,"complete the removal"));
        RESET();s.capture=-EBUSY;assert(dp_coinstall_remove(&o,m,reason)==-EBUSY && !strcmp(s.log,"R57+ "));
        RESET();s.seal[0]^=1;assert(dp_coinstall_remove(&o,m,reason)==-EPROTO && !strcmp(s.log,"R57+ R59 "));
        /* No helper in the installed list: no run at all. */
        tail->helper_phases=NDP_HELPER_REGISTERED|(NDP_HELPER_REGISTERED<<2)|(NDP_HELPER_REGISTERED<<4);ndp_seal(m);
        RESET();assert(!dp_coinstall_remove(&o,m,reason) && !s.at);
        tail->helper_phases=saved;ndp_seal(m);checks+=8;
    }
    /* Packages without helpers, or not v7, are not co-installer runs. */
    struct dp_plan *plain=malloc(sizeof(*plain));assert(plain);*plain=*plan;
    plain->manifest.helper_count=0;memset(plain->manifest.helpers,0,sizeof(plain->manifest.helpers));
    RESET();assert(dp_coinstall(&o,plain,"/media/pack","/Users/Ann/Temp",reason)==-EINVAL && !s.at);
    assert(dp_coinstall(&o,plan,"/media/pack","Temp",reason)==-EINVAL && !s.at);
    assert(dp_coinstall(NULL,plan,"/media/pack","/tmp",reason)==-EINVAL);checks+=3;
    free(plain);free(plan);
#undef RESET
}
/* ---- verified extraction on the host file system ---- */
static void write_file(const char *path,const char *text)
{ int fd=open(path,O_WRONLY|O_CREAT|O_TRUNC,0600);assert(fd>=0);assert(write(fd,text,strlen(text))==(ssize_t)strlen(text));close(fd); }
static void extraction(const char *temp)
{
    struct dp_plan *plan=calloc(1,sizeof(*plan));assert(plan);char reason[160];
    const struct ndp_device dev={.vendor=0x1234,.device=0x5678};
    assert(!dp_parse(plan,"model.inf",&dev,2,fetch,NULL,reason));
    struct ndp_manifest *m=&plan->manifest;
    for(unsigned i=0;i<m->file_count;i++) { const char *p=payload(m->files[i].name);m->files[i].bytes=(uint32_t)strlen(p);sha256(p,strlen(p),m->files[i].hash); }
    char root[256],dir[256],path[300];snprintf(root,sizeof(root),"%s/media",temp);snprintf(dir,sizeof(dir),"%s/private",temp);
    assert(!mkdir(root,0700) && !mkdir(dir,0700));
    int co=-1;for(unsigned i=0;i<m->file_count;i++) { snprintf(path,sizeof(path),"%s/%s",root,plan->source[i]);write_file(path,payload(m->files[i].name));
                                                       if(!strcmp(m->files[i].name,"coinst.dll")) co=(int)i; }
    assert(co>=0);
    assert(!dp_extract_verified(plan,(unsigned)co,root,dir,"Co Installer.dll"));
    snprintf(path,sizeof(path),"%s/Co Installer.dll",dir);
    char got[16]={0};int fd=open(path,O_RDONLY);assert(fd>=0 && read(fd,got,sizeof(got))==4 && !strcmp(got,"MZco"));close(fd);
    /* An existing name is never replaced or removed. */
    assert(dp_extract_verified(plan,(unsigned)co,root,dir,"Co Installer.dll")==-EEXIST && !access(path,F_OK));
    /* Changed media bytes: refused and nothing left behind. */
    snprintf(path,sizeof(path),"%s/%s",root,plan->source[co]);write_file(path,"MZxx");
    assert(dp_extract_verified(plan,(unsigned)co,root,dir,"changed.dll") && access((snprintf(path,sizeof(path),"%s/changed.dll",dir),path),F_OK));
    write_file((snprintf(path,sizeof(path),"%s/%s",root,plan->source[co]),path),"MZcoX");
    assert(dp_extract_verified(plan,(unsigned)co,root,dir,"longer.dll") && access((snprintf(path,sizeof(path),"%s/longer.dll",dir),path),F_OK));
    /* Names Windows refuses, and indexes outside the package. */
    assert(dp_extract_verified(plan,(unsigned)co,root,dir,"a/b.dll")==-EINVAL && dp_extract_verified(plan,(unsigned)co,root,dir,"CON")==-EINVAL);
    assert(dp_extract_verified(plan,m->file_count,root,dir,"x.dll")==-EINVAL && dp_extract_verified(plan,0,"relative",dir,"x.dll")==-EINVAL);
    /* Cleanup of the fixture. */
    snprintf(path,sizeof(path),"%s/Co Installer.dll",dir);unlink(path);rmdir(dir);
    for(unsigned i=0;i<m->file_count;i++) { snprintf(path,sizeof(path),"%s/%s",root,plan->source[i]);unlink(path); }
    rmdir(root);free(plan);checks+=7;
}
int main(int argc,char **argv)
{
    assert(argc==2);
    command_line();orchestration();extraction(argv[1]);
    printf("PASS fx-ndis round 13 co-installer run: command line, Win32 paths, capture/helper/END order and every abort, verified extraction checks=%u\n",checks);
    return 0;
}
