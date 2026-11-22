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

## Lead decisions on round 1 (2026-11-22 08:33) — round 2

Round 1 committed on wt/anim3d (fab2e90c5).
0. FIRST: the lead has started `git merge wt/beta-img53L` (the integration, with fx-q3cpu rounds 3-7, fx-sshchk,
   fx-suitereds, fx-redswin32, fx-animfluid round 5 and others) in this worktree; five files are in conflict:
   src/kernel/include/ciuki/abi.h, tests/host/abi_layout_test.c, docs/developer-api.md (generated: regenerate it with
   scripts/gen_api_reference.py after abi.h), docs/design/window-animations.md, tests/host/desktop/deskaccel_test.c.
   Keep every record and constant of both sides; if a value of yours collides with one the integration added since
   (DRM kinds such as CONTROL_REF 10 and its 16/28-byte records, tokens, opcodes), move yours to the next free value
   and say so; one field per line in abi.h with its abi_layout rows; run the ABI section. Do not commit (the lead
   commits the merge).
1. Write-combined texture uploads: yes, as Linux maps them (AGP aperture / VRAM WC through the Savage 3D owner, under
   the display-owner model), with host tests; target: a maximised window starts moving within ~30 ms of the click.
2. 800x600 windows take the 3D path (full size) once the WC upload keeps the start short; keep the round-4 path only
   when the measured upload would delay the start beyond one or two frames (calibrated per machine).
3. Fade blended by the CPU: accepted while it fits the budget.
4. Keep the kernel's "no stale bytes" rule: zero-fill the desktop client's heap like every other client (measure the
   cost; if it matters, zero lazily at allocation as Linux's TTM does), no exception.
5. Measure the desktop's size and build time with static Mesa (Savage only) and report them.
6. Calibration once a session: accepted.
7. Opening kinds of maximised windows (open, restore, maximise) take the 3D path too, the same motion reversed.
8. Suites green, report with the trial checks.

## Lead decisions on round 2 (2026-11-22 11:32) — round 3

Round 2 committed (684f9ff84) and merged in wt/beta-img53L.
1. A maximised window's close starting 205 ms after the click is too late (the owner's complaint is exactly the close):
   do both — let 3D frames run asynchronously with one frame in flight (as a GL compositor's swap with a fence), and
   build the scene behind the focused large window ahead of time during idle turns (invalidated by damage), so the
   close starts within two refreshes; prove it on the T23 model.
2. Zero the planes lazily too (front, back, depth), page by page on first use as Linux TTM does, for the desktop's client
   and for games (one rule for every client), so 800x600 windows can take the 3D path when the calibration allows.
3. A 3D maximise growing the new content from the old frame: accepted.
4. Write-combined range over the whole 3D heap for every Mesa client (Quake III's uploads too): accepted; record the
   Quake III texture-upload time before/after in the model.
5. The desktop growing to ~4.7 MB of code with the static Mesa: accepted for now; report the real size from
   build_desktop.py.
6. Suites green, report with the trial checks.

## Integration note (2026-11-22 13:18)

The canonical build refused libdeskui programs with undefined weak symbols (desk_anim3d_owned, _frame, _carried, _rate_ps,
_reserve_ns): the SDK checker (sdk/tests/check_sdk.py) forbids undefined weak references. The lead replaced the eight
`extern ... __attribute__((weak))` declarations in apps/desktop/compositor.c by empty weak definitions (integration commit
after 23ac5d76e); anim3d.c's strong definitions still win in the desktop. Do the same for any new hook you add (never an
undefined weak reference in code libdeskui programs link), and expect that change when your round merges.
