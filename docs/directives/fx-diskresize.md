# fx-diskresize — no lockout after an unclean shutdown, and Disk Management resizes existing partitions

Owner 2026-11-16 23:49-23:51: "rendi che Disk Manager possa modificare le partizioni esistenti" and
"il T23 non torna più su".

## Part A — unclean shutdown must never lock the user out (blocker)
Trial log after a hard freeze: `[scandisk] progress drive=C state=2 percent=0 elapsed_ms=0`, volumes `mode=ro`,
`[logon] session start blocked: C: read-only cause=scandisk_skipped`, every logon refused `status=unavailable`.
Windows 98 (MSDOS.SYS AutoScan, Resource Kit ScanDisk chapter): after an improper shutdown ScanDisk runs at startup,
repairs and continues read-write; skipping it never makes the system unusable.
Required: find why the check was skipped; dirty system volume gets the automatic repair before logon; if repair cannot
run the system still boots read-write when FAT consistency checks pass, otherwise the logon screen explains and offers
"Run ScanDisk now" — never a silent `unavailable`. Host tests on dirty FAT32 images (fsck.fat oracle).

## Part B — Disk Management: resize (extend/shrink/move) existing FAT partitions
Owner disk: C: FAT32 512 MiB at LBA 2048, D: FAT32 59 GiB at LBA 1048576 (empty); C: must reach >=1 GiB without
reinstalling. Port GNU parted's FAT resizer (libparted fs-resize, released parted 3.x, every change listed); CiukiOS
writes only the glue (partition lease block I/O, MBR update, progress/cancel, power-loss safety).
1. Extend, Shrink, move a partition's start right; Windows Disk Management / Partition Magic wording, EN+IT.
2. C: never resized while mounted: scheduled for the next boot, pre-mount; data volumes online under the lease.
3. Check before, refuse on errors; power loss leaves old or new valid layout; fsck.fat clean after.
4. Host tests: owner layout grow with D: shrunk from the front, shrink with relocation, refusals, power loss per phase.
5. No QEMU, no image builds, no commits. Report build/codex/fx-diskresize-report.md.
