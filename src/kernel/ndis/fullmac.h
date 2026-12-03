/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_FULLMAC_H
#define CIUKI_NDIS_FULLMAC_H
/* Windows 9x NDIS 3 full-MAC lower edge. This is deliberately separate from
 * MiniportInitialize/NDIS_MINIPORT_BLOCK: the MAC owns adapter and binding
 * contexts and implements the open/close/filtering and packet lifecycle.
 * Foreign addresses are 32-bit process VAs. No foreign function is called
 * directly. See docs/design/ndis-fullmac-host.md for the primary sources,
 * Win9x two-byte packing, service conventions and integration obligations. */
#include <stdbool.h>
#include <stdint.h>
#include "userhost.h"

#define NDIS_FM_SUCCESS 0u
#define NDIS_FM_PENDING 0x103u
#define NDIS_FM_FAILURE 0xc0000001u
#define NDIS_FM_RESOURCES 0xc000009au
#define NDIS_FM_NOT_SUPPORTED 0xc00000bbu
#define NDIS_FM_CLOSING 0xc0010002u
#define NDIS_FM_BAD_VERSION 0xc0010004u
#define NDIS_FM_BAD_CHARACTERISTICS 0xc0010005u
#define NDIS_FM_ADAPTER_NOT_FOUND 0xc0010006u
#define NDIS_FM_RESET_IN_PROGRESS 0xc001000du
#define NDIS_FM_UNSUPPORTED_MEDIA 0xc0010019u
#define NDIS_FM_NOT_ACCEPTED 0x00010003u
#define NDIS_FM_CHARS_BYTES 54u

/* Host copy; decode the packed foreign bytes, never cast a guest pointer. */
struct ndis_mac_chars32 {
    uint8_t major,minor;
    uint32_t reserved;
    uint32_t open,close,send,transfer,reset,request,statistics,unload,add,remove;
    uint16_t name_length,name_maximum;
    uint32_t name_buffer;
};
enum ndis_fm_operation {
    NDIS_FM_ADD,NDIS_FM_REMOVE,NDIS_FM_UNLOAD,NDIS_FM_OPEN,NDIS_FM_CLOSE,
    NDIS_FM_SEND,NDIS_FM_REQUEST,NDIS_FM_RESET,NDIS_FM_TRANSFER,NDIS_FM_STATISTICS
};
struct ndis_fullmac_ops {
    void *context;
    int (*read)(void *,uint32_t,void *,uint32_t);
    int (*write)(void *,uint32_t,const void *,uint32_t);
    uint32_t (*alloc)(void *,uint32_t); /* zeroed foreign pool; 0 means exhausted */
    int (*free)(void *,uint32_t);
    /* Kernel-private, quota-charged bookkeeping; bytes==0 frees old. */
    void *(*store)(void *,void *old,uint32_t old_bytes,uint32_t bytes);
    bool (*executable)(void *,uint32_t);
    int (*enqueue)(void *,enum ndis_host_kind,uint32_t,unsigned,const uint32_t *,uint32_t *);
    int (*result)(void *,uint32_t,uint32_t *);
    void (*fault)(void *,const char *);
    /* Completions always run once, even when the MAC returns synchronously:
     * a host upper edge submits asynchronously and owns the cookie. OPEN's
     * extra is OpenErrorStatus and done is SelectedMediumIndex; TRANSFER's
     * done is BytesTransferred. Other operations preserve the cookie. */
    void (*complete)(void *,enum ndis_fm_operation,uint32_t binding,uint32_t cookie,
                     uint32_t status,uint32_t extra,uint32_t done);
    /* A real CM resource claim, including AdapterInformation's I/O ranges
     * and activation callback. A nonzero AdapterInformation is never ignored.
     * acquire=false is called after deregistration. */
    uint32_t (*resources)(void *,uint32_t adapter,uint32_t context,uint32_t information,bool acquire);
    /* Registration notification is not operational evidence. Only the upper
     * bridge's completed MAC queries and packet tests can publish a netif. */
    void (*adapter)(void *,uint32_t adapter,uint32_t context,bool registered);
    uint32_t (*receive)(void *,uint32_t binding,uint32_t context,uint32_t header,uint32_t header_bytes,
                        uint32_t lookahead,uint32_t lookahead_bytes,uint32_t packet_bytes);
    void (*receive_complete)(void *,uint32_t binding);
    void (*status)(void *,uint32_t binding,uint32_t status,uint32_t buffer,uint32_t bytes,bool complete);
    /* VxD platform primitives whose native implementation owns timers,
     * interrupt registrations and synchronized callback continuations. */
    uint32_t (*service)(void *,uint16_t service,const uint32_t *,unsigned);
};
struct ndis_fm_mac;
struct ndis_fm_adapter;
struct ndis_fm_binding;
struct ndis_fm_job;
struct ndis_fullmac {
    struct ndis_fullmac_ops ops;
    uint32_t generation,wrapper;
    bool live,wrapper_open,polling;
    struct ndis_fm_mac *macs;
    struct ndis_fm_adapter *adapters;
    struct ndis_fm_binding *bindings;
    struct ndis_fm_job *jobs;
};
int ndis_fullmac_init(struct ndis_fullmac *,const struct ndis_fullmac_ops *,uint32_t generation);
/* Only after foreign execution is fenced and all callbacks are retired.
 * Orderly removal uses close -> remove -> unload first. stop is also the
 * quarantine cleanup, so it never executes callbacks into a faulted image. */
