# Installed program ownership and inventory

Directive: `fx-beta-uninstall`. This extends the Windows 98 registration model
with explicit file ownership for programs lacking an uninstaller.

## Review follow-up decisions

Settings finalization uses an explicit Control Panel writer owner. An earlier
applet save must finish and deliver `cp_settings_saved` and its desktop reload
before removal formats its snapshot, so a pending Regional Settings Apply is
merged first. Removal's own completion cannot acknowledge an applet save.
An applet save arriving during removal's write retains one bounded latest
snapshot, with the same exact owned icon identities removed, and is submitted
after removal's completion. The applet receives only its own result. This is
CiukiOS event/ownership coordination, not behavior specified by MSI; the
[Microsoft registration fields](https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key)
and Resource Kit chapter 25 (`wrkc25_2.htm`, Installing/Removing Applications)
remain the metadata and shared-component precedents. Neither source permits
using another operation's settings completion as evidence of durable cleanup.

Microsoft's [CreateFile sharing rules](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilea)
and [DeleteFile permissions](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-deletefilea)
distinguish delete access from write access. Preflight must use the same
subject, REMOVE policy, lease and delete-sharing checks as native unlink,
without changing the namespace. Recheck at unlink; preflight cannot reserve
all files against concurrent opens or permission changes.

When an uninstaller or a previous cleanup removed parent directories, flush
the nearest surviving ancestor. Only ENOENT permits walking upwards; other
errors remain failures. The removal intent survives all incomplete work.
Ownership finalization loads and scans manifests on the worker, hands only
exact icon identities to the UI, waits asynchronously for settings durability,
then prunes directories and retires registry metadata and the intent on a worker.
Explicit current-profile installation roots are allowed; other profiles and
Windows system roots remain excluded.

TITLE_LIST version 1 retains complete bounded enumeration and NAME/KiB rows.
Version 2 explicitly opts into cursors, actual roots and the continuation flag;
unsupported versions return EOPNOTSUPP. The command record layout is unchanged.

