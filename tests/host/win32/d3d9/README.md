# Complete Wine 9 graphics acceptance fixture

Build candidates from the approved archive before running host acceptance:

```sh
nice -n 19 python3 -m scripts.win32.wine9_d3d --archive /path/to/wine-9.0.tar.xz
nice -n 19 python3 -m unittest tests.host.win32.d3d9.test_recipe -v
nice -n 19 python3 -m tests.host.win32.d3d9.build --driver mga --sanitize
nice -n 19 python3 -m tests.host.win32.d3d9.build --driver mga --ubsan
```

`--driver` selects `savage` (default), `mga`, `i810`, `unichrome`, `sis` or
`r128`; `--mga` remains an alias. fx-i740 round 7: `i740`, `riva128`,
`sis315`, `s3v` and `trident` are GL module families (`module_family.py`):
their GL is a separate DLL behind the cm_* boundary that the production
opengl32 selects from the DRM QUERY's family and loads by name. The runner
links the family's own host build of that module (its recipe's
`build_host_module`), packaged as one relocatable object whose only globals
are the cm_* names, renamed `<family>_host_cm_*` beside the classic core
opengl32 always contains, and handed to opengl32 through its loader hooks
(`module_loader.inc`: `gl_test_module_load/symbol/free`). A family needs its
recipe, `mesa_<family>_boundary.c` (its DRM fixture over its production
kernel units, `D3D_MODULE_DLL`, `D3D_MODULE_SYMBOL`, `D3D_TEXTURE_UNITS`,
`D3D_LEGACY_TEXENV`, `D3D_TEXENV_ADD`) and its `gl_module_dll` entry; only
`i740` has all three in the fx-i740 lane, the others raise an error naming
their lane until they add them. A one-unit family (`D3D_TEXTURE_UNITS 1`:
the i740, no `GL_ARB_multitexture`) expects one texture stage in the caps,
runs the alpha frame on one stage, and has the multitexture frame and the
CURRENT-only stage before a sampled second stage refused by ValidateDevice
(D3DERR_TOOMANYOPERATIONS) instead of drawn. Wine 9 binds buffer objects
unconditionally, so a module GL must export `GL_ARB_vertex_buffer_object`.

After the lead's Wine 9 tree is prepared and requalified (the commands
above, then `make -C build/win32/d3d9/objects -j2 include/all` and the four
`libs/vkd3d/libs/vkd3d-shader/{hlsl,preproc}.tab.{c,h}` and `.yy.c` targets
if only `prepare` ran), the i740 acceptance is:

```sh
nice -n 19 python3 -B -m tests.host.win32.d3d9.build --driver i740
nice -n 19 python3 -B -m unittest tests.host.win32.d3d9.test_module_family -v
``` By default the runner executes versions 7, 8 and
9 sequentially and fails if any version fails. It does not turn unsupported
families into expected-success cases. `--ubsan` is an independent tier;
`--sanitize` still enables ASan, UBSan and default LeakSanitizer behavior.
The sandbox's LeakSanitizer ptrace failure is not a leak-clean pass.

Every upstream WineD3D/D3D8/D3D9/DirectDraw C translation unit and matching
VKD3D compiler is retained. Host window/DC storage and physical transport are
fixtures; production opengl32, the complete Mesa driver and kernel DRM verifier
execute normally. The gate requires sampled uploads, flushed draw packets,
zero GL errors consumed by Wine during the scene, zero fallback, and zero
software spans. Single-texture, multitexture and alpha scenes are followed by
retained default-pool Reset rejection, lease loss, recovery and managed-texture
content checks. Factories run with lease availability disabled and assert no
GPU client was opened. Hidden capability windows cannot be visible popups.

D3D7 runs its draw gate before Flip as well as after it, so a presentation
failure cannot masquerade as a depth failure. Direct binary option
`7 --draw-only` is diagnostic only: it omits Flip and cannot qualify complete
D3D7 acceptance. Capability/command-stream evidence is not silicon pixels or
PE32 calling-convention evidence. Source decisions and limitations are in
`docs/design/wine9-direct3d-port.md`; exact outcomes are in
`build/codex/fx-d3d-report.md`. No retail title is qualified by this fixture.

`--formats` enumerates the real COM texture/depth capabilities. D3D8/9
enumeration needs no GPU client; D3D7 texture enumeration needs a device.
`--version 8 --version 9` selects focused versions. `--texture 23` selects
RGB565 (21 ARGB8888, 22 XRGB8888, 24 XRGB1555, 25 ARGB1555, 26 ARGB4444);
`--depth 77` selects D24X8 (80 D16). The unchanged default runs all versions,
all three scenes, and complete Flip/Present. Unsupported formats are reported
by their actual HRESULT; enumeration is not sampled-format qualification.
Direct binary `--scene=0`, `--scene=1`, `--scene=2` isolates single texture,
multitexture and alpha blending so a family's first failure cannot hide the
later state sets. The assertions stay enabled for unsupported families.
Direct binary `--xyz` uses XYZ vertices with world/view/projection matrices
instead of the default pretransformed XYZRHW vertices, including after Reset.

