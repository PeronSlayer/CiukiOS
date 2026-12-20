/* SPDX-License-Identifier: MIT
 * f5-19b wave 0 (fx-bc-w16rt): the Win16 host runtime ABI, frozen 2026-11-06.
 *
 * One header for the three configurations the contract names
 * (win16-subsystem-contract.md P9): the kernel (records only, through
 * <ciuki/w32_win16.h>), the runtime (sdk/win16/rt) and the host mock. Every
 * record below has a fixed layout checked by tests/host/win16/abi16_test.c;
 * lane w16ui (f5-19c) codes against it. Additions go at the end of a record
 * or as new records; no field moves after the freeze.
 *
 * Sources: Windows 3.1 SDK Programmer's Reference vol. 1 (callback prologs,
 * MakeProcInstance), vol. 4 (NE format, Appendix K of the DDK), Open Watcom
 * cstrtw16.asm (__nullarea, InitTask use), DPMI 0.9 (INT 31h), Intel SDM
 * Vol. 3A 3.4.5/3.5 (descriptors, LDT); Wine's 16-bit sources are cited as
 * reference behaviour (ne_module.c, ne_segment.c, task.c, global.c, local.c,
 * thunk.c, selector.c), never copied. */
#ifndef CIUKI_WIN16_ABI16_H
#define CIUKI_WIN16_ABI16_H
#include <stdbool.h>
#include <stdint.h>
#include <ciuki/w32_win16.h>

#define W16_ABI_VERSION 2u
/* v2: owned D/B=1 descriptors and full EIP/ESP RUN validation.
 * v1 record layouts remain unchanged; USE32 NE loading is opt-in. */

/* ---- P6 policy bounds (measured under G08; policy until then) ---- */
/* v2 full-offset address. Existing 16:16 records retain their v1 layout. */
struct w16_address32 {
    uint32_t offset;
    uint16_t selector;
    uint16_t reserved;
};
#define W16_SELF_USE32 0x80u

#define W16_LDT_CAPACITY W32_LDT_CAPACITY_DEFAULT  /* 1,024 LDT entries per host */
#define W16_LDT_RESERVED 16u          /* entries 0-15: INT 31h 000Dh specific descriptors */
#define W16_SELECTOR_RUN_MAX W32_LDT_RUN_MAX
#define W16_TASKS_MAX 8u
#define W16_CALLBACK_DEPTH 32u        /* nested callback levels per task (DPMI_DEPTH) */
#define W16_PROC_THUNKS_MAX 512u      /* MakeProcInstance thunks per task */
#define W16_RM_CALLBACKS_MAX 16u      /* INT 31h 0303h per host, never invoked */
#define W16_MESSAGE_COPY_MAX 65536u   /* one synchronous message copy */
#define W16_MODULES_MAX 128u          /* loaded NE modules per host */
#define W16_HUGE_INCREMENT 8u         /* __AHINCR: selector step between 64 KiB tiles */
#define W16_HUGE_SHIFT 3u             /* __AHSHIFT */

/* ---- P3 arena: DOS-addressable memory with real-mode identities ---- */
#define W16_ARENA_BASE 0x10000u       /* paragraph 1000h; below it the null guard */
#define W16_ARENA_END 0xA0000u        /* paragraph A000h */
#define W16_ARENA_PARAGRAPH_FIRST 0x1000u
#define W16_ARENA_PARAGRAPH_END 0xA000u
#define W16_PSP_BYTES 256u
#define W16_PSP_ENVIRONMENT 0x2cu     /* environment selector */
#define W16_PSP_JFT 0x18u             /* 20-entry job file table */
#define W16_PSP_JFT_COUNT 0x32u
#define W16_PSP_JFT_POINTER 0x34u
#define W16_PSP_COMMAND_TAIL 0x80u    /* length byte, text, 0Dh */
#define W16_DOS_HANDLES_DEFAULT 20u

/* ---- P4 INSTANCEDATA: the first words of every automatic data segment ---- */
#define W16_INSTANCEDATA_NULL 0x00u
#define W16_INSTANCEDATA_OLD_SS_SP 0x02u
#define W16_INSTANCEDATA_LOCAL_HEAP 0x06u
#define W16_INSTANCEDATA_ATOM_TABLE 0x08u
#define W16_INSTANCEDATA_STACK_TOP 0x0au      /* lowest valid stack offset */
#define W16_INSTANCEDATA_STACK_MIN 0x0cu      /* lowest SP seen */
#define W16_INSTANCEDATA_STACK_BOTTOM 0x0eu   /* highest stack offset */
#define W16_INSTANCEDATA_BYTES 0x10u
struct w16_instancedata {               /* 16 bytes, little-endian words */
    uint16_t null_word, old_ss, old_sp, local_heap, atom_table;
    uint16_t stack_top, stack_min, stack_bottom;
};

