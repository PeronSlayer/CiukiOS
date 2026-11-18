# fx-inst-dxredist: DirectX redistributables (DXSETUP) and one DirectX level

Lane 5 of the installer programme (fx-instcensus). Measured with the H1 host harness (production loader and DLLs,
untrusted installers confined as PE code), private samples `legacy/local/installers/dx81` and `dx9c`.

## Sources

- Microsoft Cabinet format, [MS-CAB]: https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cab/
  (CFHEADER reserve fields, CFFOLDER, CFFILE, CFDATA, checksum, MSZIP = "CK" + RFC 1951 per block, 32 KiB window
  kept across blocks of a folder).
- libmspack `cabd.c` (checksum: the 1-3 trailing bytes are packed most significant first, seeded with the data checksum
  and then the 4 bytes cbData/cbUncomp): https://github.com/kyz/libmspack
- Mark Adler, "puff" (zlib contrib/puff): public domain inflate the decoder follows.
- The redistributable itself (measured, December 2006 9.0c): `dxupdate.inf` names every cabinet; each cabinet's INF
  (`d3dx9_32_x86.inf`, `xinput1_1_x86.inf`, `xact2_5_x86.inf`) copies its DLLs with `DestinationDirs DefaultDestDir = 11`
  (the system directory), x86 in `*_x86.cab`, x64 in `*_x64.cab`; `xact2_5_x86.inf` also has a `DllRegisterServer` section
  for `xactengine2_5.dll`. All x86 cabinets are MSZIP, all x64 cabinets LZX. Every CFDATA checksum of the 29 cabinets verifies.
- Wine 10.0: ships builtin `d3dx9_24..43`, `xinput1_*`, `x3daudio1_*`, `xactengine*` (specs in
  `tests/host/win32/wine_specs/dlls`) and builds the d3dx9 family `--prefer-native`; winetricks installs the Microsoft DLLs by
  extracting them from these same cabinets into the system directory. The file-copy model here is the same.
  `dsetup` as an API stub was not re-read from the Wine source in this lane.
- Windows 9x versus NT: the cabinets carry `*_w9x.inf` variants (`d3dx9_29_w9x.inf`, Win98/ME sections of `dxupdate.inf`);
  all copy to the system directory, which is `C:\WINDOWS\SYSTEM` for CiukiOS's Windows 98 layout.

## Defect and decision

The loader admitted any Microsoft `DXSETUP.EXE` and exited 0 with "already installed" (identity preflight, nothing else), so
the D3DX9/XInput/X3DAudio/XACT helper DLLs of a 9.0c package were never installed and 2003-2006 games failed to find
`d3dx9_NN`. The core runtime (ddraw, dsound, dinput, d3d8/9, ...) stays CiukiOS's own and is never copied; the helper
libraries are installed per file from the cabinets next to `DXSETUP.EXE`.

Decisions:

1. Admission moved into `w32_ciuki_start` after thread attach and ntdll load (`W32_START_INTERCEPTED`): the helper
   install runs through the loaded kernel32 (file API resolved with `w32_ldr_proc`), so no write service is added to the
   loader. Records: `installer dxsetup already-installed-<level>` (unchanged, still the fx-installers/Diablo record),
   one `installer dxsetup-file <name> <status> <a.b.c.d>` per helper, `installer dxsetup-helpers installed= kept= failed=
   cabinets=`, `installer dxsetup-register <name> registered|register-failed`.
2. Wanted names (`w32_dxredist_wanted`): `d3dx9_N`, `d3dx10_N`, `d3dx10.dll`, `d3dx11_N`, `d3dcompiler_N`, `xapofx1_N`,
   `xaudio2_N`, `xinput1_N`, `xinput9_1_0.dll`, `x3daudio1_N`, `xactengine*.dll`. Never the core runtime.
3. Policy per file (as setupapi without force): x86 image only, never a builtin name, never downgrade, equal version kept,
   otherwise write. Versions are read from each file's own `VS_FIXEDFILEINFO`.
4. 64-bit and Itanium cabinets (`_x64`, `_amd64`, `_ia64`) are not opened; spanned cabinets (PREV/NEXT) and
   non-MSZIP folders (LZX, Quantum) are reported (`unsupported-compression`, `bad-cabinet`) and never written partially.
   The December 2006 x86 package needs only stored and MSZIP. Later packages (2010) were not available to measure; if a
   x86 cabinet there is LZX: closed in round 2 (see below).
