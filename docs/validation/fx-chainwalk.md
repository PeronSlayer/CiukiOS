# fx-chainwalk validation: FAT runs shared by an identity's descriptions

Directive: `docs/directives/fx-chainwalk.md` (in git history). Round 1, implemented by the lead on 2026-10-30.

## Evidence

- **Real hardware.** Every Win32 read of `Q3ADemo.exe` (46 MB, 4 KiB clusters) on the real-hardware trial of image `bfb587cd` walked 11,452–11,940 FAT entries: the whole chain, from its first cluster. Each read took 160–340 ms. Over the session the setup used 140 s of kernel time against 26 s of user time.
- **QEMU.** The same signature reproduces in acceptance run `041a3c98` (`acc-quake3`, failed), with 301 such reads.

## Cause

fx-chaincache keeps up to eight verified runs in each open file description (`struct file_description.fat_cursor`), and a description starts empty. The `px_node` of a named identity, however, survives close until unmount: "Named identities survive close until mount teardown" in `posixpath.c`. A re-lookup therefore reuses the node and its chain generation.

Nothing resets a description's cursor except its allocation. A reader that opens, seeks, reads and closes per access therefore never benefits from runs learned before, and walks from the first cluster on every access. The Quake III Demo setup reads its archive this way.

## Other systems

