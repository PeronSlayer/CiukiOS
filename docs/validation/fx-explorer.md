# Explorer behaviour audit

The complete `docs/directives/fx-explorer.md` supplied in this worktree contains
29 lines, with no separate amendment or lead-note section. The existing Files
model, controller, workers and host replays are the implementation baseline.

Primary sources checked before implementation:

- Microsoft's **Windows 98 Resource Kit**, extracted read-only at
  `/home/peronslayer/Desktop/CiukiOS/build/rskt`: `wrkc06_2.htm`,
  “Customizing Folders”, describes General styles (Classic, Web, Custom),
  single-click activation and advanced View options. `wrkc25_3.htm`,
  “Associating File Types with Applications” and “Customizing the New Shortcut
  Menu”, describes the existing registry-backed actions and ShellNew path.
  `wrkc14_4.htm` describes Map Network Drive in Explorer's Tools menu.
- [Microsoft, The Windows Interface Guidelines, February 1995](https://ics.uci.edu/~kobsa/courses/ICS104/course-notes/Microsoft_WindowsGuidelines.pdf),
  chapters 5, 7 and 8: extended/range/region selection, list-view modes,
  keyboard interaction and shared properties of a multiple selection.
- [Microsoft, About List-View Controls](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview):
  the classic icon, small-icon, list and report views; column headings and
  activation. Later tile/group features are not Windows 98 requirements.
- [Unicode, CaseFolding data](https://www.unicode.org/Public/UCD/latest/ucd/CaseFolding.txt):
  case equivalence for Latin letters, including accented Italian capitals.
  Type-ahead retains accents and compares decoded characters rather than
  UTF-8 bytes; it does not conflate accented and unaccented names.

Decisions: extend private Files navigation records with backward-compatible
loading; retain the existing transactional publication and workers. Reuse
the existing Properties, File Types, transfer, Send To, search, network and
disk-tool paths. Shell roots launch the established shell applications and
never become fabricated filesystem directories or drag sources. Persist
view/sort/column choices per folder; retain the existing separate search
settings. The kernel ABI is unchanged. SDK list options occupy the existing
widget alignment padding, preserving the established i686 record sizes and
field offsets; their constants and field have literal ABI assertions. Shared Folder Options integration
must preserve these private helpers when fx-gaps-b is integrated.

The implementation adds:

- `CIUKNAV4`, retaining the complete v1–v3 reader and atomic publication.
  A validated extension records General preferences, default folder settings,
  and each folder's view, sort direction and semantic column mask. Search
  views remain separate. Corrupt records leave the caller's state intact.
- Column identity independent of its displayed position. Hidden columns do
  not change the meaning of sorting or width persistence. Files opts into
  pixel horizontal scrolling for report columns; other toolkit users keep
  their existing layout. Headings, selection, marquee coordinates and
  resizing use the scrolled origin.
- A Desktop-rooted tree with Computer, drives, Control Panel, Printers,
  Network Neighborhood and Recycle Bin identities. Control Panel, Printers and Network Neighborhood use their existing
  launch routes. Tree context commands
  capture the target; folder clipboard operations retain the visible folder.
  Tree F2/Delete wait for a successful parent listing and target selection.
- General, View and File Types pages. General controls single/double click
  and the native information pane; View provides title paths, remembered
  settings, Like Current Folder and Reset All Folders. Cancel discards the
  draft. Apply retains the sheet. Registry enumeration runs on the existing
  worker, publishes owned rows, and reports partial/error results. Edit/New
  reuse the existing action, icon, DDE and association editor. A request made
  during folder navigation waits for that navigation to complete. Closing the
  sheet discards a pending request without cancelling the folder listing;
  both completion and cancellation have blocked-worker replay coverage.
- Decoded UTF-8 type-ahead and address prefixes, including Latin-1 case
  pairs, repeat cycling and scalar validation. This is not full Unicode
  linguistic collation or normalization.
- A shared hidden-extension predicate for registered types, built-in types
  and `.lnk`. The inline editor preserves a hidden suffix. A registered
  type without a description still counts as known. The classification
  cache retains its 128-slot bound and replaces cached entries; it no longer
  drops classification after 128 distinct extensions.

The native information pane implements the requested folder information and
click styles. It is not an MSHTML implementation of arbitrary folder HTML or
`desktop.ini` customizations. Network, Control Panel and Printers roots open
their existing applications; their contents are not embedded namespace
providers in the Files tree. These limits prevent a claim of complete Windows
98 Explorer parity.

The extracted Resource Kit is available. The directive does not supply the
separate Windows 98 Help files; exact comparison with those topics remains
a lead research item and is not represented as completed evidence.

The implementation report and complete feature/evidence matrix are in
`build/codex/fx-explorer-report.md`. Host frame checks establish layout and
input behaviour; they do not establish guest, QEMU or hardware acceptance.