5. XACT `DllRegisterServer` of the INF: the installed `xactengine*.dll` is loaded and its own `DllRegisterServer` called,
   best effort, recorded, never fatal.
6. One DirectX level: `sdk/win32/include/w32/dxlevel.h` (DirectX 7.0a, 4.07.00.0716, `InstalledVersion` 7). Read by
   `dsetup.c` (`DirectXSetupGetVersion`), `apps/w32srv/defaults.c` (registry `Version`, `InstalledVersion`), the loader's
   DXSETUP record, `scripts/win32/dx_level.py` (DSETUP.DLL version resource in `upper_dlls.py`) and the tests. When d3d8/d3d9
   are qualified and staged this header is the one place that changes.
7. The authored `DirectXSetupA/W` keeps its identity behaviour (flags check, success): the install work belongs to the
   DXSETUP launcher. Game CD `DSETUP.DLL` copies run from their own directory and are outside this lane (items 3 of the
   directive, `ddraw`/`dsound`/`dinput` version resources, belong to fx-inst-sysfacts).

## Measurements (H1, real 9.0c DXSETUP.EXE from the redistributable)

- `DXSETUP.exe` of `dx9c` with all 49 files of the package: exit 0 in 9.4 s, `installed=22 kept=4 failed=0 cabinets=29`:
  d3dx9_24..32, d3dx10, xinput1_1..3 and xinput9_1_0, xactengine2_0..5, x3daudio1_0/1_1; 22 files in `C:\WINDOWS\SYSTEM`,
  none of the core runtime touched. `DllRegisterServer` succeeded for xactengine2_1, 2_3 and 2_5 (the others are older
  re-copies); `xactengine2_0.dll` could not be loaded to register: `missing-export DSOUND.dll #9` (CiukiOS dsound lacks the
  ordinal the DirectX 9.0c XACT 2.0 engine imports; recorded for the dsound owner).
- `DX81Redist.exe` (WinZip SE, extracted layout): DXSETUP of 8.1 is admitted, `installed=0 cabinets=4`, exit 0, nothing
  replaced (8.1 carries only the core runtime; `d3dx8` is statically linked in games).
- `census dx9c` as shipped (the IExpress self-extractor `directx_dec2006_redist.exe`) still stalls inside the extractor
  before DXSETUP starts: the shared "wextract stall" of lane 2 (fx-inst-engines), not this lane.
- Native ASan/UBSan runs of the same core over the real cabinets: byte-identical to `cabextract` for d3dx9_32 and
  xactengine2_5.

## Tests

`tests/host/win32/installers/test_dxredist.py` (authored cabinets only, a test-built MSZIP/stored CAB writer with
checksums and test-built PE files): wanted-name table, inflate against zlib (stored/fixed/dynamic, cross-block
references), the version reader, install/skip/downgrade/protected/x64/stored/spanned/LZX/damaged-cabinet cases, the single
level definition, the order of the admission in `start.c`. Harness fix: the read-only `D:` view of the installer harness
(`test_is5boot.cd_services`) now answers `FindFirstFile` patterns.

## Open (QEMU / hardware)

`acc-installer-dx9c`: `[win32] installer dxsetup-file ... installed` records and files in `C:\WINDOWS\SYSTEM` after running
the 9.0c redistributable; a 2003-2006 game that needs `d3dx9_NN` finds it; the intercepted process still exits 0 on the
real kernel (the order change in `w32_ciuki_start` is only host-verified).

## Round 2

1. LZX folders (typeCompress 0x1503 etc., window 15-21 bits): `sdk/win32/services/cab_lzx.c` wires the pinned,
   unmodified libmspack `lz32/mspack/lzxd.c` (memory-only `mspack_system`, allocation through the installer's allocator)
   behind the hook `w32_dxredist_lzx`. The cabinet reader concatenates the folder's CFDATA payloads (checksums verified
   first), the decoder produces the folder. The hook is installed by `CiukiProcessStart` in the image
   (`scripts/win32/builtins.py` links the two files into ntdll with the lz32 compile flags) and by the H1 host
   (`H1_CABLZX` in `upper_h1.c`, `test_flow_fixtures.py`); builds that do not link it report `unsupported-compression`.
   Evidence: authored LZX cabinets (UNCOMPRESSED-block streams over three frames and an odd length, corrupted frame caught
   by the checksum), and the real x64 LZX cabinets of the December 2006 package (private sample): decoded under ASan, the
   64-bit DLLs carry versions and the version reader now also reads PE32+. A real compressed 2007-2010 x86 cabinet was
   not available; the LZX path is the same code the x64 cabinets exercise, with the x86 window sizes inside the 15-21 range.
