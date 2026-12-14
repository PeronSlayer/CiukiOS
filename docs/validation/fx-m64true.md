# fx-m64true: Mach64 True Color desktop and 3D decided per application, as Windows 98/2000

Directive `docs/directives/fx-m64true.md`, Round 2 (owner decision 2026-12-07 19:57: "behave as Windows 98/2000 did
with the ATI driver"). Written 2026-12-07 20:15 CET. Host evidence only; no QEMU or hardware run belongs to this record.

## 1. What Windows 98 and Windows 2000 did on a Rage Mobility with 8 MiB

### 1.1 Sources

| # | Source | What it says |
| --- | --- | --- |
| S1 | Windows 98 SE `dxati.inf` (PRECOPY1.CAB, 05.05.1999; local extract `build/win98se/inf/dxati.inf` of the owner's media, not redistributed) | The inbox ATI INF. `[ATI64.AddReg]` (line 227), `[ATI_M64.AddReg]` (Rage II/VT/GT, line 301) and `[ATIR3.AddReg]` (Rage Pro, line 384) all set `HKR,DEFAULT,Mode,,"8,640,480"` (lines 230, 304, 387). The `MODES` keys list 8, 16, 24 and 32 bpp at 640x480 through 1280x1024 (1600x1200 for 8/16 and, on ATIR3, 24/32). The only LT entry is 4C54 (line 46): no Rage LT Pro or Rage Mobility ID (4C42/4C49/4C4D/4C50/4C52) is in the inbox INF, so those chips came with an OEM or ATI driver. |
| S2 | Windows 98 Resource Kit, chapter 24, "Configuring Display Resolution and Colors" and Table 24.2 (`build/rskt/wrkc24_3.htm`) | Display Properties offers "Colors" and "Screen Area"; the change applies without a reboot when the driver supports it. Table 24.2: 16 bpp is 65,536 colours, 24 and 32 bpp are both 16.7 million colours (32 with an 8-bit alpha byte). |
| S3 | Microsoft KB Q102992, "REG: Device Driver Entries, PART 5" ([archive](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/102/992.HTM)) | `DefaultSettings.BitsPerPel/XResolution/YResolution/VRefresh` hold "the mode requested by the user". "Only the window manager" reads them and matches them against the miniport's mode list. If no display driver can set it, the system sets "any mode it can". |
| S4 | ATI `ati2mpab.inf`, Windows 2000, `DriverVer=10/19/2000, 5.00.2195.4043`, "ATI RAGE MOBILITY-M1 AGP" `PCI\VEN_1002&DEV_4C4D` ([driverguide copy](https://contents.driverguide.com/content.php?id=104238&path=7510016%2FM6.11.98-T01_9_Gateway%2FATIDrive%2Fati2mpab.inf)) | `[ati2mpab_SoftwareDeviceSettings]` has **no `DefaultSettings.*` value** and no mode list. Modes come from the driver at run time, minus the binary `DALRestrictedModes`. Its OpenGL ICD is `ATIO2KAB.DLL` with `OpenGLICDDisabled=0`. |
| S5 | A vendor INF that does set a default: NVIDIA `nv4_disp.inf`, Medion OEM section ([driverguide copy](https://contents.driverguide.com/content.php?id=83271&path=nv4_disp.inf)) | `DefaultSettings.BitsPerPel=32`, `XResolution=1024`, `YResolution=768`. OEM INFs chose the first mode; generic INFs left it to the system. |
| S6 | Windows 2000 Resource Kit, "Customizing and Automating Installations" ([Microsoft Learn](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc977175(v=technet.10))) | The answer file's `[Display]` BitsPerPel/Xresolution/Yresolution. "If the settings that you specify are not valid, Setup finds the closest match." |
| S7 | DirectX 7 SDK (MSDN April 2000), "Creating a Direct3D Device" ([copy](https://library.thedatadungeon.com/msdn-2000-04/dxfound/hh/directx/imover_0v50.content.htm)) | "When it is used with a hardware-accelerated rendering device, the render-target surface that you use must be created in display memory (with the DDSCAPS_VIDEOMEMORY flag). Otherwise, it must be created in system memory." |
| S8 | DirectX 5/6 docs, "Creating the Direct3D Device" ([copy](https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/imover_6zhg.htm)) | A hardware rasterizer's surface "must be in video memory"; "for a software rasterizer the z-buffer should always go into system memory". |
| S9 | DirectDraw docs, "Step 1: Creating the Off-Screen Surfaces" ([copy](https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/ddoverv_9cjb.htm)) and `IDirectDraw7::CreateSurface` (DX7 reference) | With DDSCAPS_VIDEOMEMORY and not enough display memory, CreateSurface returns `DDERR_OUTOFVIDEOMEMORY`. |
| S10 | `PIXELFORMATDESCRIPTOR` ([Microsoft Learn](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-pixelformatdescriptor)) and WGL_EXT_pixel_format | An application picks an ICD (hardware) or generic (`PFD_GENERIC_FORMAT`, software) pixel format for its own window. The choice is made per context, not system-wide. |
| S11 | xf86-video-mach64 6.9.7 `atiscreen.c:153-163`, `atimach64exa.c:438-516` (local, `third_party/xf86-video-mach64-6.9.7`) | 1024x768@32 on 8 MB: "3.0 MB front, ~0.5 MB, 3.0 MB back, 1.5 MB depth, 0 textures". Linux then turns DRI off for the whole server, which is a global switch, unlike Windows. |

Not found: the default mode Windows 2000 sets after a driver install whose INF has no `DefaultSettings` (S3 says only
"any mode it can"). Also not found: Compaq's Armada E500 SoftPaq INF (SP12709 is the Windows 95 Rage Mobility 6.10
driver and lists no modes), and an ATI readme that describes the ICD's behaviour when its buffers do not fit.

### 1.2 Findings

1. **Default resolution and depth.** Windows sets no fixed True Color default for this chip.
   - Windows 98's inbox INF starts every Mach64 family at 640x480, 256 colours (S1), and does not list the Rage Mobility at all.
   - ATI's own Windows 2000 Mobility INF sets no default (S4). The window manager then uses the user's or OEM's request, or any mode it can (S3, S6).
   - The resolution and depth a user saw came from the OEM's preinstalled settings or from Display Properties. An OEM INF could set 1024x768x32 (S5).
2. **Display Properties** offered 8, 16, 24 and 32 bpp at each listed resolution on the Rage family (S1, S2).
3. **Hardware 3D was decided per application.** It was never a global switch tied to the desktop mode.
   - A Direct3D HAL device needs its render target and z-buffer in display memory (S7, S8). A surface that does not fit returns `DDERR_OUTOFVIDEOMEMORY` (S9).
   - The application then chose: a smaller or full-screen mode of its own (with memory freed by the desktop's frame), or the RGB software device.
   - OpenGL chose ICD or generic per pixel format and context (S10).
   - So on 8 MiB at 1024x768x32, a windowed program at desktop size had no hardware 3D, while a full-screen game in its own 640x480 or 800x600 mode did.

## 2. Decisions implemented (round 2)

| Item | Decision | Where |
| --- | --- | --- |
| Default mode | The preferred default stays round 1's: the panel/boot size at 32 bpp where the DDX's native set qualifies, else 16 bpp. Windows itself has no fixed default for this chip (finding 1), and because 3D is decided per application (finding 3), True Color on the desktop costs no game its acceleration. The literal Windows 98 inbox value (640x480x8) is **not** applied; see the report's decision D1. | `src/kernel/drivers/video/mach64/driver.c` `desktop_preferred` (unchanged), `apps/desktop/desktop.c` `display_start_preferred` |
| Display Properties | Lists every eligible linear mode: 8, 16 and 24 bpp (BIOS) and 32 bpp (native) at the panel's sizes, as S1. | `apps/control/display.c` (unchanged) |
| 3D per application, native R3D path | A surface above the qualified envelope is refused at layout (`-EOPNOTSUPP`); a render target or depth buffer the free heap no longer holds gets `-ENOMEM`. **Corrected in round 3 (review F7):** every real program opens its context with `R3D_HARDWARE_REQUIRED` (the wire `CIUKI_R3D_OPEN`, `render3d_transport.c:78`), so it receives that error, and the per-program software fallback is `opengl32`'s (`sdk/win32/opengl32/backend.c:370-380`: a refused `open` selects the software provider for that context, `reason=provider_open_failed`, or `provider_open_busy` for a transient refusal). The `render3d.c` branch that moves a context to software itself (`:335`, with `demoted` at `:209` returning the heap reservation) is reached only by `R3D_AUTO` contexts, which no production caller creates (kernel probes use `R3D_SOFTWARE`). | `sdk/win32/opengl32/backend.c:370-380`; `src/kernel/drivers/video/render3d.c:209,335`; `mach64/mach64_3d.c:129` `dimensions` |
| 3D per application, Mesa DRM path (GL and D3D programs) | Already per client: `mach64_mesa_layout` sizes front, back, depth and the DDX's minimum textures for the program's own drawable. A client that does not fit gets `-ENOMEM`, and `opengl32` keeps that context on the software provider (`sdk/win32/opengl32/mesa.c`, `provider=software`). A full-screen game's own mode frees the desktop's frame. Host-checked at E500 geometry. | `src/kernel/drivers/video/mach64/mesa_owner.c:38` (unchanged), `tests/host/mesa_mach64_test.c` |
| Hardware qualification | Q2 (full size) runs at the largest geometry whose budget fits the free heap. That is the scanout's size when it fits, else 1024x768, 800x600, 640x480, 512x384, 400x300 or 320x240, no larger than the scanout. The card is 3D-capable when the engine passes there (driver rule 1). The qualified envelope bounds hardware surfaces (caps `max_width/height`). The device stays bound to the scanout generation, as before. | `mach64/mach64_3d.c:748` `mach64_3d_full_bytes`, `:760` `mach64_3d_fit`; `mach64/mach64_3d_owner.c:399` |
| Failed default (decision 4) | A machine record `/system/settings/display-default.cfg` is written before a natively set default is applied. **Round 3:** it is removed, with the directory fsync'd, on the first user input after a complete frame showed the mode (not on the frame itself). It becomes `failed` when the kernel's fallback replaced a mode the driver struck, or when a boot never got as far as that input; a refusal that struck nothing (out of memory, busy) removes it. A matching record keeps the default off, and the desktop then uses the firmware 16 bpp mode of that size. A different PCI id, video memory size or kernel build (the drivers are built with it) removes the record, so new hardware or a new driver tests the default again. | `apps/desktop/display_default.h`, `apps/desktop/desktop.c` `display_start_preferred`/`display_default_settle`, `apps/desktop/client.c` `desk_display_frame_commit` |

## 3. Armada E500 numbers (host model; hardware evidence pending)

- VBE total 8,323,072 bytes. The 1024x768x32 frame is 3,145,728 bytes, so the heap is 5,177,344 bytes.
- Q2 budget at 1024x768: 8,232,960 bytes, which does not fit. At 800x600: 5,173,248 bytes, which fits with 4,096 bytes to spare. The probe therefore qualifies the engine at 800x600 on the 1024x768x32 desktop.
- Mesa clients on that desktop:
  - 1024x768x32 and 800x600x32 windows do not fit with the DDX's minimum texture heap. Those programs go on in software.
  - A 640x480x32 window fits.
  - A full-screen game in its own 640x480x16 mode has the hardware with at least 4 MiB of textures.

### Records to check on the E500 (`3d=probe`)

```
[3d] probe phase=preflight ... bpp=32 mode=1024x768 ... full=5173248 fullsize=1 qualify=800x600 ...
[3d] fullsize result=qualified error=0 width=800 height=600 scanout=1024x768 ...
[3d] probe result=qualified reason=q1_q2_q3_restore ...
```

The largest free run on hardware may be smaller than the model's: the cursor page and any live MMIO claims count. In
that case the record names `qualify=640x480` or smaller. `fullsize=0` with `reason=fullsize_heap` now means not even
320x240 fits.

Desktop records for the default:

- `[desktop] display_default record=attempt mode=1024x768x32 why=before-set error=0`
- then `[desktop] display_default shown mode=1024x768x32 until=first_input` and, on the first key or mouse input,
  `record=removed why=input error=0 sync=0` (round 3);
- or `[desktop] display_default replaced ... why=fallback struck=1` and `record=failed ... why=fallback`
  (`struck=0` removes the record instead: `why=not-struck`);
- on a later boot after a failure: `[desktop] display_default skipped mode=1024x768x32 state=failed instead=279`

## 4. Round 3 (review SHIP WITH FIXES of c4252a14d, 2026-12-08)

### 4.1 Panel-aware functional check (review F1)

`ATIModeSet` rewrites the LT/LT Pro/XL/Mobility panel interface as well as the CRTC: `LCD_CONFIG_PANEL`,
`LCD_GEN_CNTL` (`LCD_ON`, `CRT_ON`), the horizontal and vertical stretch registers and `LCD_INDEX` without
`LCD_DISPLAY_DIS` (xf86-video-mach64 6.9.7 `atimode.c` 286-334 `ATIModePreInit`, 540-664 `ATIModeCalculate`,
870-894 and 985-1042 `ATIModeSet`; register file `atiregs.h` 1012-1030, 1136-1218, 2295-2306; index/data access
`atimach64io.h` 363-373 `ATIMach64GetLCDReg`). Those values derive from the firmware's: the panel size fields,
the outputs lit and the panel configuration are kept, and stretching is on exactly when the mode is smaller than the
panel. The check after the set (`driver.c` `panel_check`) therefore compares them with the firmware's values read
before the set, and a mismatch strikes the mode (`check=panel_off|panel_disabled|panel_config|panel_size|
panel_stretch`), as a CRTC mismatch does; the display service then uses the firmware 16 bpp mode. LeaveVT's
`picture=restored` also requires the firmware's outputs and stretching back (`panel_restored`). The desktop record
gains `lcd=<firmware>/<after>` (the `LCD_ON|CRT_ON` bits: `3/3` is panel and CRT lit before and after).

Limit: a register read-back proves what the chip was told, not what the panel shows. A panel the set leaves dark with
registers that read back right is caught by the failed-default record: it ends only on a user input after the frame,
so a user who powers off a dark panel gets the firmware 16 bpp mode on the next boot.

### 4.2 Firmware DPMS (review F3)

While a native desktop is in force, `monitor_power_run` uses only the driver's DPMS (`display_monitor_power_native`,
upstream `ATISetDPMSMode` (`aticonsole.c` 97) and `ATIMach64SetDPMSMode` (`atimach64.c` 1206-1345): `LCD_ON` on a panel, the CRTC sync disables). When that
cannot serve, the monitor stays on (`[display] monitor_power ... provider=native-desktop result=-95
reason=no_firmware_dpms`); VBE 4F10h never runs on a natively programmed chip.

### 4.3 32-bit 3D games on the E500 (review F4)

Native 640x480x32, 800x600x32 and 1024x768x32 are exact matches for an XRGB8888 surface
(`ciuki_present_choose_mode`), so every 32-bit DirectDraw or full-screen game on the E500 takes the DDX native set; on
upd13r it took the firmware 16 bpp mode with conversion. A Direct3D or OpenGL game whose own full-screen mode is
1024x768x32 does not fit the Mesa layout in 8 MiB (front, back, depth and the minimum textures exceed the 5 MiB heap)
and runs in software, where a 16 bpp mode would have been accelerated. This matches the owner's decision ("as Windows
98/2000 did": the HAL refused surfaces that did not fit, S7-S9) and is a known trial item, not a defect.

### 4.4 E500 trial items

1. First boot with no saved display choice: `[mach64] desktop mode=1024x768x32 ... check=pass ... lcd=3/3` (or the
   panel's real outputs, e.g. `lcd=2/2`), the picture visible on the panel, then `display_default ... why=input` after
   the first key or mouse input.
2. DOS full screen and back: `[mach64] desktop leave ... picture=restored`, `[display] fullscreen_restore
   provider=native-desktop ... base=280 result=0`, the desktop picture back.
3. Suspend and resume: the picture back at 1024x768x32.
4. Monitor off and on (Power Management): no `biosvm` DPMS record; the panel blanks through the DDX or stays on with
   `reason=no_firmware_dpms`.
5. A 32-bit DirectDraw game (native 32 bpp mode, picture visible) and a 16 bpp game (firmware mode).
6. A 3D game at 1024x768x32 (software, F4) and at 640x480 (hardware).

## 5. Follow-ups of review 2 (fx-followups8, 2026-12-08)

Items R2-R5 of `m64true-review2.md`; host tests in `tests/host/desktop/display_modes_test.c`,
`tests/host/desktop/window_model_test.c` (`row_saver`) and `tests/host/display_test.c`.

### 5.1 What confirms the native default (R2)

Only a real hardware press confirms it: an input event whose source is native, firmware or USB (1..3) and which is a
key press (`value==1`, not a release or a repeat) or a button press. Mouse motion, key releases and the synthesized
events (the accessibility source `0xACC0`, the lease source) do not. `desktop.confirm_inputs` counts them
(`desk_dd_confirms` in `display_default.h`, called by `input()`); `display_default_settle` compares it with the count
taken when the frame showed the mode. Residual risk, unchanged: a user who powers off a dark panel after pressing a key
on a picture they cannot see still confirms it; nothing in the machine tells a dark panel from a lit one (4.1).

### 5.2 Boot identity (R3)

The record gains `boot=<n>`, the kernel's boot counter (`ciuki_recovery_status.boots`, bumped once per start, valid
only with `CIUKI_RECOVERY_VALID`; 0 when unknown). A desktop restart inside the same boot finds an `attempt` record
with its own boot number and the preferred mode still in force: it resumes (`[desktop] display_default resumed ...`),
keeps the record and waits for the next confirming input, instead of reading its own attempt as an unfinished one. A
record from another boot, one without `boot=` (older kernels: boot 0) or an unknown counter takes the old path (an
unfinished attempt is `failed`).

Round 2 (review of 9ea415ed5): the resume asks for the *native* preferred mode in force (`CIUKI_DISPLAY_MODE_NATIVE`
and `current`, which the kernel always fills), so a firmware mode of the native geometry (the 16 bpp fallback of the
same size) never counts as the attempt's mode. A resumed desktop counts a confirming press only once it has drawn a
frame (`d->presents`, `apps/desktop/input.c`): a press at the frozen screen of the crashed instance, or one queued
before the restarted desktop showed anything, leaves the attempt standing.

### 5.3 Monitor power-off retry (R4) and hand-back flag (R5)

`display_monitor_power_native` answers `-EBUSY` while a mode change or a 2D operation is in flight (it answered
`-EOPNOTSUPP` before, which the desktop took as "no DPMS" for good). On a native desktop `monitor_power_run` returns it
(`[display] monitor_power state=<n> provider=native-desktop result=-16 reason=busy`); any other desktop still falls
through to the firmware DPMS. The desktop retries after 1, 2, 4 and 8 s (`DESK_MONITOR_RETRIES`, `monitor_retry_ns`),
then reports the failure as before; any other error is final, and input resets the count. Each retry that lets the
screen saver's black frame go out repaints once.

`native_leave` no longer sets `native_leave_failed` for `-EBUSY` (a refusal with nothing done, `provider_desktop_leave`)
and a busy leave does not clear a flag a real failure set, so `after=failed restored=none` is reported only after a
real failure.

New records: `display_default resumed`, the `boot=` field, and `monitor_power ... reason=busy`.
