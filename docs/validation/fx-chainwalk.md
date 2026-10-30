# fx-chainwalk validation: FAT runs shared by an identity's descriptions

Directive: `docs/directives/fx-chainwalk.md`. Round 1, implemented by the lead on 2026-10-30.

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

## Open (round 2)

- **DOS reopen.** The legacy DOS/IFS tables (`vfs_node`) match a node only while it is open, so a DOS reopen still learns from the start.
- **Fragmented files.** A file with more irregular extents than eight runs needs bounded checkpoints, so that a random read walks at most a fixed distance after a reopen.
