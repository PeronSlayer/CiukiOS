# DOS prompt block restored above the conventional-memory floor (fx-dosmem)

Directive: [`docs/directives/fx-dosmem.md`](../directives/fx-dosmem.md).
Host replay on the production VM code (libx86emu), not QEMU or hardware
evidence. All figures in hexadecimal paragraphs unless stated otherwise.

## Result

| | 2026-10-25 (DOS=UMB work) | Beta line before this change | After |
| --- | --- | --- | --- |
| Block a program gets at the CiukiDOS prompt | 8ED2h (584992 B) | 8E56h (583008 B) | **8ED4h (585024 B)** |
| `PROMPT_FLOOR` (`tests/host/dos/dos_memory.py`, unchanged) | 8E80h | 8E80h (fails) | 8E80h (passes, +54h) |
| Fork kernel `KERNEL.SYS` / `CIUKIDF.SYS` file | 71236 / 2672 B | 73156 / 2768 B | 71620 / 2446 B |

No feature is removed: LFN, the fx-dosdrive drive identity (query DPBs, 122Bh,
4400h/440Ah), the fx-lfn2 critical-error path, SHARE high and the UMB link
behave as before. `PROMPT_FLOOR`, `WOLF3D_MIN_BLOCK` and `MARGIN` are not
changed.

## Research

- **Windows 98 keeps the real-mode footprint out of conventional memory.**
  Windows 98 Resource Kit (`build/rskt/`, read locally, not copied):
  - chapter 5, "System Startup Files", table 5.6: Io.sys carries
    `dos=high` ("MS-DOS should be loaded in the high-memory area (HMA)";
    `umb` when EMM386 is loaded) and loads Ifshlp.sys, which "the 32-bit
    Installable File System Manager uses ... to assist in trapping real-mode
    file system and network-related APIs";
  - chapter 10, "File System Management": "IFSMGR receives all INT 21 calls
    and determines which file system driver should receive the call"; it
    uses the real-mode stub Ifshlp.sys "to send INT 21 calls back to IFSMGR";
  - chapter 28, "Installable File Systems": the 32-bit file access driver
    uses "No conventional memory";
  - chapter 26, "Optimizing Conventional Memory": load real-mode drivers and
    programs with `devicehigh`/`loadhigh` and use `buffershigh`, `fileshigh`,
    `lastdrivehigh`, `stackshigh` "to ensure that reserved memory is taken
    out of the upper memory area";
  - chapter 10, "Troubleshooting Disks and File Systems": FAT32 support grew
    Io.sys "less than 5 KB ... in conventional memory".
