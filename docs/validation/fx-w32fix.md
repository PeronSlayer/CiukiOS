# fx-w32fix: the first Win32 window of acc-desktop-cd

Directive: `docs/directives/fx-w32fix.md`. Evidence: the serial capture of `acc-desktop-cd` on
the integration image of c159308e5 (image a7530f8447db02dc), read in place from
`legacy/local/qemu-evidence/acc-desktop-cd-c159308e5-serial.log` (private, not copied).

## 1. What CDPLAYER.EXE waited for

- CDPLAYER (pid 12) is spawned at 74.6 s and reaches `stage=ready` at 76.8 s. Its client
  join (`W32R_CLIENT`) takes 468 ms with three w32srv storage barriers (76.91–76.94 s). At
  77.3 s it creates its main window (`hwnd=1 class=CiukiCDPlayer shown=0`).
- Its next window, `hwnd=2 class=Static`, appears only at 110.5 s. In between, the `[win32]
  activity` record shows `blocked_ms=27251` of 28,417 ms, longest call
  `IPCReceive…peer=6:w32srv`. w32srv logs `slow-rpc op=atom_add` at 559, 877, 2234, 3048 and
  2640 ms (one record a second at most), beside w32srv barriers of 248, 1826, 277 and 341 ms
  and `publication_retry task=w32srv#39 op=truncate`.
- `apps/desktop/cdplayer.c` calls `CreateWindowExA(0,"STATIC",…)` right after its main
  window. The class lookup runs `u32_controls_register` (`sdk/win32/user32/controls.c`),
  which registers user32's ten predefined classes: Button, Edit, Static, ListBox, ScrollBar,
  ComboBox, ComboLBox, `#32770`, `#32768` and MDICLIENT. Each `RegisterClassA` is one local
  `W32R_ATOM_ADD` (`sdk/win32/user32/windows.c`); `#32770` and `#32768` are integer atoms
  and touch nothing. That makes eight journaled atom requests, issued one after the other.
- `[win32] syscall-slow pid=6 … op=512 action=7` is `W32_SVC_WAIT`, w32srv's idle wait
  (`src/kernel/include/ciuki/w32_transport.h`), not a blocked request.

## 2. Why each atom_add cost a storage barrier

- `apps/w32srv/directory.c delta()` journals every atom change to `SERVICE.CRD`. It used
  `io.patch` while `journal_bytes>0` and `io.write` otherwise. `io.write` is posix_io.c's
  `open(O_WRONLY|O_CREAT|O_TRUNC)`.
- `save()`, the lazy checkpoint (dirty for 2000 ms), set `journal_bytes=0` after every
  checkpoint. So the first atom after each checkpoint truncated the non-empty journal.
- On FAT an `O_TRUNC` of a non-empty file goes through `fat_truncate` → `replace`
  (`src/kernel/fs/fat.c`). That publishes the allocation, the data, the directory entry, the
  chain release and FSInfo, each behind `barrier()`. Outside write-behind these barriers are
  durable cache barriers, which means device flushes.
- The checkpoint also rewrote its slot `SERVICE.CRS.<slot>` with `io.write` (another
  truncation), then ran its two fsyncs.
- Once each atom_add took more than 2 s, which happens when the disk is busy (registry#35
  barriers of 237 ms, 1764 ms and 426 ms in the same window), the checkpoint ran between
  every pair of adds. Every add then paid a journal truncation, and every checkpoint paid a
  slot truncation and two fsyncs, all on w32srv's single thread. That loop sustains itself:
  slow adds cause a checkpoint between adds, which causes truncations, which slow the adds.
- This contradicts the contract in `docs/design/execution-abi.md` (fx-q3resp amendment 1):
  atom deltas go "into the VFS cache, without fsync or barriers". The existing host test
  (`tests/host/win32/registry_test.c`, atom-journal) counted only fsyncs and slot writes. Its
  fake disk treats a truncating write as free, so it could not see the defect.

