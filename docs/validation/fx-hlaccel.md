# fx-hlaccel: launcher, message polling and game cleanup

## Round 4: nonblocking admission before cursor exclusion

Microsoft [DD_FLIPDATA](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-dd_flipdata)
requires DONOTWAIT to return the busy result when the accelerator is busy;
the [Flip contract](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-flip)
also distinguishes this from the default waiting behavior. Repository
inspection found that resident SHOW excludes the software pointer before
the driver's busy check. Exclusion calls `lsc_cpu()`, whose synchronous
engine drain can turn a busy request into a successful, delayed flip.
The Resource Kit's read-only `wrkc12_1.htm:18` confirms accelerated
offscreen blits/flipping, but does not specify DONOTWAIT admission order;
that decision follows the HAL contract above and the measured defect.

Decision: use the same read-only fbdev admission checks both before SHOW
preparation and at submission. For DONOTWAIT, the first check must precede
cursor exclusion, row-zero preservation, palette loading and gamma work.
It validates generation/epoch, engine ownership/capabilities, uncertain
scanout and immediate readiness, without synchronizing or querying the
offscreen heap. A refusal must leave cursor pixels/state and every front
association intact. The submission check remains necessary after preparation.
The helper is kernel-internal; the public 60-byte SHOW ABI is unchanged.

The production presenter/fbdev regression uses a drawn software pointer
and a sync model that advances 80,000 us and clears engine busy state.
Before the fix, DONOTWAIT returned success, waited 80,000 us and flipped
once (behavioral assertion failure recorded in the Round 4 report). The
regression requires EBUSY, zero model wait, no sync, no heap query or engine
submission, unchanged surface records/scanout/cursor, an idle retry, and a
blocking control that really drains the modeled workload.

## Round 3: review regressions and decisions

The Microsoft [GetDC contract](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-getdc)
permits GDI drawing on a locked DirectDraw surface. A software primitive must
retain its staging pixels until its damage is submitted. The primary's
conservative freshness query therefore belongs to the outer GDI call, not
each pixel accessor; separate calls must still observe another consumer.

Microsoft [Flip](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-flip)
and [DD_FLIPDATA](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-dd_flipdata)
carry both nonblocking and NOVSYNC flags to the driver. Resident SHOW must
carry these policies too: no retrace wait for either request, and busy
refusal before submitting work for a nonblocking request. Normal blocking
flips and palette synchronization retain their existing policy.
`ciuki_present2d` adds a final 32-bit `flags` field (size 60, offset 56):
NOVSYNC=1 and DONOTWAIT=2, valid only for SHOW. The independent ABI oracle
pins both constants, the field offset and the new record size. All image
consumers must be rebuilt together. A successful resident Flip records its
frame after rotation without issuing a second SHOW with default flags.

