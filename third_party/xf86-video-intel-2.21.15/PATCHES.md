# CiukiOS compilation views

No upstream file is modified. `upstream/` is the complete pristine release;
the exact archive is retained beside it. `UPSTREAM.json` and `SHA256SUMS`
record every imported file. Platform changes and generated compilation
views are listed here as they are implemented. There is no upstream
register-programming replacement or GTT publication workaround.

| Item | Adaptation and reason |
| --- | --- |
| 1 | `ciuki/config.h`: X server 1.7.7 native profile, XAA and DGA, package 2.21.15; all C allocations use the shared X heap and GetTimeInMillis uses its platform clock. HAVE_DRI1/INTEL_XVMC/ARGB_CURSOR are not enabled: no X DRI/XvMC/ARGB client interface is supplied. UXA/SNA are not represented as built or operational. |
| 2 | `ciuki/generate.py` copies legacy C/header compilation views together so quoted includes cannot bypass the generated headers. In `i810_common.h`, INREG8/16/32 and OUTREG8/16/32 call the shared MMIO transport with the same width/order. Ring and cursor memory remain direct accesses to the platform's real aperture mapping. No GTT publication changes. |
| 3 | `i810.h`: the I810PatternROP declaration gains extern; the definition remains in i810_accel.c. The original tentative definition would otherwise appear in every object with modern -fno-common. nm and an actual six-port link check external duplicates. |
| 4 | `i810_driver.c`: intel_host_bridge's fixed 0:0:0 slot lookup uses the shared read-only host-bridge capability. Failed bridge discovery or SMRAM_MISCC reads fail PreInit; they cannot silently select a guessed aperture. The relative legacy.h include is adjusted for the view directory. |
| 5 | `gen/intel_chipset.c`: the original intel_module.c notice and the exact block from `intel_generic_info` through `intel_detect_chipset` (ending before intel_identify). This retains all original tables/detection, while process module loading stays outside a kernel port. The port's Probe supplies the four original legacy IDs and the upstream tagged driverPrivate initialization before lg_i810_init. All eight C sources of the non-X-DRI i386/XAA/DGA legacy build are compiled. |
| 6 | The private port descriptor lists LP_RING/RING_HEAD for shared wait supervision. On the existing 500 ms engine budget, the fault is latched and the synthetic read equals the driver's tail so its own wait loop terminates. This is failure containment, never a claim that hardware drained; the caller must quarantine on failure. No panic path is introduced. |
| 7 | Generation cleanup follows I810CloseScreen for heap records left by a failed ScreenInit, and drops the cursor pointer already freed by a successful CloseScreen. The shared AGP ledger also owns keys upstream forgets after an optional bind failure. Checked destruction retains failed cleanup allocations and the instance for retry. |
| 8 | The clock algorithm is unchanged. On the freestanding target, its existing log call resolves to the original newlib fdlibm e_log.c using the shared soft-float arithmetic; `third_party/newlib-xddx-math/PATCHES.md` documents the one shared newlib import (since fx-xddxinteg). |
| 9 | Intel copy requests use shared xddx_copy_area (X server xaaCpyArea.c single-box dispatch with independent x/y directions), rather than its DGA BlitRect helper. This preserves the driver's narrow-blit workaround while matching XAA overlap dispatch. Shared scanline expansion rereads buffer[0] after each callback, as xaaBitmap.c does; i810 rotates that pointer. Other ports' DGA sequences remain unchanged. |

The shared native server now supplies opt-in VBE DDC over the firmware
broker, using the original pinned X server probe/read/parser routines. Intel
opts in; all broker callbacks must be supplied. It does not offer firmware
modesetting to native ports. XVideo functions are compiled, but no CiukiOS
window/overlay client is dispatched; the shared drawable colorkey helper has
the same undispatched status as the pre-existing screen colorkey helper.
No X DRI function is claimed as a substitute for the kernel's Mesa owner.

This is a host-tested **legacy port candidate**, not completion/admission of
the fx-ddxintel lane: the kernel typed AGP provider, production firmware-broker wiring, UXA
libdrm-intel/GEM/KMS/pixmap services and production owner/3D handback remain.
The canonical build/registry and native i810/intel2d owners are unchanged.

