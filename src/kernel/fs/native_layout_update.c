/* Strict revision-1 cup=3 reader; no ordinary update file-list authority.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include "fs_port.h"
#include "native_layout_update.h"
#include <ciuki/update.h>
static const char *const keys[]={"cup","version","created","base_image_sha256","base_identity","target_identity",
    "capability","layout_schema","layout_from","layout_to","recovery_floor","bridge_sha256","recovery_sha256",
    "system_volume","account_generation","owner_generation","plan_sha256","operation"};
static bool equal(const char *s,size_t n,const char *literal)
{ return strlen(literal)==n && !memcmp(s,literal,n); }
static bool copy(char *out,size_t capacity,const char *s,size_t n)
{ if(!n || n>=capacity) return false; memcpy(out,s,n); out[n]=0; return true; }
static bool hex(const char *s,size_t n,uint8_t *out,size_t bytes,bool nonzero)
{
    if(n!=2*bytes) return false;
    unsigned any=0;
    for(size_t i=0;i<bytes;i++) {
        unsigned pair=0;
        for(unsigned j=0;j<2;j++) {
            unsigned c=(unsigned char)s[2*i+j];
            if(c>='0' && c<='9') c-='0';
            else if(c>='a' && c<='f') c=c-'a'+10;
            else return false;
            pair=(pair<<4)|c;
        }
        out[i]=(uint8_t)pair; any|=pair;
    }
    return any || !nonzero;
}
static bool decimal(const char *s,size_t n,uint64_t *out)
{
    if(!n || *s<'1' || *s>'9') return false;
    uint64_t x=0;
    for(size_t i=0;i<n;i++) {
        unsigned c=(unsigned char)s[i]; if(c<'0' || c>'9') return false;
        c-='0'; if(x>(UINT64_MAX-c)/10) return false;
        x=x*10+c;
    }
    *out=x; return true;
}
static unsigned digits(const char *s,unsigned n)
{
    unsigned v=0;
    for(unsigned i=0;i<n;i++) { if(s[i]<'0' || s[i]>'9') return UINT32_MAX; v=v*10+(unsigned)(s[i]-'0'); }
    return v;
}
static bool timestamp(const char *s,size_t n)
{
    if(n!=20 || s[4]!='-' || s[7]!='-' || s[10]!='T' || s[13]!=':' || s[16]!=':' || s[19]!='Z') return false;
    unsigned y=digits(s,4),m=digits(s+5,2),d=digits(s+8,2);
    if(!y || y>9999 || !m || m>12 || !d) return false;
    static const unsigned days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    unsigned last=days[m-1]+(m==2 && !(y%4) && ((y%100) || !(y%400)));
    return d<=last && digits(s+11,2)<24 && digits(s+14,2)<60 && digits(s+17,2)<60;
}
int nl_migration_parse(const char *text,size_t n,struct nl_migration_request *out)
{
    if(!text || !out || !n || n>262144 || text[n-1]!='\n') return -FS_EINVAL;
    struct nl_migration_request r={0}; size_t at=0;
    for(unsigned row=0;row<sizeof(keys)/sizeof(*keys);row++) {
        size_t end=at; while(end<n && text[end]!='\n') {
            if((unsigned char)text[end]<32 || (unsigned char)text[end]>126) return -FS_EINVAL;
            end++;
        }
        size_t k=strlen(keys[row]);
        if(end==n || end-at<=k+1 || memcmp(text+at,keys[row],k) || text[at+k]!='=') return -FS_EINVAL;
        const char *s=text+at+k+1; size_t len=end-at-k-1; bool ok=false;
        switch(row) {
        case 0: ok=equal(s,len,"3"); break;
        case 1: ok=copy(r.version,sizeof(r.version),s,len); for(size_t i=0;ok && i<len;i++) if(s[i]==' ') ok=false; break;
        case 2: ok=timestamp(s,len) && copy(r.created,sizeof(r.created),s,len); break;
        case 3: { uint8_t digest[32]; ok=(equal(s,len,"unknown") || hex(s,len,digest,32,false)) && copy(r.base_image,sizeof(r.base_image),s,len); break; }
        case 4: ok=hex(s,len,r.identity,32,true); break;
        case 5: { uint8_t digest[32]; ok=hex(s,len,digest,32,true) && !memcmp(digest,r.identity,32); break; }
        case 6: ok=equal(s,len,"layout-migration=nlm1"); break;
        case 7: case 9: case 10: ok=equal(s,len,"1"); break;
        case 8: ok=equal(s,len,"0"); break;
        case 11: ok=hex(s,len,r.bridge,32,true); break;
        case 12: ok=hex(s,len,r.recovery,32,true); break;
        case 13: { uint8_t bytes[8]; ok=hex(s,len,bytes,8,true); if(ok) for(unsigned i=0;i<8;i++) r.volume=(r.volume<<8)|bytes[i]; break; }
        case 14: ok=decimal(s,len,&r.accounts); break;
        case 15: ok=decimal(s,len,&r.owners); break;
        case 16: ok=hex(s,len,r.plan,32,true); break;
        case 17: ok=equal(s,len,"profile-layout-v1"); break;
        }
        if(!ok) return -FS_EINVAL;
        at=end+1;
    }
    if(at!=n) return -FS_EINVAL;
    *out=r; return 0;
}
int nl_migration_match(const struct nl_migration_request *r,const struct nl_migration_request *measured)
{
    if(!r || !measured) return -FS_EINVAL;
    if(r->volume!=measured->volume || r->accounts!=measured->accounts || r->owners!=measured->owners ||
       strncmp(r->version,measured->version,sizeof(r->version)) || strncmp(r->base_image,measured->base_image,sizeof(r->base_image)) ||
       memcmp(r->identity,measured->identity,32) || memcmp(r->bridge,measured->bridge,32) ||
       memcmp(r->recovery,measured->recovery,32) || memcmp(r->plan,measured->plan,32)) return -ESTALE;
    return 0;
}
int nl_migration_authenticate(const char *text,size_t bytes,const uint8_t *signature,size_t signature_bytes,
                              const struct nl_migration_request *measured,struct nl_migration_request *out)
{
    if(!text || !signature || !measured || !out || !bytes || bytes>UPDATE_MANIFEST_MAX ||
       !signature_bytes || signature_bytes>UPDATE_SIGNATURE_MAX) return -FS_EINVAL;
    int e=update_verify_signature((const uint8_t *)text,bytes,signature,signature_bytes);
    struct nl_migration_request request={0};
    if(!e) e=nl_migration_parse(text,bytes,&request);
    if(!e) e=nl_migration_match(&request,measured);
    if(!e) *out=request;
    return e;
}
