/* Kernel-owned DPMI 0.9 host: private state shared by dpmi*.c and dosvm.c.
 * Research and decisions: docs/design/f3-acceptance.md, section f3-04.
 * Included by dosvm_internal.h after dosvm_memory.h (struct vm_block).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DPMI_INTERNAL_H
#define CIUKI_DPMI_INTERNAL_H
#include <ciuki/dpmi.h>

#define DPMI_LDT_ENTRIES 1024u          /* 8 KiB per VM, supervisor memory */
#define DPMI_SPECIFIC 16u               /* 000Dh: indices 0-15 never used by the host */
#define DPMI_CLIENTS 4u                 /* nested clients per VM */
#define DPMI_CALLBACKS 16u              /* per client (0.9 minimum) */
#define DPMI_DEPTH 32u                  /* suspended transitions per VM (8 nested levels use 16) */
#define DPMI_BLOCKS 128u
#define DPMI_DOS_BLOCKS 32u
#define DPMI_WATCH 4u
#define DPMI_LOCK_PAGES (DOSVM_PAGES + VM_POOL_PAGES)
#define DPMI_LOCK_MAX UINT32_MAX
/* Ordinary-boot refusals: one bucket per published row and one for unknown
 * functions. The budget belongs to the VM lifetime, not a DPMI client. */
#define DPMI_FAIL_BUCKETS (DPMI_ROW_WORDS * 32u + 1u)
struct dpmi_fail_log {
    uint64_t tick[DPMI_FAIL_BUCKETS];
    uint8_t emitted[DPMI_FAIL_BUCKETS];
};
#define DPMI_HSTACK_BYTES 16384u        /* locked PM stack, segment-limit guarded */
/* fx-dosvm-beta1: 0500h keeps 16 pages (one per block a client may round
 * up in its own arithmetic) back from a pool larger than twice that. */
#define DPMI_QUERY_RESERVE (16u * 4096u)
#define DPMI_HSTACK_RESERVE 256u
/* Real-mode host stack: UMA pages C6000h-C7FFFh (writable, outside the UMB
 * arena and the EMS frame); 512 bytes per nested reflection (0.9: >= 200h). */
#define DPMI_RSTACK_SEG 0xC600u
#define DPMI_RSTACK_PAGE 0xC6u
#define DPMI_RSTACK_PAGES 2u
#define DPMI_RSTACK_BYTES 0x2000u
#define DPMI_RSTACK_LEVEL 0x200u
/* fx-dpmi21: MS-DOS API translation buffer (TLB), UMA pages C2000h-C5FFFh
 * below the real-mode stack (writable guest pages, outside the UMB arena
 * and the EMS frame). One 128-byte DTA mirror per client, then a stack of
 * per-call buffers that every record releases like the real-mode stack. */
#define DPMI_TLB_SEG 0xC200u
#define DPMI_TLB_PAGE 0xC2u
#define DPMI_TLB_PAGES 4u
#define DPMI_TLB_BYTES 0x4000u
#define DPMI_TLB_DTA 0x80u
#define DPMI_TLB_DATA (DPMI_TLB_DTA * DPMI_CLIENTS)
#define DPMI_XMEM 16u                   /* INT 21h/48h blocks per client */
_Static_assert(DPMI_TLB_PAGE + DPMI_TLB_PAGES == DPMI_RSTACK_PAGE, "TLB below the real-mode stack");
_Static_assert(((uint32_t)DPMI_TLB_SEG << 4) == (uint32_t)DPMI_TLB_PAGE << 12, "TLB segment");

