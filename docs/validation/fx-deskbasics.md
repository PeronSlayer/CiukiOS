# fx-deskbasics — desktop file operations and profile folders for a standard user

Written 2026-11-15 (directive `docs/directives/fx-deskbasics.md`). Report from
the trial machine, logged on as a standard user with the Italian UI: renaming a
`.txt` file on the desktop gives an error; the Pictures (Immagini) desktop icon
leads nowhere and gives an error.

## 1. Windows 98 behaviour (sources)

- **User profiles.** *Microsoft Windows 98 Resource Kit*, chapter 7, "How User
  Profiles Work" (`build/rskt/wrkc07_3.htm`): "If no profile is found, Windows 98
  creates a new user profile on the local computer using default settings", and
  each `\Windows\Profiles\<user>` folder holds Application Data, Cookies,
  Desktop, Favorites, History, My Documents, NetHood, Recent, Start Menu and
  Temporary Internet Files. "Overview of User Profiles" (`wrkc07_1.htm`):
  Windows 98 maintains each user's settings automatically.
- **Special folders exist on demand.** The Windows shell creates a missing
  special folder when it is asked for it (`SHGetFolderPath` with
  `CSIDL_FLAG_CREATE`, Microsoft Learn,
  <https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetfolderpatha>).
  My Pictures / My Music / My Video below My Documents are the Windows Me/XP
  layout (`CSIDL_MYPICTURES`, `CSIDL_MYMUSIC`, `CSIDL_MYVIDEO`), which CiukiOS
  already uses with English base names and localized display names.
- **Rename errors.** Explorer names the item and the reason, title "Error
  Renaming File", text "Cannot rename <name>: Access is denied. Make sure the
  disk is not full or write-protected and that the file is not currently in
  use." (Microsoft KB Q130589,
  <https://techshelps.github.io/MSDN/KB/Source/win95x/q130589.htm>). Never a raw
  error number.
- **Extension change.** With extensions shown, Explorer asks "If you change a
  filename extension, the file may become unusable. Are you sure you want to
  change it?" (Microsoft KB Q132618,
  <https://jeffpar.github.io/kbarchive/kb/132/Q132618>). The desktop shows every
  extension (Files' "Hide file extensions for known file types" is a Files view
  option, `fm_extension_changes`), so the question applies to every file rename
  on the desktop; Files already asked it.
- **Long file names.** Resource Kit chapter 10, "Using Long File Names"
  (`wrkc10_7.htm`): names up to 255 characters, more than one period; the
  invalid characters `\ / : * ? " < > |` are refused (`fm_valid_name`).
- **Slow double click.** Explorer's list view (the desktop is one) starts the
  label edit when the label of the already selected item is clicked once more
  and no double click follows within the double-click time
  (`LVS_EDITLABELS`, Microsoft Learn "List-View Control Overview",
  <https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview>).
  An unchanged name closes the edit; an empty name is refused with "You must
  type a filename." and the edit stays open.
- **Windows 9x shares no NT ACLs**: the CiukiOS kernel policy (OWNER, SHARED,
  PROGRAM classes) is its XP-class security model; users rename their own
  desktop items freely, All Users (SHARED) items need the non-Guest rights the
  policy grants, program anchors are protected.

## 2. Defects found and causes

1. **Every desktop rename, delete, copy, cut, drag and paste was refused as
   stale (ESTALE, -116)** — the owner's rename error. `fx-deskstall`
   (`9129d422b`) captured each icon's identity from the *listing* and
   revalidated it on the worker with `stat`. CiukiOS's `readdir`
   (`CIUKI_DIRENT_METADATA`, `apps/files/vfs.c list`) carries type, size and
   time but no device, so the captured `dev` was 0 while `stat` returns
   `st_dev` (drive + 1): `item_validate` saw a "different device" for every
   item. The private trial logs carry the matching records
   (`storage-result kind=folder command=-6 error=-116`, the drag manifest).
   Host tests did not see it because the fake VFS listing reported a device.
2. **Errors showed a raw errno**: "Cannot complete the file operation. Stale
   file handle (116)", without the item name.
3. **No extension question, no empty-name check, no slow-click rename** on the
   desktop (Files had the question).
4. **Pictures icon on a missing folder**: the icon's presence was decided by
   `stat("/Documents/Pictures")` (the machine's shared folder, present on every
   image) while the icon opens `<profile>/Documents/Pictures`. The accounts
   service skeleton (`apps/accounts/owner_kernel.c`) never created Pictures,
   Music or Videos, and nothing repaired an existing profile; Files then
   reported "Cannot open the folder".

