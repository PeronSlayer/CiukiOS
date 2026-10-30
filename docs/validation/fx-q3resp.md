# fx-q3resp: Win32 file reads and desktop responsiveness

Research and implementation started 2026-10-30 (local clock checked with
`date -Is`). Host evidence only; the lead owns the `acc-quake3` rerun.

## Sources and implementation decisions

- Microsoft Windows 98 Resource Kit, chapter 10, “VCACHE and CDFS
  Supplemental Cache” and “File System Drivers”, local read-only extraction
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc10_6.htm` (lines 539–549)
  and `wrkc10_7.htm` (lines 25–43). VFAT uses the dynamic shared cache for
  read-ahead and lazy writes. Reuse CiukiOS's existing adaptive shared-cache
  streams for native/Win32 reads; do not add a private installer cache or
  change memory limits.
- [Microsoft ReadFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile):
  synchronous reads use a shared file position and respect byte-range locks.
  Serialize a Win32 relay on its description rather than reserving its whole
  drive across all chunks and user-buffer copies.
- [Microsoft PeekMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-peekmessagea)
  and [IsHungAppWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-ishungappwindow):
  message retrieval services thread queues/internal events; a five-second
  progress timeout is documented by the latter (a later Windows API, **not**
  independent proof of Windows 98's registry implementation). Preserve the
  existing five-second gate and owner-thread pong semantics. Publish appearance
  alongside the desktop's resident input snapshot so retrieval never reads
  `desktop.cfg` behind another task's drive reservation.
- [MindVision Installer VISE for Windows vendor manual, release 3.6.1,
  archived copy](https://studylib.net/doc/18262917/installer-vise-user-s-guide),
  introduction/features: the installer decompresses its archive and supports
  shortcuts and registry actions. This is vendor-authored documentation on a
  mirror, later than the demo installer. It does **not** specify a message-pump
  cadence during extraction. An attempted original vendor PDF URL was
  unavailable; no undocumented VISE pump frequency is assumed.
- id Software's [win_main.c](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_main.c)
  and [cl_main.c](https://github.com/id-Software/Quake-III-Arena/blob/master/code/client/cl_main.c):
  the main thread pumps Windows events and performs synchronous initialization
  and level loading. These upstream sources explain possible application work,
  but do not measure the demo binary or establish a T23 timing bound.

- [Microsoft DdeClientTransaction](https://learn.microsoft.com/en-us/windows/win32/api/ddeml/nf-ddeml-ddeclienttransaction)
  specifies a modal event loop during a synchronous transaction and permits
  input while waiting. CiukiOS currently forwards PROGMAN transactions to a
  blocking service exchange; this is a concrete additional compatibility gap,
  not proof that the baseline's particular pauses occurred inside that API.
- [Microsoft GlobalAddAtom](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-globaladdatoma)
  describes a memory table with reference counts. CiukiOS's atom-crash
  persistence is an additional project guarantee. Any persistence redesign
  must preserve the existing contract or be explicitly superseded by the lead.

## Baseline evidence (read-only)

Amendment 1 research (2026-10-30, `date -Is` checked): Microsoft's
[GlobalAddAtom](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-globaladdatoma)
describes reference-counted strings in memory, including survival of a client's
exit. It does not promise persistence over a reboot. The lead's Windows 98
lifetime decision therefore permits cache-only writes for w32srv crash recovery.
Use a bounded, checksummed delta journal for atoms and ID reservations; the
existing two-second directory checkpoint compacts it. An atom operation never
forces a checkpoint or a barrier, including when the journal is full (fail
without publishing the mutation and retry after the scheduled checkpoint).

[DdeClientTransaction](https://learn.microsoft.com/en-us/windows/win32/api/ddeml/nf-ddeml-ddeclienttransaction)
requires a modal event loop and disallows a second synchronous transaction in
the same task. The existing client ignores its timeout and calls a blocking
RPC. Replace that wait with nonblocking packet progress and an owning-thread
message pump. Keep a timed-out transport request until it can be drained before
the next request, preserving service order without replaying mutations.
[Microsoft's DDE protocol](https://learn.microsoft.com/en-us/windows/win32/dataxchg/about-dynamic-data-exchange#dynamic-data-exchange-message-flow)
also requires per-conversation order. Reject nested synchronous DDE with
`DMLERR_REENTRANCY`; nested ordinary RPC on the occupied service link must fail
busy rather than corrupting the transaction or deadlocking the modal loop.

Run `fe0671c0`, integration 11b, image SHA-256
`4b48ebd66a986de3dfece2bfea70ecc814c130900f1d181f721cbd7e51da7895`.
Read `serial.log` (5049 lines) and `result.json` under
`/home/peronslayer/Desktop/CiukiOS-wt-integ11b/build/test-runs/acc-t23/fe0671c0/`;
no evidence file was modified. Log line numbers below are one-based.

The absolute times in desktop records are boot-relative seconds. The installer
launch record actually says `spawn_us=66693000` (line 518): launch is 66.693 s;
180.683 s is the first failed ping, rather than the process start. Its normal
exit is line 4609; the game's normal exit is line 4965.

| Baseline class | Measurements | What the measurements establish |
| --- | --- | --- |
| Installer read holds | 303 records, min/mean/max 245/292.624/369 ms; sum 88.665 s | A substantial aggregate reservation cost; diagnostics are rate-limited, so this is not all I/O time. |
| Waiters at installer release | 94 holds with 0; 164 with 1; 40 with 2; 5 with 3 | `waiters=1` is common, not the count for every one of the 303 records. The hold record does not identify the waiter. |
| Installer first ping round | 2 windows; sent 180.683 s, pong 188.676 s; RTT 7.993 s | Both windows recover; this is separate from the later post-extraction pattern. |
| Installer sent times [800,1069) | 45 matched window episodes, RTT min/mean/max 10.913/14.140/25.421 s, plus 7 episodes without a logged pong | Many windows belong to the same UI thread; these are not 52 independent CPU stalls. |
| Installer round sent 1069.475–1069.479 | 5 matched windows; RTT 17.296–17.298 s | This round extends past the directive's approximate 1069 s boundary. |
| Installer subsequent rounds | 25 further matched episodes and 3 without a pong; a 1140 s round lasts up to 39.332 s | The full evidence is broader than the 11–25 s approximation. |
| Installer total | 87 failed pings: 77 later pongs and 10 without a logged pong | Matches the acceptance assertion exactly. The titleless windows can disappear; lack of a pong does not measure an unbounded live-window stall. |
| Game | 5 failed pings; 4 read holds of 188/195/286/466 ms, total 1.135 s | The holds alone cannot explain all game gaps. |

### Installer ping rounds in the requested phase

Several windows share each retrieval gap. The table gives send-to-pong time,
including the first five seconds before the desktop marks the window hung.
Titleless windows with no logged pong are counted separately above.

| First line | Send time (s, rounded down) | Matched windows | RTT range (s) |
| --- | ---: | --- | ---: |
| 2790 | 800 | 3,8 | 25.419–25.421 |
| 2896 | 831 | 3,8,9 | 12.158–12.159 |
| 3044 | 849 | 3,8,9 | 17.870–17.872 |
| 3078 | 868 | 3,8,9 | 11.056–11.057 |
| 3109 | 885 | 3,8,9 | 18.014–18.015 |
| 3258 | 904 | 3,8,9 | 11.054 |
| 3332 | 921 | 3,8,9 | 17.938–17.940 |
| 3366 | 940 | 3,8,9 | 11.114–11.115 |
| 3438 | 958 | 3,8,9 | 18.106–18.107 |
| 3530 | 977 | 3,8,9 | 11.031–11.032 |
| 3599 | 994 | 3,8,9 | 16.175–16.176 |
| 3645 | 1016 | 3,8,9,16 | 10.913–10.914 |
| 3791 | 1033 | 3,8,9,16 | 13.274–13.276 |
| 3883 | 1052 | 3,8,9,16,19 | 11.030–11.031 |
| 3913 | 1069 | 3,8,9,16,19 | 17.296–17.298 |

### Drive reservation and read-ahead: confirmed code causes

The Win32 relay in `src/kernel/proc/win32/files.c` previously reserved the
entire drive before `file_io_locked` and retained it across its complete
ReadFile/WriteFile loop. Its staging buffer could be 1 MiB (`CIUKI_IO_MAX`),
while physical read commands are at most 64 KiB. The pre-existing
`vfs_read_identity_locked` intentionally uses a reserved fallback when the
caller already owns a drive set. Thus Win32 selected the fallback even though
native read syscalls already used private FAT views and reader references.
The reservation spanned FAT traversal, cache lookup/fills, transport waits,
and copying data into userspace. It did **not** extend past syscall return
into VISE's decompressor or other user-mode code. There is no per-read byte
count or cache hit ratio in the old log: a specific 300 ms record cannot be
assigned a measured byte count or decompression cost.

Read-ahead also differed by frontend: legacy VFS descriptions used
`fat_read_stream`, whereas native/Win32 descriptions always called
`fat_read_cursor`. They therefore never trained/queued the existing adaptive
sequential stream, regardless of installer size or ReadFile flags. Reuse that
same stream in the native description's already-serialized read phase.

Changes:

- Win32 synchronous operations use a per-description relay flag (shared by
  duplicated handles), so the complete call still serializes its shared file
  pointer. Reads enter with namespace only; their pinned identity/private
  FAT view and reader admission protect the chain through transport.
- Relay buffers/chunks are 64 KiB. A larger ReadFile still returns its complete
  count unless EOF/error occurs; user copies and read-ahead planning hold no
  drive reservation. Writes enter the existing FAT transaction mechanism.
- Native/Win32 private reads train the existing adaptive shared stream.
  Changed seeks, writes and truncations cancel that description's speculation;
  final close drains and unlinks it before taking namespace/drive locks.
  Image snapshot readers retain their demand-only path.
- Cache size, speculative cap, background/urgent admission, media fencing,
  byte locks, authorization and the five-second ping threshold are unchanged.

The old log's inheritance records identify actual dependencies (a waiter in
`from`, its owner in `to`). `storage-writer#15`, `w32srv#37` and
`desktop#40` wait behind the installer (e.g. lines 1116, 1849, 2401). In the
other direction the installer waits behind desktop workers #42/#43/#40,
w32srv #37 and storage-io #13. Summed published counts are 23/6/6 drive
inheritances to those desktop workers, 27 to w32srv, and 1329 I/O inheritances
to storage-io. These are inheritance observations, not read sizes or a
complete wait graph. A drive holder's anonymous `waiters` count cannot be
mapped to one particular ping from those samples.

