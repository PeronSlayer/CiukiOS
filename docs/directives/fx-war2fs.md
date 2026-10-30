# fx-war2fs: Warcraft II's full screen is refused with EIO on the S3 Savage (real hardware)

- **Written:** 2026-10-30 18:48 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **From the owner's trial on real hardware (image `bfb587cd…`, hardware image `74f361b1…`).**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-war2fs`, branch `wt/fx-war2fs` from `wt/integ-beta`.

## Evidence

The serial excerpts are in `build/codex/evidence/`: the Warcraft II session, and every display/fullscreen/accel record of the trial. On the real S3 Savage:

```
[dosvm] fullscreen_request vm=1 generation=7931 mode=19
[display] fullscreen_step=vm-park … vga-save … request … grant-suspend … desktop-revoke result=0
[display] fullscreen=0 continuation=windowed error=-5
[dosvm] fullscreen_refused vm=1 generation=7931 error=1 continuation=windowed
```

- **The refusal.** Mode 13h full screen fails with -5 (EIO) after the desktop revoke step. The game continues windowed and asks again later, with the same result.
- **The game's activity.** Meanwhile it polls the PIT heavily (40h/43h, about 20k exits per window) and 3DAh.
- **Not seen on QEMU.** The earlier acceptance runs on QEMU's VGA reach full screen.
- **Not new.** Warcraft II full screen on the Savage has a history (`f3-26`: a durable refusal reason; `war2fs`, `war2vbe2`). Read those records and the directives first.

## Scope

1. **Find the step that returns EIO** after `desktop-revoke` on the Savage path: the VGA state restore, the mode-set through the firmware/BIOS (`provider=firmware-video`), the Savage CRTC/sequencer unlock, the aperture mapping, or the first-frame checkpoint. Name the file:line and the failing hardware or firmware call. Use the driver pack and S3's Savage documentation for the register programming, and never invent register values.
2. **Fix it** so mode 13h (and the 640×480 VBE mode Warcraft II uses later) enters full screen on the Savage the way it does on QEMU, with a clean return. If a hardware limit makes a mode impossible, the refusal must keep a precise durable reason, and the window path must stay smooth.
3. **Tests.** Host tests of the Savage full-screen path with the recorded step sequence, plus the existing display, fullscreen and T23 return tests, with `nice -n 19` and leak detection: `bash scripts/test/host_kernel_tests.sh --dosvm`, the display driver model tests and `test_kernel_latency.py`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-war2fs-report.md`.
