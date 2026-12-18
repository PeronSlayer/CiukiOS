# fx-cfgloss: Half-Life config.cfg empty after every restart

Date: 2026-12-18. Branch `wt/cfgloss` (base `8c6aa96bc`).

## Record

On the T23, `C:\SIERRA\Half-Life\valve\config.cfg` was 0 bytes, dated 9 Dec 14:13. Half-Life
had no key bindings.

The netlog of boot 159 shows the moment the file was emptied (hl.exe, pid 61):

- config.cfg read: 1779 bytes;
- then `CreateFile "C:\SIERRA\Half-Life\nul:"` for writing, `disposition=2`
  (CREATE_ALWAYS), refused with error 87;
- a 6 KiB storage barrier;
- config.cfg read again: 0 bytes.

The same `nul:` failure recurs whenever Half-Life or Deathmatch Classic builds its Options
page (boots 159, 162 and 187). Boot 162's 2624-byte read was `dmc\config.cfg`, not valve's.
Every shutdown logged `[storage] completion drive=C kind=durable result=0`. With no key bound,
Half-Life never rewrites config.cfg, so all later boots read the empty file.

## Cause

1. **CreateFile refused the DOS device name.** On Windows, a reserved device name in any
   directory, with or without an extension or a trailing colon, is the device. CiukiOS
   mapped only a bare `COM1`–`COM8`. `nul:` reached the `/dev/null` node with
   O_CREAT|O_TRUNC, and `device_open` refused those flags with -EINVAL (error 87). The
   program's stream silencing (the MSVC CRT `freopen("nul:", "w", ...)` idiom) failed, and
   config.cfg was left truncated. The exact CRT step that truncated it is not in the log:
   failures are logged, successes are not.
2. **Truncating an empty file did not stamp it.** An open with truncation of a file that
   is already empty (CREATE_ALWAYS, TRUNCATE_EXISTING, `O_TRUNC`) left its last-write
   date and archive bit unchanged: `fat_truncate` returns early when the size does not
   change. The entry therefore kept the date of the emptying, although Half-Life
   rewrote the file at each exit.

## Decision and change

- **Device names** (`src/kernel/proc/win32/files.c`, `w32_dos_device`). CreateFile opens
  map the last path component to a device: the component is cut at the first `.` or `:`
  and loses its trailing spaces. NUL, AUX, PRN, COM1–9 and LPT1–9 go to `/dev/null`,
  `/dev/comN` and `/dev/lptN`.
  - The system drive's lock is taken.
  - NUL and LPT ignore create/truncate.
  - COM keeps its exclusive-open rule.
  - A missing port is ERROR_FILE_NOT_FOUND.
  - CON, CONIN$ and CONOUT$ are not mapped.
- **Truncating open** (`src/kernel/proc/posixpath.c`, `open_inner`). An open with
  `O_TRUNC` of an existing file always rewrites the entry (`fat_recreate`): new
  last-write date/time, archive bit, attributes kept. `ftruncate`/`SetEndOfFile` keep the
  same-size shortcut.

## Sources

- Microsoft Learn, *Naming Files, Paths, and Namespaces* (reserved names; "NUL.txt and
  NUL.tar.gz are both equivalent to NUL") and *CreateFileA* (CREATE_ALWAYS, error 183):
  <https://learn.microsoft.com/windows/win32/fileio/naming-a-file>,
  <https://learn.microsoft.com/windows/win32/api/fileapi/nf-fileapi-createfilea>.
- Wine `dlls/ntdll/path.c`, `RtlIsDosDeviceName_U`: <https://gitlab.winehq.org/wine/wine/-/blob/master/dlls/ntdll/path.c>.
- Microsoft fastfat, `filesys/fastfat/create.c`: `FatSupersedeOrOverwriteFile` stamps
  `LastWriteTime` and ORs in ARCHIVE for every supersede or overwrite:
  <https://github.com/microsoft/Windows-driver-samples/blob/main/filesys/fastfat/create.c>.
- POSIX.1-2017 `open()`, O_TRUNC marks the modification and status-change times for update:
  <https://pubs.opengroup.org/onlinepubs/9699919799/functions/open.html>.
- Microsoft FAT32 File System Specification 1.03, directory entry `DIR_WrtTime`,
  `DIR_WrtDate`, `ATTR_ARCHIVE`.
- Windows 98 Resource Kit: chapter 10, "Troubleshooting Disks and File Systems", and
  chapter 26, "Optimizing File System Performance" (write-behind caching, lazy writing,
  `DriveWriteBehind`), plus the glossary entry "write-behind caching".
- ReHLDS `Host_WriteConfiguration`: no write without key bindings:
  <https://github.com/dreamstalker/rehlds/blob/master/rehlds/engine/host.cpp>.

## Evidence

- Host reproduction, `tests/host/fs/cfgloss.py` (`bash scripts/test/host_fs_tests.sh --cfgloss`):
  - Production files.c, posixpath.c, fdtable, VFS, FAT and cache on a FAT32 image.
  - Three boots, each closed by `fat_commit` and detach, then remount and `fsck.fat -n`.
  - On the base it fails at `nul:` (error 87) and, with only files.c fixed, at the empty
    file's date; fixed, it passes.
- QEMU candidate (lead): `python3 scripts/test/run.py fx-cfgloss`
  (`tests/suites/fx-cfgloss.json`, fixture `tests/suites/fixtures/cfgloss/cfgloss.c`):
  - write, then Start > Shut Down > Restart, then read back and rewrite;
  - then `SHUTDOWN /R /T 0`, then read back;
  - then an overlay check of the final bytes.
- The SSH `ciuki-reboot` restart has no runner driver. It reaches the same storage flush
  (`power_sequence`, then `flush_storage` and `shutdown_volumes`); only the desktop's end
  differs (`power_end` sends SIGTERM). The fixture repeats its W, V, F cycle on one disk,
  so a manual run is:
  1. `python3 scripts/test/run.py fx-cfgloss --keep`.
  2. `qemu-img convert -O raw <run>/run.qcow2 build/test-runs/cfgloss-ssh/trial.img`.
  3. `python3 scripts/ciuki_ssh_setup.py --image build/test-runs/cfgloss-ssh/trial.img --key <lead key>.pub`.
  4. Boot it on the qemu-t23 profile with `-netdev user,id=n0,hostfwd=tcp::2222-:22`. Run
     `C:\CFGLOSS\CFGLOSS.EXE W` from Run, then `ssh -p 2222 ... ciuki-reboot`, then
     `CFGLOSS.EXE V`, then `ssh ... reboot`, then `CFGLOSS.EXE F`. Each run must log
     `[win32] exit pid=N code=00000000`.

  Not yet run.

## Open

- Not yet confirmed on QEMU or the T23. The T23's existing empty config.cfg files stay
  empty until they are deleted or replaced.
- CON/CONIN$/CONOUT$ in CreateFile.
- CREATE_ALWAYS on NUL reports 183.
- DOS 3Ch on an already empty file keeps its date.
- Overwrite does not OR in the caller's attributes.
