# fx-bc-d3d: pinned Wine Direct3D candidates

## P2 review decisions

Primary sources checked for review `fx-bc-d3d-review-1221.md`:
Microsoft [shading modes](https://learn.microsoft.com/en-us/windows/win32/direct3d9/shading-modes),
[triangle strips](https://learn.microsoft.com/en-us/windows/win32/direct3d9/triangle-strips)
and [triangle fans](https://learn.microsoft.com/en-us/windows/win32/direct3d9/triangle-fans)
define the D3D provoking vertex. In zero-based draw order it is the first
vertex of each list primitive, vertex i of strip primitive i, and outer
vertex i+1 of fan face i. OpenGL 1.1 section 2.13.7 and table 2.9 select the
last vertex instead ([specification](https://registry.khronos.org/OpenGL/specs/gl/glspec11.pdf)).
The pre-P2 adapter forwarded the original stream with GL_FLAT, losing that
convention. Expand flat strips/fans into independent primitives and supply
the D3D provoking diffuse color at every emitted vertex. Preserve the odd
strip triangle's winding, indices, positions and texture coordinates.
Gouraud streams retain their original topology.

Microsoft [D3DFILLMODE](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dfillmode)
requires point, wireframe or solid polygon rendering. The rasterizer descriptor
already contains the requested mode, but the pre-P2 adapter ignored it. Set both GL
polygon faces on every draw using the existing GL 1.1 PolygonMode path.

Microsoft [depth bias](https://learn.microsoft.com/en-us/windows/win32/direct3d9/depth-bias)
defines a slope term plus a constant term, including wireframe triangles.
The pre-P2 adapter applied neither, cleared DEPTHBIAS, but inherited
SLOPESCALEDEPTHBIAS. Use the review's permitted refusal: clear both capability
bits and reject nonzero constant/slope bias in ValidateDevice and at the draw
boundary. Do not claim support from the presence of a GL entry point alone.
Positive/negative values and zero restoration are tested through real D3D9 COM.
No kernel or public SDK ABI change is needed.

The local read-only Windows 98 Resource Kit chapter 12
(`/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc12_1.htm`, DirectX overview)
was checked again: expose the adapter's actual rendering facilities. No
Resource Kit material is copied or redistributed.

### P2 functional and build evidence

The real pinned Wine COM fixtures now check flat diffuse colors for all six
primitive types, both direct and reverse-indexed storage, with alternating
strip winding checked under culling. D3D fan faces use successive outer
provoking vertices. Point/wireframe/solid pixel samples and transitions back
to solid are checked; D3D9 rejects positive/negative constant and slope bias,
accepts restored zero (including negative zero), and exposes neither bias cap.
All five new P2 selectors fail against the complete preserved pre-P2 renderer;
all 15 old/new selectors and six D3D7/8/9 software/Savage scenes pass after the
fix. Original RGB checksums remain `065cc9c5`; D3D8/9 Savage fixtures still
record 24 draws / 1,633 MMIO writes and D3D7 records 4 / 258. Flat and non-solid
work may use the coherent GL software fallback within the Savage route.

Two clean i686 builds reproduce their final PE bytes and patch inputs; all
six PE fixtures and private Wine ABI assertions compile. Eager imports close,
and llvm-nm again finds 4,198 strong static-library definitions without a
duplicate. The final WineD3D SHA-256 is
`1c7f559fa42fe17472938c8c4e56718ce8c55078088257cf469794c9d5def302`;
`config/wine-d3d.json` retains unqualified status for every candidate.
No public SDK or kernel ABI header changed. The full D3D suite has 17 passes,
two failures and one error at retained LeakSanitizer exit scans, and one
pre-PE SIGSYS skip. The separate ASan/UBSan renderer run reaches all six
scene PASS markers without ASan/UBSan diagnostics, then all six processes
fail the retained LSan ptrace exit scans; leak freedom remains unverified.
Exact commands, sanitizer results and remaining runtime gates are in `build/codex/fx-bc-d3d-report.md`. Earlier sections retain their
historical evidence for earlier source states.

## Review fix decisions

The [D3D9 viewport mapping](https://learn.microsoft.com/en-us/windows/win32/direct3d9/viewports-and-clipping)
maps positive clip Y towards the top of the target. GL readback already reverses
rows; projection must preserve clip Y. Apply the half-pixel translation required
by [D3D9 integer pixel centres](https://learn.microsoft.com/en-us/windows/win32/direct3d9/rasterization-rules)
to XYZ as well as XYZRHW, and test both windings against
[D3DCULL](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dcull).
Render-to-texture uses the same mapping and must not introduce another flip.

The current GL drawable has no alpha channel. Keep alpha-bearing formats for
sampling, but refuse them as render targets, both in format queries and resource
creation, as required by [D3DFORMAT channel semantics](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dformat).
Likewise, remove conditional NPOT support from
[D3DCAPS9](https://learn.microsoft.com/en-us/windows/win32/api/d3d9caps/ns-d3d9caps-d3dcaps9)
and reject NPOT sampled textures before upload; arbitrary-size plain surfaces
remain supported. These are capability corrections, not new GL extensions.

Audit fog, lighting and texture stages for inherited capabilities which exceed
the adapter: clear every fog capability family, retain zero lighting caps, and
make ValidateDevice reject unsupported state combinations instead of claiming
one successful pass. Test texture-factor stages without a bound texture, stage
disable, culling and [scissor rectangles](https://learn.microsoft.com/en-us/windows/win32/direct3d9/scissor-test)
through real D3D8/9 devices. Sources checked include Microsoft's
[render states](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3drenderstatetype),
[texture operations](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dtextureop),
[arguments](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dta),
the pinned [Wine adapter](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/wined3d/directx.c),
and [OpenGL 1.1](https://registry.khronos.org/OpenGL/specs/gl/glspec11.pdf).
Microsoft's [texture blending cascade](https://learn.microsoft.com/en-us/windows/win32/direct3d9/texture-blending)
also specifies that NULL texture with COLORARG1=TEXTURE disables that stage and
all subsequent stages. A factor/diffuse-only stage must still execute without
a bound texture. The adapter uses a complete white GL texture for that case,
while preserving the NULL-texture cascade termination rule.
The [lighting state](https://learn.microsoft.com/en-us/windows/win32/direct3d9/lighting-state)
does not promise diffuse passthrough for XYZ lighting without normals; that
unsupported lighting combination is rejected by ValidateDevice. POSITIONT
input remains prelit and ignores the lighting enable.

### Review fix evidence

The complete pre-fix patch was replayed with the new real COM regressions:
all five selectors (`geometry`, `alpha`, `npot`, `states`, `texture-stage`)
fail for both D3D8 and D3D9. The corrected native routes pass all six D3D7/8/9
software/Savage scenes and all ten regression subcases. Geometry checks cover
each pixel of an asymmetric rectangle in an offset viewport, both orders and
all cull modes, integer-centre diagonal coverage, and XYZ-to-texture-to-XYZRHW
sampling. Scissor checks cover draw/clear, empty rectangles and viewport
intersection. The expanded D3D8/9 Savage scenes add 24 draws / 1,633 MMIO writes;
the D3D7 scene retains 4 / 258. Original RGB checksums remain `065cc9c5`.

Two clean i686 candidate builds reproduce, six PE32 fixtures compile, imports
close, and llvm-nm finds 4,198 strong definitions with no duplicates. The D3D
suite has 17 passes, two failures and one error at retained LSan exit scans,
and one pre-PE SIGSYS skip. Explicitly instrumented native scenes reach all
functional PASS checks without ASan/UBSan diagnostics, then fail their LSan
ptrace exit scans. ABI comparisons print 3,676 PASS checks but the command
also remains non-green at the i386/LSan restrictions. API-reference generation
and check pass. Exact commands, logs, DLL hashes and qualification gates are
in `build/codex/fx-bc-d3d-report.md`. Historical round-3 counts below describe
the earlier source state, before these review regressions were added.

## Round 3 renderer decision (2026-11-06)

The Windows 98 Resource Kit chapter 12 describes Direct3D as an API over the
adapter's actual rendering facilities. Microsoft's [fixed-function FVF
contract](https://learn.microsoft.com/en-us/windows/win32/direct3d9/fixed-function-fvf-codes)
and [rasterization rules](https://learn.microsoft.com/en-us/windows/win32/direct3d9/rasterization-rules)
permit the D3D8/9 fixed-function route on older adapters; an API version is
not a promise of programmable shader hardware. Retain Wine 10.0 and its
modern GL adapter unchanged. Add a separate GL 1.1 adapter using Wine's
existing system-memory resource implementations, command stream and COM
wrappers, with actual WGL rendering through CiukiOS opengl32. This is a
rendering adapter, not NULLREF or WINED3D_NO3D. Its shader versions remain
zero, and unsupported resource formats/features must fail rather than gain
invented extensions. The upstream [adapter operations and CPU storage](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/wined3d/directx.c)
were checked in the pinned release source.

The [OpenGL 1.1 specification](https://registry.khronos.org/OpenGL/specs/gl/glspec11.pdf),
sections 3.6 and 4.3, defines depth-component pixel transfers. Implement the
missing depth upload/readback using the actual depth attachment and existing
fragment tests. This permits CPU-owned Wine depth resources to survive
clears, locking and render-target switches without FBOs or private kernel
records. GL uploads/downloads synchronize the existing hardware journal;
subsequent supported triangles still use Savage's qualified transport.
Texture-stage arguments follow Microsoft's [D3DTA](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dta)
and [D3DTEXTUREOP](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dtextureop)
contracts. The existing [ARB_texture_env_combine](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_texture_env_combine.txt)
implementation supplies independent RGB/alpha operations, diffuse/current,
texture/factor sources, complement and alpha replication. Equivalent classic
MODULATE/REPLACE states retain the qualified hardware route; other supported
combinations use the existing coherent GL fallback. Wine normally routes TEXTUREFACTOR only
through shader constants; the fixed-function adapter also receives its
command-stream render state. A separate constant/complement/alpha-replication
frame checks exact `7f7f7f` pixels through the real D3D8/9 device.

Native host checks and confined PE execution will be reported separately.
No physical hardware or original-title qualification follows from fixtures.

The native sanitizer also exposes Wine 10.0's intentional red-black-tree
sentinel: [RB_ENTRY_VALUE](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/include/wine/rbtree.h)
subtracts a field offset from a null pointer, even for an empty tree.
Preserve that exact sentinel using defined `uintptr_t` subtraction instead
of null-pointer arithmetic. The candidate-only patch retains the upstream
layout and iterator behavior. Zero-count command-stream array copies also skip `memcpy` when the
Windows API permits a null input array (notably Clear with zero rectangles).
The native sanitizer otherwise diagnoses a nonnull-contract violation even
though no bytes are transferred. The class of command-array copies is
covered by the same guard. Resource-release diagnostics also test optional
stream/index bindings before taking their resource field address. Native COM vtable calls intentionally alias
IUnknown with concrete interface types; native Wine/fixture objects exclude
UBSan's C function-type checker, while retaining address and other undefined
behavior checks. This is not PE32 calling-convention qualification.

## Round 3 execution and game-path coverage

Patch `0022-ciuki-fixed-function-gl.patch` is a separately compiled WineD3D
adapter; Wine's D3D7/8/9 COM implementations, resource references, state
blocks, streaming/index buffers and command stream remain responsible for
API, state and resource execution. The
adapter uses actual CiukiOS WGL/GL drawing and the GDI presenter. CPU-owned
color and D16 storage is kept coherent across texture uploads, render-target
changes, locking, COPY presentation and reset. The single-thread command
stream is selected by Wine's existing no-fence policy, without inventing
thread support in the host fixture. No kernel memory limit is changed.

`tests/host/win32/d3d/native_build.py` compiles the pinned Wine C sources for
the native host alongside CiukiOS GL/GDI and the actual render3d transport,
validator and Savage driver/model. Separate DLL globals are namespaced for
this native link; GUID objects are coalesced, as their separate PE modules
would do. The boundary fixture models one Windows 98 display/window,
clocks, locks and module lookup; factory pointers refer to the real Wine
implementations. It is not a substitute D3D renderer and does not use the
host's OpenGL or Wine runtime. The PE32 fixture compiles the same scene with
the pinned Windows headers; native C evidence never qualifies its ABI,
DllMain execution, real USER services or scanout.

All six native functional checks pass. Backbuffer-before, backbuffer-after
and GDI-client RGB FNV-1a are each `065cc9c5`. D3D8/9 also release/reacquire
the implicit backbuffer, Reset, check cooperative state, retain every managed
texel, present/check a green frame and release their COM resources. Their
caps expose zero shader versions (allowing the D3D8 0.0 tag bits), and actual
pixel-shader creation is rejected. The far quad uses indexed drawing, while
the near quad uses a streaming vertex buffer. D3D7 tests DirectDraw7 HAL
creation, textures, D16, indexed drawing and a clipped primary-surface blit.

The Savage model qualifies the actual 64x64 drawable with the production
qualification probes before the fixture. Counters are sampled *after* those
probes: each Wine scene adds four hardware draws and 258 MMIO writes.
The hardware scene uses a 64x64 bilinear/repeat texture sampled at texel
centres, within the existing affine qualification; it gives the same exact
four quadrants. The retained 2x2 point/clamp fixture exercises software GL.
Other states continue through GL's existing coherent fallback; no admission
check or hardware qualification is bypassed. A 64x64 host model is not
qualification of physical full-screen scanout or performance.

| DirectX game path | Implemented/host-executed evidence | Real-media status |
| --- | --- | --- |
| DX7 DirectDraw7 -> IDirect3D7 -> HAL device | Actual Wine device, XYZRHW/diffuse/UV, managed color texture, D16 LESS, DrawPrimitive and DrawIndexedPrimitive, lock/readback, clipper/primary Blt, GDI client checksum; software and Savage model pass | No individual original game executed or qualified |
| DX8 fixed-function fallback | Actual Direct3DCreate8/CreateDevice HAL + software vertex processing; FVF streaming/indexed draws, texture/sampler/alpha stages, D16, lockable backbuffer/COPY Present, Reset and managed retention; both routes pass | Lead must test installers and games selecting this advertised fixed-function path |
| DX9 fixed-function fallback | Actual Direct3DCreate9/CreateDevice and equivalent draw/present/reset sequence; shader caps 0.0 and real shader-creation refusal; both routes pass | Lead must test games which support a fixed-function adapter |
| DX8/9 mandatory programmable shaders, multiple texture stages, cubes/volume textures, MSAA, D24/S8, palette textures, lighting/specular/fog | Outside the advertised fixed-function adapter's capabilities; not claimed as covered game paths. Existing GLSL backend is retained for future capable GL implementations | Games requiring these facilities cannot be qualified on this adapter; this matches the capability-driven Windows 98 model |
| DirectDraw/D3D1–6, original installer/runtime detection, fullscreen/focus loss, physical Savage scanout | Wrappers build; these paths are not established by the D3D7 fixture/native window facade | Lead integration and original-media checks required |

The source state is complete for the directive's device/vertex/texture/Z/
present fixture paths on the existing GL capabilities. PE32 execution is a
true sandbox blocker: the confined i386 adapter receives SIGSYS before PE
startup. Physical MMIO/scanout and original retail media remain lead gates;
no title is inferred to work from an API fixture. The candidate record stays
unqualified until those gates pass. Exact final commands and sanitizer
outcomes are in `build/codex/fx-bc-d3d-report.md`.

Round-3 verification builds all four i686 DLLs twice from clean extractions
with identical bytes and zero missing eager imports. The static-library
symbol audit checks 4,198 strong external definitions with no duplicates.
The SDK/application build, four focused Win32 regressions, kernel ELF
compile/link and API-reference generation/check pass. No disk image is built.
The final instrumented Wine replay reaches all six functional PASS results
and the exact checksums/counters above without ASan/UBSan diagnostics; each
process then fails LeakSanitizer's ptrace exit scan. Both final production GL
depth-transfer checks also pass their assertions before that scan fails.
The repository's existing USER/GDI `ASAN_OPTIONS=detect_leaks=0` policy is
retained; no override disables a leak scan which the runner normally retains.

The full Win32 run is non-green: 534 tests, 80 failures, 23 errors, 97 skips.
It adds no failing/error test names compared with the preserved round-2 run;
the three corrected harness failures disappear. Of its 80 failure blocks,
79 explicitly report the LeakSanitizer fatal restriction; the remaining
failure is the bare i386 arithmetic helper returning SIGSYS (-31). Its
errors comprise two exited subprocesses (array/printing) and 21 JSON parser
errors on empty operator-child output; the latter are not independently
attributed. The ABI run prints PASS for all 3,676 target/native comparisons,
but exits nonzero after its i386 probe receives SIGSYS and its native
fallback encounters the same LeakSanitizer restriction. No full-suite or
complete ABI-runtime green result is claimed.

The sections below retain earlier rounds as historical evidence. Their
renderer-blocked statements describe the source state before patch 0022.

## Round 2 decisions (2026-11-06)

The work below retains the round-1 evidence, which describes the earlier
source state. Windows 98's display/presenter model is the rule; Wine 10's
Vista WDDM dependency is adapted in Wine, rather than exposing fictitious
WDDM kernel objects in CiukiOS. The pinned source remains Wine 10.0.

* [EnumDisplayDevicesW](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enumdisplaydevicesw),
  [EnumDisplayMonitors](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enumdisplaymonitors)
  and the pinned `wined3d/directx.c`: enumerate the actual single display,
  convert Unicode DEVMODE records into the existing mode/lease policy,
  preserve current versus registry mode, and honor callback cancellation
  and clipping. Enumeration cannot invent an additional adapter.
  Unicode mode records are initialized, including the primary position;
  physical PCI IDs come from the existing display query. Rotation or
  repositioning the sole output is refused. The later Vista monitor
  interface-name query flag is refused with ERROR_NOT_SUPPORTED rather
  than returning an invented SetupAPI interface name.
* [GetRandomRgn](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getrandomrgn):
  the modern documentation describes NT screen coordinates. Wine 10.0's
  [DirectDraw clipper](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ddraw/clipper.c)
  additionally establishes Win9x DC device coordinates: it adds GetDCOrgEx
  when GetVersion has the Win9x bit set. Follow the actual personality's
  version/shim, using DC device coordinates for Windows 98 and screen
  coordinates for NT. Copy the visible region independently of the selected
  application clip. Leave the destination untouched on absent regions or
  errors. Both conventions are tested on the same borrowed surface DC.
  The raw-URL web fetch missed cache; the exact pinned archive's clipper
  implementation was read and checked locally.
* [SleepConditionVariableCS](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-sleepconditionvariablecs)
  is newer than Windows 98, but an internal dependency of the pinned Wine
  worker. Implement its atomic unlock/enqueue/wake/relock behavior using
  the existing auto-reset events, with FIFO waiters and serialized timeout
  removal. WakeOne and WakeAll consume only waiters already queued.
* [NT time intervals](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-kedelayexecutionthread):
  preserve signed 100 ns relative/absolute intervals, round to the kernel's
  millisecond wait unit without truncating to zero, split long intervals,
  propagate APC, timeout and invalid-handle results. Lock-owner queries
  inspect the actual critical section; `_aullrem` uses the existing exact
  shift/subtract division implementation and i386 compiler calling convention.
* The pinned [directx.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/wined3d/directx.c),
  `utils.c` and [swapchain.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/wined3d/swapchain.c)
  identify the WDDM-only
  calls. A single-display Wine adapter can use a stable private LUID, actual
  USER display enumeration and the existing GDI pixel transfer. This avoids
  eight missing imports (seven adapter/device/ownership D3DKMT calls and
  AllocateLocallyUniqueId).
  The unused DXGI-only ownership operation must refuse exclusive ownership;
  D3D7/8/9 fullscreen mode changes continue through ChangeDisplaySettingsExW
  and the real presenter lease. A memory DC is replaced by StretchDIBits
  over the actual downloaded back buffer, retaining row pitch and format.
  No GDI/NT success stubs are added.
* [DC-from-memory records](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmthk/ns-d3dkmthk-_d3dkmt_createdcfrommemory)
  and Wine's [texture GetDC/ReleaseDC](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/wined3d/texture.c)
  require an alias of caller storage, including custom pitch and pixel masks.
  The two DC-from-memory imports therefore remain and are implemented over
  the existing GDI object table. They support RGB24, X/ARGB32, RGB565,
  X/ARGB1555, X/ARGB4444 and P8 with supplied or system palette. Successful
  destruction removes the matching DC/bitmap pair without freeing the
  caller's bytes. They do not create a WDDM adapter or change kernel limits.
* [Reset](https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-reset)
  requires release/reacquisition of implicit surfaces and retains managed
  resources. The D3D8/9 fixtures now check both, and require an operational
  TestCooperativeLevel after Reset. All three API fixtures separately hash
  the GDI client pixels after presentation; this is a distinct check from
  locking the D3D backbuffer and still does not establish physical scanout.

These decisions need no further scope answer from the lead. They do not
waive the renderer, runtime, display checksum or original-game gates.

### Disposition of the original 23 missing imports

| Original dependency | Round 2 disposition |
| --- | --- |
| USER32 ChangeDisplaySettingsExW, EnumDisplayDevicesW, EnumDisplayMonitors, EnumDisplaySettingsExW | Implemented over the existing single-display query, mode/lease policy and GDI clipping. Also supplies EnumDisplaySettingsW and ChangeDisplaySettingsW. |
| GDI32 GetRandomRgn | Implemented, including Win9x versus NT coordinates and error/no-region destination preservation. |
| GDI32 D3DKMTCreateDCFromMemory, D3DKMTDestroyDCFromMemory | Real GDI memory DC/bitmap pair over caller-owned pixels; pitch, masks, palettes, matching-pair teardown and allocation rollback. Every consumed pinned PE32 field/format is compile-checked by `tests/host/win32/d3d/abi.c`. |
| GDI32 D3DKMTCloseAdapter, D3DKMTCreateDevice, D3DKMTDestroyDevice, D3DKMTOpenAdapterFromGdiDisplayName, D3DKMTOpenAdapterFromLuid, D3DKMTQueryVideoMemoryInfo, D3DKMTSetVidPnSourceOwner | Removed from the Wine dependency through patch 0021's Windows 98 display adaptation. No WDDM handles are fabricated. |
| ADVAPI32 AllocateLocallyUniqueId | Removed from Wine's adapter identity path; the one actual display has a stable private identifier. |
| KERNEL32 InitializeConditionVariable, SleepConditionVariableCS, WakeConditionVariable, WakeAllConditionVariable | Implemented using real event waits and serialized waiter removal. Timeout, wake-one/all, relock, allocation failure and ExitProcess containment are covered by the production-code host regression. |
| NTDLL NtDelayExecution, NtWaitForSingleObject | Implemented over the existing wait/time/APC records; signed intervals, upward rounding, long waits, absolute-time rechecks, APC registration and status propagation. |
| NTDLL RtlIsCriticalSectionLockedByThread | Queries the actual critical-section owner and recursion count. |
| NTDLL _aullrem | i386 stack ABI entry into the existing unsigned shift/subtract remainder algorithm. |

Fifteen required functions are implemented and eight dependencies are
adapted away. SetThreadDescription remains the pre-existing optional W21
thread-name failure; Wine ignores that result. It is not a wait or display
implementation.

The final static audit has zero missing imports. All four candidate DLLs
bind through the production loader model with balanced observed attach and
detach counts (WineD3D 6/6; D3D8, D3D9 and DirectDraw 7/7), and the loader
releases all mappings/allocations. DllMain is observed in H0, not executed.
Private candidate provider records are checked against the actual local
upper build's hashes, bases and extents; a mismatched record is refused.
Different local upper bytes never inherit the production set's qualification.

The software and Savage renderer rows remain **beta blockers**. The GL
admission checks still describe actual missing GLSL/shader/FBO facilities;
there is no implemented compatibility renderer that satisfies them. The
D3D7/8/9 PE fixtures, GDI-client checks and Reset checks therefore do not
constitute successful D3D execution. No original DirectX game path is
qualified. No public SDK header or kernel ABI record changed.

Final exact commands, outcomes and remaining runtime gates are in
`build/codex/fx-bc-d3d-report.md`. Earlier figures below remain historical
round-1 evidence, not the final import state.

## Round 1 evidence (historical source state)

The owner moved Direct3D through wined3d into the 1.0 beta in `fx-bc-big`.
This supersedes the earlier post-beta schedule, but does not qualify a
rendering path without device, draw and presentation evidence.

## Round 1: primary sources and decisions

* Windows 98 Resource Kit, chapter 12, “Overview of Multimedia”, DirectX
  (`build/rskt/wrkc12_1.htm`, read in the lead checkout): Direct3D uses the
  display adapter's 3D rendering facilities. The Resource Kit does not
  specify Direct3D 8 or 9, which postdate Windows 98's original release.
* [Wine 10.0 wined3d Makefile](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/wined3d/Makefile.in),
  [D3D8](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/d3d8/Makefile.in),
  [D3D9](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/d3d9/Makefile.in)
  and [DirectDraw](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ddraw/Makefile.in):
  build the actual upstream modules and their private WineD3D dependency.
  Retain the single MSVCRT policy of the upper-DLL pipeline with patch 0019.
* [Wine 10.0 GL adapter](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/wined3d/adapter_gl.c),
  `wined3d_adapter_gl_init`: requires fragment and vertex shaders, shading
  language support, framebuffer objects, non-power-of-two/normalized
  rectangle textures and GLSL 1.20. The locally pinned release archive
  confirms these checks. CiukiOS `sdk/win32/opengl32/engine.c` reports a
  1.1 subset without those shader/FBO extensions, on both the software and
  Savage routes. Removing the checks or advertising unimplemented GL
  extensions cannot produce a working device. Preserve the checks.
* [Microsoft CreateDevice](https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3d9-createdevice):
  successful creation supplies a working device and back buffers. A build,
  import binding or NULLREF device is insufficient rendering evidence.
* Microsoft [rasterization rules](https://learn.microsoft.com/en-us/windows/win32/direct3d9/rasterization-rules),
  [Present](https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-present)
  and [D3DPRESENTFLAG](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dpresentflag):
  the fixtures use integer pixel centers with a half-pixel-aligned quad,
  explicit lockable back buffers, COPY swap effect and Present outside a
  BeginScene/EndScene pair. Read back all RGB pixels before and after Present,
  checking four exact texture quadrants and rejection of a farther black
  quad. This checks the back buffer and the API's Present result; a future
  real presenter/scanout capture must separately verify displayed pixels.
* Microsoft [DescribePixelFormat](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-describepixelformat)
  defines a null-descriptor count query. The pinned Wine
  `dlls/opengl32/wgl.c:wglDescribePixelFormat` returns the count before
  validating the index/size, and WineD3D uses `(dc, 0, 0, NULL)` in its
  fallback pixel-format enumeration. CiukiOS checked the index first and
  returned zero. Return the count for a valid DC/null descriptor regardless
  of index/size; retain validation for descriptor reads and invalid DCs.
  This fixes a real enumeration prerequisite without changing formats or
  advertising unsupported GL capabilities.
* [Wine licence](https://github.com/wine-mirror/wine/blob/wine-10.0/LICENSE):
  LGPL-2.1-or-later. Existing `third_party/wine/` notices, corresponding
  source offer and hash-pinned archive remain authoritative.
* [Microsoft _recalloc](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/recalloc):
  allocation growth preserves the old contents and zeros the added storage.
  WineD3D's array helper tracks its logical capacity and checks multiplication
  overflow; use `realloc` plus zeroing of the added logical tail there.
  Compile VKD3D with the same MSVCRT ABI and link only the bundled musl
  `fmin`, `fmax`, `log2` float/double functions and their data/error helpers.
  Their upstream algorithms and notices stay unchanged. Restrict the math
  archive to those units so it cannot override MSVCRT's existing math API.

The graphics candidates use a separate build/record from the qualified P4
set. Their private WineD3D exports are consumed only by the Wine wrappers;
no CiukiOS core DLL gains Wine-private exports. Candidates must not replace
the existing DirectDraw builtin until their import, execution, render and
presentation gates pass.

## Round 1: qualification

The four DLLs build from the SHA-256-checked Wine 10.0 release archive with
clang/lld and the upper pipeline's i686 flags. Two fresh extractions/builds
produce identical final PE bytes and build inputs. Intermediate COFF archive
hashes differ; they are not reproducibility products. Both symbol audits
find 4,198 strong external definitions without duplicates across VKD3D,
the restricted musl archive, DXGUID, UUID and WineCRT0. Compiler string/number
COMDAT pools are counted separately.

The candidates occupy their own interval within the existing upper region,
below OPENGL32 at `0x76000000`. `config/wine-upper.json` points to their
separate [candidate record](../../config/wine-d3d.json); they are absent from
its qualified module set and cannot be staged by the production builtin
store. The authored DirectDraw stays authoritative.

| Candidate | Base | File bytes | SizeOfImage | SHA-256 |
| --- | --- | ---: | ---: | --- |

| wined3d.dll | `0x75000000` | 2,437,120 | 2,469,888 | `cec846a3ab0406c2fb8eb5a66a18abc508b9b35bc1f354f26d318b9401a17531` |
| d3d8.dll | `0x75260000` | 131,072 | 131,072 | `e67cf4f945d1019fa57f191293a5a14923a6f0778f2ee43588778d5966913f8f` |
| d3d9.dll | `0x75280000` | 167,936 | 167,936 | `206ea42bd2ebcb9a35ced77d8757a2ba917fc9919fea5a06145da86a626ca0fa` |
| ddraw.dll | `0x752b0000` | 364,544 | 364,544 | `65bd092afa9e8ab94486df539d245f1fa74d5cf8076ce341ccd96c4d5453b5a2` |

Section-store seed/COW figures are in the record; they exclude runtime
heaps, contexts, shaders and other modules, and do not qualify a 128 MiB
runtime memory budget. No memory limit is changed.

The import audit against the freshly built CiukiOS core finds **23 missing
eager imports**, recorded individually in `config/wine-d3d.json` and
`build/win32/d3d/decisions.json`:

| Provider | Missing functions | Required follow-up |
| --- | --- | --- |
| USER32 (4) | ChangeDisplaySettingsExW, EnumDisplayDevicesW, EnumDisplayMonitors, EnumDisplaySettingsExW | Real display enumeration/mode bridge over CiukiOS services |
| GDI32 (10) | GetRandomRgn; D3DKMTCloseAdapter, D3DKMTCreateDCFromMemory, D3DKMTCreateDevice, D3DKMTDestroyDCFromMemory, D3DKMTDestroyDevice, D3DKMTOpenAdapterFromGdiDisplayName, D3DKMTOpenAdapterFromLuid, D3DKMTQueryVideoMemoryInfo, D3DKMTSetVidPnSourceOwner | Clipper region semantics and a reviewed adapter/DC/lease bridge; successful dummy WDDM objects are insufficient |
| ADVAPI32 (1) | AllocateLocallyUniqueId | Process/system adapter identifier semantics |
| KERNEL32 (4) | InitializeConditionVariable, SleepConditionVariableCS, WakeAllConditionVariable, WakeConditionVariable | Real wait/wake semantics for WineD3D's worker/resource synchronization |
| NTDLL (4) | NtDelayExecution, NtWaitForSingleObject, RtlIsCriticalSectionLockedByThread, _aullrem | Native wait/lock ownership and compiler arithmetic ABI |

`SetThreadDescription` also binds to an existing typed W21 failure; the
audit records it, rather than treating all bound imports as implementations.
D3D8/9's direct imports bind, but their WineD3D dependency does not close.
The audit command returns failure while closure is incomplete.
The production-loader H0 run confirms that all four closures are refused
with error 127 at `USER32!ChangeDisplaySettingsExW`, their first missing
dependency; all mappings and allocations are released at shutdown.

No public SDK header or kernel ABI is changed. The fixtures statically
assert 32-bit pointers, the 52/56-byte D3D8/9 presentation records and the
8-byte locked rectangle from the pinned upstream headers.

## Round 1: fixtures and host evidence

`tests/host/win32/d3d/device.c` compiles twice into i386 PE executables. It
requires a HAL device with software vertex processing, a managed 2x2 texture,
XYZRHW/diffuse/UV vertices, D16 LESS depth testing, two overlapping quad draws
and a successful COPY Present. Every back-buffer RGB pixel must match its
texture quadrant, the farther black quad must be rejected, and RGB FNV-1a
must equal `065cc9c5` before and after Present. The visible client is 64x64.
No fake D3D renderer or NULLREF device is used.

The host suite includes real production-loader binding/cleanup, an H1
execution gate for both fixtures using the existing game-mode desktop/file
service bridge and the production PE DLLs, the exact patched array-growth helper
under ASan/UBSan, a duplicate-symbol negative test using real COFF archives,
and production GL prerequisite checks on software and the production
transport/validator/fake-Savage route. The latter reports `active=1` on the
Savage model and `active=0` in software; both report the GL 1.1 subset and
missing required shader/FBO entry points. These are host-model observations,
not a physical Savage rendering result. Sanitizer process exits remain
blocked by LeakSanitizer's unavailable ptrace operation in this sandbox;
the new D3D tests retain leak detection. The separate, unchanged GDI runner
already sets `ASAN_OPTIONS=detect_leaks=0`; no override was added or changed.
Exact final commands/results are in
`build/codex/fx-bc-d3d-report.md`.
The current H1 game adapter also lacks thread creation; the lead must
qualify WineD3D's chosen command-stream mode and its synchronization, in
addition to implementing the missing imported waits/condition variables.

## Round 1: DirectX path coverage

| API | Supplied path | Qualified original-game paths |
| --- | --- | --- |
| DirectX 7 | Upstream Wine DirectDraw and D3D1–7 device code compiled as PE; no D3D7 execution fixture yet | None |
| DirectX 8 | Compiled D3D8 wrapper and real device/FVF/texture/depth/present fixture | None; runtime/import/GL gates remain |
| DirectX 9 | Compiled D3D9 wrapper and the equivalent real COM fixture | None; shader games, reset/lost-device and original titles remain untested |

No original game payload was used or added. Compilation cannot establish
that a DirectX 7/8/9 game starts or renders correctly.

## Round 1: decisions needed and lead gates (superseded by round 2 above)

1. Resolve the mismatch between Wine 10.0's required GLSL 1.20/shader/FBO
   backend and the existing software/fixed-function Savage GL implementation.
   Keeping this pin requires real shader/FBO/texture support, including a
   valid strategy for fixed-function hardware. Alternatively, the lead must
   approve and research a compatible legacy WineD3D backend/revision, with
   matching wrapper ABI and an explicit supported capability/title scope.
   This lane does not change the pin, remove admission checks or advertise
   unimplemented GL features.
2. Assign/review the 23 import implementations or documented Wine-side
   adaptations, including adapter/DC identity, waits and presenter ownership.
   Re-run static closure and actual H0/H1 on the exact hashes before staging.
3. Re-run the sanitizer suites where their normal leak scan can complete.
   After the two real device fixtures pass on the CiukiOS host presenter,
   the lead must select runtime software/Savage modes on the same canonical
   image, execute both fixtures, capture the real displayed client pixels,
   verify the checksum/presentation and resource teardown, then check focus,
   mode restoration, reset/lost-device and original-title paths. The lead
   owns the permitted QEMU and physical Savage evidence. No QEMU, image
   build, systemd scope or hardware run was performed here.