The scene gate also requires an actual PRESENT dispatch, verifies that a lost
Present dispatches none, and samples/presents the managed texture after Reset.
D3D7 diagnostic recovery delivers WM_ACTIVATEAPP through Wine's actual window
procedure, checks the lost primary and rejected Flip, restores the implicit
chain and explicit depth attachment, and checks managed texture bytes. The
native window facade stores each window's procedure/style separately; hidden
capability-window registration cannot overwrite the fullscreen window hook.

`--version 7 --draw-only --readback` independently exercises application
render-target Lock/Unlock after each draw. It checks every returned pixel
against mock transport bytes, verifies that the paired Mesa span-end upload
preserves all attachments, and reports these explicit readback spans separately.
The raw Mesa span counter remains visible; draw gates still reject every
unaccounted span and attachment transfer outside the scoped Lock operation.
Readback mode requires draw-only mode so that an application Lock cannot
prepopulate the source texture and conceal Flip's own internal copy.

Format enumeration asserts that DXT1-5 are absent unless the actual Mesa
capability context advertises S3TC. No compressed-format extension or software
decompression route is fabricated to make the check pass.

Round 5's default D3D7 gate now requires exactly one selected-plane WGL/DRM
presentation per Flip. The source alternates between the two intact drawable
planes; drawing to the current back allocation must not implicitly present it,
even when that allocation uses GL_FRONT. Target override, NOVSYNC, focus loss,
transport failure, SURFACELOST/Restore and successful recovery are exercised.
The private selector rejects capability contexts and invalid inputs and is
consumed on failed SwapBuffers. The independent default gate still rejects all
attachment reads and writes. Application Lock stays in its separate gate.
Direct binary option `7 --unbound-flip` constructs a two-backbuffer chain,
which no selected plane can present. Until fx-d3d89 round 3 it required
UNSUPPORTED; it now requires Wine's copy (Wine 9 patch W9,
`third_party/wine9-d3d/README.md`): one ordinary present, no selected-plane
present, the `direct3d:flip-blit` record, and the copy's attachment bytes
counted inside its own `flip_blit` scope (`flip_scoped()`), never in the
default gate's. The same copy presents every Direct3D 7 full-screen Flip on
a family whose kernel driver presents no selected plane
(`CIUKI_DRM_INFO_PRESENT_PLANE` absent: Rage 128, SiS, Mach64, Radeon,
tdfx; their boundaries define `D3D_SELECTED_PLANES 0`). There the scene
checks one ordinary present per Flip and prints each Flip's copy cost
(`D3D_MESA flip_blit`); `d3d_scene_cost` checks that every software span is
the application's read or a Flip copy.

The owner fixtures additionally verify the actual selected source in Matrox's
GPU blit and i810's RGB565 ring packet. VIA's independent engine model copies
distinct front/back bytes to scanout and checks that both allocations survive;
there is one GPU copy per selected-plane presentation. These tests do not
replace retail-title or physical rendering evidence.

The fx-d3dcaps fixtures now also require exact TextureOpCaps, stage/texture
counts and source/destination blend caps on Savage, SiS 300 and Rage 128.
All versions test unsupported operations, arguments, modifiers, coupled alpha,
later DIFFUSE, excess stages and Savage blend factors through ValidateDevice.
The legacy families additionally draw REPLACE, DECAL, ADD where exposed, and a
CURRENT-only stage before a sampled stage. Existing MODULATE, multitexture,
alpha, selected-plane Flip/Present and resource lifecycle gates stay enabled.
The host packet observer checks drawable destinations on these families too.
No fixture certifies SiS 315 or original Windows 98 driver capability dumps.

fx-d3dsav round 8: every full-screen D3D7 run ends with cooperative-level
changes under the live device (`coop_level7`): the same exclusive level again
(`RestoreAllSurfaces`, two selected-plane Flips on the new swapchain); on a
family without windowed rendering also `DDSCL_NORMAL` (`DD_OK`, the primary
lost, `direct3d:swapchain-parked`, the window's own style, a draw without a
present or window region) and back to full screen (mode, `Restore`, Flips).
Every D3D9 run ends with a Direct3D 9Ex device (`ex_reset9`): a refused
windowed `ResetEx` where the family renders no windows (`D3D_OK` from
`TestCooperativeLevel`, presenting without another `ResetEx`), a full-screen
`ResetEx`, and on Savage `--windowed` a windowed `ResetEx`.

