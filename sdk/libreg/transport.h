/* Private direct REGISTRY adapter. SPDX-License-Identifier: MIT */
#ifndef CIUKI_REG_TRANSPORT_H
#define CIUKI_REG_TRANSPORT_H
#include <stddef.h>
#include <stdint.h>
/* deadline_ms (fx-w32fix round 2): one RPC's limit, REG_RPC_DEADLINE_MS when
 * 0. Interactive callers keep the default; a background job whose request is
 * long by nature (Registry Checker's backup copies the whole registry inside
 * the broker) sets REG_RPC_BACKGROUND_MS. reg_remote_close keeps it. */
#define REG_RPC_DEADLINE_MS 5000u
#define REG_RPC_BACKGROUND_MS 120000u
struct reg_remote { int fd; uint32_t root, service, endpoint, service_generation, peer_pid; uint64_t serial; uint32_t deadline_ms; };
struct rt;
int reg_remote_load(struct reg_remote *,struct rt **);
int reg_remote_commit(struct reg_remote *,struct rt *,uint64_t);
int reg_remote_win32(struct reg_remote *,const void *,size_t,void *,size_t,size_t *);
void reg_remote_close(struct reg_remote *);
/* Production uses call 101 and channels. Host H07 supplies a boundary fake
 * for the transport, linking the production broker and libreg above it. */
int reg_registry_rpc(struct reg_remote *,unsigned,const void *,size_t,void *,size_t,size_t *);
#endif
