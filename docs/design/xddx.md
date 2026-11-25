# xddx: the shared X server service contract for DDX ports

Directive `fx-xddx`, 2026-11-16: one source layer at
`src/kernel/drivers/video/xddx/`, one platform service record and one imported
xorg-server 1.7.7 inventory at `third_party/xorg-server-headers/`. VESA,
ViRGE and Savage use this layer now, followed by every other DDX/Mesa family (Rage 128, Matrox, i810/i830, SiS, VIA, 3dfx, NVIDIA,
Radeon, Mach64, VMware). A port extends this layer; it does not copy a server
shim into its own third-party directory.

## Research and boundary

The primary source is [xorg-server 1.7.7](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2),
archive SHA-256 `54c4d32bfeb8852adbea3ddae6981f3bc2eadb330124d9b35226c617c01926ff`.
Every imported file was compared byte for byte with the staged release tree
at integration. `UPSTREAM.json` records original release paths and hashes;
`SHA256SUMS` covers exactly the imported inventory. There is one copy of
`COPYING`, `vbe.h`, `vbeModes.h`, the VBE sources and the VGA sources.

In that source, `vbe.c:VBEExtendedInit` allocates a real-mode page through
`xf86Int10AllocPages` and issues BIOS calls through `xf86ExecX86int10`.
The broker therefore remains a transport: VBE requests come from the
upstream module, never from a new CiukiOS mode-setting implementation.
`hw/xfree86/common/modeline2c.awk` emits each mode and its half-size
double-scan counterpart; the shared generator preserves both.

