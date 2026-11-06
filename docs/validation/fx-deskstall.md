# Desktop storage isolation

The `fx-deskstall` directive requires the input and presentation loop to consume
cached results while storage workers may wait for a busy volume.

## Sources and implementation decision

- Microsoft, *Windows 98 Resource Kit*, chapter 28, “Process Scheduling and
  Multitasking”, local read-only `build/rskt/wrkc28_4.htm`, paragraphs following
  that heading: Explorer's folder windows have separate execution threads;
  copying on a destination window's thread leaves other shell windows usable.
  Chapter 28, `wrkc28_5.htm`, “VFAT”, describes the reentrant, multithreaded file
  system. `wrkc28_8.htm`, “Asynchronous Input”, describes separate input queues.
- [Microsoft IExtractIcon::GetIconLocation](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-iextracticona-geticonlocation)
  documents a background extractor, cached pixels and a default icon while a
  result is pending. Its modern minimum-client table is not evidence of which
  Windows 98 binaries implemented an interface; the Resource Kit is the
  contemporary evidence for shell threading.
- [Microsoft WM_ENDSESSION](https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-endsession)
  specifies that the end notification follows the query results and reports
  whether the session is ending. Moving the broker exchange cannot turn a
  queued Commit into an acknowledged Commit: the desktop retains its query
  and retry deadline until the worker supplies the actual reply.

Decision: retain the existing workers and their immutable snapshots. Move
remaining lazy system-icon loads and runtime inventory/policy reads out of the
desktop thread; use bounded request mailboxes and publish completed results.
Never hold a mailbox mutex across VFS calls. Preserve the exact approved Ciuki
portrait and deterministic Tango conversions. Do not change storage locking,
memory limits, ABI records or scheduling policy on the strength of correlation.

