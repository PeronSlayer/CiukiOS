# Native layout review fixes

The blanket DOS wildcard exclusion below is superseded by
[fx-viewpolicy](fx-viewpolicy.md): machine compatibility views are listed,
data aliases are omitted, and exact names remain accessible. Native recursive
callers continue to skip every annotated alias.

Research checked on 2026-11-15 before implementation:

| Primary source | Decision against the current implementation |
| --- | --- |
| [Microsoft CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl) | Personal Programs and common Programs are distinct folder identities. Inventory must recognize both native roots, without matching arbitrary embedded folder names. |
| [Microsoft naming rules](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file) | FAT/Windows path matching is case insensitive, including legacy UID selectors. Explicit committed mappings take precedence over fixture conveniences. |
| [Microsoft junctions](https://learn.microsoft.com/en-us/windows/win32/fileio/hard-links-and-junctions) and [RemoveDirectory](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-removedirectorya) | Junctions are an NTFS facility, not a Windows 98 FAT feature. CiukiOS views are namespace aliases; recursive operations skip them and must never delete their backing contents. Browser listings retain folder types. |

ACCOUNT PROFILE already reads and validates the committed OWNER binding. SSH
will use that query, restricted to a kernel-attested live SYSTEM SSH lineage, session zero,
and enabled administrator targets. It will not infer ownership from names or
directory existence. Dropbear leaves PATH to the kernel's existing credential
environment builder, which selects the correct value for each layout.

Detailed findings, recursive-caller audit and host evidence are recorded in
`build/codex/fx-revfix-layout-report.md` for integration review.

The Windows 98 Resource Kit, `wrkc07_3.htm` (How User Profiles Work), was read
in place at `/home/peronslayer/Desktop/CiukiOS/build/rskt`. It documents the
personal Desktop and Start Menu/Programs folders. No media text is copied.

The wire changes are additive: `ciuki_dirent` retains its 808-byte size and
uses byte 22 for `CIUKI_DIRENT_VIEW`; FILE_INFO GET identifies a final alias
through `CIUKI_FILE_INFO_NAMESPACE_VIEW`. Browsers keep ordinary folder types;
recursive consumers skip flagged entries. ACCOUNT's accepted link has an
output-only `CIUKI_SECURITY_LINK_SSH_PROFILE` bit, calculated by the kernel
for a SYSTEM process in the SSH lineage (including Dropbear's roleless
connection child). The ACCOUNT adapter carries that attestation into its
retained subject; UID zero or a claimed role is insufficient.

DOS wildcard searches omit synthetic aliases because the DOS FAT directory
record has no reparse identity. Exact-name compatibility probes and direct
path resolution remain available. ScanDisk, defragmentation and the kernel
program-tree walker read physical FAT entries, so they do not encounter views.

[Microsoft file attribute constants](https://learn.microsoft.com/en-us/windows/win32/fileio/file-attribute-constants)
defines the Win32 reparse-point bit as `0x400`. The Win32 adapter annotates
CiukiOS namespace aliases with that bit on path queries and enumeration;
this does not write NTFS reparse data or FAT attribute bits. Shell tree and
Recycle Bin walkers skip the annotation and refuse direct alias mutation.

## Merge resolution: search state and evidence mappings

The incoming search-parent retention and the existing namespace-view flag
are independent state in `vfs_find`; retain both, and execute both namespace
regressions. Searches list views at their own level while recursive consumers
continue to skip them (DOS wildcard searches still omit unrepresentable views).

The [Microsoft CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl)
and [naming rules](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file)
sources were checked again before resolving the mapping conflicts, along with
the local Resource Kit `wrkc07_3.htm`, lines 23–43. Evidence keeps personal
folder identity and uses case-insensitive component matching. Canonical
reverse mappings must resolve forward to the same physical object, including
profile paths: seeded login guesses cannot override an explicit retained-root
view. The seeded account helper remains separate from pathname resolution.

Inventory deltas retain canonical logical paths and read bytes using physical
records. Classification and absence checks also recognize other validated
aliases, so changing the canonical spelling cannot hide boot-file changes or
uninstall residue. System-write classification uses the canonical System
identity, so the incidental `/System/Compat/Windows` alias does not turn
ordinary Windows files into native System writes. Collision detection remains
active. The physical-evidence comparison support in acceptance remains
compatible with older evidence.
