# fx-wormsflick — Worms Armageddon intro flicker (trial upd12t)

Directive `docs/directives/fx-wormsflick.md` (2026-11-24 20:10). Worktree `wt/wormsflick` from
integration 1f26524ed. Written 2026-11-24 20:45 CET. Host evidence only: no image, no QEMU.

Evidence read in place (private, never copied):
`legacy/local/physical/upd12t/boot-000081-worms.log` (boot 81, wa.exe pid 46 from line 10790) and the
owner's Worms Armageddon 3.0 binaries in `legacy/local/backup-t23-20261121/` (`DirectX2D.dll`,
`DXMfc.dll`, `wa.exe`), read with `objdump` only. Disassembly listings stayed in the session scratchpad.

## 1. What the trial shows

| line | record | meaning |
| --- | --- | --- |
| 11187-11188 | `[accel] savage quarantined reason=unsupported_mode`, `mode_path mode=257 path=native-driver` | 640x480x8 set by the native Savage driver; no accelerator at 8 bpp |
| 11190 | `present_lease=grant pid=46 ... mode=257 format=4` | INDEX8 lease on the 8-bpp mode |
| 11201, 11203 | `present_lease=palette ... path=native-dac`, `first-frame ... path=direct` | DAC through the Savage registers; frames copied into the visible page (no page flip: no engine at 8 bpp, no VBE display start on a native mode) |
| 11335-11491 | `[ddraw] lease-frames ... backs=2 flips=120-121 frames=120-121 palette_sets=66-142 dac_loads=33-73 front_blts=0-10 lost=0` | 60 flips/s on a **3-buffer** chain; about two palette sets per DAC load |
| 11492 | `present at=periodic path=direct us=2230 ... dst=640x480x8` | a frame copy takes ~2 ms |

No `flip=start` record exists in the whole boot: every intro frame went `direct`, at whatever line the
panel was scanning.

## 2. What Worms does (disassembly of the owner's binaries)

- `DirectX2D.dll` `_reDisplayOpenVideo` (10001250h): `dwBackBufferCount = buffers - 1`; the mode word
  1002A7D0h = `buffers`. wa.exe/DXMfc open the front end with `(640, 480, 8, 3, 0)`: three buffers,
  `backs=2` in the trial. OpenVideo ends with `Flip(primary, NULL, DDFLIP_WAIT)` (100016F8h).
- `_reDisplaySwapBuffers` (100019C0h): `Flip(primary, mode == 3 ? back buffer : NULL, DDFLIP_WAIT)`;
  the back buffer (10014880h) is `GetAttachedSurface(DDSCAPS_BACKBUFFER)`. **Every intro frame flips with
  a target override.**
- `_rePaletteSetPalEntries` (100022D0h) is `SetEntries(0, first, count, entries)` (vtable +18h);
  `_reDisplaySetPalette` (10001FA0h) is `SetPalette` on the primary (+7Ch); `_reDisplayWaitTOF`
  (10001A20h) is `WaitForVerticalBlank(DDWAITVB_BLOCKBEGIN)` (+58h, not used by the paths below).
- `DXMfc.dll` `CDxPalette::SetScreenPalette` (1001FBCFh) = `SetPalEntries(0, 256)` then
  `_reDisplaySetPalette`: **two palette sets per change** — the trial's `palette_sets ≈ 2 × dac_loads`
  (142/73, 94/47, 78/40, 130/66). `CDxPalette::StepFade` (1001FEC3h) advances a fade one step and calls it.
- `wa.exe` 4113D0h (a `CDXDialog::OnIdle` override) calls `StepFade` on its palette, then
  `CDXDialog::OnIdle` (DXMfc 10006638h) → `DrawTopLevelWindows` → draw → `SwapBuffers`. Per frame:
  palette step, draw, flip.
- DXMfc's window redraw (1000C523h) keeps a pair of flags (+94h this frame, +98h previous frame): a
  change is drawn into two consecutive frames, i.e. into both buffers of a swap pair.
- Intro assets (`graphics/Intro`): MicroProse and Team17 logos with their own `.pal`, the
  "ARMAGEDDON" letters, a three-frame `NukePulse` animation.

## 3. Causes

### 3.1 Flip with a target override rotated the whole chain (the flicker)