## 3. Decisions and changes

- **Validation** (`apps/desktop/folder.c item_validate`,
  `apps/desktop/customize_io.h sh_item_validate`): the device is compared only
  when the capture knew it (non-zero); type and the media generation still
  fence a replaced or changed item. The same rule covers the Start-menu
  editing path. The ESTALE outcome now reads "The file or folder has changed
  since it was selected. Press F5 to refresh the view and try again."
  (`apps/files/transfer_ui.h`, shared reason table).
- **Messages** (`folder.c file_error_named`): "Cannot rename / delete / create
  / copy / move <name>:" plus the reason in words (`fm_error_reason`, shared
  with Files), titles "Error Renaming File" / "Error Deleting File"; Italian
  "Impossibile rinominare <nome>:", "Errore durante la ridenominazione del
  file". The shortcut wizard error line uses the same reasons. A refused
  rename leaves the edit open on the typed name, as Explorer does.
- **Rename commit** (`folder.c desk_folder_rename_commit`, used by Enter and by
  a click outside the edit; the context menu and F2 open the same edit):
  trims surrounding spaces, unchanged name closes the edit without storage
  work, empty name asks for one, a changed extension asks
  (`SH_CONFIRM_EXTENSION`: Yes renames, No or closing keeps the name).
- **Slow double click** (`shell.c slow_rename_target`, `slow_rename_tick`): a
  press on the label of the only selected, renameable icon arms it; the
  release sets a deadline of one double-click time; a second click (a double
  click) or any other press cancels; the main loop wakes for the deadline.
- **Profile folders** (`apps/desktop/profile_folders.h`): the standard set
  Documents, Documents\Desktop, Documents\Pictures, Documents\Music,
  Documents\Videos, Favorites, Application Data, Recent, SendTo, Templates,
  Start Menu, Start Menu\Programs, Start Menu\Programs\StartUp (no NetHood:
  Network Neighborhood is the netshare browser). Created at account creation
  (`owner_kernel.c` skeleton, plus Settings), by the legacy profile
  preparation (`users_io.c`, Videos added), and **repaired at every logon** by
  the session desktop itself (`logon_session.c desk_logon_profile`), so the
  user owns what is recreated. The Pictures icon now checks the session's own
  folder (`desktop.c`).
- **Files on a missing standard folder** (`apps/files/app.c recreate_prompt`):
  "<path> is not accessible. The folder was moved or removed. Do you want to
  create it again?" Yes recreates the profile's standard set on the Files
  worker and opens the folder; No leaves C:\ listed. Any other missing folder
  keeps the plain error (a missing game folder is not recreated empty).
- **Shell Folders registry values** for My Pictures/My Music/My Video are not
  added: Windows 98's own Shell Folders key has none of them; Win32 programs
  keep reading Personal.

## 4. Audit of the other desktop operations (standard user and administrator)

Run through the production native syscalls, retained-subject policy, OWNER and
FAT (`tests/host/security/desktop_operations_test.inc`): New Folder, New Text
Document, rename of an own item (also case-only, invalid name, Undo), rename of
an All Users item (SHARED: allowed for every non-Guest), rename of the
Quake III program anchor (refused for both, PROGRAM), Copy/Cut/Paste between
the desktop and Documents, Pictures to desktop move, desktop to Files copy of
an All Users item, Create Shortcut, Send To > Desktop, Properties metadata,
Delete to the Recycle Bin and Restore, Refresh; every desktop/Start/Quick
Launch target opens (My Computer, My Documents, the game anchor folder, the
user's and the machine's Start Menu\Programs, Quick Launch, Recycle Bin) and
an All Users shortcut is readable; a standard user cannot write the machine
Start menu. Network Neighborhood opens the netshare browser (no folder).
All passed with the fix; the stale-identity defect was the only failure in
the shell path (`tests/host/desktop/deskstall_test.h native_listing_case`
fails on the old validator).

## 5. Evidence still needed on QEMU or hardware

On a new image, logged on as CiukiUser (standard, Italian): F2 / menu / slow
click rename of a desktop `.txt` succeeds (serial `storage-result kind=folder
command=5 ... error=0`, never `error=-116`); dragging a desktop item into
Files (`command=-6 ... error=0`); the logon line `[desktop] profile folders
root=/Windows/Profiles/<id> created=<n>` once for an older profile, absent
afterwards; the Immagini icon opens Files on the profile folder; removing it
in a session and opening it again shows the recreate question and
`[files] profile folders recreate=<n>`.
