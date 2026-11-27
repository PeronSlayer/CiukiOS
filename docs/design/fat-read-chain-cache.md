# FAT read chain cache

The fx-chaincache directive requires bounded per-open-file positioning state.
The existing VFS descriptions, unified IFS handles (through their retained VFS
handle), DOS SFT handles, and native descriptions used by Win32 already retain
a `fat_cursor`. Seek cancels read-ahead, but preserves that cursor. The existing
`run0` hint only covers the leading contiguous run; random access after a
fragment can still retraverse thousands of resident FAT entries.

Primary sources checked before implementation:

- Microsoft Windows 98 Resource Kit, chapter 28, “File System Architecture”
  (`build/rskt/wrkc28_5.htm` in the lead's checkout): protected-mode IFS Manager,
  common VFAT access and dynamic caching. Chapter 10, “FAT32”
  (`wrkc10_1.htm`), describes cluster chains and 4 KiB clusters for small FAT32
  drives. This describes the shared filesystem model, rather than an NTVDM.
  The text does not specify a run-cache algorithm or its capacity.
- [FreeDOS upstream `map_cluster`](https://github.com/FDOS/kernel/blob/master/kernel/fatfs.c):
  `f_cluster`/`f_cluster_offset` survive calls through the SFT; forward seeks
  continue there and backward seeks reset to the first cluster. This establishes
  per-open position state, but alone does not bound backward random reads.
- [Linux FAT run cache](https://github.com/torvalds/linux/blob/master/fs/fat/cache.c):
  eight bounded contiguous-run entries, nearest preceding run lookup and
  generation-based invalidation. This is an algorithm reference, not a claim
  about VFAT internals. No upstream code is copied.

Decision: retain the existing per-open cursor and write semantics, and extend
read hints with eight verified constant-stride runs (128 bytes of run data).
Learn links only while actually decoding the FAT; never assume allocation is contiguous. Resolve within a known run by
arithmetic, otherwise walk from the nearest preceding known position. Every
hint belongs to the existing first-cluster/chain-generation pair. Remount and
media replacement must still fail existing identity checks before cursor use.
Read failures clear the cursor. Entries keep a compact write position. The
transaction cursor lives in its already allocated metadata page, retaining
both one-page contracts. No allocation or new failure/panic path is needed
by the cache itself.

The first visit to an unknown part of a chain necessarily verifies its links.
The first contiguous-only implementation still cost 12,686 FAT steps in an
H57 request over a cluster-interleaved backing file. Therefore a run stores
`index`, `cluster`, `count` and a signed `stride`. Each learned FAT link proves
its stride; matching successive links extend the run. Stride 1 covers normal
contiguous allocation, stride 2 covers interleaved allocation and negative
strides cover reverse allocation. Data transfer grouping still requires
`next == cluster + 1`, regardless of the cached stride. This extension is an
inference from verified link mappings, not an assertion about VFAT internals.

A bounded cache cannot guarantee constant random access to arbitrarily
fragmented files with more runs than its capacity. Tests distinguish initial
learning from subsequent reads and assert bounds on contiguous and few-run
files and regular interleaving, plus reverse mappings and correctness with
cache eviction under irregular fragmentation.

Read evidence counts actual FAT link decode attempts, including cache hits,
span traversal, read-ahead planning and nested backing-file reads. Nested
requests contribute their chain steps to the enclosing request when retired;
drive hold segments report their own counter deltas. Uncancellable legacy
reservation helpers retain the evidence frontier when starting a new hold;
suppressing cancellation must not include earlier work in that hold. The count
is also exposed to host observers, independent of the elapsed-time threshold for hold logging.
`vfs_chain_clusters_locked` is a separate full-chain allocation count for
`st_blocks`, not read positioning; its decodes are counted when nested in a
read request but its allocation semantics remain unchanged.

## Round 2: publication and evidence ownership

Amendment 1 retains the accepted eight-run design and fragmentation scope.
Rechecking the primary sources above confirms that FreeDOS retains per-open
position state and Linux invalidates cached mappings by generation. The
Resource Kit describes the common protected-mode VFAT/cache path, but does
not define failure recovery for CiukiOS's open-unlinked COW transactions.

Repository inspection found that `update()` skipped an unlinked entry while
`replace()` still reclaimed its chain. Decision: finish preceding buffered
publication, then publish the volatile replacement and generation under the
existing transaction guard, validating the original entry just as a directory
publication does. Update the transaction's original snapshot and sequence at
that point. A later cancellation or reclamation failure must retain this
already visible entry; success-only retirement cannot restore freed mappings.
This is CiukiOS transaction ordering, not an assertion about VFAT internals.

Each read-evidence scope owns its counters. After removing its request scope,
retirement merges child hits with saturation and child FAT steps once into
the parent, while keeping requested byte counts separate. Win32 retires its
owned evidence in that order too. A native identity read borrowing caller
evidence must not retire that same evidence a second time.