2. DSOUND ordinal 9: `GetDeviceID(src, dest)` (dsound.spec of Wine 10.0, `9 stdcall GetDeviceID(ptr ptr)`; DirectX 8 SDK):
   default playback and voice-playback GUIDs map to the playback device, default capture and voice-capture to the capture
   device, every other GUID passes through, NULL arguments give DSERR_INVALIDPARAM. Exported by `scripts/win32/audio.py`
   under its ordinal (replacing the opaque `#9` stub). `DirectSoundFullDuplexCreate` (ordinal 10) is still an unimplemented
   W21 stub. With it `xactengine2_0.dll` loads and registers; all six XACT 2.x engines register in the H1 run. A latent
   limit fixed on the way: only the first 16 installed files were kept for the registration pass (now 64).
3. Regression found and fixed on the way: `w32_ciuki_start` called `w32_installer_intercept` unconditionally, which broke the
   host-model units that link `start.c` without the loader (`test_native_session`, `test_identity_facades`); the call is now
   outside the host model, where there is no loader to admit.

## Round 3

DSOUND ordinal 10, `DirectSoundFullDuplexCreate(capGuid, renderGuid, capDesc, bufDesc, hwnd, level, ppDSFD, ppCapBuf8,
ppBuf8, pUnkOuter)` and `IDirectSoundFullDuplex` (Wine 10.0 `dlls/dsound/duplex.c`; dsound.spec `10 stdcall
DirectSoundFullDuplexCreate(ptr ptr ptr ptr long long ptr ptr ptr ptr)`), in `sdk/win32/audio/dsound.c` on the existing
DirectSound8 and DirectSoundCapture8 objects. The object owns the render device and the capture device. Initialize creates
the render device (default or named GUID), applies the cooperative level, creates the render buffer, creates the capture
device and buffer, queries the buffer to IDirectSoundCaptureBuffer8 and returns both; a second Initialize gives
DSERR_ALREADYINITIALIZED, any failure releases everything created and leaves the outputs NULL, an aggregated call gives
CLASS_E_NOAGGREGATION, a NULL object pointer E_INVALIDARG. Also reachable through `CLSID_DirectSoundFullDuplex`
{FEA4300C-7959-4147-B26A-2377B9E7A91D} via `DllGetClassObject`. Exported @10 by `scripts/win32/audio.py`.
Tests: export ordinal in `test_audio.test_pe_exports_imports_and_i686`; the PE COM probe (`src/probes/win32_audio/
dsound_com.h`, used by the H1 route and the guest) calls it by name in both modes: the no-device H1 route passed here
(NULL out, aggregation, device error with no leaked object, `DllCanUnloadNow` clean). The device-backed route could not be
verified on this host: it already fails at the pre-existing first `Initialize` step (line 69 of the probe) without any of
these changes, so the success path (create, second Initialize, release order, unload accounting) needs the lead's run.

## Round 4

`test_audio.test_real_pe_com_activation` exited 69 (probe line 69, the working-device DirectSound `Initialize`).
Cause: the H1 audio device model (`tests/host/win32/audio/h1_audio.c`) only knew `/dev/audio`. The runtime's endpoint
resolution (`wa_output_endpoint` in `sdk/win32/audio/runtime.c`) opens `/dev/mixer` and sends `MIXER_ENUM_ENDPOINT` before
any output is acquired; with `/dev/mixer` unopenable the acquire returned error 2 and `Initialize` gave DSERR_NODRIVER
(the DirectSound code is correct). Not a stale upper-DLL pin: the run reached PE execution. Fix: the model now serves
`/dev/mixer` as a legacy native service (the runtime's documented path: `MIXER_ENUM_ENDPOINT` answers -22, one default
device; `MIXER_GET_MASTER` full volume). The test also honours `CIUKI_IS5_UPPER` (read-only cache of the qualified PEs), as
`test_is5boot` does.
Running the success path then exposed a real bug in round 3: `duplex_initialize`/`duplex_release` indexed COM vtables with
pointer arithmetic on `const void *` (byte offsets), so the capture object's method pointer was garbage (access violation).
Now `VSLOT(object, slot)`. The probe's full-duplex block passes end to end under PE execution: create, aggregation and NULL
checks, second Initialize DSERR_ALREADYINITIALIZED with NULL outputs, QueryInterface refusal, buffer release, unload
accounting (1 while the object lives, 0 after), capture/playback opens balanced with closes.
