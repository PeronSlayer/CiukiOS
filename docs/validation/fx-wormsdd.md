# fx-wormsdd: Worms Armageddon moved to WineD3D by an IID scan (upd12o regression)

Directive: `docs/directives/fx-wormsdd.md` (owner 2026-11-23 10:38). Host evidence only
(2026-11-23 11:12 CET); no image has been built from this state.

## Symptom (trial upd12o, boot 63, pid 46, build b059954254a1)

```
[win32] module pid=46 name=DirectX2D.dll preferred=10000000 base=00290000 size=0002e000
[win32] load check=ddraw.dll:direct3d-client module=DirectX2D.dll pid=46 tid=85
[win32] load check=ddraw.dll:wineddraw.dll-delayed module=DirectX2D.dll pid=46 tid=85
[win32] load check=delay-load:DirectDrawEnumerateA module=wineddraw.dll pid=46 tid=85
[win32] load check=direct3d:wined3d-gl module=wineddraw.dll pid=46 tid=85
[win32] load check=delay-load:DirectDrawCreate module=wineddraw.dll pid=46 tid=85
[win32] crash pid=46 tid=85 code=c000008f module=opengl32.dll+000d56cb
```

The crash itself (an unmasked FPU exception in opengl32) belongs to fx-hlnew. The defect here is
that Worms reached WineD3D at all. On upd12n (build dc66d4e46c32, boot 57, pid 34) the same
DirectX2D.dll ran on the authored DirectDraw: lease granted at 640x480x8, intro presented.

## Cause

fx-d3dsav round 1 (commit 4a6946172, merged e2cb373eb on 2026-11-22) added `auto_import` to
`sdk/win32/ldr/loader.c`. It bound a module's static `ddraw.dll` imports to Wine's DirectDraw
when the module's image contained `IID_IDirect3D`, `IID_IDirect3D2`, `IID_IDirect3D3` or
`IID_IDirect3D7` at a DWORD-aligned offset. Round 2 (7e6aa5642) extended the same test, plus
`d3d8!Direct3DCreate8`/`d3d9!Direct3DCreate9` imports, to the whole process at start. Round 3
(02fe8781f) deferred the start closure's `ddraw.dll` slots. upd12n contains none of these
commits; upd12o contains all of them (`git merge-base --is-ancestor`).

The owner's DirectX2D.dll (from `Install/data1.cab` of the local CD; WA 3.0, link date
1999-04-20) was examined in the session scratchpad, outside the repository; it is never tracked:

| GUID | VA in DirectX2D.dll | relocations pointing at it |
| --- | --- | --- |
| IID_IDirect3D | 1000D488h | none |
| IID_IDirect3D2 | 1000D498h | none |
| IID_IDirect3D3 | 1000D4A8h | none |
| IID_IDirectDraw | 1000D168h | none |
| IID_IDirectDraw2 | 1000D178h | 100010E7h, 100033BEh |
| IID_IDirectDraw4, IID_IDirectDrawSurface/4, IID_IDirect3DTexture/2 | 1000D188h... | none |

The GUIDs sit in a table of DirectX GUID constants linked without reference elimination
(`INITGUID`/dxguid.lib and no `/OPT:REF`). The code references `IID_IDirectDraw2` only, which
matches fx-wormsrun's disassembly: one `IDirectDraw2` object and 2D drawing only. The scan
treated the presence of a constant as proof of Direct3D use. That proof does not hold.

The same scan on the CD's other PE files: the DirectX 6 runtime DLLs D3DIM.DLL, D3DRM.DLL and
DDRAWEX.DLL hold the IIDs and reference them through relocations (real Direct3D code).
D3DPMESH.DLL holds them unreferenced. DXDIAG.EXE holds them, but it has no relocations, so
references cannot be checked. None of the 78 local installer PEs (`legacy/local/installers`)
imports ddraw.dll or holds the IIDs. Trial upd12o boot 62 also shows
`load check=direct3d-process:iid module=hl.exe`: Half-Life's launcher carries the constants too.
There, its explicit `ddraw-wined3d@1(hw.dll)` entry decided.

## Sources

- Wine 9.0 `dlls/ddraw/ddraw.c` `ddraw7_QueryInterface`
  (`third_party/wine9-d3d/dlls/ddraw/ddraw.c` 138-210): IDirect3D..IDirect3D7 are interfaces of
  the DirectDraw object, returned by QueryInterface.
- Wine 9.0 `dlls/ddraw/tests/ddraw2.c` 495-507 and `tests/ddraw7.c` 542 (conformance tests that
  run on Windows): programs reach Direct3D by `QueryInterface(IID_IDirect3D2/7)` on their
  DirectDraw object. The ddraw2 helper first creates a surface and a clipper.
