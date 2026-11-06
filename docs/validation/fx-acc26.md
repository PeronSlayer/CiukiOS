# fx-acc26 acceptance repair

Scope: `docs/directives/fx-acc26.md`. Host evidence does not qualify an image.

## Research and implementation decisions

The directive names no external specification or Resource Kit chapter. The
Windows 98 Resource Kit is available read-only; no resource limits, scheduler
policy or Windows subsystem interfaces are changed by this repair.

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

The Raptor draft now waits for NAME/CALLSIGN labels before typing, using region
`[312,264,56,42]` from the supplied failure PPM. The crop excludes the insertion
cursor, both editable fields, the pointer and the changing bottom caption.
Its SHA-256 is
`b3c8e26c1db8005e004c7eba33d584dc1fdd61a82f2363ec887328a9166f26a4`.
The final 40-second sleep is replaced with a barrier on the existing reviewed
gameplay region/hash. Both barriers require a stable match for one second and
fail after 120 seconds. The draft is explicitly unverified. Intermediate
navigation still needs the missing input captures and lead exploration; the
promoted catalog and acceptance checkpoint are unchanged.

## Host harness repairs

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
remain lead decisions; neither bound is silently increased here.
