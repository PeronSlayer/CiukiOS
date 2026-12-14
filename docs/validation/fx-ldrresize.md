# fx-ldrresize: the loader refused a C: grown by Disk Management (L:FAT32)

Directive: `docs/directives/fx-ldrresize.md` (in git history). Host evidence only; the QEMU
case and the trial-machine confirmation are listed at the end.

## The failing check

`fat_mount` (`src/boot/ciukldr/disk.inc`, before this change lines 175-176):

```
    mov [volume_sectors], eax
    cmp eax, [fs:0x7ca]        ; meant: 0:07CA, length of the relocated MBR's entry 1
    ja fat_error               ; -> L:FAT32
```

`0:07CA` is the length field of the first partition entry of the MBR copy at
0:0600 (`src/boot/mbr.asm` relocates itself there; entry 1 is at 0x600+0x1BE,
its length at +12). The loader's entry code sets FS=0, but `platform_collect`
runs before `fat_mount` and its firmware scanners move FS: `smbios_scan` to
F000h, `rsdp_scan` to the segment where the ACPI RSDP is found (the EBDA, then
E000h-FFFFh, as the ACPI search order requires). Nothing restored FS. So the
check compared the BPB's total sectors with a dword of BIOS ROM at F000:07CA
on the trial machine (its RSDP is at 0xF73B0: `rsdp=0xf73b0` in the self-test
records of the same machine, so the scan ends with FS=F000h).

- 1 GiB C: (2095104 sectors) passed: that ROM dword is at least 2095104.
- 9.8 GiB C: (20527104 sectors) failed: the ROM dword is below 20527104.
- QEMU never failed: SeaBIOS has 0xE640E6C0 (`bios.bin`) or 0xFFE8D8E8
  (`bios-256k.bin`) at that offset, larger than any MBR length.

`cv_init` (`src/boot/ciukldr/convert.inc`) had the same read with `jne`: a
FAT16 -> FAT32 conversion in progress could not boot on real firmware.

### Reproduction

1. Owner's disk head (private capture, read in place; not copied). The BPB,
   the FSInfo sector, the backup boot sector and both FATs are valid: 2560860
   clusters, FATSz32 20030 (>= 20007 needed), root cluster 24967, every used
   FAT link inside 2..2560861, FAT 1 == FAT 2, FAT[1] clean. The loader on
   LBA 1-48 is byte-identical to the HEAD source assembled with the image's
   version string. The HEAD loader in the host executor, over these sectors,
   with FS=F000h and a ROM dword of 0x00200000 at F07CAh, stops at listing
   offset 0xF77, `disk.inc:176 ja fat_error`. With FS=0 it passes every BPB
   check (and then lacks the root directory, which lies beyond the 64 MiB
   capture). With the fix and FS=F000h it passes the BPB the same way.
2. img55-hw (1 GiB C:) copied sparsely, grown to 2048+20527104 with the
   production resizer (`tests/host/fs/fatresize_tool run`): `fat_mount` and a
   complete read of SYSTEM\VMM.ELF pass with FS=0; the volume is valid, the
   failure needs the firmware's FS.
