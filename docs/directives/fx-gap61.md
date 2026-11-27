# fx-gap61 — complete every partial and missing row of the OS feature inventory (owner 2026-11-19 13:16)

Owner: "put those 61 items to work now". Source: docs/design/os-feature-inventory.md rows with status partial or
missing (count on 2026-11-19: 43 partial, 18 missing; plus the F7 GPU family rows). Method: docs/directives/fx-areas.md
(work by area, everything in one pass, real data, Windows 98 behaviour, upstream components ported whole, rows brought
to done (host) with the runtime check added to fx-area-selftest). Each lane owns one group:

- G1 w32core — W32-2, W32-3 (all rows), W32-4, MM-10, CD-3, CD-8, CD-9: the Win32 personality's kernel32/user32/gdi32/
  advapi32, shell32/comctl32/comdlg32/ole32/riched20/shlwapi, multimedia and DirectX gaps listed in each row's notes.
- G2 network — NW-1, NW-6, NW-9, NW-10, NW-11, NW-12, NW-13, SS-2 (NW-8 browser is the browser lanes').
- G3 accessories rows — AX-2, AX-3, AX-8, AX-12, AX-14, AX-17, HP-5, SY-13 (coordinate with fx-area-accessories).
- G4 dosmode — DOS-9 (CiukiDOS mode: Windows unloads, real-mode session with its own CONFIG.SYS/AUTOEXEC.BAT, "Restart
  in CiukiDOS mode"; UI says CiukiDOS mode, never MS-DOS mode).
- G5 gpufamilies — the F7 3D rows (i810/815, Intel gen2, Rage 128, Radeon R100/R200, Matrox G, Mach64, 3dfx, SiS300,
  Unichrome, VMware SVGA3D, NVIDIA): AGENTS.md driver method rule 3 — the complete Mesa driver and Linux DRM module of
  each family ported whole on the shared core built for the Savage; no state-by-state reimplementation.
- G6 formats — XF-1..XF-6 (COREHEADER/RLE BMP, extended ICO/CUR, MIDI type 2, wider AVI layouts, REGEDIT4/.reg and
  System.dat/User.dat interchange, a ZIP reader for installers) from upstream code (Wine, libzip/minizip) where it exists.
- G7 installers — W32-5, W32-11 (continue the fx-inst-* lanes' open items).
Rows marked "Excluded by existing scope decision" (BT-15, SS-6, WM-19, DT-10, ST-13, NW-14, CP-22, AX-13, SY-14) wait
for the owner's confirmation and are not started.
Each lane: per-row table before/after in docs/validation/fx-gap61-<group>.md, report build/codex/fx-gap61-<group>-report.md.
