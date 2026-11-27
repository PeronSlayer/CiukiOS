/* Private NT configuration conversion. No allocation or environment guesses.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_CONFIGURATION_H
#define CIUKI_NDIS_CONFIGURATION_H
#include "package.h"
#include "../../../sdk/private/system_ansi.h"
struct ndis_config_value {
    /* Every accepted single-byte ACP record fits after UTF-16 conversion. */
    uint8_t data[NDP_DATA*2];
    uint32_t type;
    uint16_t bytes;
};
static inline int ndis_config_type(uint32_t type)
{ return type==NDP_STRING || type==NDP_MULTI_STRING || type==NDP_DWORD || type==NDP_BINARY; }
static inline int ndis_config_convert(const struct ndp_parameter *p,struct ndis_config_value *out)
{
    if(!p || !out || !ndp_data_valid(p->type,p->data,p->bytes)) return 0;
    if(p->type==NDP_STRING || p->type==NDP_MULTI_STRING) {
        size_t produced,required;
        unsigned count=p->bytes-(p->type==NDP_STRING?1u:0u);
        if(ciuki_ansi_to_utf16(ciuki_system_ansi_page(),p->data,count,out->data,sizeof(out->data),
            &produced,&required)!=CIUKI_ANSI_OK) return 0;
        out->type=p->type==NDP_STRING?2:3;out->bytes=(uint16_t)produced;
    } else {
        /* Other registry types remain metadata. Do not fabricate an NDIS
         * representation, reinterpret endianness or invent an environment. */
        if(p->type!=NDP_DWORD && p->type!=NDP_BINARY) return 0;
        out->type=p->type==NDP_DWORD?0:4;out->bytes=(uint16_t)p->bytes;
        for(unsigned i=0;i<p->bytes;i++) out->data[i]=p->data[i];
    }
    return 1;
}
#endif
