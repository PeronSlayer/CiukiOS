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
  the filename alone is not trusted. A current journal with committed sector
  data wins. The [fx-dosrebase2 lead decision](../directives/fx-dosrebase2.md)
  also permits recovery over an initialized current journal with no committed
  sector data: validate its commit chain read-only, select the newest archive
  with a verified retained base, archive the empty current as a BAK, then
  restore the selected journal. Explicit zero-byte Reset barriers still win.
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

## fx-dosrebase2 research and implementation decisions

The Microsoft sources above were checked again before this amendment. The
Resource Kit's IFS/VFAT/VCACHE sections keep journal access on the existing
protected-mode VFS/cache path. FAT directory sizes and write timestamps do not
prove that a journal contains user writes; the checked CSAVE commit chain is
the authority. Reuse its validator without building a sector index or changing
the file. Keep both the displaced empty journal and all unrelated archives.

The installed CUP2 parser (`fs/update_manifest.c:file_line`) records one path
per patch. Staging verifies and dry-runs against that path, and apply decodes
against its rollback copy (`fs/update.c`). Thus CDL1 cannot add a retained
BASES file using UNIFIED at a different source path. Retained bases remain raw
payloads, compatible with the installed `package-stream=u32` agent. No new
wire format is introduced.

`make_update build --free-bytes N` is a refusal limit on the free space before
upload, rather than a request to split. Print the existing kernel-matching
space model (package upload, rounded staged payloads, apply peak, rollback
credit and margin), and check every planned part before writing any package.
The separate `--budget` option retains its automatic splitting behavior.
