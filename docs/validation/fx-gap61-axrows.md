# fx-gap61 G3: accessories rows AX-2, AX-3, AX-8, AX-12, AX-14, AX-17, HP-5, SY-13

Checked on 2026-11-19 against `docs/directives/fx-gap61.md` (in git history) (group G3) and `docs/directives/fx-areas.md`.
Host evidence only; no guest, QEMU or image result is claimed. Report: `build/codex/g61axrows-report.md`.

## Per-row table (before / after)

| Row | Before | After | What changed |
| --- | --- | --- | --- |
| AX-2 WordPad | partial | done (host) | File menu recent file list (MFC `CRecentFileList`): four entries, newest first, a reopened file moves to the top, persisted in `wordpad.cfg`, an entry that cannot be opened is reported and removed. |
| AX-3 Paint | partial | done (host) | Every feature the row lists was already implemented. Added the Windows 98 Edit > Copy To and Paste From (real files). |
| AX-8 HyperTerminal | partial | partial | Added YMODEM-G. Remaining: ZMODEM with Crash Recovery, `.ht` interchange. |
| AX-12 Briefcase | partial | done (host) | No missing feature; the open item is original-database interoperability (needs original media). Briefcase test re-run. |
| AX-14 WSH | partial | done (host) | `<runtime>`, ShowUsage, `/?`, WshNamed/WshUnnamed, complete FSO TextStream, standard streams, WshExec pipes, Exec handle inheritance; `<object events>`. Real engines run on the Wine reference host. |
| AX-17 Command prompt | partial | done (host) | Paste and Select All in the Terminal context menu (MS-DOS Prompt parity). Guest qualification is the only open item. |
| HP-5 WinHelp/HTML Help | partial | done (host) | The "Remaining" list predates fx-winhelp; the row is reconciled with that record. Format tests re-run. |
| SY-13 Disk tools | partial (stale duplicate) | done (host) | The second SY-13 line duplicated the done (host) line; reconciled. |

## Sources and decisions

- **WSH 5.6** (Microsoft, previous-versions pages): `<runtime>` (b1zyx449), `<named>` (y2d0z4f9), `<unnamed>`
  (x3c407wx), `<description>` (yh50kfd4), `<usage>` (s5kadsy8), `<object>` (zhxaf4yw), WshNamed (d6y04sbb) with Item
  (c2x76sxz), Count (6x47fysb), length (zz1z71z6), Exists (0axxztye), and the Windows 2000 Scripting Guide chapter
  "Working with Command-Line Arguments". The documented `<named>` and `<unnamed>` usage outputs are reproduced exactly
  (host test `wsf_usage`). Decisions the pages do not settle and that were chosen here: the value of `/name+` and
  `/name-` is `+` and `-`; `For Each` over WshNamed yields the names; names match without regard to case; a native path
  that exists (`/Documents/a.txt`) is an unnamed argument; the unnamed argument line is `name : help` (the documented
  samples) and the named one pads the name to 10 characters; `<description>` and `<example>` bodies are trimmed;
  ShowUsage of a script without `<runtime>` shows `Usage: <script>` only. `WScript.Arguments.Named("x")` is the Item
  call. `<object events="true">` connects with the prefix `id_` (ConnectObject's documented convention; the `<object>`
  page does not name the handler prefix), handlers are looked up in the first language's global scope.
- **TextStream / standard streams**: Microsoft TextStream members (Line and Column start at 1, AtEndOfLine, Skip, SkipLine,
  WriteBlankLines) and `GetStandardStream` (0 StdIn, 1 StdOut, 2 StdErr). Pinned Wine 10.0 `dlls/scrrun/filesystem.c`
  returns `E_NOTIMPL` from all of them and from every pipe stream method but Write, so `WScript.StdOut.WriteLine`,
  `WScript.StdIn.ReadLine` and `WshExec.StdOut.ReadAll` could not work. The console and pipe streams use the OEM code
  page, block in ReadFile until data or a broken pipe, and a borrowed standard handle is not closed.
