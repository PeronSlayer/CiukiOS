# DOS journal recovery and previous versions

Research checked on 2026-11-15 before implementation:

- Microsoft [File History / Previous Versions](https://support.microsoft.com/en-gb/windows/experience/backup-recovery/backup-and-restore-with-file-history?nochrome=true):
  select an archived version before restoring it. CiukiOS additionally keeps
  the displaced journal as a BAK so that restoration remains recoverable.
  This is a user interface precedent, not a claim that Windows 98 had VSS.
- Microsoft [FAT specification 1.03](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf),
  FAT directory structure: sector allocation and file contents are different
  evidence. Compare both directory trees, file contents and metadata; detect
  deletions as well as additions. A journal byte count proves neither.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc28_5.htm`,
  IFS Manager / VFAT / VCACHE: keep recovery on protected-mode FAT/VFS,
  under the caller's existing profile identity and maintenance reservation.

Implementation decisions within fx-dukerestore: a validated current journal
may yield automatically only if its verified base and read-only FAT view
prove that it contains initialization/launcher bookkeeping alone. Ignore only
the root LAUNCH.TMP file and FAT allocation bookkeeping; other file changes,
including metadata, empty directories and deletions, keep the current view.
Unknown identities, unreadable views and Reset barriers do not qualify.
Recheck before archiving. Explicit restoration can override Reset/user data,
but first validates the selected archive, its complete committed chain and
its base, and archives every displaced current journal. The owner chooses
an archive by date, base and size, never by a guessed byte threshold.
An active retained-base COW takes precedence over displaced BAKs. Explicit
Restore pins its active name with a zero-byte PIN sidecar, retired on archive
or Reset, so an intentionally restored initialization-only version is not
automatically replaced on its next launch.

The implementation report records package/device evidence separately from
host verification. The serial log alone cannot identify the individual
sectors in the 6,144-byte committed prefix; that requires the device journal.
