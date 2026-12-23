# fx-ntfsreparse: NTFS junctions and symbolic links followed as Windows does

Directive `docs/directives/fx-ntfsreparse.md` (2026-12-19 19:31, owner
decision "Seguile come Windows"; addendum 19:50 with review findings L6, L7,
L9 and L10 of fx-ntfsbeta). Base 25273361b. Host evidence only; written
2026-12-19 20:47, updated 22:12 (security census).

## Sources

- **S1** Microsoft Learn, Reparse Points
  <https://learn.microsoft.com/en-us/windows/win32/fileio/reparse-points>:
  "There is a limit of 63 reparse points on any given path."
- **S2** Microsoft Learn, Symbolic Links
  <https://learn.microsoft.com/en-us/windows/win32/fileio/symbolic-links>,
  Hard Links and Junctions
  <https://learn.microsoft.com/en-us/windows/win32/fileio/hard-links-and-junctions>,
  Creating Mounted Folders
  <https://learn.microsoft.com/en-us/windows/win32/fileio/creating-mounted-folders>,
  Naming a Volume
  <https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-volume>
  (`\\?\Volume{GUID}\`), CreateSymbolicLinkW
  <https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-createsymboliclinkw>.
- **S3** Microsoft Learn, Reparse Point Tags
  <https://learn.microsoft.com/en-us/windows/win32/fileio/reparse-point-tags>
  (IO_REPARSE_TAG_MOUNT_POINT 0xA0000003, IO_REPARSE_TAG_SYMLINK 0xA000000C),
  and REPARSE_DATA_BUFFER
  <https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntifs/ns-ntifs-_reparse_data_buffer>
  (SubstituteName/PrintName offsets, SYMLINK_FLAG_RELATIVE).
- **S4** Microsoft Learn, CreateFileW
  <https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilew>
  (FILE_FLAG_OPEN_REPARSE_POINT 0x00200000), WIN32_FIND_DATAW
  <https://learn.microsoft.com/en-us/windows/win32/api/minwinbase/ns-minwinbase-win32_find_dataw>
  (dwReserved0 is the reparse tag when FILE_ATTRIBUTE_REPARSE_POINT is set),
  System Error Codes 1700-3999
  <https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--1700-3999->
  (ERROR_CANT_RESOLVE_FILENAME 1921, "The name of the file cannot be resolved
  by the system").
- **S5** Microsoft Learn, Symbolic Link Effects on File Systems Functions
  <https://learn.microsoft.com/en-us/windows/win32/fileio/symbolic-link-effects-on-file-systems-functions>:
  CreateFile without the flag returns a handle to the target, with it to the
  link; DeleteFile deletes the link, not the target; FindFirstFile and
  GetFileAttributes(Ex) report the link; SetFileAttributes acts on the link
  ("retrieves attributes for the symbolic link", as written on the page);
  CopyFile copies the target. SetFileAttributesW
  <https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-setfileattributesw>:
  FILE_ATTRIBUTE_REPARSE_POINT cannot be set with it.
- **S6** Mount manager: Microsoft Learn, Supporting Mount Manager Requests in
  a Storage Class Driver
  <https://learn.microsoft.com/en-us/windows-hardware/drivers/storage/supporting-mount-manager-requests-in-a-storage-class-driver>,
  IOCTL_MOUNTMGR_QUERY_POINTS
  <https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/mountmgr/ni-mountmgr-ioctl_mountmgr_query_points>,
  MOUNTMGR_MOUNT_POINT
  <https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/mountmgr/ns-mountmgr-_mountmgr_mount_point>;
  ReactOS master `drivers/filters/mountmgr/database.c` (SHA-256
  `a405fa2089ca068415b48e027f1fe1f459c170a1526090e3ca77f6abd487e8f0`) and
  `mntmgr.h` (`8dcd99bb120a12af48619137c4853cc345e801906b0fe6605abb7fa44132ae0f`):
  the remote database `\System Volume Information\MountPointManagerRemoteDatabase`
  of DATABASE_ENTRY records (EntrySize, EntryReferences, SymbolicName and
  UniqueId offset/length), the symbolic name `\??\Volume{GUID}`. The basic
  MBR disk unique ID is the 4-byte disk signature and the 8-byte partition
  byte offset (MountedDevices values, libyal winreg-kb).
- **S7** libntfs-3g (tuxera/ntfs-3g `edge`): `libntfs-3g/reparse.c`
  (`33729aa05e5c4db1a407289e0c551acb5d40c72a52cc99a7ba681c7c89c03212`:
  junction and symbolic link decoding, `valid_reparse_data`, the 16 KiB
  limit), `libntfs-3g/dir.c` (`915b9b024bebc28be8fede0e529edc7d793fc5f6e8f98ebedf7423df426b3423`),
  `include/ntfs-3g/layout.h` (`44ea312661291e013fa49e6941d376610be29d2d19d395ddced79106d935ab59`).
- **S8** Linux v6.12 `fs/ntfs3`: `inode.c`
  (`2ff53466fa89df8f2fad00f3c53d3b721ce40ada565a12ef733214959684e1a7`,
  `ntfs_translate_junction`, `ntfs_readlink_hlp`), `namei.c`
  (`3f003d9fc334cbd73e1ba68189a4071debb3dedbe368e0ee4577b4621cca3043`),
  `ntfs.h` (`fee7befcc1e63a30b778ff205098215aa78b5cb90560253e79f53d5f49fc8178`,
  struct REPARSE_DATA_BUFFER).

The downloaded copies are in the worktree's ignored
`build/codex/ntfsreparse-src/` (not part of the tree).

## Behaviour and implementation

| Windows (source) | CiukiOS |
| --- | --- |
| A junction or symbolic link anywhere in a path is followed, the last component too unless the caller names the link (S2, S5) | Two walkers: `vfs.c` (DOS INT 21h, Win16 through the DOS bridge, kernel callers) rewrites the path before the operation (`reparse_rewrite`, `reparse_step`); the POSIX resolver (`posixpath.c`: native calls, the Win32 relay, Files) hops inside the walk (`PX_EREPARSE`, `hop_prepare`, `hops_follow`). Name operations (stat, attributes, delete, rename, rmdir, a search pattern, FILE_FLAG_OPEN_REPARSE_POINT) act on the link. |
| At most 63 reparse points on one path; a loop is the same error (S1, S4) | `FS_RO_LINK_HOPS` 63; the 64th: `FS_ELINKS` (vfs.c), `-ELOOP` (native, new abi.h `ELOOP` 40), Win32 1921, DOS 3 (DOS has no such code: path not found). |
| Substitute names `\??\C:\...`, `\??\Volume{GUID}\...`, relative links from the link's folder (S3, S7 reparse.c, S8 `ntfs_translate_junction`) | `fs_ro_link_parse` classifies DRIVE, VOLUME, RELATIVE, ROOTED (`\dir` on the link's volume) and UNC (not followed: EOPNOTSUPP, as before). A Volume{GUID} is found in a mounted NTFS volume's mount manager remote database (S6) and matched to a letter by the 12-byte MBR unique ID set at mount (`mount.c mbr_unique_id`, FAT and NTFS partitions of MBR disks). |
| Target volume not mounted: path not found | `vfs.c` FS_ENOTDIR (DOS/Win32 3); native ENOENT; Win32 CreateFile 3 when the probe crossed a link. |
| Access checks at the target; a read-only target stays read-only | The walks continue on the target's nodes: the policy checks, `protected_path` (Win32 writes to C:\System through E:\SysLink refused 5) and the target volume's own read-only state apply. |
| FILE_FLAG_OPEN_REPARSE_POINT opens the link (S4, S5) | `PX_O_ENTRY` (kernel-internal open flag): an attribute-only handle on the link; write access or truncation refused (5); reading its data is not offered (EOPNOTSUPP). |
| FindFirstFile: FILE_ATTRIBUTE_REPARSE_POINT and the tag in dwReserved0 (S4) | `ciuki_w32_file_info.reparse_tag` (wire size 844 to 848); kernel32 copies it to dwReserved0. Namespace views report IO_REPARSE_TAG_MOUNT_POINT. |
| DeleteFile, MoveFile, RemoveDirectory act on the link (S5) | Unchanged from fx-ntfsbeta, now with followed links; the targets stay. |
| CopyFile copies the target; Explorer XP copies a junction's content (S5, directive) | Files: a copy enters a junction (the kernel follows it) and creates an ordinary folder; the count pass and the copy agree. |
| Properties of a link | Files' Properties shows "Target:" with the stored print name (call 98 `CIUKI_FILE_INFO_LINK`, `struct ciuki_file_link`), or "Reparse point XXXXXXXX" for another tag. |

### Review findings (addendum)

- **L6** `ntfs_rw_rename` takes the tag of the new `$FILE_NAME` from
  `$REPARSE_POINT` wherever it lives (`rename_tag` through `xkeys_read`, as
  the delete); `dup_tag` removed.
- **L7** Files: a move to another volume of a folder holding a junction is
  refused (EOPNOTSUPP) before anything of it is created; the count pass
  records the junctions it does not enter (`fm_totals.links`).
- **L9** SetFileAttributes and call 98 SET (attributes, times) resolve the
  entry: an EFS file, a junction or a symbolic link is changed itself (S5).
  GET and the listing report its times and size from its record
  (`ntfs_ro_entry`, `fs_ro_refresh_entry`), never opening its content.
- **L10** A folder with FILE_ATTRIBUTE_ENCRYPTED is listed and entered
  (NTFS encrypts only `$DATA`); files created inside are plain.

## Deviations and decisions for the lead

1. Junction targets on a GPT disk or removable media: no unique ID is set
   for them, so a `\??\Volume{GUID}\` naming such a volume is path not
   found. The Windows SYSTEM hive (MountedDevices) is not read; only the
   remote database of each mounted NTFS volume.
2. UNC symbolic links (`\??\UNC\server\share`) are not followed (EOPNOTSUPP),
   as before.
3. A FILE_FLAG_OPEN_REPARSE_POINT handle is attribute-only: no
   FSCTL_GET_REPARSE_POINT, no read of the link's data stream. Since
   fx-w32files it may carry FILE_WRITE_ATTRIBUTES (SetFileTime on the link
   itself); the current directory entered through a link keeps its logical
   text (review F8, fx-w32files item 5).
4. Win32 SetFileTime on an EFS file or a link needs a handle; the W32 open
   accepts only GENERIC_READ/GENERIC_WRITE/DELETE access, so a
   FILE_WRITE_ATTRIBUTES-only open (how Windows sets the times of an EFS file
   without its key) is not available. Call 98 SET changes those times.
   Resolved by fx-w32files item 1 (2026-12-23): the W32 open maps the
   generic rights and classifies the access as Windows does; an
   attribute-only handle (0, FILE_READ_ATTRIBUTES, SYNCHRONIZE,
   READ_CONTROL) or a FILE_WRITE_ATTRIBUTES handle on an EFS file or a link
   opens the entry itself, and SetFileTime changes its times. Data access to
   an EFS file stays ERROR_NOT_SUPPORTED; a read-only mount refuses
   FILE_WRITE_ATTRIBUTES (5). Rows: `tests/host/win32/kernel32_ntfs.c`
   `w32files_entry_handles`.
5. Files created in an encrypted folder are not encrypted (L10); Windows
   would encrypt them with the user's EFS key.
6. DOS reports a link loop or the 64th link as error 3 (path not found);
   DOS has no ERROR_CANT_RESOLVE_FILENAME.
7. Pre-existing, not changed here: on NTFS, the legacy tables report a
   missing intermediate folder as DOS error 2 instead of 3.

## Host tests

All under ASan/UBSan, one at a time:

- `tests/host/test_ntfs_reparse.py` (new): the legacy tables on a two
  partition MBR disk mounted by storage (junction same volume, other
  letter, Volume{GUID} through the database, a GUID not mounted, absolute and
  relative symbolic links, `..`, a loop, a chain of 64, rename/delete of
  links, a hibernated read-only target); DOS INT 21h (open, find, chdir,
  attributes, rename, delete, rmdir); Win32 and native (CreateFile,
  FindFirstFile tags, GetFileAttributes, FILE_FLAG_OPEN_REPARSE_POINT,
  ERROR_CANT_RESOLVE_FILENAME, protected target, writes through a junction,
  call 98 LINK, ELOOP, L9 and L10); L6 rename of non-resident reparse data.
- `tests/host/desktop/files_model_test.c`: junction copy copies the target
  content; L7.
- `tests/host/desktop/files_properties_test.c`: Properties "Target:".
- Updated: `tests/host/test_ntfs_write_paths.py` (fx-ntfsbeta opaque rows:
  the symbolic link opens, the junction's unmounted target is path not found).
- Updated: `tests/host/security/test_file_enforcement.py` front-end census.
  The eight `vfs.c` entries it names (open_claim, vfs_stat, metadata,
  find_first_scan, remove_path, vfs_mkdir, rename_entry, vfs_chdir) now
  rewrite the path with `reparse_rewrite` and hand it to one function each
  (`*_path`, and `chdir_link` for a followed chdir) that holds the former
  body and its `table_authorize`. The census requires exactly those callees
  and their authorization; a mutant `stat_path` without `table_authorize`
  fails it.
