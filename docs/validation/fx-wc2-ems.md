# fx-wc2-ems: the cost of LIM EMS in DOS sessions, measured, then the class fixed

Worktree `wt/fx-wc2-ems` from `wt/beta-img34it` (`2bdd6ef3b`). Host evidence only:
no QEMU, no image, no hardware run. Directive: `docs/directives/fx-wc2-ems.md`.
The owner reports that Warcraft II is slow with EMS on real hardware. No
measurement existed, and no hardware log has an INT 67h row: every
`vm_perf_vector` row in the trial logs under `legacy/local/physical/` was
searched for `vector=67`, with no hit.

## 1. What Warcraft II does with EMS

`WAR2.EXE` (demo v1.20, from `third_party/games/war2-demo`, examined in the
session scratchpad, never copied into the tree) is a Watcom LE program bound
to DOS/4GW Professional 1.97. The game's own LE code has no EMS call. Its only
`CD 67` bytes are two generic `INT n; RET` thunk tables, the int86 helpers.
The extender's real-mode loader calls INT 67h only while it chooses the
mode-switch method:

- `AX=DE00h`: is VCPI present?
- when VCPI is absent but an EMM is present, `AH=43h BX=1`. This is the
  classic way to turn on an EMM that is in AUTO mode. A `DE00h` re-check
  follows.
- the VCPI calls `DE01h`, `DE0Ah` and `DE0Ch`, only when VCPI is present;
- `AH=45h` at exit.

The VMM answers `DE00h` with 84h (no VCPI), so DOS/4GW takes the DPMI path in
both profiles. This was already the decision recorded in
`tests/host/dos/dos_extenders.py`.

The demo was also replayed for 30 simulated seconds. The replay used the
production VM code (`tests/host/dosvm_guest.c`, libx86emu) and the
fx-27 T23 time model (`GUEST_T23=1`), with the same settings as
`dos_extenders.py war2_perf`. The guest was the unified CiukiDOS fork,
built locally. It ran once with the `EMMXXXX0` device (`CIUKIEMM.SYS`) and
once without it. Session totals from the runner's `ems phase=play` line:

| Profile | EMS calls | Exits/s (from 6 s) | PM flags/s | PM INT/s | Port I/O/s | `t23_ms` at 25.9 s |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| with EMMXXXX0 | 1 (`40h`, CIUKIEMM.SYS INIT) | 15,976 | 5,062 | 1,137 | 6,428 | 21,147 |
| without | 0 | 15,915 | 5,040 | 1,132 | 6,405 | 21,142 |

DOS/4GW found the DPMI host before it probed VCPI, so the game made no
INT 67h call at all. Both profiles cost the same in the T23 model. In this
model, Warcraft II's EMS slowdown is not caused by EMS calls. The model's
time goes to PM flag exits (`t23_flags_ms` 7,146 of 21,147) and port I/O
(the OPL/SB polls).

In this replay every lean candidate was refused with `reason=state`
(`vm_perf_lean`). This is probably an effect of the runner, whose guest
does not set `dos_ready`. It is recorded for the follow-up, not changed
here. Section 6 lists the T23 records that will confirm the replay and show
where the time goes if the session is still slow.

The defect class the directive names is still real for every EMS program, and
real-mode EMS games map pages in their inner loops (sprite and level caches).
The pre-fix costs are below.

## 2. Measurements before the fix (host, production monitor, fake trap transport)

`tests/host/dosvm_exit_bench.c` `exit_ems_bench` (`CIUKI_VM_EMS_BENCH=1`)
replays EMS calls from the guest's own INT through every exit they take. It
goes through `cost_step`, which models `trap_dispatch`: the trap-entry offer,
then `dosvm_perf_enter` and `dosvm_trap`. The bench was built with
`-DFX_WC2_EMS_BASELINE` against the `2bdd6ef3b` sources. Each case runs 4,000
calls after 64 warm-up calls. Figures are host instructions per call
(`perf_event` user instructions).

