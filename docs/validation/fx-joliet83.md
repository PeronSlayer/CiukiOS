# fx-joliet83: 8.3 short names for long Joliet CD names

## Defect

`src/kernel/fs/iso9660.c` mounted the Joliet tree only. Its entries carried no
alias, so the VFS view generated `NAME~n` for every long name. The ISO 9660
primary hierarchy of the same disc already holds the 8.3 names the authors
chose (and that Windows 9x CDFS shows to short-name callers), but nothing read
it. Programs that hard-code `INSTALL.EXE`-style short names, `GetShortPathName`
and DOS INT 21h lookups therefore saw different names than on Windows 98.

## Sources

- ECMA-119 (ISO 9660), 7.5/7.6 file and directory identifiers (d-characters;
  level 1 = 8.3, versions `;n`), 9.1 directory records:
  https://ecma-international.org/publications-and-standards/standards/ecma-119/
- Joliet Specification (Microsoft/Adaptec, 1995): supplementary volume
  descriptor (escape `%/@`, `%/C`, `%/E`), UCS-2 big-endian names, same
  directory-record layout, files shared with the primary tree.
- Linux `fs/isofs` (`inode.c`, `joliet.c`): one hierarchy per mount; `nojoliet`
  selects the primary names; `..` records are not trusted for navigation.
- Windows 9x CDFS: the primary-volume names are the short names, the Joliet
  names the long ones (Windows 98 Resource Kit, CDFS chapter in `build/rskt`).
- xorriso/libisofs masters used by the tests: observed that non-root Joliet
  `..` records can carry the directory's own extent.

## Decision

`iso9660.c` pairs each Joliet entry with its primary record and supplies the
primary name as `fs_ro_node.alias`:

1. Files with data pair by data extent (both trees point at the same bytes);
   an equal name breaks ties between files sharing an extent.
2. Zero-length files pair by equal name, else as the only zero-length file on
   each side.
3. Directories pair by equal name, else as the only directory with the same
   child signature (sum over children of extent hash, directory/empty markers)
   on each side.
4. Directory pairs are recorded root-down in a bounded map (32 chunks of 100)
   while the parent is listed, because `..` is not reliable. Beyond the bound,
   or when anything is ambiguous, the entry has no alias.
5. The primary name has `;n` and a trailing dot removed and must be valid 8.3
   (`fs_ro_short_name`); a level 2/3 name that is not 8.3 gives no alias and
   the VFS generates `NAME~n` as before ("a generated alias only when no PVD
   record exists").
6. The new flag `FS_RO_ALIAS_ADVISORY` makes the VFS view drop a supplied alias
   that collides, instead of failing the directory with EIO; generation then
   takes over. NTFS keeps the strict behaviour.

The alias goes through the VFS alias view, so `fs_ro_lookup`, `vfs_stat`,
`vfs_open`, FindFirstFile `cAlternateFileName`, GetShortPathName and the DOS
INT 21h search/open paths (which read the same alias) are consistent. Plain
ISO 9660 (no Joliet) is unchanged: its names are already the primary names.

## Tests

`tests/host/test_iso_joliet83.py` (harness `tests/host/fs/test_iso_alias.c`)
builds xorriso Joliet discs at ISO levels 1 and 3, walks the primary and Joliet
trees independently in Python, and checks every file alias against the primary
name (8.3) or a generated alias (non-8.3), directory aliases, uniqueness,
stability and that every alias resolves to the same node through the driver
lookup, the view, `vfs_stat` and `vfs_open`. The level 1 case fails on the old
code.

QEMU/hardware: a CD with long Joliet names (Setup CD, game installers) should
show the primary names in `DIR` of a DOS session and in `GetShortPathName`.
