# Integrated desktop frame and row-lifetime review

Directive `fx-pins46` compares the integrated tree with `dd6a10f74`.
The directive names no external primary sources. The implementation review uses:

- [Microsoft, Layout](https://learn.microsoft.com/en-us/windows/win32/uxguide/vis-layout)
  and [User Interface Text](https://learn.microsoft.com/en-us/windows/win32/uxguide/text-ui):
  size controls to their variable and localized content. These later design
  guidelines support the existing fx-accountsui sizing decision; they are not
  treated as a Windows 98 pixel specification.
- [Microsoft, MessageBox](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-messagebox):
  message boxes expose their configured action buttons and return the chosen action.
- [Microsoft, About List-View Controls](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview):
  Details displays each item's label, icon and subitems in columns.
- [Clang, AddressSanitizer](https://clang.llvm.org/docs/AddressSanitizer.html):
  heap-use-after-free is an error detected by the sanitizer; fix the lifetime
  rather than suppressing the report.

Repository comparison: fx-accountsui added content measurement to
`files_layout()`. `scan_poll()` replaces and frees the previous model entries,
then calls layout before `files_update()` rebinds row labels to the new entries.
The external-writer test reaches this sequence when a directory entry is added
or removed in Details view. Its ASan report points from `du_list_text_width()`
to the freed model allocation. This is a regression in fx-accountsui, independent
of fx-filesops' registry transport.

Decision before implementation: drop the premature layout in scan completion.
`files_update()` already rebuilds the rows and calls layout immediately after
publishing their current pointers and count. Keep that ordering for every scan
kind and retain content-based Details sizing and explicit user widths. The
existing sanitizer test covers add/remove and idle metadata polling; extend its
structural-change assertions to check current row bindings and empty/nonempty
navigation. No public ABI or SDK header changes are needed.

The before/after frame classification, individual hashes, PNG pairs and exact
host-test results are recorded in `build/codex/fx-pins46-report.md` and its
`build/codex/fx-pins46/` evidence directory. Only visually reviewed intended
changes may update golden hashes. These are host renders, not image or hardware
evidence.

## Additional full-suite findings

The full desktop sweep reaches further Files fixtures than the initial failure
list. `files_ui_test.c` installs a synthetic 220-by-150 list viewport before
calling `files_update()`. Since fx-accountsui added a layout pass to that update,
the viewport is immediately restored to the full window. The horizontal-list
edge-scroll test then cannot scroll three columns, and fails before its frame
pins are checked. This is a stale test setup, not a failure to scroll the
requested viewport. Set the synthetic viewport after updating rows;
retain the existing repeated-scroll, reverse-scroll and DragLeave assertions.
Microsoft's [IDropTarget::DragOver](https://learn.microsoft.com/en-us/windows/win32/api/oleidl/nf-oleidl-idroptarget-dragover)
confirms that drop feedback depends on current pointer coordinates and must
remove obsolete target feedback. The fixture continues exercising those
production paths and preserves its existing edge-scroll requirements.

The G6 Properties and full Files UI frames must also be rendered on dd6a10f74
and the integrated tree before any further pin change. Review their background
Details columns and native-program icons separately from their modal content.

## Completed visual review

The full sweep expanded the five initial frame tests with Properties, full Files
UI, Find Files, Recycle Bin and both V3 Add/Remove themes. All 124 baseline hashes
match the original pins. The paired integrated renders contain 74 intended
changes and 50 identical frames. Each change is attributed to fx-accountsui:
measured Details data columns (including backgrounds behind modal windows),
respect for hidden Control Panel tabs, measured Multimedia action rows, or the
four-pixel extension that contains Add/Remove content. The six-column Recycle
Bin row grows with its data, as the existing column-sizing policy allows.
The program-icon frames remain identical; no fx-progicon icon change is pinned
by this task. No modal Properties/Find/Recycle content change was hidden by a
background-only re-pin. The report lists every frame, changed-pixel bounds and
both PNGs.

The full host sweep also exposed sandbox limits. A separate Python socketpair
probe reproduces `send(MSG_NOSIGNAL)` failing with EPERM, explaining the Mail
peer-send and Telnet handshake assertions. Linux i386 execution is rejected
with SIGSYS, and LeakSanitizer cannot inspect processes in this sandbox. Those
outcomes remain failures/skips, with no sanitizer suppression or network-policy
workaround. A local compiler wrapper uses the integrated worktree's read-only
SDK sysroot and a writable worktree-local temporary directory. Its ABI header
matches this source byte for byte; the pinned compiler/linker and ABI flags are
unchanged (the original SDK had stale headers and an unwritable wrapper temp).
This changes no public source header or ABI record.
