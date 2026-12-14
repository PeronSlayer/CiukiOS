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
   - MS-DOS program: the document is a structured field of the launch record (round 2,
     below), never text in the arguments; the desktop, which owns the FAT aliases and the
     DOS Box drive map, expands it to the 8.3 path (C: is D:, removable E:) at launch,
     as Windows 98 hands a DOS program the short name. Every `%` in the arguments stays
     refused.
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
5. (Round 1 gap, closed by round 2: the PIF `?` prompt.) A PIF replaceable `%1` has no
   primary source in the Windows 98 documentation; `%` in a DOS command tail stays refused.

Tests: `tests/host/desktop/file_operations_test.c` (`open_with_tests`),
`tests/host/desktop/win32_launcher_test.c` (marker expansion),
`tests/host/win32/installers/shell_test.c` (`open_with_paths`, ShellExecute),
`tests/host/launch_switch.h` (WinRAR-style switch parser). Evidence and commands:
`build/codex/openwith-report.md`.

## Round 2 (2026-11-29)

Lead decisions: Windows 98 exactly. Sources added to the list above: Microsoft KB Q142275
(read again for the exact words: "Without the quotation marks, short names are the result.
With quotation marks, long file names are the result." and "if it is a win32 .exe, the
shell passes a long name by default (as %1), if it is not, the shell passes the short
name"), The Old New Thing 2004-10-20 (16-bit programs: long names only when marked
Windows 95-compatible; an unfindable program is assumed not to support them), Wine 10.0
`dlls/krnl386.exe16/ne_module.c`, `ne_segment.c`, `kernel16_private.h` (`ne_expver`, NE+0x3E,
compared with 0x0400), KB Q137825 and Q84668 (PIF `?` and parameters).

1. **Short versus long name.** For a Win32 program (a PE image, or a 16-bit program marked
   Windows 95-compatible) a quoted `"%1"` is the full long Win32 path and a bare `%1`/`%L`/
   `%0` the short path (`C:\GAMES\DUKE2\DUKE_N~1.ZIP`: each component's FAT alias as the
   file system reports it, `ciuki_file_info_get` short_name, never an invented `~1`).
   A volume without aliases (a network name, media without short names) gives the long
   path, quoted when the template leaves it bare (the round 1 behaviour). Where: Files
   (`op_command_record`, `lp_substitute`), ShellExecute (`sdk/win32/shell/execute.c`,
   `GetShortPathNameA`). The Windows 98 shell reads the program's header for this; in
   ShellExecute a program that cannot be read (not found, a bare name) is not judged and
   gets what the quotes say, as Windows 98 does for a quoted program path.
2. **DOS marker replaced.** `struct desk_launch_record` carries `document_count`,
   `document_at[4]` (byte offsets into `arguments`) and `documents` (NUL-separated native
   paths, 604 bytes). The hand-off file carries them behind bit 18 of the flags word
   (`desk_link_encode/decode`); a stored shortcut never has any. `desk_launch_valid`
   checks them (absolute paths, offsets inside the arguments and never decreasing,
   zeros elsewhere). `dos_arguments` (win32_launch.c) copies the arguments as typed (every
   `%`, control character and shell operator refused as before) and inserts the document's
   alias at each offset. Text such as `%[/etc/passwd%]` in a shortcut or the Run box is
   an ordinary refused `%` argument now.