/* LDT layout: client allocations from index 16 up, host entries at the top. */
#define DPMI_IDX_CODE (DPMI_LDT_ENTRIES - 1u)
#define DPMI_IDX_STACK (DPMI_LDT_ENTRIES - 2u)
#define DPMI_IDX_TEMP (DPMI_LDT_ENTRIES - 2u - DPMI_DEPTH) /* callback real SS, one per depth */
#define DPMI_IDX_LAST_CLIENT (DPMI_IDX_TEMP - 1u)
#define DPMI_SEL(index) ((uint16_t)(((index) << 3) | 7u))
#define DPMI_HOST_CS DPMI_SEL(DPMI_IDX_CODE)
#define DPMI_HOST_SS DPMI_SEL(DPMI_IDX_STACK)

/* V86 stubs, segment F000h, each "INT FEh; HLT; HLT" (page F1000h). */
#define DPMI_RM_ENTRY 0x1040u
#define DPMI_RM_RETURN 0x1044u
#define DPMI_RM_RAW 0x1048u
#define DPMI_RM_SAVE 0x104Cu
#define DPMI_RM_CALLBACK 0x1100u        /* + 4 * (client * 16 + slot) */
#define DPMI_RM_END (DPMI_RM_CALLBACK + 4u * DPMI_CLIENTS * DPMI_CALLBACKS)
/* Protected-mode host stubs: HLT bytes in the host code segment at linear
 * F1200h. A ring-3 HLT faults (#GP 0) at an address only the host owns. */
#define DPMI_PM_BASE 0xF1200u
#define DPMI_PM_INT 0x000u              /* default handler of vector n: +n */
#define DPMI_PM_EXC 0x100u              /* default exception handler n: +n */
#define DPMI_PM_IRQRET 0x120u           /* hardware interrupt return (IRET) */
#define DPMI_PM_EXCRET 0x121u           /* exception handler return (RETF) */
#define DPMI_PM_CBRET 0x122u            /* real-mode callback return (IRET) */
#define DPMI_PM_RAW 0x123u              /* raw PM -> real switch (JMP FAR) */
#define DPMI_PM_SAVE 0x124u             /* state save/restore (CALL FAR) */
#define DPMI_PM_SOFTRET 0x125u          /* INT 1Ch/23h/24h reflected from real mode */
#define DPMI_PM_MSDOS 0x126u            /* MS-DOS API extension (CALL FAR) */
/* fx-dosvesa2: the VBE 4F0Ah protected-mode entries (vbe_pm.inc) far-call
 * these from the client's own 32-bit code segment; the selector and offsets
 * are assembled into the relocatable ROM table. */
#define DPMI_PM_VBE_WINDOW 0x127u       /* Function 05h (CALL FAR, 32-bit) */
#define DPMI_PM_VBE_START 0x128u        /* Function 07h, DX:CX dword offset */
#define DPMI_PM_VBE_PALETTE 0x129u      /* Function 09h, ES:EDI selector */
#define DPMI_PM_LIMIT 0x1FFu

enum dpmi_kind { DPMI_FREE, DPMI_CLIENT, DPMI_FIXED, DPMI_DOS, DPMI_ALIAS, DPMI_HOST };
enum dpmi_rec_kind {
    DPMI_REC_REALCALL = 1,              /* 0300h-0302h: PM suspended in V86 */
    DPMI_REC_REFLECT,                   /* default PM handler reflected to V86 */
    DPMI_REC_HOSTCALL,                  /* host-issued real-mode INT 21h */
    DPMI_REC_PMINT,                     /* PM handler of an IRQ or INT 1Ch/23h/24h */
    DPMI_REC_CALLBACK,                  /* 0303h procedure */
    DPMI_REC_EXCEPTION,                 /* 0203h handler */
};
enum dpmi_op { DPMI_OP_ENTRY = 1, DPMI_OP_DOS_ALLOC, DPMI_OP_DOS_FREE, DPMI_OP_DOS_RESIZE, DPMI_OP_TERMCHECK };
#define DPMI_RF_IRET 1u                 /* REFLECT: emulate IRET from the PM stack on return */
#define DPMI_RF_HWINT 2u                /* restore the interrupted frame completely */
#define DPMI_RF_RESULTS 4u              /* PMINT from V86: copy registers back (INT 23h/24h) */
#define DPMI_RF_XLAT 8u                 /* REFLECT: translated MS-DOS INT 21h or INT 10h (dpmi_dos.c) */
/* Existing F3-44 ISR obligation bound; also used for V86 IRQ completion.
 * VPICD's configurable IRET timeout model, with our existing 50 ms policy. */
