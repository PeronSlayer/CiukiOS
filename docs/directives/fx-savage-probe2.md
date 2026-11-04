# fx-savage-probe2: why the SuperSavage IX/C 3D minimum probe fails its pixel check

- **Written:** 2026-11-04 14:10 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-savage-probe2`, branch `wt/fx-savage-probe2` from `wt/beta-img18`.
- **Evidence:** the owner's beta-img18 hardware trial; boot log in the worktree at `build/codex/t23-img18-BOOT.LOG` (`grep -a`), lead analysis `build/codex/t23-img18-analysis.md`, and the perfdos/perfgl reports in `build/codex/` where present.

img18 log record 343: `result=refused reason=engine_probe error=-5 hardware=0 phase=7 expected=004080c0 actual=00000000 packets=24 triangles=1 copies=1` after state/draw/copy commands complete with an empty FIFO and no step error; 5333:8c2e rev 5. The perfgl report (`CiukiOS-wt-fx-t23-perfgl/build/codex/fx-t23-perfgl-report.md`) shows the record cannot tell whether the colour target or the copy is wrong.

## Implement

1. Compare, command by command, the probe's 3D state setup (destination/Z buffer descriptors, draw control, texture disable, BCI command words, wait/flush, tiling, the 8x8 subtile layout) with the SuperSavage programming in the primary sources available: the vendor driver in the repository's driver pack (s3ssav), S3 register documents in `third_party/`, and the public xf86-video-savage / Linux DRM savage / Mesa savage DRI sources for the Savage4/SuperSavage family. List every difference.
2. Fix the differences the sources prove; never write reserved bits or invent programming.
3. Diagnostics: the probe logs the colour target and the copy destination separately (several pixels, before and after), the Z value, the relevant status registers, and which phase produced which value, so a single next boot pinpoints the failing stage.

## Host proof

Command-stream golden tests against the documented sequences, probe decision table tests.

## Rules

Research the primary sources first (Intel SDM, the hardware vendor documents in `third_party/` and the driver pack, the Windows 98 Resource Kit in `/home/peronslayer/Desktop/CiukiOS/build/rskt`, Microsoft documentation) and record the links and decision in `docs/validation/<id>.md`. Those of `launch-codex.sh`. Host tests only (`nice -n 19`), regressions that fail on the old code, i686 compilation; list the exact QEMU command and the serial records the next hardware trial must show. Never trade correctness for speed; keep real-time and lock rules. Report in `build/codex/<id>.md`.