- **Linux VFAT** keeps a small LRU of (file cluster, disk cluster, contiguous count) entries per inode, so it survives reopen while the inode lives: `fat_cache_lookup` and `fat_get_cluster` in [fs/fat/cache.c](https://github.com/torvalds/linux/blob/master/fs/fat/cache.c), `FAT_MAX_CACHE` 8.
- **FreeDOS** keeps `f_cluster` and `f_cluster_offset` per open file: [kernel/fatfs.c](https://github.com/FDOS/kernel/blob/master/kernel/fatfs.c), `map_cluster`.
- **Windows 98 VFAT** keeps per-open position state (fx-chaincache's research).

CiukiOS's equivalent of the inode is the `px_node`.

## Decision and design

- **Storage.** `struct px_node` holds a pointer to one shared `struct fat_cursor`, the same eight verified runs fx-chaincache defines. It is allocated only after a reader verified at least `FAT_SHARE_CLUSTERS` (64) clusters of the chain, and freed with the node in `node_forget()` and `files_detach()`.
- **Size.** A pointer keeps `sizeof(struct px_node)` at 1,012 bytes on i686, inside the 1,024-byte kheap class. Embedding the cursor would have made it 1,156 bytes, the 2,048-byte class, for every named node.
- **Read path.** `description_io_locked()`, used by native read/pread, Win32 ReadFile and the section endpoint, does two things under the namespace lock:
  - before a FAT read, it imports the shared runs into the description's cursor;
  - afterwards, it merges the description's runs back.

  Neither step runs while another thread reads the same description unlocked (`io_active`).
- **Merging.** `fat_cursor_share()` adopts the source into an empty cursor, or merges its valid runs into a retained one through fx-chaincache's own `cursor_record()`, keeping the target's position.
- **Stale runs.** Both sides are validated against the entry's chain generation, so runs of a retired chain (COW truncate, extension, relocation) are never followed.
- **Unchanged.** No on-disk state, wire format or ABI changes. Writes are unchanged.

## Measurements (host, `tests/host/fs/chaincache.py`)

The fixture is an 18,276,119-byte file with 4 KiB clusters, five layouts.

| Path | Peer open, 28 B read at the end | 48 open, read, close cycles, max steps |
| --- | --- | --- |
| native read, native pread, Win32 ReadFile (contiguous, three-runs, interleaved, reverse) | 0 steps (was 4,461) | 0 |
| native and Win32 (`irregular`: more extents than eight runs) | 0 for the peer | 4,449 |
| DOS 3Fh and unified IFS (legacy tables) | 4,461, unchanged | 4,461 |

The cold-read evidence checks (Win32 owned counters, two native descriptions with overwrite and COW truncate/extend) now first discard the shared runs. A new check opens a fresh description after the COW truncate and extend. It requires that the shared runs carry the new generation and that the read returns the new bytes.

## Verification (2026-10-30, `nice -n 19`, leak detection on)

| Command | Result |
| --- | --- |
| `python3 -B tests/host/fs/chaincache.py` | PASS, five fixtures |
| `bash scripts/test/host_fs_tests.sh` | `SUMMARY filesystem: groups=68 failed=0` |
| `bash tests/host/dos/run_persistent_saves.sh` | PASS |
| `bash tests/host/dos/run_file_api.sh` | `groups=6 failed=0` |
| `bash tests/host/dos/run_unified_file.sh --deice` | `H57: groups=17 failed=0` |
| `python3 -B -m unittest tests.host.win32.test_kernel32` | OK, 17 tests |
| `python3 -B -m unittest tests.host.security.test_file_enforcement` | OK |
| `test_secure_gate`, `test_credentials`, `test_dos_identity` | OK |
| `test_app_gate.py`, `tests/host/font/test_font.py` | OK |
| `bash scripts/test/host_kernel_tests.sh --dosvm` | `dosvm: groups=19 failed=0` |
| `test_kernel_latency.py` | OK, 16 tests |
| `fdtable.c`, `posixpath.c`, `fat.c` with the canonical i686 kernel flags (`-Werror`, 4 KiB frame limit) | compile clean |

## Open after round 1 (closed by round 2, below)

- **DOS reopen.** The legacy DOS/IFS tables (`vfs_node`) match a node only while it is open, so a DOS reopen still learns from the start.
- **Fragmented files.** A file with more irregular extents than eight runs needs bounded checkpoints, so that a random read walks at most a fixed distance after a reopen.

# Round 2: legacy reopen and checkpoints

Implemented on 2026-10-30 in `wt/fx-chainwalk2` (the Beta integration line, which contains round 1). Scope: the lead note at the end of `docs/directives/fx-chainwalk.md` (in git history).

## Sources

- **Linux VFAT**, [fs/fat/cache.c](https://github.com/torvalds/linux/blob/master/fs/fat/cache.c):
  - `struct fat_cache` holds a file cluster, a disk cluster and a contiguous count. Each inode keeps at most `FAT_MAX_CACHE` (8) of them in an LRU list.
  - `fat_cache_lookup` returns the nearest entry at or before the target. `fat_get_cluster` walks on from there and adds the run it walked.
  - Invalidation increments the inode's `cache_valid_id`. A pending add that carries the old id is dropped.
  - The entries live as long as the inode stays in the inode cache, so they survive close and reopen.
  - There are no checkpoints. On a file with more fragments than eight runs, a walk starts from the nearest of the eight runs, bounded only by the loop limit `s_maxbytes >> cluster_bits`.
- **FreeDOS**, [kernel/fatfs.c](https://github.com/FDOS/kernel/blob/master/kernel/fatfs.c), `map_cluster`:
  - `f_cluster` and `f_cluster_offset` belong to the open file (the f_node mirrors the SFT).
  - A target before `f_cluster_offset` restarts from the directory entry's start cluster. A target after it walks forward with `next_cluster`.
  - `dos_open` sets `f_offset` and `f_cluster_offset` to 0 and `f_cluster` to the start cluster. Nothing survives close.
- **Windows 98 VFAT.** Nothing published specifies how VFAT positions inside a cluster chain.
  - The Windows 98 Resource Kit, chapter 28 ("File System Architecture", `build/rskt/wrkc28_5.htm`), describes VCACHE. It caches disk blocks, FAT sectors included, so a chain step is a memory lookup. It defines no run or position cache.
  - The archived Microsoft article [Locating the File System Properties sheet](https://learn.microsoft.com/en-us/previous-versions/cc751391(v=technet.10)) (Cobb Group, *Inside Microsoft Windows 95*, February 1997) documents VFAT's `PathCache` and `NameCache`. These are bounded, volume-wide caches of recently accessed folders and files that outlive any open: 32 folders and 677 files (about 10 KB) for "Desktop computer", and 64 folders and 2,729 files for "Network server". They are the precedent for keeping bounded per-file state across opens. They are not a cluster map.
- **FatFs fast seek**, [f_lseek](http://elm-chan.org/fsw/ff/doc/lseek.html):
  - A cluster link map table (CLMT) avoids FAT access on backward and long seeks.
  - It needs `(fragments + 1) * 2` DWORDs, so its size grows with fragmentation. A table that is too small fails with `FR_NOT_ENOUGH_CORE`. The file cannot be expanded while the table is in use.
  - It is the prior art for a per-file link map. CiukiOS bounds the memory instead, by sampling every 2^shift-th cluster.
- **This repository.** `image_fat()` (`src/kernel/proc/fdtable.c`) already accepts an image snapshot only if four things are unchanged after the read: the first cluster, the size, the chain generation and `vfs_change_generation()`. Round 2 uses the same proof for a record that outlives its open.

## Cause (legacy reopen)

- **The legacy node is gone after close.** A DOS 3Fh or unified IFS open (`open_claim`, `src/kernel/fs/vfs.c`) matches a `vfs_node` only while that node is open (`node_find`). Close clears the node (`release_description`). The next open decodes the directory entry again.
- **The new copy cannot reuse old runs.** `decode_entry` stamps every decoded copy with a fresh chain generation ("a fresh copy never adopts an older cursor"). Even an identical chain therefore never matches runs learned under the previous copy.
- **The px_node does not help DOS.** A legacy open never creates a `px_node`; `px_legacy_share` only looks one up. A DOS-only workload, such as Warcraft II inside a DOS VM, has no px_node at all. Its node may also live on the VM's private logical volume, which has its own `struct vfs`.

## Decision 1: a bounded legacy chain table

- **Storage.** `struct vfs` holds `chains[VFS_CHAINS]` (8) pointers to `struct vfs_chain` records, allocated on demand (196 bytes on i686, the 256-byte kheap class).
  - Each record is keyed by volume, mount (`identity_generation`: attach epoch and media generation) and the owning entry's location (parent, index).
  - It holds a `struct fat_share`: the eight runs, an optional checkpoint table and a recency stamp.
  - The least recently used record is reused.
- **Proof before use** (`chain_owner`, `chain_find`). A record is used only while all of the following hold:
  - the node's `vfs_file_identity` is valid and linked, belongs to the same mount and still owns that location (no unlink or rename moved it);
  - the location's write generation (`change_generation`) is the recorded one. `identity_change` advances it on every write, truncate, rename (both ends) and unlink;
  - the first cluster and the size are the recorded ones. COW relocation changes the first cluster; extension and DOS shrink change the size. The prefix within the size is unchanged by every other chain operation; `fat_publish_reserved` only cuts clusters past the size.

  The record is then rebound to the node's fresh chain generation (`fat_share_restamp`). A record that fails the proof is freed.
- **Read path** (`read_impl`, which serves the DOS file API and the unified IFS).
  - Under the namespace lock, after admission, `chain_import` copies the record's runs into the description's cursor, plus the checkpoint nearest before the read.
  - After the unlocked read, `chain_merge` merges the cursor back, again under the lock, and stores the location's current proof. Only a successful read on a live mount whose identity still owns the location is merged.
  - A record is created once a reader verified `FAT_SHARE_CLUSTERS` (64) clusters, or after it walked with a lent checkpoint table.
- **Forgetting** (`vfs_chain_forget`, namespace lock held):
  - `vfs_identity_expire`, which covers detach, media loss, raw-change notification and a failed remount;
  - `vfs_destroy`;
  - a DOS VM's raw BIOS sector write to its private volume (`dos_file_volume.c`, `volume_raw`): such a write can relink chains without any change record, and the comment "FAT has no private chain cache" there now names this table;
  - every defragmentation step that moved a chain (`storage_defrag`): `defrag_move` records no location change;
  - the boot ScanDisk remount (`remount_from_disk`), which keeps the identity epochs after the checker rewrote the FAT.

  Raw disk leases on the main storage detach their volumes first (`detach_locked`), so the mount key and the expiry already retire the records.
- **Rejected options.**
  - Attaching the runs to the `px_node`: pure DOS workloads have none.
  - Attaching them to the `vfs_file_identity`: closed identity slots are recycled lowest-index first and get a new serial, so a DOS program that alternates files would lose them at once.
  - Keying a per-volume cache by chain generation alone: generations are per decoded copy, so a reopen never matches; the location's write generation is what makes the key valid across copies.
- **Two stores.** The px_node shares (round 1) and the legacy table stay separate. A file read by both Win32 and DOS learns its chain once in each.

## Decision 2: bounded checkpoints

- **Table.** `struct fat_points` (`src/kernel/fs/fat.h`) holds the cluster at every 2^shift-th file cluster index; zero means not verified yet. It is bound to the first cluster, the chain generation and the entry size (shift and count), so it retires with the runs.
  - shift is `FAT_POINT_SHIFT` (5, a 32-cluster stride) unless the chain needs more than `FAT_POINTS_MAX` (500) slots. Up to 16,000 clusters (62.5 MiB at 4 KiB clusters) the stride is 32. Beyond that it doubles as needed: for example 512 clusters for a 600 MB image.
  - The largest table is 2,020 bytes on i686, inside the 2 KiB kheap class (`_Static_assert` in `fat.c`).
- **Learning without shared state in unlocked code.**
  1. Before a read, `fat_share_import` adds the nearest valid checkpoint before the target to the reader's cursor as a one-cluster run.
  2. If the remaining walk is still one stride or more, the caller allocates an empty table bound to the chain and lends it to that read through its private `struct fat_volume` view (`fat_volume.points`, set only on `read_view` copies).
  3. `read_cluster` writes every checkpoint index its walk passes into it.
  4. After the read, under the owner's lock, `fat_share_merge` fills the shared table's empty slots from it. A share without a table adopts the lent table if it holds a checkpoint and the merged runs do not already cover the verified range (`runs_cover`). Otherwise the caller frees it.

  A contiguous or few-run file therefore never keeps a table: its cold read lends one, and the merge discards it.
- **Bound.** A read positions in fewer than 2^shift link decodes from a checkpoint once the walk to its region has happened. Every walk fills the checkpoints on its path.
  - `chain_steps` counts every FAT link decode (`fat_get_cluster`), so a read that spans k clusters of an irregular chain also decodes up to k links. That is inherent to reading noncontiguous data.
  - The first read of a region still walks from the nearest known position; that cold cost is unchanged.
- **Owners and memory.**
  - **px_node.** Round 1's `struct fat_cursor *runs` becomes `struct fat_share *runs` (160 bytes on i686, the 256-byte class), freed with the node (`node_runs_free`). At most `PX_SHARED_POINTS` (16) checkpoint tables exist per namespace; adopting a 17th frees the least recently used other one (`share_bound`).
  - **Legacy table.** At most one table per record: eight tables.
  - **Sizes on i686.** `struct px_node` stays 1,012 bytes (1,024-byte class), `struct file_description` 1,524, `struct vfs_description` 276 and `struct fat_cursor` 148. `struct vfs` grows by 40 bytes, to 138,352.
- **Readers covered.**
  - px: native read and pread, Win32 ReadFile and the section endpoint (`description_io_locked`), and now the executable image snapshot (`image_fat_read`), through `vfs_read_identity_lent_locked`. `vfs_read_identity_locked` keeps its signature and lends nothing.
  - legacy: DOS 3Fh and unified IFS (`read_impl`).

## Round 2 measurements (host, `tests/host/fs/chaincache.py`)

The fixture is round 1's: 18,276,119 bytes, 4 KiB clusters, five layouts. "Before" is round 1 (base `36ec71aad`); "after" is this change. A chain step is one FAT link decode.

| Path, layout | Measure | Before | After |
| --- | --- | ---: | ---: |
| DOS 3Fh, unified IFS; every layout but `irregular` | peer open, 28 B read at the end (`peer_learn`) | 4,461 | 0 |
| | 48 open/read/close cycles, max (`reopen_max`) | 4,461 | 0 |
| | 12 reopens after every handle closed (fresh entry decode), max | n/a | 0 |
| all five paths, `irregular` | `reopen_max` | 4,449 (native, Win32), 4,461 (DOS, IFS) | 28 |
| | reopens after every handle closed, max | n/a | 24 |
| | 240 random reads on one handle: max / 28-byte max | 4,166 / 4,166 | 35 / 31 |
| | 240 random reads on one handle: total | 327,196 | 3,939 |
| DOS 3Fh, unified IFS | reopen after an overwrite of the first 28 bytes | n/a | 4,461 (record retired), then 0 |

**Not changed.**
- The first cold read of a file per store (`learn=4461` for native read and for DOS 3Fh).
- Sequential reads (at most one step).
- Every contiguous, three-run, interleaved and reverse random-read figure (0).

**Model.** The real-hardware trial measured 11,452–11,940 steps in 160–340 ms, about 14–28.5 µs per step. On that basis:

| Case | Before | After |
| --- | --- | --- |
| DOS reopen read of the fixture | 62–127 ms | about 0 |
| Same, on the 46 MB Quake III archive (11,940 clusters) | 167–340 ms | 0 if it has eight extents or fewer; at most 31 positioning steps, under 1 ms, if irregular |
| Irregular random read | up to 119 ms | at most about 1 ms |

**Large-file reopen** (`test_cluster_cursor`, 27,336,704-byte game image, legacy path). A full sequential pass costs 6,673 FAT sector lookups cold and 0 on a reopen that imports the record.

**Shown failing on round 1.** The new test was run against an export of `HEAD` with only `chaincache_paths.c` replaced. It compiles there, without `FAT_POINT_SHIFT`, and fails at each new bound:
- `independent<=2` for DOS 3Fh (4,461 steps);
- the irregular random bound (random max 4,166);
- with that check skipped in the scratch copy only, `reopen_max<=POINT_WALK` (4,449).

## Round 2 tests

`tests/host/fs/chaincache_paths.c` asserts:
- **Shared reopens.** DOS 3Fh and unified IFS peer reopens of the 18 MB fixture walk at most 2 steps on the four regular layouts. That covers 48 open/read/close cycles and 12 reopens after every handle is closed.
- **Irregular layout.** On all five paths, reopens walk at most `1 << FAT_POINT_SHIFT` (32) steps. Random reads walk at most 32 steps (28 bytes) or 36 (up to 16 KiB).
- **Legacy retirement** (`legacy_generation_checks`). A native overwrite of the first 28 bytes with identical bytes retires the DOS and IFS records: the next reopen walks the whole chain (4,461 steps) and reads exact bytes. The reopen after that is warm again.
- **New chain** (`legacy_truncate_checks`). After `generation_checks`' COW truncate and extend, DOS and IFS read the new chain's bytes, so the 18 MB record was not adopted.

The file compiles against round 1 too, keyed on `FAT_POINT_SHIFT`, which is how its bounds were shown failing there.

Two existing tests changed:
- **`tests/host/fs/test_cluster_cursor.c`** (`sequential_reads`). Its linearity bound assumes every `vfs_open` of the same unchanged file is cold. Each measured pass now first forgets the legacy records (`vfs_chain_forget`). A warm reopen pass asserts `warm.lookups*10 <= cold.lookups` (measured: 0 against 6,673).
- **`tests/host/fs/wait_latency_test.c`**. The kernel-mode replay links `vfs.c` without a heap, and `vfs_destroy` now reaches `kfree`. The fixture defines `kmalloc` and `kfree` on the host's `malloc` and `free`.

## Round 2 verification (2026-10-30, `nice -n 19`, sequential)

No sanitizer setting was changed. Some runners set their own `ASAN_OPTIONS`; `host_fs_tests.sh` disables LeakSanitizer by its own policy. `chaincache.py` runs with LeakSanitizer on.

| Command | Result |
| --- | --- |
| `python3 -B tests/host/fs/chaincache.py` | PASS, five fixtures, LeakSanitizer on |
| `bash scripts/test/host_fs_tests.sh` | `SUMMARY filesystem: groups=68 failed=2`: `libsetup` and `artifacts`, both pre-existing (below); `cluster-cursor` `failures=0` |
| `bash tests/host/dos/run_persistent_saves.sh` | PASS |
| `bash tests/host/dos/run_file_api.sh` | `SUMMARY dos-file-api: groups=6 failed=0` |
| `bash tests/host/dos/run_unified_file.sh --deice` | `SUMMARY H57: groups=17 failed=0 checks_failed=0`, `dos-unified-file: groups=1 failed=0` |
| `python3 -B -m unittest tests.host.security.test_dos_identity` | OK, 4 tests (1 skipped by design: the fork cell needs `CIUKI_H06_FORK=1`) |
| `python3 -B -m unittest tests.host.win32.test_kernel32` | OK, 17 tests |
| `bash scripts/test/host_kernel_tests.sh --dosvm` | `SUMMARY dosvm: groups=19 failed=0` |
| `python3 -B -m unittest discover -s tests/host -p test_kernel_latency.py` | OK, 16 tests |
| `fat.c`, `vfs.c`, `fdtable.c`, `posixpath.c`, `mount.c`, `dos_file_volume.c` with the canonical i686 flags (`-Werror`, `-Wframe-larger-than=4096`) | compile clean |
| The 110 kernel units under `fs`, `proc`, `proc/win32`, `vm`, `core`, `drivers` and `probes` that depend on `fat.h`, `vfs.h` or `files.h` | compile clean |

**Pre-existing filesystem failures**, unrelated to this change:
- **`libsetup`** does not compile at `HEAD`. fx-rawdisk (`ec702ae25`) added a `const struct storage_caller *` argument to `storage_disk_open`, and `tests/host/libsetup_model.inc:140` still passes two arguments.
- **`artifacts`** fails as a consequence. The failed group leaves its 1 GiB sparse fixture `build/host/fs/libsetup/C/Optional/Too large.bin` behind. Without it `build/host/fs` holds 210,305,723 bytes, under the 260 MB limit.

## Open after round 2

- **px nodes after defragmentation** (pre-existing, found by inspection, not reproduced).
  - `storage_defrag` refuses only open descriptions, legacy nodes and busy identities.
  - A closed `px_node` keeps the entry of a file that `defrag_move` relocates, and `node_entry()` reuses a linked node without refreshing its entry.
  - A later native or Win32 open would follow the released chain, through the entry itself; round 1's shared runs follow the same stale entry.
  - The legacy table is forgotten on every move. The px side needs its own fix: refresh or retire the nodes of a moved entry.
- **Two stores.** px shares and legacy records learn separately, so a file read by both DOS and Win32 is learned once in each.
- **Cold walks.** The first walk to a region is still O(distance). Checkpoints bound every later read.
- **Large chains.** Above 16,000 clusters the stride grows (for example 512 for a 600 MB image), and the bound grows with it.
- **Untested purge paths.** No host test exercises the purge on a DOS VM raw sector write or on a defragmentation move; they are covered by code review only.
- **QEMU and real hardware.** Neither was run, by rule. The Quake III setup and the DOS reopen pattern still need the lead's acceptance run.

# Round 3: closed px nodes after chain moves outside the px path

Lead request of 2026-10-30, after round 2's finding: a defragmentation move left closed px nodes naming released clusters, and round 1's shared runs made it worse.

## Cause (reproduced)

- **Defragmentation checks only what is open.** `storage_defrag` (`src/kernel/fs/mount.c`) refuses a step only for these: open descriptions (`px_volume_busy`), open legacy nodes, busy identities and cwd pins.
- **Closed nodes keep their entry.** A named `px_node` survives close until unmount. `node_entry()` and `node_find()` reuse it by owning-entry location, without refreshing its entry.
- **The stale entry still validates.** After `defrag_move` relocates the file, the node still names the old first cluster, size and chain generation. Its shared runs validate against that generation. Even a move that kept the first cluster would pass the generation check.
- **Reproduced on the host.** On the round-2 code, the new test ran 3 moves (`FRAG.BIN`, `FILL.BIN`, `PAK0.PAK`). The node still named cluster 4 while the file had moved to cluster 198, and the shared runs were kept. The next file written (`REUSE.BIN`) took cluster 4, and the native reopen returned its bytes: `FAIL chaincache_paths.c:280: read_buffer[i]==frag_byte(at+i)`.

## Fix

- **`px_node.stale`.** The flag fits in the node's tail padding, so `sizeof(struct px_node)` stays 1,012 bytes on i686.
- **`px_volume_changed(vfs, volume)`** (`posixpath.c`, weak hook in `vfs_hooks.h`, namespace lock held).
  - Every node of the volume frees its shared runs and checkpoint table.
  - Every named node is marked stale if it is linked, not a mountpoint, unreferenced, not being written, not namespace-busy and without an open legacy node.
- **Refresh at lookup** (`node_entry`, before any open). A stale node takes the lookup's fresh decode, with a fresh chain generation. If a legacy node is open for that location, it takes the legacy copy instead, as a new node does.
  - It is never refreshed under a px operation that owns its entry (`writing`, `namespace_busy`).
  - `px_legacy_changed` also clears the flag, since it installs the current entry.
- **`px_volume_pinned(vfs, volume)`** (namespace lock held). True while a named file node of the volume is referenced, being written, namespace-busy or delete-pending. A pending delete releases the chain its node names, so a move under it would corrupt the volume.
- **`vfs_chains_pinned_locked` / `vfs_chains_moved_locked`** (`vfs.c`) are the seam for storage. `storage_defrag` refuses a step with `-FS_EBUSY` while the volume is pinned. After every move, it forgets the legacy chain records and calls `px_volume_changed`. The boot ScanDisk remount (`remount_from_disk`) does the same. `vfs_raw_changed` now notifies the px namespace too.
- **`BOOT.CFG`.** `storage_boot_cfg` rewrites it through direct FAT calls, and the truncate is a COW relocation. It now refuses with `-FS_EBUSY` while the file is open, either as a legacy node or as a referenced px node. After the rewrite it hands the new entry to `px_legacy_changed`, so a closed px node takes it.
- **Chain stamps.** `fat_mount` zeroes the volume, chain stamp included, but the two remounts that keep the identity epochs (`remount_from_disk` and `storage_boot_cfg`'s read-only gate) did not restore it. Restarting from zero could reissue a generation that a kept entry or cursor still holds, so both now keep the stamp.

## Audit: chain mutations outside the px path

| Path | Volume visible to a px namespace | Before round 3 | Now |
| --- | --- | --- | --- |
| Legacy table writes, truncates, extends, log publish, renames, deletes, attributes (`vfs.c`) | yes | `px_legacy_changed` updates the px node, open or closed: `node_find` matches by location regardless of references. Tested: a DOS 40h truncation updates the closed node without a lookup. | unchanged |
| Legacy journal writes (`vfs_journal_write`) | yes | no notification. The journal is reserved and DENY_ALL; `vfs_log_publish` notifies the published entry. | unchanged |
| Access-date stamp at a legacy open | yes | not notified. Metadata only; no chain change. | unchanged |
| DOS shrink continuation (`finish_shrink_locked`) | yes | the size publication at truncate time notifies; the later phases only reclaim clusters past the published size | unchanged |
| Defragmentation (`storage_defrag`, `defrag_move`) | yes | **stale** | refused while pinned; forget and refresh after every move |
| `BOOT.CFG` rewrite (`storage_boot_cfg`) | yes | **stale** (COW truncate) | refused while open; `px_legacy_changed` |
| Boot ScanDisk repair and remount (`remount_from_disk`) | yes, though it runs before any lookup | **stale** in principle | forget and refresh |
| Remounts that keep the identity epochs | yes | **chain stamps restarted from zero** | stamp kept |
| Raw-change notification (`vfs_raw_changed`, no callers today) | yes | identities expired only | px nodes refreshed too |
| Raw disk leases (`disklease.c`) | yes | volumes detached first (`px_volume_detached` unlinks every node) | unchanged |
| Removable media change and loss, volume detach | yes | detach unlinks the nodes; expiry forgets the records | unchanged |
| FAT32 conversion (`storage_convert`) | yes | detaches the volume first | unchanged |
| DOS VM raw BIOS sector writes (`dos_file_volume.c`) | no: the private `struct vfs` has no px namespace (`files_attach` is only for the storage, settings and probe namespaces) | open legacy nodes re-decoded | legacy records forgotten (round 2) |
| Game uninstall (`program_tree` on the image's inner volume) | no: a private, unattached volume | n/a | unchanged |
| Hardware check repair volume and scratch file (`hardware_check_storage.c`) | the repair volume is private; the scratch file gets reserved data writes only, with no chain change | n/a | unchanged |
| Kernel probes (`f2_probes_files.c`) | private fault volume | n/a | unchanged |

## Round 3 tests

- **`chaincache_paths.c`, `relocation_checks`.** It builds against round 2 through weak references, which is how it was shown failing there.
  1. Write two interleaved 96-cluster files. Read `FRAG.BIN` natively (shared runs learned), through Win32 and through DOS.
  2. Check the volume is pinned while `FRAG.BIN` is open, and not after close.
  3. Run `fat_defrag_step` through `VFS_IO` with `vfs_chains_moved_locked`, as `storage_defrag` does, over every fragmented file (3 moves).
  4. Write `REUSE.BIN`, which takes the released first cluster.
  5. Reopen natively, through Win32 and through DOS: every byte must come from the new location, the node must name the fresh first cluster and a new generation, and the shared runs must have been dropped at the move.
  6. Truncate the closed file through DOS 40h: the closed node takes the new size and generation without a lookup.
- **`test_maintenance_mount.c`, `defrag_notifications`.** Through the production `storage_defrag`, with the two px hooks defined by the test:
  - a pinned volume refuses the step (`-FS_EBUSY`, no move, no notification);
  - each of the 2 moves of two interleaved files notifies the namespace with the right volume;
  - the moved bytes are intact.
- **`test_storage.c`, `cfg_tests`.** `storage_boot_cfg`'s read-only remount keeps `chain_stamp`. With the restore disabled the check fails (`STORAGE line 499: s->volumes[2].fat.chain_stamp>=stamp`).

## Round 3 verification (2026-10-30, `nice -n 19`, sequential, no sanitizer setting changed)

| Command | Result |
| --- | --- |
| The 110 kernel units under `fs`, `proc`, `proc/win32`, `vm`, `core`, `drivers` and `probes` that depend on `fat.h`, `vfs.h`, `files.h` or `vfs_hooks.h`, with the canonical i686 flags (`-Werror`, `-Wframe-larger-than=4096`) | compile clean |
| `bash scripts/test/host_fs_tests.sh` | `SUMMARY filesystem: groups=68 failed=2`: `libsetup` and `artifacts`, pre-existing and fixed on the Beta line by `6af1ea275`. New: the defragmentation check (five fixtures), the defrag seam and the `BOOT.CFG` stamp check pass. |
| `python3 -B tests/host/fs/chaincache.py` | PASS, five fixtures, LeakSanitizer on |
| `bash tests/host/dos/run_persistent_saves.sh` | PASS |
| `bash tests/host/dos/run_file_api.sh` | `SUMMARY dos-file-api: groups=6 failed=0` |
| `bash tests/host/dos/run_unified_file.sh --deice` | `SUMMARY H57: groups=17 failed=0 checks_failed=0`; `dos-unified-file: groups=1 failed=0` |
| `python3 -B -m unittest tests.host.security.test_dos_identity` | OK, 4 tests (1 skipped by design) |
| `python3 -B -m unittest tests.host.win32.test_kernel32` | OK, 17 tests |
| `bash scripts/test/host_kernel_tests.sh --dosvm` | `SUMMARY dosvm: groups=19 failed=0` |
| `python3 -B -m unittest discover -s tests/host -p test_kernel_latency.py` | OK, 16 tests |

## Open after round 3

- **Referenced nodes.** A node that is referenced when chains move is not refreshed. Defragmentation therefore refuses while any named file is pinned. The boot ScanDisk remount runs before any lookup, and the raw-change notification has no callers today.
- **Moves drop every share.** A move forgets the shared runs of every node on the volume, not only those of the moved file: `defrag_move` does not report which entry it moved. Defragmentation is rare, and the next reads learn the runs again.
- **Legacy metadata.** The access-date stamp of a legacy open still does not reach a px node, which therefore shows an older access date. Chains are unaffected.
