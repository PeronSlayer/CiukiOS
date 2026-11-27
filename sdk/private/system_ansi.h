/* Shared kernel/Win32 system ANSI mechanism. SPDX-License-Identifier: MIT
 * Sources and supported-locale policy: docs/design/ndis-host-netif.md.
 * Private implementation header, not an application ABI. */
#ifndef CIUKI_PRIVATE_SYSTEM_ANSI_H
#define CIUKI_PRIVATE_SYSTEM_ANSI_H
#include <stdint.h>
#include <stddef.h>

/* One mapping for both consumers. The five unused CP1252 bytes retain the
 * Windows control-code round trip already supplied by kernel32. */
static const uint16_t ciuki_ansi_1252[128] = {
    0x20ac,0x81,0x201a,0x192,0x201e,0x2026,0x2020,0x2021,
    0x2c6,0x2030,0x160,0x2039,0x152,0x8d,0x17d,0x8f,
    0x90,0x2018,0x2019,0x201c,0x201d,0x2022,0x2013,0x2014,
    0x2dc,0x2122,0x161,0x203a,0x153,0x9d,0x17e,0x178,
    0xa0,0xa1,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,
    0xa8,0xa9,0xaa,0xab,0xac,0xad,0xae,0xaf,
    0xb0,0xb1,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,
    0xb8,0xb9,0xba,0xbb,0xbc,0xbd,0xbe,0xbf,
    0xc0,0xc1,0xc2,0xc3,0xc4,0xc5,0xc6,0xc7,
    0xc8,0xc9,0xca,0xcb,0xcc,0xcd,0xce,0xcf,
    0xd0,0xd1,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,
    0xd8,0xd9,0xda,0xdb,0xdc,0xdd,0xde,0xdf,
    0xe0,0xe1,0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,
    0xe8,0xe9,0xea,0xeb,0xec,0xed,0xee,0xef,
    0xf0,0xf1,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,
    0xf8,0xf9,0xfa,0xfb,0xfc,0xfd,0xfe,0xff
};
static inline uint32_t ciuki_ansi_locale_page(uint32_t locale)
{
    /* The supported system locales, independent of UI/profile/thread choices.
     * Unknown locales refuse; adding one requires its actual ANSI encoding. */
    return locale==0x0409u || locale==0x0410u ? 1252u : 0;
}
static inline uint32_t ciuki_system_ansi_page(void)
{
    /* English and Italian exhaust the installed system-locale set, and have
     * the same ACP. No process settings read or syscall is needed. This must
     * become a machine query before adding a locale with a different ACP. */
    return ciuki_ansi_locale_page(0x0409u);
}
static inline int ciuki_ansi_byte(uint32_t page,uint32_t scalar)
{
    if(page!=1252u) return -1;
    if(scalar<128u) return (int)scalar;
    for(unsigned i=0;i<128;i++) if(ciuki_ansi_1252[i]==scalar) return (int)i+128;
    return -1;
}
enum ciuki_ansi_result {
    CIUKI_ANSI_OK, CIUKI_ANSI_SHORT, CIUKI_ANSI_UNREPRESENTABLE,
    CIUKI_ANSI_INVALID, CIUKI_ANSI_UNSUPPORTED
};
/* Counted little-endian UTF-16, including embedded NULs. No allocation,
 * replacement or terminator. Query: out=NULL, capacity=0. On error, produced
 * is zero and storage is untouched; SHORT returns the full required length.
 * Invalid input (including unpaired surrogates) takes precedence over an
 * unrepresentable scalar. Valid surrogate pairs are unrepresentable in 1252.
 * Input/output must not overlap. Length outputs must be distinct and external
 * to both buffers. Work is bounded by units and at most 128 comparisons/unit. */
