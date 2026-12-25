# fx-winerecord: Wine upper set re-recorded and requalified (patches 0039, 0047, link maps)

Directive `docs/directives/fx-winerecord.md` (in git history). Base `wt/beta-img53L` at `301c6f2cb`, worktree
`wt/winerecord`, host work only, 2026-11-22. Method as fx-inst-ikernel item 6, fx-beta-dplay and
fx-t31-ddraw: SDK and Win32 core built in the worktree, the upper set built twice identically,
`record`, the H0 binding and H1 DllMain evidence rerun, `record-evidence`, the upstream conformance
units, then the Wine suites.

## 1. What changed in the recipe

- `0039-comdlg32-destination-browse.patch` (fx-dlgdir, held out since `58b59fd2c`) and
  `0047-shell32-comdlg32-folder-options.patch` (fx-sshchk round 5) joined `wine_upper.PATCHES`
  in fx-sshchk round 6 (`e4106a86d`).
- Every upper DLL and program links with an lld-link map beside its PE (`wine_upper.MAP`,
  `-Wl,-map:pe/<stem>.map`, fx-gamesquit round 4, `46c561542`). The record now carries
  `recipe.map`; the generated audit table names it.
- `0048-help-keyword-buffers.patch` (fx-redswin32) belongs to the Help recipe
  (`scripts/win32/wine_help.py`), which has no committed record: it is rebuilt by its own cache key.

## 2. Builds and hashes

Two builds (`wine_upper.py build build/win32/upper`, `build build/codex/upper-run2`) give
byte-identical outputs: 32 DLLs, 2 programs, 2 type libraries and the 34 link maps. Only two PEs
change against the previous record; no base moves (comdlg32 grows by one page, its successor
shell32 stays at `0x74220000` after the 64 KiB rounding):

| PE | Previous SHA-256 | New SHA-256 | File bytes / SizeOfImage |
| --- | --- | --- | --- |
| comdlg32.dll | `fc0abf6318de3dc18bc187392816b9530db3279a63b22bb0ea6bf6b800b1c7d0` | `092d1a4ea28fc7eba278c1e55ee7b1b57729bfd82f523d503d234452348b1cd0` | 999,424 → 1,003,520 (seed pages 244 → 245) |
| shell32.dll | `4774e9f60c15c7ecf17b1f15ff5c160712cc5f6d37ad9dce1ba80db4b914be5b` | `7a627a4062bf629da85b797bcad06d2a8de2220504ebca8c7ca8f3afe7d9174f` | 3,293,184 (unchanged) |

The other 30 DLLs, `rpcss.exe`, `msiexec.exe`, `stdole2.tlb` and `stdole32.tlb` keep their recorded
hashes. The audit against the core: comdlg32 imports two more KERNEL32 entries (57 → 59), all
present; the 1,692 decision rows, the W21 bindings, the program imports and the baseline are
unchanged, so no decision row is added. The MSVCRT measurement is unchanged except the SDK
libc hash (`40bf2882…`, the current SDK, identical to the integration tree's). Fit: 12,079,104
file bytes, 12,222,464 SizeOfImage (within the 14 MiB budget).

### Link maps leave the PEs byte-identical

A third build with the map option removed (`wine_upper.build` with `map_flag` returning no
option; scratch script, not committed) gives the same SHA-256 for all 36 outputs as the mapped
builds. lld-link's `/map` writes a side file (Microsoft Learn, /MAP: "The /MAP option tells the
linker to create a mapfile", <https://learn.microsoft.com/en-us/cpp/build/reference/map-generate-mapfile>);
winegcc hands an unrecognised `-Wl,` option to the linker unchanged (Wine 10.0
`tools/winegcc/winegcc.c`, as it does `-Wl,-timestamp:0`). The maps stay outside the image:
`upper_dlls.copy_link_map` copies a map beside a staged PE only for the image's symbol map, and
`scripts/build_image.py` (around line 1244) adds only `staged_dir / dll["path"]` of each staged
DLL, programs and type libraries by name, never a `.map`.

## 3. Evidence

H0 (production loader model, `test_production_loader_h0_binding_of_each_reused_dll`): all 31
reused PEs bound; every row equals the previous record's row, the two changed PEs included
(comdlg32 9/9 and shell32 7/7 DllMains observed).

H1 (i386 adapter, seccomp on, `test_h1_dllmain_attach_detach_of_each_reused_dll`): all 31
`loaded`, every attach TRUE, attach and detach sets equal, `mappings=0 shared_objects=0`; the
changed PEs attach the same DLLs as before (comdlg32: msvcrt, shcore, user32, gdi32, shlwapi,
shell32, comctl32, comdlg32; shell32: msvcrt, shcore, user32, gdi32, shlwapi, shell32). Adapter
ntdll `0d126b9901c4cba033fe0d2fdb63ffd41a35ecc56bc3c7f16269f3bdf1365ef8`.

Upstream conformance units (`wine_upper.py conformance-build build/win32/upper`, then
`test_h1_upstream_conformance_units`, 845 s): all 44 units ran; 21 completed, 4
completed-then-faulted, 11 crashed, 7 timed out, 1 exited, as recorded before for the 42 units
the previous record held. Every comdlg32 row (finddlg 43/18, fontdlg 8/5, printdlg 15/0 completed;
filedlg c0000005 on the adapter, as before) and every shell32 row (brsfolder completed, shellpath
completed, shlexec exited 3, systray timeout, shelllink/shellole/shlfileop/shlfolder c0000005) is
identical to the previous evidence. The two rows the previous record lacked, `rsaenh:rsaenh`
(257/240) and `serialui:confdlg` (32/18), completed (fx-gap61 added their programs after the last
conformance record). Two counts of units that load neither changed PE moved: comctl32:datetime
151/104 → 149/102 (the unit works on the current date) and advapi32:crypt 26 → 27 failures (the
core ADVAPI32, whose hash moved, forwarding to the unchanged ADVCRYPT; the cause was not
investigated here). Every unit shows the same three extra `W32_COUNTER` answers as the H1 rows.

`record-evidence` qualifies the same 30 PEs as before (WININET stays in
`PENDING_QUALIFICATION`), so the guest table (`upper_fixture.staged_table`, generated at image
build time) and the `f5-core` `w32-upper-dlls-qemu-t23` counts (30) are unchanged.

### The evidence rows of byte-identical PEs

The rerun H1 rows of the 29 byte-identical PEs are not byte-identical to the old ones, and the
record keeps the complete current run rather than splicing old rows into it. Their outcome,
exit, attach and detach lists and gate calls are identical; only the `resources` diagnostic
counters moved, because 51 core PE hashes and the adapter ntdll changed since the last
evidence: three more ENOSYS answers to `W32_COUNTER` (operation 0x2, KERNEL32's
GetTickCount/QueryPerformanceCounter path when no shared tick page is mapped, as in the adapter;
`sdk/win32/kernel32/time.c`), eleven more kernel records, and two host allocations fewer for the
USER-based closures. The same counters move for every reused PE alike, the unchanged ones included. The `h0`/`h1` objects carry one core-hash set and
one adapter hash for all their rows, so old rows recorded against another core would be
relabelled with this core's hashes. The old evidence of the two changed PEs is gone (not
relabelled).

