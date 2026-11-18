# Installer shortcuts and Half-Life startup audit

Research sources and implementation decisions for directive `fx-hlfix`:

- Microsoft [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links)
  and [IShellLink::Resolve](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishelllinka-resolve):
  persist target, arguments, working directory and icon separately; try the
  saved path before bounded moved-target recovery, suppressing UI for NO_UI.
- Microsoft Platform SDK [Command-String Interface](https://techshelps.github.io/Win32/html/m40p2g.htm)
  and [KB Q138800](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/138/800.HTM):
  PROGMAN CreateGroup/AddItem is an installer shortcut route. CiukiOS's
  `ws_native` rejects non-C: targets, unlike its Win32 loader and desktop.
  Use the same C: root and `/mnt/<letter>` mapping for DDE target checks.
- Revenera [AddFolderIcon](https://docs.revenera.com/installshield/LangRef/LangrefAddFolderIcon.htm):
  executable quoting is separate from argument quoting; Start In and icon
  are distinct fields. This current vendor reference documents the interface,
  not proof of the precise route taken by the owner's IS5 binary.
- Microsoft [KB Q51978](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/51/978.HTM):
  first primary on each disk, then logical drives across disks, then remaining
  primaries. The rule is more specific than simply all primaries before all
  logical drives. Windows 98 does not use NT Mount Manager persistence.
  The read-only Windows 98 Resource Kit chapter 5 `wrkc05_6.htm`, CD-ROM
  Support/RAMDrive, confirms that MSCDEX assignment follows Config.sys;
  chapter 10 `wrkc10_5.htm`, Partitioning Drives, distinguishes the physical
  disk order and primary/extended/logical partitions. Book text is not copied.
  The old boot loop mounted every partition on disk 0 before examining disk 1.
  Enumerate fixed disks in the three documented passes before optical media;
  retain the existing CBI1 boot identity and the single-disk hot-add interface.
- Microsoft [CreateProcessA](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa):
  preserve the executable, quoted command line and current directory as
  separate launch inputs. CiukiOS's desktop helper already supplies the
  target's parent directory when a PE shortcut omits Start In.
- Microsoft [Application Registration](https://learn.microsoft.com/en-us/windows/win32/shell/app-registration):
  App Paths is a ShellExecute executable lookup, not a CreateProcess lookup;
  Uninstall entries are separate installer state, not shortcut targets.
  The shell previously omitted this lookup. After an ordinary bare-executable
  search fails, consult the Windows 98 HKLM key (including an omitted .exe),
  remove enclosing target quotes and construct a private child environment
  with its Path prefix. Preserve arguments and Start In. Qualified shortcuts,
  document handlers and access errors do not use this fallback. HKCU App Paths
  is a later Windows feature and is not imported into the Windows 98 model.
- Valve's [Half-Life SDK](https://github.com/ValveSoftware/halflife):
  game/client SDK sources are not the proprietary 1998 engine. Exact engine
  imports, renderer selection, registry values, mutex/class names and failing
  calls require the lead's trial logs or a read-only binary inspection.

Host results, the API audit and remaining decisions are recorded in
`build/codex/fx-hlfix-report.md`. No game execution or hardware evidence is
claimed by host path and API tests.

## Runtime readiness boundary

| Startup facility | Repository evidence and boundary |
| --- | --- |
| OpenGL | `sdk/win32/opengl32/context.c`, `mesa.c` and `sdk/mesa/device.c` implement WGL context creation/current binding and the static Mesa device bridge. Microsoft [wglCreateContext](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-wglcreatecontext) requires the DC pixel format before context creation. Use the real Mesa WGL host fixture as evidence; the generic W32_HOST_MODEL provider substitutes a driver. No engine frame is claimed. |
| Software renderer | `sdk/win32/ddraw/device.c`, `surface.c`, `blit.c` and `sdk/win32/gdi32/objects.c` implement palette/surface/DC transfers, exclusive/windowed modes and GetBoundsRect. Authored DirectDraw pixel and loss/regrant fixtures exercise those paths. The engine's renderer DLL and exact mode sequence remain unknown. |
| DirectSound | `sdk/win32/audio/dsound.c`, `mix.c`, `runtime.c` implement primary/secondary buffers, cooperative level, looping, lock/unlock, position and PCM mixing. Microsoft's [DirectSound driver models](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416769(v=vs.85)) distinguish the 9x VxD and WDM paths; a process mixer is not evidence of the game's exact DMA timing. |
| WinMM/CD | `sdk/win32/audio/misc.c`, `mcicd.c`, `mcistr.c` implement mixer queries/stream volume and MCI CD open/play/stop/status/TOC/notifications. Microsoft's [CD device example](https://learn.microsoft.com/en-us/windows/win32/multimedia/opening-a-simple-device-by-using-the-device-type-constant) uses MCI_OPEN_TYPE_ID. Physical Red Book/analog audibility needs the trial drive/media. |
| Mixer correction | `misc.c` returned success while ignoring master-control writes. Microsoft [mixerSetControlDetails](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-mixersetcontroldetails) sets the requested control. The project's `docs/design/win32-personality-contract.md`, Audio, explicitly maps master/wave controls to stream gain and reserves the system master to the desktop. Apply that existing policy to both get and set: master writes now affect the caller's stream and read back consistently, without granting system-master authority. This remains the documented virtualization difference from a Windows 98 global mixer. |
| Registry | The production hive service and advapi32 facade persist arbitrary HKCU/HKLM keys. Tests write and reload authored Valve/Half-Life, App Paths and Uninstall values. Do not seed guessed renderer, resolution or CD-key values for an unidentified game build. |
| Command line/Start In | `apps/desktop/win32_launcher.c` supplies a quoted Windows image name, preserves the argument tail and uses an explicit Start In or the PE's parent directory. Long paths on E: are checked through the real file API after cache/namespace remount. |
| Mutexes/classes | `sdk/win32/kernel32/core.c`, `src/kernel/proc/win32/objects.c` and `sdk/win32/user32/windows.c` provide named mutex creation, duplicate-name status, class registration and FindWindow. Microsoft [CreateMutexA](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-createmutexa) and [RegisterClassA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-registerclassa) describe these generic mechanisms. No evidence identifies this executable's exact mutex/class strings. |

The previously documented Half-Life imports GetBoundsRect, OpenFileMappingA
and WindowFromDC already have implementations and existing host regressions.
The directive's unknown trial failure must be matched to logs/imports before
claiming that the original game starts or renders correctly.

---

# fx-hlfix (2026-11-18): Half-Life frozen picture and CPU loop on a leased screen

This section is a later directive with the same id. It does not change the
installer and shortcut decisions above.

## Evidence

- **Frozen boot (upd11, black box)**: the 28 s before power-off show
  `hl.exe` with one lease (`[3d] cpu ... generation=15846`).
  - Main thread: 92 % user time.
  - Hot pages: `7048a000`, `7042f000`, `7042e000`.
  - No `W32_DISPLAY` operation (`513.x`) appears in `[3d] ops`. About 113
    calls a second are counted as `0.0`, which is a record refused by
    `w32_record_validate` before the operation is known.
  - No `[display] present` records.
- **Same signature on upd9**: the HL launcher at mode 273 (640x480x16) had one
  `phase=gdi-frame`. After it the hot pages and ops are identical, and two
  dialogs (`#32770`) were answered blind before Ctrl+Alt+Del.
- **Module map**: upd11 was built from the img53L worktree at 10:50
  (`build/lead-scratch/upd11-chain.sh`).
  - Its `builtin-store.json` puts `user32.dll` at `0x70410000`-`0x7080e000`.
    `ntdll.dll` is at `0x70000000`.
  - Relinking the same `user32-objects` with `/map` produces an identical
    `.text` size. That map places:
    - `gdi_compose` at `0x7042edf0`-`0x7042f060`, straddling both hot pages;
    - `u32_display_gdi_present` at `0x7042e960`;
    - `w32_u32`, `w32_put16` and `w32_fill` (`services/bytes.c`) on page
      `0x7048a000`.
  - No `sw.dll`, `hw.dll` or Mesa page appears, so the engine never ran. The
    launcher was the only code running.

## Root causes

1. **The kernel refused every damaged FRAME.**
   - `src/kernel/proc/win32/records.c` (f5-08, 2026-10-19) rejected
     `W32_DISPLAY_FRAME` with `first`/`count` before dispatch.
   - fx-swpresent (f685843e8) implemented damaged frames in
     `display_present.c` (`frame_damage`) and documented them in
     `present_abi.h`, but did not update the validator.
   - fx-hlvideo's GDI presenter therefore got only its first, whole frame
     accepted. Every later GDI paint failed with EINVAL: logo animation,
     buttons and dialogs.
   - Host tests did not catch it because the USER fixture's display gate
     never ran the kernel validator. `kernel_core_test.c` even asserted the
     refusal.
2. **A refusal became a CPU loop.**
   - `u32_display_gdi_present` kept the refused rectangle and retried it on
     every flush.
   - `PeekMessage` flushes on every call, so the HL launcher's
     message loop recomposed and resubmitted about 110 times a second.
   - Damage merging grew the rectangle to the whole 640x480 window.
   - The result was 92 % CPU and a picture frozen at the first composition.
     Invisible dialogs made the system look hung, which is what the owner
     reported as "displayed badly" and "froze the PC".
3. **The composition was slow.** Per-pixel calls to the out-of-line byte
   helpers, plus a byte-wise `w32_fill`, cost several ms per 640x480
   composition. `services/bytes.c` is a separate object with no LTO.
4. **The grace frame waited for an event.** A launcher blocked in
   `GetMessage` received its first composition only when the next message
   arrived. upd9 shows `first-frame ms=484` instead of 250.

## Sources and decisions

- Microsoft, [IDirectDraw7::SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel)
  and [GetGDISurface](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-getgdisurface):
  GDI keeps drawing on the primary surface of an exclusive full-screen
  program, so only the pixels GDI paints change.
- Wine 10.0 `dlls/ddraw/surface.c`, `ddraw_surface_update_frontbuffer(surface,
  rect, read, swap_interval)`
  ([mirror](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ddraw/surface.c)):
  `Unlock` of the primary pushes only the locked rectangle
  (`&surface->ddraw->primary_lock`); `ReleaseDC` passes NULL (whole surface).
  Front-buffer updates by rectangle are the reference behaviour. CiukiOS
  keeps damaged FRAMEs and fixes the validator rather than presenting whole
  frames for every GDI paint.
- **Decision: one record rule.** `ciuki_w32_display_record_valid`
  (`present_abi.h`) is the W32_DISPLAY rule.
  - `records.c` uses it.
  - The USER fixture's display gate calls the kernel's own
    `w32_record_validate` and the `frame_damage` bounds, so a presenter can
    no longer pass host tests with records the kernel refuses.
  - A damaged FRAME needs a non-zero width and height. An origin without a
    size is refused.
- **Decision: refusal policy** (`gdi_refused`).
  - EACCES or EPERM drops the update, because the token is stale.
  - EINVAL on a partial frame falls back to one whole composition when no
    program frame exists. When the program presents its own frames the
    update is dropped, so GDI never paints black over them.
  - Anything else retries after 16 ms, never on the next flush.
  - Eight consecutive non-transient refusals stop that generation's
    presenter until the next grant, with the record `[user32] display
    phase=gdi-halted`. EBUSY and EAGAIN are transient, are paced, and never
    halt it.
- **Decision: pacing.**
  - With no program frames, pending rectangles go as one bounding frame. The
    whole screen belongs to GDI, so the union is exact, and each FRAME waits
    for a presenter slot.
  - With program frames, rectangles from different windows stay separate.
  - Merging also requires that the union is at most twice the two areas.
- **Decision: the message wait.** `MsgWaitForMultipleObjectsEx` bounds its
  slice by `u32_display_gdi_due()`, read after the pre-block flush, with a
  minimum of 1 ms. The grace composition and the retries then happen
  without another event, and cannot spin.
- **Decision: composition speed.** The loops use whole-word loads and stores
  and inline RGB565 packing. The PE build of `gdi_compose` has no call in
  its pixel loops.

## Regaining control and starvation

- In the frozen boot the desktop kept running: `desktop_us` was 40-70 ms per
  second and the display worker was idle.
- The black box holds no `present_lease=attention` and no revoke in its last
  28 s, so no Ctrl+Alt+Del reached the kernel in that window.
- Alt+Tab already revokes the lease through the switcher (`apps/desktop/shell.c`
  `switcher_open`). Ctrl+Alt+Del is the kernel secure attention: upd9 shows
  `attention`, then revoke, and fx-q3lease3 ends the EPERM revoke loop.
- The game thread ran at normal priority 9.
- The freeze was the picture, not the scheduler. No scheduler change was
  made.

## Not changed here

- The kernel `display-...` task at about 50 % during Quake III is owned by
  fx-q3audio.
- The OpenGL copy path (`opengl32/present.c`, used when no GPU frame is
  presented) got the same whole-word conversion. The DirectDraw XRGB1555
  shim conversion (`ddraw/native.c`, `w32_dib_put` per pixel) only serves
  the 555 compatibility shim and is unchanged.
- Direct3D renderer: owned by the d3d (wined3d) lane.

## Round 2 (2026-11-18): readable records, 555 conversion, Direct3D status

- **`[3d] ops` and latency records.** `w32_record_key`
  (`src/kernel/proc/win32/latency.h`) is now the only place that names a
  call.
  - It records the action of W32_DISPLAY, W32_RENDER3D, W32_APC,
    W32_CONTEXT and W32_VIEW, in addition to the kinds recorded before.
    A display frame now reads `513.3` instead of `513.0`.
  - A record refused by the copy or by `w32_record_validate` is
    `W32_REFUSED_RECORD` (`65534`), with the requested operation as its
    action, for example `65534.513`. Before, it was an anonymous `0.0`, the
    signature of the trial logs. Its call name is `Refused`.
- **DirectDraw XRGB1555 shim.**
  - `dd_555_to_565` / `dd_555_to_565_row` (`sdk/win32/ddraw/internal.h`)
    replace the per-pixel calls to `w32_dib_rgb`, `w32_dib_encode` and
    `w32_dib_put` in `native.c`.
  - Derivation: `gdi32/dib.c` expands 5 bits to 8 as `(v<<3)|(v>>2)`, and
    the RGB565 encoder keeps the top 5 or 6 bits. So red and blue stay as
    they are, and green becomes `(g<<1)|(g>>4)`.
  - The host test compares all 65536 inputs with the DIB engine.
- **Direct3D.**
  - The Wine 9.0 graphics lane (`third_party/wine9-d3d`) is ported, with
    candidate DLLs and host scene evidence, but it is not in the image.
  - Savage has no `PRESENT_PLANE`.
  - Half-Life D3D therefore needs image integration, a per-process DirectDraw
    choice, the Savage plane present, and the first PE32 execution.
  - The status and staged directives are in
    `build/codex/fx-hlfix-d3d-plan.md`.

## Round 3 (2026-11-18): D3D-1 fx-d3dinteg, D3D-2 fx-savageplane, D3D-3 fx-d3dhl

**D3D-1, the image integration.**

- `scripts/win32/wine9_d3d.py`:
  - `cached_build` runs from the upper step of the image build. Its key is
    the archive, the vendored manifest, the platform patch, the recipe file,
    the flags and the address region.
  - A rebuild must reproduce `config/wine9-d3d.json`. Two clean builds gave
    identical PE hashes.
  - `stage` adds `wined3d.dll`, `d3d8.dll`, `d3d9.dll`, and Wine's
    `ddraw.dll` as `wineddraw.dll`. It verifies hashes and bases (inside
    `0x75000000`-`0x76000000`), refuses shadowed builtins and overlaps, and
    writes `BUILTIN.BIN`.
  - The image builder copies the four PEs, the notices and the platform
    patch.
- Import closure against the current core and upper PEs: 0 missing, no W21
  stub bound.
- Image size: the standard 512 MiB image's FAT32 has 208 MiB free
  (FSInfo of the last img53L build), and the lane adds 2.9 MB.
- **Shim `ddraw-wined3d@1`** (shim id 12; W20 table of the personality
  contract), with two forms:
  - Bare: the whole process uses Wine's DirectDraw. The loader's
    `w32_ldr_store_name` maps the module `ddraw.dll` to the builtin file
    `wineddraw.dll`, and `w32_builtin_version` follows it.
  - `(a.dll|b.dll)`: only the static `ddraw.dll` imports of those modules
    bind to the separate module `wineddraw.dll` (`w32_ldr_import_name`).
    The importer list lives in the new field
    `ciuki_w32_compat.ddraw_importers[128]`; the record grows from 800 to
    928 bytes, in both headers.
  - The kernel validates the field and prints it in `[win32] start ... shims=`.

**Decision: the hl.exe entry is scoped to hw.dll.** The lead's decision
accepted that the launcher and the software renderer would also run on
Wine's DirectDraw, provided the HL tests passed under the shim. They do not:
- Under Wine's DirectDraw a CPU-drawn flip chain (`scene5.c`) reaches the
  screen as one padded texture per frame.
- At 640x480 that texture is 1024x512 RGB565. It is beyond the Mesa Savage
  limit (`driCalculateMaxTextureLevels`, savage_xmesa.c:428, 512 on the
  fixture heap), so Wine consumes `GL_INVALID_VALUE` and nothing is presented.
- At 320x240 (512x256) it works.

So `SHIMS.INI` uses `ddraw-wined3d@1(hw.dll)`:
- the engine DLL that carries the D3D renderer gets Wine's DirectDraw;
- `hl.exe`'s own DirectDraw (the launcher's mode set and the software
  renderer) keeps the authored DirectDraw, which the round 1/2 HL tests
  cover.

**Wine 9 platform patch additions.** All are recorded in
`third_party/wine9-d3d/README.md`.
- `wined3d_private.h` / `state.c`: `const uint32_t *tss`. The fx-d3dcaps
  addition broke the PE build (DWORD is unsigned long on the Windows target).
- `ddraw/surface.c`: 3D render targets and Z-buffers no longer take the
  reserved, sysmem-pinned allocation of 16-bit modes.
  - Evidence: the Half-Life-class Direct3D 6 scene at 640x480x16 hit a CPU
    clear and then a 1024x512 RGB565 upload (`GL_INVALID_VALUE`,
    texture.c:1043; render target `pin_sysmem=1`, `locations=SYSMEM` from
    `ddraw_surface_reserve_memory`).
  - Upstream reason for the reservation: low-bpp video memory surfaces of
    2D titles. That is kept for every other surface.
- `wined3d/resource.c` `wined3d_resource_init`: a resource with no bind
  flags passed every capability check, so after the non-power-of-two 2D
  type was skipped it took `GL_TEXTURE_RECTANGLE` without
  ARB_texture_rectangle (`GL_INVALID_ENUM` on Savage). A type that cannot be
  textured is now skipped, and the padded 2D texture is used.

**Fixture rot repaired.** `tests/host/win32/d3d9/mesa_common.inc` used a
positional `struct drm_driver` initializer, which broke when `poll` was
added. It is now designated.

**D3D-3, the Half-Life-class DirectX 6 sequence.**
- `scene6.c`: `DirectDrawCreate`, IDirectDraw4, IDirect3D3 HAL enumeration,
  an exclusive mode, a 3D flip chain with D16, IDirect3DDevice3, a viewport,
  managed RGB565 textures, two-stage lightmaps and the two-pass DESTCOLOR
  route, Flip, Alt+Tab loss, `RestoreAllSurfaces` and managed contents.
- The Savage boundary computes its client layout with the production
  owner's rule (`savage3d_owner.c` `mesa_open`), so it can model 640x480 and
  800x600 at 16 and 32 bpp (`--mode`, `--color 16`).
- Gates: sampled uploads, hardware draws, zero fallback, software spans and
  GL errors, the drawn plane equals the presented plane, no attachment
  transfers.
- Before the `ddraw/surface.c` change, 640x480x16 failed with
  `GL_INVALID_VALUE`.

**D3D-2, the Savage `PRESENT_PLANE`.**
- `savage3d_mesa_present_plane` shares the queued X.Org EXA copy of
  `savage3d_mesa_present`, with the source taken from the selected plane.
- Its sources and tests are in the round 3 section of
  `build/codex/fx-hlfix-report.md`.
