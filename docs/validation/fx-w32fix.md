# fx-w32fix: the first Win32 window of acc-desktop-cd

Directive: `docs/directives/fx-w32fix.md` (in git history). Evidence: the serial capture of `acc-desktop-cd` on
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

## 7. Round 2 (lead decisions of 2026-11-22 13:04)

### 7.1 The directory checkpoint waits while requests flow (decision 1)

- `apps/w32srv/directory.c` `due()`: the checkpoint is due 2000 ms after the
  first unsaved change, postponed until `WR_DIRECTORY_QUIET` (2000 ms) after
  the last request, and at the latest `WR_DIRECTORY_CAP` (10 000 ms) after
  the first change. Every request counts: `wr_dispatch` records
  `request_at`, so window reads, messages and font requests hold the
  checkpoint off too, not only atom and window changes.
- A client's exit (`wr_exit`) no longer forces the checkpoint (w32srv's
  per-client disconnect) or the hive commits (the registry service's link
  close); see 7.2. Its window and local-atom removals wait for the lazy
  checkpoint. A crash before it leaves the dead client's windows and local
  atoms in the cache; the next server's `wr_reconcile` removes them because
  the process is not alive (tested).
- `tests/host/win32/registry_test.c` lazy-directory: a change a second with a
  read between them for 30 s costs 2 checkpoints, the former 2000 ms rule 10
  (computed in the same loop); a quiet gap then commits 2000 ms after the
  last request; the cap alone commits exactly 10 000 ms after the first
  change while requests keep coming every 500 ms.

### 7.2 Hive commits: in place, lazily, and kept for the session (decision 2)

