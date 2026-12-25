# Display mode continuity

Research checked on 2026-12-10. Implementation directive: `docs/directives/fx-modeseam.md`.

Microsoft's [ChangeDisplaySettingsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsexa)
defines a temporary FULLSCREEN mode, validation-only TEST, and NULL settings as
the registry-mode restore. [WM_DISPLAYCHANGE](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-displaychange)
announces a changed resolution/depth. [WM_ACTIVATEAPP](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-activateapp)
distinguishes activation of another application from activation of another
window of the same application.

[SetDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setdisplaymode),
[RestoreDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-restoredisplaymode)
and [SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel)
separate changing the exclusive primary's mode from releasing exclusive access.
Wine 10.0 [win32u/sysparams.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/sysparams.c)
(`NtUserChangeDisplaySettings`, `apply_display_settings`) validates TEST before
applying a mode and broadcasts the completed change. Its
[ddraw/ddraw.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ddraw/ddraw.c)
(`ddraw7_SetDisplayMode`, `ddraw7_RestoreDisplayMode`,
`ddraw_set_cooperative_level`) keeps mode changes distinct from cooperative
ownership. No intervening desktop-mode operation is required for a mode change.

The local Windows 98 Resource Kit, chapter 24, `wrkc24_3.htm` (Display),
describes dynamic resolution/depth changes with compatible drivers; chapter
12, `wrkc12_1.htm`, describes DirectDraw's direct primary/offscreen access.
These are architectural evidence, not a specification of a grace timeout.
The private book and trial capture are not redistributed here.

Repository comparison: USER `change_settings` called `cds_release` before
every accepted real change; desktop `lease_request` synchronously revoked on
release and refused grants while leased; kernel `grant` likewise refused an
active lease. `display_set_impl` treated any retained native provider as a
return to its desktop snapshot. Together these forced a desktop restore
between successive application modes. TEST already returned before leasing;
the boot 162 `cds-ready` records prove real CDS grants, but do not contain the
original flags or return addresses. They cannot establish why the closed
application selected 1024x768 and 800x600. Add API attribution rather than
claiming that an enumeration or TEST call changed hardware.