Host reproduction on the production FAT32/VFS (`tests/host/fs/test_w32srv_atoms.c`, the real
`directory.c` through posix_io.c's calls, device FLUSH commands counted):

| Step | Before (HEAD bf1afc778) | After |
| --- | ---: | ---: |
| CDPLAYER client join + 10 class atoms, checkpoint between each | 27 flushes, 9 truncating writes | 0, 0 |
| One lazy checkpoint of an existing slot | 11 flushes (5 outside the fsyncs) | 6 (the two fsyncs only) |
| First checkpoint creating `SERVICE.CRS.1` | 12 | 12 (FAT file creation, once per profile) |
| 5,120 atom changes in 40 bursts, checkpoint after each | 117 flushes, 39 truncations on requests | 0, 0 |
| `SERVICE.CRD` size after those 5,120 changes | 11,657 B | 69,167 B (bounded by compaction) |
| Window alloc + set + 1,100 HWND ids | 0 | 0 |

Per call: `open(O_TRUNC)` of a non-empty slot or journal costs 3–6 flushes, an fsync costs 3,
and in-place patches and appends cost none.

## 3. The ESRCH endpoint

- `[registry] lease refused check=query_peer fd=6 endpoint=26 error=-3` followed by `link
  retired check=lease endpoint=26` happens at 51.6 s, 23 s before CDPLAYER starts.
- `CIUKI_SECURITY_QUERY_PEER` answers `-ESRCH` when `channel_peer_live()` is false
  (`src/kernel/proc/channel.c`). That is the case once the client has closed its end
  (`c->open[peer]==0`), or its subject is no longer live.
- `rb_server_step` (`apps/registry/server.c`) checks every link's liveness before it
  receives. So an ordinary client disconnect is reported as "lease refused … -3" and then
  "link retired". Endpoint 26 is such a closed client link, not w32srv: w32srv's only REGISTRY
  link is its compat link, and the broker sees it as live while w32srv holds it.
- The second record, `endpoint=32` at about 62 s, is the desktop's `registry-daily` worker.
  Its daily backup request (`op=36`) took 5682 ms in the broker, past the client's 5 s RPC
  deadline (`sdk/libreg/transport.c`, `result=-110`). The worker closed its link, so the
  reply was refused.
- Neither record is on CDPLAYER's path. The log wording is misleading (see the report's
  decisions).

## 4. Fix

- `SERVICE.CRD` stays append-only across checkpoints. Replay already skips records at or
  below the loaded checkpoint, and sequence numbers keep rising across epochs. The existing
  first-record base check still detects a compacted journal whose checkpoint is unreadable.
- A successful checkpoint empties the journal only once it holds `WR_JOURNAL_COMPACT`
  (64 KiB, `apps/w32srv/registry.h`). It does so after the slot is durable, so no request
  ever truncates. If the truncation fails, `journal_bytes=0` makes the next delta rewrite the
  journal whole.
- An existing slot is rewritten in place (`io.patch` at offset 0), with the same write,
  fsync, marker, fsync order. `parse()` accepts a slot longer than its CRC-checked declared
  length; old exact-size slots parse as before. If an in-place write fails, the known size is
  forgotten and the retry creates the file.

## 5. Sources

- Microsoft Learn, "About Atom Tables"
  (https://learn.microsoft.com/en-us/windows/win32/dataxchg/about-atom-tables).
  `RegisterClass` adds entries to the user atom table. A global string atom "remains in the
  global atom table as long as its reference count is greater than zero, even after the
  application that placed it in the table terminates". User atom table entries last until the
  session ends. No disk storage is described.
- Microsoft Learn, GlobalAddAtom
  (https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-globaladdatoma),
  already cited by execution-abi.md.
- Wine 10.0 `server/atom.c`
  (https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/server/atom.c). The atom
  tables are `malloc`'d wineserver objects (`create_table`, `add_atom`), and the file has no
  file I/O.
- Windows 98 Resource Kit, local extraction `build/rskt`:
  - ch. 26 (`wrkc26_2.htm`): window and class data live in the USER/GDI heaps, which are
    memory.
  - ch. 31 (`wrkc31_4.htm`): the registry is written "after changed data has aged more than a
    few seconds, or when an application intentionally flushes the data".
  - ch. 10/28 (`wrkc10_6.htm`, `wrkc28_5.htm`): VCACHE write-behind caching.
- The CiukiOS FAT publication order (`src/kernel/fs/fat.c` `replace`, `release_chain`,
  `hints`), measured by the host test above.

## 6. Tests

- `tests/host/fs/test_w32srv_atoms.c`, group `w32srv-atoms` in `scripts/test/host_fs_tests.sh`:
  the scenario and the table above, process-crash recovery before and after compaction, and
  `fsck.fat` clean.
- `tests/host/win32/registry_test.c` atom-journal: the fake disk counts truncating writes, a
  patch may extend a slot, and patching a missing file fails as `open(O_WRONLY)` does. The
  eight-class interleave asserts no truncation and two fsyncs per checkpoint. It fails on the
  unfixed `directory.c` (`registry_test.c:692: d.truncations==truncations`).
