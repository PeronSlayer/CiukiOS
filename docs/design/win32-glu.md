# GLU32 runtime

The fx-beta-glu implementation uses the SGI algorithms shipped in Wine 10.0
for matrix/projection, scaling/mipmaps, quadrics and tessellation. GL calls
import the existing opengl32 DLL and use its current context; GLU owns no
renderer or graphics driver. The port compiles for i686 with x87, without
SSE/MMX or a commercial CRT. Private compatibility headers supply the Win32
heap boundary and compiler nonlocal goto for tessellation allocation failures.

Research checked before implementation:

- [Microsoft GLU functions](https://learn.microsoft.com/en-us/windows/win32/opengl/glu-functions)
  identifies GLU as a separate DLL and lists the required utility families.
- [OpenGL getting-started FAQ](https://www.opengl.org/archives/resources/faq/technical/gettingstarted.htm)
  names glu32.lib separately from opengl32.lib. Direct retrieval returned 403;
  the indexed upstream page was readable through search.
- [SGI GLU 1.3 specification](https://registry.khronos.org/OpenGL/specs/gl/glu1.3.pdf),
  chapters 3–6, defines pixel storage, matrix multiplication, winding rules,
  callback data and quadric geometry. These semantics are retained upstream.
- [Microsoft tessellation callbacks](https://learn.microsoft.com/en-us/windows/win32/opengl/glutess)
  requires combine callbacks for intersections and recovery for missing
  begin/end delimiters; tests must cover both.
- [Microsoft mipmaps](https://learn.microsoft.com/en-us/windows/win32/opengl/glubuild2dmipmaps)
  describes power-of-two resampling and uploading each mip level. Its page
  incorrectly labels the return type void; the pinned Wine spec and upstream
  source establish the actual integer-returning stdcall ABI.
- The pinned export oracle is
  `tests/host/win32/wine_specs/dlls/glu32/glu32.spec`. Algorithms and headers
  are copied from the locally available Wine 10.0 source; original hashes
  and the upstream URL are in `sdk/win32/glu32/UPSTREAM.json`.

NURBS is outside this bounded subset. Its exports are absent, so dynamic
lookup reports absence and static imports cannot silently bind to no-ops.
This is not a claim of complete GLU 1.2/1.3 conformance. No Windows vendor
identity is reported. The image must carry the SGI permission notice.

The implemented Windows export surface is 38 functions; the other 15 entries
in the pinned spec are NURBS. The audit JSON lists both sets explicitly. Input
images and row/skip values are limited to 4096, individual heap blocks to
64 MiB, polygons to 8192 supplied vertices, quadric stacks/loops to 4096.
Upstream quadrics clamp angular subdivisions to 239. Limits return errors
or invoke the object's error callback; they add no kernel panic path.

The independent constant-image oracle found a last-row loss in Wine's typed
NPOT mipmap scaler. The port selects its shared ushort scaler instead and
tests aligned RGB, pack offsets, floating-point scaling and packed 565 input.
The tessellation suite covers holes, signed winding, boundary-only output,
self-intersection combine callbacks, malformed delimiters, nonfinite input
and allocation failures. Local patches are listed in
`sdk/win32/glu32/PATCHES.md`.

The GL boundary uses this renderer's maximum texture size, without proxy
queries. Working ushort mip images are converted to byte-component uploads
because that is its supported component baseline. Indexed, stencil and depth
mipmaps are explicitly rejected. Swap-bytes and LSB-first store flags have
their fixed false defaults; the current GL renderer cannot set those states.
The supported row alignment, row lengths and skips are read and restored.

`w32-gl-qemu-t23` now exercises this DLL in the existing current context.
The authored client checks projection, NPOT mip levels, quadric/concave
tessellation rendering and nonzero readback coverage. The kernel controller
requires a completed GLU exercise and publishes its coverage. The native
loader model checks actual import closure and kernel32 GetProcAddress;
execution/rendering in the guest and comparison on physical GL adapters
remain the lead's qualification work.