Policy: an authenticated replacement retains the original desktop snapshot,
retires the old presentation tuple, and sets the new mode directly. A short
release/hide interval keeps exclusive presentation fenced and black. The
initial grace is 1500 ms. Boot 162's 800x600 release starts at 2082886 ms;
the next grant starts at 2084364 ms: 1478 ms apart, including the 1117 ms
kernel restore (the desktop's end-to-end restore record is 1147 ms).
The next grant therefore follows the restore completion by about 361 ms.
The new path removes the restore; 1500 ms covers even the original interval
with scheduling margin. This is a CiukiOS scheduling policy implementing the
directive's continuity requirement, **not** a documented Windows timer.
Exit and activation of another application bypass the grace. Repeated polls
or releases must not extend it indefinitely. Actual application requests
remain real mode changes; suppressing the 800x600 request would require
evidence that it is merely a validation request.

The directive makes the display lease process-owned across GUI-thread mode
handoffs. `WM_ACTIVATEAPP` notifications retain their existing GUI-thread
semantics; changing threads inside that process no longer immediately
restores its desktop mode. DirectDraw's window minimization policy remains
in place; a hidden drawable with no replacement still expires normally.

A published small framebuffer has a shorter registry claim than its desktop
predecessor. Before a retained provider borrows that aperture for SwitchMode,
the common stopped-framebuffer transaction grows its claim up to the
original desktop/target span, with `registry_replace_mmio` overlap and idle
checks, a new generation, and a fresh quiescence proof. A temporary kernel
alias clears the next mode's visible rows before programming it, preserving
pitch padding. On initial entry, a temporary extension claim clears any
larger target without invalidating the provider's prepared generation; it
is released before the provider's ordinary entry protocol. A pending desktop
return repaint can be superseded by the next exclusive request, including
after a transient entry failure. BO-backed KMS fronts at a different physical offset use
their provider's reclaim protocol. NVIDIA's `mesa/scanout.c:make_fb` clears
each new pinned framebuffer before committing it. Its adapter joins the
reclaimed old memory partitions atomically, then partitions around the new
front, retaining the whole heap throughout. This preserves the resource
rules instead of treating an old desktop handle as authority.

Black is also a colormap operation: an indexed application's entry zero or
a hardware gamma ramp's zero entry may be bright. Neutral handovers fence
writers, blacken the hardware colormap, and clear/select row zero. Resume
restores the application colormap; a replacement establishes the new mode's
system colormap before publishing its new tuple. The kernel independently
expires a black handover after the same 1500 ms interval, so a stalled
desktop cannot keep the fence indefinitely. Application/desktop exit and
secure attention still revoke immediately.

Destroying the focused carrier activates a surviving same-process window
directly. The former intermediate `desk_focus(-1)` was an application
deactivation and restored the desktop even when the next window belonged
to the same process. GUI-thread activation messages still run normally.
Pointer save-under/tracking state is retired on a handover even if a
same-layout switch retains the framebuffer generation; presentation and
palette/gamma writes remain fenced throughout the neutral interval.

The host regression uses boot 162's real 1024x768, 800x600 and 640x480
requests on the production desktop protocol and kernel display/fbdev
transactions. The identical continuity assertions reject the parent
kernel sources. All registered family models use the same common
lifecycle test with direct and release/black replacements, real model
VRAM, stale-tuple checks and driver draws; their fixed fixture geometry
uses alias mode identifiers. Separate Savage, Mach64 and Matrox platform fixtures
exercise published leases across actual 640/800 geometry changes.
`build/codex/modeseam-report.md` records commands, measured counts and
the sandbox-only verification limits.

## Round 2

Research checked on 2026-12-10 (13:24 CET), after the independent review
below. Sources are the same primary sources as above, read at the cited
lines of Wine 10.0.

**A switch into the desktop's mode is not the return (H1).** Microsoft's
[ChangeDisplaySettingsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsexa)
documents the return as an explicit call: "Passing NULL for the lpDevMode
parameter and 0 for the dwFlags parameter is the easiest way to return to the
default mode after a dynamic mode change." Wine 10.0
`NtUserChangeDisplaySettings` (`dlls/win32u/sysparams.c:3926-3947`) takes the
registry path only for a NULL device name and devmode
(`apply_display_settings( NULL, NULL, ... )`); a devmode equal to the registry
mode is applied like any other mode. The kernel now states the reason for each
mode set (`enum present_intent` in `src/kernel/core/display.c`): only the
kernel's RETURN (revoke, grant rollback, self-test restore) ends a begun
provider, and a program's SWITCH into the desktop's own mode stays a switch.

**A refused switch keeps a consistent state and reports the error (H2).**
`DISP_CHANGE_FAILED` means "The display driver failed the specified graphics
mode". In Wine 10.0 `apply_display_settings`
(`dlls/win32u/sysparams.c:3892-3908`), a driver failure records no new
current mode and returns before the `WM_DISPLAYCHANGE` broadcast
(`:3838-3846`). Wine's `ddraw7_SetDisplayMode` (`dlls/ddraw/ddraw.c`) sets
`DDRAW_RESTORE_MODE` only after `wined3d_output_set_display_mode` succeeds.
CiukiOS has two failure kinds. Before the scanout changes (preparation
refused), the kernel keeps the previous tuple, black and fenced; the desktop
resumes it, and USER returns `DISP_CHANGE_FAILED` with the previous mode
still leased. After the provider has ended (its set refused, `-EOPNOTSUPP`),
the switch leaves the provider exactly once (`switch_leave`): the desktop
becomes the state of record, then the video BIOS sets the requested mode,
as a refused head does on entry.

**A switch passes the entry's driver gates (H3).** `switch_admitted`
applies the same checks as entry:
- a packed 16/32 bpp target;
- the fx-ddraw8/fx-ddraw8b rule for 8 bpp (`lease_prepare` and
  `lease_palette`, otherwise the video BIOS);
- the provider's own qualification for the mode.

`prepare()` and `lease_prepare()` are entry preflights. Savage and nv2d
refuse them, and their `supported()`, on a begun session (-EBUSY). Those
two therefore answer through a new optional, read-only `switch_supported`
hook that has no hardware access. A switch that fails the gates leaves
through `switch_leave`. Review L5 is closed for this path:
- a firmware lease whose next mode a provider qualifies for first returns to
  the desktop's saved mode, then enters the provider from it
  (`display_switch_for_present`);
- the provider's snapshot is therefore never an application mode;
- grants stay suspended between the two steps.

**Hidden windows (M1, M2).**
[WM_ACTIVATEAPP](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-activateapp)
and Wine 10.0 wined3d tie DirectDraw's mode restore to deactivation:
`wined3d_device_process_message` (`dlls/wined3d/device.c:5599-5609`) calls
`wined3d_swapchain_activate(..., FALSE)`, and that function calls
`wined3d_restore_display_modes` (`dlls/wined3d/swapchain.c:1826` ff.).
Hiding a window is not a deactivation and ends neither a CDS mode nor
exclusive mode. The desktop therefore treats the hidden lease drawable
as follows:
- A shown window of another GUI thread of the program (Quake III's error
  console, fx-u13glerror) or a system dialog is composed at once, as before
  fx-modeseam.
- A shown window of the drawable's own thread is held black for the grace.
  In trial boot 162, Half-Life's menu dialog 67585 and game window 67629 are
  both tid 74, and the program's next CDS follows within the grace. If no
  new mode comes, the window is composed in the program's mode at expiry and
  the lease is kept.
- Only a program with no shown window loses the mode at expiry. That expiry
  clears the drawable's lease wish, so activation cannot grant again.

fx-deskfocus Decision 2 stays: DirectDraw activation is per GUI thread, and
CDS ownership is per process (`lease_keeps_activation`).

**Fresh lease after a revoke (M3).** USER reuses its CDS carrier only while
the carrier's lease is live. A revoked carrier is released, and the same-mode
CDS gets a new grant, as in the parent.

**Pre-clear and neighbouring claims (M4).** `fbdev_change_reserve` claims an
extension only when no other live MMIO claim overlaps it
(`reserve_span_free`). Otherwise it clears only fbdev's own span and returns
`-ENOSPC`, so the next mode is cleared after its commit, as in the parent.
The extension starts at the end of fbdev's own claim, which can be longer
than the frame fbdev publishes (a provider's smaller layout inside the claim
it began with); an in-place switch never shrinks that claim. A banked frame,
or a KMS front handed back to the firmware frame (aperture still stopped
until the commit), also takes the parent's order.

The review says a BIOS set clears VRAM by itself. That is not so here: the
kernel sets VBE modes with D15 (memory preserved) and clears the new mode
itself (`docs/design/device-firmware-ownership.md:587`). The pre-clear is
therefore kept on firmware paths. Without it, the rows outside the old small
mode would show stale pixels when the CRTC unblanks.

**In-place set_mode adopts only the committed frame.** After `publish`, a
provider's in-place `set_mode` takes fbdev's frame as its own. That frame must
be the presenter's next change lease of the frame fbdev committed: not
presented, a new claim (handle and generation), and quiescing over the
driver's span. This is the check Matrox already made (2a31db2c1
`matrox/ddx.c`). Round 1 compared only the physical base in i740, Mach64,
Riva 128, ViRGE, Voodoo, Trident and Rage 128. A call before the commit was
refused, but it left the adopted handle and a cleared `published`; i740 also
kept the DDX claims it had taken back (`tests/host/test_i740_ddx.py`
`test_publication`). Every check now runs before any side effect.

