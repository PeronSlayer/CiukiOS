/* SPDX-License-Identifier: MIT; private nonblocking browse-list replication. */
#ifndef CIUKI_NETSHARE_BROWSE_CLIENT_H
#define CIUKI_NETSHARE_BROWSE_CLIENT_H
#include "share.h"
struct ns_sync {
    int fd,state,connected;
    uint16_t uid,tid,mid;
    uint32_t address;
    uint64_t deadline,next;
    size_t sent,pending,received,target;
    char name[16],group[16],computer[16];
    uint8_t input[NS_PACKET+4],output[NS_PACKET+4];
};
void ns_sync_init(struct ns_sync *);
void ns_sync_close(struct ns_sync *);
int ns_sync_start(struct ns_sync *,uint32_t,const char *,const struct ns_config *,uint64_t);
/* Socket processing is incremental; returns 1 when a cache was updated. */
int ns_sync_step(struct ns_sync *,struct ns_browser *,uint64_t);
/* Validated complete SMB response, also used by the independent host peer. */
int ns_sync_response(struct ns_sync *,struct ns_browser *,const uint8_t *,size_t,uint64_t);
#endif
