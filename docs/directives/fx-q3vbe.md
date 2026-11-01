# fx-q3vbe: Quake III black screen, firmware VBE 4F02h times out after the Savage 3D marker write

- **Written:** 2026-11-01 15:00 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-q3vbe`, branch `wt/fx-q3vbe` from `wt/beta-img8` (`1e349e267`).

## Evidence (T23 trial of img8, `712f000a`, Savage IX)

`quake3.exe` starts and its console window appears. Its first full-screen mode set then fails, and the owner sees a black screen with very slow sound:

```
[display] mode_path mode=274 path=firmware-vbe result=0
[display] mode=274 640x480x32 pitch=2560 result=0
[display] present_lease=grant pid=22 ...
[accel] savage EngineConfig=1
[accel] savage phase=marker_write us=15460 error=0
[accel] savage attempt persisted
[biosvm] step=execute regs=in int=10 eax=00004f02 ebx=00004118 ...
[biosvm] step=execute regs=out int=10 eax=00000001 ...
[biosvm] step=fault bytes=83c202f7 count=15 state=4
[biosvm] step=failure int=10 fn=4f02 error=-110 reason=timeout cs=c000 ip=01bf ... elapsed_ms=2000 deadline_ms=2000
[biosvm] step=family_quarantine family=video reason=timeout
[display] mode_failure mode=280 stage=bios-switch error=-5
[display] mode_failure mode=274 stage=bios-switch error=-5
[display] present_lease=revoke token=93220 result=-5
```

- The same session's DOS full-screen switches, which also make firmware calls, succeed.
- The failing call is the first one after the OpenGL path programs the Savage engine (`EngineConfig`, `marker_write`).
- The video BIOS at C000:01BF spins: `add dx,2` followed by an I/O read, with a 2 s deadline.
- The quarantine then blocks every later mode set.

## Scope

1. **Find out what the video BIOS waits for.**
   - Disassemble the T23 Savage IX video BIOS loop at C000:01BF. Use the option ROM the kernel already shadows or reads (find how `biosvm` maps it). The owner's ROM is not to be committed.
   - Cite the S3 Savage register documentation and the X.org `savage` driver (`savage_driver.c`: `SavageSetVESAMode`, the engine reset and stop sequences, and the BCI/MMIO disable around VESA calls).
   - Record it in `docs/validation/fx-q3vbe.md`.
2. **Before any firmware VBE call, return the Savage to the state the BIOS expects,** as the X driver does:
   - engine idle or stopped;
   - BCI and command overflow buffer disabled;
   - MMIO and stream state the BIOS can read.

   Restore the accelerated state afterwards. Do this in the class: every firmware video call made while a native or 3D driver owns the chip, including the DOS full-screen and desktop restore paths, for every GPU family that has an accel driver (Savage, plus any other in `src/kernel` accel). Not only this Quake III call.
3. **Change the quarantine policy.** One timeout during an application mode set must not leave the whole desktop and DOS full screen without mode sets.
   - Follow the existing biosvm contract.
   - If a recovery path such as a re-POST or a native mode set exists, use it.
   - Otherwise report and propose one.
4. **Tests** (`nice -n 19`):
   - a host test with a modelled BIOS loop that waits on the engine status, showing the call succeeds after quiescing;
   - the display, biosvm and 3D host tests: `scripts/test/host_kernel_tests.sh`, plus the f7 / Savage suites and `tests/host/desktop` where display code changes.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-q3vbe-report.md`.