3. Owner's full disk copy (private, read-only, never modified), with the
   BIOS's INT 13h emulated in the executor (EDD 3.0 AH=41h/42h, or CHS only
   with AH=08h geometry 1024x255x63 and 1024x16x63 and AH=02h reads), the
   production `disk_raw` running: the whole mount plus all 1841 clusters of
   SYSTEM\VMM.ELF need 16603 reads, the highest at LBA 472659 (231 MiB), far
   below any CHS limit (1024x16x63 = 1032192). Results:

   | loader | BIOS | FS at fat_mount | result |
   | --- | --- | --- | --- |
   | HEAD | EDD, CHS 255/16 heads | 0 | mounts, kernel read |
   | HEAD | EDD, CHS 255 heads | F000h, ROM dword 0x00200000 | L:FAT32 at `disk.inc:176` after 2 reads |
   | fixed | EDD, CHS 255/16 heads | 0 or F000h | mounts, kernel read |

   The CHS/EDD path, the INT 13h 48h drive size (stored for the kernel, never
   compared), the 24-bit `cv_targets` index (used only while a FAT16 -> FAT32
   conversion journal is active; this volume's OEM name is `mkfs.fat`) and
   reads near the end of the volume (none: the last sector read is 472659)
   cannot produce the failure; a CHS read beyond cylinder 1023 would end in
   L:DISK, not L:FAT32. The lead's QEMU boot of the same copy (SeaBIOS) passes
   because SeaBIOS's dword at F000:07CA is 0xE640E6C0/0xFFE8D8E8.
4. `tests/host/test_loader_resize.py ResizedVolumeMountTests` on the HEAD
   loader: 1 GiB mounts, 4, 9.8, 32 and 60 GiB end in `fat_error` (the
   trial-machine signature); platform_collect returns FS=F000h.

Everything else the directive named was checked and is not involved: no
cluster arithmetic exceeds 32 bits up to 2 TiB, the FAT32 cluster bounds are
the specification's, the directory and file walks are bounded by the cluster
count, the EDD packet carries a 64-bit LBA (the CHS fallback refuses LBAs
beyond cylinder 1023 with L:DISK, never L:FAT32), and the header at LBA 2047
was zero.

### Comparison with Windows 98 (IO.SYS, MS-DOS 7.1)

The owner's Windows 98 boots the same machine from a 60 GB FAT32 partition, so
the firmware's INT 13h extensions serve this drive. Windows 98 reaches a type
0Ch (FAT32 LBA, "DOS32X" in the Resource Kit, chapter 10, Disk device
support) partition through the INT 13h extensions: AH=41h with BX=55AAh, then
CF clear, BX=AA55h and bit 0 of CX (extended disk access, AH=42h-44h, 47h,
48h) before AH=42h packet reads. The CiukiOS MBR (`mbr.asm`) and
`fat_mount` make exactly that test and then read with AH=42h; the CHS path is
only the fallback for a BIOS that fails it, as in MS-DOS 7.1. Neither the MBR
nor the loader derives a size limit from the AH=08h geometry or the AH=48h
drive size (the 48h buffer is stored for the kernel and never compared).
MS-DOS 7.1 trusts the BPB; the loader additionally requires that the BPB's
total sectors fit the partition's MBR length, a stricter but correct check
that was the only one reading the wrong memory. That read, not the disk
access method, is what differs on the trial machine.

Sources: Ralf Brown's Interrupt List, INT 13h AH=41h (installation check:
BX=55AAh in, BX=AA55h and CX bit 0 out) and AH=42h (extended read):
http://www.ctyme.com/intr/rb-0706.htm and http://www.ctyme.com/intr/rb-0708.htm;
IBM/Phoenix BIOS Enhanced Disk Drive Specification 3.0 (T13 D1572);
Microsoft Windows 98 Resource Kit, chapter 10 (DOS32/DOS32X partition types
and LBA through the INT 13 extensions; owner's copy, not redistributed).

## Decisions

- `partition_sectors` (disk.inc) reads 0:07CA through an explicit zero segment
  and preserves FS; `fat_mount` and `cv_init` use it. No loader code reads
  low memory through an inherited segment any more (`[fs:0x...]` audit: every
  other use loads FS itself, `progress_clock` saves it, the ELF copy uses the
  unreal descriptor).
- `platform_collect` saves and restores FS, so the entry code's FS=0
  invariant holds for every later caller as well.
- The check itself stays: a BPB larger than its partition is still refused
  (test `test_the_partition_length_still_bounds_the_volume`).
- The resizer is not changed: its output (owner's capture and every host
  case) is a valid FAT32 volume by the specification (BPB fields, FAT size,
  cluster count, FSInfo, backup boot sector at 6), and fsck-clean in
  `tests/host/fs/test_fatresize.py`.
- The loader's BPB requirements (512-byte sectors, two FATs, ExtFlags 0,
  FSVer 0, FSInfo 1, backup boot sector 6, RootEntCnt 0, at least 32 reserved
  sectors) are what Windows 98 FORMAT, mkfs.fat and libparted's resizer write
  and keep. They are unchanged.
- Loader size: 23505 bytes used, 1031 free (`scripts/loader_budget.py`).

## Sources

- Microsoft FAT32 File System Specification 1.03 (fatgen103), BPB fields and
  cluster-count rules:
  https://download.microsoft.com/download/1/6/1/161ba512-40e2-4cc9-843a-923143f3456c/fatgen103.doc
- ACPI specification, 5.2.5.1 "Finding the RSDP on IA-PC Systems" (EBDA first
  KiB, then E0000h-FFFFFh on 16-byte boundaries), the search `rsdp_scan`
  implements:
  https://uefi.org/htmlspecs/ACPI_Spec_6_4_html/05_ACPI_Software_Programming_Model/ACPI_Software_Programming_Model.html
  and ACPI 1.0b: https://stuff.mit.edu/afs/sipb/contrib/doc/specs/protocol/acpi/acpi10b.pdf
- SMBIOS (DMTF DSP0134), entry point anchor in F0000h-FFFFFh, the search
  `smbios_scan` implements: https://www.dmtf.org/standards/smbios
- MBR partition table layout (entry 1 at 0x1BE, LBA length at +12) and the
  0:0600 relocation: `src/boot/mbr.asm`.
- SeaBIOS images used for the QEMU comparison: the host's
  `/usr/share/qemu/bios.bin` and `bios-256k.bin` (offset size-0x10000+0x7CA).

## Tests

- `tests/host/test_loader_resize.py`: new `ResizedVolumeMountTests` (a
  canonical 512 MiB C: grown by the production resizer to 1, 4, 9.8, 32 and
  60 GiB; the real `platform_collect` over a firmware view with the RSDP at
  F73B0h and 0x00200000 at F07CAh, then `fat_mount` and every cluster of
  SYSTEM\VMM.ELF, also with FS forced to F000h; the production `disk_raw`
  runs against an emulated INT 13h, once with EDD and twice CHS-only with
  1024x255x63 and 1024x16x63 geometry). Fails on the old loader.
- `tests/host/test_boot_conversion.py`: `fat_mount`/`cv_init` start with
  FS=F000h over a zero ROM dword; fails on the old loader.
- `scripts/test/disk_resize.py` (`acc-disk-resize`): a third start after the
  start-up resize, whose loader mounts the grown C:; any fatal loader code is
  forbidden for the whole case.

## Still open (QEMU and hardware)

- `acc-disk-resize` third start (QEMU, lead): `b3-loader`, `b3-kernel`,
  assertion `third-start-loader` (`[loader] stage=handoff completed=1
  stalled=0 failed=0`), `b3-volume`, no `L:` fatal line. QEMU's SeaBIOS never
  showed the defect, so this case guards the path, not the firmware value.
- Trial machine: the repaired loader on LBA 1-48 boots the 9.8 GiB C:; serial
  shows the CPU line, no `L:FAT32`, then `[loader] stage=handoff completed=1`.
  The firmware value can be read independently in any DOS session
  (`DEBUG`, `d f000:07ca l4`): it should be between 0x001FF800 and 0x013937FF.
