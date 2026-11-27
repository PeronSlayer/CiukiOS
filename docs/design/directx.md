# DirectX audio and game controllers

The fx-d3d lead amendment selects a separate complete Wine 9.0 graphics
port, retaining Wine 10.0 elsewhere. Its candidate implementation, host results
and remaining acceptance gates are recorded in [the port note](wine9-direct3d-port.md).
The historical Wine 10 candidate evidence below does not qualify that port.

Scope: fx-dsound3d and fx-bc-d3d, MM-10. The owner's `fx-bc-big` decision
moves Direct3D through wined3d into the 1.0 beta. Pinned Wine 10.0 now has a
separate GL 1.1 fixed-function adapter over CiukiOS opengl32, retaining the
modern GLSL adapter and its requirements. Real Wine D3D7/8/9 COM devices,
texture/Z/indexed draws and GDI presentation pass as native host C on software
GL and the qualified Savage model; all RGB checksums are `065cc9c5`. The
Savage fixtures require actual draw/MMIO deltas. D3D8/9 also pass Reset,
managed-resource retention and shader-capability rejection. Shader versions
are zero; one fixed-function stage and D16 are supported. Review regressions
cover asymmetric XYZ/XYZRHW viewport mapping, both windings, integer pixel
centres, render-to-texture sampling and scissor draw/clear. Sampled textures
require power-of-two dimensions. Alpha-bearing textures remain sampleable,
but alpha render targets are refused because the GL drawable is XRGB.
Fog and lighting are unadvertised; ValidateDevice rejects their use and
unsupported stage combinations. Flat diffuse colors follow D3D list/strip/fan
provoking vertices, and point/wireframe/solid fill modes are applied on each draw.
Constant and slope-scale depth bias are unadvertised and nonzero bias fails
ValidateDevice. The game-path
coverage table and primary sources are in [Direct3D validation](../validation/fx-bc-d3d.md).
Round 2 supplies display, clipping, memory DC and synchronization dependencies.
PE32 execution remains a separate sandbox-blocked gate; native C does not
qualify its ABI or physical scanout. Candidates remain excluded from the
qualified store until the lead completes those gates and original-title checks.
This note also extends the 3D/capture/input scope of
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
- [RFC 9562 section 5.8](https://www.rfc-editor.org/rfc/rfc9562.html#name-uuid-version-8):
  version 8 reserves a custom layout; version and variant bits separate these
  persistent GUIDs from the previous locator format.
- Windows 98 Resource Kit, local read-only `wrkc12_1.htm`, multimedia and
  WDM paragraphs, was checked: capture, HID/game-port input and software 3D
  belong to the Windows 98 multimedia model. No private text is redistributed.

## Evidence boundary

Host tests cover production spatial arithmetic, deferred updates, capture
with a native audio fixture, and USB/game-port enumeration/state. PE32 builds
check imports and the i686 baseline. Original game, QEMU and physical-device
qualification belong to the lead; this note does not claim that evidence.

The fx-beta-dinput directive authorizes the additive read-only identity query
`W32_S_JOYSTICK`, value `CIUKI_JOY_IDENTITY_QUERY`. Its fixed-width record
returns the exact 32-byte Game Controllers calibration key, current session,
and uniqueness status for a validated device/generation. It never polls or
writes settings. Duplicate keys are explicitly ambiguous. A serial-less USB
device is identified by topology (host/port chain and interface); an analog
controller by game-port base and stick. Exchanging indistinguishable devices
at the same connector cannot be detected. Invalid advertised USB serials
refuse durable identity. Calibration uses these same rules.

DirectInput folds the two halves of the SHA-256 identity into a 128-bit GUID
with a fixed version/variant namespace. The saved instance GUID therefore
survives slot reordering, boot sessions and reconnect generations. Opening it
resolves the current tuple; every subsequent read still validates that tuple.
Ambiguous/unavailable identities retain an explicitly session-scoped locator
GUID, and saved persistent GUIDs never resolve an ambiguous key. No force
feedback is introduced.

Research for fx-beta-dinput (2026-11-03):

- [Microsoft IClassFactory](https://learn.microsoft.com/en-us/windows/win32/api/unknwn/nn-unknwn-iclassfactory)
  and [CreateInstance](https://learn.microsoft.com/en-us/windows/win32/api/unknwn/nf-unknwn-iclassfactory-createinstance):
  factory activation produces an uninitialized object; unsupported aggregation
  fails, and factory/server references must prevent unload.
- [Microsoft device creation](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417803(v=vs.85))
  and [DIDEVICEINSTANCE](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416610(v=vs.85)):
  enumerated instance GUIDs are saveable selections, distinct from live handles.
- [Microsoft DirectX 8.1 SDK joystick enumeration tutorial](https://library.thedatadungeon.com/directx81-c/directx_cpp/Input/CPP_Tuts/Tut3/Step1EnumeratingJoysticks.content.htm)
  (archived original Microsoft text): enumerate attached game controllers after
  initialization, then create the enumerated device in the callback. Enumeration
  order is not a durable selection key.
- [Wine 10.0 dinput.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/dinput/dinput.c)
  (repository pin b073859675060c9211fcbccfd90e4e87520dc2c2),
  class_factory_CreateInstance/DllGetClassObject and dinput7/8_Initialize:
  expose CLSID_DirectInput and CLSID_DirectInput8, with separate IID families;
  device CLSIDs are not offered by this implementation. Initialize validates
  instance/version and only publishes a successful initial version.
- [Wine joystick_hid.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/dinput/joystick_hid.c),
  hid_joystick_device_try_open/device_open: separates instance and product GUIDs
  and resolves enumeration GUIDs to current devices. CiukiOS uses its existing
  calibration key rather than Wine's raw-input handle discriminator.
- [RFC 9562 section 5.8](https://www.rfc-editor.org/rfc/rfc9562.html#name-uuid-version-8):
  version 8 reserves a custom layout; version and variant bits separate these
  persistent GUIDs from the previous locator format.
- Windows 98 Resource Kit, local read-only `wrkc28_3.htm`, Human Interface
  Device Drivers: DirectInput 5 COM uses the common HID path. The implementation
  continues routing keyboard, mouse and controllers through the existing engine.

The transport and identity rules above require the lead's integration review.

Review follow-up (2026-11-04): identity lookup snapshots one retained slot at
a time, including attachment/class/generation eligibility and the identity
material. It does not call the full capability/state APIs. SHA-256 and
duplicate comparisons run after restoring interrupts, with a safe point
between slots; the requested tuple and material are checked again before
publication. The key bytes and persistent GUID derivation remain unchanged.
Enumeration is an observation of attached devices, not a reservation against
future hotplug; every open/read still validates its generation.

The kernel-only snapshot is at most 56 bytes, independent of inventory size.
USB topology follows at most 16 retained parent links and refuses invalid
indices/cycles. The host IRQ model charges 10 us for entry/exit and game-port
scalar work, 20 us for USB lookup/eligibility/material copying, and 2 us per
topology-loop iteration, including the terminating invalid-cycle check:
maximum 64 us, below R1's 100 us software budget. These deliberately generous
software charges are a model, not a physical measurement; firmware gaps and
actual maxima on the supported machines remain for lead qualification.
The regression scans all 264 slots with 256 USB controllers, witnesses that
every hash and scheduling point runs with interrupts enabled, and checks
duplicate keys, replacement at a safe point and malformed topology.

Default registry seeding now supplies `ThreadingModel=Both` for both input
classes, matching explicit registration. Microsoft's
[InprocServer32 documentation](https://learn.microsoft.com/en-us/windows/win32/com/inprocserver32)
specifies same-apartment activation for Both and main-STA activation when the
value is absent. The PE probe keeps its STA initialized while a separate
thread initializes an MTA and repeats COM activation without registering the
server. Its shared unload assertions release the factory and server lock
before checking uninitialized objects, initialized objects and surviving
devices independently, following
[DllCanUnloadNow](https://learn.microsoft.com/en-us/windows/win32/api/combaseapi/nf-combaseapi-dllcanunloadnow).
Host PE construction verifies the worker's real thread imports; actual MTA
activation still requires the lead's runtime evidence.

fx-bc multimedia adds descriptor-driven USB PID force feedback, superseding
the earlier no-force-feedback statement. DirectInput exposes effect objects
and only the constant, ramp, periodic and condition types proved by the
device's actual reports. Device-managed pools have bounded download/start/
stop/unload, exclusive ownership and generation checks. Process death,
soft detach and shutdown stop the real device before revoking ownership.
Vendor-specific and driver-managed pools are not advertised. The authored
USB and DirectInput fixtures establish host behavior; real motor/actuator
and original-game checks remain with the lead. See
[fx-bc multimedia validation](../validation/fx-bc-mm.md). The separately
required wined3d implementation remains owned by lane `d3d`.