### Ping/message/input path: confirmed hidden settings I/O

`u32_pump` called `u32_settings` before taking channel packets. Once per
second that routine opened/read/closed `C:\system\settings\desktop.cfg`.
Its pathname lookup and close could wait behind another task's drive hold,
so an application already retrieving messages could stall before its pong.
Keyboard input also refreshed the same settings outside event dispatch.
The desktop's direct PING/PONG channel and kernel thread-message queue do
not themselves perform drive I/O. Ordinary desktop input-settings queries
read `d->sh.cfg` in memory; query key zero performs no persistence.

USER now refreshes input and appearance from that resident desktop snapshot.
V2 and legacy V3 input-state payloads remain readable. V3 clients opt in with query flag `DESK_INPUT_APPEARANCE`; unnegotiated V3
clients keep their original single 68-byte snapshot. Opted-in clients receive
two 238-byte messages, each carrying half of the binary appearance plus a
revision/part.
USER applies only a complete matching revision; incomplete, older and
malformed appearance revisions retain the last valid settings. Explicit
preference setters retain their durable write behavior. Pongs remain evidence
of **owning-thread retrieval**, never a background worker's fabricated answer.

### Later installer gaps: distinct, attribution still incomplete

The last logged installer read hold is line 2782, before the 800.031 s
ping round. During extraction the two-second CPU sample after ledger
782.057 s reports installer `671k645s4`: 671 per mille total and 645 per mille
estimated kernel share. `k` is the estimated kernel share and `s` is maximum
unpreempted stretch in milliseconds (`cpustat.c`), not time spent sleeping.
About 96.1% of that task's sampled CPU is kernel work.

