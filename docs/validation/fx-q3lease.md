# fx-q3lease: CDS carrier admission

Research and implementation started 2026-11-13 (local date checked with
`date --iso-8601=seconds`). Host evidence only; hardware validation belongs
to the lead.

## Sources and decision

- [Microsoft ChangeDisplaySettingsA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa):
  CDS_FULLSCREEN requests a temporary mode; CDS_TEST validates without
  changing it; a null mode with zero flags restores the default. Use modes
  reported by EnumDisplaySettings. Colour bits describe the display, not Z.
- [Microsoft Extended Window Styles](https://learn.microsoft.com/en-us/windows/win32/winmsg/extended-window-styles):
  WS_EX_TOOLWINDOW excludes a window from the taskbar. It does not require
  adding a caption to a captionless popup.
- [id Software, win_glimp.c](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_glimp.c):
  GLW_SetMode tries CDS_FULLSCREEN before creating its fullscreen drawable,
  then tries enumerated alternatives and restores on failure.
- [S3 Savage4 Registers, RE046-B, April 1999](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf),
  section 10, printed pp. 203–204: MM485D8 bit 31 selects 16/24-bit Z
  independently of MM485DC's destination pixel format (DPF).
  Preserve RGB565 colour with a separately qualified D24S8 attachment.
- [Mesa Savage driver, savage_xmesa.c](https://chromium.googlesource.com/chromium/deps/mesa/+/3a0db227ffe90888ad760c61a63226988c974e00/src/mesa/drivers/dri/savage/savage_xmesa.c):
  colour (`cpp`) and depth (`zpp`) are distinct storage properties. Its GLX
  screen defaults choose D16 for 16-bit colour; that default is not a hardware
  prohibition on independently specified colour and Z formats.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc24_3.htm`,
  “Configuring Display Resolution and Colors”: supported drivers can change
  resolution and colour depth dynamically. The media remains private.

Repository comparison: `u32_style()` in `sdk/win32/user32/desktop.c` emits
`DESK_V3_POPUP | DESK_V3_NOTASK | DESK_V3_FRAME_EXACT` for the captionless
WS_POPUP/WS_EX_TOOLWINDOW window created by ChangeDisplaySettings. The
desktop's `lease_request()` previously admitted only the older
`DESK_V3_TOOL` representation for action 2. That local style check returns
EINVAL before `d->v3_lease()` calls the driver. In the supplied private
hardware evidence focus equals requester, all busy gates are clear and
there is no holder. Both 16 bpp and action 2 pass protocol validation.
The hardware log was read in place; no private log is included here.

Decision: admit both encodings of an unowned tool carrier. Keep the owner,
focus, busy, PID, tuple and one-handoff checks. Preserve the advertised mode
list, renderer qualification and independent colour/depth selection.

The new mixed-format packet test also exposed a separate renderer refusal:
`savage3d.c:validate()` explicitly requires D16 whenever the target is
RGB565. This is unrelated to the CDS EINVAL but prevents the advertised
RGB565/D24S8 pair from using hardware (AUTO can silently use scalar drawing).
The S3 registers cited above select destination colour and Z depth
independently; the existing `draw_state()` already programs both fields
independently. Remove that D16-only condition while retaining the independent
RGB565 and D24S8 qualification checks, resource typing and extent checks.
Prove the pair with a hardware-required context, including clear, draw and
canonical 32-bit colour readback (GPU RGB565 storage remains packed).

## Verification and hardware follow-up

Host results (all tests sequential under `nice -n 19`):

- `python3 -B -m unittest tests.host.desktop.test_v3.DesktopV3Tests.test_production_presenter_adapter`:
  the new replay fails with EINVAL on the original carrier check and passes
  with the fix, including first frame/restoration and invalid style/owner/focus.
- `python3 -B tests/host/test_render3d.py`: 33/34 pass before the pairing
  fix; the new mixed-format case exposes the D16-only restriction. A corrected
  hardware-required fixture independently fails on the original pairing rule.
- Final renderer rerun: `python3 -B tests/host/test_render3d.py` with
  `RenderTests.test_q3_savage RenderTests.test_backend RenderTests.test_optional_formats
  RenderTests.test_scanout RenderTests.test_owner RenderTests.test_service
  RenderTests.test_target_objects`: all seven pass. Includes GPU RGB565/D24S8
  clear/draw/readback/stencil, both qualification refusals before writes,
  production CDS/owner transactions, and 15 i686 objects / 127 unique external
  definitions with stack and no-FP/SIMD checks. The full 34 tests were not
  repeated after this focused fix.
- `python3 -B -m unittest tests.host.win32.user32.test_user32`: four tests
  pass, including USER, WGL, PE layout and PE census. All 21 enumerated modes
  pass test/entry/restoration. The icon parser's functional checks pass,
  then LeakSanitizer fails because sandbox thread inspection is unavailable.
  Its leak detection was left enabled, as the repository runner specifies.
- `python3 -B tests/host/test_presenter_display.py`: all nine pass.
- `git diff --check`: passes. No ABI/public SDK header or vendored code changed.

Exact command prefixes, durations, logs and the remaining LeakSanitizer
retry are recorded in `build/codex/fx-q3lease-report.md`.

The lead must verify CDS-ready at
640x480x16, a successful lease grant and first rendered frame, menu entry,
GPU RGB565/D24S8 drawing, Alt-Tab/restoration and exit on the Savage hardware.
Host tests cannot prove
physical mode programming or Quake III reaching its menu.

## 2026-11-16 round: app modes and DOS returns on the upstream Savage DDX

Directive: `docs/directives/fx-q3lease.md` (in git history) (items 1-5 and Amendment 1, item 6).
Hardware evidence: owner trial, 2026-11-16, S3 SuperSavage/IX `5333:8c2e`,
1024x768 TFT panel without EDID, desktop mode 280 (118h), BIOS mode list of
37 ids (28 admitted by the loader). The private log excerpts are not
reproduced here.

### Sources

- xf86-video-savage 2.3.9, `src/savage_vbe.c` (vendored unmodified in
  `third_party/xf86-video-savage-2.3.9/upstream/`): `SavageGetBIOSModes`
  calls `xf86ExecX86int10` for 4F01h on every listed mode below 200h and for
  the 4F14h/0201h refresh query, and decides on the returned mode-info fields
  without reading the VBE status. `SavageGetDevice` (4F14h/0103h) and the
  refresh and device sets of `SavageSetVESAMode` (4F14h/0001h, 0003h) also
  ignore the status. `SavageSetVESAMode` only logs a failed `VBESetVBEMode`.
  Release: https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2
- xorg-server 1.7.7 `hw/xfree86/vbe/vbe.c` (vendored as
  `third_party/xorg-server-headers/src/vbe.c`): `VBESetVBEMode` returns
  `R16(ax) == 0x4f`; `xf86ExecX86int10` itself executes the interrupt and does
  not interpret the status.
  Release: https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2
- VESA BIOS Extension (VBE) Core Functions Standard 2.0/3.0, function return
  status: AL=4Fh function supported, AH=00h successful, AH=01h failed (so
  014Fh is a refusal by the BIOS, not a transport fault).
- The fx-xddx VT model (`docs/design/xddx.md`): the DDX leaves the CRTC
  (LeaveVT restores the state it saved) before the firmware or a guest owns
  it, and restores the desktop on its return, as the X server does across a
  VT switch.

### Item 1: cause of -EIO for app modes

`src/kernel/drivers/video/s3savage/ddx.c`, the glue's `xf86ExecX86int10`,
turned any VBE status other than 004Fh into a latched -EIO for **every**
firmware call. Upstream never does that. On the panel BIOS, ScreenInit's
`savage_ddx_valid_mode` runs `SavageGetBIOSModes` over the whole 4F00h list.
The first listed mode the BIOS refuses (status 014Fh) faulted the DDX before
any mode set. The trial log matches:

- the cursor mapping (`mtrr wc base=e8ebf000 size=4096`) happens after the
  4F00h query and the layout;
- no mapping of the new scanout size follows, so the failure is before
  `platform_alias`;
- the 3 MiB remap is the rollback recommit of the desktop;
- the game thread blocked only about 28 ms in that second, so no 4F02h mode
  set ran;
- each attempt left the DDX in `SAVAGE_DDX_FAULT` and added one strike, so
  exactly three failures disabled the provider and the fourth request went
  `path=firmware-vbe`.

The panel set-refresh call (4F14h/0001h) can answer 014Fh on a fixed-timing
panel and was a second occurrence of the same class. The model fixture
answered 004Fh to everything, so the defect was invisible on the host.

Fix (whole class): the bridge latches only transport errors, the ones the
service returns. The VBE status goes back to the caller as in xorg-server.
`VBESetVBEMode` keeps its own 4F02h check. Upstream returns FALSE there and
`SavageSetVESAMode` only logs it; the port latches it, so a mode the BIOS
refused is never published as set. This deviation is recorded in
`third_party/xf86-video-savage-2.3.9/PATCHES.md` item 5. The 4F01h scratch
buffer is zeroed before each call, so a refused mode yields no match.
Upstream would keep the previous mode's data.

Regression: `tests/host/savage_platform_test.c` `panel_lease` models the
trial machine: BAR0 MMIO, BAR1 LFB, no BAR2, 15532032 bytes of VRAM, the
28-mode panel catalogue plus three ids answered 014Fh, and a fixed-refresh
014Fh. It leases 112h/111h/115h/114h/118h/117h from a 118h desktop. On the
old bridge it aborts with `panel lease 0x112 begin=-5`; with the fix all six
publish the listed geometry and pitch, restore, and leave zero strikes.

### Item 2: step records

`platform.c` logs one `[savage-ddx] step=<name> mode=<id> error=<e> state=<ddx state>`
record for each failing step:

- `savage_display_begin`: claim, tuple, vbe-info, layout, cursor-space,
  cursor-claim, cursor-map, cob-claim, open, screen-init, palette, sync,
  alias.
- `set_timing`/`set_mode`: set-borrowed, set-tuple, set-timing, switch-mode,
  set-palette, set-sync, set-alias.
- `publish`: publish-lfb, publish-release.
- `end`: end-layout, end-claim, end-release.

The VT transitions are always recorded, including success: `leave_vt` at end
(`savage_ddx_close` is the upstream LeaveVT), and `leave_vt`/`enter_vt` on
suspend/resume. Test: a firmware failure records `step=vbe-info mode=273
error=-5`, and every panel lease records `step=leave_vt ... error=0`.

### Item 3: firmware lease and `framebuffer_absent`

The trial-log line `savage quarantined reason=framebuffer_absent` came from
the owner's generic `decline()` wording. The engine was not quarantined: fbdev
deferred the attempt (`attempt deferred stage=begin reason=mode_change`,
fx-accelrace) because the next mode transaction (the lease revoke) was
already in flight. The summary nevertheless flipped to `accelerated=0`.

Decision: for this reason, `decline()` records `[accel] savage deferred
reason=framebuffer_absent quarantined=0` and changes neither the session
summary nor the quarantine. `fbdev_change_end` schedules the next attempt
against the leased framebuffer as before. Test: `tests/host/savage2d_test.c`,
the last case.

Observation for the lead: in the trial log the firmware lease was revoked
about 300 ms after the grant, when focus returned to the game's main window,
with no `cds-restore` record and no `[3d] probe phase=mode_ready` request.
The game left full screen before asking for a 3D context in the lease, so the
deferral was not what put it in a window. With item 1 fixed, the request takes
the native lease path.

### Item 4: strikes and immediate fallback

- Strikes count only a real DDX fault (`SAVAGE_DDX_FAULT`), now also in
  `set_timing`, and a failed recovery (`complete(false)`). A clean refusal
  never disables the provider.
- `display_set_impl`: when the provider fails after `begin` and its `end`
  released the head cleanly, the video BIOS sets the same request at once
  (`path=native-failed-firmware-vbe`), as for a head refused before scanout.
  The desktop is recommitted only if the BIOS cannot run, as before.
  Test: `tests/host/display_test.c`, "fx-q3lease present".

### Item 6 (Amendment 1): DOS full-screen return on a DDX-owned desktop

Evidence: Duke Nukem 3D used VESA 101h then 103h through the firmware, went
back to text mode 3, and was returned by the hotkey. The last durable record
is `fullscreen_step=desktop-restore`; the next durable record of a good
return is the `bios-call` checkpoint of the VESA driver's 4F02h 118h. The
freeze is therefore between those two checkpoints, in one of:

- the LFB tail release;
- the firmware broker lock in `biosvm_video_fullscreen_end`;
- the VESA driver's steps before its first BIOS call;
- that checkpoint's own sync.

The available records cannot narrow it further. In this session the Savage
provider was disabled by the three strikes of item 1, which is why DOS VBE ran
through the firmware.

Decisions:

1. **No unbounded wait.** `biosvm_video_fullscreen_end` and
   `biosvm_video_switch_timing` (the restore fallback) take the broker with
   `kmutex_lock_until`. The bound is `DDX_BUDGET_MS + 2000` ms, longer than
   any legitimate holder (one bounded DDX transaction). On timeout they log
   `[biosvm] step=fullscreen_end|switch state=broker-timeout ... holder=<task>`
   and refuse. `display_fullscreen_end` then records `fullscreen_restore ...
   primary_result=` and returns a result.
2. **Name the owner that restores.** A durable checkpoint
   `fullscreen_step=native-restore|firmware-restore` sits between the local
   releases and the restoring owner. A failed tail release logs
   `fullscreen_restore step=tail-release`.
3. **LeaveVT before firmware.** On a DDX-owned desktop a VBE guest runs
   through the DDX provider. A switch to a standard VGA mode ends the provider
   (LeaveVT restores the desktop registers) before the firmware sets the
   mode. Text guests never begin a DDX head. The return restores through the
   firmware only when the DDX no longer owns the head. Host test
   `fx-q3lease DOS return`: the trial sequence (101h, 103h, text, return)
   three times, a text-only guest three times, and a broker timeout. It checks
   that the provider end precedes every firmware mode set and that each
   return names its restore owner.

### Driver-lifetime storage (kernel boot-map headroom)

The provider's DDX context and the two retained VGA snapshots (a
`cvga_state` with the font planes in `platform.c` and `engine_ddx.c`) were
static .bss: 567016 B inside the 16 MiB boot map. The integration head was
12 KiB short of the build guard.

The X server allocates the same records at run time:

- `SavageGetRec`: `xnfcalloc` of `driverPrivate` (savage_driver.c);
- `vgaHWGetHWRec`: `xnfcalloc` (xorg-server 1.7.7 vgaHW.c);
- `vgaHWSaveFonts`: `xalloc` of the font and text buffers.

`s3savage/permanent.h` takes them once from a permanent NORMAL-zone page run
claimed `MM_KERNEL`, as fx-lowmem's `dosvm_init` does. The engine allocates
at its first start. The provider allocates at driver start (`savage2d_init`)
and again in `prepare`; a failure is a clean refusal, and the video BIOS
serves the request. The two snapshots stay separate, because a native lease
keeps the provider's saved desktop while the engine re-attaches. Measured on
canonical i686 objects, .bss went from 300652 to 760 B (platform.o) and from
267128 to 4 B (engine_ddx.o). `test_savage_ddx.py` guards both below 64 KiB.

### Residual risk

- The exact freeze point of the DOS return is not proven. The new
  `firmware-restore` and broker-timeout records will name it on the next
  occurrence.
- After a broker timeout, the restore fallback needs the same broker. It
  then fails with a logged result instead of hanging, and the desktop stays
  in the DOS mode until a later restore succeeds.
- The panel catalogue model reproduces the class of BIOS answers, not the
  real BIOS's per-mode answers. The first native lease on hardware must be
  checked with the records listed in the report.
