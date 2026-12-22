# Fixed-function Direct3D on the T23

## Round 2 checks

[EXT_vertex_array_bgra, revision 5](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_vertex_array_bgra.txt)
defines component order as part of the array description. Mesa 7.11.2
vbo_split_copy.c copies raw bytes but sets RGBA at line 515. Preserve the
source format and inspect the submitted vertex on both sides of the
3,000-vertex software TNL limit.

[D3DTEXTUREOP](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dtextureop)
and [ARB_texture_env_combine](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_texture_env_combine.txt)
allow separate RGB modulation and texture alpha selection. Wine 9.0
state.c uses separate combine targets. Savage 7.11.2 savagetex.h defines
the apparent combine parser as an empty macro. In savage_bci.h the alpha
half of TBC_Modul matches TBC_NoTexMap and TBC_Decal, whereas TBC_Copy
uses a different value. Keep the caps and equations unchanged. Record
rejections, actual packet enables, allocation victims, other swap-outs,
heap free space and created bytes separately.

The [x86 calling convention](https://learn.microsoft.com/en-us/cpp/cpp/argument-passing-and-naming-conventions)
and the recorded Wine 10 msvcrt PE disassembly distinguish entry ESP
from ESP after the prologue. Recover the entry word only on a resident
private user page. Keep module lookup, ranking and output outside IRQ0.

## Evidence and implementation criteria

[IBM's T23 specification](https://psref.lenovo.com/syspool/Sys/PDF/withdrawnbook/tawbook.pdf#page=40)
and the [service guide](https://ftpmirror.infania.net/sites/pccbbs/mobiles_pdf/t23tsguiden.pdf#page=30)
identify a 16 MiB **SuperSavage IX/C**. The kernel maps 5333:8c2e to
SAVAGE_SUPER and Mesa chipset 7. The Windows 98 Resource Kit, chapter 12
(wrkc12_4.htm), describes Direct3D acceleration. It predates the
[game's DirectX requirements](https://help.steampowered.com/en/wizard/HelpWithGameTechnicalIssue?appid=12100).
The [archived IBM driver catalogue](https://thinkpads.com/support/Thinkpad-Drivers/download.lenovo.com/lenovo/content/ddfm/T23.html)
lists DS001254, version 12.32.26, for Windows 95/98/Me. These sources
provide neither a Windows driver caps dump nor a measured game frame rate.
Use the trial's HAL device and actual local heap. Microsoft's
[resource management guidance](https://learn.microsoft.com/en-us/windows/win32/dxtecharts/resource-management-best-practices)
supports keeping the managed system copy and reusing resident textures.

In [Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/),
savage_init.h puts SuperSavage after Savage4. savage_xmesa.c enables
[EXT_texture_compression_s3tc](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_compression_s3tc.txt)
on that branch with Mesa_DXTn, supplied by sdk/mesa/dxtn.c. The older MX/IX
branch gets only S3_s3tc. [Wine 9.0](https://dl.winehq.org/wine/source/9.0/wine-9.0.tar.xz)
adapter_gl.c and utils.c require the EXT token for GL DXT textures.
The CPU BC decoders support conversions. They do not confer texture caps.
Keep this gate and check the actual Savage descriptor on a draw, including
the [DXT1 alpha case](https://learn.microsoft.com/en-us/windows/win32/direct3d9/compressed-texture-formats)
and the final sub-block mips. The local state.c legacy environment couples
RGB and alpha. Check transitions between unsupported draws, untextured
geometry and [combined RGB and alpha modulation](https://raw.githubusercontent.com/aap/librw/master/src/d3d/d3ddevice.cpp)
with the texture still bound. Preserve ValidateDevice's refusal of equations
the GL cannot represent.

Wine's context.c, context_gl.c and buffer.c select arrays, immediate mode
and conversion according to the stream and GL capabilities. Test a shared
indexed vertex buffer with D3DCOLOR, changing base vertex and material, and
transformed UP draws separately. Mesa's varray.c and tnl/t_draw.c implement
[BGRA vertex input](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_vertex_array_bgra.txt).
Check vertex colours downstream when exercising this path. A host packet
trace measures work and state. It cannot establish scanout pixels or clock
time on a Pentium III.

## Additional checks from the first host runs

[ChoosePixelFormat](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-choosepixelformat)
returns a one-based WGL identifier. Wine 9 adapter_gl.c compacts eligible
formats into an array, so the ID may also have gaps. Resolve by ID only
for partial copies, where the swap method matters. On Savage use Mesa
7.11.2 common/texmem.c's first/last-level calculation and swap-out on
layout changes, as in mga/mgatex.c and r128/r128_tex.c. Preserve Savage
timestamps. The fixed-size 2 to 32 byte subtile rows in savagetex.c are
separate nonoverlapping copies. The PE recipe disables builtins, so use
[Clang's inline copy](https://clang.llvm.org/docs/LanguageExtensions.html#guaranteed-inlined-memcpy)
for those rows and check its i686 object. Keep variable-size copies on
the existing CRT.

The sanitizer run of the indexed case exposed a second offset operation
in Wine's get_vertex_attrib_pointer. Per [ARB_vertex_buffer_object](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_vertex_buffer_object.txt)
the GL pointer can represent the byte offset zero in the bound VBO.
Accumulate the base vertex and BO offsets in uintptr_t as the local
stream resolver already does. Check the nonzero base on both VBO and
client arrays. In the general D3D8/9 scene keep the full-screen back
buffer at the requested display size through Alt+Tab. The fixture
previously requested 320x240 even when its display was fixed at 640x480.

The WGL ArrayElement test caught a call through Mesa 7.11.2's
generic void-pointer dispatch type under UBSan. Both conventional BGRA
arrays have known unsigned-byte signatures. Use the typed Color4ubv
and SecondaryColor3ubvEXT dispatch macros from Mesa's main/dispatch.h
after swapping the red and blue bytes. Mesa handles generic attribute
zero last as a vertex. Its original unsigned-byte vertex entry is the
end sentinel, so route normalised BGRA explicitly through Vertex4f.
Other generic attributes use the typed ARB and NV normalisation helpers.

## Local texture heap under pressure

The local-only frame with 16 alternating 512² A8R8G8B8 mip chains
transferred 268,566,528 bytes (1,152 upload records). With the same
draws grouped by texture it took 22,380,544 bytes (96 records). Mesa's
common/texmem.c always starts eviction at the LRU end. Microsoft's
[managed-resource policy](https://learn.microsoft.com/en-us/windows/win32/dxtecharts/resource-management-best-practices)
switches to MRU if the victim has already been used in this frame.
Use Savage's unused per-texture age to identify this condition on a
single local heap. Count successful presents, including direct plane
presents which bypass driver SwapBuffers. Keep the existing allocator,
bound/reserved checks, lock protocol, timestamps and upload path.
Use ordinary LRU for other drivers, dual heaps and untracked displays.
This changes only victim selection. It preserves application order,
texture precision and the enabled mip chain.

## Host reproduction and interpretation

With the recorded Wine 9 graphics sources and headers prepared, run
these commands separately from the worktree root.

```sh
nice -n 19 python3 -B tests/host/fs/gtaimg.py
nice -n 19 python3 -B -m unittest -v tests.host.win32.d3d9.test_rwconv
nice -n 19 python3 -B -m tests.host.win32.d3d9.build --sanitize --rwframe
nice -n 19 python3 -B tests/host/test_mesa_core_d3dbeta.py
nice -n 19 python3 -B tests/host/test_mesa_savage.py
nice -n 19 python3 -B tests/host/test_mesa_wgl.py
```

In the integration build at `7960153e9`, WineD3D RVA 0x2e840 is in
buffer_process_converted_attribute's stride division. The references to
the function name and byte-change trace identify the loop in buffer.c.
The Wine 10 msvcrt memcpy export jumps to memmove, whose +0x230 is
the aligned four-byte forward copy. The fixed-size subtile routines
in the i686 OpenGL object went from 44 calls to zero.

In the seven-format D3D8 fixture a supported alpha change now restores
texturing on the existing binding. Check the actual texture descriptor,
blend operation and mip count, including data at each compressed tail
offset. The resident geometry case submits 384 indexed GL calls for
9,216 triangles with no texture reload after the first frame. With the
same geometry and sixteen 512² ARGB chains alternating every two draws,
the last frame transferred 151,068,672 bytes in 648 upload records.
Every pressure draw checks the first texel at the card address.
The mock cannot establish commercial asset identity, scanout pixels
or the 33–50 ms frame budget on the T23.

## CRT caller sampler coverage (lead, at integration)

The original sampler covered the Pentium III's scalar path. For fx-gtaload
also follow Wine 10.0 [string.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/msvcrt/string.c)
and the i386 PE. The relative branch at 4d057 leads to sse2_memmove,
48218 through 48406. ESI and EDI are saved without an EBP frame.
Both returns (482f4 and 48406) pop EDI then ESI. Check both sequences
and report a failed CRT probe once per lease. A recognized CRT with zero
samples has its own nonzero base and hits=0.
