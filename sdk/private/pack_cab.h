/* Authored bounded CAB source reader; included after stream primitives.
 * Private installer mechanism. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PRIVATE_PACK_CAB_H
#define CIUKI_PRIVATE_PACK_CAB_H
#include "ndis_names.h"
/* Source selectors retain their existing ASCII syntax. Cabinet names never
 * authorize a destination or another media open. */
static inline unsigned ciuki_pack_name_char(unsigned c)
{ return c=='\\'?'/':c>='A' && c<='Z'?c+32:c; }
static inline int ciuki_pack_member_valid(const char *name)
{
    unsigned component=0,total=0;
    if(!name || !*name) return 0;
    for(;*name;name++,total++) {
        unsigned c=(unsigned char)*name;
        if(total>=191) return 0;
        if(c=='/' || c=='\\') { if(!component) return 0;component=0; }
        else {
            if(!((c>='a' && c<='z') || (c>='A' && c<='Z') ||
                 (c>='0' && c<='9') || c=='_' || c=='-' || c=='.') ||
               (!component && c=='.') || component>=63) return 0;
            component++;
        }
        if(c=='.' && (!name[1] || name[1]=='/' || name[1]=='\\')) return 0;
    }
    return component!=0;
}
/* CFFILE attribute 0x80 identifies UTF-8. Do not guess a legacy cabinet code
 * page: unflagged names still require ASCII. This scalar reader rejects short,
 * overlong, surrogate and out-of-range sequences without replacement. */
static inline uint32_t ciuki_pack_cab_scalar(const char **name,int utf8)
{
    const uint8_t *p=(const uint8_t *)*name;uint32_t c=*p++,minimum;unsigned n;
    if(c<128) { *name=(const char *)p;return c=='\\'?'/':c; }
    if(!utf8) return UINT32_MAX;
    if(c>=0xc2 && c<=0xdf) { c&=31;n=1;minimum=128; }
    else if(c>=0xe0 && c<=0xef) { c&=15;n=2;minimum=2048; }
    else if(c>=0xf0 && c<=0xf4) { c&=7;n=3;minimum=65536; }
    else return UINT32_MAX;
    while(n--) { if((*p&192)!=128) return UINT32_MAX;c=(c<<6)|(*p++&63); }
    if(c<minimum || c>0x10ffff || (c>=0xd800 && c<=0xdfff)) return UINT32_MAX;
    *name=(const char *)p;return c;
}
static inline int ciuki_pack_cab_name_valid(const char *name,int utf8)
{
    const char *start=name;unsigned component=0;uint32_t last=0;
    if(!name || !*name) return 0;
    while(*name) {
        uint32_t c=ciuki_pack_cab_scalar(&name,utf8);
        if(c==UINT32_MAX || name-start>191) return 0;
        if(c=='/') {
            if(!component || last=='.' || last==' ') return 0;
            component=0;
        } else {
            if(c<32 || c==127 || c=='<' || c=='>' || c==':' || c=='"' || c=='|' ||
               c=='?' || c=='*' || (!component && c=='.') || ++component>63) return 0;
        }
        last=c;
    }
    return component && last!='.' && last!=' ';
}
static inline int ciuki_pack_member_equal(const char *a,const char *b,int utf8)
{
    while(*a && *b) {
        uint32_t x=ciuki_pack_name_char((uint8_t)*a++),y=ciuki_pack_cab_scalar(&b,utf8);
        if(y==UINT32_MAX || y>UINT16_MAX || cu_unicode_upper((uint16_t)x)!=cu_unicode_upper((uint16_t)y)) return 0;
    }
    return !*a && !*b;
}
/* SetupAPI requests a source filename, independently of its destination. A
 * bare selector matches a member's basename; an explicit relative selector
 * remains exact. The complete table must contain exactly one match, even
 * when a root member and a nested member have the same basename. */
static inline int ciuki_pack_member_matches(const char *selector,const char *name,int utf8)
{
    int relative=0;
    for(const char *p=selector;*p;p++) if(*p=='/' || *p=='\\') { relative=1;break; }
    if(!relative)
        for(const char *p=name;*p;p++) if(*p=='/' || *p=='\\') name=p+1;
    return ciuki_pack_member_equal(selector,name,utf8);
}
/* Private source-list notation: archive.cab/relative-member. Existing source
 * entries remain bounded relative paths; split before any namespace open. */
