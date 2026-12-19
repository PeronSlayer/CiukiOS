/* f5-19b (fx-bc-w16rt): the Win16 host's two kernel operations, frozen as
 * win16-subsystem-contract.md P1 proposes them. Records are copied like every
 * CIUKI_SYS_W32 record (version 1, size = sizeof, operation W32_LDT or
 * W32_WIN16); both are accepted only from the Win16 host of a group (P6).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_W32_WIN16_H
#define CIUKI_W32_WIN16_H
#include <ciuki/abi.h>

#define W32_LDT 0x10fu
#define W32_WIN16 0x110u
#define W32_WIN16_DOS 0x111u
#define W32_W16_DOS_OPEN 1u
#define W32_W16_DOS_CALL 2u
#define W32_W16_DOS_CLOSE 3u
/* OPEN binds a private 16 KiB selector and a task PSP with 232 bytes of
 * expanded JFT at PSP:100h. CALL uses protected DS/ES and DOS low words. */
struct ciuki_w32_win16_dos_args {
    struct ciuki_w32_header header;
    uint32_t action;
    uint16_t psp;
    uint16_t backing;
    uint16_t ax;
    uint16_t bx;
    uint16_t cx;
    uint16_t dx;
    uint16_t ds;
    uint16_t es;
    uint16_t si;
    uint16_t di;
    uint16_t bp;
    uint16_t flags;
    uint32_t error;
};
_Static_assert(sizeof(struct ciuki_w32_win16_dos_args)==48,"Win16 DOS wire");

/* P1 bounds: one LDT per host, 16-bit descriptors only. */
#define W32_LDT_CAPACITY_MIN 16u
#define W32_LDT_CAPACITY_DEFAULT 1024u /* F3's per-VM LDT size */
#define W32_LDT_CAPACITY_MAX 8192u
#define W32_LDT_RUN_MAX 256u           /* one ALLOC/FREE run: 1..256 entries */
#define W32_WIN16_THREADS_MAX 32u      /* P1/f5-03 amendment: threads per host */

enum w32_ldt_action { W32_LDT_CREATE = 1, W32_LDT_ALLOC, W32_LDT_FREE,
                      W32_LDT_SET, W32_LDT_GET };
struct ciuki_w32_ldt_args {             /* version 1, 40 bytes */
    struct ciuki_w32_header header;     /* operation W32_LDT */
    uint32_t action;
    uint32_t selector;   /* in/out: (index << 3) | 7 of the first entry */
    uint32_t count;      /* CREATE: capacity; ALLOC/FREE: run 1..256 */
    uint32_t low, high;  /* SET in, GET out: raw i386 descriptor words */
    uint32_t error;      /* out: Win32 error code, 0 on success */
};

enum w32_win16_action { W32_W16_RUN = 1 };
enum w32_win16_event { W32_W16_EXCEPTION = 1, W32_W16_SYSCALL_GATE,
                       W32_W16_STALE_FRAME };
struct ciuki_w32_win16_args {           /* version 1, 92 bytes */
    struct ciuki_w32_header header;     /* operation W32_WIN16 */
    uint32_t action;                    /* W32_W16_RUN */
    uint32_t eax, ebx, ecx, edx, esi, edi, ebp, esp;  /* in/out */
    uint32_t eip, eflags;                             /* in/out */
    uint16_t cs, ss, ds, es, fs, gs;                  /* in/out */
    uint32_t event, vector, error_code, address;      /* out */
    uint32_t error;                                   /* out */
};

/* Win32 error values the two operations return in `error` (P1 table). */
#define W32_LDT_ERROR_ACCESS_DENIED 5u      /* caller is not a Win16 host */
#define W32_LDT_ERROR_INVALID_HANDLE 6u     /* unallocated selector */
#define W32_LDT_ERROR_NO_MEMORY 8u          /* no free run / no kernel memory */
#define W32_LDT_ERROR_NOT_SUPPORTED 50u     /* D/B = 1: 32-bit descriptor (f5-19e) */
#define W32_LDT_ERROR_INVALID_PARAMETER 87u
#define W32_LDT_ERROR_ALREADY_EXISTS 183u   /* second CREATE */

/* EFLAGS mask applied at RUN entry: (in & W32_WIN16_FLAGS) | 0x202. */
#define W32_WIN16_FLAGS 0x00040dd5u

/* P6/f5-16: the Win16 crash record carried by W32_REPORT_CRASH for a fault
 * in 16-bit code (kind appended to the Win32 fault record; 64 bytes). */
struct ciuki_w32_win16_fault {          /* version 1, 64 bytes */
    uint32_t version;                   /* 1 */
    uint32_t vector, error_code, address;
    uint16_t cs, ip, ss, sp, ds, es;
    char module[9];                     /* NE module name, NUL-terminated */
    uint8_t segment;                    /* NE segment number, 0 unknown */
    uint16_t thunk_ordinal;             /* last thunk: ordinal, 0 unknown */
    char thunk_module[9];               /* last thunk: module name */
    uint8_t reserved[7];                /* zero; keeps group at 56 and the record at 64 bytes */
    uint32_t group, generation;
};
_Static_assert(sizeof(struct ciuki_w32_win16_fault) == 64, "win16 fault wire");
_Static_assert(sizeof(struct ciuki_w32_ldt_args) == 40 && sizeof(struct ciuki_w32_win16_args) == 92, "win16 record wires");

/* Named faults the kernel records when the execution boundary is crossed
 * outside the contract (P1 "Forbidden states"). */
#define W32_WIN16_FAULT_OUTSIDE_RUN "win16-outside-run"
#define W32_WIN16_FAULT_FLAT_TRANSFER "win16-flat-transfer"
#define W32_WIN16_FAULT_COPY_OUT "win16-run-copy-out"
#define W32_WIN16_FAULT_MEMBER_LAUNCH "win16-member-launch" /* fx-win16beta: no longer produced (a member's launch starts its own group) */
#endif
