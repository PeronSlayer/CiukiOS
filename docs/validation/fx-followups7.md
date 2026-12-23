# fx-followups7: review follow-ups of the upd13r lanes and two red host suites

Directive: `docs/directives/fx-followups7.md` (lead, 2026-12-07). Host evidence
only; no QEMU, no image. Base `9958bff9b` (upd13r).

## 1. q3dm17 F1: the Savage owner's clock with a calibrated TSC

`tests/host/savage2d_test.c` `hw_clock_case` sets `g_cpu_tsc=true` and
`g_tsc_per_ms=1130000` (the T23's 1.13 GHz) and drives `hw_now`
(`s3savage/owner.c`) from a stubbed `ktime_cycles`, against the exact formula
the clock used before fx-q3dm17 (`cycles / per_ms * 1000 + cycles % per_ms *
1000 / per_ms`). It checks the scale published by the first call
(`mult=3892076558 shift=42`, equal to `tsc_scale_init`), readings from 1 cycle
to `UINT64_MAX` within the header's bound `1 + exact * 2^-32` and
nondecreasing, a fresh cache, that the steady path uses the cached pair (a
zeroed `mult` reads zero), recomputation when the calibration changes, the
exact division and no cache for `per_ms=999`, and the tick clock without a TSC
or before calibration. Mutation check: dropping `hw_scale.mult = s.mult` in
`owner.c` fails the case (restored afterwards).

## 2. q3dm17 F2: the uncalibrated safe-point interval

Decision: the comment was wrong, the code is kept. `hw_poll_bulk_point` without
a calibrated TSC does `reads += stores` and yields from 64. The write-combining
store passes up to `HW_POLL_BULK_WC_WORDS` (256) stores per point, so it yields
at every full part, every 256 stores (at most 256 x 0.4 us = 102 us at the
owner's stalled rate, inside R1); the uncached loop passes 32 per call and so
yields every 64. `src/kernel/include/ciuki/hw_delay.h` now says so next to both
defines. No code change, no host test change (the bus-model test
`test_savage_bciwc.py` still passes).

## 3-5. e500cursor L1, N1, L2

See the follow-up section of `docs/validation/fx-e500cursor.md`.

## 6. `test_gpuhist` link failure

`gpuhist_physical_owner_test.c` links `s3virge/driver.c` and `trident/driver.c`
(the Trident and the two S3 ViRGE builds). Commit `745fa6515` (fx-hlaccel
round 2 part 3, 2026-12-03) added `{s3v,trident}_port_{resident_rows,
adjust_frame,wait_vblank}` (third_party `ciuki/s3v_port.[ch]`,
`trident_port.[ch]`) and their callers in the two drivers (`wait_vblank`,
`flip`, `resident_release`), and updated `s3virge_ddx_test.c`,
`trident_ddx_test.c` and the models but not this fixture. The fixture now
defines the three entries per family (`PORT(name)`), counted as port touches
and returning success, beside the other DDX stand-ins. `test_gpuhist` (16
tests) is green.

## 7. `test_render3d` in parts

Measured 2026-12-07 (this host, one test at a time, `nice -n 19`, another lane
running meanwhile). Whole-suite sum about 88 minutes. Tests of 100 s and
more (seconds): `test_fullsize` over 900 (killed; 1547 by call),
`test_t23_img30_edge_and_fence` over 900 (killed; 1206 by call),
`test_t23_img34_unmipped_level` 723, `test_background_qualification` 508,
`test_t23_img26_admission` 348, `test_precision_not_gated` 260,
`test_t23_img29_stream_windows` 194, `test_sampled_shaders` 127; the other
tests sum to about 640.

The two over-limit tests are sequences of independent
`fullsize3d`/`attachments3d` calls that each start from `prepare()`; their
per-call times (s): fullsize 195, 319, 498, 3.5 x 3, 0, 194, 3.5 x 2, 36, 37,
37, 51, 66, 37, then four under 1; img30 194, 505, 506, 1 (and two empty
`img30-power` calls); img34 93, 118, 297, 184, 10. The C fixture
(`savage3d_fullsize.inc`, `savage3d_backend_test.c`) reads
`SAVAGE3D_SHARD`: `first-last` or `first-` runs only the calls in that range,
`count` prints the call count; unset, everything runs. `test_render3d.py`
has nine parts (`PARTS`), measured 2026-12-07 at 538, 563, 609, 691, 629, 703,
658, 630 and 568 s (parts 4 and 9 after one rebalancing; every part exit 0,
`timeout 900`), selected with
`--part N`, listed by `--list-parts` and verified by `--check-parts` (every
test method once, every call of every sharded case once, the last range of a
sharded test open). `scripts/test/host_kernel_tests.sh` runs the parts in
sequence. Running the file without options still runs the whole suite.

### fx-hostred (2026-12-23): ten parts

On the integration tree a4446a3dd every entry of the nine parts was run alone, one entry per process, under
`nice -n 19` and `timeout -k 30 900` with the suite's default sanitizer (`-fsanitize=undefined`, no
`CIUKI_DISPLAY_ASAN`). All 59 entries exited 0. The parts took 524, 591, 655, 751, 659, 694, 674, 616 and 616 s
(5780 s in all). Part 4 is the 744 s an idle-priority sweep reported; under load it nears the 900 s bound.

Entries of 100 s and more (seconds): img30 call 1 566, call 0 217, call 2 524, calls 3- 21; `test_fullsize` call 0
207, call 1 333, call 2 560, calls 3-9 236, calls 10- 294; img34 calls 0-1 231, call 2 326, calls 3- 218;
`test_background_qualification` 523, `test_t23_img26_admission` 425, `test_precision_not_gated` 269,
`test_t23_img29_stream_windows` 245, `test_sampled_shaders` 132, `test_optional_formats` 112. The other 41 entries
take 0-58 s each.

Every test builds and runs its own binary (`build_run` compiles before each run), so an entry does not depend on
another part's outputs. The entries were repacked by these times into ten parts of 591, 581, 582, 580, 557, 578, 595,
570, 561 and 585 s (sums of the entries' times). One heavy entry per part, with the remaining time filled by the small
ones. The single calls remain the floor: img30 call 1 (566 s) and `test_fullsize` call 2 (560 s) each run in one
`fullsize3d` call and cannot be sharded further by `SAVAGE3D_SHARD`. `--check-parts` passes (every test once, every call
of every sharded case once). `scripts/test/host_kernel_tests.sh` loops over `--list-parts`, so it runs the tenth part
without a change. The two largest repacked parts were then run as parts, under the same conditions: part 7 took
573 s and part 10 took 596 s. Both exited 0.
