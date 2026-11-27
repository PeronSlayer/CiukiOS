/* SPDX-License-Identifier: MIT
 * RFC 1952 wrapper around the repository's existing stb DEFLATE compressor.
 * All stb symbols are local; notices: third_party/stb/README.md and LICENSE. */
#include "report.h"
#include "bundle.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#ifdef __clang__
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "../../third_party/stb/stb_image_write.h"
static void put32(unsigned char *p,uint32_t v)
{ for (unsigned i=0;i<4;i++) p[i]=(unsigned char)(v>>(8*i)); }
int hr_gzip(const char *text,size_t size,unsigned char **out,size_t *length)
{
    if (!text || !out || !length || size>HR_FULL_LOG_MAX) return -EINVAL;
    *out=NULL; *length=0;
    int bytes=0;
    unsigned char *z=stbi_zlib_compress((unsigned char *)(uintptr_t)text,(int)size,&bytes,5);
    if (!z) return -ENOMEM;
    if (bytes<6) { free(z); return -EIO; }
    size_t total=(size_t)bytes+12; /* replace 2-byte zlib header/4-byte Adler with 10+8 */
    unsigned char *gz=malloc(total);
    if (!gz) { free(z); return -ENOMEM; }
    const unsigned char header[10]={0x1f,0x8b,8,0,0,0,0,0,0,255}; /* no timestamp, name or host metadata */
    memcpy(gz,header,10); memcpy(gz+10,z+2,(size_t)bytes-6); free(z);
    uint32_t crc=0xffffffffu;
    for (size_t i=0;i<size;i++) {
        crc^=(unsigned char)text[i];
        for (unsigned j=0;j<8;j++) crc=(crc>>1)^(0xedb88320u & (0u-(crc&1u)));
    }
    put32(gz+total-8,~crc); put32(gz+total-4,(uint32_t)size);
    *out=gz; *length=total; return 0;
}

/* fx-testerlogs: sequential ZIP writer (bundle.h). PKWARE APPNOTE 6.3.10:
 * 4.3.7 local file header, 4.3.12 central directory header, 4.3.16 end of
 * central directory record, 4.4.4 general purpose flag (0: no descriptor,
 * names are plain ASCII), 4.4.5 method 0 stored / 8 deflated, 4.4.7 CRC-32.
 * MS-DOS date/time as in the Microsoft FAT specification, section 7. */