After ledger 842.085 s the installer is absent from the top five while idle
is 476 per mille (lines 3010–3012); after 902.090 s it uses only 58 per mille,
31 in kernel (line 3235). Later samples likewise often omit it while the
REGISTRY broker consumes 68–78 per mille and many titleless windows appear.
It is therefore incorrect to describe all 800–1069 s gaps as CPU-heavy VISE
decompression or continued 300 ms archive reads. The timings are consistent
with synchronous USER/directory/PROGMAN or registry waits, but samples once
per roughly 60 s and a log without per-RPC timestamps cannot identify the
exact operation between two PeekMessage calls.

A remaining source-level contributor is explicit: `apps/w32srv/directory.c`
saves the whole service directory on atom ADD/refcount/DELETE (one write,
two syncs and a marker patch). `u32_directory` and `u32_progman_rpc` use a
synchronous ntdll exchange; the server's periodic directory checkpoint also
runs synchronously. Those operations can delay the thread that owns windows.
The current `docs/design/execution-abi.md` contract deliberately requires
atom changes to survive server crashes and never reuse issued IDs. This
change preserves that durability rule. The documented synchronous DDE modal loop is also absent from the blocking
PROGMAN exchange. Changing persistence or designing asynchronous service waits
with correct reentrancy, ownership and transaction ordering needs lead review; it is **not** evidence of program-only
work, and this host patch does not claim those later gaps are fixed.

