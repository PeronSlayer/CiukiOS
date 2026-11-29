/* fx-ndis round 21: the sealed NdisWriteConfiguration record (config_store.h).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "config_store.h"
#include "package.h"
#include <ciuki/sha256.h>
#define CONFIG_MAGIC 0x4643444eu /* "NDCF" */
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0]|p[1]<<8); }
static void put32(uint8_t *p,uint32_t v) { p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24); }
static void put16(uint8_t *p,uint16_t v) { p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8); }
static size_t text_length(const char *s,size_t cap)
{ size_t n=0;while(n<cap && s[n]) n++;return n; }
int ndis_config_encode(uint8_t *out,size_t cap,uint32_t sequence,const uint8_t seal[32],
                       int (*next)(void *,unsigned,struct ndis_config_entry *),void *ctx,size_t *bytes)
{
    if(!out || !seal || !next || !bytes || cap<NDIS_CONFIG_HEADER+32 || cap>NDIS_CONFIG_RECORD_MAX) return 0;
    size_t at=NDIS_CONFIG_HEADER;uint32_t count=0;struct ndis_config_entry e;
    while(next(ctx,count,&e)) {
        size_t k=e.key?text_length(e.key,NDIS_CONFIG_KEY):NDIS_CONFIG_KEY,n=e.name?text_length(e.name,NDIS_CONFIG_NAME):NDIS_CONFIG_NAME;
        if(k>=NDIS_CONFIG_KEY || n>=NDIS_CONFIG_NAME || (e.bytes && !e.data) ||
           !ndp_value_valid(e.type,e.data,e.bytes)) return 0;
        size_t need=12+k+n+e.bytes;
        if(need>cap-32-at || count==UINT32_MAX) return 0;
        put32(out+at,e.type);put32(out+at+4,e.bytes);put16(out+at+8,(uint16_t)k);put16(out+at+10,(uint16_t)n);
        for(size_t i=0;i<k;i++) out[at+12+i]=(uint8_t)e.key[i];
        for(size_t i=0;i<n;i++) out[at+12+k+i]=(uint8_t)e.name[i];
        for(uint32_t i=0;i<e.bytes;i++) out[at+12+k+n+i]=e.data[i];
        at+=need;count++;
    }
    put32(out,CONFIG_MAGIC);put32(out+4,2);put32(out+8,sequence);put32(out+12,count);
    put32(out+16,(uint32_t)(at-NDIS_CONFIG_HEADER));
    for(unsigned i=0;i<32;i++) out[20+i]=seal[i];
    sha256(out,at,out+at);*bytes=at+32;return 1;
}
static int walk(const uint8_t *in,size_t end,uint32_t version,uint32_t count,int (*each)(void *,const struct ndis_config_entry *),void *ctx)
{
    size_t at=NDIS_CONFIG_HEADER;
    for(uint32_t i=0;i<count;i++) {
        if(end-at<12) return 0;
        uint32_t type=get32(in+at),bytes=get32(in+at+4);size_t k=get16(in+at+8),n=get16(in+at+10);
        if(k>=NDIS_CONFIG_KEY || (!n && version<2) || n>=NDIS_CONFIG_NAME || bytes>end-at-12 || k+n>end-at-12-bytes) return 0;
        const uint8_t *key=in+at+12,*name=key+k,*data=name+n;
        char key_text[NDIS_CONFIG_KEY],name_text[NDIS_CONFIG_NAME];
        for(size_t j=0;j<k;j++) { if(!key[j]) return 0;key_text[j]=(char)key[j]; }
        for(size_t j=0;j<n;j++) { if(!name[j]) return 0;name_text[j]=(char)name[j]; }
        key_text[k]=0;name_text[n]=0;
        if(!ndp_value_valid(type,data,bytes)) return 0;
        struct ndis_config_entry e={key_text,name_text,type,bytes,data};
        if(each && !each(ctx,&e)) return 0;
        at+=12+k+n+bytes;
    }
    return at==end;
}
int ndis_config_decode(const uint8_t *in,size_t bytes,const uint8_t seal[32],uint32_t *sequence,
                       int (*each)(void *,const struct ndis_config_entry *),void *ctx)
{
    if(!in || !seal || bytes<NDIS_CONFIG_HEADER+32 || bytes>NDIS_CONFIG_RECORD_MAX ||
       get32(in)!=CONFIG_MAGIC || get32(in+4)<1 || get32(in+4)>2 || get32(in+16)!=bytes-32-NDIS_CONFIG_HEADER) return 0;
    for(unsigned i=0;i<32;i++) if(in[20+i]!=seal[i]) return 0;
    uint8_t digest[32];sha256(in,bytes-32,digest);
    for(unsigned i=0;i<32;i++) if(digest[i]!=in[bytes-32+i]) return 0;
    uint32_t count=get32(in+12),version=get32(in+4);
    if(!walk(in,bytes-32,version,count,0,0)) return 0;   /* the whole record first */
    if(sequence) *sequence=get32(in+8);
    return walk(in,bytes-32,version,count,each,ctx);
}
/* fx-ndis round 22 (lead decision 4): a driver update keeps the written
 * values, as Windows keeps the adapter's instance key across an update. The
 * record is validated whole under the previous package's seal, then bound to
 * the new package's seal (header seal and digest rewritten in place); the
 * sequence and every entry are kept byte for byte. */
int ndis_config_reseal(uint8_t *record,size_t bytes,const uint8_t old_seal[32],const uint8_t new_seal[32])
{
    if(!record || !new_seal || !ndis_config_decode(record,bytes,old_seal,0,0,0)) return 0;
    for(unsigned i=0;i<32;i++) record[20+i]=new_seal[i];
    sha256(record,bytes-32,record+bytes-32);return 1;
}