fx-d3dsav round 9: on a family without windowed rendering, the D3D7
`--windowed` run (DirectDraw at the normal level, its device refused) then
runs DirectDraw 2D without a device on WineD3D's CPU path (`cpu_2d7`,
record `direct3d:normal-level-cpu-2d`): Lock, Blt, stretched Blt, colour
fill and GetDC checked pixel by pixel, the primary through its clipper's
window (pixels checked in window 7's GDI surface), Restore of the primary,
SetDisplayMode, with no GPU client, present or window region; one of those
surfaces is then restored, read and blitted on the full-screen GL device.
Every full-screen D3D7 run on such a family ends by going to the normal
level with the device and releasing it (`unpark7`, record
`direct3d:swapchain-unparked`): 2D on the CPU path, a new device refused
(`DDERR_OUTOFMEMORY`). `d3dsav_switch.c` covers d3dsav.exe's "c" switch
(the cooperative level set again with the live device).

fx-d3dsav round 10: every full-screen D3D7 run on a family without windowed
rendering ends with `parked_2d7`: a second device rendering into an
offscreen 3D target, the normal level with that device alive (swapchain
parked), then Lock, Blt, stretched Blt, colour fill and GetDC on offscreen
surfaces, a Blt and a colour fill into the device's target, a plain primary
with a clipper on window 7 checked in the window's surface (record
`direct3d:parked-primary-gdi`), all inside `d3d_native_quiet` (no command
submission, draw, upload, readback, software span, attachment transfer or
present); then a draw without reloading the target, the return to full
screen (contents kept, the device draws) and the device released at the
normal level (the same window route). `d3dsav_switch.c` covers
d3dsav.exe's "2" mode with mock surfaces that hold pixels.

fx-d3dsav round 11: every full-screen D3D7 run ends with `retarget7` (every
family; after the windowed scene too on Savage at 32 bpp, where the device
starts on the bound window target): a device on an offscreen target with
render states, a viewport and a depth buffer, the exclusive level, a flip
chain created with the device alive (record
`direct3d:primary-device-state-kept`; target, states, viewport and depth
buffer checked, `Clear` of the depth buffer and a draw with no attachment
transfer), then `SetRenderTarget` to the
chain's back buffer (one render-target switch readback) and three
selected-plane Flips. `d3d_native_check_flip` counts only attachment
transfers outside the windowed-Blt and render-target-switch brackets; the
switch bracket accepts a GL context replaced by a level change inside it;
`mesa_boundary.c` keeps an open window drawable (token 21) authorised after
the program goes to full screen.

fx-d3dsav round 12: `retarget7` also loads a 64x64 video-memory texture and
a video-memory sprite (the 2D pattern, Lock) before the flip chain, draws the
texture once, and checks after the creation that no attachment is touched,
that the texture WineD3D binds on unit 0 holds the pattern
(`d3d_native_unit0_texture`: `glGetTexImage` of Mesa's copy, the pixels the
draws sample) and that the sprite keeps it (record
`direct3d:primary-contents-kept`). `parked_2d7` now creates a primary on its
return to full screen and checks its CPU-path surfaces after it.
`d3dsav_switch.c` covers d3dsav.exe's "r" mode with a 640x480 RGB565 mock
target, mock video-memory textures and a device that keeps its render
target, render states and viewport (`MOCK_BLANK_CONTENTS`,
`MOCK_BROKEN_STATE`: failure injection).

fx-d3dsav round 14: `--backport` runs `backport.c` (and `backport_wined3d.c`)
for the version: the focused regressions of the Wine upstream fixes
backported to the Wine 9 lane (`third_party/wine9-d3d/README.md`, round 14),
each designed to fail with its fix reverted. The link wraps `calloc`,
`malloc`, `wglMakeCurrent` and `wined3d_streaming_buffer_upload` so a case
can make one allocation or one context switch fail and count WineD3D's
streaming uploads. `--ddraw-first` (D3D7) asks the authored DirectDraw's
windowed-rendering question (`sdk/win32/ddraw/glcaps.c`) over the family's
production opengl32 and compares it with Wine's DirectDraw caps.
`conformance.py` builds the Wine 9 ddraw/d3d8/d3d9 conformance programs in a
separate test build; `test_conformance.py` runs their units on H1.

fx-gtad3d: `--caps-mode-change context|formats` (Savage only; it adds
`--mode=1024x768`) reproduces the T23 trial's GTA III start (boot 187).
WineD3D's capability window keeps the 1018x741 client it was created with on
the 1024x768 desktop (`platform.c`). Another program then sets 640x480,
either right after the capability context is created (`context`) or when
WineD3D reads the board, before its pixel-format enumeration (`formats`, the
trial's order; `mesa_common.inc`). The Savage boundary's QUERY plans the
requested extent, as `savage3d_owner.c mesa_open` does. D3D7, D3D8 and D3D9
must keep their HAL and draw and present at 640x480 (`scene.c`). On the base
opengl32 every run fails as the trial did:
`load d3d8.dll direct3d8:no-hal-gl-refused` and
`load d3d9.dll direct3d9:no-hal-gl-refused`. For D3D7, Wine's DirectDraw
hands over to the authored DirectDraw
(`load wineddraw.dll direct3d:authored-fallback-gl-refused`).