- Wine 9.0 `dlls/ddraw/main.c` `DDRAW_Create`: an object created through `DirectDrawCreateEx`
  differs from one created through `DirectDrawCreate` (no `WINED3D_LEGACY_FFP_LIGHTING`). The
  hand-over therefore calls the same entry point the program used.
- Wine 9.0 `dlls/ddraw/ddraw.c` `unsafe_impl_from_IDirectDrawClipper` and the other `unsafe_impl_*`
  functions: Wine's surfaces accept only Wine's objects. This is why a hand-over requires an
  object with nothing alive.
- Web search (2026-11-23) found no online copy of Microsoft's DirectX 7 SDK help for
  `IDirectDraw7::QueryInterface`. The Wine sources and their Windows-run tests above are the
  primary references used.

## Decision and implementation

1. **Loader** (`sdk/win32/ldr/loader.c`, `sdk/win32/include/w32/ldr.h`,
   `sdk/win32/ntdll/ldr_exports.c`): no Direct3D classification. The following were removed:
   - `w32_ldr_d3d_client` and `auto_import`;
   - the start classification and the deferred binding;
   - `w32_ldr_dynamic_name` and the `d3d_process`, `authored_ddraw` and `ddraw_deferred` fields.

   Every static `ddraw.dll` import, `LoadLibrary` and `GetModuleHandle` name the authored
   DirectDraw. Explicit `ddraw-wined3d` entries still route their importers to `wineddraw.dll`.
   `w32_ldr_authored_ddraw` stays: Wine's GL-refused fallback asks for it.
2. **Authored DirectDraw** (`sdk/win32/ddraw/direct3d.c` `dd_direct3d_query`, `objects.c`,
   `device.c`, `surface.c`, `internal.h`): the decision happens at
   `QueryInterface(IID_IDirect3D/2/3/7)`:
   - after Wine's GL-refused hand-back: the Direct3D object without a HAL (unchanged);
   - under an explicit entry: `E_NOINTERFACE` (as before fx-d3dsav);
   - on a pristine object: hand-over to Wine's DirectDraw;
   - otherwise: `E_NOINTERFACE`.

   A real request proves the process a Direct3D client. From then on, `DirectDrawCreate`, `Ex`
   and `DirectDrawCreateClipper` create Wine's objects.

   A pristine object has none of the following alive: a surface (including an orphaned
   implicit one), a palette or clipper it created, or a `DirectDrawCreateClipper` clipper.

   During a hand-over the authored object:
   - returns its lease;
   - replays the program's cooperative level and display mode on Wine's object;
   - forwards each of its four interfaces to Wine's interface of the same generation.

   The forwarders keep the authored method types exactly (checked by UBSan's function check).
   Process exit frees a forwarder without calling Wine.
3. Records: `direct3d:requested`, `direct3d:handover-wined3d`,
   `direct3d:handover-refused-objects`, `direct3d:handover-unavailable`,
   `direct3d:handover-replay-failed`, `direct3d:proven-wineddraw` (module `ddraw.dll`).

## Host evidence

- `tests/host/win32/ddraw/engine.c` `direct3d-handover` (ASan+UBSan), with a stand-in for Wine's
  DirectDraw:
  - the DirectX2D sequence on IDirectDraw2 never consults Wine;
  - d3dsav's `DirectDrawCreateEx` + `QueryInterface(IID_IDirect3D7)` is handed over: forwarders,
    four references, Release, `AddRef`;
  - a proven process creates Wine objects and clippers;
  - level and mode are replayed, the authored lease is returned, the three-argument
    `SetDisplayMode` of IDirectDraw is forwarded;
  - a live clipper, surface or palette refuses the hand-over;
  - the GL-refused hand-back answers without a HAL and creates no forwarding;
  - an explicit entry and a missing `wineddraw.dll` refuse;
  - process exit with a forwarder alive.
- `tests/host/win32/adapter/runtime_tests.c` `ddraw-binding` (real loader, `test_loader.py`):
  - `d3dexe.exe` (IID in a later DLL), `d3dro.exe` (read-only IAT), `d3d8exe.exe` and `ddexe.exe`
    start bound to the authored stand-in, and `LoadLibrary`/`GetModuleHandle`/
    `w32_ldr_authored_ddraw` name it;
  - `dx2dlike.dll` (IID_IDirect3D/2/3/7 dxguid-style), loaded at run time as wa.exe loads
    DirectX2D.dll, binds the authored module;
  - an importer entry routes to the Wine thunk; the opt-out keeps the authored module.
- `test_real_team17_directx2d_frontend_and_dxmfc_fonts` (local CD present) passes: the owner's
  DirectX2D.dll in the i386 PE replay on the production DirectDraw.

Commands and exit codes: `build/codex/fx-wormsdd-report.md`.