| Case | Exits/call | VME exits/call | Host instr. | T23 model |
| --- | ---: | ---: | ---: | ---: |
| V86 `44h` map, rotating pages | 3 | 2 | 14,856 | 77.8 us |
| V86 `44h`, same page again | 3 | 2 | 14,856 | 77.8 us |
| V86 `50h`, four pairs | 3 | 2 | 15,352 | 80.4 us |
| PM `INT 67h` `44h` (DPMI client) | 4 | 3 | 21,228 | 111.2 us |
| DPMI `0300h` `INT 67h` `50h` | 4 | 3 | 23,219 | 121.7 us |

The route for every call:

- **V86:** the INT 67h trap (0x67 is in the VME redirection bitmap),
  reflection to the `F100:0000` stub, the stub's `INT FEh` exit (an ordinary
  exit) and the stub's `IRET`. The IRET is an exit only without VME.
- **PM:** a mode switch to V86, the stub, and the `F000:1044` return stub.

Mapping work: every request rewrote all sixteen window PTEs (`ems_map_apply`),
including windows it did not name.

T23 model: host instructions × 5.24 ns. That is the ordinary route's measured
price on the T23: an rm CLI is 3,300 instructions and costs 17.3 us on img25
(`docs/validation/fx-claude-exitcost.md` §1-2), which includes the cache
misses of the monitor running between game slices. With VME the stub's IRET
is not an exit, so the old V86 mapping call is about 2/3 of the figure,
roughly 52 us.

At 60 mapping calls a frame and 35 fps, about 2,100 calls a second, the old
route spends 110-160 ms of every second in the monitor. The new route spends
about 35 ms.

## 3. Sources: how Windows 98, EMM386-class managers and DOSBox do it

