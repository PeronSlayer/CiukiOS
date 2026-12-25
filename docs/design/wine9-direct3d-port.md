# Wine 9 Direct3D platform port

The fx-d3d amendments select the complete Wine 9.0 graphics stack (WineD3D,
DirectDraw including Direct3D 1/2/3/7, D3D8 and D3D9), retaining Wine 10.0 for
other modules. The candidate remains unqualified. Every upstream graphics translation
unit and backend is retained; changes are an independently recorded patch.

The later fx-d3dcaps directive supersedes the missing-combiner refusal described
in the historical rounds below. [Legacy texture environment support](direct3d-limited-texture-env.md)
records the primary sources, exact supported equations, caps and validation
policy. Its host evidence is in `build/codex/fx-d3dcaps-report.md`; it does not
qualify SiS 315, original Windows driver caps, silicon pixels or retail titles.

## Primary-source comparison and decisions

- [Wine 9 adapter selection](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/adapter_gl.c)
  retains fixed function, ARB, ATI and NV paths. Keep automatic shader selection
  so the actual driver determines its shader capabilities. Default to GL,
  legacy contexts capped at GL 1.5, backbuffer offscreen rendering and
  synchronous submission. The [upstream settings](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/wined3d_main.c)
  retain the `none` and `arb` shader options and registry/environment overrides.
  An API version does not imply pixel-shader hardware.
