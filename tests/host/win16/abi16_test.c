/* SPDX-License-Identifier: MIT
 * f5-19b wave 0 (fx-bc-w16rt): sdk/win16/rt/abi16.h in the three
 * configurations of the contract's P9 — kernel (i686 freestanding with the
 * kernel include path), runtime (i686 freestanding, the host image's flags)
 * and mock (the host, executed) — checked against the P4 tables and the
 * P1/P3/P6 constants as the contract writes them, not as the header does.
 * tests/host/win16/test_rt16.py builds all three. */
#include "../../../sdk/win16/rt/abi16.h"
#include <stddef.h>

#define OFF(type, field, value) _Static_assert(offsetof(struct type, field) == (value), #type "." #field)
#define SIZE(type, value) _Static_assert(sizeof(struct type) == (value), #type " size")

/* P1 kernel records through abi16.h. */
SIZE(ciuki_w32_ldt_args, 40);
SIZE(ciuki_w32_win16_args, 92);
SIZE(ciuki_w32_win16_fault, 64);
_Static_assert(W32_LDT == 0x10f && W32_WIN16 == 0x110, "P1 operations");

/* P4 INSTANCEDATA: 00h null, 02h-05h old SS:SP, 06h pLocalHeap, 08h pAtomTable,
 * 0Ah pStackTop, 0Ch pStackMin, 0Eh pStackBottom. */
SIZE(w16_instancedata, 16);
OFF(w16_instancedata, null_word, 0x00);
OFF(w16_instancedata, old_ss, 0x02);
OFF(w16_instancedata, old_sp, 0x04);
OFF(w16_instancedata, local_heap, 0x06);
OFF(w16_instancedata, atom_table, 0x08);
OFF(w16_instancedata, stack_top, 0x0a);
OFF(w16_instancedata, stack_min, 0x0c);
OFF(w16_instancedata, stack_bottom, 0x0e);
_Static_assert(W16_INSTANCEDATA_LOCAL_HEAP == 6 && W16_INSTANCEDATA_ATOM_TABLE == 8 &&
               W16_INSTANCEDATA_STACK_TOP == 0x0a && W16_INSTANCEDATA_STACK_MIN == 0x0c &&
               W16_INSTANCEDATA_STACK_BOTTOM == 0x0e && W16_INSTANCEDATA_BYTES == 16, "P4 INSTANCEDATA");

/* P4 register image. */
SIZE(w16_regs, 48);
OFF(w16_regs, eax, 0); OFF(w16_regs, esp, 28); OFF(w16_regs, cs, 32); OFF(w16_regs, gs, 42);
OFF(w16_regs, ip, 44); OFF(w16_regs, flags, 46);
_Static_assert(W16_ENTRY_PROGRAM == 1 && W16_ENTRY_LIBRARY == 2 && W16_ENTRY_WEP == 3, "entry kinds");
_Static_assert(W16_WEP_FREE_DLL == 0 && W16_WEP_SYSTEM_EXIT == 1, "WEP arguments (P4)");

/* P4 prologs and MakeProcInstance: B8 sel EA off seg. */
_Static_assert(sizeof(W16_PROLOG_PUSH_DS_POP_AX) == 4 && sizeof(W16_PROLOG_MOV_AX_DS) == 4, "3-byte prologs");
_Static_assert(W16_PROLOG_MOV_AX_IMM == 0xb8 && W16_PROLOG_NOP == 0x90, "prolog patches");
_Static_assert(W16_ENTRY_FLAG_EXPORTED == 1 && W16_ENTRY_FLAG_SINGLE_DATA == 2, "Appendix K entry flags");
SIZE(w16_proc_thunk, 8);
OFF(w16_proc_thunk, mov_ax, 0); OFF(w16_proc_thunk, sel_lo, 1); OFF(w16_proc_thunk, jmp_far, 3);
OFF(w16_proc_thunk, off_lo, 4); OFF(w16_proc_thunk, seg_lo, 6);
_Static_assert(W16_PROC_THUNK_BYTES == 8 && W16_PROC_THUNK_FREED == 0xcc, "thunks");
/* CATCHBUF: IP, CS, SP, BP, SI, DI, DS, unused, SS. */
_Static_assert(W16_CATCH_IP == 0 && W16_CATCH_CS == 1 && W16_CATCH_SP == 2 && W16_CATCH_BP == 3 &&
               W16_CATCH_SI == 4 && W16_CATCH_DI == 5 && W16_CATCH_DS == 6 && W16_CATCH_UNUSED == 7 &&
               W16_CATCH_SS == 8 && W16_CATCH_WORDS == 9, "CATCHBUF");
