# fx-openwith: the path a program gets for the file it opens

Owner session 2026-11-28 (boot 90): opening `Duke_Nukem_II_(DOS).zip` from Files
with WinRAR printed `" Games/DUKE2/Duke_Nukem_II_(DOS).zip  opzione sconosciuta"`.
Files had expanded the registered verb's `%1` to the POSIX path
`/Games/DUKE2/Duke_Nukem_II_(DOS).zip` and the launcher passed it as it was;
WinRAR reads a first character `/` as a switch.

## Sources

- Windows 98 Resource Kit, ch. 31 (`wrkc31_5.htm`): `%1` "stands for the selected
  file name in Windows Explorer"; quotes are needed around `%1` for long names.
- [Microsoft KB Q142275](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/142/275.HTM):
  the shell sniffs the program's EXE type; a Win32 .exe gets the long name as `%1`,
  anything else the short name; the quotes are needed so the shell finds the program.
- [The Old New Thing, 2004-10-20](https://devblogs.microsoft.com/oldnewthing/20041020-00/?p=37523):
  16-bit programs get long names only when marked Windows 95-compatible; 32-bit
  programs always; an unfindable program is assumed not to support them.
- Wine 10.0 `dlls/shell32/shlexec.c` `SHELL_ArgifyW`: `%1`, `%L` and (with no
  parameters) `%0` expand to the file as given (a full Win32 path, `SearchPathW`
  qualifies a bare name); `%2`..`%9`/`%*` come from the parameters; the registry
  value supplies the quotes.
- [Microsoft KB Q137825](https://jeffpar.github.io/kbarchive/kb/137/Q137825): a `?` at
  the end of a PIF/shortcut command line prompts for parameters;
  [Q84668](https://jeffpar.github.io/kbarchive/kb/084/Q84668): a PIF's parameters are
  used only when no other parameters are given.

## Decisions

1. `%1`, `%L`, `%0` expand by the kind of the target program (`apps/desktop/launch_path.h`,
   header read like `desk_w32_identify`; an unreadable program falls back on its extension):
   - Win32 / Win16 program: the full Win32 path, `C:\dir\file`, `D:\...` for `/mnt/d`,
     `\\server\share\file` for a UNC name, backslashes, long name.
   - MS-DOS program: the document is named between `%[` and `%]` (native path); only
     the desktop knows the FAT alias and the DOS Box drive map, and
     `desk_w32_dos_prepare` expands it to the 8.3 path (C: is D:, removable E:), as
     Windows 98 hands a DOS program the short name. Other `%` stays refused.
   - CiukiOS native (ELF) program and the bundled `/System/...` helpers
     (`assocopen.exe`, `sendmail.exe` refuse anything but a native path): POSIX path,
     unchanged. Text that is not an absolute path (URL, virtual folder) is kept.
2. Deliberate difference from Windows 98: an unquoted `%1`/`%L` holding a blank or a
   shell-special character is quoted (Windows 98 would hand a short name; the owner
   asked for quoted full paths). A trailing backslash before a closing quote is doubled
   (`"C:\\"`, the CommandLineToArgvW rule). A path holding `"` is refused, never cut.
3. `%2`..`%9` with no further parameters expand to nothing (was a refusal).
4. Every launcher that names a file shares the rule: Files open/double-click/Open With,
   desktop icons and Start Documents (all `fm_launch_resolve_ex`), drag onto a program
   (Files and desktop), Send To, ShellNew `Command`, printto, `ShellExecute(Ex)` from a
   Win32 program (`%1` is the qualified path of an existing file, Wine's `SearchPath`).
   Start > Run and `ciuki-run` pass typed arguments as typed, as Windows does.
5. Not implemented: the PIF `?` parameter prompt (needs a prompt dialog at launch; today
   the `?` reaches the DOS program literally) and any PIF replaceable `%1` (no primary
   source found; `%` in a DOS command tail stays refused).

Tests: `tests/host/desktop/file_operations_test.c` (`open_with_tests`),
`tests/host/desktop/win32_launcher_test.c` (marker expansion),
`tests/host/win32/installers/shell_test.c` (`open_with_paths`, ShellExecute),
`tests/host/launch_switch.h` (WinRAR-style switch parser). Evidence and commands:
`build/codex/openwith-report.md`.
