# Exclusive 3D frame costs

Directive: [fx-q3perf3](../directives/fx-q3perf3.md). Research preceded code
changes. Host evidence and exact commands are in `build/codex/fx-q3perf3-report.md`.

## Sources and decisions

- [Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/): inspect
  the pinned `savage_xmesa.c`, `savagerender.c`, `savagetris.c`,
  `savageioctl.c` and `savagetex.c`. Keep the entire upstream TNL, clipping,
  indexed-vertex fast path, state emitter and texture LRU. TNL is the normal
  upstream CPU transform path, not evidence of software rasterization.
  The local 64 KiB vertex buffer and 1024-entry command buffer match the
  upstream configuration. Resident textures do not upload each frame;
  eviction or dirty images require tiling, a completion wait and upload.
- [Linux Savage BCI](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_bci.c)
  and [state verifier](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_state.c):
  online fetches failed in the browsing proxy; inspected the pinned original
  sources in `third_party/linux-savage-drm`. Fake DMA is PIO, with bounded
  FIFO credits and ordered completion events. Keep verification, copied
  requests, bounded waits, guards and restoration. See also the existing
  [chip-specific DMA decision](fx-q3perf.md).
- [X.Org manual](https://xorg.freedesktop.org/archive/X11R7.5/doc/man/man4/savage.4.html)
  and [DRI project notes](https://dri.freedesktop.org/wiki/S3Savage/): generic
  AGP/command DMA support does not override SuperSavage's upstream disabling
  of command and vertex DMA. AGP textures need a mapped, qualified aperture;
  this port exposes the local heap only. No speculative DMA activation.
- [Quake III file implementation](https://github.com/id-Software/Quake-III-Arena/blob/master/code/qcommon/files.c)
  and [common code](https://github.com/id-Software/Quake-III-Arena/blob/master/code/qcommon/common.c):
  configuration is written when archived cvars change, and `logfile > 1`
  requests unbuffered logging. The supplied trace has four groups of three
  game barriers, separated by about 13–18 s, not a demonstrated once/second
  flush. Its published file windows show zero WriteFile/FlushFileBuffers.
  The existing trace cannot identify those paths; record the action and leaf
  for barrier-producing calls before deciding whether persistence can change.
- [Microsoft FlushFileBuffers](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-flushfilebuffers):
  ordinary writes can be cached; explicit flush has a persistence contract.
  Preserve explicit flushes and existing FAT crash ordering. Memory-only
  seeks must not wait behind unrelated volume writers. The FAT path can
  validate mounted device/generation/identity under the namespace lock,
  like the existing read path; legacy filesystem providers keep their checks.
- Supplied Windows 98 Resource Kit, read-only `wrkc26_5.htm:10–28` and
  `wrkc28_8.htm:73–84`: acceleration capability and generic DIB fallbacks
  remain intact. These chapters do not specify Savage queue timing.

## Instrumentation contract

Always-on records use actual window lengths. Frame intervals are between
successful presentations; the first presentation establishes the baseline.
Zero-frame windows still publish from the display worker; `gap_us` gives the
age of the last successful presentation. Driver control,
transfer, presentation and wait times are wall time (including scheduling),
and nested wait time must not be added again. Queue occupancy is sampled
from existing observations, with no new busy MMIO polling. DMA is disabled
and explicitly reported as zero. CPU attribution counts all game threads,
the desktop process and the display worker separately. Win32 syscall wall
time sums completed calls from concurrent threads and includes blocking;
long calls are charged when they end. `user_ms`/`kernel_ms` are the existing
1 ms PIT CPU samples, independent of completed-call timing. Page faults count #PF
traps, including resolved demand faults. File barriers are attributed from
the existing per-call cost probe; the last barrier-producing action/leaf is
diagnostic, not a claim that the last path caused every barrier in a window.

Covered desktop visual deadlines must not create a 1 ms retry loop. Input,
service, close, power and storage work remain active. GL completion uses the
kernel's existing predicate wait queue and the unchanged 2 s deadline,
preserving cleanup and copied-buffer ownership through cancellation.
One copied staging arena (at most 327680 payload bytes) is reused only for
the same live DRM owner/token/generation. It remains charged to the original
renderer RAM ledger and is released on close, revocation or quarantine. A
failed copy or incomplete cancelled job is never cached. Every used input
byte is overwritten, and every output range is zeroed before dispatch.

Hardware validation remains with the lead: compare menu and
`timedemo 1; demo four` at identical resolution/settings, then inspect frame
intervals, game/desktop/display CPU, uploads, fallback spans, FIFO/ring
pressure and barrier action/leaf. Host timing is not a T23 frame-rate claim.

## Host evidence

The same copied-control fixture, compiled with the original core from
`16ab570de58f5430566a5053a0e6d9e0b0281b3d`, performs 4000 kernel allocations
and 2000 polling ticks for 2000 calls. The updated core performs zero of
either after warming its arena. Failed copies, timeout, caller cancellation
after dequeue, close and revocation release their charges. Cache trimming
detaches its object before the sleepable lease check. The frame/driver
record fixtures cover empty windows, cross-window stalls, bounded records,
delta resets and unchanged lifetime totals. The FAT seek replay performs
40000 seeks without provider/drive checks and retains media/generation,
identity, overflow and legacy-provider rejection.

The real resident WGL/Mesa replay retains 345608 words and 42 submissions
for eight 2000-triangle frames, with zero software spans/readbacks. Mesa/DRM,
owner, async retirement, transport/scanout, covered-desktop performance and
idle-policy checks pass under their existing host tiers. Canonical i686
kernel compilation/symbol checks and the PE bridge instruction audit pass.
Default ASan fixtures reach their functional assertions but LeakSanitizer
cannot inspect threads under this sandbox; leak detection remains enabled.
The report distinguishes completed UBSan evidence from those incomplete
leak checks and the lead's pending T23 measurements.
