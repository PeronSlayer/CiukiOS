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
click styles. The HTML Web View (Folder.htt) is out of scope by lead decision;
`desktop.ini` background pictures and folder icons are implemented in round 2
below.

## Round 2 (lead decisions of 2026-11-15)

The lead decided: the Windows 98 Resource Kit text and Microsoft documentation
are the reference in place of the absent Windows 98 Help archive; Files gets
user-space shell namespace providers; every remaining matrix row is
implemented except Office document thumbnails and the HTML Web View.

Additional sources:

- [Microsoft, Customize Folders with Desktop.ini](https://learn.microsoft.com/en-us/windows/win32/shell/how-to-customize-folders-with-desktop-ini):
  `[.ShellClassInfo]` IconFile/IconIndex; the file is honoured only for a
  read-only or system folder (PathMakeSystemFolder) and is itself hidden and
  system. Resource Kit `wrkc06_2.htm`: "the Customize this Folder Wizard lets
  you display a background image for a folder". The Windows Desktop Update
  stores the picture as `IconArea_Image` (and the caption colour as the
  COLORREF `IconArea_Text`) in the `{BE098140-A513-11D0-A3A4-00C04FD706EC}`
  section, listed under `[ExtShellFolderViews]`.
- [Microsoft, Creating Context Menu Handlers: Extending the New Submenu](https://learn.microsoft.com/en-us/windows/win32/shell/context-menu-handlers#extending-the-new-submenu):
  ShellNew `Command`, `Data`, `FileName` and `NullFile`; the menu shows the
  type's friendly name. Resource Kit `wrkc25_3.htm` ("Customizing the New
  Shortcut Menu") documents `FileName` in `\Windows\ShellNew`.
- [Microsoft, Verbs and File Associations](https://learn.microsoft.com/en-us/windows/win32/shell/fa-verbs):
  `HKCR\<ProgID>\shell\<verb>` with the displayed name as the verb key's
  default value, `command` and optional `ddeexec`; `shell`'s default value is
  the default verb. Resource Kit `wrkc25_3.htm` ("Associating File Types with
  Applications"): Folder Options > File Types > Edit, the Actions list, Edit,
  "Application used to perform action" and DDE.
- [Microsoft, CopyFile](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-copyfile):
  "File attributes for the existing file are copied to the new file"; the
  copy keeps the last-write time; a new file's creation time is its own.
- [Microsoft, Shell Namespace / CLSID junctions](https://learn.microsoft.com/en-us/windows/win32/shell/namespace-intro):
  Control Panel `{21EC2020-3AEA-1069-A2DD-08002B30309D}`, Printers
  `{2227A280-3AEA-1069-A2DE-08002B30309D}`, Network Neighborhood
  `{208D2C60-3AEA-1069-A2D7-08002B30309D}`, like the existing Recycle Bin
  junction; [MS-BRWS](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-brws/)
  for the workgroup browse list and [MS-RAP NetShareEnum](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rap/)
  for a server's shares (already implemented by `smb_shares` and the
  redirector's `CIUKI_NETWORK_BROWSE`, the call MPR's WNetEnumResource uses).
- Windows 98 list view (`LVS_ICON`, `LVS_SMALLICON`): items keep free
  positions in Large and Small Icons; Auto Arrange and Line Up
  ([About List-View Controls](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview)).
- Windows 98 Find (Resource Kit `wrkc06_2.htm`, Find Files or Folders): the
  Date tab offers all files, between two dates, during the previous N months
  or days; the Advanced tab "Of type" lists registered types.

Decisions and implementation:

- **Namespace providers** (`apps/files/model.h` `struct fm_namespace`,
  `apps/files/namespace.inc`): user space only, no kernel ABI. Providers
  claim virtual locations, list `fm_shell_item` records on the scan worker
  with the scan's private snapshot as context, and name parents for Up.
  The Desktop provider adds My Computer, My Documents, Network Neighborhood
  and the Recycle Bin before the Desktop folder's files; Control Panel lists
  the shared applet catalogue (`apps/desktop/settings_catalog.h`, opened with
  `control --panel=<name>`) and the Printers folder; Printers lists Add
  Printer and the spooler's printers (`printers --add`, `--queue=N`);
  Network Neighborhood lists Entire Network and the workgroup's computers
  from the netshare daemon's published browse view, Entire Network the
  workgroups, `//NAME` the server's shares (disk shares are real `//NAME/SHARE`
  folders; print queues start the printer wizard). A namespace item is never
  a file (`fm_entry_path` refuses it), so cut, copy, rename, delete, paste
  and drops cannot reach it; the Desktop's My Documents and Recycle Bin
  accept drops at their targets. The tree expands Network Neighborhood,
  workgroups, computers and shares; Up goes from Computer, Network
  Neighborhood and the Recycle Bin to the Desktop, Explorer's root.
- **Desktop click style**: Folder Options' single-click choice is sent to the
  desktop (`DESK_SETTINGS_FOLDER_CLICK`, accepted only from Files), which
  stores it as `folder_single_click` in its own settings; Web style opens a
  desktop icon at the release of an unmodified click, Ctrl/Shift select,
  pointing selects after the 400 ms hover time, slow-click rename is off.
- **Icon positions**: Large and Small Icons positions are separate; Small
  Icons positioning is a toolkit option (`du_widget.icon_positions` now also
  for `DU_SMALL`, `du_list_cell`), no SDK layout change. Positions are saved
  per folder (64 folders, newest first) next to the navigation record on the
  worker, and only while "Remember each folder's view settings" is on.
- **Folder customization**: View > Customize this Folder edits only the
  picture, caption colour and icon keys of `desktop.ini`, keeping every other
  line, prunes empty sections, deletes an emptied file, sets the attributes
  as PathMakeSystemFolder does and clears the folder's read-only flag when
  the file goes. The list draws the picture tiled from the scrolled content
  origin (`du_list_background` in `du_widget.data`), so scroll blits stay
  exact; the existing icon engine already shows a desktop.ini folder icon.
- **ShellNew**: Command (the program creates the item with `%1` naming the
  new file), Data (REG_BINARY bytes or a REG_SZ string), FileName, NullFile;
  the New menu and the new file's name use the type's description.
- **File Types actions**: `struct fm_filetype` keeps open/edit/print and adds
  up to 12 further verbs with labels and DDE; saving deletes a removed
  action's whole key branch. The editor is Windows 98's: Actions list, New,
  Edit (application, Use DDE with message, application, not-running
  message and topic), Remove, Set Default. A file's shortcut menu lists its
  type's actions.
- **Find**: Date tab All files / between / previous N months / previous N
  days (calendar months); Advanced "Of type" is an editable list of the
  registered types (each description once with all its extensions).
- **Copy metadata**: the native VFS copies keep a file's modification time
  and read-only/hidden/system attributes (archive set), a folder's attributes;
  network targets use SMB SET_FILE_BASIC_INFO / SET_INFORMATION.
- **Properties title** names the item as the folder shows it (shortcut and
  hidden known extensions without their suffix).
- **Merge fix**: fx-props had placed `C_FIND_TARGET=599` inside the command
  sequence, so `C_ADDRESS`..`C_FIND_FOLDER` (Find, Go > My Computer, Help,
  About...) took ids 600..611 inside `C_HISTORY_BASE` (600..631): F3 ran a
  History entry instead of Find. `C_FIND_TARGET` now stands alone.

Comparison with the Windows 98 Help "Windows Explorer" topics is made
against the Resource Kit chapters above and Microsoft documentation, as the
lead decided; the CiukiOS Help topic for Files (`apps/accessories/help_topics.c`)
describes the added behaviour.

The implementation report and complete feature/evidence matrix are in
`build/codex/fx-explorer-report.md`. Host frame checks establish layout and
input behaviour; they do not establish guest, QEMU or hardware acceptance.
