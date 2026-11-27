/* SYSTEM REGISTRY's private call-99 snapshot seam. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PRIVATE_NDIS_STORE_H
#define CIUKI_PRIVATE_NDIS_STORE_H
#include <stdint.h>
#include <stddef.h>
#define NDS_OPEN 3u
#define NDS_READ 4u
#define NDS_CLOSE 5u
#define NDS_NEXT 1u
#define NDS_OLD 2u
#define NDS_REMOVE 4u
#define NDS_PAGE 4096u
struct nds_request {
    uint32_t version,size,action,flags;
    int32_t endpoint;
    uint32_t generation,token_lo,token_hi;
    uint32_t manifest,manifest_bytes,sources,source_bytes;
    uint32_t root,root_bytes,which,offset;
    uint32_t buffer,bytes,uid,reserved0;
    char name[64];
    uint32_t reserved[4];
};
_Static_assert(sizeof(struct nds_request)==160,"private store request size");
_Static_assert(offsetof(struct nds_request,token_lo)==24,"store token offset");
_Static_assert(offsetof(struct nds_request,manifest)==32,"store manifest offset");
_Static_assert(offsetof(struct nds_request,name)==80,"store filename offset");
#endif
