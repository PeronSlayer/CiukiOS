/* Authored INF operations; no owner media or foreign execution.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "apps/control/driver_pack.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char header[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nProvider=Model\nDriverVer=1,1\n"
    "[Manufacturer]\nModel=Models,NTx86\n[Models.NTx86]\nModel=Card,PCI\\VEN_1234&DEV_5678\n"
    "[Card.NTx86]\nCopyFiles=@mini.sys\nNeeds=Operations\n"
    "[Card.NTx86.Services]\nAddService=Model,2,Service\n"
    "[Service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n";
static char input[16384];static unsigned checks;
static int fetch(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{
    (void)ctx;if(strcmp(name,"model.inf")) return -ENOENT;
    *bytes=strlen(input);*out=malloc(*bytes);if(!*out) return -ENOMEM;
    memcpy(*out,input,*bytes);return 0;
}
static int parse(struct dp_plan *p,const char *seed,const char *del,const char *values)
{
    char reason[160];const struct ndp_device d={.vendor=0x1234,.device=0x5678};
    assert(snprintf(input,sizeof(input),"%s[Operations]\nCharacteristics=4\n%s%s%s[Seed]\nAddReg=SeedValues\n[SeedValues]\n%s[Delete]\n%s[Values]\n%s",
                    header,*seed?"Needs=Seed\n":"",*del?"DelReg=Delete\n":"",*values?"AddReg=Values\n":"",seed,del,values)<(int)sizeof(input));checks++;
    return dp_parse(p,"model.inf",&d,2,fetch,NULL,reason);
}
static const struct ndp_parameter *find(const struct dp_plan *p,const char *key,const char *name)
{
    for(unsigned i=0;i<p->manifest.parameter_count;i++) {
        const struct ndp_parameter *v=&p->manifest.parameters[i];
        if(!strcmp(v->key,key) && !strcmp(v->name,name)) return v;
    }
    return NULL;
}
static void global(struct dp_plan *p)
{
    const char *optional[]={"HKLM,Software\\Optional\n","HKLM,Software\\Optional,\n",
        "HKLM,Software\\Optional,,,\n","HKLM,Software\\Optional,,0\n"};
    for(unsigned i=0;i<sizeof(optional)/sizeof(optional[0]);i++) {
        assert(!parse(p,"","",optional[i]));assert(p->manifest.effect_count==1);
        const struct ndp_reg_effect *e=&p->manifest.effects[0];
        assert(e->operation==NDP_REG_SET && !e->value.name[0] && e->value.type==NDP_STRING &&
               e->value.bytes==1 && !e->value.data[0] && ndp_effect_valid(e));
    }
    const char *keyonly[]={"HKLM,Software\\Optional,ignored,16,ignored,data\n",
        "HKLM,Software\\Optional,ignored,0x6010,ignored\n",
        "HKLM,Software\\Optional,ignored,0x2000,ignored\n"};
    for(unsigned i=0;i<sizeof(keyonly)/sizeof(keyonly[0]);i++) {
        assert(!parse(p,"","",keyonly[i]));const struct ndp_reg_effect *e=&p->manifest.effects[0];
        assert(e->operation==NDP_REG_KEY && !e->value.name[0] && !e->value.type && !e->value.bytes);
    }
    assert(!parse(p,"","","HKLM,Software\\Optional,,4,ignored\n"));
    assert(p->manifest.effects[0].operation==NDP_REG_TREE);
    assert(!parse(p,"","","HKLM,Software\\Optional,old,0x4004,ignored\n"));
    assert(p->manifest.effects[0].operation==NDP_REG_DELETE && !strcmp(p->manifest.effects[0].value.name,"old"));
    assert(!parse(p,"","","HKLM,Software\\Optional,v,0x4000,text\n"));
    assert(!p->manifest.effects[0].flags && p->manifest.effects[0].value.bytes==5);
    assert(!parse(p,"","","HKLM,Software\\Optional,v,0x10001,78,56,34,12\n"));
    assert(!memcmp(p->manifest.effects[0].value.data,"\x78\x56\x34\x12",4));
    assert(!parse(p,"","HKLM,Software\\Optional,v,0x1c002,CAF\311\n",""));
    assert(p->manifest.effect_count==1 && p->manifest.effects[0].operation==NDP_REG_REMOVE_STRING &&
           p->manifest.effects[0].value.type==NDP_STRING && !strcmp((char *)p->manifest.effects[0].value.data,"CAF\311"));
    const char *bad[]={"HKLM,Software\\Optional,v,0x1000,x\n","HKLM,Software\\Optional,v,0x4022,x\n",
        "HKLM,Software\\Optional,v,0x4008,x\n","HKLM,Software\\Optional,v,0x10001,01,02,03\n",
        "HKLM,Software\\Optional,v,0x10001,01,02,03,04,05\n","HKLM,Software\\Optional,v,0x10001,01,02,03,100\n"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) assert(parse(p,"","",bad[i]));
    assert(parse(p,"","HKLM,Software\\Optional,v,0x18002\n",""));
    assert(parse(p,"","HKLM,Software\\Optional,v,0x1e002,x\n",""));
}
static void private(struct dp_plan *p)
{
    assert(!parse(p,"","","HKR\nHKR,,Named\nHKR,,EmptyBinary,1\nHKR,,Dword,0x10001,78,56,34,12\n"));
    assert(find(p,"adapter/","")->bytes==1 && find(p,"adapter/","Named")->bytes==1);
    assert(find(p,"adapter/","EmptyBinary")->type==NDP_BINARY && !find(p,"adapter/","EmptyBinary")->bytes);
    assert(!memcmp(find(p,"adapter/","Dword")->data,"\x78\x56\x34\x12",4));
    assert(!parse(p,"HKR,Caf\351,Val\374,0,original\n","",
        "HKR,CAF\311,VAL\334,2,ignored\nHKR,Caf\351,Val\374,0x4020,replaced\nHKR,,Absent,32,ignored\n"));
    assert(p->manifest.parameter_count==1 && !strcmp((char *)find(p,"adapter/Caf\351","Val\374")->data,"replaced"));
    assert(!parse(p,"HKR,Caf\351,Val\374,0,original\nHKR,Caf\351,,0,default\nHKR,Caf\351\\Child,x,0,child\n",
        "HKR,CAF\311,\n",""));
    assert(p->manifest.parameter_count==2 && find(p,"adapter/Caf\351","Val\374") && find(p,"adapter/Caf\351\\Child","x"));
    assert(!parse(p,"HKR,Caf\351,x,0,original\nHKR,Caf\351\\Child,x,0,child\nHKR,Caf\351Sibling,x,0,keep\n",
        "HKR,CAF\311\n",""));
    assert(p->manifest.parameter_count==1 && find(p,"adapter/Caf\351Sibling","x"));
    assert(!parse(p,"HKR,,Keep,0,keep\nHKR,,Gone,0,gone\n","","HKR,,gONE,0x4004,ignored\n"));
    assert(p->manifest.parameter_count==1 && find(p,"adapter/","Keep"));
    assert(!parse(p,"HKR,Old,x,0,old\nHKR,Old\\Child,x,0,child\nHKR,OldSibling,x,0,keep\n","",
        "HKR,Old,,4,ignored\n"));
    assert(p->manifest.parameter_count==1 && find(p,"adapter/OldSibling","x"));
    assert(!parse(p,"HKR,,List,0x10000,base,Caf\351\n","",
        "HKR,,LIST,0x14008,BASE,CAF\311,tail,tail,\337,SS\n"));
    const struct ndp_parameter *list=find(p,"adapter/","LIST");
    static const char expected[]="base\0Caf\351\0tail\0\337\0SS\0";
    assert(list && list->type==NDP_MULTI_STRING && list->bytes==sizeof(expected) && !memcmp(list->data,expected,sizeof(expected)));
    assert(!parse(p,"","","HKR,,List,0x10000\n"));
    assert(find(p,"adapter/","List")->bytes==2);
    assert(!parse(p,"","","HKR,,List,0x10008\n"));assert(!p->manifest.parameter_count);
    assert(!parse(p,"HKR,,List,0x10000,Caf\351,CAF\311,keep\n","HKR,,LIST,0x1c002,caf\351\n",""));
    assert(find(p,"adapter/","List")->bytes==6 && !memcmp(find(p,"adapter/","List")->data,"keep\0",6));
    assert(!parse(p,"HKR,,List,0x10000,Caf\351,CAF\311\n","HKR,,List,0x18002,caf\351\n",""));
    assert(find(p,"adapter/","List")->bytes==2 && !find(p,"adapter/","List")->data[0]);
    assert(!parse(p,"HKR,,List,0,wrong-type\n","HKR,,List,0x18002,caf\351\n",""));
    assert(!strcmp((char *)find(p,"adapter/","List")->data,"wrong-type"));
    assert(!parse(p,"","HKR,,List,0x18002,absent\n",""));assert(!p->manifest.parameter_count);
    assert(parse(p,"HKR,,List,0,wrong-type\n","","HKR,,List,0x10008,value\n"));
    const char *bad[]={"HKR,,v,0x20000,literal\n","HKR,,v,0x20001,00\n","HKR,,v,16\n",
        "HKR,,v,0x22,x\n","HKR,,v,8,x\n","HKR,,v,6,x\n","HKR,,v,0x10000,a,,b\n"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) assert(parse(p,"","",bad[i]));
    /* Full registry-name expansions do not merge distinct NT private names. */
    assert(!parse(p,"","","HKR,,Stra\337e,0,one\nHKR,,STRASSE,0,two\n"));assert(p->manifest.parameter_count==2);
    for(unsigned i=0;i<p->manifest.file_count;i++) p->manifest.files[i].bytes=1;
    ndp_seal(&p->manifest);assert(ndp_manifest_valid(&p->manifest));
    p->manifest.parameters[1]=p->manifest.parameters[0];ndp_seal(&p->manifest);
    assert(!ndp_manifest_valid(&p->manifest));
}
static void bounds(struct dp_plan *p)
{
    char seed[8192]="",a[253];memset(a,'a',sizeof(a));a[sizeof(a)-1]=0;
    snprintf(seed,sizeof(seed),"HKR,,List,0x10000,%s\n",a);
    assert(!parse(p,seed,"","HKR,,List,0x10008,x\n"));assert(find(p,"adapter/","List")->bytes==256);
    assert(parse(p,seed,"","HKR,,List,0x10008,xx\n"));
    for(unsigned i=0;i<NDP_PARAMS;i++) {
        char line[64];snprintf(line,sizeof(line),"HKR,,P%u,0,x\n",i);
        if(!i) seed[0]=0;strcat(seed,line);
    }
    assert(!parse(p,seed,"",""));assert(p->manifest.parameter_count==NDP_PARAMS);
    assert(parse(p,seed,"","HKR,,Extra,0,x\n"));
    /* Replacement at capacity does not consume a new record. */
    assert(!parse(p,seed,"","HKR,,p95,0,replaced\n"));assert(p->manifest.parameter_count==NDP_PARAMS);
    uint8_t out[NDP_DATA],saved[NDP_DATA],base[NDP_DATA]={0};uint32_t bytes=0x12345678;
    memset(out,0xa5,sizeof(out));memcpy(saved,out,sizeof(out));memset(base,'a',253);base[253]=base[254]=0;
    assert(!ndp_multi_append(base,255,(const uint8_t *)"xx\0",4,out,&bytes));
    assert(bytes==0x12345678 && !memcmp(out,saved,sizeof(out)));
}
int main(void)
{
    struct dp_plan *p=malloc(sizeof(*p));assert(p);global(p);private(p);bounds(p);free(p);
    printf("PASS INF operations: %u parses; optional fields, native view, DWORD bytes, private flags, ACP folding, MULTI_SZ, exact capacities\n",checks);
}
