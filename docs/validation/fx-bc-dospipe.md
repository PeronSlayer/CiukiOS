# fx-bc round 7, lane `dospipe`: DOS programs in pipelines and redirections (AX-17)

- **Directive:** `docs/directives/fx-bc-round7.md`, lanes `dospipe` and `oleoop` (2026-11-11 12:00).
- **Design source:** the ax8 findings, `docs/validation/fx-bc-ax8.md` sections 6 and 7.
- **Base:** `wt/beta-img34it` at `7d48c55f8`.
- **Status:** host-tested. Guest qualification on QEMU is still open (section 6).

## 1. Windows 98 behaviour and sources

- **COMMAND.COM pipes are sequential hand-offs through temporary files.**
  - FreeCOM, CiukiDOS's shell, does the same: `shell/command.c` `parsecommandline` writes each stage to a `tmpfn()` file.
  - `<` and `>` reopen handles 0 and 1 (`devopen`, `dup2`) before the command runs and restore them afterwards.
  - Consequence: a DOS program sees its standard input as a file. A short read means end of file to it, and it never meets a broken pipe.
- **The handles a Win32 parent passes are ring-0 handles.** When a Win32 parent starts a DOS program with redirected
  handles, Windows 98 backs the DOS SFT entries with IFSMgr ring-0 handles of the parent's objects. DOS sees a
  redirector-owned SFT, not a device.
