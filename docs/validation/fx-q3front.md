# fx-q3front: Quake III on the Savage, black native 32 bpp mode, stuck lease return, Ctrl+Alt+Delete under a full-screen lease

Directive: `docs/directives/fx-q3front.md` (in git history), plus the lead's amendment of
2026-11-17 (game exit stuck, Ctrl+Alt+Delete without effect). Work date
2026-11-17 (local date checked with `date`). This is host evidence only:
no QEMU run, image build or hardware run. The trial logs
(`build/codex/q3-upd5-t23.log` and `build/codex/q3-stuck-boot1.log`, build
7f0764fa9) were read in place with targeted searches.

## 1. What the logs show

- **The image is in the framebuffer.**
  - The lease runs through the native driver (`mode_path mode=274
    path=native-driver result=0`) and Mesa opens with `front=0012d000`.
  - Every `[3d] mesa frame=N` record samples the centre pixel three times:
    in the private front buffer, in the back buffer and at the CPU mapping
    of the scanout. All three hold the same non-black value
    (`ffae6946`, `ffb7a299`, `dca10000`).
  - So the GPU copy front -> scanout lands at VRAM offset 0, and VRAM offset
    0 holds the game frame.
- **The panel is still black.**
  - This was the first 32 bpp native ScreenInit that succeeded on the trial
    machine. Before fx-q3native, ScreenInit failed with -22 and the firmware
    VBE path set the mode.
- **At game exit** (`q3-stuck-boot1.log`):
  1. `[3d] mesa close ... error=0`
  2. `[savage-ddx] step=leave_vt mode=274 error=-22 state=4`
  3. `[biosvm] family_quarantine family=video reason=ddx_restore_failed`
  4. `step=end-release error=-5`
  5. `mode_path mode=280 path=native-return result=-5`
  6. Then an endless `[savage-ddx] step=end-claim mode=274 error=-16` /
     `[display] recovery step=provider-stop result=-16` loop, with the game
     refused (`display request=refused ... lease=2 holder=19`).
- **No `[security] secure attention` record** appears after the boot logon.
- **Display worker cost** (`[3d] driver`, `[3d] queue`, `[3d] tasks`):
  - The worker (`k:display-#83`) uses 450 to 730 ms of kernel time per second.
  - Per second: `control_us` about 650 ms, of which `submit_us` about 640 ms
    and `fifo_wait_us` about 440 ms. `fence_poll_us` is about 100 ms and
    `present_us` about 100 ms (15 frames).
  - The queue shows `stalls` about 3500/s with `fifo_avg=16`, `fifo_max=59`
    and `transport=pio`.

## 2. Sources

