# fx-wc2-pmflags: Warcraft II's protected-mode flag exits and Sound Blaster/OPL polling

Worktree `wt/fx-wc2-pmflags` from `wt/fx-wc2-ems` (`3392d6781`). Host evidence only:
no QEMU, no image, no hardware run. Directive: `docs/directives/fx-wc2-pmflags.md`.

## 1. Measurements before any change

The replay is the one fx-wc2-ems used: the Warcraft II demo v1.20 (`WAR2.EXE`,
DOS/4GW Professional 1.97) from `\WAR2`, 30 simulated seconds, Esc at 12 s and
14 s, the production VM code on libx86emu (`tests/host/dosvm_guest.c`, built
-O2 as `dos_extenders.war2_perf` builds it) and the unified CiukiDOS guest. A new
runner diagnostic, `GUEST_EXIT_SITES=1`, counts every #GP(0) and #DB exit by
guest site and opcode, with the route it took and the code bytes around it. It
reads guest memory only.

### 1.1 What the exits are

The 30 s session on the sources before this change had 478,583 exits. The
opcodes that account for more than 1,000 of them:

| Mode | Instruction | Exits | Route |
| --- | --- | ---: | --- |
| V86 | `IN AL,DX` (OPL status 220h/222h) | 155,313 | trap entry |
| PM | `STI` | 77,201 | trap entry (≈ 91 %) |
| PM | `CLI` | 55,543 | trap entry (≈ 87 %) |
| V86 | `INT n` | 24,746 | ordinary |
| V86 | `OUT DX,AL` (OPL index/data) | 22,307 | trap entry |
| PM | `OUT imm8,AL` (PIT 43h) | 19,318 | trap entry |
| V86 | `PUSHF` / `POPF` | 16,256 / 9,248 | ordinary (the runner has no VME) |
| PM | `IN AL,imm8` (PIT 40h) | 14,480 | lean (PIT burst) |
| V86 | `IRET` | 13,122 | ordinary |
| PM | `HLT` in the host stub page | 12,526 | ordinary |
| V86 | `CLI` / `STI` | 4,432 / 3,635 | lean |
| PM | #DB after a planted STI step | 3,628 | ordinary |

In protected mode, `PUSHF`, `POPF` and `IRET` do not trap at all: the client
runs at CPL 3 with IOPL 0, where they are not IOPL-sensitive. A PM `INT n`
is a #GP with an IDT error code: the session has about 1,000 of them a second,
mostly INT 21h AH=2Ch, and those already take the trap-entry route
(fx-fsload). The protected-mode flag exits are therefore CLI and STI only.
Of 133,077 such exits, 121,754 took the trap-entry route
(`H61 T23X cause=4 fast=121754`).

The top sites are:

- DOS/4GW's interrupt epilogue `test byte [di+37h],2; jz; sti; pop ds ...
  iretd` (0117:06FC, 40,228 STI);
- the extender's 16-bit kernel CLI at 00C7:0CBE (29,968);
- the game's own `cli; cmp byte [...],0; ... test ah,2; jz; sti` critical
  section (01F7:22BBC6 and 22BC97, 23,326 each);
- the game's `mov al,20h; out 20h,al; sti` EOI.

The OPL exits are one routine of the game's real-mode AIL/Miles OPL3 driver
(1E98:2AE7 to 2AF6):

```
mov al,bl ; out dx,al ; mov ah,6 ; L1: in al,dx ; dec ah ; jnz L1
mov al,cl ; inc dx ; out dx,al ; dec dx ; mov ah,8 ; L2: in al,dx ; dec ah ; jnz L2 ; ret
```

That is 16 exits for every OPL register write: two OUTs and 6 + 8 status
reads. fx-oplpoll's run retirement, which retires such a delay in the exit of
its first read, never ran on it (`oplpoll=12/276/552` in five seconds). Its
decoder admitted `INC/DEC r16/r32` (40h-4Fh) but not `DEC AH` (`FE CC`). The
run also ended at every OUT.

There is no Sound Blaster DSP polling in this session. 22Ah/22Ch/22Eh are not
in the top ports, and the DSP model is always ready (22Ch bit 7 clear), so a
"wait until ready" loop is one read.

### 1.2 The `reason=state` lean refusals

All of them are in the first 5 s window (`vm_perf_lean n=1 reason=state
refused=3972`). The other windows have none.

`lean_before` refuses with `state` while `info.dos_ready` is false, and the VM
sets `dos_ready` only when the guest's DOSREADY record arrives at the end of
its boot. In an image with `DOSREADY.COM`, as `dos_extenders.py` builds it,
these refusals are the boot itself, not the game. The T23 logs show the same
pattern: `reason=state refused=4018` in window n=1 only (de346273,
18cc885e). In production they are real but harmless.

fx-wc2-ems saw *every* lean candidate refused with `state`. That is a replay
image without `DOSREADY.COM`, a runner artifact, and it is reproducible.
This change's first parallel run of the extender cases built such an image by
mistake:

- `dos_ready` never became 1;
- the Warcraft II replay showed `fast=0 lean=0` and 16 exits per OPL write;
- the runner verdict failed.

The runner now prints `lean phase=<name> dos_ready=<0|1> lean= fast=`, and the
`war2_cost` bound requires `dos_ready=1`. No VM code changed for this.

### 1.3 The modelled 7.1 s is a time-model artifact

fx-wc2-ems reported 7.1 s of 21.1 s in PM flag exits. That figure came from
the fx-27 time model (`GUEST_T23_MODEL=fx27`). The model prices a lean or
trap-entry exit as:

```
ordinary T23 average for the cause × host code time / HEAD host code time
```

The HEAD code time is calibrated for the port causes only. For `pm_flags`
the model used the I/O exit's 348.7 ns against an ordinary average of
56.6 us. A trap-entry CLI with 397 ns of host code was therefore charged
56.6 × 397 / 349 = 64 us. The replay shows 8,485 ms for 133,077 exits, or
63.8 us each.

The T23 measured these exits at 4.5-6.0 us each:

| Log | Window | `vm_perf_cost cause=pm_flags` |
| --- | --- | --- |
| img8 `712f000a`, the Warcraft II session | n=2 | 82,387 exits, 367 ms |
| img8 `712f000a`, the Warcraft II session | n=4 | 80,844 exits, 357 ms |
| `de346273` | n=2 | 103,109 exits, 619 ms |

The same img8 session spent more time elsewhere:

- `cause=io`: about 20 us an exit, 11,000 OPL exits per port per 5 s on 220h
  and 222h;
- PM INT 21h: 32 us an exit, before fx-fsload;
- `3C9h` DAC writes: 600 us each, before the DAC batching.

The runner's fx-27 model now charges a lean or trap-entry exit of an
uncalibrated cause at the fixed model's trial price, 6.63 us for `pm_flags`
(`t23_charge_calls`, `dosvm_guest.c`).

## 2. Sources

- **R. Chen, "Getting MS-DOS games to run on Windows 95: The interrupt flag",
  The Old New Thing, 2016-04-11**
  (<https://devblogs.microsoft.com/oldnewthing/20160411-00/?p=93281>).
  MS-DOS extenders ran their clients with I/O privilege because they were
  single-tasking. Windows withheld it, so `popf` silently failed to restore
  IF. `cli` traps, and Windows 95 copies the virtual IF into the saved
  image's TF at the trapped `cli` after a `pushf` (the f3-06 mechanism here).
- **Microsoft KB Q114473, "Intel Privileged and Sensitive Instructions"**
  (<https://techshelps.github.io/MSDN/KB/Source/win16sdk/q114473.htm>).
  - In protected mode the sensitive instructions are IN, INS, OUT, OUTS, CLI
    and STI; in V86 mode they are CLI, STI, PUSHF, POPF, INT n and IRET.
  - POPF changes IF only when CPL <= IOPL and never faults.
  - The VMM traps the #GP and emulates the instruction for the VM.
- **K. Hazzah, *Writing Windows VxDs and Device Drivers*.** The VMM runs Win16
  and Win32 processes with CPL > IOPL (the IOPM decides their port access).
  This was read only as a search excerpt of the epdf.pub copy, not fetched in
  full.
- **DPMI 0.9 specification, section 2.3, "Interrupt Flag Management"**
  (<https://github.com/OpenRakis/Spice86/wiki/DPMI-0.9-Specs>).
  - "popf and iret may not modify the state of the interrupt flag since most
    DPMI implementations will run programs with IOPL < DPL".
  - "cli and sti ... will cause a protection violation and the DPMI provider
    will simulate the instruction ... at least 300 clocks".
- **Intel SDM Vol. 3B, sections 23.3-23.4**
  (<https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf>).
  CR4.PVI makes CLI and STI at CPL 3 operate on VIF. It does not change
  PUSHF, POPF or IRET in protected mode, so a POPF restore of IF stays
  invisible (`docs/validation/fx-vme.md`).
- **HDPMI** (`build/external/HX/Src/HDPMI/HDPMI.INC`). `?PMIOPL equ 3` runs
  clients at IOPL 3 by default, with an IOPL-0 build option that traps.
  HDPMI is a single-tasking host, like DOS/4GW's own.
- **DOSBox Staging**, `src/hardware/port.cpp`
  (<https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/port.cpp>).
  There is no trap. Every port read costs `IODELAY_READ_MICROS = 1.0` us of
  emulated time and every write 0.75 us (`IO_USEC_read_delay`,
  `IO_USEC_write_delay`). `src/hardware/sblaster.cpp` `read_sb` answers the
  DSP status ports directly.
- **Windows 3.x/9x VxDs.** `Install_IO_Handler`, `Enable_Local_Trapping` and
  `Disable_Local_Trapping`:
  - Virtual Devices help:
    <https://fragglet.github.io/dos-help-files/vdag31qh.hlp/Enable_Local_Trapping.html>
  - Windows 95 DDK: <https://techshelps.github.io/MSDN/WIN95DDK/HTML/S31EF.HTM>
  - M. Knoblaugh, "A Windows I/O Monitor", Dr. Dobb's Journal 1994:
    <https://jacobfilipp.com/DrDobbs/articles/DDJ/1994/9417/9417f/9417f.htm>.
    A device VxD disables trapping for the VM that owns the device, which
    then reaches its ports untrapped.
- **fx-oplpoll's sources** (`docs/validation/fx-oplpoll.md`): the AdLib
  timing rule and the id, Apogee and DMX loop shapes.

## 3. Decisions

1. **The DPMI client keeps CPL 3 with IOPL 0.** This disagrees with directive
   step 2, and the disagreement is for the lead and the owner to decide.
   - Windows 9x runs protected-mode code with CPL > IOPL (Chen, KB Q114473,
     Hazzah, DPMI 0.9 section 2.3). Its CLI and STI trap, and PUSHF, POPF and
     IRET do not, which is exactly CiukiOS's current trap set.
   - IOPL 3 is what single-tasking hosts (DOS/4GW's own, HDPMI) give. It would
     hand the physical IF to ring-3 guest code (`cli; jmp $` stops the host)
     and break `docs/design/dos-dpmi-contract.md`'s physical-IF-set rule.
   - CiukiOS already traps no flag instruction that Windows 9x does not.
2. **PVI stays guarded (fx-claude-vme).** PVI virtualises CLI and STI, but a
   POPF restore at CPL 3 changes neither IF nor VIF. Windows 95's remedy
   needs the first CLI after a PUSHF to trap. A general PVI window would
   bring back the DOOM/DMX freeze class (f3-15, f3-44).
3. **No change to the cost of each PM flag exit.** The trap-entry route
   already handles about 90 % of them. They cost 4.5-6.0 us each on the T23.
   That is about 2-3 % of the CPU at Warcraft II's 4-5 thousand a second in
   the replay windows, against fx-wc2-ems's model figure of 34 %.
4. **OPL register writes in one exit, completing fx-oplpoll's class:**
   - The run decoder admits `INC/DEC r/m` in register form (`FE /0 /1` for
     8-bit, `FF /0 /1` for 16/32-bit). 8-bit flags follow the SDM: INC and DEC
     keep CF, and the OF/SF/ZF/AF/PF results come from the 8-bit result.
   - The run executes `OUT DX,AL` to an OPL alias through the same
     `dosvm_io_hot` handler an exit uses. Each access is at its own committed
     instruction boundary, and the boundary checks run before it (a pending
     IRQ, a reschedule, DPMI return points: `opl_poll_quiet`).
   - A run may start at a write exit as well as at a read exit.
   - An OUT to any other port ends the run. The run bound is 64 accesses per
     exit.
   - With this, a register write is one exit, the index OUT's. Windows 9x
     gives the owning VM its sound ports untrapped, and DOSBox charges 1 us of
     emulated time per access. Here each access still runs the emulated
     device at its ISA microsecond, in order.
5. **DSP status and data reads on the lean route.** The reads are base+0Ah,
   +0Ch, +0Eh and +0Fh (`lean_dsp_read`).
   - The handler is the ordinary one, and `lean_after` hands any obligation
     the read leaves (the IRQ acknowledge, DMA pins) to the ordinary tail.
   - They do not take the trap-entry route. +0Eh/+0Fh acknowledge the IRQ
     and record audio state, which the IRQ-off entry should not run.
   - DSP command writes keep the ordinary route: they start and stop
     transfers.
6. **Time model.** As described in section 1.3.
7. **Records.** `vm_perf_share` now ends with `oplw=`, the OPL writes
   retired in runs. `vm_perf_cpu` has no room within the 240-byte record. The
   runner prints `opl phase=` and `pm_flags phase=` session lines.

## 4. Results (host replays, same sources apart from the fix)

### Warcraft II, 30 simulated seconds

| Model | Sources | OPL writes | OPL exits | Exits per write | Guest instructions | All exits |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| fixed | before | 36,864 | 590,211 | 16.0 | 1,030 M | 1,932,656 |
| fixed | after | 46,278 | 72,369 | 1.56 | 1,449 M (+41 %) | 1,488,562 |
| fx27 | before | 17,439 | 279,509 | 16.0 | 425 M | 743,357 |
| fx27 | after | 21,089 | 48,712 | 2.31 | 495 M (+17 %) | 535,788 |

The fx27 rows use the corrected model. The runner's instruction clock gives
the guest the time the monitor no longer takes, so the game does more work in
the same 30 s: more OPL writes and more frames.

The remaining OPL exits per write above 1 are reads after a run stopped at a
pending IRQ while the driver runs with IF clear. Those keep the ordinary route
because of IF-recovery accounting.

PM CLI/STI went through the trap-entry or lean route in 94 % of cases in the
fixed run: 700,382 of 745,296.

### Exit bench (`dosvm_exit_bench`, `oplwrite_bench`)

| Shape | Exits per write, before | Exits per write, after | Host instructions per write, before | After |
| --- | ---: | ---: | ---: | ---: |
| AIL real mode, 220h/222h | 16 | 1 | 34,584 | 20,057 |
| Apogee PM (Duke Nukem 3D) | 4 | 1 | 59,177 | 54,113 |
| DMX PM (DOOM) | 4 | 1 | 67,067 | 63,089 |
| id `alOut` V86 | 4 | 1 | 45,719 | 43,506 |

The host instruction counts leave out the CPU's trap round trips, which
disappear with the exits.

On the T23, a retired access cost about 1.7 us inside an exit (trial
`de346273` n=3: 1,860 runs, 28,830 retired reads, port 220h at 33 us an exit),
against 7-20 us for an exit of its own.

The DSP reads `poll_bench port=22a/22c/22e` are lean on every exit (22Eh:
`lean=0` before).

### Doom and Keen 4 (no regression)

These are 20 s replays with the fixed model (`GAMES.IMG` in the session's
build directory). Both runners PASS.

| Title | OPL exits, before | OPL exits, after | Guest instructions, before | After | PM CLI/STI exits | Frames |
| --- | ---: | ---: | ---: | ---: | --- | --- |
| DOOM 1.9 shareware (DMX) | 62,572 | 31,685 | 804.9 M | 811.0 M | 134,529 → 136,197, 99 % on the entry or lean route | 678 → 686 |
| Keen 4 (id V86) | 1,066 | 798 | 13.42 M | 13.42 M | none | none (text intro) |

Duke Nukem 3D runs in `run_dos_extenders.sh`, which reaches its known FLDZ
frontier as before.

## 5. Tests

- `tests/host/dosvm_oplpoll_test.inc`:
  - Expected exits are now 1 for id `alOut`, ROTT, Duke and DMX.
  - New cases: the AIL shape (three register writes, 48 exits before, 1
    now); the `FF` forms with an 8-bit INC through 7Fh (OF set); an OUT to
    the PIC that ends the run; and the AIL shape with IRQ 0 pending inside,
    whose boundary is identical to the reference.
  - Registers, flags, EIP, OPL, PIT and the V86 IN/OUT counts equal the
    ordinary path's on every route.
  - On the pre-fix sources the first changed case already fails: id
    `alOut` takes 4 exits where 1 is expected.
- `tests/host/dosvm_exit_bench.c`:
  - `oplwrite_bench` gains the AIL cases and the bound "at most 1 exit per OPL
    register write". On the pre-fix sources AIL takes 16 exits and the check
    fails.
  - `poll_bench` requires 22Ah/22Ch/22Eh on the lean route.
- `tests/host/dos/dos_extenders.py` `war2_cost`: the Warcraft II replay with
  the fixed model must have at least 5,000 OPL register writes, at most 3
  exits per register write (16 before) and at least 85 % of PM CLI/STI exits
  on the trap-entry or lean route.

## 6. T23 records for the next Warcraft II run

These go in BOOT.LOG, in the game's windows:

- `group=vm_perf_cpu ... oplpoll=R/N/I` with `R` (runs) close to the register
  writes and `N` (retired reads) about 14 × `R` while the music plays, and
  `group=vm_perf_share ... oplw=W` with `W` close to `R`. Before, `R` was near
  0 and `oplw=` did not exist.
- `group=vm_perf_port ... port=0220` and `port=0222`: exits about the register
  write rate (hundreds to a few thousand per 5 s), not 7,000-11,000 each. On
  img8, port 0220 had 11,025 exits per 5 s at 18 us.
- `group=vm_perf_cost ... cause=io`: a few thousand exits per 5 s. At 25 us an
  exit they cost about 33 us per register write, against 112-320 us before.
- `group=vm_perf_lean ... reason=state` in window n=1 only.
- `group=vm_perf_cost ... cause=pm_flags` stays at 4.5-6 us an exit, with
  `vm_perf_lean ... fast=` holding most of the CLI/STI.
- If the session is still slow, the cause is not the flag exits. Compare
  `vm_perf_present`/`vm_perf_presenter` (VBE mode 101h, 640×480×8 in the
  window), `vm_perf_vector`, and `vm_perf_port` for 03C8h/03C9h.

## 7. Suite results (final sources, host, nice 19)

- `bash scripts/test/host_kernel_tests.sh --dosvm`: `SUMMARY dosvm: groups=24
  failed=0`, `dosvm host tests: PASS (184453300 checks, max record 237 bytes)`.
  The baseline on `3392d6781` was also 24/0, with 184,418,662 checks.
- `tests/host/dos/run_unified_file.sh`: groups=1 failed=0 (H57 17/0).
- `tests/host/dos/run_dos_memory.sh`: `DOSMEM PASS`.
- `tests/host/dos/run_dos_extenders.sh`:
  - The proof batch, DPMI4GW (DOS/4GW 1.97) and DOSMOUSE PASS.
  - The script's 1800 s cap then stops the 36 s ASan `war2-ems` replay, which
    needs about 45 minutes on this host. This is pre-existing: an 8 s slice
    took 1,352 s on the pre-fix sources and 1,331 s with the fix.
  - Without the cap, the game cases all pass: `war2-ems` (title screen
    640×480×256, banking, mouse callbacks), `war2-no-ems`, the two Duke
    Nukem 3D runs (FLDZ frontier) and `war2-cost`.
- Kernel CFLAGS (i686, freestanding, `-Werror`): `dosvm.c`, `dosvm_sb16.c`,
  `dosvm_opl.c` and `dpmi_dispatch.c` compile.