- **The exit code.**
  - INT 21h/4Ch stores `AL | type<<8` in the DOS kernel's return-code word, and INT 21h/4Dh reads it and clears it.
  - FreeDOS K2043 source: `kernel/inthndlr.c` case `0x4c` and case `0x4d`.
  - Location: `kernel.asm` `_return_code` at SDA offset 14h, inside `_internal_data`, the area INT 21h/5D06h returns.
  - Ralf Brown's Interrupt List entry Int 21/AX=5D06h gives the same offset: "14h WORD return code from last process
    termination (zerod after reading with AH=4Dh)",
    [rb-3023](https://mirror.cs.msu.ru/oldlinux.org/Linux.old/docs/interrupts/int-html/rb-3023.htm).
    RBIL labels its table DOS 3.10-3.30. The authority for the unified kernel is K2043's own `kernel.asm`, and its
    DFV2 binding already checks the SDA layout (`dos_unified.c`).
- **FreeCOM's redirection calls.** Source: `lib/devopen.c`, `lib/lfnfuncs.c`, `include/lfnfuncs.h`.
  - `>`: `dos_creat`, which is `lfn_creat`. It first tries INT 21h/716Ch with action 12h and falls back to 3Ch.
  - `<`: `sfn_open(getshortfilename(name))`. `getshortfilename` uses INT 21h/7160h CX=8001h and keeps the typed name
    when that call fails.
- **The redirector interface.**
  - Calls: INT 2Fh/1116h, 1117h and 112Eh (open, create, extended open); 1108h and 1109h (read and write at the SDA DTA);
    1106h and 1107h (close and commit); 1121h (seek from end, CX:DX in, DX:AX out, K2043 `int2f.asm`
    `remote_lseek`).
  - The ownership rules are those already used by `dos_unified_ifs.c` (f3-57).

## 2. Design and decisions

1. **The desktop request (`DESK_DOS_PIPE` = 110, `DESK_DOS_PIPE_EXIT` = 111, `apps/desktop/protocol.h`).**
   - The Terminal sends the request with three descriptors: standard input, standard output and standard error. The
     payload is the serial, the flags (0), the native absolute program path, the DOS argument text and the native
     working directory.
   - The parser refuses `< > | & % "` in the argument text and anything that is not an absolute native name.
   - Only the desktop-launched Terminal may send it. Other clients get `-EPERM`, and their descriptors are closed.
   - The desktop maps the program through `desk_w32_dos_prepare`: the same FAT aliases and DFV2 drive mapping as a
     shortcut or a Files launch.
   - It starts `dosbox --pipe --executable ... --arguments ... --directory ... --profile-key ...` with the descriptors
     as the child's 0, 1 and 5 (`DESK_DOS_PIPE_FD`). The launch job owns them and closes them after the spawn.
   - Replies:
     - the first `TASK_RESULT(serial, DOS_PIPE)` carries the PID or `-errno`;
     - a second `TASK_RESULT(serial, DOS_PIPE_EXIT)` is sent when that DOS Box process ends. It carries the status
       the DOS Box reported (`DOS_PIPE_EXIT`), or `-EINTR`/`-EIO` when the box died without reporting.
     - Both go to the same requester only, matched by slot, channel and PID, as `desk_launch_completed` matches.
   - Standard error goes to descriptor 5, not 2. This keeps the DOS Box's diagnostic records on the serial console;
     the lead's checks use them. User-facing failure text ("CiukiDOS: Bad command or file name") goes to descriptor 5.
   - No local is added to the desktop's `main()`. The new state lives in the heap-allocated `struct desktop`, in the
     static launch jobs, and in reused `desk_packet` fields (`argument`, `tooltip`, `startup_directory`).
2. **The VM status field (ABI).**
   - `ciuki_dosvm_command.exit_status` (offset 72, STATUS output) holds `CIUKI_DOSVM_EXIT_VALID | AX` of INT 21h/4Dh.
     It is set together with `CIUKI_DOSVM_PROGRAM_RETURNED`.
   - The monitor reads SDA+14h (`DFV2_SDA_RETURN_CODE`, `dosvm_file_return_code`) at the IRET that completes the
     armed EXEC frame. At that point FreeCOM's own 4Dh has not yet read and cleared the word. This covers every
     termination path: 4Ch, 00h, 31h, INT 20h, Ctrl+C and critical error, because K2043 funnels them through case 4Ch.
   - A new EXEC or a new LAUNCH forgets the value.
   - ABI oracle rows: `offsetof.ciuki_dosvm_command.exit_status`, `CIUKI_DOSVM_EXIT_VALID`, `CIUKI_DOSVM_BOOT_STDIO`
     (32), and `CIUKI_DOSVM_BOOT_FLAGS` raised to 63.
3. **CREATE with `CIUKI_DOSVM_BOOT_STDIO`.**
   - The creator's descriptor 0 must be the read end, and descriptor 1 the write end, of an anonymous pipe the creator
     may use (`channel_pipe_end`). Otherwise CREATE returns `EBADF`.
   - The VM retains both descriptions until teardown (`dosvm_stdio_release` after `dosvm_file_destroy`).
   - Transfers use `channel_pipe_kernel_rw`, which works on a kernel buffer and raises no SIGPIPE. Its waits are cut
     into 20 ms slices so that a VM stop cancels a blocked read.
4. **The IFS pipe names (`dos_unified_ifs.c`).**
   - `X:\CIUKI$\IN` and `X:\CIUKI$\OUT` on an owned drive, in any case, name the bound ends.
   - An unbound VM treats them as ordinary paths.
   - **Opens.** `pipe_open` makes an owned redirector SFT with length 0, no VFS handle, and the names `IN` and `OUT`.
     IN is read-only and is never created or truncated. OUT refuses read-only access; a create or truncate keeps the
     pipe.
   - **Reads** fill the whole count unless the input ends. This keeps the temporary-file semantics of section 1 that
     DOS programs rely on.
   - **Writes** go out in partial pieces. A reader that went away gives a short write with CF clear, the DOS disk-full
     convention.
   - **Close** decrements the SFT count; the last close frees the slot, and the pipe end stays with the VM.
   - **Commit** is a no-op. **Seek from end** returns the offset.
   - **Other operations on a pipe SFT** are invalid function (1): lock, handle times, LFN handle information, and the
     monitor's fast 3Fh/42h path (which declines, so the kernel path serves it).
   - **LFN calls.** 716Ch and the other LFN path calls refuse the names (5). 7160h refuses them too (3). FreeCOM
     therefore falls back to 3Ch/3Dh with the typed name, and no native `CIUKI$` file or directory is ever created.
   - No ROM reservation was added. The F000:1000-1FFF layout and its disjointness asserts are unchanged.
5. **The DOS Box pipe mode (`apps/dosbox/pipe.h`, `startup.h`, `dosbox.c`).**
   - `--pipe` requires the explicit startup fields. It never becomes a properties sheet or a CiukiDOS mode session, and
     it offers no CiukiDOS mode suggestion.
   - It sets `CIUKI_DOSVM_BOOT_STDIO` at CREATE.
   - It types `CD` and then `PROG args <C:\CIUKI$\IN >C:\CIUKI$\OUT`, within FreeCOM's 256-byte line (254 checked).
   - It ends when STATUS shows the command finished (`dosbox_pipe_outcome`):
     - with the exit word, when PROGRAM_RETURNED and SHELL_READY are both set;
     - with `-ENOENT`, when the shell is back at its prompt without the armed EXEC returning (not found);
     - with the errno mapping of the DOS error, when LAUNCH_FAILED is set;
     - with `-EIO`, when the VM stopped.
   - A failure panel never waits for the user.
   - Before closing, it sends `DOS_PIPE_EXIT`. Its process exit code is AL, or 255 on an error.
6. **The Terminal (`native_commands.c`, `main.c`).**
   - A DOS image now runs through the `dos_run` and `dos_poll` host hooks, with the pipeline's pipes. Without the
     hooks, the previous refusal message is kept.
   - The argument text follows COMMAND.COM: at most 125 bytes, with no redirection, separators, variables or quotes.
   - Ctrl+C asks the desktop to end the DOS Box (End Task of its PID).
   - ERRORLEVEL is AL. The Terminal closes its copies of the child ends once the request has started, so EOF arrives
     when the DOS Box exits.
   - New strings are translated in Italian: Terminal (2) and DOS Box (2).

## 3. Not covered (stated limits)

- **Standard error (handle 2).** The DOS program's handle 2 stays the DOS console, as in Windows 98 COMMAND.COM,
  which has no `2>`.
- **Character input status on a pipe.** INT 21h/4406h on a pipe SFT reports the length-0 file state (end of input).
  Programs that poll it before reading see no input.
- **Batch files.** A `.BAT` is not a DOS image for the Terminal's detection. Only `.EXE`/`.COM` (MZ, or a headerless
  `.COM`) run this way.
