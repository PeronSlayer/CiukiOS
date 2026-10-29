# fx-dsound3d: DirectSound 3D buffers, capture and DirectInput joysticks (MM-10)

- **Written:** 2026-10-29 15:10 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dsound3d`, branch `wt/fx-dsound3d` from `main`.
- **Inventory:** MM-10 is partial. DirectDraw, DirectSound playback and DirectInput exist on the host (`sdk/win32/ddraw`, `sdk/win32/audio/dsound.c`, `sdk/win32/input/directinput.c`). Direct3D stays out of the 1.0 beta by owner decision: the 3D API is OpenGL, and Direct3D through wined3d comes after the beta.

## Scope

Research first, and record the decisions in the DirectX design note: Microsoft's DirectX 6/7 documentation (`IDirectSound3DBuffer`, `IDirectSound3DListener`, `IDirectSoundCapture`, `IDirectInputDevice2` for joysticks and force feedback), Wine's dsound and dinput implementations (reuse is allowed under its licence), and how games of 1998–2002 use them.

1. **DirectSound 3D.**
   - `IDirectSound3DBuffer` and `IDirectSound3DListener` with the DirectX 7 software algorithm (`DS3DALG_DEFAULT`): position, velocity, cone, min/max distance, rolloff, Doppler and deferred settings with `CommitDeferredSettings`.
   - The mix runs on the existing DirectSound software mixer, bounded so it costs little on a Pentium III.
2. **DirectSoundCapture.** Capture buffers from the existing audio recording path (Sound Recorder's driver interface), with the formats the drivers support, and the notification positions.
3. **DirectInput joysticks.**
   - Enumerate and read the game port joystick and USB HID joysticks through the existing joystick drivers, with axes, buttons, POV and calibration through Control Panel ▸ Game Controllers data.
   - Force feedback is reported as unsupported.

## Tests

- Host tests:
  - 3D panning, attenuation and Doppler numerics against the documented formulas;
  - deferred commits;
  - capture from the host audio fixture with notifications;
  - joystick enumeration and state from fixture devices.
- Update MM-10.
- Run the Win32 audio and input host tests sequentially with `nice -n 19`.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-dsound3d-report.md`.
