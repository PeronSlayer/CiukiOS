/* Authored INF bytes, never a vendor package. SPDX-License-Identifier: GPL-2.0-only */
#include "apps/control/driver_pack.h"
#include "ndp_views.h"
#include "sdk/private/system_ansi.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char prefix[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nProvider=\"Provider @ \200\"\nDriverVer=1,1\n"
    "[Manufacturer]\nProvider=Models,NTx86\n[Models.NTx86]\n\"Adapter @ \351\"=Card,PCI\\VEN_1234&DEV_5678\n"
    "[Card.NTx86]\nCopyFiles=@mini.sys\nAddReg=Values\n[Card.NTx86.Services]\nAddService=Model,2,Service\n"
    "[Service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n[Values]\nHKLM,Software\\Encod\351,Valu\377,0,\"";
static const char suffix[]="\"\nHKR,,Private,0,%text%\n[Strings]\ntext=\"\200\223\350\"\n";
static uint8_t raw[8192];static size_t raw_size;
static int fetch(void *ctx,const char *name,uint8_t **out,size_t *n)
{
    (void)ctx;if(strcmp(name,"model.inf")) return -ENOENT;
    *n=raw_size;*out=malloc(*n);if(!*out) return -ENOMEM;memcpy(*out,raw,*n);return 0;
}
static void encode(unsigned byte,unsigned form)
{
    uint8_t ansi[4096];size_t n=sizeof(prefix)-1;memcpy(ansi,prefix,n);ansi[n++]=(uint8_t)byte;
    memcpy(ansi+n,suffix,sizeof(suffix)-1);n+=sizeof(suffix)-1;
    if(!form) { memcpy(raw,ansi,n);raw_size=n;return; }
    unsigned be=form==2 || form==4;size_t at=form<=2?2:0;
    if(at) { raw[0]=be?254:255;raw[1]=be?255:254; }
    for(size_t i=0;i<n;i++) {
        uint16_t u=ansi[i]<128?ansi[i]:ciuki_ansi_1252[ansi[i]-128];
        raw[at++]=(uint8_t)(be?u>>8:u);raw[at++]=(uint8_t)(be?u:u>>8);
    }
    raw_size=at;
}
static void append_wide(const char *text,unsigned form)
{
    unsigned be=form==2 || form==4;
    for(;*text;text++) {
        unsigned c=(unsigned char)*text;
        /* Authored non-ACP BMP and supplementary scalars. */
        uint16_t units[2]={(uint16_t)(c=='@'?0x4e00:c=='#'?0xd83d:c),0xde00};
        for(unsigned i=0;i<(c=='#'?2u:1u);i++) {
            assert(raw_size+2<=sizeof(raw));
            raw[raw_size++]=(uint8_t)(be?units[i]>>8:units[i]);
            raw[raw_size++]=(uint8_t)(be?units[i]:units[i]>>8);
        }
    }
}
int main(void)
{
    struct dp_plan *p=malloc(sizeof(*p));assert(p);char reason[160];
    const struct ndp_device d={.vendor=0x1234,.device=0x5678};
    for(unsigned byte=128;byte<256;byte++) for(unsigned form=0;form<5;form++) {
        encode(byte,form);assert(!dp_parse(p,"model.inf",&d,2,fetch,NULL,reason));
        assert(p->manifest.effect_count==1 && (*ndp_effect_ref(&p->manifest,0)).value.bytes==2 &&
               ndp_test_bytes(ndp_effect_ref(&p->manifest,0)->value.data)[0]==byte && !ndp_test_bytes(ndp_effect_ref(&p->manifest,0)->value.data)[1]);
        assert(!strcmp((*ndp_effect_ref(&p->manifest,0)).value.key,"Software\\Encod\351") &&
               !strcmp((*ndp_effect_ref(&p->manifest,0)).value.name,"Valu\377"));
        assert(p->manifest.parameter_count==1 && (*ndp_value_ref(&p->manifest,0)).bytes==4 &&
               !memcmp((*ndp_value_ref(&p->manifest,0)).data,"\200\223\350",4));
        assert(!strcmp(p->manifest.name,"Adapter @ \351") && !strcmp(p->manifest.provider,"Provider @ \200"));
    }
    /* UTF-16 data must be representable; malformed input never becomes '?'. */
    static const uint16_t invalid[]={0x0100,0xd800,0xdc00,0xdfff,0xfffd};
    for(unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++) for(unsigned form=1;form<=2;form++) {
        encode(128,form);size_t at=2+(sizeof(prefix)-1)*2;unsigned be=form==2;
        raw[at]=(uint8_t)(be?invalid[i]>>8:invalid[i]);raw[at+1]=(uint8_t)(be?invalid[i]:invalid[i]>>8);
        assert(dp_parse(p,"model.inf",&d,2,fetch,NULL,reason) &&
               strstr(reason,invalid[i]>=0xd800 && invalid[i]<=0xdfff?"Malformed":"lossless"));
    }
    for(unsigned form=1;form<5;form++) {
        encode(128,form);
        append_wide("; @ # non-ACP comments\n[Strings.0404]\ntext=\"@ #\"\n",form);
        append_wide("[Models.NTx86]\n\"@ #\"=Other,PCI\\VEN_1111&DEV_2222\n",form);
        assert(!dp_parse(p,"model.inf",&d,2,fetch,NULL,reason));
        assert(!memcmp((*ndp_value_ref(&p->manifest,0)).data,"\200\223\350",4));
        /* Unused neutral definitions and unreferenced install rows likewise
         * have no conversion/effect authority. Selected text still refuses. */
        append_wide("[Strings]\nunused=\"@ #\"\n[Unused.Values]\nHKR,,unused,0,@\n",form);
        assert(!dp_parse(p,"model.inf",&d,2,fetch,NULL,reason));
        append_wide("[Values]\nHKR,,selected,0,@\n",form);
        assert(dp_parse(p,"model.inf",&d,2,fetch,NULL,reason) && strstr(reason,"lossless"));
        encode(128,form);
        append_wide("[Strings]\ntext=\"@\"\n",form); /* First definition wins. */
        assert(!dp_parse(p,"model.inf",&d,2,fetch,NULL,reason));
        encode(128,form);
        append_wide("[Service]\nDisplayName=\"@\"\n",form);
        assert(dp_parse(p,"model.inf",&d,2,fetch,NULL,reason) && strstr(reason,"lossless"));
        encode(128,form);
        append_wide("[SourceDisksFiles]\nmini.sys=1,@\n",form);
        assert(dp_parse(p,"model.inf",&d,2,fetch,NULL,reason) && strstr(reason,"lossless"));
    }
    encode(128,1);raw_size--;assert(dp_parse(p,"model.inf",&d,2,fetch,NULL,reason) && strstr(reason,"Truncated"));
    encode(128,1);raw[2]=raw[3]=0;assert(dp_parse(p,"model.inf",&d,2,fetch,NULL,reason) && strstr(reason,"NUL"));
    encode(128,0);memmove(raw+3,raw,raw_size);raw[0]=0xef;raw[1]=0xbb;raw[2]=0xbf;raw_size+=3;
    assert(dp_parse(p,"model.inf",&d,2,fetch,NULL,reason) && strstr(reason,"UTF-8"));
    encode(128,0);raw[raw_size]=0;uint8_t *key=(uint8_t *)strstr((char *)raw,"Software\\Encod");assert(key);*key=0x7f;
    assert(dp_parse(p,"model.inf",&d,2,fetch,NULL,reason) && strstr(reason,"global registry"));
    free(p);puts("PASS INF encodings: all 128 high bytes x 5 forms, unused Unicode locales/comments, selected lossless conversion, optional lookup poisoning, malformed/unrepresentable/UTF-8/control-name refusals");
}
