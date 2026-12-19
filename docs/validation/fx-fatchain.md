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
  (`nosuspend` around the call; `transaction_publish_images` honours it).
  Holding the turn, the reservation waits as the non-merging and contended
  publications already do. Pin holders never wait for the turn.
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

## Tests

`scripts/test/host_fs_tests.sh --fatchain` (group `fatchain` in the full
run) has three parts:

- **Interleave (deterministic).** The pager guard's suspend callback runs a
  save append on another thread. Without the fix it fails with copy 0
  corrupt, copy 1 intact, divergent copies and lost clusters. With the fix
  it passes.
- **Stress.** Pager growth (`pagefile_backend.grow`, with and without
  shrink) runs against Half-Life style saves with device jitter. Without the
  fix it failed 6 of 6 seeds; with the fix it passes 6 of 6.
- **Read-only reaction.** Checks the behaviour described under "Volume
  reaction", including the ScanDisk repair.