3. **PIF `?` prompt.** A command line whose last word is `?` (KB Q137825: "add a space and
   a question mark to the end of the command in the Cmd Line box") asks for parameters
   when the program starts: a shortcut's arguments and a command typed at the DOS Box
   (the profile's Cmd line). The DOS Box shows a panel (`window.h` `db_ask_*`, input kept
   out of DOS like the CiukiDOS-mode suggestion) with an edit line, OK and Cancel; OK types
   the program's own words, a blank and the answer (at most the 125-character tail, 254
   with the program; `;&|><%` refused as in every DOS tail); Cancel starts nothing and the
   window reports "Launch cancelled.". The stored Cmd line keeps its `?`. The prompt's
   exact Windows 98 wording is not in the Resource Kit or the KB; the panel says "Type the
   optional parameters for this program, then press OK." (the KB's name for the feature).
   Not covered: a program started in CiukiDOS (MS-DOS) mode, and DOS windows opened by a
   Win32 program or a pipe (the caller's command line is literal there).
4. **Win16 programs** (NE, target OS Windows) not marked Windows 95-compatible (NE+0x3E
   word below 0x0400) are `LP_WIN16`: the short path whatever the quotes (Files and
   ShellExecute, `GetBinaryTypeA` + the header word). Marked ones are treated as Win32.
   DOS programs and other non-Win32 images in ShellExecute also get short paths.
5. **Open With list.** A program the dialog names that a registry key
   `Applications\<name>\shell\open\command` also names (matched by the program's path)
   starts with that command: its own switches and the position of `%1`, expanded as every
   verb (decision 1). A program typed or browsed that no key names gets the file as its
   only argument in the spelling it takes. The drop onto a program icon and Send To keep
   that single-argument form (Windows has no template for them).

Tests: `tests/host/desktop/file_operations_test.c` (`open_with_tests`: FAT-alias model, quoted
versus bare, no-alias fallback, Win16 marked/unmarked, structured documents, link round trip,
validation), `file_operations_ui_test.c` (Open With template), `win32_launcher_test.c`
(document expansion, typed marker refused, hand-off file), `tests/host/win32/installers/
shell_test.c` (`open_with_paths`, ShellExecute with real PE/MZ/NE headers),
`dosbox_properties_test.c` (`ask_tests`, the panel, key typing), evidence in
`build/codex/openwith-report.md`.

## Round 3 (2026-11-29)

Lead decisions: the wording of the `?` prompt comes from the Italian Windows 98 SE media, the hand-off
document list never reaches a `.lnk` on disk, `?` also for CiukiDOS (MS-DOS) mode and for Win32-started DOS
windows where Windows 98 asks, ShellExecute passes a DOS program the path the DOS VM sees, PIF `%1` as the PIF
manager handles it if a source shows it.

1. **Prompt wording and shape (primary resource).** Italian Windows 98 SE, `BASE4.CAB` `winoa386.new`
   (WINOA386.MOD, the Windows 98 PIF launcher, an NE image): dialog resource 1, template size 224 x 48 dialog
   units, style `WS_POPUP|WS_VISIBLE|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_SETFONT` (0x90C800C4), an empty caption
   (the program's name is set at run time), three controls: a static `&Parametri:` (id 200), an edit control
   (id 100, `ES_AUTOHSCROLL`) and a default push button `Ok` (id 1). There is no Cancel button; the close box of
   the caption leaves it. English: the label "Parameters:" and "OK". The same media's PIFMGR.DLL (the Properties
   sheet) and SHELL32.DLL carry no prompt text. The panel (`apps/dosbox/window.h` `db_paint_ask`) is that dialog:
   title = program name, label, edit line, OK, a close box; Enter presses OK, Escape and the close box
   leave; the former Cancel button and the explanatory sentence are gone. Italian string: "Parametri:" (same resource).
   Terms only; nothing of the media is copied into the tree.
2. **Hand-off bit 18 never on disk.** `desk_link_encode` (the encoder of every stored `.lnk`: shortcuts,
   Properties, Send To, Add Favorite, drag objects, installers) returns 0 for a record that names documents;
   `desk_link_decode` refuses a flags word with bit 18. The pair `desk_link_encode_handoff` /
   `desk_link_decode_handoff` carries the list and is used by exactly two places: `shell_record` (Files writes the
   transient `open-<pid>-<n>.lnk`) and `fm_link_decode`, which uses the hand-off decoder only when the source
   path is a session hand-off (`desk_session_handoff(path,"open-")`: the machine Settings folder or a
   profile's Settings folder, no sub-folder). The desktop removes that file after resolving it. Every other `.lnk`
   Files or the desktop reads (including one named `open-N.lnk` anywhere else) goes through the decoder that refuses bit 18.
3. **`?` and MS-DOS (CiukiDOS) mode.** The wording resource above is WINOA386's, the Windows part of the PIF
   launch: it resolves the Cmd line before the computer restarts in MS-DOS mode (inference, no text says
   otherwise; the KB's own example, `command.com ?`, is an interactive MS-DOS prompt). A program whose
   arguments (or a command typed at the prompt, profile Cmd line) end in `?` and that is set to MS-DOS mode now
   shows the prompt alone in a window with no VM (`dosbox_ask_alone`), then requests CiukiDOS mode with the
   answer after the arguments; Escape or the close box requests nothing. Inside the restarted MS-DOS-mode
   session the command is already resolved (never asked twice).
4. **`?` for Win32-started DOS windows.** KB Q84668: a PIF's parameters apply only when the caller gave none.
   A `.PIF` started by CreateProcess/ShellExecute (DOS_RUN) whose parameters end in `?` and with an empty caller
   command line shows the prompt in the DOS Box (`--ask-parameters`, waited mode). Cancel ends the wait at once
   with a negative "did not run" status (ECANCELED). A caller's own command line is literal, as
   Windows passes it; a pipe (DOS_PIPE, DOS_RUN with the caller's descriptors) never asks, nobody reads its window.
   The "Loading" cover no longer hides the prompt (it ignored every key until the program drew; the prompt
   of round 2 was unreachable behind it).
5. **ShellExecute/CreateProcess to a DOS program.** Windows 98 hands a DOS program the short path
   (`C:\GAMES\X~1.TXT`). The DOS VM's `C:` is its private managed drive (DFV2: host C: is D:, the removable volume
   E:, `dos_guest_drive`), so the DOS agent (`desk_dos_run_launch`, `dos_map_tail`) now gives each blank-separated
   word of the caller's tail that begins with an absolute Win32 path of an existing file or folder in the
   DOS VM's drive and FAT alias spelling; any other word, a path that cannot be mapped and the interpreter's own
   line (`--shell`) stay as written. The same applies to the arguments a PIF supplies and to a batch file's `/C` line.
6. **PIF `%1`.** No source shows a replaceable parameter in Windows 98's PIF manager: PIFMGR.DLL and
   WINOA386.MOD strings and dialogs (Italian media), the Windows 98 Help (`windows.chm`) and the Resource Kit
   mention only `?` (Resource Kit, Windows 3.x PIF chapter: "type ? in the Optional Parameters box"). `%` in a DOS
   command tail stays refused.

Tests: `tests/host/desktop/win32_launcher_test.c` (hand-off encoder/decoder pair, stored encoder refusal, bit
18/19 refusals), `file_operations_test.c` (`fm_link_decode` source rule), `win32_dosrun_test.c` (drive mapping,
`--ask-parameters`), `dosbox_properties_test.c` (`ask_tests`: dialog shape), `dosbox_loading_test.c` scenarios 66-68
(MS-DOS mode OK/Escape, waited cancel). Evidence and commands: `build/codex/openwith-report.md`.

## Round 4 (2026-11-29)

- CiukiDOS-mode suggestion panel: same rule as the "?" prompt. While `window.offer` is open the "Loading" cover
  starts cleared (it ignores every key until the program draws, so the panel was unreachable), and the full-screen
  auto-entry, clipboard tick and autorun steps wait for it like for `window.ask` (`apps/dosbox/dosbox.c`).
  Test: `dosbox_loading_test.c` scenario 69 (a stored profile, a copied Apps.inf marking the program; Escape runs it
  in a window; the program is typed only afterwards); it fails when the rule is reverted.
- `dos_map_tail` (`apps/desktop/win32_launch.c`) is quote-aware: a word may be `/f:C:\x`, `-o=C:\x`,
  `"C:\a b\c"` or `/f:"C:\a b\c"`; the path becomes the DOS VM's spelling and the quotes around it go (the alias has no
  blanks, DOS programs do not strip quotes). Unmappable, unterminated or trailing-text words stay as written.
  Test: `win32_dosrun_test.c`.