## 4. H1 harness: SendMessage between two processes

`tests/host/win32/wine/test_help_deployment.py` `test_whole_viewers_on_confined_runtime` stopped
at WinHelp's `SendMessageTimeoutA(viewer, WM_COPYDATA, …)` to WINHLP32 (another adapter process):
`h1_game.c` refused every thread outside its own process with ERROR_INVALID_THREAD_ID (1444),
although the kernel finds a send's receiver among every process's threads
(`src/kernel/proc/win32/message.c` `thread_id`) as Wine's server does (Wine 10.0
`server/queue.c` `DECL_HANDLER(send_message)`: `get_thread_from_id`). Microsoft Learn,
SendMessage (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendmessage>):
"If the specified window was created by a different thread, the system switches to that thread";
"Messages sent between threads are processed only when the receiving thread executes message
retrieval code"; "The sending thread is blocked until the receiving thread processes the
message. However, the sending thread will process incoming nonqueued messages while waiting for
its message to be processed."

Test-only change (never in an image): the run's host keeps the send records of such sends
(`host_services.py` `SendRelay`, request kind 7) and `h1_game.c` uses it for a thread of another
process: START/NOTIFY leave the record, the receiver's waits see it (PENDING, folded into
`sends_waiting`, a "none" trusted for 4 ms), GET takes it, REPLY stores the result (WM_GETTEXT's
text too), POLL_REPLY collects it, CANCEL drops it. The refusals are the kernel's: a notify never
carries a string to another process (1159), a raw string pointer or pointer-bearing system
message is refused (87), copies are bounded at 64 KiB; when a process ends, its sends are
dropped and the sends it had not answered complete with ERROR_SERVICE_NOT_ACTIVE (1062), as
`w32_messages_thread_died`/`w32_queue_destroy` do. H1 thread IDs are Linux TIDs, so the
receiver's process is the session whose process has that TID. A run without a host keeps 1444.

A relayed send that the receiver has not seen yet is new input: the adapter adds QS_SENDMESSAGE
to its changed bits, as the kernel's enqueue does, so a `MsgWaitForMultipleObjects` without
MWMO_INPUTAVAILABLE (W32_WAIT_NEW_INPUT) ends for it. The first relay version lacked this and the
regression run caught it: `test_census_media` Inno Setup 4 timed out in its uninstaller. Inno
Setup's uninstaller (jrsoftware/issrc `Projects/Uninstall.pas`, tag `is-5_5_9`,
<https://raw.githubusercontent.com/jrsoftware/issrc/is-5_5_9/Projects/Uninstall.pas>) runs a first
phase that waits with `MsgWaitForMultipleObjects(1, ProcessHandle, False, INFINITE, QS_ALLINPUT)`
on the second phase, which sends it `WM_KillFirstPhase` (`WM_USER + 333`); its window procedure
answers `PostQuitMessage(0); UninstallExitCode := 0`. With the fix, on the same media:

| Inno Setup 4.2.7 uninstall | first phase exit | second phase exit | files left in the program folder |
| --- | --- | --- | --- |
| without the relay (`HEAD` harness: the send fails with 1444) | 1 | 1 | 1 (`unins000.exe`, still running) |
| with the relay | 0 (got `WM_KillFirstPhase`) | 1 | 0 |

Inno's own setup also sends its first process a notify across processes (`WM_USER + 150`,
W32_MSG_NOTIFY): without the relay it failed with 1444, with it the record is queued for that
process (seen in a diagnostic run; its retrieval was not traced).

Result (A/B on this tree: the case run with the `HEAD` versions of `h1_game.c` and
`host_services.py`, then with the relay): `FAIL WinHelp launch and real HLP context` before, gone
after; WinHelp's launch and `HELP_CONTEXT` request now reach WINHLP32 and are answered. The
acceptance still fails, at two steps that are not H1's send path:

- `Wine WinHelp RichEdit child exists`: the caller looks up WINHLP32's RichEdit child with
  `GetDlgItem(main, 0x701)` on the other process's window. Production USER32's `GetDlgItem`
  searches only the caller's own window table (`sdk/win32/user32/dialog.c` `children()`), and
  `GetWindowRect` fails with 1400 for another process's window (`windows.c` `GetWindowRect`),
  while `IsWindowVisible`/`IsWindowEnabled` already fall back to the w32srv window directory
  (`foreign_style`). Windows answers these for any process's window, so the guest has the same
  gap: a production USER32 area (cross-process window queries), not the harness.
- `real CHM viewer window`: HHCTRL creates `HH_Parent`, its `HH_Child` panes and the size bar,
  then `HH_DISPLAY_TOC` returns NULL: the body view (`sdk/win32/help/help_browser.c`) needs the
  native NetSurf process over native channels and shared surfaces (`int 0x80` `CIUKI_SYS_*`), which
  the H1 adapter cannot run (fx-redswin32 decision D1).

## 5. Test changes

- `test_fd31_tree.py`: 0039 is part of `wu.PATCHES` and of the record now, so the unit is built from
  the recipe itself; the test asserts both (the "held out" stand-in is gone).
- `test_crypt_modules.py`: it required fx-gap61's four patches to be the last ones of the recipe;
  fx-sshchk appended 0047 after them. The four patches must now be one block in recipe and record
  order; the modules are still the last four (`MODULES[-4:]`), which is what keeps every recorded
  base in place (bases follow `MODULES`, not the patch order).
- `test_host_services.py` `SendRelayTests`: the relay's records on real Linux thread IDs (this
  process sends, a child process's thread receives): copied send/GET/REPLY/POLL, the newest pending
  token (new input), WM_GETTEXT output, notifies, the kernel's refusals, CANCEL and process exit.

## 6. Results (host, this worktree, each module alone, `nice -n 19`, final code)

| Module | Result |
| --- | --- |
| `wine.test_wine_upper` | 26 OK, no skip (H0, H1, conformance units, fixture dry run) |
| `wine.test_upper_dlls` 9, `test_cached_upper` 16, `test_fd31_tree` 3, `test_installer_ui` 2, `test_wine_help` 7, `test_filedlg` 2, `test_folder_options_patch` 4, `test_crypt_modules` 9, `test_h1_alertable` 1 | all OK, no skip; `test_filedlg`'s upstream `comdlg32:filedlg` unit: 281 executed, 0 failures, exit 0 |
| `wine.test_help_deployment` | 7 of 8 OK; `test_whole_viewers_on_confined_runtime` fails (section 4) |
| `installers.test_host_services` (30, with `SendRelayTests`), `test_protocol` 8, `test_amendment6` 6, `test_flow_fixtures` 21, `test_h1_threads` 1, `test_dlgthread` 2, `test_shellreboot` 4, `test_ikernel` 5, `test_nsis_gui` 1, `test_installers` 10, `test_installer_media` 30, `test_census_shell` 4, `test_census_wait` 31 | all OK |
| `installers.test_census_media` | 52 OK (3,092 s); with the first relay version Inno Setup 4 failed (section 4) |
| `installers.test_quake3` 5, `test_titles` 12, `test_worms` 2, `msi.test_msi` 7, `d3d.test_d3d` 13 | OK with their environment skips (1, 3, 1, 1, 8) |
| `installers.test_is5boot` 14, `test_halflife` 5 | OK; 7 and 5 skips: the original Half-Life CD is not mounted |
| `dialogs.test_dialogs` 40, `audio.test_audio` 10 | OK |