static inline int ciuki_pack_source_path(const char *source,char archive[192],const char **member)
{
    *member=NULL;size_t n=strlen(source);if(!n || n>=192) return -1;
    for(size_t i=0;i+4<n;i++) if(source[i]=='.' &&
        ciuki_pack_name_char((unsigned char)source[i+1])=='c' &&
        ciuki_pack_name_char((unsigned char)source[i+2])=='a' &&
        ciuki_pack_name_char((unsigned char)source[i+3])=='b' &&
        (source[i+4]=='/' || source[i+4]=='\\')) {
        if(!ciuki_pack_member_valid(source+i+5)) return -1;
        memcpy(archive,source,i+4);archive[i+4]=0;*member=source+i+5;return 1;
    }
    memcpy(archive,source,n+1);return 0;
}
static inline int ciuki_pack_cab_read(struct ciuki_pack_stream *s,uint32_t at,void *out,uint32_t bytes)
{ return at>s->source_bytes || bytes>s->source_bytes-at?-1:s->read(s->reader,at,out,bytes); }
/* CAB XORs little-endian words, but a final 1..3-byte tail is big-endian.
 * Read chunks divisible by four so an I/O boundary cannot alter that tail. */
static inline int ciuki_pack_cab_checksum(struct ciuki_pack_stream *s,uint32_t at,uint32_t bytes,uint32_t *sum)
{
    while(bytes) {
        uint32_t n=bytes>sizeof(s->input)?(uint32_t)sizeof(s->input):bytes;
        if(ciuki_pack_cab_read(s,at,s->input,n)) return -1;
        uint32_t i=0;for(;i+4<=n;i+=4) *sum^=ciuki_pack_u32(s->input+i);
        uint32_t tail=0;for(;i<n;i++) tail=(tail<<8)|s->input[i];*sum^=tail;
        at+=n;bytes-=n;
    }
    /* The checksum scratch overwrites the byte reader's cache. */
    s->available=0;return 0;
}
struct ciuki_pack_cab_output {
    ciuki_pack_write write;void *ctx;uint32_t at,skip,bytes,written;
};
static inline int ciuki_pack_cab_write(void *ctx,const void *data,uint32_t bytes)
{
    struct ciuki_pack_cab_output *o=ctx;
    uint32_t begin=o->at>o->skip?o->at:o->skip,end=o->at+bytes;
    if(end>o->skip+o->bytes) end=o->skip+o->bytes;
    if(end>begin) {
        if(o->write(o->ctx,(const uint8_t *)data+begin-o->at,end-begin)) return -1;
        o->written+=end-begin;
    }
    o->at+=bytes;return 0;
}
#include "pack_lzx.h"
static inline int ciuki_pack_cab_copy(struct ciuki_pack_stream *s,ciuki_pack_write write,void *ctx)
{
    if((s->folders[s->cab_folder].codec&15u)==3) return ciuki_pack_cab_lzx(s,write,ctx);
    unsigned f=s->cab_folder;uint32_t at=s->folders[f].at,selected=s->bytes;
    struct ciuki_pack_cab_output out={write,ctx,0,s->cab_skip,selected,0};
    s->bytes=s->folders[f].bytes;s->window_at=s->used=s->produced=0;
    memset(s->window,0,sizeof(s->window));
    int result=-1;
    for(unsigned block=0;block<s->folders[f].blocks;block++) {
        uint8_t h[8];if(ciuki_pack_cab_read(s,at,h,8)) goto done;
        uint32_t size=ciuki_pack_u16(h+4),plain=ciuki_pack_u16(h+6),sum=0;
        at+=8+s->cab_reserve;
        if(!size || size>38912 || !plain || plain>32768 || at>s->source_bytes || size>s->source_bytes-at ||
           plain>s->bytes-s->produced) goto done;
        if(ciuki_pack_u32(h) && (ciuki_pack_cab_checksum(s,at,size,&sum) ||
           (sum^ciuki_pack_u32(h+4))!=ciuki_pack_u32(h))) goto done;
        s->at=at;s->end=at+size;s->available=s->bit_count=0;
        uint32_t start=s->produced;
        if(s->folders[f].codec==1) {
            uint8_t a,b;
            if(ciuki_pack_byte(s,&a) || ciuki_pack_byte(s,&b) || a!='C' || b!='K' ||
               ciuki_pack_deflate(s,start,ciuki_pack_cab_write,&out)) goto done;
        } else {
            if(size!=plain) goto done;
            for(unsigned i=0;i<size;i++) {
                uint8_t byte;if(ciuki_pack_byte(s,&byte) || ciuki_pack_emit(s,byte,ciuki_pack_cab_write,&out)) goto done;
            }
        }
        if(s->produced-start!=plain) goto done;
        at+=size;
    }
    if(at!=s->folders[f].end || s->produced!=s->bytes ||
       (s->used && ciuki_pack_cab_write(&out,s->output,s->used)) || out.written!=selected) goto done;
    result=0;
done:
    s->bytes=selected;s->used=0;return result;
}
static inline int ciuki_pack_cab_init(struct ciuki_pack_stream *s,const char *member)
{
    uint8_t h[40];if(ciuki_pack_cab_read(s,0,h,36)) return -1;
    uint32_t files_at=ciuki_pack_u32(h+16),folders=ciuki_pack_u16(h+26),files=ciuki_pack_u16(h+28);
    unsigned flags=ciuki_pack_u16(h+30),folder_reserve=0;uint32_t at=36;
    if(ciuki_pack_u32(h+4) || ciuki_pack_u32(h+12) || ciuki_pack_u32(h+20) ||
       ciuki_pack_u32(h+8)!=s->source_bytes || h[24]!=3 || h[25]!=1 ||
       !folders || folders>32 || !files || files>4096 || (flags&~4u) ||
       (member?!ciuki_pack_member_valid(member):files!=1)) return -1;
    if(flags&4) {
        if(ciuki_pack_cab_read(s,at,h,4)) return -1;
        at+=4+ciuki_pack_u16(h);folder_reserve=h[2];s->cab_reserve=h[3];
    }
    if(at>s->source_bytes || folders*(8+folder_reserve)>s->source_bytes-at) return -1;
    uint32_t table_end=at+folders*(8+folder_reserve),data_start=s->source_bytes;
    if(files_at<table_end || files_at>=s->source_bytes) return -1;
    for(unsigned i=0;i<folders;i++,at+=8+folder_reserve) {
        if(ciuki_pack_cab_read(s,at,h,8)) return -1;
        uint32_t pos=ciuki_pack_u32(h);unsigned blocks=ciuki_pack_u16(h+4),codec=ciuki_pack_u16(h+6);
        unsigned method=codec&15u,window_bits=codec>>8;
        if(pos<files_at || pos>=s->source_bytes || !blocks ||
           (method==3?(codec&0xe0f0u) || window_bits<15 || window_bits>21:codec>1)) return -1;
        s->folders[i].at=pos;s->folders[i].blocks=(uint16_t)blocks;s->folders[i].codec=(uint16_t)codec;
        if(pos<data_start) data_start=pos;
        uint32_t decoded=0;
        for(unsigned block=0;block<blocks;block++) {
            if(ciuki_pack_cab_read(s,pos,h,8)) return -1;
            unsigned size=ciuki_pack_u16(h+4),plain=ciuki_pack_u16(h+6);
            if(!size || size>38912 || !plain || plain>32768 || (codec==0 && size!=plain) ||
               decoded>CIUKI_PACK_FILE_LIMIT-plain || (method==3 && block+1<blocks && plain!=32768)) return -1;
            decoded+=plain;
            pos+=8;
            if(pos>s->source_bytes || s->cab_reserve>s->source_bytes-pos) return -1;
            pos+=s->cab_reserve;
            if(size>s->source_bytes-pos) return -1;pos+=size;
        }
        s->folders[i].end=pos;s->folders[i].bytes=decoded;
        for(unsigned j=0;j<i;j++) if(s->folders[i].at<s->folders[j].end && s->folders[j].at<pos) return -1;
    }
    at=files_at;unsigned found=0;
    for(unsigned i=0;i<files;i++) {
        if(at>data_start || 16>data_start-at || ciuki_pack_cab_read(s,at,h,16)) return -1;
        uint32_t bytes=ciuki_pack_u32(h),offset=ciuki_pack_u32(h+4),f=ciuki_pack_u16(h+8);
        int utf8=(ciuki_pack_u16(h+14)&0x80u)!=0;at+=16;
        if(f>=folders || offset>s->folders[f].bytes || bytes>s->folders[f].bytes-offset) return -1;
        char name[192];unsigned n=0;
        for(;;) {
            if(n==sizeof(name) || at>=data_start || ciuki_pack_cab_read(s,at++,name+n,1)) return -1;
            if(!name[n++]) break;
        }
        if(!ciuki_pack_cab_name_valid(name,utf8)) return -1;
        if(!member || ciuki_pack_member_matches(member,name,utf8)) {
            if(found++ || !bytes) return -1;
            s->cab_folder=f;s->cab_skip=offset;s->cab_bytes=bytes;
        }
    }
    if(!found) return -1;
    s->compressed=6;s->bytes=s->cab_bytes;
    if(ciuki_pack_cab_copy(s,ciuki_pack_count,NULL)) return -1;
    s->produced=s->used=s->available=s->cached=s->bit_byte=s->bit_count=0;
    s->end=s->source_bytes;return 0;
}
#endif
