# fx-swgl-sse: exact Pentium III software spans

Research and implementation decision, 2026-11-04 (checked with `date -Is`).
Directive: [fx-swgl-sse](../directives/fx-swgl-sse.md).

## Primary research before implementation

- [Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html),
  [Volume 1, chapters 9–10](https://www.intel.com/content/dam/support/us/en/documents/processors/pentium4/sb/25366521.pdf):
  CPUID.1:EDX supplies CMOV (15), MMX (23), FXSR (24), SSE (25).
  SSE requires OSFXSR/OSXMMEXCPT; MMX aliases x87 registers and requires
  EMMS before returning to floating-point callers. Use SSE1 integer MMX
  operations, no SSE2/AVX and no floating-point approximation. Keep the
  scalar traversal and arithmetic available as the exact reference.
- [Microsoft IsProcessorFeaturePresent](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-isprocessorfeaturepresent):
  feature 6 reports usable SSE. Combine the personality's availability
  report with CPUID; never select SIMD from CPUID alone. Native CiukiOS
  tasks intentionally have SSE disabled and retain scalar rendering.
- [OpenGL 1.1](https://registry.khronos.org/OpenGL/specs/gl/glspec11.pdf),
  sections 3.5, 3.8, 4.1 and appendix A: retain coverage, depth, texture
  filtering, interpolation and fragment ordering. Use exact rational
  projection for every fragment within span segments, including signed Q;
  no affine approximation. Integer packed bilinear interpolation must round
  once at the same point as scalar interpolation. No output tolerance is
  granted for this optimization: all attachment bytes must match.
- [Microsoft generic and hardware OpenGL implementations](https://learn.microsoft.com/en-us/windows/win32/opengl/generic-implementation-and-hardware-implementations):
  software rendering remains valid independently of driver acceleration.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc26_5.htm` and
  `wrkc28_8.htm` in the integration checkout: acceleration is driver supplied;
  incompatible drawing may use the DIB engine. Do not bypass the hardware
  admission probe or change requested resolution/pixel format.
- S3 [RE046-B Savage4 Registers](https://bitsavers.org/components/s3/Savage4/RE046-B_Savage4_Registers_199904.pdf),
  MM48C24, printed p. 228 (local retained PDF used after upstream HTTP 403),
  and the supplied driver pack `UIU/A1/s3ssav.dll` (disassembled in place):
  driver/clock qualification is independent of CPU span execution. This
  change introduces no GPU-register or admission change. The refused T23
  3D probe cannot be reclassified as accelerated by a software speedup.

## Repository audit and scope

`src/kernel/core/fpu.c` already selects both SSE control bits for FXSR/SSE
Win32 threads, temporarily enables OSFXSR to save/restore lazy owners, and
initializes aligned per-thread images. `src/kernel/arch/fpu.asm` uses FXSAVE
and FXRSTOR. Native tasks keep their intentional scalar policy. Extend host
preservation evidence rather than broadening that ABI.

The unmodified existing Quake-style cost model at 640x480 reports 743,824
LOD evaluations, 4,350,208 texel fetches, 1,087,552 texture stages and
2,918,528 attribute steps per frame. The model charges 89.3M, 52.2M,
43.5M and 35.0M cycles respectively; 9,000/13,800 vertices cost 1.98M/3.04M.
These are analytic coefficients, not measured T23 instruction timings.
Baseline host frame times in this run: 48.587/52.301 ms (one/two passes).
Implement bounded packed sampling, environments, fog and common blends;
retain scalar fallback for unsupported fragment states. No per-pixel
allocation, lock or syscall is added. Measurements and final checks follow
in the implementer report.

## Implemented behavior and host evidence

The scalar worker keeps the original rational span traversal. The packed
worker instantiates that traversal with four 16-bit channels, exact bilinear
32-bit accumulations, exact rounded division by 255, RGB/RGBA texture
environments, fog and the three common blend pairs. Stencil tests, clamp
borders, other internal formats/environments and other blend pairs retain
the scalar worker. RGB565, masks, alpha tests, dual targets and D16/D24
remain exact in the admitted packed paths. No geometry or vertex-transform
precision changes.

Constant horizontal Q permits a segment certificate for LOD. Bound each
affine determinant at both ends (including an interior zero crossing), take
maxima of the lower/upper bounds, and reuse a sampling decision only when
both bounds agree. Project every fragment with the original exact rational
arithmetic, including negative or near-zero Q. Uncertain bounds, varying Q
or unsafe shifts use per-fragment LOD. Prepare certified filter selection
once per segment and omit horizontal updates of planes with zero X gradient.
Fully occluded spans never attempt a certificate. This is an independent
implementation on this branch; the separate perfgl branch is not merged.

Clang 23 implements its MMX intrinsics with SSE2. The authored operations
therefore use explicit MMX assembly operands. The target build checks all
objects, confines MMX/SSE1 to `triangle_packed`, requires an SSE1 operation
and EMMS, and rejects SSE2/AVX. The final worker uses PSHUFW; native SDK
compilation excludes this worker entirely.

`sw_state` is private but crosses the process-local OpenGL/GDI provider
interface. Its protocol is bumped from 2 to 3 so an older DLL cannot accept
the new state layout. No public SDK header or kernel ABI is changed.
Context-local `GL_SW` open/close records report selected CPU capabilities
and actual packed/scalar triangle attempts. They are bounded and emitted
outside the fragment loop; no per-pixel lock, allocation or syscall is added.

Host evidence is in `build/codex/fx-swgl-sse-report.md` with exact commands:
eight broad UBSan GL methods pass; the dedicated CPU/sample/LOD/attachment,
target DLL/SDK and actual host XMM scheduler tests pass; production lazy FPU
owner tests pass. The default ASan/UBSan replay reaches its assertions and
checksums, then LeakSanitizer cannot perform its exit scan in this sandbox.
Leak detection has not been disabled and remains unqualified.

After the review follow-up, five alternating A/B medians at 640x480 show
**2.174–2.278x**, exceeding the directive's **2x** host target in both depth
formats and one/two-pass workloads. Four original Quake-style frame checksums
are unchanged. These are modern-host synthetic results, not T23 frame-rate
evidence. No output tolerance is introduced: packed/scalar equality is
byte-exact. The original hardware admission refusal remains independent.

## Follow-up research and exactness decision

Rechecked the primary sources before the follow-up changes. Intel SDM volume 1,
sections 5.4–5.8 and 10.4, identifies PMULHUW as an SSE1 MMX operation;
PADDQ/PMULUDQ belong to SSE2 even with MMX operands, PSHUFB to SSSE3.
Operand-free instructions also need opcode admission. Use explicit baseline,
x87 and MMX/SSE1 opcode allowlists for both objects and the final DLL,
with separate operand checks and worker confinement in objects. Unknown
instructions fail the build. Add negative controls for the lead's four cases.

OpenGL 1.1 appendix A and section 4.1 require repeatable fragment arithmetic
and ordered tests/writes. Further span optimization may hoist an invariant
integer calculation or advance its exact quotient/remainder; it may not
approximate perspective, alter filtering or change attachment values. Keep
the scalar worker and original replay checksums as independent acceptance
criteria. Decouple replay depth/blend/dispatch inputs and explicitly compare
D24 neighbours above 65535 for all eight depth functions with writes on/off.
The Windows 98 Resource Kit sections cited above were reread in the read-only
integration checkout; software optimization does not change GPU admission.

The line-sampling host profile locates the largest remaining cost in the
bilinear MMX unpack/pack chain. Explicit register operands avoid Clang's
repeated stack stores for memory alternatives. Intel SDM 9.6 (PMADDWD) and
10.4 (PSHUFW) permit an exact signed multiply-add after subtracting 32768
from each unsigned horizontal sum. Add back 32768*256 plus the original
32768 rounding bias before shifting by 16. This preserves single-rounding
bilinear results with 32-bit intermediates. PSHUFW can broadcast alpha
inside MMX without an integer-register round trip. These remain dispatched
MMX/SSE1 operations; no floating-point conversion is used.

Triangle colours whose affine planes have zero X/Y gradients are invariant:
prepare their packed representation once, retaining the original per-fragment
conversion for varying colours. The renderer adds no new state field.
[Clang's force_align_arg_pointer contract](https://clang.llvm.org/docs/AttributeReference.html#force-align-arg-pointer)
explicitly supports SSE functions called with legacy 4-byte stack alignment.
Mark the packed worker accordingly and execute a freestanding host i686
regression with all four incoming stack residues. This supplements the PE
disassembly check and uses naturally aligned attachments offset from 16-byte
boundaries. It exercises Linux's native i686 execution, not CiukiOS scheduling.

Follow-up verification passes the opcode negative controls, decorrelated
replay, 192 explicit D16/D24 depth cases, 34 explicit packed states, all
65,536 bilinear weight pairs and 432 signed-Q LOD threshold/zero-crossing
cases. The compiled i686 fixture verifies stack realignment in disassembly;
its runtime result is explicitly skipped because the sandbox rejects its
32-bit exit syscall (SIGSYS). Default LeakSanitizer remains blocked with
leak detection unchanged. See the report's exact commands and limitations.

## Lead validation commands

From the integration checkout, after its canonical build, the focused
acceptance command is:

```sh
free -m
systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0 -- \
  python3 -B scripts/test/run.py acc-t23 --profile qemu-t23 \
  --image build/f0/ciukios.img --case acc-quake3
```

Run the entire `acc-t23` suite before a hardware image. The runner owns its
qcow2 overlay, pinned BIOS, QMP and bounded serial capture; the selected
profile uses Pentium III/TCG, 512 MiB and a single CPU. No guest validation
or image build was performed. The report discloses failed scope/QEMU
invocations caused by a report-writing heredoc delimiter collision; no
scope, running QEMU process or guest evidence resulted.

The next T23 trial must show a `GL_SW phase=open` record with `caps=7` and
`worker=mmx-sse1`, followed at normal context close by `packed_draws>0`.
Unsupported states may also increment `scalar_draws`; these counters never
claim GPU execution. Correlate them with Quake's existing start/activity/exit
records and the 640x480 present lease/first-frame records. A refused Savage
probe must still report `hardware=0`. Require no #UD/#NM/#XM fault or crash,
normal exit and a responsive restored desktop; record the image SHA-256 and
compare the same requested scene/timedemo and mode on hardware. The host
2x target is met; host gains alone do not qualify the hardware image.

## integ19 merge round 3: research and integration decision

Checked `date -Is`: `2026-11-04T17:06:26+01:00`, before resolving conflicts.
Reopened the [OpenGL 1.1 specification](https://registry.khronos.org/OpenGL/specs/gl/glspec11.pdf)
(sections 3.5, 3.8, 4.1 and appendix A): retain exact coverage, projection,
sampling and fragment results against the independent division-based oracle.
Keep perfgl's lazy per-row scalar LOD certificate in the extracted scalar
worker, and swgl-sse's conservative certificate/filter cache in the packed
worker. Both reset every row and run only after early-depth survival.
Keep both work-counter assertions, including scalar LOD reduction.
The scalar bound-count cap is checked on forced-scalar replay: packed also
certifies short spans to cache filter selection, so its raw attempt count
differs. Keep its separate LOD/attribute-step limits and the same pixel
checksums on both paths; do not weaken either worker's existing work limit.

Rechecked [Intel SDM volume 1](https://www.intel.com/content/dam/support/us/en/documents/processors/pentium4/sb/25366521.pdf)
(MMX/EMMS and SSE OS support), Microsoft's
[processor-feature query](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-isprocessorfeaturepresent)
and [x86 calling conventions](https://learn.microsoft.com/en-us/cpp/cpp/argument-passing-and-naming-conventions?view=msvc-170),
and [Clang stack realignment](https://clang.llvm.org/docs/AttributeReference.html#force-align-arg-pointer).
Compared with `core/fpu.c`, task allocation and the dispatched worker:
preserve CPUID plus OS gating, per-thread aligned FXSAVE/FXRSTOR images,
CR4 policy, stack realignment, SSE1/MMX opcode audits and EMMS. The existing
kernel implementation needs no merge change; retain the new XMM/MXCSR tests
and the lead's `PROC_TEST_REAL_POSIXPATH` fixture guard.

Reopened Microsoft's [OpenGL implementation overview](https://learn.microsoft.com/en-us/windows/win32/opengl/generic-implementation-and-hardware-implementations)
and [SwapBuffers contract](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-swapbuffers).
Read Resource Kit `wrkc26_5.htm` and `wrkc28_8.htm` in the lead checkout's
read-only `build/rskt`. Preserve perfgl's synchronous direct-source
presentation, lifetime/lease checks and opt-in frame telemetry. Preserve
separate software CPU-dispatch telemetry and the private provider version 3.
The [S3 RE046-B register manual](https://bitsavers.org/components/s3/Savage4/RE046-B_Savage4_Registers_199904.pdf)
fetch returned HTTP 403; rechecked MM48C24 in the retained local primary PDF.
GPU admission and its diagnostics remain as already integrated; this merge
does not change the power/register contract or qualify hardware.

Integration host evidence: the complete render3d suite passes 26 methods;
the focused final-source GL UBSan run passes 11 methods; packed UBSan passes
five methods with the i686 runtime explicitly skipped; kernel mechanisms
pass 589,298 checks, and two native renderer checks retain their hashes.
The complete default GL run and packed replay reach their functional checks
but fail at LeakSanitizer's sandbox-blocked exit scan; no leak option was
changed. The i686 fixture compiles and passes prologue/ISA checks, but its
exit syscall is denied, so runtime qualification remains open. Exact commands,
source-preservation/nm evidence and limits are in
`build/codex/beta-img19-report.md` and `build/codex/integ19-merge.md`, round 3.
