# Integration fixes: credits, release inventory and DirectDraw COM

Research clock (`date -Iseconds`): 2026-11-26T11:24:45+01:00.

The [Wine 9 DirectDraw factory](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/main.c)
maps CLSID_DirectDraw and CLSID_DirectDraw7 to the same uninitialized
DirectDraw creator, and CLSID_DirectDrawClipper to the exported clipper
creator followed by QueryInterface/Release. It accepts IUnknown and
IClassFactory on the factory and rejects aggregation. Its LockServer is
successful while its default
[DllCanUnloadNow](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/winecrt0/dll_canunload.c)
returns S_FALSE. Follow that resident-module policy: the authored native
pacing worker retains code pointers until process detach.

Microsoft documents that
[Initialize](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-initialize)
is required after CoCreateInstance; exported DirectDrawCreate objects are
already initialized. The authored factory therefore creates a pending
device, whose device methods return DDERR_NOTINITIALIZED until Initialize.
IUnknown identity and reference counting remain available. Direct3D
handover preserves this pending state using Wine's COM creator rather than
the already-initialized DirectDrawCreateEx. Registry COM objects also use
this handover when a shim redirects static imports to Wine. Selecting a non-display board
through Initialize uses the same board provider as DirectDrawCreateEx.

The [Wine class registration](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/ddraw_classes.idl)
and the upstream
[DirectDraw 7 registration change](https://www.winehq.org/pipermail/wine-cvs/2008-January/039807.html)
specify the three class GUIDs, display names and Both threading model.
Microsoft's [InprocServer32 contract](https://learn.microsoft.com/en-us/windows/win32/com/inprocserver32)
places these below HKLM\Software\Classes\CLSID, visible as HKCR. Seed them
in the existing registry defaults path with ddraw.dll as server. This
applies to every process; the Wine shim is not required for activation.
The local Windows 98 Resource Kit (`wrkc12_1.htm`, DirectDraw overview,
and `wrkc30_3.htm`, AGP section) describes DirectDraw's graphics/memory
role, but does not specify these COM registration values. Registration
details above come from the primary implementation and COM documentation;
no claim of a registry capture from a Windows 98 machine is made.

The Wine graphics image-selection predicate was refactored in commit
53406529ad1ebc41c12ace5d0db239984e01fe51 into
scripts/win32/upper_dlls.py:staged_entry. It still selects wine_d3d=True.
Update the integration test to check the helper and its strict Boolean
semantics; restore no duplicate image-builder code.

Release classifications follow the canonical build recipes, not hardware
qualification. Cirrus is in CIRRUS.CKM; NV03, Matrox, OpenChrome, Rage 128,
Trident and shared newlib math are linked image inputs. The Intel and i740
DDX candidates have host recipes but no canonical build admission. Historical
DRI1/Mesa imports are research only, with unresolved S3V per-file grants;
exclude them from distributed source archives. Their retained upstream
NOTICE/COPYING/UPSTREAM files provide the inventory's licence evidence.
Credits use only the dialog's existing statuses. Image means inclusion and
does not settle a missing upstream archive or hardware qualification gate.

See build/codex/integfix5-report.md for commands and results. Host checks
cannot establish guest COM activation or physical hardware behavior.
