/* Private owner binding, shared with the System VM and fx-cardbus owners.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_VXD_BACKEND_H
#define CIUKI_NDIS_VXD_BACKEND_H
#include "vxd_provider.h"
struct v86_pic;
struct ndis_vxd_pm_vector {
    uint32_t offset;
    uint16_t selector;
    bool reflection;
};
/* A borrowed view of the designated System VM's authoritative state. The
 * handle names its real guest-visible control block, not a kernel pointer
 * or a token created by this adapter. Each vector, including a reflection
 * vector, names executable code in that VM. The owner pins the view through
 * release and serializes changes with IRQ exclusion on this UP kernel. */
struct ndis_vxd_vm_view {
    uint32_t handle;
    const struct v86_pic *pic; /* master, slave; the live programmed bases */
    const struct ndis_vxd_pm_vector *vectors; /* 256 live entries */
    uint32_t client; /* actual mapped VMM Client_Reg_Struc, or absent */
};
struct ndis_vxd_vm_owner {
    void *context;
    uint32_t generation;
    bool (*acquire)(void *,uint32_t,uint32_t host_generation,struct ndis_vxd_vm_view *);
    bool (*owned)(void *,uint32_t,uint32_t host_generation);
    /* Prove the actual VM's descriptor, code ownership and reflection
     * continuation, not just a non-null selector. IRQ-safe, no allocation
     * or foreign execution. Get_PM_Int_Vector needs all 256 entries: the
     * unhooked entries must name callable V86 reflection breakpoints. */
    bool (*callable)(void *,uint32_t,uint32_t host_generation,uint16_t,uint32_t);
    /* The VM can have queued reflection/client work independently of the
     * socket. Both owners must be revoked and drained before EITHER lease
     * is released, including when open fails after acquiring one owner. */
    void (*revoke)(void *,uint32_t,uint32_t host_generation);
    bool (*drained)(void *,uint32_t,uint32_t host_generation);
    void (*release)(void *,uint32_t,uint32_t host_generation);
};
/* PC Card owner interface for wt/cardbus. acquire pins a particular
 * pcc_dev/socket insertion, not just the global inventory generation.
 * services validates guest packets and implements the Win9x Card Services
 * ABI using that device's real CIS/configuration/window/IRQ state. It owns
 * client handles and async callbacks. The callback transport must use the
 * isolated host, never call a foreign address on a kernel stack.
 *
 * revoke is nonblocking, idempotent and IRQ-safe: prevent new callbacks and
 * cancel queued ones for host_generation. drained is a passive-context
 * proof that no callback/client can still reference the host. A false proof
 * keeps BOTH owner leases pinned. release never runs until that proof. */
struct ndis_vxd_card_owner {
    void *context;
    uint32_t generation;
    bool (*acquire)(void *,uint32_t,uint32_t host_generation);
    bool (*owned)(void *,uint32_t,uint32_t host_generation);
    bool (*version)(void *,uint32_t,uint32_t *);
    bool (*services)(void *,uint32_t,uint32_t host_generation,struct ndis_vxd_card_call *);
    void (*revoke)(void *,uint32_t,uint32_t host_generation);
    bool (*drained)(void *,uint32_t,uint32_t host_generation);
    void (*release)(void *,uint32_t,uint32_t host_generation);
    void (*poll)(void *,uint32_t,uint32_t host_generation);
    int (*cleanup)(void *,uint32_t,uint32_t host_generation);
    int (*remove)(void *,uint32_t,uint32_t host_generation);
};
struct ndis_vxd_backend {
    struct ndis_vxd_provider provider;
    struct ndis_vxd_vm_owner vm;
    struct ndis_vxd_card_owner card;
    struct ndis_vxd_vm_view view;
    bool vm_pinned,card_pinned,revoked;
    bool cleaning; /* sleeping cleanup must retain both leases */
};
/* Zero-initialized, kernel-owned storage; do not overwrite a pinned record.
 * Copies owner interfaces, acquires their actual lifetimes, publishes only
 * implemented services. At least one real owner is required. Attach the
 * returned provider to native.memory.vxd_provider BEFORE native_prepare.
 * No VM/socket is created or silently selected by this operation. */
int ndis_vxd_backend_open(struct ndis_vxd_backend *,uint32_t host_generation,
                          const struct ndis_vxd_vm_owner *,const struct ndis_vxd_card_owner *);
/* Before native image loading, join the actual mapped System VM to an
 * already acquired socket backend without acquiring the card twice. */
int ndis_vxd_backend_add_vm(struct ndis_vxd_backend *,const struct ndis_vxd_vm_owner *);
void ndis_vxd_backend_revoke(struct ndis_vxd_backend *);
/* Passive context, host already fenced and no service in flight. Idempotent.
 * Returns zero and retains storage/leases if callbacks have not drained. */
int ndis_vxd_backend_close(struct ndis_vxd_backend *);
#endif
