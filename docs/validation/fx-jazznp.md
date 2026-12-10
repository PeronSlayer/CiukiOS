# fx-jazznp: Jazz Jackrabbit exits after Borland RTM's demand-load faults

Directive `docs/directives/fx-jazznp.md` (in git history). Research, host evidence and the
change, 2026-10-31. Host evidence only: no QEMU, no image. The
implementation report with the commands is `build/codex/fx-jazznp-report.md`.

## Outcome

The exit is **not reproduced** on the host, and no defect was found in the
DPMI host's demand-load path. Two things changed:

- The exception records no longer hide an exception of another vector once
  RTM's #NP faults spend the budget.
- A client's termination now leaves a record naming its exit code and its
  last exception.

The next failing Jazz calibration will therefore name what ended the
program. A host test drives RTM's protocol through every IRQ boundary and
passes, both before and after the change.

## Evidence

Calibrations `a99e03ba`, `78cd2fa9` and `17d4edfd` on Beta image `ee36794b`
(`CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/`). Each logs eight
`[dpmi] exception n=0b` records, then a ninth at `00B7:362A`
(`les bx,[bp-0Ah]`, error `026C`), then `dosbox: program returned ...
early=0` (reason 0, a normal DOS exit).

Three details matter:

- **The ninth record proves little.** The exception record allowed eight
  lines, then one per second. In the host replay the `026C` fault is the
  eleventh #NP, and the first one more than a second after the eighth on a
  slow VM. Whatever ended the program within about a second after it left
  no line.
- **No other record.** Neither run has `[dpmi] fail`, `dos_refused`,
  `ifs-fail` or `exit_in_irq` after the faults.
- **The last interval is mostly single steps.** It shows
  `perf_cost cause=db exits=23772 us=992962`. Under QEMU this is the return
  tracker's TF selection. The host replay under the TCG model has the same
  ratio: about 30,000 tracker steps per second.

### The installed files were intact

Both overlays were converted read-only with `qemu-img convert -U`. The
desktop DOS Box C: was then rebuilt from `UNIFIED.IMG` (`a4e3a592…`) and
its journal (`G0K2…COW`: 6,910 records, 160 commits, all digests valid).

`C:\GAME\JAZZ` matches the shareware archive (`ed025415…`) file for file.
`MDRV004D.MUS` is the only difference, and SETUP rewrites it.
`JAZZ.EXE`, `RTM.000` and `DPMI.000` are byte-identical. The runner's image
hash before and after both runs is `ee36794b…`. The scratch copies were
deleted.

## Sources

