# fx-bc-w16rt — Win16 host runtime (f5-19b): sources and decisions

Lane `w16rt` of `docs/directives/fx-bc-big.md`, implementing
`docs/directives/f5-19b-win16-host-runtime.md` (in git history) against
`docs/design/win16-subsystem-contract.md` (§5, §7, §8, P1–P9). Worktree
`wt/fx-bc-w16rt`, 2026-11-06. Host evidence only; no 16-bit code has run.

## Scope delivered

| f5-19b item | Where | State |
| --- | --- | --- |
| Wave 0: `abi16.h` frozen for lane w16ui | `sdk/win16/rt/abi16.h`, `tests/host/win16/abi16_test.c` | Frozen. Two corrections before any consumer used them (below). One field appended to `w16_selector_manager` (`pins`). |
| P1 descriptor validator shared by kernel and mock | `sdk/win16/rt/desc16.h` | Unchanged from the kernel lane. |
| Selector manager | `sdk/win16/rt/sel16.c` | Done. |
| Real and mock LDT/RUN backends | `sdk/win16/rt/ldt16.c` | Done; the mock is checked against the kernel's own code. |
| NE instantiation | `sdk/win16/rt/ldr16.c`, `sdk/win16/ne/ne.c` (`NE_POLICY_SELFLOAD`) | Done. |
| Global heap, GlobalDOSAlloc | `sdk/win16/rt/heap16.c` | Done. |
| Local heap, atoms | `sdk/win16/rt/local16.c` | Done. |
| Stub tables, typed export checker, KERNEL equates, MakeProcInstance | `sdk/win16/rt/thunk16.c` | Done. |
| Kernel: W32_LDT, W32_WIN16 RUN, trap/resume, 32 threads | `src/kernel/proc/win32/win16.c` and wiring | Done by the kernel fork of this lane (`build/codex/fx-bc-w16rt-kernel.md`); statics renamed `w16k_*` so unity-build harnesses can include it. |
| Launch: classification, host creation, group ledger | same | Done (kernel fork). |
| P2 user32 wait hook and lock-order test | `sdk/win32/user32/runtime.c`, `messages.c`, `w/user_surface.h` | Done. |
| Wave 2 (`int`): RUN event loop, tasks/token, InitTask, DOS/DPMI adapters, `win16host.exe` | — | Not in this lane (P9 wave 2). |

## Sources

- Intel SDM Vol. 3A, 3.4.5 (descriptor encoding, G bit, expand-down),
  3.5.1 (LDT), 5.5 (RPL/DPL), 6.12.1.1 (INT n through a gate the caller
  may not use: #GP with error code n·8+2, CS:IP at the INT instruction):
  https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html
- DPMI 0.9 (functions 0000h–000Dh, 0009h access rights, 0100h–0102h):
  http://www.delorie.com/djgpp/doc/dpmi/
- Windows 3.1 SDK Programmer's Reference vol. 4 / DDK Appendix K (NE
  format, entry flag bits, resource flags 0010h/1000h):
  https://www.bitsavers.org/pdf/microsoft/windows_3.1/Windows_3.1_Programmers_Reference_Volume_4_Resources_1992.pdf
- Microsoft Q61285, protected-mode GlobalLock (read 2026-11-06): GlobalLock
  changes the lock count only of discardable objects and DGROUP; for
  nondiscardable objects GlobalFlags returns the GlobalFix count:
  https://ftp.zx.net.nz/pub/Patches/ftp.microsoft.com/MISC/KB/en-us/61/285.HTM
- Wine, reference behaviour only, never copied: `dlls/krnl386.exe16/kernel.c`
  (GetVersion16: Windows 9x report MAKEWORD(3, 95); read 2026-11-06,
  https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/krnl386.exe16/kernel.c),
  `global.c` (handle = selector − 1, 32-byte granule, 16 MiB − 64 KiB
  limit, GlobalDOSAlloc DX:AX), `local.c` (handle entries {addr, flags,
  lock}, movable handles 2 mod 4, LocalInit with start 0), `atom.c`
  (atom = C000h | offset >> 2, 37 buckets), `selector.c` (huge runs with
  remaining-size limits, AllocSelector copy count, SelectorAccessRights,
  PrestoChangoSelector), `ne_segment.c` (prolog patching, self-load
  table), `ne_module.c` (entry registers, KRNL386 alias):
  https://github.com/wine-mirror/wine/tree/master/dlls/krnl386.exe16
- Raymond Chen on 3.95 for 16-bit callers (cited by the contract, P8):
  https://devblogs.microsoft.com/oldnewthing/20040213-00/?p=40633
- vm86(2), the run-until-event shape of RUN: https://man7.org/linux/man-pages/man2/vm86.2.html

## Decisions

### Wave 0 corrections

