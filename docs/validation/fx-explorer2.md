# Files Explorer parity, second pass

Directive: `docs/directives/fx-explorer2.md`, including all seven lines. Checked
with `date -Iseconds`: 2026-11-15T16:03:52+01:00. No additional amendments or lead
notes occur in that file. The first-pass report is absent from the main checkout.
The detailed checklist and exact host commands are in
`build/codex/fx-explorer2-report.md`.

## Research and implementation decisions

The owner's read-only Windows 98 Resource Kit extraction was consulted directly;
its text is not redistributed. References below are HTML source line numbers.

| Source | Relevant behaviour / decision |
| --- | --- |
| RK, Appendix G, `wrkappg_1.htm:12-278` | Object shortcuts, modified mouse actions, F4 address list, F6/Tab pane movement, Backspace, Ctrl+A/Z, tree arrows and numeric keypad +/−/*. Preserve the existing input routes and their host replays. |
| RK, chapter 6, `wrkc06_2.htm:242-344` | Folder Options General/View, classic/single-click styles, Map Drive toolbar preference, file extensions, descriptions and customization. Preserve the first pass's existing options and shell namespace. Active Desktop/HTML remains the directive's explicit exclusion. |
| RK, chapter 25, `wrkc25_3.htm:13-40` | File Types, associations and ShellNew for File/New and desktop creation. Retain the shared HKCR/model implementation. |
| RK, chapter 10, `wrkc10_5.htm`, Managing the Recycle Bin | Ordinary deletion uses the Bin; immediate deletion and its confirmation remain distinct. |
| Microsoft [SHFileOperation](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shfileoperationa), Return value and Remarks | Copy/move/rename/delete and cancellation are distinct outcomes; completed work must not be inferred from a zero error alone. `FOF_ALLOWUNDO` enables recycling. This modern API page corroborates those semantics, rather than establishing the full Windows 98 menu inventory. |
| Microsoft [Managing the File System](https://learn.microsoft.com/en-us/windows/win32/shell/manage#moving-copying-renaming-and-deleting-files) | Shell operations use qualified paths and expose progress/error feedback. Do not adopt its Windows 2000 connected-HTML-file behaviour as a Windows 98 requirement. |
| Linux man-pages project, [close(2), error-return caveats](https://man7.org/linux/man-pages/man2/close.2.html) | A failed close may already have released the descriptor. This is relevant to the host POSIX VFS (`apps/files/vfs.c:114`) and the fake VFS, whose close releases its handle before returning an injected failure. It is a descriptor-safety reference, not Windows 98 shell evidence. The Open Group pages returned HTTP 403 and were not relied on. |

The concrete second-pass gap was that transfer errors ended with an OK-only
dialog. The directive explicitly requires Retry. Retry therefore belongs at the
failed I/O call on the existing worker, before cleanup and before advancing the
recursive frame, byte offset or completed-item counters. It must not restart the
whole selection: that could repeat completed moves or deletions. The worker
sleeps on its existing condition variable while the UI presents Retry/Cancel;
the mailbox lock never covers filesystem I/O. Cancel runs ordinary cleanup,
preserves completed objects and the previous destination, and reports cancellation.
No panic path, kernel ABI change, new SDK interface or vendor code is required.

Go / Home and Alt+Home use `profile_home()` and the ordinary navigation/history
path. The directive names Home without a target; the implemented interpretation
is the active user's native home folder (`/Documents` without a profile), not an
undocumented assertion about the Windows 98 browser home-page setting. An optional
clarification was requested and the report retains that decision for the lead.

Recoverable errors are in-use (`EBUSY`), write-protection (`EROFS`), insufficient
space (`ENOSPC`), and access/read-only refusals (`EACCES`/`EPERM`). Retry repeats
the actual failing call, including partially written buffers. Directory enumeration
discards a failed partial listing before trying again. Close failures remain
terminal because a failed close does not establish that the descriptor remains
open. Metadata failures retain the existing warning policy. A published
cross-volume copy whose original cannot be removed retains both copies and the
existing named warning.

## Host evidence

The final fixed-state `nice -n 19 python3 -B -m unittest
tests.host.desktop.test_deskui` run passes all 42 tests. Desktop folder, taskbar
and Recycle Bin suites pass (one, one and four tests respectively), including
the new desktop Retry/Cancel input paths, 147 taskbar render-equivalence checks
and the existing pinned Files/desktop frames. The Files localization check
passes for 1,033 marked strings. Exact commands and results are in the report.

Fault injection covers eleven I/O boundaries, same/cross-volume moves, completed
siblings, partial writes and partial enumerations, all five recoverable errno
classes, an existing destination, a later job and destruction while paused.
The new dialogs are checked in English/Italian through the real toolkit/worker;
their full/incremental redraws agree and the Italian reason variants were
visually inspected without clipping. Existing golden pins are unchanged.

The first broad sweep found that asking for Retry after a copy's publication
interrupted the existing retained-source batch outcome. That regression was
corrected: a refusal to delete a published copy's original still keeps both
copies, continues the batch and reports each name. Focused replays and the
final full sweep pass after that correction.

The shared `test_file_operations` suite runs with its existing
`detect_leaks=1`. All four executables reach functional PASS output but exit
fatally when LeakSanitizer attempts ptrace/thread inspection, which this sandbox
forbids. This is a non-green gate; leak freedom remains unverified. No sanitizer
override or host-policy change was made.

Host evidence is not a claim of guest or hardware qualification. Image builds,
QEMU, systemd scopes, commits, integration and diary entries belong to the lead
and were excluded by the task.