- **Long file names never reach real mode in Windows 98.** RBIL INT 21h
  AX=714Eh ([ctyme rb-3203](https://www.ctyme.com/intr/rb-3203.htm)): the
  71xxh functions are "only available when IFSMgr is running, not under bare
  MS-DOS 7"; bare MS-DOS 7 returns AX=7100h. The 71xxh paths are served by
  IFSMgr in protected mode; no real-mode resident LFN code exists. In
  CiukiOS the VMM serves 71xxh on the owned drives through the DFV2 direct
  role (fx-lfn); the fork keeps only the dispatch hooks.
- **FreeDOS K2043.** [`kernel/config.c`](https://github.com/FDOS/kernel/blob/ke2043/kernel/config.c):
  `configDone()` allocates the `SC` block and moves `HMA_TEXT` into it when
  the HMA is not used (`DOS=LOW`), so `HMA_TEXT` is conventional memory in
  the CiukiDOS profile; `KernelAllocPara(..., mode)` places DOS data
  sub-blocks in the UMB arena once `umb_init()` linked it (the `DOSDATA=UMB`
  and `*HIGH` placement), and [`kernel/main.c`](https://github.com/FDOS/kernel/blob/ke2043/kernel/main.c)
  allocates the DPBs of a loaded block driver the same way
  (`KernelAlloc(nunits * sizeof(struct dpb), 'E', Config.cfgDosDataUmb)`).
  [`kernel/inithma.c`](https://github.com/FDOS/kernel/blob/ke2043/kernel/inithma.c)
  `MoveKernel()`: the `SC` size is the `HMA_TEXT` length rounded to a
  paragraph, without slack. FreeDOS
  [config.txt](https://www-ftp.lip6.fr/pub/freedos/files/fdupdate/wip/kernel/kernel/config.txt):
  `DOSDATA=UMB` "try to load kernel data into Upper Memory Blocks".
- **DOS data sub-blocks.** RBIL INT 21h/52h, table 01633
  ([mirror](https://mirror.cs.msu.ru/oldlinux.org/Linux.old/docs/interrupts/int-html/rb-2983.htm)):
  an `SD` ("system data") block holds sub-segment control blocks: byte 00h
  type (`D` device driver, `E` device driver appendage, `I` IFS, `F` FILES,
  `X` FCBS, `B` BUFFERS, `L` LASTDRIVE, `S` STACKS, `T` INSTALL), word 01h
  start paragraph, word 03h size in paragraphs, 08h name.

Consequences for this profile: "move new code to the HMA code segment" frees
nothing here. The fx-dosdrive code is already in `HMA_TEXT`, and with
`DOS=UMB,LOW` that segment is the conventional `SC` block. `DOS=HIGH` stays
refused by the f3-56 final bind (kernel text and data conventional), and the
DOSMEM check requires the kernel low (3306h DH=00h). The moves below therefore
take bytes out of DGROUP (DOS data into the UMBs), out of the resident part of
`CIUKIDF.SYS`, and out of the `HMA_TEXT` code that fx-dosdrive added.

## Measurement before the change

Builds: `scripts/unified_fork.py` with the pinned Open Watcom 1.9/NASM tools,
one per fork state (`fork.json` history). Bytes per resident segment from
`kernel/kernel.map`; `INIT_TEXT` is discarded after boot.

| Fork state (commit) | Kernel file | DGROUP (low data) | LGROUP (low code) | `HMA_TEXT` (`SC`) | `INIT_TEXT` | `CIUKIDF.SYS` resident |
| --- | --- | --- | --- | --- | --- | --- |
| Pristine K2043 + patch 0001 | — | 6383 | 1666 | 40584 | 15171 | — |
| 2026-10-21 to 10-30 (`d4c085e0f^`, `fork.json` fa73722f) | 71236 | 6700 | 1666 | 42290 | 16040 | 720h (1824 B) |
| fx-dosdrive `d4c085e0f` | 73140 | 8286 | 1666 | 42585 | 16071 | 720h |
| fx-dosdrive amendment 1 `cc9e4ebe4` | 73156 | 8286 | 1666 | 42593 | 16071 | 720h |
| fx-lfn2 `7e951ae01` (Beta line, `aab0ed025`) | 73156 | 8286 | 1666 | 42593 | 16071 | 780h (1920 B) |
| **After (fx-dosmem)** | 71620 | **6700** | 1666 | **42537** | 16192 | **60Ch (1548 B)** |

Attribution by module (bytes):

| Commit | Module / segment | Delta | What |
| --- | --- | --- | --- |
| `d4c085e0f` fx-dosdrive | `ciuki.c` `_DATA` | +1586 | `CiukiDriveDPB[26][61]`, the query-only DPB bank, in resident kernel data |
| | `ioctl.c` `HMA_TEXT` | +167 | INT 2Fh/122Bh to the direct claim; 4400h/440Ah hide the internal SFT transport bit |
| | `inthndlr.c` `HMA_TEXT` | +77 | 122Bh copies the 44xxh result registers back |
| | `dosfns.c`, `newstuff.c`, `fatfs.c` `HMA_TEXT` | +27, +17, +7 | `CDSREDIR()` routing at seven sites; 110Ch AH mask |
| | `ciukinit.c` `INIT_TEXT` | +31 | bank published in the bind record (discarded) |
| `cc9e4ebe4` fx-dosdrive am. 1 | `ioctl.c` `HMA_TEXT` | +8 | 440Dh/4411h added to the 122Bh claim filter |
| `7e951ae01` fx-lfn2 | `CIUKIDF.SYS` resident | +96 | direct-call CRITICAL result raised through 2F/1206h |

fx-lfn and fx-quakeopen changed no fork source: `fork.json` stayed at
fa73722f from 2026-10-21 until `d4c085e0f` (2026-10-30 03:01), so their work
is VMM-side. The three states above account exactly for the loss:
DGROUP +63h paragraphs, `SC` +13h, `CIUKIDF.SYS` +6h, total 7Ch =
8ED2h − 8E56h.

Conventional memory at the prompt (DOSMEM probe; the SD sub-blocks were
listed with a scratch copy of the probe that walks the RBIL 01633 headers):

| Item | 2026-10-25 | Beta line | After |
| --- | --- | --- | --- |
| Kernel low area (PSP, LGROUP, DGROUP, dynamic data) 0060h–first MCB | 243h (first MCB 02A3h) | 2A6h (first MCB 0306h) | 243h (first MCB 02A3h) |
| `SD` block | 35Eh | 364h | 34Dh |
| — `F` FILES (3 entries) | 0Ch | 0Ch | 0Ch |
| — `D` `CIUKIEMM.SYS` | 06h | 06h | 06h |
| — `D` `CIUKIDF.SYS` | 72h | 78h | **61h** |
| — `B` BUFFERS=10 | 14Dh | 14Dh | 14Dh |
| — `F` FILES (32 entries) | 77h | 77h | 77h |
| — `L` CDS (LASTDRIVE=Z) | 8Fh | 8Fh | 8Fh |
| — `S` STACKS | 80h | 80h | 80h |
| `SC` block (`HMA_TEXT`, DOS=LOW) | A55h | A68h | **A64h** |
| `CIUKISH.COM` + environment, FreeCOM swap stub | 28h + 06h, 91h | same | same |
| Upper memory: `SD` at C900h (query DPB bank) | — | — | 65h (`E` sub-block 64h) |
| UMB free after boot | 1486h | 1486h | 1420h |
| **Prompt block** | **8ED2h** | **8E56h** | **8ED4h** |

The 2026-10-25 column is the recorded measurement
([dos-dpmi-contract.md](../design/dos-dpmi-contract.md#dos-box-memory-umbs-linked-share-high-the-emmxxxx0-device-2026-10-25))
with the low area and sub-blocks reconstructed from the build sizes above.
Its kernel no longer binds on the current VMM, because activation requires
the query DPB bank.

## What moved where

1. **Query DPB bank: kernel data → DOS data in the UMBs (−63h low).**
   `ciuki.c` no longer holds `CiukiDriveDPB`.
   - `ciukinit.c` allocates the bank at the late bind: 26 × 61 bytes, 64h
     paragraphs.
     - With DOS=UMB linked (`UmbState == 1`), it calls
       `KernelAllocPara(.., 'E', NULL, 1)`. The bank becomes an `E`
       sub-block of an `SD` block at C900h, the FreeDOS `DOSDATA=UMB`
       placement.
     - Without UMBs (the DOS=LOW H56/H57 profiles), it uses the same
       sub-block layout in a conventional `SD` block after `SC`.
       `KernelAllocPara` cannot extend the low DOS data once `configDone()`
       has placed `SC` behind it.
   - The VMM's final bind (`dos_unified.c` `dpb_bank_placed`) accepts the
     bank in either of two places:
     - the static bank inside kernel data (the fx-dosdrive layout);
     - a bank at offset 0 whose preceding paragraph is an RBIL 01633
       sub-block header: type `E`, start = bank segment, size ≥ 1586 bytes.
       The bank must lie in conventional memory or in the published UMB
       window, with header and bank disjoint from kernel data and text.
   - Every earlier check is unchanged: dimensions 26 × 61, writable,
     disjoint from driver, text, SDA, LoL, CDS, root PSP, NLS tables, bind
     record, SFT blocks and device headers.
   - Kernel text and data, SDA, SFT, CDS, NLS tables, device headers and the
     root PSP stay conventional, as the DOS=UMB decision of 2026-10-25
     requires.
   - The bank is query-only. The kernel never reads it, programs reach it
     through 1Fh/32h DS:BX, the CDS and the List-of-Lists DPB chain, and far
     pointers into C900h behave like conventional ones.
   - In the canonical profile the bank sub-block is at C901h and the bank at
     C902h. A profile without UMBs (the H56/H57 `DOS=LOW` fixtures, or a
     user FDCONFIG without `DOS=UMB`) pays 66h conventional paragraphs for
     its own `SD` block instead of 63h of DGROUP.
2. **`CIUKIDF.SYS` once-only bind code: resident → the bottom of its private
   stack (−11h in `SD`, with items 3 and 4).**
   - `late_bind_once`, `fill_driver_fields` and the driver identity (264
     bytes) run exactly once:
     - from INIT phase 0 (`fill_driver_fields`);
     - from the kernel's late binder, before any direct or local call
       exists.
   - The VMM event gate never suspends: only direct and local requests can
     be PENDING (`dos_unified_gate`), so no INT 24h callback can use the
     stack during the bind. While this code runs, only the 4-byte return
     address at `stack_top-4` is in use; 248 bytes of headroom remain, and
     the assembler refuses less than 64.
   - A 12-byte resident `late_bind` entry refuses any call once the bind is
     decided (state 2 or 3), so the reclaimed body is never entered again.
   - The 512-byte stack, its registration and every gate check are
     unchanged.
3. **`CIUKIDF.SYS` duplicated resident code (same bytes once).**
   - The direct and local channels share one INT 2Fh/1206h critical-error
     raise (`raise_critical`).
   - The three gates share one stack switch and return. Their three distinct
     far calls and registered return sites are kept, as the VMM verifies
     them.
   - `event_entry` reuses `direct_entry`'s identical epilogue.
   - `prep` clears the reserved words from a register.
   - The INIT dispatch moved to the discarded part: the resident `interrupt`
     sends INIT there while state is 0, and answers every later request
     with "unknown command" as before.
4. **fx-dosdrive 122Bh copy-back: eight registers → AX and DX (−4h in `SC`).**
   - Neither upstream `DosDevIOctl` nor the VMM's 44xxh claims change any
     register but AX, DX and FLAGS:
     - `ioctl.c` writes AX, AL and DX only;
     - `drive_query` writes AX, plus DX for 4409h, and `dos_error` writes
       AX and CF.
   - Copying BX, CX, SI, DI, DS and ES back stored their unchanged input
     values. The result registers are identical.

Not done: shrinking the 26-entry bank. In the UMB it costs no conventional
memory, and only C:–E: are owned today. Also not done: `DEVICEHIGH` for
`CIUKIEMM.SYS` (7h), which needs an f3-56 amendment for device headers in the
UMBs. Further headroom, owner decisions: BUFFERS (14Dh) and STACKS (80h)
in upper memory, or kernel text out of conventional memory (A64h).

## Tests

All runs use `nice -n 19` with the suites' own sanitizer settings, on the
final sources (kernel `89e2ec62…`, `CIUKIDF.SYS` `36f5288d…`):

| Test | Result |
| --- | --- |
| `run_dos_memory.sh` (floor 8E80h unchanged) | PASS, prompt ~8ED4h, Wolf3D margin 57712 B |
| `run_unified_binding.sh` (H56) | PASS, native 408 checks incl. H56-02b (11 bank placements), 24 CPU boots |
| `run_unified_file.sh --deice` (H57, H61 on DOS=UMB,LOW) | PASS, 17 groups, 16 CPU boots, De-ICE 7/7 |
| `run_file_api.sh` / `run_persistent_saves.sh` / `run_dos_extenders.sh` | PASS (7 groups / 58 cases / DOS/4GW and Warcraft II) |
| `scripts/test/host_kernel_tests.sh --dosvm` | PASS, 20 groups |
| `unittest discover -s tests/host/dos` | OK, 98 tests (4 permanent skips) |