The fx-intelops Round 3 continuation adds no DDX compilation-view change:
`intel_ddx_gtt_test.c` links this original eight-source candidate and the
one shared server with the real Linux 6.1.100 agpgart provider. Its front
binds at zero into that provider's RAM; the CPU aperture aliases those
same pages. Whole-table save/restore belongs to `drivers/agp/linux_port.c`
and its private owner contract. This host evidence does not compile or
admit the missing original i810 DRI1 or complete gen2/gen3 UXA path.

Native cursor policy follows `I810UseHWCursor`: if optional type-2 cursor
allocation or binding failed, the port removes the registered cursor record
before returning from enter. Native image requests then return
EOPNOTSUPP, rather than uploading at CursorStart zero over the visible frame.

## Continuation compilation-view changes

| Item | Adaptation and reason |
| --- | --- |
| 10 | `i810_driver.c` I810GetRec returns FALSE if its xnfcalloc returned NULL; the ClockRange allocation is checked before dereference. X normally terminates its process on xnf failure; this profile returns an initialization error. |
| 11 | `i810_xaa.c` checks both scanline pointer-array allocations before writing them; I810AccelInit returns FALSE on failure. Upstream's optional-acceleration policy is retained, and the shared ledger frees partial records. All 319 allocation ordinals across seven layouts (including cache eviction), cursor upload, VT cycles and server generations are swept, with a fresh lifecycle after each failure. The DDC path has an additional 26-ordinal initial sweep. |
| 12 | `ciuki/intel_port.c` opts into the shared native DDC service and supplies `xddx_release_ready`. After an engine timeout, the kernel owner's gpu_quiesce must prove all access stopped before VT restore/unbind/free. Absent/failed proof retains all objects for checked retry. This adds no register/reset sequence. |

All upstream inventory bytes remain pristine. DDC transport, EDID validation,
monitor catalogue policy and native VGA OOM adaptation live once in shared
xddx / xorg-server-headers; their exact source changes are recorded there.


## Round 3 native catalogue and handback

The port's read-only mode precheck now checks geometry/layout only; actual
clock/CRTC/monitor admission is the original PreInit/ValidMode sequence,
allowing the shared server's actual EDID modelines beyond its default table.
The port supplies the shared optional xddx_3d_supported/xddx_resume_2d weak hooks: original
I810RefreshRing (the I810DRISwapContext DRI_3D_SYNC action), I810SelectBuffer
for the front buffer and I810Sync. The shared owner suspends DDX hardware
entry points between handoff/handback and requires gpu_quiesce proof before
refresh or close. This is host glue for a serialized native Mesa peer, not
an implementation of the upstream DRI1 DMA/SAREA/IRQ/pageflip service or a
claim that a second resource owner may be created. Pristine sources and
all prior legacy register/PLL/VT/2D sequences remain unchanged.

## fx-intelops native file dependency

No source-view or upstream-driver change. The shared server now records
aliases returned directly by GEM_MMAP, including later ioctl failure,
and uses optional real provider readiness for its event loop. The shared
Linux DRM native file adapter and persistent-i915 installation seam are
host-tested with the original five-unit libdrm-intel 2.4.33 caller. Kernel
lazy VM, complete legacy DRI1, full UXA and operational DDX admission
remain incomplete; no selected upstream unit is disabled to claim them.
See `docs/design/intel-ddx-port.md` for pinned sources and test boundaries.

## fx-intelops i810 aperture transaction

No upstream or generated-view change. `intelddx/owner.c` is separate kernel
platform glue over the production fbdev aperture transaction and the existing
Linux 6.1.100 agpgart handover. The original non-DRI eight-source candidate
owns its modes/ring/drawing and restores its saved state; the provider restores
the firmware GTT before aliases/claims can be released. Four-chip host fixtures
compose those original routines with the transaction, including all claim/map/
server-allocation ordinals, live-authority and writer refusal and retained
handback retries. The owner is not installed in the canonical module/registry:
full DRI1, desktop publication, firmware/monitor and Mesa composition remain
required. Kernel native VM, complete UXA, DMI/OpRegion and admission also remain
open. There is no new source include of a C implementation or source pin.

## fx-intelops retained native front

