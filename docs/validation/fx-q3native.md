# fx-q3native: Quake III on the Savage, native ScreenInit and a present path without VRAM read-back

Directive: `docs/directives/fx-q3native.md` (in git history). Work date 2026-11-17 (local
date checked with `date --iso-8601=seconds`). Host evidence only: no QEMU,
image build or hardware run. The trial log (`build/codex/q3-img55-t23.log`,
image img55, build 47aafe067) was read in place with targeted searches.

## 1. What the log shows

### 1.1 ScreenInit -22

- At boot the desktop is attached without ScreenInit (`[accel] savage ...
  mode=280`). The VBE catalogue lists 37 modes (`detected_modes count=28
  bios_count=37`); the panel is 1024x768 (`panel=1024x768 source=vbe-panelid`).
- The Quake III lease logs `[savage-ddx] step=screen-init mode=274 error=-22
  state=4` and then `step=leave_vt ... error=0 state=5`. The display goes to
  `path=native-failed-firmware-vbe`. The restore to the desktop fails the
  same way (`mode=280 error=-22`).
- `state=4` (FAULT) excludes `timing_valid`, which returns before any state
  change. No firmware or broker quarantine record follows, and the
  firmware-VBE fallback works at once. So the -22 is a call that the broker
  refused before running it.

### 1.2 Per-frame read-back

- `[3d] runtime state=release ... scanouts=0 downloads=48
  download_pixels=14745600 uploads=44 upload_pixels=13516800`.
- Each present is `present at=periodic path=render3d-copy`.
- `[gl] draws ... frames=1` appears every 1.2 to 2.6 s. The game
  thread's longest call is `Render3D:514`, and the display worker runs
  400 to 700 ms per second.
- The GL path is `path=render3d phase=select reason=qualified`. That is
  the legacy CiukiOS encoder. There is no `[3d] mesa open` record anywhere:
  the ported Mesa savage driver was never opened.
- `wglMakeCurrent` (line 9863) runs while the lease's 2D activation is still
  going on: `[accel] savage phase=marker_write us=1585655`, `ready
  us=1797359`, `marker_clear us=813352`.
- The 3D admission for that lease (`admission source=functional_cache
  generation=48268`) arrives only after that. There is no `[3d] probe
  phase=mode_ready` record.
- Before the game, the session restored the desktop twice after DOS full
  screen (`[display] mode=280` at lines 2219 and 6947). No 3D client ran
  between those restores and the game.

## 2. Sources

- **xf86-video-savage 2.3.9**, vendored and unmodified in
  `third_party/xf86-video-savage-2.3.9/upstream/src/`:
  - `savage_vbe.c` `SavageGetBIOSModes`, lines 271–355: `SavageClearVM86Regs`
    and a 4F01h call with `ES:DI = SEG_ADDR/SEG_OFF(vbeReal)`. Then, for every
    mode of the requested depth, 4F14h/0201h runs in a loop. The loop sets
    only AX, BX, CX and DX, and reads DI (rate) and DX (next index).
  - `savage_vbe.c` `SavageSetTextMode`, lines 39–56: INT 10h `ax = 0x83`.
  - `savage_vbe.h`: `S3_QUERY_REFRESH 0x0201`.
  - `savage_driver.c` `SavageWriteMode`: in a 32 bpp BIOS mode it sets SR1B=18h
    ("Enable gamma correction") and uses `SavageLoadPalette`.
- **xorg-server 1.7.7 int10**: `xf86ExecX86int10` and `xf86Int10AllocPages`.
  The caller's real-mode page is ES:DI, and after the call the registers are
  what the BIOS left.
- **VESA BIOS Extension Core Functions 3.0**, function 01h: the output is
  AX = VBE status. Every other register is preserved.
- **Ralf Brown's Interrupt List, INT 10h AH=00h**: on EGA/VGA, bit 7 of AL
  keeps display memory. https://www.ctyme.com/intr/rb-0069.htm. This page
  timed out during this work; the bit is the IBM VGA BIOS convention that
  upstream relies on.
- **Mesa 7.11.2 savage**, vendored as `third_party/mesa-7.11.2`:
  - `savageioctl.c` `savageSwapBuffers`, lines 440–473: it flushes and emits
    `SAVAGE_CMD_SWAP`. The driver has no page flip.
  - **Linux savage DRM** `savage_state.c` `savage_dispatch_swap`: a BCI
    rectangle blit from back to front. The CiukiOS change fx-q3swap uses the
    EXA PBD/SBD form of the same blit.
  - So the reference present is a **blit inside VRAM**, never a CPU
    read-back.
