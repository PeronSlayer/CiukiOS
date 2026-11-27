# InstallShield 5 destination and copy path

Research checked on 2026-11-14 (host clock checked with `date -Is`).

## Primary sources and implementation decisions

- Microsoft [DlgDirList](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-dlgdirlista),
  [DlgDirListComboBox](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-dlgdirlistcomboboxa),
  [LB_DIR](https://learn.microsoft.com/en-us/windows/win32/controls/lb-dir) and
  [CB_DIR](https://learn.microsoft.com/en-us/windows/win32/controls/cb-dir):
  retain long directory names, bracketed directories/drives and the separate
  directory enumeration. Failed non-wildcard paths must fail, not become a
  successful empty listing. Wine 10.0's primary
  [dialog implementation](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/user32/dialog.c)
  uses `*` for an existing directory and ERROR_NO_WILDCARD_CHARACTERS (1417)
  for a failed directory specification without wildcards. This also avoids
  truncating `*.*` into `*.` when a caller supplies a drive-only `E:` buffer.
- Microsoft [GetLogicalDrives](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getlogicaldrives),
  [GetDriveType](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdrivetypea),
  [GetDiskFreeSpace](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdiskfreespacea),
  [GetDiskFreeSpaceEx](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdiskfreespaceexa) and
  [GetVolumeInformation](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getvolumeinformationa):
  test each drive independently, including current-drive defaults and 64-bit
  space results. A directory accepted by Ex must exist; it cannot silently
  return the containing drive's space for a nonexistent destination.
- Microsoft [SetCurrentDirectory](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-setcurrentdirectory)
  and [CreateDirectory](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createdirectorya):
  retain the process current directory and the existing per-drive remembered
  locations. CreateDirectory creates one leaf; nested creation requires one
  call per component. Missing parents must report ERROR_PATH_NOT_FOUND (3),
  existing names ERROR_ALREADY_EXISTS (183).
- Microsoft's archived [KB 231497](https://ftp.zx.net.nz/pub/Patches/ftp.microsoft.com/MISC/KB/en-us/231/497.HTM)
  explicitly covers all Windows 95/98 versions: GetDiskFreeSpace limits
  reported byte capacity to 2 GiB and cluster counts to 65536, adjusting
  sectors per cluster. Keep the byte cap, add the missing geometry adjustment,
  and leave Ex at its actual 64-bit capacity. Root APIs require a trailing
  separator; Ex accepts an existing directory. The archive hosts Microsoft's
  original article, not a third-party interpretation.
- The owner's read-only Windows 98 Resource Kit, `wrkc10_6.htm:523-545`,
  describes VFAT's enhanced FASTOPEN and dynamic VCACHE; `wrkc10_7.htm:43`
  describes immediate cache acceptance and subsequent lazy writes.
  `wrkc26_4.htm` documents name/path caches. These support bounded resolved
  name reuse, not bypassing access checks or trusting stale mount identities.
  Add a small native resolver cache, validated by volume publication sequence,
  mount generation, media generation, cache acceptance frontier and the VFS
  invalidation epoch. Direct cache writes can change an LFN without advancing
  the FAT mutation sequence; the existing OWNER corruption test exposed this
  additional invalidation requirement. Include the cache device epoch across
  invalidation/re-registration. Logical providers keep uncached walks. Check
  permissions on every traversal, including hits; retire removed pointers.
  Validate the partition's published scalar parent health/generation before
  accepting a hit; a hot hint cannot bypass parent quarantine. A fresh
  directory entry must agree with a retained node's name and alias before
  creating another hint, since a raw slot rename can leave that node stale.
- Microsoft's [FAT specification, version 1.03](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf),
  pages 26–28, defines contiguous LFN/SFN records and the checksum of all
  eleven alias bytes. The raw-rename regression updates both names and the
  checksum before resolving the new name and rejecting the old one; it then
  restores the exact original sector. This is a valid rename, distinct from
  the existing OWNER malformed-checksum test.
- Microsoft [File Caching](https://learn.microsoft.com/en-us/windows/win32/fileio/file-caching)
  corroborates buffered acceptance and explicit flushing; its current internals
  are not a Windows 98 specification. Preserve the existing C1 budget and C2
  DATA/CHAIN/directory order in `docs/design/win98-class-resource-management.md`.
  Rewriting resident dirty sectors needs no additional dirty credits. A cache
  reservation may pin an entirely resident dirty set atomically without
  draining unrelated debt. Conflicting pins, in-flight writes, barriers and
  actual new-credit pressure keep their existing waits.
- The final `write_span` path calls `cache_ordered_tick` in META after
  publishing accepted sectors. That function invokes the ordered barrier
  directly when its byte/age boundary is due, without the explicit barrier
  observer. With a live writer, request an immediate background checkpoint
  instead. Keep synchronous fallback for standalone caches without a writer;
  keep finite barrier admission, all stage ordering, explicit commits and
  pressure assistance. This removes the ordinary writer's unsolicited drain,
  but cannot promise that a later conflicting writer never waits on a batch
  already in flight. That restriction belongs to the existing C2 protocol.

## Phase 2 review corrections

The lead review exposed that `refresh_volume()` can wait for the CD view's
mutex, which `cdview_read()` holds during optical transport. Therefore a
resolver hint must never invoke the general refresh callback under namespace
ownership. A separate scalar-only predicate compares the already-published
volume, partition and parent generation/health (including the Setup CD's
physical parent). A single cache try-lock also drops the hint on contention,
so a concurrent refresh cannot indirectly retain namespace ownership across
CD transport. A mismatch drops the hint; normal FAT resolution refreshes
outside namespace ownership. Providers with a refresh callback but no safe
predicate conservatively decline hints. This preserves the Resource Kit's
`wrkc26_4.htm:112-114` path/name cache benefit while enforcing the C1 rule
that an unrelated cache hit never waits for transport.

Resident-dirty reservation still consumes no new credits, but refreshes its
parent view and checks the captured identity and range before pinning. Parent
quarantine or generation change after preparation rejects admission without
publishing or changing snapshots, credits or dirty bytes. The existing C2
publication checks and ordering remain unchanged. Microsoft's
[File Caching](https://learn.microsoft.com/en-us/windows/win32/fileio/file-caching)
describes buffered acceptance and explicit flush; neither that source nor
the Resource Kit permits serving an obsolete media identity. The locking
and identity checks here are CiukiOS implementation decisions, not claims
about undocumented Windows 98 internals.

## Evidence interpretation

The supplied trial's `lookups` field counts `cache.c:get` calls, not pathname
walks. The isolated 10 KiB WriteFile takes 3985 ms, with 3984961 us in META,
24 cache lookups, seven publications, zero barriers and zero inline batches.
This does not prove a per-write flush or dirty-budget stall. Host regressions
must distinguish cache credit admission, same-sector pin contention and
actual device waits; the physical stall remains unqualified until replayed.
Generic export probes in the trace are followed by successful A variants.
`_ISUSER.DLL` is missing once; its later successful attachment is not shown.