#define DPMI_ISR_WAIT_MS 50u

struct dpmi_vec { uint32_t off; uint16_t sel; };
/* fx-dpmi21: what a translated INT 21h gives back once DOS returns. A
 * buffer is a client linear range (validated when the call was issued)
 * and its TLB copy; 09h/3Fh/40h keep their progress across chunks. */
struct dpmi_xbuf { uint32_t lin; uint16_t tlb, size; uint8_t flags; };
struct dpmi_xlat {
    struct dpmi_xbuf out[2];
    uint32_t lin, total, done;          /* 09h/3Fh/40h client range and progress */
    uint16_t chunk, tlb;
    uint8_t restore;                    /* registers given back their protected-mode values */
    bool direct, last;
};
struct dpmi_record {
    uint8_t kind, client, vector, flags, op;
    bool saved_pm;
    bool isr_measured, isr_expired;
    uint8_t isr_irq;
    uint64_t isr_tsc, isr_tick;
    bool decode_valid;
    uint16_t decode_cs;
    uint32_t decode_eip;             /* interrupted boundary proof, HWINT only */
    bool decode_stack_valid;
    uint32_t decode_stack[8];
    bool decode_ds_valid;
    uint32_t decode_stack_linear, decode_ds_base;
    struct v86_frame saved;
    uint32_t lock_top;
    uint16_t rstack_top, tlb_top;
    uint16_t sel;                       /* call structure / frame selector */
    uint32_t off;                       /* call structure / frame offset */
    uint32_t arg[4];
    struct dpmi_xlat xlat;              /* DPMI_RF_XLAT only */
};
struct dpmi_callback { bool used; uint16_t sel, struct_sel; uint32_t off, struct_off; };
/* 2026-10-25: a saved flags image the monitor planted TF in at a CLI
 * (dpmi_dispatch.c arm_flags_image). A stack image (PUSHF; CLI) can be
 * proven popped or overwritten later; a register image (PUSHF; POP r; CLI)
 * cannot, and is forgotten at the next arm as before. fx-tfleak: a
 * forgotten image whose TF was not taken out leaves a loose token. */
#define DPMI_IF_ARMED_MAX 8u
struct dpmi_armed {
    uint32_t offset, image;          /* SS:offset of a stack image, planted value */
    uint16_t ss;
    uint8_t width, client, depth;    /* depth: host records when it was planted */
    bool stack;
    bool popped;                    /* observed past ESP: never an enclosing image again */
};
/* fx-tfleak (2026-10-31): a planted TF that lost its owner while it may
 * still be loaded (dpmi_dispatch.c loose_add). It claims one otherwise
 * unowned single step of its client at its depth within DPMI_IF_LOOSE_MS. */
#define DPMI_IF_LOOSE_MAX 8u
#define DPMI_IF_LOOSE_MS 1000u
struct dpmi_loose {
    uint64_t tick;
    uint8_t client, depth;
};
struct dpmi_client {
    uint8_t suspended_if_armed;      /* parent's deferred flags restores across a child */
    struct dpmi_armed suspended_armed[DPMI_IF_ARMED_MAX];
    bool used;
    bool resident;                   /* fx-dosvm-beta1: ended with INT 21h/31h, kept */
    uint16_t psp, env, psp_sel, env_sel, rm_ss, rm_sp, rm_cs, rm_ip;
    unsigned depth_base;
    struct dpmi_vec saved_vec[256], saved_exc[32];
    struct dpmi_callback cb[DPMI_CALLBACKS];
    /* fx-dpmi21: the protected-mode DTA (INT 21h/1Ah) and DOS memory
     * blocks (48h) of this client; a DTA above 1 MiB is mirrored. */
    bool dta_set, dta_mirror;
    uint16_t dta_sel;
    uint32_t dta_off;
    struct dpmi_xmem { uint32_t handle; uint16_t sel, count, paras; } xmem[DPMI_XMEM];
};
struct dpmi_block { struct vm_block b; uint32_t handle; uint8_t owner; };
struct dpmi_dos { uint16_t seg, paras, sel, count; uint8_t owner; };
struct dpmi_watch { bool used, hit; uint8_t owner, size, type; uint32_t addr; };
/* fx-16: a CLI site whose PUSHF[;POP r] adjacency was proven by the
 * forward decode from an observed boundary (flags_preceding). The bytes
 * [linear-len, linear) are kept and compared on every reuse; the saved
 * image is still checked against the live flags at each CLI. */
