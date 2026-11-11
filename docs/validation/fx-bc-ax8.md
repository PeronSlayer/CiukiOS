# fx-bc round 7, lane `ax8`: Briefcase, WordPad links, Win32 standard handles

- **Directive:** `docs/directives/fx-bc-round7.md`, lane `ax8` (rows AX-2, AX-12, AX-17 of
  `docs/design/os-feature-inventory.md`), rules of `docs/directives/fx-bc.md`.
- **Date:** 2026-11-11 (clock read before writing), worktree `wt/fx-bc-ax8`, base `d09656c51`.
- **Earlier evidence:** [fx-bc-ax.md](fx-bc-ax.md) (rounds 1-6), [fx-bc-axq.md](fx-bc-axq.md)
  (leak-enabled host gates).
- Host tests only, at `nice -n 19`, LeakSanitizer enabled. No QEMU, no image build, no commit.

## 1. AX-12 Briefcase

### Sources

- Windows 98 Resource Kit, chapter 19 (`wrkc19_10.htm`, read-only extraction): "If you are using
  a Plug and Play BIOS docking station, Briefcase automatically updates files when you later dock
  your portable computer"; Windows 98 "provides a set of OLE interfaces that allow applications to
  bind reconciliation handlers to it, track the contents of Briefcase, and define the outcome of
  any reconciliation on a class-by-class basis".
