# fx-pmwvesa: the DOS Box closed a batch between two of its programs

Directive: `docs/directives/fx-pmwvesa.md`. Work of 2026-11-26/27 in
`wt/pmwvesa` (base 5b0846b6f). Host tests only; no QEMU, image build or
hardware run was made for this record. The QEMU runs still owed are listed at
the end.

## Sources

- Windows 98 Resource Kit (owner's copy, `build/rskt`):
  - chapter 25, `wrkc25_3.htm`, Programs tab: "If you want the VM window in
    which the batch file is running to close after the batch file has
    finished, select the Close on exit check box."
  - chapter 4, `wrkc04_2.htm`: "Make sure to select the check box Close on
    exit, so the batch program window will close after it runs."
  - chapter 27, `wrkc27_3.htm`: "If you find an MS-DOS-based program slowing
    down or stopping when it is in the background ... Drag the Idle
    Sensitivity slider toward Low." Idle detection is a scheduling setting; it
    does not say that a program has ended.
- Ralf Brown's Interrupt List, release 61, INT 28h "DOS 2+ - DOS IDLE
  INTERRUPT" (https://fd.lod.bz/rbil/interrup/dos_kernel/28.html, read
  2026-11-27; the ctyme.com entry page refused the connection): "This
  interrupt is invoked each time one of the DOS character input functions
  loops while waiting for input."; "The INT 28h handler may invoke any INT 21h
  function except functions 00h through 0Ch."; "the default handler is an IRET
  instruction".
- FreeDOS kernel 2043, the pinned source of the unified guest
  (`third_party/freedos/unified/kernel-2043-sources.zip`):
  - `kernel/kernel.asm`: `_break_ena db 1 ; 17 - Break Flag (default TRUE)`.
  - `kernel/inthndlr.c`, at the entry of every INT 21h call:
    `if (break_ena || (lr.AH >= 1 && lr.AH <= 5) || (lr.AH >= 8 && lr.AH <= 0x0b)) check_handle_break(&syscon);`
  - `kernel/break.c` `check_handle_break`: `c = (unsigned char)ndread(&syscon);`
    and `kernel/chario.c` `ndread`: the CON driver's `C_NDREAD`.
  - `kernel/console.asm` `CommonNdRdExit`: "Calls int 16 (get status)", AH 01h
    or 11h.
  - `kernel/chario.c` `read_char_sft_dev`, the loop of a character read with
    no key ready: `if (user_r->AH < 0xd) DosIdle_int();`, and
    `kernel/dosidle.asm` `Do_DosI`: `int 28h`.
- FreeCOM 0.85a, the pinned shell
  (`third_party/freedos/unified/freecom-0.85a-sources.zip`):
  - `lib/cgetch.c`: `mygetch` is INT 21h with AX 0700h; `cgetchar` reads the
    prompt's keys with it (`lib/cmdinput.c`).
  - `lib/cbreak.c` `chkCBreak` and `shell/batch.c`: between two lines of a
    batch FreeCOM tests its own `ctrlBreak` flag and reads no key.
- Acceptance evidence: run `a6d9e315` of `acc-dos-extenders`, image 97a4e40b
  (build 785bdf3ce), copied by the lead to `build/codex/evidence/`. Earlier
  runs with the same end: `0bf55613` (`docs/validation/fx-accreg.md`) and
  `afc7abca` (`docs/validation/fx-vbefull.md`).

## What run a6d9e315 shows

Line numbers are those of the run's `serial.log`.

| Line | Record | Meaning |
| --- | --- | --- |
| 814-818 | `ifs-fail fn=7160 ... name=GWPROOF.EXE` | FreeCOM looks for the first program of the batch |
| 880, 893 | `fullscreen_request ... mode=3`, `fullscreen=1 ... mode=3` | GWPROOF's 4F02h(101h) from the window takes the screen (its 4F00h and 4F01h did not: fx-accfail) |
| 904 | `fullscreen_mode ... mode=257 result=0` | step gw-vesa |
| 1250, 1260 | `fullscreen_mode ... mode=3 result=0`, `fullscreen=0 ... cause=request` | GWPROOF's mode 3 after its 20 s hold, back in the window |
| 1263 | `[dosproof] ... fixture=GWPROOF result=pass` | step gwproof |
| 1266 | `[dpmi] exit ... int=21 ax=4c00 code=00` | GWPROOF ends |
| 1271 | `[vm-audio] ... lifecycle=retire tick=75820` | the monitor took an idle wait for "the shell's input boundary" |
| 1273 | `[console] dosbox: program returned vm=1 generation=9857 early=0` | the DOS Box found its command finished |
| 1278, 1281 | `lifecycle stage=stop ... reason=0`, `stage=cleanup ... result=0 data_loss=0` | the window closed as an idle prompt |

