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