No upstream or generated-view change, and no new compiled upstream unit.
`ciuki/intel_port.c` validates the original `FrontBuffer` within the live,
bound normal-AGP ledger, returns visible rows at the original stride and
calls the original `I810Sync` through shared XAA synchronization before
CPU access. The retained shared scanout reference pins mode/VT/storage;
the callback scope excludes reentry without replacing the original drawing,
cursor or DPMS routines. `intelddx/owner.c` supplies actual UC/WC aliases
through `vmm_ioremap`, the existing fbdev native publication/attachment and
acceleration callbacks, and checked withdrawal before the existing original
close/GTT restoration. There is no second allocator or DRM device. Sources:
Intel 2.21.15 `i810_memory.c:75–108`, `i810_driver.c:1446–1535,1851–1960`,
the original XAA `I810Sync`, Linux 6.1 DRM ownership/PAT contracts linked in
`docs/design/intel-ddx-port.md`. Full DRI1 and operational owner installation
remain incomplete; no tier is promoted on this platform boundary alone.


## fx-intelops native BO-library continuation

No retained DDX source or generated DDX view changes in this continuation.
The complete five-unit libdrm-intel 2.4.33 native recipe now uses the shared
server runtime and default kernel CPU/GTT mapper/execution scope. Its source,
stack/OOM/AUB corrections and full-unit target/model gates are recorded in
`third_party/libdrm-intel/{PATCHES.md,UPSTREAM.json}`. The numeric dependency
uses the same pinned Newlib import, with all source/view changes recorded
there. The DDX still lacks full DRI1, complete UXA/DRI2 and OpRegion/owner
composition; a host-tested BO library does not admit an operational DDX.

## fx-intelops round 3 (2026-12-19): UXA/DRI2 composition (`ciuki/uxa/`)

No upstream byte changes. The KMS UXA configuration (`configure --enable-uxa
--disable-sna --enable-dri --enable-kms-only --disable-udev`) compiles the
whole `intel_drv.la` of that configuration: `src/Makefile.am`
`intel_drv_la_SOURCES` (`intel_device.c`, `intel_options.c`,
`intel_module.c`) and `src/uxa/Makefile.am` `libuxa_la_SOURCES` plus the DRI2
unit `intel_dri.c` (recipe `src/kernel/drivers/video/intelddx/uxa_build.py`).
Out by configure's own rules: `intel_glamor.c` (glamor off by default),
`intel_hwmc.c` (XvMC needs the xvmc/x11-xcb/xcb-dri2 client libraries),
`legacy/` (UMS i810, dropped by `--enable-kms-only`; the legacy profile of
`intelddx/build.py` builds it), `sna/`.

`ciuki/uxa/config.h` is what that configure run would generate (with the
`configure.ac` line of each define), force-included into every unit
(`intel_device.c` includes no `config.h` upstream and relies on the hosted C
library). Its CiukiOS mappings, each onto a server service:

- `pixman.h` (0.46.4, the server's) before `xorg-server.h`, as 1.7.7
  `render/picture.h` and `include/regionstr.h` include it: `BoxRec` and
  `PictTransform` are pixman's records (`xddx_dix.h`).
- `malloc`/`calloc`/`realloc`/`free`, `strdup` (os/utils.c `Xstrdup`),
  `errno` and `GetTimeInMillis` are the server's; `rand` and `qsort` are
  `xserver.c` `xddx_rand` (ISO C 7.22.2.2) and `xddx_qsort`.
- No file namespace: `open`, `write`, `stat`, `access` fail with `ENOENT`/
  `EBADF` (`xserver.c xddx_no_file_*`), so sysfs backlight and device-path
  opens take upstream's no-file path and the `i830_dri.so` probe answers the
  classic Mesa 7.11.2 `i915` driver; `fopen` never opens
  (`DUMP_BATCHBUFFERS` is `NULL`).
- `close` is `drmClose`, `read` the DRM file's event read
  (`xddx_drm_read`), `ioctl` `drmIoctl`, `poll` the DRM files' event
  readiness (`xddx/drm.c xddx_poll`, Linux `drm_poll`), `clock_gettime` the
  server's monotonic clock, `sleep` the server's `usleep` (`I830PMEvent`;
  both sleeps are 0).
- `CreateNewResourceType(f, name)`: xorg-server 1.8 added the name (XRes);
  the pinned 1.7.7 server has the one-argument form and no XRes, so the
  diagnostic name is evaluated and dropped (`uxa/intel_dri.c` 675, 679).
  2.21.15's `configure.ac` asks for xorg-server >= 1.6 but calls this and
  `xf86getBoolValue` (exported from 1.7.7's static `GetBoolValue` by later
  servers) unconditionally; the server supplies the later form.

Composition headers in `ciuki/uxa/`: `fb.h` and `mi.h` add, over the
server's shared ones (`#include_next`), the 1.7.7 `fb/fb.h` and `mi/mi.h`/
`mi/migc.h` declarations and drawable-access macros UXA names
(`fbGetWindowPixmap` is the screen's `GetWindowPixmap`: borrowed windows
carry no fb window private); `assert.h` keeps C's `NDEBUG` contract
(`configure.ac` 497-498) and sends an assertion a unit enables itself
(`uxa/i965_video.c` 49-50 `#undef NDEBUG`) to the server's contained
process-fatal path (`xddx_libdrm_abort`), as libdrm-intel's. `libdrm_mode.c`
is libdrm 2.4.110 `xf86drmMode.c` included whole, as nouveau's, with its
sysfs check and event reader renamed out of the way of the server's.
fx-vialand: `drmModeRmFB` too, since fx-chromefin's shared core defines the
same whole wrapper (`xddx/drm.c`, `xf86drmMode.c` 318-321); the DDX's calls
bind the server's, as nouveau's do (nouveau PATCHES.md).

Link state (host gate `tests/host/test_intel_uxa.py`): the 24 driver units,
the mode wrapper and the five libdrm-intel units compile at the kernel
flags (4 KiB frames, `-Werror=implicit-function-declaration`, no FPU/SIMD).
Round 2 left 36 xorg-server 1.7.7 fb/mi entry points undefined
(`uxa_build.SERVER_GAP`). Round 3 (2026-12-19) closes that gap with the
1.7.7 fb/mi GC layer compiled from the pinned sources
(`third_party/xorg-server-headers/ciuki/fbmi/`, generated by
`ciuki/fbmi_generate.py`; deviations G1-G12 in that directory's
`PATCHES.md`). `uxa_build.composition_sources()` links the driver, the
libdrm-intel units and `xddx/build.py` `FBMI`; `SERVER_GAP` is empty and the
gate checks that the composition leaves undefined only server globals and
the allowed kernel imports. `tests/host/test_intel_uxa.py`
`test_fbmi_layer` drives the layer through the real `fbScreenInit`. The
composition is still not owned by `INTEL.CKM`: UXA activation on the i915
KMS provider is the open part of round 3 item 1.

## fx-intelops round 4 (2026-12-20): UXA on the i915 owner

Still no upstream byte changes; composition and glue items only.

| Item | File | Change |
| --- | --- | --- |
| U1 | `ciuki/uxa/native_module.c` | Compiles `src/intel_module.c` whole with `XFree86LOADER` defined, as xorg-server 1.7.7's generated `xorg-server.h` does for every loadable driver, so the unit has its `DriverRec intel`, `intel_setup` and `intelModuleData`. The native server has no module loader (`xserver.c xf86AddDriver`; `server.c driver_probe` runs the record), so `intel_uxa_driver()` returns `&intel`: the only added line. |
| U2 | `ciuki/uxa/intel_list.h` | Shadow header found before `upstream/src` (`uxa/intel.h` is the only includer). It includes upstream's header and redefines `list_for_each_entry`, `_reverse` and `_safe` with `pos = NULL,` before the first `__container_of(ptr, pos, member)`. Upstream reads the uninitialised iterator in that expression; clang 23.1.5 at the kernel's `-O2` folds the read to poison and drops the first element's address, so `intel_compute_possible_clones` (`uxa/intel_display.c`) dereferenced `0xc`. A standalone unit at the kernel's exact CFLAGS reproduces it (`movl 0xc(%eax)` from a zeroed register; with the fix `movl -0x34(%esi)`). Same fix as Mesa 21.3.9 `src/util/list.h` 189-214. Audit of the class in the tree: libdrm 2.4.110 `DRMLISTFOREACHENTRY` uses `__typeof__`; Mesa 7.11.2 `u_double_list.h` has no compiled user; `intel_list.h` 396 is the unused `#else` branch. |
| U3 | `ciuki/uxa/config.h` | `xf86InterpretEDID` is `xddx_interpret_edid_blob` (`xddx/edid.c`). `intel_output_attach_edid` hands the parser the libdrm EDID property blob it keeps and frees (`drmModeFreePropertyBlob` on a re-probe and in `intel_output_destroy`), while the shared `xf86OutputSetEDID` frees the `rawData` of the record it replaces or drops (`xddx/crtc.c`). The parser gets an owned copy of the whole blob; the driver's blob stays the driver's. It is the only `xf86InterpretEDID` call of the UXA units. Nouveau (`ciuki/native_drmmode.c`) and ATI (`ciuki/generate.py`, generated `drmmode_display.c`) receive the same substitution; OpenChrome's `via_kms.c` path is compiled out (`HAVE_DRI` undefined). |
| U4 | `src/kernel/drivers/video/intelddx/uxa_port.c` | Glue only. `intel_uxa_present` gives a render client's frame to the driver's own DRI2 copy, as on DRI2SwapBuffers: the BackLeft object by its flink name (`drm_intel_bo_gem_create_from_name`), a back pixmap built as `intel_dri.c` 796-818 builds one for a BO without glamor (`CreatePixmap` 0x0, `ModifyPixmapHeader` with the pitch, `intel_set_pixmap_bo`), the driver's DRI2 buffer private (`intel_dri.c` 71-74 `I830DRI2BufferPrivateRec`, file-static upstream, so mirrored and checked by layout), and `I830DRI2CopyRegion` (427-545) through the server's `xddx_dri2_window_copy` on a WindowRec clipped to the visible boxes. The copy is submitted and awaited on the front, as fills and copies are. |
| U5 | `src/kernel/drivers/video/intelddx/uxa_port.c` | Glue only. The port registers the fb/mi layer with the server through the `fb_layer` hook (`fbCreateGC`, `fbGetSpans`, `fbGetImage`, `fbChangeWindowAttributes`) instead of the server's weak references. In the kernel the layer lives in INTEL.CKM and the server in VMM.ELF, and a weak kernel reference cannot name a module symbol (KM14). `intel_uxa_drm_file` exposes the driver's DRM file (`drmSubFD`) so the owner can read the master's committed scanout. |
| U6 | `ciuki/uxa/config.h` | Defines `DRI2` as xorg-server 1.7.7's generated `xorg-server.h` does for a server built with DRI2 (`include/xorg-server.h.in` 112-113). The native server provides DRI2 (`xddx/dri2.c`), so `I830ScreenInit` runs `I830DRI2ScreenInit` (`intel_driver.c` 930-933) and `I830CloseScreen` its teardown (1046-1059), as on Xorg. Without it the driver had no DRI2 screen and every client present was refused. |
| U7 | `src/kernel/drivers/video/intelddx/uxa_port.c` | Glue only. `release_ready` (the owner's release of the driver's objects) no longer refuses while the server is away: `I830CloseScreen` runs with `vtSema` false at a reset (1189-1191), and RMFB needs no master. The port sets the server's `single_configuration` hook (xorg-server-headers PATCHES.md R4-3): one ScrnInfoRec per device, as Xorg. |

The CiukiOS glue (`src/kernel/drivers/video/intelddx/uxa_port.c`) opts into
the server's Render picture layer (`driver_render`): UXA is a Render
architecture (`intel_uxa_create_screen_resources` builds the glyph caches,
which need the a8 and a8r8g8b8 formats `fbPictureInit` registers).

## fx-intelops round 4 item 3 (2026-12-20): i810 DRM module glue

Still no upstream byte changes. `ciuki/intel_port.c` registers the server
hook `driver_abort_start` (`abort_start`): after a failed start, the
original `I810LeaveVT` runs only if the screen set `vtSema`, and a latched
access fault refuses with all objects retained (`xddx/server.c` close
path). It adds no register sequence. The DRI1 master's provider
(`src/kernel/drivers/video/i810/drm_provider.c`) is marked `legacy`, so the
DDX keeps its LeaveVT recovery; the owner's `gpu_quiesce` proof now also
covers the DRM module's client DMA and lock (`docs/design/i810-drm-complete.md`
section 8).

