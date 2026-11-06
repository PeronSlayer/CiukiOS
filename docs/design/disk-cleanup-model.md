# Disk Cleanup model

The Windows 98 Resource Kit, `wrkc10_5.htm`, “Using Disk Cleanup”, specifies
per-drive cleanup of temporary files, the Recycle Bin and Internet cache. It
describes a volume-size-dependent 25–65 MB low-space threshold, one warning
per session, and a warning on every allocation attempt when completely full.
[Microsoft's handler documentation](https://learn.microsoft.com/en-us/windows/win32/lwef/disk-cleanup)
also describes scan, category selection, purge, cancellation and shutdown as
separate phases. Its later Windows warning thresholds do not replace the
Windows 98 Resource Kit thresholds.

CiukiOS snapshots candidates before confirmation, bounds the snapshot to
4096 entries and 32 levels, and cancels scans through a caller callback.
Selected categories alone are purged, one snapshot entry per step. Each file
and every ancestor is checked again for volume and identity. Changed files,
read-only/system files, special files and other volumes are preserved. New
files are never added during purge. Temporary directories remain; recycled
directories are removed only when empty. G2 bin locking and INFO2 saving
preserve other records and retain a partially cleaned directory's record.

Temporary-file roots are `/tmp`, `/TEMP` and `/system/TEMP` on C:, and
`TEMP` and `system/TEMP` under the selected mounted drive. Only regular files
whose modification time is known and at least seven days old are eligible.
This is a conservative Ciuki policy, not a claimed undocumented Windows 98
rule. Age alone does not prove that a file is inactive. The native conditional
remove operation also refuses current opens, mappings and dependencies.

The Internet cache category scans only the current profile's
`Application Data/NetSurf/Cache` (or the legacy `/Documents/NetSurf/Cache`)
when present. Cookies, history and bookmarks are outside that root. A missing
cache is normal: the actual NetSurf port sets
`disc_cache_size=0` and `disc_cache_path=NULL` in
`sdk/netsurf/port/chrome.c`. No unrelated directory is treated as its cache.

The Resource Kit does not give the threshold curve. fx-lowres replaces G29's
approximate interpolation with Microsoft KB Q191824's capacity bins; see
[the warning broker](low-resource-warnings.md). Native Files delegates warning
episodes to that desktop-session broker, avoiding duplicate notices per Files
window. The standalone Files model retains its allocation-triggered once-per-
session low warning and repeated full-drive warning for focused fixtures.

Native `ciuki_file_remove_if` compares identity, attributes, mode, length and
modification time and performs removal under one volume-writer reservation.
It refuses open/mapped/busy/protected objects; ordinary POSIX unlink keeps its
existing behavior. The portable host fallback rechecks the same snapshot but
cannot make the Linux stat/unlink pair atomic against foreign processes.
See [fx-bc pwst validation](../validation/fx-bc-pwst.md) for the native syscall
regression and the distinction between these backends.
