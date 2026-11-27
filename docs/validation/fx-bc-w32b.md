# fx-bc w32b: shell, file drops and runtime evidence

Research performed on 2026-11-06. Scope: W32-7, W32-9, W32-10,
W32-11, DD-2, DD-5 and DD-6 of the feature inventory.

## Sources and implementation decisions

- Windows 98 Resource Kit, Appendix G, `wrkappg_1.htm`, and chapter 25,
  `wrkc25_4.htm`, Table 25.3 (read from the owner's read-only extraction):
  Ctrl requests copy, Shift requests move and Ctrl+Shift requests a link.
  Preserve explicit modifiers and the source's allowed effects; extend the
  shared Files/desktop policy to default program objects to shortcuts.
- [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links):
  selecting a link searches for a moved target and updates the link. The
  existing local search already offers heuristic candidates for confirmation.
  Automatically accept only a unique saved device/inode/type/size/time match;
  retain confirmation for weaker matches, cancellation, search bounds,
  same-volume isolation and atomic publication with a stale-edit check.
- [WM_DROPFILES](https://learn.microsoft.com/en-us/windows/win32/shell/wm-dropfiles),
  [DragQueryFileW](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-dragqueryfilew)
  and [DragQueryPoint](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-dragquerypoint):
  an HDROP contains multiple paths and a client/nonclient drop point. Complete
  the platform-owned query functions over the existing global-memory object;
  preserve its lifetime until DragFinish, bounded reads and Unicode paths.
- [DoDragDrop](https://learn.microsoft.com/en-us/windows/win32/api/ole2/nf-ole2-dodragdrop):
  use the existing drag session and target registration; opening/printing a
  dropped document is a copy effect and never deletes the source.
- [The Taskbar](https://learn.microsoft.com/en-us/windows/win32/shell/taskbar)
  and [Shell_NotifyIcon](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shell_notifyicona):
  retain the existing desktop broker for taskbar, flash, activation and tray
  ownership; validate these paths rather than introducing a second broker.
- [File Types and File Associations](https://learn.microsoft.com/en-us/windows/win32/shell/fa-intro):
  document actions belong to the registered application. Printer drop support
  must explicitly report unsupported formats rather than send arbitrary binary
  data as text. Native text/image rendering may reuse the existing spooler.
  [Verbs and File Associations](https://learn.microsoft.com/en-us/windows/win32/shell/fa-verbs)
  defines application-owned `printto`; invoking arbitrary registered printto
  commands is still a remaining item, not supplied by the native renderer.
- Resource Kit chapter 28, `wrkc28_4.htm`: Windows 98 Win16 cooperation is a
  subsystem in its System VM; DOS V86 sessions are separate. W32-7 depends on
  the directive's dedicated `w16rt` and `w16ui` lanes. This lane must not
  duplicate their selector/runtime/USER implementation.
- Resource Kit chapter 25, `wrkc25_4.htm`: compatibility is application-specific.
  W32-11 remains subject to the compatibility matrix's integrated title gates;
  a host fixture is not evidence that every original application runs.
- [GetShortPathName](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getshortpathnamew):
  short-name resolution can require querying parent components and can fail
  when aliases or access are unavailable. Reuse the existing FAT alias resolver
  for DOS drops and propagate failure; never manufacture an 8.3 name.

## Verification

The implementer ran host checks only. QEMU, image construction and hardware
qualification belong to the lead. The exact command/result table is in
`build/codex/fx-bc-w32b-report.md`.

### Implemented paths and bounds

- `apps/files/model.c`, Files and the desktop share the new program-selection
  default. Program-only selections use Link when allowed; explicit modifiers
  win, mixed selections retain the volume policy. Installed native programs
  under `/Programs` are recognised without opening file contents during motion.
- The existing `link_recovery.h` search remains local to the original volume,
  bounded to 128 directories/2,048 entries and cancellable by the launch worker.
  A unique saved inode/device/type/size/time match outranks heuristic lookalikes
  and updates the shortcut automatically. Name/suffix heuristics still ask.
  The shortcut is reread before publishing; an automatic candidate's metadata
  is revalidated. Atomic publication and existing sync/error handling remain.
- `sdk/win32/shell/utility.c` implements HDROP A/W/count/point queries. It
  validates the full MULTI_SZ before exposing any item, handles short buffers,
  preserves UTF-16 names and balances GlobalLock/Unlock. The SDK export set and
  ABI oracle explicitly cover the two new forwarding names; no public record
  or numeric constant was added. The API reference generator made no changes.
- DOS drops register through the existing v2 protocol and use the existing
  clipboard typist without modifying the clipboard or appending Enter. The
  entire drop is validated and staged before any key is admitted. Limits are
  128 objects and 16 KiB of staged text. Busy input, unsupported aliases/drives,
  malformed/control-byte paths and UNC objects are refused.
- Repository inspection found the existing DOS launch resolver in
  `apps/desktop/win32_launch.c`: FAT's actual 8.3 aliases, including parent
  components, and DFV2's host-system-volume D:/first-removable-volume E: map.
  Drops reuse it through the private `desk_w32_dos_path` entry point. The media
  query moved into that shared compilation unit; no kernel ABI changed.
  Tests deliberately supply `TWOWOR~2.TXT`, proving that no guessed `~1`
  alias or desktop C: letter is inserted.
- The Printers list accepts files onto an actual printer row. A background
  worker reads bounded regular files (16 MiB), renders supported text/image
  formats with the existing viewer and print libraries, and submits to the
  selected printer's existing spool queue. Counts, errors and selection remain
  visible. Unsupported application document formats are explicitly refused.
  The existing stb notices remain; no new upstream code was vendored.

### Host evidence and frame review

- `test_fx_bc_w32b`: four passing checks: independent UBSan DOS, printer and
  shortcut suites, plus 13 native i686 object compilations using the installed
  SDK's actual flags (including its 4 KiB frame limit).
- `test_drop`: UBSan passes. ASan/UBSan assertions finish; LSan is explicitly
  skipped only after its sandbox thread-inspection failure. Leak detection
  remains enabled.
- Desktop folder replay passes, including the real executable Link cursor,
  actual shortcut creation, retained source, Bin confirmation and taskbar hover.
  All 25 existing rendered frames and transfer hashes remain unchanged.
- Files UI replay passes its 35 existing frames. Installer shell tests pass
  five checks (including independent file/registry/link manifests and PE
  export/layout checks); two LSan checks are explicitly unavailable.
- Native service/lifecycle and registry/launch adapter checks pass, including
  existing distinct native cwd. The earlier inventory claim that native cwd
  was refused was stale; no new cwd implementation is claimed.
- The required ABI command generates the i686 oracle and completes 3,676
  assertions, then fails during sandbox LSan shutdown. A separately compiled
  UBSan oracle completes the same 3,676 assertions with exit 0. This does not
  replace the required unrestricted LSan rerun.
- Required ASan/UBSan DOS, printer, file-operation and G18 shell runs reach
  their PASS assertions, then fail at LSan thread inspection. G18 exercises
  five production presenters. These are not recorded as fully green runs.
- Substituting the exact pre-change `HEAD` shell makes the new executable-drop
  assertion fail; substituting the pre-change file-operation implementation
  makes automatic persisted repair fail. Both files were restored in `finally`
  blocks. No version-control mutations were performed.
- Reviewed real-toolkit PNGs in `build/codex/fx-bc-w32b-frames/`:
  `printer-drop.png` shows the focused target, queued document and completion
  count without clipped controls; `desktop-fx19-drag.png` retains the drag
  image/selection and approved portrait; `g19-shortcut-target.png` retains the
  shortcut wizard's edit focus, buttons and English copy. Existing frame pins
  were not changed.

### Round 1 remaining work and lead integration checks (superseded below)

The lane is **not fully closed**: W32-7 depends on the dedicated w16rt/w16ui
lanes; W32-11 still needs the original-title integration gates. Same-volume
automatic native shortcut recovery does not implement distributed/cross-volume
tracking or the Win32 IShellLink::Resolve moved-target search. Printer-list drops
do not implement arbitrary application-owned printto handlers or individual
desktop printer objects. No implementation-scope decision was taken on behalf
of the lead to remove these requirements.

1. Rerun the required sanitizer suites and ABI section where LSan can inspect
   threads, retaining leak detection.
2. After integration and one canonical image, run the short boot smoke and the
   mandatory `acc-t23` suite on the `qemu-t23` profile under the repository caps.
3. Exercise file/program drag with every modifier, same/cross-volume and a
   right-drag menu; verify copy/move/link cursors and preserved program sources.
4. Drop Unicode multi-file data onto a real ANSI and Unicode Win32 receiver;
   test DragQueryPoint and HDROP lifetime across a second drop, then tray,
   FlashWindow, Alt+Tab, taskbar hover and clipboard integration.
5. In a real CiukiDOS prompt, drop host-system and removable files with long
   names/alias collisions; verify D:/E: mapping, actual opened files, no Enter,
   focus loss/retry and removal during resolution.
6. Drop text and an image onto two printers, including a paused/offline queue;
   verify target, deferred job, output and unsupported-format status. Close
   the source and printer windows while jobs complete.
7. Move/rename a shortcut target, restart the desktop and reopen it; verify the
   persisted target, arguments, cwd, hotkey, show state and icon. Exercise
   ambiguous/read-only/cancelled repairs and same-volume search limits.
8. Integrate the Win16 lanes and run the approved original application/game
   matrix. Only the lead can attach results to the canonical image SHA-256 and
   qualify the T23 hardware self-test paths.

## Round 2 decisions (2026-11-06)

Windows 98 is the rule for the remaining implementation choices.
[Microsoft's tracking description](https://learn.microsoft.com/en-us/windows/win32/fileio/distributed-link-tracking-and-object-identifiers)
requires NTFS 3.0 for the Distributed Link Tracking services; FAT shortcuts
use heuristic tree searches. Implement that Windows 98 fallback across mounted
local volumes, preserving ambiguity, cancellation and search exhaustion errors.
Do not claim an NT domain tracking service as a Windows 98 dependency. Win32
IShellLink::Resolve must perform the same class of search, respect NOSEARCH,
NO_UI (including its timeout), NOUPDATE, and retain all other link properties.
[Resolve](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishelllinka-resolve)
and [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links)
are the API sources; native confirmation remains required for heuristic matches.

[Registered printto verbs](https://learn.microsoft.com/en-us/windows/win32/shell/fa-verbs)
belong to the document application. Resolve the actual HKCR command, substitute
the document, selected printer, driver and port, and dispatch through the
existing desktop launch service. Prefer a registered handler to the built-in
text/image renderer; an absent handler permits that renderer's supported formats.
Create individual printer shortcuts from Printers using ordinary desktop links
to the printer's stable queue selector, and recognize them as copy-only drop
targets. Missing/replaced printers must be refused rather than redirected to
the default printer.

The Resource Kit Appendix G and chapter 25 describe drag modifiers and document
launches; chapter 28 describes Win16 cooperation in its shared subsystem. The
fx-bc-big directive explicitly assigns the selector/NE runtime to w16rt and
Win16 USER/GDI to w16ui. Shell integration in this lane must preserve those
interfaces, without substituting a DOS V86 session for a Win16 process.

## Round 2 implementation and final row state

Recorded after `date -Is`: 2026-11-06T03:04:22+01:00. Round 1 text above
is historical evidence; this section supersedes its implementation gaps.

| Row | Final implementation state | Qualification still required |
| --- | --- | --- |
| W32-7 | Existing launch classifier preserved. Mandatory runtime and Win16 UI remain assigned explicitly to w16rt/w16ui by fx-bc-big; this worktree contains only the earlier NE parser/relocator. | Integrate and validate those implementations. This row remains missing here. |
| W32-9 | Shell integration and HDROP query/lifetime paths implemented and host-checked. | Integrated original clients and hardware. |
| W32-10 | Native cross-volume repair and Win32 moved-target Resolve, flags, timeout, ambiguity and explicit target chooser implemented. Existing shortcut properties/cwd preserved. | Integrated runtime and hardware. |
| W32-11 | Shell, installer, launch and print integration host regressions pass within their stated scope. | Original-title matrix, canonical image and hardware; no original-title completion claimed. |
| DD-2 | Shared program-default Link and explicit modifier policy retained; real desktop replay passes. | Guest/hardware confirmation. |
| DD-5 | Native/Win32 file drops plus DOS quoted actual aliases with no Enter implemented. | Actual guest access to the delivered DOS paths. |
| DD-6 | Printer rows, individual printer shortcuts, registered printto and native rendering fallback implemented; Bin/taskbar paths retained. | Actual application print output and physical queues. |

### Resolution details

Native recovery now enumerates mounted volumes through `/mnt`; name matches
can still be proposed after content edits, and require confirmation. A unique
saved inode/device/type/size/time match remains automatic. Cancellation, the
128-directory/2,048-entry limit, exhausted/ambiguous search errors, candidate
revalidation, stale-link reread and atomic publication remain in force. Searches
do not walk `/Network` or Recycle Bin storage. Mounted-letter support is shared
with the filesystem/network lanes; no NT domain tracking service is invented.

Win32 Resolve uses Unicode file APIs, saved v4 metadata and the public file
information identity; it searches the old parent, original drive and fixed
local drives. It deduplicates directories, avoids reparse traversal and recycle
stores, and is bounded to 1,024 directories/65,536 entries plus the documented
NO_UI timeout (3 seconds by default). NOSEARCH and NOUPDATE are respected, and
an exhausted search never silently selects an incomplete match. Ambiguous or
missing targets use the existing common Open dialog unless NO_UI suppresses it;
Cancel preserves the target. The private Windows 98 OPENFILENAME v4 record has
all 20 field offsets, size and alignment in the ABI compile oracle, on i386 and
the native-width fallback. Its shared declaration also prevents a sanitizer
function-type mismatch at the host DLL stand-in.

Sources for the chooser: [GetOpenFileName](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/nf-commdlg-getopenfilenamew)
and [OPENFILENAME](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-openfilenamew).
The version-4 prefix is used; later NT-only trailing fields are not passed.

### Printer dispatch details

The actual shared HKCR printto command is expanded with `%1` document, `%2`
printer, `%3` driver and `%4` port. Registry environment expansion is retained;
substituted names are not recursively expanded. The native driver/port strings
match the existing Win32 EnumPrinters representation (`CiukiOS native` and the
configured native port). Command parsing remains separate from process spawn;
no host shell is involved. The Win32 ShellExecute printto route accepts the
same operands, and refuses a missing operand used by its template.

The worker stages counted launch records in the caller's private temporary
directory. The UI thread submits one correlated desktop request at a time and
retries local queue backpressure. It counts success only after the matching
TASK_RESULT; stale replies are ignored. Worker completion precedes dispatch.
Closing while an operation is in flight waits for its correlated completion,
then closes and cleans staged links. End-session queries explicitly veto while
busy and agree when idle, rather than leaving a session query unanswered. Unsupported formats with no printto handler retain an
explicit error. Built-in text/image rendering and the existing spooler remain
the fallback. All document sources remain intact.

Printers' Shortcut button creates a collision-safe ordinary desktop link to
`/Programs/printers` with the selected queue slot and name. Its existing Tango
program icon and the shell's ordinary program-drop route are reused. A missing
or renamed queue is refused, rather than redirected to the default. No mascot
or system icon asset changed. The target application accepts the selector plus
multiple file arguments, so desktop drops use the same printing worker as rows.

### Verification and limits

The report preserves all round-1 results and adds exact round-2 commands and
logs. Supplementary direct ASan/UBSan runs use `ASAN_OPTIONS=detect_leaks=0`,
as requested for this ptrace sandbox; leak settings in repository test scripts
are unchanged. Their LSan failures/skips remain explicitly unavailable leak
evidence. ABI target extraction, i386 compilation and 3,676 runtime contract
checks pass before that environment-only LSan shutdown failure.

The real toolkit printer frame `printer-drop-r2.png` was reviewed: the Shortcut
button, printer selection, job row and completion count are readable without
clipping. The desktop replay retains all 25 frames and existing transfer pins;
the Files replay retains its 35 frames. A real printer-shortcut drag verifies
copy-only feedback, the chosen queue/document broker record and retained source.
The complete native i686 Printers ELF links against toolkit/registry/model/spool
code; this is a cross-compiled application check, not an image build.

Replacing only Win32 `link.c` by its exact HEAD source fails the new moved-link
assertion; replacing only `execute.c` fails the new printto assertion. Both files
are restored in finally blocks. These are behavioural baseline failures.

No owner preference is pending. No independent shell implementation gap from
round 1 is deferred. W32-7 requires the explicitly assigned Win16 lanes and
W32-11 requires original-title integration evidence; both remain mandatory beta
requirements. QEMU/image/hardware work was prohibited in this worktree, and
none was performed. The earlier lead checklist remains the runtime checklist,
with cross-volume search, Resolve flags/chooser and actual printto applications
added to it.

## Fix-round research and decisions

Recorded after `date -Is`: 2026-11-06T04:06:35+01:00.
The lead's two P2 findings are reproducible with new behavioral assertions
against the preserved round-2 implementation: reload after UPDATE still reads
the old target, and 128 unrelated root-volume directories prevent repair on D:.

[Microsoft Resolve remarks](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishelllinka-resolve)
require automatic persistence when UPDATE repairs a moved/renamed target in a
link loaded through IPersistFile. Use the existing persistence path, propagate
its errors, and keep NOUPDATE dominant. An ordinary Resolve without UPDATE
changes only the in-memory link and remains dirty. Test release and fresh Load
without a client Save, preserving all other link fields.

[Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links)
describes nearby heuristic search before other local volumes. Preserve the
original-volume search with its own 128-directory/2,048-entry budget; only a
complete miss proceeds to other volumes with a fresh budget. A failed,
cancelled, exhausted or ambiguous original search cannot publish a candidate
from an incomplete scan. Original-volume matches take precedence over fallback
lookalikes. The Resource Kit Appendix G and chapter 25 source ranges were
reread for the unchanged drag/launch rules. W32-11 still needs original-title
runtime evidence; fixture success cannot satisfy that row.

### Fix-round implementation and verification

Both P2 regressions fail against the preserved round-2 implementation and pass
after the fixes. Resolve now persists repaired loaded links through IPersistFile
Save when UPDATE requests it, propagates persistence errors and preserves
NOUPDATE priority. Tests release the resolving object and create/load a fresh
one without any client Save, independently decode all retained properties and
exercise the missing-directory write error with IsDirty retained.

Native search finishes the original volume before falling back. Each phase has
128 directory slots and 2,048 entry visits; the result's visited count totals
both. The fallback excludes the already-searched original volume. Tests cover
a renamed D: target beside 128 unrelated root-volume directories, a complete
original miss followed by a second-volume match with fresh directory and entry
budgets, and fail-closed original-volume exhaustion. Existing ambiguity,
cancellation, stale-edit, metadata and atomic-publication tests remain passing.

Five focused host tests, the 15 native i686 objects, the full native Printers
ELF, shell PE exports/layout, independent installer manifests, three launch
adapter tests, 25 desktop and 35 Files toolkit frames pass. Required ABI checks
compile and complete 3,676 assertions before the environment's LSan shutdown
failure; an independent UBSan oracle exits 0 with all 3,676 checks. API reference
generation exits 0 without changing generated files. Leak-enabled operations,
DOS, printing and G18 checks complete their assertions then fail at the existing
LSan ptrace limitation; installer/HDROP checks record explicit skips. They are
unavailable leak evidence. No new sanitizer-options override was used.

Exact commands/results and logs are in ROUND 3 of
`build/codex/fx-bc-w32b-report.md`. The retained toolkit printer and shortcut
frames were visually reviewed again; controls/status remain readable and the
approved identity is preserved. W32-11 retains its mandatory original-title
runtime gate, W32-7 retains its assigned Win16 dependencies, and no QEMU/image
or hardware execution is claimed.