- **DOSBox** (dosbox-staging, `src/ints/ems.cpp`,
  <https://github.com/dosbox-staging/dosbox-staging/blob/main/src/ints/ems.cpp>):
  - `EMM_MapPage` maps a 16 KiB page by pointing the four 4 KiB paging
    entries at the handle's memory (`PAGING_MapPage(EMM_PAGEFRAME4K + phys_page * 4 + i, memh)`),
    then calls `PAGING_ClearTLB()`. It never copies.
  - Unmapping points the entries back at their own addresses.
  - Function 50h loops `EMM_MapPage` / `EMM_MapSegment`.
  - INT 67h is a callback stub (`CALLBACK_Setup(call_int67, &INT67_Handler, CB_IRET, ...)`):
    a native handler answers it with one IRET.
  - Only Function 57h copies bytes.
- **Jemm** (EMM386-class, `src/EMS.ASM`,
  <https://github.com/Baron-von-Riedesel/Jemm/blob/master/src/EMS.ASM>):
  - `EMS_MAP_ABS_PAGE_EX` writes the four PTEs of one window (`stosd`). It
    does not compare them with the current PTEs.
  - `ems4_map_multiple` maps every pair and then flushes once (`FlushTLB`:
    `mov cr3`).
  - `Int67_Entry` is the ring-0 IDT handler for a V86 INT 67h. When the IVT
    segment of vector 67h is still the EMM's own (`dwRSeg`), it serves the
    call in place and returns with IRETD. Otherwise `Int67_Indirect`
    reflects it to the hooked chain.
  - The comment at `EMS_DEALLOCATE_PAGES` ("same behaviour as MS Emm386") is
    the existing fx-biomquit source.
- **Windows 98 / Windows 3.x enhanced mode** (V86 DOS sessions, not NT
  NTVDM). V86MMGR provides EMS in every VM and maps pages into the V86
  address space through the VMM's page-table services: `_LinMapIntoV86` /
  `_MapIntoV86` in the Windows 3.1 DDK, Virtual Device Adaptation Guide,
  <https://fragglet.github.io/dos-help-files/vdag31qh.hlp/x_LinMapIntoV86.html>,
  and the Windows 95 DDK "API Mapping",
  <https://techshelps.github.io/MSDN/WIN95DDK/HTML/S34DF.HTM>.
  - A VM's INT 67h reaches V86MMGR through a V86 breakpoint planted at the
    real-mode handler: an ARPL byte that faults into ring 0. The call is
    answered there and the VM resumes, with one fault per call. Source: A.
    Schulman, "Undocumented Corner", Dr. Dobb's Journal, Sept. 1994,
    <https://jacobfilipp.com/DrDobbs/articles/DDJ/1994/9409/9409m/9409m.htm>.
  - VxD INT hooks follow the `Hook_V86_Int_Chain` model, in which the last
    hook runs first and unserviced interrupts are reflected
    (<https://techshelps.github.io/MSDN/WIN95DDK/HTML/S326A.HTM>).
- **LIM EMS 4.0** (Lotus/Intel/Microsoft, 1987), chapter 3. Functions 1-30
  and their error codes are unchanged. Functions 27 and 28 (55h, 56h) jump
  or call through the INT's own return frame.

What CiukiOS already matched: mapping was already a page-table alias of a pool
page, with no copy and no trap per access (f3-46, `dosvm_pool_window`).

What differed:

1. two or three exits per call, where Jemm and Windows take one fault;
2. sixteen PTE writes per request instead of the four of each changed window.

## 4. Decisions and changes

1. **INT 67h answered at the first trap** (`dosvm_ems_direct` and
   `dosvm_ems_direct_ok`, in `dosvm_ems.c`), as Jemm's `Int67_Entry` does.
   This applies only while IVT 67h is still `F100:0000`. A TSR that hooks
   INT 67h keeps the reflection and sees every call. Functions 55h and 56h
   (except the register-only `5602h`) keep the stub path, because they
   rewrite the stub's IRET frame. There are three entry points:
   - V86 INT 67h: `interrupt_dispatch`, ahead of every other service.
   - PM INT 67h with the host's default handler (`dpmi_default_int`): only
     register-only functions (`dosvm_ems_register_only`). A PM INT reaches
     real mode with no real-mode segment for a pointer, so pointer functions
     keep the reflection and the result they had before.
   - DPMI `0300h` BL=67h, or `0302h` to `F100:0000`, with no stack words
     (`dpmi_translation`). The structure's real-mode DS and ES name the
     buffers, and the structure is written back as the stub's IRET would
     leave it. This follows the fx-t34-dos IFS fast path for INT 21h.
2. **The lean return for the map and query functions** (`lean_ems` in
   `dosvm.c`, `dosvm_ems_lean_ok`). The functions are 40h-42h, 44h, 46h-48h,
   4Bh, 4Ch and 50h (00h and 01h). They read registers, VM-owned
   conventional memory and the frame PTEs. They never wait for a pool page
   and need no transaction hold.
   - The same eligibility rules as a lean port exit apply: `lean_before`
     before the call and `lean_after` with IF clear after it. An obligation
     (a pending IRQ, a reschedule, an EXEC frame) moves the retired call to
     the ordinary tail exactly once.
   - In protected mode the call must also come from a client with virtual IF
     set and the default handler. With IF clear, the CLI-trace proof belongs
     to the ordinary route.
   - The route ledger counts these exits like every other candidate:
     `checks = lean + fast + refused`.
   - Allocation, release, reallocation and moves touch pool contents and
     answer on the ordinary tail of the same single exit.
3. **Only changed windows are rewritten** (`ems_map_apply`):
   - A window that keeps its handle, logical page and handle serial keeps
     its PTEs. The pool keeps alias PTEs coherent with residency itself
     (`aliases()`).
   - Functions 6 and 17 unmap every window of a handle before its pages
     move or go, so an unchanged triple always names the same pool pages.
   - Function 50h validates every pair first, then applies the whole map
     once. An error changes nothing, as before.
   - Each rewritten PTE is invalidated with INVLPG (`pte_set`). Jemm's
     full CR3 reload is not copied, because it would flush the game's whole
     working set from the TLB.
4. **Records**:
   - `group=vm_perf_ems vm= gen= n= calls= route=rm/pm/call/stub map=requests/windows/ptes/same move=count/KiB us=`
     is written in every 5 s window that served an EMS call (`perf_live`).
     The widest realistic row is under 240 bytes and is tested.
   - The counters are `struct dosvm_ems_count` in `v->perf.ems`.
   - The INT 67h vector rows keep their names: `path=int vector=67` on the
     V86 routes and `path=pm vector=67` for PM. The old route also produced
     `path=bios vector=67` rows (the stub's INT FEh), which now appear only
     for hooked vectors and 55h/56h.
5. **Kept unchanged**:
   - the EMS 4.0 semantics, the error codes and the opaque map records;
   - fx-biomquit (released pages stay readable in the frame);
   - no VCPI (DE00h returns 84h): the decision of f3-03, and DOS/4GW takes
     DPMI;
   - Function 57h still copies, as LIM requires and DOSBox does.

## 5. Results after the fix

The same bench was run on this tree.

| Case | Exits/call | Host instr. | T23 model | Before |
| --- | ---: | ---: | ---: | ---: |
| V86 `44h` map, rotating pages | 1 (lean) | 3,181 | 16.7 us | 77.8 us |
| V86 `44h`, same page | 1 (lean) | 2,763 | 14.5 us | 77.8 us |
| V86 `50h`, four pairs | 1 (lean) | 4,934 | 25.9 us | 80.4 us |
| PM `INT 67h` `44h` | 1 (lean) | 3,446 | 18.1 us | 111.2 us |
| DPMI `0300h` `50h` | 1 | 9,442 | 49.5 us | 121.7 us |

The bench checks a cost bound of at most 4,500 host instructions for a V86
mapping call. `tests/host/dosvm_ems_test.inc` covers the following
(`CIUKI_VM_EMS=1`, and the default `dosvm_test` run):

- **Conformance subset.** Run through the guest INT on the production trap
  transport, over both the locked and the paged pool. It covers Functions
  1-5, 8-9, 12, 15-17 (4Eh/4Fh/50h), 18 (51h), 23 (57h) and 6, and the error
  codes 83h, 8Ah, 8Bh, 8Dh and 8Eh. A failing 50h changes nothing. Bytes
  written through a window are the logical page's bytes.
- **Route.** Every call takes one exit and no stub IRET:
  - V86 calls take the lean return. A pending reschedule moves them to the
    ordinary tail, still in one exit.
  - PM register-only calls take one exit. Allocation and IF-clear calls go
    to the ordinary tail.
  - PM `50h` keeps the reflection.
  - DPMI `0300h` and `0302h` take one exit.
  - A hooked IVT 67h reflects to the hook.
  - `55h` goes through the stub and jumps.
  - `5600h` is refused by the direct route and `5602h` is answered.
- **Storm.** 4,096 calls mixing `44h` and `50h` take one exit each. Every
  changed window costs exactly four PTEs, and every request accounts for all
  four windows (changed + same).
- **Records.** The `vm_perf_ems` row is written in a window with EMS work and
  not in one without.

The tests fail on the pre-fix sources. The replay shows 3 exits per V86 call,
where the tests require 1, and the counters they read do not exist there.

## 6. What the T23 must show (next Warcraft II run, BOOT.LOG)

- With EMS on, a `group=vm_perf_ems` row in the windows where the game calls
  INT 67h:
  - `route=rm/pm/call/stub`: the fourth number, the calls served through the
    F100:0000 stub, is 0. A nonzero value means a hooked vector or Functions
    55h/56h.
  - `map=requests/windows/ptes/same` has `ptes = 4 × windows`.
  - `us=` is the service time.
- Expected from §1: Warcraft II's session prints one such row, in the
  window of the DOS Box start, with `calls=1 route=1/0/0/0`. That call is
  CIUKIEMM.SYS's INIT status check. No `vector=67` row should appear in the
  game windows. If the game is still slower with EMS than without it, EMS
  calls are not the cause. Compare the two runs' `vm_perf_cost`,
  `vm_perf_port`, `vm_perf_cpu`, `vm_perf_lean` and `vm_perf_page` rows for
  the same scene. Look in particular at `mode=` and `resident=` of
  `vm_perf_page`, and at the DPMI `vm_perf_mem` rows (`queries`, `allocs`),
  because EMS and DPMI share the VM's pool.
- A real-mode EMS game: `vm_perf_ems` with `route=N/0/0/0` and
  `vm_perf_vector ... path=int vector=67 ax=44xx calls=N us=U`, where U/N is
  about 5-17 us. Rows of the form `path=bios vector=67` should be gone.