PMWPROOF did nothing, because it was never loaded. The log has no line with
its name: no search for `PMWPROOF.EXE` like the five for `GWPROOF.EXE`, no
`[dpmi]` record of a second client, no INT 10h call by any route (real mode,
DPMI 0300h or the VBE protected-mode interface), no `[dosproof]` line.
FreeCOM had not read the batch's next line when the VM was stopped, seven
serial lines after GWPROOF's exit. The step `pmw-vesa` then waited 180 s for
a record that no program was left to produce. The VBE answers (fx-accfail,
fx-vbefull) are not involved.

The periodic records of the same run show the mechanism at work earlier,
where it was harmless. While the batch copied its files and DOS/4GW loaded,
with no program at an input wait, the VM took 27 to 31 `idle_16` waits per
record and no `idle_28` (lines 782, 844, 866); the record that covers the
typed command at the prompt has `idle_28=100 idle_16=20` (line 804); under
the DPMI client both are 0.

One record is not explained and is not the cause: line 1262,
`[desktop] keys pid=11 window=2 internal=0 key=other app=dosbox`, the first
key press the DOS Box window received, right after the return to the window,
and line 1272, one keyboard event queued in the VM. No host key was sent
then. The host replay below closes the batch in the same place without any
key.

## Cause

`/Programs/dosbox` ends an armed command when STATUS reports
`CIUKI_DOSVM_PROGRAM_RETURNED` and `CIUKI_DOSVM_SHELL_READY` together
(`apps/dosbox/dosbox.c`), and a "close on exit" window then closes. A batch
runs every line from one FreeCOM EXEC site, so PROGRAM_RETURNED is true after
each program of the batch (f3-61, fx-acc28). Whether the batch has finished
therefore rests on SHELL_READY alone: "shell blocked for input, guest key
queues empty".

The monitor reported the shell as blocked for input during any idle wait
whose reason was INT 28h or INT 16h (`dosvm.c` `idle_wait_since`, fx-accreg).
The INT 16h reason covers two different things: a blocking BIOS keyboard
read, and the count of empty INT 16h 01h/11h peeks reaching its threshold
(eight by default, `idle_poll_return`). The second is not an input wait.
With BREAK ON, the FreeDOS default, the kernel peeks the console at the entry
of every INT 21h call, so the DOS calls FreeCOM makes between two lines of a
batch (4Dh, open, seek, read and close of the batch file, the search for the
next program) each add one empty peek. Since fx-doswinlag (0c440d138,
2026-11-16) a focused text window with no program running counts those peeks
across host ticks, up to 55 ms apart; before, eight had to fall within one
millisecond. The eighth DOS call after GWPROOF's return slept the VM until
its next timer tick, the DOS Box read STATUS during that sleep, and closed
the window.

fx-accreg (0cc1c2307, 2026-11-25) had found the premature close and excluded
HLT and INT 2Fh/1680h waits from the rule; the wait that occurs is the peek
count, which it kept.

## The rule