/* GetWinFlags: WF_PMODE 1 | WF_CPU486 8 | WF_ENHANCED 20h | WF_80x87 400h | WF_PAGING 800h. */
_Static_assert(W16_WINFLAGS == (0x0001 | 0x0008 | 0x0020 | 0x0400 | 0x0800), "P4 GetWinFlags");
_Static_assert(W16_VERSION_GETVERSION == ((uint32_t)W16_VERSION_DOS << 16 | W16_VERSION_WINDOWS) &&
               (W16_VERSION_WINDOWS & 0xff) == 3 && (W16_VERSION_WINDOWS >> 8) == 98 &&
               (W16_VERSION_DOS >> 8) == 7 && (W16_VERSION_DOS & 0xff) == 10 &&
               (W16_VERSION_INT2F_1600 & 0xff) == 4 && (W16_VERSION_INT2F_1600 >> 8) == 10, "D-VER");
/* Windows 98 Resource Kit ch. 25: [Compatibility] flag 0x00200000 gives the task Windows 3.10. */
_Static_assert(W16_COMPAT_WINVER31 == 0x00200000u && W16_VERSION_WIN31 == 0x0a03u, "D-VER compat");
/* Self-loading table (40 bytes): 00h "A0", 04h BootApp, 08h LoadAppSeg, 10h MyAlloc,
 * 14h EntryAddrProc, 18h ExitProc, 24h SetOwner; stack FF00h. */
_Static_assert(W16_SELFLOAD_BOOT_APP == 4 && W16_SELFLOAD_LOAD_APP_SEG == 8 && W16_SELFLOAD_MY_ALLOC == 0x10 &&
               W16_SELFLOAD_ENTRY_ADDR_PROC == 0x14 && W16_SELFLOAD_EXIT_PROC == 0x18 &&
               W16_SELFLOAD_SET_OWNER == 0x24 && W16_SELFLOAD_STACK_BYTES == 0xff00, "P4 self-load");
/* Stubs: CD F0, #GP error code F0h*8+2 = 782h. */
SIZE(w16_stub_bytes, 4);
_Static_assert(W16_STUB_INT == 0xf0 && W16_STUB_BYTES == 4 && W16_GP_ERROR_CODE(0xf0) == 0x782 &&
               W16_STUB_RETURN == 0 && W16_STUB_FIRST_API == 1 && W16_STUBS_PER_SEGMENT == 16384, "stubs");
SIZE(w16_callback_type, 4);
SIZE(w16_callback_frame, 40);
OFF(w16_callback_frame, count, 32); OFF(w16_callback_frame, target, 36);
SIZE(w16_callback_level, 24);
OFF(w16_callback_level, flat_frame, 8); OFF(w16_callback_level, escaped, 20);
_Static_assert(W16_CB_WNDPROC == 1 && W16_CB_CUSTOM == 15, "callback kinds");
/* w16_export carries pointers: its layout differs by pointer size only. */
_Static_assert(offsetof(struct w16_export, ordinal) == 2 * sizeof(void *) &&
               offsetof(struct w16_export, constant) == 2 * sizeof(void *) + 8 &&
               offsetof(struct w16_export, implementation) == (sizeof(void *) == 4 ? 20 : 32), "w16_export");

/* fx-bc-w16c: a stub entry with a null export_entry is an undefined dynalink
 * (module_index = the importer's binding, ordinal 0 for a name import). */