- **Win32 parents.** A Win32 CreateProcess of a DOS program with STARTF_USESTDHANDLES does not use this path yet;
  only the Terminal sends `DOS_PIPE`.

## 4. Tests that fail on the old code

Each new test needs symbols, fields or behaviour that do not exist before this lane, so on the old tree it fails to
build or fails its assertions.

| Test | What it checks | On the old code |
| --- | --- | --- |
| `tests/host/dos_file_api_test.c` `unified_pipe_tests` | IFS pipe-bound SFTs, LFN refusal, unbound names | `DFV2_STDIO_*`, `ifs->stdio` and `file[].pipe` are absent |
| `tests/host/dosvm_dospipe_test.inc` | SDA+14h capture at the EXEC completion, `status_exit` | `launch_exit` and `status_exit` are absent |
| `tests/host/desktop/desktop_test.c` `test_dos_pipe` | Protocol, authority, descriptor hand-off, both replies | `DESK_DOS_PIPE` is unknown |
| `tests/host/desktop/dosbox_autorun_test.c` | Pipe command line, line bound, `dosbox_pipe_outcome` | No pipe mode |
| `tests/host/desktop/terminal_native_test.c` `dos_bridge` | `old.exe` runs through the hooks with pipes and ERRORLEVEL | Refused with `-ENOEXEC` |
| `tests/host/abi_layout_test.c` | New rows | Fail the oracle |

## 5. Host results

| Suite | Result |
| --- | --- |
| `tests/host/dos/run_file_api.sh` | 8/8 groups |
| `scripts/test/host_kernel_tests.sh --dosvm` | 23/24 groups, plus the focused `CIUKI_VM_DOSPIPE` pass; see the note below |
| `scripts/test/host_kernel_tests.sh --abi` | 4137 checks; devctl 108 |
| `tests.host.desktop.test_desktop` `test_native_production_model` | Pass |
| `tests.host.desktop.test_desktop` `test_dosbox_autorun`, `test_dosbox_loading`, `test_dosbox_restart_launch_fields`, `test_dosbox_dos_mode` | Pass |
| `tests.host.desktop.test_dosbox_ui` (3 tests: i686 DOS Box, desktop units, 23 kernel units including `proc/channel`) | Pass |
| `tests.host.desktop.test_terminal` `test_native_terminal` | Pass |
| `tests/host/proc/test_npipe.py`, `test_pipe.py` | Pass |
| `scripts/l10n.py check` (terminal, dosbox) | Pass |

Note on `--dosvm`: the failing group is `dosvm-default`, at `FAIL 742` (a 241-byte `vm_perf_service` record in
`rec_diag_disk_bootlog`). It fails identically on the base `7d48c55f8` (rebuilt from `git archive` and run). It is not
caused by this lane.

## 6. Lead checks (QEMU)

1. **Terminal run with a pipe.**
   - Command: `ECHO hello | MORE.COM` or `ECHO hello | FIND "h"`, using a DOS filter from `C:\SYSTEM\DOS` or a DOS
     tool on the native disk.
   - Expected: the output appears in the Terminal, and a DOS Box window opens and closes by itself.
   - Serial records: `[launch-stage] name=dosbox ... stage=vm-create`,
     `dosbox: pipe command ended vm=N generation=G exit=0x8000XXXX changed=...`, and `dosbox: pipe ended status=S`.
2. **Redirection to a file.**
   - Command: `TOOL.EXE < in.txt > out.txt` with a DOS program.
   - Expected: `out.txt` is filled from the Terminal's pipe.
3. **Exit code.**
   - Command: a DOS program that exits with code 3, then `ECHO %ERRORLEVEL%`.
   - Expected: "Process exited with code 3." and ERRORLEVEL 3.
4. **Program not found.**
   - Command: a nonexistent name inside a DOS command.
   - Expected: "CiukiDOS: Bad command or file name" (or FreeCOM's own message) in the Terminal, and the DOS Box closes.
5. **Ctrl+C during a DOS program waiting for input.**
   - Expected: the DOS Box is ended (End Task), the Terminal returns, and no `dosbox` process is left.
6. **Leaks.** After each run, `[dosvm] lifecycle stage=cleanup ... result=0` appears and there is no IFS `ifs-fail`
   record for `CIUKI$`.
