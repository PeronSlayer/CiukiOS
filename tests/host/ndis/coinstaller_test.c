/* fx-ndis round 13: DDInstall.CoInstallers selection (NDP v7 helper
 * records), the broker capture record's application and the staged
 * comparison with and without a capture. Authored INFs only.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "apps/control/driver_pack.h"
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
        bytes=m->parameter_count*sizeof(struct ndp_parameter);
        if(off<bytes) { *got=bytes-off;if(*got>cap) *got=cap;assert(ndp_registry_copy(m,off,out,*got)); }
        return 0;
    }
    int known=0;for(unsigned i=0;i<m->file_count;i++) if(!strcmp(m->files[i].name,name)) known=1;
    if(!known) return -ENOENT;
    data=file_data(name);bytes=strlen(data);
    if(off<bytes) { *got=bytes-off;if(*got>cap) *got=cap;memcpy(out,(const uint8_t *)data+off,*got); }
    return 0;
}
static const struct ndp_parameter *find(const struct ndp_manifest *m,const char *key,const char *name)
{
    for(unsigned i=0;i<m->parameter_count;i++) {
        const struct ndp_parameter *v=ndp_parameter_at(m,i);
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
    assert(m->version==NDP_VERSION && m->size==sizeof(*m) && m->helper_count==2);
    int a=file_index(m,"coinst.dll"),b=file_index(m,"second.dll");assert(a>=0 && b>=0);
    assert(m->helpers[0].file==(uint32_t)a && !strcmp(m->helpers[0].entry,"CoEntry"));
    assert(m->helpers[1].file==(uint32_t)b && !strcmp(m->helpers[1].entry,NDP_HELPER_ENTRY_DEFAULT));
    assert(m->destinations[a].dirid==11 && m->destinations[b].dirid==11);
    assert(m->effect_count==1 && !strcmp(m->effects[0].section,"CoAdd")); /* global AddReg: an ordinary declared effect */
    /* SetupAPI order: the CoInstallers section's HKR values first, then the
     * install section's AddReg overrides a shared value. */
    const struct ndp_parameter *shared=find(m,"adapter/","Shared"),*only=find(m,"adapter/","CoOnly");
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
    /* The CoInstallers section is not read for HKR,,CoInstallers32 elsewhere:
     * the install section still refuses it as a helper registration. */
    const char *install_reg="[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nProvider=Model\nDriverVer=1,1\n"
        "[Manufacturer]\nModel=Models,NTx86\n[Models.NTx86]\nModel=Card,PCI\\VEN_1234&DEV_5678\n"
        "[Card.NTx86]\nCopyFiles=@mini.sys\nAddReg=Values\n[Values]\nHKR,,CoInstallers32,0x00010000,\"x.dll\"\n"
        "[Card.NTx86.Services]\nAddService=Model,2,Service\n[Service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n";
    assert(snprintf(input,sizeof(input),"%s",install_reg)<(int)sizeof(input));
    assert(dp_parse(p,"model.inf",&d,2,fetch,NULL,reason) && strstr(reason,"helper registration"));checks++;
}
static void validation(struct dp_plan *p)
{
    char reason[160];
    assert(!parse(p,"AddReg=CoAdd\nCopyFiles=CoCopy\n",standard_rest,reason));
    struct ndp_manifest *m=&p->manifest;seal(m);
    struct ndp_manifest *copy=malloc(sizeof(*copy));assert(copy);
    *copy=*m;copy->helpers[0].file=copy->file_count;ndp_seal(copy);assert(!ndp_manifest_valid(copy));
    *copy=*m;copy->helpers[0].file=copy->binary;ndp_seal(copy);assert(!ndp_manifest_valid(copy));
    *copy=*m;copy->destinations[copy->helpers[0].file].dirid=12;ndp_seal(copy);assert(!ndp_manifest_valid(copy));
    *copy=*m;strcpy(copy->helpers[0].entry,"a b");ndp_seal(copy);assert(!ndp_manifest_valid(copy));
    *copy=*m;copy->helpers[2].file=1;ndp_seal(copy);assert(!ndp_manifest_valid(copy));       /* unused entry */
    *copy=*m;copy->helpers[1]=copy->helpers[0];ndp_seal(copy);assert(!ndp_manifest_valid(copy));/* duplicate */
    *copy=*m;copy->helper_count=NDP_HELPERS+1;ndp_seal(copy);assert(!ndp_manifest_valid(copy));
    *copy=*m;memset(copy->helpers,0,sizeof(copy->helpers));copy->helper_count=0;copy->capture_seal[0]=1;
    ndp_seal(copy);assert(!ndp_manifest_valid(copy));                                           /* capture without helpers */
    /* A helper package never takes the package-local SYSTEM route. */
    assert(!ndp_manifest_local_only(m));
    /* The exact v6 extent remains readable; its v7 fields must be zero. */
    *copy=*m;memset((uint8_t *)copy+NDP_V6_BYTES,0,sizeof(*copy)-NDP_V6_BYTES);copy->version=6;copy->size=NDP_V6_BYTES;
    ndp_seal(copy);assert(ndp_manifest_valid(copy) && ndp_manifest_extent(NDP_V6_BYTES));
    copy->helper_count=1;assert(!ndp_manifest_valid(copy));
    assert(ndp_manifest_bytes(6,NDP_V6_BYTES)==NDP_V6_BYTES && ndp_manifest_bytes(7,sizeof(*m))==sizeof(*m) &&
           !ndp_manifest_bytes(7,NDP_V6_BYTES) && !ndp_manifest_bytes(6,sizeof(*m)));
    assert(ndp_helper_entry("CoDeviceInstall") && ndp_helper_entry("_Entry@16") && !ndp_helper_entry("") &&
           !ndp_helper_entry("a,b") && !ndp_helper_entry("a b") && !ndp_helper_entry("\"x\""));
    free(copy);checks+=12;
}
static struct ndp_capture *capture_for(const struct ndp_manifest *base)
{
    struct ndp_capture *c=calloc(1,sizeof(*c));assert(c);
    memcpy(c->magic,"NDC1",4);c->version=NDC_VERSION;c->size=sizeof(*c);memcpy(c->base_seal,base->seal,32);
    struct ndc_private *v=c->privates;
    v[0]=(struct ndc_private){.op=NDC_SET,.value={.key="adapter/",.name="Speed",.type=NDP_STRING,.bytes=5,.data="1000"}};
    v[1]=(struct ndc_private){.op=NDC_SET,.value={.key="adapter/Teaming",.name="Mode",.type=NDP_DWORD,.bytes=4,.data={3}}};
    v[2]=(struct ndc_private){.op=NDC_DELETE,.value={.key="adapter/",.name="CoOnly"}};
    v[3]=(struct ndc_private){.op=NDC_KEY,.value={.key="adapter/Empty",.type=NDP_PRIVATE_KEY}};
    v[4]=(struct ndc_private){.op=NDC_SET,.value={.key="device/",.name="FriendlyName",.type=NDP_STRING,.bytes=6,.data="Card1"}};
    c->private_count=5;
    struct ndp_reg_effect *e=&c->effects[0];
    e->root=NDP_HKLM;e->operation=NDP_REG_SET;strcpy(e->value.key,"Software\\Vendor\\Card");strcpy(e->value.name,"Installed");
    e->value.type=NDP_DWORD;e->value.bytes=4;e->value.data[0]=1;strcpy(e->inf,base->inf);strcpy(e->section,NDC_SECTION);e->line=1;
    c->effects[1]=*e;c->effects[1].root=NDP_HKCU;c->effects[1].line=2;c->effect_count=2;
    c->dif_count=1;c->dif[0]=(struct ndc_dif){0x02,0,2,1};
    dp_capture_seal(c);return c;
}
static void apply_and_compare(struct dp_plan *p)
{
    char reason[160];
    assert(!parse(p,"AddReg=CoAdd\nCopyFiles=CoCopy\n",standard_rest,reason));
    struct ndp_manifest *base=&p->manifest;seal(base);
    struct ndp_capture *c=capture_for(base);
    struct ndp_manifest *m=malloc(sizeof(*m)),*bad=malloc(sizeof(*bad));assert(m && bad);
    assert(!dp_capture_apply(m,base,c,reason) && ndp_manifest_valid(m));
    assert(!memcmp(m->capture_seal,c->seal,32) && m->effect_count==base->effect_count+2);
    assert(!strcmp(m->effects[base->effect_count].section,NDC_SECTION));
    const struct ndp_parameter *speed=find(m,"adapter/","Speed");
    assert(speed && !strcmp((const char *)speed->data,"1000") && find(m,"adapter/Teaming","Mode") &&
           !find(m,"adapter/","CoOnly") && find(m,"device/","FriendlyName"));
    unsigned keys=0;for(unsigned i=0;i<m->parameter_count;i++) if(ndp_parameter_at(m,i)->type==NDP_PRIVATE_KEY &&
                                                                  !strcmp(ndp_parameter_at(m,i)->key,"adapter/Empty")) keys++;
    assert(keys==1);
    /* Staged comparison: the INF-only form without a capture, the captured
     * form only with exactly its capture. */
    assert(!dp_verify_staged(base,staged_read,base,reason));
    assert(!dp_verify_staged_capture(m,staged_read,m,c,reason));
    assert(dp_verify_staged(m,staged_read,m,reason)==-EILSEQ);
    assert(dp_verify_staged_capture(base,staged_read,base,c,reason)==-EILSEQ);
    struct ndp_capture *other=capture_for(base);other->privates[0].value.data[0]='9';dp_capture_seal(other);
    assert(dp_verify_staged_capture(m,staged_read,m,other,reason)==-EILSEQ);
    /* A captured manifest edited and resealed does not match its capture. */
    *bad=*m;strcpy((char *)ndp_parameter_mut(bad,0)->data,"edited");ndp_seal(bad);
    if(ndp_manifest_valid(bad)) assert(dp_verify_staged_capture(bad,staged_read,bad,c,reason)==-EILSEQ);
    /* Refusals: another base, a broken seal, a capture on a captured
     * manifest, malformed records, an overflowing effect list. */
    assert(dp_capture_apply(bad,m,c,reason)==-EILSEQ);
    struct ndp_capture *t=calloc(1,sizeof(*t));assert(t);
    *t=*c;t->seal[0]^=1;assert(dp_capture_apply(bad,base,t,reason)==-EILSEQ);
    *t=*c;t->base_seal[0]^=1;dp_capture_seal(t);assert(dp_capture_apply(bad,base,t,reason)==-EILSEQ);
    *t=*c;t->effects[1].line=7;dp_capture_seal(t);assert(dp_capture_apply(bad,base,t,reason)==-EILSEQ);
    *t=*c;strcpy(t->effects[0].section,"Other");dp_capture_seal(t);assert(dp_capture_apply(bad,base,t,reason)==-EILSEQ);
    *t=*c;t->privates[0].op=9;dp_capture_seal(t);assert(dp_capture_apply(bad,base,t,reason)==-EILSEQ);
    *t=*c;t->privates[0].value.bytes=4;dp_capture_seal(t);assert(dp_capture_apply(bad,base,t,reason)==-EILSEQ);
    *t=*c;t->effect_count=NDP_EFFECTS;for(unsigned i=0;i<NDP_EFFECTS;i++) { t->effects[i]=c->effects[0];t->effects[i].line=i+1; }
    dp_capture_seal(t);assert(dp_capture_apply(bad,base,t,reason)==-E2BIG && strstr(reason,"more registry values"));
    *t=*c;t->private_count=0;t->effect_count=0;dp_capture_seal(t);
    assert(!dp_capture_apply(bad,base,t,reason) && bad->parameter_count==base->parameter_count && bad->effect_count==base->effect_count);
    /* A capture may only apply to a v7 package with helpers. */
    struct ndp_manifest *plain=malloc(sizeof(*plain));assert(plain);
    *plain=*base;memset(plain->helpers,0,sizeof(plain->helpers));plain->helper_count=0;ndp_seal(plain);
    *t=*c;memcpy(t->base_seal,plain->seal,32);dp_capture_seal(t);assert(dp_capture_apply(bad,plain,t,reason)==-EILSEQ);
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
