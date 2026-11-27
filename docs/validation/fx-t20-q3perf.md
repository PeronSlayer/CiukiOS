# fx-t20-q3perf: Quake III on the img20 T23 trial

Research and implementation decision: 2026-11-04 (checked with `date -Is`).
Scope: item 4 of [fx-t23-img20](../directives/fx-t23-img20.md). The supplied
directive has 17 lines, including Rules; no amendments or lead notes follow it.

## Primary research and repository comparison

- [Intel SDM volume 1](https://www.intel.com/content/dam/support/us/en/documents/processors/pentium4/sb/25366521.pdf),
  chapters 9 and 10 and section 11.6.2, distinguishes MMX/SSE instructions
  and their OS support.
  `sdk/libgl/software/renderer.c:sw_cpu_select` requires CPUID CMOV, MMX,
  FXSR and SSE, plus the OS availability input. `opengl32/common.c:gl_defaults`
  supplies that input using Microsoft's
  [IsProcessorFeaturePresent](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-isprocessorfeaturepresent)
  (feature 6). `core/fpu.c` already enables the SSE control bits for Win32
  threads. The selected software worker uses MMX/SSE1 and EMMS; its name
  must not imply GPU execution. Preserve the existing feature gates and
  target instruction audit.
- Microsoft's [SwapBuffers contract](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-swapbuffers)
  describes exchanging the window's front/back buffers, not a guarantee of
  hardware acceleration. Compare `opengl32/present.c:gl_present` with the
  kernel's completed-present records, rather than treating swap calls or
  triangle attempts as frames or measured GPU work.
- Windows 98 Resource Kit, read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc26_5.htm` (lines 10–28)
  and `wrkc28_8.htm` (73–84): driver acceleration and generic DIB rendering
  are separate paths. Preserve failed-probe fallback. An SSE software
  worker does not qualify an adapter whose colour probe failed.

The Khronos OpenGL 1.1 PDF fetch timed out, and its upstream GitHub mirror
was rejected by the browser's content-type reader. This change does not
alter rasterisation, fragment arithmetic, pixel formats or GL semantics.

## Evidence identity

These are the supplied physical trial logs, not new emulator runs. Image
identifiers are those supplied by the directive / img18 analysis, not hashes
recomputed from an image in this worktree.

| Evidence | img18 | img20 |
| --- | --- | --- |
| Supplied image identifier | `ff2e9e22` | build `e75442ac…`, hardware `cd53a2ab…` |
| BOOT.LOG lines | 12,847 | 8,547 |
| BOOT.LOG SHA-256 | `bafcf8b5ca412ddf74d9d7431f8f3d70ebe153e0bfc7e73c2c6d65077171ed3e` | `4a0bdf278a3128fc493cf41f1db042fd0fc0f14476b275b3e0e5cb689869118a` |
| Quake pid / main tid / task | 25 / 64 / 110 | 28 / 61 / 109 |
| Process start / normal exit lines | 6363 / 7165 | 7506 / 8440 |
| Lease grant / first frame / final counter lines | 6861 / 6960 / 7045 | 8030 / 8148 / 8312 |

## Frames, activity and presentation

Both runs requested **640×480×32**, scale 1, and completed presentation via
`path=copy`: 1,228,800 bytes, 40 bands and 40 source reads per frame. This
is the kernel framebuffer copy, even though OpenGL can pass its source
attachment directly without another DLL staging allocation.

| Measurement | img18 | img20 |
| --- | ---: | ---: |
| Final completed frame counter | 23 | 26 |
| Grant to first frame | 7,830 ms | 8,330 ms |
| Present mean / maximum | 22,849 / 31,320 µs | 22,727 / 37,027 µs |
| Approximate total present time (counter × rounded mean) | 525.527 ms | 590.902 ms |
| Activity records between first and final present | 21 | 21 |
| Their measured elapsed time | 21,009 ms | 21,004 ms |
| Completed frames / activity duration (rough rate proxy) | 1.095 frames/s | 1.238 frames/s |
| Main user / kernel / blocked totals | 14,649 / 1,992 / 145 ms | 14,022 / 1,871 / 327 ms |
| Mean user / kernel / blocked per record | 697.571 / 94.857 / 6.905 ms | 667.714 / 89.095 / 15.571 ms |
| User / kernel / blocked as fraction of elapsed | 69.727 / 9.482 / 0.690% | 66.759 / 8.908 / 1.557% |
| User fraction of main-thread measured CPU time | 88.030% | 88.228% |

The activity rows are img18 lines 6968–7043 and img20 lines 8161–8306.
They include the window containing the first present and exclude the one
containing the final counter. Dropping the first partial window leaves
20,009 / 20,004 ms with user fractions of elapsed 69.829 / 66.857%, so the
conclusion does not depend on including that partial window. Blocked time
is not additive with the logged wait subcategory; remaining elapsed time
includes time the task was runnable but not scheduled.

No present timestamps or timedemo results are logged. The rate proxy uses
the same approximate accounting as the supplied img18 analysis (about
1.1 fps), and suggests that both sessions remain around one presented
frame per second. It is not an exact FPS measurement: the endpoints differ
from the presentation interval, which contains 22 / 25 intervals between
23 / 26 frames. `proc/win32/syscall.c:w32_activity_tick` captures activity
into a queue; `w32_activity_poll` prints it later. Thus even adjacent
activity timestamps cannot strictly bound the intervening present time
from serial line order alone. The logs do not identify an identical scene,
input sequence or timedemo, so the 13.1% rise in the counter/duration proxy
cannot establish an SSE speedup. The lease also includes the approximately
eight-second first-frame delay; the activity interval is not the whole lease
duration.

The single nearby CPU snapshots (img18 7131–7133, img20 8330–8332) have no
idle time. Main-thread total/kernel shares are 440/81 and 509/68 permille;
the second thread is 102/60 and 158/110 permille. These snapshots overlap
shutdown / mode restoration, including BIOS input work, and must not be
reported as the sustained gameplay split. The activity totals above cover
the rendering interval more directly.

## Runtime worker and dominant cost decision

Img20 line 8059 records `GL_SW phase=open c=16 caps=7 worker=mmx-sse1`.
Line 8311 closes that same context with **7,198 packed / 4,409 scalar
triangle attempts**: 62.014 / 37.986% of 11,607. This proves the selected
worker actually ran. Attempts are not shaded-pixel or time shares; the
scalar count does not identify a dominant fallback state. Img18 has no
worker records, so its runtime CPU dispatch cannot be established from
that log. There are no `GL_FRAME` or `GL_CENSUS` records in either log.

Both boot probes refuse acceleration with `reason=engine_probe error=-5
hardware=0 expected=004080c0 actual=00000000` (img18 343; img20 365).
Img20's later diagnostics show depth writes but zero colour, as assigned
to `savage-color`. Sustained main-thread work remains overwhelmingly in
user mode. Copy presentation consumes only about 2.5 / 2.8% of the logged
activity duration; even eliminating that entire copy would save only
about 23 ms per roughly one-second frame. The records do not isolate a
new dominant cost independent of the refused hardware path.

Inference and decision: the directive's colour-write exception applies.
The log does not profile time within user mode. Leave the GPU
repair to `savage-color`, preserve admission and scalar fallback, and do
not claim a new speedup or change rendering based on triangle-count ratios.
Replace the existing context-open diagnostic with the requested bounded
`[gl] path=mmx-sse1 phase=open c=… caps=7` format (or `path=scalar` for
scalar selection). Keep `GL_SW phase=close` and its actual draw counters.
This reuses the existing single open-record write; no hot-loop work or
additional serial write is introduced. Host regression must check both
forced scalar and detected CPU selections against their close counters.

## Lead validation still required

The implementer runs host checks only. After the lead's canonical integrated
build, run the focused case, then the entire acceptance suite before an image:

```sh
free -m
systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0 -- \
  python3 -B scripts/test/run.py acc-t23 --profile qemu-t23 \
  --image build/f0/ciukios.img --case acc-quake3
systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0 -- \
  python3 -B scripts/test/run.py acc-t23 --profile qemu-t23 \
  --image build/f0/ciukios.img
```

These are lead commands, not executed evidence. On the next T23 trial,
retain the image SHA-256, Quake start/normal-exit, `[gl] path=mmx-sse1
phase=open` with `caps=7`, a matching `GL_SW phase=close` with nonzero
packed attempts, lease grant/first-frame/revoke and cumulative present
statistics, Win32 activity and CPU windows, and the Savage probe outcome.
A failed probe must continue to say `hardware=0`; only successful provider
admission and completed GPU presentation can establish hardware execution.
Use the same requested mode and a recorded timedemo / scene sequence for
a performance comparison. Existing `CIUKI_GL_CENSUS` opt-in can provide
state/coverage and `GL_FRAME` path evidence on a separate diagnostic run;
serial-heavy census results are not timedemo performance evidence.

Exact host commands, results and outstanding validation are recorded in
`build/codex/fx-t20-q3perf-report.md`.

Final host evidence: seven focused production GL UBSan methods pass. The
packed-worker UBSan suite has five passes and one explicit i686 runtime
skip: compilation, stack-alignment and ISA audits pass, but this sandbox
denies the 32-bit exit syscall. Production i686 PE/DLL and installed native
SDK compilation pass, as do byte-exact packed replay and XMM/MXCSR host
preservation checks. The new path-record regression fails on the original
implementation and passes after the change. Default ASan/UBSan GL and
packed replay reach functional checks but fail at LeakSanitizer's sandbox
exit scan; leak detection was not disabled. These are host results only.