- **D-VER.** The draft header said GetVersion 4.10 with a citation to a
  Wine table value that does not exist. Wine's GetVersion16 reports 3.95
  for every Windows 9x version, as the contract's P8 proposal and Raymond
  Chen's article say. The header now freezes GetVersion 0x070A5F03
  (Windows 3.95, DOS 7.10 in the high word, major in the high byte per the
  3.1 SDK) and INT 2Fh 1600h AX = 0A04h (4.10). Wine reports DOS 7.0 for 95
  and 98: recorded departure, CiukiOS reports Windows 98's 7.10. The
  Windows 98 Resource Kit (`build/rskt/`) has no 16-bit version table
  (searched for 3.95, 7.10 and WinVer: only a Setup INF key).
- **`w16_regs`** is 48 bytes, not 36 as its comment said (no field moved).
- **`w16_selector_manager.pins`** appended: a saved frame or callback level
  is a counted reference, a flag cannot express two of them.

### Selector manager (§7, P1, P6)

- Entries 0–15 are allocated at start and kept for INT 31h 000Dh.
- A block above 64 KiB is a run of ⌈bytes / 64 KiB⌉ selectors 8 apart;
  tile *i* has base + i·64 KiB and the remaining size bytes − i·64 KiB as
  its extent, byte granular up to 1 MiB, page granular above (the limit
  rounds up to the page, so huge blocks above 1 MiB are page aligned).
  At most 256 tiles (16 MiB, one W32_LDT run).
- Code selectors are execute/read (type Bh) and one tile; execute-only NE
  segments are made readable, as Wine does, because stubs and the RUN loop
  read code bytes.
- Freeing a block first turns every alias into a not-present placeholder
  (the alias's index stays allocated to its owner, as FreeSelector would
  leave a dangling selector on Windows, but it can no longer reach freed
  pages). A pinned run becomes not present at once and its indices go back
  to the kernel only at the last unpin, so no index is reused while a saved
  frame or level names it; the kernel's stale-frame check catches the rest.
- Growth beyond the run's tiles keeps the selector when the backend's
  lowest-free-run rule would hand out exactly the following entries;
  otherwise the block gets a new run (Wine SELECTOR_ReallocBlock does the
  same) unless it is pinned. Aliases follow moves and resizes.
- Every mutation goes through the backend, so the mock applies `desc16.h`
  exactly as the kernel does; refusals roll back with no entry allocated.

### Global heap (§7, C03, P3)

- Movable handle = selector − 1, fixed handle = selector; a tile selector
  names its run's block in GlobalHandle.
- Lock counts follow Q61285: GlobalLock counts only for discardable blocks
  and DGROUP; GlobalFix counts for every block and is what GlobalFlags
  reports for nondiscardable ones. Internal pins (selector manager) and
  page locks stop movement and discarding but never show in GlobalFlags.
- Movement keeps handle and selector, copies the bytes and releases the old
  pages after the descriptors point at the new ones; a failed realloc keeps
  the old live object (tested with injected descriptor failures).
- Discard frees the pages and leaves a not-present selector; GlobalReAlloc
  or a segment reload refills the same handle. GMEM_NOTIFY calls the
  notification hook first, which may reenter the heap and may refuse.
- GlobalCompact discards unlocked discardable blocks, least recently locked
  first, until the request fits; 0xFFFFFFFF discards all; the result is
  the budget left (16 MiB − 64 KiB without a budget). No quota is frozen
  (G08): the budget is 0 = unlimited until the lead's measurement.
- Allocation is page granular (one commit per block). Sub-page packing is a
  memory-economy follow-up for G08, not a behaviour difference.
- GlobalDOSAlloc is first-fit on paragraphs 1000h–9FFFh of the arena with
  linear = paragraph · 16; pages are shared by neighbouring blocks with
  reference counts; DX:AX = paragraph:selector; arena blocks resize in
  place only (0102h).

### Local heap and atoms

- Handles as on Windows (Wine `local.c` layout): fixed = block offset
  (0 mod 4), movable = offset of a 4-byte entry (2 mod 4) in a handle table
  of 32 entries, so `*(WORD *)h` is the block address. Block metadata is
  kept by the runtime; no arena headers are written inside DGROUP.
- LocalInit with start 0 places the heap in the last `end` bytes of the
  segment and writes pLocalHeap; a heap over the INSTANCEDATA stack range
  is refused.
- Compaction slides unlocked movable blocks down (LN_MOVE), then discards
  unlocked discardable ones (LN_DISCARD, the callback may refuse), then
  grows DGROUP through a host callback, then sends LN_OUTOFMEM; every pass
  restarts from the table so callbacks may reenter the heap.
- Atoms live in the local heap: bucket array {size, buckets[37]} at
  INSTANCEDATA 08h, entries {next, refs, len, name}, atom = C000h |
  offset >> 2, case-insensitive, "#n" integer atoms below C000h.