The [X.Org DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
explains the server's Probe, PreInit, ScreenInit, mode/VT switches and
CloseScreen roles. That web document describes 1.9.3; the pinned 1.7.7
source determines exact signatures and layouts here. The Windows 98
Resource Kit, chapter 24, “Display Driver Overview” (`wrk c24`, extracted
`wrkc24_3.htm`), describes shared drawing services used by display
minidrivers and generic fallback when a driver fails. It supports keeping
platform ownership and generic display recovery outside each chip driver;
it is not the specification of the X.Org ABI.

## Files and compilation profiles

| Path | Role |
| --- | --- |
| `third_party/xorg-server-headers/include/` | Pristine 1.7.7 DDX headers, including VBE, int10, VGA, XAA, cursor, colormap, DGA and PCI interfaces |
| `third_party/xorg-server-headers/src/` | Pristine `vgaHW.c`, `xaaROP.c`, `vbe.c`, `vbeModes.c`, `vbe_module.c`; loader registration is not compiled |
| `third_party/xorg-server-headers/data/`, `vbe/` | Default modes and original VBE module build files |
| `include/xddx_services.h` | The sole platform contract: `xddx_services`, `xddx_regs`, mapping kinds; no X server types |
| `include/xddx_port.h` | Native server-role interface: PCI identity, options, layout, mode, lifecycle, drawing, cursor, DPMS, palette, fault |
| `include/xddx.h` | Native server internals and driver descriptor; not included by platform glue |
| `include/xddx_dix.h`, wrappers | Device-independent server, protocol, libpciaccess and freestanding libc vocabulary needed by the pristine headers |
| `xserver.c`, `server.c` | Native profile: X services and server lifecycle; registers are programmed by the upstream driver and `vgaHW.c` |
| `include/xserver.h`, `server.inc` | Firmware profile: VBE transport and server services included by VESA, with its existing reduced internal X vocabulary |
| `gen/` | Generated VBE headers/source compilation views; each include replacement and safety/arithmetic adaptation is documented in the sole server `PATCHES.md` |
| `softfloat.c` | Integer implementation of binary64 arithmetic, local to each combined driver object |
| `generate.py`, `defmodes.inc` | Shared inventory verification, exact-match compilation-view patches and default mode generation |
| `build.py` | Shared source selection, include order, flags and symbol-localizing link step |

The two existing internal compilation profiles remain inside this one
layer. Their X records are private to their translation units and must not
cross the platform boundary or be included together. Platform glue for
both drivers includes the same `xddx_services.h`; their public-to-kernel
port headers can be included together. A profile is a source composition,
not a build-time OS/image variant. The native profile is the base for new
chip ports. The firmware profile preserves the VESA broker, BIOS error
latch, banked-window, text-font, refresh and monitor behaviour already
covered by its host model. Native VBE/DDC module entry points remain absent
(the video BIOS *image* is a separate service: amendment 2026-11-20 below)
when that profile does not have firmware support; merely supplying an
`int10` callback does not enable those modules in the native profile.

## Platform services and ownership

- `ctx`, `alloc` and `free` are common. `free` receives exactly the number
  of bytes passed to `alloc`, including the layer's allocation header.
  This preserves the BIOS broker's heap-versus-page allocation distinction.
- `map` returns zero and an output pointer on success, negative errno on
  failure. `unmap` receives the same mapping kind and size. Register,
  framebuffer and legacy VGA mappings are distinct. Native drivers may
  dereference their mappings; VESA's linear framebuffer is an opaque token
  owned by fbdev, while its 64 KiB VGA window is a readable/writable alias.
- Native access uses `reg_read/reg_write`, `port_in/port_out`, `delay_us`
  and `now_us`; optional `rom` reads the video BIOS image. Engine waits
  latch a fault after 500 ms; retrace waits continue after 40 ms as the
  upstream bounded retrace loops do. Platform glue owns all resource leases.
- Firmware access uses `int10`, `real_alloc/real_free`, `real_view` and
  checked `port_read/port_write`. Real allocations are zeroed pages below
  1 MiB. `biosvm.c` supplies these services under its firmware-video leases;
  the VBE profile never creates a hardware owner. A transport failure
  latches the first errno and suppresses further BIOS/port/map access in
  that operation. A BIOS VBE status is a register result, not an errno.
- `mode_allowed` is required by the firmware profile; `timing_allowed` and
  `panel` are optional monitor protection/catalogue callbacks.
- Optional `log` receives a format and `va_list`. Native services format
  bounded error/warning text without FPU printf; firmware messages use the
  retained integer views. Callbacks are synchronous and retain no va_list.

Services unused by a profile can be NULL; each profile validates its
required set on open. There are no new panic paths. Error cleanup returns
allocations and mappings through the same platform that supplied them.

## Arithmetic and private symbols

The lead selected the shared binary64 runtime over new driver-specific
integer PLL rewrites. ViRGE's upstream double arithmetic remains unchanged;
its native and no-FPU 32-bit register sequences must match the same golden
file. VESA's existing, explicitly documented view adaptations remain
unchanged by this integration. No new arithmetic substitution is added.

Every family recipe uses `xddx/build.py` and produces one relocatable
object. The native profile includes `xserver.c`, `server.c`, `softfloat.c`,
`vgaHW.c` and `xaaROP.c`; VESA includes its firmware services and VBE views
in `ddx.c` and links the same soft-float source. The combine step localizes
all defined symbols except the family's kernel boundary (`s3v_port_*`,
`vesa_ddx_*` or `savage_ddx_*`). X names, upstream globals, statics and runtime names
(`__adddf3`, etc.) remain private. Only the documented kernel C subset,
64-bit division and stack protector may remain undefined. Shared source
does not imply shared driver state.

## Adding a service or driver

1. Identify the caller and exact 1.7.7 declaration/behaviour in primary
   sources. Record it in the design and the appropriate `PATCHES.md`.
2. Add missing pristine headers/modules once to the server tree. Update
   `UPSTREAM.json` original paths, file hashes and users, then regenerate
   `SHA256SUMS` with `xddx/generate.py --sums third_party/xorg-server-headers`.
   Never modify an imported file. Compilation-view changes are exact-match
   entries in the common generator, documented individually.
3. Add the X service to the applicable shared vocabulary and server
   implementation. If it requires a new platform capability, extend
   `xddx_services.h` once, define its lifetime/error rules, and adapt/test
   the affected kernel providers and host models. Do not add another
   services record or a private copy of a shim to a driver directory.