static uint32_t crc_table[256];
static int crc_ready;
uint32_t hr_crc32_update(uint32_t crc,const void *data,size_t n)
{
    if (!__atomic_load_n(&crc_ready,__ATOMIC_ACQUIRE)) {
        for (uint32_t i=0;i<256;i++) {
            uint32_t c=i;
            for (unsigned k=0;k<8;k++) c=(c>>1)^(0xedb88320u & (0u-(c&1u)));
            crc_table[i]=c;
        }
        __atomic_store_n(&crc_ready,1,__ATOMIC_RELEASE);
    }
    const unsigned char *p=data; crc=~crc;
    for (size_t i=0;i<n;i++) crc=crc_table[(crc^p[i])&0xffu]^(crc>>8);
    return ~crc;
}
void hr_dos_time(int64_t seconds,uint16_t *date,uint16_t *clock)
{
    /* 315532800: 1980-01-01T00:00:00Z, the first MS-DOS date; 4354819198:
     * 2107-12-31T23:59:58Z, the last. UTC: the tester's zone is not stored. */
    if (seconds<315532800) seconds=315532800;
    if (seconds>4354819198ll) seconds=4354819198ll;
    int64_t days=seconds/86400, rest=seconds%86400;
    /* Civil date from days since 1970-01-01 (H. Hinnant, "chrono-compatible
     * low-level date algorithms", days_from_civil inverse). */
    days+=719468;
    int64_t era=days/146097, doe=days-era*146097;
    int64_t yoe=(doe-doe/1460+doe/36524-doe/146096)/365;
    int64_t year=yoe+era*400, doy=doe-(365*yoe+yoe/4-yoe/100);
    int64_t mp=(5*doy+2)/153, day=doy-(153*mp+2)/5+1, month=mp<10 ? mp+3 : mp-9;
    if (month<=2) year++;
    *date=(uint16_t)(((uint32_t)(year-1980)<<9)|((uint32_t)month<<5)|(uint32_t)day);
    *clock=(uint16_t)(((uint32_t)(rest/3600)<<11)|((uint32_t)(rest%3600/60)<<5)|(uint32_t)(rest%60/2));
}
static void put16(unsigned char *p,uint32_t v) { p[0]=(unsigned char)v; p[1]=(unsigned char)(v>>8); }
static int zip_out(struct hr_zip *z,const void *data,size_t n)
{
    if (z->error) return z->error;
    if (n>UINT32_MAX-z->offset) return z->error=-EFBIG;
    int e=z->sink->write(z->sink->ctx,data,n);
    if (e) return z->error=e<0 ? e : -EIO;
    z->offset+=(uint32_t)n; return 0;
}
void hr_zip_begin(struct hr_zip *z,const struct hr_zip_sink *sink,int64_t seconds)
{
    memset(z,0,sizeof(*z)); z->sink=sink;
    if (!sink || !sink->write) z->error=-EINVAL;
    hr_dos_time(seconds,&z->date,&z->time);
}
static int zip_name_ok(const char *name)
{
    size_t n=name ? strlen(name) : 0;
    if (!n || n>=HR_ZIP_NAME || name[0]=='/' || name[n-1]=='/' || strstr(name,"..") || strstr(name,"//")) return 0;
    for (size_t i=0;i<n;i++) if (name[i]<33 || name[i]>126 || name[i]=='\\' || name[i]==':') return 0;
    return 1;
}
int hr_zip_add(struct hr_zip *z,const char *name,const void *data,size_t n,uint32_t *stored_bytes)
{
    if (z->error) return z->error;
    if (!zip_name_ok(name) || (n && !data)) return -EINVAL;
    if (n>HR_ZIP_ENTRY_MAX) return -EFBIG;
    if (z->count==HR_ZIP_ENTRIES) return z->error=-ENOSPC;
    for (unsigned i=0;i<z->count;i++) if (!strcmp(z->entries[i].name,name)) return -EEXIST;
    unsigned char *deflated=NULL; const unsigned char *body=data; size_t size=n; uint16_t method=0;
    if (n>=64) {
        int bytes=0;
        unsigned char *zlib=stbi_zlib_compress((unsigned char *)(uintptr_t)data,(int)n,&bytes,5);
        /* Out of memory for the compressor: the entry is stored instead. */
        /* Raw DEFLATE is the zlib stream without its 2-byte header and Adler-32. */
        if (zlib && bytes>6 && (size_t)bytes-6<n) { deflated=zlib; body=zlib+2; size=(size_t)bytes-6; method=8; }
        else free(zlib);
    }
    struct hr_zip_entry *e=&z->entries[z->count];
    memset(e,0,sizeof(*e)); snprintf(e->name,sizeof(e->name),"%s",name);
    e->crc=hr_crc32_update(0,data,n); e->compressed=(uint32_t)size; e->size=(uint32_t)n; e->offset=z->offset; e->method=method;
    unsigned char h[30]; size_t length=strlen(name);
    put32(h,0x04034b50u); put16(h+4,method==8 ? 20 : 10); put16(h+6,0); put16(h+8,method);
    put16(h+10,z->time); put16(h+12,z->date); put32(h+14,e->crc); put32(h+18,e->compressed); put32(h+22,e->size);
    put16(h+26,(uint32_t)length); put16(h+28,0);
    int r=zip_out(z,h,sizeof(h));
    if (!r) r=zip_out(z,name,length);
    if (!r && size) r=zip_out(z,body,size);
    free(deflated);
    if (r) return r;
    z->count++;
    if (stored_bytes) *stored_bytes=e->compressed;
    return 0;
}
int hr_zip_end(struct hr_zip *z)
{
    if (z->error) return z->error;
    uint32_t start=z->offset;
    for (unsigned i=0;i<z->count;i++) {
        const struct hr_zip_entry *e=&z->entries[i];
        unsigned char h[46]; size_t length=strlen(e->name);
        put32(h,0x02014b50u); put16(h+4,20); /* made by: MS-DOS (FAT), spec 2.0 */
        put16(h+6,e->method==8 ? 20 : 10); put16(h+8,0); put16(h+10,e->method);
        put16(h+12,z->time); put16(h+14,z->date); put32(h+16,e->crc); put32(h+20,e->compressed); put32(h+24,e->size);
        put16(h+28,(uint32_t)length); put16(h+30,0); put16(h+32,0); put16(h+34,0); put16(h+36,0);
        put32(h+38,0x20u); /* FAT archive attribute */
        put32(h+42,e->offset);
        int r=zip_out(z,h,sizeof(h)); if (!r) r=zip_out(z,e->name,length);
        if (r) return r;
    }
    unsigned char end[22];
    put32(end,0x06054b50u); put16(end+4,0); put16(end+6,0); put16(end+8,z->count); put16(end+10,z->count);
    put32(end+12,z->offset-start); put32(end+16,start); put16(end+20,0);
    return zip_out(z,end,sizeof(end));
}
