# fx-scrun: StarCraft installs, then reports its CD missing

Date: 2026-11-23. Directive: `docs/directives/fx-scrun.md`. Host work only (H1 runner, host unit
tests, static checks); QEMU and the trial machine stay with the lead. Windows 98 Win32 personality
(no NTVDM). The owner's disc files are read in place (`legacy/local/starcraft`); no commercial bytes
are copied into tracked files and no key is printed.

## 1. Evidence (upd12p, net log boot-000065-at-1452)

- pid 64 `C:\Programs\Starcraft\Starcraft.exe` (PE stamp 0x351af119) loads `local.dll` and shows
  dialog #107 of `local.dll`, "Errore in un file dati": the game cannot reach a needed file and asks for
  its CD. The disc is mounted as D: (`[optical] ... iso ... descriptor=pvd`, volume space 320,662
  sectors, no Joliet descriptor, label STARCRAFT).
- Before the dialog: eight `file-fail ... api=GetFileInformationByHandle action=7 error=6` records (three
  at `stage=bound`, three after `stage=ready`, two after the `IsTNT` lookup), then the fx-scinst rate
  limit dropped six records.
- After OK (retry), only two failures: `GetFileAttributes error=2 path="C:\Programs\Starcraft\Install.exe"
  dropped=6` and `CreateFile C:\WINDOWS\WIN.INI error=2`. No call on D: failed, but the dialog came back.
