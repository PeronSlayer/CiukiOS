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
| `[display] present-palette-sync` (round 2; only when non-zero) | absent, or `timeouts=0 crtc_off=0 load_err=0 cancelled=0`; `frame_waits` small, `frame_busy=0` | `timeouts`/`crtc_off` > 0: no retrace was observed (read `[savage-ddx] step=lease-vblank ... outcome=`); `frame_busy` > 0: a standalone load held a frame past 50 ms |
| `[savage-ddx] step=lease-vblank` (round 2) | absent | `outcome=timeout` / `crtc-off` / `error`: the checked wait's answer (first 4 per lease) |
| `[display] present_lease=revoke-loader` (round 2) | absent | a loader was still in flight 100 ms into a revoke |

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

## 8. Round 2 (2026-11-24 21:25, Codex design-conformance review of round 1)

`build/codex/review-wormsflick-1.md` found four defects in the round-1 kernel path. All four are closed;
each has a host test that fails on the round-1 sources (HEAD 79c6a8ef0) and passes now.

### Finding 1 (P1): a sleeping loader could write into a replacement lease

Round 1 `dac_drain` built the DAC bytes in the shared static `dac_bytes`, released the lease lock, slept
for the retrace and then called the provider without proving the lease again; a grant reset
`dac_loading`, so a new lease's loader could rewrite those bytes meanwhile.

- The loader takes its entries from the table only after its retrace wait, under the lease lock, once
  `dac_lease_live` proves the same token, `active`, no `transfer` and the same framebuffer generation;
  they go into its own stack buffer and to the provider with no yield in between (ring 0 is voluntarily
  scheduled, `docs/design/execution-abi.md`). A revoke or grant during the wait cancels the load
  (`cancelled=`). The predicted sleep checks the lease at every 1 ms tick (`-ECANCELED`).
- The lease's retrace timing (`vblank_at_us`, `vblank_period_us`) is copied for the wait and written back
  only for the loader's own lease; `dac_loading`/`dac_deferred` are released only by a loader of the
  current lease, so a stale loader touches nothing of a later grant.
- `revoke` waits (lock not held, 1 ms ticks, at most `DAC_REVOKE_WAIT_MS` 100 ms) for a loader of the
  revoked lease before the mode changes, so the retrace poll's register claim never overlaps the mode
  transaction; past the bound it records `[display] present_lease=revoke-loader token= waited_ms=` and
  goes on (the loader cancels itself when it resumes).

Host: a revoke inside the provider's wait (round 1: the stale load went to the VBE route, `vbe 1`); a
revoke and a new grant inside the wait, the new lease setting 16 entries (round 1: `2 loads, last 0+256
entry0 123456`: the old loader loaded 256 entries into the new lease, the first 16 from the new
loader's bytes).

### Finding 2 (P1): a frame could overtake a standalone load

Round 1 `frame` skipped the DAC turn while another loader ran and copied at once, so a frame arriving
during the worker's fallback (or another thread's PALETTE) wait showed new pixels with the old entries.

- An indexed frame now waits, outside the locks, in 1 ms ticks with the lease proven, while any loader
  is in flight; then it takes its own turn if entries are dirty. After `DAC_LOADER_WAIT_MS` (50 ms) it is
  refused `EBUSY` (user mode: `DDERR_WASSTILLDRAWING`, DirectDraw keeps the damage and presents again).
  Counters `frame_waits=`, `frame_wait_max_us=`, `frame_busy=` (and `present-cadence busy=`). PALETTE is
  still refused while a frame runs and the fallback still starts only between frames, so frames and
  standalone loads are serialized both ways.

