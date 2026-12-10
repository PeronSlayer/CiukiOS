# fx-biomquit: Bio Menace's VM stops with a page fault when it quits

Directive: `docs/directives/fx-biomquit.md` (in git history). Host evidence only; the lead
reruns Bio Menace on QEMU.

## Cause

Bio Menace 1.1 (`1bio11.zip`, `BMENACE1.EXE`, LZEXE 0.91) runs the id/Apogee
Keen engine. Observed in the host replay: the game holds four EMS pages
mapped in the page frame (`ems_kb=64`, map 1/1/1/1) and uses the frame as
memory; at Y the handle is released (INT 67h AH=45h, `ems_bytes=0`) and only
then does Borland `movedata` copy 4000 bytes from E378:0007 to B800:0000,
the order screen the engine's `Quit` shows after `ShutdownId`. After a level
has been played the cached screen lies in the page frame (E378h).

`dosvm_ems.c` (case 45h) removed the frame aliases of the released handle,
and `dosvm_pool_window()` wrote a not-present PTE for every unaliased window
(`dosvm_pool.c`, `value = 0`). The VMM also removed all sixteen frame pages
at creation (`dosvm_xms.c`, `dosvm_page_remove`). The guest read then took
a not-present #PF; `dosvm_pool_fault()` returned -ENOENT for an unaliased
window (`pool_index`, "unmapped window: an absent low page"), the address is
outside A0000h-BFFFFh, so `dosvm_trap()` set -EFAULT for vector 14
(`dosvm.c`, `else if (tf->vector < 0x20 ...) e = -EFAULT`) and stopped the
VM.

Host replay (production VM code, libx86emu, unified fork base, scratch copy
of the pinned archive; New Game, play, Esc, Esc, Y):
`stop: reason=2 vector=14 eip_lin=000139ee err=4 cr2=000e3780 cs=11b9:00001e5e
ds=e378 es=b800`, code `f3 a5` (REP MOVSW of Borland `movedata`, image
offset 1E5Eh, load segment 11B9h). This is the trial's `vector=14
eip=000139ee`. Quitting from the menu without playing does not fault: the
block is then in conventional memory (8023h).

## Research

- LIM EMS 4.0 (October 1987, `LIMEMS41.DOC`), Function 6 Deallocate Pages:
  the pages return to the pool; nothing is said about the page frame.
  Function 5: logical page FFFFh unmaps a physical page, "making them
  inaccessible for reading or writing".
- Jemm (FreeDOS EMM386 successor),
  [EMS32.INC](https://github.com/Baron-von-Riedesel/Jemm/blob/master/src/EMS32.INC)
  `EMS_DEALLOCATE_PAGES`: "any pages of this handle mapped in page frame
  remain mapped! this is same behaviour as MS Emm386".
  [EMS.ASM](https://github.com/Baron-von-Riedesel/Jemm/blob/master/src/EMS.ASM)
  `EMS_MAP_ABS_PAGE_EX`: unmapping maps the window's own address (present,
  read/write); no fault.
- DOSBox Staging
  [ems.cpp](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/ints/ems.cpp):
  `EMM_ReleaseMemory` leaves the frame mapping alone; `EMM_MapPage` with
  `NULL_PAGE` maps the frame pages to their own addresses.
- Windows 3.0 DDK, Virtual Device Adaptation Guide
  ([PCjs copy](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/)),
  `_MapIntoV86`: the system NUL page "is used to occupy regions of the
  address space which are 'unused' but for which it is not desirable to
  cause a page fault if they are accessed"; a V86 region no longer needed
  "should be MapIntoV86ed with the NulPageHandle". The Windows enhanced-mode
  VMM therefore never faults a V86 VM on an unused frame page.

## Decision

1. An unaliased frame window maps the VM's own low page at its address (the
   memory behind the window, as EMM386-class managers unmap; the role of the
   Windows NUL page). Only an aliased pool page that is not resident is
   absent, and it resolves through `dosvm_pool_fault`. This covers creation,
   AH=44h/50h with FFFFh, map restores with unmapped entries, AH=45h and
   AH=51h shrinking.
2. AH=45h, and AH=51h for windows on the removed pages, copy the bytes of
   each window still naming the released pages into that low page first, so
   the frame keeps showing them as under MS EMM386, Jemm and DOSBox. The
   logical pages still return to the pool at once (no stale alias to a freed
   frame). Best effort: the frame contents are unspecified by LIM.
3. No change to handle lifetime: a program that exits through INT 21h 4Ch
   with EMS allocated leaves the handle allocated and mapped until the VM
   closes (LIM 4.0 Function 6 note; EMM386 behaves the same).

## Class audit

- Low pages that can be not present in V86 after creation: EMS frame
  windows only (all 272 pages 0-10FFFFh are mapped at creation; HMA pages
  map either the HMA frames or the wrap pages in both A20 states,
  `dosvm_set_a20`; XMS 11h only clears the UMB bookkeeping). After the fix
  only an aliased, non-resident pool page is absent, and it resolves.
- A20 at exit: both states map all sixteen HMA pages; a program that leaves
  A20 enabled (XMS 05h) and exits leaves it enabled, as HIMEM does.
- EMS at INT 21h 4Ch: no implicit release; the next program sees the handle
  and its mapping; VM destruction frees it (existing host test "aliases still
  mapped at destruction").
- Other games: Wolfenstein 3-D's memory manager
  ([ID_MM.C](https://github.com/id-Software/wolf3d/blob/master/WOLFSRC/ID_MM.C))
  takes no EMS frame as main memory (EMS is the page manager's, ID_PM.C)
  and only UMBs through XMS 10h, which stay mapped after XMS 11h, so its
  `Quit` copy is unaffected. The public Keen Dreams source stubs its EMS
  routines out. Other titles on Bio Menace's engine (Keen 4-6) may share
  this `Quit`; not verified here, and covered by the same fix.
- Not changed, for the lead: a V86 write to a read-only low page (ROM
  C0000h-C8FFFh, F0000h-FFFFFh, the monitor stubs) still stops the VM
  (#PF with P set: `dosvm_pool_fault` -ENOENT, not the VGA range). Real
  hardware ignores ROM writes. No title is known to do this.

## Verification

- `tests/host/dos/emsquit.py` (new group `emsquit` in
  `scripts/test/host_kernel_tests.sh --dosvm`): independent probe
  `tests/host/dos/emsquit/emsquit.asm` on the FreeDOS 1.3 reference base.
  Before the fix, `--expect-failure`: `-> EMSQUIT NO-VERDICT ... reason=2
  vector=14`, `cr2=000e3780`, code `f3 a5`. After: EMSQUIT, EMSHOLD and
  EMSAFTER PASS.
- `tests/host/dosvm_test.c` `test_memory_services`: windows map the low
  pages at creation and after FFFFh, AH=51h keeps a removed window's bytes,
  AH=45h keeps the released bytes in the low page, not the freed pool.
- Bio Menace host replay (scratch, not tracked): after the fix
  `H61 PLAY END BMENACE1 returned=1 stopped=0`, the copy reads the kept
  order-screen bytes (first cell 19DDh).
- Harness limitation found on the way (not changed): `dosvm_guest_cpu.c`
  restores only EIP after a fault, so a faulting REP string instruction in
  the host CPU loses iterations. The windowed replay therefore shows a
  blank screen after the quit; a real CPU restarts the iteration.
