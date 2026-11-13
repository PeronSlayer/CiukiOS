# fx-gldemo: Graphics Demo (TinyGL on render3d) lags heavily on the hardware

- **Lead:** Claude.
- **Implementer:** Codex gpt-6.1-sol.
- **Date:** 2026-11-13 10:30.
- **Context:** the owner's real-hardware trial of image img43 (hardware image 7b994efd, build c6c49fba5). The owner's directive: stability and fluidity.
- **Evidence:** private logs, read in place and never copied into tracked files:
  - `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/7b994efd/boot1-1015.txt`: first session, 27,203 lines. It is a ring file: the newest records end at line 9667, followed by a line of dots and then the oldest records.
  - `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/7b994efd/net/boot-unknown-none-273dc51d76fa504d.log`: second session, streamed live by netlog.
  - `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/7b994efd/net/boot-000003-*.log`: third session, the current one.
- **Driver method:** follow AGENTS.md "Driver method". Trust the hardware as Windows 98 and Linux do, and copy working sequences, recording their sources.
- **Rules:**
  - Work only in this worktree.
  - Do not commit. Do not run QEMU or image builds.
  - Add host tests that fail on the old code.
  - Write `docs/validation/fx-gldemo.md` and the report `build/codex/fx-gldemo.md`.
- **Deadline:** report by 2026-11-13 13:00 CET.

## Problem

The owner reports: "I started the Graphics Demo and OpenGL lags a lot there too".

What the first-session log shows:
- `gfxdemo` pid 45 (line 6701 on): `renderer=TinyGL ... engine=ciuki-gl policy=Automatic fullscreen=0`;
- it selects `[gl] path=render3d phase=select reason=qualified c=1 caps=0 width=640 height=480 depth=16 stencil=0`.
- In the same boot, Quake III's selection reports `caps=7`.

## Task

1. From that session's `[gl]`, `[3d] runtime`, `render3d`, `[win32]`/`[deskui]` present and `[cpu]` records, find where the frame time goes:
   - `caps=0` may mean the hardware path renders nothing natively and falls back per primitive;
   - or the frame transfer and present (download, copy to the window) dominates;
   - or the windowed path does a full readback each frame.
2. Fix it so that the windowed GL demo is smooth on the Savage:
   - hardware-rasterised with one blit per frame where the target allows it;
   - otherwise a fast software path with no per-frame round trips.
3. Record frame-time figures on the host model before and after.
