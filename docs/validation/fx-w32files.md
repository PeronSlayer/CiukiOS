# fx-w32files: Win32 file API conformance (access mask, negative seek, console and `\\?\` names, logical current directory)

Directive `docs/directives/fx-w32files.md` (2026-12-23, lead). Base
a4446a3dd. Host evidence only; written 2026-12-23 11:09.

## Sources

- **S1** Microsoft Learn, CreateFileW
  <https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilew>:
  access 0 lets the application "query certain metadata such as file,
  directory, or device attributes without accessing that file or device";
  TRUNCATE_EXISTING "must open the file with the GENERIC_WRITE bit set"; the
  Consoles table (CON with GENERIC_READ is input, with GENERIC_WRITE output,
  with both ERROR_FILE_NOT_FOUND).
- **S2** Microsoft Learn, File Security and Access Rights
  <https://learn.microsoft.com/en-us/windows/win32/fileio/file-security-and-access-rights>,
  File Access Rights Constants
  <https://learn.microsoft.com/en-us/windows/win32/fileio/file-access-rights-constants>
  (FILE_APPEND_DATA without FILE_WRITE_DATA "will not overwrite existing
  data"), Generic Access Rights
  <https://learn.microsoft.com/en-us/windows/win32/secauthz/generic-access-rights>
  (FILE_GENERIC_READ 0x120089, FILE_GENERIC_WRITE 0x120116,
  FILE_GENERIC_EXECUTE 0x1200A0, FILE_ALL_ACCESS 0x1F01FF).
- **S3** Microsoft Learn, SetFilePointer
  <https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-setfilepointer>
  and SetFilePointerEx: a move before the start fails with
  ERROR_NEGATIVE_SEEK and the pointer is not moved.
- **S4** Microsoft Learn, Console Handles
  <https://learn.microsoft.com/en-us/windows/console/console-handles>:
  CONIN$ is the input buffer, CONOUT$ the active screen buffer.
- **S5** Microsoft Learn, Naming Files, Paths, and Namespaces
  <https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file>:
  `\\?\` tells the API "to disable all string parsing and to send the string
  that follows it straight to the file system"; `\\?\UNC\server\share`.
- **S6** Microsoft Learn, SetEndOfFile
  <https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-setendoffile>
  (a handle "created with the GENERIC_WRITE access right") and SetFileTime
  <https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-setfiletime>
  (a handle "created using the CreateFile function with the
  FILE_WRITE_ATTRIBUTES access right").
- **S7** Wine 10.0 (`build/external/wine-10.0`):
  `dlls/kernelbase/file.c` CreateFileW (line 862: `access | SYNCHRONIZE |
  FILE_READ_ATTRIBUTES`; FILE_FLAG_DELETE_ON_CLOSE adds DELETE) and
  SetFilePointerEx (3797-3801: `pos < 0` is ERROR_NEGATIVE_SEEK);
  `server/token.c` check_object_access (1099: MAXIMUM_ALLOWED without a
  security descriptor is `mapping.all`); `server/handle.c` duplicate_handle
  (565, the requested access goes through `map_access` before the subset
  check); `server/fd.c` check_sharing (1579: read FILE_READ_DATA|
  FILE_EXECUTE, write FILE_WRITE_DATA|FILE_APPEND_DATA, delete DELETE);
  `dlls/ntdll/unix/file.c` NtWriteFile (5776-5815, `append_write`) and
  lookup_unix_name (3424-3456: a doubled backslash, `.`/`..`, characters
  below 32 and `*?<>|"/` are STATUS_OBJECT_NAME_INVALID);
  `dlls/ntdll/unix/sync.c` NtCreateSection (2177) and `server/mapping.c`
  get_file_obj (FILE_READ_DATA, plus FILE_WRITE_DATA for PAGE_READWRITE);
  `server/console.c` console_device_open_file (1370-1386: the access goes
  through the generic mapping, FILE_WRITE_DATA selects output, output with
  FILE_READ_DATA is STATUS_INVALID_PARAMETER) and the CurrentIn/CurrentOut
  names (1279-1297); `dlls/ntdll/path.c` RtlIsDosDeviceName_U (66),
  RtlDosPathNameToNtPathName_U_WithStatus (178: an exact `\\?\` prefix
  becomes `\??\` with the rest copied verbatim), get_full_path_helper (517)
  and RtlSetCurrentDirectory_U (914: the current directory is the DOS path
  text it was given); `dlls/kernel32/tests/console.c` (cf_table: creation 0
  is ERROR_INVALID_PARAMETER, CREATE_NEW/CREATE_ALWAYS/OPEN_ALWAYS open the
  console); `dlls/advapi32/tests/security.c` test_file_security
  (ACCESS_SYSTEM_SECURITY "will fail with ERROR_PRIVILEGE_NOT_HELD"; a
  folder opens with GENERIC_WRITE and FILE_FLAG_BACKUP_SEMANTICS).
- **S8** Microsoft Windows-driver-samples
  <https://github.com/microsoft/Windows-driver-samples>:
  `filesys/fastfat/acchksup.c` FatCheckFileAccess (a read-only dirent allows
  DELETE, READ_CONTROL, WRITE_OWNER, WRITE_DAC, SYNCHRONIZE,
  ACCESS_SYSTEM_SECURITY, FILE_READ_DATA, FILE_READ_EA, FILE_WRITE_EA,
  FILE_READ_ATTRIBUTES, FILE_WRITE_ATTRIBUTES, FILE_EXECUTE; not
  FILE_WRITE_DATA, FILE_APPEND_DATA or MAXIMUM_ALLOWED), `filesys/fastfat/create.c`
  (a write-protected volume refuses create and delete-on-close with
  STATUS_MEDIA_WRITE_PROTECTED), `filesys/cdfs/cdprocs.h` CdIllegalFcbAccess
  (a CD refuses FILE_WRITE_ATTRIBUTES, FILE_WRITE_DATA, FILE_WRITE_EA,
  FILE_ADD_FILE, FILE_ADD_SUBDIRECTORY, FILE_APPEND_DATA, FILE_DELETE_CHILD,
  DELETE and WRITE_DAC).

## Behaviour

1. **Access mask** (S1, S2, S7, S8). `w32_file_map_access`
   (`ciuki/w32_objects.h`) maps the generic rights; FILE_FLAG_DELETE_ON_CLOSE
   adds DELETE; MAXIMUM_ALLOWED is FILE_ALL_ACCESS. A bit outside the file
   rights is 87, ACCESS_SYSTEM_SECURITY 1314, TRUNCATE_EXISTING without
   FILE_WRITE_DATA 87. The description is O_RDWR/O_WRONLY only for
   FILE_WRITE_DATA or FILE_APPEND_DATA (APPEND alone writes at the end), and
   the attribute and security writes (FILE_WRITE_ATTRIBUTES, FILE_WRITE_EA,
   WRITE_DAC, WRITE_OWNER) open with the kernel-internal `PX_O_META`: the
   policy's META right and a writable volume, no data write. The handle keeps
   the mapped rights: ReadFile needs FILE_READ_DATA, WriteFile
   FILE_WRITE_DATA or FILE_APPEND_DATA, SetEndOfFile FILE_WRITE_DATA,
   SetFileTime FILE_WRITE_ATTRIBUTES, LockFile a data right, a file section
   FILE_READ_DATA (plus FILE_WRITE_DATA for PAGE_READWRITE); DuplicateHandle
   maps the requested rights before its subset check, and the wrap of a
   native descriptor stores mapped rights too. KERNEL32 asks SYNCHRONIZE and
   FILE_READ_ATTRIBUTES with every CreateFile, as Wine does, so a file
   handle can be waited on (before, every bit but GENERIC_READ,
   GENERIC_WRITE and DELETE was 87, and a wait on a file handle was 5). The sharing classes
   are Wine's. An attribute-only handle on an EFS file this system has no
   key for, or a FILE_FLAG_OPEN_REPARSE_POINT handle on a link, opens the
   entry (`PX_O_ENTRY`); data access to an EFS file stays
   ERROR_NOT_SUPPORTED. User space cannot pass `PX_O_ENTRY` or `PX_O_META`
   (`file_open_flags` refuses unknown bits); the network relay masks both.
   Write classes stay refused: a read-only file 5, a CD 5, a read-only NTFS
   mount 5, a write-protected FAT volume 19.
2. **Negative seek** (S3, S7): SetFilePointer/SetFilePointerEx to a
   position below zero on a disk or network file is 131, the pointer
   unchanged; a bad method stays 87.
3. **Console names** (S1, S4, S7): CON, CONIN$, CONOUT$ in any case, with
   `\\.\` or `\\?\`, open the console. CON decides by the mapped rights
   (FILE_WRITE_DATA output, FILE_READ_DATA input, both 2, neither input);
   creation 0 is 87. CONOUT$ returns the process's output handle: KERNEL32
   keeps no active screen buffer (the console server `apps/w32srv` tracks
   it).
4. **`\\?\` names** (S5, S7): after an exact `\\?\` prefix a drive path goes
   to the file system without trimming or `.`/`..` processing; an empty
   component, `.`, `..`, a character below 32 or one of `*?<>|"/` is 123;
   `\\?\UNC\server\share\...` is the UNC path; GetFullPathName keeps the
   prefix; KERNEL32 accepts four more characters for the prefix. `\\.\`
   device names are unchanged.
5. **Logical current directory** (S7 RtlSetCurrentDirectory_U): a
   SetCurrentDirectory whose walk crossed a junction or symbolic link
   records its text (`w32_process.cwd_text`, per logical drive);
   GetCurrentDirectory, relative names and `..` resolve against that text
   while the process's directory is still that node.

## Decisions for the lead

- DELETE on an NTFS node and DELETE without delete-on-close on a read-only
  file stay 5 (before: the same); so GENERIC_ALL and MAXIMUM_ALLOWED opens of
  NTFS files fail with 5. On Windows NTFS a MAXIMUM_ALLOWED open succeeds
  with the rights the security descriptor grants (Wine without a security
  descriptor: all of them, S7 token.c).
- A write-protected FAT volume refuses a write class at open with 19
  (before: the same); fastfat refuses only create and delete-on-close at
  open and the write itself later.
- LockFile without a data right is 87 (before: the same); Wine has no access
  check there.
- SET_COMPRESSION on a folder still needs only FILE_READ_DATA; Windows needs
  read and write data.
- CON opened with FILE_APPEND_DATA alone is now input (the mapped rights
  have no FILE_WRITE_DATA), as Wine decides.
- A `\\?\` name is still limited by the kernel's 259-character VFS path
  (FS_PATH_CHARS): a longer name is 206.
- GetFullPathName of a `\\?\` name with `.` or `..` is 123 (Wine collapses
  them in GetFullPathName and refuses them only at open).

## Remaining gaps

- The per-handle rights of a duplicated handle with fewer rights are not
  enforced by the file relay (the object keeps the opener's rights).
- FlushFileBuffers does not check the handle's rights.
- A network open with `PX_O_META` grants META locally; the server enforces
  it.
- The other W entry points keep 262-byte buffers (no `\\?\` room).
- `\\.\C:\x` and `//?/C:/x` stay path not found (Wine treats them as file
  names); `\\?\C:` (the volume), `\\?\Volume{GUID}` and GLOBALROOT are 2.
- The logical current directory is not inherited by child processes, and
  the loader's relative image search uses the physical drive.

## Host tests

- `tests/host/win32/kernel32_files.c` (`test_kernel32.py`
  test_drive_service_on_real_vfs): `w32files_access_mask`,
  `w32files_negative_seek`, `w32files_verbatim_names`, the CD and
  write-protected FAT rows.
- `tests/host/win32/kernel32_ntfs.c` (`test_ntfs_reparse.py`
  test_win32_and_native_follow_links): `w32files_entry_handles` (EFS and
  link attribute-only and FILE_WRITE_ATTRIBUTES handles, read-only mount,
  no user `PX_O_ENTRY`/`PX_O_META`), `w32files_logical_cwd`.
- `tests/host/win32/kernel32_file_wrappers.c` (test_file_wrapper_transport):
  console names, the access KERNEL32 sends, `\\?\` lengths.
- `tests/host/win32/kernel_core_test.c` (`test_kernel_core.py`
  test_production_mechanisms): `test_w32files_handle_rights`
  (DuplicateHandle and fd-wrap mapping, section rights).

Revert rows (each fix undone in place, the covering test run, the file
restored): all fourteen fail; the lane report
`build/codex/w32files-report.md` lists them.