/* ---- P4 register images: the 16-bit frame the runtime builds ---- */
struct w16_regs {                       /* 48 bytes; the RUN record's register subset */
    uint32_t eax, ebx, ecx, edx, esi, edi, ebp, esp;
    uint16_t cs, ss, ds, es, fs, gs;
    uint16_t ip, flags;
};
enum w16_entry_kind { W16_ENTRY_PROGRAM = 1, W16_ENTRY_LIBRARY, W16_ENTRY_WEP };
#define W16_WEP_FREE_DLL 0u
#define W16_WEP_SYSTEM_EXIT 1u
/* Program entry: AX 0, BX stack, CX heap, DX 0, SI hPrevInstance, DI hInstance,
 * BP 0, DS DGROUP, ES PSP, SS:SP DGROUP:SP. After InitTask (register
 * convention): AX 1/0, BX tail offset, CX pStackTop, DX nCmdShow, SI/DI
 * unchanged, ES PSP, a zero word pushed. Library entry: AX returned, CX heap
 * size, DI instance handle, DS DGROUP or 0, ES:SI 0. The tables live in
 * sdk/win16/rt/ldr16.c (w16_entry_regs) and are checked by abi16_test.c. */

/* Exported-prolog patterns and patches (P4; Wine ne_segment.c:510-570). */
#define W16_PROLOG_PUSH_DS_POP_AX "\x1e\x58\x90"   /* push ds; pop ax; nop */
#define W16_PROLOG_MOV_AX_DS "\x8c\xd8\x90"        /* mov ax, ds; nop */
#define W16_PROLOG_MOV_AX_IMM 0xb8u                /* mov ax, DGROUP */
#define W16_PROLOG_NOP 0x90u
#define W16_ENTRY_FLAG_EXPORTED 0x01u              /* Appendix K Figure K-4 */
#define W16_ENTRY_FLAG_SINGLE_DATA 0x02u

/* MakeProcInstance thunk: B8 sel EA off seg (mov ax, sel; jmp far). */
#define W16_PROC_THUNK_BYTES 8u
#define W16_PROC_THUNK_FREED 0xccu  /* a freed thunk becomes INT 3 events */
struct w16_proc_thunk {
    uint8_t mov_ax, sel_lo, sel_hi, jmp_far, off_lo, off_hi, seg_lo, seg_hi;
};

/* CATCHBUF: nine words, Windows layout (Wine thunk.c, Catch16). */
enum w16_catchbuf_word { W16_CATCH_IP, W16_CATCH_CS, W16_CATCH_SP, W16_CATCH_BP,
                         W16_CATCH_SI, W16_CATCH_DI, W16_CATCH_DS, W16_CATCH_UNUSED,
                         W16_CATCH_SS, W16_CATCH_WORDS };

/* GetWinFlags / __WINFLAGS (P4): WF_PMODE | WF_CPU486 | WF_ENHANCED | WF_80x87 | WF_PAGING. */
#define W16_WINFLAGS 0x0c29u
/* D-VER identity (P8). fx-inst-win16 round 3 (2026-11-19): Windows 98 reports
 * Windows 3.98 to 16-bit GetVersion callers (Windows 98 Resource Kit, ch. 25
 * "Fixing Version-Checking Errors": "Windows 98 tries to accommodate this possible
 * version-checking error by reporting 3.98 as the version"; Windows 95 reports
 * 3.95: Microsoft KB Q131371, Raymond Chen, devblogs.microsoft.com/oldnewthing/
 * 20040213-00/?p=40633). Earlier rounds answered 3.95 (Wine 10.0 krnl386.exe16
 * GetVersion16 answers MAKEWORD(3,95) for every 9x version: a recorded departure).
 * The DOS version is in the high word (Windows 3.1 SDK GetVersion: major in the
 * high byte); Windows 98's DOS is 7.10 (Wine reports 7.0). INT 2Fh 1600h returns
 * AL = 4, AH = 10 on Windows 98. */
#define W16_VERSION_WINDOWS 0x6203u  /* AL major 3, AH minor 98 */
#define W16_VERSION_DOS 0x070au      /* major 7 (high byte), minor 10 */
#define W16_VERSION_GETVERSION 0x070a6203u
/* WIN.INI [Compatibility] <module>=0x00200000 (Windows 98 Resource Kit, ch. 25): the
 * task sees Windows 3.10 from GetVersion; the DOS version in the high word is kept. */
