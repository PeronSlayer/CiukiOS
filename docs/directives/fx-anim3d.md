# fx-anim3d — window animations of maximised windows through the 3D engine (2026-11-22 02:45)

Owner, 2026-11-21: "quando chiudo la finestra non si smaterializza seguendo l'animazione". fx-animfluid (rounds 1-4,
merged in wt/beta-img53L f941f7df6) made open/close/minimise/restore carry the window's own image with a CPU path and,
for large windows, an off-screen VRAM scene restored by the Savage BCI BitBlt (docs/design/window-animations.md §12-13).
A maximised 1024x768 window still cannot move within a 60 Hz refresh on the trial machine; §13.4 designs the 3D path:
the window image as a texture, drawn as a scaled/faded quad by the 3D engine, as a GL compositor does.
Model claude-opus-5-5, effort xhigh. Base wt/beta-img53L (f941f7df6). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-anim3d.
No commits, no QEMU, no image builds. Sibling lane fx-animfluid (round 5: logon reveal, open commits) works in the same
compositor: add the 3D path behind the compositor's backend interface, coordinate through the report.

1. Implement §13.4 on the ported driver stack only (AGENTS.md driver rule 3): the 3D work goes through the ported Mesa
   savage driver and its Linux DRM (the same path Quake III uses, with its leases, fences and quarantine), never by hand
   programming of the Savage 3D registers. The desktop gets a display-owner-safe GL context (or the DRM directly, as
   a compositor on Linux would) for the animation only; the texture upload of the window image (AGP or VRAM), the
   per-frame quad with scale and alpha, the scene behind kept as in round 4. The path is used only when the adapter's
   3D is qualified and not leased to a game; otherwise the round-4 path. Every frame within 16.7 ms on the T23 model,
   no frame over 20 ms, the window gone at the last frame.
2. Records: extend `[desktop] animate` with the path used (cpu/blit/3d), texture upload time, per-frame GPU time; the
   self-test thresholds apply to maximised windows too.
3. Safety: a 3D fault or hang during an animation falls back to the round-4 path for the rest of the session (the
   existing quarantine), never blocks the desktop; the lease rules for games are unchanged.
4. Host tests with the real Mesa savage replay (the WGL/Q3 replay infrastructure) for the animation draw stream,
   suites green (desktop, window model, deskaccel, render3d cases touched, mesa savage), docs (window-animations.md
   §13.4 → implemented, docs/validation/fx-anim3d.md), report build/codex/fx-anim3d-report.md with the trial checks.