- **WshShell.Exec**: the pinned `CreateProcessW(..., FALSE, ...)` with `STARTF_USESTDHANDLES` (Microsoft CreateProcess:
  inheritance of the named handles needs `bInheritHandles` TRUE) left the child without the pipes; found by the reference
  run (ReadFile returned ERROR_BROKEN_PIPE before the child wrote) and fixed in `adapt_automation`.
- **YMODEM-G**: Forsberg, YMODEM.TXT (YMODEM-G section): 'G' polling character, no per-block ACK, a bad block cancels.
- **WordPad recent files**: MFC `CRecentFileList` (`afxwin.h`, `_AFX_MRU_COUNT` 4) and `CWinApp::OnOpenRecentFile`
  (a file that fails to open is removed). **Paint**: Windows 98 Paint Help (Edit > Copy To, Paste From).
- **.ht**: the format has no public description. Searched again 2026-11-19 (file-extension sites only; Microsoft KB
  Q131227 says only that a connectoid stores settings and the backscroll buffer). Decision of fx-bc-net7 stands:
  `.cserial` stays the CiukiOS session file, `.ht` is neither read nor written.

## Verification

All commands from the worktree, one at a time, `nice -n 19`; see the report for exit codes.

1. `python3 -m unittest tests.host.desktop.test_paint` (2 tests) and `test_wordpad` (10 tests), `test_terminal`
   (4 tests), `test_g27b.G27BTests.test_transfer`, `test_games.GamesTests.test_serial`, `test_briefcase`,
   `test_help_formats`, `tests.host.fs.test_scandisk`: all OK.
2. `tests/host/win32/test_wsh.py`: the native fixtures (settings, `.wsf` runtime, arguments) and the adapters applied to
   the pinned Wine 10.0 `wshom.ocx`, `wscript` and `scrrun` sources (compiled for i386 Windows against Wine headers,
   no warning) pass.
3. **Real engines on the Wine reference host** (`test_real_engine_scripts_on_reference_host`, Wine 11.20 WoW64, the
   candidate PEs built from the pinned archive with the production adapters, installed as native modules): the existing
   JScript/VBScript/timeout/error runs plus new runs of `wsh_streams.js`, `wsh_streams.vbs` and `wsh_args.wsf` pass:
   StdOut `Write/WriteLine/WriteBlankLines/Line/Column`, StdErr, StdIn `ReadLine/Read/Skip/SkipLine/ReadAll/
   AtEndOfStream/AtEndOfLine` on piped input, FSO file `Line/Column/AtEndOfLine/Skip/SkipLine`, `WshExec.StdOut.ReadAll`
   and `ReadLine`, `WScript.Arguments.Named/Unnamed` (`Item`, `Exists`, `Count`, `length`, enumeration, the call form),
   ShowUsage and `/?`.
4. `test_deployment` of `test_wsh.py` needs providers with the current `kernel32`/`advapi32` exports; the providers
   available in this environment lack `GetStartupInfoW`, `IsTextUnicode` and others (identical symbols for every PE,
   none of them added by this change), so it cannot pass here. It is skipped without `CIUKI_WSH_PE_DIR`.
5. `scripts/l10n.py check` (all domains), and every touched app file compiles with `ciuki-cc` (4 KiB frame limit).

## Not done (remaining)

- AX-8: ZMODEM with Crash Recovery (needs a persistent partial receive file and the ZCRESUM option), `.ht`.
- AX-2: File > Send, Edit > Paste Special and Object Properties (WordPad); original-server qualification.
- AX-3: View > View Bitmap, Show Thumbnail, Print Preview, Send, a recent file list.
- AX-14: a real run of `<object events="true">` (no event-source object on the reference host), WshNetwork printer
  calls against a real spooler, guest execution.
- HP-5/AX-12/AX-17/SY-13: guest or original-media qualification only.