#define W16_COMPAT_WINVER31 0x00200000u
#define W16_VERSION_WIN31 0x0a03u    /* AL major 3, AH minor 10 */
#define W16_VERSION_INT2F_1600 0x0a04u /* AX: AL major 4, AH minor 10 */

/* Self-loading header in segment 1 (P4; Wine ne_segment.c:70-84). */
#define W16_SELFLOAD_VERSION 0x00u
#define W16_SELFLOAD_BOOT_APP 0x04u
#define W16_SELFLOAD_LOAD_APP_SEG 0x08u
#define W16_SELFLOAD_MY_ALLOC 0x10u
#define W16_SELFLOAD_ENTRY_ADDR_PROC 0x14u
#define W16_SELFLOAD_EXIT_PROC 0x18u
#define W16_SELFLOAD_SET_OWNER 0x24u
#define W16_SELFLOAD_STACK_BYTES 0xff00u

/* ---- Transitions: stubs and typed thunks (P4 "Transitions") ---- */
#define W16_STUB_INT 0xf0u            /* INT F0h: no gate, so a #GP event (error code F0h*8+2) */
#define W16_STUB_BYTES 4u             /* CD F0 CC CC per stub */
#define W16_STUB_RETURN 0u            /* stub 0: the 32->16 callback return address */
#define W16_STUB_FIRST_API 1u
#define W16_STUBS_PER_SEGMENT (65536u / W16_STUB_BYTES)
#define W16_GP_ERROR_CODE(vector) (((uint32_t)(vector) << 3) | 2u)
struct w16_stub_bytes { uint8_t int_opcode, vector, fill0, fill1; };

enum w16_convention { W16_CC_PASCAL = 1, W16_CC_CDECL, W16_CC_REGISTER };
enum w16_return { W16_RET_VOID = 0, W16_RET_WORD, W16_RET_LONG };
enum w16_export_kind { W16_EXPORT_STUB = 1, W16_EXPORT_CONSTANT, W16_EXPORT_REFUSED };
/* One builtin export (KERNEL, USER, GDI, ...): the relocator binds a stub
 * (or a constant) to it; the RUN loop finds it by stub index. `arg_bytes`
 * is what Pascal entries pop (RETF n); cdecl entries pop nothing. */
struct w16_export {
    const char *module;     /* uppercase, e.g. "KERNEL" */
    const char *name;       /* exact case, or "" for ordinal-only entries */
    uint16_t ordinal;
    uint8_t kind;           /* enum w16_export_kind */
    uint8_t convention;     /* enum w16_convention */
    uint8_t arg_bytes;      /* Pascal: bytes popped; register entries: 0 */
    uint8_t returns;        /* enum w16_return */
    uint16_t reserved;
    uint32_t constant;      /* W16_EXPORT_CONSTANT: the value (equates, selectors) */
    void *implementation;   /* host function, lane w16ui's signature per kind */
};
#define W16_EXPORT_NAME_MAX 64u

/* Stub table: index -> export, stub index 0 reserved for the return stub. */
struct w16_stub_entry { uint16_t module_index, ordinal; const struct w16_export *export_entry; };

/* 32->16 callback kinds; the typed table says how arguments are pushed.
 * Every callback is Pascal (left to right, callee pops) returning DX:AX or
 * AX; `arg_words` 16-bit words pushed. Lane w16ui adds kinds at the end. */
enum w16_callback_kind {
    W16_CB_WNDPROC = 1,   /* (HWND, UINT, WPARAM, LPARAM) -> LRESULT: 5 words */
    W16_CB_DLGPROC,       /* same frame, BOOL in AX */
    W16_CB_TIMERPROC,     /* (HWND, UINT, UINT id, DWORD time): 5 words */
    W16_CB_ENUMPROC,      /* (HANDLE, LPARAM): 3 words; EnumWindows/EnumChildWindows/EnumProps */
    W16_CB_HOOKPROC,      /* (int code, WPARAM, LPARAM): 4 words */
    W16_CB_FONTENUMPROC,  /* (LPLOGFONT, LPTEXTMETRIC, int, LPARAM): 7 words */
    W16_CB_GOBJENUMPROC,  /* (LPVOID, LPARAM): 4 words */
    W16_CB_LINEDDAPROC,   /* (int, int, LPARAM): 4 words */
    W16_CB_ABORTPROC,     /* (HDC, int): 2 words */
    W16_CB_GRAYSTRINGPROC,/* (HDC, LPARAM, int): 4 words */
    W16_CB_LIBENTRY,      /* register image, no frame */
    W16_CB_WEP,           /* (int): 1 word */
    W16_CB_NOTIFYPROC,    /* local heap notification (WORD, HLOCAL, WORD): 3 words */
    W16_CB_RESOURCEHANDLER,/* (HGLOBAL, HMODULE, HRSRC): 3 words */
    W16_CB_CUSTOM         /* lane w16ui supplies the frame */
};
struct w16_callback_type { uint8_t kind, arg_words, returns, reserved; };
struct w16_callback_frame {             /* what the runtime pushes on SS:SP */
    uint16_t words[16];                 /* arguments in push order */
    uint8_t count, returns, kind, reserved;
    uint32_t target;                    /* far pointer seg:off of the 16-bit procedure */
};

