# fx-dosrebase: persistent DOS bases and host file access

Implementation record for [the directive](../directives/fx-dosrebase.md).

Research checked before implementation:

- Microsoft Windows 98 Resource Kit, local read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc28_5.htm`, sections
  Installable File System Manager, VFAT and VCACHE: DOS sessions use the
  shared protected-mode filesystem and cache. Microsoft's corresponding
  [Windows 95 SDK chapter](https://techshelps.github.io/MSDN/DNWIN95/HTML/S6789.HTM)
  describes the same IFS layering. This is Windows 9x V86 behavior.
- Microsoft [FAT on-disk specification 1.03](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf),
  directory structure and date/time fields: copy files and directories through
  FAT/VFS, including their attributes and packed timestamps. Sector journals
  cannot be replayed against a different base layout.

Decisions within the directive:

- Update packages retain content-addressed old DOS bases and carry existing
  retained bases forward. Without an on-device census of all users' journals,
  packaging must not remove a retained base. Retention payloads precede the
  replacement base and participate in the installed SFC identity.
  A manifest-only base needs `--base-image` when its DOS base is replaced;
  packaging refuses when the old bytes cannot be verified. This applies to
  a manually deferred second package as well.
- Recovery checks the journal's recorded identity, including its checksum;
  the filename alone is not trusted. The current journal wins when present.
  Otherwise candidates are considered newest first. Recovery never deletes
  an archive. Hash verification shares the VM image digest cache.
  Restoring a short archive name can require more LFN slots than remain
  before its directory entry. `vfs_rename_relocate` uses the already existing
  `FAT_TX_RENAME_REPLACE` transaction with no replacement object, reserving
  destination slots before removing the source. It applies the same VFS
  subject/share checks and refuses an existing target.
  Explicit Reset leaves a zero-byte canonical COW barrier. Recovery honors
  that barrier across later base changes, instead of resurrecting saved data
  the user deliberately reset. Archives remain intact; query still reports
  zero bytes until a new session writes its journal. Read-only browsing,
  export and migration see an empty view without initializing the barrier.
- Migration reads the old merged FAT view and writes a separate journal on
  the new base. It preserves user data and metadata at file level; old boot
  and DOS system files must not overwrite the new CiukiDOS installation.
  The old journal remains recoverable on any failure.
- Writable host views use the same subject-bound VFS as native programs.
  Internal VMs and physically read-only filesystems remain read-only. DOS
  denial remains error 05h; no raw-sector or local-FAT fallback is added.

Host verification and measured sizes are recorded in
`build/codex/fx-dosrebase-report.md`; image/hardware validation belongs to the
lead.
