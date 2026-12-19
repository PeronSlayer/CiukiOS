/* Synthetic packages only. SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include "apps/control/driver_pack.h"
#include "ndp_views.h"
#include "pack_media.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
/* Round 11: dp_install writes a private store and cannot apply INF-named
 * destination files (the SYSTEM transaction does; tests/host/security). The
 * store-writer cases below install the same package without those effects;
 * main() checks that the real call refuses them. */
static int dp_install_local(const struct dp_plan *plan,const char *root,const char *store,char reason[160])
{
    struct dp_plan *local=malloc(sizeof(*local));assert(local);memcpy(local,plan,sizeof(*local));
    struct ndp_manifest *m=&local->manifest;
    memset(m->destinations,0,sizeof(m->destinations));memset(m->deletes,0,sizeof(m->deletes));
    memset(m->service_deletes,0,sizeof(m->service_deletes));m->delete_count=m->service_delete_count=0;ndp_seal(m);
    int r=dp_install(local,root,store,reason);free(local);return r;
}
static int dp_install_real(const struct dp_plan *plan,const char *root,const char *store,char reason[160])
{ return dp_install(plan,root,store,reason); }
#define dp_install dp_install_local
static const struct ndp_device device={0,3,0,0x1234,0x5678,0x1111,0x2222,7};
static const char inf[]=
"; synthetic, no vendor payload\n[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nProvider=%vendor%\nDriverVer=10/01/2001,1.2.3.4\n"
"[Manufacturer]\n%vendor%=Models,NTx86.5.0,NTx86.5.1,NTx86.5.2,NTamd64.5.2\n"
"[Models.NTx86.5.0]\n%label%=Old,PCI\\VEN_1234&DEV_5678\n"
"[Models.NTx86.5.1]\n%label%=Xp,PCI\\VEN_1234&DEV_5678\n"
"[Models.NTx86.5.2]\n%label%=Base,PCI\\VEN_1234&DEV_5678\n%label%=Card,PCI\\VEN_1234&DEV_5678&SUBSYS_22221111&REV_07\n"
"[Models.NTamd64.5.2]\n%label%=Wrong,PCI\\VEN_1234&DEV_5678&SUBSYS_22221111&REV_07\n"
"[Old.NTx86]\nNeeds=Card.NTx86\n[Old.NTx86.Services]\nNeeds=Card.NTx86.Services\n"
"[Xp.NTx86]\nNeeds=Card.NTx86\n[Xp.NTx86.Services]\nNeeds=Card.NTx86.Services\n"
"[Base.NTx86]\nNeeds=Card.NTx86\n[Base.NTx86.Services]\nNeeds=Card.NTx86.Services\n"
"[Card.NTx86]\nCharacteristics=4\nBusType=5\nCopyFiles=driver.files\nInclude=common.inf\nNeeds=shared.defaults\nAddReg=adapter.params\n"
"[Card.NTx86.Services]\nAddService=Synthetic,2,service\n"
"[service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\nStartType=3\nErrorControl=1\nAddReg=service.params\n"
"[driver.files]\nmini.sys\nsupport.dat\n"
"[adapter.params]\nHKR,,Count,0x10001,42\nHKR,,Bytes,1,01,ff,7f\nHKR,,Label,0,\"quoted; label, one\"\n"
"HKR,,Expanded,0,%value%\nHKR,,Percent,0,100%%\nHKR,Ndi\\Params\\Speed,type,0,int\nHKR,Ndi\\Params\\Speed,min,0,1\nHKR,Ndi\\Params\\Speed,max,0,100\nHKR,Ndi\\Params\\Speed,default,0,10\n"
"HKR,Ndi\\Params\\Mode,type,0,enum\nHKR,Ndi\\Params\\Mode,default,0,auto\nHKR,Ndi\\Params\\Mode\\enum,auto,0,Automatic\n"
"HKR,Empty,ignored,16,ignored,data\nHKR,Metadata,Opaque,0x380001,00,ff,12\n"
"HKR,,WideNumber,0xb0001,0x8899aabbccddeeff\n"
"[service.params]\nHKR,Parameters,Owner,0,service-view\n"
"[Strings.0407]\nvendor=Unrelated localized vendor\n[Strings]\nvendor=\"Synthetic Provider\"\nlabel=\"Synthetic Adapter\"\nvalue=\"quoted; token, two\"\n";
static const char common[]="[shared.defaults]\nAddReg=shared.params\n[shared.params]\nHKR,,Shared,0x10001,7\n";
static void path(char out[512],const char *a,const char *b) { assert(snprintf(out,512,"%s/%s",a,b)<512); }
static void put(const char *root,const char *name,const void *bytes,size_t n)
{ char p[512]; path(p,root,name); FILE *f=fopen(p,"wb"); assert(f); assert(fwrite(bytes,1,n,f)==n); assert(!fclose(f)); }
static void compressed(const char *root,const char *name,const uint8_t *data,size_t n)
{
    uint8_t *bytes=malloc(14+n+(n+7)/8);assert(bytes);
    const uint8_t header[14]={'S','Z','D','D',0x88,0xf0,0x27,0x33,'A','s'};memcpy(bytes,header,14);
    for(unsigned i=0;i<4;i++) bytes[10+i]=(uint8_t)(n>>(i*8));
    size_t at=14;for(size_t i=0;i<n;) { bytes[at++]=255;for(unsigned j=0;j<8 && i<n;j++) bytes[at++]=data[i++]; }
    put(root,name,bytes,at);free(bytes);
}
static void kwaj(const char *root,const char *name,const uint8_t *data,size_t n,unsigned method,unsigned length)
{
    size_t capacity=32+n+n/2+(n/32768+1)*9;
    uint8_t *bytes=calloc(1,capacity);assert(bytes);
    const uint8_t h[14]={'K','W','A','J',0x88,0xf0,0x27,0xd1};memcpy(bytes,h,14);
    size_t at=length?18:14;bytes[8]=(uint8_t)method;bytes[10]=(uint8_t)at;bytes[12]=(uint8_t)length;
    if(length) for(unsigned i=0;i<4;i++) bytes[14+i]=(uint8_t)(n>>(8*i));
    if(method>=3) {
        size_t body=pack_media_body(bytes+at,capacity-at,data,n,method);assert(body);
        put(root,name,bytes,at+body);free(bytes);return;
    }
    for(size_t i=0;i<n;) {
        if(method==2) bytes[at++]=255;
        for(unsigned j=0;j<(method==2?8u:1u) && i<n;j++,i++) bytes[at++]=data[i]^(method==1?255:0);
    }
    put(root,name,bytes,at);free(bytes);
}
static int count(const char *p)
{ DIR *d=opendir(p); assert(d); int n=0; struct dirent *e; while((e=readdir(d))) if(strcmp(e->d_name,".") && strcmp(e->d_name,"..")) n++; assert(!closedir(d)); return n; }
static int fetch(void *ctx,const char *name,uint8_t **out,size_t *n)
{
    (void)ctx; const char *text=!strcmp(name,"synthetic.inf") ? inf : !strcmp(name,"common.inf") ? common : NULL;
    if(!text) return -ENOENT;
    *n=strlen(text); *out=malloc(*n); assert(*out); memcpy(*out,text,*n); return 0;
}
static const char *changed;
static int fetch_changed(void *ctx,const char *name,uint8_t **out,size_t *n)
{ if(strcmp(name,"synthetic.inf")) return fetch(ctx,name,out,n); *n=strlen(changed); *out=malloc(*n); assert(*out); memcpy(*out,changed,*n); return 0; }
static char *replace(const char *old,const char *find,const char *with)
{
    const char *at=strstr(old,find); assert(at); size_t size=strlen(old)-strlen(find)+strlen(with)+1;
    char *s=malloc(size); assert(s); size_t prefix=(size_t)(at-old); memcpy(s,old,prefix); strcpy(s+prefix,with); strcpy(s+prefix+strlen(with),at+strlen(find)); return s;
}
static const struct ndp_value_view *param(const struct ndp_manifest *m,const char *key,const char *name)
{ for(unsigned i=0;i<m->parameter_count;i++) if(!strcmp(ndp_value_ref(m,i)->key,key) && !strcmp(ndp_value_ref(m,i)->name,name)) return ndp_value_ref(m,i); assert(0); return NULL; }
static int failure_at,operations;
static int inject(const char *op,void *ctx) { (void)op;(void)ctx; return ++operations==failure_at; }
static int read_package(void *ctx,const char *name,uint32_t off,void *out,size_t cap,size_t *got)
{ char p[512]; path(p,ctx,name); int fd=open(p,O_RDONLY); if(fd<0) return -1; ssize_t n=pread(fd,out,cap,off); int r=n<0?-1:0; if(n>=0)*got=(size_t)n; assert(!close(fd)); return r; }
static void bad(struct dp_plan *plan,char reason[160],const char *needle,const char *replacement)
{
    char *s=replace(inf,needle,replacement); changed=s;
    assert(dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason)); assert(*reason); free(s);
}
static void deletion_cases(struct dp_plan *plan,char reason[160])
{
    const char sections[]=
        "\n[legacy.seed]\nAddReg=legacy.values\n[legacy.values]\n"
        "HKR,,Count,0x10001,99\nHKR,,Gone,0,remove\nHKR,,Keep,0,keep\n"
        "HKR,Legacy,Old,0,remove\nHKR,Legacy\\Child,Old,0,remove\n"
        "HKR,LegacySibling,Old,0,keep\nHKR,Ordinary\\Child,Old,0,remove\n"
        "HKR,Empty\\Child,Old,0,remove\n"
        "[delete.legacy]\nHKR,lEgAcY,ignored,0x6000\nHKR,Ordinary\nHKR,Empty\n"
        "HKR,,gOnE,0x4000\nHKR,,Count\nHKR,absent\n"
        "[service.seed]\nAddReg=service.old\n[service.old]\nHKR,,Gone,0,remove\n"
        "[service.delete]\nHKR,\n";
    /* Local additions deliberately precede Needs/DelReg in the source. */
    char *base=replace(inf,"AddReg=adapter.params","AddReg=adapter.params\nDelReg=delete.legacy\nNeeds=legacy.seed");
    char *with_service=replace(base,"AddReg=service.params","AddReg=service.params\nDelReg=service.delete\nNeeds=service.seed");free(base);
    char *text=malloc(strlen(with_service)+sizeof(sections));assert(text);
    strcpy(text,with_service);strcat(text,sections);free(with_service);changed=text;
    assert(!dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason));
    assert(param(&plan->manifest,"adapter/","Count")->data[0]==42);
    assert(param(&plan->manifest,"adapter/","Keep"));
    assert(param(&plan->manifest,"adapter/LegacySibling","Old"));
    assert(param(&plan->manifest,"service/Parameters","Owner"));
    for(unsigned i=0;i<plan->manifest.parameter_count;i++) {
        const struct ndp_value_view *p=ndp_value_ref(&plan->manifest,i);
        assert(strcmp(p->name,"Gone") && strcmp(p->key,"adapter/Legacy") &&
               strcmp(p->key,"adapter/Legacy\\Child") && strcmp(p->key,"adapter/Ordinary\\Child") &&
               strcmp(p->key,"adapter/Empty\\Child"));
    }
    assert(!ndp_value_ref(&plan->manifest,plan->manifest.parameter_count)); /* v8: exactly the counted records */
    /* Global roots are declarations; malformed paths and Services-root HKR
     * operations still cannot alias the private adapter view. */
    const char *unsupported[]={"HKU,Legacy", "HKR,../Legacy", "HKR,Legacy/Child", "HKR,\\Legacy",
        "HKR,\"Legacy\\\"", "HKR,Legacy\\\\Child", "HKR,Legacy,Old,0x18002",
        "HKR,Legacy,Old,-1", "HKR"};
    for(unsigned i=0;i<sizeof(unsupported)/sizeof(unsupported[0]);i++) {
        char *invalid=replace(text,"HKR,lEgAcY,ignored,0x6000",unsupported[i]);changed=invalid;
        int result=dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason);
        if(!result) fprintf(stderr,"Unexpected accepted DelReg: %s\n",unsupported[i]);
        assert(result && *reason);free(invalid);
    }
    /* SetupAPI forms (Wine 10.0 install.c registry_callback): a line with
     * AddReg flags but no FLG_ADDREG_DELREG_BIT is ignored, so the Legacy
     * key stays; with that bit the value is deleted; fields after the flags
     * play no part; a missing DelReg section deletes nothing. */
    const char *ignored[]={"HKR,Legacy,,0x1000","HKR,Legacy,Old,1,01,00,00,00"};
    for(unsigned i=0;i<sizeof(ignored)/sizeof(ignored[0]);i++) {
        char *accepted=replace(text,"HKR,lEgAcY,ignored,0x6000",ignored[i]);changed=accepted;
        assert(!dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason));
        assert(param(&plan->manifest,"adapter/Legacy","Old") && param(&plan->manifest,"adapter/Legacy\\Child","Old"));free(accepted);
    }
    const char *value_only[]={"HKR,Legacy,Old,0x8000","HKR,Legacy,Old,,extra","HKR,Legacy,Old,0x8001,01,00"};
    for(unsigned i=0;i<sizeof(value_only)/sizeof(value_only[0]);i++) {
        char *accepted=replace(text,"HKR,lEgAcY,ignored,0x6000",value_only[i]);changed=accepted;
        assert(!dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason));
        assert(param(&plan->manifest,"adapter/Legacy\\Child","Old"));
        for(unsigned j=0;j<plan->manifest.parameter_count;j++) {
            const struct ndp_value_view *p=ndp_value_ref(&plan->manifest,j);
            assert(strcmp(p->key,"adapter/Legacy") || strcmp(p->name,"Old"));
        }
        free(accepted);
    }
    char *missing=replace(text,"DelReg=delete.legacy","DelReg=absent.section");changed=missing;
    assert(!dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason));
    assert(param(&plan->manifest,"adapter/","Gone"));free(missing);
    free(text);
    bad(plan,reason,"AddService=Synthetic,2,service","DelReg=adapter.params\nAddService=Synthetic,2,service");
    bad(plan,reason,"AddService=Synthetic,2,service","AddReg=adapter.params\nAddService=Synthetic,2,service");
}
/* DelService declarations: accepted syntax adds no effect and no manifest
 * byte (Round 9 contract 4: only owned services are deleted or stopped).
 * The selected INF's own extent/hash legitimately follows its text. */