## fx-intelops round 6 (2026-12-20): i810 with DRI1

Still no upstream byte changes. Item 1's "HAVE_DRI1 ... not enabled" is
superseded for DRI1:

| Item | Adaptation and reason |
| --- | --- |
| R6-1 | `ciuki/config.h` defines `HAVE_DRI1`, `HAVE_DRI_H`, `HAVE_SAREA_H`, `HAVE_DRISTRUCT_H` (configure.ac 410-441: the xf86driproto, dri.h, sarea.h and dristruct.h checks pass against the shared server's xorg-server 1.7.7 DRI module, `xddx/dri.c`/`xddx/dri_ext.c`) and `NDEBUG` (configure.ac 492-499: default build without `--enable-debug`; `i810_dri.c` includes `<assert.h>`, which the server's libc subset gives only to the release profile). XvMC stays off (configure.ac 472-483: no libXvMC client), so `i810_hwmc.c` is not built. |
| R6-2 | `src/kernel/drivers/video/intelddx/build.py` compiles `legacy/i810/i810_dri.c` (legacy/i810/Makefile.am `if DRI1`). |
| R6-3 | `ciuki/intel_port.c`: every entry is one native request (`REQUEST`, `xddx_request_begin`/`xddx_request_end`, `docs/design/xddx.md` "Round 6"), so the DDX's X context takes the DRM lock and swaps in (`I810DRISwapContext`) only for the call, as Xorg's wakeup/block handlers bracket a dispatch. |
| R6-4 | `ciuki/intel_port.c` `front_descriptor`: with DRI the front lives in the DRM system memory `I810DRIScreenInit` allocates and binds at aperture offset 0 (`sysmemHandle`, `SavedSysMem`, i810_dri.c 476-481, 567-575), not in `I810AllocateGARTMemory`'s binding (`GttBound` stays 0); the descriptor checks that binding and keeps the GttBound/VramKey proof without DRI. |
| R6-5 | `ciuki/intel_port.c` `intel_ddx_dri_screen` (`ciuki/intel_port.h`): `DRIQueryDirectRenderingCapable`, `DRIOpenConnection` and `DRIGetDeviceInfo`, the calls of 1.7.7's GLX DRI provider (`glx/glxdri.c` `__glXDRIscreenProbe`); the record must be `sizeof(I810DRIRec)` with offsets inside the aperture. `intelddx/owner.c` publishes it to the i810 DRM owner (`i810_drm_owner_publish`). |
| R6-6 | `ciuki/intel_port.c` `intel_ddx_display_width`: the screen's `displayWidth` for the host tests (with the DRI1 pitch list a 640-wide mode has pitch 1024, xf86Mode.c 1366-1372). |