The shell waits for keyboard input when DOS announces it with INT 28h, which
the kernel issues only while a character input function 01h-0Ch waits, or
when a program blocks in the BIOS keyboard read (INT 16h 00h/10h). FreeCOM's
prompt reads with INT 21h AX=0700h, so its prompt is announced. The announced
wait ends at the next INT 21h call above 0Ch (functions 01h-0Ch announce
their own wait again when they block; an INT 28h handler may only call the
others, after which the kernel's loop issues INT 28h again) and when an EXEC
record retires (a wait the child announced is not its parent's). HLT, INT
2Fh/1680h and the peek count are scheduling hints: they neither start nor
end the wait, so the prompt stays "ready" through its own peeks and through
a TSR's HLT inside INT 28h.

Windows 98 has no such question to answer: its VM runs the batch under its
own COMMAND.COM and the window closes when that program ends, "after the
batch file has finished". CiukiOS keeps one interactive shell per VM and
types the command, so it must tell the prompt from the middle of a batch;
DOS's own announcement is the signal that does.

## Changes

- `src/kernel/vm/dosvm.c`:
  - `idle_wait_since` takes the kind of INT 16h wait; `idle_wait_peeks` is
    the peek count (`DOSVM_IDLE_16` in the statistics as before). Only INT
    28h and the blocking BIOS read set `idle.input_wait`; no wait clears it.
  - `interrupt_dispatch` clears it at a V86 INT 21h call above 0Ch, before
    every fast answer; the EXEC record's retirement clears it.
  - `dosvm_program_returned` and `dosvm_shell_ready`: the two STATUS facts in
    one place, used by `dosvm_client.c` `status_flags` and by the host
    replay.
- Class audit, same boundary: the virtual audio devices retire "at the final
  shell input boundary" (fx-duke3daudio) through the same test, so they were
  reset between two lines of a batch as well (line 1271 of the run). They now
  retire at the announced input wait only, which is what fx-duke3daudio's own
  host test states for successive batch lines.
- Other readers of the same state, unchanged in code and now exact: the close
  of a window without the "still running" request (`release_binding`), the
  DOS Box's end-of-session answer (`dos_program_active`), the typist's wait
  before each autorun line, and the pipe and waited-program outcomes
  (`apps/dosbox/pipe.h`).
- Not changed: the count of peeks across host ticks itself. In a focused text
  window a batch sleeps up to one timer tick after every eight DOS calls
  (the 27 to 31 waits per record above). That is a cost, not a wrong answer;
  see "Decisions".

No ABI, syscall or message number changes; `CIUKI_DOSVM_SHELL_READY` keeps its
value and its documented meaning (`docs/design/execution-abi.md`, amended).

## Host evidence

- `tests/host/dosvm_pmwvesa_test.inc` (in the `--dosvm-doswinlag` group and
  the default DOS VM sequence): the order of the run through the production
  trap, interrupt service and idle waits, with STATUS read by the production
  `status_flags` while the VM sleeps. Prompt, armed launch, EXEC and return,
  eight DOS calls each followed by the kernel's peek in a focused text
  window, second EXEC and return, prompt. Then the rule: hints inside an
  announced wait, a queued key, character I/O calls, a DOS call above 0Ch,
  the blocking BIOS read, a child's own INT 28h.
- `tests/host/dos/dos_extenders.py` `proof_batch` (DOSX): the unified guest,
  the pinned FreeCOM and the acceptance fixtures on the production VM code
  with libx86emu, in a focused window (`GUEST_WINDOW=1`). The runner
  (`tests/host/dosvm_guest.c` `gate_observe`) reads the two STATUS facts at
  every simulated millisecond of every monitor wait and prints one `H61 GATE`
  record per EXEC return whose shell was then seen ready.

| | Before (HEAD's `dosvm.c` with the two predicates only) | After |
| --- | --- | --- |
| Unit test | `FAIL 118: !pmw_closes` (the gap after the first return) | PASS |
| Replay, close condition before PMWPROOF passed | 1: `H61 GATE n=1 tick=4388 returned_tick=4386 at=0070:018c op=cd16` (2 ms after GWPROOF's return, asleep behind the CON driver's INT 16h) | 0 |
| Replay, close condition in all | 2 | 1: `H61 GATE n=1 tick=5057 returned_tick=4996 at=05f0:1519 op=cd28` (the kernel's INT 28h at the prompt) |
| Replay, waits taken | `idle28=3 idle16=73` | `idle28=3 idle16=73` |

The waits are the same before and after: only what they are taken to mean
changed. The host replay omits `--hold` (20 s of clock polling per fixture
under the instruction emulator); the gap between the two programs does not
depend on it.

The runner's boot record (`H61 SHELL exec_pending=0 overflow=0 shell_idle=1`)
was taken when the prompt's text appeared, before FreeCOM read its first key,
and was 1 only through a peek sleep of FDAUTO.BAT. The runner now runs to the
shell's input wait before it prints the record.

Commands and exit codes: `build/codex/pmwvesa-report.md`.

## Decisions

1. Audio retirement follows the same corrected boundary (above). It is the
   same misreading of the same wait; if the lead wants it kept as it was, the
   one condition in `idle_wait_since` reverts independently.
2. A batch that waits for a key after a program (`PAUSE`, FreeCOM's "Terminate
   batch job" question) is a true input wait of the shell with a returned
   program, and a "close on exit" window still closes there. Windows 98 would
   wait for the key. Telling that wait from the prompt needs either the
   Windows 98 model (the DOS Box types `COMMAND /C <batch>`, so the armed EXEC
   is the batch's own interpreter; costs that interpreter's resident memory in
   every batch-launched title) or a shell that announces its prompt (RBIL INT
   2Fh/168Fh, the close-aware COMMAND.COM). Not in this directive.
3. The peek count across host ticks throttles batches and FDAUTO.BAT in a
   focused window. Restricting it to an announced input wait would remove the
   sleeps between batch lines; it changes fx-doswinlag's prompt behaviour and
   wants its own T23 measurement.

## Owed QEMU runs

1. `acc-dos-extenders` on an image with this change. Expected order:
   `fixture=GWPROOF result=pass`, a second `fullscreen... mode=257`,
   `fixture=PMWPROOF result=pass`, then `dosbox: program returned ... early=0`
   once, and `lifecycle stage=cleanup ... result=0 data_loss=0 retained=0`.
   If `program returned` still precedes a PMWPROOF line, the wait it slept in
   is in the `[dosvm] perf` record before it (`idle_28` against `idle_16`).
2. `acc-dos-shadowwarrior` and `acc-dos-quake` (batch-launched titles whose
   `returned` and `cleanup` steps use the same two facts): `program returned`
   now comes at the prompt after the batch, a few DOS calls later than before.
3. One batch-launched title with sound on the T23 (the audio devices now
   retire at the prompt after the batch, not after its first program).
