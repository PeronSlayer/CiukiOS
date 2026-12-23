# xddx: the shared X server service contract for DDX ports

Directive `fx-xddx`, 2026-11-16: one source layer at
`src/kernel/drivers/video/xddx/`, one platform service record and one imported
xorg-server 1.7.7 inventory at `third_party/xorg-server-headers/`. VESA,
ViRGE and Savage use this layer now, followed by every other DDX/Mesa family (Rage 128, Matrox, i810/i830, SiS, VIA, 3dfx, NVIDIA,
Radeon, Mach64, VMware). A port extends this layer; it does not copy a server
shim into its own third-party directory.

The i740 continuation adds a qualified, pinned framebuffer area cache in
`fbman.c`, dispatched by `struct xddx_hooks.driver_offscreen` (false by
default). Cursor areas and framebuffer-cached mono patterns share the
screen's linear allocation ledger. Full-row reservations exclude visible
rows, are checked against the actual framebuffer mapping and driver box,
never move/evict one another, and are freed at generation end. Invalid
geometry, overlap/exhaustion and allocation failure return failure. Existing
ports retain their prior area-allocation refusal until separately qualified.
`xddx_pattern` follows the pinned `xaaPCache.c` path for screen-origin
patterns without `HARDWARE_PATTERN_PROGRAMMED_BITS`: sync, upload the eight
bytes to reserved storage, pass pixel coordinates to the upstream callback.
Programmed-bit patterns retain their existing path.

`xf86ValidateModes` accepts a positive pitch increment in bits even when it
is smaller than a framebuffer pixel (i740 passes 8 at all depths). The
pinned `src/xf86Mode.c:1145,1220` defines this unit; validate the resulting
fixed framebuffer pitch's bit alignment instead of requiring the increment
to be a multiple of bits per pixel. Without a driver pitch list the
layout's pitch is kept and a pitch the increment does not divide is
refused (deviation: 1.7.7 rounds it with `miScanLineWidth`). With a list
the server follows 1.7.7 exactly since fx-intelops round 6 (lead decision
R5-3; section "Round 6" at the end).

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
| `objects.c`, `include/xddx_objects.h` | Native CPU pixmap tracking, private-descriptor/callback ownership and generation cleanup; pinned DIX/FB routines are separate generated translation units |
| `include/xddx_protocol.h` | Protocol-extension, Xinerama-protocol, window and Render-screen vocabulary of drivers that register extensions or wrap screen functions (xf86-video-vmware, SiS MergedFB); reached only through `extnsionst.h`, `cursorstr.h` and `X11/extensions/panoramiXproto.h` |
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
covered by its host model. Native VBE firmware/DDC module entry points remain absent
(the video BIOS *image* is a separate service: amendment 2026-11-20 below)
when that profile does not have firmware support; merely supplying an
`int10` callback does not enable those modules in the native profile.

## Native offscreen cache restoration (fx-ddxi740 round 6)

The i740 continuation also uses shared fbman backing preservation: the first
native mono-pattern upload saves the eight original framebuffer bytes. The
owner's idle/VT teardown calls `xddx_fbman_restore_pattern` before firmware
state restoration. The function checks the active mapping extent, restores
and reads back those bytes, retaining its snapshot/reservation on refusal.
Other ports' teardown behavior is unchanged. Cursor-specific register and
backing snapshots belong to the i740 port, not the shared server.

## Native DDC reader prerequisite (fx-ddxi740 round 3)

The native `ddc.c` wrapper compiles the complete pinned server `ddc.c`,
`interpret_edid.c` and `print_edid.c`, with the parse vocabulary from its
`edid.h`. Pristine bytes and build files are in the common inventory;
every generated adaptation is in the shared `PATCHES.md`. DDC1 framing and DDC2/E-EDID address, segment and retry
sequences remain upstream. Recoverable allocation cleanup and validation
reject malformed base blocks, CEA lengths and failed extension reads.
The raw-block API requires a readable 128-byte base block; complete flags
require storage for all advertised extensions. On parser failure the
caller retains its raw buffer; readers free their unsuccessful buffers.
On success the caller owns the returned monitor and raw allocation.

The private `xddx_driver_ddc()` link-time hook defaults to false;
ports opt in after qualifying pin callbacks and bounded retrace waits.
Round 5 completes `ddcProperty.c`, native atom/pending-property storage and
`xf86EdidMonitorSet`. The same opt-in now advertises the full module.
Existing ports retain the disabled default (including 3dfx's registration
exception); firmware monitor paths are preserved. Shared host tests do not
qualify an i740 adapter.