- **DPMI 0.9** (DPMI Committee,
  [specification](https://www.phatcode.net/res/262/files/dpmi09.html)):
  - **Section 3.1.2.** The host provides one locked stack and switches to
    it for hardware interrupts, INT 1Ch/23h/24h, exceptions and real-mode
    callbacks. Nested interrupts or calls do not cause another switch.
  - **Function 0203h.** The handler is called on a locked stack with
    interrupts disabled. Its frame holds the return address, the error
    code, (E)IP, CS, flags, (E)SP and SS. The handler returns with a far
    return. It may modify CS:(E)IP, the flags and SS:(E)SP; it must not
    modify the return address. The original SS:(E)SP, CS:(E)IP and flags,
    including IF, are restored.
- **HDPMI** (HX 3.24, Japheth),
  [`HDPMI.ASM` `lpms_call_exc`](https://github.com/Baron-von-Riedesel/HX/blob/master/Src/HDPMI/HDPMI.ASM):
  the exception frame goes at the top of the LPMS when it is free. When it
  is in use (`bLPMSused`), the frame goes on the client's current stack,
  directly below its SP, with no gap. This host's `handler_frame` does the
  same (f3-23).
- **Intel SDM** Vol. 3A 6.15:
  - #NP is a restartable fault with the selector in the error code.
  - Vol. 2 LES and MOV sreg raise #NP for a not-present data descriptor.
- **Borland Pascal 7 run-time error numbers**, as `Halt` passes them to
  INT 21h/4Ch: 200 division by zero, 202 stack overflow, 203 heap
  overflow, 204 invalid pointer, 207 invalid floating-point operation,
  215 arithmetic overflow, 216 general protection fault.
- **Borland RTM.EXE.** Its behaviour comes from the host replay below. Its
  fatal exits are `mov ax,4CFFh; int 21h` (exit code FFh).

## Borland RTM's demand-load protocol (host replay)

The replay ran a scratch copy of the archive on
`tests/host/dosvm_guest.c` (production monitor, libx86emu). It used both
the FreeDOS 1.3 guest and the kernel=unified guest, ran SETUP (SB16
A220 I7 D1 H5) and then `JAZZ.EXE`, with exception records unthrottled in
a scratch build only. Only addresses are quoted here, no bytes.

### Selectors and memory

- **Not-present selectors.** RTM marks its segments not present with
  INT 31h 000Ch and tags the base with `5454xxxxh`. It does this both for
  NE segments loaded from the file and for blocks it allocates lazily. The
  `026C` fault is a 0C04h-byte table allocated at `00B7:3618` and first
  touched at `362A`.
- **Memory.** RTM allocates `017AB000h` bytes, all the window's DPMI
  memory, so it never discards or moves segments during start-up.

### #NP handler at 00B7:9576

The handler runs on the host's locked stack at depth 0, with interrupts
disabled. It works as follows:

1. It checks the base tag with INT 31h 0006h. Any other selector is chained
   to the previous handler.
2. It stores the fault (error, IP, CS, flags, SP, SS) in its own globals.
3. It subtracts 6 from the frame's SP and writes an IRET frame (IP, CS,
   flags of the fault) at the faulting SS:SP-6.
4. It clears TF in the frame's flags, points the frame's CS:IP at
   `00B7:951B` and returns with RETF.

### Loader at 00B7:951B

The loader runs at depth 0 on the client's own stack, with the fault's IF.
It works as follows:

1. It pushes the globals within ten instructions.
2. It pins the faulting context's CS, SS, DS and ES against discard.
3. It loads or allocates the segment and makes it present with 000Ch.
4. It IRETs to the faulting instruction.

### Start-up order

- **Ordinary path.** All 110 start-up faults run this path at depth 0. The
  first eight match the calibrations exactly, and the eleventh is `026C`
  at `362A`.
- **Interrupt handlers.** Through its INT 21h/25h hook, JAZZ installs
  PM IRQ 1 and IRQ 0 handlers at `01D7:3A68` and `01D7:3D0E`, about
  160 simulated ms after the `026C` fault in the replay's default timing. The IRQ 0 handler far-calls
  `0227:3882` and chains to the host's default handler. `0227` is loaded at
  JAZZ's entry, before the handler is installed.

### Timing variations tried

None of these reproduced the exit; every run reached mode 13h.

- **Slice jitter.** Instructions per simulated millisecond ±50 %, seeded:
  16 runs on FreeDOS under the TCG model, 16 on unified at 4000
  instructions per ms and 16 at 1000.
- **QEMU-like costs.** Each trap cost 40 µs and each INT FEh file call
  1.1 ms (12 runs). A second set used 5 ms per file call (12 runs). A third
  added random 0-150 ms stalls on one call in twelve (12 runs), modelling
  `vfs_hold` up to 161 ms.
- **Tracker selection.** Both breakpoint and TF trackers were run.
- **x87.** A run with an x87 present showed that JAZZ executes no x87
  arithmetic during start-up.
- **Overload limit.** At 150 µs per trap, the VMs stop *after* mode 13h
  when IRQ nesting reaches depth 32. The guest can no longer keep up with
  its own timer. This is a different failure, outside the start-up path.

### Forced virtual IF

The f3-15 forced virtual-IF restore happened once per run. It occurred in
RTM's NE header read (`00B7:0549`, after a seek). Virtual IF was clear
there, and no protected-mode CLI preceded it in the replay. No run produced
a nested exception (`depth` > 0).

## Host test (fx-jazznp)

`tests/host/dosvm_jazznp_test.inc`, `CIUKI_VM_JAZZNP=1 build/host/dosvm_test`,
also in the default sequence.

### Part 1: RTM's protocol at every boundary

A 16-bit client follows RTM's protocol for three not-present selectors.
libx86emu runs the client and the production monitor takes every exit.

IRQ 0 is raised at every instruction boundary, one VM per boundary,
optionally followed 2 ms later by the forced restore. The variants are:

- protected-mode or real-mode (reflected) IRQ 0 handler;
- a loader that calls DOS (INT 21h through the translation and a
  real-mode reflection);
- a loader that first faults on a fourth not-present selector (a nested
  demand load, redirected to a second loader instance);
- the fault inside a PUSHF/CLI ... POPF region (an armed image);
- TF and breakpoint trackers.

That makes 64 variants and 15,552 runs.

Every run must:

- reach its HLT with each segment written once and present;
- leave no record behind, with virtual IF on;
- deliver IRQ 0 once;
- never reach the client's #DB handler.

All runs pass before and after the change. The race is not reproducible
here.

#### The excluded case: #NP inside an IRQ handler

A #NP inside a protected-mode IRQ handler is excluded. The handler runs on
the locked stack, and the nested exception frame goes directly below its SP
(DPMI 0.9 3.1.2, as in HDPMI). RTM's restart frame at SS:SP-6 then
overwrites the frame's flags, SP and SS. A first version of the probe
showed this in every boundary of that variant. HDPMI's placement would
fail the same way.

JAZZ's own handlers never take that fault in the replay.

### Part 2: records

A client takes nine #NP faults within one tick, then a #GP that it also
handles, then exits with INT 21h/4CD8h from protected mode.

- **Before the change (HEAD kernel):** the #GP record is suppressed and
  there is no exit record. The test fails:
  `#GP record missing, exit record missing`.
- **After:** the #GP record is written with `suppressed=1`, and
  `[dpmi] exit ... code=d8 exceptions=10 suppressed=0 last=0d ...` follows.

## Change

### `src/kernel/vm/dpmi_dispatch.c` `exception_record`

- **Budget.** The budget is unchanged (eight lines, then one per second),
  except that the first record of each vector is always written. At most
  32 extra lines are written per VM.
- **Suppressed count.** A new field, `suppressed=N`, counts the records
  left out since the previous one.
- **Last exception.** The last exception (vector, error, CS:EIP, SS:ESP,
  depth, tick) is kept in `struct dpmi` (`exc_last`).

### `src/kernel/vm/dpmi.c` `dpmi_exit_record`

The new function writes one line per client termination:

```
[dpmi] exit vm= client= mode=pm|v86 int= ax= code= exceptions= suppressed= last= error= cs= eip= ss= esp= depth= age_ms=
```

Two paths call it:

- `dpmi_terminate_int`: INT 20h/27h and INT 21h 00h/4Ch from protected
  mode;
- `dpmi_v86_return`: the client's own PSP ending in real mode.

Residency (31h) keeps its `[dpmi] resident` record.

`code` is AL for INT 21h/4Ch. `last=ff` means no exception.

### Harnesses

The `dosvm_test` and `dosvm_guest` harnesses capture and print
`[dpmi] exit vm=`.

## For the lead

- **Rerun the Jazz calibration.** If it fails again, these records name
  the cause:
  - `[dpmi] exit ... code=`: for example D8h (216, a GP fault caught by
    the Pascal run-time), CAh (202, stack overflow) or FFh (an RTM fatal
    error);
  - `last=`, with its CS:EIP and depth;
  - any first record of a vector other than 0Bh.
- **The window closes on exit.** The DOS Box closes for an exit it does not
  consider early (`early=0`), so a message the program printed is lost.
  Keeping the window after a non-zero exit code is a UI decision outside
  this directive.
- **Host memory.** The calibration record lists Jazz run `17d4edfd` among
  the runs rerun after page-cache eviction. This workstation's read
  instability (unchanged files hashed differently under load) is a
  separate, open explanation. The installed files of the two surviving
  failed runs are intact. The new records will show whether a third
  failure looks like a program error or a corrupted read.
