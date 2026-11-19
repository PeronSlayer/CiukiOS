# fx-areas — complete the OS by area, proven on the trial machine (owner 2026-11-19 12:53)

Owner, after a morning of single-symptom fixes: "BASTA CON QUESTI FOTTUTI MICRO FIX". From now on work is organised by
AREA of docs/design/os-feature-inventory.md, not by symptom. Every row of the inventory is today at most
"done (host)"; none is "done (runtime)". The goal of each area lane is to bring every row of its area to
"done (runtime)" on the trial machine: the feature used as a user uses it, with real data, behaving like Windows 98.

Areas and lanes:
1. Desktop and shell (Start menu, icons, windows, Explorer/Files, taskbar/tray, acceleration): fx-iconaudit,
   fx-deskaccel, plus Explorer/Files in fx-area-shell.
2. Control Panel: fx-cpaudit.
3. Accessories and system programs (every program in Accessories and System Tools): fx-area-accessories.
4. Browser: fx-browser2-*, fx-nsresponsive.
5. 3D games and graphics (OpenGL, Direct3D, DirectDraw, mode changes, game input): fx-q3vid and successors.
6. DOS: fx-dosvideo and successors.
7. Installers and uninstall: fx-inst-* lanes.
8. Hardware (power, stand-by, USB, audio, volume, battery, network): fx-standby and successors.
Plus fx-area-selftest: the automated runtime proof.

Rules for every area lane:
- Start from the area's inventory rows; for each row list what a user does, check it on the production code path with
  real data, compare with Windows 98 (Resource Kit text in build/rskt), and fix EVERYTHING found in one pass (root
  causes, the whole class; upstream components ported whole, never hand-made subsets).
- Deliver a per-row table (before/after) in docs/validation/<lane>.md and update the inventory row status
  (done (host) only; done (runtime) is set by the lead from the self-test evidence).
- Add the row's runtime check to the self-test (fx-area-selftest owns the framework; lanes add their checks).
