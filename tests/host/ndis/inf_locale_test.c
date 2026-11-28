/* Authored NT INF locales and captured transaction selection. No vendor code.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include "apps/control/driver_pack.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static const char header[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nProvider=%vendor%\nDriverVer=1,1\n"
    "[Manufacturer]\nModel=Models,NTx86\n[Models.NTx86]\n%label%=Card,PCI\\VEN_1234&DEV_5678\n"
    "[Card.NTx86]\nCopyFiles=@mini.sys\nInclude=shared.inf\nNeeds=Shared\nAddReg=Values\n"
    "[Card.NTx86.Services]\nAddService=Model,2,Service\n[Service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n"
    "[Values]\nHKR,,Text,0,%data%\nHKR,,Missing,0,%missing%\n";
static const char shared[]=
    "[Shared]\nAddReg=Values\n[Values]\nHKR,,Included,0,%data%\n"
    "[Strings]\ndata=independent-neutral\n[Strings.0010]\ndata=independent-Italian\n";
static char input[8192];static uint8_t wide[16384];static const uint8_t *source;static size_t source_bytes;
static const struct ndp_device device={.vendor=0x1234,.device=0x5678};
static unsigned checks;
static int fetch(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{
    (void)ctx;const uint8_t *data;
    if(!strcmp(name,"model.inf")) { data=source;*bytes=source_bytes; }
    else if(!strcmp(name,"shared.inf")) { data=(const uint8_t *)shared;*bytes=sizeof(shared)-1; }
    else return -ENOENT;
    *out=malloc(*bytes);if(!*out) return -ENOMEM;memcpy(*out,data,*bytes);return 0;
}
static void text(const char *sections,int utf16)
{
    assert(snprintf(input,sizeof(input),"%s%s",header,sections)<(int)sizeof(input));
    source=(const uint8_t *)input;source_bytes=strlen(input);
    if(utf16) {
        size_t at=0;wide[at++]=255;wide[at++]=254;
        for(size_t i=0;i<source_bytes;i++) {
            /* # authors one non-ACP character, in an otherwise ASCII INF. */
            uint16_t c=input[i]=='#'?0x4e00:(unsigned char)input[i];
            assert(at+2<=sizeof(wide));wide[at++]=(uint8_t)c;wide[at++]=(uint8_t)(c>>8);
        }
        source=wide;source_bytes=at;
    }
}
static const struct ndp_parameter *param(const struct dp_plan *p,const char *name)
{
    for(unsigned i=0;i<p->manifest.parameter_count;i++) {
        const struct ndp_parameter *v=ndp_parameter_at(&p->manifest,i);
        if(!strcmp(v->name,name)) return v;
    }
    assert(0);return NULL;
}
static void selected(struct dp_plan *p,uint32_t language,const char *label,const char *data)
{
    char reason[160];int e=dp_parse_language(p,"model.inf",&device,2,language,fetch,NULL,reason);
    if(e) fprintf(stderr,"locale=%x: %s\n",language,reason);
    assert(!e && p->manifest.language==language);
    assert(!strcmp(p->manifest.name,label) && !strcmp((const char *)param(p,"Text")->data,data));
    assert(!strcmp((const char *)param(p,"Missing")->data,"%missing%"));
    assert(!strcmp((const char *)param(p,"Included")->data,language==0x410?"independent-Italian":"independent-neutral"));
    checks++;
}
static int reader(void *ctx,const char *name,uint32_t at,void *out,size_t capacity,size_t *got)
{
    const struct ndp_manifest *m=ctx;const uint8_t *data;size_t bytes;
    *got=0;
    if(!strcmp(name,"model.inf")) { data=source;bytes=source_bytes; }
    else if(!strcmp(name,"shared.inf")) { data=(const uint8_t *)shared;bytes=sizeof(shared)-1; }
    else if(!strcmp(name,"mini.sys")) { data=(const uint8_t *)"MZ!";bytes=3; }
    else if(!strcmp(name,"registry.ndp")) {
        bytes=m->parameter_count*sizeof(struct ndp_parameter);
        if(at<bytes) { *got=bytes-at;if(*got>capacity) *got=capacity;return ndp_registry_copy(m,at,out,*got)?0:-EIO; }
        return 0;
    } else return -ENOENT;
    if(at<bytes) { *got=bytes-at;if(*got>capacity) *got=capacity;memcpy(out,data+at,*got); }
    return 0;
}
static void seal(struct dp_plan *p)
{
    for(unsigned i=0;i<p->manifest.file_count;i++) if(!strcmp(p->manifest.files[i].name,"mini.sys")) {
        p->manifest.files[i].bytes=3;sha256("MZ!",3,p->manifest.files[i].hash);
    }
    ndp_seal(&p->manifest);assert(ndp_manifest_valid(&p->manifest));
}
static int fail_read(const char *operation,void *ctx)
{ (void)ctx;return !strcmp(operation,"locale-read"); }
static void put(const char *path,const void *data,size_t bytes)
{ FILE *f=fopen(path,"wb");assert(f && fwrite(data,1,bytes,f)==bytes && !fclose(f)); }
static void machine(const char *root)
{
    char path[256],link[256];assert(snprintf(path,sizeof(path),"%s/desktop.cfg",root)<(int)sizeof(path));
    assert(snprintf(link,sizeof(link),"%s/link.cfg",root)<(int)sizeof(link));
    uint32_t language=0;
    assert(!dp_machine_language(path,&language) && language==0x409);
    static const char it[]="ui_language=en\nregional_locale=it_IT\n";
    put(path,it,sizeof(it)-1);assert(!dp_machine_language(path,&language) && language==0x410);
    static const char en[]="ui_language=it\n regional_locale = en_US.UTF-8 \r\n";
    put(path,en,sizeof(en)-1);assert(!dp_machine_language(path,&language) && language==0x409);
    static const char last[]="regional_locale=it_IT";
    put(path,last,sizeof(last)-1);assert(!dp_machine_language(path,&language) && language==0x410);
    char crossing[900];memset(crossing,'x',sizeof(crossing));crossing[500]='\n';
    memcpy(crossing+501,it,sizeof(it)-1);put(path,crossing,501+sizeof(it)-1);
    assert(!dp_machine_language(path,&language) && language==0x410);
    assert(!symlink(path,link));language=0xdead;
    assert(dp_machine_language(link,&language)<0 && language==0xdead);assert(!unlink(link));
    dp_test_fault(fail_read,NULL);assert(dp_machine_language(path,&language)==-EIO && language==0xdead);dp_test_fault(NULL,NULL);
    put(path,last,sizeof(last));assert(dp_machine_language(path,&language)==-EILSEQ && language==0xdead);
    char *large=malloc(65537);assert(large);memset(large,'x',65537);put(path,large,65537);free(large);
    assert(dp_machine_language(path,&language)==-EFBIG && language==0xdead);
    assert(!unlink(path) && !mkdir(path,0700));assert(dp_machine_language(path,&language)<0 && language==0xdead);assert(!rmdir(path));
    assert(dp_machine_language("relative.cfg",&language)==-EINVAL && language==0xdead);
    checks+=12;
}
int main(int argc,char **argv)
{
    assert(argc==2);struct dp_plan *p=malloc(sizeof(*p));assert(p);char reason[160];
    static const char sections[]=
        "[Strings.0407]\nvendor=#\nlabel=#\ndata=#\nmissing=wrong-language\n"
        "[Strings.0809]\nvendor=family\nlabel=family\ndata=family\n"
        "[Strings.0009]\nvendor=neutral-language\nlabel=neutral-language\ndata=neutral-language\n"
        "[STRINGS.0409]\nvendor=exact\nlabel=exact\ndata=exact\n"
        "[Strings.0410]\nvendor=Italian\nlabel=Italian\ndata=Italian\n"
        "[Strings]\nvendor=default\nlabel=default\ndata=default\nmissing=wrong-fallback\n";
    for(int wide_form=0;wide_form<2;wide_form++) {
        text(sections,wide_form);selected(p,0x409,"exact","exact");selected(p,0x410,"Italian","Italian");
        assert(!strcmp(p->manifest.provider,"Italian"));
        seal(p);assert(!dp_verify_staged(&p->manifest,reader,&p->manifest,reason));
        p->manifest.language=0x409;ndp_seal(&p->manifest);
        assert(dp_verify_staged(&p->manifest,reader,&p->manifest,reason)); /* resealed wrong locale */
        text("[Strings.0809]\nvendor=family\nlabel=family\ndata=family\n"
             "[Strings.0009]\nvendor=neutral\nlabel=neutral\ndata=neutral\n[Strings]\nlabel=default\n",wide_form);
        selected(p,0x409,"neutral","neutral");
        text("[Strings.0C09]\nvendor=first-family\nlabel=first-family\ndata=first-family\n"
             "[Strings.0809]\nvendor=second-family\nlabel=second-family\ndata=second-family\n",wide_form);
        selected(p,0x409,"first-family","first-family");
        text("[Strings.0407]\nvendor=#\nlabel=#\ndata=#\n"
             "[Strings.04090]\nlabel=invalid\n[Strings.0x0409]\nlabel=invalid\n"
             "[Strings.040g]\nlabel=invalid\n[Strings]\nvendor=default\nlabel=default\ndata=default\n",wide_form);
        selected(p,0x409,"default","default");
        text("[Strings.0409]\n[Strings]\nvendor=#\nlabel=#\ndata=#\n",wide_form);
        selected(p,0x409,"%label%","%data%"); /* empty exact section selects no fallback */
        text("[Strings.0407]\nvendor=#\nlabel=#\ndata=#\n",wide_form);
        selected(p,0x409,"%label%","%data%"); /* unrelated language never chosen */
    }
    text("[Strings]\nvendor=default\nlabel=default\ndata=default\n"
         "[Strings.0409]\nvendor=#\nlabel=#\ndata=#\n",1);
    assert(dp_parse(p,"model.inf",&device,2,fetch,NULL,reason) && strstr(reason,"lossless"));
    /* Historical inventories use their exact previous neutral-first policy. */
    text("[Strings]\nvendor=default\nlabel=default\ndata=default\n"
         "[Strings.0409]\nvendor=localized\nlabel=localized\ndata=localized\n",0);
    for(unsigned version=1;version<=3;version++) {
        selected(p,0x410,"default","default");
        /* This fixture's included INF formerly used its neutral value too. */
        struct ndp_parameter *included=(struct ndp_parameter *)param(p,"Included");
        memset(included->data,0,sizeof(included->data));strcpy((char *)included->data,"independent-neutral");included->bytes=20;
        p->manifest.version=version;p->manifest.size=version==1?NDP_V1_BYTES:version==2?NDP_V2_BYTES:NDP_V3_BYTES;
        p->manifest.language=0;
        memset((uint8_t *)&p->manifest+NDP_V4_BYTES,0,sizeof(p->manifest)-NDP_V4_BYTES); /* v5 file effects postdate them */
        seal(p);
        assert(!dp_verify_staged(&p->manifest,reader,&p->manifest,reason));
    }
    assert(dp_parse_language(p,"model.inf",&device,2,0,fetch,NULL,reason)==-EINVAL);
    assert(dp_parse_language(p,"model.inf",&device,2,0x407,fetch,NULL,reason)==-EINVAL);
    machine(argv[1]);free(p);
    printf("PASS INF locales: %u selections/settings checks, per-INF exact/neutral/family/default, no per-token fallback, unused Unicode, captured staged selection and v1/v2/v3 compatibility\n",checks);
    return 0;
}
