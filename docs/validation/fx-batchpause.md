# fx-batchpause: a launched batch keeps its DOS Box until it has ended

Directive: `docs/directives/fx-batchpause.md`. Work of 2026-11-27 in
`wt/batchpause` (base fb672e245, with fx-pmwvesa). Host tests only; no QEMU,
image build or hardware run was made for this record. The QEMU runs still
owed are listed at the end.

## Sources

- Windows 98 Resource Kit (owner's copy, `build/rskt`):
  - chapter 25, `wrkc25_3.htm`, Programs tab: "If you want the VM window in
    which the batch file is running to close after the batch file has
    finished, select the Close on exit check box."
  - chapter 4, `wrkc04_2.htm`: "Make sure to select the check box Close on
    exit, so the batch program window will close after it runs."
  - chapter 18, `wrkc18_2.htm`, login scripts: "An MS-DOS Prompt window
    appears while the command is running and then closes automatically when
    the command is complete."
  The window belongs to the command it was opened for and closes when that
  command is complete. No passage ends a window at a key wait of the command.
- Ralf Brown's Interrupt List, release 61, INT 2Fh AX=168Fh, the Windows 95
  close-awareness calls (https://fd.lod.bz/rbil/interrup/windows/2f168fdh00.html
  to `2f168fdh03.html`, read 2026-11-27; the ctyme.com pages refused the
  connection): DH=00h "enable or disable the system menu Close command for an
  application"; DH=01h "determine whether the user has requested that the
  application be closed", AX "168Fh Close command not selected -- application
  should continue"; DH=02h acknowledges, DH=03h cancels. A program tells
  Windows whether its window may be closed without a warning; nothing in it
  tells Windows that a command has ended.
- RBIL 61, INT 28h (https://fd.lod.bz/rbil/interrup/dos_kernel/28.html, as in
  `fx-pmwvesa.md`): "This interrupt is invoked each time one of the DOS
  character input functions loops while waiting for input."
- FreeCOM 0.85a, the pinned sources
  (`third_party/freedos/unified/freecom-0.85a-sources.zip`):
  - `lib/cgetch.c`: `mygetch` is INT 21h AX=0700h; `cgetchar` is the only key
    read of the shell.
  - `cmd/pause.c` `cmd_pause`: the text, then `cgetchar()`.
  - `lib/cmdinput.c` `readcommandEnhanced` (the prompt, `config.h`
    `FEATURE_ENHANCED_INPUT`): its keys through the same `cgetchar()`.
  - `shell/command.c` `process_input`: `readbatchline()` returns no line when
    no batch is active, then "Go Interactive": `interactive_command = 1`,
    `readcommand(ip = readline, MAX_INTERNAL_COMMAND_SIZE)`. The test before
    it is `fdattr(0)` (`lib/fdattr.c`: INT 21h AX=4400h, BX=0).
  - `lib/cmdinput.c` line 233 and `lib/filecomp.c` `complete_filename`: Tab at
    the prompt runs FindFirst (`sfnfindfirst`/`lfnfindfirst`).
  - `shell/batch.c`: `bc`, the stack of batch contexts; `batch()` starts a
    batch file (a new context, or the current one reused when a batch
    transfers to another); `exit_batch()` removes the top context; FOR uses
    contexts with `forvar` and no file name (`cmd/for.c`); CALL pushes a
    context before it runs its line (`cmd/call.c`).
  - `lib/mux_ae.c` `runExtension`: INT 2Fh AX=AE00h for every command, with
    the command's name and line; nothing at the prompt or at the end of a
    batch.
  - `shell/ver.c`: `static const char shelldate[] = __DATE__ " " __TIME__;`.
  - `build.sh`, `mkfiles/watcom.mak` (`!ifdef __LINUX__`), `docs/compile.txt`:
    the Open Watcom cross build on Linux, XMS swap by default.
- The pinned release binaries (`third_party/freedos/1.3/freecom.zip`,
  `BIN/COMMAND.COM` 85,480 bytes, SHA-256 93ed257d...; `XSWAP/CMD-IT.COM`
  88,577 bytes): their runtime banner reads "Open Watcom C/C++16 Run-Time
  system. Copyright (c) Open Watcom Contributors 2002-2021.", version string
  "0.85a - WATCOMC - XMS_Swap", date "Jul 10 2021 19:28:06".
- `scripts/unified_dos.py` at fb672e245: `fork_guest_files` installed
  `ref.reference_files()`'s `/COMMAND.COM` and `italian_shell(ref)`, both
  release members; `docs/directives/README.md`: f3-58 (the source-built
  shell) "written 2026-10-21 by f3-54; launch after the 1.0 Alpha image".
- Open Watcom 1.9, the pinned tools (`config/openwatcom.json`): `binl/wcc`,
  `wcl`, `wlink`, `wlib`, `wmake`, `h/`, `lib286/dos/clibs.lib`.

## What was wrong

fx-pmwvesa made "the shell is blocked for input" the wait DOS announces with
INT 28h. That removed the close between two programs of a batch. Three cases
of the same class were left, all because the prompt and a key wait inside
the command are one DOS call:

| Case | Before | Windows 98 |
| --- | --- | --- |
| PAUSE (or a (Y/N) question) after a program of a batch | PROGRAM_RETURNED and SHELL_READY: a "close on exit" window closes, the rest of the batch never runs; the audio devices retire | the window stays until the batch has ended |
| PAUSE before the batch's first program | LAUNCH_FAILED at that wait: the DOS Box shows "Program did not start" | the window shows the batch |
| A batch that runs no program | LAUNCH_FAILED at the prompt | the window closes when the batch has ended |

A key wait of a program (CHOICE, a game's "press a key") was already right:
its EXEC record is outstanding. It is tested here because the directive asks
and because the same rule now decides it.

The replay below shows the first two with the release shell: at the PAUSE
before the first program `launch_failed=1`, and at the PAUSE after it
`returned=1 ready=1` with a close-gate record 211 ms after the program's
return.

## There was no FreeCOM fork

The directive asks for the change in "our FreeCOM fork". The contract chose a
source-built FreeCOM 0.85a (f3-54, "Features and shell decision"), but f3-58
never ran and the fork guest shipped the release binaries. This lane
therefore builds the shell from the pinned sources for the first time, with
this one patch.

Two ways to stay on the release binary were examined and not taken:

- The monitor could read the shell's state from its calls: FreeCOM asks DOS
  for the device information of handle 0 before the interactive read. That
  is a property of this one binary's code, it is not the only place a shell
  may make that call, and nothing marks the prompt's end: Tab completion's
  FindFirst during the prompt and DEL's FindFirst after it are the same
  call. It is the kind of inference fx-pmwvesa replaced.
- `COMMAND /C <batch>` as the armed program is Windows 98's own structure;
  the directive excludes it (a second shell's resident part in every
  batch-launched title).

## The announcement

`third_party/freedos/unified/ciuki/patches/0003-freecom-shell-state.patch`
(149 lines, four files; pinned with its postimages in `ciuki/shell.json`):

- `shell/batch.c` `ciukiShellState(state)`: INT 2Fh AX=C149h BX=4853h
  CX=0002h, DH=state, DL=number of batch contexts that have a file name
  (255 at most). The same private family as the CIUKISH startup query
  (CX=0001h, `src/com/dossh.asm`).
- State 1 before the interactive `readcommand`, state 0 after it
  (`shell/command.c` `process_input`). ECHO OFF does not suppress it: the
  call is outside `readcommand`.
- State 2 at the end of `batch()` and in `exit_batch()` when the removed
  context was a batch file. A CALLed batch gives DL=2, its end DL=1, the end
  of the outer batch DL=0; a batch that transfers to another announces the
  same depth again; a FOR loop announces nothing.
- `shell/ver.c`: `- CiukiDOS 1` in the version string, the fixed date `Nov 27
  2026 00:00:00`.

Without the monitor (the bare-metal CiukiDOS mode, a Startup Disk) the call
goes down the guest's INT 2Fh chain and returns unchanged: H57's `temporary`
boot runs CIUKISH, this shell and FDAUTO.BAT on the CPU harness, where nobody
answers CX=2, and passes.

## The monitor's rule

`src/kernel/vm/dosvm.c`:

- `interrupt_dispatch`: the call is answered in front of the guest's chain,
  AX=0, no memory access. `dosvm_shell_state` keeps it only from the session
  shell (no EXEC record, no DPMI client): a COMMAND.COM running as a child
  describes itself, and its parent's EXEC record already says "program
  running". An EXEC from the session shell ends an announced prompt by
  itself.
- `dosvm_shell_idle` (and so SHELL_READY, the close without the "still
  running" request, the typist, the pipe and waited-program outcomes): for a
  shell that has announced, the wait in progress must be the announced
  prompt. A shell that never announces keeps fx-pmwvesa's rule unchanged.
- `idle_wait_since`: the audio devices retire at that prompt, not at a PAUSE
  between two programs.
- `launch_input_wait` (INT 28h and the blocking BIOS read, the old
  "returned to input without a first frame" test): for an announcing shell
  a wait that is not the prompt is the launched command asking for a key;
  VIDEO_READY is set so that the DOS Box shows the screen. One record:
  `[dosvm] launch vm=.. shown=input-wait exec=.. batch=..`.
- `dosvm_shell_state` at the prompt after an armed command line that made
  no EXEC: a batch file (or a command of the shell that was shown at its key
  wait) has ended, PROGRAM_RETURNED with no exit code; anything else is the
  failed launch. A command line that made an EXEC is left to its record: the
  announcement comes before the prompt's text, which is what makes a program
  that drew nothing "ready" (`dosvm_launch_video`); the DOS Box's pipe mode
  reads LAUNCH_FAILED first (`apps/dosbox/pipe.h`).
- One record per VM: `[dosvm] shell vm=.. generation=.. aware=1 state=..
  batch=..` at the first announcement (FDAUTO.BAT's start).

No ABI, syscall, message or STATUS flag changes. `apps/dosbox` is unchanged:
it ends a command on the same two flags.

## The shell build

`scripts/unified_shell.py`: the pinned archive, patch 0003 applied with exact
context (`unified_fork.apply_patch`), upstream's `build.sh wc <language>` in a
fresh extraction per language, with the environment of the kernel fork's
build (pinned Open Watcom 1.9 tools, host gcc, NASM 3.02, `TZ=UTC`).

| | Release binary | This build |
| --- | --- | --- |
| English | 85,480 bytes, 93ed257d... | 85,678 bytes, ccaae783... |
| Italian | 88,577 bytes, 940caa2c... | 88,775 bytes, f74a6872... |
| Compiler runtime | "Open Watcom Contributors 2002-2021" (2.0) | Open Watcom 1.9 `clibs.lib`, 95 modules |
| Version string | `0.85a - WATCOMC - XMS_Swap` | `0.85a - WATCOMC - XMS_Swap - CiukiDOS 1` |
| Date | `Jul 10 2021 19:28:06` | `Nov 27 2026 00:00:00` (constant) |
| Resident part in a session | 0091h paragraphs (2,320 bytes) | 0091h paragraphs (2,320 bytes) |

The unpatched sources built the same way give 85,552 bytes: the 72 bytes over
the release binary are the compiler and runtime, the other 126 the patch.
Each language was built twice, in two roots with input times 2000-01-01 and
2021-01-01; the four shells are byte-identical in pairs (H57, `H57 shell
fork:` lines). The link map names FreeCOM's four libraries and `clibs.lib`
only (`link_audit`); Wlink warns W1008 for `math87s.lib` and `emu87.lib`,
named by the compiler's default-library records and not in the pinned tool
set, and resolves every symbol without them. One build of both languages
takes 5 s.

H57 records the two builds in `build/unified-dos/fork-qualified.json`
(`shell_first`, `shell_second`); `fork_guest_files`, the Startup Disk payloads
and the read-back take both shells only from that record, and the identity
(`/D48/UNI.JSN`) carries the manifest, patch and release-binary hashes. A
record published before this change is refused with the command to run.

## Host evidence

`tests/host/dos/batchpause.py` (BPAUSE): the installed guest, this shell, the
production VM code with libx86emu, a focused window, each batch as one armed
launch. `H61 BWAIT` is read while the VM sleeps in the wait; `gates` counts
the moments PROGRAM_RETURNED and SHELL_READY held together.

| Case | Waits (batch depth, EXEC records, returned, ready) | Close gate |
| --- | --- | --- |
| pause: `PAUSE / BPPROG / PAUSE / BPPROG` | 1,0,0,0 (shown, not failed); 1,0,1,0; prompt 0,0,1,1 | 1, at the prompt (INT 28h) |
| choice: `BPPROG / CHOICE / IF ERRORLEVEL` | 1,1,0,0; prompt | 1, at the prompt |
| call: `BPPROG / CALL BPSUB (PAUSE, BPPROG) / PAUSE` | 2,0,1,0; 1,0,1,0; prompt | 1, at the prompt |
| keywait: `BPPROG / BPKEY` (INT 16h AH=00h) | 1,1,0,0; prompt | 1, at the prompt |
| noprog: `ECHO / PAUSE / ECHO` | 1,0,0,0 (shown, not failed); prompt, returned with no EXEC | 1, at the prompt |
| silent: `BPPROG.COM >NUL` | prompt, returned, not failed | 1 |
| unknown: `BPNONE` | prompt, LAUNCH_FAILED, nothing returned | 0 |
| pause, Italian build as the session shell | as "pause" | 1, at the prompt |
| pause, release shell (control) | 0,0,0,1 with `launch_failed=1`; 0,0,1,1; prompt | 2: the first at the PAUSE after the first program |
| silent, release shell (control) | prompt, returned, not failed | 1 |

`CHOICE.COM`, `BPPROG.COM` and `BPKEY.COM` are test programs
(`tests/host/dos/batchpause/`): no DOS CHOICE binary is among the pinned
inputs. `CHOICE.COM` reads its key with INT 21h AH=08h and ends with
ERRORLEVEL 1 or 2.

`tests/host/dosvm_batchpause_test.inc` (in `--dosvm-doswinlag` and the
default DOS VM sequence): the same order through the production trap,
interrupt service and idle waits with STATUS read by `status_flags`, plus
the hints inside a PAUSE, a child shell's announcements, an EXEC without the
"busy" announcement, an unknown state, a command of the shell that asks for
a key, and the silent shell.

`tests/host/dos/test_unified_shell.py`: pins, strict patch application, the
call's registers and its three call sites, the monitor's constants, the
ledger, the source bundle, the qualification's refusals, notices and
read-back.

Commands, exit codes and the other suites: `build/codex/batchpause-report.md`.

## Decisions

1. The shell binary of every DOS session changes from the upstream release
   build to this source build. The source is the same archive plus 149 patch
   lines; the compiler runtime is Open Watcom 1.9's instead of 2.0's. The
   host suites that boot the installed guest pass on it; no QEMU or hardware
   run has. Going back to the release binaries is confined to
   `fork_guest_files` and the checks on it; the monitor then applies
   fx-pmwvesa's rule by itself, as the control run shows.
2. Conventional memory is unchanged (DOSMEM, `run_dos_memory.sh`, against
   the same suite's log of fx-pmwvesa with the release shell): the shell's
   resident part is 0091h paragraphs (2,320 bytes) at 10D1h with its 0040h
   environment, the largest free block 8E0Fh paragraphs, a program at the
   prompt gets about 0x8E8E paragraphs (583,904 bytes), Wolfenstein 3-D
   1.4's own check keeps a margin of 56,592 bytes. Every figure and block
   address is the same in both logs.
3. The Open Watcom C library is linked into a GPL shell, as upstream's own
   release binary links a later Open Watcom runtime. `CIUKIDOS.TXT` and the
   source bundle's README say so. The contract asked for this link result to
   be reported (`unified-dos-contract.md`, Toolchain decision).
4. An armed command line that is a command of the shell itself (DIR, CD) is
   still reported as a failed launch at the prompt, as before, unless it
   asked for a key. Not changed: no case needs it.
5. VER shows `- CiukiDOS 1` and the fixed date. f3-58's identity work
   (banner, product name) is not done here.
6. `UNIFIED.IMG` changes (`COMMAND.COM` and `IT\COMMAND.COM`), so its SHA-256
   changes: the first update package that carries it falls under the
   base-change rule for the users' DOS journals (retained bases,
   fx-dosrebase).

## Owed QEMU runs

The canonical build needs a current qualification first:
`nice -n 19 bash tests/host/dos/run_unified_file.sh` in the integration
tree (it builds the shell fork and republishes `fork-qualified.json`).

1. `acc-dos-extenders` (suite `acc-t23`, profile `qemu-t23`): unchanged
   expectations; one new line early in the session,
   `[dosvm] shell vm=1 generation=... aware=1 state=2 batch=1`, proves the
   image runs the announcing shell. `dosbox: program returned ... early=0`
   comes once, after `fixture=PMWPROOF result=pass`.
2. The other 30 `acc-dos-*`/`acc-ipx-*` cases of `acc-t23` and the three of
   `dos-vesa`: every DOS session now starts this shell; their `returned` and
   `cleanup` steps read the same two flags.
3. One case not in the suite today, by hand or as a new step: a "close on
   exit" DOS Box on a batch `ECHO x / PAUSE / <program> / PAUSE`. Expected:
   the window shows the first PAUSE (`[dosvm] launch ... shown=input-wait
   exec=0 batch=1`), no `dosbox: program returned` before the second key,
   then one, and `lifecycle stage=cleanup ... result=0 data_loss=0
   retained=0`.
4. An Italian session (`CIUKI_DOSVM_BOOT_ITALIAN`): the same `aware=1` line
   and an Italian prompt; the Italian build is booted on the host only as
   `C:\COMMAND.COM`.
5. The boot smoke before a hardware image, as usual; on the T23 one
   batch-launched title with sound (the audio devices retire at the prompt).

## Round 2 — lead decisions applied (2026-11-27)

This section supersedes the Round 1 open decisions and version-string rows
above. The lead accepted the source-built FreeCOM port and Open Watcom
runtime, retains the CIUKIDOS.TXT notice, and will package the changed
UNIFIED.IMG with `--retain-dos-base`. The i915-probe scrub entry belongs to
lead integration.

VER now keeps upstream's `0.85a - WATCOMC - XMS_Swap` string without a
CiukiOS suffix. The build date retains upstream's `Mon dd yyyy hh:mm:ss`
format and the deterministic `Nov 27 2026 00:00:00` value. The upstream
0.85a `shell/ver.c` in the pinned archive supplies the compiler and swap
tags; [upstream FreeCOM ver.c](https://github.com/FDOS/freecom/blob/master/shell/ver.c)
was also consulted. This is a build of the same upstream version with the
listed state-announcement patch, not a new branded version. Patch 0003,
its postimage and manifest hashes, and both licence-ledger rows are refreshed.
The [Open Watcom 1.9 documentation](https://open-watcom.github.io/open-watcom-1.9/c_readme.html)
remains the toolchain reference. The attempted web fetch of the historical
release ZIP/tag was unavailable; version-specific evidence is the local
hash-pinned archive, not current upstream master.

The owner's read-only Resource Kit `wrkc25_3.htm`, Programs/Batch file,
was re-read: the Close on exit setting closes the VM after the batch has
finished. [RBIL INT 28h](https://fd.lod.bz/rbil/interrup/dos_kernel/28.html)
confirms that a DOS character-input wait alone cannot establish completion.
[RBIL close awareness](https://fd.lod.bz/rbil/interrup/windows/2f168fdh00.html)
controls permission to close, not command completion. The production rule
from Round 1 therefore remains unchanged.

`tests/suites/fx-batchpause.json` is an isolated candidate, absent from
acc-t23. `scripts/test/dos_batchpause.py` stages its authored batch,
BPSTEP.COM and Trial shortcut into the run's writable overlay only. The
batch returns from a program, executes PAUSE, then ends with BPSTEP.COM's
CHOICE-style DOS function 08h wait. The runner waits five seconds at each
boundary, sends an invalid X at the final wait, waits again, then sends Y.
Three existing-port proof records (BPAUSE, BPCHOICE, BPANSWER) identify the
boundaries using the existing bounded whitelist in `dosvm_record_byte`;
there is no new trap or status flag. Assertions forbid DOS Box return and
cleanup before the final key, and require exactly one answer, return and
clean cleanup. The real CHOICE utility is not claimed: the fixture accepts
Y/N and exercises its own outstanding EXEC record.

`tests/host/test_batchpause_acceptance.py` checks staging and the acceptance
oracle, including early-close/duplicate-return/missing-answer failures.
The existing BPAUSE production-VM replay also runs this fixture with the
PAUSE key, invalid X and valid Y when a current shell qualification exists.
Round 2 commands, sandbox limitations and exact lead reruns are recorded in
`build/codex/batchpause-report.md`. No Round 2 QEMU or hardware result is
claimed. The lead must run the separate candidate before promoting it.

## First QEMU run of the candidate suite (2026-12-25)

Run `f1feef01` on the 1.0.0-beta.1 candidate (abd665a65, image `c049471d…`):
every step passed (BPAUSE, BPCHOICE, the invalid key, BPANSWER after `y`,
one return, one cleanup, the desktop), but `no-early-answer` failed. Its
window ran `to` `choice-key`, and a step's window holds the lines received
until the step finished (`scripts/test/acceptance.py` `_next`): BPANSWER,
the answer to `y`, came at line 999, inside the `choice-key` step (lines
971–1001). The host test modelled that step as ending before the answer.

Decision: the three `no-early-*` assertions end at `invalid-key`, the step
before the `y` key (the `x` press and its 5 s wait), which is the period the
assertions are about. The host model now places the answer inside
`choice-key`, and fails with the old window. The recorded run re-evaluated
with the new definition passes all six assertions (old definition: the same
single failure).