Review-fix decision: commands accepted against a displayed folder capture the
fully qualified physical paths, device/type metadata, selection and rename text
before a worker can replace that list. Workers consume that owned snapshot
through the physical VFS; they never rematch a row through the merged map. A
missing or changed-device/type source fails instead of using a substitute. Context menus, inline edits, marquee selections and drags retain the
displayed list until that interaction finishes. This follows the shell's object
identity model described by [Microsoft's Shell namespace documentation](https://learn.microsoft.com/en-us/windows/win32/shell/namespace-intro),
which distinguishes object identifiers/fully qualified paths from display order.
The existing filesystem API has no persistent file-ID handle: path/type
validation cannot distinguish deletion and recreation of the same path/type.

Capture the desktop press origin (or a Files client's drag-begin pointer) before
manifest I/O; completion evaluates hover at the current pointer while retaining
that origin. [Microsoft's mouse-drag example](https://learn.microsoft.com/en-us/windows/win32/learnwin32/other-mouse-operations)
stores the button-down point and computes subsequent displacement from it.
These API descriptions support the interaction semantics; the contemporary
Resource Kit above supplies the Windows 98 threading evidence.

### integ26-frames startup correction (2026-11-06)

Host-only revision probes bracket the change between `a7795006f` (all nine
BOOT_GOLDENS match) and its next first-parent commit `f120b37b1` (all nine
differ), which merges `9129d422b` (fx-deskstall). The fx-acc26 merge changes
none of the footprint harness's source inputs. Later integration fixes do not
change this rendering path. Assets and third-party decoders are identical
across the bracket. Paired PNGs and per-region pixel counts are recorded in
`build/codex/integ26-frames/` and its integration report.

The changed pixels are icons: My Computer's base beneath the unchanged Ciuki
portrait, My Documents, Recycle Bin, tune.wav, Network Neighborhood, the tray
notification indicator and the Show Desktop button. Labels, geometry, cursor,
bars and wallpaper do not change. Saved settings populate `cfg.theme` before
`desk_shell_enable`, skipping `desk_shell_reset` and its icon warmup. The new
cache-only mode then starts with those icons absent. First paint uses fallback
sprites; the shell's scaled-icon cache can retain them after worker completion.

The Microsoft IExtractIcon source above was rechecked before this correction:
pending extraction may show a default temporarily, but a ready cached icon
should be available. The local read-only Resource Kit `wrkc28_4.htm` (Process
Scheduling and Multitasking) and `wrkc28_8.htm` (Asynchronous Input) confirm the
separate shell work and input model; they do not authorize a permanent visual
substitution. No additional primary sources are named by integ26-frames.

Decision: perform the existing bounded icon warmup whenever the shell is
enabled, including the saved-settings path, before enabling asynchronous
lookups. Include `user-desktop`, the directly painted Show Desktop icon, in
that startup set. Keep runtime decoding on the worker, preserve the approved
portrait and all existing BOOT_GOLDENS. The production boot regression checks
that default desktop and bar icons at all four supported sizes are already
available without additional store reads before first paint.

## Trial evidence interpretation

In the supplied img25 serial log, worker-role records identify task 45 as
`input-compositor-shell`, 49 as `folder`, 50 as `settings`, and 55 as
`watchdog`. The reported C-volume holds on tasks 49/50 are therefore worker
holds. A watchdog `stage=ipc wait=ipc-recv` or `wait=heartbeat` describes the
sampled UI position, not proof of a VFS call there. Remaining lazy icon loads
can reach storage from IPC and paint; ordinary channel receive itself contains
no VFS acquisition. Hardware must confirm both storage isolation and scheduler
latency; a host regression proves neither physical ATA nor scheduler timing.
The supplied file contains 28 stalls in total (13 with input pending), of
which 15 are `stage=ipc` (8 with input pending), with IPC no-frame intervals
504–1107 ms. It also has two real VFS read holds on UI task 45, lasting 54
and 134 ms. The directive's “28 IPC stalls with input pending” is therefore
not the literal count in this input file. Both the UI reads and the longer
IPC/scheduling intervals need their own trial evidence.

## Storage paths and ownership

| Desktop path | Work that can wait for storage | Result consumed by the UI |
| --- | --- | --- |
| System icons, including IPC window icons and paint fallbacks | Tango index/pixels, startup atlas, approved portrait reads | Bounded icon mailbox; immutable pointers, negative cache, generation and wake |
| File/shortcut icons and previews | Resource extraction, icon-location resolution, folder/volume metadata | Existing file-icon worker; failed startup no longer falls back to synchronous extraction |
| Programs refresh, Control Panel reload | Directory walk, stat and ELF header reads | Owned shell-metadata inventory; old inventory retained on failure |
| Settings and themes | Settings file reads/writes and machine power policy | Existing settings writer; machine policy now read by shell-metadata worker |
| Profile Pictures check | Directory stat after switching profile | Worker result matched to the captured Documents path |
| Desktop folder polling | Enumeration, metadata, Recycle Bin migration/status | Existing folder worker and revision-checked snapshots |
| Explicit desktop actions | Create/rename/refresh, clipboard persistence, shortcut creation | One owned action model; adopt entries/clipboard on completion |
| Delete and Empty Recycle Bin | Policy/type query and purge enumeration | Action worker before confirmation; enumeration and transfer on transfer worker |
| Shortcut wizard | Target validation and Browse enumeration | Action results guarded by wizard serial; late Cancel cannot reopen Browse |
| Opening links and drag hover | Nested reads, stat and executable header probe | Native launches go straight to resolver worker; hover consumes cached metadata |
| Drag and multi-selection handoff | Drag/clipboard/selection manifest reads and writes | Action worker; source identity/button revalidated before starting a late drag |
| Media/AutoPlay | Mounted-volume scans, classification, preferences and removal | Existing media/AutoPlay workers; removal now has a separate worker |
| Network/mixer observer recovery | VFS open and final close of device descriptions | Observer repair worker; ordinary state queries retain their descriptors |
| Registry and Win32 session/restart | Serialized registry RPC, Begin/Status/Commit, power/list/reap, active restart, server executable load | Ordered broker worker; copied window order, UI-applied notices/state, pending retries and epoch checks |
| Console notification watch | Previously waited on the registry RPC mutex held by workers | UI-owned separate kernel channel; enrollment and cached watch do not take that mutex |
| Shutdown preparation | Observer final close, stopping storage workers, inherited-file descriptor scan | Cleanup/power workers; Force does not join them on the UI thread |
| Unattended self-test registry backup | SYSTEM Registry Checker backup RPC | Worker; existing result record retained |

Synchronous startup reads before the first input loop remain startup work.
Isolated host adapters with no desktop wake set retain their original
synchronous helpers. The native desktop installs its wake set before entering
the loop; worker creation failure never permits UI-side storage fallback.
Themes, fonts, in-memory clipboard state, layout, input routing and compositor
surfaces consume memory or retained kernel/device snapshots. No memory limit,
kernel scheduler policy, syscall ABI or public SDK record changes.

The broker has eight bounded request slots. Queries match their whole operation
tuple; Cancel/Reset discards stale results and follows an RPC already running
before a new Begin. Restart steps run with private state; notices and window
changes are applied by the UI. A server-generation change rejects old replies.
Pending Begin/Status/Commit does not start a broker-failure timer or permit
power-off. Runtime server creation also uses the worker; an already-reaped PID
is rejected before the supervisor binds it.
Server-spawn pending uses `-EINPROGRESS`, leaving an actual completed
`-EAGAIN` resource failure subject to the supervisor's existing retry backoff.
A child that exits before PID publication returns the private `-ECHILD`
sentinel and takes the existing 250 ms–5 s refused-start curve. It cannot bind
a dead PID or create a tight restart loop. A subsequently served lifetime
resets the rapid-exit count as before.
Cancel also covers a Begin still waiting for its worker reply. Once all
participants have agreed and Commit has been queued, that is the closing
boundary; an in-flight Commit cannot be rolled back by a later Cancel.

`desk_w32_console_fd()` previously acquired `rpc_lock`, which a registry
exchange can hold during disk I/O even though the console watcher performs no
registry exchange. The watch is owned by the UI and uses its own channel;
it now avoids that lock. Kernel `connect_service()` in
`src/kernel/proc/win32/service.c` resolves process/session identities and
retained channels without a VFS operation; enrollment and reads use
`DONTWAIT`. The console regression holds a real native exchange inside that
mutex for 2.1 s while watcher calls continue below 20 ms. Existing enrollment,
60 s idle, bounded drain, denied/transient backoff and reconnect tests remain.

The public `deskui.h` gains three icon-worker functions. It gains no record,
field or constant; `abi.h` and all SDK wire layouts remain unchanged. Run the
repository's ABI section and regenerate `docs/developer-api.md` for this
header change.

## Round 2 binding decision

Rechecked the primary sources above and the complete directive and 0319 review.
The previous row-resolution approach is insufficient: the merged VFS can change
its fallback even after a row has been matched. Deferred commands must own the
physical paths, volume (`fm_meta.dev`), type, cached Properties metadata,
destination and accepted text at input acceptance. Workers use the underlying
physical VFS for operations; only result enumeration uses the merged view.
The filesystem has no stable open-object capability for these commands: a
path/type/device check refuses disappeared or changed-volume targets but cannot
exclude recreation on the same volume. New captures its destination; collision
resolution remains on the worker using exclusive create. Finish captures all
wizard fields and its serial at acceptance. Any navigation, Back, target
acceptance or target edit supersedes outstanding Browse/Next publication.
No command may reconstruct its target from the currently displayed row or
re-read live wizard fields when execution eventually starts.

## Deferred-command audit after review

| Deferred operation | Binding / stale-result protection |
| --- | --- |
| Delete, Shift+Delete, Cut, Copy, Create Shortcut, Rename, Paste Into, private Properties command | Own the accepted model, physical result paths, cached metadata including device/type, selection, flags and rename text at keyboard/menu acceptance. Workers validate physical sources without looking up current rows or consulting the merged adapter; missing/device/type changes refuse the command. Properties displays accepted cached metadata. The single pending command slot retains its existing replacement semantics. |
| Action, transfer and background-poll snapshot adoption | Hold the displayed entries during context menus, marquee selection, pointer press, drag and inline edits. A queued Rename can release its edit pin so it can dispatch its captured request; an executing Rename can publish its own completion. |
| Desktop/Files drag manifest | Preserve desktop press coordinates / Files drag-begin coordinates before I/O. Recheck held button, source PID/stable window ID and power state at completion. A loading drag owns its selection and input just like an active drag; Escape/release cancels it. Hiding/rebuilding icons cancels a loading desktop drag. |
| Legacy desktop drop | Capture physical source paths/device/type, destination folder path or Files client PID/channel/stable window ID and client-relative drop message before worker I/O. A folder transfer consumes the owned source paths directly, without reloading the mutable clipboard manifest or hit-testing live UI state. |
| Programs inventory and Pictures metadata | Defer publication while a menu, edit, selection or drag owns displayed indexes. Pictures still matches the captured profile path. |
| Delete policy and confirmation | Owned physical paths and expected metadata survive policy loading and confirmation. Both policy and transfer workers check expected device/type; transfers use the physical VFS. Cancel frees the request; a late policy reply cannot recreate it. |
| Shortcut Browse/Next/Finish | Finish owns target/arguments/name/destination/serial immediately when accepted, even behind another action. Browse navigation, target acceptance, Back, Cancel and target/path edits invalidate superseded Browse/Next replies. |
| Link drops and multi-selection handoff | Owned source paths, destination, placement coordinates and action; completion does not reread the live selection. |
| Native launch, custom-menu edits and settings | Existing owned launch/environment records, path-based edit requests, settings snapshots and menu-generation checks; no new deferred file-row index. |
| Win32 broker and restart | Whole operation tuple, captured HWND/PID order, worker-private restart state, server epoch and source PID checks; queued RPCs do not reread the live client order. |

Transfer clipboard manifest I/O now uses a private model, published on the UI
only after completion. The shared on-disk clipboard remains authoritative for
external Files clients: the worker reads that fixed manifest path and consumes
its sequence conditionally; it does not read live UI clipboard fields. Explicit
Copy/Cut/drag source selection is always captured before deferral.

The round-2 regressions additionally replace a merged name map after Rename's
validation, remove personal items during Delete/Copy/Move, change the queued
New destination and Properties metadata, edit all Finish fields behind a
blocked Refresh, accept a Browse target before an Up reply, and edit targets
before pending Browse/Next replies. Four device-change cases refuse stale
Rename/Delete/Copy/Move. Eight isolated host mutations restoring the reviewed
failure behaviours fail at the corresponding semantic assertions.

The regressions replay blocked Refresh with insertion before the displayed
target, selection changes after command acceptance, multi-item Cut/Copy and
permanent Delete, rename text changes, shortcut target resolution, missing and
changed-type items, open context menus and inline edits, Paste Into, legacy
drop destination changes, full drag displacement, release and Escape before
completion. The shell-launch harness separately checks that completed metadata
cannot replace the inventory during index-sensitive interactions.

## Round 3 producer closure

The 0403 review identified two remaining producers using the union's current
name map and a Paste Into destination guard reconstructed at dispatch. The
single private `desk_file_item` record now carries physical path, logical
volume, published media generation, accepted `fm_meta` and whether that metadata
is available. Capture is memory-only. Worker validation uses the physical VFS
and atomically published media generations, before and after its metadata read.
It never resolves an accepted object through the merged adapter. No kernel or
SDK wire record changes were needed. Undo also retains its accepted container
guard through worker preparation.

| Producer | Capture and lifetime |
| --- | --- |
| Context menu / keyboard Rename, Delete, Cut, Copy, Create Shortcut, Properties | Capture from the displayed icon and its matching row at input acceptance; immutable model paths are projections of the captured items. Delete retains the same items across policy loading, confirmation and transfer. |
| Copy To / Move To / Send To, one or multiple sources | Each selected displayed icon produces a captured item. The handoff worker validates those items before writing the existing physical-path manifest. No union-map lookup occurs in the producer. |
| Paste / Paste Into / Paste Shortcut | Destination and locally known clipboard items belong to the accepted command. Dispatch copies those records to the worker, including when Refresh replaces or removes the destination row. The external clipboard manifest remains authoritative; an old local source guard only applies when that source is still in that manifest. |
| Desktop drag source | Drag start captures items once; manifest preparation and the eventual drop retain them. A newer cached row cannot replace their device/type metadata. |
| Files drag source | The source sends its existing path manifest. Its storage worker captures metadata while loading it and binds the media generation saved at drag-begin; the UI takes ownership of those records with the completed manifest. |
| Normal and right-menu folder/link drop destination | Hover captures the physical destination with metadata. Release/menu choice retains it through the transfer or link worker, even when live metadata subsequently changes. |
| Legacy desktop source / folder destination | Both are captured before manifest I/O and hit-testing is not repeated at completion. The transfer takes those same records, bypassing both mutable clipboard contents and the union map. External legacy drops capture their destination before worker clipboard I/O. |
| Shortcut Browse / Next / Finish | Picker paths come from their physical model, with accepted metadata. Browse acceptance retains the target item; Next and Finish carry it and captured fields, wizard serial and destination. Editing clears the old target identity; outstanding replies remain serial-checked. |
| Start-menu and toolbar Delete / Rename / Order / folder validation; shortcut drops | Shell snapshots retain file/folder metadata. Start Rename retains its source item through the name prompt. The edit request carries captured source/destination items, including drag-origin records for toolbar and Quick Launch/Start drops. Worker and standalone storage helpers reject changed devices/types. |
| New Folder / Text / Bitmap and Finish destination | The accepted container item carries cached directory metadata and the accepted media generation. A queued command cannot substitute a newer directory or generation. |

Each merged enumeration now has a private union map and freezes physical paths
beside its resulting entries before publication. Those paths move with action,
poll and transfer result adoption. The only remaining `fm_entry_path` calls in
`shell.c` build the presentation and deduplicate displayed shortcuts; they
consume listing-owned paths. There are no such calls in `folder.c` or
`folder_async.inc`. The sole union resolver call in folder code belongs to
listing construction, using its private map before publication. Underlying
model helpers (clipboard/rename/undo) receive the physical VFS and immutable
`result_paths`; they cannot consult a union adapter.

The primary sources in this document were rechecked before these changes.
Their object-identity and asynchronous-shell behavior support preserving
accepted objects across worker queues; they do not provide CiukiOS with an
atomic filesystem capability. Published media generations can reject an
observed removal/replacement; they do not prove that an unobserved media change
or a change after validation cannot occur. Unknown external manifest metadata
is obtained on its worker, never by blocking the input thread. The existing
cross-process manifests contain physical paths, not serialized identity
capabilities; the receiving Files application keeps its existing protocol.

The new producer regressions cover all three multi-selection handoffs, single
handoff, handoff device refusal, legacy Copy/Move and destination refusal,
Paste Into after changed/absent refreshed rows, drag source/destination and
link guards, successful link-drop publication before idle repair, Browse-to-Finish
target metadata and queued New/Copy/Finish/Undo media generations. The taskbar storage cases cover all edit operations and shortcut
drop source/destination metadata. Isolated negative-control mutations restore
the reviewed live-map/live-metadata behavior without editing production files;
the report records their semantic assertion failures and final host checks.

## Next trial records

Use a verbose boot to retain the existing two-second `[display]` samples.
During a large copy and program start, exercise pointer motion, window dragging,
Start, Refresh, New Folder, rename, shortcut Browse and removal.
Also issue Delete/Cut/Copy/Rename while Refresh is pending and insert an earlier
sorted item from another window: only the originally chosen paths may change.
Drag an icon while manifest I/O waits, move 200 pixels, then release; the full
displacement must survive. Repeat with release/Escape before completion. These
identity/geometry outcomes require UI/filesystem observations; worker and
latency serial records alone do not prove them.

- `[desktop] worker role=input-compositor-shell`, `system-icons`, `file-icons`,
  `folder-action`, `links`, `shell-metadata`, `media-remove`, `observer-open`,
  `power-cleanup`, `registry-backup` and `win32-storage` map task IDs to roles.
- `[desktop] storage-result kind=folder command=... ms=... error=...`,
  `kind=shell mask=...`, and `kind=win32 operation=... action=...` show slow
  work completing on those workers. Worker delays are allowed.
- `[storage] vfs_hold ... task=desktop#...` must name a storage worker, never
  the task identified as `input-compositor-shell` during an input turn.
- `[display] ... input_lag_us=... frame_p95_us=... frame_max_us=... completed=...`
  measures actual input presentation. Require continuing completed frames and
  inspect the maxima while input is generated. The absence of the 500 ms
  watchdog alone does not establish a 20 ms bound.
- No `[desktop] stall ... input_pending=1` during the copy/start/refresh trial.
  A recurrence in `ipc-recv` or `heartbeat` with no UI-side VFS hold requires
  scheduler/IPC/page-fault evidence, not another inference from worker holds.

`win32` operation values are Session=1, Power=2, List=3, Reap=4, Begin=5,
Tick=6, Idle-result=7, Server-spawn=8. Folder action values follow `folder.h`;
negative values describe policy, wizard, drag and handoff worker requests in
`folder_async.inc`. These are private diagnostics, not ABI constants.

## Round 4 captured producer closure

Rechecked the Microsoft Shell namespace, asynchronous icon extraction,
WM_ENDSESSION and dragging sources linked above, and the read-only Windows 98
Resource Kit chapter 28 (wrkc28_4.htm, wrkc28_5.htm, wrkc28_8.htm).
The namespace describes object identity independently of displayed positions;
the Resource Kit establishes independent shell work and input queues. The
resulting implementation decision is to retain each accepted private
`desk_file_item` across the remaining queues, with all physical validation
on workers. These are implementation guards, not Windows PIDLs or persistent
filesystem capabilities.

Shortcut Properties captures its source at dialog opening. Apply, OK and
Repair pass that same record to the links mailbox. Source snapshots include
worker-read device/type metadata and published media generation, including
shortcuts outside the Desktop and custom-menu listing. The worker validates
before reading and again immediately before replacement; inventory refreshes
cannot silently substitute a source or renew its generation.

Shortcut-folder hover captures the resolved target metadata (including the
cached target device) and generation with its resolved path. Subsequent hover
turns reuse that record. Browse Enter navigation passes its accepted picker
row record directly into the action, rather than recapturing an unknown path.
Typed paths and Up retain path capture, as they have no accepted row record.
No new synchronous UI storage operation, kernel ABI or SDK record is needed.
The prior same-path/same-device recreation and post-validation race limits
still apply. See the worktree report for exact regression commands/results.

On the next trial, include Apply, OK and Repair on an open shortcut Properties
sheet while media changes or the source disappears. Also navigate Browse and
drop onto a folder shortcut whose target is outside Desktop/custom listings.
The accepted source/target must be the only possible write destination;
stale operations must leave the replacement untouched. The existing worker,
VFS-hold and display records above establish execution roles and timing;
the saved shortcut bytes and physical target contents establish identity.
Host timing does not establish the T23 input-to-present bound.