### Game gaps and limits of the T23 model

| First line | Window(s) | Ping sent (s) | Pong (s) | RTT (s) |
| --- | --- | ---: | ---: | ---: |
| 4652 | 26 (console) | 1235.982 | 1244.011 | 8.029 |
| 4663 | 26 (console) | 1247.242 | 1254.425 | 7.183 |
| 4894 | 26 (console) | 1310.232 | 1315.633 | 5.401 |
| 4895 | 27 (titleless) | 1310.241 | 1315.639 | 5.398 |
| 4896 | 28 (game) | 1310.241 | 1315.639 | 5.398 |

The latter three are one shared-thread retrieval gap, so there are three
separate send-time clusters, not five independent loads. The sample after
ledger 1262.275 s is `quake3.e#67:656k130s1` (line 4769): about 80.2% of this
task's sampled CPU is user mode. That includes CiukiOS USER/GDI/OpenGL and
CRT code as well as the game executable. It supports loading/rendering as
a contributor but is not a trace of any complete gap, and cannot exclude
CiukiOS file, USER or service waits. Upstream Q3's synchronous main-thread
initialization/load is a plausible cause, not a measured classification of
the demo executable.

`tests/host/t23_trial.h` provides 106/111 ms device-command bounds and
100 ms historical scheduler-delay observations. The desktop CPU model uses
1.13 GHz, 600 MB/s RAM-copy assumptions and measured 134 MB/s framebuffer
writes; it does not calibrate the QEMU-to-T23 speed of the game's loader or
VISE decompression. Even a conditional 8.029/5 = 1.606 speedup requirement is
not proof that the T23 achieves it. No remaining gap is reclassified as
acceptable application work or shown under five seconds on hardware without
additional measurements.

## Host verification

Exact commands, logs, sanitizer policy and unresolved checks are recorded in
`build/codex/fx-q3resp-report.md`.

