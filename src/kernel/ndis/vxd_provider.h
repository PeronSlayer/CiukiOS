/* Private register ABI to the actual VM/socket owners. No fabricated VM,
 * PIC map, vector or socket exists in this adapter. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_VXD_PROVIDER_H
#define CIUKI_NDIS_VXD_PROVIDER_H
#include <stdbool.h>
#include <stdint.h>
struct trap_frame;
struct ndis_user_host;
struct ndis_vxd_card_call {
    uint8_t function;
    uint16_t client, bytes;
    uint32_t callback, buffer, status;
};
/* The owner pins this record/context until its host is fenced. Each operation
 * must validate its real VM/socket and all guest buffers against generation;
 * it may not expose kernel pointers. Card Services implements the requested
 * operation, including tuple/configuration data and callback ownership. */
struct ndis_vxd_provider {
    void *context;
    uint32_t generation;
    bool (*owned)(void *,uint32_t generation);
    bool (*available)(void *,uint32_t generation,uint16_t device,uint16_t service);
    void (*revoke)(void *,uint32_t generation); /* optional, IRQ-safe; owner closes after fencing */
    bool (*drained)(void *,uint32_t generation); /* after revoke, before host storage can be freed */
    bool (*system_vm)(void *,uint32_t generation,uint32_t *handle);
    bool (*vm_client)(void *,uint32_t generation,uint32_t *handle,uint32_t *client);
    bool (*irq_vector)(void *,uint32_t generation,uint32_t vm,uint32_t irq,uint8_t *vector);
    bool (*pm_vector)(void *,uint32_t generation,uint32_t vm,uint8_t vector,uint16_t *selector,uint32_t *offset,bool *reflection);
    bool (*card_version)(void *,uint32_t generation,uint32_t *version);
    bool (*card_services)(void *,uint32_t generation,struct ndis_vxd_card_call *);
    void (*poll)(void *,uint32_t generation); /* passive worker, no foreign call */
    /* Passive teardown on a fenced host. Cleanup may sleep: 0 complete,
     * -EAGAIN waiting, other negative error retains backing/leases.
     * release runs only after the task, images and runtime have gone. */
    int (*cleanup)(void *,uint32_t generation);
    bool (*release)(void *,uint32_t generation);
    /* Before protocol unbind/Halt, on the ordinary live host transport:
     * 0 removal callbacks returned, -EAGAIN pending, other error failed. */
    int (*remove)(void *,uint32_t generation);
};
int ndis_vxd_provider_available(const struct ndis_vxd_provider *,uint16_t device,uint16_t service);
int ndis_vxd_provider_available_name(const struct ndis_vxd_provider *,const char *name);
/* 1: the service returned (including a genuine carry/status failure).
 * 0: unavailable/stale/faulted provider; the frame is unchanged. */
int ndis_vxd_provider_call(const struct ndis_vxd_provider *,uint16_t device,uint16_t service,struct trap_frame *);
/* Trap-entry IF clear. Protect a possibly sleeping Card Services call on
 * the current isolated host's kernel continuation, never on an IRQ stack. */
int ndis_vxd_provider_native_call(struct ndis_user_host *,const struct ndis_vxd_provider *,
                                  uint16_t device,uint16_t service,struct trap_frame *);
#endif
