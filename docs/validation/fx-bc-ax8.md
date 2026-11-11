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