- **xf86-video-savage 2.3.9**, vendored unmodified in
  `third_party/xf86-video-savage-2.3.9/upstream/src/`
  (https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage, tag
  `xf86-video-savage-2.3.9`):
  - `savage_driver.c` SavageWriteMode, BIOS branch:
    - `SavageSetVESAMode`, then `vgaHWRestore(pScrn, vgaSavePtr, VGA_SR_CMAP)`.
    - Then SR1B = 18h in 32 bpp ("Enable gamma correction, set CLUT to
      8 bit"). The colour lookup table is now in the pixel path.
  - `savage_driver.c` SavageScreenInit:
    - `xf86HandleColormaps(pScreen, 256, rgbBits, SavageLoadPalette, NULL,
      CMAP_RELOAD_ON_MODE_SWITCH | CMAP_PALETTED_TRUECOLOR)`.
    - The X server then loads the TrueColor ramp after ScreenInit, after every
      SwitchMode and at EnterVT.
  - `savage_driver.c` SavageGEReset:
    - Called from SavageWriteMode at LeaveVT when CR66 bit 0 is set.
    - Up to nine rounds of `usleep(10000)`.
    - Success test for Savage4-class parts: `(ALT_STATUS_WORD0 & 0x0081ffff)
      == 0x00800000`.
  - `savage_driver.c` SavageDoAdjustFrame: display start =
    `pScrn->fbOffset` (0 for one head), with `bTiled` false.
  - `savage_driver.c` PreInit: `bDisableTile = TRUE` on SuperSavage
    (openSUSE bug 805380).
  - `savage_accel.c:1322`: `frontOffset = pScrn->fbOffset /* 0 */`. Back and
    depth are placed below the texture heap.
  - `savage_driver.c`: the COB (command overflow buffer) and `bciThresholdHi`
    are enabled on Savage4-class parts unless DisableCOB.
- **xorg-server 1.7.7**:
  - `hw/xfree86/vgahw/vgaHW.c` vgaHWGetHWRec: "Set all colours to black"
    (vendored `third_party/xorg-server-headers/src/vgaHW.c` around line 1688).
  - `hw/xfree86/common/xf86cmap.c`: CMapRefreshColors and CMapEnterVT. In a
    TrueColor visual with unit gamma, entry i = i. The CiukiOS shared server
    already does this for the other DDX ports (`xddx/server.c` load_palette).
  - https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2
- **CiukiOS kernel** `core/sync.c` udelay: refuses more than 1000 us, or
  50 us with interrupts disabled, with -EINVAL and does not wait.
- **Windows secure attention sequence:** Winlogon receives Ctrl+Alt+Delete
  and switches to its own desktop.
  https://learn.microsoft.com/en-us/windows/win32/secauthn/winlogon-and-gina.
  On Windows 9x the same keys open Close Program over any full-screen
  program.

## 3. Root causes

### 3.1 Black screen: the TrueColor colormap was never loaded

- The Savage platform glue (`s3savage/platform.c` `platform_palette`) loaded
  the DAC only at 8 bpp.
- In a 32 bpp native mode, upstream SavageWriteMode does two things:
  - it restores the DAC from `ModeReg`, which is all zero (the CiukiOS
    `xddx_vga_mode` record, like vgaHWGetHWRec's "all black");
  - it enables the CLUT in the pixel path (SR1B = 18h).
- Without X's colormap reload, every pixel maps through an all-black table.
  The panel is black while the framebuffer holds the frame.
- **This is not the Mesa buffer layout.** The `screen=` samples equal the
  front buffer.
- **Class:** every 32 bpp native Savage mode (ScreenInit, SwitchMode, EnterVT
  after resume). 16 bpp keeps SR1B = 10h, so the CLUT is bypassed.
- The other DDX ports go through `xddx/server.c` `load_palette`, which
  already loads the ramp.

### 3.2 Exit stuck: an upstream 10 ms usleep met the 1 ms udelay bound

1. During the game the engine is enabled (CR66 bit 0).
2. LeaveVT runs SavageGEReset, which calls `usleep(10000)`.
3. The port maps that to `platform_delay`, then `udelay(10000)`, which
   returns -EINVAL.
4. The first-error latch made LeaveVT fail with -22.
5. `savage_display_end` quarantined the BIOS video family and the resources.
   `display.c`'s firmware fallback then failed too, because
   `biosvm_video_prepare` was refused under the quarantine.
6. `present_provider` stayed set.
7. Every later end re-claimed quarantined handles and got `-EBUSY`
   (`end-claim -16`). Recovery stopped at `provider-stop` each time.

The host fixture's udelay accepted any length, so this never failed on the
host.

**Same class in another driver:** the S3 ViRGE port (`s3virge/driver.c`
`sv_delay`) ignored the -EINVAL. So upstream's `usleep(10000)` in
`s3v_accel.c` and `s3v_driver.c` did not wait at all. The Savage engine owner
(`owner.c` `hw_delay`) already splits its waits.

### 3.3 Ctrl+Alt+Delete under a full-screen lease

Two defects, read from the code:

- **Nothing revoked a lease on the secure attention.**
  - `grants_console_conceal` sets the trusted console and waits for
    `user_draining()`, which includes `display_present_active()`.
  - `display_present_poll` does revoke once the desktop is no longer the
    display owner.
  - But the revoke goes through `display_set_for_present` and
    `display_recover_for_present`, which require `grants_display_owner()`.
    Under the trusted console that is false by design.
  - So every attempt returned -EPERM and `restore_pending` stayed set.
  - The trusted console waited for ever, and LOGON's security options never
    appeared.
- **A failed provider return made the lease permanent** (3.2), which keeps
  `display_present_active()` true as well.

The missing `[security] secure attention source=keyboard` record means either
of two things: PID 1 never reached `secure_console_poll` (the record is
written after `security_console_attention` returns), or the keys never
reached the i8042 filter. The log cannot tell which. The new worker-side
record (below) separates the two on the next run.

### 3.4 16 fps and the ~700 ms/s display task

- The display worker executes the game's Mesa DRM commands.
- About 640 ms/s is PIO submission, and about 440 ms/s of that is waiting for
  BCI queue space: about 3500 stalls/s at about 105 us each.
- With the COB disabled (`platform.c` `disable_cob` for Savage4-class parts),
  the on-chip BCI queue holds 32 entries. Each Q3 frame is about 23k words
  (36,051,954 words / 1558 frames).
- The per-frame present costs about 6.7 ms (100 ms/s): a sync to idle, the
  sampled guards, and one 640x480 BCI copy front -> scanout.
- The copy is the only frame copy. It is a GPU blit, not a CPU copy.

## 4. Decisions and changes (glue only; no upstream line changed)

1. **`s3savage/platform.c` `platform_palette`.**
   - At 32 bpp it loads the unit TrueColor ramp through upstream
     `SavageLoadPalette` (`savage_ddx_palette`), after ScreenInit and
     SwitchMode as before.
   - It now also runs after EnterVT (power resume), as CMapEnterVT does.
   - Record: `[savage-ddx] step=colormap mode=M bpp=B kind=... error=E`.
2. **`s3savage/platform.c` `platform_delay`.**
   - Waits the whole upstream interval in udelay steps of at most 1000 us,
     or 50 us if udelay refuses because interrupts are off.
   - Checks the transaction deadline between steps, as `owner.c` `hw_delay`
     does.
3. **`s3savage/platform.c` `savage_display_end`.**
   - If LeaveVT still fails, the video BIOS restores the saved desktop mode
     on the same pinned broker lease and deadline (4500 ms):
     - VBE 4F02h, mode | C000h (linear framebuffer, memory kept);
     - if the BIOS left SR1B bits 3+4 set, the unit ramp is written through
       3C8h/3C9h.
   - Record: `step=firmware-restore mode=280 ax=004f sr1b=.. error=0`.
     The DDX context is dropped and the end succeeds.
   - If the firmware fails too, the resources are quarantined as before.
     The provider then lets go of the head: handles are forgotten, aliases
     revoked, and `step=abandon` is recorded. Later ends answer `-ENODEV`.
4. **`core/display.c` recovery.**
   - `provider-stop` treats `-ENODEV` as "the provider owns no register" and
     continues to the firmware desktop, qualified reset and safe-mode steps.
   - Any other error still stops, as before.
5. **`core/display.c` `display_return_for_present`** (new, kernel-only).
   - The present-lease revoke runs the same desktop mode set or recovery.
   - It is admitted while the console is trusted, for the revoking kernel
     task only. The desktop process identity is still required.
   - `core/display_present.c` revoke uses it.
6. **`proc/secure_console.c` and `core/display_present.c`.**
   - The physical secure attention also counts a request for the display
     worker (`display_present_attention`, IRQ-safe counter).
   - At its next poll (10 ms during a lease) the worker records
     `[display] present_lease=attention holder=P active=A restore_pending=R`.
     It then revokes an active full-screen lease, independently of PID 1.
7. **`s3virge/driver.c` `sv_delay`.** Same chunked wait as item 2.

### Not changed, with the reason

- **Mesa front = scanout** (the directive's hypothesis).
  - The log disproves it as the black-screen cause.
  - The upstream layout on SuperSavage is a linear front at offset 0
    (DisableTile). The ported Linux DRM describes every colour buffer with
    `SAVAGE_BD_TILE_DEST` and per-job tiled-surface registers. The private
    front also carries guard pages and the heap zero-fill at open.
  - Moving the front onto the scanout changes those three contracts. It saves
    at most the ~100 ms/s present cost, not the ~640 ms/s submission cost.
  - Left for a separate directive.
- **COB / BCI queue depth.**
  - The ~440 ms/s FIFO wait is the 32-entry queue without the upstream COB.
  - Enabling the COB changes the qualified PIO transport contract
    (fx-q3async), so it is left for a separate directive. The records to
    measure it are listed in the report.

## 5. Tests (host)

| Test | What it checks |
| --- | --- |
| `tests/host/savage_platform_test.c` `q3front_cases` (run by `test_savage_ddx.py`) | (1) A 32 bpp lease leaves SR1B 18h and the unit ramp in the DAC. It fails on the old glue ("CLUT entry 1 channel 0 = 0"). (2) LeaveVT after the engine ran (CR66 bit 0, status 07e00000) waits the 10 ms GE-reset steps and restores. With the old delay service it reproduces the hardware record `step=leave_vt mode=274 error=-22 state=4`. (3) A LeaveVT device fault falls back to BIOS 4F02h with 0xC118 and releases everything. (4) Firmware failure as well gives `step=abandon`, then `-ENODEV`, and the next lease starts clean. |
| The fixture's `udelay` | Now the kernel bound (-EINVAL above 1000 us). |
| The register model | Now tracks the DAC (3C8h/3C9h). |
| `tests/host/display_present_modes_test.c` | Real `display.c` and `display_present.c`. (1) Ctrl+Alt+Delete under the trusted console revokes a native lease and restores 118h. It fails on the old `display.c`, where the lease stays active. (2) A provider `-ENODEV` recovers to the firmware desktop. |
| `tests/host/display_present_test.c` | The attention count revokes exactly once at the next poll. |

Suite results are in `build/codex/fx-q3front-report.md`.