**WGL records follow the presentation-telemetry rule.** fx-t23-perfgl keeps the
OpenGL presentation path free of diagnostic writes unless the GL census is
opted in (`tests/host/win32/gl/perfgl.c`: a saturated sink is never entered).
Round 1's `[wgl] display-call` records are written from that path, so they
now require `CIUKI_GL_CENSUS`. USER's `[user32] display phase=lease`, the
desktop's `transition=` and the kernel's `mode-switch` records still log
every lease.

**Grace boundary (L4).** The kernel's black watchdog is now
`W32_DISPLAY_GRACE_MS` plus 500 ms (`BLACK_WATCHDOG_MARGIN_MS`). The desktop,
whose deadline starts later, stays the normal expirer, and a same-program
request in the gap still finds its tuple. The 1500 ms remains a CiukiOS
policy, not a documented Windows timer.

**Tests.** The geometry of the family matrix now varies: the application
modes are half and three quarters of each family's desktop, at the desktop
pitch, followed by a switch into the desktop's own mode. Every round 2 case
fails on 2a31db2c1 at a behavioural assertion, which counts provider
begin/set/end/complete calls, checks geometry and pixels, or counts desktop
restores. `build/codex/modeseam-report.md` ("Round 2") lists the commands and
exit codes.

## Review

The independent review of round 1 (2a31db2c1), reproduced in full from
`build/codex/modeseamrev-review.md`; only its heading levels are lowered.

### fx-modeseam review: commit 2a31db2c1 against 9f622ae7f

Reviewer: independent read-only Claude session, 2026-12-10 (clock checked 11:06 CET).
Scope: kernel lease replacement, the 1500 ms black hold, the USER CDS path,
present_abi.h, tests, regressions. Inputs: AGENTS.md, docs/directives/fx-modeseam.md,
build/codex/modeseam-report.md, `git show 2a31db2c1`.

