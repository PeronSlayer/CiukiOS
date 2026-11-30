/* fx-ndis round 13: Device Manager's co-installer run (dp_coinstall) over
 * scripted broker/spawn seams, ndhelper.exe's command line (shared parser
 * and formatter), the Win32 path form and the verified extraction into the
 * private folder. Authored INF and payloads only.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "apps/control/driver_pack.h"
#include "apps/ndhelper/command.h"
#include "apps/ndhelper/netcfg_list.h"
#include "apps/control/netc_choice.h"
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
    struct script s;struct dp_coinst_ops o={&s,request,extract,make_dir,remove_path,spawn,wait_child,kill_child,NULL,NULL,NULL,NULL,NULL,NULL,NULL};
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
        struct ndp_tail *tail=&m->tail;uint32_t saved=tail->helper_phases;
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
/* ---- fx-ndis round 31: a protocol's notify object ---- */
static const char protocol_text[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=NetTrans\nClassGUID={4d36e975-e325-11ce-bfc1-08002be10318}\n"
    "Provider=Intel\nDriverVer=11/11/2004,8.01.05.0000\n"
    "[Manufacturer]\nIntel=Intel,NT.5.1\n[Intel.NT.5.1]\n\"ANS Protocol\"=P.ndi.NT.5.1,iANSProtocol\n"
    "[P.ndi.NT.5.1]\nAddReg=P.reg\nCharacteristics=0x00\nCopyFiles=P.files%s\n[P.files]\nianswxp.sys,,,2\n[N.files]\nPRONtObj.dll,,,2\n"
    "[P.reg]\nHKR,Ndi,ClsId,,{B9849E51-3495-11D3-883A-0004AC066F24}\nHKR,Ndi,ComponentDll,,\"%s\"\n"
    "HKR,Ndi,Service,,\"iANSProtocol\"\nHKR,Ndi\\Interfaces,UpperRange,,\"tdi\"\nHKR,Ndi\\Interfaces,LowerRange,,\"ndis5,ndisatm\"\n"
    "[P.ndi.NT.5.1.Services]\nAddService=iANSProtocol,0,P.svc\n"
    "[P.svc]\nServiceType=1\nStartType=3\nErrorControl=1\nServiceBinary=%%12%%\\ianswxp.sys\nLoadOrderGroup=NDIS\n"
    "[DestinationDirs]\nDefaultDestDir=11\nP.files=12\nN.files=11\n[SourceDisksNames]\n1=Disk,,,\n[SourceDisksFiles]\nianswxp.sys=1\nPRONtObj.dll=1\n";
static char protocol_input[4096];
static int protocol_fetch(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{
    (void)ctx;if(strcmp(name,"ansp.inf")) return -ENOENT;
    *bytes=strlen(protocol_input);*out=malloc(*bytes);assert(*out);memcpy(*out,protocol_input,*bytes);return 0;
}
static struct ndp_manifest *record(uint32_t kind,const struct ndp_device *dev,const char *id,const char *name,const char *upper,const char *lower)
{
    struct ndp_build b={0};
    assert(!ndp_build_put(&b,0,"adapter/Ndi\\Interfaces","UpperRange",NDP_STRING,(const uint8_t *)upper,(uint32_t)strlen(upper)+1));
    assert(!ndp_build_put(&b,1,"adapter/Ndi\\Interfaces","LowerRange",NDP_STRING,(const uint8_t *)lower,(uint32_t)strlen(lower)+1));
    struct ndp_manifest header={0};header.version=NDP_VERSION;header.size=sizeof(header);
    if(dev) header.device=*dev;
    snprintf(header.hardware_id,sizeof(header.hardware_id),"%s",id);snprintf(header.name,sizeof(header.name),"%s",name);
    struct ndp_manifest *m=NULL;assert(!ndp_build_finish(&b,&header,&m) && m);ndp_build_free(&b);
    m->tail.kind=kind;return m;
}
struct notify_env { struct ndp_manifest *records[3];unsigned count;char list[NCX_LIST_MAX];size_t list_bytes;char path[256];int fail_write; };
static struct notify_env notify;
static int n_installed(void *ctx,struct ndp_manifest ***out)
{
    (void)ctx;*out=malloc(notify.count*sizeof(**out));assert(*out);
    for(unsigned i=0;i<notify.count;i++) { (*out)[i]=malloc(notify.records[i]->size);memcpy((*out)[i],notify.records[i],notify.records[i]->size); }
    return (int)notify.count;
}
static int n_write(void *ctx,const char *path,const void *data,size_t bytes)
{
    struct script *s=ctx;note(s,"L ");
    if(notify.fail_write) return -ENOSPC;
    assert(bytes<=sizeof(notify.list));memcpy(notify.list,data,bytes);notify.list_bytes=bytes;snprintf(notify.path,sizeof(notify.path),"%s",path);
    return 0;
}
static void notify_object(void)
{
    struct dp_plan *plan=calloc(1,sizeof(*plan));assert(plan);char reason[160];
    /* The INF copies the DLL to the system directory as Microsoft requires. */
    snprintf(protocol_input,sizeof(protocol_input),protocol_text,",N.files","PRONtObj.dll");
    int e=dp_parse_component_media(plan,"ansp.inf","iANSProtocol",2,0x0409u,NULL,0,protocol_fetch,NULL,reason);
    if(e) fprintf(stderr,"protocol: %d %s\n",e,reason);
    struct ndp_manifest *m=&plan->manifest;
    assert(!e && m->tail.kind==NDP_KIND_PROTOCOL && m->helper_count==1 && !strcmp(m->helpers[0].entry,NDP_NOTIFY_ENTRY));
    assert(ndp_notify_helper(m)==0 && !strcmp(ndp_destination_name(m,m->helpers[0].file),"PRONtObj.dll"));
    for(unsigned i=0;i<m->file_count;i++) { const char *p=m->files[i].name;m->files[i].bytes=(uint32_t)strlen(p);sha256(p,strlen(p),m->files[i].hash); }
    ndp_seal(m);assert(ndp_manifest_valid(m));
    char clsid[39];assert(ndp_notify_clsid(m,clsid) && !strcmp(clsid,"{B9849E51-3495-11D3-883A-0004AC066F24}"));checks++;
    /* An INF that leaves the DLL to the vendor's setup: taken from the INF's folder, to DIRID 11. */
    snprintf(protocol_input,sizeof(protocol_input),protocol_text,"","PRONtObj.dll");
    struct dp_plan *companion=calloc(1,sizeof(*companion));assert(companion);
    assert(!dp_parse_component_media(companion,"ansp.inf","iANSProtocol",2,0x0409u,NULL,0,protocol_fetch,NULL,reason));
    int h=-1;for(unsigned i=0;i<companion->manifest.helper_count;i++) if(!strcmp(companion->manifest.helpers[i].entry,NDP_NOTIFY_ENTRY)) h=(int)i;
    assert(h==0);unsigned f=companion->manifest.helpers[0].file;
    assert(companion->manifest.destinations[f].dirid==11 && !strcmp(companion->source[f],"PRONtObj.dll"));
    /* A full path in the system directory is accepted; elsewhere, a missing ClsID, a bad GUID: refused. */
    snprintf(protocol_input,sizeof(protocol_input),protocol_text,",N.files","%11%\\PRONtObj.dll");
    e=dp_parse_component_media(companion,"ansp.inf","iANSProtocol",2,0x0409u,NULL,0,protocol_fetch,NULL,reason);
    if(e) fprintf(stderr,"system path: %d %s\n",e,reason);
    assert(!e && companion->manifest.helper_count==1);
    snprintf(protocol_input,sizeof(protocol_input),protocol_text,",N.files","C:\\Program Files\\Intel\\PRONtObj.dll");
    assert(dp_parse_component_media(companion,"ansp.inf","iANSProtocol",2,0x0409u,NULL,0,protocol_fetch,NULL,reason)==-EINVAL && strstr(reason,"outside the system directory"));
    char broken[4096];snprintf(broken,sizeof(broken),protocol_text,",N.files","PRONtObj.dll");
    char *at=strstr(broken,"{B9849E51");at[3]='X';snprintf(protocol_input,sizeof(protocol_input),"%s",broken);
    assert(dp_parse_component_media(companion,"ansp.inf","iANSProtocol",2,0x0409u,NULL,0,protocol_fetch,NULL,reason)==-EINVAL && strstr(reason,"not a GUID"));
    snprintf(broken,sizeof(broken),protocol_text,",N.files","PRONtObj.dll");at=strstr(broken,"HKR,Ndi,ClsId");memcpy(at,"HKR,Ndi,ClsXx",13);
    snprintf(protocol_input,sizeof(protocol_input),"%s",broken);
    assert(dp_parse_component_media(companion,"ansp.inf","iANSProtocol",2,0x0409u,NULL,0,protocol_fetch,NULL,reason)==-EINVAL && strstr(reason,"both Ndi ClsID"));
    free(companion);checks++;
    /* The component list: the protocol, two adapters (one binds nothing), a virtual package's slots. */
    const struct ndp_device a1={.bus=2,.slot=3,.vendor=0x8086,.device=0x100e,.sub_vendor=0x8086,.sub_device=0x001e,.revision=2};
    const struct ndp_device a2={.bus=2,.slot=4,.vendor=0x8086,.device=0x1076};
    notify.records[0]=record(NDP_KIND_MINIPORT,&a1,"PCI\\VEN_8086&DEV_100E","Intel(R) PRO/1000 MT","ndis5","ethernet");
    notify.records[1]=record(NDP_KIND_VIRTUAL,NULL,"iANSMiniport","Intel(R) ANS virtual adapter","ndis5","nolower");
    notify.records[2]=record(NDP_KIND_MINIPORT,&a2,"PCI\\VEN_8086&DEV_1076","Intel(R) PRO/1000 CT","ndis5","ethernet");
    notify.count=3;
    static char text[NCX_LIST_MAX];
    int n=dp_netcfg_list(m,notify.records,3,text,sizeof(text));assert(n>0);
    struct ncx_list *l=calloc(1,sizeof(*l));assert(l && !ncx_list_parse(text,(size_t)n,l));
    assert(l->count==3 && l->slots==NDP_VIRTUAL_SLOTS);
    char guid[39],ref[39];
    ndp_component_guid(m->package,ref);ncx_guid_format(&l->component[0].instance,guid);assert(!strcmp(guid,ref));
    assert(l->component[0].cls==NCX_CLASS_NETTRANS && !strcmp(l->component[0].id,"iansprotocol") && !strcmp(l->component[0].bind_name,"iANSProtocol"));
    assert(!strcmp(l->component[0].param_key,"System\\CurrentControlSet\\Services\\iANSProtocol\\Parameters"));
    assert(!strcmp(l->component[0].lower,"ndis5,ndisatm") && !strcmp(l->component[0].upper,"tdi"));
    ndp_adapter_guid(&a1,ref);ncx_guid_format(&l->component[1].instance,guid);assert(!strcmp(guid,ref) && !strcmp(l->component[1].bind_name,ref));
    char devnode[96];dp_instance_id(&a1,devnode);assert(!strcmp(l->component[1].devnode,devnode) && l->component[1].characteristics==NCX_NCF_PHYSICAL);
    assert(strstr(l->component[2].param_key,"\\0001") && !strcmp(l->component[2].id,"pci\\ven_8086&dev_1076"));
    char number[5];ndp_virtual_slot(m->package,3,ref,number);ncx_guid_format(&l->slot[3].instance,guid);
    assert(!strcmp(guid,ref) && !strcmp(number,"0103") && strstr(l->slot[3].param_key,"\\0103") && !strcmp(l->slot[3].id,"iansminiport"));
    assert(l->slot[3].characteristics==NCX_NCF_VIRTUAL && !strcmp(l->slot[3].devnode,"ROOT\\NET\\0003"));
    /* The same identity the adapter's NDIS host publishes (native_ndis.c). */
    char identity[96];uint8_t digest[32];
    snprintf(identity,sizeof(identity),"ciukios-netcfg:%02x:%02x.%x:%04x:%04x:%04x:%04x",a1.bus,a1.slot,a1.function,a1.vendor,a1.device,a1.sub_vendor,a1.sub_device);
    sha256(identity,strlen(identity),digest);digest[6]=(uint8_t)((digest[6]&0x0f)|0x80);digest[8]=(uint8_t)((digest[8]&0x3f)|0x80);
    char expect[39];snprintf(expect,sizeof(expect),"{%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X}",digest[0],digest[1],digest[2],
                              digest[3],digest[4],digest[5],digest[6],digest[7],digest[8],digest[9],digest[10],digest[11],digest[12],digest[13],digest[14],digest[15]);
    ndp_adapter_guid(&a1,ref);assert(!strcmp(ref,expect));
    /* Not a protocol, too small a buffer. */
    assert(dp_netcfg_list(notify.records[0],notify.records,3,text,sizeof(text))==-EINVAL);
    assert(dp_netcfg_list(m,notify.records,3,text,64)==-E2BIG);
    free(l);checks++;
    /* The run: capture, private folder, list, the DLL, ndhelper notify, END; cleanup removes both files. */
    struct script s;struct dp_coinst_ops o={&s,request,extract,make_dir,remove_path,spawn,wait_child,kill_child,n_installed,n_write,NULL,NULL,NULL,NULL,NULL};
#define RESET() do { memset(&s,0,sizeof(s));s.helpers=m->helper_count;memcpy(s.seal,m->seal,32);notify.fail_write=0; } while(0)
    RESET();
    e=dp_coinstall(&o,plan,"/media/pack","/Users/Ann/Temp",reason);
    if(e) fprintf(stderr,"notify run: %d %s log=%s\n",e,reason,s.log);
    assert(!e && !strcmp(s.log,"R57+ M L XPRONtObj.dll S W R58 U U D "));
    assert(!strcmp(notify.path,"/Users/Ann/Temp/ndh10111213/netcfg.lst"));
    struct ndh_command c;assert(!ndh_parse(s.command,&c) && c.notify==1 && !c.removal);
    assert(!strcmp(c.dll[0],"C:\\Users\\Ann\\Temp\\ndh10111213\\PRONtObj.dll") && !strcmp(c.clsid,"{B9849E51-3495-11D3-883A-0004AC066F24}"));
    assert(!strcmp(c.list,"C:\\Users\\Ann\\Temp\\ndh10111213\\netcfg.lst"));
    l=calloc(1,sizeof(*l));assert(!ncx_list_parse(notify.list,notify.list_bytes,l) && l->count==3);free(l);checks++;
    /* The list cannot be written / the helper fails: aborted, folder removed. */
    RESET();notify.fail_write=1;
    assert(dp_coinstall(&o,plan,"/media/pack","/Users/Ann/Temp",reason)==-ENOSPC && strstr(reason,"notify object could not be prepared"));
    assert(!strcmp(s.log,"R57+ M L U D R59 "));
    RESET();s.status=1;assert(dp_coinstall(&o,plan,"/media/pack","/Users/Ann/Temp",reason)==-EIO);
    assert(!strcmp(s.log,"R57+ M L XPRONtObj.dll S W U U D R59 "));checks++;
    /* Without the seams (an older caller), nothing runs. */
    struct dp_coinst_ops bare=o;bare.installed=NULL;
    RESET();assert(dp_coinstall(&bare,plan,"/media/pack","/Users/Ann/Temp",reason)==-EINVAL && !strcmp(s.log,"R57+ M U D R59 "));checks++;
    /* Removal: the installed DIRID 11 copy, unnotify, the list in a private folder. */
    RESET();
    e=dp_notify_remove(&o,m,"/Users/Ann/Temp",reason);
    if(e) fprintf(stderr,"notify remove: %d %s log=%s\n",e,reason,s.log);
    assert(!e && !strcmp(s.log,"R57+ M L S W R58 U D "));
    assert(!ndh_parse(s.command,&c) && c.notify==2 && c.removal && !strcmp(c.dll[0],"C:\\WINDOWS\\SYSTEM\\PRONtObj.dll"));
    RESET();s.wait=-ECANCELED;assert(dp_notify_remove(&o,m,"/Users/Ann/Temp",reason)==-ECANCELED && strstr(reason,"removal was cancelled"));
    assert(!strcmp(s.log,"R57+ M L S W K w U D R59 "));
    RESET();assert(dp_notify_remove(&o,notify.records[0],"/Users/Ann/Temp",reason)==-EINVAL && !s.at);checks++;
    /* fx-ndis round 32: the installed protocol with a virtual adapter its notify object installed in slot 0
     * (ComponentId, DriverDesc and Characteristics in its "instance/{GUID}" record); the virtual package
     * records its own Characteristics (NCF_NOT_USER_REMOVABLE, as ANSM2KXP.INF's 0x80a1). */
    {
        char slot0[39],number0[5],view[64];ndp_virtual_slot(m->package,0,slot0,number0);snprintf(view,sizeof(view),"instance/%s",slot0);
        struct ndp_build b={0};assert(!ndp_build_load(&b,m));
        const uint8_t chars[4]={0xa1,0x80,0,0};
        assert(!ndp_build_put(&b,b.count,view,"",NDP_PRIVATE_KEY,NULL,0));
        assert(!ndp_build_put(&b,b.count,view,"ComponentId",NDP_STRING,(const uint8_t *)"iansminiport",13));
        assert(!ndp_build_put(&b,b.count,view,"DriverDesc",NDP_STRING,(const uint8_t *)"Team #1",8));
        assert(!ndp_build_put(&b,b.count,view,"Characteristics",NDP_DWORD,chars,4));
        struct ndp_manifest *installed=NULL;assert(!ndp_build_finish(&b,m,&installed));ndp_build_free(&b);
        installed->tail.kind=m->tail.kind;ndp_seal(installed);
        struct ndp_build vb={0};assert(!ndp_build_load(&vb,notify.records[1]));
        assert(!ndp_build_put(&vb,vb.count,"adapter/","Characteristics",NDP_DWORD,chars,4));
        struct ndp_manifest *virtual=NULL;assert(!ndp_build_finish(&vb,notify.records[1],&virtual));ndp_build_free(&vb);
        virtual->tail.kind=NDP_KIND_VIRTUAL;
        assert(dp_component_characteristics(virtual,1)==0x80a1 && dp_component_characteristics(notify.records[1],1)==1 &&
               dp_component_characteristics(NULL,7)==7);
        free(notify.records[1]);notify.records[1]=virtual;
        /* The list from the installed record: slot 0 is an installed component (C), the others free slots (I). */
        n=dp_netcfg_list(installed,notify.records,3,text,sizeof(text));assert(n>0);
        l=calloc(1,sizeof(*l));assert(!ncx_list_parse(text,(size_t)n,l));
        assert(l->count==4 && l->slots==NDP_VIRTUAL_SLOTS-1);
        ncx_guid_format(&l->component[3].instance,guid);assert(!strcmp(guid,slot0));
        assert(l->component[3].cls==NCX_CLASS_NET && !strcmp(l->component[3].id,"iansminiport") && !strcmp(l->component[3].display,"Team #1"));
        assert(l->component[3].characteristics==0x80a1 && strstr(l->component[3].param_key,"\\0100") && !strcmp(l->component[3].devnode,"ROOT\\NET\\0000"));
        assert(l->slot[0].characteristics==0x80a1 && strstr(l->slot[0].param_key,"\\0101"));
        free(l);checks++;
        /* Properties: the INF-only plan re-staged, the list from the installed record, ndhelper properties [adapter]. */
        free(notify.records[2]);notify.records[2]=installed;   /* the store lists the installed protocol (freed below) */
        char adapter[39];ndp_adapter_guid(&a1,adapter);
        RESET();
        e=dp_configure(&o,plan,"/media/pack","/Users/Ann/Temp",DP_CONFIGURE_PROPERTIES,adapter,reason);
        if(e) fprintf(stderr,"properties run: %d %s log=%s\n",e,reason,s.log);
        assert(!e && !strcmp(s.log,"R57+ M L XPRONtObj.dll S W R58 U U D "));
        assert(!ndh_parse(s.command,&c) && c.notify==3 && !c.removal && !strcmp(c.target,adapter));
        l=calloc(1,sizeof(*l));assert(!ncx_list_parse(notify.list,notify.list_bytes,l) && l->count==3 && !strcmp(l->component[2].display,"Team #1"));free(l);
        /* Without an adapter context; the user cancels (status 4): nothing recorded, the capture aborted. */
        RESET();assert(!dp_configure(&o,plan,"/media/pack","/Users/Ann/Temp",DP_CONFIGURE_PROPERTIES,NULL,reason));
        assert(!ndh_parse(s.command,&c) && c.notify==3 && !c.target[0]);
        RESET();s.status=4;
        assert(dp_configure(&o,plan,"/media/pack","/Users/Ann/Temp",DP_CONFIGURE_PROPERTIES,NULL,reason)==-EALREADY);
        assert(!strcmp(reason,"No change was made.") && !strcmp(s.log,"R57+ M L XPRONtObj.dll S W U U D R59 "));checks+=3;
        /* Device Manager's removal of the virtual adapter: ndhelper deinstall GUID. */
        RESET();assert(!dp_configure(&o,plan,"/media/pack","/Users/Ann/Temp",DP_CONFIGURE_DEINSTALL,slot0,reason));
        assert(!ndh_parse(s.command,&c) && c.notify==4 && !strcmp(c.target,slot0));
        /* Refusals: another verb, a removal without its component, a package without a notify object. */
        RESET();assert(dp_configure(&o,plan,"/media/pack","/Users/Ann/Temp",1,NULL,reason)==-EINVAL && !s.at);
        assert(dp_configure(&o,plan,"/media/pack","/Users/Ann/Temp",DP_CONFIGURE_DEINSTALL,NULL,reason)==-EINVAL && !s.at);
        struct dp_plan *plain=calloc(1,sizeof(*plain));assert(plain);memcpy(&plain->manifest,notify.records[0],notify.records[0]->size);
        assert(dp_configure(&o,plain,"/media/pack","/Users/Ann/Temp",DP_CONFIGURE_PROPERTIES,NULL,reason)==-EINVAL && !s.at);
        free(plain);checks+=2;
    }
#undef RESET
    for(unsigned i=0;i<3;i++) free(notify.records[i]);
    free(plan);
}
/* fx-ndis round 32 (agent I): another installed component with its own
 * notify object: listed with its class, its DLL verified from its store copy
 * into its own subfolder and named by an N line for RaisePropertyUi. */
static int sub_fail;
static int make_dir_nested(void *ctx,const char *dir)
{
    struct script *s=ctx;size_t n=strlen(s->made);
    if(n && !strncmp(dir,s->made,n) && dir[n]=='/') { note(s,"m ");s->dirs++;return sub_fail==1?-ENOSPC:0; }
    return make_dir(ctx,dir);
}
static int extract_installed(void *ctx,const struct ndp_manifest *m,unsigned i,const char *dir,const char *name)
{
    struct script *s=ctx;
    assert(i<m->file_count && !strcmp(m->package,"netclient-ciuki_client") && !strcmp(dir,"/Users/Ann/Temp/ndh10111213/c2"));
    char text[96];snprintf(text,sizeof(text),"Y%s ",name);note(s,text);
    return sub_fail==2?-EILSEQ:0;
}
/* fx-ndis round 33 (agent D, lead decision 5): SelectAndInstall's Have Disk during a notify object's run. The
 * helper's request (its private folder) reaches have_disk between wait steps; the answer (the chosen
 * component's I lines, or CANCEL) is written back there; the run goes on to END. A protocol answers its own
 * line, a virtual adapter one line per slot of the protocol that asked. */
static unsigned disk_steps,disk_reads,disk_asked;static int disk_cancel;static struct ndp_manifest *disk_chosen,*disk_protocol;
static char disk_class[16];
static int disk_wait_step(void *ctx,intptr_t child,int *status)
{ struct script *s=ctx;assert(child==77);note(s,"w1 ");if(++disk_steps<4) return 0;*status=s->status;return 1; }
static int disk_read(void *ctx,const char *path,char *out,size_t cap,size_t *got)
{
    (void)ctx;disk_reads++;assert(strstr(path,"/havedisk.req"));
    if(disk_steps!=2) return -ENOENT;
    *got=ncx_havedisk_request(out,cap,NCX_CLASS_NETTRANS);assert(*got);return 0;
}
static int disk_have(void *ctx,const char *cls,char *out,size_t cap)
{
    struct script *s=ctx;note(s,"H ");disk_asked++;snprintf(disk_class,sizeof(disk_class),"%s",cls);
    if(disk_cancel) return -ECANCELED;
    return dp_havedisk_answer(disk_chosen,disk_protocol,out,cap);
}
static void have_disk_run(void)
{
    struct dp_plan *plan=calloc(1,sizeof(*plan));assert(plan);char reason[160];
    snprintf(protocol_input,sizeof(protocol_input),protocol_text,",N.files","PRONtObj.dll");
    assert(!dp_parse_component_media(plan,"ansp.inf","iANSProtocol",2,0x0409u,NULL,0,protocol_fetch,NULL,reason));
    struct ndp_manifest *m=&plan->manifest;
    for(unsigned i=0;i<m->file_count;i++) { const char *q=m->files[i].name;m->files[i].bytes=(uint32_t)strlen(q);sha256(q,strlen(q),m->files[i].hash); }
    ndp_seal(m);
    /* The component on the disk: another protocol. */
    struct ndp_manifest *chosen=malloc(m->size);assert(chosen);memcpy(chosen,m,m->size);
    snprintf(chosen->package,sizeof(chosen->package),"nettrans-disk_proto");snprintf(chosen->hardware_id,sizeof(chosen->hardware_id),"disk_proto");
    snprintf(chosen->service,sizeof(chosen->service),"DiskProto");snprintf(chosen->name,sizeof(chosen->name),"Protocol From Disk");
    disk_chosen=chosen;disk_protocol=m;
    static char text[NCX_LIST_MAX];struct ncx_list *l=calloc(1,sizeof(*l));unsigned first=0;assert(l);
    int n=dp_havedisk_answer(chosen,m,text,sizeof(text));assert(n>0);
    assert(ncx_havedisk_answer_parse(text,(size_t)n,NCX_CLASS_NETTRANS,l,&first)==1 && !strcmp(l->slot[0].id,"disk_proto") &&
           !strcmp(l->slot[0].param_key,"System\\CurrentControlSet\\Services\\DiskProto\\Parameters"));
    char guid[39],ref[39];ndp_component_guid(chosen->package,ref);ncx_guid_format(&l->slot[0].instance,guid);assert(!strcmp(guid,ref));
    /* A virtual adapter: the asking protocol's slots. */
    struct ndp_manifest *virt=record(NDP_KIND_VIRTUAL,NULL,"iANSMiniport","Intel(R) ANS virtual adapter","ndis5","nolower");
    memset(l,0,sizeof(*l));n=dp_havedisk_answer(virt,m,text,sizeof(text));assert(n>0);
    assert(ncx_havedisk_answer_parse(text,(size_t)n,NCX_CLASS_NET,l,&first)==(int)NDP_VIRTUAL_SLOTS && !strcmp(l->slot[2].id,"iansminiport"));
    char number[5];ndp_virtual_slot(m->package,2,ref,number);ncx_guid_format(&l->slot[2].instance,guid);assert(!strcmp(guid,ref));
    assert(dp_havedisk_answer(virt,NULL,text,sizeof(text))==-EINVAL && dp_havedisk_answer(chosen,m,text,16)==-E2BIG);
    free(virt);checks+=3;
    /* The run. */
    notify.records[0]=record(NDP_KIND_MINIPORT,&(struct ndp_device){.bus=2,.slot=3,.vendor=0x8086,.device=0x100e},"PCI\\VEN_8086&DEV_100E",
                             "Intel(R) PRO/1000 MT","ndis5","ethernet");
    notify.count=1;
    struct script s;
    struct dp_coinst_ops o={&s,request,extract,make_dir,remove_path,spawn,wait_child,kill_child,n_installed,n_write,NULL,NULL,disk_have,
                            disk_wait_step,disk_read};
#define RESET() do { memset(&s,0,sizeof(s));s.helpers=m->helper_count;memcpy(s.seal,m->seal,32);notify.fail_write=0;disk_steps=disk_reads=disk_asked=0; } while(0)
    RESET();
    int e=dp_coinstall(&o,plan,"/media/pack","/Users/Ann/Temp",reason);
    if(e) fprintf(stderr,"have disk run: %d %s log=%s\n",e,reason,s.log);
    /* Steps: no request, the request (removed, answered, written), none, the end. */
    assert(!e && disk_asked==1 && !strcmp(disk_class,"NetTrans") && disk_reads==3);
    assert(!strcmp(notify.path,"/Users/Ann/Temp/ndh10111213/havedisk.ans"));
    memset(l,0,sizeof(*l));
    assert(ncx_havedisk_answer_parse(notify.list,notify.list_bytes,NCX_CLASS_NETTRANS,l,&first)==1 && !strcmp(l->slot[0].id,"disk_proto"));
    assert(strstr(s.log,"w1 w1 U H L w1 w1 R58 "));checks++;
    /* Cancel in the Control Panel: CANCEL answered, the run goes on. */
    RESET();disk_cancel=1;
    assert(!dp_coinstall(&o,plan,"/media/pack","/Users/Ann/Temp",reason));
    memset(l,0,sizeof(*l));assert(!ncx_havedisk_answer_parse(notify.list,notify.list_bytes,NCX_CLASS_NETTRANS,l,&first));disk_cancel=0;checks++;
#undef RESET
    free(notify.records[0]);memset(&notify,0,sizeof(notify));
    free(chosen);free(l);free(plan);
}
static void other_component_run(void)
{
    struct dp_plan *plan=calloc(1,sizeof(*plan));assert(plan);char reason[160];
    snprintf(protocol_input,sizeof(protocol_input),protocol_text,",N.files","PRONtObj.dll");
    assert(!dp_parse_component_media(plan,"ansp.inf","iANSProtocol",2,0x0409u,NULL,0,protocol_fetch,NULL,reason));
    struct ndp_manifest *m=&plan->manifest;
    for(unsigned i=0;i<m->file_count;i++) { const char *q=m->files[i].name;m->files[i].bytes=(uint32_t)strlen(q);sha256(q,strlen(q),m->files[i].hash); }
    ndp_seal(m);
    /* The other component: a network client with the same notify DLL name (its own subfolder keeps them apart). */
    struct ndp_manifest *client=malloc(m->size);assert(client);memcpy(client,m,m->size);
    snprintf(client->package,sizeof(client->package),"netclient-ciuki_client");snprintf(client->hardware_id,sizeof(client->hardware_id),"ciuki_client");
    snprintf(client->service,sizeof(client->service),"ModelClient");snprintf(client->class_name,sizeof(client->class_name),"%s",NDP_NETCLIENT_CLASS);
    snprintf(client->name,sizeof(client->name),"Client for Model Networks");
    const struct ndp_device a1={.bus=2,.slot=3,.vendor=0x8086,.device=0x100e,.sub_vendor=0x8086,.sub_device=0x001e,.revision=2};
    notify.records[0]=record(NDP_KIND_MINIPORT,&a1,"PCI\\VEN_8086&DEV_100E","Intel(R) PRO/1000 MT","ndis5","ethernet");
    notify.records[1]=client;
    notify.records[2]=record(NDP_KIND_VIRTUAL,NULL,"iANSMiniport","Intel(R) ANS virtual adapter","ndis5","nolower");
    notify.count=3;
    /* The list: the protocol, the adapter, the client (C line 2), the virtual slots. */
    static char text[NCX_LIST_MAX];int line_of[3];
    int n=dp_netcfg_list_ex(m,notify.records,3,text,sizeof(text),line_of);assert(n>0);
    assert(line_of[0]==1 && line_of[1]==2 && line_of[2]==-1);
    struct ncx_list *l=calloc(1,sizeof(*l));assert(l && !ncx_list_parse(text,(size_t)n,l) && l->version==2 && l->count==3);
    assert(l->component[0].cls==NCX_CLASS_NETTRANS && l->component[2].cls==NCX_CLASS_NETCLIENT && !strcmp(l->component[2].id,"ciuki_client"));
    assert(!strcmp(l->component[2].param_key,"System\\CurrentControlSet\\Services\\ModelClient\\Parameters"));
    char guid[39],ref[39];ndp_component_guid(client->package,ref);ncx_guid_format(&l->component[2].instance,guid);assert(!strcmp(guid,ref));
    /* The protocol is never listed twice (its own installed record is skipped). */
    struct ndp_manifest *self=malloc(m->size);assert(self);memcpy(self,m,m->size);
    struct ndp_manifest *with_self[4]={notify.records[0],notify.records[1],notify.records[2],self};int line4[4];
    n=dp_netcfg_list_ex(m,with_self,4,text,sizeof(text),line4);assert(n>0 && line4[3]==-1 && !ncx_list_parse(text,(size_t)n,l) && l->count==3);
    free(self);checks+=2;
    /* The run: the client's DLL into c2/, an N line, both removed after the helper. */
    struct script s;
    struct dp_coinst_ops o={&s,request,extract,make_dir_nested,remove_path,spawn,wait_child,kill_child,n_installed,n_write,extract_installed,
                            NULL,NULL,NULL,NULL};
#define RESET() do { memset(&s,0,sizeof(s));s.helpers=m->helper_count;memcpy(s.seal,m->seal,32);notify.fail_write=0;sub_fail=0; } while(0)
    RESET();
    int e=dp_coinstall(&o,plan,"/media/pack","/Users/Ann/Temp",reason);
    if(e) fprintf(stderr,"other component run: %d %s log=%s\n",e,reason,s.log);
    assert(!e && !strcmp(s.log,"R57+ M m YPRONtObj.dll L XPRONtObj.dll S W R58 U D U U D "));
    assert(!ncx_list_parse(notify.list,notify.list_bytes,l) && l->notify[2].present && !l->notify[1].present && !l->notify[0].present);
    assert(!strcmp(l->notify[2].dll,"C:\\Users\\Ann\\Temp\\ndh10111213\\c2\\PRONtObj.dll"));
    ncx_guid_format(&l->notify[2].clsid,guid);assert(!strcmp(guid,"{B9849E51-3495-11D3-883A-0004AC066F24}"));checks++;
    /* Its DLL cannot be verified, or its folder made: no N line, the run goes on, the folder removed. */
    RESET();sub_fail=2;
    assert(!dp_coinstall(&o,plan,"/media/pack","/Users/Ann/Temp",reason) && !strcmp(s.log,"R57+ M m YPRONtObj.dll L XPRONtObj.dll S W R58 D U U D "));
    assert(!ncx_list_parse(notify.list,notify.list_bytes,l) && !l->notify[2].present && l->count==3);
    RESET();sub_fail=1;
    assert(!dp_coinstall(&o,plan,"/media/pack","/Users/Ann/Temp",reason) && !strcmp(s.log,"R57+ M m L XPRONtObj.dll S W R58 U U D "));
    assert(!ncx_list_parse(notify.list,notify.list_bytes,l) && !l->notify[2].present);checks+=2;
    /* Without the seam (an older caller): no N line, as round 31. */
    struct dp_coinst_ops older=o;older.extract_installed=NULL;
    RESET();assert(!dp_coinstall(&older,plan,"/media/pack","/Users/Ann/Temp",reason) && !strcmp(s.log,"R57+ M L XPRONtObj.dll S W R58 U U D "));
    /* The helper fails: the client's copy is still removed. */
    RESET();s.status=1;assert(dp_coinstall(&o,plan,"/media/pack","/Users/Ann/Temp",reason)==-EIO);
    assert(!strcmp(s.log,"R57+ M m YPRONtObj.dll L XPRONtObj.dll S W U D U U D R59 "));checks+=2;
#undef RESET
    for(unsigned i=0;i<3;i++) free(notify.records[i]);
    memset(&notify,0,sizeof(notify));
    free(l);free(plan);
}
/* fx-ndis round 33 (agent D, lead decision 5): the Network panel's choices are list boxes
 * (netc_choice.h), replacing round 32's message-box pages: a protocol's bindings over seven installed
 * adapters, then "All adapters" (entry 7), every entry in one list, OK picks the selection. */
static void choice_list(void)
{
    const unsigned adapters=7,total=adapters+1;
    /* The selection starts on entry 0 and follows the list's events; OK picks it, any entry. */
    int selected=total?0:-1;
    for(unsigned i=0;i<total;i++) { selected=netc_select(selected,(int)i,total);assert(netc_pick(0,selected,total)==(int)i); }
    assert(netc_pick(0,selected,total)==7);                       /* "All adapters" */
    /* An event naming no entry keeps the selection; Cancel and a closed box choose nothing. */
    assert(netc_select(3,-1,total)==3 && netc_select(3,(int)total,total)==3);
    assert(netc_pick(1,3,total)==-1 && netc_pick(-1,3,total)==-1);
    /* No selection, a stale one past the end, an empty list. */
    assert(netc_pick(0,-1,total)==-1 && netc_pick(0,(int)total,total)==-1 && netc_pick(0,0,0)==-1);
    /* No count bound: a thousand entries. */
    assert(netc_pick(0,netc_select(0,999,1000),1000)==999);
    checks+=6;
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
/* fx-ndis round 32: an installed component re-staged from its store folder (dp_preview_installed). */
static void write_bytes(const char *path,const void *data,size_t n)
{ int fd=open(path,O_WRONLY|O_CREAT|O_TRUNC,0600);assert(fd>=0);assert(write(fd,data,n)==(ssize_t)n);close(fd); }
static void restage(const char *temp)
{
    struct dp_plan *inf_only=calloc(1,sizeof(*inf_only)),*again=calloc(1,sizeof(*again));assert(inf_only && again);char reason[160];
    snprintf(protocol_input,sizeof(protocol_input),protocol_text,",N.files","PRONtObj.dll");
    assert(!dp_parse_component_media(inf_only,"ansp.inf","iANSProtocol",2,0x0409u,"D:\\ANS",0,protocol_fetch,NULL,reason));
    struct ndp_manifest *m=&inf_only->manifest;
    /* The store folder: the INF and a minimal PE driver (native subsystem) and the notify DLL, flat. */
    char store[256],folder[300],path[400];snprintf(store,sizeof(store),"%s/store",temp);
    assert(!strcmp(m->package,"ansp-iansprotocol"));snprintf(folder,sizeof(folder),"%s/%s",store,m->package);
    assert(!mkdir(store,0700) && !mkdir(folder,0700));
    uint8_t pe[64+94]={0};pe[0]='M';pe[1]='Z';pe[60]=64;memcpy(pe+64,"PE\0\0",4);pe[68]=0x4c;pe[69]=1;pe[64+24]=0x0b;pe[64+25]=1;pe[64+92]=1;
    for(unsigned i=0;i<m->file_count;i++) {
        const char *name=m->files[i].name;const void *data=name;size_t n=strlen(name);
        if(!strcmp(name,"ansp.inf")) { data=protocol_input;n=strlen(protocol_input); }
        else if(i==m->binary) { data=pe;n=sizeof(pe); }
        snprintf(path,sizeof(path),"%s/%s",folder,name);write_bytes(path,data,n);
        m->files[i].bytes=(uint32_t)n;sha256(data,n,m->files[i].hash);
    }
    ndp_seal(m);assert(ndp_manifest_valid(m));
    /* The installed record: the same files; the re-staged INF-only record equals the one it was made from. */
    int e=dp_preview_installed(again,store,m,reason);
    if(e) fprintf(stderr,"restage: %d %s\n",e,reason);
    assert(!e && !strcmp(again->root,folder) && !memcmp(again->manifest.seal,m->seal,32) && !strcmp(again->manifest.media,"D:\\ANS"));
    for(unsigned i=0;i<m->file_count;i++) assert(!strcmp(again->source[i],m->files[i].name));
    /* Round 32 (agent I): the notify DLL verified from the store copy into a private folder (RaisePropertyUi on
     * another component); never over an existing name; a store file that changed is refused, nothing left. */
    {
        char priv[300],out[400],got[32]={0};snprintf(priv,sizeof(priv),"%s/private-i",temp);assert(!mkdir(priv,0700));
        int dll=-1;for(unsigned i=0;i<m->file_count;i++) if(!strcmp(m->files[i].name,"PRONtObj.dll")) dll=(int)i;
        assert(dll>=0 && !dp_extract_installed(m,(unsigned)dll,store,priv,"PRONtObj.dll"));
        snprintf(out,sizeof(out),"%s/PRONtObj.dll",priv);int fd=open(out,O_RDONLY);
        assert(fd>=0 && read(fd,got,sizeof(got))==12 && !memcmp(got,"PRONtObj.dll",12));close(fd);
        assert(dp_extract_installed(m,(unsigned)dll,store,priv,"PRONtObj.dll")==-EEXIST);
        assert(dp_extract_installed(m,m->file_count,store,priv,"x.dll")==-EINVAL && dp_extract_installed(m,(unsigned)dll,"relative",priv,"x.dll")==-EINVAL);
        assert(dp_extract_installed(m,(unsigned)dll,store,priv,"a/b.dll")==-EINVAL);
        struct ndp_manifest *wrong=malloc(m->size);assert(wrong);memcpy(wrong,m,m->size);wrong->files[dll].hash[0]^=1;
        assert(dp_extract_installed(wrong,(unsigned)dll,store,priv,"bad.dll") && access((snprintf(out,sizeof(out),"%s/bad.dll",priv),out),F_OK));
        snprintf(wrong->package,sizeof(wrong->package),"../x");assert(dp_extract_installed(wrong,(unsigned)dll,store,priv,"y.dll")==-EINVAL);
        free(wrong);snprintf(out,sizeof(out),"%s/PRONtObj.dll",priv);unlink(out);rmdir(priv);checks+=5;
    }
    /* A changed store file, a device package, an unsafe store: refused. */
    snprintf(path,sizeof(path),"%s/PRONtObj.dll",folder);write_bytes(path,"changed",7);
    assert(dp_preview_installed(again,store,m,reason)==-EILSEQ && strstr(reason,"files changed"));
    struct ndp_manifest *device=malloc(m->size);assert(device);memcpy(device,m,m->size);device->tail.kind=NDP_KIND_MINIPORT;
    assert(dp_preview_installed(again,store,device,reason)==-EINVAL);
    assert(dp_preview_installed(again,"relative",m,reason)==-EINVAL);
    for(unsigned i=0;i<m->file_count;i++) { snprintf(path,sizeof(path),"%s/%s",folder,m->files[i].name);unlink(path); }
    rmdir(folder);rmdir(store);free(device);free(again);free(inf_only);checks+=4;
}
int main(int argc,char **argv)
{
    assert(argc==2);
    command_line();orchestration();notify_object();other_component_run();have_disk_run();choice_list();extraction(argv[1]);restage(argv[1]);
    printf("PASS fx-ndis round 32 another component's notify object listed (N line, verified copy in its own folder)\n");
    printf("PASS fx-ndis round 33 network component choices in list boxes (no paging)\n");
    printf("PASS fx-ndis round 33 Have Disk inside SelectAndInstall: request served between wait steps, answer written, cancel\n");
    printf("PASS fx-ndis round 31 notify object run: importer, component list, notify/unnotify\n");
    printf("PASS fx-ndis round 32 reconfiguration run: installed virtual adapters listed, properties and deinstall verbs, cancel without change\n");
    printf("PASS fx-ndis round 13 co-installer run: command line, Win32 paths, capture/helper/END order and every abort, verified extraction checks=%u\n",checks);
    return 0;
}
