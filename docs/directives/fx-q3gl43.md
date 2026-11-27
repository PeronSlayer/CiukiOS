# fx-q3gl43: Quake III OpenGL start failure and display-lease EBUSY on the hardware

- **Lead:** Claude. **Implementer:** Codex gpt-6.1-sol. **Date:** 2026-11-13 09:25.
- **Owner trial 2026-11-13** on the real-hardware target (image img43, hardware image 7b994efd, build c6c49fba5). The owner's directive: improvements in stability and fluidity.
- **Evidence:** the full boot log of that trial, a private file that may be read in place but never copied into tracked files: `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/7b994efd/boot-log-0913.txt` (18,193 lines). It includes the self-test boot.
- **Driver method:** follow AGENTS.md "Driver method": trust the hardware as Windows 98 and Linux do, and copy working sequences (Linux/Mesa/X.Org, with file and version recorded). No pixel-exact oracle gates.
- **Rules:**
  - Work only in this worktree. Do not commit. Do not run QEMU or image builds.
  - Write host tests that fail on the old code.
  - Record sources and decisions in `docs/validation/fx-q3gl43.md`.
  - Report in `build/codex/fx-q3gl43.md`: findings with the log line numbers, changes, tests and results, and what the lead must check on hardware.
- **Deadline:** report by 2026-11-13 13:00 CET. The lead builds the next image right after and sends it to the hardware over SSH.

## Problem

The owner reports: "Quake 3 did not start, it gave an OpenGL error".

What the log shows:
- `quake3.exe` (pid 23, log lines 5624-6400):
  - it selects the hardware path `[gl] path=render3d phase=select reason=qualified c=16 caps=7 width=640 height=480 depth=24 stencil=8`;
  - about one second later it tries `Glide3X` (missing DLL), which is Quake III's fallback after OpenGL initialisation fails;
  - it opens its error console and exits normally (6399).
- The 3D probe is qualified twice (lines 386 and the second qualification before Quake III).
- The self-test in the same boot fails with EBUSY on the mode switches:
  - `display.fs_640x480x8 status=fail ... provider=none result=1 refusal=-16`;
  - `display.win32_mode status=fail mode=0x112 desktop_mode=0x118 result=-16 suspend=-16`;
  - also `[display] fullscreen=0 continuation=windowed error=-16` at line 529;
  - and `native_supersavage ... refusal=active-lcd` (lines 538-540, 811-813, 943-945).
- On the QEMU profile these checks pass.

## Task

1. Find why the display lease and mode set (`w32_user_display_lease`, `display_present`, the fullscreen grant, the fbdev mode set) return EBUSY on this machine.
   - Find who holds the display or engine, and why the suspend fails.
   - Find what Quake III's OpenGL path (opengl32 provider, render3d target, display lease for 640x480) does next after `phase=select`.
2. Fix the cause the way Windows 98 and the X.Org savage driver would handle it, including the LCD-panel case (SuperSavage `active-lcd`).
3. Add records where the failure path is silent, so that the next trial shows it.