What I ran. Everything ran at `nice -n 19`, one job at a time, with no QEMU and no image build.
- `tests.host.test_modeseam...test_boot162_sequences_and_parent`: PASS (14 s).
- `tests.host.test_modeseam...test_desktop_sequences`: PASS (69 s).
- The parent-assertion binary, run case by case, to see where the parent fails.
- Four scratch probes that link production `display.c`, `display_present.c` and `fbdev.c`
  through the existing `display_present_modes_test.c` fixture. The sources and binaries are in
  `build/codex/modeseamrev/` (`probe_retarget.c`, `probe_mixed*.c`, `probe_desktopmode*.c`).
  These are scratch files only; nothing tracked was edited.

#### Verdict up front

The design is sound and matches the Windows 98 model: authenticated in-place replacement,
a bounded black hold, CDS_TEST and enumeration never leasing. The kernel display state
machine has two confirmed regressions and one gate bypass in the new retarget path. One of
them (H1) is reachable on the trial machine with a common sequence, and it then refuses every
later full-screen lease until reboot.

**DO NOT SHIP as committed.** Once H1–H3 are fixed with host cases, and M1/M3 are addressed,
this becomes SHIP WITH FIXES.

---

#### H1 (high, confirmed by probe): a replacement into the desktop's own mode strands the native provider; afterwards every full-screen lease and every Display Properties change is refused

