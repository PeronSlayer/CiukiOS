# fx-dosfromwin — DOS programs started from Windows programs

Directive: `docs/directives/fx-dosfromwin.md` (gap 1 of `docs/validation/fx-installcompat.md`).
Status: host-tested. QEMU and hardware evidence remain with the lead (section 6).

This is Windows 95/98 behaviour: an MS-DOS program runs in its own virtual machine, which
the Windows side represents with WINOLDAP. Windows NT's NTVDM is not involved anywhere below.

## 1. Sources

Windows 98 and Microsoft documentation:

- Windows 98 Resource Kit (`build/rskt/` in the main tree, read in place), chapter 25:
  - `wrkc25_1.htm`: "Each MS-DOS-based application runs in its own VM."
  - `wrkc25_3.htm`, "Changing PIF Files": the PIF is looked for beside the program, then in
    `\Windows\PIF`, then on the AUTOEXEC.BAT path, then in Apps.inf; without a match, `_default.pif`.
  - `wrkc25_3.htm`, "To run a batch file before starting an MS-DOS-based application": "select
    the Close on exit check box" for the window to close when the batch file has finished.
- Microsoft KB Q83301, "Retrieving Application Exit Code in MS-DOS Window"
  ([jeffpar.github.io/kbarchive/kb/083/Q83301](https://jeffpar.github.io/kbarchive/kb/083/Q83301)):
  "When the MS-DOS-based application terminates, WINOLDAP retrieves the application's exit code.
  Then WINOLDAP itself terminates, using the retrieved exit code as its own exit code."
- Microsoft KB Q150956, "Redirection Issues on Windows 95 MS-DOS Applications"
  ([techshelps.github.io/MSDN/KB/Source/win32sdk/q150956.htm](https://techshelps.github.io/MSDN/KB/Source/win32sdk/q150956.htm)):
  an MS-DOS child or batch file inherits the redirected standard handles of a console it shares
  (the CONSPAWN sample passes standard input, output and error through a hidden console program).
- Microsoft KB Q152648, "Inheriting Environment Variables for MS-DOS apps on Win95"
  ([techshelps.github.io/MSDN/KB/Source/win32sdk/q152648.htm](https://techshelps.github.io/MSDN/KB/Source/win32sdk/q152648.htm)):
  on Windows 95, 98 and Me the parent's environment "will not be inherited if creation of the
  MS-DOS application requires a new console window"; a child that shares a Win32 console inherits it.
- Python's `PC/w9xpopen.c` (the stub Python used on Windows 95/98 for the same KB Q150956 case,
  [chromium.googlesource.com mirror](https://chromium.googlesource.com/external/github.com/python/cpython/+/6db14192e65f477a3804bedbe0b89c8c423fee90/PC/w9xpopen.c)):
  `CreateProcess` with `STARTF_USESTDHANDLES`, `WaitForSingleObject`, then `GetExitCodeProcess`
  returns the DOS program's or batch file's exit code.
- Microsoft Learn, [CreateProcessA](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa)
  (search order, `.exe` appended to a name without extension) and
  [GetExitCodeProcess](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getexitcodeprocess).

Wine 10.0 (upstream source, `build/external/wine-10.0` in the main tree):

- `server/mapping.c` `get_image_params`: shorter than the MZ header or no "MZ" →
  `STATUS_INVALID_IMAGE_NOT_MZ`; at `e_lfanew` fewer bytes than a file header or a header that is
  neither PE nor NE → `STATUS_INVALID_IMAGE_PROTECT`; NE with `ne_exetyp` 2 →
  `STATUS_INVALID_IMAGE_WIN_16`, 5 (BOSS) → `_PROTECT`, any other → `_NE_FORMAT`.
- `dlls/kernelbase/process.c` `CreateProcessInternalW`: `_WIN_16`, `_NE_FORMAT` and `_PROTECT`
  start `create_vdm_process`; `_NOT_MZ` with `.com` or `.pif` starts `create_vdm_process`, with
  `.bat` or `.cmd` `create_cmd_process`. `create_vdm_process` rewrites the image to winevdm and the
  command line to `"%s --app-name \"%s\" %s"` (helper, program, original command line);
  `create_cmd_process` runs `COMSPEC /s/c "command line"`.
- `programs/winevdm/winevdm.c`: `--app-name` names the program, the first token of the rest is
  skipped ("skip program name"), `.pif` goes to `pif_cmd` (the PIF's program at 24h, title, Start
  in at 65h, parameters at A5h or in the 386 record, "close window at exit" bit 10h of byte 63h;
  the PIF's parameters only when the command line has none), and winevdm ends with
  `ExitProcess` of the DOS emulator's result.

Existing CiukiOS records: `docs/validation/fx-bc-dospipe.md` (DOS_PIPE, the VM's exit word at
SDA+14h, the DOS Box pipe mode), `docs/design/dos-program-properties.md` (PIF adoption, Apps.inf,
`_default.pif`, Close on exit, the early-exit hold), `docs/validation/fx-installcompat.md`.

## 2. Before

| Caller | Before |
| --- | --- |
| Win32 `CreateProcess`/`WinExec`/`ShellExecute`/`LoadModule`/`system()` of an MZ without a Windows header | error 193 (`w32_spawn`: PE validator) |
| the same for an LE/LX image (DOS/4GW) or an OS/2 NE | error 193 (`image-is-le-lx`, `target-os2`) |
| the same for a `.COM`, `.BAT` or `.PIF` that is not MZ | error 193 (ELF validator) |
| `command.com /c ...`, `COMSPEC /c ...` | error 2 (no native COMMAND.COM) |
| Win16 `KERNEL.WinExec`/`LoadModule` of any DOS program | error 11 (NE loader) |
| `ShellExecute` of a `.PIF` | looked up as a document, error 31 |
| Desktop, Files, shortcuts | already the DOS Box (`desk_w32_identify`) |

## 3. Design and decisions

1. **One kernel path for every caller.** `w32_spawn` (`src/kernel/proc/win32/personality.c`) is
   the admission every Win32 `CreateProcess` and every native spawn of an MZ image reaches. After the
   IS5 bootstrap step it runs `dos_redirect` (`dosagent.h`): an MS-DOS image is started as the DOS
   agent `C:\System\Win32\dosagent.exe` with Wine's `create_vdm_process` line,
   `"agent" --app-name "<program>" <original command line>`, the caller's environment, current
   directory, startup information and standard descriptors (the ordinary spawn inherits them).
   A `.COM`, `.PIF` or `.BAT` that is not MZ now reaches the personality too (`w32_dos_named` in
   `process.c` and in `spawn.c prepare_image`, by argv[0]'s extension, since the process name keeps
   only 31 characters). The agent is a PE, so the recursion ends there; a missing agent fails the
   spawn whole (`-ENOENT`, record `[win32] load check=dos-agent-missing`).
2. **The classification** (`pe.c w32_dos_kind`) is Wine's `get_image_params` with the rules this
   tree already used: NE targets 2 and 4 stay Win16 (f5-19), `e_lfanew` below 64 or past 16 MiB is
   no extended header (`apps/desktop/exe_kind.h`, so the kernel and the desktop now agree), an ELF is
   never DOS, and `.cmd` is not a DOS name (NT's batch extension; Windows 98 has none). LE/LX and
   OS/2 NE images are DOS programs now, as in Wine and in the desktop; the f5-19a refusal names
   stay in `w32_win16_classify` for its own callers.
3. **The interpreter.** CiukiOS has no native `COMMAND.COM`; the DOS session's own (FreeCOM) is
   the interpreter. When the CreateProcess search finds no file named `COMMAND.COM`, the kernel names
   it as `COMSPEC` gives it (or Windows 98's `C:\WINDOWS\COMMAND.COM` for a bare name) and starts the
   agent with `--shell` (`process.c dos_shell`). A `COMMAND.COM` that exists is an ordinary DOS
   program. Other missing names keep error 2.
4. **Win16.** `KERNEL.WinExec`/`LoadModule` of a DOS image (same rule, `run.c w16_dos_image`)
   hands the found file to `CreateProcess`, as the fx-installcompat PE path does; the 16-bit result
   is the instance value above 31. `LoadLibrary` of a DOS file stays error 11.
5. **ShellExecute** starts `.PIF` as a program and tries `.pif` first for an extensionless name
   (Wine's `.pif .com .exe .bat` order).
6. **The agent** (`sdk/win32/dosagent/`, built by `scripts/win32/dosagent.py`, installed by the
   builtins build and `build_image.py win32_payloads`): parses its line (`agent.h`), takes the
   caller's command line after its first token as the DOS tail (at most 125 bytes, printable ASCII,
   the PSP command tail), the current directory, the show state (`wShowWindow` with
   `STARTF_USESHOWWINDOW`) and, when standard input and output are native pipe descriptors
   (`STARTF_USESTDHANDLES` or a console parent's shared ones), the three descriptors. A long or
   non-ASCII path goes as its 8.3 alias. It connects to the session desktop through the kernel's Win32
   desktop service, sends a v2 HELLO and `DESK_DOS_RUN`, answers PINGs, and exits with the program's
   exit code: AL of the INT 21h/4Dh word (KB Q83301), 255 when the program did not run (the DOS Box
   pipe-mode convention).
7. **The desktop** (`DESK_DOS_RUN = 112`, `apps/desktop/protocol.h`): accepted only from a
   connection of the kernel's Win32 desktop service without a window (`c->w32_client`); the kernel
   admitted it as the session desktop's own user, so the DOS Box gives the caller no authority it
   lacked. `desk_dos_run_launch` (`win32_launch.c`) maps program and directory through the same FAT
   aliases and DFV2 drive mapping as a shortcut (`desk_w32_dos_prepare`), so PIF, Apps.inf and
   `_default.pif` adoption apply by the program's identity; a `.BAT` runs as
   `C:\COMMAND.COM /C <batch> <args>` (Wine `create_cmd_process`) so the DOS Box waits for the batch,
   not its first program, and a `PAUSE` is not taken for the prompt; `--shell` runs the session's
   `C:\COMMAND.COM` with the caller's line (its redirection is the shell's) under the MS-DOS Prompt
   profile `@PROMPT`; a `.PIF` runs the program it names (beside it unless qualified), its parameters
   when the caller gave none, its Start in, and `--pif` applies its settings to this launch only.
   The replies are DOS_PIPE's: `TASK_RESULT(serial, DOS_RUN, pid|-errno)`, then
   `TASK_RESULT(serial, DOS_PIPE_EXIT, word|-errno)` when that DOS Box ends.
   The window's first state: `SW_SHOWMAXIMIZED` maximised; `SW_HIDE`, `SW_SHOWMINIMIZED`,
   `SW_MINIMIZE`, `SW_SHOWMINNOACTIVE`, `SW_FORCEMINIMIZE` minimised (a desktop window cannot be
   hidden; the typed command still needs the window's focus, which the existing Run policy handles);
   anything else normal. An agent that disappears while its program runs (the caller's
   `TerminateProcess`) ends that DOS Box, as Windows 98 ends the VM.
8. **The DOS Box** (`apps/dosbox/dosbox.c`): `--waited` reports the exit word (`DOS_PIPE_EXIT`)
   when it closes, never offers CiukiDOS mode, always runs windowed, and honours "Close on exit" at
   once (no early-exit hold: the caller is waiting). With "Close on exit" off the window stays,
   titled "Finished - <name>", until the user closes it, and the caller waits until then. Its process
   exit code is AL. `--waited --pipe` is DOS_PIPE's pipe mode for a Win32 caller's redirected
   standard handles. `--shell` lets the interpreter's line keep `< > | & ; %`; CR/LF never pass.

## 4. Stated limits

- **Environment.** Not passed into the DOS session. Windows 98 does not pass it either when the
  DOS program gets its own window (KB Q152648), which is every windowed case here; it does pass it to
  a child sharing a Win32 console (the redirected case). The values are Win32 paths on the host `C:`,
  which the DOS session sees as `D:` (DFV2), so a faithful copy needs a translation design; open.
- **Standard error** stays the DOS console, as in DOS_PIPE (COMMAND.COM has no `2>`).
- **A console parent without redirection** gets a separate DOS window; Windows 98 would run the
  program inside the parent's console window.
- **Shell redirection in pipe mode.** With redirected standard handles, `>` inside a
  `command.com /c` line is read by the outer shell too, so the pipe redirection that follows wins.
- **`SW_HIDE`** minimises instead of hiding.
- **`.cmd`** is not started (Windows 98 behaviour); **CreateProcess `CREATE_SUSPENDED`** of a DOS
  program suspends the agent, not the DOS program.

## 5. Tests that fail on the old code

| Test | What it checks | On the old code |
| --- | --- | --- |
| `tests/host/win32/kernel_core_test.c` `test_dos_spawn` | `w32_dos_kind` table (MZ, LE, OS/2 NE, truncated NE, Win16, PE, .COM, .PIF, .BAT, .CMD, text, ELF named .COM), `w32_dos_shell_name`, `w32_dos_command`, native spawns of every DOS kind start the agent with Wine's line, agent-missing rollback, page balance | does not build (no `w32_dos_kind`); behaviourally -ENOEXEC |
| same, CreateProcess block | `C:\INSTALL.BAT`, `command.com /c ... > log.txt` (bare, COMSPEC), explicit `C:\WINDOWS\COMMAND.COM` start the agent; `nothere.com` stays error 2 | error 193 and error 2 |
| same, `test_is5_spawn` | an OS/2 NE now starts the agent (was the error 193 refusal) | refusal |
| `tests/host/win16/host_execution_test.c` | `WinExec("dosprog /x /y")` and `WinExec("setup.bat")` reach CreateProcess with the found file, tail and show | error 11 |
| `tests/host/win32/installers/shell_test.c` + `expected.json` | `.PIF` started as a program, extensionless name finds the `.PIF` | `ShellExecute` failure |
| `tests/host/win32/dosagent_test.c` (`tests.host.win32.test_dosagent`) | agent line parsing, PSP tail bound, non-ASCII refusal, show, exit code, `DESK_DOS_RUN` accepted by the desktop's `desk_parse`, replies; the PE builds with only its six kernel32 and two ntdll imports | no agent |
| `tests/host/desktop/desktop_test.c` `test_dos_run` | wire form, Win32-service-only authority, show, STDIO descriptors, both replies, End Task, refusal, agent terminated ends the DOS Box | `DESK_DOS_RUN` unknown |
| `tests/host/desktop/win32_dosrun_test.c` | launch arguments for a program, a native name, a batch (`COMMAND.COM /C`), the shell (`@PROMPT`), a `.PIF` (program, parameters, Start in, `--pif`), refusals, show states | no `desk_dos_run_launch` |
| `tests/host/desktop/dosbox_autorun_test.c` | `--shell` startup keys (redirection kept only for the shell, CR/LF refused, pipe mode) | `shell` field absent |
| `tests/host/desktop/dosbox_loading_test.c` scenarios 59/60 | waited mode: Close on exit closes at once with the exit word and exit code AL; off keeps "Finished - DOOM" until closed; option refusals | `--waited` refused (exit 2) |
| `tests/host/win32/test_kernel_loader.py` payload test | `/System/Win32/dosagent.exe` in the image payloads | absent |

## 6. QEMU and hardware evidence (lead)

Proposed case `acc-installer-dos-from-win32` (authored fixtures only): an authored Win32 launcher
on the CD that, in order, (a) `CreateProcess`es an authored DOS `.EXE` that exits with code 3 and
waits with `WaitForSingleObject`, logging `GetExitCodeProcess`; (b) runs an authored `.BAT`
(`ECHO ok > C:\TEMP\BAT.TXT`); (c) runs `command.com /c` with a redirection; (d) runs the DOS `.EXE`
with `STARTF_USESTDHANDLES` on anonymous pipes and reads its output; (e) `WinExec`s the `.BAT` from
an authored Win16 program (Open Watcom, as `tests/host/win16/apps/setup16.c`).

Records to look for (serial):

- `[win32] dos agent pid=N kind=1` (program), `kind=2` (batch), `kind=3` (PIF);
  `[win32] dos agent shell=C:\WINDOWS\COMMAND\COMMAND.COM` for (c).
- `desktop: dos run pid=N flags=F result=P` with `F` 0 (window), 1 (STDIO), 2 (shell).
- `[launch-stage] name=dosbox ... stage=vm-create`, then
  `dosbox: waited command ended vm=V generation=G exit=0x8000XX03 changed=... status=3 close=1`
  (window) or `dosbox: pipe command ended ...` (STDIO), then `dosbox: pipe ended status=S`.
- The launcher's log: exit code 3 for (a), 0 for the batch, the pipe text for (d); the DOS window
  closes by itself in (a)-(d) with the default "Close on exit".
- No `[win32] load check=... error=193` for any of the five, no `dos-agent-missing`,
  `[dosvm] lifecycle stage=cleanup ... result=0` after each.
- A program whose PIF has "Close on exit" off: the window stays as "Finished - <name>" and the
  launcher's wait returns only after the window is closed.
- Hardware: an original installer with a DOS post-install batch (local media only) runs its batch
  in a DOS window and continues.
