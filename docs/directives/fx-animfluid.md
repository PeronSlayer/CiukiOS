# fx-animfluid — window animations that carry the window, no desktop stalls, fast logon/screen loading (owner 2026-11-21 11:04)

Owner on the trial machine (image d44cde08, upd12l): "Le animazioni delle finestre laggano e soprattutto quando
chiudo la finestra non si smaterializza seguendo l'animazione e noto ancora dei lag nei caricamenti delle schermate
come quella di logon ecc". Area method (docs/directives/fx-areas.md), absolute fluidity rule (owner 2026-11-05:
Windows-98-class fluidity, verified against the trial machine's numbers, not QEMU). CiukiOS design language
(docs/design/ciukios-design-language.md): own visual design, Windows 98 only for behaviour. Model claude-opus-5-5,
effort high. Base wt/beta-img53L (bf5440595). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-animfluid. No commits, no QEMU,
no image builds (lead only; the lead verifies on the trial machine over SSH with the self-test and the netlog).

## Evidence (netlog legacy/local/physical/unknown/net/boot-000045/47/48-*.log, read in place, private)

- `[desktop] animate` records: open 11-18 frames 177-338 ms fps 53-64 but `frame_max_us` up to 44000 and
  `present_us` 52000-65000; close 8-20 frames up to 351 ms fps 50-59, present_us up to 65000; one open with
  frames=1 ms=48 fps=20 (no animation at all).
- Close today (docs/design/window-animations.md §8 table, apps/desktop/client.c desk_animate_close): outline bands
  zoom from the frame to the centre while the window stays "whole, with the bands over it, then gone in one frame"
  — the window itself never follows the animation. The owner wants the window to dematerialise along the
  animation.
- Boot 47: 43 × `[desktop] stall stage=idle worker=idle/idle no_frame_ms=500-1103 input_pending=0 work_pending=1
  wait=unknown|idle wallpaper_wait=mailbox-wait autoplay_wait=mailbox-wait folder_wait=mailbox-wait` — work pending
  and no frame for up to 1.1 s, repeatedly, on an idle desktop.
- `[desktop] turn-cost window_ms=2073 turns=49 busy_ms=341 render=220ms/49`: render dominates.
- Logon: `screen loading` → `session 1 running start_ms=4303`; the owner sees the logon and other screens load with
  visible lag.

## Work

1. **Animations carry the window.** Open, close, minimise, restore, maximise and sheets animate the window's own
   image (its composed surface) along the path — scale towards/from the target with a fade, the window gone at the
   last frame, nothing left behind or popping — in the CiukiOS design language (write the motion spec into
   window-animations.md: duration, easing, scale/alpha curve, what the bands become). Use the 2D engine for the
   per-frame scaling/blending where the adapter has it (Savage BCI stretch blit/alpha through the ported X.Org
   DDX/EXA paths, AGENTS.md driver rule 3 — no hand-made register programming) and an efficient CPU path
   elsewhere (VESA). Target on the trial machine: every frame ≤ 16.7 ms (60 Hz), no frame over 20 ms, 12-14
   frames per animation, never frames=1; prove it with figures the self-test reads (`frame_max_us`, per-frame
   present time) and record the T23 calibration in the design doc.
2. **No idle stalls.** Find what keeps `work_pending=1` with the worker idle and no frame (the wallpaper/AutoPlay/
   folder mailbox waits, a work item that never completes or re-queues itself) and fix the class; the stall
   record must not appear on an idle desktop. Audit render cost per turn (render=220 ms / 49 turns) for redundant
   full recomposes.
3. **Screens load at once.** Logon (welcome, loading, the transition to the desktop), lock screen, Shut Down
   screen, Control Panel/Files/Start menu first frames: measure each step from the existing records (add the
   missing ones: logon screen first frame, picture/wallpaper decode, font/glyph cache), remove serial waits and
   redundant decodes (cache decoded wallpaper/account pictures across logon→desktop), and draw progressively
   where a load is unavoidable. Compare with Windows 98 on the same class of hardware (logon dialog immediate).
4. Self-test: extend fx-area-selftest's animation/startup checks with these thresholds so the lead can verify on
   the trial machine (`ciuki-areatest start only=...`); host tests for the motion model, the stall cause and the
   caches; suites green (tests/host/desktop/test_desktop, test_v3, test_deskaccel, test_area_selftest, logon tests).
   docs/validation/fx-animfluid.md (before/after figures, sources) and report build/codex/fx-animfluid-report.md
   with what the lead must run on the trial machine.

## Owner clarification (11:08): "Intendevo animazioni e cambio schermata nel login"

Item 3 is first and central: the **logon screen's own animations and screen changes**. Today apps/logon has no
animation or transition at all (every change — welcome, account selection, password, "loading"/preparing, the hand-off
to the desktop, and back: log off, lock, Shut Down screens — is an abrupt redraw) and the changes lag. Design and
implement the logon's motion in the CiukiOS design language (crossfade/slide between screens, the account tile
selection, the progress while the session prepares, the logon→desktop hand-off as one continuous transition with the
desktop's first frame ready underneath, and the reverse for log off/lock/shut down), smooth at 60 Hz on the trial
machine with every frame ≤ 16.7 ms and immediate response to input, measured with new `[logon] transition ...
frames= ms= frame_max_us=` records the self-test checks. Window animations (item 1) and the idle stalls (item 2)
remain in scope after it.
