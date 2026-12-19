# fx-fatchain: live FAT chains that ended in free entries

## Event

Trial boot 193 (package upd14i, head f3f4aa762). During a Half-Life save, C:
went read-only with `[storage] readonly reason=write_chain file=c0a0b.HL1
cluster=0`. A second record named `file=SAVE`, and pager growth then failed
with `result=-30`. Swap growth had moved to cache-accepted reservations the
day before (fx-pagergrow 5ef2c753f, round 2 26631c78b).

## Cause

The bug is a lost update in the transactional FAT layer (`src/kernel/fs/fat.c`).

- `writesec` stores a sector image the caller computed from a read made
  under the writer turn. Its base is taken with `cache_peek` at that moment.
  The merging publication keeps every nibble where image != base as "ours"
  and takes the rest from the snapshot pinned at reservation (f1-89
  amendment 1).
- A metadata write-behind transaction publishes a four-sector chunk inside
  `writesec` when it reaches a fifth distinct sector (`cost>1 && limit>4`,
  fx-vcache 2026-11-27). That publication is a merging one, so it could give
  the writer turn up (`transaction_suspend`, f1-89 amendment 1, 2026-10-21).
- While the turn was given up, another writer published into the sector
  the caller had already read. After the resume, `writesec` stored the
  caller's stale bytes and took the new cache contents as the base. The next
  merge therefore treated the other writer's entries as changes of its own
  and wrote the stale values back (free, 0) into FAT copy 0. Copy 1 was read
  after the resume and stayed correct. The pager could then also claim the
  same cluster again.
- Since fx-pagergrow every 1 MiB pager step (256 clusters, three FAT sectors
  in each of two copies) is such a transaction. Each step reaches the chunk
  limit, and the steps run concurrently with program writes. Before that
  change the reservation was not written behind (limit 16), so the window
  was not reached.

The second record (`file=SAVE`) came from the same event. Transaction
retirement called `fat_revoke_write(source,...)`, which logged again with the
volume's own stale operation file: the directory the game had created
earlier. `storage_readonly_info` reported that wrong file as well.

The other FAT writers were checked:

| Writer | Result |
| --- | --- |
| `fat_bytes` | Re-reads under `nosuspend` |
| Cold reads (`readsec`) | Re-read under the turn |
| `reclaim_checkpoint` and the post-publication suspension in `write_span` | Suspend with no image pending |
| Rename and the alias journal | Not suspendable |
| Truncate, extend and directory writes | Go through the same `writesec` and are covered by the same fix |
| Deploy package install | Uses VFS writes, covered by the same fix |
| Shutdown | Does not merge |

## Fix

- `writesec` never gives the writer turn up while it publishes a chunk
  before a shared (non-fill) image arrives (`nosuspend` around the call;
  `transaction_publish_images` and, since round 2, `transaction_suspend`
  honour it). Holding the turn, the reservation waits as the non-merging and
  contended publications already do. Pin holders never wait for the turn.
  A chunk published before an owned data (fill) image still gives the turn
  up (round 2, below).
- `fat_revoke_adopt`: the owner of a transaction view or reader workspace
  takes over the view's record (reason, file, cluster) without logging it
  again. The klog format is unchanged.

## Volume reaction

These behaviours are kept and verified by `tests/host/fs/test_fatchain.c
readonly`:

- A chain that runs into a free entry revokes writes (`write_chain`, one
  record naming the file).
- After that, pager growth, appends, creates and commit return EROFS, with
  no further device writes from the FAT layer.
- `fat_unmount` returns EROFS at once (no hang) and never sets the clean bit.
- The next mount reports DIRTY, COPIES and CORRUPT.
- `boot_scandisk` (`src/kernel/fs/mount.c`) runs the ScanDisk engine with
  FIX before any write session, as Windows 98 runs ScanDisk after an
  improper shutdown.

Blocks the cache accepted before the revocation are still drained by the
cache writer; that is VCACHE's lazy write model.

The ScanDisk engine (`src/kernel/fs/scandisk.c`, `walk_chain`) ends a chain
at the first entry that is not a valid link (free included) and fixes the
size. It saves a cut-off live tail as `FOUND.nnn\FILEnnnn.CHK` and rewrites
the mirror from the active copy. `tests/host/fs/test_scandisk.py
test_chain_into_a_free_cluster_is_truncated_and_the_tail_saved` covers FAT16
and FAT32, with the link zeroed in the active copy only and in both copies.

## Sources