4. Keep chip programming in upstream code. Driver-specific glue supplies
   its descriptor, mode limits, generation hooks and prefix wrappers;
   kernel glue supplies leases, mappings, clock, memory and monitor policy.
5. Add a family build recipe using the shared flags/include/combine helpers.
   Compile under canonical kernel flags, audit no FPU and undefined symbols,
   inspect `llvm-nm --defined-only --extern-only`, and link it together with
   the existing ports to catch duplicate globals (including included .c files).
6. Extend host behaviour/fault tests before relying on the service. Run
   the affected suites sequentially at `nice -n 19`. Runtime qualification
   remains the lead's responsibility.

## Integration gates

`tests/host/test_xddx.py` verifies the single provenance inventory, all three
platform headers together, all three combined objects under kernel flags,
external symbol isolation, permitted undefined symbols, the no-FPU audit
and an actual relocatable link of all three ports. `test_vesa_ddx.py` verifies
VBE views and BIOS/windowed/font/VT behaviour, including refused mapping
kinds; `test_s3virge_ddx.py` covers all eight chips, native/soft-float golden
sequences, differential arithmetic and kernel glue. The V86, fbdev and
display suites cover the surrounding consumers. Leak detection stays
enabled wherever the repository test enables it; sandbox failure is not a
passing gate. Host evidence is recorded in `build/codex/fx-xddx-report.md`.

## Savage integration into the canonical layer

Step 2 of `fx-integgfx` preserves the native and firmware profiles above.
The incoming Savage compilation view extends the firmware vocabulary rather
than replacing the native server records or the tested VESA broker. Its
resolved timing record is named `xddx_crtc_mode`, distinct from the native
server's size/refresh request `xddx_mode`; configuration options and all
platform callbacks have one definition in `xddx_services.h`. Checked Savage
MMIO, VGA snapshot, scratch and framebuffer writes extend that contract;
checked delay has a separate name because native delay returns void.

The pinned Savage `savage_vbe.c` sends firmware operations through int10;
`savage_driver.c` retains UseBIOS and EnterVT/LeaveVT policy. Its checked
firmware provider borrows the existing serialized broker under exact leases,
while DOS requests retain Step 1's independent native-I/O transport. The staged Linux
`savagefb_driver.c` and Linux 6.1 `savage_state.c` corroborate the distinction
between scanout and authenticated command transport; no replacement engine
recipe is introduced. These are the primary releases linked above and in
[savage-ddx-port.md](savage-ddx-port.md). The X.Org DDX design explains the
lifecycle; exact records follow the pinned 1.7.7 sources. Windows 98 Resource
Kit chapters 24 and 26 (read-only local text) support shared drawing/fallback
and full acceleration by default, without defining an X server ABI.

Additional pristine server modules needed by Savage are imported once into
the canonical inventory. Redundant incoming upstream/VBE trees are removed;
every import is compared against the staged release archive. The host gate
includes all three platform headers, audits external symbols with nm, and
links the three ports together to detect collisions from included C views.

## Mach64 integration (fx-gap61 mach64ddx)

xf86-video-mach64 6.9.7 is the fourth port (`m64_port_*`, native profile,
[mach64-ddx-port.md](mach64-ddx-port.md)). Its additions to this layer are
listed there and in `third_party/xf86-video-mach64-6.9.7/PATCHES.md`; the
platform record gained the optional `port_in32/port_out32` services (32-bit
I/O-decoded register blocks; NULL composes four byte accesses) and
`struct xddx_wait` a `group` member (one budget for alternating status
registers; `XDDX_WAIT_PORT` marks port-decoded ones). `test_xddx.py` links the
four ports together.

## Amendment 2026-11-20 (fx-gap61 mach64ddx2, lead decisions)

### Video BIOS image

The native profile still has no vbe, int10 or ddc module, and still makes no
BIOS call. What changes is the *image*: several DDX drivers copy the
initialised video BIOS from the int10 view (`xf86int10Addr(pInt10,
BIOSseg << 4)`) only to parse its tables (xf86-video-mach64 6.9.7
`atipreinit.c`: clock table, multimedia table, LCD panel table). The native
profile now supplies that image through the existing optional `rom` service:

- `xddx_video_bios(scrn, buffer, max)` (xserver.c, declared in
  `xddx_dix.h`) asks `rom(ctx, buffer, max)` and applies the validation the
  drivers apply to their int10 copy: 55h AAh signature, nonzero size byte,
  size = byte 2 * 512 bounded by `max`; otherwise the drivers' warning
  "Unable to correctly retrieve adapter BIOS." and 0. The buffer is zeroed
  beyond the image. `xddx.bios_bytes` records the size for the port's report.
- A driver reaches it only through a documented compilation-view patch at
  the place its vbe copy would have happened (Mach64: `PATCHES.md` item 12).
- The platform provider owns the source. The Mach64 kernel driver reads the
  C0000h shadow of the primary adapter (the bytes the BIOS VM executes),
  read-only, only when the PCI data structure (pointer at 18h, "PCIR",
  vendor at +4, base class at +0Fh; PCI Firmware Specification 3.0 5.1.1,
  as Linux v6.12 `drivers/pci/rom.c` `pci_get_rom_size` reads it) names the
  vendor and the display class, and only when the chip's `SCRATCH_REG1`
  places the BIOS at C0000h (Linux v6.12 `atyfb_base.c` `init_from_bios`).
  Without an image the driver's own defaults remain (Mach64: the
  `ReferenceClock` default 14.318 MHz, as atyfb's `aty_init` default
  14.31818 MHz, and the LCD registers).

`pci_device_read_rom` keeps its 1024-byte prefix for the ports that use it.

### Firmware scanout kept

`struct xddx_driver` gained the optional `scanout_kept` hook. While it is
true the server does not install the default colormap and does not send
the `SCREEN_SAVER_FORCER` unblank after ScreenInit or EnterVT: the DAC,
palette and blanking belong to the firmware mode the driver keeps. The rest
of the server role is unchanged. The Mach64 port uses it for its
`m64_port_attach` (PATCHES.md item 13). ViRGE, Savage and VESA leave it NULL;
their golden sequences are unchanged.

## 3dfx DDX (fx-gap61, lane tdfxddx)

xf86-video-tdfx 1.5.0 is the fifth native-profile port
([tdfx-ddx-port.md](tdfx-ddx-port.md)). It builds on the layer as lane
mach64ddx2 amended it (scanout kept, video BIOS image, wait groups, PciProbe,
legacy maps, 32-bit ports), taken unchanged, and adds only what the tdfx
driver calls, in a way no other port's records or initialisers change:

- **`config_read` service** (optional): one aligned dword of the driver's own
  function's configuration space; `pci_device_cfg_read_u32/_u8` use it and
  zero the result first. `pci_device_cfg_write_u32` stays refused and is
  counted (`struct xddx.config_writes`): the PCI configuration is the
  platform's. The tdfx glue serves 0-FFh of its adopted function.
- **Link-time port hooks** with weak defaults in `xserver.c`:
  `xddx_wait_answer` (value ending an expired wait; tdfx answers its command
  FIFO read pointer with its own write pointer) and `xddx_driver_modules`
  (registration-only modules reported present; tdfx needs `ddc`). Each port
  links its own copy of the layer, so a definition in one port's source
  affects only that port's combined object.
- **`xddx_subsystem`**: subsystem ids for pciaccess matching of driver
  tables that name a subdevice; without it only `PCI_MATCH_ANY` entries
  match (unchanged for the other ports).
- **`xddx_wait_begin`** at every server request (enter, leave, close, sync,
  2D): a command-FIFO driver polls the same status registers in consecutive
  requests with no register access in between; each request's waits now
  start their own budget.
- Server fidelity: a second non-write-combined mapping is video memory
  (`TDFXMapMem`); `xf86ValidateModes` checks memory as `xf86CheckModeSize`
  does and applies the aperture only when positive (`miScanLineWidth`);
  `RealizeCursorInterleave64`; `XAAFillMono8x8PatternRectsScreenOrigin`
  passes the origin (0) to drivers with `HARDWARE_PATTERN_PROGRAMMED_ORIGIN`.
