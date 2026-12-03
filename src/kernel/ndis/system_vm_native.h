/* Native mapping and nested V86 entry; kernel-private, no public ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_SYSTEM_VM_NATIVE_H
#define CIUKI_NDIS_SYSTEM_VM_NATIVE_H
#include "system_vm.h"
struct ndis_native;
struct ndis_user_host;
struct task;
struct ndis_system_vm_native {
    struct ndis_system_vm_lease lease;
    struct ndis_vxd_backend backend;
    struct ndis_system_vm_call call;
    uint32_t mapped,continuation;
    uint32_t pending_offset,pending_token;
    uint16_t pending_selector;
    uint8_t pending_width;
    bool high_mapped,code_mapped,control_mapped,client_mapped;
};
int ndis_system_vm_native_prepare(struct ndis_native *);
int ndis_system_vm_native_release(struct ndis_native *);
bool ndis_system_vm_native_target(const struct ndis_user_host *,uint16_t,uint32_t);
bool ndis_system_vm_native_transfer(struct ndis_user_host *,uint16_t,uint32_t,unsigned width);
void ndis_system_vm_native_transfer_abort(struct ndis_user_host *);
bool ndis_system_vm_native_pm(struct ndis_user_host *,struct trap_frame *);
bool ndis_system_vm_native_trap(struct trap_frame *);
void ndis_system_vm_native_switch(const struct task *);
#endif