| Check | Result |
| --- | --- |
| Full filesystem runner | PASS: storage/cache/VFS/FAT, contention, transactions, crash classification, 82 target translation units, fsck/mtools and owner/security cases |
| Production Win32 relay | PASS: 2 MiB in 64 KiB calls; 63 modeled commands, 58 speculative; 1,884,160 useful read-ahead bytes; no drive reservation at transport; zero remaining streams after close; max staging 65,536 bytes; two-chunk complete read |
| USER32 / PE32 layout | PASS: held-drive ping model, owner-only pong, zero file calls during due refresh, snapshot revision handling and existing USER regression battery |
| Desktop V3 | PASS: 4 tests, resident sender, old-client payload, opt-in/out, per-window propagation, ping/backpressure/presenter and unchanged frame goldens |
| w32srv wire | PASS: 2 tests |
| Directory / registry | PASS: 4 tests, including synchronous atom persistence and 14,107 fault byte positions |
| Kernel latency | PASS: 15 tests; remaining audio fixture updated for the internal read signature |
| Final owner-policy integration | PASS: 3 tests |
| ABI section | i686 compile and 3,478 checks PASS; section exits 1 when LSan cannot run under sandbox ptrace. New SDK constants and each decoded field have explicit oracle assertions. |
| Strict storage section | Four executables blocked at LSan exit; final power-cut attempt interrupted after over 14 minutes without output. Bounded fresh-fixture diagnostic passes its prefix then times out at 180 s in exhaustive all_cuts. Not green. |
| w32srv server turns | Seven functional PASS markers, then seven LSan exit failures; not green. |
| API reference / diff whitespace | PASS; SDK reference regenerated and checked |

No runtime acceptance result is claimed. The strict sanitizer runs must be
repeated where LSan can finish, and the exhaustive power-cut case still needs
completion/investigation. The prefix diagnostic changed only a local scratch
copy, and no leak-detection setting was disabled to turn a failure green.
The remaining installer/service/DDE and game attribution items above remain
open for the lead, followed by the canonical build and `acc-quake3` gate.

## Amendment 1 implementation (2026-10-30)

This section supersedes the round-one atom/DDE blockers above. The first-round
read and appearance changes remain committed and are not reimplemented here.

| Cause / contract | Amendment implementation | Host regression |
| --- | --- | --- |
| Whole-directory atom saves and drive barriers | `SERVICE.CRD` stores a changed atom or ID reservation in a checksummed, monotonic delta. No sync; no unrelated window state in a delta. | 1,000 adds: 1,000 cache writes, zero directory copies and zero barriers. SIGKILL after the POSIX cache write; restart finds the atom and skips issued atom/HWND IDs. |
| Crash during checkpoint or journal append | A checkpoint consumes a sequence even if its last sync fails. Later deltas are newer than every possible valid checkpoint. A zero tail sentinel prevents reuse of stale suffix records after a shorter retry. A checkpoint-base field allows recovery when even the first checkpoint tears. | All four checkpoint failure stages followed by acknowledged adds and restart; refcount/delete recovery; torn append followed by a shorter retry. |
| Synchronous PROGMAN wait | Private builtin modal transport uses nonblocking send/receive. USER dispatches sent messages and FIFO posted messages for its own windows, with desktop pings serviced on the owner thread. Thread messages and WM_QUIT remain queued. | Slow service, six pongs in 600 ms, foreign-thread sent notification, posted order and an untouched thread message. |
| Nested transaction / timeout | The owning USER task rejects nested synchronous DDE, including other DDEML instances, with `DMLERR_REENTRANCY`. Timeout keeps detached transport-owned buffers; the next request drains the old exchange before sending a new one. | Execute/data deadlines and errors, nested refusal, send backpressure, ordered continuation after timeout, no ambiguous mutation replay, safe reconnect only before a mutation was sent. |

The journal is bounded at 4 MiB and compacts at the existing lazy checkpoint.
If it fills before that checkpoint, mutation fails without a barrier or ID
publication. A scheduled/explicit checkpoint, orderly flush or startup batch
reconciliation can still write a full directory; an individual add/delete or
ID reservation cannot force one. Cache-only durability is limited to the
w32srv process lifetime, as decided in amendment 1. No new memory-limit or
cache-policy setting was introduced.