- Vocabulary: `gettimeofday` (platform clock), `currentTime` as a
  `TimeStamp`, `ScreenRec.BlockHandler/WakeupHandler` no-ops,
  `miSetZeroLineBias`, `UpdateCurrentTime`, `XAAReverseBitOrder` (verbatim),
  `xf86LoaderCheckSymbol` (built-in vgaHW entry points), `xf86InitInt10`
  (failed soft boot), `dixstruct.h`, `sys/time.h`, `OCTANT1..8`, binary32
  `__floatsisf`.

ViRGE, VESA, Savage and Mach64 suites are unchanged (ViRGE golden digests, VESA and
Savage gates); `test_xddx.py` links the five ports together (VESA, ViRGE,
Savage, Mach64, 3dfx).

## Radeon source compilation stage (fx-ddxradeon)

The full ATI 6.14.6 release is retained, with a compilation inventory for all
26 unconditional UMS sources. Its shared header/vocabulary additions are listed
in the server PATCHES.md. `radeon2d/ddx_build.py` is intentionally outside the
canonical build. Round 2 supplies opt-in shared upstream I2C/E-DDC/EDID/CVT
and mode utilities, binary32 runtime, tracked strings and PCI block-read
services. The native profile selects these using XDDX_EXTENDED_I2C and
`extended.c`; existing ports keep their existing service profile. I2C bus
registrations belong to each server instance and detach before heap teardown.
Compilation and source-model checks still leave unresolved RandR lifecycle,
libm, X DRI/EXA and R300 KMS services. The operational Radeon owner has not
been replaced.
The current boundary and KMS coordination requirements are in
[radeon-ddx-port.md](radeon-ddx-port.md). No new service is advertised as
implemented simply because its declaration exists.

## Radeon continuation: opt-in CRTC, timer, multimedia and math services

The native shared layer now supplies instance-owned PCI entity private arrays,
separate sharable/shared/primary-init state and globally stable bounded screen
private indices (the pinned modules cache those indices in statics). Scratch
pixmaps own headers only; framebuffer disable/enable preserves the saved pixel
pointer across repeated calls. Static loader requests negotiate the pinned
XAA 1.2.1/video ABI 6.0 metadata and refuse missing modules or unsupported
requirements. These are private server records, with no SDK ABI change.

The opt-in extended composition includes selected complete 1.7.7 CRTC record
and DPMS functions plus complete FI1236/MSP3430/TDA9885/UDA1380 I2C modules.
The sole server manifest/patch ledger covers every imported byte and view.
CRTC DPMS preserves the VT check and power ordering. Timers are per-instance,
detach before screen heap release, preserve callback allocation ownership,
handle 32-bit clock wrap, and run through the native BlockHandler. A consumer
must periodically dispatch that handler; these services do not claim a complete
RandR/Xv event server or a working card without its runtime acceptance gates.