#define DPMI_CLI_SITES 32u
#define DPMI_CLI_BYTES 16u
struct dpmi_cli_site {
    uint32_t linear, used;
    uint8_t pop, width, len, big, client;
    bool provisional;               /* pattern rule only, no forward decode yet */
    uint8_t code[DPMI_CLI_BYTES];
};
/* fx-16 IF-tracking evidence (per VM, internal, not ABI). */
struct dpmi_cli_stats {
    uint32_t candidates, hits, proved, control, pattern, missed;
    uint32_t seeds, seeds_skipped, irq_proofs, irq_proofs_skipped;
    uint32_t unprovable;            /* t23-dosperf: no PUSHF/POP r before the CLI */
    uint32_t loose, loose_claimed;  /* fx-tfleak: owners lost while TF may live, traps they claimed */
};
struct dpmi {
    uint32_t ldt[DPMI_LDT_ENTRIES][2] __attribute__((aligned(8)));
    uint8_t kind[DPMI_LDT_ENTRIES], owner[DPMI_LDT_ENTRIES];
    bool active, bits32, shadow, rm_a20;
    /* fx-dos26: checked RMCS translation, not a physical pointer. Raw LDT
     * identity and current page permissions are checked on every use. */
    struct {
        uint32_t desc[2], off, linear;
        uint16_t sel;
        bool valid;
    } real_cache;
    struct { uint32_t cache_hits, cache_misses, bios, iret; } chain;
    /* f3-06 POPF compatibility: a flags image saved before a CLI carries
     * TF, so its POPF/IRET traps once (dpmi_dispatch.c). 2026-10-25: the
     * number of planted images still owned, armed[0..if_armed-1], newest
     * last. A live stack image of an enclosing region stays owned beside a
     * newer one (Watcom's TEST [EBP+5],2/CLI/JZ/STI/POPFD restore re-enables
     * virtual IF inside an outer region, whose image keeps its TF); any
     * other image is forgotten at the next arm or owned trap, as the single
     * owner flag was (dpmi_dispatch.c armed_live). */
    uint8_t if_armed;
    struct dpmi_armed armed[DPMI_IF_ARMED_MAX];
    /* fx-tfleak: planted TFs without a located owner (oldest first), and
     * the client's own TF: its exception handler returned a frame with TF
     * set (a DPMI debugger's step), so single steps are the client's. */
    uint8_t if_loose;
    struct dpmi_loose loose[DPMI_IF_LOOSE_MAX];
    bool client_tf;
    /* f3-15: pending-IRQ recovery, separate from saved-image/return TF.
     * An owned step is consumed only in its original client/depth/stack. */
    bool if_waiting, if_step, if_restore_step, if_restore_vif;
    uint16_t if_steps, if_step_cs, if_step_ss, if_target_cs;
    uint8_t if_step_depth, if_step_client, if_records;
    uint32_t if_target_eip, if_target_sp;
    uint64_t if_wait_tick;
    /* fx-raptorkbd: if_traced: every instruction since the client's own
     * trapped CLI was observed (a retired recovery step, or a trap at the
     * boundary where the client was resumed), so virtual IF is known to be
     * clear and the f3-44 time bound does not shorten the region.
     * if_trace_live: the boundary the client was last resumed at under that
     * proof (dpmi_dispatch.c if_trace_exit). */
    bool if_traced, if_trace_live;
    uint8_t if_trace_depth, if_trace_client;
    uint16_t if_trace_cs, if_trace_ss;
    uint32_t if_trace_eip, if_trace_esp;
    /* f3-34: sparse execute hints plus bounded fallback at safe boundaries. */
    uint16_t return_steps;
    bool return_step, return_replan;
    uint16_t return_step_cs, return_step_target_cs;
    uint8_t return_irqs;
    uint64_t return_tick;
    uint8_t return_depth, return_client;
    uint16_t return_cs, return_ss, return_origin_cs;
    uint8_t return_slot, return_hops;
    uint32_t return_eip, return_linear;
    uint32_t return_code_desc[2], return_stack_desc[2], return_origin_desc[2];
    bool decode_valid;
    uint16_t decode_cs;
    uint32_t decode_eip;            /* known boundary at entry/previous trap return */
    bool decode_stack_valid;
    uint32_t decode_stack[8];       /* root return proof, captured at that boundary */
    bool decode_ds_valid;
    uint32_t decode_stack_linear, decode_ds_base;
    /* fx-16: proven CLI sites and the boundary-seeding demand. Seeds
     * (return tracker breakpoints, IRQ-boundary proofs, stack snapshots)
     * serve only CLI proofs; once every flags-saving CLI is a proven site
     * for DPMI_SEED_IDLE_MS, no seed is acquired until a CLI misses.
     * fx-q1track: an unsettled client's demand lapses DPMI_SEED_IDLE_MS
     * after the reset (client entry/exit) unless a CLI misses. */
    struct dpmi_cli_site cli_site[DPMI_CLI_SITES];
    uint32_t cli_clock;
    uint64_t cli_miss_tick;         /* fx-doomwin: last CLI left without a cached site */
    uint64_t cli_reset_tick;        /* fx-q1track: dpmi_cli_sites_reset */
    bool cli_settled;               /* a site was proven since the last reset */
    struct dpmi_cli_stats cli;
    uint16_t shadow_cs;             /* STI shadow: CS:EIP of the shadowed instruction */
    uint32_t shadow_eip;
    /* t23-dosperf review (2026-10-25): the monitor's own single step of
     * the shadowed instruction when a physical IRQ lands at its address
     * with a virtual IRQ deliverable (dpmi_dispatch.c shadow_trap); owned
     * in this stack/depth/client like the f3-15 recovery step. */
    bool shadow_step;
    uint16_t shadow_step_ss;
    uint8_t shadow_step_depth, shadow_step_client;
    uint32_t shadow_steps;
    unsigned clients, depth;
    uint32_t lock_top, dr7, serial;
    uint16_t rstack_top, tlb_top;
    /* fx-dpmi21: translated INT 21h calls, refusals and their records
     * (the first eight, then at most one per second). */
    uint32_t xlat_calls, xlat_refused, xlat_records;
    uint64_t xlat_record_tick;
    struct vm_block hstack;
    struct dpmi_vec vec[256], exc[32];
    struct dpmi_client client[DPMI_CLIENTS];
    struct dpmi_record rec[DPMI_DEPTH];
    struct dpmi_block block[DPMI_BLOCKS];
    struct dpmi_dos dos[DPMI_DOS_BLOCKS];
    struct dpmi_watch watch[DPMI_WATCH];
    /* One pool pin per nonzero logical count; nesting is independent of
     * the pool's pin width (fx-dpmiconf-host.md). */
    uint32_t lock[DPMI_LOCK_PAGES];
    uint8_t pageable[32];
    struct dpmi_stats stats;
    /* fx-dosvm-beta1: [dpmi] exception records, the first eight then at
     * most one per second (a crash dump would otherwise flood them). */
    uint32_t exc_records;
    uint64_t exc_record_tick;
    /* fx-jazznp: the first record of each vector is written even past that
     * budget (Borland RTM's demand-load #NP faults spent it and hid what
     * ended Jazz Jackrabbit); records left out since the last written one
     * are counted, and the last exception is kept for "[dpmi] exit". */
    uint32_t exc_vectors, exc_suppressed;
    struct dpmi_exc_note {
        uint32_t error, eip, esp;
        uint16_t cs, ss;
        uint8_t vector, depth;
        uint64_t tick;
    } exc_last;
};

