# fx-t29: img29 hardware trial (2D and 3D acceleration failed, DOS games not full screen and slow)

- **Written:** 2026-11-07 15:40 by the lead.
- **Evidence:**
  - hardware image `de346273…`, standard image `98eecb69…`, build `05b77bc37`;
  - log `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/de346273/LOGS/BOOT.LOG` (one boot, 11637 lines);
  - earlier trials: img25 `legacy/local/physical/0855c176/` (minimum probe qualified), img26 `legacy/local/physical/22238e8a/`.
- **Owner report:** "accelerazione grafica 2d e 3d fallita"; "i giochi dos non partono full screen e laggano".
- **Lanes:** each lane has its own worktree `/home/peronslayer/Desktop/CiukiOS-wt-fx-t29-<item>`, branched from `wt/beta-img29`. Read-only access to `legacy/local` is allowed for these logs; never copy them into tracked files. A defect found on hardware triggers an audit of its whole class.

## The recorded chain (BOOT.LOG)

1. Lines 156–294: the SuperSavage 2D engine initialises and passes its BCI self-test (`[accel] savage ready`).
2. Lines 300–345: the 3D probe passes the minimum phase, then the full-size phase index 4 ends `error=-5`: `[3d] fullsize result=refused ... reference=cd07bec5 hardware=283abec5 channel_error=3 depth_error=0`.
3. Line 349–350: `probe result=failed reason=engine_probe ... status=07c00000` and `engine_hang gate=fullsize ... reset=failed reset_error=-5 minimum=disabled scope=boot recovery=render3d_fault`. The minimum path is disabled although it passed (lines 397–399 `minimum_result ... failures=00`).
4. Line 459, right after the desktop's input-compositor worker starts: `[accel] savage quarantined reason=render3d_deadline phase=draw ops=148 writes=1 status=07c00000`, `stop_reset error=-5`, `lockup cpu=software ... accel2d=off scope=boot`, `recover ... result=refused reason=stop_refused`. 2D acceleration is gone for the boot.
5. Lines 680–684: `[3d] stop_failed reason=device-lost`, `[display] revoke_failed step=accel-stop driver=s3savage error=-5 continuation=abandon`, `savage quarantined reason=stop_failed`.
6. Every DOS full-screen request after that: `[display] native_supersavage phase=claim result=-22 stage=claims`, `[accel] recover trigger=mode_change ... reason=lockup`, `[display] fullscreen=0 continuation=windowed error=-22`, `[dosvm] fullscreen_refused ... continuation=windowed` (lines 674–792 and later).
7. The windowed DOS sessions then run with CPU composition: `[desktop] accel fills=0 copies=0 ... present_us=290000` for 47 frames (line 1041).

## Items

1. **`3d`** (Claude Opus agent).
   - Find why the full-size phase index 4 differs from the reference (`channel_error=3`, colour only, depth exact) and why that refusal is classified as an engine hang whose reset fails, leaving the engine at `status=07c00000` instead of the idle `07e00000`.
   - Find who submitted 3D work (`render3d_deadline phase=draw ops=148`) after the probe had disabled 3D for the boot. After a 3D refusal no client may reach the engine; check every render3d submission path for the same class.
   - Fix at the source, following the vendor and X.Org/Mesa savage sequences the probe already cites (`[3d] probe phase=sequence`). Decisions 2026-11-07-01 stay binding: a full-size failure never removes a qualified minimum path; a real engine block is cleared with the vendor reset and charged to 3D, never to 2D.
   - A 3D fault must not switch 2D acceleration off when the 2D engine still passes its own idle check and self-test.
   - Host regressions using the recorded register values and pixel words.
2. **`disp`** (Claude Opus agent).
   - A locked-up or quarantined accelerator must never refuse a mode change. Windows 98 falls back to the standard VGA/VESA path when the display driver fails; CiukiOS refuses the claim (`native_supersavage phase=claim result=-22`) and every DOS full-screen request becomes windowed.
   - Make DOS full screen work with the accelerator quarantined: mode set through the native driver without the accel engine, or through VBE/VGA, with the scanout and cursor restored on return to the desktop.
   - Measure and remove the windowed DOS lag with CPU composition (line 1041 and the `[desktop] first-stats` lines): the DOS window must keep the frame rate of img25 class with acceleration off.
   - Audit every display client that depends on accel state for a mode change (DOS full screen, DirectDraw exclusive mode, 3D full screen, display properties).
   - Host regressions reproducing the recorded refusal sequence.

Both lanes report under `build/codex/fx-t29-<item>.md` in their worktree, with the evidence they used and the host tests run.