`sdk/win32/ddraw/surface.c flip` rotated all buffers `offset` times for any Flip. Windows does not:
Wine 9.0 `dlls/ddraw/surface.c ddraw_surface1_Flip` (`third_party/wine9-d3d`) exchanges the front
buffer and the target only when `src` is given, and its conformance test
`dlls/ddraw/tests/ddraw2.c test_flip` — which runs on Windows — checks it: after
`Flip(frontbuffer, backbuffer1/2/3)` the other back buffers keep their colours. Microsoft Learn,
`IDirectDrawSurface7::Flip` (read 2026-11-24): the parameter is "an arbitrary surface in the flipping
chain", NULL makes DirectDraw cycle through the buffers in order, and *lpDDSurfaceTargetOverride* "is
used in rare cases in which the back buffer is not the buffer that should become the front buffer";
the page does not say what happens to the other buffers, which is why the Windows-run test is the
reference. The same page: "**Flip** is always synchronized with the vertical blank."

With DirectX2D's 3-buffer chain the rotation made the buffer the intro draws into the one shown two
flips earlier instead of the one shown last, while DXMfc draws each change into the two buffers of a
swap pair only. The third buffer misses every change and is shown every third frame: changed elements
alternate between new and stale state at 20 Hz. Host replay of that pattern: **84 of 384
element-frames stale** with the old code, 0 with the fix (§5). This matches "le intro flickerano tanto"
and fx-wormsmatch's "missing elements". The game itself (`backs=1`, appended part of the log) is
unaffected: on a 2-buffer chain swap and rotation are the same.

### 3.2 Palette and frame were not tied together nor to the retrace (the hypothesis)

Confirmed in the code, with a smaller effect than 3.1:

- `dd_palette_update` sent a change to the kernel at once when its slot was due; the kernel loaded the
  DAC in that syscall (`display_present.c` loader, `savage_display_lease_palette`), mid-scan. The frame
  drawn for those entries reached the visible page later (Flip at the next slot, copy ~2 ms, also
  mid-scan). Host replay of the fade (§5): the new palette was on screen over the previous frame for
  up to **9 ms per step** with the old code, 0 after.
- A pending change was sent with a Flip only when its own slot was due (`now >= palette_due`): a frame
  presented before that slot went with the previous palette and the change followed alone a slot later.
- Which sets were "dropped": none in content. The second set of each pair (`SetPalette`, same colours)
  merged into the pending range; `dac_loads` counted loads, not lost colours. The cost was timing only.
- During a pure fade of a static logo a one-step palette lead is barely visible; on Windows the same
  order (StepFade before the Flip) also leads by up to two refreshes. So 3.2 alone does not explain
  "a lot" of flicker; 3.1 does.

### 3.3 The directive's retrace premise, corrected

xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream/src/savage_driver.c`
4206-4310): only `SavageLoadPaletteSavage4` (chipset `S3_SAVAGE4`) waits — `VerticalRetraceWait()` and
before each entry when not in retrace. The T23's 5333:8C2E is `PCI_CHIP_SUPSAV_IXCSDR` →
`S3_SUPERSAVAGE` (`savage_pciids.h`, `savage_driver.c` 166-170), loaded through `SavageLoadPalette`
with **no** wait. Linux `drivers/video/savagefb` 2.6 `savagefb_setcolreg` (local copy
`build/downloads/savage/savagefb_driver.c` 1203-1258) writes 3C8h/3C9h without a wait too; its
`VerticalRetraceWait` (`savagefb.h` 384-391) is used for mode setting only. The upstream retrace wait
itself (`savage_regs.h` 244-254: CR17 bit 7, then 3DAh bit 3 out of and into retrace, 0x10000-read
bounds) is already ported (`ddx.c savage_ddx_wait_vblank`) and works on the T23: upd12o/upd12p logs
`[display] refresh period_us=16670 source=retrace` (59.988 Hz panel).

## 4. Changes

### ddraw (`sdk/win32/ddraw`)

- `surface.c flip`: with a target, front and target exchange their memory; without, one rotation of the
  chain (unchanged). Counter `flip_overrides`.
- `surface.c dd_present`: a pending palette always goes in the same present as the frame (the gate
  `now >= palette_due` removed there; lone loads keep their one-per-slot pacing). A frame the kernel
  answers with `W32_DISPLAY_FRAME_RETRACE` (`DD_FRAME_RETRACE`, `w32/ddraw.h`) takes its next slot from
  the slot it was sent in (`dd_slot_after(started)`), so a retrace wait never costs the next refresh.
- Record `[ddraw] lease-sync window_ms= flips= flip_overrides= palette_with_frame= palette_alone=
  retrace_frames=`, one per lease-frames window, taken by the pacing worker right after it
  (`dd_sync_line`/`dd_sync_take`; a debug record is limited to 240 bytes and lease-frames fills ~200).
- Gate fix: the 16 KiB clip-rectangle arrays of `dd_present` (windowed path) and `clip_list` moved to
  the heap, as Blt's since fx-gamesquit, so the touched files meet ciuki-cc's 4 KiB frame limit (both
  exceeded it already at 1f26524ed: 17520 and 16452 bytes).

### Kernel

- `display_driver.h`: provider hook `lease_vblank(void)`. Savage `platform.c savage_display_lease_vblank`:
  the register resources only, `savage_ddx_wait_vblank` (upstream `VerticalRetraceWait`), 500 ms
  checkpoint deadline (2 × 0x10000 reads of 3DAh at ~1 µs bound a missing retrace to ~130 ms), a failure
  is logged (first 4) and never strikes the 8-bpp path. `display.c display_present_vblank` /
  `display_present_vblank_ready` (native provider with `lease_vblank` and `lease_palette`; a BIOS lease has
  none: VBE 4F09h BL=00h stays immediate).
- `display_present.c` on such a lease:
  - PALETTE while frames flow (one completed within `DAC_FLOW_MS` 50 ms) updates the table and defers
    the load (`W32_DISPLAY_PALETTE_SHOWN` as before);
  - the next FRAME (not flipping, indexed) waits for the retrace, loads the DAC, then copies at once.
    The copy (~4 µs a row) outruns the scan (~33 µs a row on the 768-line panel), so entries and
    pixels reach the panel in the same refresh, and the frame no longer tears. Its next deadline is
    taken from the slot it started in, and FRAME answers `W32_DISPLAY_FRAME_RETRACE`;
  - a deferred load no frame takes within `DAC_DEFER_MS` (34 ms) is loaded alone by the display worker
    (`display_present_poll`, every 10 ms); a PALETTE while no frame flows loads at once; both at the
    retrace;
  - the wait sleeps in 1 ms ticks until `VBLANK_EARLY_US` (2.5 ms) before the predicted retrace (last
    retrace seen + whole measured refreshes; the period is measured once per lease by two consecutive
    waits and refined), so the driver's polling loop runs ~2.5-3.5 ms, not a whole refresh;
  - one shared loader (`dac_drain`) for PALETTE, FRAME and the worker.
- Record `[display] present-palette at=periodic|first|revoke with_frame= alone= fallback= deferred=
  retrace= no_retrace= retrace_err= wait_max_us= skew_max_us= period_us=`, with the 2 s present record,
  when the window had palette activity.
- ABI: `W32_DISPLAY_FRAME_RETRACE 2u` (`present_abi.h`, both copies; `abi_layout_test.c` row;
  `docs/developer-api.md` regenerated). No syscall or message number added.

## 5. Host evidence (2026-11-24, this worktree)

```
TRACE fx-wormsflick Wine ddraw2 test_flip (Windows-run) replay: 0 wrong buffer contents
TRACE fx-wormsflick DirectX2D 3-buffer swaps, DXMfc two-frame redraw: 48 frames, 0 stale element-frames
PASS fx-wormsflick Flip override: front and target exchange their memory, ...
DX2D swap-buffers flips 6 with the back buffer as target, back buffer holds the frame shown before: 6/6
PASS fx-wormsflick real DirectX2D.dll SwapBuffers: Flip(primary, back buffer) swaps front and back only
TRACE fx-wormsflick last change before a present: frame shown with its own entries
TRACE fx-wormsflick fade of 120 steps with retrace frames: 120 frames in 2042 ms, longest interval between shown frames 17000 us (panel 17000 us), 0 frames with another step's entries
TRACE fx-wormsflick [ddraw] lease-sync window_ms=2000 flips=122 flip_overrides=121 palette_with_frame=122 palette_alone=90 retrace_frames=120
TRACE fx-wormsflick fade of 60 steps: 60 frames on 60 consecutive retraces (longest interval 17 ms, panel 17 ms, 60 Hz slots), each DAC load at the retrace right before its frame's copy (skew 0 ms) with its own entries
TRACE fx-wormsflick [display] present-palette at=periodic with_frame=61 alone=2 fallback=1 deferred=122 retrace=62 no_retrace=0 retrace_err=1 wait_max_us=15000 skew_max_us=0 period_us=17000
PASS fx-wormsflick palette with its frame: ...
Runtime Savage DDX: fx-wormsflick 8-bpp lease retrace wait (VerticalRetraceWait) claims and releases the registers only, refuses outside an 8-bpp lease, a failed wait never strikes the 8-bpp path PASS
PASS fx-wormsflick present: the lease CRTC's retrace wait goes to the native provider that set the 8-bpp lease ...
```

The same cases on the old behaviour (scratch builds, sources from git or the two ddraw behaviours
reverted in a copy):

```
TRACE fx-wormsflick Wine ddraw2 test_flip (Windows-run) replay: 6 wrong buffer contents
TRACE fx-wormsflick DirectX2D 3-buffer swaps, DXMfc two-frame redraw: 48 frames, 84 stale element-frames
TRACE fx-wormsflick last change before a present: frame shown with the previous entries
BASELINE fade of 60 steps (display_present.c of 1f26524ed): loads not left to their frame=60, frames without the retrace result=60, loads not at a retrace=60, ..., longest new palette over the previous frame=9 ms
COMPLETION-DEADLINE (next slot from the copy's end) longest interval 34 ms
```

The models: the ddraw fade's "kernel" holds each frame until the next retrace of a 17 ms panel (the
retrace drifts through every phase of the 60 Hz grid) and spends 2 ms on load and copy; the kernel
fixture's provider starts a retrace every 17 ms and its DAC load takes 2 ms. `palette_alone=90` in the
ddraw record: the first set after a Flip whose slot already came is sent alone; the kernel defers it
to the frame (`deferred=`), so the DAC still loads once per frame.

## 6. What to read on the T23

Launch Worms, hands off for the intro (or `ciuki-areatest run only=games.worms`), then the same capture
as fx-wormsmatch. In the serial/BOOT.LOG lines of wa.exe's pid:

| record | expected | if not |
| --- | --- | --- |
| `[ddraw] lease-sync` | `flip_overrides` = `flips` during the intro; `retrace_frames` ≈ `palette_with_frame` during fades | `flip_overrides=0`: the front end did not open DirectX2D's 3-buffer mode |
| `[display] present-palette` | `with_frame` ≈ DAC loads during fades, `alone`/`fallback` small, `retrace_err=0`, `no_retrace=0`, `period_us` ≈ 16670, `wait_max_us` < ~17000, `skew_max_us` ≈ 2000 (one copy) | `retrace_err` > 0: read `[savage-ddx] step=lease-vblank`; `wait_max_us` ≥ 17000: a predicted sleep overslept a retrace (one late frame each) |
| `[ddraw] cadence`, `[display] present-cadence` | `presents` ~120 per 2 s, `over20` as before | 30 fps during fades: the retrace slot is not kept |
| `[display] present_lease=palette` | `path=native-dac result=0` | |

Visual check: the intro logos and the "ARMAGEDDON" title steady; fades smooth; no tear line.

## 7. Not done / open

- Frames without a palette change still go `direct` without a retrace wait (as before): tearing of
  moving parts remains possible outside palette frames. Making every frame of a retrace-capable indexed
  lease wait (a Windows 98 flip is always at the retrace) is a lead decision (CPU: ~3 ms polled per
  frame).
- BIOS-set indexed leases (VBE route) keep immediate DAC loads (VBE 4F09h BL=00h); BL=80h ("during
  vertical retrace", VBE 3.0) is not used.
- The software lease pointer is recoloured at PALETTE time while the DAC follows at the next frame
  (at most one refresh with old colours on the pointer).
- The first retrace wait of a lease measures the period with two consecutive waits (up to two refreshes
  polled once per lease).
- Host only: the T23 records above decide.
