/* NE version resources use ANSI keys and byte lengths, with 4-byte
 * alignment relative to the resource. SPDX-License-Identifier: MIT */
#include "internal.h"
static uint16_t u16(const uint8_t *p){return p[0]|(uint16_t)p[1]<<8;}
static uint32_t u32(const uint8_t *p){return u16(p)|(uint32_t)u16(p+2)<<16;}
static int range(uint32_t p,uint32_t n,uint32_t size){return p<=size && n<=size-p;}
static int resource_name(const uint8_t *b,uint32_t table,uint32_t end,unsigned field,unsigned number,const char *name) {
    if(!name)return field==(number|0x8000);
    if(field&0x8000 || !range(table,field+1,end))return 0;
    uint32_t p=table+field,n=b[p++];if(!range(p,n,end))return 0;
    for(unsigned i=0;i<n;i++) {
        unsigned a=b[p+i],c=(uint8_t)name[i];if(!c)return 0;
        if(a>='a' && a<='z')a-=32;if(c>='a' && c<='z')c-=32;if(a!=c)return 0;
    }
    return !name[n];
}
static int ne_resource(const uint8_t *b,uint32_t size,unsigned type,const char *type_name,unsigned id,const char *id_name,const uint8_t **data,uint32_t *bytes) {
    if(!b || !data || !bytes || size<64 || u16(b)!=0x5a4d)return 0;
    uint32_t ne=u32(b+60);
    if(!range(ne,64,size) || u16(b+ne)!=0x454e)return 0;
    uint32_t start=u16(b+ne+36),end=u16(b+ne+38);
    if(start<64 || end<start || end-start<2 || !range(ne,end,size))return 0;
    uint32_t p=ne+start,limit=ne+end,shift=u16(b+p);p+=2;
    if(shift>16 || type>0x7fff || id>0x7fff)return 0;
    while(range(p,2,limit)) {
        unsigned t=u16(b+p);if(!t)return 0;
        if(!range(p,8,limit))return 0;
        unsigned count=u16(b+p+2);p+=8;
        if(count>(limit-p)/12)return 0;
        for(unsigned i=0;i<count;i++,p+=12)if(resource_name(b,ne+start,limit,t,type,type_name) && resource_name(b,ne+start,limit,u16(b+p+6),id,id_name)) {
            uint32_t offset=(uint32_t)u16(b+p)<<shift,n=(uint32_t)u16(b+p+2)<<shift;
            if(!range(offset,n,size))return 0;
            *data=b+offset;*bytes=n;return 1;
        }
    }
    return 0;
}
int w16ui_ne_resource(const uint8_t *b,uint32_t size,unsigned type,unsigned id,const uint8_t **data,uint32_t *bytes) {
    return ne_resource(b,size,type,0,id,0,data,bytes);
}
struct block {uint32_t end,value,children;uint16_t length;};
static int block(const uint8_t *b,uint32_t p,uint32_t end,struct block *out) {
    if(!range(p,5,end))return 0;
    unsigned size=u16(b+p),value=u16(b+p+2);
    if(size<5 || !range(p,size,end))return 0;
    end=p+size;p+=4;
    while(p<end && b[p])p++;
    if(p==end)return 0;
    p=(p+4)&~3u;
    if(!range(p,value,end))return 0;
    *out=(struct block){end,p,(p+value+3)&~3u,(uint16_t)value};return 1;
}
static unsigned lower(unsigned c){return c>='A' && c<='Z'?c+32:c;}
static void put16(uint8_t *p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static uint8_t ansi(uint16_t c) {
    static const uint16_t cp1252[]={0x20ac,0x81,0x201a,0x192,0x201e,0x2026,0x2020,0x2021,
        0x2c6,0x2030,0x160,0x2039,0x152,0x8d,0x17d,0x8f,0x90,0x2018,0x2019,0x201c,
        0x201d,0x2022,0x2013,0x2014,0x2dc,0x2122,0x161,0x203a,0x153,0x9d,0x17e,0x178};
    if(c<128 || (c>=160 && c<256))return (uint8_t)c;
    for(unsigned i=0;i<32;i++)if(cp1252[i]==c)return (uint8_t)(128+i);
    return '?';
}
/* A PE Unicode tree is converted as a whole, so VerQueryValue returns a
 * pointer inside the original guest block, never a native scratch pointer. */
static int pe_block(const uint8_t *in,unsigned p,unsigned end,uint8_t *out,unsigned cap,
                    unsigned *at,unsigned depth) {
    if(depth==32 || !range(p,8,end))return 0;
    unsigned bytes=u16(in+p),length=u16(in+p+2),type=u16(in+p+4),start=*at;
    if(bytes<8 || !range(p,bytes,end) || type>1 || !range(start,4,cap))return 0;
    end=p+bytes;p+=6;*at+=4;
    while(range(p,2,end)) {
        uint16_t c=u16(in+p);p+=2;
        if(*at>=cap)return 0;out[(*at)++]=ansi(c);if(!c)break;
    }
    if(p<2 || u16(in+p-2))return 0;
    p=(p+3)&~3u;*at=(*at+3)&~3u;
    unsigned value_bytes=type?length*2:length;
    if(!range(p,value_bytes,end) || !range(*at,length,cap))return 0;
    if(type)for(unsigned i=0;i<length;i++)out[(*at)++]=ansi(u16(in+p+i*2));
    else for(unsigned i=0;i<length;i++)out[(*at)++]=in[p+i];
    p=(p+value_bytes+3)&~3u;
    while(p<end) {
        if(end-p<8) {for(unsigned i=p;i<end;i++)if(in[i])return 0;break;}
        *at=(*at+3)&~3u;
        unsigned child=u16(in+p);
        if(!child || !pe_block(in,p,end,out,cap,at,depth+1))return 0;
        p=(p+child+3)&~3u;
    }
    if(*at-start>65535 || *at>cap)return 0;
    put16(out+start,*at-start);put16(out+start+2,length);return 1;
}
int w16ui_version_ansi(const uint8_t *input,uint32_t size,uint8_t *out,uint32_t cap,uint32_t *bytes) {
    unsigned at=0;
    if(out)for(uint32_t i=0;i<cap;i++)out[i]=0;
    if(!input || !out || !bytes || size<8 || u16(input)>size || !pe_block(input,0,u16(input),out,cap,&at,0))return 0;
    *bytes=at;return 1;
}
static int key(const uint8_t *b,uint32_t p,uint32_t end,const char *path,uint32_t n) {
    if(!range(p,n+1,end) || b[p+n])return 0;
    for(unsigned i=0;i<n;i++)if(lower(b[p+i])!=lower((uint8_t)path[i]))return 0;
    return 1;
}
int w16ui_version_query(const uint8_t *b,uint32_t size,const char *path,uint32_t *offset,uint16_t *length) {
    if(!b || !path || !offset || !length)return 0;
    struct block current;
    if(!block(b,0,size,&current))return 0;
    unsigned levels=0;
    while(*path) {
        if(*path=='\\'){path++;continue;}
        if(++levels>32)return 0;
        const char *part=path;while(*path && *path!='\\')path++;
        uint32_t n=(uint32_t)(path-part),p=current.children;int found=0;
        while(p<current.end) {
            struct block child;
            if(!block(b,p,current.end,&child))return 0;
            if(key(b,p+4,child.value,part,n)){current=child;found=1;break;}
            p=(child.end+3)&~3u;
        }
        if(!found)return 0;
    }
    *offset=current.value;*length=current.length;return 1;
}
int w16ui_version_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,
                         struct w16ui_scope *s,uintptr_t *out) {
    *out=0;
    if(e->ordinal==2 || e->ordinal==3) {
        const char *path=w16ui_scope_string(c,s,a[0],0);
        if(!path)return 0;
        if(!c->ops.file_image)return w16ui_fail(c,50,"win16-version-file-image-unbound");
        const uint8_t *image,*data;uint32_t size,bytes,offset=0;
        if(!c->ops.file_image(c->opaque,path,&image,&size))return 1;
        if(e->ordinal==3 && a[3]) {
            offset=a[3];if(offset>size)return 1;bytes=size-offset;data=image+offset;
        } else {
            const char *type_name=a[1]>>16?w16ui_scope_string(c,s,a[1],0):0;
            const char *id_name=a[2]>>16?w16ui_scope_string(c,s,a[2],0):0;
            if(((a[1]>>16) && !type_name) || ((a[2]>>16) && !id_name))return 0;
            if(!ne_resource(image,size,type_name?0:a[1],type_name,id_name?0:a[2],id_name,&data,&bytes))return 1;
            offset=(uint32_t)(data-image);
        }
        if(e->ordinal==2){*out=bytes;return !a[3] || w16ui_write(c,a[3],&offset,4);}
        if(bytes>a[4])bytes=a[4];*out=bytes;return w16ui_write_huge(c,a[5],data,bytes);
    }
    if(e->ordinal==8 || e->ordinal==9) {
        unsigned strings=e->ordinal==8?3:5;
        const char *text[5]={0};
        for(unsigned i=0;i<strings;i++) {
            text[i]=w16ui_scope_string(c,s,a[i+1],0);
            if(a[i+1] && !text[i])return 0;
        }
        unsigned index=e->ordinal==8?4:6;
        uint16_t capacity;uint32_t count;
        if(!w16ui_read(c,a[index+1],&capacity,2))return 0;
        count=capacity;char *first=w16ui_scope_block(c,s,count);
        if(!first)return 0;
        if(e->ordinal==9 && capacity && !w16ui_read(c,a[index],first,capacity))return 0;
        uintptr_t address=c->ops.resolve(c->opaque,"version.dll",e->ordinal==8?"VerFindFileA":"VerInstallFileA");
        if(!address)return w16ui_fail(c,127,"win16-version-native-export-missing");
        if(e->ordinal==8) {
            uint16_t second_capacity;if(!w16ui_read(c,a[7],&second_capacity,2))return 0;
            uint32_t second_count=second_capacity;char *second=w16ui_scope_block(c,s,second_count);if(!second)return 0;
            typedef uint32_t (W32API *fn)(unsigned,const char *,const char *,const char *,char *,uint32_t *,char *,uint32_t *);
            *out=((fn)address)(a[0],text[0],text[1],text[2],first,&count,second,&second_count);
            uint16_t returned=(uint16_t)(second_count>65535?65535:second_count);
            if(!w16ui_write(c,a[7],&returned,2) || (second_capacity && !w16ui_write(c,a[6],second,second_count<second_capacity?second_count:second_capacity)))return 0;
        } else {
            typedef uint32_t (W32API *fn)(unsigned,const char *,const char *,const char *,const char *,const char *,char *,uint32_t *);
            *out=((fn)address)(a[0],text[0],text[1],text[2],text[3],text[4],first,&count);
        }
        uint16_t returned=(uint16_t)(count>65535?65535:count);
        return w16ui_write(c,a[index+1],&returned,2) && (!capacity || w16ui_write(c,a[index],first,count<capacity?count:capacity));
    }
    if(e->ordinal==10) {
        char *buffer=w16ui_scope_block(c,s,a[2]);if(!buffer)return 0;
        uintptr_t address=c->ops.resolve(c->opaque,"kernel32.dll","VerLanguageNameA");
        if(!address)return w16ui_fail(c,127,"win16-version-native-export-missing");
        typedef uint32_t (W32API *fn)(uint32_t,char *,uint32_t);
        *out=((fn)address)(a[0],buffer,a[2]);
        return !a[2] || w16ui_write(c,a[1],buffer,a[2]);
    }
    if(e->ordinal==11) {
        uint16_t bytes;
        if(!w16ui_read(c,a[0],&bytes,2))return 0;
        uint8_t *data=w16ui_scope_block(c,s,bytes);
        const char *path=w16ui_scope_string(c,s,a[1],0);
        if(!data || !path || !w16ui_read(c,a[0],data,bytes))return 0;
        uint32_t offset;uint16_t length;
        if(!w16ui_version_query(data,bytes,path,&offset,&length))return 1;
        if(offset>65535u-(a[0]&65535))return w16ui_fail(c,487,"win16-version-pointer-overflow");
        uint32_t p=a[0]+offset;
        if(!w16ui_write(c,a[2],&p,4) || (a[3] && !w16ui_write(c,a[3],&length,2)))return 0;
        *out=1;return 1;
    }
    if(e->ordinal==6 || e->ordinal==7) {
        const char *path=w16ui_scope_string(c,s,a[0],0);const uint8_t *data;uint32_t bytes;
        if(!path)return 0;
        int found=c->ops.file_resource && c->ops.file_resource(c->opaque,path,16,1,&data,&bytes);
        if(!found && e->ordinal==6) {
            /* Preserve the round-1 PE size query. Native version.dll owns
             * PE lookup; it cannot interpret an ANSI NE resource tree. */
            uintptr_t address=c->ops.resolve?c->ops.resolve(c->opaque,"version.dll","GetFileVersionInfoSizeA"):0;
            if(address) {
                uint32_t ignored=0;
                typedef uint32_t (W32API *fn)(const char *,uint32_t *);
                *out=((fn)address)(path,&ignored);
                return !a[1] || w16ui_write(c,a[1],&ignored,4);
            }
        }
        if(!found && e->ordinal==7) {
            uintptr_t size_address=c->ops.resolve(c->opaque,"version.dll","GetFileVersionInfoSizeA");
            uintptr_t get_address=c->ops.resolve(c->opaque,"version.dll","GetFileVersionInfoA");
            if(!size_address || !get_address)return w16ui_fail(c,127,"win16-version-native-export-missing");
            typedef uint32_t (W32API *size_fn)(const char *,uint32_t *);
            typedef int (W32API *get_fn)(const char *,uint32_t,uint32_t,void *);
            uint32_t ignored=0,count=((size_fn)size_address)(path,&ignored);
            if(!count)return 1;
            if(count>131080 || !c->ops.allocate || !c->ops.release)return w16ui_fail(c,8,"win16-version-block-size");
            uint8_t *raw=c->ops.allocate(c->opaque,count),*converted=c->ops.allocate(c->opaque,count);
            if(!raw || !converted){if(raw)c->ops.release(c->opaque,raw);if(converted)c->ops.release(c->opaque,converted);return w16ui_fail(c,8,"win16-version-allocation");}
            int ok=((get_fn)get_address)(path,0,count,raw);
            uint32_t converted_bytes=0;
            if(ok)ok=w16ui_version_ansi(raw,count,converted,count,&converted_bytes);
            if(ok){*out=converted_bytes<a[2]?converted_bytes:a[2];ok=w16ui_write_huge(c,a[3],converted,(uint32_t)*out);}
            c->ops.release(c->opaque,raw);c->ops.release(c->opaque,converted);return ok;
        }
        if(!found)return c->ops.file_resource?1:w16ui_fail(c,50,"win16-version-file-resources-unbound");
        if(e->ordinal==6) {
            uint32_t zero=0;
            if(a[1] && !w16ui_write(c,a[1],&zero,4))return 0;
            *out=bytes;return 1;
        }
        if(bytes>a[2])bytes=a[2];
        if(bytes && !w16ui_write_huge(c,a[3],data,bytes))return 0;
        *out=bytes;return 1;
    }
    return w16ui_fail(c,50,"win16-version-export");
}
