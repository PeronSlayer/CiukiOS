# fx-dllcache2: the EXE and the search path through the image cache (2026-11-20)

Directive `docs/directives/fx-dllcache2.md`, lane `wt/dllcache2` (base `b8dee5452`,
wt/beta-img53L with fx-dllcache merged). Completes fx-dllcache
(`docs/validation/fx-dllcache-2026-11-20.md`), whose two named gaps (the EXE read and
hashed twice by the spawn path; a full resolution per search-order candidate) this lane
closes.

## Sources

- Windows 98 Resource Kit (owner's copy, `build/rskt/`):
  - ch. 26 "Optimizing the File System" (`wrkc26_4.htm`): VFAT's *PathCache* keeps
    "the locations of the most recently accessed directory paths" and *NameCache* "the
    locations of the most recently accessed file names"; "the combined use of PathCache
    and NameCache means that VFAT never searches the disk for the location of cached
    file names". Executable lookups on Windows 98 are therefore answered from memory
    once a directory was searched.
  - ch. 26 "WinAlign and MapCache" (`wrkc26_10.htm`) and ch. 28 "File System"
    (`wrkc28_5.htm`), already cited by fx-dllcache: a program restarted shortly after
    it closed runs from the cache; executables are mapped out of the cache.
- Microsoft Learn, "Dynamic-link library search order"
  (https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-search-order):
  the application folder, then (safe search disabled, the Windows 9x behaviour) the
  current folder, the system folder, the 16-bit system folder, the Windows folder and
  `PATH`; a module already loaded is used without searching ("the system can check to
  see whether a DLL with the same module name is already loaded into memory").
- Wine 10.0 `dlls/ntdll/loader.c` (GitHub mirror `wine-mirror/wine`, tag `wine-10.0`,
  read locally): `get_dll_load_path` builds module directory, `dll_dir` or `.` (unsafe
  mode), `system_path` (`C:\windows\system32;C:\windows\system;C:\windows`), `.` (safe
  mode), `PATH`; `search_dll_file` walks it in order and probes each candidate with
  `open_dll_file` (`find_fullname_module`, then `NtOpenFile`; `STATUS_OBJECT_NAME_NOT_FOUND`
  / `STATUS_OBJECT_PATH_NOT_FOUND` continue the search). The loader keeps no record of
  failed candidates: the filesystem answers each probe (on Windows 98, VFAT's NameCache).

## Decisions

### 1. The EXE from the image cache (directive item 1)

- **Where it is read.** A spawn opens its image through `ciuki_file_ops.open_exec`
  (native spawn, `spawn.c`), `w32_loader_exec_open` (Win32 CreateProcess and its search
  path, `process.c`; the DOS agent, `dosagent.h`). Both resolve and authorize exactly as
  the snapshot open (`file_image_key_as`: resolution, READ|EXEC, share and mandatory-lock
  checks, in the same order) and then call `w32_image_cache_exec_open`:
  - **hit** (the file's content version is cached): nothing is read or hashed; the
    returned file serves the PE headers from the cached section;
  - **miss**: the file is read once (the same `image_open` snapshot, `whole=false`),
    validated, hashed once and inserted (`cache_insert`, shared with the DLL miss);
  - **not cacheable** (network file, device, a change during the read, no PE: ELF, NE,
    MZ-DOS): the snapshot is returned exactly as before.
- **What reads the cached file.** Only the PE headers are readable (`-ENOEXEC` outside).
  Every check the spawn runs before mapping reads inside them: `w32_is_pe` (2 bytes),
  `w32_dos_kind` and `w32_win16_classify` (64 bytes at 0 and at `e_lfanew`),
  `is5_admitted` (same), `w32_pe_validate` (headers, section table, directories; the
  certificate bound uses the file length, which is the entry's).
- **Mapping and retention.** `w32_spawn` maps the seed view from the cached section
  (`w32_image_cache_exec_map`: the exact nonzero base and range rules of
  `image_section_map_inner`) and retains the entry as the process's source
  (`w32_image_cache_exec_retain`, `w32_process.ldr_source`) instead of copying the file
  into the process (`w32_loader_snapshot`).
- **Shim fingerprint and retained snapshot semantics (unchanged).** The fingerprint
  (`W32_COMPAT` action 1) was the SHA-256 of the retained snapshot, i.e. of the loader
  view the spawn's `image_open` read. The entry's digest is the SHA-256 of exactly that
  byte set (the miss hashes the same `whole=false` view; a hit has a byte-identical
  version), so `w32_image_cache_source_identity` returns it as the fingerprint, with
  TimeDateStamp and SizeOfImage read from the cached headers and the file size = the view
  length, without hashing (tested equal to the snapshot path's values). The bytes that
  selected the shims stay the bytes bound as the EXE: ntdll now loads the EXE through
  `open_image` (`W32_LDR_HEADERS`), and the kernel binds the image path's first HEADERS to
  the retained entry (re-authorized as OPEN re-authorizes the retained snapshot), whose
  `W32_LDR_IMAGE|W32_LDR_CACHED` finds the seed view by that digest. A retained
  *snapshot* (non-cacheable EXE) answers `W32_STATUS_NOT_IMPLEMENTED`, which sends ntdll to
  `W32_LDR_OPEN` and binds the snapshot exactly as before. A `W32_LDR_OPEN` of the image
  path while an entry is retained binds the file only if its version is still the
  entry's (`-EIO` otherwise: never different bytes from those that selected the shims).
  The one-shot rule is unchanged: after binding, the fingerprint fails as after the
  snapshot's OPEN, and later opens of the path are ordinary.
- **Cost now.** First launch: one read, one SHA-256 of the EXE (was: one read, one hash at
  the seed map, one copy into the process, one hash for the fingerprint, one hash at
  `W32_LDR_IMAGE`). Later launches of an unchanged EXE: no read, no hash, no copy. The
  `[win32] loader` record counts the EXE as a hit or a miss (`hit=1` now means neither
  the EXE nor any DLL was read).
- Win16 hosts (`win16host.exe` for an NE) and the IS5 bootstrap keep the snapshot path.

### 2. Search-order lookups (directive item 2)

- **Order unchanged.** `sdk/win32/ldr/loader.c` `locate()` keeps its order (builtins,
  then application or altered directory, current, system, Windows directories, `PATH`),
  which is the Windows 9x order above; CreateProcess keeps its search. Nothing is skipped:
  only the filesystem answer to a probe is remembered.
- **Negative rows** (`posixpath.c`, 64 rows): a failed component lookup of an image
  search probe (`px_resolve_image_as_locked`, used by `file_image_key_as`, i.e. every
  `W32_LDR_HEADERS` and every exec open) records "no entry NAME in directory D". A later
  probe of the same name in D answers ENOENT without the FAT directory scan. Rows cache
  no authority: the walk still checks TRAVERSE on every component before reaching the
  row (same result, same checks). Ordinary resolutions neither use nor create rows.
- **Positive answers** keep the existing per-component rows (fx-is5hl,
  `PX_LOOKUP_ROWS`), fenced by the volume mutation sequence, and the image cache entry
  itself (keyed by content version) serves a found candidate without reading. Positive
  rows were not moved to directory generations: a positive hit hands out a node whose
  entry metadata (size, first cluster, times) must be current, and attribute or time
  updates do not record f3-51c changes.
- **Invalidation by directory change generation.** `vfs_directory_generation(v, vol,
  dir)` is the largest f3-51c change sequence of any location in the directory, or the
  change floor. A create records its new slot, a rename both slots, an unlink and a
  write their slot; evicted records raise the floor and volume expiry or raw changes
  raise it too, so the value never decreases and grows with every change in the
  directory. The FAT32 root is the same directory whether spelled 0 or its cluster.
  A row is valid only while that generation, the lookup epoch, the media generation,
  the block-cache epoch and the drive attachment generation are unchanged.
- **Changes in flight.** FAT namespace changes run under the drive's writer turn
  (`vfs_fat_transaction_locked` takes it for every mutation) and record their change
  before they finish; a transaction records it before its entry becomes visible. Rows
  are therefore taken and used only while no writer turn or mutation guard is held on
  the drive: a finished change is always in the generation, and a change in flight is
  never hidden.
- Read-only (CD/ISO), network and logical volumes keep resolving every probe.

### 3. Lead decisions (directive item 3)

- Idle budget `min(32 MiB, usable/8)` and idle pages counted as shared image pages:
  unchanged (EXE entries use the same budget and the same reclaim order).
- `VFS_VERSION_PINS` 88: measured with the vfs.c scan loops (host i686 build, all
  watches live on one volume, worst case), cycles per call:

  | scan | 24 pins | 88 pins |
  | --- | --- | --- |
  | `change_record` (every FAT change) | 83 | 256 |
  | `change_generation`, not found (every version check) | 254 | 420 |
  | `vfs_directory_generation` (every image-search probe) | 287 | 501 |

  +173 cycles per FAT change is about 0.2 us on the 1 GHz Pentium III-M, against a
  FAT change that publishes at least one cache sector; no cost worth an indexed watch.
  88 is kept.

### 4. `tests.host.security.test_credentials` (directive item 4)

Test drift, not a production regression. `credentials_test.c:457` expected `-EAGAIN`
when every session slot holds a DEAD record still referenced by an ordinary holder.
Commit `4d3bc8125` (sessionr3 review fixes: "no slot reserve (EBUSY for referenced DEAD
records, ENOSPC only for leftovers)") changed `session_reserve` to the admission rule of
`user-security-kernel.md` "Forced session end" item 5 (EBUSY, LOGON retries; ENOSPC only
for leftovers), without updating this check or the CREATE paragraph of the same document,
which still said "exhaustion returns EAGAIN". The check now expects `-EBUSY`, and the
CREATE paragraph states the item-5 rule (EAGAIN remains only for session-id exhaustion,
`session_high_water == UINT32_MAX`).