**In place.** `apps/w32srv/storage.c wr_commit` rewrites an existing slot
`*.CRG.<slot>` from offset 0 with `io.patch` (same write, fsync, marker,
fsync order); `struct wr_hive.file_bytes[2]` records the slot sizes known
from the load and from earlier commits (zeroed when a profile is seeded from
the default-user template, whose files are not the profile's). A failed
in-place write forgets the size, so the retry creates the file. Every CRG
reader now takes the CRC-checked declared length as the record and ignores
later bytes:

| Reader | Change | Test (fails on HEAD) |
| --- | --- | --- |
| `apps/w32srv/storage.c valid()` | `n >= 40 + length`, CRC over `length`, parse `length` | `registry_test lifecycle` (hive_in_place), FAT replay below |
| `apps/sysrecovery/regcheck.c slot_valid()` | same | `tests/host/sysrecovery_test.c test_inplace_slot` (2 failures on HEAD) |
| `scripts/test/win32_inventory.py parse_hive()` | same, parses `data[40:40+length]` | `tests/host/test_win32_native_evidence.py test_hive_slot_longer_than_its_record` (HEAD returns None) |

A torn in-place write of the inactive slot leaves it invalid (its header or
CRC no longer matches), as the truncation did: the loader keeps the other
slot. The sampled torn-write test (`registry-tests faults`, 340 800 byte
positions and every fsync stage) passes.

FAT32 replay (`tests/host/fs/test_w32srv_atoms.c` hive_commits, production
`fat.c`/`vfs.c`, a hive of about 100 KiB of text (55 KiB after the last
commit's removals), device FLUSH commands counted):

| 11 commits of an existing slot | HEAD (O_TRUNC) | round 2 (in place) |
| --- | ---: | ---: |
| device flushes | 99 (9 per commit) | 66 (6 per commit) |
| flushes outside the two fsyncs | 33 | 0 |
| truncating writes | 11 | 0 |

The two commits that create `SYSTEM.CRG.0` and `.1` cost 12 and 10 flushes in
both (FAT file creation, once per hive).

**Lazily.** Measured with the production broker
(`tests/host/security/win32_broker_test.c` `w32fix_commit_cases`; HEAD figures
from the same test built with `-DW32FIX_HEAD` against HEAD's broker and
w32srv sources):

| Scenario | HEAD | round 2 |
| --- | ---: | ---: |
| console user's 5 programs (one link each), commits when their links close | 5 | 0 |
| ... commits by the lazy flush afterwards | 0 | 1 |
| another user's SSH session, 5 commands (one link each): commits during them | 5 | 0 |
| ... hive slot reads during them (reloads) | 12 | 4 (one load) |
| ... hive loaded after the commands / after the lazy flush | no / no | yes / yes |
| ... after logoff: commits, still loaded | 0, no | 0, no |
| truncating writes in the whole scenario | 8 | 0 |

So since fx-sshchk round 4 a logged-on user whose hive is a mount (an SSH
user, or a user demoted by a console logon) had it committed and unloaded
after every command and read back for the next one; and every link close of
any user (one per Win32 process, per Registry Checker call, per short-lived
tool) committed every dirty hive. The console user's own hive is the primary
hive and was never unloaded, but it was committed at every link close.

Fix:
- `wr_exit` commits nothing (see 7.1); the broker's `rb_disconnect` closes
  the link's handles only.
- A mount stays loaded while a logon session of its user is active:
  `rb_authority.session_live` (kernel `CIUKI_SECURITY_SESSION_QUERY`, which
  answers SYSTEM for every issued id, `docs/design/user-security-kernel.md`),
  asked at most once a second per mount while the answer is "active"; the
  sessions are noted from the user's links (`rb_disconnect`, `mount_user`)
  and from a demoted primary user (`rb_bind_hive`).
- An unused dirty mount is no longer committed by the request or link close
  that left it unused: `rb_tick`'s lazy flush commits it and then trims it.
  Under memory pressure (a load that ran out) unused mounts still go at once,
  committed first.

### 7.3 The registry service's disconnect log (decision 3)

`apps/registry/kernel_adapter.c peer()` no longer logs `-ESRCH` from
QUERY_PEER (the client closed its end or exited) as "lease refused";
`apps/registry/server.c` reports it as `[registry] link closed by client
endpoint=<n> pid=<pid>`, and a reply the client no longer waits for as
`[registry] reply dropped op=<op> endpoint=<n> pid=<pid>: client closed the
link`. Other errors and a changed peer are still "lease refused" / "link
retired".

### 7.4 Registry Checker backups as background jobs (decision 4)

The daily backup (`op=36`) took 5682 ms (acc-desktop-cd) and 6600 ms
(acc-hl-install) in the broker, past libreg's fixed 5 s RPC limit
(`sdk/libreg/transport.c`), so the desktop's `registry-daily` worker
reported `result=-110` while the broker went on and made the backup.
`struct reg_remote` (private header `sdk/libreg/transport.h`) gains
`deadline_ms` (0: `REG_RPC_DEADLINE_MS`, 5000); `apps/sysrecovery/regcheck.c
ask()` gives `RB_CHECKER_BACKUP` and `RB_CHECKER_DAILY` the background
deadline `REG_RPC_BACKGROUND_MS` (120 s). Their callers are background
workers (the desktop's daily and self-test workers, `scanreg /backup`) or the
Registry Checker/System Configuration tool's own request. The broker still
runs a backup inside one request; see the report's remaining gaps.

### 7.5 Sources (round 2)

- Windows 98 Resource Kit, local extraction `build/rskt`: ch. 31
  (`wrkc31_4.htm`): data is written to the registry "after changed data has
  aged more than a few seconds, or when an application intentionally flushes
  the data"; ch. 31 (`wrkc31_3.htm`): each user's profile carries its own
  HKEY_CURRENT_USER (User.dat), loaded at logon.
- Microsoft Learn, RegFlushKey
  (https://learn.microsoft.com/windows/win32/api/winreg/nf-winreg-regflushkey):
  the registry flushes modifications to disk at regular intervals of time;
  an explicit flush is expensive.
- Microsoft Learn, UnloadUserProfile
  (https://learn.microsoft.com/windows/win32/api/userenv/nf-userenv-unloaduserprofile):
  the call that unloads a user's profile and registry hive loaded by
  LoadUserProfile (logon); every handle into the hive must be closed first.
  The hive's lifetime is the logon's, not a connection's.
- `docs/design/user-security-kernel.md` (SESSION_QUERY) and
  `docs/design/ssh-admin.md` (REMOTE sessions in the same id space).

## 8. Round 3 (lead decisions of 2026-11-22 13:57)

Recorded 2026-11-22 14:53. Host evidence only; the lead runs the QEMU cases.

### 8.1 Hive commits wait while requests flow (decision 1)

`wr_lazy_due` (`apps/w32srv/registry.h`) is now the one rule for the window
directory's checkpoint and for every persistent hive (`wr_tick`,
`wr_hive_deadline`). A dirty hive commits 2000 ms after its first unsaved
change. While requests keep arriving it waits until 2000 ms after the last
one, and it commits at the latest 10 000 ms after the first change. In the
registry broker `rb_exchange` marks `wr_server.request_at` for every request:
native, Win32 and Registry Checker requests all count. Before this, native
requests did not count, and only `wr_dispatch` marked a Win32 request.

| Scenario (host) | HEAD rule | round 3 |
| --- | ---: | ---: |
| w32srv: a write a second, a read between, 24 s (`registry_test.c` `hive_flow`) | 8 commits | 2 (at the 10 s cap) + 1 after 2 s of quiet |
| broker: a Win32 HKCU write a second, a native read between, 24 s (`win32_broker_test.c` `w32fix_flow_cases`) | 8 commits | 2 + 1 |

The "HEAD rule" column counts the 2-second periods of the former rule along
the same request sequence. `hive_flow` built against HEAD's
`apps/w32srv/registry.c` fails at `registry_test.c:314` (a commit before the
cap). The broker case was not built against HEAD sources: the header
layouts differ.

### 8.2 Registry Checker backups from a memory copy, written by a worker (decision 2)

Before this round, a backup or daily backup ran inside one broker request.
That request did all of this on the broker's only thread:
- `wr_flush`: a write and two fsyncs per dirty hive;
- `collect`: both native roots read, both hive slot files read whole, two
  `stat` calls and a directory read;
- `local_list` twice: 100 `stat` probes and every existing archive read whole
  and CRC-checked each time;
- the oldest archive deleted, every collected file read again, and the new
  archive written and fsynced.

On the trial images this took 5682 ms (acc-desktop-cd) and 6600 ms
(acc-hl-install), and every other registry client waited behind it.

Now:
- **On the broker thread, between requests** (`rb_checker_begin` via
  `checker_request` in `apps/registry/broker.c`):
  - the request is checked (rights, comment);
  - the two native roots' committed texts are read (`root_text`, as the
    broker's own reader does);
  - the Win32 machine hive is copied from memory (`wr_hive_image`,
    `apps/w32srv/storage.c`). The copy is the committed slot record the hive
    stands for: a clean hive gives its committed record (same sequence and
    slot file); a dirty one gives the record its next commit would write
    (sequence + 1, the other slot);
  - nothing is written and nothing is committed.
- **On one worker thread** (`rc_capture_backup` / `rc_capture_daily`,
  `apps/sysrecovery/regcheck.c`): it reads BOOT.CFG, HWPROF.CFG and the
  settings `.cfg` files, builds the CRB, lists and rotates the backups, then
  writes and syncs the archive. It touches no broker state. It publishes
  `done` with release order, and the broker joins the thread before it reads
  the results.
- **The request** waits parked (`rb_exchange` returns -EINPROGRESS).
  `apps/registry/server.c` keeps its op and request id. At the start of each
  pass it answers what can proceed (`resume_parked`: `rb_parked_next`, then
  `rb_resume`). While a job runs, the service's wait is bounded at 50 ms
  (`RB_JOB_POLL_MS`).
- **Other Registry Checker requests** during a job:
  - LIST, BACKUP, DAILY, RESTORE and FIX queue behind the job in arrival
    order, because they use the backup directory;
  - STATUS is answered at once: it reads only the roots and RESTORE.PND,
    which the job never writes;
  - a second request on a parked link is refused by the kernel channel
    (send returns -16) before it reaches the server.
- **A requester that leaves**: the backup is still written and its reply is
  dropped (`requester=gone` in the log line).
- **An orderly stop** waits for the archive (`rb_checker_join` in
  `apps/registry/main.c`).
- **The log line** gains the two shares, for example `[registry] checker
  backup uid=1000 name=RB004.CRB result=0 snapshot_ms=0 write_ms=10`.
- The engine API for local callers (`rc_backup`, `rc_daily`, `rc_snapshot`)
  is unchanged. It now uses the same capture: the registry part first, then
  the files.

Host tests:
- `tests/host/security/registry_checker_test.c` `test_background_backup`
  (production broker, checker, engine and libreg on a fixture drive; the
  Win32 hive's slot files live in a fake store, so a backup's hive entry can
  only come from the broker's memory). The worker is held at a gate:
  - another link's RB_MACHINE_ID, a STATUS and a Win32 write are served;
  - the backup committed nothing (fake store write and sync counts are
    unchanged);
  - LIST and DAILY queue and are answered in order after the job;
  - the archive's hive entry (`SYSTEM.CRG.1`, sequence 2, valid header and
    text CRCs) holds the uncommitted value written before the copy and not
    the one written after;
  - a clean hive's entry equals the committed slot record byte for byte;
  - restoring that archive at the next start installs the slot;
  - a requester that leaves gets its backup written;
  - `rb_checker_join` finishes a running job.
- `tests/host/security/registry_adapter_test.c` `test_parked_reply` (real
  kernel channels and the production server, with a fake job seam):
  - three passes serve another link while the job runs, with a wait bound of
    at most 50 ms;
  - the parked request is answered by the next pass with its op and request
    id;
  - the parked link's second send gets -16;
  - a leaving requester's reply is dropped;
  - the existing `checker_request` helper now asserts that a backup is
    answered by the pass after the one that took it.

### 8.3 HKU hive unloaded after the lazy commit (decision 3)

Accepted by the lead; no change.

### 8.4 O_TRUNC audit of the app files (decision 4)

Cost model (section 2, measured on the production FAT32/VFS):
- an `O_TRUNC` of a non-empty file costs 3-6 device flushes;
- creating a file costs about 10-12;
- an in-place overwrite or an append costs none.

The audit covers every `O_TRUNC` in `apps/` (35 files) and every truncating
`fopen` mode (`"w"`, `"wb"`, `"w+b"`; 25 files). Exclusive modes (`"wx"`,
`"wbx"`) only create files.

**Rewritten often, changed.**
- `apps/libdeskui/recent.c` (the recent-documents list).
- How often: `du_recent_add` rewrites `recent.lst` for every document a
  program opens or saves. Before, it was `fopen("wb")` of the live file.
- Crash rule: a cache. Every line is validated (`du_recent_parse`), so a torn
  rewrite can only lose entries.
- Now: the file is overwritten in place without `O_TRUNC`. A shorter list
  leaves the rest of the file as blank lines, which the parser skips. The
  file only grows to its longest list (15 paths). A longer list extends it
  by appending.
- Test: `tests/host/desktop/keymap_test.c` (run by `test_accessories`
  `test_keymap_and_recent`) checks that the file keeps its size after a
  clear and after a shorter list, that it reads back exactly, and that it
  grows for longer paths. With HEAD's `recent.c` the test fails at
  `keymap_test.c:62`.

**Already write-new-then-rename** (the `O_TRUNC` or `"w"` applies to a
temporary or staging name created for this write; the live file is replaced
by rename). They stay, because an atomic replacement is the crash rule these
files need. Apps marked * are rewritten more than occasionally; the
decisions section of the report lists them for the lead.
- In the `O_TRUNC` list:
  - `accounts/recovery_boot.c:63`
  - `ciuknote/vfs.c:80` (Notepad save)
  - `control/components.c:198`
  - `desktop/wallpaper_io.c:153`
  - `dosbox/realmode.h:42`
  - `libprint/netprint.c:143`
  - `libprint/print.c:94`
  - `mail/session.c:240` *
  - `netshare/config.c:157`
  - `netshare/secrets.c:41`
  - `sysrecovery/bootcfg.c:75`
  - `sysrecovery/recovery_store.c:139`
  - `systools/schedtask_main.c:61`
  - `terminal/admin_users_native.c:355`
  - the area-test harness: `areatest/areatest_main.c:299,417,1004`,
    `desktop/areatest_desk.c:72`, `sshd/shell/areatest.c:62`
- In the `fopen` list:
  - `accessories/dcc_main.c:69`
  - `control/panel_geometry.h:32` *
  - `desktop/schedsvc.c:56` * (Task Scheduler state, fsynced)
  - `desktop/sound_storage.c:97`
  - `libdeskui/fileicon.c:1210` * (checksummed icon cache, saved by its
    worker after idle; overwritten in place since round 4, see below)
  - `mail/groups.c:82`, `mail/imap.c:271` *, `mail/ldap.c:247`
  - `music/playlist.c:132`
  - `netshare/daemon.c:156`, `netshare/ui.c:30`
  - `paint/paint.c:2278`
  - `serial/telnet_model.c:68`
  - `sysrecovery/vcm.c:72`

**Round 4 (lead decision 1, 2026-11-22): the frequent writers marked *.**
Each reason is the file's crash rule: what a cut write may cost.
- `libdeskui/fileicon.c` (the icon cache, `/Windows/ShellIconCache`):
  **changed, overwritten in place.** It is a cache. Its record is checksummed
  (FNV-1a over the whole record, checked before any entry is used) and every
  entry can be extracted again from its icon file, as Windows 98 rebuilds its
  icon cache (Resource Kit ch. 26, `wrkc26_4.htm`). A cut write fails the
  checksum and the session starts cold, then the worker writes a good record.
  Format version 2 adds the record's length to the header, so a file left
  longer by an earlier, longer cache still loads; version 1 files are still
  read. Each save now costs an overwrite (no device flush) instead of a file
  creation and a rename (about 10-12 flushes). Test: section 9.1.
- `control/panel_geometry.h` (Control Panel window geometry,
  `control.size`): **keeps the temporary file and rename.** It is user state
  with no checksum: a torn `"%d %d"` line that still parses (one digit cut)
  would silently give a wrong window size, and there is nothing to rebuild it
  from. It is saved only when the window's size changed (`remember_size` in
  `control/main.c`).
- `desktop/schedsvc.c` (Task Scheduler state, the user's `schedule.cfg`,
  `ss_session_path`): **keeps the temporary file, fsync and rename.** It is
  user state: the task list and its run state, which the Task Scheduler
  window also writes. A torn file would lose tasks or repeat a run, and
  nothing can rebuild it.
- `mail/imap.c` (`state_save`, the IMAP folder's UID map) and
  `mail/session.c` (`write_news_file`, a newsgroup list): **keep the
  temporary file, fsync and rename.** The UID map ties each locally kept
  message file to its server UID; the loader treats a damaged map as empty,
  and the next sync then downloads the whole folder again. The group list is
  written once per LIST command. Both are saved once per sync or command,
  not per message.

The desktop's own state files (`settings_io.c`, `customize_io.h`,
`start_layout.h`, `link_fixup_store.h`, `documents.h`, `libdeskui/publish.h`)
create their temporary with `O_EXCL` and rename it, so they are not in
either list.

**A protocol already handles the file.**
- `accounts/storage_posix.c:106`: the account store's write seam. Its callers
  write durable `.new`, staging or intent names and rename them
  (`persist.c`, `store.c` `write_durable`, `checkpoint.c`), on account
  changes only.
- `registry/restart_posix.c:34`: the restart journal (next file plus intent
  marker, `restart_store.c`), used by installer restarts.
- `w32srv/posix_io.c:38` (`io.write`): it creates a hive or directory slot or
  the journal, or empties the journal inside a checkpoint once the journal
  reaches 64 KiB (rounds 1-2); never on a request's path.
- `desktop/soundfont.c:306`: the durable `.bak` copy of the previous SoundFont
  options, written before the atomic rename (Control Panel save).
- `dosbox/port_settings.h:34`: alternating slot files chosen by sequence,
  saved by the Control Panel's game-port page.

**New files only** (the target was just created or freed):
- `accounts/tree_posix.c:83`: profile tree copy; each file is written from
  offset 0 when it is created.
- `libprint/print.c:134,500,719`: the owner record, job data and `data` file,
  each in a freshly created lock or job directory.
- `sysrecovery/regcheck.c:88` (`write_new`): `RBnnn.CRB` under a number the
  rotation freed, or a `.rcn` temporary.
- `sysrecovery/recovery_store.c:476`: Setup's staging part, prepared once
  per recovery set.
- `wordpad/main.c:126`: an OLE input file in a freshly created folder.
- `serial/serial_model.c:460`: a transfer temporary, new or appended.

**User actions, rare, or with the user's chosen target** (replacing the target
is what the user asked for):
- `control/accel_retry.h:37`: the "retry 3D acceleration" request.
- `desktop/win32_crash.c:79`: a report per crashed program.
- `games/mines_model.c:151`: best times, only on a new record.
- `libprint/print.c:687`: "Print to file" output, replaced at the first copy's
  first byte.
- `libprint/emf.c:52`: spool replay output, once per job.
- `serial/serial_model.c:338,412,427`: an XMODEM receive into the user's file,
  a ZMODEM resume record per transfer, and a copy of a received file.
- `setup/native.c:96,111`: Setup's one-time install.
- `sshd/shell/screenshot.c:77`: the path the command names.
- `sysrecovery/sfc.c:180`, `sysrecovery/vcm.c:25`: restoring one file.
- `sysrecovery/sigverif.c:170`, `systools/sysinfo_main.c:56`,
  `systools/sysmon_main.c:49`: logs and reports the user starts.
- `w32srv/shell_fs.c:77`: installer shortcuts (PROGMAN AddItem). The restart
  journal's write through it goes to a temporary that is then renamed.
- `dosbox/joystick_settings.h:47`: defined, but no caller in the tree.

**Not a local rewrite.**
- `files/smb_client.c:417,432`: maps the caller's `O_TRUNC` to an SMB create
  disposition on a remote server.
- `netshare/server.c:335`: applies the client's create disposition
  (supersede, overwrite), as a Windows file server does.
- `desktop/render_wallpaper.c:49,70`: a host build tool
  (`scripts/build_image.py`); it does not run on CiukiOS.
- `w32srv/storage.c:155`, `w32srv/directory.c:15`: comments.

### 8.5 Sources (round 3)

- Windows 98 Resource Kit, local extraction `build/rskt`: ch. 27 "Restoring
  the Registry" (`wrkc27_3.htm`): Registry Checker "backs up configuration
  files once a day"; ch. 31 "Using Registry Checker" (`wrkc31_3.htm`): it
  backs up the registry into a CAB file in `\Windows\Sysbckup`, at most
  `MaxBackupCopies` (5) kept.
- Microsoft Learn, RegSaveKeyW
  (https://learn.microsoft.com/windows/win32/api/winreg/nf-winreg-regsavekeyw):
  a loaded key and its subkeys are saved from the registry to a new file. The
  page directs backup applications to the Volume Shadow Copy service.
- Section 2 of this record and `tests/host/fs/test_w32srv_atoms.c`: FAT32
  cost of truncation, creation, in-place overwrite and append.

## 9. Round 4 (lead decisions of 2026-11-22 15:22)

Recorded 2026-11-22 (see the report for the run times). Host evidence only;
the lead runs the QEMU cases.

### 9.1 Icon cache overwritten in place (decision 1)

- `apps/libdeskui/fileicon.c`: `cache_save_locked` builds the record as
  before and `cache_write` overwrites the file from offset 0
  (`O_WRONLY|O_CREAT`, no `O_TRUNC`, no temporary, no rename). Only a file
  past the loader's size limit (`FI_FILE_MAX`, 5 MiB) is cut to the record;
  that never happens on the usual path.
- Format version 2: magic, version 2, count, the record's length (u32),
  entries, FNV-1a over the record. `du_file_icons_cache_load` checks the
  checksum over the declared length and ignores bytes after it. Version 1
  (the whole file is the record) is still read, so the first start after an
  update is warm.
- Per-file reasons for the other frequent writers: section 8.4, "Round 4".
- Test: `tests/host/desktop/iconcache_test.h` case `inplace` (run by
  `tests/host/desktop/test_iconcache.py`, with the production desktop,
  libdeskui and real `.ico`/`.lnk` fixtures): the save keeps the same inode,
  creates no `.tmp`, leaves a 4096-byte tail in place and the file at its
  longer size; the next session loads 6 entries and draws every icon in its
  first frame with no extraction; a damaged byte in the record makes the load
  cold (-1) and the next save writes a valid record in place again. With
  HEAD's `fileicon.c` the case fails at `iconcache_test.h:348` and `:370`
  (new inode, file cut to the record).

### 9.2 System Backup's export and System Recovery's capture from the in-memory copy (decision 2)

Before this round both commit points of the ST-14 capture did what the
Registry Checker backup did before round 3:
- **Export** (`RB_SNAPSHOT_BEGIN`): `wr_flush` (a write and two syncs per
  dirty hive) and `rc_snapshot` (both native roots, the active hive slot file
  read whole, the configuration files, the CRB) inside the request, so every
  other client waited for it.
- **System Recovery** (`RB_RECOVERY_CAPTURE`): `wr_flush` inside the request;
  then its worker read the hive slot files with `rc_snapshot` while the broker
  went on serving clients. Since round 2 the lazy commit overwrites a slot
  file in place, so the worker could read a slot being rewritten (its CRC
  then fails and the stream holds the older slot or none).

Now:
- **Export.** BEGIN copies the registry on the broker's thread when it is
  taken (`wr_hive_image` and the native roots' committed texts, through
  `rb_checker_begin`) and runs as a Registry Checker job: the worker adds
  the configuration files and builds the CRB in memory
  (`rc_capture_export`, new in `apps/sysrecovery/regcheck.c`; `rc_snapshot`
  uses it too). BEGIN waits parked and is answered by the service loop
  (`rb_resume` -> `snapshot_ready` in `apps/registry/broker.c`): it takes the
  image (`rb_checker_take`, new in `checker.c`), runs the commit-point
  identity check (`fresh`) at that moment, and replies with the 64-byte
  header. BEGIN queues behind a running backup, and a backup or another
  export queues behind it. READ and END are unchanged. `rb_checker_snapshot`
  is gone. The log line is `[registry] checker export uid= bytes= result=
  snapshot_ms= write_ms=`. `server.c` gives a resumed BEGIN the same 5 s
  pending-stream deadline as an immediate one.
- **System Recovery.** CAPTURE commits nothing. The worker freezes
  ACCOUNT/OWNER, and when the coordinator takes the REGISTRY stream
  (`p_registry` in `apps/registry/recovery.c`) it asks the broker's thread for
  the copy and waits on a condition variable (monotonic clock, at most 30 s,
  well inside the account barrier's 120 s idle limit). The service loop gives
  it between requests (`rb_background_step` in `broker.c`, called by
  `rb_server_step` every pass; `rb_recovery_copy` takes `wr_hive_image` and
  the native roots' committed texts). While a capture has not yet received its
  copy, `rb_parked_waiting` keeps the loop's wait at 50 ms. The worker then
  adds the configuration files and builds the CRB (`rc_capture_export`). So
  the registry part is taken while the barrier is held, as the ST-14
  contract requires, on the thread that owns the hive. An orderly stop
  (`rb_recovery_destroy`) ends a worker waiting for its copy (-ECANCELED), and
  the coordinator thaws the barrier. The log line gains `registry_copy_ms=`.
- No wire change: the same ops, requests and replies. No public header
  changed (`sdk/private/registry_protocol.h`: comments only).

Host tests:
- `tests/host/security/registry_checker_test.c` `test_background_export`
  (production broker, checker, engine and libreg; the Win32 hive's slot files
  in a fake store): BEGIN returns -EINPROGRESS with the worker held at its
  gate and nothing committed (fake store writes and syncs unchanged); another
  link's RB_MACHINE_ID and a Win32 write are served; a backup and a second
  export queue; the resumed BEGIN gives the header, the pages give a CRB
  whose hive entry is a valid CRG1 record with the uncommitted value written
  before BEGIN and not the one written after, sequence + 1, and the native
  roots and BOOT.CFG; the queued backup and export follow in order; a
  requester that leaves has its image dropped. `test_immutable_snapshot` now
  settles the parked BEGIN. Built with HEAD's broker, checker and engine
  (`build/host/w32fix4/oldcode.sh`), it fails 25 checks: BEGIN answered at
  once, one write and syncs, the image without the in-memory hive.
- `tests/host/security/recovery_broker_test.c` (new; run by
  `tests/host/security/test_account_recovery.py` `test_broker_capture`):
  production broker, `recovery.c`, the capture coordinator, the set writer,
  the archive engine and the Registry Checker engine on a fixture drive; the
  Win32 hive lives in a fake store, the account service's ops 10-13 are a fake
  whose THAW can be held. CAPTURE commits nothing; the copy is given by
  `rb_background_step` while the barrier is held (`frozen_at_copy == 1`);
  while THAW is held, another link and a Win32 write are served; the set's
  REGISTRY stream holds the in-memory hive (uncommitted value in, later value
  out, valid CRG1 record, sequence + 1), the native roots, BOOT.CFG and the
  settings file; nothing was committed during the capture; an orderly stop
  ends a capture waiting for its copy in 0 ms and the barrier is thawed. With
  HEAD's sources it fails 8 checks (1 write and 2 syncs at CAPTURE, no copy
  hand-off, no Win32 hive in the stream).
- `tests/host/security/recovery_e2e_test.c`: its status loop stands for the
  service loop and gives the copy (`rb_recovery_copy`, no hive in memory: the
  committed slot file is read).

### 9.3 Integration SDK (decision 3)

`tests/host/test_recovery_set.py` and
`tests/host/security/test_account_recovery.py` `test_i686` now take
`$CIUKI_SDK` (as `test_mesa_sdk.py`, `test_appearance.py` and
`test_accountsui_target.py` do); without it they use the worktree's
`build/tools/ciuki-sdk`. Both ran with
`CIUKI_SDK=/home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/tools/ciuki-sdk`.

### 9.4 A round 3 regression in the policy census

`tests/host/security/policy_census.py` `check_defaults` proved that the
broker's Win32 stream dispatcher (`win32_stream`) denies an unknown op by
looking for its `return -EOPNOTSUPP;` immediately before `int rb_exchange(`.
Round 3 put the parked-request functions between the two, so at 2f6f9254b
`test_policy_coverage.test_dispatchers_deny_unknown_selectors` reported the
check missing (the base bf1afc778 still matched). The anchor is now
`win32_stream`'s own tail, independent of what follows it; the whole module
passes (11 tests).

### 9.5 Sources (round 4)

- Windows 98 Resource Kit, local extraction `build/rskt`, ch. 26
  (`wrkc26_4.htm`): disk activity "such as Windows 98 building its icon
  cache": the icon cache is derived data the system builds again.
- Microsoft Learn, RegSaveKeyW
  (https://learn.microsoft.com/windows/win32/api/winreg/nf-winreg-regsavekeyw):
  a loaded key is saved from the registry (its memory), not by copying the
  hive file.
- `docs/design/backup-recovery-contract.md`, "Coherent capture interface":
  the REGISTRY stream is captured while the ACCOUNT/OWNER barrier is held.
- Section 2 of this record: the FAT cost of creating a file (about 10-12
  device flushes) against an in-place overwrite (none).
