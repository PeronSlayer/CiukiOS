/* fx-ndis round 13: DDInstall.CoInstallers selection (NDP v7 helper
 * records), the broker capture record's application and the staged
 * comparison with and without a capture. Authored INFs only.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "apps/control/driver_pack.h"
#include "ndp_views.h"
#include "sdk/private/ndis_capture.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char header[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nProvider=Model\nDriverVer=1,1\n"
    "[Manufacturer]\nModel=Models,NTx86\n[Models.NTx86]\nModel=Card,PCI\\VEN_1234&DEV_5678\n"
    "[Card.NTx86]\nCopyFiles=@mini.sys\nAddReg=Values\n"
    "[Values]\nHKR,,Speed,0,auto\nHKR,,Shared,0,install\n"
    "[Card.NTx86.Services]\nAddService=Model,2,Service\n"
    "[Service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n";
static char input[16384];static unsigned checks;
static int fetch(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{
    (void)ctx;if(strcmp(name,"model.inf")) return -ENOENT;
    *bytes=strlen(input);*out=malloc(*bytes);assert(*out);memcpy(*out,input,*bytes);return 0;
}
/* section: the [Card.NTx86.CoInstallers] body; rest: its AddReg/CopyFiles
 * sections and DestinationDirs. */
static int parse(struct dp_plan *p,const char *section,const char *rest,char reason[160])
{
    const struct ndp_device d={.vendor=0x1234,.device=0x5678};
    assert(snprintf(input,sizeof(input),"%s[Card.NTx86.CoInstallers]\n%s%s",header,section,rest)<(int)sizeof(input));checks++;
    return dp_parse(p,"model.inf",&d,2,fetch,NULL,reason);
}
static const char standard_rest[]=
    "[CoAdd]\nHKR,,CoInstallers32,0x00010000,\"coinst.dll,CoEntry\",\"second.dll\"\nHKR,,Shared,0,coinstallers\nHKR,,CoOnly,0x10001,7\nHKLM,Software\\Vendor,Global,0,x\n"
    "[CoCopy]\ncoinst.dll\nsecond.dll\n"
    "[DestinationDirs]\nCoCopy=11\n";