/* A callback level: the 16-bit SS:SP boundary and the flat continuation.
 * The level ends when the return-stub event arrives with SS:SP at the
 * boundary; a Throw past it escapes the level (P4 "Nonlocal exits"). */
struct w16_callback_level {
    uint16_t ss, sp;                    /* boundary: SS:SP before the arguments */
    uint16_t depth, kind;
    uint32_t flat_frame;                /* host identity of the C frame that made the RUN */
    uint32_t ax, dx;                    /* result after the return stub */
    uint32_t escaped;                   /* nonzero: ended by a Throw/longjmp escape */
};

/* ---- Selector manager (lane sel) ---- */
enum w16_sel_kind { W16_SEL_FREE = 0, W16_SEL_DATA, W16_SEL_CODE, W16_SEL_ALIAS,
                    W16_SEL_PLACEHOLDER, W16_SEL_RESERVED_ENTRY };
#define W16_SELF_WRITABLE 0x01u
#define W16_SELF_HUGE_HEAD 0x02u
#define W16_SELF_HUGE_TILE 0x04u
#define W16_SELF_PINNED 0x08u         /* a saved frame or a callback level refers to it */
#define W16_SELF_DEFERRED_FREE 0x10u  /* freed while pinned; released at unpin */
struct w16_selector {                   /* 16 bytes */
    uint32_t base, bytes;               /* bytes covered (remaining size on huge tiles) */
    uint16_t owner;                     /* task or module handle; 0 = host */
    uint8_t kind, flags;
    uint16_t run;                       /* head: entries in the run; tile: 0 */
    uint16_t alias_of;                  /* selector aliased, 0 for none */
};
/* Backend: the real one issues W32_LDT records, the mock applies desc16.h.
 * Every function returns a Win32 error (0 on success), as `error` does. */
struct w16_ldt_ops {
    uint32_t (*create)(void *cookie, uint32_t capacity);
    uint32_t (*alloc)(void *cookie, uint32_t count, uint16_t *first);
    uint32_t (*release)(void *cookie, uint16_t first, uint32_t count);
    uint32_t (*set)(void *cookie, uint16_t selector, uint32_t low, uint32_t high);
    uint32_t (*get)(void *cookie, uint16_t selector, uint32_t *low, uint32_t *high);
};
struct w16_selector_manager {
    const struct w16_ldt_ops *ops; void *cookie;
    uint32_t capacity, used, peak, pinned;
    uint32_t window_low, window_high;   /* linear window descriptors may cover */
    uint32_t generation;                /* bumped at every mutation (frame re-check) */
    struct w16_selector entries[W32_LDT_CAPACITY_MAX];
    uint16_t pins[W32_LDT_CAPACITY_MAX]; /* appended 2026-11-06: frame/level references per entry */
};

/* ---- RUN backend (real: W32_WIN16; mock: a scripted event source) ---- */
struct w16_run_ops {
    uint32_t (*run)(void *cookie, struct ciuki_w32_win16_args *frame); /* Win32 error */
};

/* ---- Tasks and the token (P2, D-C02) ---- */
struct w16_token { uint16_t owner, generation; };
struct w16_dos_state {                  /* per-task DOS state (P3) */
    uint16_t psp, environment, dta_seg, dta_off;
    uint8_t drive, handles;             /* current drive 0=A; JFT size */
    uint16_t extended_error, error_class;
    uint16_t jft[W16_DOS_HANDLES_DEFAULT];
};
struct w16_task {
    uint16_t handle, module, instance, prev_instance, dgroup, psp;
    uint16_t thread, show;              /* host thread index; nCmdShow */
    uint16_t stack_ss, stack_sp;        /* current 16-bit stack (saved at every event) */
    uint16_t thunk_segment, thunks;     /* MakeProcInstance segment and count */
    uint16_t depth;                     /* callback levels in use */
    uint16_t flags;
    uint32_t virtual_if;                /* INT 31h 0900h/CLI/STI */
    uint32_t compat;                    /* WIN.INI [Compatibility] flags of the module, read when the task was made */
    struct w16_regs regs;
    struct w16_dos_state dos;
    struct w16_callback_level levels[W16_CALLBACK_DEPTH];
};
#define W16_TASK_LIVE 0x01u
#define W16_TASK_IN_RUN 0x02u
#define W16_TASK_EXITING 0x04u

