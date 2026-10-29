# DirectX audio and game controllers

Scope: fx-dsound3d, MM-10. Direct3D remains outside the 1.0 beta; OpenGL
is the beta 3D API. This note extends the reduced 3D/capture/input scope of
f5-12A and the Win32 personality contract for the interfaces below.

## Research and implementation decisions

- Microsoft's archived [DirectX 6 capture object documentation](https://library.thedatadungeon.com/directx6/devdoc/live/directx/dsover_9ox0.content.htm)
  describes the default device and concurrent playback/capture. The [DirectX 7 device properties](https://library.thedatadungeon.com/directx7/devdoc/live/directx/diover_3ovo.content.htm)
  require properties to be changed while unacquired and describe axis range,
  dead zone and calibration. These are period Microsoft SDK texts, not a
  claim of having read the complete SDK help files.
- Microsoft [DSBUFFERDESC](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416820(v=vs.85))
  explicitly allows DS3DALG_DEFAULT to use the efficient stereo algorithm:
  panning, distance and Doppler, without HRTF filtering. Use this algorithm
  on the existing software mixer; reject unsupported algorithm GUIDs rather
  than pretend to supply HRTF. Mono secondary sources only; the primary
  buffer exposes the listener. No new kernel mixer or hardware voice path.
- Microsoft [minimum and maximum distances](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418662(v=vs.85)),
  [3D buffers and cones](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/bb318697(v=vs.85))
  and [deferred Doppler settings](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418024(v=vs.85))
  define distance clamping, cone half angles and immediate/deferred updates.
  Amplitude is `min / (min + rolloff * (clamp(distance,min,max)-min))`.
  Pan is the horizontal projection onto the normalized listener right vector.
  Stereo gains use a bounded linear ramp, with full output on the near
  channel and zero output on the far channel at 90 degrees. Vertical
  displacement affects attenuation, not stereo direction. Cone
  attenuation interpolates in hundredths of dB. Doppler uses radial source
  and listener velocities in metres/second and sound speed 360 m/s, with
  subsonic clamps and output frequency bounded to 100–200000 Hz. Distance
  factor converts velocities, not the source/listener distance ratio. The
  chosen classical Doppler ratio is `(360 + listenerRadial) /
  (360 + sourceRadial)`, with each velocity limited to 99% of sound speed.
  Wine supplies the 360 m/s convention; Microsoft documents the effect,
  but not a bit-exact Windows software-mixer equation or sonic clamp.
  Cache gains/frequency on parameter changes or one deferred commit, never
  calculate angles or square roots in the sample loop. Immediate field
  changes must preserve other deferred fields. Following Wine's interface
  behavior, getters return the requested settings while the mixer continues
  using committed settings. [Microsoft deferred-setting rules](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416591(v=vs.85))
  make an immediate update override an earlier deferred update of that field.
- [Wine 10.0 sound3d.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dsound/sound3d.c),
  [capture.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dsound/capture.c),
  [DirectInput device.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dinput/device.c)
  and [joystick_hid.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dinput/joystick_hid.c)
  were checked for interface layout, lifecycle and software processing.
  The upstream [DirectInput header](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/include/dinput.h)
  and [data formats](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dinput/data_formats.c)
  pin GUIDs and the full 164-object DIJOYSTATE2 format. Optional velocity,
  acceleration and force aspects remain zero because native drivers provide
  calibrated positions only; they never alias position objects. Sliders in
  each optional aspect use their actual DIJOYSTATE2 field offsets.
  Wine is LGPL-2.1-or-later. This change uses original code and does not
  vendor Wine source. Wine's current Windows audio/HID backends are not
  appropriate replacements for CiukiOS's native drivers.
- Capture COM objects live in the pinned WinMM runtime, with dsound factory
  wrappers. Its existing worker polls at most 512 native frames per pass.
  Use `/dev/audio` capture CAPS/ACQUIRE/START/READ/STOP, exactly as waveIn and
  Sound Recorder do: fixed native S16LE stereo 48 kHz, software conversion
  to PCM U8/S16 mono/stereo at supported WinMM rates. Reservation excludes
  concurrent waveIn or another capture buffer. There is no invented hardware
  format. Unsupported hardware returns NODRIVER. Circular buffer cursors,
  split [Lock/Unlock](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418179(v=vs.85))
  and offset/stop event notifications are maintained by the worker. No
  application callback or pointer remains queued after final release.
- DirectInput enumerates USB and game-port devices through the existing
  read-only `W32_S_JOYSTICK` transport. Instance GUIDs contain the native
  device/generation/session tuple, so a stale handle cannot read a replacement.
  Axes come from the drivers' calibrated normalized state (Control Panel
  Game Controllers uses the same calibration). Apply DirectInput range and
  dead zone after calibration. Expose available axes, up to 32 buttons and
  four POVs. Native HID Wheel maps into the first free standard axis slot
  (X for a wheel-only device); the standard joystick state has eight axes.
  State uses the documented [joystick state conventions](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418260(v=vs.85)).
  Poll/GetDeviceState/GetDeviceData refresh the polled devices. Force feedback
  capability is clear, force-feedback-only enumeration is empty and effect
  methods return unsupported. Native force feedback drivers do not exist.
- Period game evidence: id's [Quake II Windows input](https://raw.githubusercontent.com/id-Software/Quake-2/master/win32/in_win.c)
  uses WinMM joysticks and optional DirectInput mouse; its [sound backend](https://raw.githubusercontent.com/id-Software/Quake-2/master/win32/snd_win.c)
  streams software-mixed PCM through DirectSound. These 1997–2001 sources
  show that DirectSound imports do not imply 3D buffer use, and joystick
  support must coexist with WinMM. They do not qualify any retail binary
  or establish universal API usage for 1998–2002 games. The released
  [Quake III Arena (1999) Windows input source](https://raw.githubusercontent.com/id-Software/Quake-III-Arena/master/code/win32/win_input.c)
  also polls WinMM joystick axes/buttons/POV while supporting a DirectInput
  mouse. Source releases include subsequent fixes and are not exact retail
  executable traces.
- Windows 98 Resource Kit, local read-only `wrkc12_1.htm`, multimedia and
  WDM paragraphs, was checked: capture, HID/game-port input and software 3D
  belong to the Windows 98 multimedia model. No private text is redistributed.

## Evidence boundary

Host tests cover production spatial arithmetic, deferred updates, capture
with a native audio fixture, and USB/game-port enumeration/state. PE32 builds
check imports and the i686 baseline. Original game, QEMU and physical-device
qualification belong to the lead; this note does not claim that evidence.

The current native read-only joystick transport exposes a boot locator, not a
persistent hardware identity. Consequently the instance GUID is deliberately
session-scoped: applications must re-enumerate after reboot or reconnect.
Persistent saved DirectInput device selections need a lead-approved extension
exposing the existing Game Controllers hardware identity through that transport.
This compatibility limitation keeps MM-10 partial.