struct dosvm;
/* Decoded descriptor for host-side checks and address translation. */
struct dpmi_seg {
    uint32_t base, limit;
    uint8_t access;
    bool valid, present, code, readable, writable, down, big, conforming;
    unsigned dpl;
};

/* dpmi_desc.c */
void dpmi_desc_set(uint32_t d[2], uint32_t base, uint32_t limit, uint8_t access, uint8_t ext);
uint32_t dpmi_desc_base(const uint32_t d[2]);
uint32_t dpmi_desc_limit(const uint32_t d[2]);
bool dpmi_gdt_descriptor(const struct dosvm *, uint16_t sel, uint32_t d[2]);
bool dpmi_seg(const struct dosvm *, uint16_t sel, struct dpmi_seg *);
bool dpmi_ptr(struct dosvm *, uint16_t sel, uint32_t off, uint32_t bytes, bool write, uint32_t *linear);
int dpmi_alloc_ldt(struct dosvm *, unsigned count, uint8_t kind, uint8_t owner);
void dpmi_free_ldt(struct dosvm *, unsigned index);
int dpmi_seg_data(struct dosvm *, uint8_t kind, uint8_t owner, uint32_t base, uint32_t limit, bool big);
bool dpmi_code_selector(const struct dosvm *, uint16_t sel, uint32_t off);
bool dpmi_frame_check(struct dosvm *, struct v86_frame *);
int dpmi_ldt_service(struct dosvm *, struct v86_frame *, unsigned ax);
uint16_t dpmi_segment_selector(struct dosvm *, uint16_t seg);   /* 0002h alias, 0 if none left */
bool dpmi_selector_segment(const struct dosvm *, uint16_t sel, uint16_t *seg);
void dpmi_zero_segments(struct dosvm *, struct v86_frame *, uint16_t sel);
bool dpmi_client_ptr(struct dosvm *, struct v86_frame *, uint16_t sel, uint32_t off, uint32_t bytes, bool write, uint32_t *linear);
uint32_t dpmi_off(const struct dosvm *, uint32_t reg);
bool dpmi_vendor_entry(struct dosvm *, struct v86_frame *);