void ndis_fullmac_stop(struct ndis_fullmac *);
/* Windows 98 NDIS.VXD service number, not an NT miniport operation. count is
 * checked before any argument is read. Unsupported numbers return failure. */
uint32_t ndis_fullmac_service(struct ndis_fullmac *,uint16_t service,const uint32_t *,unsigned count);
bool ndis_fullmac_service_supported(uint16_t service);
const char *ndis_fullmac_service_export(uint16_t service);
unsigned ndis_fullmac_service_args(uint16_t service);
void ndis_fullmac_poll(struct ndis_fullmac *);
bool ndis_fullmac_idle(const struct ndis_fullmac *);
/* The MAC's AddAdapter registers its adapter through NdisRegisterAdapter. */
uint32_t ndis_fullmac_add(struct ndis_fullmac *,uint32_t mac,uint32_t config,uint32_t name,uint32_t cookie);
uint32_t ndis_fullmac_remove(struct ndis_fullmac *,uint32_t adapter,uint32_t cookie);
uint32_t ndis_fullmac_unload(struct ndis_fullmac *,uint32_t mac,uint32_t cookie);
/* Upper-edge entry points. The returned status is PENDING iff the host owns
 * the operation and will deliver complete. *binding is published before
 * OpenAdapter can run so even an inline CompleteOpenAdapter has its owner. */
uint32_t ndis_fullmac_open(struct ndis_fullmac *,uint32_t adapter,const uint32_t *media,unsigned count,
                          uint32_t options,uint32_t addressing,uint32_t cookie,uint32_t *binding);
uint32_t ndis_fullmac_close(struct ndis_fullmac *,uint32_t binding,uint32_t cookie);
uint32_t ndis_fullmac_send(struct ndis_fullmac *,uint32_t binding,uint32_t packet,uint32_t cookie);
uint32_t ndis_fullmac_request(struct ndis_fullmac *,uint32_t binding,uint32_t request,uint32_t cookie);
uint32_t ndis_fullmac_reset(struct ndis_fullmac *,uint32_t binding,uint32_t cookie);
uint32_t ndis_fullmac_transfer(struct ndis_fullmac *,uint32_t binding,uint32_t receive_context,
                              uint32_t offset,uint32_t bytes,uint32_t packet,uint32_t cookie);
uint32_t ndis_fullmac_statistics(struct ndis_fullmac *,uint32_t adapter,uint32_t request,uint32_t cookie);
/* Enumerate the live registrations in registration order. 0 at the end. */
uint32_t ndis_fullmac_mac(const struct ndis_fullmac *,unsigned index);
uint32_t ndis_fullmac_adapter(const struct ndis_fullmac *,unsigned index);
bool ndis_fullmac_has_adapter(struct ndis_fullmac *,uint32_t adapter);
uint32_t ndis_fullmac_binding_context(const struct ndis_fullmac *,uint32_t binding);
uint32_t ndis_fullmac_platform_service(struct ndis_fullmac *,uint16_t,const uint32_t *,unsigned);
/* A native resource hook which returns PENDING parks NdisRegisterAdapter
 * around the adapter's real activation callback. Its final status is the
 * synchronous API result when that continuation resumes. */
uint32_t ndis_fullmac_register_complete(struct ndis_fullmac *,uint32_t adapter,uint32_t status);
#endif