static const char *file_data(const char *name)
{ return !strcmp(name,"model.inf")?input:!strcmp(name,"mini.sys")?"M":!strcmp(name,"coinst.dll")?"C":"S"; }
static void seal(struct ndp_manifest *m)
{
    for(unsigned i=0;i<m->file_count;i++) {
        const char *data=file_data(m->files[i].name);
        m->files[i].bytes=(uint32_t)strlen(data);sha256(data,strlen(data),m->files[i].hash);
    }
    ndp_seal(m);assert(ndp_manifest_valid(m));
}
static int staged_read(void *ctx,const char *name,uint32_t off,void *out,size_t cap,size_t *got)
{
    const struct ndp_manifest *m=ctx;const void *data;size_t bytes;*got=0;
    if(!strcmp(name,"registry.ndp")) {
        bytes=ndp_registry_bytes(m);
        if(off<bytes) { *got=bytes-off;if(*got>cap) *got=cap;assert(ndp_registry_copy(m,off,out,*got)); }
        return 0;
    }
    int known=0;for(unsigned i=0;i<m->file_count;i++) if(!strcmp(m->files[i].name,name)) known=1;
    if(!known) return -ENOENT;
    data=file_data(name);bytes=strlen(data);
    if(off<bytes) { *got=bytes-off;if(*got>cap) *got=cap;memcpy(out,(const uint8_t *)data+off,*got); }
    return 0;
}
static const struct ndp_value_view *find(const struct ndp_manifest *m,const char *key,const char *name)
{
    for(unsigned i=0;i<m->parameter_count;i++) {
        const struct ndp_value_view *v=ndp_value_ref(m,i);
        if(v->type!=NDP_PRIVATE_KEY && !strcmp(v->key,key) && !strcmp(v->name,name)) return v;
    }
    return NULL;
}
static int file_index(const struct ndp_manifest *m,const char *name)
{ for(unsigned i=0;i<m->file_count;i++) if(!strcmp(m->files[i].name,name)) return (int)i;return -1; }
static void selection(struct dp_plan *p)
{
    char reason[160];
    assert(!parse(p,"AddReg=CoAdd\nCopyFiles=CoCopy\n",standard_rest,reason));
    struct ndp_manifest *m=&p->manifest;
    assert(m->version==NDP_VERSION && m->size>sizeof(*m) && m->helper_count==2);
    /* Round 14: both come from the CoInstallers section and stay in the
     * driver key for every later request. */
    assert(ndp_helper_phases(m,0)==(NDP_HELPER_REGISTERED|NDP_HELPER_INSTALLED) &&
           ndp_helper_phases(m,1)==(NDP_HELPER_REGISTERED|NDP_HELPER_INSTALLED));
    int a=file_index(m,"coinst.dll"),b=file_index(m,"second.dll");assert(a>=0 && b>=0);
    assert(m->helpers[0].file==(uint32_t)a && !strcmp(m->helpers[0].entry,"CoEntry"));
    assert(m->helpers[1].file==(uint32_t)b && !strcmp(m->helpers[1].entry,NDP_HELPER_ENTRY_DEFAULT));
    assert(m->destinations[a].dirid==11 && m->destinations[b].dirid==11);
    assert(m->effect_count==1 && !strcmp(ndp_effect_ref(m,0)->section,"CoAdd")); /* global AddReg: an ordinary declared effect */
    /* SetupAPI order: the CoInstallers section's HKR values first, then the
     * install section's AddReg overrides a shared value. */
    const struct ndp_value_view *shared=find(m,"adapter/","Shared"),*only=find(m,"adapter/","CoOnly");
    assert(shared && !strcmp((const char *)shared->data,"install") && only && only->type==NDP_DWORD);
    assert(!find(m,"adapter/","CoInstallers32")); /* a helper record, never a private value */
    seal(m);checks++;
    /* Append (FLG_ADDREG_APPEND) adds a missing entry only; plain sets
     * replace the list. */
    assert(!parse(p,"AddReg=CoAdd\nCopyFiles=CoCopy\n",
                  "[CoAdd]\nHKR,,CoInstallers32,0x00010000,\"coinst.dll,CoEntry\"\n"
                  "HKR,,CoInstallers32,0x00010008,\"coinst.dll,CoEntry\",\"second.dll,Other\"\n"
                  "[CoCopy]\ncoinst.dll\nsecond.dll\n[DestinationDirs]\nCoCopy=11\n",reason));
    assert(p->manifest.helper_count==2 && !strcmp(p->manifest.helpers[1].entry,"Other"));
    assert(!parse(p,"AddReg=CoAdd\nCopyFiles=CoCopy\n",
                  "[CoAdd]\nHKR,,CoInstallers32,0x00010000,\"coinst.dll,CoEntry\"\n"
                  "HKR,,CoInstallers32,0x00010000,\"second.dll\"\n"
                  "[CoCopy]\ncoinst.dll\nsecond.dll\n[DestinationDirs]\nCoCopy=11\n",reason));
    assert(p->manifest.helper_count==1 && p->manifest.helpers[0].file==(uint32_t)file_index(&p->manifest,"second.dll"));
    /* No CoInstallers section: v7 with no helpers, unchanged behaviour. */
    const struct ndp_device d={.vendor=0x1234,.device=0x5678};
    assert(snprintf(input,sizeof(input),"%s",header)<(int)sizeof(input));
    assert(!dp_parse(p,"model.inf",&d,2,fetch,NULL,reason) && !p->manifest.helper_count);checks++;
    /* Refusals, each with its reason. */
    static const struct { const char *section, *rest, *why; } bad[]={
        {"AddReg=CoAdd\nCopyFiles=CoCopy\n","[CoAdd]\nHKR,,CoInstallers32,0,\"coinst.dll\"\n[CoCopy]\ncoinst.dll\n[DestinationDirs]\nCoCopy=11\n","multi-string"},
        {"AddReg=CoAdd\n","[CoAdd]\nHKR,,CoInstallers32,0x00010000,\"coinst.dll\"\n","system directory"},
        {"AddReg=CoAdd\nCopyFiles=CoCopy\n","[CoAdd]\nHKR,,CoInstallers32,0x00010000,\"coinst.dll\"\n[CoCopy]\ncoinst.dll\n[DestinationDirs]\nCoCopy=12\n","system directory"},
        {"AddReg=CoAdd\nCopyFiles=CoCopy\n","[CoAdd]\nHKR,,CoInstallers32,0x00010000,\"coinst.dll,\"\n[CoCopy]\ncoinst.dll\n[DestinationDirs]\nCoCopy=11\n","Malformed co-installer"},
        {"AddReg=CoAdd\nCopyFiles=CoCopy\n","[CoAdd]\nHKR,,CoInstallers32,0x00010000,\"coinst.dll,Bad Entry\"\n[CoCopy]\ncoinst.dll\n[DestinationDirs]\nCoCopy=11\n","Malformed co-installer"},
        {"AddReg=CoAdd\nCopyFiles=CoCopy\n","[CoAdd]\nHKR,,CoInstallers32,0x00010000,\"mini.sys\"\n[CoCopy]\ncoinst.dll\n[DestinationDirs]\nCoCopy=11\n","system directory"},
        {"AddReg=CoAdd\nCopyFiles=CoCopy\nRegisterDlls=Reg\n","[CoAdd]\nHKR,,X,0,y\n[CoCopy]\ncoinst.dll\n[DestinationDirs]\nCoCopy=11\n","Unsupported install directive"},
    };
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
        assert(parse(p,bad[i].section,bad[i].rest,reason));
        if(!strstr(reason,bad[i].why)) { fprintf(stderr,"case %u: %s\n",i,reason);assert(0); }
    }
    /* Nine distinct entries exceed the eight helper records. */
    char many[2048]="[CoAdd]\nHKR,,CoInstallers32,0x00010000";
    for(unsigned i=0;i<9;i++) { char e[32];snprintf(e,sizeof(e),",\"coinst.dll,E%u\"",i);strcat(many,e); }
    strcat(many,"\n[CoCopy]\ncoinst.dll\n[DestinationDirs]\nCoCopy=11\n");
    assert(parse(p,"AddReg=CoAdd\nCopyFiles=CoCopy\n",many,reason) && strstr(reason,"Too many"));checks++;
    /* fx-ndis round 14 (lead decision 8): HKR,,CoInstallers32 written by
     * the install section's own AddReg (Intel w39n51.inf) registers its
     * co-installers as SetupAPI reads the driver key: from the request after
     * DIF_INSTALLDEVICE on. The DLL must still be copied to DIRID 11. */
    const char *install_reg="[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nProvider=Model\nDriverVer=1,1\n"
        "[Manufacturer]\nModel=Models,NTx86\n[Models.NTx86]\nModel=Card,PCI\\VEN_1234&DEV_5678\n"
        "[Card.NTx86]\nCopyFiles=@mini.sys\nAddReg=Values\n[Values]\nHKR,,CoInstallers32,0x00010000,\"x.dll\"\n"
        "[Card.NTx86.Services]\nAddService=Model,2,Service\n[Service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n";
    assert(snprintf(input,sizeof(input),"%s",install_reg)<(int)sizeof(input));
    assert(dp_parse(p,"model.inf",&d,2,fetch,NULL,reason) && strstr(reason,"system directory"));checks++;
    const char *install_copy="[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nProvider=Model\nDriverVer=1,1\n"
        "[Manufacturer]\nModel=Models,NTx86\n[Models.NTx86]\nModel=Card,PCI\\VEN_1234&DEV_5678\n"
        "[Card.NTx86]\nCopyFiles=@mini.sys,Co\nAddReg=Values\n[Values]\nHKR,,CoInstallers32,0x00010000,\"x.dll,XEntry\"\n"
        "[Co]\nx.dll\n[DestinationDirs]\nCo=11\n"
        "[Card.NTx86.Services]\nAddService=Model,2,Service\n[Service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n";
    assert(snprintf(input,sizeof(input),"%s",install_copy)<(int)sizeof(input));
    assert(!dp_parse(p,"model.inf",&d,2,fetch,NULL,reason));
    assert(p->manifest.helper_count==1 && !strcmp(p->manifest.helpers[0].entry,"XEntry") &&
           ndp_helper_phases(&p->manifest,0)==NDP_HELPER_INSTALLED && !find(&p->manifest,"adapter/","CoInstallers32"));
    /* Both: the install section's plain line replaces the registered list
     * for the later requests; an appending line adds to it. */
    assert(!parse(p,"AddReg=CoAdd\nCopyFiles=CoCopy\n",
                  "[CoAdd]\nHKR,,CoInstallers32,0x00010000,\"coinst.dll,CoEntry\"\n"
                  "[CoCopy]\ncoinst.dll\nsecond.dll\n[DestinationDirs]\nCoCopy=11\n"
                  "[Values]\nHKR,,CoInstallers32,0x00010000,\"second.dll\"\n",reason));
    assert(p->manifest.helper_count==2 && ndp_helper_phases(&p->manifest,0)==NDP_HELPER_REGISTERED &&
           ndp_helper_phases(&p->manifest,1)==NDP_HELPER_INSTALLED);
    assert(!parse(p,"AddReg=CoAdd\nCopyFiles=CoCopy\n",
                  "[CoAdd]\nHKR,,CoInstallers32,0x00010000,\"coinst.dll,CoEntry\"\n"
                  "[CoCopy]\ncoinst.dll\nsecond.dll\n[DestinationDirs]\nCoCopy=11\n"
                  "[Values]\nHKR,,CoInstallers32,0x00010008,\"second.dll\"\n",reason));
    assert(p->manifest.helper_count==2 && ndp_helper_phases(&p->manifest,0)==(NDP_HELPER_REGISTERED|NDP_HELPER_INSTALLED) &&
           ndp_helper_phases(&p->manifest,1)==NDP_HELPER_INSTALLED);checks+=3;
}
static void validation(struct dp_plan *p)
{
    char reason[160];
    assert(!parse(p,"AddReg=CoAdd\nCopyFiles=CoCopy\n",standard_rest,reason));
    struct ndp_manifest *m=&p->manifest;seal(m);
    struct ndp_manifest *copy=calloc(1,NDP_MANIFEST_MAX);assert(copy);
#define COPY() memcpy(copy,m,m->size)
    COPY();copy->helpers[0].file=copy->file_count;ndp_seal(copy);assert(!ndp_manifest_valid(copy));
    COPY();copy->helpers[0].file=copy->binary;ndp_seal(copy);assert(!ndp_manifest_valid(copy));
    COPY();copy->destinations[copy->helpers[0].file].dirid=12;ndp_seal(copy);assert(!ndp_manifest_valid(copy));
    COPY();strcpy(copy->helpers[0].entry,"a b");ndp_seal(copy);assert(!ndp_manifest_valid(copy));
    COPY();copy->helpers[2].file=1;ndp_seal(copy);assert(!ndp_manifest_valid(copy));       /* unused entry */
    COPY();copy->helpers[1]=copy->helpers[0];ndp_seal(copy);assert(!ndp_manifest_valid(copy));/* duplicate */
    COPY();copy->helper_count=NDP_HELPERS+1;ndp_seal(copy);assert(!ndp_manifest_valid(copy));
    COPY();memset(copy->helpers,0,sizeof(copy->helpers));copy->helper_count=0;copy->capture_seal[0]=1;
    ndp_seal(copy);assert(!ndp_manifest_valid(copy));                                           /* capture without helpers */
    /* A helper package never takes the package-local SYSTEM route. */
    assert(!ndp_manifest_local_only(m));
    /* The exact v6 file remains readable (converted); a converted v6 record
     * has no v7 fields. */
    {
        struct ndp_manifest *v6=ndp_test_legacy(m,6);
        assert(v6 && v6->origin.version==6 && !v6->helper_count && ndp_manifest_valid(v6));
        v6->helper_count=1;v6->helpers[0]=m->helpers[0];v6->tail.helper_phases=NDP_HELPER_REGISTERED;ndp_seal(v6);
        assert(!ndp_manifest_valid(v6));free(v6);
    }
    assert(ndp_file_bytes(6,NDP_V6_BYTES)==NDP_V6_BYTES && ndp_manifest_bytes(NDP_VERSION,m->size)==m->size && !ndp_manifest_bytes(9,m->size) &&
           !ndp_file_bytes(7,NDP_V6_BYTES) && !ndp_manifest_bytes(6,NDP_V6_BYTES) && !ndp_manifest_bytes(7,NDP_V7_BYTES));
    assert(ndp_helper_entry("CoDeviceInstall") && ndp_helper_entry("_Entry@16") && !ndp_helper_entry("") &&
           !ndp_helper_entry("a,b") && !ndp_helper_entry("a b") && !ndp_helper_entry("\"x\""));
    /* v8: helper phase bits only for counted helpers, never zero. */
    COPY();copy->tail.helper_phases|=1u<<(2*copy->helper_count);ndp_seal(copy);assert(!ndp_manifest_valid(copy));
    COPY();copy->tail.helper_phases&=~3u;ndp_seal(copy);assert(!ndp_manifest_valid(copy));
#undef COPY
    free(copy);checks+=14;
}
/* fx-ndis round 15 (capture v2): records built as the broker builds them,
 * mutated through their layout. */