OFF(w16_stub_entry, module_index, 0);
OFF(w16_stub_entry, ordinal, 2);
_Static_assert(offsetof(struct w16_stub_entry, export_entry) == (sizeof(void *) == 4 ? 4 : 8), "w16_stub_entry.export_entry");
_Static_assert(sizeof(struct w16_stub_entry) == (sizeof(void *) == 4 ? 8 : 16), "w16_stub_entry size");

/* P1/P6 bounds. */
_Static_assert(W16_LDT_CAPACITY == 1024 && W16_LDT_RESERVED == 16 && W16_SELECTOR_RUN_MAX == 256 &&
               W16_TASKS_MAX == 8 && W16_CALLBACK_DEPTH == 32 && W16_PROC_THUNKS_MAX == 512 &&
               W16_RM_CALLBACKS_MAX == 16 && W16_MESSAGE_COPY_MAX == 65536 && W16_HUGE_INCREMENT == 8 &&
               W16_HUGE_SHIFT == 3, "P6 bounds");
SIZE(w16_selector, 16);
OFF(w16_selector, base, 0); OFF(w16_selector, bytes, 4); OFF(w16_selector, owner, 8); OFF(w16_selector, kind, 10);
OFF(w16_selector, flags, 11); OFF(w16_selector, run, 12); OFF(w16_selector, alias_of, 14);
/* P3 arena: paragraphs 1000h..9FFFh, identity mapped. */
_Static_assert(W16_ARENA_BASE == 0x10000 && W16_ARENA_END == 0xa0000 && W16_ARENA_PARAGRAPH_FIRST * 16 == W16_ARENA_BASE &&
               W16_ARENA_PARAGRAPH_END * 16 == W16_ARENA_END, "P3 arena");
_Static_assert(W16_PSP_ENVIRONMENT == 0x2c && W16_PSP_JFT == 0x18 && W16_PSP_JFT_COUNT == 0x32 &&
               W16_PSP_JFT_POINTER == 0x34 && W16_PSP_COMMAND_TAIL == 0x80 && W16_DOS_HANDLES_DEFAULT == 20, "P3 PSP");
SIZE(w16_dos_state, 54);
SIZE(w16_token, 4);
/* Heaps: a movable handle is its selector - 1 (Wine global.c:128). */
SIZE(w16_global_block, 24);
OFF(w16_global_block, handle, 8); OFF(w16_global_block, lock_count, 16); OFF(w16_global_block, arena_paragraph, 20);
_Static_assert(W16_GLOBAL_HANDLE_OF(0x87) == 0x86 && W16_GLOBAL_SELECTOR_OF(0x86) == 0x87 &&
               W16_GLOBAL_SELECTOR_OF(0x87) == 0x87, "global handles");
_Static_assert(W16_GMEM_MOVEABLE == 2 && W16_GMEM_ZEROINIT == 0x40 && W16_GMEM_DISCARDABLE == 0x100 &&
               W16_GMEM_DDESHARE == 0x2000 && W16_GMEM_DISCARDED == 0x4000, "GMEM_ values (windows.h)");
SIZE(w16_local_handle, 8);
_Static_assert(W16_ATOM_FIRST == 0xc000 && W16_ATOM_NAME_MAX == 255, "atoms");
_Static_assert(W16_LAUNCH_ERROR_BAD_FORMAT == 193 && W16_LAUNCH_ERROR_MEMBER == 50, "launch errors");

#ifdef W16_ABI_HOSTED
#include <stdio.h>
int main(void)
{
    printf("abi16: static layout checks passed (%zu-bit)\n", sizeof(void *) * 8);
    return 0;
}
#endif

_Static_assert(W16_ABI_VERSION==2u,"D/B descriptor semantics require v2");

SIZE(w16_address32,8);
OFF(w16_address32,offset,0);OFF(w16_address32,selector,4);OFF(w16_address32,reserved,6);
_Static_assert(W16_SELF_USE32==0x80u,"ABI v2 selector width flag");
