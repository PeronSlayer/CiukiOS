/* Private DFV2 binding for the unified CiukiDOS guest (f3-56).
 * Wire layout and stack diagrams: docs/validation/f3-56-unified-binding.md.
 * Kernel-internal: no FreeDOS structure, no native pointer and no public
 * DOS interface. Version 1 (dos_file_hook) is separate and unchanged.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOS_UNIFIED_H
#define CIUKI_DOS_UNIFIED_H
#include "dos_file.h"

/* Proposed reservation, pending the lead: F000:1C00-1C3F of the protected
 * F1 page, after v1 (1800-1B53) and clear of BIOS/DPMI/mouse regions. */
#define DFV2_ROM_SEG 0xf000u
#define DFV2_SDA_RETURN_CODE 0x14u /* fx-bc-dospipe: K2043 _return_code, the INT 21h/4Dh word */
#define DFV2_DIRECT 0x1c00u
#define DFV2_LOCAL 0x1c04u
#define DFV2_EVENT 0x1c08u
#define DFV2_CRITICAL 0x1c0cu
#define DFV2_DESCRIPTOR 0x1c10u
#define DFV2_END 0x1c40u
#define DFV2_VERSION 2u
#define DFV2_FEATURES 0x3fu         /* direct, local, event, critical, late bind, fixed session OEM */
#define DFV2_DESCRIPTOR_BYTES 48u
#define DFV2_CALL_BYTES 48u
#define DFV2_BIND_BYTES 0xd0u
#define DFV2_PROCESSES 32u
#define DFV2_SFT_MAX 255u
#define DFV2_SFT_BLOCKS 16u
#define DFV2_SDA_FIELDS 10u
#define DFV2_NLS_TABLES 6u
#define DFV2_ROLE_DIRECT 1u
#define DFV2_ROLE_LOCAL 2u
#define DFV2_ROLE_EVENT 3u
#define DFV2_STATUS_CHAIN 0u
#define DFV2_STATUS_DONE 1u
/* A direct or local request ended in a DOS critical error. The driver raises it
 * through the kernel's own INT 2Fh/1206h (genuine INT 24h frame, Abort via
 * the kernel's 4C00h restart) with AX/DI/BP:SI from the record; Retry
 * re-enters the gate with call word +2Ah = 1 and the original registers. */
#define DFV2_STATUS_CRITICAL 2u
#define DFV2_FAIL_ON_INT24 83u
#define DFV2_EVENT_BIND 0u

enum dfv2_outcome {
    DFV2_REFUSED,   /* nothing written: not a valid gate call */
    DFV2_RESUME,    /* call record completed; resume after INT FE */
    DFV2_SUSPEND    /* monitor-only PENDING: run the critical callback */
};
/* SDA fields in bind-record order and their FreeDOS/RBIL offsets. */
enum dfv2_field { DFV2_ERRMODE, DFV2_INDOS, DFV2_LOCUS, DFV2_ERROR, DFV2_ACTION,
    DFV2_CLASS, DFV2_DTA, DFV2_PSP, DFV2_RETCODE, DFV2_DRIVE };
enum dfv2_nls { DFV2_COUNTRY, DFV2_UPCASE, DFV2_FUPCASE, DFV2_TERMINATOR,
    DFV2_COLLATE, DFV2_DBCS };