static int same_except_inf(const struct dp_plan *plan,const struct dp_plan *baseline)
{
    struct dp_plan *copy=malloc(sizeof(*copy));assert(copy);memcpy(copy,plan,sizeof(*copy));
    unsigned found=0;
    for(unsigned i=0;i<copy->manifest.file_count && i<baseline->manifest.file_count;i++)
        if(!strcmp(copy->manifest.files[i].name,"synthetic.inf") && !strcmp(baseline->manifest.files[i].name,"synthetic.inf")) {
            copy->manifest.files[i]=baseline->manifest.files[i];found++;
        }
    /* Round 11 (v5): DelService entries are recorded for the SYSTEM
     * transaction; they are the only other difference these cases allow. */
    copy->manifest.service_delete_count=baseline->manifest.service_delete_count;
    memcpy(copy->manifest.service_deletes,baseline->manifest.service_deletes,sizeof(copy->manifest.service_deletes));
    /* The plans up to the end of their manifest records (NDP v8: the tail
     * room past the record is not part of either). */
    int same=found==1 && copy->manifest.size==baseline->manifest.size &&
             !memcmp(copy,baseline,offsetof(struct dp_plan,manifest)+copy->manifest.size);free(copy);return same;
}
static void good_same(struct dp_plan *plan,const struct dp_plan *baseline,char reason[160],const char *needle,const char *replacement)
{
    char *s=replace(inf,needle,replacement);changed=s;
    int result=dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason);
    if(result) fprintf(stderr,"Unexpected refusal (%s): %s\n",replacement,reason);
    assert(!result && same_except_inf(plan,baseline));free(s);
}
static unsigned delservice_cases(struct dp_plan *plan,const struct dp_plan *baseline,char reason[160])
{
    static const char *const accepted[]={
        "DelService=old,0x204\nAddService=Synthetic,2,service",
        "AddService=Synthetic,2,service\nDelService=yukon,204\nDelService=sk98wxp,204",
        "AddService=Synthetic,2,service\nDelService=old",
        "AddService=Synthetic,2,service\nDelService=old,",
        "AddService=Synthetic,2,service\nDelService=old,0x200,Application,Old.Log",
        "AddService=Synthetic,2,service\nDelService=old,,system",
        "AddService=Synthetic,2,service\nDelService=old,4,Security,",
        "AddService=Synthetic,2,service\nDelService=old,0xffffffff",
        "AddService=Synthetic,2,service\nDelService=old\nDelService=OLD,0x204",
        "AddService=Synthetic,2,service\nNeeds=legacy.services",
    };
    static const char *const refused[]={
        "AddService=Synthetic,2,service\nDelService=",
        "AddService=Synthetic,2,service\nDelService=bad/name",
        "AddService=Synthetic,2,service\nDelService=.hidden",
        "AddService=Synthetic,2,service\nDelService=old,-1",
        "AddService=Synthetic,2,service\nDelService=old,0x100000000",
        "AddService=Synthetic,2,service\nDelService=old,flags",
        "AddService=Synthetic,2,service\nDelService=old,0x204,Other",
        "AddService=Synthetic,2,service\nDelService=old,0x204,System,bad/name",
        "AddService=Synthetic,2,service\nDelService=old,1,System,Name,extra",
        /* AddService runs first; deleting the new service leaves no driver. */
        "AddService=Synthetic,2,service\nDelService=synthetic,0x204",
        "DelService=SYNTHETIC\nAddService=Synthetic,2,service",
        "AddService=Synthetic,2,service\nNeeds=own.services",
    };
    unsigned checked=0;
    const char sections[]="\n[legacy.services]\nDelService=legacy,0x204\n[own.services]\nDelService=Synthetic\n";
    for(unsigned pass=0;pass<2;pass++) {
        const char *const *list=pass?refused:accepted;
        unsigned count=pass?sizeof(refused)/sizeof(refused[0]):sizeof(accepted)/sizeof(accepted[0]);
        for(unsigned i=0;i<count;i++,checked++) {
            char *directive=replace(inf,"AddService=Synthetic,2,service",list[i]);
            char *text=malloc(strlen(directive)+sizeof(sections));assert(text);
            strcpy(text,directive);strcat(text,sections);free(directive);changed=text;
            int result=dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason);
            if(!result==!!pass) fprintf(stderr,"Unexpected DelService result %d: %s (%s)\n",result,list[i],reason);
            if(pass) {
                /* The last three delete the package's own service; the rest are malformed. */
                const char *expected=i+3>=count?"own miniport service":"Malformed DelService";
                if(!strstr(reason,expected)) fprintf(stderr,"Unexpected DelService reason: %s (%s)\n",list[i],reason);
                assert(result && strstr(reason,expected));
            }
            else assert(!result && same_except_inf(plan,baseline));
            free(text);
        }
    }
    good_same(plan,baseline,reason,"AddService=Synthetic,2,service","AddService=Synthetic,2,service\nDelService=old,0x204");
    /* v5 records each distinct name once, with flags and event-log fields. */
    good_same(plan,baseline,reason,"AddService=Synthetic,2,service",
              "AddService=Synthetic,2,service\nDelService=old,0x200,Application,Old.Log\nDelService=OLD,4\nDelService=yukon,204");
    assert(plan->manifest.service_delete_count==2 && !strcmp(plan->manifest.service_deletes[0].name,"old") &&
           plan->manifest.service_deletes[0].flags==0x200 && !strcmp(plan->manifest.service_deletes[0].event_type,"Application") &&
           !strcmp(plan->manifest.service_deletes[0].event_name,"Old.Log") && !strcmp(plan->manifest.service_deletes[1].name,"yukon") &&
           plan->manifest.service_deletes[1].flags==204);
    /* Sixteen distinct names are the bound; a duplicate does not consume it. */
    char list[2048]="AddService=Synthetic,2,service";
    for(unsigned i=0;i<16;i++) { char line[48];snprintf(line,sizeof(line),"\nDelService=old%u\nDelService=OLD%u,0x200",i,i);strcat(list,line); }
    good_same(plan,baseline,reason,"AddService=Synthetic,2,service",list);
    strcat(list,"\nDelService=old16");
    bad(plan,reason,"AddService=Synthetic,2,service",list);assert(strstr(reason,"Too many DelService"));
    /* DelService is a Services-section directive only. */
    bad(plan,reason,"CopyFiles=driver.files","CopyFiles=driver.files\nDelService=old");
    assert(strstr(reason,"Unsupported install directive"));
    bad(plan,reason,"StartType=3","StartType=3\nDelService=old");
    assert(strstr(reason,"Unsupported install directive"));
    return checked+5; /* two accepted, three refused after the matrix */
}
static void global_registry_cases(struct dp_plan *plan,char reason[160])
{
    const char operations[]= "AddReg=adapter.params,global.add\nDelReg=global.del";
    const char sections[]= "\n[global.add]\n"
        "HKLM,Software\\Model,Count,0x10001,-1\n"
        "HKCU,Software\\Model,Personal,2,unchanged\n"
        "HKCR,Model.File,,0,Association\n"
        "HKLM,Software\\Model\\Empty,,16\n"
        "HKLM,Software\\Model,Old,4\n"
        "[global.del]\nHKLM,Software\\Model,\nHKCU,Software\\Model\\Old\n";
    char *base=replace(inf,"AddReg=adapter.params",operations);
    char *text=malloc(strlen(base)+sizeof(sections));assert(text);strcpy(text,base);strcat(text,sections);free(base);changed=text;
    assert(!dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason));
    assert(plan->manifest.version==NDP_VERSION && plan->manifest.effect_count==7);
    struct ndp_reg_effect e[7];for(unsigned i=0;i<7;i++) e[i]=ndp_test_reg_effect(ndp_effect_ref(&plan->manifest,i));
    /* DelReg phase first, including a present-but-empty name: default value,
     * distinct from omitting the third field (the complete subtree). */
    assert(e[0].root==NDP_HKLM && e[0].operation==NDP_REG_DELETE && !e[0].value.name[0]);
    assert(e[1].root==NDP_HKCU && e[1].operation==NDP_REG_TREE);
    assert(e[2].root==NDP_HKLM && e[2].value.type==NDP_DWORD && e[2].value.data[3]==255);
    assert(e[3].root==NDP_HKCU && e[3].flags==NDP_REG_NOCLOBBER);
    assert(e[4].root==NDP_HKCR && !strcmp((const char *)e[4].value.data,"Association"));
    assert(e[5].operation==NDP_REG_KEY && e[6].operation==NDP_REG_DELETE);
    for(unsigned i=0;i<7;i++) assert(ndp_effect_valid(&e[i]) && !strcmp(e[i].inf,"synthetic.inf") && e[i].line);
    /* parse has no media bytes yet; supply synthetic file extents for this
     * record-integrity check (preview tests below hash actual fixture files). */
    for(unsigned i=0;i<plan->manifest.file_count;i++) plan->manifest.files[i].bytes=1;
    ndp_seal(&plan->manifest);assert(ndp_manifest_valid(&plan->manifest));
    ndp_test_bytes(ndp_effect_ref(&plan->manifest,2)->value.data)[0]^=1;assert(!ndp_manifest_valid(&plan->manifest));
    ndp_test_bytes(ndp_effect_ref(&plan->manifest,2)->value.data)[0]^=1;
    const char *bad_paths[]={"HKU,Software\\Model,Count,0x10001,-1", "HKLM,\\Software,Count,0x10001,1",
        "HKLM,Software\\\\Model,Count,0x10001,1", "HKLM,Software/Model,Count,0x10001,1",
        "HKLM,Software\\..\\Model,Count,0x10001,1", "HKLM,Software\\Model,Count,0x10045,1",
        "HKLM,Software\\Model,Count,0x10023,1"};
    for(unsigned i=0;i<sizeof(bad_paths)/sizeof(bad_paths[0]);i++) {
        char *bad_text=replace(text,"HKLM,Software\\Model,Count,0x10001,-1",bad_paths[i]);changed=bad_text;
        assert(dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason));free(bad_text);
    }
    char *non_ascii=replace(text,"Association","Associ\xe9");changed=non_ascii;
    assert(!dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason));
    assert(!strcmp((char *)(*ndp_effect_ref(&plan->manifest,4)).value.data,"Associ\xe9"));free(non_ascii);
    static const struct { const char *row;unsigned type,bytes;uint8_t data[32]; } typed[]={
        {"HKLM,Software\\Mod\xe9le,Gr\xf6\xdf,0x10000,one,two",NDP_MULTI_STRING,9,"one\0two\0"},
        {"HKLM,Software\\Model,Count,0x10000",NDP_MULTI_STRING,2,{0,0}},
        {"HKLM,Software\\Model,Count,0x10000,",NDP_MULTI_STRING,2,{0,0}},
        {"HKLM,Software\\Model,Count,0x20000,%%SystemRoot%%\\model",NDP_EXPAND_STRING,19,"%SystemRoot%\\model"},
        {"HKLM,Software\\Model,Count,0x20001,00,ff,01",NDP_NONE,3,{0,255,1}},
        {"HKLM,Software\\Model,Count,0x20001",NDP_NONE,0,{0}},
        {"HKLM,Software\\Model,Count,1",NDP_BINARY,0,{0}},
        {"HKLM,Software\\Model,Count,0x10008,one,two",NDP_MULTI_STRING,9,"one\0two\0"},
    };
    for(unsigned i=0;i<sizeof(typed)/sizeof(typed[0]);i++) {
        char *input=replace(text,"HKLM,Software\\Model,Count,0x10001,-1",typed[i].row);changed=input;
        assert(!dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason));
        const struct ndp_value_view *value=&(*ndp_effect_ref(&plan->manifest,2)).value;
        assert(value->type==typed[i].type && value->bytes==typed[i].bytes && !memcmp(value->data,typed[i].data,value->bytes));
        for(unsigned j=0;j<plan->manifest.file_count;j++) plan->manifest.files[j].bytes=1;
        ndp_seal(&plan->manifest);assert(ndp_manifest_valid(&plan->manifest));free(input);
    }
    const char *bad_types[]={"HKLM,Software\\Model,Count,0x10000,one,,two",
        "HKLM,Software\\Model,Count,0x10000,,two","HKLM,Software\\Model,Count,0x10000,one,",
        "HKLM,Software\\Model,Count,0x20000,one,two","HKLM,Software\\Model,Count,0x20001,100",
        "HKLM,Software\\Model,Count,8,one","HKLM,Software\\Model,Count,0xB0001,18446744073709551616"};
    for(unsigned i=0;i<sizeof(bad_types)/sizeof(bad_types[0]);i++) {
        char *input=replace(text,"HKLM,Software\\Model,Count,0x10001,-1",bad_types[i]);changed=input;
        assert(dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason));free(input);
    }
    changed=text;free(text);
    puts("PASS global INF registry declarations: roots, order, source identity, types, flags, paths and sealed v2 extension");
}
static void numeric_defaults(struct dp_plan *plan,char reason[160])
{
    static const struct { const char *type,*low,*high,*step,*value;uint32_t bits;int valid; } cases[]={
        {"int","-10","10","3","-1",UINT32_MAX,1},
        {"long","-10","10","3","-2",0,0},
        {"int","-2147483648","2147483647","4294967295","2147483647",INT32_MAX,1},
        {"long","-2147483648","2147483647","4294967295","-2147483648",0x80000000u,1},
        {"int","-0x80000000","0x7fffffff",NULL,"0x80000000",0x80000000u,1},
        {"long","-2","0",NULL,"0xFFFFFFFF",UINT32_MAX,1},
        {"int",NULL,NULL,NULL,"-1",UINT32_MAX,1},
        {"long","+0","+100","+5","+10",10,1},
        {"int","0","100",NULL,"010",10,1},
        {"word","0","65535","65535","65535",UINT16_MAX,1},
        {"dword","0","4294967295","4294967295","4294967295",UINT32_MAX,1},
        {"dword","0","0xFFFFFFFF",NULL,"+0XFFFFFFFF",UINT32_MAX,1},
        {"word","0","65535",NULL,"-1",0,0},
        {"dword","-1","10",NULL,"0",0,0},
        {"word","0","65536",NULL,"10",0,0},
        {"dword","0","4294967296",NULL,"10",0,0},
        {"int",NULL,NULL,NULL,"2147483648",0,0},
        {"long",NULL,NULL,NULL,"-2147483649",0,0},
        {"int",NULL,NULL,NULL,"-0x80000001",0,0},
        {"int","-2147483649","0",NULL,"-1",0,0},
        {"long","0","2147483648",NULL,"1",0,0},
        {"long","-1","-10",NULL,"-2",0,0},
        {"int","-10","10","-1","-1",0,0},
        {"int","-10","10","0","-1",0,0},
        {"int",NULL,"10","2","0",0,0},
        {"int","-10","10","4294967296","0",0,0},
        {"int","-10","10","","0",0,0},
        {"int","","10",NULL,"0",0,0},
        {"int","0","",NULL,"0",0,0},
        {"int",NULL,NULL,NULL,"",0,0},
        {"int",NULL,NULL,NULL,"-",0,0},
        {"int",NULL,NULL,NULL,"+",0,0},
        {"int",NULL,NULL,NULL,"--1",0,0},
        {"int",NULL,NULL,NULL,"- 1",0,0},
        {"int",NULL,NULL,NULL,"1tail",0,0},
        {"int",NULL,NULL,NULL,"0x100000000",0,0},
        {"int",NULL,NULL,NULL,"18446744073709551616",0,0},
    };
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        char *text=strdup(inf);assert(text);
        const char *names[]={"type","min","max","default"},*old[]={"int","1","100","10"};
        const char *values[]={cases[i].type,cases[i].low,cases[i].high,cases[i].value};
        for(unsigned j=0;j<4;j++) {
            char needle[128],replacement[256];
            snprintf(needle,sizeof(needle),"HKR,Ndi\\Params\\Speed,%s,0,%s\n",names[j],old[j]);
            replacement[0]=0;
            if(values[j]) snprintf(replacement,sizeof(replacement),"HKR,Ndi\\Params\\Speed,%s,0,%s\n",names[j],values[j]);
            char *next=replace(text,needle,replacement);free(text);text=next;
        }
        if(cases[i].step) {
            char line[128];snprintf(line,sizeof(line),"[adapter.params]\nHKR,Ndi\\Params\\Speed,step,0,%s",cases[i].step);
            char *next=replace(text,"[adapter.params]",line);free(text);text=next;
        }
        changed=text;int result=dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason);
        if((!result)!=cases[i].valid) fprintf(stderr,"numeric default case %u: %s\n",i,reason);
        assert((!result)==cases[i].valid);
        if(!result) {
            const struct ndp_value_view *p=param(&plan->manifest,"adapter/","Speed");
            assert(p->type==NDP_DWORD && p->bytes==4);
            for(unsigned j=0;j<4;j++) assert(p->data[j]==(uint8_t)(cases[i].bits>>(8*j)));
            assert(!strcmp((const char *)param(&plan->manifest,"adapter/Ndi\\Params\\Speed","default")->data,cases[i].value));
        } else assert(*reason);
        free(text);
    }
    printf("PASS %zu signed/unsigned Ndi numeric default, bound and step cases\n",sizeof(cases)/sizeof(cases[0]));
}
static void direct_dwords(struct dp_plan *plan,char reason[160])
{
    static const struct { const char *text;uint32_t bits;int valid; } cases[]={
        {"-1",UINT32_MAX,1},{"-2147483648",0x80000000u,1},{"-0x80000000",0x80000000u,1},
        {"+4294967295",UINT32_MAX,1},{"+0Xffffffff",UINT32_MAX,1},{"4294967295",UINT32_MAX,1},
        {"2147483648",0x80000000u,1},{"-0",0,1},{"010",10,1},{"+10",10,1},
        {"-2147483649",0,0},{"-0x80000001",0,0},{"4294967296",0,0},{"0x100000000",0,0},
        {"",0,0},{"+",0,0},{"-",0,0},{"--1",0,0},{"- 1",0,0},{"+ 1",0,0},{"1tail",0,0}
    };
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        char row[128];snprintf(row,sizeof(row),"HKR,,Count,0x10001,%s",cases[i].text);
        char *text=replace(inf,"HKR,,Count,0x10001,42",row);changed=text;
        int result=dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason);
        if((!result)!=cases[i].valid) fprintf(stderr,"direct DWORD case %u: %s\n",i,reason);
        assert((!result)==cases[i].valid);
        if(!result) {
            const struct ndp_value_view *p=param(&plan->manifest,"adapter/","Count");
            assert(p->type==NDP_DWORD && p->bytes==4);
            for(unsigned j=0;j<4;j++) assert(p->data[j]==(uint8_t)(cases[i].bits>>(8*j)));
        } else assert(*reason);
        free(text);
    }
    printf("PASS %zu direct signed/unsigned AddReg DWORD cases\n",sizeof(cases)/sizeof(cases[0]));
}
static void cabinet_cases(struct dp_plan *plan,const char *media,const char *store,const uint8_t *pe,size_t bytes)
{
    char reason[160],file[512],installed[512];uint8_t packed[4096],decoded[256];
    path(file,media,"mini.sy_");assert(!unlink(file));
    path(file,media,"common.in_");assert(!unlink(file));
    size_t n=pack_media_cab(packed,sizeof(packed),"common.inf",(const uint8_t *)common,strlen(common),1,0);
    assert(n);put(media,"common.in_",packed,n);
    for(unsigned codec=0;codec<4;codec++) for(unsigned forced=0;forced<2;forced++) {
        char metadata[512];snprintf(metadata,sizeof(metadata),
            "\n[SourceDisksFiles.x86]\nmini.sys=1,,%zu\n[SourceDisksNames.x86]\n1=%%Disk%%,files.cab,,,%u\n[Strings.0409]\nDisk=Media\n",bytes,forced?16:0);
        char *text=malloc(strlen(inf)+strlen(metadata)+1);assert(text);strcpy(text,inf);strcat(text,metadata);
        put(media,"synthetic.inf",text,strlen(text));free(text);
        n=pack_media_cab(packed,sizeof(packed),"drivers/MINI.SYS",pe,bytes,codec,1);assert(n);put(media,"files.cab",packed,n);
        assert(!dp_preview(plan,media,"synthetic.inf",&device,reason));
        assert(!strcmp(plan->source[plan->manifest.binary],"files.cab/mini.sys"));
        assert(!dp_install(plan,media,store,reason));path(installed,store,plan->manifest.package);
        assert(!dp_verify_staged(&plan->manifest,read_package,installed,reason));size_t got=0;
        assert(!read_package(installed,"mini.sys",0,decoded,sizeof(decoded),&got) && got==bytes && !memcmp(decoded,pe,got));
        assert(!dp_uninstall(&device,store,reason) && !count(store));
        /* A second basename introduced after preview invalidates selection,
         * including when the original member bytes/hash remain untouched. */
        memcpy(packed+44+16,"peer/MINI.SYS",sizeof("peer/MINI.SYS"));put(media,"files.cab",packed,n);
        assert(dp_install(plan,media,store,reason) && !count(store));
        assert(dp_preview(plan,media,"synthetic.inf",&device,reason));
        memcpy(packed+44+16,"unrelated.dat",sizeof("unrelated.dat"));put(media,"files.cab",packed,n);
        assert(!dp_preview(plan,media,"synthetic.inf",&device,reason));
        /* Change driver data rather than a codec's optional final pad. */
        packed[n-4]^=1;put(media,"files.cab",packed,n);
        assert(dp_install(plan,media,store,reason) && !count(store));
        put(media,"files.cab",packed,n-1);assert(dp_preview(plan,media,"synthetic.inf",&device,reason));
        packed[n-4]^=1;put(media,"files.cab",packed,n);
        /* Loose bytes win only in fallback mode. A corrupt present loose
         * file, denied path, collision or symlink cannot request fallback. */
        put(media,"mini.sys","invalid",7);
        assert((dp_preview(plan,media,"synthetic.inf",&device,reason)==0)==(forced!=0));
        put(media,"mini.sys",pe,bytes);assert(!dp_preview(plan,media,"synthetic.inf",&device,reason));
        assert(!strcmp(plan->source[plan->manifest.binary],forced?"files.cab/mini.sys":"mini.sys"));
        path(file,media,"mini.sys");assert(!unlink(file));
        path(file,media,"files.cab");assert(!unlink(file) && !symlink("common.in_",file));
        assert(dp_preview(plan,media,"synthetic.inf",&device,reason));assert(!unlink(file));
        put(media,"files.cab",packed,n);put(media,"FILES.CAB",packed,n);
        assert(dp_preview(plan,media,"synthetic.inf",&device,reason));
        path(file,media,"FILES.CAB");assert(!unlink(file));
    }
    const char *member_names[]={"schede di rete (98)/MINI.SYS","r\xc3\xa9seau/\xe4\xb8\xad\xe6\x96\x87/MINI.SYS",
        "\xf0\x9f\x90\x95\\MINI.SYS","drivers/mini.\xc5\xbfys"};
    for(unsigned codec=0;codec<4;codec++) for(unsigned member=0;member<sizeof(member_names)/sizeof(*member_names);member++) {
        n=pack_media_cab(packed,sizeof(packed),member_names[member],pe,bytes,codec,1);assert(n);put(media,"files.cab",packed,n);
        assert(!dp_preview(plan,media,"synthetic.inf",&device,reason));
        assert(!dp_install(plan,media,store,reason));path(installed,store,plan->manifest.package);
        assert(!dp_verify_staged(&plan->manifest,read_package,installed,reason));size_t got=0;
        assert(!read_package(installed,"mini.sys",0,decoded,sizeof(decoded),&got) && got==bytes && !memcmp(decoded,pe,got));
        assert(!dp_uninstall(&device,store,reason) && !count(store));
        /* Strip the encoding attribute after preview: invalid UTF-8 page
         * guessing cannot be used to complete an already staged selection. */
        if(member) {
            packed[44+sizeof("unrelated.dat")+16+14]&=~0x80u;put(media,"files.cab",packed,n);
            assert(dp_install(plan,media,store,reason) && !count(store));
            packed[44+sizeof("unrelated.dat")+16+14]|=0x80u;put(media,"files.cab",packed,n);
        }
    }
    /* A direct one-member CAB retains the ordinary compressed-source seam. */
    n=pack_media_cab(packed,sizeof(packed),"mini.sys",pe,bytes,1,0);assert(n);put(media,"mini.sy_",packed,n);
    put(media,"synthetic.inf",inf,strlen(inf));assert(!dp_preview(plan,media,"synthetic.inf",&device,reason));
    assert(!dp_install(plan,media,store,reason));assert(!dp_uninstall(&device,store,reason));
    /* Leading backslash means relative to this distribution root. Source
     * flags, paths and declared decoded sizes must survive staged reparse. */
    const char *metadata="\n[SourceDisksFiles]\nmini.sys=1,\\files\n[SourceDisksNames]\n1=Media,,,\\media\n";
    char *text=malloc(strlen(inf)+strlen(metadata)+1);assert(text);strcpy(text,inf);strcat(text,metadata);
    changed=text;assert(!dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason));
    assert(!strcmp(plan->source[plan->manifest.binary],"media/files/mini.sys"));free(text);
    /* Declared disk path first, cabinet at the distribution root second;
     * the selected member retains the source spelling across a rename. */
    metadata="\n[SourceDisksFiles]\nmini.sys=1,files\n[SourceDisksNames]\n1=Media,files.cab,,\\media,16\n";
    text=malloc(strlen(inf)+strlen(metadata)+1);assert(text);strcpy(text,inf);strcat(text,metadata);
    put(media,"synthetic.inf",text,strlen(text));free(text);
    path(file,media,"media");assert(!mkdir(file,0700));
    assert(!dp_preview(plan,media,"synthetic.inf",&device,reason));
    assert(!strcmp(plan->source[plan->manifest.binary],"files.cab/mini.sys"));
    char *renamed=replace(inf,"mini.sys\nsupport.dat","mini.sys,source.sys\nsupport.dat");
    char renamed_media[256];snprintf(renamed_media,sizeof(renamed_media),
        "\n[SourceDisksFiles]\nsource.sys=1,,%zu\n[SourceDisksNames]\n1=Media,files.cab,,,16\n",bytes);
    text=malloc(strlen(renamed)+strlen(renamed_media)+1);assert(text);strcpy(text,renamed);strcat(text,renamed_media);free(renamed);
    put(media,"synthetic.inf",text,strlen(text));
    n=pack_media_cab(packed,sizeof(packed),"media/source.sys",pe,bytes,1,1);assert(n);put(media,"files.cab",packed,n);
    assert(!dp_preview(plan,media,"synthetic.inf",&device,reason));
    assert(!strcmp(plan->source[plan->manifest.binary],"files.cab/source.sys"));
    assert(!dp_install(plan,media,store,reason));path(installed,store,plan->manifest.package);
    assert(!dp_verify_staged(&plan->manifest,read_package,installed,reason));
    /* A resealed manifest with matching staged bytes is still not permission
     * to ignore the INF's own declared decoded source size. */
    char correct_size[48],wrong_size[48];snprintf(correct_size,sizeof(correct_size),"source.sys=1,,%zu",bytes);
    snprintf(wrong_size,sizeof(wrong_size),"source.sys=1,,%zu",bytes-1);
    renamed=replace(text,correct_size,wrong_size);put(installed,"synthetic.inf",renamed,strlen(renamed));
    for(unsigned i=0;i<plan->manifest.file_count;i++) if(!strcmp(plan->manifest.files[i].name,"synthetic.inf")) {
        plan->manifest.files[i].bytes=(uint32_t)strlen(renamed);sha256(renamed,strlen(renamed),plan->manifest.files[i].hash);
    }
    ndp_seal(&plan->manifest);assert(ndp_verify(&plan->manifest,&device,read_package,installed));
    assert(dp_verify_staged(&plan->manifest,read_package,installed,reason));
    put(installed,"synthetic.inf",text,strlen(text));put(media,"synthetic.inf",renamed,strlen(renamed));
    assert(dp_preview(plan,media,"synthetic.inf",&device,reason));free(text);free(renamed);
    assert(!dp_uninstall(&device,store,reason));
    put(media,"synthetic.inf",inf,strlen(inf));
    const char *bad_media[]={"\n[SourceDisksNames]\n1=Media,files.cab,,,32\n",
        "\n[SourceDisksNames]\n1=Media,file.tag,,,16\n", "\n[SourceDisksNames]\n1=Media,../files.cab\n",
        "\n[SourceDisksNames]\n1=Media,files.cab,,\\..\\outside\n",
        "\n[SourceDisksNames]\n1=Media,files.cab,,,0,tag.dat\n"};
    for(unsigned i=0;i<sizeof(bad_media)/sizeof(bad_media[0]);i++) {
        const char *files="\n[SourceDisksFiles]\nmini.sys=1\n";
        text=malloc(strlen(inf)+strlen(files)+strlen(bad_media[i])+1);assert(text);
        strcpy(text,inf);strcat(text,files);strcat(text,bad_media[i]);changed=text;
        assert(dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason));free(text);
    }
    assert(!dp_preview(plan,media,"synthetic.inf",&device,reason));
    puts("PASS cabinet packages: source precedence/flags, Unicode members, unique basenames, ambiguous re-selection refusal, trusted reparse, ordinary installed bytes, removal and changed-source refusal");
}
/* Round 11: DestinationDirs, CopyFiles flags and DelFiles become v5 records. */
static const struct ndp_destination *dest_of(const struct ndp_manifest *m,const char *name)
{
    for(unsigned i=0;i<m->file_count;i++) if(!strcmp(m->files[i].name,name)) return &m->destinations[i];
    return NULL;
}
static void destination_cases(struct dp_plan *plan,char reason[160])
{
    /* No DestinationDirs: the system directory (11), the INF itself local. */
    assert(!dp_parse(plan,"synthetic.inf",&device,2,fetch,NULL,reason));
    assert(dest_of(&plan->manifest,"mini.sys")->dirid==11 && dest_of(&plan->manifest,"support.dat")->dirid==11);
    assert(!dest_of(&plan->manifest,"synthetic.inf")->dirid && !plan->manifest.delete_count);
    const char dirs[]="\n[DestinationDirs]\nDefaultDestDir=12\ndriver.files=11,Vendor\\Tools\nold.files=10,Help\n"
                      "[old.files]\nold.hlp\nstale.dll,,,0x10000\nold.hlp\n";
    char *base=replace(inf,"CopyFiles=driver.files","CopyFiles=driver.files,@extra.bin\nDelFiles=old.files");
    char *text=malloc(strlen(base)+sizeof(dirs));assert(text);strcpy(text,base);strcat(text,dirs);free(base);
    char *flagged=replace(text,"mini.sys\nsupport.dat","mini.sys,,tmp.sys,0x44\nsupport.dat");changed=flagged;
    int r=dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason);
    if(r) fprintf(stderr,"destination case: %s\n",reason);
    assert(!r);
    const struct ndp_destination *mini=dest_of(&plan->manifest,"mini.sys"),*extra=dest_of(&plan->manifest,"extra.bin");
    assert(mini->dirid==11 && !strcmp(mini->subdir,"Vendor\\Tools") && mini->flags==0x44);
    assert(extra && extra->dirid==12 && !extra->subdir[0] && !extra->flags);
    assert(plan->manifest.delete_count==2 && plan->manifest.deletes[0].dirid==10 && !strcmp(plan->manifest.deletes[0].subdir,"Help") &&
           !strcmp(plan->manifest.deletes[0].name,"old.hlp") && plan->manifest.deletes[1].flags==0x10000);
    free(flagged);
    /* Refusals: unknown DIRID, unsafe subdirectory, NODECOMP, NO_OVERWRITE
     * combined, unknown flags, malformed DelFiles. */
    const char *const refused[][2]={
        {"DefaultDestDir=12","DefaultDestDir=14"},{"driver.files=11,Vendor\\Tools","driver.files=11,..\\x"},  /* round 18: 13 (COMMAND) is a destination; 14 has no folder */
        {"mini.sys,,tmp.sys,0x44","mini.sys,,,0x800"},{"mini.sys,,tmp.sys,0x44","mini.sys,,,0x12"},
        {"mini.sys,,tmp.sys,0x44","mini.sys,,,0x80"},{"stale.dll,,,0x10000","stale.dll,,,2"},
        {"stale.dll,,,0x10000","../stale.dll"},{"DelFiles=old.files","DelFiles=@old.hlp"},
    };
    for(unsigned i=0;i<sizeof(refused)/sizeof(refused[0]);i++) {
        char *t1=replace(text,"mini.sys\nsupport.dat","mini.sys,,tmp.sys,0x44\nsupport.dat");
        char *t2=replace(t1,refused[i][0],refused[i][1]);changed=t2;
        assert(dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason) && *reason);
        free(t2);free(t1);
    }
    /* A file listed for two destinations refuses. */
    char *twice=replace(text,"CopyFiles=driver.files,@extra.bin","CopyFiles=driver.files,@mini.sys");changed=twice;
    assert(dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason) && strstr(reason,"two destinations"));
    free(twice);
    /* Round 12 decision 2: Windows long names below the DIRID root. The
     * store keeps a generated strict name; the v6 record keeps the long one. */
    char *lfn1=replace(text,"driver.files=11,Vendor\\Tools","driver.files=11,\\Vendor Tools\\Configuraci\363n");
    char *lfn2=replace(lfn1,"mini.sys\nsupport.dat","mini.sys\nSupport Data (v2).dat,support.dat\nSupport Data (v2).dat,support.dat");
    char *lfn3=replace(lfn2,"old.files=10,Help","old.files=10,Old Help");
    char *lfn=replace(lfn3,"[old.files]\nold.hlp","[old.files]\nRead Me.txt");changed=lfn;
    r=dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason);
    if(r) fprintf(stderr,"long-name case: %s\n",reason);
    assert(!r && plan->manifest.version==NDP_VERSION && NDP_VERSION>=6); /* long names since v6 */
    const struct ndp_manifest *m=&plan->manifest;int support=-1;
    for(unsigned i=0;i<m->file_count;i++) if(!strcmp(m->destination_names[i],"Support Data (v2).dat")) { assert(support<0);support=(int)i; }
    assert(support>=0 && !strncmp(m->files[support].name,"lfn",3) && ndp_component(m->files[support].name));
    assert(!strcmp(ndp_destination_name(m,(unsigned)support),"Support Data (v2).dat") && !strcmp(plan->source[support],"support.dat"));
    assert(m->destinations[support].dirid==11 && !strcmp(m->destinations[support].subdir,"Vendor Tools\\Configuraci\363n"));
    assert(!strcmp(ndp_destination_name(m,0),m->files[0].name)); /* strict names keep the empty v6 form */
    assert(!strcmp(m->deletes[0].subdir,"Old Help") && !strcmp(m->deletes[0].name,"Read Me.txt"));
    /* The records the importer wrote validate once staging fills sizes. */
    { struct ndp_manifest *sealed=ndp_manifest_clone(m);assert(sealed);
      for(unsigned i=0;i<sealed->file_count;i++) if(!sealed->files[i].bytes) sealed->files[i].bytes=1;
      strcpy(sealed->reason,sealed->enabled?NDP_QUALIFIED:NDP_DISABLED);ndp_seal(sealed);
      if(!ndp_manifest_valid(sealed)) fprintf(stderr,"long-name manifest invalid\n");
      assert(ndp_manifest_valid(sealed));free(sealed); }
    const char *const lfn_refused[][2]={
        {"Support Data (v2).dat,support.dat\nSupport","Supp?rt.dat,support.dat\nSupport"},
        {"Support Data (v2).dat,support.dat\nSupport","CON.dat,support.dat\nSupport"},
        {"Support Data (v2).dat,support.dat\nSupport","Trailing.,support.dat\nSupport"},
        {"Configuraci\363n","Configuraci\363n\\.."},{"Old Help","Old Help\\x:y"},
        {"[old.files]\nRead Me.txt","[old.files]\nRead|Me.txt"},
        /* the same long destination from another source */
        {"Support Data (v2).dat,support.dat\nSupport Data (v2).dat,support.dat","Support Data (v2).dat,support.dat\nSupport Data (v2).dat,mini.sys"},
    };
    for(unsigned i=0;i<sizeof(lfn_refused)/sizeof(lfn_refused[0]);i++) {
        char *t=replace(lfn,lfn_refused[i][0],lfn_refused[i][1]);changed=t;
        assert(dp_parse(plan,"synthetic.inf",&device,2,fetch_changed,NULL,reason) && *reason);
        free(t);
    }
    free(lfn);free(lfn3);free(lfn2);free(lfn1);free(text);
    puts("PASS INF destinations: DestinationDirs/DefaultDestDir/system default, @file, COPYFLG and DelFiles records, 9 refusals; "
         "round 12 long destination names (v6 record, generated store name, one file per long name) and 7 refusals");
}
/* fx-ndis round 18 (lead decision 1): the Windows 98 "Insert Disk" prompt.
 * A Windows 4 INF whose Windows 98 miniport is not on the media asks for
 * its disk (DP_NEED_MEDIA: file, disk description, folder looked in); a
 * location that lacks it asks again; one that has it installs the Windows
 * 98 driver with every source relative to the folders' common folder;
 * Cancel selects the NT install, or refuses when the INF has none. */