Binary32 EDID fields/quirks use integer narrowing, division, multiplication
and subtraction in the shared soft runtime, with ties-to-even rounding.
[LLVM compiler-rt's narrowing implementation](https://raw.githubusercontent.com/llvm/llvm-project/main/compiler-rt/lib/builtins/fp_trunc_impl.inc)
is the primary comparison for rounding/subnormal/NaN rules. Differential
host tests and target no-FPU/symbol checks cover the extension. No LLVM
source is copied. The pinned X server release remains the source of all
DDC sequences and EDID interpretation, as required by the project boundary.

## Native EDID monitor policy and properties (fx-ddxi740 round 5)

`monitor.c` compiles the complete pinned `xf86EdidModes.c`, CVT and GTF
algorithms plus the explicitly inventoried mode-list helpers from the same
archive. Keep upstream DMT precedence, timing revision policy, preferred
mode quirks, established/detailed/CVT/EstIII support, physical size and
range extraction/guessing. Two descriptor bounds defects are recorded in
`PATCHES.md`: five versus eight standard timings and reserved EstIII bits.
Integral rounding uses integer nearest-even arithmetic; compare with
[LLVM libc's nearest-integer implementation](https://raw.githubusercontent.com/llvm/llvm-project/main/libc/src/__support/FPUtil/NearestIntegerOperations.h).
No LLVM code is imported. Existing native mode validation/CRTC helpers and
firmware timing policy are unchanged.

`xf86SetDDCproperties` stages new modes and the pinned property's EDID1/2
selection before committing monitor policy and pending root-property
values together. All allocation failures preserve previous values/list
links and release temporary allocations. Names may remain interned after
failure. New records and properties belong to the target screen; the EDID
record/raw allocation remain caller-owned. Validate complete/EDID2 raw
capacity before copying; a base EDID1 caller must supply 128 readable bytes.
Property storage is an internal server service, with no X client protocol.
DisplayID remains the pinned module's explicit no-op. Qualification still
requires each card's pin/retrace resources and real monitor evidence.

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

Native I2C now compiles the complete X server 1.7.7 `xf86i2c.c` through
`i2c.c` and a reproducible compilation view. Bus registration is functional;
the link-time `xddx_driver_i2c()` hook defaults to false until a
port qualifies its pin resources and newly reachable probe paths. This
preserves existing reviewed register traces (Mach64 otherwise probes TV
add-ons as soon as registration succeeds). The protocol fixture opts in;
the future i740 adapter must qualify that opt-in. Chip callbacks still own
the pins. The only I2C
protocol adaptations are the existing platform delay in place of the
wall-clock busy wait, a positive rise/fall countdown step, and a recoverable
allocation failure in bus enumeration (negative result, NULL output).
Bus initialization rejects NULL and revalidates callbacks when retried
after a failed initialization, even if upstream already installed its
generic transaction callback.
Screen allocation reclamation first unlinks its bus/device registry entries
(by screen index or tracked allocation owner, including global/static buses);
server destruction unlinks all entries before freeing its allocation arena.
This also supports static bus records: unlinking does not free records;
the allocation arena frees only records it owns. See the server `PATCHES.md`
and `tests/host/test_xddx_i2c.py`. This is not DDC/EDID admission.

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

## VMware DDX (fx-svga, lane 11; lead decision S11.11, 2026-11-25)

xf86-video-vmware 13.4.0 (legacy path; the vmwgfx/KMS path is refused at
build time by upstream's own `configure.ac` logic) is the sixth port
([f7-family-vmware-svga3d.md](f7-family-vmware-svga3d.md) S9, S14.7). It
takes the layer as the 3dfx lane left it and adds, once for every port,
with weak defaults or optional records so no earlier port's records,
initialisers or digests change (their suites were re-run unchanged in fx-svga
rounds 2 and 3):

- **ShadowFB damage**: `ShadowFBInit2` and `xddx_damage_begin/_end`. A
  driver whose host stops tracing the framebuffer once the command FIFO is on
  (`svga_reg.h:1059-1062`) learns every rectangle the presenter draws; the
  VMware DDX turns it into `SVGA_CMD_UPDATE` (`vmwareShadowUpdate`).
- **Cursor**: `xddx_cursor_use` shows the core cursor record to the driver's
  `UseHWCursor`; `HARDWARE_CURSOR_SOURCE_MASK_NOT_INTERLEAVED`;
  `xddx_cursor_argb` + `xddx_cursor_load_argb` for `ARGB_CURSOR` servers
  (`xf86Cursor.c:338-340`, `xf86HWCurs.c:131-145`; `-EOPNOTSUPP` elsewhere).
  `xf86DestroyCursorInfoRec` called by the driver itself no longer frees the
  record twice at generation end (found by ASan in `vmwareCursorCloseScreen`).
- **Link-time port hooks** (weak defaults in `xserver.c`, effective only in
  the port that defines them): `xddx_wait_port`, `xddx_wait_keep`,
  `xddx_display_modes`.
- **dix extension registry**: `AddExtension`, `CheckExtension`,
  `xddx_extensions_close` (before CloseScreen and after a failed start);
  `noPanoramiXExtension = TRUE` (the `os/utils.c` default).
- **Options**: string option values are heap copies the driver may free
  (`xf86Option.c:515-528` semantics; found by ASan at `vmware.c:1356`).
- **Arithmetic**: binary32 soft-float for the `float` mode clock of
  `vmwaremodes.c:136-137`: `ciuki_sf_to_single`,
  `ciuki_sf_single_add/sub/mul/div` and the runtime names `__addsf3`,
  `__subsf3`, `__mulsf3`, `__divsf3`, `__fixsfsi`, `__truncdfsf2` (double
  rounding through binary64 is exact for these operations, 53 ≥ 2·24+2).
- **Server fidelity and vocabulary**: `xf86ValidateModes` puts
  Display-named modes first (`xf86Mode.c:1463-1475`); `xf86DuplicateMode`,
  `xf86ModesAdd`, `xf86EnableDisableFBAccess`, `fbCreateDefColormap`, screen
  `GetImage`/`CopyWindow`, `xstrdup`, `xf86BlockSIGIO`, `ARGB_CURSOR` under
  `RENDER`, `strcpy/strncpy/strcmp/atoi`.

FIFO hand-over to a 3D owner (the vmwgfx kernel module, design S3) is the
port's own entry pair (`vmware_port_fifo_release`/`_reclaim`), not a layer
service.

## SiS service additions (fx-ddxsis)

The SiS 0.12.0 port uses this same native profile and 1.7.7 inventory. Optional
`pci_at`/`pci_read` enumerate actual platform functions for upstream host-bridge
UMA and quirk discovery. Iterators are bounded at 512 entries; catalogue
records survive layout retirement and die at port destruction. `pci_write`
applies only to a discovered catalogue function, with width/offset/ownership
and writable-bit checks in the platform. Missing or refused access latches
a fault. GPU decode/BAR writes remain refused. SiS permits only its upstream
host-bridge arbitration fields and claims the 760 MIO byte separately.

`edid.c` provides `xddx_interpret_edid_copy`: base-block validation and owned
input in front of the pristine server `interpret_edid.c`, which the shared layer
compiles once (fx-xddxinteg); SiS selects it in its `config.h`. SiS performs the wire DDC transactions in its upstream code;
loading its `ddc` helper makes the parser available, without fabricating a
monitor for an unavailable wire. `xf86SetDDCproperties` retains that monitor.
The native mode validator follows 1.7.7 `xf86CheckModeForMonitor` sync ranges
and 1% tolerance, scan flags, reduced blanking and pixel-clock limit, then the
optional platform timing veto. Empty ranges add no artificial limit.

`softfloat.c` supplies binary32 arithmetic/conversions/comparisons as well as
binary64. SiS's pow/sin/cos came from the Tiny Math Library (`math.c`); since
fx-xddxinteg round 2 they are the newlib selection every port shares
(`xddx/build.py` `libm()`, below); all generated instructions remain subject
to the no-FPU/SIMD audit. Symbols are private to
each combined port, including symbols from included `.c` sources.

A driver that deletes/replaces default modes opts into individually allocated
mode records/names through `xddx_individual_modes`. Older drivers retain the
compact pool to respect their existing platform arenas. Mode deletion checks
allocation ownership. Entity instance records and cursor destruction now
follow the registered objects' lifetimes. Gamma ramps use the registered
palette callback. New X protocol vocabulary compiles upstream utility code;
AddExtension records the registration without dispatch (the registry of the
VMware DDX section; the native profile has no X clients).
Linux file probes fail. Native VBE/int10 module calls fail if reached.

See `sis-ddx-port.md` and the SiS `PATCHES.md` for source-specific choices and
the platform's one-owner, DOS handoff, scratch-memory and failure contract.

## Rage 128 CRTC/output services (fx-ddxr128)

The sixth native port is xf86-video-r128 6.12.1
([r128-ddx-port.md](r128-ddx-port.md)). Its whole DDX uses the pristine 1.7.7
CRTC/output interfaces, server I2C, DDC/E-EDID, EDID interpretation/mode quirks,
CVT and GTF. `crtc.c` implements the single-desktop server callback order,
CRTC cursor multiplexing and mode-list helpers; chip programming remains in
the DDX. `xddx_fill`/`copy` can dispatch directly to XAA for a driver without
DGA acceleration wrappers. No userspace or SDK ABI is changed.

The optional family hooks enable I2C initialization and suppression of hardware
accesses after a latched fault. They default false for existing ports. For families
that opt in, suppression also rejects cursor requests before their CPU upload into
VRAM; the independent-cursor policy remains available to other families. A separate
hook preserves a status wait across writes to an indirect register index;
R128 uses it for PLL atomic-update waits. The DDC compilation view adds an
extension-buffer allocation failure guard. Soft-float adds binary32 arithmetic,
conversions and nearest/even rint, with differential host checks and a target
FPU-instruction audit. See the source inventories and PATCHES.md for the exact
upstream inputs and adaptations.
## Trident additions

The Trident port adds the shared native upstream I2C protocol and EDID
interpreter, screen-pixmap EXA solid/copy/sync dispatch and interleave-32
cursor conversion. EntityInfo's chipset is the bound PciChipsets token,
which may differ from the PCI ID. Native VGA allocation and I2C delay
compilation views are generated centrally; every change is in the server's
PATCHES.md. Binary32 arithmetic extends the same integer runtime used by
binary64. A stalled clock ends a status wait after one million reads; an
already latched engine fault unwinds further waits without another budget.
The error is retained, so no synthetic answer certifies hardware idle.
The Trident platform retains unsafe leases and the rejecting CPU-access
guard after failed engine/mode restoration. See `trident-ddx-port.md` for
scope, exact upstream inputs and evidence boundaries.

The entity-token correction also restores the original Mach64 PreInit path
for PCI 1002:5654: Mach64PciChipsets identifies 264VT before chip-ID revision
refines it to 264VT-B. A differential trace against the former PCI-ID-as-token
behavior changes only BUS_CNTL writes at block-I/O offset A0h: bit 00100000h
is cleared by the upstream early-VT bus setup, with two additional writes
of that same register. The bit is BUS_FIFO_ERR_INT_EN on VT and
BUS_MSTR_RD_MULT on VT-B; this port does not enable bus-master DMA. Mode,
PLL, panel, DAC and engine-command sequences retain their assertions; 2D and
cursor digests are unchanged. Exactly six 264VT-B lifecycle digests in the
existing Mach64 oracle are updated to this original upstream behavior.
Source anchors: xorg-server 1.7.7 xf86pciBus.c `xf86ClaimPciSlot` and xf86Bus.c
`xf86GetEntityInfo`; mach64 6.9.7 atimach64probe.c Mach64PciChipsets,
atipreinit.c's pEntity->chipset, and atilock.c's chip-dependent BUS_CNTL setup.
## Cirrus and native monitor services (fx-ddxcirrus)

xf86-video-cirrus 1.5.3 is the sixth port (`cirrus_port_*`, native profile;
[contract](cirrus-ddx-port.md)). Its common, Alpine and Laguna sources
share the same server definitions. Cirrus enables the shared native I2C/DDC,
EDID parser, DMT/quirks and CVT/GTF mode modules (`i2c.c`, `ddc.c`,
`monitor.c`) with `xddx_driver_i2c`/`xddx_driver_ddc`; it first did so with
a build flag `XDDX_NATIVE_DDC` and its own `monitor.c`, which fx-xddxinteg
folded into those shared modules. Other recipes keep their existing monitor
profile. Mode validation uses upstream monitor sync and pixel-clock limits;
I2C registrations are removed before the screen's allocation owner is freed.

The common compatibility additions are discrete pitch validation, 32-pixel
and noninterleaved cursor realization, cursor-position reporting, unsigned
numeric options, built-in driver-module registration and assigned-PCI-BAR
checks. Binary32 arithmetic/narrowing uses the same integer soft-float
runtime as binary64. Exact upstream function-body selections and all
compilation-view changes are listed in the common server PATCHES.md.

Optional weak `xddx_indexed_wait` and `xddx_writes_allowed` hooks supervise
indexed engine status and suppress subsequent upstream writes after a
latched fault. Defaults preserve existing ports. A fixed poll ceiling also
bounds waits if the platform clock stops. The XAA copy bridge follows the
server's same-row rightward striping for `ONLY_LEFT_TO_RIGHT_BITBLT`
drivers; other copies retain the registered DGA callback.

Cirrus's private kernel pool reserves NORMAL pages before hardware access;
the shared allocator owns no system-wide reservation or memory limit.
The Cirrus contract records the measured stress peak and release rules.
`test_cirrus_ddx.py` covers all 13 exact chip ids, GD5446 PIO/MMIO pixels,
mode/VT, panel, cursor, EDID and bounded waits. `test_cirrus.py` exercises
the production resource and display transaction adapter. `test_xddx.py`
audits exports/undefineds/no-FPU and links all six libraries, including
definitions produced by included C compilation views. Source archive
verification, i386/LSan, guest and physical-board qualification are
separate evidence gates.
## MGA integration (fx-ddxmga)

The continuation on the unified server builds MGA's optional EXA source
alongside its default XAA path. `xf86LoadSubModule` registers the already
built shared EXA service; the private Render vocabulary includes the pinned
transform-pointer alias and nearest/bilinear filter indices. The native
EXA offscreen allocator supports resident locked driver buffers only,
within `[offScreenBase, memorySize)`, with arbitrary positive alignment,
bounded allocation failure, no save callback on explicit free and save
before teardown. Unlocked/migratable X pixmaps are refused. These services
are in the one `exa.c`, not copied into MGA. The original contracts are
in server 1.7.7 `exa/exa_offscreen.c` and `include/exa.h`; implementation
limits and host evidence are in [the MGA contract](mga-ddx-port.md).

xf86-video-mga 2.0.1 uses the native profile with an optional source
composition for the server's own DDC/I2C modules. The shared inventory now
contains pristine 1.7.7 `xf86i2c.c`, `ddc.c`, `interpret_edid.c`,
`print_edid.c`, `fbdevhw.h` and `mizerarc.h`. `XDDX_NATIVE_DDC` selects those
modules instead of the previous absent-module readers; earlier recipes keep
their existing behavior. `native_services.c` provides the corresponding
single-entity registrations, XAA internal vocabulary and unavailable Linux
fbdev/X GC dispatch boundaries. There is no family-private server copy.

The optional `config_write(ctx, offset, mask, value)` platform service
supersedes the earlier unconditional configuration-write refusal when it is
present. The provider owns offset/mask authorization and atomicity. MGA
permits OPTION/OPTION2/OPTION3 only, verifies readback and refuses BAR,
ROM-decode and command/status writes. Callback failure latches
`config_write_failed`; MMIO programming is suppressed afterwards. Absent
callbacks retain the earlier refusal behavior. The service is kernel-only.

Three weak link hooks preserve previous recipes: `xddx_mapping_kind` lets a
driver classify an aperture by BAR identity (MGA maps framebuffer first),
`xddx_driver_vram_kb` supplies measured VRAM through the driver's own Device
configuration override, and `xddx_screen_dispose` unregisters persistent
server resources before a screen's tracked allocations disappear. MGA uses
the last hook for I2C buses, including failed PreInit and LRU eviction.
Every screen now has the server's entity-instance record.

Wait supervision has a poll-count ceiling as well as its existing time
budget, covering a stopped platform clock. MGA's descriptor includes FIFO,
drawing-engine status, retrace and scanline-counter waits. Shared binary32
arithmetic helpers extend the existing integer soft-float runtime. The
MGA-specific conversion differential test checks normal, subnormal,
overflow, NaN and rounding boundaries against the host CPU.

[The MGA port contract](mga-ddx-port.md) and its `PATCHES.md` enumerate
source composition, lifecycle, BIOS handling, DOS tuples and the WARP
handback. `test_xddx.py` now includes all six port headers and relocatably
links their isolated objects together. `test_mga_ddx.py` additionally links
MGA's DDX and its existing Linux DRM/owner glue together, so included C
translation units cannot introduce duplicate external symbols.
## NV03 DDX extension (fx-ddxriva)

The sixth port is the complete xf86-video-nv 2.1.17 `riva_sources` closure
([contract](riva128-ddx-port.md), [patches](../../third_party/xf86-video-nv-2.1.17/PATCHES.md)).
Only NV03 `12d2:0018` is admitted by its descriptor. A complete release-tag
inventory is authenticated; the exact release archive remains a separate
admission gate recorded explicitly in its UPSTREAM.json.

The optional `physical_read/physical_write` pair selects checked native
multi-aperture mapping. A 32-entry ledger retains each PCI mapping's physical
origin, length and kind, even when small windows overlap a full BAR mapping.
Bounds, alignment in the platform, integer overflow and PCI extents are
checked. Physical-address access avoids confusing NV03's BAR1 instance
memory with its BAR0 MMIO. A failed callback latches a fault; further writes
are suppressed. A partial hardware start retains checked maps until the
owner completes a fresh upstream idle proof and restoration. Other profiles
keep their existing register/framebuffer mapping behavior.

The same retention rule applies to checked mode switches, LeaveVT,
CloseScreen and destruction: failed quiesce stops the transition before
the old screen is replaced, marked away or disposed. A failed restoration
also leaves the screen and VT flag active for retry; a checked driver's
CloseScreen must refuse before freeing or unmapping if restoration fails.
Destroy returns negative errno and retains a checked port whose close failed.
The caller must retry after an idle proof; it may not release the backing
leases while that port remains live. NV03's view implements that guard.
Legacy profiles retain their existing driver-specific reset-on-leave paths.

A failed checked ScreenInit is retained as `current` with `failed_start`
set and state CLOSED, which refuses drawing. Its CloseScreen wrapper might
not exist yet. Before enter/close/destroy releases that owner, the private
`xddx_driver_abort_start(ScrnInfoPtr)` hook must prove idle and restore it
through the original driver's hooks. The weak default returns refusal;
NV03 implements RivaSync followed by LeaveVT and clears vtSema only on
success. Only then does common failed-generation cleanup release its maps
and records. This also prevents a retry from overwriting the firmware
snapshot. No public ABI record or SDK entry point is involved.

The NV03 compilation view translates every register lvalue to checked MMIO;
its platform may consequently use opaque physical-address tokens for those
maps, backed by the owner's small UC windows. It must refuse ShadowFB and
rotation, whose direct framebuffer consumers cannot use such tokens. The
legacy VGA font aperture is always a real mapped alias under its own lease.

Status supervision now has a 1,048,576-read cap as well as elapsed-time
budgets. A frozen clock cannot hang a driver. The platform's existing pause
hook yields between 1 ms polling slices without dropping drawing ownership.
Cursor callbacks return latched faults and support 32x32 interleave-32 in
addition to the existing cursor layouts.

The pinned server's complete I2C master and fbdev interface header are added
to the sole upstream inventory. NV03 first selected the original master with a
build flag `XDDX_REAL_I2C` and a lane-local DDC2/E-DDC reader (eight raw EDID
blocks, base/CTA detailed modes); since fx-xddxinteg it enables the shared
upstream I2C/DDC/EDID modules (`xddx_driver_i2c`/`xddx_driver_ddc`), whose
E-EDID reader and EDID mode policy are the pinned server's own. Unknown extension payloads remain raw data. NV03
has no upstream panel-scaling path, so none is fabricated from EDID.

All native ports use one generated view of vgaHW.c with recoverable
allocation-failure guards; successful VGA sequences remain unchanged.
`xddx/generate.py --check` verifies the native views (fx-xddxinteg; the lane
used `xddx/i2c_generate.py`). The firmware `.inc`
generator remains separate. `test_xddx.py` now audits and relocatably links
all six namespaces, including any imported/included C symbols.

The checked physical-address profile's refresh matching uses the integer equivalent of X server 1.7.7
`xf86ModeVRefresh`, including interlace and doublescan factors before rounding.
At the same integer refresh, an ordinary scan takes precedence over its
generated doublescan alias; small doublescan-only modes stay available.
Legacy profiles and the default-catalogue predicate retain their qualified
matching. Extending scan-factor matching to them changes ViRGE low-clock
PLL selection and requires separate review and regression evidence.
The DDC adapter follows `DDCModeDoInterlaceQuirks` for all seven CEA field-height
tuples and retains the interlace flag for other detailed timings. It also
applies the upstream tiny/stereo descriptor refusal. The two original mode
source files are preserved in the sole server inventory for comparison;
only these integer services are adapted, not the X RandR consumer or its
floating-point mode generator. See the NV03 contract for the regressions.
## OpenChrome source-compilation preparation (not runtime admission)

[openchrome-ddx-port.md](openchrome-ddx-port.md) records the 0.6.0 source
inventory, generated adaptations, upstream EXA command model and outstanding
shared-service obligations. The five pristine CRTC/RandR/parser/shadow headers
are imported once. Shared DIX render, drawable/pixmap, CreateScreenResources,
RandR/Damage vocabulary and freestanding C declarations let every UMS source
compile. They do not implement the absent services. Existing ports retain
their service/lifecycle behaviour; the OpenChrome recipe rejects missing
symbols and is absent from the canonical builder. No incomplete DDX owner is
admitted through this preparation.

## OpenChrome continuation: shared native services

`fx-ddxchrome` round 2 adds native EXA registration and synchronous screen
Solid/Copy dispatch, fb drawable/resource initialization, and an explicitly
bounded linear BO allocator. Failed Prepare returns unsupported for software
fallback. XAA pattern/expansion refuse EXA-only screens. The private native
records remain confined to their combined family object.

The pinned server's complete I2C module, DDC transfer module and EDID parser
are imported once into the server inventory and compiled through exact-match
views. Their bus/device lifetime follows the screen allocation owner; bounded
default delays use the platform clock service. The view safety corrections,
including fallible allocation and corrupt-EDID cleanup, are individually
listed in `third_party/xorg-server-headers/PATCHES.md`. Binary32 compiler
helpers now join the binary64 integer runtime; their target instructions and
undefined symbols use the existing audits. Host differential tests and real
upstream IGA timing/DPMS/cursor/extended-save models live in
`tests/host/test_openchrome_ddx.py`.

These are independently usable shared services. OpenChrome remains unadmitted:
RandR/CRTC/output/cursor policy, retained PreInit mappings with a separate BLT
aperture, PCI topology, complete DRI restoration and resource-backed ownership
are still required. See `openchrome-ddx-port.md` and the lane report. No new
service is allowed to turn incomplete runtime admission into a passing gate.

## Native mode and CRTC services (fx-ddxchrome round 3)

The lane's `modes.c` compiled named 1.7.7 mode helpers, complete CVT/GTF
generators and integer-only mode diagnostics; its `edid_modes.c` compiled the
complete pinned EDID modes module (monitor quirks, established/DMT/standard/
detailed mode selection, duplicate pruning). Since fx-xddxinteg both live in the
one shared `monitor.c` (E1 selection, now also `xf86ModeWidth`,
`xf86ModeHeight`, `xf86ModeStatusToString`; E7 input validation; E8). The server inventory and exact-match
patch list include each source and all allocation-failure corrections.
The soft runtime's `rint` has the native fixed round-to-nearest-even contract;
there is no floating environment API. The firmware compilation profile retains
its existing integer timing implementation and does not link the native modes.

`crtc.c` supplies bounded native CRTC/output registration, gamma storage,
identity-rotation mode transactions, origin changes, output EDID ownership,
DPMS and saver fanout. It preserves the pinned server's callback ordering.
Rejected fixups and allocation failures restore metadata without committing;
a transport fault suppresses later callbacks and returns failure, with no claim
that partially written hardware has been restored. Platform quarantine and
retained ownership are still required. Output mode discovery/assignment,
RandR screen setup, rotations, cursor fanout and DRM handback are outstanding;
the incomplete OpenChrome recipe remains barred from kernel admission.

### fx-xddxinteg (merge 7/8)

One module per X server source: the lane's I2C/DDC/EDID/mode views map onto the
fx-ddxi740 shared views (PATCHES.md, "Native I2C / DDC / mode views"); `exa.c`
and `fbman.c` replace the fx-ddxtrident EXA registration and the linear-manager
stub in `xserver.c`; one `crtc.c` carries the lane's records and transactions
plus the fx-ddxr128 single-desktop services. Upstream 1.7.7 behaviour restored
where the lanes differed: a modeset on a CRTC no output uses disables unused
functions and succeeds (`xf86CrtcSetModeTransform`, `xf86DisableUnusedFunctions`);
`xf86AllocateScrnInfoPrivateIndex` counts for the process lifetime like
`xf86ScrnInfoPrivateCount`, so the cached `vgaHWPrivateIndex` and
`xf86CrtcConfigPrivateIndex` never collide after a port is re-probed;
`DamagePtr` is `struct _damage *` and every port includes the pristine
`shadow.h`; EXA two-direction copies keep the fx-ddxtrident rule, which is the
`exaCopyNtoNTwoDir` decision (one blit in the vertical direction when the rows
differ) instead of the lane's software fallback.
## Intel legacy candidate (fx-ddxintel)

The host-only [Intel candidate](intel-ddx-port.md) extends the single native
service record with optional typed AGP operations and a read-only host-bridge
configuration query. `agp.c` supplies the X server AGP entry points and
per-screen allocation cleanup. `xddx_destroy` (checked since fx-xddxinteg;
the lane's `xddx_try_destroy`) reports failed teardown and retains
backing/leases for retry. No public SDK or syscall ABI changes.

The shared XAA CopyArea single-box dispatcher selects independent overlap
directions (`xaaCpyArea.c`), separately from the existing DGA helpers. The
scanline expansion dispatcher rereads the driver's staging buffer each row
(`xaaBitmap.c`). Intel exercises both differences; existing fixed-buffer
ports retain their sequences. `test_xddx.py` includes the Intel object in
its actual relocatable link and nm/no-FPU audits. This does not admit Intel
to the canonical build or replace the native owners before its AGP, DDC,
UXA/KMS and 3D integration gates are complete.

The MGA round-6 monochrome gate extends the same scanline service's device-
buffer detection to the single register aperture: both that aperture and
the physical-map ledger use dword MMIO writes. Ordinary RAM scratch remains
byte-addressed. Shared `XAAMoveDWORDS` also uses the checked MMIO service
for indirect device uploads, preserving the driver's FIFO chunking. The
MGA test checks pixels, padding and clipping for direct, indirect and split
blits across the board/depth matrix, including mapping rebinds; NV03 and
Intel retain their shared dispatcher regression gates. No port-local server
copy or public ABI is added.

The Intel continuation on the unified server adds the pinned FB solid,
blit, tile and stipple engines once, in the common source recipe. Native
bitmap entry points validate geometry/storage and synchronize active scanout
access, including aliased scratch headers; faults and VT/3D ownership prevent
writes. They preserve clipping holes, every GX/plane-mask operation and
packed 24 bpp. The native XVideo color-key helper now uses that shared bitmap
fill. GC/window/Render/Damage/DRI2 services and complete UXA remain separate
unfinished requirements; see [the Intel contract](intel-ddx-port.md).

## Intel continuation: native DDC and retained timeout cleanup

Native drivers can opt into the pinned VBE initialization/DDC routines using
`xddx_driver_vbe_ddc` (weak default false); Intel overrides it. All firmware
broker real-memory callbacks must exist before the module loader offers
vbe/int10/ddc. The native service accepts only VBE controller/DDC queries,
checks real-page bounds, stops a failed probe, validates EDID before the
pinned parser and optionally installs it in the platform monitor catalogue.
`mode_allowed`/`timing_allowed` also apply to native mode validation. The
firmware profile and other native ports retain their existing behavior.
Since fx-xddxinteg the parser, monitor policy and properties are the shared
`ddc.c`/`monitor.c` views (`xddx_ddc_enabled`: I2C DDC or the VBE broker);
`native_ddc.c` keeps the int10/VBE broker and `native_vbe.c` the DDC-only
vbe.c view; PATCHES.md records each adaptation.

`xddx_release_ready` (weak default true) lets a port prevent teardown after
an untrusted/synthetic wait result. Intel requires its kernel owner's
`gpu_quiesce` proof after an engine timeout, before any VT restore or AGP
unbind/free. Refusal retains the whole instance, mappings, AGP keys and
failed-start state for checked destroy retry. The server never treats a
synthetic ring read as permission to recycle GPU backing. X allocation
failure is recovered rather than terminating the kernel; the native VGA
view and Intel views check their previously process-fatal xnf allocations.


## Native monitor catalogue and serialized 3D borrow

Intel's opt-in DDC profile now executes the pinned `xf86EdidMonitorSet`,
`xf86DDCGetModes`, DMT/established tables and GTF/CVT timing generators.
`xddx_modes.h` declares that shared native vocabulary. Original mode helpers
copy/append/deduplicate and validate monitor sync ranges; checked XNF
allocations keep memory exhaustion recoverable. Detailed timing, standard,
CVT and established-III descriptor decoding is bounded; the adaptation
ledger records the pinned decoder defects and their primary-source fixes.
Driver monitor timings take precedence over defaults at the same rounded
rate. Platform mode/timing policy still has a veto. No native driver other
than Intel implicitly gains firmware calls or a new display owner.

The optional `xddx_3d_supported`/`xddx_resume_2d` weak hooks enables `xddx_handoff_3d`/`xddx_handback_2d`:
2D is flushed before entering XDDX_BORROWED_3D; hardware-facing entry points
refuse access until the existing owner proves all GPU users stopped through
`gpu_quiesce` and the driver's original handback sequence completes. A
failed stop proof preserves state and backing. Intel uses I810RefreshRing,
front-buffer selection and I810Sync, and also requires the stop proof before
closing in borrowed state. Other ports have no hook and cannot enter it.
This is a private kernel service, with production integration still gated
on the shared AGP/DRM/Mesa resource owner. No SDK/syscall ABI changes.

The native region profile now compiles pinned whole MI region code and the
existing pixman 0.46.4 integer algorithms at 16-bit coordinate width.
REGION_COPY owns a deep copy; REGION_UNINIT releases it; REGION_NULL uses the
actual empty sentinel. Empty and allocation-broken regions remain distinct.
Boolean operations, append/overlap validation, translation/coordinate clipping
and span clipping are shared server services, with recoverable OOM cleanup.
The deterministic views and every safety/selection adaptation are listed in
`third_party/xorg-server-headers/PATCHES.md`. Region allocations share the
existing screen-generation heap ledger. This supplies the clipping dependency
for UXA; it does not supply GC, Render, Damage, DRI2 or DRM/KMS services.

### fx-xddxinteg (merge 8/8)

Validation record: [fx-xddxinteg](../validation/fx-xddxinteg.md).

One server for nine native ports: the lane's EDID parser, EDID modes, mode
helpers, CVT/GTF and vgaHW views are replaced by the shared ones, which gain
its decoder corrections (PATCHES.md D7, E9, E10); its duplicate newlib import
is removed (`e_log.c` joins `third_party/newlib-xddx-math`; `rint` was the
soft-float `ciuki_sf_rint` until round 2 made it newlib's `s_rint.c`). Its AGP ledger, DDC-only VBE broker, DIX privates and
callbacks, CPU pixmaps, MI regions and XVideo clip are shared modules for
every port. Upstream behaviour kept or restored where lanes differed:
`fbScreenInit` installs the pinned `miModifyPixmapHeader`/`fbCreatePixmap`/
`fbDestroyPixmap`; the server registers `xf86ScreenKey` on each screen as
`InitOutput` does (`XF86SCRNINFO`, used by MGA), replacing MGA's address
stub; `xf86SetModeDefaultName` appends `i` for interlaced modes.
Lifecycle union: a port opting into `xddx_driver_timeout_proof` (Intel)
never re-synchronizes a timed-out engine and releases on
`xddx_release_ready`; the checked multi-aperture profile (NV03) keeps
re-checking and `xddx_driver_abort_start`; mode selection keeps both the
monitor-timing preference and the native-scan preference.

## One vocabulary for the VMware and SiS additions (fx-svga round 4, 2026-11-25)

fx-svga rounds 2-3 and fx-ddxsis extended this layer in parallel; the
integration merge keeps one definition of each record and service:

- `ClientRec`, `CursorBits` and `CursorRec` live in `xddx_dix.h` with the
  members both ports read, in xorg-server 1.7.7 order. `CursorBits.argb` is
  unconditional and last (`sis_cursor.c` reads it outside `ARGB_CURSOR`).
- `xReq`, `xGenericReply` (`data00`..`data05`, Xproto.h), the `REQUEST*`
  macros, the two-argument `swapl`/`swaps` of 1.7.7 `misc.h` and
  `int WriteToClient(ClientPtr, int, char *)` are in `xddx_dix.h`;
  `ExtensionEntry` is the 1.7.7 record of `xddx_protocol.h` (fx-svga named
  it `xddx_objects.h`; renamed by fx-xddxinteg round 2, below).
- `AddExtension` keeps the VMware registry (recorded, closed at generation
  end, never dispatched); fx-ddxsis's refusing stub is removed. SiS calls it
  only for its MergedFB pseudo-Xinerama (`sis_driver.c` SiSXineramaExtensionInit),
  which now registers and is reset by `SiSXineramaResetProc` at generation end,
  as dix `CloseDownExtensions` does; `serverGeneration` advances per generation.
- `softfloat.c`: one `ciuki_sf_to_single`; the runtime names of both lanes.
- `strcmp`, `strncmp`, `strcpy`, `strncpy`, `bzero`: one definition each.

## The VMware DDX on the unified server (fx-xddxinteg round 2, 2026-11-25)

Validation record: [fx-xddxinteg](../validation/fx-xddxinteg.md), section
"Round 2". The integration branch (fx-svga round 4 with the VMware DDX,
fx-legacydrm rounds 5-6, fx-r300, fx-gpuplat rounds 5-6, fx-bootmap2, the
audio and NIC ports) was merged into the one server of the nine native ports.
Every VMware addition above is kept; where both sides defined the same
record or service, one definition remains:

- **Headers.** fx-svga's `xddx_objects.h` became `xddx_protocol.h`: the name
  is fx-ddxintel's CPU pixmap/private header, which the generated DIX/FB
  views include. The protocol header no longer redefines what the shared
  headers hold: `DrawableRec` and the Render picture record (`xddx_dix.h`,
  pinned layouts), the region extents (`native_regions.h`, the MI region
  API replacing the extent-only `REGION_*` macros and `xddx_region_equal`),
  `Rotation` and `DamageDamageRegion` (`xddx_dix.h`). `RRSendConfigNotify`
  joins the shared `randrstr.h`; `damage.h` stays the 1.7.7 subset. The
  VMware wrapper `xddx/include/xf86Parser.h` is removed: it shadowed the
  pristine 1.7.7 `xf86Parser.h` (OpenChrome's `XF86ConfMonitorPtr`), which
  now serves every port. `GetImageProcPtr`/`CopyWindowProcPtr` have the
  1.7.7 `scrnintstr.h` signatures for every port.
- **Server.** One `xddx_strdup`: os.h maps `xstrdup` and `xnfstrdup` to it
  (fx-ddxintel's separate `xnfstrdup` function removed). `xf86DuplicateMode`
  and `xf86ModesAdd` are the pinned `xf86Modes.c` of `monitor.c`; fx-svga's
  copies in `xserver.c` are removed. `xddx_outl` keeps the fault/halt and
  `xddx_writes_allowed` gates and adds `xddx_wait_keep`. `fbScreenInit`
  keeps the pinned pixmap routines and `CreateScreenResources` and adds the
  `GetImage`/`CopyWindow` registrations. `xf86XVListGenericAdaptors` clears
  its result (xf86xv.c); `ShadowFBInit2` records the damage callbacks.
- **Lifecycle.** `CloseDownExtensions` runs before `CloseScreen`
  (dix/main.c 1.7.7) and also when a retained failed start is closed (the
  generation ends, as on fx-svga's unretained failure path). The UseHWCursor
  record is freed with the cursor before the screen's objects.
- **Cursor.** `HARDWARE_CURSOR_SOURCE_MASK_NOT_INTERLEAVED` is
  `RealizeCursorInterleave0`, upstream's choice for a cursor without
  INTERLEAVE flags (`ramdac/xf86HWCurs.c:90-105`); the shared interleave-0
  path (fx-ddxcirrus) serves it, so fx-svga's separate planar branch is
  removed. `xddx_cursor_argb` reports a checked-profile fault like the other
  cursor calls.
- **Soft-float.** One `ciuki_sf_single_add/sub/mul/div` (fx-ddxr128 and
  fx-svga had the same four).
- **One libm for every DDX** (lead decision for round 2). newlib 4.5.0.20241231
  fdlibm from the single import `third_party/newlib-xddx-math`: `rint` is
  `s_rint.c` for every port (`xddx/math/rint.c` compiles it unchanged as
  `xddx_rint`, in the shared sources; GTF in `monitor.c` calls it), replacing
  the soft-float `ciuki_sf_rint`. pow/sin/cos and their kernels are one
  selection, `xddx/build.py` `libm()`, linked by Trident and now SiS (whose
  Tiny Math Library wrapper `xddx/math.c` is removed); `log` stays Intel's
  `e_log.c`. The math headers are searched after the server's own
  directories for every port, and the `sys/types.h` shim defers to the
  system header in hosted host builds.

The VMware port's suite passes on the unified server (its native and 32-bit
soft-float builds give the same 23 register-sequence digests); its arena peak
is 82,104 bytes of 262,144 (fx-svga: 77,128).

- **Rage 128 owner operations.** fx-ddxr128 made the DDX the Rage 128 2D
  owner; fx-legacydrm round 5 gave the native owner (`rage128/engine.c`)
  `power` and `panic_home`, and the native owner already had `wait_vblank`
  (fx-deskaccel) and `set_pause`. The DDX owner (`rage128/ddx.c`) now has all
  four: `power` as xorg-server 1.7.7 `xf86PM.c` runs a driver without
  `PMEvent` (LeaveVT on suspend, EnterVT on resume; R128LeaveVT stops the
  CCE before `R128Restore`, R128EnterVT starts it after the mode), with the
  Mesa owner's client kept across the pair (`r128_mesa_owner_power`) and the
  resume re-attaching to the restored firmware scanout as the owner's start
  does; `wait_vblank` is the driver's own `R128WaitForVerticalSync`
  (`r128_port_wait_vblank`, the waits[] retrace entry); `panic_home` the
  native owner's register-only sequence; `set_pause` the slices of
  `r128_engine_idle_2d`. The Mesa owner's asynchronous release (A2) and its
  power resume run the DDX reclaim after the 2D registers are back, as its
  synchronous submit does ([r128-ddx-port.md](r128-ddx-port.md)).

## A DDX port inside a loadable module (fx-xddxinteg round 4, 2026-11-25)

A family whose driver is a loadable module (`docs/design/kernel-modules.md`
KM1, section 11) links its port recipe into the module instead of
`VMM.ELF`: `scripts/build_kernel.py` `MODULES[...]["recipes"]` names the
recipe, `module_port_object` compiles it with the same flags and combine
as the kernel loop, and the kernel loop skips it (`MODULE_RECIPES`). The
combined object's private xddx server, soft-float runtime and newlib
selection travel with it; its undefined symbols stay `ALLOWED_UNDEFINED`,
all of which the kernel exports. The first such family is Cirrus
(`CIRRUS.CKM`).

## One X server for every native port (fx-xddxinteg round 5, 2026-11-25)

Round 4's integrated kernel failed the boot-map guard (headroom 1,019,904
bytes, 2,097,152 required): every DDX port linked its own complete copy of
the server (about 197 KB each). The lead's round-5 directive: one shared X
server linked once, every DDX port linking against it, as one Xorg server
loads many DDX modules (item B), and the port objects compiled with
`-ffunction-sections`/`-fdata-sections` and collected with `--gc-sections`
(item C).

**Sources.**

- xorg-server 1.7.7 (the pinned archive above, SHA-256 verified again in
  this round): `hw/xfree86/loader/dlloader.c` 128-145, `DLLoadModule`
  `dlopen`s each driver module into the one server process (`RTLD_LAZY`,
  plus `RTLD_GLOBAL` on `LD_FLAG_GLOBAL`), and `DLFindSymbol` (105-126)
  resolves names against the server first (`dlsym(RTLD_DEFAULT, ...)`);
  `loadmod.c` 933 opens each module through `LoaderOpen` (`loader.c` 160).
  One process, one copy of the server's code and globals, many drivers.
- xorg-server 1.7.7 `include/xorg-server.h.in` 47 (`#undef PANORAMIX`),
  52-53 (`/* Support RENDER extension */ #undef RENDER`), `configure.ac`
  593, 1002, 1062 (both defined by a default configure), `include/cursor.h`
  57-60 (`#ifdef RENDER` / `#define ARGB_CURSOR`): every driver of one server
  sees one configuration through `xorg-server.h`.
- ld.lld: `-r --gc-sections` is supported since
  [D84131](https://reviews.llvm.org/D84131); a relocatable link has no
  default entry, so the roots are given with `-u`
  ([MaskRay, "Relocatable linking"](https://maskray.me/blog/2022-11-21-relocatable-linking),
  [lld/test/ELF/relocatable-gc.s](https://src.rcs.uwaterloo.ca/xref/llvm-project/lld/test/ELF/relocatable-gc.s)).
  The pinned LLD 23 behaves so (fixture in `tests/host/test_xddx.py`).
- Windows 98 Resource Kit, chapter 24 (`wrkc24_3.htm`): one universal
  display driver, the DIB engine, serves every display minidriver, which
  adds only its hardware acceleration. The same split: one server, many
  chip drivers.

**The link (`xddx/build.py`).** `server_sources()` is the native profile's
whole server once: `SHARED`, `native_services.c` (MGA's registrations),
`edid.c` (the SiS EDID copy entry), the newlib `libm()` selection and Intel's
`log`. `scripts/build_kernel.py` compiles it once per output directory
(`xddx_server_objects`, `server_flags`, `server_includes`: no driver
directory reaches it) and each port's own sources once (`ddx_port_objects`:
the recipe's `sources()` minus the server's, `driver_sources`).
`link_ports` then:

1. links each port relocatably and makes every defined symbol but its
   exports local (two upstream drivers may use one global name), refusing a
   port that defines a symbol the server defines;
2. links the server and the ports relocatably, keeping only the ports'
   exports global (no other kernel code reaches an X or soft-float name, as
   before);
3. runs `--gc-sections` with the exports as the only roots (`-u`);
4. merges the sections by kind (`.text`, `.rodata`, `.data`, `.bss`).

The kernel links one object, `xddx_ports.o`, holding the server and the nine
native ports built in (S3 ViRGE, Mach64, 3dfx, SiS, Rage 128, Trident, MGA,
RIVA 128, VMware). VESA and Savage, whose firmware-profile server views are
in their own translation unit, are each linked alone through the same step
(`<family>_ddxport.o`). `combine()` keeps its meaning (one port with its own
server copy) for the host tests and per-port checks.

The kernel link itself does not take `--gc-sections`: with the same objects
it would also drop 89 sections of 82 other kernel objects (ACPICA debug units,
BearSSL helpers, `ndis_resident.o`'s and `fs/security_path.c`'s text,
constant pools; 14,017 bytes of text measured on the merged tree), which is
outside this directive's scope and unreviewed. The collection runs where the
directive puts it, on the port objects, inside `link_ports`; the canonical
kernel link, `linker.ld`, the FPU/SIMD audit, the symbol checks and the boot
statics are unchanged.

**Per-port server behaviour is registered, not linked.** The 21 link-time
hooks (`xddx_driver_i2c`, `xddx_wait_answer`, `xddx_release_ready`, ...) were
weak defaults that a port replaced inside its own combined object. With one
server a global definition would replace the hook of every port, so a port
now fills `struct xddx_hooks` and points its descriptor's new trailing member
`hooks` at it (positional initialisers unchanged). The server functions keep
their names and defaults and dispatch to `xddx_current->driver->hooks` (macro
`XDDX_HOOK`); a NULL member keeps the default. They stay weak only for the
host harnesses that model a server without a descriptor
(`xddx_i2c_test.c`, `xddx_ddc_test.c`, `xddx_i2c_ddc_test.c`); `link_ports`
refuses a kernel port that defines one.

**One server run at a time.** The server state that Xorg keeps per process
(`xf86Screens`, `screenInfo`, `serverGeneration`, the private-index
counters, the I2C bus list, the DIX privates registry, `xddx_current`) now
exists once in the kernel, as in one Xorg process. `xddx_open` already
refused a second run (`-EBUSY`, "drivers keep per-process statics"); it now
refuses it across ports. DM1 binds one display driver, the one owning the
active VBE frame buffer, so two ports never run together; the driver
statics stay in each port. A module's port (below) has its own copy.

**Configuration.** The server is compiled with xorg-server.h's configuration
(`SERVER_DEFINES`: `RENDER`, `PANORAMIX`; `ARGB_CURSOR` follows). Each port
keeps its lane's driver configuration: VMware's recipe defines the same two
macros, the others none, as qualified. Two records change layout with
`RENDER`: `XAAInfoRec` (members 1254-1339 of `xaa.h` and the tail) and
`xf86CursorInfoRec` (the ARGB tail). The server allocates both with the
larger layout and reads no member that moves; `ServerConfiguration` in
`tests/host/test_xddx.py` compiles all 40 server units in both
configurations and allows code differences only in `XAACreateInfoRec`,
`xf86CreateCursorInfoRec` (allocation sizes) and the ARGB cursor path
(`xddx_cursor_load_argb`, `xddx_cursor_decide`, `cursor_record`), which only
VMware's port calls. Building every port with `RENDER`, as upstream does,
would compile the SiS and MGA Render/XAA paths (`sis310_accel.c`,
`mga_storm.c` need `mipict.h` and the server's Render helpers) and the SiS
and i810 ARGB cursors: a change of those drivers' qualified configuration,
left as a decision for the lead.

**A module's port.** KM1 ("Shared layers"): a module links a shared layer
privately, and the contract has no imports between modules; the X server's
names are not kernel exports (they are declared in pristine X headers, which
cannot carry `CKM_EXPORT`, and the soft-float names must stay private).
`CIRRUS.CKM` therefore links the same server objects privately through
`link_ports` (`module_port_object`), collected to what Cirrus reaches.


## Radeon services after the one-server unification

The Radeon continuation uses the same server_sources(), server_flags() and
server_includes() as every native port. Server compilation has no ATI include
path or feature macro. The existing default RENDER/PANORAMIX configuration and
one newlib-xddx-math import remain authoritative. The redundant newlib-ddx-libm
import, separate extended.c server and disconnected initial/dga/video/libm
bodies are retired; no new per-driver server copy is linked. Radeon module
names are registered in its private ciuki_radeon_hooks record, not through a
global xddx_driver_modules override. Source compositions remain outside the
canonical Radeon owner until its full admission gates pass.

The shared units now include the checked CRTC cursor selection (cursors.c),
native RandR property/gamma registrations (randr.c/randr_core.c), damage and
packed-shadow lifetimes (damage.c/shadow.c), failure-atomic wrappers over the
ONE existing MI/pixman core (regions.c), read-only streams (io.c), timers
(timers.c) and DRI record utilities (dri.c). Peripheral modules (media.c),
XvMC record allocation/refusal (xvmc.c), borrowed EDID snapshots (edid.c) and
PCI byte/subpixel helpers (native_helpers.c) complete the native source
inventory. The shared sys/types.h declarations work in either the math-first
or libc-first include order used by standalone port recipes.

The pinned server archive remains unchanged (SHA-256
54c4d32bfeb8852adbea3ddae6981f3bc2eadb330124d9b35226c617c01926ff);
101 pristine inputs plus that archive are verified. Every compilation-view
change is in third_party/xorg-server-headers/PATCHES.md. Q1-Q28 distinguish
RandR changes from the existing native VGA N identifiers. Native CPU/scratch
pixmaps detach consumers before deletion or reuse. EXA's borrowed payload is
a real DIX private record with nonallocating lookup and tracked-object/instance
checks; this grants no BO or engine lease. Source region operations retain
the MI API's broken-sentinel semantics; transactional consumers add their
own rollback and refusal boundary without another pixman instantiation.

Cursor copy/conversion helpers now depend on the server's RENDER setting,
like its cursor-record allocator. They operate on server-owned records;
CursorBits/Rec and xf86CrtcFuncsRec keep one layout for all ports. The shared
configuration audit explicitly covers those helpers, and the canonical
single-server link still uses only its default configuration. Pure mono
heads use packed scratch and do not allocate an ARGB snapshot (H24); mixed
or ARGB heads retain the full capacity. The Rage 128 host arena exposed and
then verified this correction at 255616/262144 bytes peak, without raising
its limit. Allocation/fault/VT/teardown and mixed-head conversions are tested.

Native RandR records are distinct from X protocol resources. Full hotplug,
transforms/panning, DGA/XVideo dispatch, EXA migration/Render, DRI/GLX and DRM/KMS
providers remain admission work. DRIScreenInit and XvMC screen registration
refuse their absent providers. This source integration does not admit a
Radeon display owner, replace the existing donor or qualify a physical card.
The primary-source/lifecycle/KMS rationale and current gates are in
[radeon-ddx-port.md](radeon-ddx-port.md); host evidence and exact provider
interfaces are recorded in build/codex/ddxradeon-report.md.

## OpenChrome continuation on the unified server

The source-only OpenChrome recipe uses the single `server_sources()`
composition. Its target audit compiles the server with `server_flags()` and
`server_includes()` and the driver with its own configuration and
`SECTION_FLAGS`; no driver configuration reaches the server. The ordinary
undefined-symbol allowlist and missing-platform-boundary refusal still apply.
See [the OpenChrome contract](openchrome-ddx-port.md) for scope and evidence.

Shared additions are read-only exact-slot/PCI-parent discovery over the
existing catalogue, real BDF input in the private `xddx_pci` record, per-run
entity primary-init state, driver-default Option records, and the CRTC cursor
image/color/reload/finalization service. ARGB conversion follows the pinned
`xf86Cursors.c` bit layout. Mono-only CRTCs allocate no ARGB surface: the
Rage 128 model retains its 256 KiB arena and both cursor/acceleration caps.
The unified pinned CRTC ARGB helpers and their registration remain covered
by the configuration comparison's existing cursor exceptions; core cursor
records retain their offsets. Generation cleanup releases the CRTC cursor
registration before the ordinary cursor cleanup, making driver fini plus
server cleanup safe.

`xddx_hooks.physical_wait(address, width)` optionally resolves a validated
mapped read to a stable wait record before the existing BAR0-relative table.
This lets a VIA port supervise its actual BAR1 status aperture without
mislabeling BAR0 (its framebuffer). The existing bounded supervisor and fault
exclusion apply unchanged; the original OpenChrome H2/H5 sync callbacks are
tested against busy status on BAR1. A synthesized loop-exit value after a
timeout never proves idle or releases a display/DRM owner.

The native file-backed mapping entries fail with ENOSYS; their names and errno
storage are private to xddx and cannot interpose hosted sanitizer/libc mmap.
The unified `shadowUpdatePackedWeak` returns the checked packed updater;
`shadowSetup` requires a complete Screen and real damage registration. Native
file mappings remain explicitly unavailable.
No DRI/KMS/XvMC provider or OpenChrome ownership admission is implied.


## Checked EXA 3D handoff and failure retention

The pinned `exa.h` distinguishes a driver marker from full hardware idle.
Following the [X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt),
EXA-only handoff uses the shared MarkSync/WaitMarker path, then requires the
port's optional `idle_2d(ScrnInfoPtr)` hook to prove bounded whole-engine idle
while ACTIVE. No hook means refusal; supported_3d and gpu_quiesce remain
required. Fault, timeout or postcondition failure leaves the state ACTIVE.
This hook is private to the shared server; it does not create an owner or
admit any port. Existing XAA handoff retains its Sync contract.

Shared EXA calls refuse away/borrowed states. Failed marker publication/wait
retains pending state, a sticky per-screen failure flag and the EXA record;
clearing the fault does not authorize reuse or Fini. A successful Fini drains
pending work before detaching the record. Driver teardown must perform that
drain before freeing any storage that WaitMarker reads. MarkSync remains
optional and WaitMarker mandatory, with the exact pinned ExaDriverRec layout.
## Native scanline image uploads (fx-ddxmga round 7)

Native image upload also dispatches registered XAA scanline image callbacks
when direct image-write callbacks are absent (MGA, fx-ddxmga round 7).
The contract is X server 1.7.7 `xaaImage.c:XAAWritePixmapScanline`:
setup/rectangle, padded data into each current buffer, subsequent scanline,
buffer-index rotation, then native synchronous completion. Bytewise staging
permits unaligned, unpadded input without reading outside the last row;
device staging uses checked dwords. Respect the selected scanline flags,
including `NO_GXCOPY`, before setup. This does not supply X GC or pixmap
migration. The shared host fixture checks buffer rotation/replacement,
device versus RAM staging, callback ordering and fault suppression; MGA's
model checks its unchanged FIFO/ILOAD sequence against a pixel oracle.

Native resident EXA image uploads (fx-ddxmga round 8) call the registered
`UploadToScreen` only for GXcopy/full planemask, as pinned 1.7.7
`exa_accel.c:exaDoPutImage` does. Validate source span and the signed byte
pitch before dispatch. Missing/refused callbacks return unsupported; faults
take precedence, and successful callbacks complete through the existing
synchronous mark/wait path. No fallback writes, migration or GC protocol
services are fabricated. The shared fixture checks ordering, refusal,
faults and preflight; the MGA fixture observes checked FIFO/ILOAD writes
and compares complete pixels at every existing family/depth configuration.


### Shared GC rectangle/span CPU slice (fx-ddxintel round 6)

The shared server now uses the complete pinned 1.7.7 GC/GCFuncs/GCOps
records instead of the earlier MGA registration subset. The GC private
resource offset is real. Pinned `fbPolyFillRect` and `fbFillSpans` clipping
loops compile once with checked/error-returning native bitmap dispatch;
`xddx_gc_fill_rects/spans` borrow GC/clip/pattern state synchronously and
intersect composite clipping with pixmap storage before drawing. This
preserves request order and clipping holes, including patterned GX drawing.
Malformed batches and clip-allocation failures precede all pixel writes;
a mid-batch ownership/access error aborts remaining boxes. Normal void FB
entries latch failures. Full X client GC/window lifetime, remaining GC
operations and Render/Damage/DRI2 remain unavailable, and no partial GC ops
table is installed. Source decisions and primary links are in
`intel-ddx-port.md`, with every compilation adaptation in the shared
PATCHES.md. Both pointer widths and native GC bitfield bytes are checked
against pristine declarations. Pixel truth-table, batch-order, overflow,
OOM and existing display ownership tests cover the new boundary.

### Native scratch GC clips (fx-ddxintel round 7)

The checked CPU GC API now also owns per-screen scratch records and cloned
client regions. It rebuilds the pinned MI pixmap composite clip before each
fill, retaining failure atomicity and caller-owned region bytes. Screen
teardown releases scratch GC regions/privates before pixmaps. These records
borrow patterns/fonts/dashes and install no incomplete GC dispatch tables.
The detailed contract and source references are in `intel-ddx-port.md`,
Round 7; full protocol/window GC and UXA remain separate prerequisites.

### Bitmap client clip conversion (fx-ddxintel round 8)

Build the pinned `fbPixmapToRegion` scan/run/coalescing algorithm once in
the shared server, from the already retained `fb/fbpixmap.c`. The checked
native boundary accepts borrowed, local, padded depth/bpp-1 pixmaps, checks
shared framebuffer access before reads, and returns an owned region only
after successful conversion. Original FB and Screen.BitmapToRegion entry
points return NULL on failure. Managed scratch-GC bitmap clips replace their
old region atomically; source pixmaps stay borrowed and unchanged. NULL
clears clipping; zero bits install an empty region. Source/contract links,
OOM checks and evidence requirements are in `intel-ddx-port.md`, Round 8.
Protocol GC/Window dispatch and whole UXA remain unfinished.

## Radeon integration round 2

The shared EXA unit retains both the tracked, borrowed pixmap driver-private
binding and the resident locked offscreen allocator. The shared DIX vocabulary
keeps one PictTransform declaration, the pinned nearest/bilinear filter indices,
Radeon screen metadata and the BitmapToRegion callback. No port-local server
copy is introduced. Both lanes' adaptation records and pristine-source manifest
entries remain in the common xorg-server-headers inventory.

Render and FB consume one modulus macro from the shared DIX vocabulary,
matching pinned include/misc.h. The archive is checked as its own SHA256SUMS
entry as well as against archive_sha256; original_paths still lists only
extracted inputs. The Radeon EXA import oracle now requires the shared
offscreen allocation/free symbols to resolve, without accepting migration
or DRM provider imports into the kernel ABI.

The source authority is the retained [server 1.7.7 archive](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2):
`exa/exa.c:exaGetPixmapDriverPrivate`, `exa/exa_offscreen.c` and
`render/picturestr.h` govern these complementary services. The
[DDX lifecycle design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
is contextual (version 1.9.3); it does not override the pinned declarations.
This conflict resolution does not change Radeon runtime admission or the
outstanding DRM/KMS provider contract in radeon-ddx-port.md.
## DDX integration: EXA ownership and pinned offscreen areas

Keep OpenChrome's checked EXA handoff, physical-aperture waits and sticky
sync failures together with MGA's pinned offscreen allocation/image upload
and Intel's shared GC services, each once in the shared server. Before
saving or freeing offscreen areas during Fini, the existing usable/pending
check must succeed after WaitSync. An unsuccessful wait retains both the
EXA record and its areas; clearing the transport fault does not authorize
teardown. Successful teardown saves/frees areas before detaching the record.

Research: [pinned X server 1.7.7 release](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2),
`exa/exa.c:1037–1084` and `exa/exa_offscreen.c:55–70`, inspected from the local
exact archive: upstream Fini is a no-op, and CPU reliance on offscreen bytes
requires completed drawing. The save-before-free contract comes from the
latter file. The added native Fini cleanup is Ciuki glue, preserving its
checked completion boundary. The [X.Org lifecycle description](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
(version 1.9.3; pinned 1.7.7 decides ABI) requires generation/VT restoration.
No runtime admission or additional hardware capability follows from resolving
these integration conflicts. The host fixture combines failed-sync retention
with live offscreen areas and retains all previous ownership/upload cases.

MGA's legacy register-model VT fixture must still exercise restoration and
release-proof retry, but report the retained EXA synchronization error when
a final wait already failed. Its legacy (non-physical-transport) LeaveVT path
restores the mode and reaches AWAY while returning EIO; it does not establish
EXA recovery. Keep the XAA success expectation and all existing timeout,
pixel, allocation and cleanup checks. Physical-owner recovery/admission is
outside this integration correction. Compared with the pinned
[MGA 2.0.1 release](https://www.x.org/releases/individual/driver/xf86-video-mga-2.0.1.tar.xz),
`src/mga_driver.c:3715–3733` restores/locks VGA during LeaveVT;
`src/mga_exa.c:749–761` waits for FIFO and idle. The native shared error
retention augments these unchanged release sequences.

## Radeon integration round 3

Resolve the OpenChrome/Radeon overlap once in the common server. Keep the
checked pinned cursor algorithms in cursors.c, including retained uploads,
mixed heads and bounded mono scratch. Extend their native boundary to both
32/64 square cursor geometries already supported by the presenter, and
interpret planar source/mask buffers with the presenter's whole-plane layout.
The incoming OpenChrome pixel/format/VT/OOM fixture and the Radeon mixed-head,
retention and fault fixture must both pass; a retained upload may have a
different pointer while preserving all bytes. Native borrowed cursor predicates reject unsupported VT/fault, dimensions
and transforms without retaining X cursor resources. Hidden reload does no
hardware work; visible reload replays one upload. Detach clears the previous
ARGB upload type before a later mono registration. Keep one damage/shadow implementation; shadowUpdatePackedWeak exposes
the checked packed updater, while an incomplete Screen still refuses setup.

Keep the per-instance xddx_errno_location slot and native file-backed
mmap/munmap refusal with ENOSYS. No second process-global errno or libc mmap
symbol is introduced. OpenChrome's tests must check the same instance slot
and the real shadow capability. Retain both sides' configuration coverage
using the function names actually present in the selected cursor code.

Source authority: the exact [X server 1.7.7 archive](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2),
`hw/xfree86/modes/xf86Cursors.c` conversion/init/reload and
`hw/xfree86/ramdac/xf86HWCurs.c` realization. The latter realizes format 0
as two whole planes; adapt the conversion view explicitly, retaining pristine
inputs and documenting the change in PATCHES.md. The online
[DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
is contextual (1.9.3), not the pinned ABI. Shared service resolution grants
no Radeon/OpenChrome owner or DRM/KMS admission.

**Screens without a Display `Virtual` line (fx-r300 c25, design
f7-family-radeon-r300.md 21.45).** `struct xddx_hooks` gains the optional
last member `virtual_from_mode` (`xddx_virtual_from_mode()`, default false).
Every port so far gets `Virtual = layout.pitch_pixels`, as before. A port
that sets the hook (ATI KMS) gets no `Virtual` line: `xddx_enter` leaves
`DispPtr->virtualX/Y` at 0 and `crtc.c` `xf86InitialConfiguration` takes
X.Org 1.7.7's branch for that case (xf86Crtc.c 2425-2466 with
`xf86DefaultScreenLimits` 1028-1081: the enabled CRTC's desired mode, here
the requested one, plus the probed modes when the driver cannot grow the
screen, clamped to the size range; the screen's size range narrowed to it
when the driver cannot grow). The driver then computes `displayWidth`
itself, so the layout's `pitch_pixels` is that pitch and the screen keeps
the mode's width.

## fx-gpumerge round 3: one server service per X server function (2026-11-30)

The installed line (fx-ddxnouveau: xf86-video-nouveau 1.0.1) and the fx-r300
lane (xf86-video-ati 6.14.6 KMS) each added the same X server services to the
shared server. The merge keeps one implementation of each, serving both DDX
ports and the historical DRI server:

| Service | One implementation | Source of the behaviour |
| --- | --- | --- |
| DRI2 (`dri2.c`, `include/dri2.h`) | one screen record and one refcounted drawable record; fx-r300's storage/present/window paths and fx-ddxnouveau's client drawables with queued swaps on it | xorg-server 1.7.7 `hw/xfree86/dri2/dri2.c`; the version-4 interface as xorg-server 1.9.0 `dri2.h` lays out `DRI2InfoRec` (ScheduleSwap, GetMSC, ScheduleWaitMSC, numDrivers, driverNames) and 1.9.0 `dri2.c` accepts it: `DRI2ScreenInit` takes version 3 or a version-4 record without a scheduler, `DRI2SwapBuffers` then blits ("Old DDX or no swap interval, just blit", CopyRegion + `DRI2SwapComplete(DRI2_BLIT_COMPLETE)`), "Driver too old: use the old-style driverName field". `DRI2INFOREC_VERSION` is 4: ATI's scheduler stays compiled out (it also needs `HAVE_LIST_H`), so it passes a version-4 record without one |
| DRI2 file | the port's `dri2_master`/`dri2_auth` hooks when it has its own DRM transport (ATI), else a file of the server's libdrm personality (`drm.c`, nouveau); `DRI2Authenticate` without a hook is `drmAuthMagic` on that file (1.7.7 `dri2.c`) | |
| Block/wakeup handlers, general sockets, dispatch (`events.c`) | fx-r300's `xddx_dispatch` (sockets, screen handlers, timers, owner per handler); the historical server's passes are `xddx_events_run`; `FlushCallback` runs at the start of each pass | 1.7.7 `dix/dixutils.c`, `os/WaitFor.c`; `dix/dispatch.c` + `os/io.c` `FlushAllOutput` (CallCallbacks(&FlushCallback)) end each request pass before the next WaitForSomething |
| Wakeup read mask | `xddx_events.h struct xddx_fd_set` (descriptor tokens); ATI's generated drmmode and nouveau's `native_drmmode.c` wrapper read it through `xddx_fd_isset` | a provider's DRM file token is not a select bit |
| `OSTimePtr`, `BlockHandlerProcPtr` | `struct timeval **`, declared once in `xddx_dix.h` | xproto `X11/Xdefs.h` |
| EXA driver/mixed storage (`exa_pixmaps.c`) | fx-r300's storage; fx-ddxnouveau's parallel driver-pixmap layer in `exa.c` removed; its CPU-copy helpers (`xddx_exa_prepare_cpu`) use the storage's balanced access; a latched fault keeps a driver BO and its header (fx-ddxnouveau retention) | 1.7.7 `exa/exa_driver.c`, `exa_mixed.c` (`exaCreatePixmap_mixed` starts in system memory) |
| `xf86CrtcRotate`, `PictureTransformPoint` | fx-r300's `rotate.c` and `transform.c`; the identity-only and integer copies removed | 1.7.7 `xf86Rotate.c`, `render/matrix.c` over pixman |

Two scratch-GC CopyArea paths remain (`gc_copy.c`, upstream names, nouveau;
`copy.c`, `xddx_copy_gc_*`, ATI through its `config.h`). They differ in the
CPU fallback (fx-ddxnouveau: upstream `exaCopyNtoN` falls back to software;
fx-r300: refuses for driver-backed objects) and in completion (per-box
synchronous fence vs one `PrepareCopy` for the region); unifying them changes
one port's tested contract and is left to the lead (round-3 report).

fx-gpumerge round 4 (lead decision 5): the fault policy is one for both
services. `DRI2CloseScreen` retains every DRI2 record and buffer while the
owner's fault is latched, as EXA retains a faulted driver's BOs and headers
(`exa_pixmaps.c destroy_pixmap`, `exa.c exaDriverFini`): the buffers are
driver objects of an engine nothing has proved idle. The close after the
owner's recovery (the server's `xddx_objects_screen_fini`) releases them;
that teardown stops, latching `xddx_cleanup_with_dri2_retained` if nothing
was latched, while DRI2 records still name the generation's pixmaps (as it
stops during a CPU access). Before, DRI2 closed a screen after a loss.

## fx-intelops round 3 (2026-12-19): what the Intel UXA composition adds to the server

xf86-video-intel 2.21.15's UXA/DRI2 driver (`intelddx/uxa_build.py`) is the
first port to call the X server's own GC, window and Render paths instead of
only XAA/EXA driver hooks. The server gains, each from its pinned source:

- Records: `BoxRec` is `struct pixman_box16` and `PictTransform`
  `struct pixman_transform` (1.7.7 `regionstr.h`, `picture.h`), with the
  bodies defined here only when `pixman.h` was not included first, and
  `pict_f_transform` is `pixman_f_transform` (`picturestr.h` 59-60) then;
  `WindowRec` gains `background`/`border` (`PixUnion`), `backgroundState`,
  `borderIsPixel`, `borderClip`; `ScreenRec` gains `GetSpans`, `CreateGC`,
  `ChangeWindowAttributes` (all last members, typed as 1.7.7); `ClientRec`
  gains `devPrivates`; the Render screen slots `Glyphs`, `CompositeRects`,
  `Trapezoids`, `Triangles`, `TriStrip`, `TriFan`, `RasterizeTrapezoid`,
  `AddTriangles`, `AddTraps`, `RealizeGlyph`, `UnrealizeGlyph` are typed
  (`picturestr.h` 250-334); `PictSolidFill` moves from `render.c` into
  `xddx_render.h`; dri2proto 2.6's `DRI2BufferHiz` (10).
- Services (`xserver.c`): `LogVMessageVerb`/`LogMessage` (os/log.c) on the
  server's message sink; `xf86getBoolValue` (1.7.7 `xf86Option.c` 457-482
  `GetBoolValue`, exported by later servers; the option parser's
  `OPTV_BOOLEAN` now calls it); `SaveScreens` (dix/window.c 3125-3250 with
  no XACE denial, no external saver, `PreferBlanking` and no saver window,
  so a screen whose DDX refuses to blank is not saved; state in
  `struct xddx`: `screen_saved` holds `screenIsSaved` + 1 so that the
  zeroed record means `SCREEN_SAVER_OFF`, and `saver_blanked` holds the
  `windowstr.h` 217-218 values, zero being `SCREEN_IS_BLANKED` as
  upstream); `xf86LoadKernelModule`
  answers 0 as a failed modprobe (modules load by PCI ID before the DDX
  runs, KM7); `xddx_rand` (ISO C 7.22.2.2) and `xddx_qsort` (insertion
  sort, as the nouveau port's private runtime); `xddx_no_file_write`,
  `_stat`, `_access` (`EBADF`/`ENOENT`).
- `dix_resources.c`: `dixLookupResourceByType` (dix/resource.c 857-885)
  over the native database (exact id and type, `BadValue` when absent,
  the client's `errorValue` set, XACE admitting).
- `drm.c`: `xddx_poll`, poll(2) over libdrm descriptors as Linux `drm_poll`
  (`POLLIN` while the provider has an event queued, `POLLNVAL` for an
  unknown descriptor); the server waits only at its block-handler
  boundary, so a nonzero timeout is `EINVAL`.
- `gen/mode_helpers.c.inc`: `xf86ValidateModesSize` selected verbatim from
  1.7.7 `xf86Modes.c` 359-378 (`generate.py` `MODE_HELPERS`). `generate.py
  --check` leaves `gen/libdrm_legacy.c.inc` to its own generator
  (`OTHER_GENERATORS`, `drm_legacy_generate.py`).
- Freestanding libc headers: `include/libc/poll.h`, `sys/poll.h` and
  `time.h` are new, and `sys/stat.h` now follows the same rule. Each one
  defines its records only when `__STDC_HOSTED__` is 0 and otherwise
  `#include_next`s the host header. The ASan/UBSan host builds of the
  server put this directory on the path beside glibc, and without the rule
  they redefined `struct timespec`, `struct pollfd` and `struct stat`.
- `xddx_events.h` `M_ANY` and `DixWriteAccess` take the pinned values
  (`pixmap.h` 65: -1, `dixaccess.h` 25), guarded so `include/dix.h` (the
  UXA vocabulary: X.h, dixaccess.h, pixmap.h, render.h constants,
  `CREATE_PIXMAP_USAGE_*`) can restate them; `dixLookupDrawable` ignores
  the type mask, so no caller changes.

Still missing for UXA at the start of round 3 (`uxa_build.SERVER_GAP`): 36
fb/mi entry points of 1.7.7 (GC creation and validation,
copy/image/span/point/line/segment/glyph/push paths, fb24_32 tiles, Render
composite/traps, migc, polygons, filled arcs, rectangles, poly/image text
and the mipict/mitrap/mitri bounds). The next section closes that gap.

### The 1.7.7 fb/mi GC layer (fx-intelops round 3, 2026-12-19)

`third_party/xorg-server-headers/ciuki/fbmi/` holds the 1.7.7 fb and mi
units the UXA composition reaches, generated by `ciuki/fbmi_generate.py`
from the pinned sources (`xorg-server-1.7.7.tar.bz2`, SHA-256 `54c4d32b…`,
and the files listed in that directory's `UPSTREAM.json`). Whole units are
included verbatim. Units that also define paths the native server owns
(window tree, screen init, Render dispatch, fonts) contribute only the
named functions, copied verbatim. Deviations G1-G12 are in
`third_party/xorg-server-headers/PATCHES.md`; the font utilities come from
libXfont 1.4.1 (`fontutil.c` `GetGlyphs`, `patcache.c` whole;
`third_party/libXfont-1.4.1`) and the font records from fontsproto 2.1.0
(`third_party/fontsproto-2.1.0`). `generate.py --check` also compares the
file set.

Link model (`xddx/build.py`):

- `SHARED` gains the three screen units `fballpriv.c`, `fbscreen.c` and
  `miscrinit.c` (`fbAllocatePrivates`, `fbQueryBestSize`,
  `fbUnrealizeFont`, `miSetZeroLineBias`, which replaces the earlier no-op).
- `FBMI` is the rest (40 units). Only compositions that call the fb GC
  paths link it, today `intelddx/uxa_build.composition_sources()`. The
  hosted ASan builds keep every instrumented global (for example
  `fbGCOps`), so linking `FBMI` everywhere would pull the whole layer into
  every port.
- `fbScreenInit` installs `QueryBestSize` and `UnrealizeFont`. When the fb
  GC layer is linked (weak `fbCreateGC`, `fbGetSpans`, `fbGetImage`,
  `fbChangeWindowAttributes`), it also does the 1.7.7 `fbSetupScreen`
  registrations: `fbAllocatePrivates` (so `fbCreateGC` finds its GC
  private: 1.7.7 `dixLookupPrivate` on an unrequested key reads NULL),
  `CreateGC`, `GetSpans`, `GetImage`, `ChangeWindowAttributes`, and the
  zero-line bias `DEFAULTZEROLINEBIAS` (`mi/miline.h` 54). `CloseScreen`
  frees the fb screen private, as `fbCloseScreen` 40-42 does. Screens
  without the layer allocate nothing: the radeon unified EXA heap check
  (`live == 0`) depends on that.
- `ValidateGC` (`gc_copy.c`) is now 1.7.7 `dix/gc.c` 76-81: it calls the
  GC's `funcs->ValidateGC` with the pending changes, then clears them and
  records the drawable's serial number.
- `render.c` exports `fbComposite`. `fbAddTraps` reaches pixman through
  `xddx_pixman_add_traps` (`render_pixman.c`; `fbtrap.c` 36-52 ignores the
  image offsets, as here).
- `hypot` is newlib 4.5.0's `e_hypot.c` (`third_party/newlib-xddx-math`),
  for the wide-line code.
- `server_flags()` adds `-Werror=implicit-function-declaration` and
  `-Werror=implicit-int`. `-Wno-everything` had hidden calls to
  undeclared functions that then failed at the hosted link.

Records added for the layer: `ScreenRec.UnrealizeFont` (last member);
`FontRec`/`CharInfoRec` tags as in fontstruct.h; `WindowRec` gains
`winSize`, `backStorage`, `realized` and `optional`. `include/miline.h`
defines `DEFAULTZEROLINEBIAS`.

Host evidence: `tests/host/test_intel_uxa.py` `test_fbmi_layer` builds the
vendored pixman, the server and `FBMI` (ASan on upstream units, `-m32`) and
runs `tests/host/xddx_fbmi_test.c` through the real `fbScreenInit`. That
test checks 73 cases: registrations, scratch GCs, `ValidateGC`, solid and
clipped fills, points, zero-width and wide lines, dashes, rectangles,
convex and complex polygons, filled arcs, raster ops and planemask,
Put/GetImage, GetSpans, CopyArea with graphics exposures, CopyPlane,
PushPixels, stipples, tiles, `DoChangeGC` errors, and `FreeGC`/`CloseScreen`
with no live allocation. `test_fbmi_views_current` keeps the generated
views current and the `SHARED`/`FBMI` split exact.

Open for the Intel composition (round 3 item 1): native DRI2 windows are
bare `DrawableRec` shapes (`dri2.c`). `miDoCopy` reads `realized` and
`miComputeCompositeClip` reads `clipList`, so a DRI2 window that reaches a
UXA GC path needs a real `WindowRec`. The native `GetScratchGC` installs
the native funcs/ops, so on a UXA screen scratch GCs must come from
`screen->CreateGC` (`CreateScratchGC`/`FreeGC` are linked with `FBMI`).

Closed in fx-intelops round 4: `dri2.c` builds DRI2 windows as `WindowRec`
records (a child of the root at the window's position, realized and
viewable, its clip list the visible boxes the caller presents), and `gc_copy.c` `GetScratchGC` takes the GC from
`screen->CreateGC` on a screen whose port registers fb's GC layer (the
`fb_layer` hook: the Intel UXA composition), as 1.7.7 `CreateScratchGC`
does, so UXA's GC funcs and ops apply.
Round 4 also changed `xf86LoaderCheckSymbol` (`DRI2Version`), `fbScreenInit`
(the screen pixmap in `devPrivate`), `screen_for` (one configuration per
device for a port with the `single_configuration` hook) and `drmClose`
(release deferred to the last unmap):
`third_party/xorg-server-headers/PATCHES.md` R4-1..R4-4.

## DRI1 module whole (fx-intelops round 5, 2026-12-20)

The server carries xorg-server 1.7.7 `hw/xfree86/dri` whole: `dri.c`
(`xddx/dri.c`), `xf86dri.c` and `drimodule.c` (`xddx/dri_ext.c`), from
`generate.py` views (patches L3-L7, `third_party/xorg-server-headers/
PATCHES.md`). Their vocabulary is `include/xddx_dri.h` (xf86driproto
2.1.0, the pristine `xf86Module.h`, the 1.7.7 `misc.h`/`dixstruct.h`/
`protocol-versions.h` definitions they use). Server services added for
them: `LookupClientResourceComplex` (dix/resource.c 697-724,
`dix_resources.c`), `strtol`, `LocalClient`, `LoadExtension` with the
per-generation `xddx_init_extensions` (after ScreenInit, before
CreateScreenResources, as dix/main.c), the built-in `dri` module load
(`xddx_dri_module_load`) and the crtc notify wrappers (`xf86Crtc.c`
`xf86_wrap_crtc_notify`, `xf86_unwrap_crtc_notify`, `xf86_crtc_notify`,
selected into `gen/xf86Crtc.c.inc`). `test_xddx.py`'s configuration
comparator drops i386 REL addends into `.rodata.str*` and `.text` (unit
layout, not record members); `DRIScreenInit` is configuration-dependent
(its PANORAMIX branch). Details and the open i810 step:
`docs/design/i810-drm-complete.md` section 10.

## Round 6: line pitches, SIGIO, DRI request boundary (fx-intelops, 2026-12-20)

Pitch lists (lead decision R5-3). `xf86ValidateModes` with a driver list
follows xorg-server 1.7.7's line-pitch selection (xf86Mode.c 1216-1219, 1319-1343, 1366-1378,
1592-1654): `xInc` defaults to 8, the virtual width rounds up to it, and
the pitch is the first list member at least the virtual width that
`miScanLineWidth` (mi/mibank.c, selected whole into `gen/mibank.c.inc`)
keeps for the virtual size; without a fixed virtual height a taller mode
revalidates the pitch; no member is `MODE_BAD_WIDTH`; the driver's
`MODECHECK_FINAL` sees the proposed virtual geometry. The screen's
`displayWidth` can then exceed the layout's pitch, and each port reports
the DDX's pitch (the frame's). Ports that pass a list, with their mode
suites rerun: Cirrus (`alp_driver.c` `GetAccelPitchValues` with
acceleration, `lg_driver.c` `LgLinePitches`: a 641-pixel virtual width now
has pitch 768), MGA (`mga_driver.c`/`mga_merge.c` `linePitches`), Trident
(`GetAccelPitchValues` with acceleration) and i810 (DRI1 {512, 1024, 2048,
4096}: 640 and 800 wide modes get `displayWidth` 1024). S3 ViRGE, i740,
mach64, riva and tdfx pass `NULL` (min/max path, unchanged). Without a
list the server keeps the layout's pitch and refuses one the increment does
not divide, where 1.7.7 would round it: a recorded deviation, so a frame is
never given a pitch the layout did not allocate.

SIGIO. The platform delivers no signals. `events.c` keeps os-support/
shared/sigio.c's handler table (`xf86InstallSIGIOHandler`,
`xf86RemoveSIGIOHandler`; 16 entries; DRM file descriptors of this server
only; each entry tagged with its allocation owner and dropped with it), and
`xddx_dispatch` runs each handler whose DRM file has an event ready
(`xddx_drm_ready`) before the wakeup handlers, where the kernel would raise
SIGIO. `DRIScreenInit`'s `DRISigioHandler` install therefore succeeds
(dri.c 498-509).

DRI request boundary. Xorg runs every request between the DRI wakeup
handler (`DRIDoWakeupHandler`: DRM lock, X context swapped in) and the
block handler (`DRIDoBlockHandler`: X context out, unlock) of
WaitForSomething (dri.c 1619-1691), so the server holds the DRM lock only
while it dispatches; `DRIScreenInit` takes the lock once
(`grabbedDRILock`, dri.c 525-526) and the first block handler releases it.
The native server has no select loop, so `dri.c` `xddx_request_begin` and
`xddx_request_end` bracket each outermost native call (`xddx_dispatch`,
`xddx_extension_dispatch`, every `intel_port.c` entry; nested calls are
counted). With a wrapped DRI screen `begin` first checks that the lock can
be taken by the X context (`DRILock`, the SAREA lock word holds
`DRM_LOCK_HELD` with `myContext`), then runs the wakeup handlers;
`end` runs the block handlers. A client holding the DRM lock beyond the
module's bounded lock wait refuses the request: `-EBUSY`, an extension
request `BadAccess` (deviation: Xorg would sleep in `drmGetLock` until the
client unlocks).

Loader. The built-in `dri` module loads at `xddx_open` (1.7.7
ModuleDefaults), and `xf86LoaderCheckSymbol("drmAvailable")` is TRUE while
it is loaded with a DRM provider (`I810DRIScreenInit`, i810_dri.c 179).
`GlxSetVisualConfigs` stays FALSE: Radeon UMS DRI1 stays gated (decision
R5-4, accepted). xf86-video-nouveau keeps `xddx_kms_open_master` (decision
R5-5, accepted).

CRTC. `xf86DisableUnusedFunctions` destroys a disabled CRTC's rotation
shadow and ends with `xf86_crtc_notify(pScrn->pScreen)` (xf86Crtc.c
2817-2846), so a DRI1 screen on a RandR 1.2 DDX sees the change through
its wrapped `dri_crtc_notify`. Byte records: `third_party/
xorg-server-headers/PATCHES.md` R6-1 to R6-5.

## Round 7: DRI/GLX platform lifetimes and recorded deviations (2026-12-20)

Review findings 6 and 9 correct the scope of the Round 6 record. The
native `xf86ValidateModes` is a platform adaptation, not the whole 1.7.7
function. Its pitch-list selection follows xf86Mode.c; these differences
remain explicit:

- The native call passes `virtualX = layout pitch` with `virtualY = 0`;
  upstream 1224-1227 refuses that call shape.
- Native final virtual height rises to `minHeight`; upstream 1716-1721
  refuses an insufficient height.
- Native `MODE_BAD_WIDTH` precedes maxHeight and clock checks; upstream
  1595-1606 orders those checks differently.
- Native does not run `xf86CheckModeSize`/`MODE_MEM_VIRT`.
- Proposed final geometry is installed for `MODECHECK_FINAL` only with a
  pitch list. The no-list pitch behavior is recorded above.

The original 1.7.7 DRI module runs whole. Its platform answers are:
`xf86VGAarbiterAllowDRI = TRUE`, the non-libpciaccess-arbiter branch of
xf86VGAarbiter.c 1105-1113, under the kernel's single VGA owner;
`xf86ConfigDRI = {-1, 0, 0, NULL}`, xf86Config.c 2238-2248 with no DRI
configuration section; `noXFree86DRIExtension = FALSE`, os/utils.c 173
without the disabling switch; and the native loader refuses the DRI
module without a DRM provider. `DRIQueryVersion`, `DRICreatePCIBusID`
and `drmAvailable` are all visible only after that module loaded.
`xf86configptr` is defined in xf86Globals.c 153; xf86Config.c assigns it.

L8/L9 check `drmGetEntry` allocation failure in SIGIO install/remove.
The native handler table now replaces an existing fd before looking for
an empty slot (upstream sigio.c). Its 16 entries are a native platform
limit; upstream uses MAXDEVICES+1. Delivery remains the event dispatch
described above. The legacy libdrm generator's extracted functions start
after their license blocks; the generated file retains the source notice.

`glx_dri.c` supplies native per-client context/drawable records. Its
mandatory core callbacks correspond to glx/glxdri.c 219-327 and 613-740:
DRI context creation, provider creation, provider rollback before DRI
destruction; drawable creation/destruction; bind/unbind and swap. This is
a private native frontend interface, not the X socket GLX dispatcher or
an in-kernel Mesa renderer. Calls require an authenticated DIX client,
the bound screen visual and a real provider. Missing provider methods
refuse creation. Sharing and binding require the same client generation,
screen and provider identity. Busy destruction retains every record for
retry. Disconnect destroys contexts before drawables and precedes DIX
resource deletion; a live record refuses screen close. Window resolution
uses the retained XID and pointer identity, including after DestroyWindow,
without dereferencing freed window storage.

Source: [xorg-server 1.7.7 archive](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2),
checked against the pinned archive, including glx/glxdri.c. The native
representation and refusal-on-busy extension are platform deviations;
none of these callbacks claim to execute GL commands without a provider.

These records retain the native provider's callback table, context and
objects until destruction succeeds. The existing module-unload reference
scan must therefore count those roots too, including a busy/refused close;
it compares addresses without dereferencing provider objects. This follows
the retained-root rule of the shared server's unload contract and Xorg
1.7.7 `hw/xfree86/loader/loadmod.c` `UnloadModule`: a provider cannot leave
while the server still holds its entry points. The pinned source archive
and [X.Org DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
supply the lifecycle context; the native scanner is platform glue.
## xf86-video-modesetting 0.9.0 on the native server (fx-chromeh6 part 3, 2026-12-21)

The VIA Chrome9 presentation path (lead decision D2) hosts the whole
xf86-video-modesetting 0.9.0 release (`third_party/xf86-video-modesetting-0.9.0/`,
its `PATCHES.md`) on the Chrome9 module's KMS. The shared server gained the
1.7.7 behaviour that release reaches; every addition serves any port:

| Change | 1.7.7 source | Effect on existing ports |
| --- | --- | --- |
| `server.c driver_probe`: a driver with `PciProbe` is probed through its id table first; its legacy `Probe` runs when it has no `PciProbe` or the PCI probe found no screen | `common/xf86Init.c` 509-530 `xf86CallDriverProbe` | a driver with only one of the two is probed as before. Of the imported releases only modesetting has both on this path (VESA 2.3.0 has both but probes through `vesa/ddx.c`, which already calls `PciProbe`; every other release has only one of them, with `XSERVER_LIBPCIACCESS` selecting `PciProbe` where both are written) |
| `xserver.c xf86ClaimFbSlot` (-1: the bound PCI function is claimed before any probe) and `xf86ConfigFbEntity` (returns the screen unchanged: the one entity is BUS_PCI) | `common/xf86fbBus.c` 51-75, `common/xf86Helper.c` 2422-2440 | new symbols only |
| `xserver.c xf86FindOptionValue`: the configuration's option value, `""` for an option without a value | `common/xf86Option.c` 395-399 | fx-h6land: one definition with the one fx-intelops round 4 added (parser/Flags.c 315-347 over a parsed list, xf86-video-intel's `get_accel_method`); the native holders (a `GDevRec`'s NULL `options`, a screen's `options` set by `xf86CollectOptions`) answer from the port's options and the screen's extras |
| `drm.c drmGetBusid`/`drmFreeBusid`: two `DRM_IOCTL_GET_UNIQUE` calls (length, then string) on the server's libdrm personality; bounded where upstream is not: at most 4095 bytes, and a length that changed between the calls answers NULL (upstream would write its terminator outside the buffer) | libdrm `xf86drm.c` 1417-1451 | new symbols only |
| `include/libc/fcntl.h O_RDWR` (02) | Linux `asm-generic/fcntl.h` | fx-h6land: one definition with the `O_RDWR 2` fx-intelops round 3 added (same value) |
| `cursors.c`: an accepted `UseHWCursor`/`UseHWCursorARGB` offer stores a cursor record (size and hotspot) in `xf86_config->cursor`, owned by the cursor registration and unlinked before it is freed | `xf86Cursors.c` `xf86_use_hw_cursor`/`xf86_use_hw_cursor_argb` store the offered cursor there; modesetting's `drmmode_show_cursor` reads its hotspot for `drmModeSetCursor2` | the field was NULL before (the shared fixture `tests/host/xddx_cursors_test.c`, run by `test_radeon_ddx.py`, asserted that; it now checks the copy, that a refused offer keeps it, and that `xf86_cursors_fini` and a head's detach clear it); no other imported release reads it. Still no X cursor resource is retained. Deviation: 1.7.7 stores the cursor before its size check, the native server only after the offer passes validation |

Regression evidence for the existing ports is in
`docs/validation/fx-chromeh6.md` (Part 3).