[Microsoft DdeGetLastError](https://learn.microsoft.com/en-us/windows/win32/api/ddeml/nf-ddeml-ddegetlasterror)
specifies `DMLERR_REENTRANCY` (0x400d), execute timeout (0x4005) and data timeout
(0x4002). These are now distinguished by the facade. Modal message filtering
uses the existing kernel window-list selector, preserving cross-window FIFO
without consuming thread messages. An ordinary nested RPC or GUI peer requesting the same occupied modal
w32srv channel returns busy (170); it cannot interleave fragments or wait
recursively on itself. Lock acquisition uses try-enter so a peer holding USER
cannot deadlock against the modal pump reacquiring USER. Local USER operations and message/ping delivery
continue. This is a material compatibility limit for a window procedure that
requires another service operation during a DDE modal callback.

### Attribution

- `[w32srv] slow-rpc op=<name> ms=<n> pid=<p> tid=<t>` measures time from the first request
  fragment through dispatch (and any individual slow packet turn), strictly over 250 ms, at most one record per second.
  PID comes from the accepted endpoint. The optional `W32R_CALLER=4` prelude
  carries the sending Win32 thread ID from its TEB; it is diagnostic data,
  never authorization. Older/native clients without a prelude report TID 0.
- `[dde] wait topic=<name> ms=<n> result=<r>` measures a synchronous PROGMAN
  exchange, strictly over 250 ms, at most once per second. Result is the
  transport/service error or ACK/data result; topics are sanitized and capped
  so the record fits the existing 240-byte DEBUG_WRITE limit.
- The existing `[storage] vfs_hold` record now includes `read_bytes`,
  `cache_hits` and `scope`. Hits count demand cache-sector hits of this caller,
  including nested synchronous calldowns; they are not a global-cache delta.
  `scope=drive` measures a drive reservation; `scope=file` measures a private
  file read that holds no drive reservation. File and drive records share the
  one-per-second serial limit. Existing two-second contention summaries and
  the observer's drive-hold measurements retain their separate meanings.

`W32R_CALLER` is covered by the ABI literal oracle; existing message and request
sizes are unchanged. The private modal builtin export is added to ntdll's
import libraries. No code was vendored, and no new panic path was added.
The lead must rerun `acc-quake3`; host evidence cannot classify the remaining
baseline gaps or establish a new hardware/image timing result.

### Amendment host verification

| Check | Final result |
| --- | --- |
| Full storage/cache/VFS/FAT runner | PASS, exit 0; includes 82 kernel translation units, all 3,220 converter cuts and artifact budget. |
| w32srv wire/stack helpers | PASS, 2 tests. |
| Registry/atoms | 20 of 21 green; atom journal/SIGKILL/refcount/reservation/checkpoint failures pass. Direct connection transport reaches PASS, then enabled LSan fails under sandbox ptrace. |
| USER | Production USER/GL, DDEML/raw PROGMAN modal regressions and PE32 link checks pass; 1 of 5 cases blocked at icon-parser LSan teardown. |
| DDE packet transport / shell / service turns / main loop | All functional assertions reach PASS; leak-enabled runner exits remain non-zero under ptrace. |
| Dialog upper USER/DDEML, VISE and modal keyboard | PASS, 3 tests. |
| Kernel latency | PASS, all 15 after fixing both rate-limit/wrap assertions; an initial ASan linker relocation did not recur on the unchanged compiler/sanitizer policy. |
| ABI | i686 oracle compiles, all 3,478 contract checks pass; native m32 denied (-31), fallback enabled LSan blocked under ptrace. |
| API reference generation/check | PASS, both exit 0. |

Exact commands, every non-zero exit/first failing assertion, intermediate
failures and evidence paths are appended to
`build/codex/fx-q3resp-report.md`. The lead must review the occupied-channel
busy behavior described above and rerun `acc-quake3` on its integrated image.

Final diagnostic review also verifies that nine private-file reads cannot
consume the drive-hold observer budget or inflate the drive maximum: a later
175 ms reservation reports 175 ms despite 900 ms file-read samples. The final
15-test latency rerun and a fresh 82-unit target compile pass after this
accounting separation. The full filesystem runner passed before that final
diagnostic-only adjustment; I/O and admission behavior did not change.
