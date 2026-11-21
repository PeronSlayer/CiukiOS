# fx-accextend — QEMU acceptance case of the trial machine's C: extension (2026-11-21 16:42)

The owner asked to enlarge C: on the trial machine. Its disk (DISKPART over SSH, upd12m): one 59 GB SSD, a single
primary FAT32 partition C: of 10023 MB at offset 1024 KB (4 KB clusters, 2,560,860 clusters, ~930 MB used in 5,576
files and 507 folders), 49 GB unallocated after it, no D:. The planned operation is DISKPART `select volume C`,
`extend` (all the free space), restart: the scheduled libparted resize (docs/validation/fx-diskresize.md, journalled,
OWNER/record relocation of fx-resizeowner) grows the file system from ~10 GB to ~59 GB, so the FAT grows from ~10 MB
to ~60 MB per copy and libparted renumbers clusters. The existing case `acc-disk-resize` only grows C: from 512 MiB
to 1023 MiB. Before the lead runs this on the owner's disk, a QEMU case must prove the exact operation.

Model claude-sonnet-5-5, effort high. Base wt/beta-img53L. Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-accextend. No
commits, no QEMU, no image builds (the lead runs QEMU); host tests only.

1. Add a second acceptance case to scripts/test/disk_resize.py (and its suite file via `write-suite`), e.g.
   `acc-disk-extend-big`, selected at run time (no build variant), on the `qemu-t23` profile (512 MB RAM like the
   machine): a 64 GB sparse disk (qcow2 overlay grown with `qemu-img resize`, backing untouched); C: brought to the
   trial machine's geometry first — partition ending at 10023 MB + 1 MiB with a FAT32 file system of the same
   cluster size and roughly the same content (~930 MB in ~5,500 files and ~500 folders, planted with known hashes
   through the runner's offline FUSE slice, part of them in deep folders and fragmented) — staged offline if the
   host tools allow it (mkfs.fat/fatresize/libparted on the overlay), otherwise by a first in-guest extend step
   followed by the planting; then the in-guest operation exactly as on the machine: DISKPART in the Terminal (or the
   SSH-equivalent cmd path if the runner has one) `select volume C`, `extend`, `exit`, restart through the Start menu.
2. Evidence the case checks: `[resize]` records (duration, memory high-water mark, journal), the next start reaching
   the desktop and the logon (no `[owner] store unavailable`), partition table and BPB (size, FAT size, cluster
   size), `fsck.fat -n` clean on the overlay after shutdown, every planted file's SHA-256, free space reported by
   `FSUTIL VOLUME DISKFREE C:`, boot time and the free-cluster census time on the 59 GB volume (record both: the
   census reads a ~60 MB FAT). Fail on any loader fatal code, panic, or resize refusal.
3. Read the resize path for limits that only show at this size (kernel heap for libparted's FAT tables and cluster
   maps at 15.4 M clusters, journal size, time budgets/watchdogs during the boot-time resize, 32-bit overflow in
   sector/byte arithmetic above 4 GiB and 32 GiB, the FAT32 cluster-count and Windows-compatible cluster-size
   rules) and report each with file:line; fix real defects in the resize path with host tests
   (tests/host/test_disk_resize.py, `scripts/test/host_fs_tests.sh --diskresize`).
4. docs/validation/fx-accresize.md: the new case and how the lead runs it (`scripts/test/acceptance.sh --suite ...`);
   report build/codex/fx-accextend-report.md.

## Trial-machine result (2026-11-21 17:32, image bc230d58) — the case is now a regression test, not a precondition

The owner had the operation run directly. DISKPART `select volume C`, `extend` scheduled 2048+20527104 -> 2048+125043376;
the next start resized in about 80 s (`[resize] start-up result=0 held=119750 journal=119819 records=2192 runs=6`,
`records owner_proofs=6 dos_stamp=1`), boot 55 reached the desktop, DISKPART shows C: 59 GB, FSUTIL 62,392,942,592
free of 63,897,198,592, CHKDSK clean (15,599,902 clusters of 4 KB, 7,345 files, 703 folders). Mirror these figures in
the case's expectations; keep item 3's audit (limits at this size) and report it.

## Lead decisions on round 1 (2026-11-21 17:38) — round 2

Round 1 committed on wt/accextend (merged by the lead after the integration full-suite run).
1. One suite with `--case`: accepted. 64 GiB disk: accepted. Memory: nothing now.
2. **Shrink minimum: fix it.** A FAT32 volume with fewer than 65,525 clusters is FAT16 by the specification's own
   determination rule (FAT spec 1.03, "FAT Type Determination"), so a shrink to 65,520 clusters produces a volume
   every other implementation misreads. Refuse (and never compute) a FAT32 result below 65,525 clusters, in the
   resizer and in DISKPART SHRINK QUERYMAX / Disk Management's minimum size; host tests at the boundary.
3. **Loader replay: fix it.** Replace the one-sector INT 13h calls of the loader's journal replay with the multi-sector
   extended reads/writes the loader already uses elsewhere (INT 13h AH=42h/43h, the BIOS's sector-count limit,
   EDD 3.0 / Phoenix spec), keeping the old-or-new guarantee; measure the replay time in the host model before/after.
4. Suites green (`host_fs_tests.sh --diskresize`, `--storage`, test_loader_resize, test_disk_resize), report
   build/codex/fx-accextend-report.md. The lead runs the QEMU case.
