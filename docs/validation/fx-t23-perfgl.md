# fx-t23-perfgl: img18 rendering path and exact software work reduction

Research checked on 2026-11-04, before implementation. Directive:
`docs/directives/fx-t23-img18.md`, item 2. The implementer's detailed commands,
measurements and outstanding hardware evidence are in
`build/codex/fx-t23-perfgl-report.md`.

## Evidence and sources

The supplied img18 log refuses the minimum Savage 3D probe at phase 7:
expected `004080c0`, actual zero, with a completed command stream and the
2D engine retained. Quake III pid 25 subsequently presents 23 software frames
through the copy lease. Its last presentation summary reports 22,849 us
average, 31,320 us maximum, 1,228,800 bytes and 40 bands per frame. Main-thread
activity is predominantly user time. These records establish software
fallback, not slow execution of Quake's triangles on Savage hardware.
The old probe overwrites `actual` with the copy pixel when that differs;
therefore it does **not** prove that both color and copy were black. Its
`expected=004080c0` also means the subsequent D16 check did not fail (that
would replace `expected` with 16384). The precise color/texture/copy defect
needs separate readback records and hardware confirmation.

Primary sources checked:

- S3 [Savage4 Registers RE046-B](https://bitsavers.org/components/s3/Savage4/RE046-B_Savage4_Registers_199904.pdf),
  printed p. 228, MM48C24. Read from the lead's local PDF at
  `build/lead-scratch/savage-doc/savage4_registers.pdf` in the integration
  checkout; the web fetch was unavailable. Bit 13 is reserved. Automatic
  3D clock management is bit 0; bit 8 controls the clock when automatic
  management is disabled. `3f17` agrees with S3's `1f17` in the documented
  bits. The analysis note's proposed bit-13 gate is unsupported.
- [Mesa 7.7](https://archive.mesa3d.org/older-versions/7.x/7.7/MesaLib-7.7.tar.bz2),
  `savagestate.c`, `savage_3d_reg.h`, and
  [Linux v6.1 Savage](https://github.com/torvalds/linux/tree/v6.1/drivers/gpu/drm/savage),
  `savage_drv.h`, `savage_state.c`: checked the retained local source copies
  under the integration checkout's `build/downloads/f7-sources/`. BCI
  TRILIST, vertex skip fields and the minimum state match these sources;
  that agreement does not establish correct rendering on this revision.
  S3's supplied `UIU/A1/s3ssav.dll` and compressed `ssicdnt.dl_` remain
  local research inputs. Rechecked the display driver's instruction at
  VA `2f5c8`: it writes `1f17` to `[eax+48c24]`. The broader ICD comparison
  is in `fx-savage3d2.md`. No binary is incorporated or redistributed here.
- Microsoft, *Windows 98 Resource Kit*, `wrkc26_5.htm` (Graphics
  Compatibility Options), `wrkc28_8.htm` (graphics architecture), read
  from `/home/peronslayer/Desktop/CiukiOS/build/rskt/`. Hardware functions
  belong in the device driver; unsupported/faulty acceleration may fall
  back to the DIB engine. This supports retaining the qualification gate.
- Microsoft [generic and hardware OpenGL implementations](https://learn.microsoft.com/en-us/windows/win32/opengl/generic-implementation-and-hardware-implementations)
  and [pixel formats](https://learn.microsoft.com/en-us/windows/win32/opengl/porting-device-contexts-and-pixel-formats):
  API/pixel-format availability alone is not proof that a GPU executed a frame.
- Microsoft [PIXELFORMATDESCRIPTOR](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-pixelformatdescriptor),
  `PFD_SWAP_COPY`, and [SwapBuffers](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-swapbuffers):
  retain this driver's advertised back-to-front copy behavior and preserve
  front contents when presentation fails. The copy-source optimization
  removes only redundant staging before the synchronous kernel call.
- [OpenGL 1.1](https://registry.khronos.org/OpenGL/specs/gl/glspec11.pdf),
  sections 3.5, 3.8.1 and 4.1: preserve interpolation, mip/filter selection,
  and alpha/stencil/depth order. No automatic resolution, depth precision,
  filtering or perspective-quality reduction is authorized by this fix.

## Implementation decisions

1. Keep the Savage power sequence and pixel qualification strict. Improve
   the failed-minimum evidence to distinguish color, copy and depth values
   and include the exact emitted state/vertex words without additional
   register reads or unqualified admission. After a restored initial pixel
   mismatch, run two bounded diagnostic triangles in the same 64x64 scratch:
   solid color without Z, then solid color with LESS/D16. Both retain the
   original refusal, use the existing worker deadline and restore rules,
   and distinguish texture failure from primitive/depth failure.
2. The existing Quake-style host profiler charges 743,824 LOD evaluations
   per 640x480 frame. Prove a constant sampling decision over a horizontal
   span when its exact Q plane is constant. Each truncated UV plane is
   monotone, so each derivative numerator has its extrema at the exact
   truncated endpoints. Bound the maximum footprint and reuse a decision
   only when both bounds choose the same filter/level (or exact fractional
   LOD for trilinear); otherwise retain per-fragment evaluation. Signed
   coordinates, mip boundaries, slivers and overflowing shifts retain the
   existing exact path. Never use an affine approximation.
3. A tightly packed 32-bit software attachment already has the lease's
   format. Submit that stable source to the existing synchronous copied
   syscall directly. Keep conversion/padding staging for other layouts;
   preserve swap-copy front/back semantics and all lease checks.
4. Add opt-in first-frame/periodic GL diagnostics (`CIUKI_GL_CENSUS` set to
   a valid census period) with queued hardware
   commands, software draws, admission state and presentation path. Counts
   are cumulative and hardware queuing alone is not completion evidence;
   `path=gpu` additionally establishes successful provider presentation.
   These complement CPU and kernel presentation records and do not estimate
   hardware FPS.

Host fixtures and cost models cannot prove restored Savage acceleration or
playable Quake III on the T23. The next hardware trial must do that.

## Review follow-up decisions

Before the review fixes, rechecked Microsoft's linked swap-copy and
SwapBuffers documentation, OpenGL 1.1's sampling rules, and the Resource Kit
graphics fallback sections above. The S3 PDF and Linux upstream fetches were
unavailable; the retained primary-source copies remain the research inputs.
Recurring presentation records will require the existing `CIUKI_GL_CENSUS`
opt-in, including path changes and size records. Normal presentation must
never enter the blocking debug/serial sink for these records.

The two auxiliary minimum draws are diagnostic only. Keep the original
minimum phase deadline and reserve the marker-clear budget during them.
Classify their budget exhaustion separately; preserve the original pixel
refusal only when the shared engine is restored and contained. Failed
containment must retain its fault handling and marker. Add owner tests for
expiry before both draws and during restored readback, plus a failed
containment case. Add distinguishable-mip threshold cases and a paused
direct-source swap test covering competing GL work and lease invalidation.

## Host evidence

Five alternating before/after runs of the existing instrumented synthetic
Quake replay preserve every checksum. At 640x480, per-pixel LOD evaluations
fall from 743,824 to 143,490 (80.71%), with 47,090 bounded-span attempts.
Median host frame times fall 50.616→42.665 ms for one pass and
54.593→47.579 ms for two passes. The existing PIII-933 model, including a
1000-cycle charge per bound, estimates 6.42% and 5.79% fewer cycles.
These are synthesized host workload results, not T23 game FPS.

The old renderer fails the new LOD-work bound; the old presenter fails the
packed-XRGB swap test with allocations disabled. Both pass after the change.
The final GL UBSan run passes eight methods, including 6000 span cases
(5022 certified and checked against division-based sampling), 20000 LOD
cases, 1500 raster comparisons, front-flush throttling and all GL/Quake
goldens. Native offscreen scene digests also remain unchanged.

The render3d suite runs all 25 methods: 24 pass initially, with only the
owner fixture's obsolete 24-packet/one-triangle/one-copy expectation failing.
That assertion is updated to exactly 72 packets/three triangles/three copies
for the initial minimum plus diagnostic jobs, with all new records and
containment required; the complete owner method then passes. The suite also
compiles 15 production i686 objects, checks the stack limit and absence of
renderer FP/SIMD, and finds 116 unique external definitions. Savage family
(one method), qualification (12) and native offscreen/sanity (two) pass.

Default ASan/UBSan GL runs complete their functional assertions, then fail
LeakSanitizer's ptrace-dependent exit scan in the implementer sandbox. Leak
detection is not disabled to turn those exits green; they require a lead
rerun outside the sandbox. The native offscreen test retains its existing
repository-selected sanitizer settings. Exact commands, results and limits
are in the implementation report.

No public ABI/SDK header changes require an ABI-oracle update or API-reference
regeneration. Separate `nm` audits find one `gl_debug_write` and no duplicate
strong external definitions in the Win32 host executable or native libgl
archive. No upstream code is imported.

## Review follow-up evidence

The full current-source render3d run passes all 25 methods, including 37
owner boot variants and 24 allocation-failure cases. Five added diagnostic
expiry variants retain the original phase-7 refusal, clear the marker,
keep 2D acceleration, and return claims/cache; an additional uncontained
hardware timeout retains the marker and quarantine. Scratch sources that
remove the diagnostic budget fix fail variant 31 as expected.

GL regressions cover a saturated sink with 64 alternating paths, opt-in
recording, and direct-source swaps paused halfway through reading. Competing
context deletion waits on the GL lock; generation change or revocation
rejects stale completion without updating front contents. Removing the
telemetry opt-in gate makes the saturated-sink assertion fail as expected.
Added LOD checks cover 168 constant-footprint cases and 78 crossing
fallbacks with distinct mip colors. A production triangle exercises three
consecutive certified/fallback/certified rows, matching independent pixels
and the sum of separate-row LOD work. ASan functional checks complete, with
LeakSanitizer exit scanning still blocked by the sandbox's ptrace policy.
See the report's follow-up table for exact commands and final results.

Final follow-up verification also passes eight GL UBSan methods, two
production presenter methods (including revocation while reading and a
paused native write), and two native offscreen/sanity methods. The symbol
audit finds 2813 unique strong definitions in the Win32 UBSan executable
and 715 in native libgl, with one `gl_debug_write` each. No public ABI or
SDK header was changed, so no new layout oracle/API-reference entry is
required. Decisions needed: none for these fixes. Lead integration,
LeakSanitizer outside this sandbox, and T23 hardware confirmation remain.