- **Quake III Arena 1.32 source** (GPL), `code/renderer/tr_image.c`
  `R_SetColorMappings`: with hardware gamma in full screen, the gamma table
  is shifted left by `r_overBrightBits` (default 1) and sent with
  `GLimp_SetGamma`. `code/win32/win_gamma.c` uses hardware gamma only when
  `GetDeviceGammaRamp` succeeds.
  https://github.com/id-Software/Quake-III-Arena/blob/master/code/renderer/tr_image.c
- **Microsoft**, SetDeviceGammaRamp: a board without downloadable ramps
  returns FALSE.
  https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setdevicegammaramp
- **CiukiOS contract**, `docs/design/win32-personality-contract.md`
  (GDI32 gamma row): opengl32 registers as the gamma presenter at
  `wglMakeCurrent` of a full-screen window. Quake III then runs "hardware w/
  1 overbright bits". The Mesa route blocks the presenter
  (`gl_mesa_gamma_block`).

## 3. Root causes

### 3.1 Item 1: the exact failing check

1. `savage_ddx_screen_init` reaches `savage_ddx_valid_mode`, then `catalogue`,
   then upstream `SavageGetBIOSModes` at 32 bpp.
2. The first matching mode (10Fh, 320x200x32) runs 4F01h through
   `xf86ExecX86int10`, then `platform_firmware` and `biosvm_xddx_call`.
3. The broker substitutes its scratch, `ES:DI = BIOSVM_SCRATCH:0800h`, and
   returns `DI=0800h`. The BIOS preserves DI.
4. The next upstream call is 4F14h/0201h with the same registers.
   `xddx_bios_request` (`xddx/include/bios.h`) required `r->edi<=255` for
   0201h. DI is an output of 0201h. The call was refused with `-EINVAL`
   before it ran.
5. The first-error latch made ScreenInit return -22, in state FAULT.

The same allowlist also refused upstream `SavageSetTextMode` (AX=0083h). The
X driver uses it to restore a text desktop (saved CR31 bits 1 and 3 clear)
at LeaveVT, so that is a second instance of the same class.

The existing panel fixture (fx-q3lease) checked the allowlist on the
caller's registers, but its mock left DI unchanged. It never met the DI that
the real broker returns.

### 3.2 Item 2: why render3d downloads and uploads

**(a) The Mesa driver was never opened, because of a stale revalidation
request.**

- `savage3d_owner_prepare` keeps one `revalidation_pending` flag, and the
  generation it belongs to in `pending_fb`.
- The desktop restored after the DOS session reported its 2D activation, so
  the flag was set for that desktop generation. No 3D client consumed it.
- When Quake III's `wglMakeCurrent` sent DRM_OPEN for the lease generation
  (48268), that lease's 2D activation was still running. The stale flag
  blocked the `mode_ready` wait, which is the branch written for exactly this
  case: "The full-screen lease can reach GL before the new mode's 2D marker
  worker". The generation mismatch also blocked the revalidation branch.
- Prepare returned -ENODEV ("qualification still finishing").
  `w32_render3d_call` queued the open anyway. `render3d_native_init` built a
  software service, and `drm_dispatch` answered -EACCES (`!s->backend`).
- opengl32 `gl_mesa_bind` makes provider selection permanent per HGLRC
  (`mesa_selected=1`), so the context stayed on the legacy encoder for the
  whole session.
- The game was therefore also registered as the gamma presenter
  (`gl_prepare_present`). Quake III enabled hardware gamma with one
  overbright bit.

**(b) In that legacy path the direct scanout is refused for gamma.**

- `display_present_render3d` takes the direct `render3d_scanout` (a BCI copy
  of the tiled colour to the scanout) only when the lease's gamma is the
  identity.
- Quake III's ramp (`<<1`) is not, so every frame is read back from VRAM:
  `render3d_readback`, then `sync_owned` and `download`. The CPU then copies
  it with the ramp. That gives `downloads` ≈ frames, `reads=0`, and the
  path `render3d-copy`.
- Two draw states per frame (`[gl] refused state ... blend=302/303`,
  `depth=203`) are outside the legacy encoder's coverage. Each one moves the
  colour attachment to the CPU and back, which gives the matching `uploads`.

## 4. Decisions and changes (CiukiOS glue only; no upstream source line changed)

1. **Broker allowlist (`xddx/include/bios.h`).**
   - 4F14h/0101h and 0201h bound only CX (the mode). DI is their output.
   - 0001h (set refresh) keeps the DI≤255 input bound.
   - AX=0083h is accepted next to AX=0003h, as an INT 10h set-mode with
     memory kept.
2. **Port int10 glue (`s3savage/ddx.c` `xf86ExecX86int10`).**
   - After the 4F01h data call, restore the caller's ES:DI. That is what
     xorg-server's int10 leaves, since the BIOS changes only AX.
   - Upstream sees the registers it would see under X.
   - Recorded in `third_party/xf86-video-savage-2.3.9/PATCHES.md` item 5.
