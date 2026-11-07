# fx-acc26 acceptance repair

Scope: `docs/directives/fx-acc26.md`. Host evidence does not qualify an image.

## Research and implementation decisions

The original directive names no external specification or Resource Kit chapter.
Round 1 changes no resource limits or scheduler policy. Round 2 uses the owner's
read-only Resource Kit to qualify the download buffers and receive window below.

- [RFC 9112 section 9.5](https://www.rfc-editor.org/rfc/rfc9112.html#section-9.5)
  permits connection timeouts without prescribing their duration. Use a bounded
  response inactivity timer, retaining the existing bounded connection setup.
  Receipt and delivery of response bytes renew the response deadline; polling
  readiness alone does not. Local parsing/storage time is not network inactivity.
- [RFC 9112 section 8](https://www.rfc-editor.org/rfc/rfc9112.html#section-8)
  requires an interrupted length-delimited response to remain incomplete. Keep
  framing, truncation, cancellation and download quota checks intact.
- [NetSurf 3.11 browser_window.h](https://raw.githubusercontent.com/netsurf-browser/netsurf/release/3.11/include/netsurf/browser_window.h)
  declares `browser_window_features.main`. The host frontend test includes this
  header while redefining `main` to rename the entry point: that also renames
  the field. Include the header before the entry-point macro.
- [QEMU QMP screendump](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-screendump)
  supplies the existing runner's pixel evidence. Pace game input with the existing
  `wait_screen` mechanism; a draft needs lead exploration and promotion before
  it can replace a reviewed gameplay checkpoint.
- [Raptor DOS source reconstruction, WINDOWS.C](https://raw.githubusercontent.com/skynettx/dosraptor/master/SOURCE/WINDOWS.C)
  clears keyboard state when entering registration, fades the form in, then
  handles name/callsign input; empty fields keep the form open. Input sent
  before that transition can be discarded. This supports pacing the draft on
  the form, but does not prove that every key in the failed run was consumed
  by its intended dialog. No kernel keyboard/timer change is justified yet.

## Supplied img25 evidence

Image SHA-256: `940c330e0d25d5e3822fa558c30e73cae4254597d379605fb9f5e27fc7748893`.

Download `9f4f8a3c`: the response fails at 30,004 ms with errno 110
(`ETIMEDOUT`), HTTP status 200 and 4,722,688 delivered bytes. The fixture
records 5,668,864 transmitted bytes before disconnection. Storage barriers
report `error=0`; the network counters report no errors or drops. The screen
shows the fetch timeout message. `net.c` expires every job at
`started_ms + 30000`, including a response still making progress. This is the
direct failure mechanism; those logs alone do not identify which intervening
merge lowered throughput. No pool or scheduling change is justified by them.
The img23-to-img25 diff (`4d8ec4841..c6d37f38a`) has no changes to the NetSurf
port, socket/pbuf sizing or lwIP options; its socket change adds channel-poll
donation. The pre-existing total-request timeout is therefore the defect
reproduced here, not an established pool reduction regression. Attribution of
the throughput change still needs controlled lead evidence.

Raptor `1cbf4695`: the failure frame shows the new-pilot name/callsign form,
with the insertion cursor at the empty name, instead of gameplay. The input
recipe sends fixed sleeps and speculative keys. The reviewed run `2fd0857e`
is referenced by the catalog but its captures were not supplied initially.
The catalog's right-edge hash alone is insufficient to reconstruct that frame.

The Raptor draft now waits separately for the NAME and CALLSIGN labels before
typing, using regions `[312,264,56,18]` and `[312,286,80,18]` from the supplied
failure PPM. Both exclude editable fields, cursor, pointer and bottom caption.
The hashes are respectively
`e1d94f216bb512fa103ef6adee12b66070895864533f4a4d3b5f56632fd71b46`
and `4df20e92eef846faf597f5b341400f5b4e7ab1967e99734c466db9fe6eb8b1d1`.
The final 40-second sleep is replaced with a barrier on the existing reviewed
gameplay region/hash. All three barriers require a stable match for one second and
fail after 120 seconds. The draft is explicitly unverified. Intermediate
navigation still needs the missing input captures and lead exploration; the
promoted catalog and acceptance checkpoint are unchanged. The reviewed run is
unavailable; round 2 requires lead QEMU calibration and promotion of the new
recipe, without claiming a comparison against missing evidence.

## Host harness repairs

### Round 2: batching, receive credit and progress budgets

Primary sources checked before these changes:

- The owner's read-only Windows 98 Resource Kit, Chapter 10,
  `build/rskt/wrkc10_7.htm` (VFAT lazy-write throughput) and
  `wrkc10_6.htm` (VCACHE), describes writing into the cache and deferring disk
  I/O. Chapter 31, `wrkc31_9.htm`, documents `DefaultRcvWindow` as a configurable
  16-bit value, with default **8192**. Chapter 15, `wrkc15_3.htm`, describes
  Windows 98's large-window negotiation for buffers above 64 KiB. The selected
  65,535-byte unscaled window is a supported tuned setting, **not** a claim that
  Windows 98's default was 64 KiB. No Resource Kit text is redistributed.
- [lwIP 2.2.1 TCP options](https://github.com/lwip-tcpip/lwip/blob/STABLE-2_2_1_RELEASE/src/include/lwip/opt.h)
  and [netconn receive source](https://github.com/lwip-tcpip/lwip/blob/STABLE-2_2_1_RELEASE/src/api/api_lib.c)
  define receive-window limits, mailbox sizing and manual receive credit.
  Use the maximum unscaled window with enough mailbox entries for its MSS
  segments, retaining the existing bounded shared pbuf pool. Drain immediately
  queued TCP pbuf chains into a single caller buffer and return credit once;
  never wait to fill a buffer, and never advance credit on PEEK.
- [RFC 7323 section 2](https://www.rfc-editor.org/rfc/rfc7323.html#section-2)
  distinguishes unscaled windows from negotiated scaled windows. A 65,535-byte
  window needs no scaling or new public socket option.
- [RFC 9112 section 9.5](https://www.rfc-editor.org/rfc/rfc9112.html#section-9.5)
  informs the response-inactivity policy. Renew outer download budgets only
  for increasing payload byte counts, separately for receive and Save. A
  progressing transfer can exceed 90/120/180 seconds; a stalled transfer still
  fails within its current inactivity allowance. Duplicate, decreasing,
  over-quota and unrelated records cannot renew it.

Download path audit:

| Layer | Finding and change |
| --- | --- |
| Fetch/parser callback | HTTP delivery is bounded to 16 KiB, but TCP/TLS/chunk boundaries often produce much smaller callbacks. Preserve those framing/fairness bounds; batch at the store boundary. |
| Staging writer | Previously queried free space and wrote each callback. Now owns a dynamically allocated 64 KiB buffer; checks space and writes full batches, plus the final tail. Completion drains the tail and calls `fsync` once. Cancellation discards pending bytes and frees the buffer; worker ownership moves the pointer exactly once. |
| Save worker | Previously read/wrote 1 KiB. Now accumulates short source reads into 64 KiB batches and writes them together; one destination `fsync` at completion. Retry, short I/O, cancellation and error cleanup remain exercised. |
| Native/VFS write | Native syscalls already permit a 64 KiB run. Both native `fdtable.c` and legacy `vfs_write` call `FAT_TX_WRITE`, whose C2 allocation/publication boundaries synchronously wait for durability. There was no per-callback application `fsync`. |
| FAT/cache | DATA, detached FAT chain, live tail link, owning directory and FSInfo each have ordered durability boundaries. Cache writeback coalesces contiguous sectors to at most 32 KiB; dependencies currently require a durable predecessor before publication. Those C2 boundaries remain; removing them requires changing the filesystem durability contract and its power-loss tests, not deleting calls to `barrier()`. |
| lwIP receive | Window was 11,680 bytes and mailbox eight segments. Window is now 65,535; mailbox capacity is `ceil(TCP_WND/TCP_MSS)+2` (47). Shared pbuf pool remains 128 × 1536 bytes. Copies from each queued chain are combined into one receive result/credit update; TLS/parser copies retain their ownership boundaries. |

The supplied T23-profile ledger was checked before sizing: boot-end LOW zone
has 860 free pages and 2840 reserved pages; NORMAL has 122982 free and 768
reserved pages. Network ownership is 524 pages (518 LOW, 6 NORMAL) and its commit reservation
is 1024 pages. The receive change adds no static payload pool and keeps the
4 MiB network ceiling; each active download owns only one 64 KiB userspace
buffer, with the existing four-download maximum.

The new production parser/store/VFS/FAT/cache regression counts actual device
read/write/flush requests, bounds them to 256/MiB plus 32 fixed requests, and
requires one application completion sync and 16 full application writes/MiB
(plus one tail when necessary), on both receive and Save. It includes 630-byte,
MSS and chunked delivery, a partial final batch, exact saved-byte readback and
an independent `fsck.fat -n` check. Its serial throughput model explicitly
accounts for link speed, RTT/window, copy cost, device request and flush cost;
the model is not QEMU or hardware throughput evidence. The fixture uses a clean
FAT32 volume with 4 KiB clusters; fragmentation, real RTT and actual T23
storage service time still require lead measurement.

Round 2 host results: four final UBSan storage/worker/guest-budget tests and
40 runner/Raptor/private-workload tests pass. The old img25 writer fails the
new production-path bound (8979 requests for 1 MiB + 7 bytes, versus 227 with
buffering). For 32 MiB the buffered fixture records 6929 receive requests and
7269 Save requests, 512 application writes and one application sync per phase.
The explicit conservative model predicts 35.667 s receive and 35.752 s Save;
these are modeled values, not measured guest throughput. Both device paths
still perform 2563 internal flushes under C2.

The full NetSurf host discovery ran 108 tests: 144 failure records, 35 errors,
two skips. Diagnostics identify the sandbox's LeakSanitizer shutdown, denied
localhost socket creation and denied i386 execution; no C compile/link error
remains. Leak detection was retained. Two clean i686 NetSurf builds produce
identical hashes for 20 libraries and 92 installed files. The production
network's 64 translation units compile/link for i686, with its full budget
proof at 3,350,528 bytes below 4 MiB; the complete guest browser controller also
compiles with production flags. The real lwIP host run reaches all 29 PASS
groups, including queued-chain/PEEK/FIN/EAGAIN and resource-exhaustion coverage,
then fails at LeakSanitizer shutdown. Full green sanitizer qualification and
image acceptance remain the lead's work.

**Contract decision still needed:** an absolute single *kernel/device* barrier
for the entire download conflicts with the current C2 synchronous-write
contract (also asserted by `tests/host/fs/w32write_paths.c`). This round
provides one application sync at each staging/Save completion and removes
packet-sized application writes. It preserves the mandatory internal C2
barriers. A true asynchronous FAT metadata writer needs a separately approved
ordering/error/close contract and power-cut qualification.

Raptor's reviewed run remains unavailable. The stable NAME/CALLSIGN-label
barrier and candidate HUD checkpoint recipe is explicitly `verified: false`.
The lead must calibrate all remaining transitions in QEMU, review the resulting
gameplay checkpoint and promote the recipe; no reviewed comparison is claimed.

The nine download gates are removed consistently from both the integrated
`acc-t23.json` and standalone `beta-download.json`. Every download case has
its own isolated fixture/boot; none needs an earlier download to succeed.

- DNS tests select `CIUKI_HOST`, avoiding native resolver/host socket ABI mixing.
- The frontend test includes `browser_window.h` before renaming `main`.
- The lwIP Ethernet fixture includes host `sys/poll.h`: its prior `poll.h`
  resolved to the kernel's private header under the stack include path, hiding
  host `pollfd` and exposing ABI macros before `unistd.h`.
- The cursor-only fixture supplies the newly required download-task teardown
  stub; unrelated download paths still abort if invoked.
- Reproducibility builds use disposable checkout-local directories, avoiding
  read-only symlinks at old fixed names and cleaning up both native builds.
- NetSurf test modules use package-qualified imports, so individual module
  execution no longer depends on an earlier test adding its directory to
  `sys.path`. Printing fixtures verify/build their own checkout's host inputs;
  their hardcoded fallback to another checkout is removed. The pure test-mode
  fixture uses the vendored BearSSL headers without a pre-existing target build.
- Response progress tests use the production transport and parser on a virtual
  clock: exact 32 MiB streaming, a disk callback exceeding 30 seconds,
  exact inactivity expiry despite repeated EAGAIN, cancellation, and connection
  reuse. The real lwIP/BearSSL fixture also exercises HTTP and HTTPS responses
  still delivering bytes after their request age exceeds 30 seconds. Synthetic
  timeout clocks apply only to the production transport unit, keeping lwIP's
  worker and absolute pthread deadlines on the host clock. ASan/UBSan and
  leak-detection settings are retained.

## Private sustained-play workload format

`acc-quake3` requires checkout-local
`legacy/local/win32-play/workloads.json`, record `play-11`, plus the serial
and identity files named by its `play_gate`. Missing inputs produce `not_run`;
they must never be searched for in another checkout. Symlinks and parent
traversal remain rejected.

The manifest is a JSON object with exactly `schema_version: 1` and `records`
(1–64 records). Every record has:

- `id`: unique `play-NN`; `probe`: `win32-` followed by lowercase letters,
  digits or hyphens; `scene`: lowercase letters, digits or hyphens.
- `payload_sha256`: 64 lowercase hexadecimal digits.
- `paths`: unique members of `2d`, `3d`, `network`, `audio`, `input`, `intro`,
  `exit`; each record includes audio/input/intro/exit and either 2d or 3d.
  The complete manifest must cover all seven categories.
- `binaries`: nonempty list of `{ "path": "checkout/relative.exe",
  "sha256": "64 lowercase hexadecimal digits" }`.
- `requirements`: list of `{ "dll": "lowercase.dll", "symbol": "export",
  "required": true, "reason": "documented disposition" }`, unique by
  DLL and symbol. Empty is allowed when no explicit dispositions are needed.
- `exit_codes`: nonempty integer list of documented natural exits.
- `providers`: nonempty list of checkout-relative provider directories;
  `coverage`: nonempty list of checkout-relative coverage files.
- `hardware_policy`: `null`, or an object with nonnegative integer `play_ms`
  (at least 180000), `min_fps_milli`, `max_underruns`, `max_latency_us`,
  `max_latency_frames`.
- Optional `observer`: see `scripts/test/win32_play.py:validate_observer` for
  the strict guest observer schema (`exe`, `renderer`, `play_ms`,
  `progress_address`, `progress_start`, `checkpoint`, `inputs`).

The `play_gate` also names checkout-relative `serial` and `identity` files.
Their schema and same-image/runtime proof are checked by
`win32_play.verify_capture`; merely supplying a manifest cannot pass the gate.
Private workload contents remain untracked.

The identity JSON must contain `run`, `probe`, `image_sha256`,
`payload_sha256`, `scene`, and `host_checks` (an object). The serial capture
must carry the matching Win32 evidence envelope and production lifecycle and
demand records. `verify_capture` caps identity at 1 MiB and serial at 64 MiB;
it verifies image identity, the declared workload, provider coverage, duration,
input/audio/frame progress and natural exit. These inputs must be measured,
not synthesized to fill missing acceptance evidence.

## Verification

Exact commands, outcomes, required lead reruns and outstanding decisions are
recorded in `build/codex/fx-acc26-report.md`.

The transfer's observed rate was about 154 KiB/s (4,722,688 bytes in 30.004 s).
A linear extrapolation is about 213 seconds for 32 MiB. This is an estimate,
not a measurement of a completed download. The acceptance wait is 90 seconds
and the shared browser probe is bounded at 120 guest seconds
(`src/kernel/probes/f2_probes_desktop.c:probe_browser`). Removing the total
30-second transport limit does not by itself establish that those bounds can
be met. Throughput qualification and any download-specific test budget change
were resolved by round 2's progress-based inactivity budgets. Their durations
are unchanged. Round 3 extends the same receive policy to `failure-cleanup`.

## Round 3: failure waits and batched FAT durability

The lead's round 3 decision supersedes the round 2 C2 decision request and
internal-flush measurements above. The normative rule is now in
[`win98-class-resource-management.md`, C2](../design/win98-class-resource-management.md#c2-ordering-errors-and-removable-media-s05s07s08),
with its VFS counterpart in `vfs-storage-contract.md`.

Research checked the owner's Windows 98 Resource Kit `wrkc10_6.htm` (dynamic
VCACHE) and `wrkc10_7.htm` (VFAT lazy-write acceptance), and
[Microsoft FAT 1.03](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf).
The book supports cached acceptance, not a particular crash-ordering algorithm
or MiB limit. Those bounds are the lead's explicit policy. The current
[Microsoft File Caching documentation](https://learn.microsoft.com/en-us/windows/win32/fileio/file-caching)
is supporting documentation for write-behind and explicit flush, not evidence
of Windows 98's internal implementation. [RFC 9112 sections 8 and 9.5](https://www.rfc-editor.org/rfc/rfc9112.html#section-8)
support retaining truncation failure while allowing a progressing response to
outlive the inactivity interval.

Ordinary physical FAT writes, including direct FAT callers and native/Win32
VFS writes, now tag DATA, FAT-chain/link and directory/FSInfo cache sectors.
Metadata cannot be evicted or written by the background writer before its
preceding stage's flush. A finite device batch drains DATA, flushes, drains
FAT, flushes, then submits the directory. MiB/one-second boundaries share the
same cache state across files. Explicit completion sync adds the final device
flush. Idle directory debt is flushed on the following writer turn. Buffered
acceptance remains distinguishable from durable completion; transient
interruptions retain retryable debt, while media failures remain sticky.

Timed checkpoints also test transaction retirement: a concurrent unrelated
metadata publisher cannot turn an already accepted write into `EAGAIN`.
Retirement validates the target's slot, first cluster, size and chain generation
and retains later same-slot name/attribute changes. Removal/replacement still
fails validation. Existing reader/turn, teardown, interruption and write-protect
tests now exercise checkpoints or explicit sync instead of assuming every
small write reaches the device immediately. CPU cost bounds remain amortized;
one call may drain the accumulated MiB, with service points inside the drain.

The settings cut replay also exposed a recovery assumption: a partial FAT
batch can leave divergent/incomplete links beyond an ordinary file's published
EOF. Recovery now proves the visible ownership prefixes, detaches their excess
tails without following them, then reclaims only bitmap-proved unowned
clusters. Directories, reserved boot logs and imported FAT12 split EOF links
retain their full-chain rules. This follows the file-size/excess-allocation
distinction in [dosfstools 4.2 `check_file`](https://raw.githubusercontent.com/dosfstools/dosfstools/v4.2/src/check.c);
CiukiOS adds its existing full-volume proof before any repair write. The new
cut regression places the old EOF and extension links in different FAT
sectors, reads the exact visible bytes before repair, then requires clean,
unshared chains in both independent FAT scans after repair. Restoring the
original recovery functions while keeping the batched writer makes it fail
on the excess-tail mirror divergence.

Host device-request measurements, replaying baseline `a0300b710` with its
matching FAT/cache headers and sources (one application completion sync):

| Payload/path | Requests before → after | Requests/MiB before → after | Flushes before → after | Flushes/MiB before → after |
| --- | ---: | ---: | ---: | ---: |
| 1 MiB + 7 B, receive | 227 → 55 | 227.00 → 55.00 | 89 → 9 | 89.00 → 9.00 |
| 1 MiB + 7 B, Save | 235 → 71 | 235.00 → 71.00 | 89 → 9 | 89.00 → 9.00 |
| 32 MiB, MSS receive | 6929 → 1286 | 216.53 → 40.19 | 2563 → 68 | 80.09 → 2.125 |
| 32 MiB, MSS Save | 7269 → 2115 | 227.16 → 66.09 | 2563 → 68 | 80.09 → 2.125 |
| 32 MiB, chunked receive | 6924 → 1316 | 216.38 → 41.12 | 2563 → 68 | 80.09 → 2.125 |
| 32 MiB, chunked Save | 7278 → 2112 | 227.44 → 66.00 | 2563 → 68 | 80.09 → 2.125 |

Counts include fixed create/publication overhead. The regression bounds
flushes by two per rounded-up MiB plus five fixed calls (including completion).
The direct/VFS regression separately requires zero ordinary-write flushes
before the first MiB, exactly two at that boundary and one completion flush.
Its two-file timer and idle-debt checks exercise the time bound independently.

### Round 3b: background recovery and interrupted pressure batches

The same Microsoft FAT 1.03 file-size rule and dosfstools `check_file`
excess-allocation distinction cited above apply to the synchronous and lazy
ownership scanners. The FAT32 background scanner now stops ordinary-file
ownership at published EOF and claims no clusters for a zero-byte file.
Directories and reserved boot logs still prove their complete recovery chains.
All ownership passes precede detach and bitmap reclamation; another file's
visible prefix cannot be reclaimed through an excess tail. Prefix mirror
disagreements, crosslinks, cycles and short chains retain write refusal.

`test_ordered_write` replays every cut in four persistence modes through
`fat_mount_lazy` using a fresh sparse 80 MiB host fixture, above the production
lazy-mount threshold. It checks exact visible bytes before recovery and both
FAT copies independently afterwards. The canonical capacity test now requires
safe far-tail detach/reclamation, including 4 KiB multipass recovery, zero-byte
reservations and tails pointing at another visible owner. Its cycle fixture
publishes enough bytes to put the cycle inside the visible prefix.

The Resource Kit's `wrkc10_7.htm` lazy-write description and Microsoft's
File Caching documentation cited above support eventual writeback after cache
acceptance. The implementation must retain timed ordered-batch flush debt even
when pressure has emptied the dirty list before metadata admission. Device
eligibility and rescheduling now both include that debt. The regression stops
after DATA submission, verifies the device's volatile cache is still pending,
then requires the timed flush, stable bytes and eventual durable completion;
an injected flush failure must remain sticky. No cache limit or batching policy
changes in this round.
The baseline fails the new flush bound (89 versus at most 9 on the first
payload); fixed code passes with exact-byte readback and `fsck.fat -n`.
These are host device-call counts, not measured T23/QEMU throughput.

The real `beta-download-truncated` recipe now survives 107 seconds of receive
progress before matching `transport-error`; repeated counts still time out.
Substituting the baseline timeout method fails that regression at 90 seconds.
Full commands, sanitizer policies, crash matrices and lead qualification items
are in `build/codex/fx-acc26-report.md`.

### img27c: download Save at about 8 KB/s (2026-11-07)

Acceptance serial `acc-t23/2cf8b1a7` (img27c, read-only): the 32 MiB receive
completes, then the Save advances 64 KiB every ~8.5 s (10.88 MB in 654
two-second CPU windows, ~8.3 KB/s). The storage request *count* is not the
cause: 1173 ata0 requests for ~10.4 MiB (~113/MiB) against 67.3/MiB and 2.87
flushes/MiB in the host production-path model of an 8 MiB Save. Every
request's *service* changed instead:

| Record | Receive (writer netsurf#34, level 9) | Save (worker netsurf#40, level 7) |
| --- | --- | --- |
| `[storage] barrier` | 4–8 ms per 512–4096 B | 404/505 ms per 512–1024 B |
| ata0 service ≥32 ms | 1 of 2311 | 1135 of 1173, `svc_max_ms=3204` |
| `vfs_hold op=read` of 64 KiB, all FAT reads cache hits | — | 3433/3434 ms in 88 of 168 records |
| `[cpu]` | idle 1–3 %, netsurf#34 ~65 % | idle 0 %, netsurf#34 882 ‰ (k ~190), netsurf#40 2–5 ‰, ~114 starvation dispatches per window |

404 ms is four 101 ms starvation dispatches (`task_ready_timer`: a ready
ordinary task is promoted once after 100 ms, for one tick). The worker and
the `storage-io` executor (donation follows the waiter's level, 7; write-behind
requests have no waiter) ran only on those dispatches, because the focused UI
thread netsurf#34 (foreground base 9) never blocked. Its loop
(`framebuffer_run`, NetSurf 3.11 `frontends/framebuffer/gui.c`,
<https://source.netsurf-browser.org/netsurf.git/tree/frontends/framebuffer/gui.c?h=release/3.11>)
sets a zero wait timeout while an fbtk redraw is pending; CiukiOS skips
`fbtk_redraw` while a chrome dialog or popup is modal, so a redraw requested
before the dialog opened (`download_done` closes the progress dialog and
requests one; the Save dialog then the Save progress dialog open) stayed
pending and every turn returned at once for as long as the dialog was open.
The spin also explains netsurf#34 at 888 ‰ while the Save file dialog was
being filled, before the copy started.

Fix: `sdk/netsurf/patches/0027-modal-dialog-pending-redraw-wait.patch` forces
the zero timeout only when no modal is open. A modal turn waits on input,
fetch completions and the scheduler deadline (the 10 ms download tick); the
pending redraw runs on the first turn after the dialog closes. Storage code,
C2 ordering and write-behind are unchanged.

Regression `tests/host/netsurf/test_download.py`
`Downloads.test_modal_save_ui_loop{,_ubsan}` (`modal_save_test.c`): the
`framebuffer_run` text from the pinned gui.c after every patch's gui.c hunks
runs with the progress dialog modal and a redraw pending while the production
save worker copies 8 MiB + 4093 B through the production VFS/FAT/cache. It
requires no zero-timeout modal turn, at most one turn per 10 ms tick, the
existing request/flush bounds, one application sync, exact readback and
`fsck.fat -n`, and a single-CPU model rate above 256 KiB/s (a non-blocking UI
turn charges each device request the measured 404 ms dispatch cost). Without
the patch: 1 599 043 zero-timeout turns in a 30 ms host save, model
37.6 KiB/s, failure. With it: 4–6 turns, 0 zero-timeout turns, model
20 280 KiB/s.

Open item for the lead (not changed here): the +2 foreground promotion is
applied only to the focused thread (`priority_base`, `t->focused`), not to the
other threads of the foreground process. Pietrek's 7 background / 9
foreground figures (`execution-abi.md`) and Microsoft's
[Priority Boosts](https://learn.microsoft.com/en-us/windows/win32/procthread/priority-boosts)
describe a foreground *process* priority class. Any CPU-bound foreground UI
thread therefore still starves its own level-7 workers and their storage
executor to 100 ms dispatches.
