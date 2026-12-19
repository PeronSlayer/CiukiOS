/* Private NT configuration conversion. No allocation or environment guesses.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_CONFIGURATION_H
#define CIUKI_NDIS_CONFIGURATION_H
#include "package.h"
#include "../../../sdk/private/system_ansi.h"
static inline int ndis_config_type(uint32_t type)
{ return type==NDP_STRING || type==NDP_MULTI_STRING || type==NDP_DWORD || type==NDP_BINARY; }
/* fx-ndis round 14 (NDP v8): a stored value may be longer than one record,
 * so the NT form is produced in pieces into the miniport's pool instead of
 * a kernel stack copy. type: the NDIS_PARAMETER_TYPE (0 integer, 2 string,
 * 3 multi-string, 4 binary); bytes: the NT data length. Strings are counted
 * by a UNICODE_STRING (USHORT Length), so at most 65534 bytes: a longer
 * string has no NDIS representation, as on Windows. Other registry types
 * remain metadata: no NDIS representation is fabricated. */
static inline int ndis_config_measure(const struct ndp_value_view *p,uint32_t *type,uint32_t *bytes)
{
    if(!p || !type || !bytes || !ndp_value_valid(p->type,p->data,p->bytes)) return 0;
    if(p->type==NDP_STRING || p->type==NDP_MULTI_STRING) {
        size_t produced,required;
        unsigned count=p->bytes-(p->type==NDP_STRING?1u:0u);
        if(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),p->data,count,NULL,0,&produced,&required)!=CIUKI_ANSI_OK ||
           required>65534u) return 0;
        *type=p->type==NDP_STRING?2:3;*bytes=(uint32_t)required;return 1;
    }
    if(p->type!=NDP_DWORD && p->type!=NDP_BINARY) return 0;
    *type=p->type==NDP_DWORD?0:4;*bytes=p->bytes;return 1;
}
/* NT bytes [offset, offset+n) of a measured value into out; offset and n
 * even for strings. The system code page is single-byte (CP1252), so each
 * ANSI byte converts on its own. */
static inline int ndis_config_piece(const struct ndp_value_view *p,uint32_t offset,uint8_t *out,uint32_t n)
{
    uint32_t type,bytes;
    if(!ndis_config_measure(p,&type,&bytes) || offset>bytes || n>bytes-offset || !out) return 0;
    if(type==2 || type==3) {
        size_t produced,required;
        if((offset|n)&1) return 0;
        return ciuki_ansi_to_utf16(ciuki_system_ansi_page(),p->data+offset/2,n/2,out,n,&produced,&required)==CIUKI_ANSI_OK;
    }
    for(uint32_t i=0;i<n;i++) out[i]=p->data[offset+i];
    return 1;
}
#endif