static struct ndp_effect *cap_effects(struct ndp_capture *c) { return (struct ndp_effect *)(c+1); }
static struct ndc_private *cap_privates(struct ndp_capture *c)
{ struct ndc_layout l;assert(ndc_layout(c,&l));return (struct ndc_private *)l.privates; }
static uint8_t *cap_private_data(struct ndp_capture *c,unsigned i)
{ struct ndc_layout l;assert(ndc_layout(c,&l));return (uint8_t *)l.private_pool+l.privates[i].value.offset; }
static struct ndp_capture *cap_dup(const struct ndp_capture *c)
{ struct ndp_capture *d=malloc(c->size);assert(d);memcpy(d,c,c->size);return d; }
static struct ndp_capture *capture_with(const struct ndp_manifest *base,unsigned effects)
{
    struct dp_capture_builder x;memset(&x,0,sizeof(x));
    const uint8_t three[4]={3},one[4]={1};
    assert(!dp_capture_add_private(&x,NDC_SET,"adapter/","Speed",NDP_STRING,(const uint8_t *)"1000",5));
    assert(!dp_capture_add_private(&x,NDC_SET,"adapter/Teaming","Mode",NDP_DWORD,three,4));
    assert(!dp_capture_add_private(&x,NDC_DELETE,"adapter/","CoOnly",0,NULL,0));
    assert(!dp_capture_add_private(&x,NDC_KEY,"adapter/Empty","",NDP_PRIVATE_KEY,NULL,0));
    assert(!dp_capture_add_private(&x,NDC_SET,"device/","FriendlyName",NDP_STRING,(const uint8_t *)"Card1",6));
    for(unsigned i=0;i<effects;i++) {
        struct ndp_effect_view v={.root=i==1?NDP_HKCU:NDP_HKLM,.operation=NDP_REG_SET,.line=i+1,.inf=base->inf,.section=NDC_SECTION,
                                  .value={.key="Software\\Vendor\\Card",.name="Installed",.type=NDP_DWORD,.bytes=4,.data=one}};
        assert(!dp_capture_add_effect(&x,&v));
    }
    const struct ndc_dif dif={0x02,0,2,1};struct ndp_capture *c=NULL;
    assert(!dp_capture_finish(&x,base->seal,0,&dif,1,&c) && c);
    dp_capture_builder_free(&x);return c;
}
static struct ndp_capture *capture_for(const struct ndp_manifest *base) { return capture_with(base,2); }
static void apply_and_compare(struct dp_plan *p)
{
    char reason[160];
    assert(!parse(p,"AddReg=CoAdd\nCopyFiles=CoCopy\n",standard_rest,reason));
    struct ndp_manifest *base=&p->manifest;seal(base);
    struct ndp_capture *c=capture_for(base);
    struct ndp_manifest *m=calloc(1,NDP_MANIFEST_MAX),*bad=calloc(1,NDP_MANIFEST_MAX);assert(m && bad);
    assert(!dp_capture_apply(m,NDP_MANIFEST_MAX,base,c,reason) && ndp_manifest_valid(m));
    assert(!memcmp(m->capture_seal,dp_capture_seal_of(c),32) && m->effect_count==base->effect_count+2);
    assert(m->version==NDP_VERSION && !strcmp(ndp_effect_ref(m,base->effect_count)->section,NDC_SECTION));
    const struct ndp_value_view *speed=find(m,"adapter/","Speed");
    assert(speed && !strcmp((const char *)speed->data,"1000") && find(m,"adapter/Teaming","Mode") &&
           !find(m,"adapter/","CoOnly") && find(m,"device/","FriendlyName"));
    unsigned keys=0;for(unsigned i=0;i<m->parameter_count;i++) if(ndp_value_ref(m,i)->type==NDP_PRIVATE_KEY &&
                                                                  !strcmp(ndp_value_ref(m,i)->key,"adapter/Empty")) keys++;
    assert(keys==1);
    /* Staged comparison: the INF-only form without a capture, the captured
     * form only with exactly its capture. */
    assert(!dp_verify_staged(base,staged_read,base,reason));
    assert(!dp_verify_staged_capture(m,staged_read,m,c,reason));
    assert(dp_verify_staged(m,staged_read,m,reason)==-EILSEQ);
    assert(dp_verify_staged_capture(base,staged_read,base,c,reason)==-EILSEQ);
    struct ndp_capture *other=capture_for(base);cap_private_data(other,0)[0]='9';dp_capture_seal(other);
    assert(dp_verify_staged_capture(m,staged_read,m,other,reason)==-EILSEQ);
    /* A captured manifest edited and resealed does not match its capture. */
    memcpy(bad,m,m->size);
    for(unsigned i=0;i<bad->parameter_count;i++) if(ndp_value_ref(bad,i)->type==NDP_STRING && ndp_value_ref(bad,i)->bytes>1) { ndp_test_value_data(bad,i)[0]^=1;break; }
    ndp_seal(bad);
    if(ndp_manifest_valid(bad)) assert(dp_verify_staged_capture(bad,staged_read,bad,c,reason)==-EILSEQ);
    /* Refusals: another base, a broken seal, a capture on a captured
     * manifest, malformed records, an overflowing effect list. */
    assert(dp_capture_apply(bad,NDP_MANIFEST_MAX,m,c,reason)==-EILSEQ);
    struct ndp_capture *t=NULL;
    free(t);t=cap_dup(c);((uint8_t *)t)[t->size-32]^=1;assert(dp_capture_apply(bad,NDP_MANIFEST_MAX,base,t,reason)==-EILSEQ);
    free(t);t=cap_dup(c);t->base_seal[0]^=1;dp_capture_seal(t);assert(dp_capture_apply(bad,NDP_MANIFEST_MAX,base,t,reason)==-EILSEQ);
    free(t);t=cap_dup(c);cap_effects(t)[1].line=7;dp_capture_seal(t);assert(dp_capture_apply(bad,NDP_MANIFEST_MAX,base,t,reason)==-EILSEQ);
    free(t);t=cap_dup(c);strcpy(cap_effects(t)[0].section,"Other");dp_capture_seal(t);assert(dp_capture_apply(bad,NDP_MANIFEST_MAX,base,t,reason)==-EILSEQ);
    free(t);t=cap_dup(c);cap_privates(t)[0].op=9;dp_capture_seal(t);assert(dp_capture_apply(bad,NDP_MANIFEST_MAX,base,t,reason)==-EILSEQ);
    free(t);t=cap_dup(c);cap_privates(t)[0].value.bytes=4;dp_capture_seal(t);assert(dp_capture_apply(bad,NDP_MANIFEST_MAX,base,t,reason)==-EILSEQ);
    free(t);t=capture_with(base,NDP_EFFECTS);
    /* fx-ndis round 14 (NDP v8): effects are counted dynamically, so a full
     * capture record appends to the INF's own effects. */
    assert(!dp_capture_apply(bad,NDP_MANIFEST_MAX,base,t,reason) && bad->effect_count==base->effect_count+NDP_EFFECTS);
    assert(dp_capture_apply(bad,base->size,base,t,reason)==-E2BIG && strstr(reason,"more registry values"));
    /* fx-ndis round 15 (lead decision 4, capture v2): no 96-change or
     * 256-byte bound: 300 global changes, a 3,000-byte global binary value
     * and a 4,000-byte private string are recorded and applied exactly. */
    {
        struct dp_capture_builder x;memset(&x,0,sizeof(x));
        static uint8_t big[4000],blob[3000];
        memset(big,'a',sizeof(big)-1);big[sizeof(big)-1]=0;for(unsigned i=0;i<sizeof(blob);i++) blob[i]=(uint8_t)(i*7);
        assert(!dp_capture_add_private(&x,NDC_SET,"adapter/","Long",NDP_STRING,big,sizeof(big)));
        for(unsigned i=0;i<300;i++) {
            char name[16];snprintf(name,sizeof(name),"V%u",i);
            struct ndp_effect_view v={.root=NDP_HKLM,.operation=NDP_REG_SET,.line=i+1,.inf=base->inf,.section=NDC_SECTION,
                                      .value={.key="Software\\Vendor\\Card",.name=name,.type=NDP_BINARY,
                                              .bytes=i==299?(uint32_t)sizeof(blob):4u,.data=blob}};
            assert(!dp_capture_add_effect(&x,&v));
        }
        struct ndp_capture *large=NULL;
        assert(!dp_capture_finish(&x,base->seal,0,NULL,0,&large) && large && large->effect_count==300 && large->private_count==1);
        dp_capture_builder_free(&x);
        assert(!dp_capture_apply(bad,NDP_MANIFEST_MAX,base,large,reason) && bad->effect_count==base->effect_count+300);
        struct ndp_effect_view last;
        assert(ndp_effect_at(bad,bad->effect_count-1,&last) && last.value.bytes==sizeof(blob) &&
               !memcmp(last.value.data,blob,sizeof(blob)) && last.line==300);
        const struct ndp_value_view *longv=find(bad,"adapter/","Long");
        assert(longv && longv->bytes==sizeof(big) && !memcmp(longv->data,big,sizeof(big)));
        free(large);checks+=4;
    }
    free(t);{ struct dp_capture_builder x;memset(&x,0,sizeof(x));assert(!dp_capture_finish(&x,base->seal,0,NULL,0,&t));dp_capture_builder_free(&x); }
    assert(!dp_capture_apply(bad,NDP_MANIFEST_MAX,base,t,reason) && bad->parameter_count==base->parameter_count && bad->effect_count==base->effect_count);
    /* A capture may only apply to a v7 package with helpers. */
    struct ndp_manifest *plain=calloc(1,NDP_MANIFEST_MAX);assert(plain);
    memcpy(plain,base,base->size);memset(plain->helpers,0,sizeof(plain->helpers));plain->helper_count=0;
    plain->tail.helper_phases=0;ndp_seal(plain);assert(ndp_manifest_valid(plain));
    free(t);t=cap_dup(c);memcpy(t->base_seal,plain->seal,32);dp_capture_seal(t);assert(dp_capture_apply(bad,NDP_MANIFEST_MAX,plain,t,reason)==-EILSEQ);
    free(plain);free(t);free(other);free(c);free(bad);free(m);checks+=20;
}
int main(void)
{
    struct dp_plan *p=malloc(sizeof(*p));assert(p);
    selection(p);validation(p);apply_and_compare(p);
    free(p);
    printf("PASS fx-ndis round 13 co-installer selection, v7 records and capture application checks=%u\n",checks);
    return 0;
}