The [65554 datasheet](https://copleyservices.com/65554_Datasheet.pdf), CR40
(PDF page 154, printed 10-32), requires XR09.0 for the extended start-address
latch. An accepted firmware mode with XR09.0 clear must retain accelerated
blits and present through the common blit path; it must not advertise that
flip callback. Do not change firmware addressing/timing bits to enable it.

A failed display-start submission is not proof that the old front is still
displayed. The common boundary must restore the previous front with a
checked blocking flip, or refuse subsequent resident pixel work until that
recovery succeeds. A cached row match cannot substitute for recovery, and
destroy/reallocation cannot write storage while its scanout is uncertain.

The production launch transport returns ETIMEDOUT after queuing a request
without learning its PID. On that result, stop the test run through the
existing unknown-process path: a delayed reply cannot authorize subsequent
checks or termination of an unrelated, previously tracked process family.

Round 3 rechecked the local Resource Kit `wrkc12_1.htm:18` (accelerated
offscreen blits and buffer flipping) and `wrkc25_5.htm:49–51` (Win32
preemption and separate message queues). The prior polling and media
decisions remain unchanged; this round qualifies the five review cases.

Each review finding has a regression exercised against the pre-fix code;
commands, failures, final results and physical qualification remain in the
Round 3 implementer report.

## Round 2 continuation: retained windows and indexed activation

Continuation research checked the Microsoft [surface callback contract](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-dd_surfacecallbacks),
[blit records](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-dd_bltdata),
[flip records](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-dd_flipdata),
[Flip associations](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-flip)
and [shared GDI primary](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-getgdisurface).
The read-only Resource Kit `wrkc12_1.htm` line 18 describes offscreen
bitmaps, accelerated blits and buffer flipping. USER previously withdrew its
single native primary when a dialog overlaps it and resumes CPU composition.
The continuation retains each eligible window in native VRAM instead, draws
through the existing GDI binding, and composes damage with engine copies in
z order. RAM remains staging for software primitives and lease withdrawal.
These are private implementations of the existing surface ABI.

The continuation also admits owned offscreen rows and display-start flips
through the existing engines below. Upstream DDX entry points remain the
authority for address packing and engine commands; the Ciuki adapter owns
the additional interval, bounds, synchronization and teardown.

| Providers | Checked engine/display-start source and decision |
| --- | --- |
| Mach64, Rage128, Matrox, Riva128 | Pinned X.Org `ATIAdjustFrame`, `R128AdjustFrame`, `MGAAdjustFrame`, `RivaAdjustFrame`; widen engine limits only inside claimed rows. |
| Cirrus, Trident, ViRGE, i740 | Pinned X.Org `Alp/LgAdjustFrame`, `TRIDENTAdjustFrame`, `S3VAdjustFrame`, `I740AdjustFrame`; preserve cursor/mono reservations and restore family clipping per operation. |
| Radeon, NVIDIA native | Existing native engine and CRTC registers; NVIDIA nouveau61 grows its actual pinned scanout BO before publication, rather than inventing a linear EXA object. |
| i810, Intel gen2/gen3 | Fresh NORMAL RAM backing, ledger pins and saved/restored GGTT entries; display-base register flip, no BIOS mode set. |
| NeoMagic, HiQV, UniChrome | Vendor/upstream display-start fields; full row/address bounds and bounded vblank waits. HiQV requires extended CR40 addressing enabled. |
| SiS300/315, 3dfx | Pinned X.Org `SISAdjustFrame`/`TDFXAdjustFrame`; checked CRT1/CRT2/desktop start writes. |

Pinned source archives are the corresponding releases from the official
[X.Org driver archive](https://xorg.freedesktop.org/archive/individual/driver/),
already retained in `third_party/`. Shared XDDX uses `AdjustFrame` with the
admitted root layout. BO-managed EXA keeps its real root object; only a
linear, separately owned framebuffer may use a temporary extended header.

The Linux [i810 register definitions](https://codebrowser.dev/linux/linux/drivers/video/fbdev/i810/i810_regs.h.html)
and [Intel GTT implementation](https://codebrowser.dev/linux/linux/drivers/char/agp/intel-gtt.c.html)
describe valid PTE publication and cache flushing. The Intel
[primary-plane implementation](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/i915/display/i9xx_plane.c)
records i830 erratum ALM026: reads can return the previously latched base.
The native driver therefore tracks one pending latch, waits before reuse
or release, and verifies the new base after vblank. A timeout retains its
GGTT backing, pins and claims.

The continuation audit extended the same release ordering to all new
offscreen backends: home the display, complete a bounded retrace, then
withdraw the rows and return their claims. A cached row-zero value after
a failed wait is not proof of a completed latch. Every release retry for
potentially displayed storage waits again; unused heaps can still leave an
idle recovered engine. i810 retains its backing and saved GGTT entries until the home
readback succeeds. Regression schedules hold retrace stuck over two release
attempts before allowing recovery. Emergency register-only home callbacks
remain separate from this checked normal teardown.

NeoMagic packing follows upstream
[neofb pan-display](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/neofb.c).
The [65554 datasheet](https://copleyservices.com/65554_Datasheet.pdf), pages
137–138, 153 and 186, defines CR40/XR09 and the 13-bit BR08 dimensions.
UniChrome follows upstream
[viaIGA1SetFBStartingAddress](https://sources.debian.org/src/xserver-xorg-video-openchrome/1%3A0.6.0-4/src/via_display.c).
Reserved register bits and silicon-specific address limits remain enforced.

There is one hardware-capability exception: legacy VMware SVGA2 has no
writable display-start register. Its FIFO rectangle commands address the
visible console. The supported
[QEMU SVGA implementation](https://raw.githubusercontent.com/qemu/qemu/v9.2.0/hw/display/vmware_vga.c)
validates rectangles against that console, returns zero for FB_OFFSET and
does not advertise offscreen/screen-object capabilities. VMware's upstream
[SVGA register contract](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-vmware/blob/8f0cf7c03597532feb1a8ccf3bb1cafcd6170f89/src/svga_reg.h)
makes newer screen-object backing device-owned and capability-dependent.
The existing linear-row contract cannot truthfully expose those objects.
VMware retains its accelerated visible primary and explicitly refuses
offscreen/hardware flip; no CPU copy is reported as a hardware flip.

Every resident heap excludes other active or quarantined claims. Uploads
map WC only after cache-alias proof, or a temporary compatible UC mapping
for bounded Lock/software-raster damage. Readback uses matching cache
attributes and the current driver's owned interval, including fresh GGTT
rows beyond the firmware's VRAM field. Failed operations are returned
without CPU replay. A 3D handoff waits for the owner's home latch before
releasing rows, invalidates the desktop cache epoch, and excludes lazy heap
reacquisition until preparation ends.

The ownership audit also found successful native qualification retaining
the entire free heap in SiS, 3dfx, Mach64, Radeon and Matrox. Their idle
qualification now returns claims/mappings while retaining its tested plan.
First hardware-context reservation reacquires those exact addresses under
the existing preparation pin; last-context destruction returns them only
after resources and queued work are gone. Capability queries remain
claim-free. Existing Mach64/Rage128 Mesa and Radeon KMS paths already have
reserve/unreserve lifetimes. Nouveau's active DDX scanout remains a pinned
BO and supplies resident rows from that same owned object. Intel's probe
prepares before module load and unloads after the probe. No new memory
limit or board-specific image follows from this audit.

Upstream [Mach64 last-client cleanup](https://chromium.googlesource.com/chromiumos/third_party/drm/+/ee746a83cecd99d4c380fbc5d391399a6d9fde9e/shared-core/mach64_dma.c)
and the pinned Matrox `mga_dri.c:1229` cleanup order stop DMA before
returning mappings and backing. Keeping Ciuki's qualification metadata
while returning an idle heap is our lifecycle decision, following the
existing UniChrome model; upstream does not define that cache. Independent
Mach64/Rage128 Mesa and Radeon KMS reservation now prepares the presenter
before planning/claiming. Nouveau's late 3D bind stops/lends 2D before its
heap planner runs.

A RAM FRAME preserves resident handles and other allocations. Its shared
primary moves to row zero through one engine copy and a checked home latch;
subsequent frames upload only the application's requested damage. USER's
primary staging coherence follows application presentation notifications.
Successful SHOW rotates complete surface records so CREATE-primary follows
the displayed member of a flip chain. A prior row-zero owner is relocated
to a free claimed band before a RAM FRAME or blit-only SHOW overwrites it;
insufficient storage refuses before pixel loss. Hardware flips need no extra
page. Software-gamma RAM frames retain raw offscreen pixels, use one bounded
input snapshot for raw upload and converted scanout, and never apply gamma
twice on a subsequent SHOW.
Readback failure retains window/DC storage and refuses GL takeover; a
possibly partial GDI engine/upload failure latches an error until detach.
Transient stale-front/busy refusals do not poison a binding or replay its
RAM staging. An optional `ciuki_present2d.primary` proves the current front
under the lease lock before pixel work; USER freezes that proof through
each damage composition and SHOW. A concurrent DirectDraw flip therefore
refuses stale USER work instead of restoring an older game frame. The
record is 56 bytes, with `primary` at offset 52; every field has a literal
ABI oracle entry. This extends the already integrated resident surface
record and requires the kernel and SDK consumers to be rebuilt together.
Software gamma uses the checked, waited SHOW boundary to home scanout;
home failure returns before conversion or visible writes.

Upstream [Savage XAA](https://raw.githubusercontent.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-savage/master/src/savage_xaa.c)
and [mode driver](https://raw.githubusercontent.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-savage/master/src/savage_driver.c)
support indexed depth in their bitmap descriptors and mode setup; our DDX
already accepts 8 bpp. The owner-side 16/32-only activation check is the
former restriction. Activation and native indexed pixel tests use
palette indices rather than treating an index as RGB. This does not enable
8-bpp 3D contexts, whose separate 16/32-bit restriction remains correct.

The [PeekMessage contract](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-peekmessagea)
and [Wine message implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/message.c)
were rechecked for the already committed polling behavior. The official
GoldSrc command-line wiki was inaccessible again; Valve's published
[client interface](https://github.com/ValveSoftware/halflife/blob/master/cl_dll/cl_dll.h)
does not supply the retail engine or demonstrate its runtime renderer.
Qualification still requires actual process-tagged hw.dll/WGL/GPU-present
and normal-exit evidence; a host model cannot substitute for that evidence.

Directive: `docs/directives/fx-hlaccel.md`. Host implementation and evidence;
physical acceptance remains with the lead.

The all-family rerun exposed a setup-timeout case in Trio3D's new seeded
engine fill. The shared XAA image path transferred data after the void
Setup/Subsequent callback had latched a supervised timeout, with no pending
hardware image command. The server now checks that fault between callbacks
and before image/mono transfers, including scanline staging. This applies
the same bounded-failure rule already used by its scanline image path.
The engine-hang fixture asserts zero orphan data dwords; post-seed failure
still returns an error without software replay. Upstream callbacks remain
unchanged; the extra checks belong to Ciuki's supervised server layer.

## Research and implementation decisions

- Microsoft's [PeekMessage contract](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-peekmessagea)
  makes `PM_NOYIELD` control publication to `WaitForInputIdle` waiters. It
  does not specify a timed sleep. Retain the existing input-idle latch and
  remove the unconditional scheduler yield from public empty peeks, as the
  directive requires. `GetMessage` and message waits retain their blocking
  behavior. [Wine's win32u implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/message.c)
  does yield on an empty public peek; this is a deliberate difference requested
  by this directive, not evidence that Wine never yields.
- The read-only Windows 98 Resource Kit, `wrkc25_5.htm` (Multitasking),
  describes preemptively scheduled Win32 threads with separate message queues;
  Win16's cooperative queue model does not justify sleeping Win32 polls.
  `wrkc12_1.htm` describes DirectDraw's blits and buffer flipping.
- The supplied private netlog shows **no hw.dll load or WGL context for
  pid 189 or 195**. Loading opengl32 for `gl_board_query` is a capability
  query, not evidence of rendering. The launcher draws with GDI/DirectDraw.
  The existing retail-binary analysis in `fx-hlplay-gl.md` identifies
  `Eng_Load` (0x42aa30): the CD check precedes the engine DLL load. Therefore
  changing WGL admission cannot make this observed launcher use GL.
  Valve's [GoldSrc command-line reference](https://developer.valvesoftware.com/wiki/Command_line_options#GoldSrc)
  was requested but the web reader could not retrieve it; the retail binary
  and its bundled readme are the build-specific primary sources. The
  [Valve retail manual, Video Options](https://www.dosdays.co.uk/media/games/halflife/Half-Life_Manual.pdf)
  also distinguishes OpenGL, Direct3D and software renderers; none turns the
  retail launcher's GDI calls into OpenGL calls. Microsoft's
  [DirectDraw primary surface description](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nn-ddraw-idirectdraw7)
  distinguishes the GDI primary from a 3D context.
- `display_present.c:frame` selects page flipping for CPU frames while no
  render3d owner is active, and explicitly excludes those frames from its
  pinned-span `direct` branch. Thus `flip-damage` is the GDI CPU upload into
  a hidden page. The word `direct` alone is not proof of GPU rendering.
  Quake III's actual GPU evidence is `mesa phase=open result=opened`,
  `path=render3d ... reason=mesa` and
  `[3d] present method=blit reason=drm-swap`; those are present for pids
  185/187/193 and absent for both Half-Life launches in the supplied run.
- [IsDialogMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-isdialogmessagea)
  translates dialog keyboard input. [Wine's dialog implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/dialog.c)
  sends the default button's command for Enter. A test must target the
  active confirmation and must verify actual process exit; merely sending
  Enter or observing a window disappear does not prove a successful quit.
- The private log shows `GetVolumeInformation(D:)` returning error 21
  before the first post-quit dialog (0xc916). The next dialog (0xc919)
  loads string block 15, containing the retail quit prompts (235/236).
  Both are application-created `CreateDialogIndirectParamA` dialogs; they
  are not a second system exit dialog. Their logged text is empty because
  the application paints its own message instead of using STATIC controls.
  Do not invent text or claim a runtime quit fix from these empty records.
- The retail quit handler (0x45f000 through 0x45f11f), inspected read-only,
  selects string 236 when no engine is running (a quit confirmation), then
  proceeds to engine cleanup and MFC's close only for dialog result 1.
  The log records result 1 for the older CD prompt (0xc916) and result 2
  for the newer quit confirmation (0xc919). The self-test's first-new-window
  search reactivated the older prompt. Confirmation now addresses only a
  focused, shown, new window, once per window, without reactivating an older
  dialog. This fixes a demonstrated driver defect; no application-specific
  runtime behavior is added to USER.
- Cleanup after a quit timeout must use the desktop's existing termination
  authority, with the self-test authentication gate, and must finish before
  the next check. Forced cleanup remains a failed quit. If cleanup itself
  fails, still attempt termination of all known family members and stop the
  run instead of disturbing subsequent checks. A full tracking table also
  fails closed rather than silently omitting descendants.
- `GetMessage`'s process-start notification is cached after its first
  successful publication under USER's lock. The kernel's
  `w32_start_finished` already performs its work once per process; message
  retrieval still pumps, filters, retrieves and blocks as before.

Exact host commands, results, measurements and physical confirmation records
are recorded in `build/codex/hlaccel-report.md`.

## Round 2 research and implementation contract

Microsoft's [DD_BLTDATA](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-dd_bltdata)
describes surface-to-surface blits and fills, and
[DD_FLIPDATA](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-dd_flipdata)
names the current and target surfaces. A
[Flip](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-flip)
exchanges their display-memory association, synchronized to vertical blank.
[VIDMEMINFO/VIDEOMEMORYINFO](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-videomemoryinfo)
identifies the primary's offset and pitch in video memory and documents the
Windows 98/Me heap-list differences from the Windows 2000 structure.
[GetGDISurface](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-getgdisurface)
identifies the same primary memory for GDI. These are the surviving Microsoft
DDI references; the old Windows 98 DDK itself was not available for inspection.
The local Resource Kit `wrkc12_1.htm`, DirectX overview and DirectDraw HAL
with VPE, corroborates offscreen video memory, accelerated blits and flipping.

The current authored DirectDraw allocates its ordinary surfaces in RAM
(`surface.c:allocate_pixels`); USER likewise keeps its GDI primary in RAM
(`display.c:primary_enter`). `FRAME` uploads those pixels, rather than naming
a resident video-memory surface. Its engine-page writer also bypasses the
existing qualified write-combined offscreen upload used by DISPLAY_ACCEL.
Using that qualified alias for these uploads removes costly host-data engine
writes but must not be reported as resident GDI/DirectDraw acceleration.

Disc preparation uses the existing `/dev/media` image mount interface; its
publication is already machine-wide (`isomount.c:optical_image_visible`).
It must check mounted data volumes, including file-backed images, rather
than only physical ATAPI slots. The optional image path is machine-local
test configuration, never a distributed payload. Missing media is a
not-run result; mount/transport errors remain failures. Runtime CD-read
failures in the evaluated log must also prevent a launcher-only pass.

## Disc configuration and acceptance

`scripts/test/t23_games.py --host <machine> --games hl,hlnew --hl-disc
"<absolute ISO path on machine>"` writes only that path to
`/Documents/SelfTest/hl-disc.txt` on the machine. It never transfers the ISO.
The setting persists for subsequent runs and can also be created locally as
one UTF-8 path line. `games.hl` and `games.hl.newgame` attach it through
`MEDIA_IMAGE_MOUNT`, reuse an existing matching attachment, and verify the
mounted filesystem generation and directory access. With no setting they
use an already mounted data CD (physical or image); an unavailable source
also permits an inserted data CD. No test ejects or replaces another disc.
The game still performs its own retail-disc validation; this prerequisite
does not bypass it or identify a disc from its filename.

No media gives `CHECK SKIP ... reason=hl_disc_absent outcome=NOT_RUN` in
the existing report protocol, and `t23_games.py` displays `NOT_RUN` (exit 3
when every selected check is skipped). A permission, filesystem, generation,
or mount error fails preparation before launching the game. A failed setting
transfer stops the script before starting a check or reading a stale report.
Report evaluation fails with `hl_disc_not_ready` on `GetVolumeInformation`
error 21 for this game's prepared `disc_drive`, even if a launcher appeared
to settle. A probe of another empty optical drive or another process's
failure is not that evidence. The New Game check additionally
requires these actual records for the game's PID:

```text
[win32] module pid=<pid> name=hw.dll ...
[gl] mesa phase=open result=opened error=0 ...
[gl] path=render3d phase=select ...
[3d] present method=blit reason=drm-swap pid=<pid> ... error=0
```

Only the process-tagged `hw.dll` and GPU-present predicates bind `%PID%`;
USER's GL diagnostic lines carry the enclosing `[user <pid>]` tag. The
checks run sequentially. The lead must confirm that tag in physical logs.
New Game must still render the required played seconds and quit normally.
An initial window timeout now invokes the same family cleanup as a failed
quit; an unidentified launch stops the run instead of using an old family.

The page writer now uses the driver's already qualified offscreen WC alias,
with the same idle proof, extent/pitch validation and write drain as the
existing DISPLAY_ACCEL uploader. A missing or inconsistent alias falls
back before writes; a failed idle proof never replays on the engine.
It retains hardware display-start flipping, damage accumulation and
conversion fallback on every family. Host pixel and failure tests cover
both the alias and the existing engine/VBE paths. This is still a CPU
upload from a RAM frame; it does not satisfy Round 2's resident-primary
requirement. That part of the directive remains unimplemented.

## Round 2 continuation: lease-resident 2D surfaces

The continuation adds a copied `ciuki_present2d` record behind
`W32_DISPLAY_SURFACE`. This follows the separation in Microsoft's
[DD_SURFACECALLBACKS](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-dd_surfacecallbacks),
[DD_BLTDATA](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-dd_bltdata)
and [DD_FLIPDATA](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-dd_flipdata):
surface identity, native fill/copy, bounded CPU lock transfers and scanout.
Those surviving DDI pages use Windows 2000 names; they do not establish
binary identity with the Windows 98 DDK. Microsoft's
[VIDEOMEMORYINFO](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-videomemoryinfo)
explicitly documents the Windows 98 `VIDMEMINFO` differences. The read-only
Resource Kit `wrkc12_1.htm` lines 18 and 249–251 independently describes
offscreen display memory, hardware blits, flipping and the DirectDraw HAL.
The original Windows 98 DDK was not available locally.

The common presenter authenticates every operation against the holder,
token and framebuffer generation. Handles do not expose VRAM addresses.
The driver supplies qualified offscreen bounds; a cache epoch change,
composition, revoke or a 3D takeover invalidates access. GDI and DirectDraw
share the primary. Native callbacks perform fills and resident copies.
DirectDraw flips rotate the VRAM handles and their RAM staging allocations;
a failed flip does not change those associations.

GDI keeps a lazy staging image. Solid fills and native screen copies invoke
the engine; pixel reads and software raster operations materialize that
image only when needed. Software drawing uploads clipped damage. USER
binds its eligible fullscreen window to the resident surface and reports
`path=resident`, without its former front/back RAM copy and FRAME upload.
DirectDraw locks use bounded read/write transfers. An explicit system-memory
source is uploaded by rectangle. No user mapping of framebuffer or
driver-reserved memory is introduced.

Capability limits remain material: the existing family tables expose
qualified offscreen 2D rows and a hardware display-start callback only on
Savage. Other engines can use the visible VRAM primary and their fill/copy
callbacks. The presenter family gate covers every registered provider's
production model; it does not turn an absent callback into hardware-flip
evidence. All-family resident back buffers and hardware flips remain
required for full directive acceptance. Physical Half-Life engine, refresh
and quit evidence remains with the lead.

Integration with `wt/fslife`: read commits `e9a608352` and `ff462be00`.
Its common-present changes append lifecycle timestamps; retain those when
integrating the branches. No lifecycle transaction, mode-set or restoration
rewrite is included here.

The USER merge also retains fslife's `w->pixel_format` exclusion,
`gdi_gl_front()` and its CDS damage rule. In `u32_display_gdi_present`, its
GL-front guard must run **before** the new `resident_begin()` call. Retain
its `gdi_compose` treatment of ICD-owned windows and its `u32_display_gdi_due` guard.
The neutral-frame changes in `core/display.c` remain wholly on `wt/fslife`;
this worktree does not rewrite that file or merge the branch.

New allocations are cleared before their handles are published. Engine
operations hold lease admission through the framebuffer call, including a
same-mode return; the threaded host test proves revoke waits and no writer
resumes after its return. Source uploads may use the already qualified WC
alias, with an engine fallback only on a clean refusal before writes.
Resident scanout uses the existing private-plane cursor/capture tracking.
Indexed palette changes drain with SHOW; a non-hardware gamma ramp on an
offscreen primary is explicitly logged `resident-gamma` and retains software
correction. A visible-only primary refuses an unsupported nonidentity
software ramp rather than repeatedly correcting its own pixels.

The 8-bpp common-model result is not Savage 8-bpp qualification:
`s3savage/owner.c:mode_supported` still admits only 16/32 bpp. Scaled and
converted layouts retain FRAME. Multiple overlapping GDI windows still
use USER's damage composer and a source upload; their retained window
images have not all been migrated to VRAM. These limits prevent claiming
that the directive's central all-family item is complete.

## upd13d Round 4 integration research and resolution

The integration follows Microsoft's [Flip contract](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-flip):
surface associations rotate and the hardware completion rules remain in force.
[GetGDISurface](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-getgdisurface)
identifies the memory GDI currently treats as primary; [GetDC](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-getdc)
holds the surface lock until ReleaseDC. These contracts support retaining the
resident handles, synchronization and lease checks from hlaccel together with
gpumerge's serialized DRM/2D handback, CPU-readiness and retained-owner guards.
No surface may become writable merely because the integration added a VRAM
allocation or a scanout callback.

Repository inspection also confirms the integration note above: USER's
GL-front exclusion must precede resident_begin. Family shutdown must close
the DRM owner and prove 3D handback before releasing resident rows and the
2D owner. The i740 fill/copy entries retain their 3D yield while admitting
the resident rectangles through the DDX port. The shared X server header
retains both event dispatch and resident viewport services; ViRGE retains
both restore2d and the Trio3D seeded-fill fallback. This round qualifies
integration with host tests only; it adds no hardware qualification claim.

The merged NV03 resident test exposed a suppressed viewport change: the
generated RivaAdjustFrame retains gpumerge's ciuki_riva_keep early return,
so xddx_adjust_frame could report success without writing the start address.
The authenticated upstream RivaAdjustFrame/SetStartAddress sources in
third_party/xf86-video-nv-2.1.17/upstream/src/ and Linux's
[SetStartAddress3](https://kernel.googlesource.com/pub/scm/linux/kernel/git/rt/linux-rt-devel/+/1da177e4c3f41524e886b7f1b8a0c1fc7321cac2/drivers/video/riva/riva_hw.c)
agree on the byte-offset-to-CRTC-register conversion. Keep the generated
boot-mode guard intact and temporarily admit its explicit resident viewport
call in the port. Record a successful or faulted viewport attempt as a
display change so LeaveVT restores the original saved scanout. No upstream
or generated source needs hand editing.

Host integration verification passes: the resident gate covers 21 providers;
the 16 window-capable DRM families are covered by the window runner and
RIVA128, ViRGE, Trident, Savage and shared Linux DRM adapter fixtures; all
22 fullscreen lifecycle models pass through common kernel, USER/DirectDraw/
WGL and desktop paths. ABI validation passes 5,428 target/native checks, and
the API reference is regenerated and checked. The Mach64 window fixture's
unreachable preparation hooks and TDFX fixture's backend descriptor were
updated for the merged interfaces. No golden was re-pinned. LeakSanitizer
and i386/H1 execution remain outside-sandbox reruns; exact commands and
results are in the Round 4 section of build/codex/upd13d-report.md. These
host results do not qualify an image or physical hardware.
