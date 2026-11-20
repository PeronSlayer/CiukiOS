# fx-wormsrun: Worms Armageddon starts (DirectDraw 8-bpp exclusive class)

Directive: `docs/directives/fx-wormsrun.md` (owner 2026-11-20, T23 upd12h, identity a71d0ddb).
Host evidence only (2026-11-20); no image has been built from this state.

## Cause

Team17's `DirectX2D.dll` (Worms Armageddon 3.0, link date 1999-04-20) owns all of the game's
DirectDraw use through one `IDirectDraw2` object. `wa.exe` loads it at run time and calls
`@_reDisplayOpenVideo@20(640, 480, 8, 3, 0)` from three sites (483CDDh, 483DBBh, 484033h). It
never checks the result.

`_reDisplayOpenVideo` (10001250h) does the following:

1. Creates its own `T17` popup window.
2. Calls `SetCooperativeLevel(ghOwnerWindow, EXCLUSIVE|FULLSCREEN)` twice.
3. Calls `SetDisplayMode(640, 480, 8, 0, 0)`.
4. Creates the primary. The caps are `3DDEVICE|PRIMARYSURFACE|FLIP|COMPLEX` (2218h), with
   `DDSD_BACKBUFFERCOUNT` = 2.
5. Gets the back buffer with `GetAttachedSurface(BACKBUFFER)`.
6. Creates two 8-bit palettes, sets them on the primary and the back buffer, then calls
   `Flip(NULL, DDFLIP_WAIT)`.

If any step fails, it calls its own `_reDisplayCloseVideo` (10001740h). That function waits
1 s, calls `RestoreDisplayMode`, releases the primary and destroys the `T17` window.

CiukiOS's authored DirectDraw (`sdk/win32/ddraw/surface.c`) refused every `DDSCAPS_3DDEVICE`
surface with `DDERR_INVALIDCAPS`. The T23 log matches that failure path exactly: a 640x480x8
lease grant, a revoke about 1 s later, the `T17` window destroyed, and focus back on `WAGame`.

After that, `wa.exe` called `@_reBitmapGetWritePtr@12` (100023B0h) through its bitmap wrapper
(40AF40h) on a bitmap whose handle was NULL, because `_reBitmapCreate`/`_reBitmapLoad` had failed
after the display failed to open. The fastcall entry dereferences ECX = NULL at +23C7h. The crash
registers show EAX = ECX = ESI = 0, and EDX = EBX = the pitch out-pointer in the wrapper's frame.

## Sources

- Wine 10.0 and 9.0, `dlls/ddraw/surface.c`, `ddraw_surface_create`: a `DDSCAPS_3DDEVICE`
  request on a ddraw object without 3D only warns: "Do not fail surface creation, only fail 3D
  device creation". The in-tree Wine 9.0 copy has it at
  `third_party/wine9-d3d/dlls/ddraw/surface.c:6764`.
  - Wine 10.0: <https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ddraw/surface.c>
- Microsoft, DDSCAPS: `DDSCAPS_3DDEVICE` means "This surface can be used for 3D rendering". It
  is a heap-placement hint, not a request for a 3D device.
  - <https://learn.microsoft.com/en-us/windows/win32/api/ddraw/ns-ddraw-ddscaps>
- Wine, `ddraw_surface_release_iface` / `ddraw_surface_cleanup` (9.0 lines 564-650): complex
  attached surfaces are destroyed with the root "regardless of their refcount". The comment adds:
  "the 2nd surface was addref()ed when the app called GetAttachedSurface()".
- Wine 10.0, `ddraw7_RestoreDisplayMode` and `ddraw_update_lost_surfaces` (`dlls/ddraw/ddraw.c`),
  and `ddraw_surface7_Restore`:
  - After the application's own RestoreDisplayMode the device is NOT_RESTORED. Restore of a lost
    off-screen surface then succeeds.
  - Only a deactivated device (LOST) refuses.
  - A primary whose size or format differs from the current mode answers `DDERR_WRONGMODE`.
