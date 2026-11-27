/* Private native/PE Control Panel codec service. SPDX-License-Identifier: MIT */
#ifndef CIUKI_CONTROL_CODECS_H
#define CIUKI_CONTROL_CODECS_H
#include <stdint.h>
#define CPC_MAX 48u
#define CPC_LIST 1u
#define CPC_CONFIGURE 2u
#define CPC_INSTALL 3u
#define CPC_REMOVE 4u
#define CPC_AUDIO 1u
#define CPC_VIDEO 2u
#define CPC_BUILTIN 1u
#define CPC_CONFIGURABLE 2u
#define CPC_BROKEN 4u
#define CPC_RESTART 8u
#define CPC_NTKEY 16u
#define CPC_TRUNCATED 32u
#define CPC_RESTORE_FAILED 0x20000001u
#define CPC_LEGACY_SHIFT 8u
#define CPC_LEGACY_MASK 0xff00u
struct cpc_request {
    uint32_t version, operation, serial, kind, handler, identity, flags, reserved;
    char text[260];
};
struct cpc_row {
    uint32_t version, serial, error, count, kind, handler, identity, flags;
    char alias[64], name[64], path[96];
};
struct cpc_result { struct cpc_row rows[CPC_MAX]; uint32_t count, error, flags; };
_Static_assert(sizeof(struct cpc_request)==292,"codec request size");
#define CPC_REQUEST_FRAGMENTS 2u
static inline unsigned cpc_fragment_size(unsigned part){return part==0?256:part==1?36:0;}
static inline int cpc_request_fragment(struct cpc_request *q,unsigned part,const void *bytes,unsigned length){
    unsigned count=cpc_fragment_size(part);if(!count || count!=length || !q || !bytes)return 0;
    unsigned char *out=(unsigned char *)q+part*256;const unsigned char *in=bytes;
    for(unsigned i=0;i<count;i++)out[i]=in[i];return 1;
}
_Static_assert(sizeof(struct cpc_row)==256,"codec reply channel size");
/* PE core, also compiled against the authored host manager/registry peer. */
void cpc_execute(const struct cpc_request *,struct cpc_result *,uintptr_t owner);
#endif