Host: the fallback's wait runs the program's next frame (round 1: `frame error 0, screen 21 at the
load`: the frame's pixels were on screen before its palette); a loader ending three ticks into the hold
(round 1: no hold).

### Finding 3 (P2): an exhausted poll counted as a retrace

Upstream's `VerticalRetraceWait` (xf86-video-savage 2.3.9 `savage_regs.h` 244-254) returns nothing: with
CR17 bit 7 clear it does not wait, and each loop simply ends after 0x10000 reads. `savage_ddx_wait_vblank`
therefore returned 0 for a stopped CRTC and for a status stuck in or out of retrace, and round 1
counted those as retraces (`retrace=`, `W32_DISPLAY_FRAME_RETRACE`).

- `savage_ddx_wait_retrace` (`ddx.c`; `PATCHES.md` item 12): the same reads in the same order, answering
  0 only when a read with 3DAh bit 3 clear is followed by one with it set, `SAVAGE_DDX_RETRACE_OFF` (-19)
  for CR17 bit 7 clear, `SAVAGE_DDX_RETRACE_TIMEOUT` (-62) for a loop out of reads; neither faults the
  DDX. `platform.c savage_display_lease_vblank` maps them to `-ENODEV` / `-ETIMEDOUT` (any other
  failure, a checkpoint's `-ETIMEDOUT` included, to `-EIO`), records the first four per lease with
  `outcome=crtc-off|timeout|error`, never strikes the 8-bpp path.
- `display_present.c`: only a 0 answer is a retrace (`retrace=` per load, the frame's slot kept, and with
  finding 4 the FRAME answer). Per wait: `timeouts=`, `crtc_off=`. After a timeout the next loads go
  without a wait for `DAC_VBLANK_BACKOFF_MS` (1 s, `backoff=`), so a CRTC that never shows a retrace
  costs one full poll a second, not one per frame.
- Not changed: `CIUKI_ACCEL_VBLANK` (desktop), the flip settle and fbdev's refresh measurement
  (`[display] refresh ... source=retrace`) keep `accel_ops.wait_vblank` with the unchecked macro: that
  request's ABI answers microseconds waited, and i810/rage128/sis implement the same hook. fbdev accepts
  a measured period only within 5-50 ms (`FLIP_PERIOD_MIN_US`/`MAX_US`); see the report's decisions.

Host: DDX unit (same trace as the macro on a toggling status; stuck at 8 and at 0: timeout after the
same 0x10001 + reads; CR17 bit 7 clear: no 3DAh read; the macro answers 0 in all three); platform
(round 1: `savage_display_lease_vblank()` returned 0 with CR17 bit 7 clear); service (CRTC off and
timeout: no retrace answer, counted, backoff).

### Finding 4 (P2): failed deferred loads were discarded and acknowledged

Round 1 cleared the dirty range before the load, kept draining after a failure, and answered
`W32_DISPLAY_FRAME_RETRACE` on wait success alone.

- A failed load merges its entries back into the dirty range (with any that arrived meanwhile) and ends
  the drain (`load_err=`). On a retrace-capable lease the deferral restarts (`DAC_DEFER_MS` for the
  worker). The next frame's turn or the worker retries, at most `DAC_FAIL_MAX` (4) times in a row; then
  the entries wait for the next PALETTE (which resets the count and loads them with its own). A
  successful load resets the count.
- FRAME answers `W32_DISPLAY_FRAME_RETRACE` only after an observed retrace and a successful load of every
  entry of its turn (`dac_outcome.retraced`); the kernel keeps the frame's slot whenever it waited for an
  observed retrace.

Host: the frame's own load fails (round 1: `failed load answered 2, entries 256-0 kept=0`), retried at
the next frame's retrace; a standalone load fails while another thread adds entries 200-201 (one
attempt, entries 0-202 kept, the worker loads them 34 ms later); a load that keeps failing (4 retries,
none by the worker, the next PALETTE loads).

### Round-2 host evidence

```
Savage DDX: fx-wormsflick checked retrace wait: upstream VerticalRetraceWait's reads, 0 only for an observed transition into retrace, timeout when stuck in or out of retrace, CRTC-off when CR17 bit 7 is clear (upstream answers 0 for all three), no fault (8 cases) PASS
Runtime Savage DDX: fx-wormsflick round 2 lease retrace wait answers 0 only for an observed retrace: CRTC off -ENODEV, stuck 3DAh -ETIMEDOUT, no fault, no strike PASS
PASS fx-wormsflick round 2 loader against the lease: a revoke during the retrace wait cancels the load (the revoke waits for the loader, bounded and recorded), a new grant during it leaves the old loader nothing to load or own
PASS fx-wormsflick round 2 frame admission: a frame never overtakes a standalone DAC load in flight; it waits outside the locks (at most 50 ms, then busy) and copies after the load
PASS fx-wormsflick round 2 failed loads: entries kept dirty (merged with newcomers), draining stops, no retrace answer without a successful load, retried by the next frame or the worker, at most 4 times before the next PALETTE
TRACE fx-wormsflick round 2 [display] present-palette-sync at=periodic timeouts=1 crtc_off=1 backoff=1 load_err=0 cancelled=0 frame_waits=0 frame_wait_max_us=0 frame_busy=0
PASS fx-wormsflick round 2 checked retrace: a stopped CRTC or a timed-out wait is no retrace (no W32_DISPLAY_FRAME_RETRACE, counted), a timeout backs the waits off for a second, present-palette-sync record
```

The same tests on the round-1 sources (HEAD `display_present.c` and `platform.c` with this round's
tests; record fields absent at HEAD stubbed to zero):

```
finding 1 (revoke)      FAIL fx-wormsflick round 2: a load for a revoked lease (fixture 0, vbe 1, stale 0)
finding 1 (new grant)   FAIL fx-wormsflick round 2: the old lease's loader loaded into the new lease (2 loads, last 0+256 entry0 123456)
finding 2               FAIL fx-wormsflick round 2: a frame overtook the standalone load (frame error 0, screen 21 at the load)
finding 3 (platform)    savage_platform_test: Assertion `savage_display_lease_vblank()==-ENODEV && ...' failed.
finding 3 (service)     Assertion `compat_zero[4]==1 && !compat_zero[5]' failed (no crtc_off/timeouts distinction)
finding 4               FAIL fx-wormsflick round 2: failed load answered 2, entries 256-0 kept=0
```

### Round-2 open points

- The `accel_ops.wait_vblank` users (desktop `CIUKI_ACCEL_VBLANK`, flip settle, fbdev's
  `source=retrace` period) keep the unchecked macro (decision in the report).
- Indexed leases that page-flip (none on the Savage 8-bpp path: its accelerator is quarantined for
  8 bpp) still leave deferred entries to the worker's fallback, as in round 1.
- A display-worker fallback holds the worker for its wait (at most about one refresh), as in round 1.