- Microsoft, `IDirectDrawSurface7::Restore`: the failure returns include
  `DDERR_NOEXCLUSIVEMODE`, `DDERR_WRONGMODE` and `DDERR_IMPLICITLYCREATED`.
  - <https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-restore>

## Decision and implementation (`sdk/win32/ddraw`)

1. **`DDSCAPS_3DDEVICE` is accepted** on the primary, its flip chain and off-screen surfaces.
   - A non-primary surface with 3DDEVICE and no OFFSCREENPLAIN is an off-screen render target.
   - It is not advertised in `DDCAPS.ddsCaps`.
   - `IDirect3D*` and `IDirect3DTexture` QueryInterface stay `E_NOINTERFACE` (F5 rule).
   - `DDSCAPS_TEXTURE` and `DDSCAPS_ZBUFFER` stay `DDERR_INVALIDCAPS` (F7).
   - An explicit system-memory 3D target is not lost on a mode change. This matches the
     OFFSCREENPLAIN system-memory rule and Wine's `ddraw_surface_can_be_lost`.
2. **Implicit surfaces die with their complex root.** If the application still holds a reference
   to a back buffer when the primary is destroyed:
   - The back buffer's pixel storage and video-memory budget are returned at once.
   - The object stays an empty, lost shell (`orphan`) until its last Release. Lock, Blt and BltFast
     answer `DDERR_SURFACELOST`; Restore answers `DDERR_IMPLICITLYCREATED`.
   - Process exit destroys orphans first, while their device is alive.

   Before this change, every `_reDisplayCloseVideo` leaked two 640x480 back buffers of the
   budget, so after enough game/frontend cycles OpenVideo would fail again with
   `DDERR_OUTOFVIDEOMEMORY`.
3. **Restore after the owner's own RestoreDisplayMode**: a lost off-screen surface restores while
   no mode is outstanding (`mode_set` 0). DX2D relocks its bitmaps through Lock →
   `DDERR_SURFACELOST` → Restore between CloseVideo and the next OpenVideo.
   `DDERR_NOEXCLUSIVEMODE` remains in two cases:
   - a lease revoked under a set mode (deactivation);
   - the primary chain, which needs a lease to be shown.

The USER lease glue needs no change. The T23 grant went to `WAGame` (DX2D's
`ghOwnerWindow`) while DX2D's `T17` popup was in the foreground. The lease held until the
application's own RestoreDisplayMode.

## CD check (secondary evidence)

`wa.exe` 44CF60h scans drives C: to Z:. It skips DRIVE_NO_ROOT_DIR, FIXED, REMOTE and RAMDISK
drives. It takes the drive whose `GetVolumeInformationA` label, read into a 16-byte buffer and
uppercased with `_strupr`, equals `WA`. The result drive letter feeds `%c:\data\streams\title.wav`.

In the T23 session, the first launch (pid 86) correctly showed "Please insert the Worms
Armageddon CD", because a different disc was in D:. The optical log then shows the eject and a
new 22-entry disc, and the second launch (pid 88) passed. This is Windows 98 behaviour.

The first `CreateFile` on that disc took 2129 ms (`vfs_hold drive=D op=lookup`, ~10^5 cache
lookups). `fs_ro_lookup` builds a cached directory view. On a Joliet disc, each entry's
`primary_alias` → `match_child` rescans the PVD directory (O(n²) block reads; directories add
`dir_signature` per PVD subdirectory). This is a one-time cost per directory, left for a separate
filesystem directive.

## Host evidence

`tests/host/win32/ddraw/engine.c`:

- `team17`: the DX2D sequence, call for call, on IDirectDraw2:
  - startup bitmaps;
  - 12 OpenVideo/CloseVideo lease cycles, each with a new token;
  - bitmap relock;
  - BltFast and Flip presenting on the new lease;
  - orphan shells and budget return;
  - Alt+Tab refusal kept;
  - leak-free process exit.
- `caps-class`: the 3DDEVICE class (accepted, not advertised; TEXTURE/ZBUFFER/D3D refused;
  system-memory target not lost; leaseless exclusive primary still refused).

With the pre-change `surface.c`, `team17` aborts at the first `dx2d_open` and `caps-class` aborts
at the 3DDEVICE render target.
