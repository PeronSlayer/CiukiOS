# fx-cfgloss: Half-Life config.cfg empty after every restart

Date: 2026-12-18. Round 1 on `wt/cfgloss` (base `8c6aa96bc`); round 2 on `wt/cfgloss2`
(base `af6ade557`, review `build/codex/evidence/cfgloss-review-r1.md`).

## Record

On the T23, `C:\SIERRA\Half-Life\valve\config.cfg` was 0 bytes, and Half-Life had no key
bindings. The netlogs of boots 122 to 187 give the sequence.

- **Boots 122 to 156.** Every Half-Life start is `hl.exe pe=36580dc5` (the WON 1.0 executable).
  No record names `nul:`.
- **Boot 159, before the patch.** pid 36 is the same old `hl.exe`; there is still no `nul:`.
- **Boot 159, the patch.** pid 59 is `hl1110it.exe` (the Italian Half-Life 1.1.1.0 patch,
  a WISE installer).
  - For `valve\config.cfg` it logs GetFileAttributes, SetFileAttributes and DeleteFile,
    all with error 2: the file did not exist, so the patch installed it. Successful opens
    are not logged.
  - It does the same for `dmc\` and `tfc\config.cfg`, then exits normally.
- **Boot 159, the new executable.** pid 61 is the patched `hl.exe pe=3cfeb1f6:03c27000`,
  built 6 Jun 2002. In the Video Options dialog, its Done ("&Fatto") produced:
  - `kb_keys.lst` read, then `config.cfg` read: 1779 bytes, the patch's file
    (`start_ms=2601081`);
  - `CreateFile "C:\SIERRA\Half-Life\nul:"`, `access=40000000 disposition=2` (GENERIC_WRITE,
    CREATE_ALWAYS), error 87: one full record and `file-fail-repeat ... repeated=114`,
    115 refusals in all;
  - a 6 KiB storage barrier;
  - `config.cfg` read: 0 bytes (`start_ms=2601110`).
- **Boot 159, the crash.** About 22 s later, pid 61 ends with
  `crash ... code=c0000005 module=GameUI.dll+0000aaab`; see below.
- **Boots 162 and 187.** The same refusals recur (boot 162: 1 + 63 for Half-Life, 1 + 129 for
  Deathmatch Classic; boot 187: 1 + 85 and 1 + 63). Boot 162's 2624-byte read was
  `dmc\config.cfg`. Every shutdown logged `[storage] completion drive=C kind=durable result=0`.

## Cause

### How Half-Life 1.1.1.0 writes config.cfg

The patched executable and its software engine have the same config writer. The engine of
the hardware renderer, `hw.dll`, is encrypted in the WON release and cannot be disassembled.
Addresses are image addresses.

- **`hl.exe` 0x458510** (and `sw.dll` `Host_WriteConfiguration`, 0xd36700):
  - `FS_Open(path, "w")`: the CRT truncates the file;
  - `FS_FPrintf(f, "unbindall\n")`;
  - one `bind "%s" "%s"\n` per bound key;
  - the archived cvars, `%s "%s"\n`;
  - `FS_Close`.
  - In `sw.dll`, `Key_CountBindings() <= 1` skips the whole write ("skipping config.cfg
    output, no keys bound"; ReHLDS `Host_WriteConfiguration` has the same test).
- **`FS_FPrintf`** (`hl.exe` 0x464910 to 0x464940, `sw.dll` 0xd775c0 to 0xd775f0) measures
  every line before writing it:
  - `fopen("nul:", "w")` and `vfprintf` into it give the length;
  - when that `fopen` fails, it returns -1 **without writing the line**;
  - otherwise it closes `nul:` and writes the line to the real file.

The old `hl.exe` (36580dc5) has no such measuring step: boots 122 to 156 never opened `nul:`.

### Why the file was emptied, and stayed empty

1. **CreateFile refused the DOS device name.** On Windows a reserved device name in any
   folder, with or without an extension or a trailing colon, is the device. CiukiOS mapped
   only a bare `COM1`–`COM8`. `nul:` reached the `/dev/null` node with O_CREAT|O_TRUNC, and
   `device_open` refused those flags with -EINVAL (error 87).
2. So FS_Open truncated `config.cfg`, all 115 lines were dropped (115 refusals), and FS_Close
   left the file at 0 bytes. That is the second read, 29 ms after the first.
3. Once the file is empty, nothing restores it.
   - On the next start the file binds no key.
   - Every later write either skips the file (no keys bound) or truncates it and loses
     every line again to the same refusal (boots 162 and 187).
   - The round 1 report and directive said that Half-Life rewrites config.cfg when it
     quits. That is only true when keys are bound and `nul:` opens. The round 1 paragraph
     claiming the file was rewritten at each exit was wrong and has been removed.
4. **The crash is a separate defect**, already fixed on main (see below). It came about 22 s
   after FS_Close, so it did not cause the loss. Without the `nul:` failure the file would
   have held its 115 lines before the crash.

### The crash of pid 61 (c0000005 at GameUI.dll+0xaaab)

- **What the game was doing.** The user had started a game. The engine was restarting its
  video and input: DINPUT, WSOCK32, opengl32 and rsaenh were loaded, `Steam.dll` was
  absent, and `GameUI.dll` was reloaded.
- **The load failure.** Just before the crash the log has
  `load pid=61 check=relocation-base-collision error=193` and
  `demand ... dll=vgui2.dll ok=0`. `vgui2.dll` had just been installed by the patch. It has
  a 3.3 MB SizeOfImage and has relocations. The loader refused it.
- **The fault.** `GameUI.dll` (6 Jun 2002, preferred base 0x10000000, loaded at 0x05930000)
  gets its interfaces at 0x1000a950. It asks for "VGUI_ivgui002" and the other VGUI
  interfaces from its own factory (edi = 0x05934df0, its CreateInterface) and from the
  vgui2 factory (esi = 0). It stores the result at 0x10084934 and calls through it.
  - At 0x1000aaab, `mov eax,[ecx]` runs with ecx = [0x10084934] = NULL.
  - The register dump agrees: ecx = 0, edi = 05934df0, esi = 0.
  - That is a NULL interface pointer from the vgui2.dll that failed to load. It is not a
    NULL `FILE*` from `nul:`: FS_FPrintf checks its fopen result.
- **Already fixed.** fx-commitwait (`7757eb9f0`, `d19a28f89`, 9 Dec) traced the same crash
  to a commit admission refusal that was misreported as `relocation-base-collision`;
  `docs/validation/fx-commitwait.md` records it. Boots 160 to 187 load `vgui2.dll` (`ok=1`)
  and have no crash.

### The 14:13 date (review r1 finding 12)

The `dir` showing `09/12/2026 14:13` is consistent with a correct local-time stamp shown in
UTC.

- **The clock was right.** Boot 159's RTC sample `raw=26-12-09,14:30:26` is local time.
  `file_clock_start` subtracts the zone offset (`file_clock_rtc_offset_at`). SNTP then
  measured `offset_ms=-14`, so the system clock agreed with UTC.
- **The stamp was local time.** The emptying at uptime ~2601 s happened at about 15:13
  local, 14:13 UTC. FAT entries are stamped in local time (`clock.c clock_fat_now`), as the
  FAT specification and Windows 98 require.
- **The display was UTC.** Terminal's `dir` (`apps/terminal/dir.inc`) prints with
  `localtime_r` in the session's zone. `spawn.c credential_environment` gives a remote
  (SSH) session whose profile has no committed zone `TZ=UTC0`, so `dir` printed 14:13.
- Whether SSH sessions should follow the system zone, as every Windows session does, is a
  separate question and is outside this lane.

## Decision and change

### Round 1

- **Device names in CreateFile.** In `src/kernel/proc/win32/files.c`, NUL, AUX, PRN,
  COM1–9 and LPT1–9 in any folder open `/dev/null`, `/dev/comN` and `/dev/lptN`.
  - NUL and LPT ignore create and truncate.
  - COM keeps its exclusive-open rule.
  - A missing port is ERROR_FILE_NOT_FOUND.
- **Truncating open.** In `src/kernel/proc/posixpath.c`, `open_inner` rewrites an
  existing file opened with `O_TRUNC` (`fat_recreate`): new last-write date and time,
  archive bit set, attributes kept. `ftruncate` and SetEndOfFile keep the same-size
  shortcut.

### Round 2 (review r1)

| Area | Behaviour now | Source |
| --- | --- | --- |
| Classifier | One classifier for the kernel and KERNEL32, in `ciuki/dosdevice.h`. The last component is cut at its first `.` or `:` and loses trailing spaces. It accepts AUX, CON, NUL, PRN, COM1–9, LPT1–9, CONIN$ and CONOUT$. A UNC name (`\\server`, `//server`) is never a device. `\\.\NAME` and `//./NAME` name the device itself. `\\?\` stays unsupported. | Wine 10.0 `RtlIsDosDeviceName_U`, `RtlDetermineDosPathNameType_U`; Microsoft *Naming Files* |
| Forward-slash UNC (#1) | "Device name" comes from the classifier, never from the shape of the full path. `//server/laser` prints again, and new files under `//server/share` are created. | review r1 |
| Folder | The folder before a device name must exist; otherwise every call answers ERROR_PATH_NOT_FOUND (3). This also gives the DOS `IF EXIST dir\NUL` idiom. | Wine `RtlDosPathNameToNtPathName_U` (`is_valid_directory`) |
| CreateFile on NUL | Every disposition opens the device. Last error is 0, never 183 (#11). DELETE_ON_CLOSE gives 87. There is no share-mode check: each open is independent (#5). | ReactOS `null.sys` (create Information 0); Wine `server/fd.c` `open_fd` (special file: no inode sharing, "we can't unlink special files") |
| NUL handle (#4) | SetFilePointer(Ex) works, with the position kept per handle and FILE_END equal to 0; before the start it is ERROR_NEGATIVE_SEEK. SetEndOfFile, FlushFileBuffers and SetFileTime fail with ERROR_INVALID_FUNCTION, as on Windows XP (review r2 finding 1). GetFileType is FILE_TYPE_CHAR and GetFileSize is 0. Native `lseek` on `/dev/null` is unchanged; positioned reads and writes on it succeed, as on Linux. | ReactOS `null.sys` (FileStandardInformation 0); Wine `SetFilePointerEx`; Microsoft *GetFileType* |
| GetFileAttributes(Ex) | FILE_ATTRIBUTE_ARCHIVE for any device name. | Wine `GetFileAttributesW` ("NtQueryAttributesFile fails on devices, but GetFileAttributesW succeeds") |
| FindFirstFile | One entry, the name as written, ARCHIVE, size 0; FindNextFile then gives 18. | Wine `FindFirstFileExW` |
| DeleteFile | 87 for a present device, 2 for a missing port. | Wine `DeleteFileW` (DELETE_ON_CLOSE on a device) |
| CreateDirectory / RemoveDirectory / SetCurrentDirectory | 183 / 267 / 267. | FILE_CREATE collision; ERROR_DIRECTORY |
| SetFileAttributes / SetFileTime by name | 5. | Wine `fd_set_file_info` (fchmod of the device fails) |
| MoveFile | A device source gives 5. A file onto a device gives 17 (ERROR_NOT_SAME_DEVICE); KERNEL32 no longer answers 183 first. | Wine `MoveFileWithProgressW` |
| GetFullPathName | `\\.\` plus the name as written, with no file part. GetShort/LongPathName return the path as written. | Wine `RtlGetFullPathName_U`, `GetLongPathNameW` |
| CON, CONIN$, CONOUT$ | A console process gets its console: CON with GENERIC_READ is the input, with GENERIC_WRITE the output, with both 2. Each open is counted, so closing it keeps the standard handles. A process without a console gets 6 and no file. | Microsoft *CreateFile*, "Consoles"; Wine `server/console.c` (no console: STATUS_INVALID_HANDLE) |
| PRN, LPTn (#9) | PRN, `LPT1:`, `lpt1.txt`, `C:\x\LPT2` and `\\.\LPT1` all go to the port's capture by its plain name. A port that is not captured is the kernel's port: 2 if this machine has none. | review r1 |
| Drive letters (#8) | A device is on no volume, so the CD-ROM, write-protect and protected-path checks never read NUL as N: or LPT1 as L:. | review r1 |
| CopyFile to a device | Copies the data only: no times, no attributes, no delete on failure. | Wine `copy_file` |
| New files (#3) | An open no longer truncates and stamps a file it has just created. New FAT files carry the archive bit from their creation; CreateFile ORs read-only, hidden and system into it. | Microsoft fastfat `FatCommonCreate` ("Force setting the archive bit ... to follow OS/2, & DOS semantics"); ReactOS `VfatCreateFile`; Linux `vfat_build_slots` (ATTR_ARCH) |

Windows itself does not register IRP_MJ_FLUSH_BUFFERS or IRP_MJ_SET_INFORMATION for the null
device, and Wine's `fsync` of `/dev/null` fails. FlushFileBuffers, SetEndOfFile and SetFileTime
on a NUL handle therefore fail with ERROR_INVALID_FUNCTION, as on Windows XP. The C runtime's
`w+`/`a+` opens and CopyFile to NUL need only FILE_TYPE_CHAR and a working SetFilePointer
(review r2: `fflush`/`fclose` never call FlushFileBuffers, and CopyFile skips times and flush
for a character device), so they still work.

## Sources

- Microsoft Learn:
  - *Naming Files, Paths, and Namespaces*: <https://learn.microsoft.com/windows/win32/fileio/naming-a-file>
  - *CreateFileA* (dispositions, error 183, "Consoles"): <https://learn.microsoft.com/windows/win32/api/fileapi/nf-fileapi-createfilea>
  - *GetFileType*: <https://learn.microsoft.com/windows/win32/api/fileapi/nf-fileapi-getfiletype>
- Wine 10.0:
  - `dlls/ntdll/path.c`: `RtlIsDosDeviceName_U`, `RtlDetermineDosPathNameType_U`,
    `RtlDosPathNameToNtPathName_U`, `RtlGetFullPathName_U`.
  - `dlls/kernelbase/file.c`: `CreateFileW`, `GetFileAttributesW`, `FindFirstFileExW`,
    `DeleteFileW`, `MoveFileWithProgressW`, `copy_file`.
  - `server/fd.c` `open_fd`, `server/console.c`, and `server/directory.c` (the
    `\??\NUL` link to `\Device\Null`).
  - <https://gitlab.winehq.org/wine/wine/-/tree/wine-10.0>
- ReactOS `drivers/base/null/null.c` (the null driver) and
  `drivers/filesystems/vfatfs/create.c`: <https://github.com/reactos/reactos>.
- Microsoft fastfat, `filesys/fastfat/create.c` (`FatCommonCreate`,
  `FatSupersedeOrOverwriteFile`): <https://github.com/microsoft/Windows-driver-samples/blob/main/filesys/fastfat/create.c>.
- Linux `fs/fat/namei_vfat.c`, `vfat_build_slots`: <https://github.com/torvalds/linux/blob/master/fs/fat/namei_vfat.c>.
- POSIX.1-2017 `open()` (O_TRUNC): <https://pubs.opengroup.org/onlinepubs/9699919799/functions/open.html>.
- Microsoft FAT32 File System Specification 1.03: `DIR_WrtTime`, `DIR_WrtDate`,
  `ATTR_ARCHIVE`, local time.
- Windows 98 Resource Kit: chapter 10, "Troubleshooting Disks and File Systems"; chapter
  26, "Optimizing File System Performance" (write-behind caching, `DriveWriteBehind`).
- ReHLDS `Host_WriteConfiguration` (no write without key bindings):
  <https://github.com/dreamstalker/rehlds/blob/master/rehlds/engine/host.cpp>.
- Half-Life 1.1.1.0 binaries from the owner's patch, disassembled locally and not
  redistributed: `hl.exe` 0x458510 and 0x464910, `sw.dll` 0xd36700 and 0xd775c0,
  `GameUI.dll` 0x1000a950.

## Evidence

- **Host reproduction.** `tests/host/fs/cfgloss.py` (`bash scripts/test/host_fs_tests.sh
  --cfgloss`) runs production files.c, posixpath.c, fdtable, VFS, FAT and cache on a FAT32
  image. Each boot ends with `fat_commit` and detach, then remount and `fsck.fat -n`.
  - `hl-write` runs Half-Life's writer: CREATE_ALWAYS `config.cfg`, then 115 lines, each
    measured through its own `nul:` handle (GetFileType FILE_TYPE_CHAR) and skipped when
    that open fails. It closes the file, keeps a `nul:` handle and a read handle open,
    and ends with the process teardown releasing them.
  - `hl-read` is the next start. With the fix, `config.cfg` holds the 2760 bytes. On the
    parent (`cfgloss.py --parent`, run from an export of `8c6aa96bc` with the round 2 test
    files): `CFGLOSS hl FS_FPrintf fopen(nul:) error=87`, `refused=115`, then
    `CFGLOSS hl config.cfg next start (parent: empty) read=0`.
  - `boot1` checks the device-name table above. These include:
    - the CD-ROM on N: and L:, and the write-protected FAT volume on N:;
    - a new file made with CREATE_ALWAYS, which costs the cache what CREATE_NEW costs
      and carries the archive bit.
- **Network.** In `tests/host/net/network_integration_test.c` mode `printer`:
  - `//server/laser` prints;
  - CREATE_ALWAYS, CREATE_NEW and OPEN_ALWAYS create `//server/share/freshfileN.txt`.
  - On round 1 (`af6ade557`) the `//server/laser` open fails.
- **KERNEL32.** `tests/host/win32/kernel32_file_wrappers.c` `device_facade` covers the
  capture names, GetFileType, CopyFile, MoveFile and GetFullPathName on devices, and the
  console names.
- **QEMU candidate (lead).** `python3 scripts/test/run.py fx-cfgloss`
  (`tests/suites/fx-cfgloss.json`, fixture `tests/suites/fixtures/cfgloss/cfgloss.c`).
  - W writes `config.cfg` with Half-Life's per-line `nul:` measure. It ends with
    `TerminateProcess(GetCurrentProcess(), 0xc0000005)` while a `nul:` handle and
    `config.cfg` are open; the record is `exit ... code=c0000005 reason=killed`.
  - Then Start > Shut Down > Restart; V reads the 2760 bytes back and rewrites the file.
  - Then `SHUTDOWN /R /T 0`; F reads the file back.
  - Last, an overlay check of the final bytes.
- **SSH restart.** The SSH `ciuki-reboot` restart has no runner driver. It reaches the same
  storage flush (`power_sequence`, then `flush_storage` and `shutdown_volumes`); only the
  desktop's end differs (`power_end` sends SIGTERM). The fixture repeats its W, V, F cycle
  on one disk, so a manual run is:
  1. `python3 scripts/test/run.py fx-cfgloss --keep`.
  2. `qemu-img convert -O raw <run>/run.qcow2 build/test-runs/cfgloss-ssh/trial.img`.
  3. `python3 scripts/ciuki_ssh_setup.py --image build/test-runs/cfgloss-ssh/trial.img --key <lead key>.pub`.
  4. Boot it on the qemu-t23 profile with `-netdev user,id=n0,hostfwd=tcp::2222-:22`.
     - Run `C:\CFGLOSS\CFGLOSS.EXE W` from Run; it must log `code=c0000005 reason=killed`.
     - Run `ssh -p 2222 ... ciuki-reboot`, then `CFGLOSS.EXE V`.
     - Run `ssh ... reboot`, then `CFGLOSS.EXE F`; V and F must log `code=00000000`.

  Not yet run.

## Open

- Not yet confirmed on QEMU or the T23. The T23's existing empty config.cfg files hold no
  bindings until they are replaced or the keys are bound again in Options; with the fix,
  the next save keeps whatever is bound.
- An SSH session without a committed profile zone shows times in UTC (`TZ=UTC0`).
- `\\?\` names are still unsupported (ERROR_FILE_NOT_FOUND).
- DOS 3Ch on an already empty file keeps its date. An overwrite does not OR in the
  caller's attributes.
