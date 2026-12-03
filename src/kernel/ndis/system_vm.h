/* Native System VM client/reflection state. Private kernel interface.
 * Microsoft VDAG chapters 16, 19, 21, 22 and 29; Intel SDM 3A chapters 3/6,
 * 3B chapter 23. See ndis-fullmac-host.md, part 16.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_SYSTEM_VM_H
#define CIUKI_NDIS_SYSTEM_VM_H
#include "vxd_backend.h"
#include <ciuki/v86.h>
#define NDIS_SYSVM_LOW_BYTES 0x110000u
#define NDIS_SYSVM_CODE_BYTES 4096u
#define NDIS_SYSVM_LDT_ENTRIES 8u
#define NDIS_SYSVM_CS32 0x0fu
#define NDIS_SYSVM_CS16 0x17u
#define NDIS_SYSVM_DS 0x1fu
#define NDIS_SYSVM_SS16 0x27u
struct ndis_system_vm;
struct ndis_system_vm_lease {
    struct ndis_system_vm *vm;
    uint32_t generation,host_generation;
    bool pinned,revoked;
    unsigned active;
};
/* No host pointers occur in the guest-visible block. The documented VMM
 * control-block prefix is followed by our private metadata. */
struct ndis_system_vm_control {
    uint32_t status;
    uint32_t high_linear;
    uint32_t client_pointer;
    uint32_t id;
};
/* VMM Client_Reg_Struc DWORD layout, with WORD selectors and their reserved
 * WORDs kept together. Client_Alt_* stores the other execution mode. */
struct ndis_system_vm_client {
    uint32_t edi,esi,ebp,reserved,ebx,edx,ecx,eax;
    uint32_t error,eip,cs,flags,esp,ss,es,ds,fs,gs;
    uint32_t alt_eip,alt_cs,alt_flags,alt_esp,alt_ss,alt_es,alt_ds,alt_fs,alt_gs;
};
_Static_assert(offsetof(struct ndis_system_vm_client,eip)==36,"Client_EIP");
_Static_assert(offsetof(struct ndis_system_vm_client,es)==56,"Client_ES");
_Static_assert(offsetof(struct ndis_system_vm_client,alt_eip)==72,"Client_Alt_EIP");
_Static_assert(sizeof(struct ndis_system_vm_client)==108,"Client_Reg_Struc");
struct ndis_system_vm {
    uint8_t *low,*code;
    struct ndis_system_vm_control *control;
    struct ndis_system_vm_client *client;
    uint32_t generation,handle,code_base,low_base;
    uint8_t ldt[NDIS_SYSVM_LDT_ENTRIES][8];
    struct ndis_vxd_pm_vector vectors[256];
    struct v86 monitor;
    bool published;
    struct ndis_system_vm_lease *running;
};
struct ndis_system_vm_access {
    void *context;
    bool (*read)(void *,uint32_t,void *,unsigned);
    /* Return address must be owned code, never a kernel/call-gate selector. */
    bool (*code)(void *,uint16_t,uint32_t);
};
struct ndis_system_vm_call {
    struct ndis_system_vm_lease *lease;
    struct trap_frame returned;
    struct v86_frame real;
    bool saved_if,result_if,active;
};
/* Caller supplies owned resident memory, sealed code/control aliases and a
 * real-mode low alias. Only publish AFTER the native mapping/entry adapter
 * exists. Zero storage; no allocations or foreign execution here. */
int ndis_system_vm_init(struct ndis_system_vm *,uint32_t generation,uint32_t handle,
                       uint32_t code_base,uint32_t low_base,uint8_t *low,uint8_t *code,
                       struct ndis_system_vm_control *);
void ndis_system_vm_save_client(struct ndis_system_vm *,const struct v86_frame *);
int ndis_system_vm_owner(struct ndis_system_vm *,struct ndis_system_vm_lease *,
                         struct ndis_vxd_vm_owner *);
/* Descriptor access checks actual present/DPL/type/limit/base, including
 * expand-down and 16-bit stack-pointer arithmetic; no GDT kernel selectors. */
bool ndis_system_vm_address(const struct ndis_system_vm *,uint16_t,uint32_t,unsigned,
                            bool write,bool execute,uint32_t *linear,bool *big);
/* A breakpoint identifies the vector through its owned CS:IP. The trusted
 * client continuation supplies the interrupt frame's operand width, which
 * is independent of entry CS.D and stack SS.B. Preflight precedes changes. 0 rejects it,
 * -EAGAIN serializes another client, 1 installs an actual V86 continuation. */
int ndis_system_vm_enter(struct ndis_system_vm_lease *,const struct trap_frame *,
                         const struct ndis_system_vm_access *,unsigned frame_width,uint64_t now,uint32_t timeout_ms,
                         struct ndis_system_vm_call *);
/* Only an exact monitor sentinel return can commit results. Revocation,
 * bad stacks, faults and timeout discard results, but still drain the call. */
int ndis_system_vm_leave(struct ndis_system_vm_call *,struct trap_frame *);
void ndis_system_vm_cancel(struct ndis_system_vm_call *);
#endif