**Where:** `src/kernel/core/display.c:1103` (`returning=provider && id==present_previous.mode_id`),
`:1410` and `:1415` (`display_set_for_present` treats any delegated request for
`delegated_mode` as the kernel's return and clears `delegated_saved`), `:1229-1236`.

**Scenario.** The trial desktop is mode 280 (1024x768x32).
1. Half-Life's launcher takes 640x480x16 through the Savage provider (begin).
2. The game then asks for 1024x768x32 (32-bit colour), or Quake III runs `vid_restart` into
   1024x768x32. Any game whose mode equals the desktop mode after a first mode does the same.
3. `grant(replacing)` calls `display_set_for_present(280)`. That call is classified as the
   desktop return:
   - `provider->end()` runs in the middle of the lease;
   - `present_provider` becomes 0;
   - `delegated_saved` becomes false.
4. On exit or revoke, `display_set_for_present(280)` captures again and binds the provider.
   It **begins** the provider for the desktop mode (a second BIOS/DDX set) and leaves it begun.
5. From then on:
   - `display_fullscreen_active()` (`display.c:2400`, `fullscreen_display || present_provider`)
     stays true;
   - every fresh GRANT is refused by `display_present.c:1129` (`!replacing && display_fullscreen_active()`);
   - `display_set()` from Display Properties returns -EBUSY;
   - the desktop runs while a provider lease session is still begun under it.

**Evidence (production code, fixture provider):**
```
fix:    first grant 0x117 begins=1 | replace into 0x118 ends=1 begun=0 |
        after revoke begins=2 ends=1 provider_still_begun=1 |
        display_set(0x117) = -16 | next fresh grant 0x117 error=16 fullscreen_active=1
parent (revoke + fresh grant, same modes): begins=2 ends=2 provider_still_begun=0 | display_set = 0
```

**Fix.**
- Only a kernel return may take the `returning` (end) branch: revoke, rollback or recovery.
  Use `lease_return_active` or an explicit parameter.
- A replacement whose target equals the desktop mode must stay a retarget:
  - call `set_mode(desktop id)`;
  - keep `present_provider`, `present_previous` and `delegated_saved`.
- Host case: grant 0x117, replace into 0x118, revoke. Then assert begins==ends==1,
  that `display_set(desktop)` succeeds and that a fresh grant succeeds.

#### H2 (high, confirmed by probe): the retarget fallback and failure paths leave `present_provider` pointing at an ended provider and can lose the desktop restore target

**Where:** `display.c:1244-1256` (the `-EOPNOTSUPP` "refused head" branch) and `:1264-1290`
(the `e && provider` recovery). Both were written for the begin path, where the provider is
local and `previous` is the desktop. For a retarget the provider *is* `present_provider` and
`previous` is the old **application** mode.

**Reachable today.** Several `set_mode` implementations return -EOPNOTSUPP on normal paths:
- mach64, tdfx, trident and s3virge: `!dos_video_native_legacy`;
- matrox: several preconditions, including `mga_port_mode_valid`;
- s3savage: an 8-bpp delegated mode after `LEASE8_STRIKES`, or `platform_tuple`;
- i740: `display_accel_disabled`.

Some of these refusals happen *after* the provider has reacquired and unpublished.

**What happens.**
- **Refused-head branch.** `end()` and `complete(true)` run, then the local `provider` is set
  to 0, but `present_provider` still points at the ended provider. The firmware then sets the
  mode. In the probe, the firmware set also failed, so the replacement returned EIO. The parent
  would have reached the mode through revoke followed by the firmware path.
  - The later desktop return calls `provider->end()` and `complete()` a **second time**.
  - While the stale pointer is set, `display_fullscreen_active()` stays true.
- **`end()` succeeds but the BIOS is unavailable.** `fbdev_change_commit(&previous)` publishes
  the old app geometry while the hardware shows the provider's restored desktop snapshot.
- **`end()` fails.** `present_previous=previous` (`:1285`) overwrites the desktop restore target
  with the old app mode. The desktop restore target is lost.

**Evidence:**
```
first grant 0x117 begins=1 | replacement 0x114 (set_mode -EOPNOTSUPP) error=EIO ends=1 completes=1 |
after return ends=2 completes=2, "end() on a provider that is not begun"
```

**Fix.** For a retarget, every branch that ends the provider must:
1. commit `present_previous` (the desktop);
2. restore `current_refresh` and `current_refresh_request` from `present_refresh_*`;
3. clear `present_provider`, then apply the requested mode through firmware VBE.

Also: never assign `present_previous=previous` on a retarget. Add a host case with a provider
whose `set_mode` refuses, and assert one end, one complete and a working return.

#### H3 (high/medium): a retarget bypasses the begin path's admission gates

**Where:** `display.c:1104-1107` versus `:1108-1122`.

The begin path does all of the following; the retarget does none of them:
- calls `provider->supported(f,id)`;
- calls `prepare()`, or `lease_prepare()` for 8 bpp;
- applies the **fx-ddraw8/fx-ddraw8b rule**: an indexed Win32 lease goes to a provider only if
  it has both `lease_prepare` and `lease_palette`, and otherwise to the video BIOS;
- refuses providers for depths other than 16/32 bpp.

The retarget calls `set_mode(id)` for any id.

**Scenarios.**
- A game moves from 640x480x16 to 640x480x8 on Rage 128, Mach64, tdfx, Trident, ViRGE, i740
  or nv2d. None of these has `lease_palette`. `set_mode` then programs an 8-bpp Win32 lease that
  fx-ddraw8 kept on the BIOS path (DAC width and palette route not qualified).
- Savage: `supported()` refuses `id<0x100` (mode 13h and VGA modes), but the retarget still
  reaches `savage_display_set_timing`.
- Failures then land in the H2 paths.

**Fix.** Evaluate the same gates for the retarget. When they fail, take a clean "end, commit the
desktop, firmware set" path (after H2 is fixed) instead of `set_mode`.

#### M1 (medium): a hidden drawable now means "black, then revoke after 1.5 s"; the fx-u13glerror behaviour regressed and its tests were weakened

**Where:** `apps/desktop/client.c:7302-7305`. The comment at `:7297-7300` still describes the
old behaviour.

**What changed.**
- The parent composed the desktop when the lease drawable was hidden and another window of the
  same process (or a system dialog) was visible. Its comment lists "a hidden or minimised
  drawable" as a compose case: the fx-u13glerror Quake III error console.
- The fix always goes to the black hold and revokes after 1500 ms.
- Tests changed to match:
  - `tests/host/desktop/v3_test.c:3997` (`glerror_hidden_and_replaced`): from "console composed,
    pixel 0x7498b0 drawn" to "nothing presented";
  - `glerror_independent_origin`: from an immediate revoke to 1.5 s of black.

**Windows model.** Hiding a window ends neither a CDS_FULLSCREEN mode nor DirectDraw exclusive
mode. Only CDS(NULL)/RestoreDisplayMode, deactivation and exit do. The directive's "its
full-screen windows hidden" is plural. The code checks only the lease drawable and ignores
other visible windows of the process.

**Second effect.** When the desktop's hold expiry wins the race, it calls `desk_v3_revoke`
without clearing `v3_lease_wanted`. When the kernel's expiry wins, the path goes through
`desk_v3_lease_failed`, which does clear it. If the flag survives, the next `desk_focus` →
`desk_v3_reactivate` → `c_lease_wanted` (same thread) **regrants** the mode to the still-hidden
drawable. That gives black, expiry, revoke again on every activation: a flapping loop.

**Fix.**
- Hold only when no other window of the holder process is visible. Otherwise keep the parent's
  compose.
- On a hide expiry, clear `v3_lease_wanted` for the hidden drawable.
- Restore the original assertions in the two glerror tests.
- Update the stale comment.

#### M2 (medium, decision for the lead/owner): fx-deskfocus Decision 2 is silently reversed

**Where:** `apps/desktop/input.c:435`. Activation by any window of the process now keeps a
non-CDS (DirectDraw) lease.

**Before.** For DirectDraw leases the parent followed the window's GUI thread, as Wine's
`set_active_window` and WM_ACTIVATEAPP do. Tests `deskfocus_round3` case 9 (`v3_test.c:2698`
and below) are inverted. The codex report itself flags the conflict.

**Process.** Under AGENTS.md this is a disagreement between agents and goes to the owner, with
a new superseding diary entry. No diary entry exists.

**Suggestion.**
- Keep thread scope for DirectDraw leases.
- Apply process scope only inside an explicit CDS carrier handover: the cross-thread retire
  window in `change_settings`.

#### M3 (medium): reusing the USER carrier returns a stale, inactive lease

**Where:** `sdk/win32/user32/display.c:2446` together with `w32_user_display_lease`'s
same-size early return at `:571`.

**Scenario.** `cds_mode.active` is still set, but the carrier's lease was revoked: Alt+Tab where
the program did not call CDS(NULL), the secure attention sequence, or the kernel watchdog.
1. The program calls CDS(same mode), for example from its WM_ACTIVATE handler.
2. The carrier is reused; `lease_wanted` is still set and the size matches.
3. `w32_user_display_lease` returns `w->lease` with `active=0`.
4. CDS returns DISP_FAILED, the carrier is destroyed and `cds_mode` is cleared.

The parent released the carrier and requested a fresh lease, so this worked. The desktop's
own reactivation regrant (`desk_v3_reactivate`) races with the program's handler.

**Fix.**
- Reuse the carrier only when `old->lease.active` is set; otherwise follow the parent path.
- Make the same-size early return require `w->lease.active`.

#### M4 (medium): the expansion pre-clear adds an MMIO claim that can fail leases the parent granted

**Where:** `src/kernel/drivers/fbdev.c:2680`. It is called from `display.c:1197-1206` on
**every** delegated entry: initial grants, returns and firmware VBE sets, not only retargets.

**What it does.** When the target needs more bytes than the current framebuffer, it claims
`[fb_end, fb_end+extra)` as "fbdev-neutral". It does so *before* the provider has released or
moved its own claims beyond the front buffer.

**Scenarios.**
- nv2d heap partition 2 starts right after the front buffer.
- Offscreen, cursor or COB claims of other families can do the same.
- Example: an 800x600x16 desktop (960 KB) with a 1024x768x16 game. The claim fails and the grant
  fails.
- `device.windowed` (a banked current frame) is refused with -EBUSY (`:2654`).

**Evidence gap.** The only test is the "grow" model, which has no neighbouring claim.

**Also.** It adds a redundant CPU clear before BIOS sets, which clear VRAM themselves, and before
returns.

**Fix.**
- Clear the extension after the provider owns the span, or skip the temporary claim when the
  range is owned and keep the CRTC blanked until `fbdev_change_clear`.
- Limit the pre-clear to the provider paths that need it.
- Add a host case with a neighbouring claim.

#### L1 (low): the DAC fallback ignores `blacked`

**Where:** `display_present.c:723` (`dac_fallback`) and `:571` (`dac_lease_live`) do not test
`blacked`.

**Scenario.** A palette update deferred just before BLACK is loaded during the hold. The cleared
scanout then shows `palette[0]` when that entry is non-black, which contradicts "black through
indexed palettes".

**Fix.** Add `!blacked` to both conditions. Resume already reloads through `compose_colormap(false)`.

#### L2 (low): a failure in `compose(BLACK)` after suspending the desktop grant does not roll it back

**Where:** `display_present.c:2498-2541`. When `was_composing` is set and `compose_colormap` or
`fbdev_present_black` then fails, `composing` stays 1 but the desktop's grants stay suspended.
The parent's resume path rolls back with `grants_display_suspend(false)`.

#### L3 (low): a direct replacement does not retry a transient EBUSY

The GRANT runs `compose(BLACK)`, which refuses while a frame or DAC load of the old tuple is in
flight (`frame_running`/`dac_loading`). The desktop's `lease_request` passes -EBUSY back to USER
and CDS/SetDisplayMode fails. This happens when a different window of the process requests while
its render thread presents.

**Fix.** Retry in the desktop: hold black with `black_pending` and grant again.

#### L4 (low): the two 1500 ms deadlines start at different moments

The kernel deadline is set inside `compose`; the desktop deadline is set after the call returns.
The kernel normally expires first. A same-application request that arrives in the gap is a
replacement on a retired tuple: it gets EACCES and fails instead of becoming a fresh grant.

**Fix.** When a replacement returns EACCES or ESRCH, retry as a fresh grant. Alternatively, give
the kernel's deadline a small margin.

#### L5 (pre-existing, made reachable a new way): a firmware lease followed by a provider replacement

**Sequence.**
1. The first lease is set by firmware (8 bpp without `lease_palette`, a refused head, ...).
2. A replacement binds and begins a provider with `present_previous=previous`, which is the
   **application** mode.
3. The return then retargets and leaves the provider begun, with `display_set` at -EBUSY.

**Parent comparison.** The probe on the parent sources ends in the same state: the parent's
firmware-lease return binds and begins the provider. So this is pre-existing. The new code adds
one more way in.

**Fix.** Capture the desktop `fb_device` at the delegated capture and use it as
`present_previous` for any provider begun during the session.

#### L6 (low): USER records and WM_DISPLAYCHANGE

- WM_DISPLAYCHANGE is sent only from CDS. Wine's DirectDraw SetDisplayMode/RestoreDisplayMode
  goes through ChangeDisplaySettingsEx and broadcasts it as well.
- The registry mode is cached once per process and is stale after a Display Properties change.
- ExA records its request but no return record; the early success for a short DEVMODEA records
  nothing after the request.
- A failed cross-thread handover (`SetForegroundWindow` refused) clears `cds_mode` while the
  old carrier keeps its active lease.

#### L7 (nits)

- `W32_DISPLAY_BLACK` (2) is a COMPOSE `first` value but shares 2 with `W32_DISPLAY_REVOKE` in
  the same header namespace. A name such as `W32_DISPLAY_COMPOSE_BLACK` would remove the ambiguity.
- `mode_programs` is a global delta. The GRANT/REVOKE `count` can include unrelated sets.
- A failed replacement calls `lease_perf_end` twice.
- `compose(BLACK)` clears the scanout twice: two full CPU clears per hold.
- The mixed-version case is safe only because kernel, desktop and user32 ship in one image. A new
  desktop on an old kernel gets EINVAL for every replacement and BLACK. Consider falling back to
  revoke plus a fresh grant on EINVAL.

---

#### Answers to the six review questions

1. **Kernel in-place replacement.**
   - Correct: authentication (the desktop is the caller, and PID, token and generation are
     re-checked under the lock after `compose(BLACK)`), the stale-tuple refusal (EACCES once
     `active=0`), and writer fencing (FRAME, DRM submissions, PALETTE and GAMMA return EAGAIN
     while blacked or transferring; in-flight frames or DAC loads get EBUSY).
   - Defects: the neutral scanout has the L1 hole. The restore target and the provider state
     break in H1, H2 and L5. A provider is left half-programmed or double-ended after a failure
     (H2).
   - Per family: Cirrus and SiS have no `publish` hook, so Win32 leases never retarget there.
     vesa, radeon2d, intel2d, i810, unichrome, neomagic, chipshiqv, s3trio64 and vmwaresvga have
     no mode provider and replace through firmware VBE (fine). Mach64, tdfx, Trident, ViRGE,
     Rage 128, Riva 128, i740, Matrox, Savage and nv2d use the new `set_mode` contract and are
     exposed to H2/H3.
2. **Grace.**
   - Correct: bounded (BLACK while already black is a no-op), not extendable by polls or repeated
     releases, expired by the kernel (`display_present.c:1081`) if the desktop hangs, and ended
     immediately by exit (kernel `process_exit`), a fault, another application's activation and
     the secure attention sequence.
   - Defects: hidden-drawable semantics and the regrant loop (M1); the deadline gap (L4).
   - A process cannot keep the lease after CDS(NULL) or RestoreDisplayMode beyond 1.5 s.
3. **USER.**
   - Correct: CDS_TEST and enumeration never lease (verified in the test and the code); the
     cross-thread carrier is activated before the old one is retired; WM_DISPLAYCHANGE carries
     LOWORD=width, HIWORD=height, wParam=bpp; ChangeDisplaySettingsA, ChangeDisplaySettingsW,
     ChangeDisplaySettingsExW and ChangeDisplaySettingsExA all record the call.
   - Defects: carrier reuse after a revoke (M3); records and broadcast gaps (L6).
4. **ABI.** The `abi_layout_test` rows for the BLACK and GRACE constants are present. The wire
   record is unchanged. The validator accepts a GRANT with a token only together with a
   generation, and a COMPOSE `first` up to 2. Shipping together is required; see L7.
5. **Tests.**
   - "Every new case rejects the parent" holds only at protocol level. On the parent, 6 of 7
     cases fail at the new BLACK control or the authenticated GRANT (`launch`, `menu-game`,
     `game-menu`, `exit`, `grace`: `suspended && display_present_active() && frame_black()`;
     `direct`: `a.result && !a.error`). Only `grow` discriminates behaviour.
   - The meaningful comparison is the `MODESEAM_PARENT_REPLAY` counts: 5→3, 2→1, 4→2 mode sets
     and 1→0 composes. They come from a synthetic provider where `set_mode==begin`; they are
     model counts, not boot 162 timings. Launch still makes three BIOS sets of about 0.9 s each
     on the trial machine, now black instead of showing the desktop.
   - The family matrix uses fixed geometry with mode-ID aliases for 19 of 22 families. Only the
     Savage, Mach64 and Matrox fixtures change dimensions.
   - No test covers H1, H2, H3, M3, M4, a hidden drawable with a visible dialog, or Alt+Tab-back CDS.
6. **Regressions.**
   - Display Properties and later leases: broken after H1.
   - Quake III: `vid_restart` into the desktop mode hits H1; the error console regressed (M1).
   - Half-Life 1.1.1.0 with 32-bit colour on the trial desktop hits H1.
   - DirectDraw games, including ddraw-640: the first lease and exit are unchanged; 16→8-bpp
     switches hit H3; CDS after a revoke hits M3. CiukiOS DirectDraw shows the cooperative
     window itself unless NOWINDOWCHANGES, so the hidden-at-grant case is unlikely.
   - DOS full screen: its own path is unchanged. It is blocked while `present_provider` is
     stranded (H1/H2).
   - fx-ptdesk lost-screen repair: unchanged. The pending-repaint supersede in
     `display_set_for_present` restores `awaiting_frame` on failure.

#### Process notes

- No `dev_diary/` entry yet. It is needed for the change and for the reversal of fx-deskfocus
  Decision 2 (M2).
- The codex report's statement "no owner decision is needed" does not hold, because of M2 and
  the change to hidden-window semantics (M1).

**Final verdict: DO NOT SHIP** (as committed). After H1–H3, M1 and M3 are fixed, with the host
cases listed above, plus a rerun of the family matrix, LeakSanitizer and the H1 reruns listed in
the codex report: **SHIP WITH FIXES**.


## Round 3

Research rechecked against Microsoft ChangeDisplaySettingsEx,
EnumDisplaySettings, WM_DISPLAYCHANGE, WM_ACTIVATEAPP and the DirectDraw
methods linked above, plus Wine 10.0 win32u/sysparams.c (separate registry
and current source modes; failed apply returns before broadcasting) and
ddraw/ddraw.c (restore ownership changes only after success). The local
Resource Kit wrkc24_3.htm:188,376 documents dynamic desktop changes;
wrkc12_1.htm:18 documents DirectDraw primary/offscreen memory access.

Decision: RETURN is an explicit kernel operation even after admission failed;
it must never capture/begin a fresh provider. A failed replacement retains
the previous application mode separately from its final desktop target.
Recover that mode before returning failure, and propagate its new framebuffer
generation through the desktop lease event. Clear the complete valid claimed
span before an end can restore the larger saved desktop scanout.

[EnumDisplaySettings](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enumdisplaysettingsa)
separates registry settings from current settings. Expose a read-only desktop
query using the existing display-info wire record: during a lease it reports
the saved desktop, otherwise the current desktop (including Display
Properties changes). USER queries this authority for registry enumeration
and NULL-restore broadcasts, avoiding a once-captured process cache.

M1 retains the lead-approved bounded 1500 ms hold for same-thread windows.
DirectDraw activation remains per GUI thread as in Round 2.


Round 3 host evidence: seven kernel cases reject 735de4145 at the saved
session, previous mode, generation or black-pixel assertions; the existing
USER registry API case also rejects its behaviour. Four setter/publication/
commit/firmware failures run through linked production USER, desktop,
kernel display/presenter and fbdev, retain the previous application, permit
a later mode request and exit, and reject the complete Round 2 sources.
All 22 family models and the existing desktop/presenter/display/GL-pattern
regressions passed. The ABI section passed 5524 target/native checks; the
API reference was regenerated. The generated log schema includes the new
recovery fields, and the production collection filter preserves all three
new/extended records. Exact commands/results and sandbox-deferred LSan/H1
reruns are in build/codex/modeseam-report.md (Round 3).
