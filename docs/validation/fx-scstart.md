# fx-scstart: the StarCraft installer exits before its licence page in acc-starcraft

Date: 2026-12-19. Directive: `docs/directives/fx-scstart.md`. Host work only (host unit tests,
static analysis of the installer, the failing run's records); QEMU stays with the lead. Windows 98
Win32 personality (no NTVDM). The owner's disc copy (`legacy/local/starcraft`) was read in place:
the header search and the two archive tables only. No commercial bytes, sizes or hashes enter a
tracked file.

## 1. The failing run

Release gate `acc-starcraft`, image `44d7c2bccd09f5cb` (head f3f4aa762), run `44ad79a4`, step
`licence`, serial line 1092 `[win32] exit pid=16 code=00000001 reason=normal`:

- `D:\SETUP.EXE` (pid 15) starts `D:\install.exe` (pid 16) and exits 0.
- install.exe loads string tables #7, #69, #70 and #76, probes `X:\Programmi` on every drive
  (`SetCurrentDirectory`, error 3), and records `[win32] stub kernel32.dll!SetVolumeLabelA`.
- Its only record of a file on D: is its own archive: `file-load ... name=INSTALL.EXE size=625753278`,
  `reads=511 seeks=510 bytes=45408`, `seek_bytes=625707870 high=625753278`, and nothing else.
  Then it exits with code 1, with no window shown.

## 2. Cause: the private INSTALL.EXE copy is damaged, not the system

INSTALL.EXE is a 0x4c000-byte PE program followed by a 625 MB MoPaQ archive. The archive holds
the installer's own script, the licence and every file to install. fx-scrun already recorded
(`docs/validation/fx-scrun.md` section 5) that the copy repeats one 2048-byte sector from byte
359,497,728 to the end of the file. Checked again on 2026-12-19: there are 130,007 identical
sectors to the end of the file.

The MoPaQ header is at 260,096. Its hash table (1024 entries) is at 625,724,158 and its block
table (796 entries) at 625,740,542, both inside the damaged part. Decrypting them with the
MoPaQ 1.0 keys (StormLib `MPQ_KEY_HASH_TABLE` 0xC3AF3770, `MPQ_KEY_BLOCK_TABLE` 0xEC83B3A3)
gives:

| INSTALL.EXE | archive at | hash entries naming no block | blocks outside the archive |
| --- | --- | --- | --- |
| owner's copy (`legacy/local/starcraft`) | 260,096 | **1024 of 1024** | 392 of 796 |
| StarCraft Shareware (lawful download, same installer of June 1998) | 257,536 | none (128-entry table, 65 used) | none of 65 |

The run's own record shows the installer reading exactly this much and no more:
`bytes=45408` = 509 header probes of 32 bytes (every 512 bytes from 0 to 260,096, Storm's search,
INSTALL.EXE VA 0x419b68) + 16,384 bytes of hash table + 12,736 bytes of block table. No byte of
an archived file was read. With every hash slot "used" by a garbage entry, no name is ever found,
so the installer's script (run by WinMain at 0x4121a0/0x40c450, fx-scinst section 7) cannot be
read. WinMain returns 1 before creating a window.

**No regression.** The copy dates from 2026-11-23 10:56. The suite was added the same day
(ca7e237f4, 11:53), and that day's H1 run of the same file already exited 1 at the same point
(fx-scinst section 7, explained by fx-scrun section 5). The StarCraft install on the trial
machine (upd12o/upd12p) read the physical disc. No QEMU or hardware run of `acc-starcraft` has
ever passed with this copy. Since 23 November, 46 commits touched `sdk/win32/kernel32`, 17
touched `src/kernel/proc/win32/files.c`, 6 `src/kernel/fs/iso9660.c` and 2 the suite. None is
needed to explain the exit: everything the run shows before the exit (GetDriveType,
GetVolumeInformation and the header search on D:) succeeded.

## 3. What the installer does after the drive scan (SetVolumeLabelA)

`SetVolumeLabelA` appears once in INSTALL.EXE (VA 0x408cc7), inside Storm's drive-ready probe
at 0x408c90:

```
type = GetDriveTypeA(root)
type 0 or 1        -> not ready
type 2 or 5        -> SetVolumeLabelA(root, root); ready = GetLastError() != 21
anything else      -> ready
```

0x408cf0 builds the root of a path, and 0x408d70 repeats the probe and asks for the disc
(0x40aa40) while it answers "not ready". The label passed is the root itself ("D:\"), which is
never a valid label, so the call never renames a medium. It only tells "no medium"
(ERROR_NOT_READY, 21) apart from everything else.

The W21 stub answered FALSE with ERROR_CALL_NOT_IMPLEMENTED. That passes the probe for a disc in
the drive, which is the failing run's case, so **the stub is not the cause**. It gave the wrong
answer for an empty drive, though: Storm took an empty CD-ROM drive for a ready one, so it
skipped its "insert the disc" prompt and failed later on the file instead.

## 4. Changes

### 4.1 The suite: a damaged private copy is required-pending, not a failure

`pending.intact` (new, `scripts/test/acceptance.py`) names required private files and the
format the program reads. `scripts/test/media_integrity.py` checks them in the case's precheck,
before any image is mastered or QEMU starts. Format `mpq` mirrors Storm:

- The archive search: at each 512-byte boundary, "MPQ\x1a", a header of at least 32 bytes, and
  an archive size equal to the file size minus the offset.
- Both tables lie inside the archive.
- Every used hash entry (block index not 0xFFFFFFFF free or 0xFFFFFFFE deleted) names a block.
- Every existing block (0x80000000) lies inside the archive.

Field layout and constants are from StormLib `src/StormLib.h`
(<https://github.com/ladislav-zezula/StormLib/blob/master/src/StormLib.h>). The check reads a few
tens of KiB and keeps nothing.

`tests/suites/acc-starcraft.json` declares
`"intact": [{"path": "legacy/local/starcraft/INSTALL.EXE", "format": "mpq"}]`. On this
workstation the case now ends:

```
NOT_RUN: required pending fx-scinst: damaged private copy legacy/local/starcraft/INSTALL.EXE (mpq):
MoPaQ tables do not decrypt: 1024 of 1024 hash entries (table at 625724158) name no block of the
796-entry block table, 392 existing blocks lie outside the archive
```

The message always starts with "required pending", whatever `pending.blocking` says. The
acceptance verdict is therefore INCOMPLETE, never ACCEPTED, and the release gate still requires
a pass (`scripts/release_gates.py`: only `pass` satisfies a required gate). A missing file keeps
the ordinary pending declaration. The check covers what opening the archive needs; damage inside
one archived file before the tables is not seen.

### 4.2 KERNEL32 SetVolumeLabelA/W (common layer)

`sdk/win32/kernel32/files.c` and `wide.c` replace the W21 stub (A) and the Windows 98 Unicode
refusal (W). `scripts/win32/win98_exports.py` now lists both as implementation obligations. The
order matters for Storm: the drive is checked before the label.

| Case | Answer | Source |
| --- | --- | --- |
| Root not a root (`C:`, `C:\dir\`) | ERROR_PATH_NOT_FOUND (3), as GetVolumeInformationA here | CiukiOS `disk_root` |
| NULL root, `\` | the current directory's drive | Microsoft Learn, SetVolumeLabelA: "If this parameter is NULL, the root of the current directory is used." |
| Empty CD-ROM or floppy drive | ERROR_NOT_READY (21) | Storm's probe; fx-emptydrive (W32_F_DISK) |
| No drive | the kernel's ERROR_INVALID_DRIVE (15) | W32_F_DISK |
| CD-ROM with a disc, network drive, share | ERROR_ACCESS_DENIED (5) | Wine 10.0 `dlls/kernel32/volume.c` SetVolumeLabelW (DRIVE_CDROM, DRIVE_REMOTE) |
| NTFS or another volume CiukiOS cannot label | ERROR_ACCESS_DENIED (5) | Wine's answer for a file system it cannot label |
| FAT volume | written through `/dev/media` MEDIA_SET_LABEL (root-directory volume entry and BS_VolLab, upper case) | Microsoft FastFAT `FatSetFsLabelInfo` upcases to OEM |
| NULL or "" label | the label is deleted | Microsoft Learn: "If this parameter is NULL, the function deletes any existing label"; FastFAT deletes the volume-label entry for an empty label |
| More than 11 characters, or a character outside printable ASCII or one of `* ? . , ; : / \ \| + = < > [ ] "` | ERROR_LABEL_TOO_LONG (154), label unchanged | FastFAT returns STATUS_INVALID_VOLUME_LABEL (length > 11, `FsRtlIsAnsiCharacterLegalFat`, '.'); Wine 10.0 `dlls/ntdll/tests/error.c` maps it to ERROR_LABEL_TOO_LONG |
| Write-protected FAT medium | ERROR_WRITE_PROTECT (19) | kernel EROFS |
| Refused by the kernel's storage policy | ERROR_ACCESS_DENIED (5) | kernel EPERM |
| W: a label outside code page 1252 | ERROR_LABEL_TOO_LONG (154) after the drive checks | wide.c converts through 1252 |

The kernel's storage policy decides who may label which volume: a fixed disk needs an
administrator, the system drive the storage broker, and a removable medium any user except a
guest. Microsoft Learn, SetVolumeLabelA (winbase.h): "FAT filesystems: The maximum volume label
length is 11 characters."
<https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-setvolumelabela>.
FastFAT: <https://github.com/microsoft/Windows-driver-samples/blob/main/filesys/fastfat/volinfo.c>.
No primary source gives Windows 98's own error code for an illegal label; Windows XP's (154) is
used (decision D3, section 7).

## 5. Tests

- `tests/host/test_acceptance.py` `MediaIntegrityTests`:
  - A self-authored MoPaQ program, intact and with the owner's kind of damage (one sector
    repeated to the end).
  - No header, a cut file, a table outside the archive, an unreadable file, an unknown format.
  - The precheck: an intact copy runs; a damaged one is `required pending ...: damaged private
    copy` with `blocking` false and true, and the verdict is INCOMPLETE. A missing file is still
    the plain pending.
  - Declaration validation, and the real suite's declaration.
  - Local only: the owner's copy is reported damaged.
  - The precheck and declaration tests fail against the HEAD runner (1 error, 1 failure).
- `tests/host/win32/kernel32_file_wrappers.c` `volume_label_facade` (`test_kernel32`
  `test_file_wrapper_transport`):
  - Storm's probe replayed over KERNEL32: an empty CD-ROM drive and an empty floppy drive are not
    ready, a disc and a fixed disk are ready, a missing drive is not ready.
  - Every row of the table above, both entry points, and descriptors closed. The device mock
    follows `media_dev.c`.
  - The test does not link against the HEAD KERNEL32, which has no SetVolumeLabelA.
- Built store: `test_w32exports.BuiltStore` builds every builtin DLL with the new KERNEL32 and
  checks the complete Windows 98 SE export set.
- H1 installer census of the StarCraft Shareware installer (`census blizzard-sc`, same Storm
  probe) with a store built from this tree: stage `completed`, install.exe exit 0, 38 files
  written, uninstaller removed them. Storm called `GetDriveTypeA` 9,544 times and
  `SetVolumeLabelA` 9,542 times (H1 `apicount=1`), and the run left no SetVolumeLabelA stub record.
  The previous census run (fx-instcensus) did have that record.

## 6. For QEMU (lead)

- With the present copy, `python3 scripts/test/run.py acc-starcraft` ends NOT_RUN at precheck
  (no image mastered, no QEMU). The gate needs a new copy of the disc (decision D1, section 7).
- With an intact copy: the licence, CD-key, directory and copy steps as calibrated by fx-scinst.
  No `[win32] stub kernel32.dll!SetVolumeLabelA` record is expected any more (D: answers
  ERROR_ACCESS_DENIED).
- Optional: with D: empty, Storm's "insert the disc" prompt instead of a later file error.

## 7. Decisions

- **D1 (owner).** `acc-starcraft` can pass only with a new, intact copy of the StarCraft disc's
  INSTALL.EXE in `legacy/local/starcraft`. Until then the required gate stays open (NOT_RUN,
  verdict INCOMPLETE).
- **D1 superseded (owner, 2026-12-19 15:09).** The StarCraft CD install is not a release gate for the
  1.0 Beta: `acc-starcraft` is `"required": false` in `config/release-gates.json`. Problems with the
  installer will be fixed from the logs beta testers send. The suite stays and still runs when an
  intact copy is present.
- **D2.** A damaged copy declared in `pending.intact` is always required-pending, whatever
  `pending.blocking` says, so a damaged copy can never let an acceptance run be ACCEPTED.
- **D3.** An illegal FAT label answers ERROR_LABEL_TOO_LONG (154), the Windows XP mapping of
  FastFAT's STATUS_INVALID_VOLUME_LABEL. No primary Windows 98 source was found.
- **D4.** SetVolumeLabelW is implemented, not the Windows 98 Unicode refusal, like the other W
  volume functions in this KERNEL32. NTFS and exFAT labels are not written (ERROR_ACCESS_DENIED);
  the kernel can label FAT volumes only.