/* ---- Heaps (lane heap-thunk) ---- */
#define W16_GMEM_FIXED 0x0000u
#define W16_GMEM_MOVEABLE 0x0002u
#define W16_GMEM_ZEROINIT 0x0040u
#define W16_GMEM_DDESHARE 0x2000u
#define W16_GMEM_NOTIFY 0x4000u
#define W16_GMEM_DISCARDABLE 0x0100u
#define W16_GMEM_LOCKCOUNT 0x00ffu
#define W16_GMEM_DISCARDED 0x4000u
/* A movable handle is its block's selector - 1 (Wine global.c:128); a
 * fixed block's handle is its selector. */
#define W16_GLOBAL_HANDLE_OF(selector) ((uint16_t)((selector) - 1u))
#define W16_GLOBAL_SELECTOR_OF(handle) ((uint16_t)(((handle) & 1u) ? (handle) : (handle) + 1u))
struct w16_global_block {               /* 24 bytes */
    uint32_t base, bytes;
    uint16_t handle, selector, owner, flags;
    uint8_t lock_count, page_lock, kind, reserved;
    uint32_t arena_paragraph;           /* P3: paragraph for GlobalDOSAlloc blocks, 0 otherwise */
};
#define W16_GLOBAL_BLOCKS_MAX 2048u

/* Local heap: Windows LOCALHEAPINFO/LOCALENTRY layout is private to KERNEL;
 * the runtime keeps its own arena inside DGROUP (LocalInit start..end). */
#define W16_LMEM_FIXED 0x0000u
#define W16_LMEM_MOVEABLE 0x0002u
#define W16_LMEM_ZEROINIT 0x0040u
#define W16_LMEM_DISCARDABLE 0x0f00u
#define W16_LOCAL_HANDLES_MAX 512u
#define W16_LOCAL_ALIGN 4u
struct w16_local_handle { uint16_t offset, bytes, flags; uint8_t lock_count, state; };

/* Atom tables: the per-DGROUP table (InitAtomTable) and the global one. */
#define W16_ATOM_FIRST 0xc000u
#define W16_ATOM_MAX 0x3fffu
#define W16_ATOM_NAME_MAX 255u

/* ---- Launch classification (P6, f5-19a names) ---- */
enum w16_launch_class { W16_LAUNCH_PE = 1, W16_LAUNCH_NE_WINDOWS, W16_LAUNCH_REFUSED };
/* Refusal names the kernel reports for the single process-creation entry:
 * "dos-header-truncated", "dos-magic", "ne-header-bounds", "ne-signature",
 * "image-is-pe" (never reported: PE is a Win32 launch), "image-is-le-lx",
 * "target-os2", "target-not-windows" (f5-19a rule names in ne.h).
 * W16_LAUNCH_ERROR_MEMBER (error 50, "win16-member-launch") is no longer
 * produced: since fx-win16beta a launch by a 32-bit member of a Win16 group
 * starts a group of its own (src/kernel/proc/win32/win16.c). The value stays
 * declared so that the numbering is never reused. */
#define W16_LAUNCH_ERROR_BAD_FORMAT 193u
#define W16_LAUNCH_ERROR_MEMBER 50u

/* ---- Diagnostics: named refusals the runtime emits (one per name and task) ---- */
#define W16_REFUSAL_REAL_MEMORY_WRITE "real-memory-write"
#define W16_REFUSAL_UNSUPPORTED_INTERRUPT "unsupported-interrupt"
#define W16_REFUSAL_DPMI_RM_EXEC "dpmi-rm-exec"
#define W16_REFUSAL_X87_FORM "x87-emulator-form-unsupported"
#define W16_REFUSAL_INT80 "int80-from-16bit"
#define W16_REFUSAL_STACK_IMBALANCE "callback-stack-imbalance"
#define W16_REFUSAL_STALE_THUNK "freed-proc-instance-called"
#define W16_REFUSAL_SEGMENT_32BIT "segment-32bit-unsupported"
#endif
