# fx-q3lease: Quake III full-screen display lease refused (EINVAL) on the hardware after img44

- **Lead:** Claude.
- **Implementer:** Codex gpt-6.1-sol, effort xhigh.
- **Date:** 2026-11-13 16:30.
- **Base:** wt/beta-img44, the build installed on the owner's trial machine.
- **Deadline:** report by 18:30 CET.
- **Rules:**
  - follow AGENTS.md (driver method, research first, sources in docs/validation/fx-q3lease.md);
  - host tests that fail on the old code;
  - no commit, no QEMU, no image builds;
  - report in build/codex/fx-q3lease.md.

## Evidence

- **Log:** `/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/reports/q3lease-boot6.log`. It is private, so read it in place and never copy it into tracked files. The live netlog of the owner's machine after the img44 update.
- **What fx-q3gl43 fixed:**
  - Quake III Demo (pid 28) selects `[gl] path=render3d ... c=16 caps=7 width=640 height=480 depth=24 stencil=8`;
  - `wgl create` and `make-current` succeed (log lines ~2045-2049).
- **What still fails** (lines ~2055-2080):

```
[console] [win32] display request=refused pid=28 window=7 flags=2 size=640x480x16 error=-22 focus=3 requester=3 power=0 gate=0 menus=0 lease=0 holder=0
[user 89] [user32] display phase=lease hwnd=1034 size=640x480x16 result=-1 error=87 foreground=1034
[user 89] [user32] display phase=cds-lease hwnd=1034 size=640x480x16 result=-1 error=87 foreground=1034
... the same for hwnd 1035 ...
[user 89] [user32] display phase=cds-restore ...
[win32] load check=missing-dll module=Glide3X
```

  Quake III's ChangeDisplaySettings(640x480, 16 bpp, CDS_FULLSCREEN), issued while its windows exist (Static class windows hwnd 1034/1035, then the main window), is refused with EINVAL. Quake III then falls back to Glide. The game never reaches its menu.

## Task

1. Find which check refuses the request: the mode list, the bpp, the requester window, flags=2 or the focus/requester mismatch. Fix it so that Quake III's CDS_FULLSCREEN mode change and the GL lease succeed on the Savage. Follow what Windows 98 accepts:
   - ChangeDisplaySettings succeeds for any listed mode;
   - a 16 bpp mode with a 24-bit depth GL pixel format is normal on Savage, since the Savage4 driver handles 16 bpp colour with a 16 or 24 bit Z.
2. Cover it in the Win32 display, user32 and render3d host suites, with a Quake-III-like request sequence.
3. Report what the lead must check on the hardware.