/* dpmi_switch.c */
int dpmi_push_record(struct dosvm *, const struct v86_frame *, uint8_t kind, struct dpmi_record **);
void dpmi_lock_below(struct dosvm *, const struct v86_frame *);
void dpmi_set_pm(struct dosvm *, bool pm);
int dpmi_rm_stack(struct dosvm *, uint16_t *ss, uint16_t *sp);
int dpmi_to_real_int(struct dosvm *, struct v86_frame *, uint8_t kind, uint8_t vector, uint8_t flags);
int dpmi_hostcall(struct dosvm *, struct v86_frame *, uint8_t op, const struct v86_frame *regs);
int dpmi_real_int(struct dosvm *, struct v86_frame *, uint8_t vector, uint16_t image);
bool dpmi_rm_target_live(struct dosvm *, uint16_t cs, uint16_t ip);
bool dpmi_rm_pop(struct dosvm *, struct v86_frame *, uint16_t *);
int dpmi_v86_return(struct dosvm *, struct v86_frame *);
int dpmi_chain_return(struct dosvm *, struct v86_frame *);
int dosvm_deliver_irq(struct dosvm *, struct v86_frame *); /* retire a logical RM return boundary */
int dpmi_translation(struct dosvm *, struct v86_frame *, unsigned ax);
int dpmi_callback_enter(struct dosvm *, struct v86_frame *, unsigned slot);
/* Host asynchronous far call; REFLECT/HWINT record preserves the complete
 * interrupted continuation, including nested PM callbacks. */