- Microsoft, [Creating Briefcase Reconcilers](https://learn.microsoft.com/en-us/windows/win32/lwef/briefcase-reconcilers):
  the reconciler class is found from the file's class, `CLSID\{file class}\Roles\Reconciler`
  holds it as the **default value**.
- Microsoft, [INotifyReplica::YouAreAReplica](https://learn.microsoft.com/en-us/windows/win32/api/reconcil/nf-reconcil-inotifyreplica-youareareplica):
  "The briefcase calls the INotifyReplica interface when objects are added to it"; one call per
  replica with monikers of the other replicas; S_OK or E_UNEXPECTED.
- Microsoft, [IReconcilableObject::Reconcile](https://learn.microsoft.com/en-us/windows/win32/api/reconcil/nf-reconcil-ireconcilableobject-reconcile):
  `RECONCILEF_ONLYYOUWERECHANGED` is set only when `HKEY_CLASSES_ROOT\CLSID\{reconciler}\SingleChangeHook`
  exists, together with `RECONCILEF_YOUMAYDOTHEUPDATES`; `REC_S_IDIDTHEUPDATES` (index -1) means
  the reconciler updated the other objects and the initiator does not save the source; `S_FALSE`
  asks for the initiator's bit copy; without the key the initiator makes the unchanged copies
  binary identical.
- Real registrations: KB [Q160892](https://jeffpar.github.io/kbarchive/kb/160/Q160892/) (Access 95
  replication: `Roles\NotifyReplica`, `Roles\Reconciler` default values, `SingleChangeHook` with a
  dummy value) and the [Jet 3.5 replication overview](https://techshelps.github.io/MSDN/CONF/tech97htm/off501ef.htm)
  (dragging an MDB into the Briefcase keeps the Design Master at the source and places a replica
  in the Briefcase).
- Interface IDs and constants: mingw-w64 public-domain headers `reconcil.h`/`recguids.h`
  (`IID_INotifyReplica` {99180163-DA16-101A-935C-444553540000}, `REC_S_IDIDTHEUPDATES` =
  `MAKE_SCODE(0, FACILITY_ITF, 0x1000)` = 0x00041000, `RECONCILEF_YOUMAYDOTHEUPDATES` 0x20,
  `RECONCILEF_ONLYYOUWERECHANGED` 0x40). Only values were taken; no header was copied.
- Microsoft, [DBT_CONFIGCHANGED](https://learn.microsoft.com/en-us/windows/win32/devio/dbt-configchanged):
  broadcast through `WM_DEVICECHANGE` when the configuration changes "due to a dock or undock".

### Defects found and decisions

1. **Reconciler lookup read the wrong registry shape.** `sdk/win32/reconcile.c` enumerated the
   first *subkey* of `Roles\Reconciler`; every documented registration (Microsoft, Q160892, Jet)
   stores the CLSID as the key's default value, so a real reconciler was never found. One
   `role_class` now reads the default value for both `Reconciler` and `NotifyReplica`.
2. **Per-replica baselines.** A NotifyReplica or SingleChangeHook handler may leave the two
   replicas different on purpose (Design Master and replica). The catalogue (now version 2)
   records each side's synchronised state (`base`, `copy_base`); versions 0 and 1 load with
   `copy = base`. Status: equal contents, or both sides at their own baselines, are up to date.
   Folder entries keep one baseline (v2 rejects a tree with differing baselines).
3. **Add notifications.** After the copy is made, each replica is notified through the COM worker
   (`reconcile.exe /notify`): a private snapshot is loaded, `YouAreAReplica(1, moniker of the other
   live replica)` is called and, when `IsDirty` is S_OK, the object saves to a private output that
   is published against the observed bytes. A failed or absent notification never fails the Add
   (initiators are not required to call it); the window reports a failure. Folder members are
   notified without persistence, because their single baseline cannot hold two states.
4. **SingleChangeHook.** A one-sided change of a file entry first asks the worker
   (`/propagate`): with the key present, `Reconcile(ONLYYOUWERECHANGED | YOUMAYDOTHEUPDATES)` runs
   on a snapshot of the changed replica with a moniker of a snapshot of the unchanged one;
   `REC_S_IDIDTHEUPDATES` publishes the updated snapshot to the unchanged replica only after both
   live replicas still match the observation (otherwise `EAGAIN`, nothing published). `S_FALSE`,
   S_OK (forbidden by the contract), no key or no reconciler fall back to the bit copy;
   `REC_S_NOTCOMPLETE*` and errors fail the update and keep both files.
5. **Docking events.** The window opens `/dev/media` (readable after any drive publication or
   withdrawal, the kernel's `WM_DEVICECHANGE` equivalent, `src/kernel/drivers/media_dev.c`) and
   lists it in the toolkit's wait descriptors, so the loop wakes without input. Each event is
   consumed at once (`MEDIA_GET_STATE` re-arms it), even under a dialog. An undock event
   refreshes every status (unavailable, never a deletion); a dock event updates each replica whose
   original has just arrived, in its changed direction; conflicts wait for the user. The old
   window only polled every 2 s when the loop happened to wake on input. CiukiOS has no hardware
   docking-station driver: volume arrival of the originals is the dock.
6. **Shell change notification of an Add.** Each poll compares the catalogue digest; a change by
   another process (a second window, Send To) reloads the model and keeps the selection.
7. **One Briefcase for Explorer and the window.** Files' Send To provider kept a second,
   incompatible catalogue (`CIUKBC01`, FNV baselines) at the same file name, so the window could
   not open Explorer's briefcases and Send To could not add to the window's. Files now uses the
   shared model whenever a folder holds its catalogue, and creates new briefcases in it (the model
   is linked into Files; builds without it keep the old provider). An existing `CIUKBC01` folder
   keeps the Files provider; the window explains that instead of "Invalid argument". Converting
   old `CIUKBC01` catalogues is not done (their FNV baselines would have to be matched member by
   member).

## 2. AX-2 WordPad: Edit > Links and automatic updates

### Sources

- Microsoft [OLEUIEDITLINKS](https://learn.microsoft.com/en-us/windows/win32/api/oledlg/ns-oledlg-oleuieditlinksa)
  and [IOleUILinkContainer](https://learn.microsoft.com/en-us/windows/win32/api/oledlg/nn-oledlg-ioleuilinkcontainera):
  the Links dialog lists the links and offers Update Now, Open Source, Change Source and the
  cancel (break) operation, plus Automatic/Manual.
- Microsoft [OLEUPDATE](https://learn.microsoft.com/en-us/windows/win32/api/oleidl/ne-oleidl-oleupdate):
  `OLEUPDATE_ALWAYS` (1) is the dialog's Automatic, `OLEUPDATE_ONCALL` (3) its Manual.
- [MS-OLEDS] [2.3.3 OLEStream](https://learn.microsoft.com/openspecs/windows_protocols/ms-oleds/e0dc105e-77f1-4072-a938-9aa516dc43e9)
  ("\1Ole": Flags 1 = link, relative/absolute source MONIKERSTREAMs, RemoteUpdateTime) and the
  OLE1 `LinkedObject`/`EmbeddedObject` headers ([MS-OLEDS] 2.2); [MS-OSHARED]
  [2.3.7.8 FileMoniker](https://learn.microsoft.com/en-us/openspecs/office_file_formats/ms-oshared/c28c62d7-adc5-4055-85db-d957069965ac).
- Earlier finding (fx-bc-ax): Wine's `OleConvertIStorageToOLESTREAM` wraps OLE2 storage, links
  included, in a format-2 OLE1 stream; the RTF `\objlink`/`\objautlink` word is the container's
  record of the update option.

### Implementation and decisions

- `apps/wordpad/links.c` reads a link's source from `\objdata`: OLE1 links (TopicName/ItemName,
  LinkUpdateOption) and OLE2 storage (compound file, "\1Ole", absolute file moniker, the first
  component of a composite moniker, Unicode tail preferred, `cAnti` parent indicators,
  RemoteUpdateTime). Bounded; malformed or truncated input is `EINVAL`, an embedding `ENOENT`.
  The relative moniker is not resolved here: OLE binds it itself when the worker updates.
- Edit > Links (enabled only with links) opens the dialog: list (source, type, update),
  source line, Automatic/Manual, Update Now, Open Source (the object's verb on the link), Change
  Source (a new link to the chosen file, keeping the update option), Break Link (a static
  picture, as MFC's FreezeLink). Each change is one undoable edit; the caret is kept.
- Automatic updates: the host calls `wp_links_poll` every 2 s from its idle turn (the caret timer
  wakes the loop). An automatic link is updated when its source is newer than the object's
  RemoteUpdateTime on first sight, then whenever the source's time changes. A failed update is not
  retried until the source changes; Manual links wait for Update Now; nothing runs under a dialog.
- The frame `wp-links` was reviewed as a screenshot through the real toolkit and pinned.
- Not done: the type column shows the stored OLE class (`OLE2Link` for Wine links), not the
  source's registered type name; the object's internal LinkUpdateOption is not rewritten when
  the user switches Automatic/Manual (the RTF word and this container's policy govern).

## 3. AX-17 Command prompt: Win32 standard handles

### Sources

- Microsoft, [Creating a Child Process with Redirected Input and Output](https://learn.microsoft.com/en-us/windows/win32/procthread/creating-a-child-process-with-redirected-input-and-output)
  and [STARTUPINFO](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/ns-processthreadsapi-startupinfoa)
  (`STARTF_USESTDHANDLES`).
- Microsoft, [ReadFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile)
  (end of an anonymous pipe: FALSE with `ERROR_BROKEN_PIPE`; end of a file: TRUE with 0 bytes) and
  [Parsing C command-line arguments](https://learn.microsoft.com/en-us/cpp/c-language/parsing-c-command-line-arguments)
  (backslash/quote rules shared with `CommandLineToArgvW`).
- Windows 98 COMMAND.COM runs a Win32 console program with the redirected handles of its command
  line, and implements `a | b` as a sequential hand-off of one program's output to the next; the
  Terminal's pipeline already captures each stage the same way.

### Implementation and decisions

- Terminal: `RUN path` and a typed `NAME`, `NAME.EXE` or `NAME.COM` (current folder or the path
  typed) inspect the image. A PE gets the established PE spawn convention (one complete Windows
  command line, quoted for `CommandLineToArgvW`), descriptors 0-2 on the pipeline's pipes, the
  private variable `CIUKI_STD_HANDLES=7`, and SIGPIPE ignored (a Win32 writer sees
  `ERROR_NO_DATA`, never a signal). A typed `CIUKI_STD_HANDLES` is never forwarded. A DOS image
  (MZ without PE, or a headerless .COM) is refused with an explicit message.
- `sdk/win32/services/start.c`: without an explicit Win32 startup record, `CIUKI_STD_HANDLES=<1-7>`
  makes the mapped descriptors the standard handles (`STARTF_USESTDHANDLES`); the variable is
  removed from the Win32 environment block. With all three handles on the command line a console
  program does not open a separate console window (console APIs then fail, as for a detached
  process).
- kernel32: the private handle values (`W32_NATIVE_STD_HANDLE`, `sdk/win32/include/w32/console.h`)
  route ReadFile, WriteFile (complete writes over partial native writes), GetFileType (pipe, char,
  disk from the native mode), FlushFileBuffers and CloseHandle to the native descriptor calls.
- No kernel, syscall or SDK ABI record changed; no ABI oracle row is needed.

### Not done in this lane

- DOS VM standard handles (a CiukiDOS program in a native pipeline) need a VMM-side bridge of
  INT 21h handles 0/1 to native descriptors.
- Windows binary hive interchange (Windows 9x `CREG` SYSTEM.DAT/USER.DAT through
  `RegLoadKey`/`RegSaveKey`/`RegReplaceKey`, and REGEDIT4 text) belongs with inventory row XF-5.
  The format reference for an implementation is the libyal
  [CREG specification](https://github.com/libyal/libcreg/blob/main/documentation/Windows%209x%20Registry%20File%20(CREG)%20format.asciidoc)
  (RGKN/RGDB, key-name hash), cross-checked with Wine's former `misc/registry.c` reader.
- AX-2 floating mini-frames need a toolkit owned tool-window kind; out-of-process OLE activation
  needs Win32 named pipes and RPC (`CreatePipe` is still a stub).

## 4. Tests that fail on the old code

| Test | Old code |
| --- | --- |
| `tests/host/win32/reconcile_test.c` | does not build (no `propagate`/`notify`); the documented default-value registration returns `REGDB_E_CLASSNOTREG` with the subkey lookup |
| `tests/host/desktop/briefcase_test.c` (`legacy_catalogue`, `explorer_shares_model`, `replica_hooks`, `docking_ui`) | does not build (no hooks, docking fields, `copy_base`); Files' Send To on a window Briefcase fails `EINVAL` |
| `tests/host/desktop/wordpad_test.c` (`test_links`) | no Links command, no `wp_link_info`/`wp_links_poll` |
| `tests/host/desktop/terminal_native_test.c` (`win32_bridge`) | a PE got a native argument vector and no `CIUKI_STD_HANDLES`; `tool.exe` was "Function not implemented" |
| `tests/host/win32/console_test.c` (`native_standard_streams`) | the private handles reached the kernel object path (invalid handle) |
| `tests/host/security/identity_win32_test.c` (`native_std_case`) | standard handles stayed NULL; the variable reached the Win32 environment |

## 5. Lead checks (QEMU or hardware)

- Briefcase: with a registered reconciler (Access 95/97 or a test reconciler DLL) a one-sided
  update runs the hook; Add calls INotifyReplica (worker exit 0/5); `/dev/media` events wake the
  window (insert/remove a USB stick holding originals).
- WordPad: insert a link to a Paint picture, Edit > Links, Automatic; edit the picture in Paint;
  the WordPad presentation refreshes within about 2 s.
- Terminal: `ECHO hello | FIND.EXE "h"`-style Win32 console program and `SORT.EXE < file > out`
  with a real CUI PE: output in the Terminal, no console window, exit code; `ProgramThatWrites |
  MORE` with an early-closing reader ends with ERROR_NO_DATA, not a crash.

## 6. Round 2 (2026-11-11, lead request of 08:45)

### AX-12: per-file state and the earlier Send To catalogue

- **Catalogue v3.** Each folder member has one baseline per replica (`stamp`, `copy_stamp`);
  v0-v2 load with `copy = stamp`. A folder update now plans two private trees, one per replica:
  - files equal on both sides, or each at its own baseline, keep their own bytes (they may
    differ by design);
  - a one-sided change goes to the other side through that file's SingleChangeHook when
    registered (the reconciler updates a private snapshot written into the other replica's
    stage), otherwise by copy;
  - a conflict takes the choice or the registered reconciler for that file only.

  Both stages are published against the observed trees, as before. INotifyReplica on a folder
  Add now persists each file's saved state.
- **Per-file status.** `bc_member_states` gives each file of a folder its own status, and Files'
  Update Status lists the folder's files as rows with their states (the Windows 98 Update dialog
  lists files); updating a file row updates its folder; a file row cannot be split alone.
- **CIUKBC01 conversion.** The first open of an earlier Send To catalogue converts it to v3
  under the lock. The old file stays as `.ciuki-briefcase.files-backup` and is restored if the
  save fails. Each pair's state comes from the side that still matches the Files FNV-1a 64
  baseline (`apps/files/operations.inc` `op_hash`, then the 8-byte length):
  - the copy matches: that copy's bytes are the baseline;
  - only the original matches: the original's bytes are the baseline;
  - equal contents: either side's bytes;
  - otherwise an unknown baseline, so a conflict.

  A folder gets its files from the folder's own records.
- **Lock interop.** The model read the Files lock's tag `BCLK` as a process number and, finding
  no such process, removed a live lock. It now reads the Files lock's owner (offset 4); the
  regression keeps a live `BCLK` lock busy.

### AX-17: anonymous pipes and inherited standard handles

- **Sources:** Microsoft
  [CreatePipe](https://learn.microsoft.com/en-us/windows/win32/api/namedpipeapi/nf-namedpipeapi-createpipe)
  (inheritable when `bInheritHandle`, size advisory),
  [Handle inheritance](https://learn.microsoft.com/en-us/windows/win32/procthread/inheritance) and
  [STARTUPINFO](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/ns-processthreadsapi-startupinfoa)
  (STARTF_USESTDHANDLES needs `bInheritHandles`; a non-inheritable handle is not valid in the
  child), [DuplicateHandle](https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-duplicatehandle),
  [SetHandleInformation](https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-sethandleinformation),
  and [Creating a Child Process with Redirected Input and Output](https://learn.microsoft.com/en-us/windows/win32/procthread/creating-a-child-process-with-redirected-input-and-output).
- **Handles over descriptors.** The private handle values now cover every native descriptor
  below 128.
  - `CreatePipe` makes a kernel byte pipe (`CHANNEL_PAIR`, `CIUKI_CHANNEL_PIPE`).
  - Inheritance is the descriptor's FD_CLOEXEC, inverted (GetHandleInformation,
    SetHandleInformation).
  - DuplicateHandle within the process is `dup`, with DUPLICATE_CLOSE_SOURCE; another process is
    refused with ERROR_NOT_SUPPORTED.
- **Kernel spawn map (additive).** `W32_PROCESS` `handle_flags` bit 4 (`W32_SPAWN_STD_MAP`)
  carries three source descriptors for the child's 0-2 (one byte each, 0xff keeps the default).
  The kernel passes them to `proc_inherit`, which already refuses closed and non-inheritable
  sources. The record size is unchanged; the validator refuses other bits and sources ≥ 128.
- **CreateProcess.**
  - STARTF_USESTDHANDLES handles that are inheritable descriptors become the child's 0-2, and
    the child is told so. A non-inheritable one is passed as NULL.
  - A child created without its own standard handles and without CREATE_NEW_CONSOLE or
    DETACHED_PROCESS shares a native-stream parent's handles, as a console child shares its
    console. The child's start code recognises them and opens no separate console window.
- **ABI.** No new record; `ciuki_w32_spawn_args` keeps its 72 bytes. The new flag and its
  encoding are in `src/kernel/include/ciuki/w32_core.h`.

### Not done in round 2, with the reason

- **DOS programs in pipelines (VMM bridge).** The DOS window VM belongs to the `dosbox` process
  launched by the desktop with delegated authority (`sdk/sysroot-overlay/include/ciuki/dosvm.h`).
  The Terminal cannot hand that process its pipes, and the VM has no stream endpoint. COMMAND.COM
  connects stages through files, so the faithful path needs four parts:
  - a DESK_LAUNCH form that carries descriptors and a command line to `dosbox`, with the exit
    status reported back;
  - redirector names on a VMM-owned drive, opened by CiukiDOS's COMMAND.COM as `PROG <IN >OUT`,
    bound to those descriptors (`src/kernel/vm/dos_unified_ifs.c`, which already owns the SFT
    slots of VMM drives);
  - an exit-when-done launch mode for `dosbox`;
  - the Terminal stage that waits for that status.

  That is a desktop protocol, VMM and launcher change that needs QEMU evidence; it was not
  started here.
- **Floating mini-frames.** The desktop already accepts `DESK_V3_TOOL` owned windows
  (small caption, Close only, owner required). The toolkit has owned windows only for dialogs and
  transient pop-ups (`apps/libdeskui/client.c` `owned_*`). A persistent tool-window kind needs:
  - its own owned slot class, with configure, input and close routing, and a second widget tree
    for the band's controls, including the Format bar's combo pop-ups;
  - WordPad's float/dock transitions, a saved floating position and reviewed frames.

  Not started.
- **Out-of-process OLE activation.** Wine's ole32 reaches a LocalServer32 through rpcrt4 over
  named pipes (`\\.\pipe\...`: CreateNamedPipe, ConnectNamedPipe, overlapped transfers), with
  rpcss class registration. Anonymous pipes (this round) do not supply named pipes or the RPC
  endpoint mapper, so the activation path remains open.
- **Windows binary hive interchange.** Recorded for inventory row XF-5 (CREG SYSTEM.DAT/USER.DAT
  through RegLoadKey/RegSaveKey/RegReplaceKey, REGEDIT4 text).

## 7. Round 3 (2026-11-11, lead request of 10:33)

### AX-2: floating Toolbar and Format Bar

**Sources.**

- Microsoft's MFC WORDPAD sample, `mainfrm.cpp`
  ([VCSamples](https://github.com/microsoft/VCSamples/blob/master/VC2010Samples/MFC/ole/wordpad/mainfrm.cpp)),
  the WordPad of Windows 95/98:
  - `m_wndToolBar.EnableDocking(CBRS_ALIGN_ANY)`: the toolbar docks at any edge;
  - `m_wndFormatBar.EnableDocking(CBRS_ALIGN_TOP|CBRS_ALIGN_BOTTOM)`: the format bar docks only at the top or the
    bottom;
  - `m_wndRulerBar.Create(this, WS_CHILD|WS_VISIBLE|CBRS_TOP|CBRS_HIDE_INPLACE, ID_VIEW_RULER)` with no
    `EnableDocking`: **the ruler never floats** and never moves; it is not made floatable;
  - the dock state is kept per document type (`GetDockState`/`SetDockState`).
- [Docking and Floating Toolbars](https://learn.microsoft.com/en-us/cpp/mfc/docking-and-floating-toolbars): a dockable
  bar "can be detached, or floated, in its own mini-frame window"; the framework floats a bar "when a user drags a
  toolbar off its docked location and drops it in a location where docking is not enabled";
  [CControlBar::EnableDocking](https://learn.microsoft.com/en-us/cpp/mfc/reference/ccontrolbar-class#enabledocking).
- [Extended window styles](https://learn.microsoft.com/en-us/windows/win32/winmsg/extended-window-styles),
  `WS_EX_TOOLWINDOW`: a window "intended to be used as a floating toolbar", with a shorter title bar, no taskbar
  button. [WM_NCLBUTTONDBLCLK](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-nclbuttondblclk): the
  caption double-click reaches the window; MFC's mini-frame (`CMiniDockFrameWnd`, MFC source `winmini.cpp`/`dockcont.cpp`
  `CDockContext::ToggleDocking`) docks the bar again on it, and a double-click on a docked bar floats it.

**Decisions.**

- **Desktop.** An owned window (`DESK_OWNED_WINDOW`) may now have style `DESK_V3_TOOL`, never with modal, "?" or
  pop-up bits. It has the small caption with Close only and no taskbar button (existing compositor rules). Its
  CONFIGURE has the 28-byte form with the frame's place in the owner's client area, and the desktop sends a committed
  CONFIGURE again when the user ends moving it (`desk_owned_moved` from `desk_geometry_end`). A caption double-click
  on it is not a maximise: the desktop sends the new empty `DESK_OWNED_CAPTION` (109, server to client, owned byte
  set).
- **Toolkit.** `du_tool_open/close/state/place` (deskui.h) keep up to four persistent tool windows per window, each
  with the program's own `struct du_ui`. The glue routes the window's input, focus and paint to that tree, and its
  combo lists and tooltips become owned pop-up windows of the tool window (`popups_sync_view`, the pop-up's
  `popup_ui`). The main ui hears Close (`DU_EV_ACTIVATE` index 0), a refused or lost window (1), a caption
  double-click (2) and a move (`DU_EV_CHANGE`).
- **WordPad.** `band_edge` 4 means floating.
  - A grip drag that ends away from a dockable edge floats the bar where it was dropped. The pointer keeps its
    offset, clamped to the floating bar's width. For the Format Bar the left and right edges count as "away".
  - A press that does not move (SM_CXDRAG, 4 pixels) changes nothing; a double-click on a docked grip floats the bar
    at its last floating place.
  - The floating bar is a copy of the bar's controls (same ids) in its own widget tree. Commands, Enter in the font
    and size boxes, and the Color list (opened in the tool window) run WordPad's own handlers; `wp_refresh` copies
    text, enabled state, lists and value back to the copy. B/I/U and alignment states paint there too.
  - Caption double-click, a lost window, or a move onto an edge (the drop zones of `float_dock_edge`) dock the bar
    again. Close hides it (View menu unchecked), and showing it again floats it at its place. Print Preview hides
    floating bars as it hides docked ones.
  - Settings: `toolbar_edge`/`formatbar_edge` 0-4, `*_x`/`*_y` (floating place), `*_dock` (edge to dock again).
    An older `formatbar_edge` of 2 or 3 loads as the top; a floating bar without its whole place loads docked.
  - Known differences: the keyboard focus is not handed back to the main window after a pick in a floating bar (the
    desktop protocol has no client-requested activation), and a floating bar keeps a single row (MFC's
    `CBRS_SIZE_DYNAMIC` reshaping is not implemented).

**Tests that fail on the old code.**

- `tests/host/desktop/owned_dialogs_test.c` `test_tool_window` (production desktop and libdeskui in one process):
  own controls, the combo list owned by the tool window and outside it, keyboard pick, a caption drag reported as a
  new place, a caption double-click that never maximises, Close as a request, `du_tool_close`, and the protocol forms.
  The old code has no `du_tool_*`, refuses `DESK_V3_TOOL` owned windows and maximises on a caption double-click.
- `tests/host/desktop/wordpad_test.c` `test_floating_bars` (fake host) and the changed `test_toolbar_docking`
  (format bar dropped on the right edge stays docked; the old code docked it there).
- Reviewed frames: `wp-docked-bars` (re-pinned: format bar at the bottom), `wp-floating-bars` (new), and the
  desktop's `tool-window-list`/`tool-window-moved` captures.

### AX-17: DOS programs in pipelines (not implemented in round 3)

Findings for the next round, from the code:

- **Launch path.** `dosbox` starts a program by typing its command into CiukiDOS's COMMAND.COM
  (`CIUKI_DOSVM_LAUNCH` arms it, `startup.executable/arguments/directory`), and the shell's return to its prompt is
  visible as `CIUKI_DOSVM_SHELL_READY` in STATUS. An exit-when-done mode can type `PROG args <IN >OUT`, wait for
  SHELL_READY after the command, then close the VM.
- **Exit status.** No interface carries the DOS program's return code (INT 21h 4Dh) out of the VM. The VMM sees the
  child's INT 21h 4Ch; a STATUS field (new ABI row, one field per line) is needed for ERRORLEVEL.
- **Desktop.** `DESK_LAUNCH` (v2) carries a title and one argument and no descriptors; its replies are
  `DESK_TASK_RESULT`. A new form must carry three descriptors and a command line, start `/bin/dosbox` with them as
  0-2, and report the exit status later (a second TASK_RESULT with the status).
- **VMM.** `dfv2_ifs` (`src/kernel/vm/dos_unified_ifs.c`) owns the SFT slots of VMM drives (`do_open`, `do_rw`,
  `do_close`). Two names on a VMM-owned drive, bound at VM creation to the creating process's descriptors 0 and 1,
  would read and write through the kernel pipe (`channel_pipe_rw`), with EOF as a 0-byte read and a broken pipe as
  a DOS write fault.

## 8. Round 4 (2026-11-11): Win32 named pipes

Scope of the lead's request: item 3 only (named pipes, then out-of-process OLE). The named pipe part is
complete with host evidence; out-of-process OLE is handed over (end of this section).

### Sources

- Microsoft: [CreateNamedPipeA](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-createnamedpipea),
  [ConnectNamedPipe](https://learn.microsoft.com/en-us/windows/win32/api/namedpipeapi/nf-namedpipeapi-connectnamedpipe),
  [DisconnectNamedPipe](https://learn.microsoft.com/en-us/windows/win32/api/namedpipeapi/nf-namedpipeapi-disconnectnamedpipe),
  [WaitNamedPipeA](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-waitnamedpipea),
  [CallNamedPipeA](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-callnamedpipea),
  [TransactNamedPipe](https://learn.microsoft.com/en-us/windows/win32/api/namedpipeapi/nf-namedpipeapi-transactnamedpipe),
  [PeekNamedPipe](https://learn.microsoft.com/en-us/windows/win32/api/namedpipeapi/nf-namedpipeapi-peeknamedpipe),
  [GetNamedPipeInfo](https://learn.microsoft.com/en-us/windows/win32/api/namedpipeapi/nf-namedpipeapi-getnamedpipeinfo),
  [GetNamedPipeHandleStateA](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getnamedpipehandlestatea),
  [SetNamedPipeHandleState](https://learn.microsoft.com/en-us/windows/win32/api/namedpipeapi/nf-namedpipeapi-setnamedpipehandlestate),
  [Pipe Names](https://learn.microsoft.com/en-us/windows/win32/ipc/pipe-names),
  [Named Pipe Type, Read, and Wait Modes](https://learn.microsoft.com/en-us/windows/win32/ipc/named-pipe-type-read-and-wait-modes),
  [Synchronous and Asynchronous I/O](https://learn.microsoft.com/en-us/windows/win32/sync/synchronous-and-asynchronous-i-o),
  [GetOverlappedResult](https://learn.microsoft.com/en-us/windows/win32/api/ioapiset/nf-ioapiset-getoverlappedresult),
  [CancelIo](https://learn.microsoft.com/en-us/windows/win32/fileio/cancelio),
  [FlushFileBuffers](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-flushfilebuffers).
- Wine 10.0 (the pinned archive, extracted at `build/external/wine-10.0`):
  [`server/named_pipe.c`](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/server/named_pipe.c) (states,
  FSCTL_PIPE_LISTEN/DISCONNECT/PEEK/TRANSCEIVE, the listeners list, instance creation),
  [`dlls/kernelbase/sync.c`](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/kernelbase/sync.c) (the
  named pipe functions), [`dlls/kernelbase/file.c`](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/kernelbase/file.c)
  (ReadFile/WriteFile with OVERLAPPED, GetOverlappedResult, CancelIo) and the expected values of
  [`dlls/kernel32/tests/pipe.c`](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/kernel32/tests/pipe.c).
- Windows 95/98 had only the client side of named pipes (CreateNamedPipe returns ERROR_CALL_NOT_IMPLEMENTED
  there). CiukiOS implements both sides with NT semantics, as Wine does, because Win32 programs written for NT and
  Wine's own RPC transport use them. This is not an NTVDM or V86 matter: named pipes are a Win32 personality feature.

### Decisions

- **Kernel (call 102, `src/kernel/proc/channel_npipe.inc`).** A name registry over the channel pipes. Each server
  instance is a channel; side 0 is the server end and side 1 the connected client, both ordinary descriptors (dup,
  inheritance, close, read/write, fstat, poll), so CloseHandle, DuplicateHandle and STARTF_USESTDHANDLES work as for
  CreatePipe. The record is documented in `docs/design/execution-abi.md` and has one oracle row per field.
  - States and errors follow Wine's server: a new instance listens; a client takes the instance listening longest
    (Wine's `listeners` list head); LISTEN on a connected instance is "connected", on a closing one "closing";
    DISCONNECT on a listening instance is "listening", on a disconnected one "disconnected"; DISCONNECT discards the
    buffered data and cuts the old client off (a connection generation in the client description), and the instance
    listens again only after the next LISTEN.
  - Closing one end leaves the other's buffered data readable; then reads report a broken pipe and writes a closing
    pipe.
  - Instance creation (Wine `create_named_pipe` and `test_CreateNamedPipe_instances_must_match`): the access must
    match, `FILE_FLAG_FIRST_PIPE_INSTANCE` refuses an existing name, the first instance's maximum governs (other
    maximum, type and sizes are accepted), a full name is "busy". The default timeout of zero is 50 ms.
  - Message-type pipes keep boundaries per direction; a message-mode read returns at most one message and reports
    the bytes left (STATUS_BUFFER_OVERFLOW, ERROR_MORE_DATA); a zero-length message is a message; byte-mode reads
    cross messages; PEEK shows the first message only. Rings are 4–64 KiB per direction from the quotas; larger
    messages stream through the ring (the writer blocks until the reader drains), a torn-down writer ends the
    message where it stopped.
  - PIPE_NOWAIT: LISTEN succeeds once after a disconnection (Microsoft ConnectNamedPipe remarks; Wine's server
    returns "listening" there, the documentation is followed), then reports "listening"; reads without data report
    ERROR_NO_DATA.
  - Cancellation: READ, WRITE and LISTEN carry the end's cancel generation; CANCEL advances it and wakes them with
    `-ECANCELED`.
  - Security: one global pipe namespace (NT has one `\Device\NamedPipe`); each end is bound to its opener's subject;
    the census row is `CIUKI_SYS_NPIPE` in `tests/host/security/policy_census.py`.
- **Kernel32 (`sdk/win32/kernel32/npipe.c`, hooks in `files.c`).** CreateNamedPipeA/W, CreateFile on
  `\\.\pipe\` names (either slash), ConnectNamedPipe, DisconnectNamedPipe, WaitNamedPipeA/W, CallNamedPipeA/W
  (Wine's sequence: open, wait and retry once, message read mode, transact, close), TransactNamedPipe (message read
  mode required, ERROR_BAD_PIPE otherwise; unread data gives ERROR_PIPE_BUSY), PeekNamedPipe (also on anonymous
  pipes), GetNamedPipeInfo, GetNamedPipeHandleStateA/W, SetNamedPipeHandleState, CancelIo, CancelIoEx, and
  FlushFileBuffers on a pipe end, which waits until the other end has read everything.
  - Error mapping (Wine `RtlNtStatusToDosError` of the server statuses): missing name 2, busy 231, access 5,
    listening 536, connected 535, closing 232 (writes, listen), broken 109 (reads, peek), disconnected 233,
    timeout 121, cancelled 995, client end in a server call 1, bad name 123, NULL name 3.
  - Overlapped I/O: as in kernelbase, `Internal` becomes STATUS_PENDING and the event is reset when the call starts.
    The call is tried without blocking; if it completes, the OVERLAPPED is filled, the event set and TRUE returned. If
    it would wait, a worker thread (the existing QueueUserWorkItem model: one thread per item) performs it blocking on
    a duplicate of the descriptor with the end's cancel generation, writes `InternalHigh` and then `Internal` and
    signals the event (the low bit of `hEvent` is masked). Errors found before the call is pending leave `Internal`
    at STATUS_PENDING and the event unsignalled (Wine's pipe.c expectations, e.g. ERROR_PIPE_CONNECTED). A handle
    opened without FILE_FLAG_OVERLAPPED completes the call before returning and still fills the OVERLAPPED.
  - GetOverlappedResult waits on the event (or polls `Internal` when there is none), returns ERROR_IO_INCOMPLETE
    without waiting, and ERROR_MORE_DATA with the byte count for STATUS_BUFFER_OVERFLOW. CancelIo and CloseHandle
    advance the cancel generation, so pending requests complete with ERROR_OPERATION_ABORTED.
- **Known limits.** ImpersonateNamedPipeClient and per-pipe security descriptors are not implemented (no NT
  impersonation tokens in the Win32 personality); remote pipes (`\\server\pipe\name`) are not named pipes here and go
  through the ordinary file path; GetNamedPipeHandleState reports the calling user's name for the user field.

### Tests that fail on the old code

- `tests/host/proc/npipe_test.c` (`tests.host.proc.test_npipe`): the production channel code on the process/desktop
  RAM fixture through real syscalls, with LeakSanitizer and page/heap/ledger accounting. Call 102 does not exist in
  the old code, so the test does not compile there.
- `tests/host/win32/kernel32_npipe_test.c` (`tests.host.win32.test_npipe`): production `npipe.c` and `files.c`
  built for i386 (`-m32`) with real threads over `npipe_gate.c`, a threaded model of the call-102 contract, with
  ASan, UBSan and LeakSanitizer. The old kernel32 has none of these exports and its GetOverlappedResult ignores
  `bWait`.
- The ABI oracle gains the `ciuki_npipe_args` rows and the constants; the security census gains `CIUKI_SYS_NPIPE`
  (an unmapped new syscall fails it). The census's unknown-syscall probe moves from 102 to 103/104.

### Out-of-process OLE (not implemented in round 4)

Findings in the pinned Wine 10.0 sources, for the next round:

- `third_party/wine/patches/0001-in-process-rpc-only.patch` removes the whole `ncacn_np`/`ncalrpc` transport from
  `dlls/rpcrt4/rpc_transport.c`. Restoring it needs, besides the kernel32 calls above, the NT calls it uses:
  `NtReadFile`/`NtWriteFile` with an event and IO_STATUS_BLOCK (lines 388 and 415), `NtCancelIoFileEx` (395, 457),
  `NtFsControlFile(FSCTL_PIPE_LISTEN)` (669), plus `ImpersonateNamedPipeClient`/`RevertToSelf` (594, 617) and
  `GetNamedPipeClientProcessId` (897). Either CiukiOS's ntdll forwards these to the kernel32 layer (with the
  IO_STATUS_BLOCK written like the OVERLAPPED here) or the patch is rewritten over ReadFile/WriteFile/
  ConnectNamedPipe with OVERLAPPED and CancelIoEx.
- `0002-disable-rpcss-activation.patch` makes combase's `start_rpcss` fail. Local-server activation in combase
  (`dlls/combase/rpc.c`): `rpc_get_local_class_object` asks rpcss (`irpcss_get_class_object` over ncalrpc
  `irpcss`), starts `LocalServer32` with ` -Embedding` (`create_server`, line 478) and retries; the server's
  `CoRegisterClassObject(CLSCTX_LOCAL_SERVER)` registers through `irpcss_server_register`. So rpcss (Wine
  `programs/rpcss`: the class table, sequence ids and the endpoint mapper) must run, started without the service
  manager or through a CiukiOS service.
- The rebuilt rpcrt4/combase/ole32 PEs change `config/wine-upper.json` and need the lead's H0/H1 requalification.
- A real local-server fixture (built like `tests/host/win32/test_console.py`) can only run on the guest: the host has
  no PE execution, so the activation evidence is a QEMU case.