static const char win98_inf[]=
"[Version]\nSignature=\"$Chicago$\"\nClass=Net\nProvider=Model\nDriverVer=1,1\n"
"[Manufacturer]\nModel=Models\n[Models]\nModel=Card.ndi,PCI\\VEN_1234&DEV_5678\n"
"[Card.ndi]\nAddReg=card.reg\nCopyFiles=card.files\n"
"[card.reg]\nHKR,,DevLoader,0,\"*ndis\"\nHKR,,DeviceVxDs,0,\"rtnic.sys\"\nHKR,NDIS,MajorNdisVersion,1,03\n"
"[card.files]\nrtnic.sys\n"
"%s"
"[DestinationDirs]\nDefaultDestDir=11\n"
"[SourceDisksNames]\n1=%%disk%%,,,\n[SourceDisksFiles]\nrtnic.sys=1\nmini.sys=1\n"
"[Strings]\ndisk=\"Realtek RTL8139 Driver Disk\"\n";
static const char win98_nt[]="[Card.ndi.NT]\nCopyFiles=nt.files\n[Card.ndi.NT.Services]\nAddService=Model,2,Service\n"
                             "[Service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n[nt.files]\nmini.sys\n";
/* Every planned source, read from plan->root exactly as the installation
 * reads it (root/source, verified against the previewed hash). */
