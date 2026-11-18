# fx-inst-dxredist — DirectX redistributables (DXSETUP/DSETUP 3–9.0c) and DirectX version checks, complete

- **Origin:** fx-instcensus lane 5. **Implementer:** Codex `gpt-6.1-sol`, effort `high`.
- **State:** the loader intercepts any Microsoft `DXSETUP.EXE` and reports success (`sdk/win32/ldr/installer.c`,
  `already-installed-4.07.00.0716`); `dsetup.dll`/`dsetup32.dll` are authored (`sdk/win32/upper/dsetup.c`, FILEVERSION
  4.7.0.716); `HKLM\Software\Microsoft\DirectX` `Version=4.07.00.0716`, `InstalledVersion` 7. The Wine `d3d8`/`d3d9`/`wined3d`
  builds are candidates, not staged (`docs/validation/fx-bc-d3d.md`), so DirectX 7.0a is the level CiukiOS implements.
- **Gap:** DirectX 9.0c redistributables (census sample `legacy/local/installers/dx9c`, December 2006) carry the D3DX9,
  XInput, X3DAudio and XACT helper DLLs that 2003–2006 games need and that only DXSETUP installs; with the blanket
  interception they are never installed. The DirectX file versions of the authored builtins are 0.0.0.0 (fixed by
  fx-inst-sysfacts with the 7.0a table).

## Required

1. DXSETUP of every redistributable (3, 5, 6, 7, 8.x, 9.0x; census `dx81`, `dx9c`, the game CDs' `DIRECTX` folders): keep
   the core runtime protected (no copy over builtins), but extract and install the helper DLLs the package carries
   (`d3dx9_*.dll`, `d3dx8.dll` is static, `xinput1_*.dll`, `x3daudio1_*.dll`, `xactengine*`) from its cabinets into the
   system directory with their own versions, as Microsoft's DXSETUP does (`dxupdate.cab`/`*_x86.cab` + INF), recorded per file.
2. `DirectXSetupGetVersion`, `DirectXSetup` flags (`DSETUP_DIRECTX`, `DSETUP_TESTINSTALL`, callbacks) and the registry facts
   stay consistent with one source (a single DirectX level constant); when d3d8/d3d9 are qualified and staged the level
   becomes 8.1/9.0c in that one place.
3. Games' own checks: `ddraw.dll`/`dsound.dll`/`dinput.dll` version resources, `DirectDrawCreate` + `IDirectDraw7` query,
   `dxdiag` absence handling.
4. Host tests: authored redistributable layout (test-built cabinet + INF, no Microsoft bytes) and the census runs.

## Acceptance

`dx81` and `dx9c` complete in the census with the helper DLLs present and no builtin replaced; QEMU `acc-installer-dx9c`.

Estimate: 1.5 days.