- pid 63 is `StarEdit.exe` (not the installer's helper); it shows the same three-and-three error=6 records.

## 2. The "GetFileInformationByHandle" error 6 records (directive item 1)

The records carry no `handle=` field, so the handle was 0. KERNEL32 sends one kernel action, W32_F_STAT
on a handle, for GetFileType, GetFileSize(Ex), GetFileTime, GetFileInformationByHandle, DeviceIoControl,
GetFinalPathNameByHandle and CopyFile; the kernel named all of them "GetFileInformationByHandle". These
calls are the MSVC C runtime's `_ioinit`: for each standard handle it calls `GetStdHandle` and, when the
result is not INVALID_HANDLE_VALUE, `GetFileType`. A GUI process has NULL standard handles, so
`GetFileType(NULL)` answers FILE_TYPE_UNKNOWN with ERROR_INVALID_HANDLE, as on Windows (Microsoft Learn,
GetFileType: "You can distinguish between a 'valid' return of FILE_TYPE_UNKNOWN and its return due to a
calling error (for example, passing an invalid handle to GetFileType) by calling GetLastError",
<https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getfiletype>). The StarCraft
disc's INSTALL.EXE imports `GetStdHandle`/`GetFileType` for the same runtime. The answer was correct;
the record was noise that misnamed the API and filled the rate limit.

Every handle kind was then checked against Windows:

| Handle | Before | Windows | After |
| --- | --- | --- | --- |
| NULL, INVALID_HANDLE_VALUE (GetFileType) | kernel call, 0 + error 6, file-fail record | FILE_TYPE_UNKNOWN, ERROR_INVALID_HANDLE | answered in KERNEL32, no record |
| FAT file | serial, index, sizes, times, attributes, 1 link | same | unchanged |
| CD (ISO 9660) or NTFS file | volume serial **0**, file index **0** | volume serial of the drive, a per-file index (Microsoft CDFS: the directory entry offset, its FileId) | GetVolumeInformation's serial, provider node id + 1 |
| Folder opened without FILE_FLAG_BACKUP_SEMANTICS while another handle holds it | ERROR_SHARING_VIOLATION (32; the installer's `C:\Programs` records) | ERROR_ACCESS_DENIED (5) | 5 |
| Console, event, mapping, thread | error 6 | ERROR_INVALID_HANDLE | unchanged |

The CD volume serial now follows Windows 95/98: per byte lane, the sum of the 512 four-byte groups of the
highest-type volume descriptor (a Joliet SVD over the PVD), lane 3 in the top byte (Wine 10.0
`dlls/mountmgr.sys/device.c` `VOLUME_GetSuperblockSerial` with `VOLUME_FindCdRomDataBestVoldesc`, the
"Windows 95/98" byte order; local copy `build/external/wine-10.0`). GetVolumeInformation,
GetFileInformationByHandle and INT 21h 71A6h now report the same serial for a read-only provider
(`fs_ro_volume_serial`); 71A6h had XOR-folded the 64-bit identity, which also differed from Win32 for NTFS.

## 3. Why StarCraft says the CD is missing (directive item 2)

The game binaries are not on this workstation (see 5), so the CD check was read from the Storm code
that the same disc's INSTALL.EXE links statically (June 1998, the same library generation as the game's
`storm.dll`). Its `SFileOpenArchive` (VA 0x419a00):

1. `GetFileAttributesA(path)` (the `FILE_ATTRIBUTE_DIRECTORY` test; the trial's
   `GetFileAttributes C:\Programs\Starcraft\Install.exe error=2` is this call for the game folder);
2. `cd = CdCheck(path)` (0x419e52);
3. when the caller asks for a CD archive (`flags != 0`) and `cd` is 0, it fails **without any failing
   file call** (0x419ac2);
4. `CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0)`, `GetFileSize`, then every
   512 bytes `SetFilePointer` + `ReadFile(32)` until `'MPQ\x1a'`, header size >= 32 and archive size ==
   file size - offset (0x419b68).

`CdCheck` takes the path's root, then `GetDriveTypeA(root)`, `GetVolumeInformationA(root, 0, 0, 0, 0,
&flags, fs, 260)`, `GetDiskFreeSpaceA(root, &spc, &bps, &free, &total)`, and computes
`v = (flags & 4) ^ free ^ bps ^ *(DWORD *)fs ^ type`; the root is a CD when `(WORD)(v ^ v >> 16)` is
0x1f00 or 0x805. On Windows (`"CDFS"`, 2048 bytes per sector, 0 free clusters, DRIVE_CDROM, no
FILE_UNICODE_ON_DISK) the value is 0x1f00. CiukiOS's KERNEL32 answered every volume
`FILE_CASE_PRESERVED_NAMES | FILE_UNICODE_ON_DISK` (`| FILE_READ_ONLY_VOLUME` on a CD), so the value was
**0x1f04**: Storm decided D:\INSTALL.EXE was not on a CD and StarCraft showed its CD dialog. This matches
the trial log exactly: the retry made no failing call on D:.

What Windows answers for a CD's file system flags:
- Wine 10.0 `dlls/ntdll/unix/file.c` (FileFsAttributeInformation): an ISO 9660 volume is
  `FILE_READ_ONLY_VOLUME`, maximum component 221, name "CDFS".
- Microsoft's CDFS (Windows-driver-samples `filesys/cdfs/volinfo.c` `CdQueryFsAttributeInfo`,
  <https://github.com/microsoft/Windows-driver-samples/blob/main/filesys/cdfs/volinfo.c>):
  `FILE_CASE_SENSITIVE_SEARCH | FILE_READ_ONLY_VOLUME | FILE_SUPPORTS_OPEN_BY_FILE_ID`, and
  `FILE_UNICODE_ON_DISK` only for a Joliet volume.
- Blizzard's own expected value (0x1f00) needs bit 4 clear on the Windows 95/98 machines it was made for.

Fix: KERNEL32 `GetVolumeInformationA` answers `FILE_READ_ONLY_VOLUME` (0x80000) for a CD, as Wine; FAT
and NTFS keep 6. The same class in DOS: INT 21h 71A0h (both the dos_file and the V86 IFS paths) answered
4006h on CDFS. Its BX uses the same bit values as the Win32 flags (FS_CASE_IS_PRESERVED 2,
FS_UNICODE_STORED_ON_DISK 4; RBIL #01783), so CDFS now answers 4002h, keeping the DOS and Win32 answers
for one disc consistent. Windows 98's own 71A0h value for CDFS was not found in a primary source
(decision 3 of the report).

The other CD-check inputs were already right on the production kernel: `GetDriveType` 5, "CDFS",
`GetDiskFreeSpace` 2048 bytes per sector and 0 free clusters (files.c W32_F_DISK, the device's sector size).
The H1 model gave D: 512-byte sectors and was corrected (`test_is5boot.cd_services`).

## 4. Reproduction (H1 and the production ISO 9660 path)

- `tests/win32/fixtures/installers/cdprobe.c` (self-authored) makes the CD scan (GetLogicalDriveStrings,
  GetDriveType == DRIVE_CDROM, then `SFileOpenArchive(root + name, priority, FS_CD, ...)`, as Blizzard's
  Diablo does: devilution `Source/init.cpp` `init_read_test_file`,
  <https://github.com/diasurgical/devilution/blob/master/Source/init.cpp>), Storm's
  `SFileOpenArchive` sequence above, decrypts the hash and block tables with the MoPaQ 1.0 keys, reads
  a file, and queries the handle. On H1 with the production DLLs and a synthetic D: (a stub INSTALL.EXE
  with an encrypted-table archive at 256 KiB, label STARCRAFT):

  | KERNEL32 | cd_flags | fold | archive |
  | --- | --- | --- | --- |
  | before (fx-scinst core DLLs) | 00080006 | **1f04** | `not_cd` (the trial's failure) |
  | after | 00080000 | **1f00** | opened, tables valid, PROBE.TXT read |

- The same probe on the owner's INSTALL.EXE copy: CD check 0x1f00, archive header at 260,096 (the
  disc's), tables do not decrypt (5).
- `tests/host/fs/is5hl_paths.c` runs Storm's read pattern on the production kernel's ISO 9660 driver
  (synthetic Joliet disc): header search to 256 KiB, the tables in the file's last partial sector, the
  archived file, and GetFileInformationByHandle with the Windows 9x serial, a distinct file index and
  FILE_ATTRIBUTE_READONLY.

## 5. Limits found

- **The private INSTALL.EXE copy is damaged.** From byte 359,497,728 to the end (266 MB), one 2048-byte
  sector repeats; the 25 Smacker videos before it are intact (walked file by file), the MPQ hash/block
  tables at the end are not. This is also why fx-scinst's H1 run of install.exe exited 1 "after its
  CD checks" (fx-scinst section 7): the archive tables could not be read. The trial machine reads the
  physical disc and installed the game, so the disc itself was readable there.
- The game's own files (StarCraft.exe, storm.dll, local.dll, StarDat.mpq...) are only on the trial
  machine; their code lies in the damaged part of the copy. StarCraft's main menu, DirectDraw 640x480x8
  and the Smacker intro were therefore not run on H1.

## 6. File-fail records (directive item 3)

`[win32] file-fail` (src/kernel/proc/win32/files.c) no longer drops records: every distinct failure is
published; a failure identical to one of the thread's last eight distinct ones (API, action, error, path
or handle) within 2 s of its record is folded into a count, carried by the next record of the same
failure as `repeated=N` or, when the count is still open at the slot's reuse, the window's end or the
thread's death, by `[win32] file-fail-repeat ... id=<id> repeated=N` (`id=` matches the record). A call on
a handle names its file (`path="D:\INSTALL.EXE" handle=..`); the handle queries name their API
(W32_STAT_*: GetFileType, GetFileSize, GetFileTime, GetFileInformationByHandle, DeviceIoControl,
GetFinalPathNameByHandle, CopyFile, NtQueryInformationFile); CreateFile records add `flags=` and
`share=`. Failures decided before the kernel (KERNEL32 path validation) and Storm's silent CD rejection
still produce no record.

## 7. Evidence

`build/codex/fx-scrun-report.md` (verification table with commands and exit codes; logs
`build/codex/t-*.log`).