Microsoft's [IF documentation](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/if)
defines ERRORLEVEL in terms of program exit status. FreeCOM's upstream
[command table](https://github.com/FDOS/freecom/blob/master/shell/cmdtable.c)
marks ECHO CMD_NO_ERRORLEVEL, while REN returns its own status. Ownership
batches test temporary/publication existence and REN's status; they must not
inherit an installer's exit status from ECHO. ECHO's status cannot prove a
complete redirected write. The pinned `freecom-0.85a-sources.zip` command
table confirms those flags. A stale temporary record is deleted and its
absence verified before writing a new one.

## Sources and decision

- [Microsoft uninstall registration fields](https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key):
  DisplayName, UninstallString and InstallLocation are separate metadata. An
  InstallLocation is not an ownership list. Keep existing uninstall commands;
  the new exact-file manager action needs a separate record. A metadata-only
  key's current protection and command fields are checked again before deletion.
  MSI is not required.
- Windows 98 Resource Kit, chapter 25, “Installing Applications” / “Removing
  Applications”, `wrkc25_2.htm` in the owner's read-only Resource Kit extraction:
  registry component tracking retains shared files. Its DOS/Win16 discussion
  permits removing an application directory while warning that shared/system
  components elsewhere cannot be attributed safely. Preserve the existing
  bounded directory fallback and never extend it to arbitrary roots.
- Original id Software DOOM shareware 1.9 `INSTALL.BAT` and `README.TXT`, from
  `third_party/games/doom-shareware/doom19s.zip` (installer SHA-256
  `1c49dca7b64a1ceb96b062ef7da0dcb2e5879d4dfbe902a10f5bfc94fe0e3a7d`,
  already pinned by `tests/dos-titles/install20.json`): INSTALL invokes DEICE,
  unpacks and runs SETUP; the README refers to the directory the user installed
  into. Preserve that actual directory, rather than reconstructing `C:\GAME`.
  The archive provenance is in the package's `UPSTREAM.json`; no payload is added.

The lead follow-up retains the existing Windows 98 behavior: a registered
UninstallString takes precedence; installations without ownership records keep
the existing bounded inferred removal. No existing installation is retroactively
attributed. The image builder continues registering bundled titles. Explicit
records add exact-file removal for custom native/Win32 and DOS destinations.
They supersede overlapping inferred trees, including stale selections, so an
exact claim can never widen into deletion of a shared parent. Registry claims
are checked across pages before offering an inferred native parent.

## Native and Win32 registration

`cp_program_register` is an internal installer integration API. A serialized
installer supplies an identity, display metadata, actual installation root and
an exact list of regular files (including any owned shortcuts). Mark existing or
shared runtime files `shared`; they are retained. The registration does not
claim directory contents. Files changed after registration are refused, using a
size/content fingerprint. This is a stale-file guard, not a cryptographic trust
boundary. Permissions and the current process credential remain authoritative.

Control Panel imports records on its completion-notified worker; hashing and durability do not run on the UI thread. Its Install action also accepts an explicit `.ciuki-owned` file
when a publisher supplies post-install registration:

```text
CIUKI-INSTALL-1
example
Example application
native

/mnt/e/Custom/Example
owned	/mnt/e/Custom/Example/APP.EXE
shared	/mnt/e/Custom/runtime.dll
owned	/Windows/Profiles/u000003e8/Documents/Desktop/Example.lnk
```

The separators after `owned` and `shared` are literal tabs. The fourth line is
`native`, `win32` or `dos`; the fifth line is the exact registry identity or an
empty line (HKCU keys have the `HKCU/` namespace). Every line ends with a newline.
Paths may be canonical native paths or absolute drive paths. Registration is
explicit ownership assertion by the installer; it is not automatic attribution
of files an arbitrary external installer wrote. An uninstaller, when present,
is run first and exact remaining owned files are cleaned only after success.
Registry NoRemove/SystemComponent restrictions still win.

Records live solely in the current profile's `AppData/Installations`. There is
no cross-profile inventory fallback. A registration has at most 1024 files;
limits return errors rather than silently dropping file claims. A temporary
record is flushed, renamed to `.own`, then its directory is flushed. Incomplete
`.tmp` records are ignored and can be retried. Removal validates every file
before deleting anything, flushes a `.own` -> `.rem` intent, deletes exact files
and flushes each parent. A restart keeps the `.rem` entry visible and resumes
missing files. The UI queues exact shortcut icon cleanup for durable settings
persistence; after completion a worker retires an eligible metadata-only
registry key and flushes it, then removes the intent last. A
second manifest referencing a file retains it. This is recoverable deletion,
not an atomic transaction spanning multiple native files/volumes.

Directories and newly added unlisted files are retained. Metadata and owned
paths reject traversal and host symlink components. Base/system binaries and
other users' profiles are excluded. An installer must mark pre-existing/shared
files truthfully; no inference from InstallLocation can supply that information.

## DOS registration

The installer publishes `C:\CIUKOWN\ID.OWN` in the user's private DOS Box C:.
ID is up to eight uppercase DOS filename characters. The newline-delimited
record is:

```text
CIUKDOS1
C:\CUSTOM\ROOT
O	C:\CUSTOM\ROOT\RUN.EXE
O	C:\CUSTOM\ROOT\DATA.DAT
S	C:\SHARED\RUNTIME.DLL
```

Tabs (or a single space after O/S) separate the ownership marker; `O` owns an exact file, `S` retains a shared file. A root
installation uses `C:\` on line two. Paths use absolute uppercase 8.3 components.
The installer writes `.TMP` and renames it to `.OWN` only after successful
installation. `scripts/test/dos_games.py:ownership_batch` generates that workflow
for an actual destination and an exact published file list. Gameplay staging
and direct-ZIP installation batches invoke it; original-installer media carry
`OWNREG.BAT` for execution at the returned prompt. This helper is explicit
registration, not a filesystem scan of disposable executable directories.
`OWNREG.BAT` is staged only for an original installer whose output is already
pinned (`installed.files`): the first calibration of an installer runs before
`pin-installed`, has no exact list, and relies on the `C:\GAME\<name>`
fallback. A direct-ZIP edition registers its members in `CALCOPY.BAT` and
carries no `OWNREG.BAT` (fx-calimg17, `docs/validation/fx-calimg17.md`).

The DOS manager reads those records through the user's journal. It excludes
every path present in the read-only unified base, reserved DOS/system paths,
directories, read-only files and shared records/references. Exact-file deletion
and metadata retirement use one journal commit. Before its commit marker, replay
exposes the complete previous state. Empty directories and unlisted files stay.
Host DOS Box shortcuts are a different namespace: a shared installation root
alone never authorizes deleting them. Register exact host shortcuts separately
in native ownership metadata; automatic cross-namespace shortcut association
is not yet provided.

The existing `C:\GAME\<name>` discovery remains the fallback for original
installers that publish no record. Only its immediate 8.3 directories holding
a program are considered, with the existing bounded walker and one journal
commit. Base paths and trees covered by explicit records are excluded. Other
arbitrary executable-bearing directories are never inferred disposable.

TITLE_LIST retains its 136-byte ABI and existing operation number. Version 1
returns the complete bounded list with the original `NAME<TAB>KiB<LF>` rows,
no cursor and no continuation flag. Version 2 opts into paging: input name
is an exclusive identity cursor; output focused indicates another page. Text
rows are `IDENTITY<TAB>KiB<TAB>actual-root<LF>`. A record has identity `OWN:<id>`;
a fallback directory retains its original 8.3 name. The colon cannot occur in a
DOS directory name, so a record id equal to an inferred directory never shadows
that directory. Both identities fit the existing text/command fields. Control
Panel displays the program name without the `OWN:` namespace. The kernel
returns up to eight rows per response within 4096 bytes. The panel streams all
pages into its bounded selection. TITLE_REMOVE receives the stable identity.
Fallback DOS Box shortcut cleanup is preserved; explicit records retain
unregistered host shortcuts because a shared guest root is insufficient proof.

## Unified inventory pages

`cp_program_page` and the registry page adapter retain the smallest caller-sized
page after an exclusive cursor, ordered by case-insensitive display name, kind,
and exact namespaced key (or native location). Every provider is visited;
protected records have no replacement priority over removable ones. Each
bounded selection is independent of provider directory/enumeration order.

Control Panel provides First and Next. Refresh preserves the selected identity,
including when changed entries move it to another page. Navigation starts a
new selection. Enumeration observes a live catalogue: changes before a cursor
are seen by First/Refresh, not by pretending the cursor is a frozen snapshot.
Removal always uses identity, never a row index carried over from an older scan.
The legacy capped list adapter is retained for existing diagnostic callers;
the interactive panel uses the page API.

## Qualification still required

Host tests cover the production ownership/removal model and cursor adapters.
A green host sanitizer run outside the restricted process-inspection sandbox,
lead cross-review, canonical build and runtime/hardware evidence remain
integration requirements. Existing installations need no migration and keep
registered-uninstaller/inferred removal. Publishers can opt into exact records;
process-tree/VFS attribution is outside the lead follow-up's accepted model.

## Lead runtime probes

Run these only after lead integration and a canonical build, sequentially:

```bash
bash scripts/test/acceptance.sh --case acc-uninstall-dos
bash scripts/test/acceptance.sh --case acc-uninstall-dos-custom
bash scripts/test/acceptance.sh --case acc-uninstall-win32
bash scripts/test/acceptance.sh --case acc-uninstall-bundled
```

The first case is unchanged: it creates no ownership metadata and proves
inferred discovery/removal. The custom case publishes a record under a shared
parent and checks that its unowned sibling survives. `UninstallTests` host-checks
both cases' commands, serial patterns and independent disk expectations.
Original title installer recipes remain available through the acceptance
suite; `OWNREG.BAT` is optional explicit registration at the declared target.
For a user-selected target, generate the batch with that actual destination.

For native/Win32 ownership and pagination, use the interactive canonical image
(`make qemu-run-full`, lead only) and this probe:

1. Install a test native program at a custom path. Supply a `.ciuki-owned` file
   as above, listing the program and one exact shortcut as owned and a runtime
   as shared. Import it with Control Panel's Install action. Confirm that Cancel
   leaves all files; Remove deletes only the owned files and shortcut. Reboot
   and verify inventory and retained files. Repeat with a DisplayName-only
   Win32 key (fifth manifest line: its exact namespaced registry identity).
2. Repeat with an existing UninstallString. Confirm the program's own uninstaller
   runs first. On cancellation its key, owned files and shortcuts must stay.
   Change the key to NoRemove/SystemComponent and confirm manager removal is
   refused. Host coverage: `test_beta_uninstall.py`, `test_win32_adapter.py`
   (`test_registry_launch_and_supervision`) and the original `test_add_remove.py`
   (`test_inventory_and_removals`).
3. Register at least 33 distinct test entries, mixing native exact records,
   HKCU/HKLM keys and protected entries. Traverse First/Next without deleting
   anything; every removable identity must be reachable. Select one, add/rename
   an earlier entry, Refresh, and confirm the selection remains on that identity
   even if its page changes. Host coverage: `test_beta_uninstall.py`,
   `test_control_jobs.py`, `test_desktop.py` (`test_control_display_positions`).

Record the canonical image SHA-256, serial records and disk checks. Hardware
checks repeat persistence, durability and UI navigation on that same image.

For the review follow-up, also repeat the native/Win32 probe with its root
inside the current profile's `AppData`. Try registration and removal against
another profile and a Windows system root; both must refuse. Use an uninstaller
that removes its whole installation directory and key; exact cleanup must
retire the entry without an ENOENT retry loop. Hold the second of two owned
files through Win32 with `FILE_SHARE_READ | FILE_SHARE_WRITE`, excluding
`FILE_SHARE_DELETE`; Remove must leave both files and the registration intact.
Release the handle and retry. During a large ownership removal, keep moving
and repainting Control Panel through its final settings/registry phase. These
paths have host regressions in `test_beta_uninstall.py`,
`test_file_enforcement.py` and `test_control_jobs.py`.

For the settings-completion follow-up, run the same interactive probe while
an owned removal's file worker is active. Return Home, open Regional Settings,
select Italian and Apply, then allow removal to finalize. Check that saving
finishes, the desktop reloads the regional formats, another page opens, and
Control Panel closes. Reopen/reboot to verify the regional values and exact
shortcut cleanup persisted. Repeat with Apply arriving during final settings
I/O. `test_control_jobs.py` gates the production writer in both orderings,
checks the actual settings file and both desktop notifications, and injects
EROFS separately into removal and Regional Apply to check result ownership.