- Windows 98 Resource Kit (the lead checkout's `build/rskt/`, not copied):
  - `wrkc10_1.htm`: real-mode ScanDisk runs at the next start after an
    improper shutdown.
  - `wrkc10_9.htm`: AutoScan.
  - `wrkc10_5.htm`: ScanDisk checks lost clusters and cross-linked files.
  - `wrkc27_3.htm`: lost allocation units are recovered as `.chk` files.
  - `wrkc10_6.htm`: FAT mirroring.
- [Microsoft KB Q71609, Errors Caused by Cross-Linked Files or Lost Clusters](https://techshelps.github.io/MSDN/KB/Source/win3x/q71609.htm).
- [Microsoft FAT specification (fatgen103)](https://download.microsoft.com/download/1/6/1/161ba512-40e2-4cc9-843a-923143f3456c/fatgen103.doc):
  0 marks a free cluster; FAT[1] ClnShutBitMask.

## Round 2: the same class elsewhere

Review r1 of the round 1 fix found the same lost-update class in
`allocate()` and asked for a complete audit.

### `allocate()` at its 256-claim barrier

`allocate()` read a candidate cluster's FAT entry (free), then, with 256
claims in the transaction (`FAT_TX_CLUSTERS`), ran `barrier()` and released
its claims. The barrier's merging publication can give the writer turn up.
Meanwhile another writer could take the same cluster, publish it and retire,
so its claim no longer excluded the cluster. `allocate()` then claimed the
cluster on the stale "free" value, overwrote the other file's entry and
linked it into its own chain: a cross-link.

The production path is `vfs_truncate` (SetEndOfFile/ftruncate) on a file
over 256 clusters (1 MiB on the T23's C:), through `fat_truncate` ->
`replace` -> `allocate`; `vfs_log_reserve` takes the same path. The
concurrent writer can be a save append or a pager step.

**Fix.** After the barrier the loop decides on the same cluster again
(`continue`): the FAT entry and `reclaim_held` are read again under the turn,
and the retry does not count against the scan budget, so a nearly full
volume is still scanned completely.

**Test.** `test_fatchain allocwin`: a 300-cluster file is truncated to 290
clusters while the guard's suspend callback appends to a save file.

| Tree | Result |
| --- | --- |
| Round 1 commit | `crosslinks=1 lost=7`; `fsck.fat`: "share clusters", cut at exactly 256 clusters |
| Round 2 with only this change reverted | Same failure |
| Round 2 | Pass: clean scan, `fsck.fat` clean, both files read back |

### The turn is held only before a shared image

Round 1 held the turn for every chunk publication inside `writesec`,
including pure data chunks. That disabled f1-89 amendment 1 item 4 for
streaming writes: a 1 MiB write yielded 6 times instead of 134.

Only an arriving shared image needs the turn. Its base is taken after the
publication, and the caller computed it from a read made under the turn. An
owned data (fill) image has no base and is never merged. After any
publication the transaction holds no image (`count=0`), so later reads come
from the cache.

`test_fatchain datayield` asserts at least 64 yields per 1 MiB
`FAT_TX_WRITE`:

| Tree | Yields per 1 MiB write |
| --- | --- |
| Round 1 | 6 (fails) |
| Round 2 | 133 |

### FAT12 entries split across two sectors

A FAT12 entry at offset 511 is read in two sectors. With no shared image
buffered, `readsec` could give the turn up on a cold second sector after the
first byte had been copied. The value then mixed bytes from before and after
another writer's publication. In `set_cluster_copies`, the write pass would
have stored the stale neighbour nibble back (cluster c-1's high nibble for an
odd c).

**Fix.** `fat_bytes` reads an entry that spans two sectors under
`nosuspend`.

**Exposure and test.** Every production `set_cluster` on a split entry
follows a read of the same entry, which leaves both sectors resident. The
window therefore needed an eviction in between, and no host test can drive
it through the public entry points. The FAT12 groups (`legacy-fat12-*`,
`fat12`, `publication-fat12`) pass.

### `transaction_suspend` refuses inside `nosuspend`

The invariant was kept by the two callers. It now also lives in
`transaction_suspend`, so a future call inside a `nosuspend` window cannot
give the turn up. Every caller that suspends uses the result (or the
`suspending` flag, which already excludes `nosuspend`) to decide whether to
resume.

### Audit: values read under the turn and used after a yield

The writer turn is given up only through `transaction_suspend`, and only by
the suspendable operations: WRITE, EXTEND, RESERVE, TRUNCATE, PUBLISH and
SET_METADATA. `transaction_guard_wait` (`vfs.c`) waits without giving the
turn up. These are the yield points:

| Yield point | When |
| --- | --- |
| Y1 `readsec` cold read | Every buffered image is fill (or none), the sector is not resident, no `nosuspend` |
| Y2 `reclaim_checkpoint` | After publishing; around the durability wait |
| Y3 `write_span` tick | After publication, no image held |
| Y4 `transaction_run` tick | After the final publication |
| Y5 `transaction_publish_images` | Reserve, guard-busy retry, `cache_reservation_wait`, durable waits; reached through `barrier()` (so `publication_stage`, `update`, `hints`, `release_chain`, `allocate`, `zero_chain`), `writesec` chunks and Y2–Y4 |

Every value read before one of these points and used after it:

| Site | Value held across the yield | Verdict |
| --- | --- | --- |
| `allocate` | Candidate cluster's FAT entry and `reclaim_held`, across the 256-claim barrier | **Lost update: fixed in round 2** (re-decided) |
| `allocate` | `tail` (own published cluster), `*first`, `found` | Safe: own chain, excluded by the FAT once published; `set_cluster` re-reads the sector |
| `allocate`, `write_span_phases` | `start` (free-cluster hint) for `hint_advance` | Benign: advisory; `hint_further` keeps the further hint; the allocator re-checks the FAT and the claim sets |
| `allocate`, `write_span_phases` | Free-count preflight | Safe: the view's count is rebased on resume (`transaction_rebase`); a shortfall ends in ENOSPC after releasing the partial chain |
| `writesec` chunk | Caller's image of the arriving shared sector, base taken after the publication | **Lost update: fixed in round 1** (`nosuspend` before a shared image) |
| `writesec` chunk | Arriving fill image | Safe: no base, never merged; images already buffered keep bases taken under the turn and are merged |
| `fat_bytes` | Two-sector FAT12 entry (read pass of `set_cluster_copies`, `get_copy`) | **Torn or stale neighbour: fixed in round 2** (one turn) |
| `fat_bytes` | Read-modify-write of one sector | Safe: write pass under `nosuspend` (round 1 and before) |
| `write_free` | Entry read by `link_next`, then claimed | Safe: no yield between the read and `transaction_cluster`; after Y2 the scan restarts from the hint with the held sector dropped |
| `write_span_phases` | `selected[]` claims across the data phase and barriers | Safe: claims stay in the claim set until retirement (`cluster_reserved`) |
| `write_span_phases`, `replace` | Own chain (`tail`, `count`, cursor runs, old chain) across Y1, data chunks and barriers | Safe: identity claim; chain generation stamps |
| `replace` | New chain after `allocate` | Safe: published, detached, excluded by the FAT |
| `update` | Directory sector | Safe: `dir_write` re-reads the sector (and re-walks the directory chain) right before `writesec`; only our own slot's bytes come from `dir_read`; the open-unlinked path re-validates the target under the guard |
| `hints_write` | FSInfo sector, free count, hint | Safe: read after any yield; the merge regenerates the FSInfo values from the rebased view |
| `release_chain`, `fat_publish_reserved` | Own chain links | Safe: own chain; `set_cluster` re-reads |
| `set_clean_copy_durable` (`quiet_redirty`) | FAT[1] | Safe: read per copy just before the write pass under `nosuspend` |
| `link_next` held sector | 512-byte FAT copy across calls | Safe: `allocate` drops it before claims and barriers, `write_free` after every claim; in walks the only yield inside is `readsec`, which refreshes it |
| `finish_mirrors`, `finish_delete`, `reclaim_tail` | Mirror intent, deletion cursor | Not reachable: logical (DOS private) volumes only, and transactions refuse logical devices |
| Y3, Y4 | Nothing but completion and retirement checks (sequence, target identity) | Safe |

Cache side (`src/kernel/fs/cache.c`):

- `cache_reserve` snapshots a slot only after pinning it. The resident path
  pins the whole set at once.
- `write_cached` waits for `b->pins`, so a pinned snapshot is still current
  at `cache_publish`.
- `cache_reserve_ordered` releases and reserves again on EAGAIN, which takes
  new snapshots.
- `transaction_merge` runs after every resume, against those snapshots.
- `phase_publish` patches the ordered prefixes with the delta between the
  pinned bytes and the image.

The cache keeps no value of its own across a yield.

## Tests

`scripts/test/host_fs_tests.sh --fatchain` (group `fatchain` in the full
run) has five parts:

- **Interleave (deterministic).** The pager guard's suspend callback runs a
  save append on another thread. Without the fix it fails with copy 0
  corrupt, copy 1 intact, divergent copies and lost clusters. With the fix
  it passes.
- **Stress.** Pager growth (`pagefile_backend.grow`, with and without
  shrink) runs against Half-Life style saves with device jitter. Without the
  fix it failed 6 of 6 seeds; with the fix it passes 6 of 6.
- **Read-only reaction.** Checks the behaviour described under "Volume
  reaction", including the ScanDisk repair.
- **Allocwin (deterministic, round 2).** A truncate over 256 clusters against
  a save append at `allocate()`'s barrier. Without the fix the two files share
  clusters.
- **Datayield (round 2).** A 1 MiB data write still gives the writer turn up
  at least 64 times (133 measured; 6 with round 1's blanket hold).
