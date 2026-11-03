# fx-os-session: reliable program launches and DOS-window text input

- **Written:** 2026-11-03 23:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-os-session`, branch `wt/fx-os-session` from `wt/beta-img16` (`1a66f0be7`).
- **Source:** the lead-commissioned desktop-OS gap audit `build/codex/os-gap-audit.md` (main tree), item 1, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it. Follow Windows 98 behaviour; the Windows 98 Resource Kit text is readable at `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read-only, never copied into tracked files).

## Audit item 1: reliable program launches and DOS-window text input

**Grouped ownership:** implement the two subparts below under one directive and one file owner; combined size **L**. Their shared production files are the reason for grouping.

### Subpart A

**Inventory rows:** FM-27, W32-10. **Verified state:** substantive partial.

**Evidence:** `apps/desktop/win32_launch.c:75` rejects DOS executable paths containing spaces, a Start in directory different from the executable's parent, and commands above DOSBOX_COMMAND_MAX. `apps/desktop/win32_native.c:383` rejects a distinct native cwd and retains a six-argument limit. `apps/desktop/shell.c:2766` follows link chains but does not search for a moved target. The contract records the restrictions at `docs/design/file-operations.md:257`; `docs/design/file-icons.md:50` describes the completed icon/property work. Existing `tests/host/desktop/file_operations_test.c:62` onward exercises link/association records, while `tests/host/desktop/shell_launch_test.c:1744` exercises a real shortcut launch. Later `fx-lnkicons-report.md:155` explicitly leaves moved-target tracking and native cwd outside its completed scope. `fx-pif-report.md` and the current DOS profile code supersede the old claim that PIF memory/video settings are unapplied.

**Implement:** make Start in effective for native and DOS launches without changing the desktop process's cwd. Carry an explicit executable, arguments and cwd through spawn/VM startup; use the guest's real short alias where its shell needs one, and report a missing working directory accurately. Add bounded, cancellable local shortcut-target recovery using stored identity/name metadata and an explicit repair result. Preserve launch authority, profile restrictions and arguments. Do not add network tracking.

**Windows behavior/source:** Start in and program configuration follow Resource Kit Ch. 25, “Configuring Applications” (`/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc25_3.htm`). [IShellLink::Resolve](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishelllinka-resolve) specifies moved/renamed target recovery. Use local/FAT heuristic recovery; NTFS distributed tracking is a different facility.

**Host tests:** extend launcher and shortcut fixtures with executable and cwd on different folders/drives, spaces, actual aliases, argument preservation, missing cwd, concurrent launches with distinct cwd, unchanged desktop cwd, authorization failures, repaired/missing/ambiguous links, cancellation and link cycles. Add a real native child that reports argv/cwd and a DOS startup replay that verifies its directory before executing.

**Size:** L. **Files/ownership:** `apps/desktop/win32_launch.c`, `win32_native.c`, `shell.c`, `shell_link.h`, native spawn implementation/public interface if required, DOS launch preparation, `tests/host/desktop/shell_launch_test.c` and launcher fixtures. Keep DOS clipboard editing under this directive; apply all `dosbox.c`/startup changes together.

### Subpart B

**Inventory rows:** CB-5, DOS-10. **Verified state:** substantive partial.

**Evidence:** `apps/dosbox/dosbox.c:269` routes toolbar Paste through `db_paste_keys` and explicitly reports a 1023-character ASCII restriction. `apps/dosbox/clipboard.c:185` provides the existing QuickEdit selection path. The production test at `tests/host/desktop/dosbox_properties_test.c:385` explicitly expects UTF-8 é to fail; `tests/host/desktop/dos_clipboard_test.c:96` covers persistent QuickEdit/exclusive settings. `docs/design/system-clipboard.md:190` documents the separate Unicode-to-CP437 menu path; `docs/design/dos-program-properties.md:92` confirms it remains alongside the toolbar path. No later report establishes a merged code-page-aware toolbar implementation; the current rejection assertion remains decisive.

**Implement:** share one text paste engine for toolbar, system menu and QuickEdit. Use the VM's selected OEM page for visible-cell copy and Unicode paste, starting with supported 437/850 choices; expose unsupported conversion honestly. Honor fast-paste policy, marking suspension, focus loss and queue backpressure. Finish exclusive-mouse release/reacquisition feedback using the existing escape chord. Do not interpret pasted text as host commands.

**Windows behavior/source:** Resource Kit Ch. 25 (`wrkc25_3.htm`) describes per-DOS-program mouse and execution policies. [Standard Clipboard Formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats) distinguishes OEM and Unicode text. Code-page metadata must come from the guest, not the native keyboard layout or a hard-coded CP437 assumption.

**Host tests:** run identical Unicode/CRLF/tab text through both command routes and compare emitted guest characters; cover accented CP437/850 characters, unrepresentable input, selection round trips, partial queue admission, focus changes, cancellation, key-release cleanup and exclusive-capture escape. Extend the existing DOS clipboard/properties and VM clipboard suites.

**Size:** M. **Files/ownership:** `apps/dosbox/clipboard.c`, `clipboard.h`, `dosbox.c`, `window.h`, paste helpers, `src/kernel/vm/dosvm_clipboard.inc` and selected-page plumbing; `tests/host/desktop/dos_clipboard_test.c`, `dosbox_properties_test.c`, `tests/host/dosvm_clipboard_test.inc`. This is one DOS-window ownership group.

## Rules

Those of `launch-codex.sh`. Host tests only, one at a time, `nice -n 19`; run the focused tests that prove the change rather than whole-repository suites (owner instruction 2026-11-03: the workstation is shared). The report goes to `build/codex/fx-os-session-report.md`.
