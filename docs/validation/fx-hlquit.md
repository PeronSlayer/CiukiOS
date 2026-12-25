# fx-hlquit — Half-Life's GDI menu and dialogs over the game, quit dialog, sprites (trial upd13m)

Directive `docs/directives/fx-hlquit.md` (2026-12-06 13:00, Round 2 15:07). Worktree `wt/hlquit` from
`wt/upd13m` 602c10d73; round 1 is commit 24065cf52, round 2 is on top of it. Written 2026-12-06 15:21 CET.
Host evidence only: no image, no QEMU, no trial run yet. Evidence read in place (private, never copied):
`legacy/local/physical/unknown/net/boot-000137-3b966605-4410cc67ac3935c1.log` (upd13m, boot 137, hl.exe pid 28);
only CiukiOS record names and line numbers are quoted. Full lane reports: `build/codex/hlquit-report.md`
(rounds 1 and 2) and `build/codex/hlquit-research-win98.md` (source quotes).

## 1. Sources

| Source | What it settles |
| --- | --- |
| Microsoft Learn, `ChangeDisplaySettingsA` (https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa); Win95/98-era copies (https://techshelps.github.io/Win32/html/g3mouy.htm, https://techshelps.github.io/MSDN/GDI/devdoc/live/pdgrmm/devcons_7gz7.htm) | the mode changes dynamically; `CDS_UPDATEREGISTRY` also writes it to the registry; `CDS_FULLSCREEN`: "The mode is temporary in nature"; `WM_DISPLAYCHANGE` is sent to all applications; `lpDevMode` NULL returns to the registry mode |
| R. Chen, "What does it mean when a display change is temporary?", 2008-01-04 (https://devblogs.microsoft.com/oldnewthing/20080104-00/?p=23923) | permanent change: "the window manager will reposition windows and Explorer will reposition desktop icons"; temporary change: "the window manager and Explorer won't reposition anything"; the wrong case: "all your open windows and your desktop icons have been squished into the corner of the screen" |
| Windows 98 Resource Kit (`build/rskt`): `wrkc24_3.htm` (display features), `wrkc31_1.htm` (registry) | resolution changes without restarting where the driver supports it; "the Display option in Control Panel stores per-configuration information about display resolution changes" in the registry: Display Properties is the permanent (registry) path |
| Win95 DDK, "Enabling and Disabling the Physical Device" (https://techshelps.github.io/MSDN/WIN95DDK/HTML/S27CD.HTM), "Multiple-Resolution Drivers" (S27F0.HTM) | a dynamic mode change rebuilds the PDEVICE; GDI keeps drawing on the primary at the new size |
| DirectDraw `FlipToGDISurface`, `GetGDISurface`, `SetCooperativeLevel`, `SetDisplayMode` (Microsoft Learn, DirectX 5 mirrors) | GDI dialogs over an exclusive-mode program are drawn on the primary; an exclusive mode is the program's, restored when it releases the display |
| Wine 10.0 `dlls/win32u/sysparams.c` 3822-3926 | the desktop window takes the new mode's size; other windows are not moved for a fullscreen change |

## 2. Causes and fixes

### Round 1 (commit 24065cf52)

1. **Quit dialog never shown (`lease-compose-stall ... size=1024x768 fb=640x480 ... poll=read poll_error=9`, lines
   44226-44344).** The kernel's file-syscall dispatcher answered `read()` of the desktop's display descriptor with
   EBADF, so `display_poll` never learnt a mode change and the composition surface stayed 1024x768 over a 640x480
   lease. Fix: `src/kernel/proc/syscalls_file.c` sends that read to the desktop descriptor layer.
2. **error=11 (line 44193).** The launcher's own `#32770` dialog paused its own CDS lease and USER's frame was then
   refused. Fix: `apps/desktop/client.c` `lease_holder_presents`: a dialog of the same process and GUI thread on a
   plain-GDI CDS lease stays with USER's presenter (Windows: GDI draws it on the primary).
3. **error=16 (line 10408):** transient serialisation of GDI against the program's own GL frame; retried by design.
4. **Menu flashing:** the kernel no longer clears a visible primary created after frames were shown
   (`display_present.c`, record `start=kept`), and USER fills black only what no window covers (`user32/display.c`).
5. **Sprites:** no cause in CiukiOS proven; the fx-glfast command stream is byte-identical before and after for
   HL's sprite sequence. Nothing changed.

### Round 2 (independent review, SHIP WITH FIXES)

1. **A game's temporary mode squeezed the session's windows for good (finding 1).** Fix 1 above revived
   `display_poll` past its first read on hardware, and with it `desk_display_relayout` on every composition over a
   lease of another size: every resizable window was shrunk and moved into the game's screen, every client got a
   re-layout CONFIGURE, the icons were laid out (and auto-arranged positions saved) for the game's mode, and at the
   end only maximised windows grew back. Fix (Windows model, section 1):
   - `apps/desktop/client.c` `desk_display_temporary` (2853): a mode is temporary while a program holds the display
     (any lease state: CDS, DirectDraw exclusive, GL full screen) or a DOS session is full screen;
   - `desk_display_resize` (2869): a temporary mode resizes only the drawing surface (render caches, size, pointer
     clamp, drag cancel, wallpaper and background, full damage) and keeps the session's size in
     `layout_w/layout_h` (`desktop.h` 1636); windows, restore rectangles, maximised and collapsed states, icons and
     saved icon positions stay as they were, and no CONFIGURE is sent. The return to the session's size ends it
     with nothing to undo. A permanent change re-lays out as before; a permanent change while a temporary mode is
     in force (the program's mode ends in another one) re-lays out from the session's own geometry;
   - `apps/desktop/desktop.c` `display_poll` (2506, 2530): uses it; the poll step names the outcome
     (`resized`, `resized-temporary`, `resized-restored`).
2. **The revived poll paths (finding 2).**
   - A temporary mode no longer acknowledges a pending Display Properties or boot-time request
     (`display_pending` is left alone, `desktop.c` 2506-2536). Before, a game's lease adopted first could make
     `desk_display_frame_commit` answer the applet with the game's mode or save the game's mode as the owner's
     preference (`desk_display_start_recover`).
   - The 128-mode inventory copy on every composed turn is gone: with the change counter unchanged, a
     framebuffer query (the one every composed frame already makes) shows whether the surface follows the mode;
     only a mismatch, a new generation or a refusal reads the inventory (`desktop.c` 2475). The stall record
     gained `poll_cached=` (turns answered that way).
   - Display Properties (keep, revert, kernel rollback), the saved boot mode and the `regenerated` path after a
     game or DOS full screen are host-tested through the production `display_poll` (section 3).

## 3. Host tests (round 2)

`tests/host/desktop/leasecompose_test.h` `test_hlquit_geometry` (run by `test_desktop.py test_shell_launcher`,
binary `--leasecompose`), production `display_poll`, `desk_display_frame_commit`, `desk_display_reply`, against
the kernel model of fx-leasecompose:

| Case | Proves | With round 1 behaviour |
| --- | --- | --- |
| temporary mode 640x480x16, 640x480x8, 1280x1024x16 | session of a resizable 900x650 window at (100,60) and a maximised window: frames, restore rectangles, maximised state, resize serials, icon boxes and saved positions identical during the composition and after the lease ends; no CONFIGURE; the inventory read once (`queries<=2`) while `poll_cached` grows; nothing acknowledged | window 900x650 → 540x389, `layout=0x0`, `queries=20` in 2 s, `pending=273` (assertion, exit 134) |
| Display Properties | 640x480 keep: relayout, CONFIGURE, maximised refit, applet answered 0 with the first frame; revert to 1024x768: relayout back, answered 0; unconfirmed change rolled back by the kernel: `regenerated`, answered EIO | unchanged behaviour (must keep passing) |
| saved boot mode | `display_start` applies the saved 640x480; adopted and acknowledged by its first frame, no notice; with a game's 800x600 lease composed first: no acknowledgement, preference and `display_start_mode` kept, then acknowledged when the saved mode is in force | the game's mode would be acknowledged (pending set by the temporary adoption) |
| regenerated | game at 1024x768x16 ends: `regenerated`, new generation adopted, full frame, geometry unchanged; DOS full screen refused then visible at 640x480 (temporary), back to 1024x768 restored | — |
| temporary then permanent | a lease that ends in 800x600: relayout from the 1024x768 geometry | — |

## 4. Decisions

- Temporary = a program holds the display or DOS is full screen; permanent = everything else (Display Properties,
  boot mode, kernel rollback). This follows the Windows split between `CDS_UPDATEREGISTRY`/Control Panel and
  `CDS_FULLSCREEN`/DirectDraw exclusive modes.
- Session windows outside a smaller temporary surface are clipped, not moved (Windows: "won't reposition
  anything"); windows created during the temporary mode are placed in it.
- Round 1 decisions stand (no coalescing of `CDS(NULL)` with the next CDS; sprites unchanged without a cause).
  The Savage mode-set (897 ms) and restore (468 ms) latency is a separate lane.

## 5. Trial-machine checks

1. Half-Life: click Quit in the menu: the dialog shows; no `present_lease=compose pid=<hl>` for it, no
   `gdi-refused-partial ... error=11`, no `lease-compose-stall ... poll=read`.
2. Menu: `[display] present2d primary ... start=kept` after the menu's first frames; no black steps.
3. Before starting a game, open Explorer and WordPad at about 900x650, not maximised, and one maximised window.
   Play Half-Life (640x480x16 menu) and Worms Armageddon (640x480x8), open a dialog over each, quit: every window
   is back at its size and place, icons unchanged. A composition over the lease shows
   `poll=resized-temporary` in any stall record; the return shows no window re-layout.
4. Display Properties: change to 800x600, Keep: windows re-laid out, the applet confirms. Change again, Revert
   (or let the timeout roll back): back to 1024x768, the applet reports the revert.
5. Boot with a saved non-default mode (set in Display Properties, restart): the desktop comes up in it, no
   "could not use your saved display settings" notice.
6. Return to the desktop from Quake III, Worms, Half-Life and DOS full screen: the desktop repaints whole at once.
7. During a composition over a game, `[desktop] turn-cost` shows no per-turn cost growth; a stall record, if any,
   shows `poll_cached=` growing rather than repeated inventory reads.

## 6. Remaining gaps

- No trial evidence; the paths of section 2 run on hardware for the first time with this image.
- The independent review's finding 3 (kept primary may hold the desktop's last composition, as the existing seed
  does) and finding 4 (the dispatch test stubs the desktop layer's authorisation) are informational and unchanged.
- Sprites: cause not identified; owner description or video needed.