Optional MATH_SOURCES in build.py selects 18 complete generic fdlibm sources
from the SDK-pinned newlib 4.5.0.20241231 archive, retained with notices and
hashes in third_party/newlib-ddx-libm. libm.c supplies IEEE-core aliases for
log/pow/fmod. The existing soft-float runtime supplies fixed nearest/even
arithmetic; no process errno/fenv endpoint is claimed. The sources are separate
objects and acquire no new kernel-undefined allowlist entries. See the
[newlib libm manual](https://sourceware.org/newlib/libm.html) and that import's
PATCHES.md. Host differential checks and target no-FPU/nm/link audits qualify
only these services, not an admitted Radeon lifecycle.

The extended composition also provides pinned output records, EDID mode/quirk
algorithms, GTF and native RandR property records. The source selections and
all allocation/cleanup/bounds corrections are in the shared server patch
ledger. Native output creation clones the pinned option schema without an
xorg.conf Monitor parser. Property changes store current/pending values,
call the driver's property callbacks and increment a native notification
serial; no X protocol event endpoint is implied. EDID mode discovery fails
atomically if any nested allocation fails. These records do not supply
screen setup, mode commit/rollback or hardware cursor distribution.

Private optional xddx_services.file_open/file_read/file_close use opaque
read-only handles. Open returns negative errno on failure, read returns a
byte count or negative errno, and close relinquishes the handle even when it
reports failure. The shared io.c owns at most eight streams per instance,
supports partial reads and closes streams before their screen heap is freed.
Missing callbacks and write modes fail. These private kernel records are not
SDK declarations. No native owner currently supplies the callbacks. The
same opt-in service provides the three Radeon integer option conversions
(%d/%u and literals) with checked overflow; it does not interpose host libc.

The private per-screen RandR registry borrows its CRTC/output arrays. It must
be initialized once, populated by the future CRTC ScreenInit provider and
detached before those objects are freed. Selected pinned FirstOutput/GammaSet
and native gamma dispatch routines preserve primary/CRTC order, VT refusal
of hardware accesses and inactive-CRTC storage. Gamma resize uses the new
plane count; OOM and a hardware fault latch propagate failure. This registry
does not implement mode commit, screen publication or rollback.


Continuation round 5 adds pinned CRTC mode dispatch and a native screen/cursor
binding, with the detailed contract in radeon-ddx-port.md and every source
adaptation in the server ledger. Allocation/fixup refusal restores the software
mode; hardware callback faults stop dispatch and require owner quarantine.
Desired/single-mode failures restore saved mode/route records. Identity rotation
is the only admitted path while the rotation/shadow engine is absent. Native
screen records have independent gamma/property storage, transactional creation,
wrapped resource/close hooks, and detach before native record/owner destruction.
The CRTC cursor binding retains realized mono/ARGB images and positions for
reload without an X input device, preserves hidden visibility and refuses VT,
transform, missing-callback and faulted requests. Its private ARGB upload view
has no X cursor resource or refcount ownership. All these services remain opt-in;
they do not admit the incomplete Radeon owner or replace canonical scanout.


The round-6 opt-in composition adds true 16-bit region storage using the
repository's pristine pixman 0.46.4 core, pinned-server damage reporting and
packed shadow copies. See radeon-ddx-port.md for the preimplementation contract
and primary-source decisions. Native registrations are explicit pixmap damage;
there is no X window/GC interception or implicit client rendering endpoint.
Allocation failure preserves regions and suppresses callbacks; failed shadow
copies retain dirty state. Per-screen hooks and per-instance ownership detach
before close or heap release. Nonidentity rotation is still refused.

The Radeon staged composition now also uses shared initial.c, dga.c and video.c.
Initial output configuration selects pinned server 1.7.7 whole definitions and
runs before CRTC activation with bounded callback/allocation-failure recovery.
Native key fill uses CPU pixmaps with explicit damage; EXA payloads are borrowed
instance-bound slots; absent XvMC registration is refused faithfully. These are
private kernel records, not public SDK/ABI additions. Exact adaptations and
limits are in third_party/xorg-server-headers/PATCHES.md and
radeon-ddx-port.md. Their UMS symbol closure does not admit the full conditional
EXA/DRI/KMS composition or replace the operational Radeon display owner.

The round-8 Radeon source stage additionally compiles the conditional DRI1 path.
Shared native DRI record helpers retain the pinned 1.7.7 signatures and SAREA
layout. Screen registration refuses the absent full DRI context/drawable/GLX
provider before publishing hooks or touching DRM. This does not replace the
existing authenticated DRI1 owner seam. See radeon-ddx-port.md for the contract
and the exact provider obligations; neither compilation nor a native refusal
test admits that conditional composition into the canonical image.

The same source stage now compiles the complete conditional EXA group, with
RENDER and all included render functions. Private picture vocabulary and
screen pixmap callback declarations follow retained 1.7.7 inputs. Pinned EXA
allocation/stride utilities and owned region headers are shared; they do not
register an EXA screen, migrate a pixmap or dispatch hardware rendering.