struct dfv2_call {
    uint32_t generation,serial;
    uint16_t role,status,flags,ax,bx,cx,dx,si,di,bp,ds,es,frame_ss,frame_sp,arg;
    uint16_t retry;           /* +2Ah: 1 = Retry of the previous CRITICAL result */
};
struct dfv2_layout {
    /* phase 0: the driver's resident registration */
    uint16_t driver_seg,driver_bytes,call_off,stack_off,stack_bytes,site[4];
    uint8_t driver_id[16];
    /* phase 1: the final FreeDOS layout */
    uint8_t kernel_id[16];
    uint16_t data_seg,data_bytes,text_seg,text_bytes,sda_bytes,sft_entry,sft_count;
    uint16_t cds_count,cds_stride,root,blocks;
    struct dos_file_far lol,sda,field[DFV2_SDA_FIELDS],sft_head,cds,nul,nls[DFV2_NLS_TABLES];
    struct dos_file_far drive_dpb; /* optional 26 x 61 query-only DPBs: kernel data, or a DOS
                                    * data 'E' sub-block, conventional or UMB (fx-dosmem) */
    struct dos_file_far block[DFV2_SFT_BLOCKS],slot[DFV2_SFT_MAX];
    uint16_t block_count[DFV2_SFT_BLOCKS];
    /* the session country/OEM definition, snapshotted at the final bind */
    uint8_t country[41],upcase[130],fupcase[130],terminator[24],collate[258],dbcs[4];
    uint8_t claim[32];
};
struct dfv2_process {
    bool used,provisional,resident;
    uint8_t kind;             /* 0 root, 1 EXEC, 26h copy, 55h child */
    uint16_t psp,parent;      /* parent is immutable after creation */
};
struct dfv2_critical { uint16_t ax,di,bp,si; bool raise; };
/* Native backend (fixture in f3-56, live VFS owner in f3-57). The adapter
 * finishes every guest check before prepare, so a successful prepare is
 * always followed by exactly one commit and nothing can fail in between;
 * a failing prepare must leave nothing reserved (its DOS error is
 * returned). request/complete return CHAIN, DONE or PENDING; they may
 * update the call's register fields and FLAGS only for DONE. A direct/local
 * request that returns DONE with critical->raise set completes with
 * DFV2_STATUS_CRITICAL and critical's AX/DI/BP:SI (f3-57). */
struct dfv2_backend {
    int (*prepare)(void *,unsigned event,uint16_t psp,uint16_t parent);
    void (*commit)(void *,unsigned event,uint16_t psp);
    enum dos_file_result (*request)(void *,unsigned role,struct dfv2_call *,struct dfv2_critical *);
    enum dos_file_result (*complete)(void *,unsigned reply,struct dfv2_call *);
    void (*destroy)(void *);
    const uint8_t *claim;     /* 32-byte INT 21h AH bitmap for the direct role, or 0 */
    void *arg;
};
struct dfv2_stats { uint32_t refused,chained,done,suspended,completed,events,binds,critical,retries; };
/* fx-bc-dos2: the PIF Memory "Protected" setting (Windows 9x fGlobalProtect,
 * PIF95.H MEMINIT_GLOBALPROTECT; Resource Kit ch. 25: the MS-DOS system area
 * protected from errant MS-DOS-based applications). The system ranges come
 * from the final bind; their provenance rule is: the DOS kernel and the VMM
 * may write them, an application-selected INT 21h buffer (USER provenance)
 * may not. The structural snapshot is re-checked at every process event; a
 * damaged system area is a contained fault (the adapter stops the VM). */
#define DFV2_PROTECT_RANGES 3u
enum dfv2_protect_kind { DFV2_PROTECT_TEXT, DFV2_PROTECT_DATA, DFV2_PROTECT_DRIVER };
struct dfv2_protect_range { uint32_t first,end; uint8_t kind; };
struct dfv2_protect {
    bool enabled,armed,violated;
    unsigned count;
    struct dfv2_protect_range range[DFV2_PROTECT_RANGES];
    uint8_t driver_header[18];  /* CIUKIDF$ header at the final bind */
    uint8_t sft_header[DFV2_SFT_BLOCKS][6];
    uint32_t refused,verified;  /* USER writes refused; structural checks passed */
    const char *violation;      /* the first damaged structure (static text) */
};
struct dos_unified {
    struct dos_file_ops memory;
    struct dfv2_backend backend;
    struct dfv2_layout layout;
    struct dfv2_process process[DFV2_PROCESSES];
    uint32_t generation,serial;
    uint32_t upper_first,upper_end; /* UMB RAM a process may occupy; empty by default */
    /* Host-owned real-mode stack RAM, supplied by the VM adapter. Only
     * direct caller iregs may use it; registered kernel areas stay low. */
    uint32_t rm_stack_first,rm_stack_end;
    uint16_t selected,owning;
    bool registered,bound,dead,pending;
    /* fx-kfix-r7 (review P2-2): the VM's A20 gate is off, so linear
     * 100000h-10FFFFh wraps onto 0-FFFFh (kept by dosvm_set_a20). */
    bool a20_off;
    uint64_t token,tokens;
    struct dfv2_call suspended;
    struct dfv2_critical critical;
    struct dfv2_stats stats;
    struct dfv2_protect protect; /* fx-bc-dos2 */
    const char *why;          /* last refusal/failure reason (static text) */
    const char *bind_refusal; /* why the one final bind failed, if it did */
    const struct dfv2_layout *staged; /* final layout during the bind's prepare/commit */
};