int dpmi_to_real_call(struct dosvm *, struct v86_frame *, uint16_t cs, uint16_t ip,
                      uint16_t return_ip);
int dpmi_callback_return(struct dosvm *, struct v86_frame *);
int dpmi_raw_to_pm(struct dosvm *, struct v86_frame *);
int dpmi_raw_to_real(struct dosvm *, struct v86_frame *);
int dpmi_far_return(struct dosvm *, struct v86_frame *);
bool dpmi_push(struct dosvm *, struct v86_frame *, uint32_t value, unsigned width);
bool dpmi_pop(struct dosvm *, struct v86_frame *, uint32_t *value, unsigned width);
void dpmi_unwind(struct dosvm *, unsigned depth);

/* dpmi_dispatch.c */
int dpmi_pm_interrupt(struct dosvm *, struct v86_frame *, uint8_t vector);
int dpmi_exception(struct dosvm *, struct v86_frame *, unsigned vector, uint32_t error);
int dpmi_default_int(struct dosvm *, struct v86_frame *, uint8_t vector, bool iret);
int dpmi_enter_pm_handler(struct dosvm *, struct v86_frame *, uint8_t vector, uint8_t flags);
int dpmi_stub_trap(struct dosvm *, struct v86_frame *, uint32_t offset);
bool dpmi_handler_live(struct dosvm *, struct dpmi_vec);
void dpmi_cli_sites_reset(struct dosvm *);  /* fx-16: client entry/exit */
void dpmi_trace_irq_target(struct dosvm *, const struct v86_frame *, const char *, uint8_t, struct dpmi_vec);

/* dpmi_dos.c (fx-dpmi21) */
int dpmi_dos_int21(struct dosvm *, struct v86_frame *);
int dpmi_dos_int10(struct dosvm *, struct v86_frame *);  /* fx-modex: section 9.1 pointers */
int dpmi_dos_return(struct dosvm *, struct v86_frame *, const struct dpmi_record *, const struct v86_frame *result);

/* dpmi.c */
int dpmi_int31(struct dosvm *, struct v86_frame *);
int dpmi_entry(struct dosvm *, struct v86_frame *);
int dpmi_entry_complete(struct dosvm *, struct v86_frame *, uint16_t psp);
void dpmi_reload_debug(struct dosvm *);
void dpmi_return_cancel(struct dosvm *);
void dpmi_irq_resync(struct dosvm *, struct v86_frame *);
int dpmi_terminate(struct dosvm *, bool from_pm);
void dpmi_exit_record(struct dosvm *, uint8_t vector, uint16_t ax, bool from_pm);
void dpmi_resident(struct dosvm *);
int dpmi_terminate_int(struct dosvm *, struct v86_frame *, uint8_t vector, const struct v86_frame *regs);
int dpmi_dos_complete(struct dosvm *, struct v86_frame *, struct dpmi_record *, const struct v86_frame *result);
void dpmi_stat(struct dosvm *, unsigned ax);
bool dpmi_linear_owned(struct dosvm *, uint32_t linear, uint32_t bytes);
static inline bool dpmi_is_pm_stub(uint16_t cs, uint32_t eip, uint32_t off) { return cs == DPMI_HOST_CS && eip == off; }

static inline void dpmi_carry(struct v86_frame *f, bool set)
{ f->tf.eflags = (f->tf.eflags & ~1u) | (set ? 1u : 0); }
static inline void dpmi_low(uint32_t *reg, uint32_t value)
{ *reg = (*reg & 0xFFFF0000u) | (uint16_t)value; }
#endif