Round 7 changes only native integration, not the pinned DDX algorithms or
generated views. INTEL.CKM stages the whole legacy recipe and replaces
the display descriptor with `intelddx/driver.c`; `owner.c` uses the common
fbdev native activation/handback services, checks clients and idle borrows
before CloseScreen, and wires read-only firmware DDC plus monitor policy.
See `docs/design/intel-ddx-port.md` Round 7 for scope and remaining WGL
module-present integration. i915 stop checks precede X destruction;
transient UXA errors preserve the server, fault errors invoke containment,
and the delegate uses acquire/release publication.

## fx-intelops Round 8: frontend requests and retirement

No upstream/generated GPU unit changed. `ciuki/intel_port.c` and `.h` add a
private request entry on the existing serialized X owner, dispatching native
GLX records to the common server. `intelddx/owner.c` supplies it to the bound
i810 DRM personality. This is native process/ownership glue.

`intelddx/uxa_port.c` adds checked retirement of a failed X generation, callable
only after the i915 owner's original module stop/idle proof. It closes an AWAY
server generation, so native server pre-close quiesce does not submit its
unpublished CPU batch. Original `I830CloseScreen` still runs, including
`I830LeaveVT`, front/BO release, `intel_batch_teardown` and `I830FreeScreen`.
The original `vtSema` is retained for DropMaster. Refusal retains the server.
`intel2d/i915_uxa.inc` retries from a serialized poll, then publishes the
retired original fbdev console through KMS; unproved DMA still uses the
existing lease revocation/abandon containment. No register/reset sequence,
Linux fault clearing or new panic path was added. The failed UXA/3D generation
stays refused while CPU drawing and KMS console services remain available.

## fx-intelops Round 9 native owner corrections

No pristine/generated Intel unit changed. ciuki/intel_port.c owns the pinned
i810 format validation via xddx_hooks.glx_configs_valid. intelddx/uxa_port.c
adds destroy preflight for server owners, callbacks, DIX/GLX/DRI2 and EXA
activity and the release proof; a failed retire restores the X state.
intel2d/i915_{kms,uxa}.inc separates retiring from stopping: native DRM access
remains live while console hooks are suppressed under the caller's guard.
Retirement uses the original idle/lease/held/IRQ proof without module-unbind's
foreign-file count. Ordinary stops preserve preflight refusal under fbdev's
changing flag. Only UXA faults use retained retirement; unrelated containment
always abandons. The rejecting delegate stays installed until a proven retired
console is published. Pending paths refuse firmware, console, present and new
render requests. Lost i810 cleanup and deferred firmware handback are native
platform lifecycle code (Linux i810 PATCHES), with original CloseScreen intact.
