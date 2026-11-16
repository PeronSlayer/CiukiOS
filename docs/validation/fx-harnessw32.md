# fx-harnessw32: logical paths in post-run Win32 evidence

The directive is `docs/directives/fx-harnessw32.md`. Its predecessor report's
"Not converted yet" items concern host evidence, after offline staging has
already translated logical fixture names to physical paths.

## Research and implementation decision

- Microsoft's [CSIDL documentation](https://learn.microsoft.com/en-us/windows/win32/shell/csidl)
  identifies special folders independently of their names and locations, and
  distinguishes personal and common shell folders. The Windows 98 Resource
  Kit, read in place at `build/rskt/wrkc07_3.htm` in the main clone, describes
  each user's folder below `Windows\Profiles` and its personal Start Menu.
  Evidence must retain the profile owner when translating personal links.
- Microsoft's [path naming rules](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file)
  specify component separators and case-insensitive Windows names. Reverse
  matches therefore use component boundaries and ignore case.
- The [Microsoft FAT specification](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf),
  sections 6–7, describes physical directory entries and long names. The FAT
  walk remains physical; namespace interpretation belongs above that reader.
- Repository authority: `scripts/native_layout_views.py` (the generated kernel
  views) and marker views read by `scripts/test/native_paths.py`. The seeded
  UID/login helper is separate from logical pathname resolution.

Use those same views in reverse, with the longest matching physical target
first. Resolve ties by preferring `/Windows` spellings, then other legacy
sources over `/CiukiOS` sources, then lexical order. Check that a candidate
resolves forward to the original physical path; a longer source view can
otherwise shadow it. Loader-pinned `/System` paths retain that spelling.
Personal roots become `/Windows/Profiles/U%08X` only when an explicit view
maps that selector to the physical root; otherwise they retain their physical
folder as the profile component. This preserves renamed/colliding roots
without guessing a seeded login (the `fx-revfix-layout` merge resolution).
Profile contents retain their suffix:
without a session identity, a personal Temp must not become a machine Temp.
Layout 0 remains unchanged.

Translate paths before delta classification, link detection, manifest output
and absence-regex matching. Read file bytes through the original physical
records, including committed registry hive slots. Coalesce the two directory
records `/System` and `/CiukiOS/System`: the loader-pinned children and native
children contribute to the same logical System directory. Reject other
colliding logical inventory names rather than losing a physical record. Keep link target bytes
and registry values unchanged. Workload and acceptance patterns remain logical;
they do not need physical layout variants.

## Validation scope

Host fixtures cover layout 0 and layout 1, built-in and marker views, profile
links, changed/removed files, boot exclusions, temporary files, system writes,
registry deltas, install manifests, uninstall residue and absence verdicts.
Exact commands and results are recorded in
`build/codex/fx-harnessw32-report.md`. Runtime image qualification belongs to
the lead; this task runs no QEMU or image builds.
