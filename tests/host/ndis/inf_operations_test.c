/* Authored INF operations; no owner media or foreign execution.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "apps/control/driver_pack.h"
#include "ndp_views.h"
#include "sdk/private/csidl_folders.h"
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
static char input[262144];static unsigned checks;   /* round 15: room for >8,192 entries */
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
static const struct ndp_value_view *find(const struct dp_plan *p,const char *key,const char *name)
{
    for(unsigned i=0;i<p->manifest.parameter_count;i++) {
        const struct ndp_value_view *v=ndp_value_ref(&p->manifest,i);
        if(!strcmp(v->key,key) && !strcmp(v->name,name)) return v;
    }
    return NULL;
}
static void global(struct dp_plan *p)
{
    const char *roots[]={"HKLM","HKCU","HKCR"};
    for(unsigned i=0;i<3;i++) {
        char line[256];
        snprintf(line,sizeof(line),"%s\n%s,,Named,0,root-value\n%s,,ignored,16,ignored\n",roots[i],roots[i],roots[i]);
        assert(!parse(p,"","",line) && p->manifest.effect_count==3);
        assert(!(*ndp_effect_ref(&p->manifest,0)).value.key[0] && !(*ndp_effect_ref(&p->manifest,0)).value.name[0] &&
               (*ndp_effect_ref(&p->manifest,0)).value.bytes==1);
        assert(!strcmp((*ndp_effect_ref(&p->manifest,1)).value.name,"Named") && !(*ndp_effect_ref(&p->manifest,1)).value.key[0]);
        assert((*ndp_effect_ref(&p->manifest,2)).operation==NDP_REG_KEY && !(*ndp_effect_ref(&p->manifest,2)).value.key[0]);
        for(unsigned j=0;j<p->manifest.file_count;j++) p->manifest.files[j].bytes=1;
        ndp_seal(&p->manifest);assert(ndp_manifest_valid(&p->manifest));
        snprintf(line,sizeof(line),"%s,,Named\n%s,,\n%s,\n",roots[i],roots[i],roots[i]);
        assert(!parse(p,"",line,"") && p->manifest.effect_count==3);
        assert((*ndp_effect_ref(&p->manifest,0)).operation==NDP_REG_DELETE && (*ndp_effect_ref(&p->manifest,1)).operation==NDP_REG_DELETE &&
               (*ndp_effect_ref(&p->manifest,2)).operation==NDP_REG_TREE);
    }
    assert(parse(p,"","","HKLM,\\,v,0,x\n"));
    assert(parse(p,"","HKCU,\\,x\n",""));
    const char *optional[]={"HKLM,Software\\Optional\n","HKLM,Software\\Optional,\n",
        "HKLM,Software\\Optional,,,\n","HKLM,Software\\Optional,,0\n"};
    for(unsigned i=0;i<sizeof(optional)/sizeof(optional[0]);i++) {
        assert(!parse(p,"","",optional[i]));assert(p->manifest.effect_count==1);
        const struct ndp_effect_view *e=ndp_effect_ref(&p->manifest,0);
        assert(e->operation==NDP_REG_SET && !e->value.name[0] && e->value.type==NDP_STRING &&
               e->value.bytes==1 && !e->value.data[0] && ndp_effect_view_valid(e,NDP_VERSION));
    }
    const char *keyonly[]={"HKLM,Software\\Optional,ignored,16,ignored,data\n",
        "HKLM,Software\\Optional,ignored,0x6010,ignored\n",
        "HKLM,Software\\Optional,ignored,0x2000,ignored\n"};
    for(unsigned i=0;i<sizeof(keyonly)/sizeof(keyonly[0]);i++) {
        assert(!parse(p,"","",keyonly[i]));const struct ndp_effect_view *e=ndp_effect_ref(&p->manifest,0);
        assert(e->operation==NDP_REG_KEY && !e->value.name[0] && !e->value.type && !e->value.bytes);
    }
    assert(!parse(p,"","","HKLM,Software\\Optional,,4,ignored\n"));
    assert((*ndp_effect_ref(&p->manifest,0)).operation==NDP_REG_TREE);
    assert(!parse(p,"","","HKLM,Software\\Optional,old,0x4004,ignored\n"));
    assert((*ndp_effect_ref(&p->manifest,0)).operation==NDP_REG_DELETE && !strcmp((*ndp_effect_ref(&p->manifest,0)).value.name,"old"));
    assert(!parse(p,"","","HKLM,Software\\Optional,v,0x4000,text\n"));
    assert(!(*ndp_effect_ref(&p->manifest,0)).flags && (*ndp_effect_ref(&p->manifest,0)).value.bytes==5);
    assert(!parse(p,"","","HKLM,Software\\Optional,v,0x10001,78,56,34,12\n"));
    assert(!memcmp((*ndp_effect_ref(&p->manifest,0)).value.data,"\x78\x56\x34\x12",4));
    assert(!parse(p,"","HKLM,Software\\Optional,v,0x1c002,CAF\311\n",""));
    assert(p->manifest.effect_count==1 && (*ndp_effect_ref(&p->manifest,0)).operation==NDP_REG_REMOVE_STRING &&
           (*ndp_effect_ref(&p->manifest,0)).value.type==NDP_STRING && !strcmp((char *)(*ndp_effect_ref(&p->manifest,0)).value.data,"CAF\311"));
    const char *bad[]={"HKLM,Software\\Optional,v,0x1000,x\n","HKLM,Software\\Optional,v,0x4022,x\n",
        "HKLM,Software\\Optional,v,0x4008,x\n","HKLM,Software\\Optional,v,0x10001,01,02,03\n",
        "HKLM,Software\\Optional,v,0x10001,01,02,03,04,05\n","HKLM,Software\\Optional,v,0x10001,01,02,03,100\n"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) assert(parse(p,"","",bad[i]));
    assert(parse(p,"","HKLM,Software\\Optional,v,0x18002\n",""));
    /* Wine 10.0 registry_callback/do_reg_operation: with FLG_ADDREG_DELREG_BIT
     * a DelReg line deletes (KEYONLY_COMMON: the key); without it a line
     * carrying AddReg flags is ignored; fields after the flags play no part. */
    assert(!parse(p,"","HKLM,Software\\Optional,v,0x1e002,x\n","") && p->manifest.effect_count==1 &&
           (*ndp_effect_ref(&p->manifest,0)).operation==NDP_REG_TREE);
    assert(!parse(p,"","HKLM,Software\\Optional,v,0x8001,01,00\n","") && p->manifest.effect_count==1 &&
           (*ndp_effect_ref(&p->manifest,0)).operation==NDP_REG_DELETE && !strcmp((*ndp_effect_ref(&p->manifest,0)).value.name,"v"));
    assert(!parse(p,"","HKLM,Software\\Optional,v,1,01,00,00,00\nHKLM,Software\\Other,w,0x10001,1\n","") &&
           !p->manifest.effect_count);
    assert(!parse(p,"","HKLM,Software\\Optional,v,0,extra,fields\n","") && p->manifest.effect_count==1 &&
           (*ndp_effect_ref(&p->manifest,0)).operation==NDP_REG_DELETE);
    assert(!parse(p,"","HKLM,Software\\Optional,v,0x18002,x,extra\n","") &&
           (*ndp_effect_ref(&p->manifest,0)).operation==NDP_REG_REMOVE_STRING);
    /* A key name may hold any printable character but '\\' (Microsoft
     * "Structure of the Registry"; 3Com W9XEL90X.INF "...\\3Com\\???"). */
    assert(!parse(p,"","","HKLM,Software\\Vendor\\???,v,0,x\nHKLM,Software\\a:b*c,v,0,x\n") &&
           p->manifest.effect_count==2 && !strcmp((*ndp_effect_ref(&p->manifest,0)).value.key,"Software\\Vendor\\???"));
    for(unsigned j=0;j<p->manifest.file_count;j++) p->manifest.files[j].bytes=1;
    ndp_seal(&p->manifest);assert(ndp_manifest_valid(&p->manifest));
    assert(parse(p,"","","HKLM,Software\\a/b,v,0,x\n"));
    assert(parse(p,"","","HKLM,Software\\..\\x,v,0,x\n"));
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
    const struct ndp_value_view *list=find(p,"adapter/","LIST");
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
    const char *bad[]={"HKR,,v,0x20000,one,two\n","HKR,,v,0x20001,100\n",
        "HKR,,v,0x22,x\n","HKR,,v,8,x\n","HKR,,v,6,x\n","HKR,,v,0x10000,a,,b\n"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) assert(parse(p,"","",bad[i]));
    /* Full registry-name expansions do not merge distinct NT private names. */
    assert(!parse(p,"","","HKR,,Stra\337e,0,one\nHKR,,STRASSE,0,two\n"));assert(p->manifest.parameter_count==2);
    for(unsigned i=0;i<p->manifest.file_count;i++) p->manifest.files[i].bytes=1;
    ndp_seal(&p->manifest);assert(ndp_manifest_valid(&p->manifest));
    /* Two records with one identity (v8 tail records in place). */
    memcpy(ndp_test_value_record(&p->manifest,1)->key,ndp_test_value_record(&p->manifest,0)->key,128);
    memcpy(ndp_test_value_record(&p->manifest,1)->name,ndp_test_value_record(&p->manifest,0)->name,64);ndp_seal(&p->manifest);
    assert(!ndp_manifest_valid(&p->manifest));
}
static void private_metadata(struct dp_plan *p)
{
    assert(!parse(p,"","","HKR,,Expand,0x20000,%%SystemRoot%%\\literal\nHKR,,None,0x20001,00,ff,12\nHKR,Nested,EmptyNone,0x24001\n"));
    const struct ndp_value_view *expand=find(p,"adapter/","Expand"),*none=find(p,"adapter/","None");
    assert(expand && expand->type==NDP_EXPAND_STRING && !strcmp((const char *)expand->data,"%SystemRoot%\\literal"));
    assert(none && none->type==NDP_NONE && none->bytes==3 && !memcmp(none->data,"\0\xff\x12",3));
    assert(find(p,"adapter/Nested","EmptyNone")->type==NDP_NONE && !find(p,"adapter/Nested","EmptyNone")->bytes);
    for(unsigned i=0;i<p->manifest.file_count;i++) p->manifest.files[i].bytes=1;
    ndp_seal(&p->manifest);assert(ndp_manifest_valid(&p->manifest));
    {
        /* v1 had neither EXPAND_SZ nor NONE values (nor private keys). */
        struct ndp_manifest_v7 *image=malloc(sizeof(*image));assert(image);
        ndp_test_legacy_image(image,&p->manifest,1);assert(!ndp_test_image_valid(image));free(image);
    }
    assert(!parse(p,"HKR,,Expand,0x20000,original\n","","HKR,,Expand,0x20002,ignored\n"));
    assert(!strcmp((const char *)find(p,"adapter/","Expand")->data,"original"));
    assert(!parse(p,"HKR,,Expand,0x20000,original\nHKR,,None,0x20001,ff\n","HKR,,None\n","HKR,,Expand,0x20020,replaced\n"));
    assert(p->manifest.parameter_count==1 && !strcmp((const char *)find(p,"adapter/","Expand")->data,"replaced"));
}
static void numeric_types(struct dp_plan *p)
{
    const struct { uint32_t flags,type,bytes;const char *data; } cases[]={
        {0x30001,NDP_BINARY,3,"00,ff,12"},{0x40001,NDP_DWORD,4,"78,56,34,12"},
        {0x50001,NDP_DWORD_BIG_ENDIAN,4,"12,34,56,78"},
        {0xb0001,NDP_QWORD,8,"ff,ee,dd,cc,bb,aa,99,88"},
        {0x80001,8,3,"00,ff,12"},{0x90001,9,0,""},{0xa0001,10,1,"ff"},
        {0x380001,0x38,3,"00,ff,12"},{0xffff0001,65535,1,"ff"},
        /* fx-ndis round 15: REG_LINK raw data (UTF-16 "\\R"), as SetupAPI. */
        {0x60001,NDP_LINK,4,"5c,00,52,00"}
    };
    const char *roots[]={"HKR","HKLM","HKCU","HKCR"};
    for(unsigned root=0;root<4;root++) for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        char line[256];snprintf(line,sizeof(line),"%s,Numeric,Value,0x%x%s%s\n",roots[root],cases[i].flags,
                               cases[i].bytes?",":"",cases[i].data);
        assert(!parse(p,"","",line));const struct ndp_value_view *v=root?&(*ndp_effect_ref(&p->manifest,0)).value:find(p,"adapter/Numeric","Value");
        assert(v && v->type==cases[i].type && v->bytes==cases[i].bytes && ndp_data_valid(v->type,v->data,v->bytes));
        if(i==1) assert(!memcmp(v->data,"\x78\x56\x34\x12",4));
        if(i==2) assert(!memcmp(v->data,"\x12\x34\x56\x78",4));
        if(i==3) assert(!memcmp(v->data,"\xff\xee\xdd\xcc\xbb\xaa\x99\x88",8));
        for(unsigned j=0;j<p->manifest.file_count;j++) p->manifest.files[j].bytes=1;
        ndp_seal(&p->manifest);assert(ndp_manifest_valid(&p->manifest));
        /* Historical extents keep their old vocabulary and seal policy. */
        if(!ndp_legacy_type(v->type)) {
            struct ndp_manifest_v7 *image=malloc(sizeof(*image));assert(image);
            for(unsigned version=1;version<=4;version++) {
                ndp_test_legacy_image(image,&p->manifest,version);   /* the in-place layout of that version */
                /* A v1 file has no effects: a global declaration is not in it. */
                assert(ndp_test_image_valid(image)==(version==4 || (version==1 && root)));
            }
            free(image);
        }
    }
    for(unsigned root=0;root<4;root++) {
        const char *bad[]={"0x60000,x", "0x70001,61,00,00,00", "0x30000,x", "0x80000,x",
            "0x50001,01,02,03", "0xb0001,01,02,03,04,05,06,07", "0xb0001,01,02,03,04,05,06,07,08,09",
            "0xb0001,18446744073709551616", "0x380009,ff", "0x390041,00", "0x50001,00,00,00,gg"};
        for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
            char line[256];snprintf(line,sizeof(line),"%s,Numeric,Value,%s\n",roots[root],bad[i]);assert(parse(p,"","",line));
        }
        /* Typed KEYONLY/DELVAL ignore data but preserve operation authority. */
        char line[512];snprintf(line,sizeof(line),"%s,Numeric,ignored,0xffff2011,not,typed,data\n",roots[root]);
        assert(!parse(p,"","",line));
        if(root) assert((*ndp_effect_ref(&p->manifest,0)).operation==NDP_REG_KEY && !(*ndp_effect_ref(&p->manifest,0)).value.bytes);
        else assert(find(p,"adapter/Numeric","")->type==NDP_PRIVATE_KEY);
        snprintf(line,sizeof(line),"%s,Numeric,Value,0xb0005,ignored\n",roots[root]);assert(!parse(p,"","",line));
        if(root) assert((*ndp_effect_ref(&p->manifest,0)).operation==NDP_REG_DELETE && !(*ndp_effect_ref(&p->manifest,0)).value.bytes);
        else assert(!p->manifest.parameter_count);
    }
    assert(!parse(p,"HKR,,Opaque,0x380001,ff\n","","HKR,,opaque,0x380003,00\n"));
    assert(find(p,"adapter/","Opaque")->data[0]==255);
    assert(!parse(p,"HKR,,Opaque,0x380001,ff\n","","HKR,,opaque,0x380021,00\n"));
    assert(find(p,"adapter/","opaque")->data[0]==0);
    /* The entire unsigned high word is supported without reserving a type
     * number for a native pointer, private key marker or executable action. */
    uint8_t bytes[NDP_DATA]={0};
    for(uint32_t type=0;type<=UINT16_MAX;type++) {
        int raw=type==0 || type==3 || type==NDP_LINK || (type>=8 && type!=NDP_QWORD);   /* round 15: REG_LINK raw */
        assert(ndp_data_valid(type,bytes,0)==raw);
    }
    assert(!ndp_data_valid(UINT16_MAX+1u,bytes,0) && !ndp_data_valid(NDP_PRIVATE_KEY,bytes,0));
    assert(!ndp_data_valid(0x38,bytes,NDP_DATA+1));
    char line[4200]="HKR,,Full,0x380001";
    for(unsigned i=0;i<NDP_DATA;i++) strcat(line,",ff");strcat(line,"\n");
    assert(!parse(p,"","",line) && find(p,"adapter/","Full")->bytes==NDP_DATA);
    /* fx-ndis round 14 (NDP v8): binary data is as long as the INF line
     * holds (each byte a field), no longer one 256-byte record. */
    line[strlen(line)-1]=0;strcat(line,",00\n");assert(!parse(p,"","",line) && find(p,"adapter/","Full")->bytes==NDP_DATA+1);
    strcpy(line,"HKR,,Full,0x380001");for(unsigned i=0;i<1350;i++) strcat(line,",7e");strcat(line,"\n");
    assert(strlen(line)<4096 && !parse(p,"","",line) && find(p,"adapter/","Full")->bytes==1350 && find(p,"adapter/","Full")->data[1349]==0x7e);
}
static void scalar_qwords(struct dp_plan *p)
{
    static const struct { const char *text;uint8_t bytes[8]; } cases[]={
        {"0",{0}}, {"+0",{0}}, {"-0",{0}}, {"000123",{123}},
        {"4294967296",{0,0,0,0,1}}, {"0x0123456789abcdef",{0xef,0xcd,0xab,0x89,0x67,0x45,0x23,0x01}},
        {"81985529216486895",{0xef,0xcd,0xab,0x89,0x67,0x45,0x23,0x01}},
        {"0X8000000000000000",{0,0,0,0,0,0,0,0x80}},
        {"9223372036854775807",{0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x7f}},
        {"+18446744073709551615",{0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
        {"0xffffffffffffffff",{0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
        {"-1",{0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff}},
        {"-9223372036854775808",{0,0,0,0,0,0,0,0x80}},
        {"-0x8000000000000000",{0,0,0,0,0,0,0,0x80}}
    };
    static const char *bad[]={"", "+", "-", "0x", "+0X", "-0x", "ff", "1x", "1 2", "+ 1", "--1",
        "0xg", "1.0", "1e3", "18446744073709551616", "0x10000000000000000",
        "-9223372036854775809", "-0x8000000000000001", "-18446744073709551615",
        "184467440737095516150", "0xfffffffffffffffff"};
    static const char *roots[]={"HKR","HKLM","HKCU","HKCR"};
    for(unsigned root=0;root<4;root++) {
        for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
            char line[256];snprintf(line,sizeof(line),"%s,Scalar,Value,0xb4001,\"%s\"\n",roots[root],cases[i].text);
            assert(!parse(p,"","",line));
            const struct ndp_value_view *v=root?&(*ndp_effect_ref(&p->manifest,0)).value:find(p,"adapter/Scalar","Value");
            assert(v && v->type==NDP_QWORD && v->bytes==8 && !memcmp(v->data,cases[i].bytes,8));
        }
        for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
            char line[256];snprintf(line,sizeof(line),"%s,Scalar,Value,0xb0001,\"%s\"\n",roots[root],bad[i]);
            assert(parse(p,"","",line));
        }
        char line[256];snprintf(line,sizeof(line),"%s,Scalar,Value,0xb0001\n",roots[root]);assert(parse(p,"","",line));
        snprintf(line,sizeof(line),"%s,Scalar,Value,0xb0001,1,2\n",roots[root]);assert(parse(p,"","",line));
    }
    assert(!parse(p,"HKR,,Wide,0xb0001,1\n","","HKR,,wide,0xb0003,2\n"));
    assert(find(p,"adapter/","Wide")->data[0]==1);
    assert(!parse(p,"HKR,,Wide,0xb0001,1\n","","HKR,,wide,0xb0021,2\n"));
    assert(find(p,"adapter/","wide")->data[0]==2);
    assert(!parse(p,"","","HKR,,Wide,0xb0021,2\n"));assert(!p->manifest.parameter_count);
}
static void private_keys(struct dp_plan *p)
{
    assert(!parse(p,"","","HKR,Empty,ignored,16,ignored,data\nHKR,EMPTY,,0x2010,ignored\nHKR,,ignored,16,ignored\n"));
    assert(p->manifest.parameter_count==1 && find(p,"adapter/Empty","")->type==NDP_PRIVATE_KEY);
    /* An empty key and its unnamed value are different objects. */
    assert(!parse(p,"HKR,Empty,ignored,16\n","","HKR,EMPTY,,0,default\n"));
    assert(p->manifest.parameter_count==2);
    for(unsigned i=0;i<p->manifest.file_count;i++) p->manifest.files[i].bytes=1;
    ndp_seal(&p->manifest);assert(ndp_manifest_valid(&p->manifest));
    /* A private key carries no data (v8: its record's byte count). */
    ndp_test_value_record(&p->manifest,0)->bytes=4;ndp_seal(&p->manifest);assert(!ndp_manifest_valid(&p->manifest));
    ndp_test_value_record(&p->manifest,0)->bytes=0;ndp_seal(&p->manifest);assert(ndp_manifest_valid(&p->manifest));
    {
        /* v1 had no private keys: a v1 file with one is refused. */
        struct ndp_manifest_v7 *image=malloc(sizeof(*image));assert(image);
        ndp_test_legacy_image(image,&p->manifest,1);assert(!ndp_test_image_valid(image));
        ndp_test_legacy_image(image,&p->manifest,2);assert(ndp_test_image_valid(image));free(image);
    }
    assert(!parse(p,"HKR,Empty,x,0,value\n","HKR,EMPTY,x\n",""));
    assert(p->manifest.parameter_count==1 && find(p,"adapter/EMPTY","")->type==NDP_PRIVATE_KEY);
    assert(!parse(p,"HKR,Parent\\Child,x,0,value\n","HKR,Parent\\Child\n",""));
    assert(p->manifest.parameter_count==1 && find(p,"adapter/Parent","")->type==NDP_PRIVATE_KEY);
    assert(!parse(p,"HKR,Empty,x,16\n","HKR,Empty,\n",""));
    assert(p->manifest.parameter_count==1 && find(p,"adapter/Empty","")->type==NDP_PRIVATE_KEY);
    assert(!parse(p,"HKR,Empty,x,16\n","HKR,Empty\n",""));assert(!p->manifest.parameter_count);
    assert(!parse(p,"","HKR,Absent,x\nHKR,Parent\\Absent\n",""));assert(!p->manifest.parameter_count);
    assert(!parse(p,"HKR,Parent\\Child,x,0,value\n","HKR,Parent\\Child,x\n","HKR,Parent\\CHILD,ignored,0x4010,data\n"));
    assert(p->manifest.parameter_count==1 && find(p,"adapter/Parent\\Child","")->type==NDP_PRIVATE_KEY);
    assert(parse(p,"","","HKR,Empty,x,0x12,ignored\n"));
    assert(parse(p,"","","HKR,Empty\\\\Child,x,16,ignored\n"));
    /* Empty-key records are values like any other (fx-ndis round 14: NDP v8
     * counts them dynamically; the old 192-record bound is gone). */
    char keys[8192]="";
    for(unsigned i=0;i<NDP_PARAMS;i++) { char line[64];snprintf(line,sizeof(line),"HKR,K%u,,16\n",i);strcat(keys,line); }
    assert(!parse(p,keys,"",""));assert(p->manifest.parameter_count==NDP_PARAMS);
    assert(!parse(p,keys,"","HKR,k95,ignored,0x2010,ignored\n"));
    assert(!parse(p,keys,"","HKR,Extra,,16\n") && p->manifest.parameter_count==NDP_PARAMS+1 && find(p,"adapter/Extra",""));
}
static void bounds(struct dp_plan *p)
{
    char seed[8192]="",a[253];memset(a,'a',sizeof(a));a[sizeof(a)-1]=0;
    snprintf(seed,sizeof(seed),"HKR,,List,0x10000,%s\n",a);
    assert(!parse(p,seed,"","HKR,,List,0x10008,x\n"));assert(find(p,"adapter/","List")->bytes==256);
    assert(!parse(p,seed,"","HKR,,List,0x10008,xx\n") && find(p,"adapter/","List")->bytes==257); /* round 14: no 256-byte record */
    for(unsigned i=0;i<NDP_PARAMS;i++) {
        char line[64];snprintf(line,sizeof(line),"HKR,,P%u,0,x\n",i);
        if(!i) seed[0]=0;strcat(seed,line);
    }
    assert(!parse(p,seed,"",""));assert(p->manifest.parameter_count==NDP_PARAMS);
    assert(!parse(p,seed,"","HKR,,Extra,0,x\n") && p->manifest.parameter_count==NDP_PARAMS+1);
    /* Replacement at capacity does not consume a new record. */
    assert(!parse(p,seed,"","HKR,,p95,0,replaced\n"));assert(p->manifest.parameter_count==NDP_PARAMS);
    assert(!parse(p,seed,"HKR,,p95\n","HKR,,P191,0,replaced\nHKR,,Extra,0,added\n"));
    assert(p->manifest.parameter_count==NDP_PARAMS && !find(p,"adapter/","P95") &&
           !strcmp((const char *)find(p,"adapter/","P96")->data,"x") &&
           !strcmp((const char *)find(p,"adapter/","P191")->data,"replaced") && find(p,"adapter/","Extra"));
    for(unsigned i=0;i<p->manifest.file_count;i++) p->manifest.files[i].bytes=1;
    ndp_seal(&p->manifest);assert(ndp_manifest_valid(&p->manifest));
    uint8_t out[NDP_DATA],saved[NDP_DATA],base[NDP_DATA]={0};uint32_t bytes=0x12345678;
    memset(out,0xa5,sizeof(out));memcpy(saved,out,sizeof(out));memset(base,'a',253);base[253]=base[254]=0;
    assert(!ndp_multi_append(base,255,(const uint8_t *)"xx\0",4,out,&bytes));
    assert(bytes==0x12345678 && !memcmp(out,saved,sizeof(out)));
}
static void string_tokens(struct dp_plan *p)
{
    assert(!parse(p,"","",
        "HKR,,Literal,0x20000,%SystemRoot%\\driver.dll\n"
        "HKR,,Unknown,0,%unknown%\nHKR,,Incomplete,0,100%\n"
        "HKR,,Escaped,0,100%%\nHKR,,Nested,0,%first%\n"
        "HKR,,Delimiters,0,%delimiters%\nHKR,,Quoted,0,%quote%\n"
        "HKR,,BareToken,0,%literal%\n"
        "[Strings]\nfirst=%second%\nsecond=wrong\n"
        "delimiters=\"commas, semicolons; and 50%\"\n"
        "quote=\"\"\"quoted\"\"\"\nliteral=100%%\n"));
    assert(!strcmp((const char *)find(p,"adapter/","Literal")->data,"%SystemRoot%\\driver.dll"));
    assert(!strcmp((const char *)find(p,"adapter/","Unknown")->data,"%unknown%"));
    assert(!strcmp((const char *)find(p,"adapter/","Incomplete")->data,"100%"));
    assert(!strcmp((const char *)find(p,"adapter/","Escaped")->data,"100%"));
    assert(!strcmp((const char *)find(p,"adapter/","Nested")->data,"%second%"));
    assert(!strcmp((const char *)find(p,"adapter/","Delimiters")->data,"commas, semicolons; and 50%"));
    assert(!strcmp((const char *)find(p,"adapter/","Quoted")->data,"\"quoted\""));
    assert(!strcmp((const char *)find(p,"adapter/","BareToken")->data,"100%%"));
    /* Cycles are literal after one substitution and cannot recurse/allocate. */
    assert(!parse(p,"","","HKR,,Cycle,0,%a%\n[Strings]\na=%b%\nb=%a%\n"));
    assert(!strcmp((const char *)find(p,"adapter/","Cycle")->data,"%b%"));
    /* Substitution never creates an additional registry declaration. */
    assert(!parse(p,"","","HKLM,Software\\Tokens,v,0x20000,%SystemRoot%\\x\n"));
    assert(p->manifest.effect_count==1 && (*ndp_effect_ref(&p->manifest,0)).value.type==NDP_EXPAND_STRING &&
           !strcmp((const char *)(*ndp_effect_ref(&p->manifest,0)).value.data,"%SystemRoot%\\x"));
    /* fx-ndis round 14 (NDP v8): a string after substitution holds up to
     * 4,096 characters with its NUL (Microsoft "General Syntax Rules for INF
     * Files"); the old 256-byte record no longer bounds it. */
    static char huge[4200];
    const char lead[]="HKR,,Large,0,%big%\n[Strings]\nbig=";
    memcpy(huge,lead,sizeof(lead)-1);memset(huge+sizeof(lead)-1,'x',4095);strcpy(huge+sizeof(lead)-1+4095,"\n");
    assert(!parse(p,"","",huge) && find(p,"adapter/","Large")->bytes==4096);
    memcpy(huge,lead,sizeof(lead)-1);memset(huge+sizeof(lead)-1,'x',4096);strcpy(huge+sizeof(lead)-1+4096,"\n");
    assert(parse(p,"","",huge));
}
/* fx-ndis round 13 (installer effects): directives and forms original
 * packages use that SetupAPI accepts (Wine 10.0 install.c, Microsoft INF
 * DDInstall / DriverVer / network DDInstall pages). */
static int custom(struct dp_plan *p,const char *operations,const char *tail,char reason[160])
{
    const struct ndp_device d={.vendor=0x1234,.device=0x5678};
    assert(snprintf(input,sizeof(input),"%s[Operations]\nCharacteristics=4\n%s%s",header,operations,tail)<(int)sizeof(input));checks++;
    return dp_parse(p,"model.inf",&d,2,fetch,NULL,reason);
}
static void installer_effects(struct dp_plan *p)
{
    char reason[160];
    /* Missing and empty sections have no effect (Cisco net21.inf: an empty
     * [DEFAULTDESTDIRS] in CopyFiles). */
    assert(!custom(p,"AddReg=Absent,Empty\nDelReg=Absent,Empty\nBitReg=Absent\nCopyFiles=Absent,Empty\nDelFiles=Absent,Empty\n",
                   "[Empty]\n; only a comment\n",reason));
    assert(p->manifest.file_count==2 && !p->manifest.delete_count && !p->manifest.effect_count);
    assert(custom(p,"","[Card.NTx86]\nDelFiles=@mini.sys\n",reason) && !strcmp(reason,"Malformed DelFiles entry."));
    /* DriverVer in the selected DDInstall section takes precedence; in a
     * Needs section it is accepted and does not change the version. */
    assert(!custom(p,"DriverVer=02/03/2004,5.6.7.8\n","",reason) && !strcmp(p->manifest.driver_version,"1,1"));
    assert(!custom(p,"","[Card.NTx86]\nDriverVer=02/03/2004,5.6.7.8\n",reason) &&
           !strcmp(p->manifest.driver_version,"02/03/2004,5.6.7.8"));
    assert(!custom(p,"","[Card.NTx86]\nDriverVer=02/03/2004\n",reason) && !strcmp(p->manifest.driver_version,"02/03/2004"));
    assert(custom(p,"","[Card.NTx86]\nDriverVer=\n",reason) && !strcmp(reason,"Missing or oversized driver metadata."));
    assert(custom(p,"","[Card.NTx86]\nDriverVer=a,b,c\n",reason));
    /* Multiport adapters: Port1DeviceNumber 0-31, Port1FunctionNumber 0-7. */
    assert(!custom(p,"Port1DeviceNumber=31\nPort1FunctionNumber=0x7\n","",reason) && !p->manifest.effect_count);
    assert(custom(p,"","[Card.NTx86]\nPort1DeviceNumber=32\n",reason) && !strcmp(reason,"Invalid multiport adapter port number."));
    assert(custom(p,"","[Card.NTx86]\nPort1FunctionNumber=8\n",reason) && custom(p,"","[Card.NTx86]\nPort1FunctionNumber=1,2\n",reason));
    assert(custom(p,"","[Card.NTx86]\nRegisterDlls=Dlls\n",reason) && strstr(reason,"Unsupported install directive"));
    /* fx-ndis round 15: a line has no length limit (SetupAPI); a field of
     * 4,096 characters or more (with its NUL: Microsoft's field maximum)
     * refuses the installation when the installation reads it. */
    static char longline[6000];memset(longline,'A',sizeof(longline)-1);longline[sizeof(longline)-1]=0;
    char *tail=malloc(sizeof(longline)+64);assert(tail);
    snprintf(tail,sizeof(longline)+64,"[ControlFlags]\nExcludeFromSelect=%s\n",longline);
    assert(!custom(p,"",tail,reason));
    snprintf(tail,sizeof(longline)+64,"[Long]\nHKR,,v,0,%s\n",longline);
    assert(custom(p,"AddReg=Long\n",tail,reason) && !strcmp(reason,"Oversized or malformed INF line."));
    longline[4094]=0;snprintf(tail,sizeof(longline)+64,"[Long]\nHKR,,%s\n",longline);
    assert(custom(p,"AddReg=Long\n",tail,reason)); /* 4,101 characters */
    free(tail);
    /* Lines over 4,096 characters are read: 2,000 bytes of binary AddReg
     * data (6,013 characters), a 70-section AddReg list (4,556 characters)
     * and an INF of more than 8,192 entries (Broadcom bcmwl5.inf: 22,615). */
    {
        static char big[200000];int at=snprintf(big,sizeof(big),"[Long]\nHKR,,Blob,1");
        for(unsigned i=0;i<2000;i++) at+=snprintf(big+at,sizeof(big)-(size_t)at,",%02x",(i*7)&255);
        at+=snprintf(big+at,sizeof(big)-(size_t)at,"\n");assert(at>4096);
        assert(!custom(p,"AddReg=Long\n",big,reason));
        const struct ndp_value_view *blob=find(p,"adapter/","Blob");
        assert(blob && blob->type==NDP_BINARY && blob->bytes==2000 && blob->data[1999]==((1999*7)&255));
        static char list[8192];int n=snprintf(list,sizeof(list),"AddReg=");at=0;
        for(unsigned i=0;i<70;i++) {
            n+=snprintf(list+n,sizeof(list)-(size_t)n,"%sSection%02u_ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz",i?",":"",i);
            at+=snprintf(big+at,sizeof(big)-(size_t)at,"[Section%02u_ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz]\nHKR,,V%02u,0,x\n",i,i);
        }
        n+=snprintf(list+n,sizeof(list)-(size_t)n,"\n");assert(n>4096);
        assert(!custom(p,list,big,reason) && find(p,"adapter/","V00") && find(p,"adapter/","V69"));
        at=snprintf(big,sizeof(big),"[Strings]\n");
        for(unsigned i=0;i<9000;i++) at+=snprintf(big+at,sizeof(big)-(size_t)at,"s%u=x\n",i);
        assert(!custom(p,"",big,reason));
        /* A field of exactly 4,095 characters is read; one more refuses. */
        memset(longline,'B',4095);longline[4095]=0;
        at=snprintf(big,sizeof(big),"[Long]\nHKR,,Edge,0,%s\n",longline);
        assert(!custom(p,"AddReg=Long\n",big,reason) && find(p,"adapter/","Edge")->bytes==4096);
        memset(longline,'B',4096);longline[4096]=0;
        at=snprintf(big,sizeof(big),"[Long]\nHKR,,Edge,0,%s\n",longline);
        assert(custom(p,"AddReg=Long\n",big,reason) && !strcmp(reason,"Oversized or malformed INF line."));
        checks+=6;
    }
    /* Ndi\params Base 16: Min/Max/Step/Default are hexadecimal (Cisco
     * netX500.inf SSID1 Max "ffffffff"); the default is written as a DWORD. */
    const char *hex="AddReg=Hex\n";
    assert(!custom(p,hex,"[Hex]\nHKR,Ndi\\params\\Id,type,0,dword\nHKR,Ndi\\params\\Id,min,0,2\n"
                   "HKR,Ndi\\params\\Id,max,0,ffffffff\nHKR,Ndi\\params\\Id,step,0,2\nHKR,Ndi\\params\\Id,default,0,a\n"
                   "HKR,Ndi\\params\\Id,base,0,16\n",reason));
    assert(find(p,"adapter/","Id")->type==NDP_DWORD && !memcmp(find(p,"adapter/","Id")->data,"\x0a\0\0\0",4));
    assert(custom(p,hex,"[Hex]\nHKR,Ndi\\params\\Id,type,0,dword\nHKR,Ndi\\params\\Id,max,0,ffffffff\n"
                  "HKR,Ndi\\params\\Id,default,0,2\n",reason) && !strcmp(reason,"Invalid integer bounds."));
    assert(custom(p,hex,"[Hex]\nHKR,Ndi\\params\\Id,type,0,dword\nHKR,Ndi\\params\\Id,default,0,2\n"
                  "HKR,Ndi\\params\\Id,base,0,8\n",reason) && !strcmp(reason,"Invalid Ndi parameter base."));
    /* The default is read only when the adapter key lacks the value (3Com
     * W9X90XBC.INF: enum default "Off" outside its enumeration). */
    const char *enumerated="[Hex]\nHKR,Ndi\\params\\Mode,type,0,enum\nHKR,Ndi\\params\\Mode,default,0,Off\n"
                           "HKR,Ndi\\params\\Mode\\enum,0,0,Off\n";
    assert(custom(p,hex,enumerated,reason) && !strcmp(reason,"Default is absent from Ndi enumeration."));
    snprintf(input,sizeof(input),"%sHKR,,Mode,0,0\n",enumerated);
    char copy_tail[1024];snprintf(copy_tail,sizeof(copy_tail),"%s",input);
    assert(!custom(p,hex,copy_tail,reason) && !strcmp((char *)find(p,"adapter/","Mode")->data,"0"));
}
/* fx-ndis round 16: DIRID substitution in string fields (Microsoft "Using
 * Dirids": "%dirid% ... can be used anywhere a string is expected, with the
 * exception of the INF Strings section"; Wine get_string_subst order). */
static const char *text_of(const struct dp_plan *p,const char *key,const char *name)
{ const struct ndp_value_view *v=find(p,key,name);assert(v);return (const char *)v->data; }
static int parse_media(struct dp_plan *p,const char *media,const char *values,char reason[160])
{
    const struct ndp_device d={.vendor=0x1234,.device=0x5678};
    assert(snprintf(input,sizeof(input),"%s[Operations]\nCharacteristics=4\nAddReg=Values\n[Values]\n%s",header,values)<(int)sizeof(input));checks++;
    return dp_parse_media(p,"model.inf",&d,2,0x0409u,media,0,fetch,NULL,reason);
}
static void refused(struct dp_plan *p,const char *line,long dirid)
{
    char reason[160],want[160];
    snprintf(want,sizeof(want),"The INF uses directory ID %ld, which has no CiukiOS folder.",dirid);
    assert(parse_media(p,"D:\\NET",line,reason)==-EINVAL && !strcmp(reason,want));
}
static void dirids(struct dp_plan *p)
{
    char reason[160];
    /* Round 17 (lead decision 1): DIRID 1 is the folder the INF is installed
     * from, recorded in the manifest (NVIDIA nvenetxp.inf: HKR, Uninstall,
     * INFSrcDir, 0, %01%, the owner's pack). */
    assert(!parse_media(p,"D:\\Drivers\\Net","HKR, Uninstall, INFSrcDir, 0, %01%\nHKR,,File,0,%1%\\nic.sys\n",reason));
    assert(!strcmp(text_of(p,"adapter/Uninstall","INFSrcDir"),"D:\\Drivers\\Net") && !strcmp(p->manifest.media,"D:\\Drivers\\Net"));
    assert(!strcmp(text_of(p,"adapter/","File"),"D:\\Drivers\\Net\\nic.sys"));
    for(unsigned j=0;j<p->manifest.file_count;j++) p->manifest.files[j].bytes=1;
    ndp_seal(&p->manifest);assert(ndp_manifest_valid(&p->manifest));
    /* The drive root keeps one backslash before '\' (SetupAPI no_trailing_slash). */
    assert(!parse_media(p,"E:\\","HKR,,Root,0,%01%\\nic.sys\nHKR,,Bare,0,%01%\n",reason));
    assert(!strcmp(text_of(p,"adapter/","Root"),"E:\\nic.sys") && !strcmp(text_of(p,"adapter/","Bare"),"E:\\"));
    /* Without a recorded folder, or with an unsafe one, DIRID 1 refuses. */
    assert(parse(p,"","","HKR,,Src,0,%01%\n"));
    const char *bad[]={"NET","D:NET","1:\\x","D:\\a\tb"};
    for(unsigned i=0;i<4;i++) assert(parse_media(p,bad[i],"HKR,,V,0,x\n",reason)==-EINVAL && !strcmp(reason,"Unsafe or oversized source folder path."));
    char longpath[300];memset(longpath,'a',sizeof(longpath));memcpy(longpath,"D:\\",3);longpath[260]=0;
    assert(parse_media(p,longpath,"HKR,,V,0,x\n",reason)==-EINVAL);longpath[259]=0;
    assert(!parse_media(p,longpath,"HKR,,V,0,x\n",reason) && strlen(p->manifest.media)==259);
    /* An INF without %1% needs no folder; the manifest records it anyway. */
    assert(!parse_media(p,"",  "HKR,,V,0,x\n",reason) && !p->manifest.media[0]);
    assert(!parse(p,"","","HKR,,Win,0,%10%\nHKR,,Sys,0,\"%11%\\vendor.dll,Entry\"\nHKR,,Drv,0,%12%\\mini.sys\n"
                          "HKR,,Inf,0,%17%\\oem.inf\nHKR,,Help,0,%18%\nHKR,,Fonts,0,%20%\nHKR,,Abs,0,%-1%\\x\nHKR,,Abs16,0,%65535%x\n"
                          "HKR,,Root,0,%30%\\boot.ini\nHKR,,Apps,0,%24%\nHKR,,Blank,0,% 11%\nHKR,,Plus,0,%+011%\n"
                          "HKR,,Cmd,0,%13%\\x\nHKR,,Huge,0,%99999999999%\nHKR,,NotNumber,0,%11x%\nHKR,,Hex,0,%0x0b%\n"
                          "HKR,,Null,0,%0%x\nHKR,,Shared,0,%25%\nHKR,,Mouse,0,%36%\nHKR,,Sys16,0,%50%\nHKR,,Spool,0,%51%\n"
                          "HKR,,WinBoot,0,%26%\nHKR,,HostBoot,0,%28%\nHKR,,BootHost,0,%31%\nHKR,,Loader,0,%54%\n"
                          "HKR,,Programs,0,%16422%\\Vendor\nHKR,,Common,0,%16427%\nHKR,,Desk,0,%16409%\nHKR,,Fonts16,0,%16404%\n"
                          "HKR,,Win16,0,%16420%\nHKR,,AppData,0,%16419%\nHKR,,Docs,0,%16430%\n"
                          "HKLM,Software\\Dirid,%11%,0,%12%\n"));
    assert(!strcmp(text_of(p,"adapter/","Win"),"C:\\WINDOWS"));
    assert(!strcmp(text_of(p,"adapter/","Sys"),"C:\\WINDOWS\\SYSTEM\\vendor.dll,Entry"));
    assert(!strcmp(text_of(p,"adapter/","Drv"),"C:\\WINDOWS\\SYSTEM32\\DRIVERS\\mini.sys"));
    assert(!strcmp(text_of(p,"adapter/","Inf"),"C:\\WINDOWS\\INF\\oem.inf"));
    assert(!strcmp(text_of(p,"adapter/","Help"),"C:\\WINDOWS\\HELP"));
    assert(!strcmp(text_of(p,"adapter/","Fonts"),"C:\\WINDOWS\\FONTS"));
    assert(!strcmp(text_of(p,"adapter/","Abs"),"\\x") && !strcmp(text_of(p,"adapter/","Abs16"),"x") && !strcmp(text_of(p,"adapter/","Null"),"x"));
    /* A trailing backslash is dropped before '\' (SetupAPI no_trailing_slash). */
    assert(!strcmp(text_of(p,"adapter/","Root"),"C:\\boot.ini") && !strcmp(text_of(p,"adapter/","Apps"),"C:\\"));
    assert(!strcmp(text_of(p,"adapter/","Blank"),"C:\\WINDOWS\\SYSTEM") && !strcmp(text_of(p,"adapter/","Plus"),"C:\\WINDOWS\\SYSTEM"));
    /* Round 17 (lead decision 4): every Windows 98 LDID and NT/shell DIRID
     * with a CiukiOS equivalent (Resource Kit appendix C; Wine dirid.c). */
    assert(!strcmp(text_of(p,"adapter/","Cmd"),"C:\\WINDOWS\\COMMAND\\x"));
    assert(!strcmp(text_of(p,"adapter/","Shared"),"C:\\WINDOWS") && !strcmp(text_of(p,"adapter/","Mouse"),"C:\\WINDOWS"));
    assert(!strcmp(text_of(p,"adapter/","Sys16"),"C:\\WINDOWS\\SYSTEM") && !strcmp(text_of(p,"adapter/","Spool"),"C:\\WINDOWS\\SPOOL"));
    assert(!strcmp(text_of(p,"adapter/","WinBoot"),"C:\\") && !strcmp(text_of(p,"adapter/","HostBoot"),"C:\\") &&
           !strcmp(text_of(p,"adapter/","BootHost"),"C:\\") && !strcmp(text_of(p,"adapter/","Loader"),"C:\\"));
    /* Shell folders: SHGetFolderPath's machine folders (csidl_folders.h). */
    assert(!strcmp(text_of(p,"adapter/","Programs"),"C:\\Program Files\\Vendor") &&
           !strcmp(text_of(p,"adapter/","Common"),"C:\\Program Files\\Common Files"));
    assert(!strcmp(text_of(p,"adapter/","Desk"),"C:\\WINDOWS\\Desktop") && !strcmp(text_of(p,"adapter/","Fonts16"),"C:\\WINDOWS\\FONTS"));
    assert(!strcmp(text_of(p,"adapter/","Win16"),"C:\\WINDOWS") && !strcmp(text_of(p,"adapter/","AppData"),"C:\\WINDOWS\\Application Data") &&
           !strcmp(text_of(p,"adapter/","Docs"),"C:\\Documents"));
    /* Out-of-range numbers and non-decimal keys are not DIRIDs: literal. */
    assert(!strcmp(text_of(p,"adapter/","Huge"),"%99999999999%"));
    assert(!strcmp(text_of(p,"adapter/","NotNumber"),"%11x%") && !strcmp(text_of(p,"adapter/","Hex"),"%0x0b%"));
    for(unsigned c=0;c<64;c++) {
        char line[64];const char *path=ciuki_csidl_machine_path(c);snprintf(line,sizeof(line),"HKR,,C,0,%%%u%%\n",0x4000u+c);
        if(path) { assert(!parse_media(p,"D:\\NET",line,reason) && !strcmp(text_of(p,"adapter/","C"),path)); }
        else refused(p,line,0x4000+c);
    }
    /* No CiukiOS equivalent: refused with the DIRID named. */
    const long none[]={2,3,4,5,14,15,16,19,21,22,23,27,29,32,33,34,35,37,52,53,55,56,100,-2,16384+40,16384+17,0x4040,66000,66004,99999};
    for(unsigned i=0;i<sizeof(none)/sizeof(*none);i++) {
        char line[64];snprintf(line,sizeof(line),"HKR,,V,0,x%%%ld%%y\n",none[i]);refused(p,line,none[i]);
    }
    /* The first refused DIRID is named, in a value name or a global effect too. */
    refused(p,"HKR,,%22%,0,x\nHKR,,V,0,%14%\n",22);
    refused(p,"HKLM,Software\\X,V,0,%53%\n",53);
    /* Value names and global effects too ("anywhere a string is expected"). */
    assert(!parse(p,"","","HKLM,Software\\Dirid,%11%,0,%12%\n") && p->manifest.effect_count==1);
    const struct ndp_effect_view *e=ndp_effect_ref(&p->manifest,0);
    assert(!strcmp(e->value.name,"C:\\WINDOWS\\SYSTEM") && !strcmp((const char *)e->value.data,"C:\\WINDOWS\\SYSTEM32\\DRIVERS"));
    /* [Strings] first: a defined key named 11 wins; %% stays an escape. */
    assert(!parse(p,"","","HKR,,Mine,0,%11%\nHKR,,Escaped,0,%%11%%\n[Strings]\n11=\"own value\"\n"));
    assert(!strcmp(text_of(p,"adapter/","Mine"),"own value") && !strcmp(text_of(p,"adapter/","Escaped"),"%11%"));
    /* A [Strings] key also hides a refused DIRID. */
    assert(!parse(p,"","","HKR,,Mine,0,%14%\n[Strings]\n14=\"cpl\"\n") && !strcmp(text_of(p,"adapter/","Mine"),"cpl"));
    /* Substituted once: a [Strings] value holding %11% stays literal. */
    assert(!parse(p,"","","HKR,,Once,0,%path%\n[Strings]\npath=\"%11%\\x\"\n"));
    assert(!strcmp(text_of(p,"adapter/","Once"),"%11%\\x"));
    /* REG_EXPAND_SZ environment references stay unexpanded (Windows). */
    assert(!parse(p,"","","HKR,,Env,0x20000,%%SystemRoot%%\\%11%\n"));
    assert(!strcmp(text_of(p,"adapter/","Env"),"%SystemRoot%\\C:\\WINDOWS\\SYSTEM"));
    /* ServiceBinary keeps its literal %12%\ policy form (header above). */
    assert(!strcmp(p->manifest.files[p->manifest.binary].name,"mini.sys"));
    /* DestinationDirs, round 18 (lead decision 3): every DIRID with a
     * CiukiOS folder installs there, inside the Windows folder or not; DIRID
     * 1 (the media) and DIRIDs with no folder refuse with the DIRID named;
     * DIRID -1 takes an absolute path on the system volume. */
    static const struct { const char *dirid,*why; uint32_t want; const char *subdir; } dests[]={
        {"25",NULL,25,""},{"36",NULL,36,""},{"50",NULL,50,""},{"16404",NULL,16404,""},{"16420",NULL,16420,""},{"16421",NULL,16421,""},
        {"30",NULL,30,""},{"24,Vendor\\Tools",NULL,24,"Vendor\\Tools"},{"16422,Intel PRO",NULL,16422,"Intel PRO"},
        {"16427",NULL,16427,""},{"13",NULL,13,""},{"51",NULL,51,""},{"16409",NULL,16409,""},
        {"-1,C:\\Tools\\Net",NULL,NDP_DIRID_ABSOLUTE,"Tools\\Net"},{"-1,c:",NULL,NDP_DIRID_ABSOLUTE,""},
        /* Round 19 (lead decisions 1 and 2): another volume and DIRID 1. */
        {"-1,D:\\Tools",NULL,NDP_DIRID_ABSOLUTE,"D:\\Tools"},{"-1,e:",NULL,NDP_DIRID_ABSOLUTE,"E:"},
        {"-1,D:\\Vendor Tools\\\xe8",NULL,NDP_DIRID_ABSOLUTE,"D:\\Vendor Tools\\\xe8"},
        {"1",NULL,1,""},{"1,Sub Dir",NULL,1,"Sub Dir"},
        {"-1,D:\\..\\x","Unsafe destination subdirectory.",0,NULL},{"-1,D:Tools","Malformed DestinationDirs entry.",0,NULL},
        {"-1","Malformed DestinationDirs entry.",0,NULL},{"-1,Tools","Malformed DestinationDirs entry.",0,NULL},
        {"-1,C:\\..\\x","Unsafe destination subdirectory.",0,NULL},
        {"4294967295","The INF uses directory ID 4294967295, which has no CiukiOS folder.",0,NULL},
        {"0","The INF uses directory ID 0, which has no CiukiOS folder.",0,NULL},
        {"14","The INF uses directory ID 14, which has no CiukiOS folder.",0,NULL},
        {"16424","The INF uses directory ID 16424, which has no CiukiOS folder.",0,NULL}};
    for(unsigned i=0;i<sizeof(dests)/sizeof(*dests);i++) {
        const struct ndp_device d={.vendor=0x1234,.device=0x5678};
        snprintf(input,sizeof(input),"%s[Operations]\nCharacteristics=4\nCopyFiles=extra\n[extra]\nhelper.dat\n[DestinationDirs]\nextra=%s\n",header,dests[i].dirid);
        int r=dp_parse_media(p,"model.inf",&d,2,0x0409u,"D:\\NET",0,fetch,NULL,reason);checks++;
        if(!dests[i].why) {
            if(r) fprintf(stderr,"destination %s: %s\n",dests[i].dirid,reason);
            assert(!r);unsigned k=0;while(strcmp(p->manifest.files[k].name,"helper.dat")) k++;
            char where[300];
            assert(p->manifest.destinations[k].dirid==dests[i].want &&
                   !ndp_destination_win32(&p->manifest,dests[i].want,p->manifest.destinations[k].subdir,"helper.dat",where,sizeof(where)));
            if(dests[i].want==1) assert(!strncmp(where,"D:\\NET\\",7));
            if(dests[i].want==NDP_DIRID_ABSOLUTE && dests[i].subdir[0] && dests[i].subdir[1]==':') assert(where[0]==dests[i].subdir[0] && where[1]==':');
            for(unsigned j=0;j<p->manifest.file_count;j++) p->manifest.files[j].bytes=1;
            ndp_seal(&p->manifest);
            assert(!strcmp(p->manifest.destinations[k].subdir,dests[i].subdir) && ndp_manifest_valid(&p->manifest));
        } else {
            if(r!=-EINVAL || strcmp(reason,dests[i].why)) fprintf(stderr,"destination %s: %d %s\n",dests[i].dirid,r,reason);
            assert(r==-EINVAL && !strcmp(reason,dests[i].why));
        }
    }
    assert(!strcmp(ndp_dirid_folder(25),"WINDOWS") && !strcmp(ndp_dirid_folder(50),"WINDOWS\\SYSTEM") &&
           !strcmp(ndp_dirid_folder(16404),"WINDOWS\\FONTS") && !strcmp(ndp_dirid_folder(13),"WINDOWS\\COMMAND") &&
           !strcmp(ndp_dirid_folder(30),"") && !strcmp(ndp_dirid_folder(16422),"Program Files") &&
           !strcmp(ndp_dirid_folder(16409),"WINDOWS\\Desktop") && !strcmp(ndp_dirid_folder(NDP_DIRID_ABSOLUTE),"") &&
           !ndp_dirid_folder(1) && !ndp_dirid_folder(0) && !ndp_dirid_folder(65535) && !ndp_dirid_folder(14) &&
           !ndp_dirid_folder(16424) && !ndp_dirid_folder(16424+40));
    /* Round 19: DIRID 1 needs the folder's Windows name; resolved paths. */
    {
        const struct ndp_device d={.vendor=0x1234,.device=0x5678};
        snprintf(input,sizeof(input),"%s[Operations]\nCharacteristics=4\nCopyFiles=extra\n[extra]\nhelper.dat\n[DestinationDirs]\nextra=1\n",header);
        assert(dp_parse_media(p,"model.inf",&d,2,0x0409u,NULL,0,fetch,NULL,reason)==-EINVAL &&
               !strcmp(reason,"The INF copies files to directory ID 1, but its folder has no Windows name."));checks++;
        assert(!dp_parse_media(p,"model.inf",&d,2,0x0409u,"C:\\Drivers\\",0,fetch,NULL,reason));
        char where[300];
        assert(!ndp_destination_win32(&p->manifest,1,"Sub","x.dat",where,sizeof(where)) && !strcmp(where,"C:\\Drivers\\Sub\\x.dat"));
        assert(!ndp_destination_win32(&p->manifest,NDP_DIRID_ABSOLUTE,"D:","x.dat",where,sizeof(where)) && !strcmp(where,"D:\\x.dat"));
        assert(!ndp_destination_win32(&p->manifest,NDP_DIRID_ABSOLUTE,"Tools","x.dat",where,sizeof(where)) && !strcmp(where,"C:\\Tools\\x.dat"));
        assert(!ndp_destination_win32(&p->manifest,24,"","x.dat",where,sizeof(where)) && !strcmp(where,"C:\\x.dat"));
        assert(!ndp_destination_win32(&p->manifest,11,"","",where,sizeof(where)) && !strcmp(where,"C:\\WINDOWS\\SYSTEM"));
        assert(ndp_destination_win32(&p->manifest,14,"","x",where,sizeof(where))==-ENOENT);
        /* The system volume keeps one spelling: a drive-qualified C: subdirectory is invalid. */
        unsigned k=0;while(strcmp(p->manifest.files[k].name,"helper.dat")) k++;
        for(unsigned j=0;j<p->manifest.file_count;j++) p->manifest.files[j].bytes=1;
        p->manifest.destinations[k].dirid=NDP_DIRID_ABSOLUTE;strcpy(p->manifest.destinations[k].subdir,"C:\\Tools");
        ndp_seal(&p->manifest);assert(!ndp_manifest_valid(&p->manifest));
        strcpy(p->manifest.destinations[k].subdir,"D:\\Tools");ndp_seal(&p->manifest);assert(ndp_manifest_valid(&p->manifest));
        p->manifest.destinations[k].dirid=1;p->manifest.destinations[k].subdir[0]=0;ndp_seal(&p->manifest);assert(ndp_manifest_valid(&p->manifest));
        memset(p->manifest.media,0,sizeof(p->manifest.media));ndp_seal(&p->manifest);assert(!ndp_manifest_valid(&p->manifest)); /* no media folder */
        checks+=8;
    }
    /* One target named through two DIRIDs is one target (same_target by
     * path): a copy to %10% and to %24%\WINDOWS refuses as a duplicate. */
    {
        const struct ndp_device d={.vendor=0x1234,.device=0x5678};
        snprintf(input,sizeof(input),"%s[Operations]\nCharacteristics=4\nCopyFiles=extra\n[extra]\nhelper.dat\n[DestinationDirs]\nextra=24,windows\n",header);
        assert(!dp_parse_media(p,"model.inf",&d,2,0x0409u,"D:\\NET",0,fetch,NULL,reason));
        unsigned k=0;while(strcmp(p->manifest.files[k].name,"helper.dat")) k++;
        struct ndp_manifest *m=&p->manifest;
        for(unsigned j=0;j<m->file_count;j++) m->files[j].bytes=1;
        assert(m->file_count<NDP_FILES);
        unsigned j=m->file_count++;
        m->files[j]=m->files[k];strcpy(m->files[j].name,"helper2.dat");
        strcpy(m->destination_names[j],"HELPER.DAT");
        m->destinations[j].dirid=10;m->destinations[j].flags=0;m->destinations[j].subdir[0]=0;
        ndp_seal(m);assert(!ndp_manifest_valid(m));
        m->destinations[j].dirid=11;ndp_seal(m);assert(ndp_manifest_valid(m));
        m->destinations[j].dirid=NDP_DIRID_ABSOLUTE;strcpy(m->destinations[j].subdir,"Windows");ndp_seal(m);assert(!ndp_manifest_valid(m));
        checks+=3;
    }
}
/* fx-ndis round 16: Windows 98 model/DevLoader selection. */
static int win9x_parse(struct dp_plan *p,const char *signature,const char *vxds,const char *extra,char reason[160])
{
    const struct ndp_device d={.vendor=0x1234,.device=0x5678};
    assert(snprintf(input,sizeof(input),
        "[Version]\nSignature=\"%s\"\nClass=Net\nProvider=Model\nDriverVer=1,1\n"
        "[Manufacturer]\nModel=Models\n[Models]\nModel=Card.ndi,PCI\\VEN_1234&DEV_5678\n"
        "[Card.ndi]\nAddReg=card.reg\nCopyFiles=card.files\n"
        "[card.reg]\nHKR,,                 DevLoader,          0,    \"*ndis\"\n%s"
        "HKR,NDIS,MajorNdisVersion,1,03\nHKR,Ndi\\params\\Speed,type,0,int\nHKR,Ndi\\params\\Speed,default,0,10\n"
        "[card.files]\nrtnic.sys\n[DestinationDirs]\nDefaultDestDir=11\n%s",signature,vxds,extra)<(int)sizeof(input));
    checks++;return dp_parse(p,"model.inf",&d,2,fetch,NULL,reason);
}
static void win9x(struct dp_plan *p)
{
    char reason[160];const char *vxd="HKR,,                 DeviceVxDs,         0,    \"Rtnic.sys\"\n";
    for(unsigned i=0;i<2;i++) {
        assert(!win9x_parse(p,i?"$Windows 95$":"$Chicago$",vxd,"",reason));
        const struct ndp_manifest *m=&p->manifest;
        assert(!strcmp(m->install,"Card.ndi") && !m->services[0] && !strcmp(m->service,"Rtnic"));
        assert(!strcmp(m->files[m->binary].name,"rtnic.sys") && m->destinations[m->binary].dirid==11);
        assert(!strcmp(text_of(p,"adapter/","DeviceVxDs"),"Rtnic.sys") && find(p,"adapter/","Speed")->data[0]==10);
        assert(find(p,"adapter/NDIS","MajorNdisVersion")->bytes==1);
    }
    /* Round 17 (lead decision 3): a Windows 4 INF installs as Windows 98
     * installs it even when it also has an NT install (Realtek Netrtlx.inf:
     * RTL8139.ndi with Rtnic.sys on its 98/ME media); the NT selection is
     * DP_PARSE_NT_ONLY, used when the Windows 98 one fails. */
    const char *nt="[Card.ndi.NT]\nCopyFiles=nt.files\n[Card.ndi.NT.Services]\nAddService=Model,2,Service\n"
                   "[Service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n[nt.files]\nmini.sys\n";
    assert(!win9x_parse(p,"$Chicago$",vxd,nt,reason));
    assert(!strcmp(p->manifest.install,"Card.ndi") && !strcmp(p->manifest.service,"Rtnic") && p->win98 && p->nt_alternative==0);
    {
        const struct ndp_device d={.vendor=0x1234,.device=0x5678};
        assert(!dp_parse_media(p,"model.inf",&d,2,0x0409u,NULL,DP_PARSE_NT_ONLY,fetch,NULL,reason));
        assert(!strcmp(p->manifest.install,"Card.ndi.nt") && !strcmp(p->manifest.service,"Model") && !p->win98 && p->nt_alternative);
    }
    /* A decorated NT model section is ignored by the Windows 98 selection
     * (it reads the first [Manufacturer] field only). */
    {
        const struct ndp_device d={.vendor=0x1234,.device=0x5678};
        assert(snprintf(input,sizeof(input),
            "[Version]\nSignature=\"$Chicago$\"\nClass=Net\nProvider=Model\nDriverVer=1,1\n"
            "[Manufacturer]\nModel=Models,NTx86\n[Models]\nModel=Card.ndi,PCI\\VEN_1234&DEV_5678\n"
            "[Models.NTx86]\nModel=Card.ndi,PCI\\VEN_1234&DEV_5678\n"
            "[Card.ndi]\nAddReg=card.reg\nCopyFiles=card.files\n"
            "[card.reg]\nHKR,,DevLoader,0,\"*ndis\"\nHKR,,DeviceVxDs,0,\"rtnic.sys\"\n"
            "[card.files]\nrtnic.sys\n[DestinationDirs]\nDefaultDestDir=11\n%s",nt)<(int)sizeof(input));
        assert(!dp_parse(p,"model.inf",&d,2,fetch,NULL,reason) && !strcmp(p->manifest.install,"Card.ndi") && !strcmp(p->manifest.models,"Models"));
        assert(!dp_parse_media(p,"model.inf",&d,2,0x0409u,NULL,DP_PARSE_NT_ONLY,fetch,NULL,reason));
        assert(!strcmp(p->manifest.install,"Card.ndi.nt") && !strcmp(p->manifest.models,"Models.NTx86"));
        /* No Windows 98 model for the device: the NT selection. */
        char *at=strstr(input,"[Models]\nModel=Card.ndi,PCI\\VEN_1234&DEV_5678");assert(at);memcpy(at+33,"9",1);
        assert(!dp_parse(p,"model.inf",&d,2,fetch,NULL,reason) && !strcmp(p->manifest.install,"Card.ndi.nt") && !p->win98);
        checks+=4;
    }
    /* The network class installer's Ndi\Install section (Windows 95 DDK
     * "Network INF Files") runs into the adapter key: DevLoader there. */
    {
        const struct ndp_device d={.vendor=0x1234,.device=0x5678};
        const char *fmt="[Version]\nSignature=\"$Chicago$\"\nClass=Net\nProvider=Model\nDriverVer=1,1\n"
            "[Manufacturer]\nModel=Models\n[Models]\nModel=Card,PCI\\VEN_1234&DEV_5678\n"
            "[Card]\nAddReg=card.reg\nCopyFiles=card.files\n[card.reg]\nHKR,Ndi\\Install,,,\"%s\"\nHKR,,Before,0,1\n"
            "[card.install]\nAddReg=card.ndi\n[card.ndi]\nHKR,,DevLoader,0,\"*ndis\"\nHKR,,DeviceVxDs,0,\"rtnic.sys\"\n"
            "[card.files]\nrtnic.sys\n[DestinationDirs]\nDefaultDestDir=11\n";
        snprintf(input,sizeof(input),fmt,"card.install");
        assert(!dp_parse(p,"model.inf",&d,2,fetch,NULL,reason) && p->win98 && !strcmp(p->manifest.service,"rtnic"));
        assert(!strcmp(text_of(p,"adapter/","DevLoader"),"*ndis") && !strcmp(text_of(p,"adapter/Ndi\\Install",""),"card.install"));
        snprintf(input,sizeof(input),fmt,"absent.install");
        assert(dp_parse(p,"model.inf",&d,2,fetch,NULL,reason) && !strcmp(reason,"Unresolved Needs or install section."));
        checks+=2;
    }
    /* A Windows 98 install CiukiOS cannot load falls back to the NT one. */
    assert(!win9x_parse(p,"$Chicago$","HKR,,DeviceVxDs,0,\"rtnic.vxd\"\n",nt,reason) && !strcmp(p->manifest.install,"Card.ndi.nt"));
    assert(!win9x_parse(p,"$Windows 95$","",nt,reason) && !strcmp(p->manifest.install,"Card.ndi.nt"));
    /* Without an NT alternative the Windows 98 reason is reported. */
    /* An NT INF can use an undecorated DDInstall, but must still supply
     * its NT .Services section; it never consumes DeviceVxDs instead. */
    assert(win9x_parse(p,"$Windows NT$",vxd,"",reason) && !strcmp(reason,"Unresolved Needs or install section."));
    assert(win9x_parse(p,"$Chicago$","","",reason) && strstr(reason,"DevLoader"));
    assert(win9x_parse(p,"$Chicago$","HKR,,DeviceVxDs,0,\"rtnic.sys,other.sys\"\n","",reason) && strstr(reason,"exactly one"));
    assert(win9x_parse(p,"$Chicago$","HKR,,DeviceVxDs,0,\"rtnic.vxd\"\n","",reason) && strstr(reason,"LE"));
    assert(win9x_parse(p,"$Chicago$","HKR,,DeviceVxDs,0,\"absent.sys\"\n","",reason) && strstr(reason,"not copied"));
    assert(win9x_parse(p,"$Chicago$","HKR,,DeviceVxDs,1,01,02\n","",reason) && strstr(reason,"DevLoader"));
    assert(win9x_parse(p,"$Windows 3.1$",vxd,"",reason) && strstr(reason,"explicit NT installation"));
}
/* fx-ndis round 30 (round 29 lead decision 2): RenFiles, UpdateInis,
 * UpdateIniFields and Ini2Reg in the device install section, in the forms
 * Windows 98 SE's own INFs use (msdisp.inf Compaq.RenFiles, net.inf
 * NET_BASE.Inis and ANYNET.rmv.inis, sb16awe.inf Drivers.fields, winver.inf
 * SUIni2RegSec). */
static const char *ini_text;static int ini_error;static unsigned ini_reads;
static int fake_ini(void *ctx,const char *path,uint8_t **out,size_t *bytes)
{
    (void)ctx;ini_reads++;
    if(ini_error) return ini_error;
    if(strcmp(path,"C:\\WINDOWS\\win.ini") || !ini_text) return -ENOENT;
    *bytes=strlen(ini_text);*out=malloc(*bytes+1);if(!*out) return -ENOMEM;memcpy(*out,ini_text,*bytes);return 0;
}
static const struct ndp_setup_view *setup_at(const struct dp_plan *p,unsigned i)
{ static struct ndp_setup_view v;assert(ndp_setup_at(&p->manifest,i,&v));return &v; }
static const struct ndp_effect_view *effect_named(const struct dp_plan *p,const char *key,const char *name)
{
    for(unsigned i=0;i<p->manifest.effect_count;i++) {
        const struct ndp_effect_view *e=ndp_effect_ref(&p->manifest,i);
        if(!strcmp(e->value.key,key) && !strcmp(e->value.name,name)) return e;
    }
    return NULL;
}
static void sealed_valid(struct dp_plan *p)
{
    for(unsigned j=0;j<p->manifest.file_count;j++) p->manifest.files[j].bytes=1;
    ndp_seal(&p->manifest);assert(ndp_manifest_valid(&p->manifest));
}
static void setup_directives(struct dp_plan *p)
{
    char reason[160];const struct ndp_setup_view *v;
    /* RenFiles: new-name,old-name under DestinationDirs. */
    assert(!custom(p,"RenFiles=Compaq.RenFiles\n","[Compaq.RenFiles]\ncpqsetup.cp0, cpqsetup.cpl\n"
                   "[DestinationDirs]\nCompaq.RenFiles=11\n",reason) && ndp_setup_count(&p->manifest)==1);
    v=setup_at(p,0);
    assert(v->kind==NDP_SETUP_RENAME && v->dirid==11 && !v->subdir[0] && !strcmp(v->name,"cpqsetup.cp0") &&
           !strcmp(v->field[0],"cpqsetup.cpl") && !v->flags && !strcmp(v->section,"Compaq.RenFiles") && ndp_manifest_file_effects(&p->manifest));
    sealed_valid(p);
    assert(custom(p,"RenFiles=R\n","[R]\nonly.dll\n",reason) && !strcmp(reason,"Malformed RenFiles entry."));
    assert(custom(p,"RenFiles=R\n","[R]\nsame.dll,SAME.DLL\n",reason) && !strcmp(reason,"Malformed RenFiles entry."));
    assert(custom(p,"RenFiles=@x.dll\n","",reason) && !strcmp(reason,"Malformed RenFiles entry."));
    assert(custom(p,"RenFiles=R\n","[R]\na*.dll,b.dll\n",reason));
    /* UpdateInis: a bare name is in the Windows directory; a DIRID path is
     * kept as the absolute path it names; omitted entries and flags. */
    assert(!custom(p,"UpdateInis=NET_BASE.Inis,Rmv\n","[NET_BASE.Inis]\nsystem.ini,386Enh,\"Network=\"\n"
                   "%11%\\sample.ini, Section1,, Value1=2\nsystem.ini,386Enh,device=a.386,device=b.386,1\n"
                   "system.ini,386Enh,\"Network=\"\n"
                   "[Rmv]\n%31%\\msdos.sys,Options,,\"Network=0\"\n",reason) && ndp_setup_count(&p->manifest)==4);
    v=setup_at(p,0);
    assert(v->kind==NDP_SETUP_INI && v->dirid==10 && !v->subdir[0] && !strcmp(v->name,"system.ini") && !strcmp(v->field[0],"386Enh") &&
           !strcmp(v->field[1],"Network=") && !v->field[2][0] && !v->flags);
    v=setup_at(p,1);
    assert(v->dirid==NDP_DIRID_ABSOLUTE && !strcmp(v->subdir,"WINDOWS\\SYSTEM") && !strcmp(v->name,"sample.ini") && !v->field[1][0] &&
           !strcmp(v->field[2],"Value1=2"));
    v=setup_at(p,2);assert(v->flags==1 && !strcmp(v->field[1],"device=a.386") && !strcmp(v->field[2],"device=b.386"));
    v=setup_at(p,3);assert(v->dirid==NDP_DIRID_ABSOLUTE && !v->subdir[0] && !strcmp(v->name,"msdos.sys") && !strcmp(v->field[0],"Options"));
    sealed_valid(p);
    const char *bad_inis[]={"system.ini,386Enh,a=1,b=2,4\n","system.ini,386Enh\n","system.ini,,a=1\n","system.ini,386Enh,a=1,,2\n",
                            "system.ini\n","\\rooted.ini,s,a=1\n","bad*.ini,s,a=1\n"};
    for(unsigned i=0;i<sizeof(bad_inis)/sizeof(bad_inis[0]);i++) {
        char tail[160];snprintf(tail,sizeof(tail),"[I]\n%s",bad_inis[i]);
        assert(custom(p,"UpdateInis=I\n",tail,reason));
    }
    /* UpdateIniFields. */
    assert(!custom(p,"UpdateIniFields=Drivers.fields\n","[Drivers.fields]\nsystem.ini,boot,drivers,msmixmgr.dll\n"
                   "win.ini,windows,load,,wdls,2\n",reason) && ndp_setup_count(&p->manifest)==2);
    v=setup_at(p,0);
    assert(v->kind==NDP_SETUP_INI_FIELDS && !strcmp(v->field[0],"boot") && !strcmp(v->field[1],"drivers") &&
           !strcmp(v->field[2],"msmixmgr.dll") && !v->field[3][0]);
    v=setup_at(p,1);assert(v->flags==2 && !strcmp(v->field[3],"wdls"));
    sealed_valid(p);
    assert(custom(p,"UpdateIniFields=F\n","[F]\nsystem.ini,boot,drivers\n",reason) && !strcmp(reason,"Malformed UpdateIniFields entry."));
    assert(custom(p,"UpdateIniFields=F\n","[F]\nsystem.ini,boot,,x\n",reason));
    assert(custom(p,"UpdateIniFields=F\n","[F]\nsystem.ini,boot,drivers,x,,4\n",reason));
    /* Ini2Reg: the machine's win.ini read when the INF is read; one key
     * (bit 1 clear: an existing value is kept), a whole section moved (bit
     * 0: deleted from the INI; bit 1: replacing), HKR into the driver key. */
    ini_text="[windows]\r\nCursorBlinkRate=530\r\n; comment\r\nBorderWidth=3\r\nNoEquals\r\n[other]\r\nCursorBlinkRate=1\r\n";
    dp_set_ini_reader(fake_ini,NULL);ini_reads=0;
    assert(!custom(p,"Ini2Reg=SUIni2RegSec\n","[SUIni2RegSec]\nwin.ini,windows,CursorBlinkRate,HKCU,\"Control Panel\\Desktop\"\n"
                   "win.ini,windows,,HKLM,Software\\Fixture,3\nwin.ini,windows,BorderWidth,HKR,\n",reason));
    const struct ndp_effect_view *e=effect_named(p,"Control Panel\\Desktop","CursorBlinkRate");
    assert(ini_reads==3 && e && e->root==NDP_HKCU && e->operation==NDP_REG_SET && (e->flags&NDP_REG_NOCLOBBER) &&
           e->value.type==NDP_STRING && !strcmp((const char *)e->value.data,"530"));
    e=effect_named(p,"Software\\Fixture","BorderWidth");
    assert(e && e->root==NDP_HKLM && !(e->flags&NDP_REG_NOCLOBBER) && !strcmp((const char *)e->value.data,"3"));
    assert(effect_named(p,"Software\\Fixture","CursorBlinkRate") && effect_named(p,"Software\\Fixture","NoEquals"));
    assert(find(p,"adapter/","BorderWidth") && !strcmp((const char *)find(p,"adapter/","BorderWidth")->data,"3"));
    assert(ndp_setup_count(&p->manifest)==3);
    v=setup_at(p,0);assert(v->kind==NDP_SETUP_INI && !strcmp(v->name,"win.ini") && !strcmp(v->field[1],"CursorBlinkRate=") && !v->field[2][0]);
    v=setup_at(p,2);assert(!strcmp(v->field[1],"NoEquals="));
    sealed_valid(p);
    /* No such INI, or no such section: nothing moves; an unreadable INI
     * refuses; a malformed entry refuses. */
    ini_text=NULL;assert(!custom(p,"Ini2Reg=I\n","[I]\nwin.ini,windows,,HKLM,Software\\Fixture\n",reason) && !p->manifest.effect_count);
    ini_text="[x]\na=1\n";assert(!custom(p,"Ini2Reg=I\n","[I]\nwin.ini,windows,,HKLM,Software\\Fixture\n",reason) && !p->manifest.effect_count);
    ini_error=-EIO;
    assert(custom(p,"Ini2Reg=I\n","[I]\nwin.ini,windows,,HKLM,Software\\Fixture\n",reason) &&
           !strcmp(reason,"The INI file of an Ini2Reg entry could not be read."));
    ini_error=0;
    assert(custom(p,"Ini2Reg=I\n","[I]\nwin.ini,windows,,HKU,Software\n",reason) && !strcmp(reason,"Malformed Ini2Reg entry."));
    assert(custom(p,"Ini2Reg=I\n","[I]\nwin.ini,windows,,HKLM\n",reason));
    assert(custom(p,"Ini2Reg=I\n","[I]\nwin.ini,windows,,HKLM,S,4\n",reason));
    dp_set_ini_reader(NULL,NULL);
    ini_text="[windows]\nA=1\n";assert(!custom(p,"Ini2Reg=I\n","[I]\nwin.ini,windows,,HKLM,S\n",reason) && !p->manifest.effect_count);
    checks+=4;
}
int main(void)
{
    struct dp_plan *p=malloc(sizeof(*p));assert(p);global(p);private(p);private_metadata(p);numeric_types(p);scalar_qwords(p);private_keys(p);bounds(p);string_tokens(p);installer_effects(p);dirids(p);win9x(p);setup_directives(p);free(p);
    printf("PASS INF operations: %u parses; optional fields, native view, numeric raw types, endian/QWORD bytes and scalars, combined operation flags, private flags, ACP folding, MULTI_SZ, exact capacities, literal/one-pass tokens, installer effects (empty sections, DDInstall DriverVer, Port1*, long lines, Base 16, present defaults), DIRID substitution and the round 17 DIRID map/media, Windows 98 install preference with NT fallback, round 30 RenFiles/UpdateInis/UpdateIniFields/Ini2Reg\n",checks);
}