3. **Owner admission (`s3savage/savage3d_owner.c`).**
   - A revalidation request counts only for its own generation.
   - A client OPEN/DRM_OPEN for a newer generation takes the bounded
     `mode_ready` wait (2 s, `SAVAGE3D_MODE_READY_US`) and nominates the
     cached rebind.
   - A client whose own request meets a busy display pin waits for the pin
     in the same bound (`revalidation_pin`, record
     `[3d] probe phase=revalidate_wait`).
   - A client wait that expires answers -ETIMEDOUT, which is transient,
     instead of -ENODEV. The display worker's attach keeps its immediate
     answers.
   - Model: a Windows ICD context creation completes after the driver's
     mode set rather than failing.
4. **WGL Mesa bridge (`opengl32/mesa.c`).**
   - Transient DRM_OPEN refusals (EBUSY, ETIMEDOUT, EAGAIN) are retried
     every 10 ms, within 5 s, before the permanent provider choice is made.
   - A definitive refusal (EACCES, EOPNOTSUPP and the rest) is final at
     once, as before.
   - Each bind logs `[gl] mesa phase=open result=opened|refused error=N
     attempts=N waited_ms=N`.
5. **Present method record (`core/display_present.c`).** One record per lease:
   `[3d] present method=blit|copy reason=... pid= token= generation= error=`.
   - `blit reason=drm-swap`: Mesa DRM present. On Savage that is
     `savage3d_mesa_present`, the private swap then the BCI copy to the
     scanout.
   - `blit reason=render3d-scanout`: the direct render3d scanout.
   - `copy reason=gamma|scanout-refused|scale|size|no-scanout`: the frame is
     read back and copied by the CPU.
   - No flip is reported: neither upstream Mesa savage nor CiukiOS flips
     the display start.

### Not changed, with the reason

- **The legacy render3d path with a non-identity device ramp still reads
  back.** CiukiOS has no hardware LUT service for a live lease.
  - Upstream X gets hardware gamma by enabling SR1B bit 3 in 32 bpp and
    loading the ramp through `SavageLoadPalette`.
  - Wiring that through the published lease means DAC access while the 2D
    owner holds the MMIO, and the firmware-VBE fallback has no DDX at all.
  - Quake III no longer takes this path on the Savage: the Mesa route opens
    and blocks the gamma presenter.
  - The record names the case `copy reason=gamma`.
- **The two refused draw states** belong to the legacy encoder's coverage,
  not to presentation. With Mesa selected they do not occur: Mesa savage
  rasterizes them, falling back to swrast spans if needed.
- **The VESA DDX** (`drivers/video/vesa/ddx.c`, DOS full screen) is not
  touched. Its xorg `vbe.c` callers set every register before each call, and
  the allowlist change only widens two S3-private subfunctions and AX=0083h.

## 5. Host evidence

Each new test fails on the old code:

| Test | What it checks | Old code |
| --- | --- | --- |
| `tests/host/savage_platform_test.c` | The mock now follows the real broker's register contract: allowlist refusal is -EINVAL before execution, a data call returns DI=0800h, ES returns 0. Covers the img55 panel catalogue (28 linear modes plus 107h/11Ah/11Bh answering 014Fh) for 640x480 and 1024x768 at 16/32 bpp, and a text-desktop LeaveVT through AX=0083h. | `savage_display_begin` fails (step=screen-init -22). |
| `tests/host/xddx_services_test.c` | 0201h/0101h with DI=0800h accepted; 0001h with DI>255 refused; 0083h accepted, 0084h refused. | Aborts at the 0201h assertion. |
| `tests/host/xddx_broker_test.c` | The real broker section: 4F01h then 0201h on the returned registers runs, and AX=0083h runs. | Aborts at the 0201h assertion. |
| `tests/host/savage3d_owner_test.c` variant 72 | Stale desktop revalidation, then a new lease generation with the 2D activation holding the pin (3 x 1 ms): prepare waits, nominates and admits. The lease's own busy pin is waited for; a pin never freed gives -ETIMEDOUT after 2 s. | Prepare returns -ENODEV (line 1047 assertion). |
| `tests/host/mesa_wgl_test.c` | DRM_OPEN busy 3 times: Mesa is bound after 3 pauses with one `phase=open` record. Never freed: bounded at 500 attempts, legacy provider kept. EACCES: no retry. | `mesa_private` NULL after the busy case. |
| `tests/host/display_present_test.c` | `method=blit reason=render3d-scanout` once per lease; a new lease with a non-identity ramp gives `method=copy reason=gamma error=-95`. | No record exists. |
