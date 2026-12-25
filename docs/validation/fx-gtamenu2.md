# Managed Direct3D resources and DirectSound startup

## Graphics

The [DirectX 8.1 SDK on automatic texture management](https://library.thedatadungeon.com/directx81-c/directx_cpp/Graphics/ProgrammersGuide/UsingDirect3D/Textures/AutomaticTextureManagement.content.htm)
describes a system copy and a replaceable device copy. Microsoft documents
the same lifetime for [D3DPOOL](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dpool)
and [managed resources](https://learn.microsoft.com/en-us/windows/win32/direct3d9/managing-resources).
Wine 9's d3d8 and d3d9 texture initializers preserve WINED3DUSAGE_MANAGED
on the GPU-only draw copy. This copy passes the accounting test in
`dlls/wined3d/resource.c` even though the CPU copy does not. Clear only
WINED3DUSAGE_VIDMEM_ACCOUNTING on managed resources before storing usage.
This keeps allocation, resize and release symmetric. Mesa still controls
actual texture residency. Keep admission for default resources and leave the
separate borrowed DirectDraw budget alone.

The [DirectX 8.1 estimate](https://alpyne.me/archive/dx8/directx_cpp/graphics/reference/cpp/d3d/interfaces/idirect3ddevice8/getavailabletexturemem.htm)
is approximate. Microsoft explicitly counts local and nonlocal storage
for [texture-capable video memory on AGP](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-getavailablevidmem).
Use the kernel's display VRAM plus the client's actual AGP texture grant,
less Wine's charges. The Savage and the Intel740 supply the latter on DRM
OPEN (the i740 textures only from AGP); R200 and Intel report none. QUERY
cannot establish it. Keep the physical adapter identity, the add-in board and
explicit texture memory overrides separate. Do not count an aperture,
uncommitted general RAM or an assumed per-board size.

DirectDraw's `DDSCAPS_LOCALVIDMEM` explicitly excludes AGP. In Wine 9,
`ddraw7_GetAvailableVidMem` pairs the physical identifier's total with the
WineD3D balance for **all** its queries. Adding AGP there produced free
greater than total on both Savage and Intel740 in the host suite. Keep
DirectDraw's existing local budget through a private Wine creation flag.
The combined estimate applies to Direct3D 8 and 9.

## Streaming

[librw's native texture reader](https://github.com/aap/librw/blob/master/src/d3d/d3d8.cpp)
uses [raster creation](https://github.com/aap/librw/blob/master/src/d3d/d3d.cpp),
which can fail if Direct3D cannot create the texture. The
[re3 streaming reconstruction](https://github.com/burt111/re3/blob/main/src/core/Streaming.cpp#L580-L636)
shows a failed conversion being requested again. Its
[CdStream reader](https://github.com/burt111/re3/blob/main/src/core/CdStream.cpp#L403-L430)
accepts immediate success and waits only on ERROR_IO_PENDING. These are behavioural
references. Only the next trial can identify what the retail executable
did with a particular dictionary. Exercise the recorded D3D8 calls with a
live working set larger than both heaps and check data after upload.
Use [librw's stage-zero alpha modulation](https://github.com/aap/librw/blob/master/src/d3d/d3ddevice.cpp#L1714)
for the menu draw. Leaving the D3D8 alpha operation at its default
SELECTARG1 with modulated RGB gives an unsupported combination on this
legacy GL implementation (`wined3d/state.c`, wined3d_ffp_legacy_texenv_mode).
The CPU pixels and even the GL image can then be correct without any
transfer to the hardware. Check the actual Savage submission counters too.

[ReadFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile)
uses the supplied offset and [GetOverlappedResult](https://learn.microsoft.com/en-us/windows/win32/api/ioapiset/nf-ioapiset-getoverlappedresult)
returns the completed count. The Win32 kernel service advances by bytes
copied within each request. KERNEL32 publishes the count and immediate
success for an in-range read. Repeated successful requests at the same
position do not justify moving the caller's offset or suppressing a read.

## Sound

[RAD's Miles history](https://www.radgametools.com/msshist.htm) describes
DirectSound, waveOut selection, primary format changes and mixing ahead.
The [Miles 6.1a SDK preferences](https://github.com/edgeforce/radtools/blob/master/include/mss.h#L762-L796)
default to DirectSoundCreate and secondary mixing. Exercise a 32 KiB
secondary and a ring of 96 fragments of 8 ms each. These defaults do
not specify the exact calls of this game's build. The Windows 98
Resource Kit, chapter 12, Overview of Multimedia (wrkc12_1.htm), describes
the shared software mixer. Keep the real software capabilities in
[GetCaps](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/mt708945(v=vs.85)).
Check [cooperative level](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/mt708948(v=vs.85)),
[primary and secondary creation](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/mt708943(v=vs.85)),
[SetFormat](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/mt708936(v=vs.85))
and [GetFormat](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/mt708926(v=vs.85)).
The latter allows a truncated PCM description. CiukiOS rejected any
destination shorter than 18 bytes. Honour the caller's size and return
the bytes written. The old close counters count one allocation, with no
voice started. They cannot establish its type, any earlier priority level
or the last HRESULT. Bound the new records to initialization and first
failures, then distinguish a probe from playback on the next trial.

Microsoft's [PCM format contract](https://learn.microsoft.com/en-us/windows/win32/api/mmreg/ns-mmreg-waveformatex)
allows a 16-byte PCMWAVEFORMAT input. Ignore cbSize for PCM. Follow the
[Wine 9 primary identity test](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/dsound/tests/dsound.c#L464)
for repeated creation on the same object. Follow Microsoft's
[secondary buffer location rules](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416361(v=vs.85))
and [Wine's software device](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/dsound/dsound.c#L438)
for forced hardware requests. Advertising both locations can mislead
provider selection. Retain the normal software path for unforced streams.

The [reconstructed sound manager](https://github.com/burt111/re3/blob/main/src/audio/sampman_miles.cpp#L925-L959)
opens the digital driver at [32 kHz, stereo, 16 bits](https://github.com/burt111/re3/blob/main/src/audio/sampman.h#L109-L113)
before enumerating providers and opening the [effect banks](https://github.com/burt111/re3/blob/main/src/audio/sampman_miles.cpp#L2289-L2310).
Failure at any of those later file opens can close a working driver.
The [streamed track search](https://github.com/burt111/re3/blob/main/src/audio/sampman_miles.cpp#L970-L1115)
is a separate step, with version-dependent disk support. Preserve the
game's media policy. Missing drive letters alone cannot explain silence.
