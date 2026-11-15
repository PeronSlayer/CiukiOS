/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <w32/ntdll.h>
#include "help_bridge.h"
#include "chm_binary.h"
NTSTATUS W32API RtlIpv6StringToAddressW(const WCHAR *,const WCHAR **,void *);
NTSTATUS W32API RtlIpv6AddressToStringExW(const void *,ULONG,uint16_t,WCHAR *,ULONG *);
/* Memory primitives are the existing core contract, not the subject of
 * this test. Keep libc's sanitizer interceptors authoritative on the host. */
void *w32_copy(void *d,const void *s,uint32_t n) { return memmove(d,s,n); }
void *w32_fill(void *d,uint8_t c,uint32_t n) { return memset(d,c,n); }
uint32_t w32_strlen(const char *s) { return s?(uint32_t)strlen(s):0; }
static unsigned records,links,aliases;
static int keyword(void *context,const struct ciuki_chm_keyword *item)
{
    (void)context;
    assert(item->name_units);
    records++;links+=item->topic_count;aliases+=item->see_also!=NULL;
    if(item->topic_count)assert(ciuki_wh_u32(item->topics)<=1);
    return 1;
}
static void ipv6(void)
{
    const char *cases[]={"::","::1","2001:db8::ff00:42:8329","::ffff:192.0.2.1","1::2:3:4:5:6:7"};
    for(unsigned c=0;c<sizeof(cases)/sizeof(*cases);c++) {
        WCHAR input[128],output[128];uint16_t address[8];ULONG capacity=128;
        size_t n=strlen(cases[c]);const WCHAR *end=NULL;
        for(size_t i=0;i<=n;i++)input[i]=(unsigned char)cases[c][i];
        assert(!RtlIpv6StringToAddressW(input,&end,address) && end==input+n);
        assert(!RtlIpv6AddressToStringExW(address,0,0,output,&capacity));
        /* A single zero group is not compressed by the formatter. */
        const char *expected=c==4?"1:0:2:3:4:5:6:7":cases[c];
        assert(capacity==strlen(expected)+1);
        for(size_t i=0;i<capacity;i++)assert(output[i]==(unsigned char)expected[i]);
        ULONG small=1;output[0]=0x7777;
        assert(RtlIpv6AddressToStringExW(address,0,0,output,&small)==STATUS_INVALID_PARAMETER &&
            output[0]==0x7777 && small==capacity);
    }
    WCHAR scope[]={'f','e','8','0',':',':','1',0},output[80];uint16_t address[8];ULONG capacity=80;
    assert(!RtlIpv6StringToAddressW(scope,NULL,address));
    assert(!RtlIpv6AddressToStringExW(address,3,0x5000,output,&capacity));
    const char *expected="[fe80::1%3]:80";
    for(size_t i=0;i<=strlen(expected);i++)assert(output[i]==(unsigned char)expected[i]);
    WCHAR bad[]={'1',':',':','2',':',':','3',0};
    assert(RtlIpv6StringToAddressW(bad,NULL,address)==STATUS_INVALID_PARAMETER);
    assert(RtlIpv6StringToAddressW(NULL,NULL,address)==STATUS_INVALID_PARAMETER);
}
static void fragments(void)
{
    struct ciuki_message m;
    char input[500],output[CIUKI_HELP_URL_MAX];uint32_t token=0,total=0;size_t used=0;
    memset(input,'a',sizeof(input));input[sizeof(input)-1]=0;
    for(unsigned at=0;at<sizeof(input);) {
        unsigned n=sizeof(input)-at;if(n>236)n=236;
        ciuki_help_message(&m,CIUKI_HELP_FETCH,42);ciuki_wh_put32(m.data+12,sizeof(input));ciuki_wh_put32(m.data+16,at);
        memcpy(m.data+20,input+at,n);m.length+=n;
        int done=ciuki_help_fragment(&m,CIUKI_HELP_FETCH,&token,&total,&used,output);
        at+=n;assert(done==(at==sizeof(input)));
    }
    assert(used==sizeof(input) && !strcmp(input,output));
    assert(ciuki_help_fragment(&m,CIUKI_HELP_FETCH,&token,&total,&used,output)<0); /* duplicate tail */
    ciuki_help_message(&m,CIUKI_HELP_FETCH,43);m.length=256;
    ciuki_wh_put32(m.data+12,500);memcpy(m.data+20,input,236);
    assert(!ciuki_help_fragment(&m,CIUKI_HELP_FETCH,&token,&total,&used,output));
    ciuki_wh_put32(m.data+16,236);ciuki_wh_put32(m.data+12,499);
    assert(ciuki_help_fragment(&m,CIUKI_HELP_FETCH,&token,&total,&used,output)<0);
    m.fd_count=1;assert(ciuki_help_fragment(&m,CIUKI_HELP_FETCH,&token,&total,&used,output)<0);
}
int main(int argc,char **argv)
{
    assert(argc==2);
    FILE *file=fopen(argv[1],"rb");assert(file && !fseek(file,0,SEEK_END));
    long length=ftell(file);assert(length>76 && !fseek(file,0,SEEK_SET));
    unsigned char *data=malloc((size_t)length),*changed=malloc((size_t)length);assert(data && changed);
    assert(fread(data,1,(size_t)length,file)==(size_t)length);fclose(file);
    assert(ciuki_chm_keywords(data,(size_t)length,keyword,NULL));assert(records==3 && links==3 && aliases==1);
    for(size_t i=0;i<(size_t)length;i++)assert(!ciuki_chm_keywords(data,i,keyword,NULL));
    memcpy(changed,data,(size_t)length);ciuki_wh_put32(changed+76+8,0);
    assert(!ciuki_chm_keywords(changed,(size_t)length,keyword,NULL));
    memcpy(changed,data,(size_t)length);ciuki_wh_put32(changed+44,4);
    assert(!ciuki_chm_keywords(changed,(size_t)length,keyword,NULL));
    memcpy(changed,data,(size_t)length);ciuki_wh_put16(changed+76,2048);
    assert(!ciuki_chm_keywords(changed,(size_t)length,keyword,NULL));
    free(changed);free(data);fragments();ipv6();
    puts("PASS binary CHM KLink/See Also records, truncation/cycle rejection, body protocol and RTL IPv6 text conversions");fflush(stdout);
    return 0;
}