- [Wine's FFP handlers](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/state.c)
  and [sampler helper](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/utils.c)
  mutually defer dimension activation when both texture-operation and sampler
  states are dirty. Remove that double deferral in the sampler helper and
  activate its mapped unit. This repairs a dependency in the existing backend;
  it adds no state translation. The gate requires texture uploads, commands,
  zero driver fallback, zero software spans, and zero GL errors consumed by
  Wine during the scene. Successful calls and triangle packets alone are not
  acceptance evidence.
- [DirectDraw surface allocation](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/surface.c)
  retries non-texture resources without shader binding, but omitted that retry
  for the separate draw texture. Apply the same fallback there, preserving
  D16/depth-stencil binding. A non-sampleable depth buffer remains usable as a
  depth buffer. This fixes the D3D7 Clear failure; it does not qualify Flip.
- [Wine backbuffer switching](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/context_gl.c)
  preloads an offscreen target into a texture before switching to the swapchain.
  The complete Mesa MGA driver has no hardware Read/CopyPixels or CopyTexImage
  implementation (`mgastate.c`, `mgatexmem.c`). The real D3D7 Flip reaches this
  copy and the strict no-CPU-span gate refuses it. Silently skipping the copy
  would lose orientation/resource-lifetime semantics and is not implemented.
- [Microsoft lost-device rules](https://learn.microsoft.com/en-us/windows/win32/direct3d9/lost-devices)
  require Present loss propagation and successful Reset before recovery;
  managed resources retain their contents. Preserve Wine's default-pool checks
  and its different D3D8/D3D9 Reset error results. Source comparison includes
  [Wine's D3D8 Reset tests](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/d3d8/tests/device.c).
  Synchronous WGL failure enters Reset-required state without overwriting
  focus loss; 9Ex uses device removal. Host fixtures exercise lease loss,
  blocked Reset, resource release, recovery and managed texture contents.
- The official [Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
  was checked against the pinned driver tables. MGA, i810 and VIA advertise
  texture-env-combine. **Savage, SiS and Rage 128 do not.** In particular,
  `sis/sis_context.c:card_extensions` and
  `r128/r128_context.c:card_extensions` contradict the amendment's assumption
  that those two families have combiners. Wine issues GL_INVALID_ENUM for its
  combiner operations on them. Leave Wine's behavior intact, as directed for
  Savage, and report the additional source discrepancy to the lead. No
  extension is fabricated. Their packet emission is not a valid D3D pass.
- The supplied Resource Kit `wrkc12_1.htm`, Overview of Multimedia / DirectX,
  distinguishes DirectDraw blitting/flipping from Direct3D rendering. Its
  private text is not copied or redistributed. No retail title is qualified.

The independent i810 packet observer now decodes both MI2 dimension encodings
(log2 and exact dimension minus one), as defined by Mesa's `i810_3d_reg.h` and
`i810texstate.c`. Its old log2-only decoder falsely reported an out-of-range
texture in D3D7's offscreen copy. The extent bounds and production verifier
remain intact; this does not relax the no-span or GL-error acceptance gates.

[ARB_texture_rectangle](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_texture_rectangle.txt)
has only level zero and no mipmapping. Mesa 7.11 rejects MAX_LEVEL changes on
that target; Wine 9's blit helper set it unconditionally, producing two GL
errors on i810. Skip this inapplicable parameter for rectangle blits, retaining
Wine's complete rectangle copy and coordinate path. Other texture targets
keep their level clamps.

Other narrow safety fixes preserve upstream behavior: nullable empty-tree
iteration; ARB private-data clearing during Reset destruction; null guards for
unbound buffer-resource comparisons; empty rectangle copies; and integer
encoding of buffer offsets. Mesa's typed enum comparison callbacks are adapted
at build time to the actual `bsearch(const void *, const void *)` signature;
the pristine source and all its tables stay intact. Meta state is initialized
and freed for drivers which omit it. VIA keeps its drawable alive while its
context retires texture breadcrumbs. These adaptations are compiler/lifetime
fixes, not new hardware features.

Round 3 ASan exposed a second VIA lifetime edge. The official
[Mesa 7.11.2 source](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
(`via_context.c`, `via_screen.c`, `main/framebuffer.c`) embeds the hardware
renderbuffers inside `via_context`, but the drawable owns another framebuffer
reference. Destroying the context before the drawable leaves its attachments
pointing into freed context storage; destroying the drawable first breaks
retirement's drawable access. The platform loader therefore detaches the
retiring framebuffer's attachments and cached depth/stencil references while
the context is alive, retains the drawable/framebuffer shell for upstream
retirement, then releases that shell after context destruction. The other five
platform destructors already release their drawable before the context. SiS
also embeds renderbuffers (`sis_dd.c`), but its earlier framebuffer release
keeps those references within the context lifetime; MGA/i810/Savage/Rage 128
use separately allocated DRI renderbuffers. Pristine Mesa source is unchanged.

## Private capability query

`CIUKI_R3D_DRM / CIUKI_DRM_QUERY` returns the nominated, qualified driver's
`ciuki_drm_info` layout without a display lease, client handle, heap reservation,
clear, DMA allocation or command submission. It validates process, mode
bounds, readiness and generation, accepts a zero generation, and grants no
OPEN/CONTROL/UPLOAD/PRESENT authority. It can run while another client owns the
lease. QUERY branches in the nominated owner perform only layout planning.
The copied worker dispatch bypasses presentation ownership for QUERY only;
OPEN and all mutable calls still revalidate the real lease. Neither DRM nor
legacy render3d metadata queries start qualification through `native_prepare`.
Existing records/constants are reused; no public SDK or kernel ABI layout
changes are introduced.

The private stdcall `opengl32!gl_caps_context(HDC)` creates a capability-only
WGL context for a hidden overlapped window; it creates no visible popup and
requests no lease. It constructs the complete nominated Mesa driver over a
process-local clone of the queried layout. Only the read-only QUERY crosses
the kernel boundary. Private `gl_caps_format(HDC,int)` queries each pixel
format's real color/depth layout, including Wine's fallback ChoosePixelFormat
path. This prevents i810 from selecting D24 merely because the generic GDI
format table contains it. D16 plus stencil is not admitted by this contract.

fx-gtad3d (2026-12-18): both capability questions, the capability context's
probe (`gl_mesa_bind`) and `gl_caps_format`, are asked at the capability
window's client extent clamped to the screen's current mode
(`gl_screen_mode`, the kernel's live display record). On the T23 trial
(boot 187) GTA III's capability window had a 1018x741 client (created at
`SM_CXSCREEN` x `SM_CYSCREEN` on the 1024x768 desktop) when Half-Life set
640x480. Every QUERY then asked for more than the frame buffer (`drm.c`
dispatch: `EINVAL`; `savage3d_owner.c mesa_open`: `EOPNOTSUPP` above the
mode). `wined3d_adapter_init_fb_cfgs` found no format, `wined3d_adapter_gl_init`
failed with WARN "No suitable pixel formats found.", and d3d8 kept an object
without a HAL (`direct3d8:no-hal-gl-refused`). Rationale and sources:

- Microsoft Learn, DescribePixelFormat
  (https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-describepixelformat):
  "The pixel formats that a device context supports are identified by
  positive one-based integer indexes".
- Microsoft Learn, ChoosePixelFormat
  (https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-choosepixelformat):
  "attempts to match an appropriate pixel format supported by a device
  context". A format belongs to the device, not to a window's size.
- Mesa 7.11.2 `savage_xmesa.c` `savageFillInModes`, called once from
  `savageInitScreen`: the GLX configs are built once per screen from its
  depth.
- A window larger than the screen renders at most the screen's extent: the
  full-screen lease is the mode's size.

A window within the screen is asked at its own size, as before. The host
case is `tests/host/win32/d3d9/build.py --driver savage --caps-mode-change
{context,formats}` (16 and 32 bpp). Each Mesa WGL gate also runs
`tests/host/mesa_caps_extent.h` per family. GDI's acceleration ranking
(`pixelformat.c accelerated_formats`) asks at the DC's extent too. It is
all or nothing (`render3d_filter_caps` refuses a width above `max_width`
for every format), so a window larger than the mode marks no format
generic, and nothing changes there. WineD3D chooses the capability window's
format right after creating it, at the then-current screen size. Only a mode
change in that instant leaves the choice unranked (closest match, Z16). That
matters only where Z16 is not admitted at the new depth (a VSA-100, or an
upstream-DDX Savage, at 32 bpp). It is a residual edge, not handled here.

The per-family case picks WineD3D's capability pixel format as production
GDI ranks it. ChoosePixelFormat's choice is used when the family admits it.
Otherwise the case uses the admitted double-buffered format closest to the
request, because the WGL fixtures do not model the render3d
`CIUKI_R3D_QUERY_SYSTEM_GL` ranking. Example: a 32 bpp VSA-100 offers D24S8
only (`tdfx3d_backend.c gl_depth_formats`). The Unichrome fixture's QUERY
now answers the layout `unichrome/mesa_owner.c` plans, at the requested
extent, as production does.

Swapchain contexts (review r1 finding 4). `w32_gl_screen_format`, which the
platform patch's `context_choose_pixel_format` asks for every WineD3D
swapchain context, admits its formats through `gl_caps_format` and so
through the same clamped extent. Example: a device window still at
1024x768 after another program set 640x480, or a windowed device window
larger than the desktop. That window now gets a format at choose time
where it used to get none ("Can't find a suitable pixel format"). This is
Windows-like, because a format belongs to the device. Only the admission
is clamped. The rendering context's OPEN still uses the lease and window
extent, so the failure moves to `wglMakeCurrent`:

- A new context binds CiukiOS's software provider, which
  `context_gl.c wined3d_context_gl_set_gl_context` refuses (its
  `GL_VERSION` has no "Mesa").
- An existing context takes the q3vid lost path.

The outcome equals the earlier refusal. The per-family case checks it on
every gate: at 1018x741, `w32_gl_screen_format` admits exactly the mode's
formats and no format of the other depth, and opens no GPU client.

Depth (review r1 finding 5; pre-existing, no behaviour change here). The
clamp fixes the extent, not the depth. These QUERYs admit only the scanout
depth:

- MGA, `matrox/mesa_owner.c:328`;
- SiS, `sis/mesa_owner.c:25`;
- Unichrome, `unichrome/mesa_owner.c:23`;
- Radeon KMS, `radeon2d/kms_owner.c:559/644/709`;
- i810, which has 16 bpp only.

WineD3D keeps only the formats admitted when the adapter was created
(`ciuki-platform.patch`, `wined3d_adapter_gl_init` fb configs).
Example: on an MGA the desktop is at 32 bpp and another program sets
16 bpp during adapter creation. The adapter then lists only 16-bit
formats, and a later 32 bpp device finds none. A static 16 bpp desktop
does the same already. The Savage QUERY admits both depths; the other
families were not audited for this.

Mode change between the two questions (review r1 finding 6). The mode is
read through USER (`CIUKI_DISPLAY_QUERY`), and the DRM QUERY is a separate
call, so a mode change between them can still be refused. Both capability
questions are therefore asked once more, at most:

- When the mode read again differs from the one the question was clamped
  to, they ask again at once, at the newly clamped extent.
- When the mode is the same and the refusal is transient (`open_transient`:
  `-EBUSY`, `-ETIMEDOUT`, `-EAGAIN`), they ask again after the usual
  `GL_MESA_OPEN_PAUSE_MS` pause.

A final refusal is not retried and costs no pause. These are `-EINVAL`,
`-EACCES` (another generation, quarantined, no admission), `-EOPNOTSUPP`
and `-EIO` with the mode unchanged. So a machine without 3D does not get
slower. `sdk/win32/opengl32/mesa.c caps_ask_again`; the cases are
`CAPS_EXTENT_RACE` in `tests/host/mesa_caps_extent.h` (Savage and i915 gen2
gates): a stale USER mode, EBUSY, EAGAIN and ETIMEDOUT each pass with two
QUERYs, two EBUSY are refused after two, and a final refusal stops after
one.

Per-family case coverage. `tests/host/mesa_caps_extent.h` runs in the WGL
gates of Savage (16 and 32 bpp), i810, Mach64, MGA, Rage 128, Radeon R100
(RV200), R200 (also with the asynchronous CP), SiS and Unichrome (both
desktop depths), Voodoo3, Banshee, VSA-100 and Velocity, nouveau, and i915
gen2 (855GM, in the kernel-dispatch gate). It does not cover:

- the Gallium families R300, NV30, SVGA and i915 gen3
  (`sdk/gallium/frontend.c`);
- Riva 128, S3 ViRGE (S3V), Trident and SiS 315 (`sdk/mesa-historical`,
  `sdk/utah-historical`);
- i740, which is covered only by the d3d9 harness.

These accept read-only displays (`sdk/gallium/frontend.c:181`,
`sdk/mesa-historical/{s3v,trident}_module.c`, `sis315_dri.c`,
`i740/i740_dri.c`, `sdk/utah-historical/riva_module.c:246`). The common
clamp in `opengl32` applies to them, but no host case proves it there.

Rendering/copy commands are refused on capability contexts, including extension
entry points. Client-side constructor register writes are discarded for SiS,
VIA and Savage (with local retirement fences); SiS format probing allocates only clone RAM. The transport rejects
hardware commands and uploads from the clone. A capability context cannot be
promoted to a rendering context or share the global rendering device. A real
rendering context must acquire a live lease and open a separate client.

### Families without a WineD3D HAL (decided 2026-12-19: option 1, lane fx-drmrender)

WineD3D asks its capabilities through a read-only capability context.
CiukiOS's capability context opens no GPU client (`device.c bo_device_open`
sets `read_only=probe` for buffer-object families). Two classic Mesa 7.11.2
drivers cannot build a context without one, so both refuse a read-only
display:

- **nouveau**: NV04 to NV2x, that is RIVA TNT, TNT2, GeForce 256, GeForce2,
  GeForce3, GeForce4 MX and GeForce4 Ti. `nouveau_context.c
  nouveau_context_init` allocates a hardware FIFO channel
  (`nouveau_channel_alloc`), so `sdk/mesa/drivers/nouveau/nouveau.c create`
  refuses `read_only` (line 363).
- **Intel gen2**: classic i915 (`GL_MODULE_FAMILY_I915_CLASSIC`), the 830M
  (0x3577), 845G (0x2562), 852GM/855GM (0x3582), 854 (0x358e) and 865G
  (0x2572): the gen2 PCI IDs of `intel2d/i915/device.c`, taken from Linux
  `include/drm/i915_pciids.h` (the 854 was added in round 3 after review r2).
  `sdk/mesa/drivers/i915/i915.c create` refuses `read_only` (line 479).

On both, `wined3d_caps_gl_ctx_create` fails ("Failed to make caps GL context
current"), and the existing no-HAL fallback applies: d3d8 and d3d9 retry
with `WINED3D_NO3D`, and DirectDraw takes the authored path. Direct3D
objects exist; `CreateDevice` returns D3DERR_NOTAVAILABLE. OpenGL games are
not affected.

This limit comes from CiukiOS's design, not from upstream. Upstream Wine's
`wined3d_caps_gl_ctx_create` makes a real WGL context on the real driver
(winex11, GLX, DRI), and on nouveau that context allocates its channel. The
owner decides, for both families together, between:

1. A capability context that opens a short-lived DRM client (OPEN, then
   CLOSE) for the buffer-object families, as upstream does. It is faithful
   to upstream. Today OPEN needs a live display lease, and another program
   may hold the display, so the kernel would have to admit a client that
   renders nothing without the lease.
2. A capabilities-only answer: the family's GL limits, extensions and
   formats, without a Mesa context. It needs no GPU client. It is a second
   description of each driver that must be kept equal to the real one.

Until then, the nouveau and i915 gen2 WGL gates assert the formats at both
extents and the refused bind (`CAPS_EXTENT_NO_CAPS_CONTEXT`).

**Scope found by fx-d3dbeta (2026-12-19): every buffer-object family.** The
limit is not specific to the two classic drivers above. A capability
context's device is `sdk/mesa/device.c cm_device_probe`. For a
`cm_driver.buffer_objects` family, `bo_device_open` gives the display
`ioctl=control`, and `exchange()` answers -13 to every request of a probe
device (`if(d->probe) return -13`). Every Gallium family creates its
`pipe_screen` through DRM requests on that `ioctl`:

- r300: R300 to R4xx, `sdk/gallium/r300.c` and the radeon winsys `do_winsys_init`;
- nv30: NV30 and NV40, `sdk/gallium/nouveau/nv30_family.c screen_create`
  -> `nouveau_drm_screen_create`;
- i915: gen3, `sdk/gallium/i915.c` and libdrm_intel;
- svga: VMware SVGA II, `sdk/gallium/svga.c`.

The module's `screen_create` (`frontend.c screen_get`) therefore fails on a
probe display, and these families have no WineD3D HAL either. Their host
tests (`tests/host/gallium_r300_test.c`, `gallium_svga_test.c`) build a
read-only display with a working fake `ioctl`, so they never model the
production probe device. On the current tree a WineD3D HAL exists only on
the DRI1 families (Savage, Mach64, Rage 128, Matrox, i810, SiS 300,
Unichrome, Radeon R100/R200 classic, tdfx) and on the GL module families
(i740, Riva 128, S3 ViRGE, Trident, SiS 315).

**Decision (lead, 2026-12-19, on the owner's mandate for the 1.0 Beta):
option 1.** Upstream's model is a render-node client: a GL context on its
own DRM file that needs no DRM master, with the ioctls Linux marks
`DRM_RENDER_ALLOW`. The separate lane fx-drmrender owns this work:

- the DRM client table in `src/kernel/drivers/video/drm/drm.c`;
- the render-minor `drm_file` mapping, with `DRM_RENDER_ALLOW` from the
  Linux v6.1 tables;
- the probe path in `sdk/mesa/device.c`;
- the `read_only` refusals: `sdk/mesa/drivers/nouveau/nouveau.c:363`,
  `sdk/mesa/drivers/i915/i915.c:479` and `sdk/gallium/i915.c:312`;
- the winsys initialisation of r300, nv30, i915 and svga.

Option 2 is rejected under AGENTS.md driver rule 3, because it would be a
second description of a driver. The Direct3D side keeps WineD3D's capability, `CreateDevice`, Reset and lost-device
paths ready for a probe screen that succeeds there; fx-d3dbeta's report
(`build/codex/d3dbeta-report.md`, "Acceptance record for fx-drmrender")
lists the HAL each family must then show. The Wine 9 patch's blend
descriptors cover their renderers (W12, `third_party/wine9-d3d/README.md`).

### Probe cost (decided 2026-12-19: lead decision 2, lane fx-d3dbeta)

With fx-drmrender a capability probe of a render-node family opens a kernel
render client. On i915 and radeon without a KMS provider, and on vmwgfx, that
client's reservation loads the family's Linux module and its close unloads
it. A held render client would block a mode change on i915 without KMS
(the stop refuses with EBUSY while a render client is open), so the probe
cannot stay open; its answer is kept instead.

Before the change the answer was asked:

- by WineD3D at every adapter creation. Upstream `wined3d_init` creates a
  new GL adapter, with its own capability context, for every
  `Direct3DCreate8`, `Direct3DCreate9`, `DirectDrawCreate(Ex)` and
  `DirectDrawEnumerate(Ex)`;
- by the authored DirectDraw at the first `GetCaps` of every object
  (`sdk/win32/ddraw/device.c` -> `glcaps.c`, `DDCAPS2_CANRENDERWINDOWED`).

Windows reads these answers from what the display driver reported:
`DrvGetDirectDrawInfo` "returns the capabilities of the graphics hardware"
in `DD_HALINFO`, which "describes the capabilities of the hardware and
driver", with `ddCaps` and `lpD3DGlobalDriverData`, "the 3D capabilities of
the driver and its device"
(https://learn.microsoft.com/en-us/windows/win32/api/winddi/nf-winddi-drvgetdirectdrawinfo,
https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-dd_halinfo).
No rendering context is created to answer. No Microsoft Learn page found on
2026-12-19 states when the driver is asked again; the answer here belongs to
the display mode and the kernel's display generation.

**Decision (lead, 2026-12-19): the GL capability answer is computed once
per process and display generation, and reused by Direct3DCreate, WineD3D
adapter creation and DirectDraw `GetCaps`; a generation change invalidates
it.** Implementation:

- opengl32 (`sdk/win32/opengl32/mesa.c`): every capability bind that asked
  the kernel is counted (`gl_mesa_caps_probes`) and logged
  (`[gl] mesa phase=caps result=ready|refused|transient generation= family=
  size= depth= probes=`). A successful one records the generation of its
  DRM reply and whether the family's kernel driver presents windows. New
  private exports: `gl_caps_generation` (the current generation: one
  read-only DRM QUERY at the current mode, no client, nothing loaded),
  `gl_caps_recorded_window(bits)` (`gl_caps_window`'s answer for a depth,
  from the record of the current generation, -1 without one) and
  `gl_caps_probes(&last)` (the count and the last result: ready, refused
  final, or refused with EBUSY, ETIMEDOUT or EAGAIN or by a local
  allocation or context failure, which may not hold for the next probe,
  as for `window16`).
- WineD3D (Wine 9 patch W14, `third_party/wine9-d3d/README.md`): the
  primary adapter's answer, with the format tables of both front-end
  creation-flag classes filled on the one capability context, keyed by
  generation, display mode and offscreen rendering mode. Each wined3d
  object gets its own copy (outputs, LUID, creation flags). A final refusal
  is kept; a transient one is asked again.
- Authored DirectDraw (`glcaps.c`): opengl32's record of the current
  generation answers first. Otherwise the module's own answer of the
  generation and depth is used; it survives an opengl32 loaded only for the
  question. Only when neither exists does it create the capability window.
  An answer is kept only when exactly one probe made it, the probe was not
  transient, and the generation did not change meanwhile.

**Does a 2D-only DirectDraw program need a GL capability context?** On
Windows it does not: the bit comes with the HAL information the driver
reported. Here `GetCaps` cannot tell a 2D program from a 3D one, and
`DDCAPS2_CANRENDERWINDOWED` must match what Wine's DirectDraw reports after
the hand-over (fx-d3dsav round 14). So the first `GetCaps` of a generation
still asks, once per process, unless a probe of the process already
answered in that generation.

Residual, a decision for the lead: a DirectDraw-first program probes twice
per generation. The authored `GetCaps` probes before
`QueryInterface(IID_IDirect3D*)`, and WineD3D's adapter probes again at the
hand-over, because WineD3D needs the whole GL state (`gl_info`, formats)
and not only the window bit. Removing the second probe would need
`GetCaps` to create the WineD3D adapter itself, which loads `wined3d.dll`
into every DirectDraw program, 2D-only ones included.

Host evidence: `tests/host/win32/d3d9` `--probe-cost` on every boundary
(`scene.c` `probe_cost7/8/9`), `test_d3dsav.py` `DirectDrawFirstTests`
(`scene.c` `ddraw_first`: the answer from opengl32's record and the answer
of a probe in a new generation agree with Wine's DirectDraw) and
`tests/host/win32/ddraw/test_ddraw.py` `test_authored_caps_once_per_generation`.

### Adapter-creation diagnostics

Wine text (fx-gtad3d item 4, round 2). The fx-oopcom record
`[win32] wine ... class=err channel=winediag function=wined3d_adapter_gl_init`
names the function but not the WARN that explained the failure. ntdll's
Wine debug boundary (`sdk/win32/ntdll/wine_debug.c`) also sends the text of
a WARN or ERR when three conditions hold:

- The message is on the `d3d` or `winediag` channel.
- It comes from one of the functions that create WineD3D's adapter (the
  sites in `wine_text_sites`).
- It is the formatted text that Wine 9 `include/wine/debug.h wine_dbg_vlog`
  passes to `__wine_dbg_output` after `__wine_dbg_header` on the same thread.

Since fx-glcost, `__wine_dbg_get_channel_flags` resolves a channel once, as
upstream does (Wine 10.0 `dlls/ntdll/unix/debug.c` and `dlls/ntdll/thread.c`
`__wine_dbg_get_channel_flags`: the lazy-init bit, then the stored flags):
ERR|FIXME, upstream's `default_flags` without `WINEDEBUG`, and WARN only on
the `d3d` and `winediag` channels, as `WINEDEBUG=warn+d3d,warn+winediag`
would set them. TRACE is off. `__wine_dbg_header` answers -1 for every
message whose text nothing keeps (all but the sites above), so no other
message is formatted; ERR and FIXME are still recorded by class, channel and
function. Before, the flags were masked to FIXME|ERR|WARN at every call and
every WARN of every channel was formatted and discarded. The 32-line budget
is tested before the function name is compared; a function found not to be
a site is remembered by address (64 slots).

The kernel never prints the received text. `diagnostics.c` keeps a table,
`wine_text_lines`, with every ERR and WARN of those functions on the two
channels in the Wine 9 source vendored in `third_party/wine9-d3d`, with the
platform patch applied: 46 lines. Each line is ntdll's sanitized form of the
message, where `#` stands for a decimal conversion, `$` for a hexadecimal
one, and `*` for a string or floating-point one. The kernel matches the
received text against the function's lines and prints:

`[win32] wine-text pid=.. tid=.. class=warn channel=d3d function=wined3d_adapter_gl_init message=No_suitable_pixel_formats_found. values=0:0:0`

- `function` and `message` are the table's own strings.
- A text matching no line prints `message=unlisted`.
- `values` holds the first three numbers, in hexadecimal.

So the record can carry no user or program data, even when a message
converts a string (an output's device name, a GL version string). The log
schema (`apps/hwreport/log_schema.inc`) classifies `class`, `channel`,
`function` and `message` as enums of those strings and `values` as hex, so
the tester log bundle keeps the record whole. `tests/host/test_testerlogs.py`
checks that forged lines leak nothing.
`tests/host/win32/diagnostics/test_diagnostics.py WineTextTableTests`
derives the table from the patched source and compares. The bounds are 32
records per process, plus one `suppressed` line.

Direct3D 8/9 answers (round 2, review r1 finding 3). The platform patch
records each distinct answer of IDirect3D8/9's adapter queries
(`d3d8_ciuki_query`, `d3d9_ciuki_query`; see
`third_party/wine9-d3d/README.md`). The kernel prints, with at most 128
records per process plus one `suppressed` line:

`[win32] d3d-query pid=.. tid=.. version=8 api=GetAdapterDisplayMode adapter=0 args=0:0:0 result=00000000 values=400:300:3c:16`

The `api` must be one of the eleven wrapped methods, the module must be
`d3d8.dll` (version 8) or `d3d9.dll` (version 9), and every field is a
hexadecimal number. Strings are never sent.

Round 3 (review r2 findings 1 and 3). The first answers win, so a long
enumeration could push out the answer that explains an exit. Both bounds now
keep 16 more records for the deciding answers: `GetDeviceCaps`,
`CreateDevice`, any failed call, and an adapter or mode count of 0. In each
module that is 96 records plus 16; in the kernel, 128 plus 16, counted in
`d3d_query_reserved`. A module claims a slot with a compare-exchange that
never passes its cap. It resolves `w32_diag` once in `d3dN_init`, before
`wined3d_mutex_lock`, so no IDirect3D method calls `GetModuleHandleA` under
the program's locks. Tests: `tests/host/win32/d3d9/platform.c`
(`--gl-refused`) for the modules and `tests/host/win32/diagnostics/kernel_test.c`
for the kernel.

The winediag ERR of GTA III alone (round 3 item 4, T23 boot 187, pid 50) is
not an adapter failure. Wine 9 `wined3d_adapter_gl_init` has two winediag
ERRs:

- "Requested invalid GL version" appears only with a `MaxVersionGL` below
  1.0. The platform patch sets 1.5.
- "You are using the backbuffer for offscreen rendering" is printed by every
  adapter that initialises while `ORM_BACKBUFFER` is the setting.
  `ORM_BACKBUFFER` is the platform patch's default (`wined3d_main.c`): the
  period Mesa drivers have no framebuffer objects.

The log fits only the second one. After the ERR, the process looked up
`gl_caps_format`, `gl_caps_gamma` and `gl_caps_window`. Those are the steps
after `wined3d_driver_info_init` in that function: pixel formats, then format
information, then gamma and window answers. The process also has no `no-hal`
record, unlike pid 28 of the same boot. The second adapter (c=32) printed
nothing new because ntdll sends one record per (channel, function) and
process (`wine_debug.c`). The round 2 `wine-text` record names the message.
`tests/host/win32/d3d9 --caps-mode-change=none` (Savage, 1024x768 at 32 and
16 bpp, 1018x741 capability window, no mode change) checks two things: the
adapter keeps its HAL, and the only ERRs of `wined3d_adapter_gl_init` are
that notice.

Protection trace hand-over (round 2, review r1 finding 3). On the T23
trial, GTA III's API trace (fx-gtasd/fx-gtantdll, ntdll
`protect_trace.c`) kept recording through WineD3D's adapter creation.
The review of round 1 measured adapter creation stretched to about 175 s. SafeDisc 2's last step resolves the game's own imports and jumps into the
decrypted game (`docs/validation/fx-safedisc.md` §2 step 14). On the trial,
GTA III's first graphics module (DDRAW.dll, then d3d8.dll) was bound by
that resolution, after every secdrv request and CD check of the protection
(boot 187 disk log: protection records up to line 4397, DDRAW.dll at 4685).
So the first graphics module that `prepare_imports` prepares now closes the
trace. The graphics modules are
`ddraw.dll`, `wineddraw.dll`, `d3dim.dll`, `d3dim700.dll`, `d3d8.dll`,
`d3d9.dll`, `wined3d.dll`, `opengl32.dll` and `ciukigl-*.dll`.

ntdll sends one END with `symbol=handover` and the module name. The kernel
logs `[win32] trace pid=.. tid=.. event=handover module=d3d8.dll`, flushes
the ring with the reason `handover`, and records nothing more. The
protection phase stays in the record. A forged hand-over naming another
module only closes the trace with the reason `end`.

## Limits and evidence boundary

Round 3 follows the lead's final decisions: SiS and Rage 128 share Savage's
missing-combiner policy. No replacement state translator or fabricated
extension is permitted. Wine's DirectDraw Flip/resource renaming and blitter
remain intact, and presentation must use the existing exclusive lease path.

Source tracing of `ddraw_surface1_Flip` ->
`ddraw_surface_update_frontbuffer` -> `ffp_blitter_blit` shows that Wine loads
the renamed offscreen source as a texture before drawing its presentation
quad. `wined3d_context_gl_setup_target` also preserves that source on target
switch. The pinned Mesa MGA `mgastate.c:829` explicitly lacks hardware
Read/CopyPixels and CopyTexImage. Mesa's retained meta CopyTexImage and
CopyTexSubImage helpers call `Driver.ReadPixels`. Therefore the final
GPU-visible copy alone does not establish a zero-readback D3D7 Flip. Removing
the preceding load, aliasing DirectDraw resources to the drawable or admitting
CPU spans would change the stipulated behavior/gate; none is approved here.

The format checks use the actual Direct3D APIs. Microsoft's
[CheckDeviceFormat](https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3d9-checkdeviceformat)
tests resource usage, while
[CheckDepthStencilMatch](https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3d9-checkdepthstencilmatch)
tests the color/depth pairing. Enumeration is recorded separately from actual
sampled draws. [ARB_texture_compression](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_texture_compression.txt)
does not itself imply S3TC. The driver tables and Wine's format queries must
admit DXTn; codec availability cannot be inferred from a chipset name.
For DirectDraw recovery,
[Restore](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-restore)
restores implicit flip-chain surfaces but explicit depth attachments need
their own restoration. Managed texture contents are checked separately.

MGA/i810/VIA D3D8/9 scene/lifecycle results are recorded by exact command in the
implementation report. They are native C -> production WGL -> complete Mesa
-> copied DRM/verifier evidence, not PE32 execution or silicon pixels.
D3D7 remains blocked by its offscreen/presentation path. Missing combiners on
Savage/SiS/Rage 128 prevent claiming arbitrary FFP state correctness even when
Wine returns success. None of Unreal/Quake3 D3D modes, Need for Speed,
Half-Life D3D, Max Payne or GTA III is certified: their exact renderer/state
sets need title evidence, and shader-dependent configurations require the
actual advertised shader hardware. No unsupported retail-title matrix is
invented from game names.

Windowed hardware rendering remains restricted by the existing fullscreen
lease model. Windowed-rendering and fullscreen-gamma capability bits stay clear;
GDI software gamma cannot claim the GPU route. DXT conversion code remains
upstream, but DXTn rendering/conversion is not qualified and the Mesa build's
external DXTn codec remains disabled. Capabilities are not inflated to bypass
those limits. Image, H0/H1 PE execution, retail-title and physical validation
remain lead-owned gates.

## Round 3 qualification matrix

The COM format APIs were exercised on all six driver fixtures. D3D8/9 query
results are identical between versions. The six sampled RGB/alpha inputs are
ARGB8888, XRGB8888, RGB565, XRGB1555, ARGB1555 and ARGB4444. Each selected
format executes single-texture, two-texture MODULATE, source-alpha blending,
lease loss and recovery, plus a hardware draw/presentation after Reset.
Both XYZ vertices with identity world/view/projection matrices and
pretransformed XYZRHW vertices are exercised: 156 format/geometry/depth/version
jobs pass, including D3D7's explicitly draw-only Restore checks.

| Family | Sampled D3D8/9 textures/depth | D3D7 | Enumerated DXT1-5 |
| --- | --- | --- | --- |
| Matrox G400 | Six inputs, D16 and D24X8: pass | Six D16 inputs, draw/Restore: pass; full Flip: fail | NOTAVAILABLE |
| i810 | Six inputs, D16: pass; D24X8 rejected | Six D16 inputs, draw/Restore: pass; full Flip: fail | NOTAVAILABLE |
| VIA UniChrome | Six inputs, D16 and D24X8: pass | Six D16 inputs, draw/Restore: pass; full Flip: fail | NOTAVAILABLE |
| Savage, SiS, Rage 128 | All three measured FFP states fail | Same scene failure before Flip | NOTAVAILABLE |

Every fixture rejects D15S1, D24S8, D24X4S4 and D32 in the D3D8/9 format
queries. D3D7 enumerates D16 and, except on i810, two packed representations
of 24-bit depth without stencil; only D16 draw/Restore was exercised there.
These results concern the nominated fixture configurations, not every chipset
or color-depth configuration of the family.

The missing-combiner failures are measured independently in versions 7/8/9:
single texture uses COLOROP and ALPHAOP MODULATE, ARG1 TEXTURE and ARG2
DIFFUSE, with stage 1 disabled (21 GL errors). Multitexture adds stage 1
MODULATE with TEXTURE/CURRENT, and the alpha scene also uses
SRCALPHA/INVSRCALPHA blending (28 errors each). Wine's own calls and handlers
remain intact. Those counts are failed states, not emulated success.

The [S3TC specification](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_compression_s3tc.txt)
defines compressed block inputs independently from general texture compression.
Mesa 7.11's `main/texcompress_s3tc.c` requires external libtxc_dxtn to populate
its software fetch/compression hooks; this build disables that dependency.
The three combiner-capable drivers also lack explicit S3TC cases in their
texture-format selectors. Wine's builtin DXT blit decompressor is not proof
of an admitted sampled-texture path. Thus DXTn is measured unsupported here;
the directive's requested compression/conversion path remains open.

Retail qualification is still empty: Unreal D3D renderers, Need for Speed
(version unspecified), Half-Life D3D, Max Payne and GTA III need their actual
renderer/configuration and title execution. Matching one of the failed states
above rules out that configuration on the missing-combiner families; passing
these state fixtures alone does not qualify a title. The released
[Quake III Windows renderer](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_glimp.c)
uses WGL/OpenGL; a requested Quake3-engine Direct3D mode needs the specific
game/renderer rather than being inferred from the engine name. Shader-required
settings remain unavailable when the queried pixel-shader version is zero.

## Round 4 readback and compression contract

The final lead amendment permits an application's render-target Lock to use
Wine's own readback. Source comparison with
[Wine 9 surface Lock](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/surface.c)
and [texture mapping](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/texture.c)
confirms that this differs from rasterizing a primitive on the CPU. The host
fixture will scope attachment access to that explicit API operation, verify
the returned bytes independently of the command observer, and continue to
reject attachment access during draws. Mesa's paired span-end synchronization
must preserve the read-only attachment contents. Its total span counter stays
visible; explicitly requested readback is accounted for separately.

Wine's internal Flip target switch also calls CopyTexSubImage; the retained
Mesa `drivers/common/meta.c` implementation calls Driver.ReadPixels. This is
an internal resource-preservation copy rather than an application Lock. The
request to clarify whether that internal readback is also permitted remains
separate; it does not authorize silently widening the application-Lock gate.

The DXT amendment resolves the previous codec decision: only real
`GL_EXT_texture_compression_s3tc` / `GL_S3_s3tc` support permits advertised
DXT formats. [Wine's format table](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/utils.c)
already keys the DXT entries to S3TC. The
[S3TC specification](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_compression_s3tc.txt)
distinguishes these formats from generic texture compression. Tests must
compare actual Mesa extension strings with the COM format queries/enumeration;
there is no fabricated decompression path or requirement to enable a codec on
the fixtures that do not advertise S3TC.

The new Lock test exposes an upstream i810 span-initialization mismatch:
`common/drirenderbuffer.c` overrides the two-byte color format to RGB565 and
sets InternalFormat to GL_RGB, while `i810span.c:i810SetSpanFunctions` only
installs its RGB565 callbacks for GL_RGBA. The official Mesa archive confirms
both branches. The loader must invoke that original RGB565 callback installer
for the actual RGB565 front/back attachments, retaining their real metadata.
This supplies existing read functions; it implements no pixel conversion or
rendering path of its own. The full draw/Reset and WGL gates must still pass.

VIA's Lock path received the correct synchronized attachment bytes but returned
zeros because its embedded color renderbuffer still had Width/Height zero.
The original `viaMakeCurrent` resizes the framebuffer before adding those
embedded attachments in `calculate_buffer_parameters`. The platform loader
therefore calls Mesa's existing `_mesa_resize_framebuffer` after MakeCurrent,
so its original AllocStorage callbacks receive the drawable dimensions. This
fixes clipping metadata and also covers the newly attached depth buffer; no
readback/conversion algorithm or vendor-source change is added.

After the VIA size repair, Wine restores the locked target using its existing
GPU quad. The independent host packet observer assumed every triangle packet
was an unconnected triangle list. Mesa's original `via_tris.c` and
`via_3d_reg.h` also encode triangle strips/fans using AFP vertex cycling. Decode
those actual command bits and count N-2 triangles for those modes; retain the
list multiple-of-three check and reject unknown modes. The production command
verifier is unchanged. This is an observer correction, not a fallback waiver.

The final UBSan matrix has 174 passing jobs: 120 D3D8/9 sampled-scene/Reset
jobs, 36 separate D3D7 draw/Lock/Restore jobs, and 18 format enumerations.
The sampled inputs, two geometry paths and supported depth pairings are the
same as in round 3. Each D3D7 readback job checks all returned transport pixels
after each scene and again after Restore. D3D8/9 and ordinary D3D7 draw jobs
still require zero attachment access; only the explicitly scoped application
Lock accounts for its readback spans. That mode cannot run with Flip enabled.

All six fixtures lack S3TC and DXT1-5 remain absent from their actual D3D
format capabilities. Under the final compression decision, this is supported
enumeration behavior rather than an outstanding codec implementation request.
The native fixtures still do not establish silicon pixels or retail titles.

Complete default D3D7 Flip still fails the independent attachment-access gate
on Matrox, i810 and VIA, while their D3D8/9 complete default gates pass. No
internal Flip readback is implicitly permitted by the application-Lock test.
Savage/SiS/Rage 128 retain their documented missing-combiner failures.

The broader VIA owner regression still expected QUERY to require a lease,
contrary to the already approved private query contract. Its assertion now
checks successful lease-free metadata access with zero allocations, MMIO,
client and handle changes, and separately checks that OPEN still requires a
lease. No production permission or validation rule changed for that repair.

## Round 5 GPU presentation contract

The 06:45 lead decision prohibits internal Flip readback. Comparing
[Wine's surface rotation](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/ddraw/surface.c),
[drawable selection](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/texture.c)
and [target activation](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/wined3d/context_gl.c)
shows that calling SwapBuffers on an independent offscreen target would also
lose its orientation and retained contents. Microsoft's
[Flip contract](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-flip)
requires the previous front allocation to become the back allocation. A
copy-only WGL swap cannot implement that exchange by overwriting one plane.

Platform glue therefore binds the two allocations of a compatible exclusive
DirectDraw flip chain to the existing GL_FRONT/GL_BACK drawable planes before
rendering. Wine keeps its resource and parent rotation. A private source-aware
swapchain presentation selects the plane of the newly visible allocation;
opengl32's existing SwapBuffers path finishes Mesa and issues DRM PRESENT for
that plane, without the intermediate back-to-front copy. Both allocations
remain intact. Ordinary D3D8/9 presentation retains the regular WGL swap path.
No texture/state translation, software copy or extension fabrication is added.

The additive PRESENT_PLANE opcode uses the existing `resource` field to select
CIUKI_DRM_FRONT or CIUKI_DRM_BACK. Older kernels reject this opcode, so a mixed
runtime cannot silently present the wrong plane. Legacy PRESENT stays intact.
The dispatcher rejects other selectors. A private optional
driver callback admits the second plane only where the existing GPU presenter
can copy it to the visible surface. The same lease, owner, handle and generation
checks apply. Selected-plane presentation never changes the guarded allocation
layout. Matrox, i810 RGB565 and VIA supply this callback; unsupported providers
fail rather than reading pixels or drawing with GDI. The upstream Mesa driver
renderbuffer selection and rendering code remain unchanged.

The private opengl32 selector is per-context, one-shot and consumed even on
failed SwapBuffers. Capability contexts and software contexts reject it.
Application Lock retains Wine's separate, explicitly requested readback path.
Bindings are detached before swapchain destruction. Only matching two-plane,
single-level, same-format exclusive chains use this route. Unmatched 3D flip
chains return UNSUPPORTED before any source load or legacy presentation.
The GL swapchain's backup-DC/partial-copy GDI path returns NOTAVAILABLE rather
than downloading the attachment. Explicit application Lock remains separate.

The packet oracle also exposed an MGA drawable-address bug in the retained
Mesa snapshot. `mgastate.c:mgaDDDrawBuffer` selects the correct destination,
but `mga_set_cliprects` immediately replaces it with `drawOffset`, which the
driver only initializes at context creation. Consequently GL_FRONT draws
still reached the back allocation. The loader now flushes the pending batch,
binds the correct front/back drawable address, then invokes the original
DrawBuffer callback. All state/cliprect/packet generation remains upstream;
the vendored bytes are unchanged. The three family gates inspect independently
decoded destination addresses as well as the presentation selector, so a
correct PRESENT request cannot conceal drawing into the wrong allocation.

VIA's owner guard layout includes scratch storage relative to the original
front allocation. Its selected-plane presenter therefore takes the source
separately while checking the original layout, rather than swapping the layout
fields. The owner fixture caught this distinction and now verifies both planes
and their retained bytes through the actual GPU blitter. i810's selected-plane
route explicitly rejects the existing CPU conversion to a 32-bit desktop.

Final round 5 host evidence has 213 passing UBSan jobs: 36 complete D3D7
Flip/recovery jobs, 36 separate application-Lock jobs, 120 D3D8/9 sampled
scene/Reset jobs, 18 capability enumerations and three unmatched-chain
rejections without presentation/readback. Matrox G400, RGB565 i810 and
VIA pass the six sampled formats and both XYZ/XYZRHW paths. The first two
families use independent register/ring decoders; VIA also verifies both
retained source allocations through its owner engine model. No native fixture
certifies silicon pixels, PE32 execution or a retail title.

All 24 native ASan/UBSan paths and three WGL regressions reach their teardown
assertions without address/undefined-behavior diagnostics, then fail the
default LeakSanitizer scan under the sandbox's ptrace restriction. The required
ABI section likewise passes all 4,242 contract assertions before LSan fails;
its separate UBSan oracle and devctl uniqueness check pass. These process
failures are not leak-clean acceptance. No leak option or sandbox policy was
changed. The graphics candidates remain unqualified until that evidence and
the lead-owned integration/runtime/title/hardware gates are complete.

## fx-d3dsav (2026-11-22)

Direct3D through DirectDraw is selected automatically for Direct3D clients,
with a per-process fallback to the authored DirectDraw when the GL provider
refuses WineD3D; Savage exposes S3TC (libtxc_dxtn linked into Mesa) and the
legacy texture-environment validator accepts DXT1-5. Design record:
[direct3d-savage-qualification.md](direct3d-savage-qualification.md).

Round 2 (lead decisions 2-5): the process start classifies the executable and
its static DLL closure (IID_IDirect3D* or the Direct3DCreate8/9 imports) and
gives a Direct3D process Wine's DirectDraw for every `ddraw.dll`, also
`LoadLibrary`; with the GL provider refused, Direct3D 8/9 objects exist over
NO3D (`D3DERR_NOTAVAILABLE` at device creation) and the authored DirectDraw
offers Direct3D without a HAL; windowed rendering is advertised and
full-screen gamma goes to the S3 Savage colormap; the Savage fixture models
the trial machine's texture heaps (Mesa's 1024 maximum). Same design record.

Round 3 (2026-11-23): `d3dsav.exe` gains windowed Direct3D 7 (`7 [frames] w`,
the DirectX 7 SDK windowed framework) and bounded runs (exception filter and
watchdog records); the loader's deferred `ddraw.dll` binding reopens
read-only IAT pages through its own services; `wined3d/utils.c`
`sampler_texdim` follows the legacy texture-environment decision after a
blit. Windowed Direct3D 7 still reads its render target back at every Blt in
backbuffer offscreen mode (no FBOs): measured, readback-free present proposed
in the same design record (section 6).

Round 4 (2026-11-23, lead decision 1 on round 3): a windowed Direct3D 7
target of the window's client size is bound to the window drawable's back
buffer (`wined3d_swapchain_bind_window_target`, at device creation, where the
family presents windows: `cm_driver.window_present`, asked through
`opengl32!gl_present_source(dc, 0)`), and DirectDraw presents a full-window
`Blt` of it with the drawable's own swap (the DRI1 back-to-front copy, then
the front plane to the window's visible boxes) instead of reading it back.
`wined3d_context_gl_setup_target` reads it out of `GL_BACK` before another
target draws there; families without window presents keep the round 3
route. Design record section 7; the measurements there come from the Savage
fixture (`--windowed`, `--no-window-present`).

Round 6 (2026-11-23, lead decision 1 on round 5): windowed rendering is
reported only where it reaches the screen. The private
`opengl32!gl_caps_window(HDC)` answers, over the read-only capability
context, whether the nominated family presents windows
(`cm_driver.window_present`, Savage) on a desktop of the window region's
depth (32 bpp); WineD3D keeps it as `ciuki_window_rendering`, sets
`WINED3DCAPS2_CANRENDERWINDOWED` / `WINEDDCAPS2_CANRENDERWINDOWED` only then,
answers `CheckDeviceType` with `Windowed` TRUE `WINED3DERR_NOTAVAILABLE`
otherwise and refuses a windowed GL swapchain before any context or window
region; DirectDraw refuses `CreateDevice` without a swapchain
(`DDERR_OUTOFMEMORY`) and no longer destroys the application's window when
its swapchain is refused. The DirectDraw emulation adapter (NO3D) keeps the
upstream bit. Design record section 9.1.

Round 7 (2026-11-23, lead decision 1 on round 6): on an adapter without
windowed rendering, a full-screen Direct3D 8/9 device's `Reset` (or
`ResetEx`) to `Windowed` TRUE fails with `D3DERR_INVALIDCALL` before
anything changes and leaves the device "not reset" (the Windows state after
a failed Reset, Wine `tests/device.c` `test_reset`); a full-screen Reset
restores it. `d3d8.dll` and `d3d9.dll` re-recorded. Outside the Wine tree:
the Mach64 Mesa adapter answers a capability context's `DRM_MACH64_FLUSH`
and `DRM_MACH64_IDLE` as the module's idle ring does, so WineD3D's adapter
probe no longer exits the process on a Mach64. Design record section 10.

Round 8 (2026-11-23, lead decisions on round 7): a full-screen Direct3D 7
program's `SetCooperativeLevel` while its device exists. Every level change
replaces WineD3D's swapchain (upstream); the device's flip chain (or window
target) is now bound to the new swapchain at the end of the level change and
after `SetDisplayMode` resizes it (before: every later Flip
`DDERR_UNSUPPORTED`). Where the adapter cannot render windowed, a change to
the normal level keeps the device's full-screen swapchain, parked (its state
windowed through `wined3d_swapchain_state_set_fullscreen` without a mode
change, nothing presented through it, no further device on it) instead of
leaving the device without one (before: a NULL dereference at its next
draw); `SetCooperativeLevel` answers `DD_OK` and the exclusive surfaces are
lost, as on Windows (`tests/ddraw7.c` `test_lost_device`). A plane bound
again starts current in the new drawable with undefined contents. One
upstream undefined-behaviour fix (`context_resource_released`, NULL
`current_rt`). `ddraw.dll` and `wined3d.dll` re-recorded. The fixture also
runs a Direct3D 9Ex device through `ResetEx` (Windows: no not-reset state
after a refused `ResetEx`, `tests/d3d9ex.c` `test_reset_ex`). Design record
section 11; section 11.3 records the open case of a normal-level DirectDraw
without a device on those families (no swapchain, 2D operations crash).

Round 9 (2026-11-23, lead decisions on round 8): DirectDraw at the normal
level without a device on an adapter without windowed rendering (11.3)
runs WineD3D's own CPU path. DirectDraw asks the GL adapter for the
upstream no3d swapchain (private `WINED3D_SWAPCHAIN_CIUKI_CPU`: GDI
presentation of a system-memory front buffer into the swapchain window's
DC, the authored DirectDraw's route), and the GL device, while that
swapchain exists or while it has no 3D at all, acquires a context without
GL, blits and clears with the upstream CPU blitter, keeps textures and
buffers in system memory (the no3d location operations) and allocates no
buffer object. Lock, Blt, stretching, colour fill, GetDC, the primary
through its clipper window, Restore and SetDisplayMode work there with no
GPU client; Direct3D devices stay refused there; a device released while
its swapchain is parked leaves the same state. Back at full screen the GL
swapchain's device uploads those surfaces from system memory. Two latent
upstream defects found on the way (a freed declaration array freed again
by the next swapchain without 3D; a stale render window taken for
DirectDraw's own and destroyed) and NULL guards for a failed swapchain
creation. `ddraw.dll` and `wined3d.dll` re-recorded. `d3dsav.exe` gains
"c" (the cooperative level set again with the live device; the normal level
and back where the HAL cannot render windowed). Design record section 12.

Round 10 (2026-11-23, lead decisions on round 9): DirectDraw 2D at the
normal level while a Direct3D device keeps its full-screen swapchain parked
(round 8) on an adapter without windowed rendering. DirectDraw marks the
parked swapchain in WineD3D (private export `wined3d_swapchain_ciuki_park`);
while it is the implicit swapchain, Blt, colour fills, Lock/Unlock and
surface DCs run in a CPU scope of the device (round 9's CPU context, CPU
blitter and system-memory locations; no GL call), and the primary is drawn
through GDI into its clipper window, as the authored DirectDraw and the
GDI-presented swapchain do. The device's draws keep the GL context
(invisible on these families). Ownership rule: the map binding is the CPU
path's, the drawable the device's; GPU-only contents are not read (no lease;
Windows loses those surfaces at the level change), the drawable stays valid
under CPU writes, and the device's clears of a drawable-current target stay
on its context. The end of a parked swapchain keeps a current map binding
(upstream discarded it, so a Blt from a surface written at the normal level
did nothing after the device's release) and marks device-drawn targets as
having left their drawable. `d3dsav.exe` gains "2" (2D at the normal level
without a device, read back through Lock and the window DC) and
acceptance case `acc-d3dsav-d3d7-2d`. Design record section 13.

Round 11 (2026-11-23, lead decisions on round 10): a primary created at the
exclusive level while a Direct3D device lives keeps the device's state,
render target, depth view and a stateblock being recorded (saved and
restored around upstream's `wined3d_device_reset` exactly as upstream's
`ddraw_set_cooperative_level` does; Windows keeps them across the level
change in Wine's `test_coop_level_d3d_state`), record
`direct3d:primary-device-state-kept`. `SetRenderTarget` applies
CreateDevice's binding rule to the new target, so a flip chain created after
the level change for a device created on a window or offscreen target is
bound and its Flips present instead of `DDERR_UNSUPPORTED`. A target whose
drawable contents a resource unload discards is marked as having left its
drawable (round 8), so its next clear stays on the GPU. The same reset still
discards the contents of every video-memory surface (upstream resource
unload; open decision). `ddraw.dll` and `wined3d.dll` re-recorded. Design
record section 14.

Round 12 (2026-11-23, lead decisions on round 11): upstream Wine 9.12 commit
`69138c85` ("ddraw: Preserve d3d device state in ddraw_surface_create()",
backported): a primary created at the exclusive level resizes the swapchain
with `wined3d_device_reset(..., reset_state = FALSE)` and no stateblock reset,
as Wine's conformance test `test_d3d_state_reset` (commit `8911dd0b`) records
for Windows. WineD3D therefore unloads nothing there: video-memory surfaces
keep their contents (a texture loaded before the primary is no longer
sampled uninitialised), with no readback. Round 11's stateblock save/restore
is dropped; its render-target/depth-view restore stays (the reset still
unbinds the views). Record `direct3d:primary-contents-kept`. `d3dsav.exe 7
<frames> r` and `acc-d3dsav-d3d7-retarget` give the trial machine's evidence.
Only `ddraw.dll` is re-recorded. Design record section 15.

fx-wormsdd (2026-11-23) supersedes the load-time selection of rounds 1-3: the
loader classifies no module (an IID constant in an image is no proof of use:
Worms Armageddon's DirectX2D.dll carries the dxguid table and draws in 2D);
the authored DirectDraw hands a pristine object to Wine's DirectDraw at the
program's `QueryInterface(IID_IDirect3D*)` and later objects of that process
are Wine's. `config/wine9-d3d.json` `selection` still describes the round-2
rule until the next Wine record (its text lives in `scripts/win32/wine9_d3d.py`,
part of the recipe hash). Design record section 16.

Round 14 (2026-11-24, lead decisions on round 13): (1) the authored
DirectDraw's `DDCAPS2_CANRENDERWINDOWED` asks the windowed-rendering question
Wine's DirectDraw asks (`sdk/win32/ddraw/glcaps.c`: opengl32's
`gl_caps_window` over a capability context of a hidden window at the object's
display depth), so a program that reads the caps before its first
`QueryInterface(IID_IDirect3D*)` sees what Wine's DirectDraw reports after the
hand-over. (3) Upstream Wine fixes after 9.0 (driver method rule 3), batches
B1-B8 of fx-cxwinefix's selection, backported as they are into the platform
patch with their conformance hunks; focused regressions in
`tests/host/win32/d3d9/backport.c` where upstream has none; the record's
`selection` text now states fx-wormsdd's QueryInterface rule. (4) A separate
test build of the Wine 9 ddraw/d3d8/d3d9 conformance programs
(`tests/host/win32/d3d9/conformance.py`, the PE recipe keeps
`--disable-tests`) and their H1 run (`test_conformance.py`). Per-commit list:
`third_party/wine9-d3d/README.md`; design record section 18.

## fx-d3dbeta (2026-12-19): the open Direct3D items of fx-d3d89 for the 1.0 Beta

Evidence: `build/codex/d3dbeta-report.md` (host only; the lead runs QEMU).

- **Alt+Tab under the present lease.** The native boundaries' Direct3D 8/9
  scene (`tests/host/win32/d3d9/scene.c` `alt_tab89`) drops the lease and
  the focus under a full-screen device and gives them back, as USER does at
  Alt+Tab. It checks Windows' lost-device sequence, from Wine 9
  `dlls/d3d8/tests/device.c` and `dlls/d3d9/tests/device.c`
  `test_lost_device` (tests that pass on Windows) and Microsoft's "Lost
  Devices (Direct3D 9)": while inactive, `TestCooperativeLevel`, `Present`
  and `Reset` return `D3DERR_DEVICELOST` and nothing is presented. Active
  again, `TestCooperativeLevel` returns `D3DERR_DEVICENOTRESET` and
  `Present` keeps `D3DERR_DEVICELOST` until `Reset`. Then the device
  presents under the new lease at its own mode, and a managed texture
  survives. At a mode other than the desktop's, the deactivation restores
  the desktop mode (Wine 9 `wined3d_swapchain_activate` ->
  `wined3d_restore_display_modes`) and the `Reset` sets the game's mode
  again. The sequence runs on every boundary. Wine's d3d8/d3d9 code needed
  no change.
- **Mode change through `Reset` on every boundary.** The fixed-size
  boundaries (Matrox, Rage 128, SiS, Unichrome, i810, i740) lay out at the
  current mode as their production owners do, and refuse an OPEN larger than
  the mode (`D3D_MODE_CHANGES`, `D3D_OPEN_SIZE`). `mode_reset89` then runs
  320x240 <-> 640x480 on all of them, as before on Savage, Mach64, Radeon and
  tdfx.
- **Direct3D 7 windowed swap.** The Mach64 and i740 boundaries now export
  the DRI1 swap (`D3D_SWAPS`, `D3D_SWAP_PLANES`). The Mach64 mock records
  the planes of its `FRGD_SRC_BLIT` swap; the i740 boundary decodes
  `i740_swap_buffers`' `I740_3D_BLT` copy. Every DRI1 family now passes
  Direct3D 7 windowed.
- **Vertex shaders on the G400 and the R200.** Two defects stopped a vs_1_1
  draw on the G400: Mesa leaves unwritten ARB vertex-program results
  undefined, and the fake projective-texture clip interpolation of mga and
  i810 was wrong. Wine 9 patch W13 (`third_party/wine9-d3d/README.md`) and
  the Mesa core change `0002`
  (`third_party/mesa-7.11.2/CORE-PATCHES.md`) fix them. `scene.c`
  `vshader89` draws a clipped vs_1_1 quad under Direct3D 8 and 9 on both
  families. The audit of the defect's class found the same wrong
  projective-texture clip interpolation in mach64's own template
  (`mach64_native_vbtmp.h`, numbered patch `MACH64-0002`,
  `docs/validation/fx-mesamach64.md`), which a texture matrix or a projected
  texture transform (`D3DTTFF_PROJECTED`) reaches in fixed function. It also
  found it in Mesa 6.5.3's trident build, which belongs to lane fx-gpuhist
  (report, lead items).
- **Blend factor.** W12 exempts NV1x/NV2x nouveau and Intel gen2 from W3,
  as W6 exempts R200. These families get their HAL with fx-drmrender
  (section "Families without a WineD3D HAL").
- **Probe cost.** One GL capability probe per process and display
  generation for Direct3DCreate8/9, WineD3D adapters and the authored
  DirectDraw's `GetCaps` (section "Probe cost"; Wine 9 patch W14).

Deviations from Windows (decisions in the report):

- A vs_1_1 shader on a software-vertex-processing device is refused
  (`CreateVertexShader` `D3DERR_INVALIDCALL`) where the GL has no vertex
  program. That is every family with a HAL today except the G400 and the
  R200. Of the families fx-drmrender gives a HAL, only nouveau NV04-NV2x
  has none; Intel gen2 runs upstream's software vertex stage
  (`intel_extensions.c`, `intel_render.c`). Windows'
  runtime runs vertex shaders on the CPU under software vertex processing;
  no Microsoft Learn page found on 2026-12-19 states it, so it needs a check
  on Windows. WineD3D has no CPU vertex-shader path (`shader.c`
  `shader_set_function`).
- The R200 reports no pixel shader. Windows' R200 driver reports ps_1_4;
  Wine 9 has no `GL_ATI_fragment_shader` shader backend (only its
  fixed-function replacement, `ati_fragment_shader.c`).
- WineD3D sets `D3DDEVCAPS_HWTRANSFORMANDLIGHT` on every adapter (upstream
  `directx.c` `wined3d_get_device_caps`), including families with no
  transform hardware.

### Lead decisions on the deviations (2026-12-19, fx-d3dbeta round 2)

The lead decided to keep upstream Wine 9 and Mesa 7.11.2 behaviour for
every deviation and item fx-d3dbeta's first round left open. Each stays as
recorded:

- **D1, vs_1_1 under software vertex processing.** No CPU vertex-shader path
  in WineD3D and no vertex-program stage added to classic drivers. A shader
  above the backend's `vs_version` is refused with `WINED3DERR_INVALIDCALL`
  (Wine 9 `shader.c`). Mesa 7.11.2 runs `GL_ARB_vertex_program` on the CPU
  only in mga, r200 and the Intel classic driver (gen2 included); the other
  classic drivers report `VertexShaderVersion` 0.0.
- **D2, R200 pixel shaders.** No `GL_ATI_fragment_shader` shader backend
  (Wine 9 has only its fixed-function replacement, `ati_fragment_shader.c`).
- **D3, `D3DDEVCAPS_HWTRANSFORMANDLIGHT`.** Set on every adapter, as
  upstream `directx.c` `wined3d_get_device_caps` does.
- **D4, D5, D6, the authored DirectDraw.** No change. It refuses the
  exclusive level on another thread's window (`sdk/win32/ddraw/native.c`),
  answers `DDERR_UNSUPPORTED` to `IDirect3DTexture(2)::Load` on a display
  without a HAL, and neither subclasses nor resizes the window at the
  exclusive level. Wine 9's own DirectDraw, used by programs with the
  `ddraw-wined3d` shim, behaves as Windows on all three.
- **D7 and L6, the probes of a DirectDraw-first program.** The authored
  `GetCaps` keeps its capability probe for `DDCAPS2_CANRENDERWINDOWED` (once
  per process and display generation), and WineD3D's adapter probes again
  at the hand-over: two probes per generation. Wine's DirectDraw also
  creates its WineD3D adapter, and with it a GL context, when the object is
  created.

### fx-d3dbeta round 2 (2026-12-20): HALs through the render-node probe screens

Evidence: `build/codex/d3dbeta-report.md`, section "Round 2" (host only).

- **NV04 to NV2x (classic nouveau).** New boundary
  `tests/host/win32/d3d9/mesa_nouveau_boundary.c`: Mesa 7.11.2's
  nouveau_vieux driver over the Linux v3.3 nouveau DRM stand-in
  (`tests/host/mesa_nouveau_mock.h`) behind `drm.c`. The capability screen
  opens a render client under the Linux v6.1.100 render-node permission
  (fx-nvops's render minor). RIVA TNT (NV04), GeForce2 MX (NV11) and
  GeForce4 Ti (NV25) get their HAL with D3D7/8/9 full screen, windowed,
  Alt+Tab, `Reset` and the probe cost passing. NV04 reports OpenGL 1.2, two
  stages and no `BLENDFACTOR`; NV11 and NV25 report OpenGL 1.2 too, not 1.3
  as the round-1 record predicted: Mesa 7.11.2 derives the version from the
  extensions (`version.c` `compute_version`: 1.3 needs cube maps, texture
  compression, border clamp and multisample, among others), and nouveau_vieux
  adds only `GL_ARB_texture_env_dot3` on NV1x/NV2x (`nv10_context.c`,
  `nv20_context.c`). Two and four stages, `BLENDFACTOR` through W12.
  Vertex shaders 0.0, pixel shaders none. The GeForce4 Ti 4600 (0x0250) is
  outside Wine 9's card table (it has the Ti 4200, 0x0253), so it is
  described as reported, driven by WineD3D (`wined3d.dll`), by the existing
  rule of `wined3d_ciuki_gpu_description`. Without the render minor (this
  tree's nv2d driver table has no `open_render`; fx-nvops is not merged)
  the probe screen is refused and d3d8, d3d9 and DirectDraw take the
  no-HAL paths (`--driver nv11-norender --gl-refused`).
- **Intel gen2 (classic i915, i830 context).** New boundary
  `tests/host/win32/d3d9/mesa_i915_boundary.c`: the 852GM/855GM on the
  Linux v6.1.100 i915 module, the gen2 GPU model, the linuxdrm adapter and
  the intel2d platform, through the i915 wire's 64-bit seam. The HAL
  matches the record: OpenGL 1.3, the GLSL vertex pipe (software vertex
  shaders; Direct3D 8 VS 1.1, Direct3D 9 VS 2.0), no pixel shader, four
  stages, `BLENDFACTOR` through W12, the `vs_1_1` draw passes. Direct3D 8
  and 9 pass full screen and windowed; Direct3D 7 passes windowed. The
  probe cost passes. Full-screen Direct3D 7 stops at the scene's transport
  failure (below).
- **Intel gen3 on the classic driver (the E7221).** The same boundary with
  `D3D_I915_GEN3` (`--driver i915e7221`): the E7221 (0x258a), the only gen3
  chip CiukiOS gives the classic i915 driver (`i915_platform.c`; the 915G/GM
  and 945G/GM/GME use the Gallium i915 module), on the gen3 GPU model with
  its MCHBAR/IFP setup. The HAL matches the record: OpenGL 2.1 with GLSL
  1.20, eight stages, Direct3D 8 VS 1.1 and PS 1.4, Direct3D 9 VS 2.0 and
  PS 2.0 (`ARB_fragment_shader` under the default driconf
  `fragment_shader`). The scene's new `pshader89` draws `ps_1_1` on
  Direct3D 8 and 9 and `ps_2_0` on Direct3D 9, and asserts
  `D3DERR_INVALIDCALL` where the family reports no pixel shaders, as on
  Windows. Direct3D 8 and 9 pass full screen, windowed and the probe cost;
  Direct3D 7 passes windowed and stops full screen at the same
  `i915.c` sticky present as gen2 (below).
- **W16** (`third_party/wine9-d3d/README.md`): the full fixed-function
  varying set counts the colours and the fog coordinate on a legacy context
  too. On the E7221 (`MAX_VARYING_FLOATS` 32) the pipeline wrote eight
  texture coordinates and the colours, the GLSL link failed (40 > 32) and
  the next draw crashed in Mesa's software clip path.
- **Mesa 7.11.2 core: the texture matrix stacks** (`sdk/mesa/patches`
  0005-0007, `third_party/mesa-7.11.2/CORE-PATCHES.md`). Mesa 7.11.2 has 16
  texture matrix stacks (`MAX_TEXTURE_UNITS`) but `glActiveTexture`
  accepts every combined image unit (32 on gen2, 24 on the E7221).
  `_mesa_ActiveTextureARB` pointed the current stack at
  `TextureMatrixStack[unit]` for any accepted unit in `GL_TEXTURE` mode, so
  `_mesa_meta_end`, which restores unit 31 after WineD3D bound its dummy
  textures to every combined unit, read past the array (UBSan,
  `texstate.c:322`). OpenGL 2.1 sections 2.11.2 and 6.1.2 make a texture
  matrix command or query at a unit at or above `MAX_TEXTURE_COORDS`
  `GL_INVALID_OPERATION`; the patches do that in `matrix.c`, `get.c` and
  `texstate.c`, and `mesa_common.inc` `texture_matrix_units` checks it on
  every family.
- **Mesa 7.11.2 GLSL optimiser: `killed_all` initialised** (patches
  0008-0010, backported from Mesa 21.3.9
  `opt_copy_propagation_elements.cpp` and `opt_constant_propagation.cpp`,
  which set it in the constructors). The visitors read the flag before
  any write (UBSan on gen2: bool values 117 and 167).
- **Host sanitizer: `src/glsl/ralloc.c` without `-fsanitize=function`.**
  ralloc's destructor callback calls C++ destructors through a
  `void (*)(void *)` pointer by design (Mesa 21.3.9 `util/ralloc.h`
  `DECLARE_ALLOC_CXX_OPERATORS_TEMPLATE` does the same). The exemption is
  per file and host-only (`sdk/mesa/build.py`).
- **W15** (`third_party/wine9-d3d/README.md`): a sampler object's depth
  comparison only with `GL_ARB_shadow`. The i830 context exports sampler
  objects without it, and the first Direct3D 9 sampler raised
  `GL_INVALID_ENUM`.
- **opengl32 `glGetError` and a sticky device error**
  (`sdk/win32/opengl32/mesa.c` `gl_mesa_dispatch`). A failed submission is
  sticky in the family's cost record. opengl32 raised it before and after
  every `glGetError`, so `glGetError` never returned `GL_NO_ERROR` after a
  device error and WineD3D's `checkGLcall` loop (`wined3d_check_gl_call`,
  which reads errors until `GL_NO_ERROR` as OpenGL 1.5 section 2.5 says)
  never ended. `glGetError` now reports the sticky error once per failure.
  `cm_cost` has no failure counter, so a later failure is told apart from
  the one already reported by the device's work since that report: an
  error code that changed, or a submission, draw, command, vertex, upload
  or software-span counter that moved. A `glGetError` loop moves none of
  them. A cleared error (savage.c clears it when it regains the lock) resets
  the rule. `glFlush` and `glFinish` still raise the error on every call,
  and the swap keeps failing. fx-glfast's case (one `GL_INVALID_OPERATION`
  at the next `glGetError`) is unchanged.
- **Open, lane gpuintel: a refused present ends a gen2 process.**
  `sdk/mesa/drivers/i915/i915.c` `present` makes every refused
  `CM_I915_PRESENT` sticky (`fatal`), and `dispatch` then refuses every
  later ioctl with it. The next batch flush fails, and Mesa 7.11.2's
  `intel_batchbuffer.c` `do_flush_locked` calls `exit(1)`. The kernel
  refuses that present transiently with `-EBUSY` while the framebuffer's
  generation changes (`i915_platform.c` `present_bo`, `section_enter`), so
  an Alt+Tab or mode change that falls between opengl32's lease check and
  the present ends the game. In upstream X, a failed DRI2 copy does not
  break the client's connection. Simulating the fix (the refused present
  returned to the swap and not kept) under gdb, the whole Direct3D 7 scene
  passes on gen2.
- **Same class, lane gpunv: a refused swap leaves the nouveau device dead.**
  `sdk/mesa/drivers/nouveau/nouveau.c` `swap` makes every refused
  `CM_NOUVEAU_SWAP` sticky (`fatal`). After that, `command` and
  `cm_nouveau_drm_ioctl` refuse every later ioctl with the same error.
  The kernel refuses that swap transiently with `-EBUSY` while the port
  sleeps or the scanout is not borrowed (`nv2d/mesa/device.c`
  `nv_mesa_swap`). nouveau_vieux has no `exit()`, so the process lives on,
  but its context never renders again. The host scene does not reach this
  path: its injected refusal is the framebuffer present on the lease route,
  not `CM_NOUVEAU_SWAP`. The finding comes from reading the code.
- **Intel gen3 on the Gallium driver (the 915G), host boundary.**
  `--driver i915g` reuses `mesa_i915_boundary.c` with `D3D_I915_GALLIUM`:
  the 915G (0x2582), whose QUERY reply names `CG_FAMILY_I915`, so
  opengl32 selects `ciukigl-i915.dll` (`module.c` `gl_module_dll`). The
  module is a test copy of the host Gallium module (Mesa 21.3.9 st/mesa,
  the i915 pipe driver and winsys, libdrm 2.4.110 libdrm_intel, all
  unchanged; `build.py` `gallium_test_module`), loaded through `module.c`'s
  test hooks. Its CONTROL_REF wire is `gallium_wire_arena.c`: the
  production `drm_wire.c`, which refuses arguments above 4 GiB on a
  64-bit host, called on copies of the argument and of the memory it names
  in a `MAP_32BIT` arena. The kernel side is the gen2/E7221 boundary's:
  `drm.c`, the linuxdrm adapter, `i915_platform.c`, the Linux v6.1.100
  i915 module and the gen3 model. The production module and `drm_wire.c`
  are unchanged.
- **Open, lane gpuintel: no gen3 Gallium context can open.** The first
  end-to-end run (opengl32, `sdk/mesa/device.c`, the module, the kernel
  layout) found three defects in `src/kernel/drivers/video/intel2d/i915_platform.c`.
  The existing Gallium i915 tests build their display by hand (depth 24)
  and check only `info.driver` of the layout, so none of them reached
  these paths.
  1. `layout` gives the Gallium client `aperture_pitch = width * 4`, the
     classic client's field. `sdk/mesa/device.c` `bo_device_open`
     (372-378) refuses a buffer-object reply with any aperture or heap
     field, so every gen3 Gallium device open (OpenGL as well as Direct3D)
     fails. `vmwgfx_owner.c` and the Radeon KMS owner leave it 0.
  2. `layout` admits `levels == 16` for the Gallium client. Mesa 21.3.9's
     i915 pipe has no Z16 depth format (`i915_screen.c:562`
     `depth_supported`: Z24X8 and Z24S8 only), so the frontend's
     `visual_of` refuses a 16-bit depth visual after the device opened.
  3. The i915 render3d backend's `caps` (513) answers all zeros, so gdi32
     ranks no pixel format as accelerated, and `ChoosePixelFormat` gives
     WineD3D's capability context (`adapter_gl.c`
     `wined3d_caps_gl_ctx_create`, `cDepthBits` 0) gdi32's D16 default.
     On Windows, an ICD without Z16 returns its D24 format for such a
     request.

  With the three simulated under gdb (`r2c/i915g_diag9h.log`), and the
  two opengl32 fixes below, Direct3D 9 `CreateDevice(HAL)` succeeds with
  the recorded HAL: 8086:2582, "Intel(R) 82915G/GV/910GL Express Chipset
  Family", `igxprd32.dll`, eight stages, VS 2.0, PS 2.0, two drawable
  formats (D24). The first frame draws four triangles in the gen3 model.
  The run then stops at the boundary's cost oracle (next item but one).
- **opengl32: WineD3D procedures newer than Mesa 7.11.2 had no requirement**
  (`sdk/mesa/generate_wgl_extensions.py`, generated
  `sdk/win32/opengl32/mesa_extensions.c`). `wglGetProcAddress` returns a
  Mesa procedure only when `mesa_requirements` names an extension or
  version the context advertises, as Wine's `unix_wgl.c` checks. The table
  came from Mesa 7.11.2's API alone, so 85 WineD3D thunks had no row, and
  every context refused them. A Gallium context (Mesa 21.3.9) advertises
  their extensions, so WineD3D (`load_gl_funcs`, then
  `wined3d_adapter_init_gl_caps`) marked them supported and called the
  NULL pointer: on the 915G, `glGetInternalformativ` in `utils.c`
  `query_format_cap` (`GL_ARB_internalformat_query`). The 915G context
  also advertises `GL_ARB_texture_storage` (`glTexStorage*`), `GL_KHR_debug`
  and `GL_ARB_debug_output` among those names' extensions; a Gallium
  family with a later GL version advertises more of them (for example
  `ARB_timer_query`, `ARB_clip_control`). These names now take their
  categories from Mesa 21.3.9's `gl_API.xml`. A classic context
  advertises none of them and still refuses them. The eight
  `GL_APPLE_fence` thunks stay without a row, because neither Mesa has
  that extension.
- **opengl32: the debug-output callbacks** (`glDebugMessageCallback`,
  `glDebugMessageCallbackARB`). The generator skipped them: the callback
  is APIENTRY (stdcall on x86), and Mesa calls a cdecl one. WineD3D
  registers one on every context that has `ARB_debug_output` or
  `KHR_debug` while `ERR_ON(d3d)` holds, which is Wine's default
  (`context_gl.c` `wined3d_context_gl_init`), and called NULL on the 915G.
  The thunks now keep the application's callback and user parameter in
  the WGL context (`internal.h` `gl_context.debug_callback`) and give Mesa
  a cdecl trampoline with the context's record, as Wine 9's
  `dlls/opengl32/unix_wgl.c` `wrap_glDebugMessageCallback` and
  `wrap_glDebugMessageCallbackARB` do.
- **Open, Gallium frontend: `cm_cost` counts only presents.**
  `sdk/gallium/frontend.c` fills `submissions` (each present) and `error`.
  `draws`, `command_bytes`, `vertex_bytes`, `upload_bytes` and
  `software_spans` stay 0. opengl32's frame accounting
  (`mesa.c` `hardware_draws`) and the boundary oracles, which take a
  draw and its uploads as evidence, therefore see no work on a Gallium
  family. Whether the frontend should count them (for example, a counting
  `draw_vbo` and `texture_subdata` around the pipe), or the Gallium
  boundaries should take their evidence from the kernel side (EXECBUFFER2
  batches, the model's primitives, the MAP and PWRITE bytes), is the
  Gallium lanes' decision.
- **d3dsav oracles for the new families** (`tests/host/win32/d3d9/test_d3dsav.py`).
  `span_passes` is 2 on classic nouveau, which maps the depth buffer with
  the colour buffers on each span pass (Mesa 7.11.2 `nouveau_span.c`
  `framebuffer_map_unmap` 146-157). The new `switch_readback` accepts the
  classic Intel driver's render-target switch: a GPU blit
  (`intel_tex_copy.c` `intel_copy_texsubimage`) or reads through GTT maps
  that i915.c does not count as spans. The suite's `FAMILIES` lists are
  unchanged: the new families run through a scratch wrapper that
  overrides them per class.
