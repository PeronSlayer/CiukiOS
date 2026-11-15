/* Explicit offsets: native-layout-contract.md and the independent L0 oracle.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "native_layout.h"
#include "native_layout_names.h"
#include "native_folders.h"
#include "path.h"
#include <ciuki/sha256.h>

uint32_t nl_u32(const void *v)
{ const uint8_t *p=v; return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
uint64_t nl_u64(const void *v)
{ const uint8_t *p=v; return nl_u32(p)|(uint64_t)nl_u32(p+4)<<32; }
void nl_put32(void *v,uint32_t x)
{ uint8_t *p=v; for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(x>>(8*i)); }
void nl_put64(void *v,uint64_t x)
{ uint8_t *p=v; nl_put32(p,(uint32_t)x); nl_put32(p+4,(uint32_t)(x>>32)); }
bool nl_zero(const void *v,size_t n)
{ const uint8_t *p=v; unsigned x=0; while(n--) x|=*p++; return !x; }
bool nl_padded(const void *v,size_t n)
{ const uint8_t *p=v; size_t i=0; while(i<n && p[i]) i++; return i<n && nl_zero(p+i,n-i); }
bool nl_text_equal(const char *a,const char *b)
{ size_t n=strlen(a); return n==strlen(b) && !memcmp(a,b,n); }
bool nl_text_has(const char *text,const char *part)
{
    size_t n=strlen(part);
    for(;*text;text++) if(!strncmp(text,part,n)) return true;
    return false;
}
bool nl_login(const char *s,size_t cap)
{
    if(!s || !nl_padded(s,cap) || !*s || strlen(s)>31) return false;
    for(;*s;s++) if(!((*s>='A' && *s<='Z') || (*s>='a' && *s<='z') ||
                      (*s>='0' && *s<='9') || *s=='_' || *s=='-')) return false;
    return true;
}
static bool device(const char *name)
{
    static const char *const names[]={"CON","PRN","AUX","NUL","CONIN$","CONOUT$"};
    char stem[9]; unsigned n=0;
    while(name[n] && name[n]!='.' && n<sizeof(stem)-1) { stem[n]=name[n]; n++; }
    stem[n]=0;
    for(unsigned i=0;i<sizeof(names)/sizeof(*names);i++) if(path_equal(stem,names[i])) return true;
    if(n!=4 || stem[3]<'1' || stem[3]>'9') return false;
    stem[3]=0;
    return path_equal(stem,"COM") || path_equal(stem,"LPT");
}
bool nl_folder_name(const char *s,size_t cap)
{
    if(!s || !nl_padded(s,cap) || !*s || strlen(s)>40 || device(s)) return false;
    for(const char *p=s;*p;p++) if(!((*p>='A' && *p<='Z') || (*p>='a' && *p<='z') ||
        (*p>='0' && *p<='9') || *p=='_' || *p=='-')) return false;
    return true;
}
bool nl_short_name(const uint8_t s[11])
{
    if(!s || s[0]==' ') return false;
    for(unsigned part=0;part<2;part++) {
        bool tail=false;
        for(unsigned i=part?8:0;i<(part?11:8);i++) {
            unsigned c=s[i];
            if(c==' ') { tail=true; continue; }
            bool special=false;
            for(const char *p="$%'-_@~`!()^#&";*p;p++) if(c==(unsigned char)*p) special=true;
            if(tail || !((c>='A' && c<='Z') || (c>='0' && c<='9') || special)) return false;
        }
    }
    char name[13]; unsigned n=0;
    for(unsigned i=0;i<8 && s[i]!=' ';i++) name[n++]=(char)s[i];
    name[n]=0;
    return !device(name);
}
void nl_short_spelling(const uint8_t raw[11],char out[13])
{
    unsigned n=0;
    for(unsigned i=0;i<8 && raw[i]!=' ';i++) out[n++]=(char)raw[i];
    if(raw[8]!=' ') { out[n++]='.'; for(unsigned i=8;i<11 && raw[i]!=' ';i++) out[n++]=(char)raw[i]; }
    out[n]=0;
}
bool nl_path(const char *s,size_t cap,bool empty)
{
    if(!s || !nl_padded(s,cap)) return false;
    if(!*s) return empty;
    if(*s++!='/') return false;
    while(*s) {
        char name[160]; unsigned n=0;
        while(*s && *s!='/') { if(n+1==sizeof(name)) return false; name[n++]=*s++; }
        name[n]=0; uint16_t units[256]; unsigned count;
        if(!n || path_validate_name(name,units,&count) || device(name)) return false;
        if(*s && !*++s) return false;
    }
    return true;
}
bool nl_native_root(const char s[64])
{ return nl_name_native_root(s); }
bool nl_legacy_root(const char s[64])
{
    static const char prefix[]="/Windows/Profiles/";
    if(!s || !nl_padded(s,64) || memcmp(s,prefix,sizeof(prefix)-1)) return false;
    const char *p=s+sizeof(prefix)-1;
    if(*p=='u') {
        if(strlen(++p)!=8) return false;
        for(;*p;p++) if(!((*p>='0' && *p<='9') || (*p>='a' && *p<='f'))) return false;
        return true;
    }
    if(!*p) return false;
    for(;*p;p++) if(*p<'0' || *p>'9') return false;
    return true;
}
static const struct { char magic[5]; unsigned bytes,span; } specs[NL_KINDS]={
    {"CALI",512,368},{"CAFR",512,288},{"CTBL",512,56},
    {"CPOL",512,224},{"CPRJ",512,176},{"CBND",4096,624}
};
static uint32_t crc(const uint8_t *p,size_t n)
{
    uint32_t x=UINT32_MAX;
    for(size_t i=0;i<n;i++) {
        x^=i>=48 && i<52?0:p[i];
        for(unsigned bit=0;bit<8;bit++) x=(x>>1)^(UINT32_C(0xedb88320)&(0u-(x&1)));
    }
    return ~x;
}
static bool identity_equal(const struct nl_identity *a,const struct nl_identity *b)
{ return a->volume==b->volume && a->transaction==b->transaction && a->generation==b->generation; }
static bool uid_valid(uint32_t uid)
{ return uid==500 || uid==501 || (uid>=1000 && uid<UINT32_MAX); }
static int body_valid(enum nl_kind kind,const uint8_t *p)
{
    if(kind==NL_ALLOCATION) {
        if(!uid_valid(nl_u32(p+64)) || nl_u32(p+68)<1 || nl_u32(p+68)>3 ||
            !nl_u64(p+72) || !nl_u64(p+80) || !nl_u64(p+88) || nl_zero(p+96,12) ||
            !nl_login((const char *)p+108,32) || !nl_folder_name((const char *)p+140,41) ||
            !nl_short_name(p+181) || !nl_native_root((const char *)p+192) ||
            (!nl_zero(p+256,64) && !nl_legacy_root((const char *)p+256)) || nl_zero(p+320,32) ||
            !nl_text_equal((const char *)p+192+15,(const char *)p+140)) return -EIO;
        const char *login=(const char *)p+108,*folder=(const char *)p+140;
        if(!nl_text_equal(login,folder)) {
            char fallback[41]={0}; size_t n=strlen(login); memcpy(fallback,login,n); fallback[n++]='-';
            static const char hex[]="0123456789abcdef"; uint32_t uid=nl_u32(p+64);
            for(unsigned i=0;i<8;i++) fallback[n+i]=hex[(uid>>(28-4*i))&15];
            if(!nl_text_equal(folder,fallback)) return -EIO;
        }
    } else if(kind==NL_ALIAS) {
        uint32_t scope=nl_u32(p+424), flags=nl_u32(p+428), uid=nl_u32(p+384);
        if(scope<1 || scope>3 || (flags&~3u) || !nl_folder(nl_u32(p+388)) ||
            !nl_path((const char *)p+64,160,false) || !nl_path((const char *)p+224,160,(flags&1)!=0) ||
            !nl_u64(p+408) || !nl_u64(p+416)) return -EIO;
        if(scope==2 ? (!uid_valid(uid) || !nl_u64(p+392) || !nl_u64(p+400)) :
                     (uid || nl_u64(p+392) || nl_u64(p+400))) return -EIO;
        const char *target=(const char *)p+224;
        if(scope==3 && !(flags&1) && (strncmp(target,"/{profile}",10) || (target[10] && target[10]!='/'))) return -EIO;
        if(scope!=3 && nl_text_has(target,"{profile}")) return -EIO;
    } else if(kind==NL_POLICY) {
        uint32_t scope=nl_u32(p+228), k=nl_u32(p+224);
        if(k>14 || scope<1 || scope>2 || !nl_zero(p+236,4) || !nl_path((const char *)p+64,160,false)) return -EIO;
        if(scope==1 ? (!nl_zero(p+232,56)) :
            ((k!=7 && k!=8) || !nl_u64(p+240) || !nl_u64(p+248) || nl_zero(p+256,32) ||
             (k==7 ? nl_u32(p+232)!=0 : (nl_u32(p+232)!=0 && !uid_valid(nl_u32(p+232)))))) return -EIO;
    } else if(kind==NL_PROJECTION) {
        uint32_t scope=nl_u32(p+72);
        if(!nl_folder(nl_u32(p+68)) || scope<1 || scope>2 || !nl_zero(p+76,4) ||
            (scope==2 ? nl_u32(p+64)!=0 : !uid_valid(nl_u32(p+64))) ||
            !nl_path((const char *)p+80,160,false)) return -EIO;
    } else if(kind==NL_TABLE) {
        bool found=false;
        for(unsigned i=0;i<NL_KINDS;i++) if(i!=NL_TABLE && i!=NL_BUNDLE && !memcmp(p+64,specs[i].magic,4)) found=true;
        if(!found || nl_u32(p+72)!=512 || !nl_zero(p+76,4) || nl_u64(p+80)!=(uint64_t)nl_u32(p+68)*512) return -EIO;
    } else if(kind==NL_BUNDLE) {
        for(unsigned i=0;i<NL_BLOBS;i++) {
            const uint8_t *d=p+64+104*i;
            if(!nl_path((const char *)d,64,false) || nl_zero(d+64,32) || !nl_u64(d+96)) return -EIO;
            for(unsigned j=0;j<i;j++) if(path_equal((const char *)d,(const char *)p+64+104*j)) return -EIO;
        }
    }
    return 0;
}
int nl_record_read(enum nl_kind kind,const void *v,size_t n,const struct nl_identity *expected,struct nl_record *out)
{
    const uint8_t *p=v;
    if((unsigned)kind>=NL_KINDS || !p || !out || n!=specs[kind].bytes) return -EINVAL;
    if(memcmp(p,specs[kind].magic,4) || p[4]!=1 || p[5] || p[6]!=64 || p[7] ||
        nl_u32(p+8)!=n || nl_u32(p+12) || nl_u32(p+52)!=specs[kind].span ||
        !nl_zero(p+56,8) || !nl_zero(p+64+specs[kind].span,n-64-specs[kind].span) || nl_u32(p+48)!=crc(p,n)) return -EIO;
    struct nl_record r={.kind=kind,.data=p,.identity={nl_u64(p+16),nl_u64(p+24),nl_u64(p+32),nl_u64(p+40)}};
    if(!r.identity.sequence || !r.identity.volume || !r.identity.generation ||
        (!r.identity.transaction && kind!=NL_BUNDLE && kind!=NL_TABLE) ||
        (expected && !identity_equal(&r.identity,expected))) return -EIO;
    int e=body_valid(kind,p); if(e) return e;
    *out=r; return 0;
}
int nl_record_build(enum nl_kind kind,const struct nl_identity *id,const void *body,size_t bytes,void *v,size_t cap,size_t *used)
{
    if((unsigned)kind>=NL_KINDS || !id || !v || !body || !used || bytes!=specs[kind].span) return -EINVAL;
    size_t n=specs[kind].bytes; if(cap<n) return -ENOSPC;
    uint8_t *p=v; memset(p,0,n); memcpy(p,specs[kind].magic,4); p[4]=1; p[6]=64;
    nl_put32(p+8,(uint32_t)n); nl_put64(p+16,id->sequence); nl_put64(p+24,id->volume);
    nl_put64(p+32,id->transaction); nl_put64(p+40,id->generation); nl_put32(p+52,(uint32_t)bytes);
    memcpy(p+64,body,bytes); nl_put32(p+48,crc(p,n));
    struct nl_record r; int e=nl_record_read(kind,p,n,id,&r); if(!e) *used=n; return e;
}
int nl_allocation_read(const struct nl_record *r,struct nl_allocation *out)
{
    if(!r || !out || r->kind!=NL_ALLOCATION) return -EINVAL;
    const uint8_t *p=r->data;
    struct nl_allocation a={.identity=r->identity,.uid=nl_u32(p+64),.state=nl_u32(p+68),
        .owner_key=nl_u64(p+72),.owner_generation=nl_u64(p+80),.account_generation=nl_u64(p+88)};
    for(unsigned i=0;i<3;i++) a.sid[i]=nl_u32(p+96+4*i);
    memcpy(a.login,p+108,32); memcpy(a.folder,p+140,41); memcpy(a.short_name,p+181,11);
    memcpy(a.root,p+192,64); memcpy(a.old_root,p+256,64); memcpy(a.account_sha256,p+320,32);
    *out=a; return 0;
}
int nl_allocation_encode(const struct nl_allocation *a,void *p,size_t cap,size_t *used)
{
    if(!a) return -EINVAL;
    uint8_t body[288]={0}; nl_put32(body,a->uid); nl_put32(body+4,a->state);
    nl_put64(body+8,a->owner_key); nl_put64(body+16,a->owner_generation); nl_put64(body+24,a->account_generation);
    for(unsigned i=0;i<3;i++) nl_put32(body+32+4*i,a->sid[i]);
    memcpy(body+44,a->login,32); memcpy(body+76,a->folder,41); memcpy(body+117,a->short_name,11);
    memcpy(body+128,a->root,64); memcpy(body+192,a->old_root,64); memcpy(body+256,a->account_sha256,32);
    return nl_record_build(NL_ALLOCATION,&a->identity,body,sizeof(body),p,cap,used);
}
