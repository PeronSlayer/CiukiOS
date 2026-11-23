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

## Lead decisions on round 1 (2026-11-21 12:10) — round 2: finish items 1, 2 and 3

Round 1 is committed and merged (f66a717ae on wt/beta-img53L c7a0faa45); logon suites 42 OK in the lead's tree
including the i686 link.
1. Logon → desktop hand-off: option (a) — the desktop reveals its ready first frame in strips over ~200 ms at 60 Hz,
   rising like the logon's forward drift (no hard cut, no added logon time); the reverse (log off/lock) keeps the
   session-end card continuity you implemented.
2. Window animations (item 1): the window's own image is SCALED along the path by the 2D engine's stretch blit
   where the adapter has one (Savage: copy the sequence from xf86-video-savage / the Linux savage DRM, AGENTS.md
   driver rules 2-3; record the source lines), every frame at 60 Hz; the alpha fade is applied by the CPU only
   once the remaining area makes it cheap (the window visibly shrinks and fades out at the end, gone at the last
   frame); adapters without a stretch engine (VESA) scale a cached reduced snapshot on the CPU within the frame
   budget. Open/restore/maximise are the same motion reversed. No outline bands left. Prove frame times with the
   T23 cost model and self-test figures as you did for the logon.
3. Then the rest of item 2 (the two session-start stalls, the render-cost audit 220 ms / 49 turns) and item 3
   beyond the logon (Control Panel, Files, Start menu first frames, wallpaper/account picture decode records and
   caching). Report when all three items are complete.

## Trial-machine evidence (upd12m bc230d58, boot 52, 2026-11-21 16:20) — account for it before reporting

- `core.logon_motion` FAIL `logon_frames_low`: `[logon] transition kind=show from=console to=loading/list frames=2
  ms=172 frame_max_us=172000 cost_max_us=111000 damage_px_max=15048 first_us=755001` — one frame costs 111 ms on the
  T23 for 15 k damaged pixels; the first frame arrives after 755 ms. The host cost model does not predict this:
  find what the real first transition frame does (font/glyph load, decode, a full-screen compose or a blocking call)
  and fix it so the hardware figures meet the thresholds.
- Window animation open: `frames=12 ms=201 fps=59 frame_max_us=18000 present_us=26000 hold_us=52000` (better than
  44000 before, still over 16.7 ms).
- Idle stalls still present: `[desktop] stall stage=idle worker=idle/idle no_frame_ms=553|1085 work_pending=1
  wallpaper_wait=mailbox-wait autoplay_wait=mailbox-wait folder_wait=mailbox-wait`.
- `turn-cost window_ms=2088 turns=78 busy_ms=405 render=198ms/78`. AutoPlay first-frame process_ms=1364.

## Lead decisions on round 2 (2026-11-21 17:29) — round 3: finish everything

Round 2 is committed (81797d53d) and merged in wt/beta-img53L. Owner rule: nothing half-done.
0. **Hardware first**: the "Trial-machine evidence (upd12m ...)" section above was not addressed. `core.logon_motion`
   FAILS on the T23 (frames=2, one frame 111 ms for 15 k px, first frame 755 ms) while the host model passes: find
   what the real first transition frame does on the machine and fix it; make the cost model reproduce it first.
1. Large windows (decision 1): do not accept "no moving image". Restore the scene behind with the 2D engine — keep
   the scene without the window in offscreen VRAM and copy it back with the BCI screen-to-screen BitBlt through the
   ported DDX/EXA copy path (xf86-video-savage savage_exa.c / savage_accel.c; driver rules 2-3, record the source
   lines) — so the CPU only uploads the scaled window image; re-measure the per-frame limit on the T23 model. If a
   maximised 1024x768 window still cannot fit, write in window-animations.md the design of a 3D-engine path
   (window image as a texture, scaled/faded quads through the ported Mesa/DRM savage, as a GL compositor does) and
   report it; the lead opens it as its own directive.
