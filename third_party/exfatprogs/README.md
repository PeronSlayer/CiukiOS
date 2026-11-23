# exfatprogs mkfs.exfat for CiukiOS

These files come from **exfatprogs 1.4.5** (released 2026-11-18, the newest
release on 2026-11-22; tag `1.4.5`, commit `e48d5ef7`), the exFAT utilities
maintained with the Linux exFAT driver (fx-usbstick round 4, FORMAT
`/FS:EXFAT`):

- `mkfs/mkfs.c`, `mkfs/mkfs.h`, `mkfs/upcase.c`: the whole mkfs.exfat
  program (boot regions, FAT, allocation bitmap, up-case table, root
  directory, label, GPT/MBR options).
- `lib/libexfat.c`, `lib/exfat_fs.c`, `lib/exfat_dir.c`, `lib/utils.c`,
  `lib/crc.c` and `include/*.h`: the `libexfat.a` sources mkfs.exfat links.

`UPSTREAM.json` and `SHA256SUMS` record the original bytes: the release
archive matched its published SHA-256 and every file was compared byte for
byte with the tag on GitHub. **No upstream file is modified.**

## How CiukiOS runs it

The kernel build compiles the files as exfatprogs' own Makefiles do
(`-include config.h -I include -fno-common`, GNU C), against the freestanding
C library of `src/kernel/fs/exfat/mkfs/libc/`, and links them with the
run-time `src/kernel/fs/exfat/mkfs/port.c` into one object whose only globals
are the bridge of `src/kernel/fs/exfat/exfat_mkfs_bridge.h`
(`src/kernel/fs/exfat/mkfs/build.py`). The one build difference: `mkfs.c`'s
`main()` is compiled as `exfat_mkfs_main` (`-Dmain=`). FORMAT
(`src/kernel/fs/mount.c` `format_exfat`) runs the whole program as the command
line

    mkfs.exfat -q -F -P none -i <serial> [-L <label>] /dev/ciukios-volume

over the volume being formatted: `-P none` keeps the partition table as it
is (FORMAT formats a volume, never its table), `-F` is FORMAT's own
confirmation, `-i` is FORMAT's date-and-time serial (the exFAT
specification's recommendation, the rule CiukiOS FORMAT uses for FAT),
`-q` prints errors only (to the kernel log). The quick format is mkfs.exfat's
default; a full FORMAT reads the whole volume first (CiukiOS's surface check,
as for FAT on USB media).

Differences from a Linux process (the run-time model of every call is listed
in `src/kernel/fs/exfat/mkfs/libc/ciuki_mkfs_libc.h`):

- the block device is the FORMAT partition view: `pread`/`pwrite` of any
  byte range (partial sectors are read-modified-written by FORMAT), `fsync`
  is the device's flush, `BLKSSZGET`/`BLKGETSIZE64` give the logical block
  and the size; `BLKDISCARD`, `BLKSECDISCARD` and `BLKZEROOUT` answer
  `EOPNOTSUPP`, so mkfs.exfat writes its zeros itself (its own fallback);
- sysfs (`/sys/dev/block/8:N/`) gives what Linux gives for that volume: a
  partition's `start` (so the FAT and the cluster heap are aligned to 1 MiB of
  the disk and PartitionOffset is written), `partition` and
  `alignment_offset`; a whole medium's `removable`, `device` link and empty
  `slaves`;
- libblkid detects nothing (the result only chooses messages; a refusal
  needs a terminal), `uname` says Linux 6.12.0, `/dev/urandom` and
  `/dev/zero` are absent (mkfs.exfat falls back to its own generator and to
  allocated zero buffers);
- `PATH_MAX` is CiukiOS's 1040 bytes (Linux 4096): libexfat sizes UTF-16
  name buffers by it on the stack, and the kernel's frames are at most 4 KiB;
  exFAT names have at most 255 units;
- the locale is UTF-8; `exit`, `abort` and a failed `assert` end the run (the
  bridge releases every block it allocated) instead of the process;
- one run at a time, each from the program's initial state.

FORMAT holds the Main and Backup Boot Sectors (logical sectors 0 and 12)
while mkfs.exfat runs and writes zeros there; after a successful run the
backup is written and the main boot sector is published last (flush, write,
flush, read-back), as CiukiOS FORMAT publishes a FAT boot sector. A failed or
cancelled run leaves both sectors zero.

**Host gates:** `nice -n 19 bash tests/host/fs/exfat/run.sh mkfs-compare
mkfs-partition mkfs-sector4k mkfs-large mkfs-label mkfs-errors mkfs-mount`
(images byte-identical to the host's mkfs.exfat apart from the serial and
PercentInUse, `fsck.exfat -n` clean, written by the Linux exFAT port) and
`nice -n 19 bash tests/host/fs/format_exfat_run.sh` (FORMAT end to end).

**Not used:** `fsck`, `tune`, `label`, `dump`, `exfat2img`, `dosattr`,
`defrag` and the `--upcase`, `-C`, `-f`, GPT and MBR options (the code is
compiled; FORMAT never passes them).

License: GPL-2.0-or-later (`COPYING`). Notices: `NOTICE.txt`.