### Stubs, exports, thunks (P4)

- One 4-byte stub `CD F0 CC CC` per bound export in a host code segment
  (stub 0 is the callback return address); the segment grows in place up to
  16,384 stubs. Equates bind to FFFFh:value, never to a stub. A REFUSED
  export (f5-19e's WINMEM32, Win386) binds to a stub so a module that
  imports but never calls it still loads; the call is the named refusal.
- `w16_exports_check` refuses duplicate ordinals or names per module,
  Pascal entries popping an odd byte count, register entries popping
  bytes, constants with code or above FFFFh and stub rows without code.
- MakeProcInstance writes `B8 sel EA off seg`; libraries get the procedure
  back; FreeProcInstance fills CC; fresh slots are used before freed ones;
  512 per task.

### Loader (§5, §5.1, §5.2, P4)

- All segments get blocks and selectors before dependencies load, so
  cyclic DLL imports bind; the back edge of a cycle counts no use, so the
  cycle unloads with its root (Windows would keep both until shutdown:
  recorded departure).
- The resident name table's first entry names the module; a second load of
  the same name adds a use. KRNL386/KRNL286 resolve to KERNEL.
- Imports by name are case-insensitive. Missing modules (126) and entries
  (127, `import-unresolved`) fail the load with the module and ordinal or
  name; everything the transaction allocated, including dependencies it
  loaded, is released.
- DGROUP is allocated as `autodata_bytes` (data + heap, + stack when SP is
  0) and loaded with the linker's bytes, so INSTANCEDATA 02h–05h keep the
  linked 0 and 5. SP 0 means allocation + stack, rounded down to even.
- Prolog patching: after relocation of every code segment, `1E 58 90` and
  `8C D8 90` at an entry become `B8 dgroup` when entry flag bit 1 is set,
  else `90 90` for exported entries of MULTIPLEDATA modules; without a
  DGROUP the single-data form is left alone.
- MULTIPLEDATA programs get a new DGROUP per instance, relocated to its
  own selector; SINGLEDATA modules share theirs.
- Discardable code is discarded through the global heap and reloaded from
  the immutable image (same handle and selector, relocated and patched
  again); data segments are never discarded.
- Self-loading modules load only with `W16_LDR_ALLOW_SELFLOAD` (the
  parser's `NE_POLICY_SELFLOAD`): segment 1 is loaded and relocated,
  MyAlloc/EntryAddrProc/SetOwner far pointers to KERNEL.668/667/403 stubs
  are written at 10h/14h/24h, BootApp and LoadAppSeg are read back
  relocated; LoadAppSeg's result is accepted only if it is the module's
  own live block of the segment's type and size.
- Resources: FindResource matches integer IDs, names case-insensitively and
  "#n"; LoadResource returns one movable block per resource with a use
  count (discardable when flag 1000h); LockResource reloads a discarded
  one. AccessResource's DOS handle belongs to wave 2 (`w16_res_locate`).

### P2 user32 wait hook

`CiukiUserSetWaitHooks` (exported by user32's stdcall export scan) installs
`before_block`/`after_block`, called after USER drops its lock and before it
takes it back, at the blocking W32_WAIT of MsgWaitForMultipleObjectsEx
(timeout ≠ 0; a 0 poll does not block, and PeekMessage's yield is the
16-bit wrapper's) and at the reply pause of an inter-thread send. The token
is therefore always taken before the USER lock.

## Departures recorded

DOS 7.10 instead of Wine's 7.0; execute-only code made readable; aliases of
freed blocks become placeholders; import cycles count no back-edge use;
page-granular global allocation pending G08.

## Wave 2 harness (2026-11-06)

Real compiler output now runs in host tests: `tests/host/win16/x86run.c`
implements the RUN contract (kernel entry checks, EFLAGS mask, the P1
event shape) on the libx86emu guest CPU of the f3-04 runner, and
`crt16_test.c` runs an Open Watcom 1.9 Win16 program (`apps/hello16.c`,
`wcl -bt=windows -l=windows -ms -0`) from its program entry through the
normal CRT (InitTask, WaitEvent, InitApp, INT 21h 30h, GetModuleFileName,
GetVersion) to INT 21h 4Ch. Evidence quality: an emulator. The production
host and ABI version 2 wait for the lead's ownership decision (lane report,
wave 2 section).

Round 2 (lead decision (a): lane w16ui owns the host, USE32 and ABI v2):
Notepad-, Write/GDI- and installer-class fixtures (`tests/host/win16/apps`,
manifest `fixtures.json`), the production-host runner
`app16_host_test.c` and the API needs of each fixture, named from the
IMPDEF records of Open Watcom's Win16 import libraries. Review of w16ui's
host: `build/codex/fx-bc-w16rt-w16ui-review.md`.