2. Decision 2 accepted (dragging across a closing window: four 20-22 ms frames).
3. Image above all windows while it moves: accepted (Windows 98's zoom rectangles also draw on top). Maximise
   upscaling: filter it (bilinear, or 2x2 box on the reduced copy) if it fits the budget, blocky only if it does not
   (say which). Ctrl+Alt+Del back to the desktop as a cut: accepted (Windows cuts too).
4. Remove the whole-taskbar repaint on every Start menu open/close. Thresholds: Start menu 100 ms; Files and Control
   Panel first frame 500 ms (not 1000: Files measured 937 ms on the machine) — fix Files' 362 ms widget setup to get
   there. Check the response-time source on the web (Nielsen, "Response Times: The 3 Important Limits",
   nngroup.com) and record the link; no sources quoted from memory.
5. "Not done" items are in scope now: the 2.6 s first Start-menu scan (show the menu at once with the entries already
   known and fill the rest progressively; revisit the menu-hold design with this goal), progressive drawing where a
   load is unavoidable, a shared account-picture cache across logon → desktop.
6. Suites green, docs/validation/fx-animfluid.md before/after, report with the T23 checks.

## Lead decisions on round 3 (2026-11-21 21:41) — round 4

Round 3 committed (0ed6d7e58). Owner rule: nothing half-done; the owner's complaint was exactly the window that
"non si smaterializza seguendo l'animazione".
1. Large windows (800x600 and up) close/minimise: implement §13.2 now in this lane — write-combined mapping of the
   off-screen video memory (PAT/MTRR write-combining as Linux's ioremap_wc / Windows' WC framebuffer mapping; the
   kernel service under the display-owner model, audited like the other mappings) and the compositor change that keeps
   the scene behind in VRAM and restores it with the BCI BitBlt; prove every frame on the T23 model and add the frame
   records the self-test reads.
2. The 3D path for maximised windows (§13.4): the lead opens it as its own directive after this round merges.
3. Bilinear maximise: keep it (19 frames is fine).
4. Control Panel: move the ~300 ms of setup loads after the first frame now (Windows shows the Control Panel window
   and fills the applets progressively), using the startup-detail record to order them.
5. Files: judge the 500 ms on warm starts; record cold starts separately and reduce what CiukiOS controls there too.
6. Account-picture cache not needed: confirmed.
7. AutoPlay's first prompt at session start (1.36 s on boot 52): bring it under the same 500 ms rule.
8. Suites green, report with the trial-machine checks.

## Lead decisions on round 4 (2026-11-22 02:44) — round 5

Round 4 committed (9d1c09aff) and merged in wt/beta-img53L; this worktree is fast-forwarded to it. A sibling lane
fx-anim3d now builds the 3D-engine path for maximised windows (§13.4): keep the compositor's backend interface stable
and coordinate through the report.
1. Trial evidence on boot 57 not addressed yet — fix both now: the logon→desktop reveal ran only 3 frames of up to
   137 ms (find what each reveal frame costs on the machine: the desktop's first frame not ready under it, a full
   recompose per strip, the present path) and window opens hit the 250 ms wait limit then took commits of 75-111 ms
   (find what a commit does on the machine that the model misses: the model under-counts RAM copies by half — correct
   the model first). Then decide the 250 ms limit from the corrected model.
2. Large closes starting at half size: accepted until the 3D path lands.
3. First-frame records stop at the first presented frame of the window's content (the animation's first frame), not the
   end of the ~200 ms animation. No AutoPlay hold beyond the shell being ready (Windows shows the prompt when the media
   arrives). Per-page Control Panel loads only if the machine still shows a slow step. The two remaining multi-read
   registry callers use the read-group too. reg_hold/reg_release stay in the public SDK header, documented.
4. Remove vmm_replace_framebuffer_extent (no caller).
5. Suites green (test_cpaudit's stale pin belongs to fx-suitereds), report with the trial checks.
