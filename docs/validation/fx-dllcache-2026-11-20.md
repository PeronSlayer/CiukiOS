# fx-dllcache: Win32 image cache (2026-11-20)

Directive `docs/directives/fx-dllcache.md`, lane `wt/dllcache` (base `805b401ce`).

## Problem

fx-w32first2 (item 4) found that every Win32 DLL load, the second launch of a
program included, did the whole work again: `W32_LDR_OPEN` read the file into a
kernel snapshot (`fdtable.c` `image_snapshot_open`) and copied it into the
process (`loader.c` `w32_loader_snapshot`), then `W32_LDR_IMAGE` read the copy
back and SHA-256-hashed all of it before finding (or seeding) the shared image
section by digest. The personality hashed `ntdll.dll` on every spawn the same
way. Image sections were shared between processes only while one of them still
mapped the image: after the last process exited, the next launch seeded again.

## Sources

- Windows 98 Resource Kit (owner's copy, `build/rskt/`):
  - ch. 28 "File System" (`wrkc28_5.htm`): VCACHE and the memory manager
    execute applications present in the cache directly out of the cache
    memory ("cache mapping"); the cache pool is dynamic and shrinks as
    applications need memory.
  - ch. 28 "Memory Paging" (`wrkc28_4.htm`): the upper 2 GB of every address
    space is shared (where Windows 98 keeps system DLLs).
  - ch. 26 "WinAlign and MapCache" (`wrkc26_10.htm`): restarting a program
    shortly after closing it runs much of it from the cache instead of the
    disk; mapped I/O out of the cache keeps one copy of the pages instead of
    two.
  - ch. 26 "Optimizing Paging" (`wrkc26_4.htm`): executables and memory-mapped
    files go through the cache, which is designed not to be overwhelmed by
    them; when the system pages a lot the cache shrinks automatically.
  - The directive cites ch. 31 for memory/VCACHE; ch. 31 of this kit is the
    Registry. The memory and cache material is in ch. 26 and 28 above.
- Wine 10.0 (GitHub mirror `wine-mirror/wine`, tag `wine-10.0`):
  `dlls/ntdll/unix/virtual.c` `map_image_into_view` relocates an image mapped
  away from its preferred base on the mapping side and records the new
  ImageBase in the mapped headers; `dlls/ntdll/loader.c` `perform_relocations`
  then computes `delta = module - OptionalHeader.ImageBase` and returns at once
  when they are equal. `server/mapping.c` `get_shared_file` identifies the same
  file by its fd identity (`is_same_file_fd`). (gitlab.winehq.org refused the
  automated fetch; the mirror was read instead.)
- Microsoft PE format, "The .reloc Section (Image Only)": base relocation
  block layout and the types the kernel applies (ABSOLUTE, HIGH, LOW, HIGHLOW,
  HIGHADJ), the same set `sdk/pe/pe.c` `relocations()` accepts.
- f0-42 resource contract (`docs/design/win98-class-resource-management.md`
  M1, M3): one physical count per shared page; reclaim order "unused
  speculative cache, then clean unpinned file/cache pages, then cold private
  pages"; bounded reclaim slices.
- f3-51c content versions (`src/kernel/fs/vfs.h` `struct vfs_file_version`):
  equal versions denote the same bytes for the session; the write generation
  of a location advances on every write, truncation, rename and unlink
  (`vfs.c` `identity_change` for `FAT_ID_WRITE/TRUNCATE/RENAME/UNLINK`), the
  mount generation on every attachment or media change; counter watches keep
  one location's generation exact.

## Decisions

1. **Key = content version, not path.** `struct file_image_key` (`files.h`):
   FAT: vfs, volume, mount generation, write generation, drive and its
   attachment generation, directory location (parent, index), first cluster,
   size, write date and time. Read-only volumes: the object id and size under
   the drive's attachment generation. Network files and devices have no key and
   keep the snapshot path (Windows keeps no cross-machine coherence for a
   remote file either; fx-bc-nw4). The digest computed once at the miss stays
   the section's content key (f5-04), so a cached image and a snapshot-loaded
   one with the same bytes share one section.
2. **Every load still resolves and authorizes.** `file_image_key_as` performs
   the image open's resolution, READ|EXEC policy check (sec-k03), share-mode
   and mandatory-lock checks without reading; only then is the cache consulted.
   The cache is never a grant: a denied, removed or renamed file fails exactly
   as with `W32_LDR_OPEN`.
3. **Invalidation.** A write, truncation, rename, unlink, dismount or media
   change changes the key: the old entry is never found again. Entries are
   swept (`file_image_key_current`) at every miss and every reclaim round and
   dropped once no load holds them; mapped views keep their (old) section, as a
   Windows process keeps the image it mapped. Each entry holds a VFS counter
   watch (`vfs_version_watch`, `VFS_VERSION_PINS` 24 → 88) so writes to 64
   other files cannot age its generation into the change floor (a full watch
   table only invalidates more, never less). A change during the miss's read is
   detected (the read's own version check, `image_fat`) and that load is
   served by `W32_LDR_OPEN`, nothing cached.
4. **Copy-on-write and relocation.** Views of cached sections are the same
   image views as before (`map_view` with copy-on-write). An image that cannot
   take its preferred base is relocated **once per base** by the kernel: a copy
   of the unrelocated section, relocated in place before any other view exists,
   with `OptionalHeader.ImageBase` rewritten to that base (Wine's convention).
   Up to four relocated variants per image are kept; the next process that finds
   the same base free maps the variant with no relocation work and no private
   copies. The ntdll loader reads ImageBase from the mapped headers before its
   checks, so a kernel-relocated image has no delta and is not relocated twice.
   Relocation data the user loader would refuse is left unapplied (the kernel
   validates the whole table first with the same rules), so the loader reports
   it exactly as before. Relocated sections are excluded from the digest lookup.
5. **Memory.** Section pages stay owned by the image (`MM_USER_SHARED`,
   counted once however many views map them, M1). Sections no process maps
   are idle cache: bounded by `min(32 MiB, usable/8)` (the C4 block-cache
   ceiling formula) at every lookup, least recently used first, and released
   first by the reclaim worker under pressure (M3 "unused cache first";
   `reclaim.c` `reclaim_pressure_round`, at most 8 entries or variants per
   round). Mapped sections are never touched by the cache's trimming. The
   cache table is 64 static entries (no heap growth).
6. **ABI** (`abi.h`, next free numbers after `W32_LDR_UNMAP` 3 and flag
   `W32_LDR_DATAFILE` 4): action `W32_LDR_HEADERS` = 4, flag `W32_LDR_CACHED`
   = 8. No new record or field: HEADERS uses the loader record's `path` in,
   `address`/`bytes` out (a private read-only snapshot of SizeOfHeaders bytes)
   and `source` out (the length OPEN would have returned). `W32_STATUS_NOT_IMPLEMENTED`
   means "not cacheable, use OPEN"; the ntdll client also falls back on
   `W32_STATUS_INVALID_PARAMETER` (a kernel without the action). The EXE keeps
   `W32_LDR_OPEN`, which binds the spawn's retained snapshot (the bytes that
   selected the shims).

## Integrity and security equivalence (directive item 2)

What the hash served before, and how each is kept:

| Before | Now |
| --- | --- |
| The SHA-256 identified the shared section's content (f5-04) | Computed once over exactly the bytes read at the miss, from the same kernel snapshot that seeds the section; stored in the section as before. A hit is only possible for a byte-identical version (decision 1); any change in between produces a different key. |
| Immutability between hash and seed (review-fixes-fx-launch: only private read-only snapshots were hashed) | The miss reads the file into the kernel's own snapshot (no user alias exists); hash and seed both read that snapshot. |
| READ\|EXEC authorization per load (sec-k03) | Unchanged: `file_image_key_as` on every HEADERS, before the cache is consulted. |
| Shim fingerprint (EXE hash, `W32_COMPAT`) | Unchanged: the EXE still loads through `W32_LDR_OPEN` and its retained spawn snapshot. |
| Builtin manifest (`BUILTIN.BIN` sha256 strings) | Never compared at run time (syntax only, `w32_builtin_validate`); unchanged. |
| System File Checker / Signature Verification (`apps/sysrecovery/sfc.c`, `sigverif.c`) | Hash files on disk themselves; independent of the loader; unchanged. |
| Kernel PE validation (`w32_pe_validate`) | At the miss on the file bytes; at every hit again on the cached headers before mapping. |

## Not changed (gaps)

- The EXE itself is still read by the native spawn path and hashed by its seed
  view (`w32_image_map` at spawn) and again by its `W32_LDR_IMAGE` (the
  retained snapshot): caching it needs the spawn path to carry the key and the
  shim fingerprint to take the cached digest.
- `locate()` still probes each search-path candidate with a full resolution
  (now without reading the file); a negative cache was not added.
- Win16 hosts and `W32_LDR_OPEN` users other than the DLL loader (SHIMS.INI,
  BUILTIN.BIN, IS5 stubs) are unchanged.

## Host evidence (lane wt/dllcache)

- `tests/host/win32/kernel_core_test.c` `test_image_cache` (production
  loader/sections/imagecache/personality code, modelled key provider):
  ntdll's seed view comes from the cache on the second spawn (no read, no
  hash; only the EXE's own seed is hashed); a DLL miss reads and hashes the
  file once and returns its 512 header bytes read-only; a hit after the last
  view went reads, hashes and seeds nothing (no new section or page); two
  processes share the frames and a copy-on-write write stays private; with
  0x10000000 reserved the image is relocated once (HIGHLOW site and mapped
  ImageBase rewritten), the next process maps the same relocated frames
  without relocating, EXACT is refused; held headers are released at process
  exit; a write gives a new version (old views keep the old image), removal
  and denial are refused although the image is cached, a change during the
  miss's read is not cached; under pressure only unmapped entries are
  trimmed, the budget evicts at the next lookup, a dismount invalidates every
  entry and releases its watch.
- `tests/host/win32/test_kernel_loader.py`
  `test_corpus_through_image_cache`: the 137-image corpus through the real
  ntdll loader with every DLL on `W32_LDR_HEADERS` + `W32_LDR_IMAGE|W32_LDR_CACHED`:
  137/137 identical outcomes to the snapshot path, 117 misses, 1 image
  relocated by the kernel and not relocated again by the loader; the cache
  empty and every page free at teardown.
- `tests/host/fs/test_cluster_cursor.c` `entry_versions`: the entry version
  equals the handle version, a watch keeps it current through 128 unrelated
  writes, a write or raw change invalidates it, a stale watch is refused.