static inline enum ciuki_ansi_result ciuki_ansi_from_utf16(
    uint32_t page,const void *source,size_t units,void *out,size_t capacity,
    size_t *produced,size_t *required)
{
    if(!produced || !required || produced==required) return CIUKI_ANSI_INVALID;
    *produced=*required=0;
    if(page!=1252u) return CIUKI_ANSI_UNSUPPORTED;
    if((units && !source) || (capacity && !out) || units>SIZE_MAX/2)
        return CIUKI_ANSI_INVALID;
    uintptr_t src=(uintptr_t)source,dst=(uintptr_t)out;
    size_t bytes=units*2;
    if(bytes>UINTPTR_MAX-src || capacity>UINTPTR_MAX-dst ||
       (bytes && capacity && dst<src+bytes && src<dst+capacity)) return CIUKI_ANSI_INVALID;
    const uint8_t *in=(const uint8_t *)source;
    int unrepresentable=0;
    for(size_t i=0;i<units;i++) {
        uint32_t c=(uint32_t)in[i*2]|((uint32_t)in[i*2+1]<<8);
        if(c>=0xd800u && c<=0xdbffu) {
            if(++i==units) return CIUKI_ANSI_INVALID;
            uint32_t low=(uint32_t)in[i*2]|((uint32_t)in[i*2+1]<<8);
            if(low<0xdc00u || low>0xdfffu) return CIUKI_ANSI_INVALID;
            unrepresentable=1;
        } else if(c>=0xdc00u && c<=0xdfffu) return CIUKI_ANSI_INVALID;
        else if(ciuki_ansi_byte(page,c)<0) unrepresentable=1;
    }
    if(unrepresentable) return CIUKI_ANSI_UNREPRESENTABLE;
    *required=units; /* all representable CP1252 scalars occupy one byte */
    if(!out && !capacity) return CIUKI_ANSI_OK;
    if(capacity<units) return CIUKI_ANSI_SHORT;
    for(size_t i=0;i<units;i++) {
        uint32_t c=(uint32_t)in[i*2]|((uint32_t)in[i*2+1]<<8);
        ((uint8_t *)out)[i]=(uint8_t)ciuki_ansi_byte(page,c);
    }
    *produced=units;
    return CIUKI_ANSI_OK;
}
/* Counted ANSI bytes to little-endian UTF-16 bytes, using the SAME table.
 * Lengths are bytes. Includes embedded NULs; no automatic terminator.
 * Query and atomic short/invalid refusal match the reverse conversion. */
static inline enum ciuki_ansi_result ciuki_ansi_to_utf16(
    uint32_t page,const void *source,size_t bytes,void *out,size_t capacity,
    size_t *produced,size_t *required)
{
    if(!produced || !required || produced==required) return CIUKI_ANSI_INVALID;
    *produced=*required=0;
    if(page!=1252u) return CIUKI_ANSI_UNSUPPORTED;
    if((bytes && !source) || (capacity && !out) || bytes>SIZE_MAX/2) return CIUKI_ANSI_INVALID;
    uintptr_t src=(uintptr_t)source,dst=(uintptr_t)out;
    if(bytes>UINTPTR_MAX-src || capacity>UINTPTR_MAX-dst ||
       (bytes && capacity && dst<src+bytes && src<dst+capacity)) return CIUKI_ANSI_INVALID;
    *required=bytes*2;
    if(!out && !capacity) return CIUKI_ANSI_OK;
    if(capacity<*required) return CIUKI_ANSI_SHORT;
    const uint8_t *in=(const uint8_t *)source;uint8_t *result=(uint8_t *)out;
    for(size_t i=0;i<bytes;i++) {
        uint16_t c=in[i]<128?in[i]:ciuki_ansi_1252[in[i]-128];
        result[i*2]=(uint8_t)c;result[i*2+1]=(uint8_t)(c>>8);
    }
    *produced=*required;return CIUKI_ANSI_OK;
}
/* Display-only bounded ANSI label to UTF-8. The manifest/registry bytes remain
 * exact ACP bytes. Truncate only between complete code points and terminate
 * when capacity is nonzero. Source and output must be disjoint; no allocation.
 * Do not use this clipping helper for an identity, registry value or path. */
static inline size_t ciuki_ansi_label_utf8(const char *source,size_t bound,char *out,size_t capacity)
{
    if(!out || !capacity) return 0;
    size_t at=0;out[0]=0;
    if(!source || ciuki_system_ansi_page()!=1252u) return 0;
    for(size_t i=0;i<bound && source[i];i++) {
        unsigned b=(uint8_t)source[i],c=b<128?b:ciuki_ansi_1252[b-128];
        size_t n=c<128?1:c<2048?2:3;
        if(n>=capacity-at) break;
        if(n==1) out[at++]=(char)c;
        else {
            if(n==3) { out[at++]=(char)(0xe0u|(c>>12));out[at++]=(char)(0x80u|((c>>6)&63u)); }
            else out[at++]=(char)(0xc0u|(c>>6));
            out[at++]=(char)(0x80u|(c&63u));
        }
    }
    out[at]=0;return at;
}
#endif
