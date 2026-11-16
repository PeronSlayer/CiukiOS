# Files Explorer review corrections

Directive: `docs/directives/fx-explorer3.md`, read in full with the review in
`build/codex/review.md`. Research precedes implementation.

The owner's Windows 98 Resource Kit extraction was read without copying its
text into the repository: Appendix G, `wrkappg_1.htm:196-273`, requires tree
expansion beneath the selected object and Ctrl+Arrow scrolling without moving
selection. Chapter 25, `wrkc25_3.htm:13-40`, describes shared file associations
and ShellNew. Existing Folder Options and Recycle Bin contracts remain covered
by their production host fixtures.

Primary online sources consulted:

- [Microsoft Q133717](https://jeffpar.github.io/kbarchive/kb/133/Q133717/):
  Windows 95/98 Find has directly selectable Date Modified and Advanced tabs.
  Keep criteria available when showing results.
- [Microsoft SHFileOperation](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shfileoperationa):
  distinguish cancelled, failed and completed operations. Retry must preserve
  completed work and repeat the failed boundary rather than the whole batch.
- [Microsoft Managing the File System](https://learn.microsoft.com/en-us/windows/win32/shell/manage):
  common shell actions and document destinations. Its Windows 2000 additions
  do not establish Windows 98 behaviour.
- [Microsoft WNetGetConnection](https://learn.microsoft.com/en-us/windows/win32/api/winnetwk/nf-winnetwk-wnetgetconnectionw):
  mapped drives have a remote resource name distinct from their local letter.

Implementation decisions: retain the existing worker/controller ownership;
keep display strings intact before renderer clipping; resolve addresses and
match names using the installed Latin UTF-8 case pairs; identify UNC volumes
by server/share; use existing cascade and network-provider interfaces where
possible. Never invent physical-media space for a network mapping.

The detailed finding-to-change mapping and exact host results belong to
`build/codex/fx-explorer3-report.md`. Guest and hardware qualification is the
lead's responsibility.

## Additional source checks

Resource Kit chapter 11, `wrkc11_1.htm:186-234`, describes specifying the UNC
printer path and initiating printer installation by opening its queue from
Network Neighborhood/Explorer. The namespace passes both `--add` and the
selected `--network=<UNC>` path; the printer wizard preselects Network and
preserves that path through Finish. It still uses CiukiOS's existing drivers.

[Microsoft's New submenu description](https://learn.microsoft.com/en-us/windows/win32/shell/context-menu-handlers#extending-a-new-submenu)
confirms the shared ShellNew registrations. New, Send To and Arrange use the
existing cascade provider, including mouse and keyboard routes.
[GetDiskFreeSpaceEx](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdiskfreespaceexa)
distinguishes available space from total bytes and accepts UNC paths. The native
media query now reaches the existing session-owned IFS `np_volume` interface
when no physical mount owns the letter. Invalid/overflowing responses fail;
offline drives retain their mapping label rather than inventing a capacity.
Files fetches volume metrics on its scan worker and renders resident snapshots.

The tree grows on demand from its initial allocation. Its explicit safety
ceilings are 65,536 nodes and 250 display levels (the toolkit's depth field is
eight bits), with a visible incomplete-tree explanation on limits, allocation
failure or failed enumeration. The former 256-node/32-level silent cutoffs are
removed. Tree Ctrl+Arrow scrolls without a selection event, including horizontal
scrolling; the directory view shares the existing Details horizontal scrollbar.
Expansion records survive refresh without a fixed-size eviction cache. They
distinguish Desktop, each drive and the remaining shell branches: `*` expands
only the selected subtree, including the special Desktop and My Computer roots.
Cascade accelerator enumeration does not create a SendTo folder or reorder the
contents during an unrelated drag.

[Microsoft's tree-view control model](https://learn.microsoft.com/en-us/windows/win32/controls/tree-view-controls)
retains child items and expansion state, with notifications for expansion. The
repository's slow-volume host test exposed an extra reread when retained
expansions were rebuilt during navigation elsewhere. The worker now reuses its
immutable previous nodes for unrelated expanded branches, rebuilding the active
path and explicit expansion, refresh or media-change requests. This caching
policy is an implementation decision; the modern documentation is not evidence
of Win98's precise cache algorithm. The existing 3/12-second host deadlines
remain unchanged.

Go/Home remains the previously documented native home command. The reviewed
sources do not establish a Windows 98 filesystem Home target; its inclusion in
a Windows 98 parity checklist requires the lead's interpretation, not a new
filesystem or browser-home-page guess.

## Host evidence

The final source passes 49 host test methods: 44 deskui/Files/Recycle UI tests,
two Desktop folder/taskbar tests and three Recycle Bin model tests. Ten touched
production translation units compile with native i686 flags, `-Werror` and the
4096-byte frame limit. Localization checks all 8,796 marked strings. Tests ran
sequentially with `nice -n 19`.

The ten leak-enabled G8/printing/network tests complete their functional checks
and frame comparisons, then LeakSanitizer fails because the sandbox prevents
its thread inspection through ptrace. Those gates remain non-green and require
a host rerun; leak detection was kept enabled. Exact commands, results and the
finding-to-test table are in `build/codex/fx-explorer3-report.md`. No image,
QEMU or hardware evidence was produced by this implementation.