static void sources_verified(const struct dp_plan *plan,const char *scratch)
{
    char reason[160];
    for(unsigned i=0;i<plan->manifest.file_count;i++)
        assert(!dp_extract_verified(plan,i,plan->root,scratch,plan->manifest.files[i].name));
    /* The trusted reparse of the staged set reproduces the preview's
     * selection (the Windows 98 install when its files were staged). */
    size_t registry=ndp_disk_registry_bytes(&plan->manifest);uint8_t *values=malloc(registry?registry:1);assert(values);
    assert(!registry || ndp_registry_copy(&plan->manifest,0,values,registry));
    put(scratch,"registry.ndp",values,registry);free(values);
    assert(!dp_verify_staged(&plan->manifest,read_package,(void *)scratch,reason));
    for(unsigned i=0;i<plan->manifest.file_count;i++) {
        char file[512];path(file,scratch,plan->manifest.files[i].name);assert(!unlink(file));
    }
    char file[512];path(file,scratch,"registry.ndp");assert(!unlink(file));
}
static void insert_disk_cases(struct dp_plan *plan,const char *top,const char *store,const uint8_t *pe,size_t bytes)
{
    (void)store;char scratch[512];path(scratch,top,"extract98");assert(!mkdir(scratch,0700));
    char reason[160],root[512],w98[512],disk[512],spaced[512],nowhere[512],text[2048];
    path(root,top,"media98");assert(!mkdir(root,0700));
    path(w98,root,"w98");assert(!mkdir(w98,0700));
    path(disk,root,"disk98");assert(!mkdir(disk,0700));
    path(spaced,root,"disk 98");assert(!mkdir(spaced,0700));
    path(nowhere,root,"nowhere");
    assert(snprintf(text,sizeof(text),win98_inf,win98_nt)<(int)sizeof(text));
    put(w98,"net.inf",text,strlen(text));put(w98,"mini.sys",pe,bytes);
    unsigned cases=0;
    /* The Windows 98 miniport is on no media: the prompt's facts. */
    assert(dp_preview_media(plan,root,"w98/net.inf",&device,NULL,0,reason)==DP_NEED_MEDIA);
    assert(!strcmp(plan->need_file,"rtnic.sys") && !strcmp(plan->need_disk,"Realtek RTL8139 Driver Disk") && !strcmp(plan->need_path,w98));
    assert(strstr(reason,"rtnic.sys"));cases++;
    /* A location that lacks it (absent, or present without the file). */
    assert(dp_preview_media(plan,root,"w98/net.inf",&device,nowhere,0,reason)==DP_NEED_MEDIA && !strcmp(plan->need_path,nowhere));
    assert(dp_preview_media(plan,root,"w98/net.inf",&device,disk,0,reason)==DP_NEED_MEDIA && !strcmp(plan->need_path,disk));
    assert(dp_preview_media(plan,root,"w98/net.inf",&device,"relative/path",0,reason)==DP_NEED_MEDIA);cases+=3;
    /* The location that has it: the Windows 98 install, read from both
     * folders below their common folder. */
    put(disk,"rtnic.sys",pe,bytes);
    assert(!dp_preview_media(plan,root,"w98/net.inf",&device,disk,0,reason));
    assert(plan->win98 && !strcmp(plan->manifest.service,"rtnic") && !strcmp(plan->manifest.files[plan->manifest.binary].name,"rtnic.sys"));
    assert(!strcmp(plan->root,root) && ndp_manifest_valid(&plan->manifest));
    int inf_at=-1,sys_at=-1;
    for(unsigned i=0;i<plan->manifest.file_count;i++) {
        if(!strcmp(plan->source[i],"w98/net.inf")) inf_at=(int)i;
        if(!strcmp(plan->source[i],"disk98/rtnic.sys")) sys_at=(int)i;
    }
    assert(inf_at>=0 && sys_at>=0);
    sources_verified(plan,scratch);cases++;
    /* The INF selected from its own folder: the common folder of that
     * folder and the disk location is still media98. */
    assert(!dp_preview_media(plan,w98,"net.inf",&device,disk,0,reason) && !strcmp(plan->root,root));
    sources_verified(plan,scratch);cases++;
    /* Round 19 (lead decision 4): folders with spaces and non-ASCII names,
     * as Windows accepts them; only a path longer than a source holds still
     * refuses. */
    put(spaced,"rtnic.sys",pe,bytes);
    assert(!dp_preview_media(plan,root,"w98/net.inf",&device,spaced,0,reason) && plan->win98 && !strcmp(plan->root,root));
    sys_at=-1;for(unsigned i=0;i<plan->manifest.file_count;i++) if(!strcmp(plan->source[i],"disk 98/rtnic.sys")) sys_at=(int)i;
    assert(sys_at>=0);sources_verified(plan,scratch);cases++;
    char accented[512];path(accented,root,"Driver \xc3\xa8 Rete");assert(!mkdir(accented,0700));put(accented,"rtnic.sys",pe,bytes);
    assert(!dp_preview_media(plan,root,"w98/net.inf",&device,accented,0,reason) && plan->win98);
    sys_at=-1;for(unsigned i=0;i<plan->manifest.file_count;i++) if(!strcmp(plan->source[i],"Driver \xc3\xa8 Rete/rtnic.sys")) sys_at=(int)i;
    assert(sys_at>=0);sources_verified(plan,scratch);cases++;
    char deep[512];snprintf(deep,sizeof(deep),"%s",root);
    for(unsigned level=0;level<3;level++) { /* a source of 3x61+10 bytes: more than 192 */
        size_t at=strlen(deep);snprintf(deep+at,sizeof(deep)-at,"/%060u",level);assert(!mkdir(deep,0700));
    }
    put(deep,"rtnic.sys",pe,bytes);
    /* A location the 256-byte local path cannot name is no location (asked
     * again); a shorter one whose source exceeds 192 bytes refuses. */
    int deep_result=dp_preview_media(plan,root,"w98/net.inf",&device,deep,0,reason);
    if(strlen(deep)+strlen("/rtnic.sys")>=DP_PATH) assert(deep_result==DP_NEED_MEDIA);
    else assert(deep_result==-ENAMETOOLONG && strstr(reason,"too far apart"));
    cases++;
    /* Cancel: the NT install, as dp_preview (non-interactive) selects it. */
    assert(!dp_preview_media(plan,root,"w98/net.inf",&device,NULL,DP_MEDIA_CANCELLED,reason));
    assert(!plan->win98 && !strcmp(plan->manifest.files[plan->manifest.binary].name,"mini.sys") && !strcmp(plan->root,root));
    path(text,disk,"rtnic.sys");assert(!unlink(text));
    assert(!dp_preview(plan,root,"w98/net.inf",&device,reason) && !plan->win98 && !strcmp(plan->root,root));
    sources_verified(plan,scratch);cases+=2;
    /* No NT install: Cancel refuses with the missing Windows 98 file. */
    assert(snprintf(text,sizeof(text),win98_inf,"")<(int)sizeof(text));put(w98,"net.inf",text,strlen(text));
    assert(dp_preview_media(plan,root,"w98/net.inf",&device,NULL,0,reason)==DP_NEED_MEDIA);
    assert(dp_preview_media(plan,root,"w98/net.inf",&device,NULL,DP_MEDIA_CANCELLED,reason)==-EINVAL && strstr(reason,"rtnic.sys"));cases+=2;
    printf("PASS %u Windows 98 Insert Disk cases: prompt facts, locations without the file, Windows 98 install from the given "
           "location, common source folder, Cancel to the NT install or a refusal\n",cases);
}
int main(int argc,char **argv)
{
    assert(argc==2); struct dp_plan *plan=calloc(1,sizeof(*plan)),*other=calloc(1,sizeof(*other)); assert(plan && other); char reason[160];
    assert(!dp_parse(plan,"synthetic.inf",&device,2,fetch,NULL,reason));
    deletion_cases(other,reason);
    printf("PASS %u DelService declarations: syntax, ordering, own-service refusal, bound, no owned effect\n",
           delservice_cases(other,plan,reason));
    global_registry_cases(other,reason);
    numeric_defaults(other,reason);
    direct_dwords(other,reason);
    const char *numeric[]={"long","word","dword"};
    for(unsigned i=0;i<3;i++) {
        char type[96];snprintf(type,sizeof(type),"Ndi\\Params\\Speed,type,0,%s",numeric[i]);
        char *text=replace(inf,"Ndi\\Params\\Speed,type,0,int",type);changed=text;
        assert(!dp_parse(other,"synthetic.inf",&device,2,fetch_changed,NULL,reason));
        assert(param(&other->manifest,"adapter/","Speed")->type==NDP_DWORD);
        free(text);
    }
    char *step=replace(inf,"Ndi\\Params\\Speed,min,0,1","Ndi\\Params\\Speed,min,0,0\nHKR,Ndi\\Params\\Speed,step,0,5");changed=step;
    assert(!dp_parse(other,"synthetic.inf",&device,2,fetch_changed,NULL,reason));free(step);
    bad(other,reason,"Ndi\\Params\\Speed,min,0,1","Ndi\\Params\\Speed,min,0,1\nHKR,Ndi\\Params\\Speed,step,0,5");
    bad(other,reason,"Ndi\\Params\\Speed,min,0,1","Ndi\\Params\\Speed,min,0,1\nHKR,Ndi\\Params\\Speed,step,0,0");
    char *word=replace(inf,"Ndi\\Params\\Speed,type,0,int","Ndi\\Params\\Speed,type,0,word");
    char *overflow=replace(word,"Ndi\\Params\\Speed,max,0,100","Ndi\\Params\\Speed,max,0,65536");changed=overflow;
    assert(dp_parse(other,"synthetic.inf",&device,2,fetch_changed,NULL,reason));free(overflow);free(word);
    const char optional[]="\n[optional.address]\nHKR,Ndi\\Params\\NetworkAddress,type,0,edit\nHKR,Ndi\\Params\\NetworkAddress,default,0,\"\"\nHKR,Ndi\\Params\\NetworkAddress,optional,0,1\n";
    char *base=replace(inf,"AddReg=adapter.params","AddReg=adapter.params,optional.address");
    char *text=malloc(strlen(base)+sizeof(optional));assert(text);strcpy(text,base);strcat(text,optional);free(base);changed=text;
    assert(!dp_parse(other,"synthetic.inf",&device,2,fetch_changed,NULL,reason));
    for(unsigned i=0;i<other->manifest.parameter_count;i++)
        assert(strcmp(ndp_value_ref(&other->manifest,i)->key,"adapter/") || strcmp(ndp_value_ref(&other->manifest,i)->name,"NetworkAddress"));
    char *required=replace(text,"NetworkAddress,optional,0,1","NetworkAddress,optional,0,0");changed=required;
    assert(!dp_parse(other,"synthetic.inf",&device,2,fetch_changed,NULL,reason));
    assert(param(&other->manifest,"adapter/","NetworkAddress")->bytes==1);free(required);
    char *zero_address=replace(text,"NetworkAddress,default,0,\"\"","NetworkAddress,default,0,000000000000");changed=zero_address;
    assert(!dp_parse(other,"synthetic.inf",&device,2,fetch_changed,NULL,reason));
    assert(!strcmp((const char *)param(&other->manifest,"adapter/","NetworkAddress")->data,"000000000000"));
    free(zero_address);free(text);
    char *no_skip=replace(inf,"mini.sys\nsupport.dat","mini.sys,,,2\nsupport.dat");changed=no_skip;
    assert(!dp_parse(other,"synthetic.inf",&device,2,fetch_changed,NULL,reason));free(no_skip);
    char *compatible=replace(inf,"%label%=Card,PCI\\VEN_1234&DEV_5678&SUBSYS_22221111&REV_07",
        "%label%=Card,PCI\\VEN_FFFF&DEV_FFFF,PCI\\VEN_1234&DEV_5678&SUBSYS_22221111&REV_07");changed=compatible;
    assert(!dp_parse(other,"synthetic.inf",&device,2,fetch_changed,NULL,reason));
    assert(!strcmp(other->manifest.install,"Base.ntx86"));free(compatible);
    char *event=replace(inf,"AddService=Synthetic,2,service","AddService=Synthetic,2,service,eventlog");
    const char extra[]="\n[eventlog]\nAddReg=event.values\n[event.values]\nHKR,,EventMessageFile,0x20000,%%SystemRoot%%\\System32\\netevent.dll\n";
    char *with_event=malloc(strlen(event)+sizeof(extra));assert(with_event);strcpy(with_event,event);strcat(with_event,extra);free(event);changed=with_event;
    assert(!dp_parse(other,"synthetic.inf",&device,2,fetch_changed,NULL,reason));
    assert(!strcmp((const char *)param(&other->manifest,"eventlog/","EventMessageFile")->data,"%SystemRoot%\\System32\\netevent.dll"));free(with_event);
    assert(param(&other->manifest,"eventlog/","EventMessageFile")->type==NDP_EXPAND_STRING);
    assert(!strcmp(plan->manifest.install,"Card.ntx86")); assert(!strcmp(plan->manifest.models,"Models.NTx86.5.2"));
    assert(!strcmp(plan->manifest.provider,"Synthetic Provider")); assert(!strcmp(plan->manifest.name,"Synthetic Adapter"));
    assert(!plan->manifest.enabled && !strcmp(plan->manifest.reason,NDP_DISABLED));
    const struct ndp_value_view *v=param(&plan->manifest,"adapter/","Count"); assert(v->type==NDP_DWORD && v->bytes==4 && v->data[0]==42);
    v=param(&plan->manifest,"adapter/","Bytes"); assert(v->type==NDP_BINARY && v->bytes==3 && v->data[1]==255);
    v=param(&plan->manifest,"adapter/","Label"); assert(!strcmp((char *)v->data,"quoted; label, one"));
    assert(!strcmp((char *)param(&plan->manifest,"adapter/","Expanded")->data,"quoted; token, two"));
    assert(!strcmp((char *)param(&plan->manifest,"adapter/","Percent")->data,"100%"));
    v=param(&plan->manifest,"adapter/","Speed"); assert(v->type==NDP_DWORD && v->data[0]==10);
    assert(!strcmp((char *)param(&plan->manifest,"adapter/","Mode")->data,"auto"));
    assert(param(&plan->manifest,"service/Parameters","Owner")->type==NDP_STRING);
    assert(param(&plan->manifest,"adapter/","Shared")->data[0]==7);
    assert(!dp_parse(other,"synthetic.inf",&device,1,fetch,NULL,reason));
    assert(!strcmp(other->manifest.models,"Models.NTx86.5.1") && !strcmp(other->manifest.install,"Xp.ntx86"));
    assert(!dp_parse(other,"synthetic.inf",&device,0,fetch,NULL,reason)); assert(!strcmp(other->manifest.install,"Old.ntx86"));
    struct ndp_device revised=device; revised.revision=8;
    assert(!dp_parse(other,"synthetic.inf",&revised,2,fetch,NULL,reason)); assert(!strcmp(other->manifest.install,"Base.ntx86"));
    struct ndp_device unknown=device; unknown.vendor=0x9999; assert(dp_parse(other,"synthetic.inf",&unknown,2,fetch,NULL,reason));
    bad(other,reason,"Syntheti", "../Synthetic");
    bad(other,reason,"AddService=Synthetic,2,service","AddService=Synthetic,0,service");
    bad(other,reason,"Include=common.inf","Include=../common.inf");
    bad(other,reason,"Needs=shared.defaults","Needs=absent");
    bad(other,reason,"Needs=shared.defaults","Needs=Card.NTx86");
    bad(other,reason,"mini.sys\nsupport.dat","mini.sys\n../support.dat");
    /* Round 11: a non-driver file is an ordinary INF-named destination
     * (never executed by the installer); default destination DIRID 11. */
    char *helper=replace(inf,"mini.sys\nsupport.dat","mini.sys\nsetup.exe");changed=helper;
    assert(!dp_parse(other,"synthetic.inf",&device,2,fetch_changed,NULL,reason));free(helper);
    destination_cases(other,reason);
    char *compressed_inf=replace(inf,"mini.sys\nsupport.dat","mini.sys,mini.sy_\nsupport.dat");changed=compressed_inf;
    assert(!dp_parse(other,"synthetic.inf",&device,2,fetch_changed,NULL,reason));
    assert(!strcmp(other->source[other->manifest.binary],"mini.sy_"));free(compressed_inf);
    bad(other,reason,"HKR,,Count","HKU,,Count");
    bad(other,reason,"Count,0x10001,42","Count,0x10001,4294967296");
    bad(other,reason,"Count,0x10001,42","Count,0x10001,2,3");
    bad(other,reason,"Count,0x10001,42","Count,0x10023,42");
    bad(other,reason,"Bytes,1,01,ff,7f","Bytes,1,zz");
    bad(other,reason,"default,0,10","default,0,101");
    bad(other,reason,"default,0,auto","default,0,missing");
    bad(other,reason,"Characteristics=4","Characteristics=0x400");
    bad(other,reason,"BusType=5","BusType=6");
    bad(other,reason,"AddReg=adapter.params","RunPreSetupCommands=execute");
    bad(other,reason,"mini.sys\nsupport.dat","mini.sys\nmini.sys,other.sys");
    bad(other,reason,"Models,NTx86.5.0,NTx86.5.1,NTx86.5.2,NTamd64.5.2","Models,NTx86.6.0,NTamd64.5.2");
    assert(!ndp_component("../x") && !ndp_component("x.") && !ndp_relative("x/../y") && !ndp_relative("/absolute") && !ndp_relative("x//y"));
    char media[512],store[512],installed[512]; path(media,argv[1],"media"); path(store,argv[1],"drivers"); assert(!mkdir(media,0700)); assert(!mkdir(store,0700));
    put(media,"synthetic.inf",inf,strlen(inf)); put(media,"common.inf",common,strlen(common)); put(media,"support.dat","support",7);
    uint8_t pe[256]={0}; pe[0]='M'; pe[1]='Z'; pe[60]=64; memcpy(pe+64,"PE\0\0",4); pe[68]=0x4c; pe[69]=1; pe[88]=0x0b; pe[89]=1; pe[156]=1; put(media,"mini.sys",pe,sizeof(pe));
    assert(!dp_preview(plan,media,"synthetic.inf",&device,reason)); assert(ndp_manifest_valid(&plan->manifest));
    assert(ndp_manifest_file_effects(&plan->manifest) && dp_install_real(plan,media,store,reason)==-EOPNOTSUPP && strstr(reason,"SYSTEM"));
    char names[32][192]; assert(dp_scan(media,names,32)==2);
    int descriptors=count("/proc/self/fd");
    unsigned failures=0;
    for(failure_at=1;failure_at<200;failure_at++) {
        operations=0; dp_test_fault(inject,NULL); int r=dp_install(plan,media,store,reason); dp_test_fault(NULL,NULL);
        if(!r) { assert(!dp_uninstall(&device,store,reason)); break; }
        failures++; assert(count(store)==0); assert(dp_installed(&device,store)==-ENOENT); assert(count("/proc/self/fd")==descriptors);
    }
    assert(failures>20 && failure_at<200);
    put(media,"support.dat","changed",7); assert(dp_install(plan,media,store,reason)); assert(count(store)==0); put(media,"support.dat","support",7);
    assert(!dp_install(plan,media,store,reason)); assert(!dp_installed(&device,store)); path(installed,store,plan->manifest.package);
    assert(ndp_verify(&plan->manifest,&device,read_package,installed));
    assert(!ndp_verify(&plan->manifest,&unknown,read_package,installed));
    assert(dp_install(plan,media,store,reason)==-EEXIST); assert(count(store)==1);
    failure_at=1; operations=0; dp_test_fault(inject,NULL); assert(dp_uninstall(&device,store,reason)); dp_test_fault(NULL,NULL); assert(!dp_installed(&device,store));
    put(installed,"registry.ndp","bad",3); assert(!ndp_verify(&plan->manifest,&device,read_package,installed));
    assert(!dp_uninstall(&device,store,reason)); assert(!count(store));
    for(int point=2;point<=9;point++) {
        assert(!dp_install(plan,media,store,reason));
        failure_at=point; operations=0; dp_test_fault(inject,NULL); int r=dp_uninstall(&device,store,reason); dp_test_fault(NULL,NULL);
        if(r) assert(!dp_uninstall(&device,store,reason));
        assert(!count(store));
    }
    for(unsigned i=0;i<100;i++) { assert(!dp_install(plan,media,store,reason)); assert(!dp_uninstall(&device,store,reason)); assert(!count(store)); }
    assert(count("/proc/self/fd")==descriptors);
    char file[512],link[512]; path(file,media,"support.dat"); path(link,media,"linked.dat"); assert(!symlink(file,link));
    char *s=replace(inf,"support.dat","linked.dat"); put(media,"synthetic.inf",s,strlen(s)); free(s); assert(dp_preview(other,media,"synthetic.inf",&device,reason)); assert(!unlink(link));
    /* UTF-16 LE and BE, including BOM-less input, use the production decoder. */
    size_t len=strlen(inf); uint8_t *wide=calloc(len*2+2,1); assert(wide);
    wide[0]=255; wide[1]=254; for(size_t i=0;i<len;i++) wide[2+i*2]=(uint8_t)inf[i]; put(media,"synthetic.inf",wide,len*2+2);
    assert(!dp_preview(other,media,"synthetic.inf",&device,reason));
    wide[0]=254; wide[1]=255; for(size_t i=0;i<len;i++) { wide[2+i*2]=0; wide[3+i*2]=(uint8_t)inf[i]; } put(media,"synthetic.inf",wide,len*2+2);
    assert(!dp_preview(other,media,"synthetic.inf",&device,reason)); put(media,"synthetic.inf",wide+2,len*2); assert(!dp_preview(other,media,"synthetic.inf",&device,reason)); free(wide);
    /* fx-ndis round 16 (lead decision 2): an INF has no size limit (SetupAPI
     * and SetupX: memory only). A 17 MiB ANSI INF (past the old 16 MiB cap
     * and the 4 MiB package file bound) and a 5 MiB UTF-16 one preview,
     * install, verify staged and uninstall; any other package file keeps
     * the 4 MiB bound. */
    {
        const size_t pad=17u*1024u*1024u;const char comment[]="; padding beyond any former INF size bound........................\n";
        size_t n=strlen(inf),total=n+pad;char *big=malloc(total);assert(big);memcpy(big,inf,n);
        for(size_t at=n;at<total;at++) big[at]=comment[(at-n)%(sizeof(comment)-1)];
        big[total-1]='\n';put(media,"synthetic.inf",big,total);
        assert(!dp_preview(other,media,"synthetic.inf",&device,reason));
        unsigned k=0;while(strcmp(other->manifest.files[k].name,"synthetic.inf")) k++;
        assert(other->manifest.files[k].bytes==total && ndp_manifest_valid(&other->manifest));
        assert(!dp_install(other,media,store,reason));path(installed,store,other->manifest.package);
        assert(!dp_verify_staged(&other->manifest,read_package,installed,reason));
        assert(!dp_uninstall(&device,store,reason));free(big);
        size_t wide_pad=5u*1024u*1024u/2u,units=n+wide_pad;uint8_t *w=calloc(units*2+2,1);assert(w);w[0]=255;w[1]=254;
        for(size_t i=0;i<units;i++) w[2+i*2]=(uint8_t)(i<n?inf[i]:comment[(i-n)%(sizeof(comment)-1)]);
        w[2+(units-1)*2]='\n';put(media,"synthetic.inf",w,units*2+2);free(w);
        assert(!dp_preview(other,media,"synthetic.inf",&device,reason));
        assert(!dp_install(other,media,store,reason));path(installed,store,other->manifest.package);
        assert(!dp_verify_staged(&other->manifest,read_package,installed,reason));
        assert(!dp_uninstall(&device,store,reason));
        put(media,"synthetic.inf",inf,strlen(inf));
        /* Round 17 (lead decision 5): no package file has a size bound. A
         * 6 MiB data file (past the former 4 MiB bound) previews, installs
         * (streamed and hashed), passes the staged reparse and uninstalls. */
        const uint32_t big_file=6u*1024u*1024u+3u;
        uint8_t *data=malloc(big_file);assert(data);for(uint32_t i=0;i<big_file;i++) data[i]=(uint8_t)(i*131u+7u);
        put(media,"support.dat",data,big_file);
        assert(!dp_preview(other,media,"synthetic.inf",&device,reason));
        k=0;while(strcmp(other->manifest.files[k].name,"support.dat")) k++;
        assert(other->manifest.files[k].bytes==big_file && ndp_file_limit("support.dat")==0xffffffffu);
        assert(!dp_install(other,media,store,reason));path(installed,store,other->manifest.package);
        assert(!dp_verify_staged(&other->manifest,read_package,installed,reason));
        assert(!dp_uninstall(&device,store,reason));
        free(data);put(media,"support.dat","support",7);
        assert(!count(store));
        puts("PASS file size: 17 MiB ANSI and 5 MiB UTF-16 INFs and a 6 MiB data file preview/install/verify");
    }
    /* Case-insensitive source lookup, with collisions rejected. */
    put(media,"synthetic.inf",inf,strlen(inf)); path(file,media,"mini.sys"); path(link,media,"MINI.SYS"); assert(!rename(file,link));
    assert(!dp_preview(other,media,"synthetic.inf",&device,reason)); put(media,"mini.sys",pe,sizeof(pe)); assert(dp_preview(other,media,"synthetic.inf",&device,reason)); assert(!unlink(link));
    /* Compressed source lookup affects media only. The final store contains
     * decoded bytes whose ordinary manifest survives trusted reparse. */
    path(file,media,"mini.sys");assert(!unlink(file));compressed(media,"mini.sy_",pe,sizeof(pe));
    compressed(media,"common.in_",(const uint8_t *)common,strlen(common));path(file,media,"common.inf");assert(!unlink(file));
    assert(!dp_preview(other,media,"synthetic.inf",&device,reason));
    assert(other->manifest.files[other->manifest.binary].bytes==sizeof(pe));
    assert(!dp_install(other,media,store,reason));path(installed,store,other->manifest.package);
    assert(!dp_verify_staged(&other->manifest,read_package,installed,reason));
    uint8_t decoded[256];size_t got=0;assert(!read_package(installed,"mini.sys",0,decoded,sizeof(decoded),&got) &&
                                          got==sizeof(pe) && !memcmp(decoded,pe,got));
    assert(!dp_uninstall(&device,store,reason));assert(count("/proc/self/fd")==descriptors);
    for(unsigned method=0;method<=4;method++) for(unsigned length=0;length<=1;length++) {
        kwaj(media,"mini.sy_",pe,sizeof(pe),method,length);
        kwaj(media,"common.in_",(const uint8_t *)common,strlen(common),method,length);
        assert(!dp_preview(other,media,"synthetic.inf",&device,reason));
        assert(other->manifest.files[other->manifest.binary].bytes==sizeof(pe));
        assert(!dp_install(other,media,store,reason));path(installed,store,other->manifest.package);
        assert(!dp_verify_staged(&other->manifest,read_package,installed,reason));got=0;
        assert(!read_package(installed,"mini.sys",0,decoded,sizeof(decoded),&got) && got==sizeof(pe) && !memcmp(decoded,pe,got));
        assert(!dp_uninstall(&device,store,reason));assert(count("/proc/self/fd")==descriptors);
        uint8_t altered[sizeof(pe)];memcpy(altered,pe,sizeof(pe));altered[sizeof(pe)-1]^=1;
        kwaj(media,"mini.sy_",altered,sizeof(altered),method,length);
        assert(dp_install(other,media,store,reason) && !count(store));
        kwaj(media,"mini.sy_",pe,sizeof(pe)-1,method,length);
        assert(dp_install(other,media,store,reason) && !count(store));
    }
    cabinet_cases(other,media,store,pe,sizeof(pe));
    /* A lengthless compressed file changed after preview is measured again;
     * different decoded bytes/extent cannot publish under the original hash. */
    uint8_t changed_pe[sizeof(pe)];memcpy(changed_pe,pe,sizeof(pe));changed_pe[sizeof(pe)-1]^=1;
    kwaj(media,"mini.sy_",changed_pe,sizeof(changed_pe),2,0);
    assert(dp_install(other,media,store,reason) && !count(store));
    kwaj(media,"mini.sy_",pe,sizeof(pe)-1,2,0);
    assert(dp_install(other,media,store,reason) && !count(store));
    compressed(media,"mini.sy_",pe,sizeof(pe));
    /* Changed/trailing input cannot publish, and an invalid existing normal
     * spelling cannot silently choose the compressed alternative. */
    path(file,media,"mini.sy_");FILE *append=fopen(file,"ab");assert(append && fputc(0,append)!=EOF && !fclose(append));
    assert(dp_preview(other,media,"synthetic.inf",&device,reason));assert(dp_install(plan,media,store,reason));assert(!count(store));
    compressed(media,"mini.sy_",pe,sizeof(pe));put(media,"mini.sys","invalid",7);
    assert(dp_preview(other,media,"synthetic.inf",&device,reason));path(file,media,"mini.sys");assert(!unlink(file));
    /* A PE header beyond the first chunk remains discoverable. */
    uint8_t large_pe[2300]={0};memcpy(large_pe,pe,64);large_pe[60]=0;large_pe[61]=8;
    memcpy(large_pe+2048,pe+64,94);compressed(media,"mini.sy_",large_pe,sizeof(large_pe));
    assert(!dp_preview(other,media,"synthetic.inf",&device,reason));
    path(file,media,"mini.sys");assert(!symlink("mini.sy_",file));
    assert(dp_preview(other,media,"synthetic.inf",&device,reason));assert(!unlink(file));
    insert_disk_cases(other,argv[1],store,pe,sizeof(pe));
    free(plan); free(other);
    printf("PASS driver packs: exact ID/OS/service selection, Includes/Needs, typed defaults, hostile paths, %u rollback points, 100 install/remove cycles, hash and registry checks, UTF-16, stable descriptors\n",failures);
    fflush(stdout);
    return 0;
}
