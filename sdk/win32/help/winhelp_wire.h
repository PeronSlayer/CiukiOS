/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Private Wine WinHelp COPYDATA envelope. All offsets refer to copied bytes,
 * never to addresses in the sending process. Not a public SDK interface. */
#ifndef CIUKI_WINHELP_WIRE_H
#define CIUKI_WINHELP_WIRE_H
#include <stddef.h>
#include <stdint.h>
#define CIUKI_WINHELP_MAGIC 0x0a1de505u
#define CIUKI_WINHELP_HEADER 16u
#define CIUKI_WINHELP_MAX 65535u
struct ciuki_winhelp_request {
    uint16_t command;
    uint32_t value;
    const char *filename;
    const unsigned char *data;
    size_t data_bytes;
};
static inline size_t ciuki_wh_length(const char *s)
{ size_t n=0;while(s[n])n++;return n; }
static inline void ciuki_wh_copy(void *to,const void *from,size_t bytes)
{ unsigned char *d=to;const unsigned char *s=from;for(size_t i=0;i<bytes;i++)d[i]=s[i]; }
static inline void ciuki_wh_zero(void *to,size_t bytes)
{ unsigned char *d=to;for(size_t i=0;i<bytes;i++)d[i]=0; }
static inline const void *ciuki_wh_find(const void *from,unsigned char c,size_t bytes)
{ const unsigned char *s=from;for(size_t i=0;i<bytes;i++)if(s[i]==c)return s+i;return NULL; }
static inline uint16_t ciuki_wh_u16(const unsigned char *p)
{ return (uint16_t)((uint16_t)p[0] | (uint16_t)p[1] << 8); }
static inline uint32_t ciuki_wh_u32(const unsigned char *p)
{ return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static inline void ciuki_wh_put16(unsigned char *p, unsigned n)
{ p[0]=(unsigned char)n; p[1]=(unsigned char)(n>>8); }
static inline void ciuki_wh_put32(unsigned char *p, uint32_t n)
{ p[0]=(unsigned char)n; p[1]=(unsigned char)(n>>8); p[2]=(unsigned char)(n>>16); p[3]=(unsigned char)(n>>24); }
static inline int ciuki_wh_decode(const void *buffer, size_t bytes, struct ciuki_winhelp_request *r)
{
    const unsigned char *p=buffer;
    size_t file, data;
    if (!p || !r || bytes<CIUKI_WINHELP_HEADER || bytes>CIUKI_WINHELP_MAX || ciuki_wh_u16(p)!=bytes)
        return 0;
    file=ciuki_wh_u16(p+12); data=ciuki_wh_u16(p+14);
    if ((file && (file<CIUKI_WINHELP_HEADER || file>=bytes)) ||
        (data && (data<CIUKI_WINHELP_HEADER || data>=bytes)) ||
        (file && data && data<=file)) return 0;
    if (file && !ciuki_wh_find(p+file,0,(data?data:bytes)-file)) return 0;
    r->command=ciuki_wh_u16(p+2); r->value=ciuki_wh_u32(p+4);
    r->filename=file ? (const char *)p+file : NULL;
    r->data=data ? p+data : NULL; r->data_bytes=data ? bytes-data : 0;
    return 1;
}
static inline int ciuki_wh_string(const struct ciuki_winhelp_request *r, size_t offset)
{ return r->data && offset<r->data_bytes && ciuki_wh_find(r->data+offset,0,r->data_bytes-offset)!=NULL; }
static inline size_t ciuki_wh_encode(void *buffer, size_t capacity, unsigned command,
    uint32_t value, const char *file, const void *data, size_t data_bytes)
{
    size_t names=file ? ciuki_wh_length(file)+1 : 0, total;
    unsigned char *p=buffer;
    if (!p || command>65535 || (data_bytes && !data) || names>CIUKI_WINHELP_MAX-CIUKI_WINHELP_HEADER ||
        data_bytes>CIUKI_WINHELP_MAX-CIUKI_WINHELP_HEADER-names) return 0;
    total=CIUKI_WINHELP_HEADER+names+data_bytes;
    if (total>capacity) return 0;
    ciuki_wh_zero(p,CIUKI_WINHELP_HEADER);
    ciuki_wh_put16(p,(unsigned)total); ciuki_wh_put16(p+2,command); ciuki_wh_put32(p+4,value);
    if (names) { ciuki_wh_put16(p+12,CIUKI_WINHELP_HEADER); ciuki_wh_copy(p+CIUKI_WINHELP_HEADER,file,names); }
    if (data_bytes) { ciuki_wh_put16(p+14,(unsigned)(CIUKI_WINHELP_HEADER+names)); ciuki_wh_copy(p+CIUKI_WINHELP_HEADER+names,data,data_bytes); }
    return total;
}
#endif
