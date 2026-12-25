# fx-inuse: a folder stays "in use" after every program that used it ended

Record of 2026-11-28 (directive `docs/directives/fx-inuse.md`, Addendum 1).

## Trial evidence (boot 90, update upd12w)

- Files pid 24 extracted a 3,993-file archive into `Documents\RetroRobaCiuki`; a DOS window
  ran `DUKE3D.EXE` with its current directory in `...\GAMES\DUKE3D`; the DOS VM ended cleanly
  (`[dosvm] desktop-c ... action=close forced=0 error=0`, `lifecycle stage=cleanup ... result=0
  retained=0`).
- The first Cut/Paste of `DUKE3D` to `C:\` failed **while pid 24 was still running** (log line
  ~8064), so the refusal is not a leak of the later End Task. The second attempt (Files pid 61,
  after End Task of pid 24) failed identically.
- Addendum 1: an unrelated folder (18 items, profile `Games` to the empty `C:\Games`) failed the
  same way, while `MD`/`MOVE`/`REN` of a new folder inside the profile (AppData, Documents)
  worked from the SSH shell.

## Holder found

`src/kernel/proc/posixpath.c` `rename_authorize` checks `subtree_busy()` only when a move
crosses an ownership/policy boundary (profile to public root here; moves inside the profile
never reach it, which is exactly the trial's split). `subtree_busy()` treated **every open
legacy-VFS node without a native namespace identity** as inside any directory being moved:

```c
if(!n ? directory(top) || ... : px_below(n,top)) return true;
```

Kernel VFS tables (`vfs_table_init`, no subject) never create native nodes, and the kernel
boot log (`src/kernel/core/bootlog.c`, handle open for the whole session on C:) and the
pagefile are such nodes. So on the trial machine every folder of C: was "in use" for a move
from the profile to `C:\`. Holder of the report: `legacy` kernel-table file outside the folder
(the boot log), pid 0.

Examined and not the holder:

- Process teardown: `close_resources` (`src/kernel/proc/process.c`) closes every descriptor
  and releases the current directory on exit and on End Task; host test covers it.
- DOS VM: its subject table and handles go with `vfs_table_destroy` at VM cleanup (trial log
  shows a clean cleanup); host test covers current directory and open file before and after.
- Restart pins (`vfs_pin_fence`): every REMOVE/RENAME of a pinned slot either is refused or
  clears the pin, so a pin cannot carry over to a reused slot through the namespace; only a
  path that rewrites directory slots without a FAT transaction (directory compaction in
  defrag) could leave one, and no pins existed in this trial.
- Desktop links watch and Files folder watch: the watches were on folders outside DUKE3D; see
  the change-notification decision below.

## Decision and sources

- Windows refuses a folder rename only while something beneath it is open: fastfat
  `FatSetRenameInfo` ("Check that we were not given a dcb with open handles beneath it", loop
  over `FatGetNextFcbBottomUp`, `UncleanCount != 0` gives `STATUS_ACCESS_DENIED`),
  https://raw.githubusercontent.com/microsoft/Windows-driver-samples/main/filesys/fastfat/fileinfo.c
  lines 2906-2960 (read 2026-11-28).
- An open legacy node without a native identity is now located through its owning directory's
  on-disk `..` chain (`vfs_directory_contains`, the same walk the legacy `busy()` uses), so it
  holds a folder only when it lies inside it.
- Change notifications: a directory description armed only with `CIUKI_DIR_WATCH`
  (FindFirstChangeNotification) no longer holds a folder, as the directive requires for the
  Windows 98 model (Microsoft documents the result as "a handle to a find change notification
  object",
  https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstchangenotificationa).
  On NT, fastfat would refuse it (Wine opens the watched directory with
  `FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE`,
  https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/kernelbase/file.c line 1194);
  the Windows 98 behaviour is the directive's, not verified here against a Windows 98 primary
  source. The watch is keyed by the directory's first cluster and follows the move; its re-arm
  and any listing re-authorize against the new label (`file_description_authorize_locked`).
- A plain open directory handle, an open file, a process current directory, a DOS VM current
  directory or handle, a delete-pending object and an in-flight reference still refuse the
  move (EBUSY), as before.
- Holder naming: `[files] rename busy holder=<pid>/<program>/<kind> owner=... object=...
  source=...` in the kernel log at every refusal; call 98 operation `CIUKI_FILE_INFO_HOLDER`
  (5) with `struct ciuki_file_holder` (104 bytes) for programs; Files' job log
  `[files] job=<verb> error=<errno> busy holder=<pid>/<program>/<kind> owner=... object=...
  item=<path>` and `done ... errors=<n> error=<errno>` (a refused call the user cancelled no
  longer reports `errors=0`). pid and program are reported to the same user, an administrator
  or SYSTEM only.
- `REN` (Terminal and `ciuki-shell`, apps/terminal): the second argument is a new name in the
  source's folder; a drive or path is refused with cmd.exe's "The syntax of the command is
  incorrect." and ERRORLEVEL 1. Microsoft: "You can't specify a new drive or path when renaming
  files. You also can't use this command to rename files across drives or to move files to a
  different directory." (https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/ren).

## Host evidence

- `tests/host/security/file_enforcement_test.c` `test_inuse` (H04, production namespace, VFS,
  FAT, process teardown): built against the pre-fix `posixpath.c`/`syscalls_file.c` it prints
  `unrelated folder move=-16`, `DUKE3D move=-16`, and `0` once the kernel-table file is closed;
  with the fix every case passes.
- `tests/host/desktop/files_explorer2_test.inc` `retry_busy_log_test`: the Files job log line.
- `tests/host/desktop/terminal_test.c`: REN in place, path and drive refused.

## Round 2 (2026-11-29)

Lead decisions of 2026-11-28 20:45: watch-only directory descriptions never hold a folder
(kept for every move), and holder identity is shown as Windows shows it (accepted).

### Change notifications: Windows 95/98 source

The Windows 95 DDK page "Find Change Notification"
(https://techshelps.github.io/MSDN/WIN95DDK/HTML/S30C4.HTM, read 2026-11-29) says:

- "The support is done entirely in the IFS manager".
- "FSDs are not aware of the presence of change notification."
- "The FindFirstChangeNotify is not sent down the filesystem api hook."
- "the notification is done only for files that are opened in the specified path or subtree".

A Windows 98 notification therefore opens nothing on the volume, so no file system driver holds
the watched directory. This is the Windows 98 primary source that the round 1 record lacked.
CiukiOS keeps the watch keyed by the directory's first cluster. It does not hold the folder.

### Restart pins keyed on the object

Before this round, `vfs_pin_fence` (`src/kernel/proc/posixpath.c`) keyed a pin on the parent
cluster and slot index only. A slot rewritten outside the namespace's FAT transactions could
leave a stale pin that blocked an unrelated entry. Directory relocation by defragmentation was
one such rewrite.

- **Pin record.** A pin also records the object's creation stamp and directory bit, beside the
  first cluster it already recorded. These are the fields `px_identity_locked` folds into the
  identity.
- **When a pin holds.** `px_pin_object` answers a pin only while the slot still names that
  object. `vfs_pin_fence`, `px_pinned` and `OBJECT_PINNED`/`PARENT_PINNED` all use it.
- **Stale pins.** Any allowed change of a slot drops a stale pin left on it. A new mark of the
  slot replaces the stale pin in place.
- **Native file removal.** The FAT copy of a native file's name removal has no first cluster
  (`remove_node`). The fence then compares the node's own entry (`px_fence_object`).
- **Defragmentation.** `storage_defrag` brackets each step with `vfs_defrag_step_locked`.
  1. Before the step, `px_volume_relocating` records the clusters the volume's pins name: each
     pinned entry's parent and each pinned object's first cluster, at most 512 for 256 pins.
  2. During the step, `defrag_relocated` (`fat.c`) moves each recorded cluster along every
     chain the step publishes at a new first cluster: a file move (`defrag_move`), the first
     cluster of a compacted file (`defrag_compact_file`) and each directory of a relocated
     subtree (`defrag_directory_step`).
  3. After the step, the pins take the new clusters. This also happens after a step that failed
     once it had published a move.
  4. No pin is dropped, whatever the size of the moved subtree. If the record cannot be
     allocated, the step does not run (ENOMEM).
- **Records updated.** The REGISTRY broker's restart contract text (`apps/registry/restart_work.c`,
  the `abi.h` comment of `CIUKI_SECURITY_PATH_CHECK_PIN`, `docs/validation/fx-instacc.md` D2
  amendment) now says that a pin names an object.
- **Identity after a move.** A pin that followed a defragmentation move keeps its object fenced.
  The object's identity (first cluster folded in) changes, though. A restart job bound to the
  old identity is therefore cancelled at the broker's next proof, which fails closed. The lead
  must decide whether to keep this (see the report).

### REN as MS-DOS 7 and cmd.exe

Sources (read 2026-11-29):
- Microsoft `ren`: "Characters represented by wildcard characters in filename2 will be identical
  to the corresponding characters in filename1." "If filename2 matches an existing file name,
  the following message appears: Duplicate file name or file not found."
  https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/ren
- RBIL INT 21h AH=56h: "(DOS 3.1+) wildcards are allowed if invoked via AX=5D00h", "Wildcards
  in the destination are replaced by the corresponding char of each source file being renamed."
  https://fd.lod.bz/rbil/interrup/dos_kernel/2156.html
- RBIL INT 21h AH=17h: "the new filename ('?' wildcards OK, no drive) is stored in the 11 bytes
  beginning at offset 11h", "FFh no matching files, file is read-only, or new name already
  exists". https://fd.lod.bz/rbil/interrup/dos_kernel/2117.html

Implemented in `apps/terminal/commands.c` (`term_ren_name`, `ren_command`):
- **Template.** The template applies per field, as the 11-byte FCB name does: the base, then
  the extension split at the last dot, without the 8.3 limits.
  - `?` keeps the source character at that position.
  - `*` keeps the rest of the field.
  - Any other character replaces the source character.
  - A template without an extension gives a name without one (`REN *.TXT *`).
- **Wildcard source.** A wildcard source renames files only, as an FCB search with the normal
  attribute does.
- **Existing target.** For a target that exists, the command prints the documented "Duplicate
  file name or file not found", goes on with the next file and ends with ERRORLEVEL 1. A single
  named file keeps EEXIST.
- **Case-only rename.** A new name that differs only in case renames the same entry (`REN a.txt
  A.TXT`). The kernel's `rename_inner` already rewrites the name when source and destination
  are one node.
- **Path in the new name.** A drive or path in the new name is still a syntax error (round 1).

### Desktop host suites failing on a pristine staging export

`test_desktop_folder` failed at `deskicons_test.h` `di_to`, and `test_window_model` failed at
`window_model_test.c` row_create, which follows `pointer_to`. Both fixtures sent one relative
`CIUKI_INPUT_MOTION` event and expected the pointer to land on the exact target pixel. Since
fx-mouseaccel, a relative hardware count gets Windows 98 acceleration (`desk_shell_scale_motion`;
speed 1 doubles past 6 mickeys). The pointer therefore overshot and the click missed its icon or
row.

The fixtures now send the unscaled MouseKeys motion (`source=DESK_ACCESS_SOURCE`), as
`desktop_test.c` `pointer()` already did. So does the fx19 drag case in `desktop_dnd_test.h`.
What the tests protect (icon drag, selection and window rows at exact pixels) is unchanged. The
acceleration itself stays covered by `desktop_test.c` `test_motion_profiles`.

### Host evidence (round 2)

- **Pins (H04).** `file_enforcement_test.c` `test_pin_identity`:
  1. A stale pin on a reused slot blocks nothing: `rename ... result=0`, pins 1 -> 0.
  2. After defragmentation (3 followed clusters, 20 moves, DIR 507 -> 179, KEEP.DAT 508 -> 172,
     parent 507 -> 179), unlink and rename both answer -16. The holder is `CIUKI_HOLDER_PIN` and
     the content is intact.
  3. A step without pins allocates nothing.
- **Broker.** `restart_inuse_test.c` (`test_win32_broker.test_restart_object_pins`):
  - INUSE-P1: a bound object replaced in place outside the namespace is not fenced. Its job is
    cancelled as `result=unpinned` and not applied.
  - INUSE-P2: objects in place stay pinned and are applied.
- **REN.** `terminal_test.c` `ren_rules`: template unit cases, wildcard source over files only,
  collision with ERRORLEVEL 1, case-only renames of files and directories.

## Round 3 (2026-11-29, lead decisions)

### Decisions applied

1. **Defragmentation skips pinned objects.** A restart-pinned file is never moved
   (`fat.c` `defrag_move` → `defrag_pinned_file`; this also covers whole-chain compaction and the
   startup placement step, which go through `defrag_move`). A directory relocation
   (`fat_defrag_dirs.inc`) is skipped when its subtree holds a pinned folder or the folder of a
   pinned entry (`defrag_pinned_dir`), the same way it already skips trees holding an OWNER-proof
   folder (`pinned_dir`). A relocation gives a folder a new first cluster: that cluster is the
   folder's identity and the parent half of every slot in it. So the identity the REGISTRY broker
   bound (`px_identity_locked`, OWNER object proof: a folder's first cluster, a file's slot) stays
   the same, and a pending restart job survives a defragmentation. Unpinned files beside a pinned
   file still move. Round 2's following of moved clusters is removed: with the skip, nothing it
   followed can move.
2. **The native layout migration carries the pins.** `native_executor.c` `locked_run` opens the
   record of the volume's pins under the namespace lock before each turn
   (`vfs_relocation_locked` → `px_volume_relocating`) and applies it after the turn under the same
   lock. Each journalled relocation (`relocate`: plan moves, parked source folders, the inverse,
   rollback leftovers) reports the object's new slot (`fat_pin_moved`). The entry keeps its first
   cluster and creation stamp, so the pin is re-keyed to the new slot with its marking generation.
   Any pin left on that slot is stale by definition and is dropped. If the record cannot be
   allocated, the turn still runs and logs `[layout] migration: restart pins not carried`; the
   pins of relocated objects then name old slots and the broker cancels those jobs
   (fail-closed).

The record (`struct fat_volume pin_slots`) is a snapshot taken under the namespace lock. No pin
can be added while a defrag step or migration turn holds the drive: `px_path_check` resolves its
path through `node_available` → `px_ro_check_locked`, which reserves the drive first.

### Sources

- Microsoft, Disk Defragmenter window (Windows XP/Server 2003 generation): files that cannot be
  moved stay in place and are shown as unmovable (paging file, NTFS change journal).
  https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2003/cc786151(v=ws.10)
- The Windows 98 Resource Kit (`build/rskt`, wrkc10_3.htm, wrkc10_5.htm "Defragmenting Disks")
  describes Disk Defragmenter and the Applog placement. It has no statement on unmovable files. The
  Windows 98 legend wording ("Data that will not be moved") was not found in a primary source.

### Facts found while doing it

- **Boot-time migration.** The migration runs in `core/init.c` (`native_migrate_boot`) before any
  process, so the in-memory pin table is empty in a normal boot. The carry matters for a run while
  pins exist. Across a restart, the broker re-pins by path (`pin_sync`, "previous boot" rule:
  untouched since mount). A job on a file inside a relocated folder keeps its identity (same slot,
  same folder first cluster).
- **Identity of a relocated file.** A job whose object is a file that the migration itself
  relocates gets a new identity: the OWNER proof of a file is its slot. The broker answers
  `result=replaced` and cancels it (fail-closed). Carrying the pin cannot change that; only a
  folder's identity survives a relocation.
- **Pre-existing namespace cache behaviour.** `node_find` matches a cached px node by slot alone,
  and `node_refresh` keeps the node's kind. A slot rewritten outside transactions with an entry of
  the other kind (file ↔ folder) is seen with the old kind until the node is dropped. This does not
  occur in the boot-time migration (no nodes yet) or in defragmentation (no kind changes).
  Recorded, not changed.
- **Online resize.** Online resize of a data volume (`storage_resize.c`) detaches the volume and
  renumbers clusters, which leaves pins on it stale (fail-closed). The system volume is resized at
  boot, before any pin. Not in this round's decisions.

### Host evidence (round 3)

- **H04 `test_pin_identity`:**
  - With 2 pins recorded, 20 moves: DIR 507 -> 507 and KEEP.DAT 509 -> 509 stay. Their identities
    are unchanged, unlink/rename answer -16, the holder is `CIUKI_HOLDER_PIN` and the content is
    intact. The unpinned OTHER.DAT (510 -> 172) and DIR2 (508 -> 179) move.
  - Once the pins are released (none recorded, 3 moves): DIR 507 -> 249 and KEEP.DAT 509 -> 260
    (parent 507 -> 249) move.
  - Migration relocation: MIG slot 505/3 -> 254/2, first 253 kept. It took the slot of a stale
    pin, which went. Pins held 2. MIGNEW is pinned with its identity kept, F.DAT is pinned with
    its object and parent identities kept, unlink/rename answer -16, and the unpinned Z.DAT gets
    no pin.
- **Executor `test_restart_pins_go_with_the_relocated_folder`** (production executor on the
  installed-system fixture):
  - The pin of `/Windows/Desktop` is carried to `/CiukiOS/Shared/Desktop` by the migration and
    back by the rollback (`PIN carried moves=1 turns=2 slot=43/23 target=43/23`).
  - A stale record of the same slot is never carried.
  - Negative control: with the `fat_pin_moved` call removed, the test fails (no `carried`).