void dos_unified_rom(uint8_t *page_f1,uint32_t generation);
/* fx-bc-dos2 Protected: enable before the final bind (CREATE flag
 * CIUKI_DOSVM_BOOT_PROTECT). user_write: may an application-selected
 * buffer [linear, linear+bytes) be written by the VMM on its behalf? Always
 * true when Protected is off or before the bind. protect_check: verify the
 * system structures now; false (and protect.violated) when one is damaged. */
void dos_unified_protect(struct dos_unified *,bool enabled);
/* The raw linear range as the caller computed it (segment*16+offset, or a
 * protected-mode linear address); its A20-off alias is checked too. */
bool dos_unified_user_write(struct dos_unified *,uint32_t linear,uint32_t bytes);
bool dos_unified_protect_check(struct dos_unified *);
/* fx-bc-dos3: the linear spans whose code may write the protected pages
 * (the kernel image below the first MCB and the DOS-owned "SD" arena
 * blocks, conventional and UMB), read once after the final bind; the
 * count written to out[0..max), 0 when not bound or the layout is not the
 * kernel-low one the bind validated. */
struct dfv2_span { uint32_t first,end; };
unsigned dos_unified_system_spans(struct dos_unified *,struct dfv2_span *out,unsigned max);
/* The output buffer an INT 21h call (its entry registers) asks DOS to fill,
 * as linear [*linear, *linear+*bytes); false when the call has none. The
 * buffer is application-selected (USER provenance) unless the INT 21h was
 * issued from a system range (the kernel or CIUKIDF: SYSTEM provenance).
 * user_call: false when Protected refuses that buffer (CF=1, AX=5). */
bool dos_unified_int21_output(const struct dos_file_frame *,uint32_t *linear,uint32_t *bytes);
bool dos_unified_user_call(struct dos_unified *,const struct dos_file_frame *);
bool dos_unified_discover(struct dos_file_frame *);
void dos_unified_init(struct dos_unified *,uint32_t generation,const struct dos_file_ops *,const struct dfv2_backend *);
/* DOS=UMB/LOADHIGH (2026-10-25): the linear range [first, end) of the VM's
 * upper memory blocks, where a process's PSP, arena header and JFT may lie
 * (lifecycle events 1-7). Everything else the final bind reads stays
 * conventional, except the query DPB bank (fx-dosmem) and device headers
 * loaded by DEVICEHIGH (fx-emmhigh). A range outside A0000h-EFFFFh leaves none. */
void dos_unified_upper(struct dos_unified *,uint32_t first,uint32_t end);
/* live: CS:IP after INT FE, SS:SP at the gate, DS:SI (phase-0 record). */
enum dfv2_outcome dos_unified_gate(struct dos_unified *,const struct dos_file_frame *live);
/* Monitor: where the critical callback frame goes, and its return. */
bool dos_unified_callback_stack(const struct dos_unified *,uint16_t *ss,uint16_t *sp);
enum dfv2_outcome dos_unified_critical(struct dos_unified *,const struct dos_file_frame *live,unsigned reply);
/* VM stop: event 8. Idempotent; a late completion is refused. */
void dos_unified_destroy(struct dos_unified *);
/* The final layout: staged during the bind transaction, then published. */
const struct dfv2_layout *dos_unified_layout(const struct dos_unified *);
/* f3-57 Amendment 1: after a refused final bind (activation), true when the
 * monitor must stop the VM at this lifecycle gate call, i.e. unless
 * CIUKIDF.SYS was loaded with /LOCAL (control block v3: +16h is the offset of
 * its policy byte). token receives a [a-z0-9_] reason, preferring detail
 * (the backend's refusal) over the adapter's. Refusals at other gates and
 * the phase-0 registration (driver not installed) are not activations. */
bool dos_unified_activation_stop(struct dos_unified *,const char *detail,char *token,size_t bytes);
#endif
