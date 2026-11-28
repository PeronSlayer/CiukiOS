# fx-nvvieux: NV04-NV2x port continuation

Latest continuation: [Round 10 completion](#round-10-completion-verification-mxm-and-lvds-acpi-services-2026-11-27).
Round 10 and the lane are complete on host evidence: the original v3.3
NV04-NV2x driver builds whole (91 units) in NVIDIA.CKM with every
NV04-NV2x-reachable upstream path, the retained PM, monitoring, MXM and
LVDS ACPI services included. This lane's suites pass with LeakSanitizer
and without H1/i386 exclusions; one failure of another lane's test remains
until the merge with `main` (Radeon i686 USERPTR, fixed there by
fx-integfix9), recorded below. No guest, hardware or Windows runtime
qualification is claimed. Earlier status paragraphs below
describe their respective rounds and are superseded by this section.

## Round 10 completion: verification, MXM and LVDS ACPI services (2026-11-27)

Date checked before this record: 2026-11-27T22:46+01:00; continued after
the host's out-of-memory stop of all lanes, 2026-11-28T09:41+01:00.

**State found.** The retained-PM/monitoring continuation was committed
before its final verification finished: its first full runs stopped at the
`--pm` IRQ-refusal assertion and at three K2 groups (`strcmp` undeclared in
`mesa_platform.c`, the missing `suspend` initializer in
`s3savage/register.c`, the display-driver model group). The committed tree
already contained those fixes, but the complete reruns were never recorded,
and every earlier run had LeakSanitizer disabled. This continuation reruns
the whole set outside the sandbox with leak detection and H1/i386 enabled.

**LeakSanitizer finding (test).** `mesa_nouveau_kernel_test --agp-hang` and
`--agp-bus` returned after quarantining the port without the application's
own teardown, leaking the client `cm_context`. The product retained exactly
what quarantine must retain. The fault path now destroys the GL context and
closes the DRM file against the quarantined port, as an application exits
after device loss, and re-asserts that the port still refuses work, keeps
DMA off and retains its kernel, page and AGP backing, on all ten models.

**First H1/i386 execution.** The sandboxed runs always skipped H1/i386.
Running them found three test-side gaps, now closed: the 32-bit nouveau
reference wire counted opengl32's 3D add-in board query
(`voodoo_board.c`, `CIUKI_DRM_VOODOO_TOKEN`, refused by nv2d) as a nouveau
inline request; the GL H1 harness of the registry-less families lacked the
`display_driver_enter/leave` entry that `render3d_native.c` uses since K2;
the two nv2d platform fixtures lacked the new cache-only services. The GL
harness gap, `gallium_libdrm_test.c:113` (a render node answers
`drmSetClientCap(UNIVERSAL_PLANES)` with EACCES at `drm_ioctl_permit`) and
`radeon_kms_cp_test.c:2846` (no forced AGP fallback, driver rule 1) are
already fixed on `main` by fx-integfix7 (85893fd64), which this branch's
base predates. Its four test-side changes (`tests/host/win32/gl/native_binding.c`,
`test_gl.py`, `gallium_libdrm_test.c`, `radeon_kms_cp_test.c`) are applied
here byte-identical to `main`, so the merge carries one copy; an earlier
duplicate in `kernel_engine.c` was withdrawn because it would define the
binding twice after the merge. `radeon_kms_cp_test.c:3095-3105` (i686
USERPTR above 4 GiB) is fixed on `main` by fx-integfix9 (8786df95a), a
Radeon production header change of another lane, not imported here.

**MXM.** The Linux v3.3 `drivers/gpu/drm/nouveau/Makefile` builds
`nouveau_mxm.o` unconditionally; `nouveau_bios_init` calls `nouveau_mxm_init`
after I2C and before DCB parsing, `nouveau_bios_takedown` its fini
(`nouveau_bios.c:6457,6501`). `mxm_table` needs a BIT VBIOS `'x'` entry
(`bit_table`, `nouveau_bios.c:5298` refuses a BMP VBIOS); without one the
unit logs "no VBIOS data, nothing to do" and leaves the DCB unchanged
(`nouveau_mxm.c:647-686`). Its ROM shadow uses the original I2C; `_DSM`/WMI
shadows exist only with `CONFIG_ACPI`/`CONFIG_ACPI_WMI`, which stay off for
this unit as in a Linux build without them. The original file is now pinned
byte-identical (SHA-256
`a269d3ffe9d463439fd7c70b012b03fd028ba0cd6daa47f42043b02d868ab3dd`, from the pinned archive) and
built whole; the two `excluded.c` stubs are removed. The port test requires
the original message exactly once per load on all ten chip models.

**LVDS ACPI services.** Every remaining `CONFIG_ACPI*` site of the built
units was audited. Only two are reachable on NV04-NV2x boards, both in the
original LVDS detection (`nouveau_connector.c:300-371`): a DCB 2.2+ LVDS
entry with configuration bit 1 (`nouveau_bios.c:5766-5768`, GeForce4 Go-era
tables) asks `nouveau_acpi_edid` for the panel EDID after DDC fails, and
`CONFIG_ACPI_BUTTON` turns a connected panel into "unknown" behind a closed
lid (`acpi_lid_open`). The others serve hybrid graphics only: `_DSM`
mux/Optimus registration and vga_switcheroo (`nouveau_drv.c:475`,
`nouveau_state.c:513-561`) and the `_ROM` VBIOS fetch, which
`nouveau_acpi_rom_supported` allows only after a detected `_DSM`
(`nouveau_acpi.c:373-391`, `nouveau_bios.c:185`). They keep Linux's
`!CONFIG_ACPI` inlines, the upstream result on a machine without `_DSM`.

Linux v3.3 semantics, read from the pinned archive: `nouveau_acpi_edid`
accepts LVDS/eDP only and keeps `EDID_LENGTH` bytes through `kmemdup`,
returning 0 even when that allocation fails (`nouveau_acpi.c`);
`acpi_video_get_edid` returns the `_DDC` buffer of the video device's
LCD-flagged output, 256 then 128 bytes (`drivers/acpi/video.c:493-529,
1274-1336`); `acpi_lid_open` returns `!!_LID`, or -ENODEV without a lid
device (`drivers/acpi/button.c:228-242`). The UEFI-hosted ACPI 6.5 pages
refused automated fetches (HTTP 403); the existing CiukiOS ACPI inventory
already encodes the Appendix B `_DDC`/`_ADR` rules (`src/kernel/acpi/inventory.c`).
Resource Kit `wrkc30_4.htm:224,365` treats the lid as an OS power-management
input: the kernel's ACPI provider owns `_LID` and `_DDC` evaluation.

Decision and implementation, without a second AML evaluator:
`nouveau_connector.c` alone builds with `CONFIG_ACPI`/`CONFIG_ACPI_BUTTON`
(`mesa/acpi_video.h`, force-included before `bios_access.h` so
`nouveau_drv.h` declares the extern service; only declarations depend on
`CONFIG_ACPI`, no record layout). `mesa/acpi.c` implements both services
over two cache-only owner facts: `nv_mesa_io.acpi_panel_edid`, the kernel's
copy of the LCD output's `_DDC` buffer (`display_monitor_acpi_panel_edid`),
and the `lid` field of the existing environment snapshot
(`power_source_lid`, the published ACPI record's `lid_open`). Both kernel
accessors are versioned K2 exports (NVIDIA.CKM now has 102 imports).

The ACPI inventory (`src/kernel/acpi/inventory.c`) selects that copy as
Linux does (continuation of 2026-11-28): the monitor description still
comes from the first active `_DDC` output, while the LCD copy comes from
the first LCD-flagged output (`_ADR` 0110h or display type 4) with `_DDC`,
whether `_DCS` reports it active or not, because `acpi_video_get_edid`
checks only `cap._DDC` and `flags.lcd` (`drivers/acpi/video.c:1288-1336`,
flags from `_ADR` at `:1004-1034`). An active panel fills both from one
evaluation; an inactive panel, or a panel after an active CRT, is evaluated
once with `_DDC(1)` for its base block only (nouveau keeps `EDID_LENGTH`
bytes) and never changes the description or raises a display change. The
first LCD output wins; later ones do not overwrite it. The existing
four-output evaluation cap and the firmware budget apply; no output is
switched and `_DOS`/`_DSS` are untouched. Limits: Linux reads the video bus
under the GPU's own ACPI handle (`DEVICE_ACPI_HANDLE`), the inventory the
first LCD output in namespace order, which is the same output on the
single-GPU NV04-NV2x machines; the lid fact follows the ACPI provider's
cache, refreshed on every lid notification and by the 10-second source
poll (`src/kernel/acpi/events.c`), rather than a fresh `_LID` evaluation
per detection.

Host coverage: the port suite checks that the original connector object
imports both services from `acpi.c` and that MXM comes from the original
unit; the KMS test covers LCD/eDP-only copies, the bound-device check,
absent/short refusal, upstream's allocation-failure result and
open/closed/unknown lid; `display_test.c` covers the panel copy behind a
winning boot EDID, its independence from the monitor description, refusal
of invalid copies and whole-block truncation; the ACPI suite
(`tests/host/acpi/run.py`, real ACPICA AML) covers an active panel (one
evaluation), an inactive panel, an active CRT before an inactive panel and
two panels (the first wins); `session_power_test.c` covers the lid
accessor. The ten chip
models have analog DCB outputs, so no modeled LVDS panel claims a
complete physical panel path.

Exact commands, exit codes and remaining items are in the report section
"Round 10 completion" of `build/codex/nvvieux-report.md`.

## Round 10 continuation: render console ownership research (2026-11-27)

Rechecked the upstream [KMS helper documentation](https://docs.kernel.org/gpu/drm-kms-helpers.html),
[PCI PM contract](https://www.kernel.org/doc/html/latest/power/pci.html),
[Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/),
[libdrm archive](https://dri.freedesktop.org/libdrm/) and
[NV4 DMA pusher documentation](https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html).
Raw online v3.3 nouveau source requests returned cache misses; the pinned
original files remain the source of the version-specific ordering. In
nouveau_state.c:574-579,732-752, original BIOS initialization precedes
display creation. nouveau_drv.c:169-380 suspends the display before unpinning
and evicting VRAM; resume restores PCI/AGP before POST and mode restoration.
The Resource Kit wrkc25_3.htm:190,330 assigns DOS video-memory management to
the display/session owner, independently of an ordinary render surface.

Decision before implementation: ordinary render preparation adopts the
existing native KMS provider through a shared console transaction, outside
the presenter and before the render service is used. The old framebuffer
and 2D tail are revoked and drained before the whole-BAR BIOS borrow; the
existing deferred heap callback establishes normal claims only after POST.
The console publishes a fresh framebuffer generation. Old tokens are never
retagged: stale operations must obtain fresh authority. Console adoption
is distinct from a fullscreen present lease and ends through the provider's
checked restore before mode, DOS, power or module hand-back transactions.
Unsupported native layouts keep software rendering; they cannot fall through
to ordinary initialization under live framebuffer claims. No memory budget
or board/tester admission rule changes.

Packed DOS follow-up: compared core/display.c's existing bios_modes routing
with the [DRM ownership contract](https://docs.kernel.org/gpu/drm-uapi.html)
and the original KMS mode helpers. The VESA-hosted VBE 3 PDF request was
unavailable online; no newly retrieved VBE specification is claimed. Use
the existing provider opt-in for firmware-listed packed tuples, while the
original KMS probes select the actual timing. Native DOS leases retain
private BO mappings (no fbdev publication), checked write/LFB callbacks
and original restore. Indexed/legacy modes keep the existing firmware
path, including native-to-legacy hand-back. No BIOS register entry or
firmware pointer is fabricated for native KMS.

Restore proof audit: nouveau_state.c initializes BIOS before
nv04_display.c:171-179 saves the inherited CRTC/encoder graph. Therefore
that graph cannot prove the pre-POST desktop on an initially unposted or
force-POSTed board. Record the original NV04-NV2x posted predicate
(nouveau_bios.c:6418-6440) before BIOS init. A clean native teardown of such
a boot requests mediated firmware restoration instead of treating the
post-POST saved graph as the old framebuffer's proof. The device and BOs
are still fully drained before that request; uncertain teardown remains a
quarantine and cannot authorize firmware takeover.

Date: 2026-11-27. Directive: [fx-nvvieux](../directives/fx-nvvieux.md).
Status: **partial port; K2, AGP, shared ROM/aperture and private IRQ services
implemented; original v3.3 KMS/output units and private native scanout
transactions, advertised native provider, borrowed GL and console return
built and host-tested; ordinary-render pre-claim console adoption, native
packed DOS and cold console sleep/recreate implemented in the continuation;
retained-device PCI PM and sensor/backlight/ACPI publication remain**.

### Ordinary-render console implementation

The kernel-private exported display_render3d_adopt transaction selects the
bound provider, reserves/drains the desktop grant, stops the old presenter
and revokes its framebuffer before native begin. QUERY may already have
attached an empty service without lending the 2D engine. Native begin
explicitly drains/detaches that service under the global DRM reservation;
software preflight refusals leave its admission intact. The original
deferred POST/heap/BO transaction then publishes fresh physical ownership
and a fresh framebuffer generation. A changed native pitch is part of this
new layout, never an edit to an issued lease. Desktop drawable creation
prepares before issuing a new token; a generation change returns ENODEV
so the desktop refreshes its grant. Existing tokens are never retagged.
OPEN always uses the native drawable borrow, including services queried
before preparation. Unsupported adoption cannot reach the former loader
under live framebuffer claims. The diagnostic also borrows the retained
native device; it does not initialize another one. Adoption starts the
existing display worker and uses the verified-native first-frame wait:
a fresh upload completes it, while its timeout records missing
desktop repaint without an unrelated BIOS mode set.

The console owner is separate from a fullscreen present provider. It is
retained in module-reference scans and is retired before ordinary mode,
DOS, monitor-power, sleep, self-test and module hand-back transactions.
Its retirement stops/closes GL before reacquiring the published front and
running original restore/destroy. An initially unposted/force-POSTed boot
requests mediated firmware restoration after clean teardown. Failed create
can restore firmware with a new generation; uncertain teardown keeps the
provider/backing retained. No original vendor file or patch changed.

Packed 16/32-bit DOS leases use existing provider opt-in, original probed
KMS timings, bounded write/LFB callbacks and original mode/restore state.
The VM's native route remains a private shadow/scanout path; no native VBE
firmware register entry is invented. Cold console sleep drains every client
and BO before platform power management; resume recreates native ownership
with exclusive POST and fresh framebuffer grants, or keeps a clean software
console. This is not retained-device nouveau PCI suspend/resume evidence.
The five original external sensor drivers, real PCI PM services and bound
ACPI/hwmon/backlight publication remain code work in this lane.

### Continuation verification

Sequential niceness-19 host checks with the authorized sandbox
ASAN_OPTIONS=detect_leaks=0 pass the full original-driver/Mesa PCI/AGP/native
battery on the ten discrete models, including initial POST evidence; the
seven nv2d tests with nine actual display/fbdev/provider scenarios; eight
display-mode tests; drawable authority/preparation; direct shared Linux DRM;
three changed kernel-unit target compilations; 5,092 ABI layout checks; API
reference generation/check and all 16 ledger tests. Console scenarios cover
changed pitch/fresh generation, QUERY-only service retirement, borrowed GL,
native DOS mode changes and post-POST native-to-VGA return, cold sleep/wake,
mediated POST restoration, allocation refusal, native first-frame timeout,
no-op monitor wake and refused-suspend preservation.

The full K2 invocation completed 72 groups: 71 passed, one ASan syscall
fixture link failed on its missing display_driver_bound model. Added the
fixture lookup matching its existing adapter; the entire failed group then
passed all 18 tests. No fresh zero-failure full-K2 invocation is claimed.
Fresh NVIDIA.CKM is 764,512 bytes, 131 RO/four RW pages, one provider,
232 IDs and 98 versioned imports. Loader/metadata and nm/library comparisons
pass. All 130 original source pins and three adapted-source hashes match
the original archive. Ledger generation is byte-idempotent and preserves
every evidence/unknown record. Exact commands, limitations and required
outside-sandbox LSan/H1/i386 reruns are in the report's new continuation.
Original retained-device PCI PM and bound hwmon/ACPI/backlight remain
implementation work; no board/tester or owner approval gate is introduced.

## Round 10 research decision (2026-11-27)

Before implementation, checked the [Linux PCI ROM API](https://docs.kernel.org/driver-api/pci/pci.html)
and [PCI driver lifecycle](https://www.kernel.org/doc/html/latest/PCI/pci.html)
online. The original v3.3 [ROM](https://github.com/torvalds/linux/blob/v3.3/drivers/pci/rom.c),
[resource assignment](https://github.com/torvalds/linux/blob/v3.3/drivers/pci/setup-res.c),
[nouveau display](https://github.com/torvalds/linux/blob/v3.3/drivers/gpu/drm/nouveau/nouveau_display.c)
and [IRQ](https://github.com/torvalds/linux/blob/v3.3/drivers/gpu/drm/nouveau/nouveau_irq.c)
requests failed with cache misses. The pinned local nouveau sources remain
the version-specific reference. Read `nouveau_bios.c:159-179`, the private
`bios_platform.c`, `port.c` IRQ/lifetime services, and shared DRI1 routing.
Read Resource Kit `wrkc30_3.htm:230-236`: firmware selects the primary VGA;
the address C0000h alone does not identify its owner.

Decision: put PCI ROM ownership in the shared kernel layer, retaining the
existing strict restoration and quarantine behavior. Assign an unassigned
ROM only inside the parent bridge memory windows and an unused physical
extent; never relocate a live framebuffer/BAR. Prove boot-shadow ownership
against the bound function, boot framebuffer, unique VGA decode and parent
VGA forwarding before mapping it. Preserve PCI W1C status when changing
bridge commands. A failed restoration must retain ownership and prevent
another consumer from treating an uncertain decoder as free.

The VMM audit found that `vmm_init` maps the first MiB (VGA/ROM uncached),
whereas `vmm_ioremap` deliberately refuses all direct-mapped frames. Thus
the primary shadow uses an existing reusable MMIO window with UC aliases,
after checking every legacy direct-map PTE for the expected frame and UC
type. Revoke and return that window on all exits. Do not relax the general
ioremap alias rule or add a conflicting cache type for C0000h.
Rechecked the [Linux x86 PAT documentation](https://docs.kernel.org/arch/x86/pat.html)
online: aliases must use compatible memory types; a WC request may fall back
to UC. The legacy proof checks PCD/PWT and the 4 KiB PAT selector together.

The v3.3 IRQ path must enter its private service context under the same
presenter serialization as ioctl/wait work, through the existing routed
DRI1 platform. Do not call the v3.3 handler concurrently or cast v6.1 mode
objects to v3.3. Full-aperture POST requires a real whole-BAR owner before
scanout/TTM; the current disjoint heap cannot be promoted to that ownership.
The original `nouveau_irq_handler` logs unregistered PMC sources without
acknowledging them (`nouveau_irq.c:86-109`). Before rearming a routed source,
the deferred private entry must reject a PMC bit with no bound v3.3 engine
handler, mask the master and stop DMA. Otherwise an omitted display source
could cycle through the worker indefinitely. This is a contained port fault,
not a substitute display handler. The check belongs in the deferred entry
after presenter serialization, so it cannot reject transient engine setup
inside the original initialization/poll path.
The original BIOS uses `pci_resource_len(BAR1)` (`nouveau_bios.c:2129-2130,
2230-2231,2308-2309`). Its v3.3 resource now carries the measured PCI BAR
extent separately from nv2d's CPU window clamped to installed VRAM. A larger
decoding aperture does not change the VRAM heap or RAM budget.

## Round 10 implementation

### Native drawable lifetime research (2026-11-27)

Rechecked the upstream [KMS helpers](https://docs.kernel.org/gpu/drm-kms-helpers.html),
[PCI lifetime](https://docs.kernel.org/PCI/pci.html),
[PCI PM](https://docs.kernel.org/power/pci.html),
[Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/),
[libdrm](https://dri.freedesktop.org/libdrm/) and
[NV4 DMA submission](https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html).
Raw v3.3 nouveau_gem.c/drm_gem.c and archive web retrieval returned cache
misses; the pinned local v3.3 sources are the implementation reference.
drm_gem.c:207-241,583-606 releases global names when the last handle goes,
independently of the BO's surviving kernel references. At this continuation's
start, device.c created a second device for every GL OPEN and refused every client operation
while its own KMS transaction exists. That policy cannot serve a native
framebuffer lease. The implementation decision is to retain one display
device and its server channel, but create and drain independent drawable
buffers/client files for each borrowed GL lifetime. The managed front BO
is named only in the server file; client admission must observe fresh
submissions/readbacks for each borrow. No earlier successful client may
qualify a later one. Set/flip/restore/destroy must refuse a live borrow.
The Resource Kit wrkc25_3.htm:190,330 separates DOS video-memory ownership
from a normal desktop surface; a native callback fixture does not establish
the production DOS/console transition.

The production display transaction also returns early for an unchanged
geometry before considering a native provider. A delegated lease must
consider provider ownership first: the same pixel tuple can transfer from
firmware to KMS. Preserve the existing no-op for ordinary desktop requests
and for delegated requests without a capable provider. A native return
must run end even when the restored tuple has the same geometry. This
follows the KMS separation of mode state and framebuffer/driver lifetime;
test both different-geometry and same-geometry native transactions.

Native begin/end also need the existing global DRM reservation, not only
the private binding flag: otherwise an IRQ worker can briefly enter the
shared route's servicing state while end is detaching it, despite refusing
the private flag without touching hardware. The PCI lifecycle requires
synchronous interrupt retirement before DMA backing leaves. Export the
existing synchronous, task-reentrant w32_render3d_locked service to family
modules and run native begin/end through it. This reuses the serialization
already used by the shared IRQ route and client transport; no new owner
lock or retained callback is introduced.

### Shared native display/GL verification (2026-11-27)

Sequential host commands used niceness 19, ASAN_OPTIONS=detect_leaks=0 and
CIUKI_SKIP_H1=1/CIUKI_SKIP_I386=1 under the explicit sandbox instruction.
Repository sanitizer defaults were not changed. The following checks pass:

- test_nouveau_port.py --mesa and --ubsan --mesa: original ten-chip BO/TTM/
  scanout lifetimes, two independent drawables, 150 acquisition allocation
  refusals, release refusal and 20 borrowed-release hang/bus boots; complete
  Mesa PCI/AGP and 23 native format/depth cases with repeated real triangle
  admission. The object has 80 units and 19 private exports.
- test_nv2d.py with CIUKI_DISPLAY_ASAN=1: seven tests, including actual
  core/display.c/fbdev.c/provider/owner/dispatcher publication, provisional
  GL, open-client stop and console return at different and identical
  geometry. test_mesa_lock.Nouveau: both concurrency/mutant tests pass,
  including native IRQ, current-generation fallback guard and global
  reservation on begin/end. test_display_modes.py: eight tests pass.
- test_mesa_nouveau_wgl_kernel.py --mesa and --ubsan --mesa: original port
  battery and WGL frames/readback/sharing/single-buffer/software fallback
  pass. Each WGL tier makes 1,504 inline CONTROL calls, zero CONTROL_REF on
  the 64-bit host; no Windows/PE execution is claimed.
- host_kernel_tests.sh --abi: 5,092 target/native checks, 124 distinct
  DEVCTL commands and 127 distinct desktop opcodes. The optional -m32 probe
  is sandbox-denied (-31); target/native fallback passes. API-reference
  generation and --check pass without a generated diff. No public ABI/SDK
  header changed.
- test_hwledger.py: 16 tests pass. Regeneration preserves complete evidence
  and unknown arrays and is byte-idempotent (114 families, 874 ID entries,
  eight evidence entries). All 130 vendor files and three adapted-source
  hashes still match the original pinned Linux archive.

host_kmod_tests.sh --skip-h1 completed 72 groups: 71 passed, one packaging
failure. The new RGB555 check referenced unexported g_boot; it was corrected
to bootinfo_get. A fresh test_kmod_unbind_links.py rerun passes four tests
with one optional canonical NV61 comparison skipped. Its fresh NVIDIA.CKM
is 763,896 bytes, 131 RO/four RW pages, one provider, 232 IDs and 97
versioned imports. All new private seams and the global DRM import are
asserted; nm finds no duplicate external definitions against shared DRM.
The actual C loader passes 24 checks and refuses six metadata mutations.
Native/display suites pass after the accessor correction. The unrelated
rendering groups were not repeated: no new zero-failure full-kmod invocation
is claimed. Full outside-sandbox LSan/H1/i386 and canonical integration
remain the lead's checks. Exact commands/results are in the worktree's
build/codex/nvvieux-report.md continuation. The remaining implementation
items are ordinary-render pre-claim POST and bound-device PM/sensor/
backlight/ACPI publication; packed DOS routing still uses firmware.

### Quiesced native owner and POST ordering research (2026-11-27)

Rechecked the upstream [PCI lifecycle](https://docs.kernel.org/PCI/pci.html),
[legacy KMS helpers](https://docs.kernel.org/gpu/drm-kms-helpers.html),
[Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/),
[libdrm releases](https://dri.freedesktop.org/libdrm/), and envytools
[pusher](https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html)/
[puller](https://envytools.readthedocs.io/en/latest/hw/fifo/puller.html)
documentation online before this continuation. Raw v3.3 nouveau_state.c
and nouveau_bios.c web retrieval returned cache misses. The pinned local
nouveau_state.c:560-620 establishes the version-specific order: display
early init, original BIOS parser/POST, PM, VRAM and instance managers, TTM.
The shared TTM module registration preceding device probe does not itself
claim VRAM. Read Resource Kit wrkc30_3.htm:230-245 from the supplied
read-only tree; firmware primary selection is distinct from OS mapping
ownership.

The native transaction must acquire BAR0 after the previous writer has
stopped and fbdev has revoked its framebuffer, independently of the old
live-framebuffer validity predicate. During original BIOS initialization
there must be no tail or heap claim on BAR1. Acquire those resources only
after BIOS succeeds and its whole-aperture mapping has been returned.
Failure must retain uncertain resources; ordinary cleanup and software
fallback require an actual restoration proof. The existing renderer path
keeps its stricter live-framebuffer ownership checks.

The implemented provider stages this native handoff behind the existing
display transaction: exact idle-proven fbdev generation, stopped 2D
writer, retained BAR0, retired framebuffer/tail before POST, deferred
post-BIOS tail/heap acquisition. Native acquisition also claims the complete
low and upper owner reservations outside the heap (up to the retained
tail), so original TTM sentinel BOs never stand over an unowned physical
gap after the old framebuffer leaves. Those guards leave only after the
original device unloads and all heap BOs have been retired. The existing
fbdev_firmware_ready predicate is now a versioned kernel-module export for
this explicit quiesced grant; its implementation/meaning are unchanged.
Publication drains and detaches both
original BO CPU mappings, revokes the entire temporary heap alias, and
uses the new kernel-only registry_mmio_partition on the quiesced claim.
The atomic split preserves its full physical coverage and owner, creates
fresh generations, and leaves claimed children on every successful return.
Only retained sides are remapped before an exact stopped offer passes the
front's page-rounded subrange to fbdev. Reacquisition accepts an unconsumed
offer or a new exact fbdev generation already quiesced/revoked by its
change; a live or uncertain framebuffer claim cannot authorize a remap.
BOs stay pinned until mapping return and verified display restoration.

The following continuation advertises the provider after adding a borrowed
native GL device, independent drawable buffers/client files, fresh per-client
admission evidence and synchronous presenter/stop lifetime. Native creation
defers drawable allocations until GL OPEN. The actual display.c/fbdev.c
fixture covers publication, provisional GL, closure during stop and console
return with fresh framebuffer generations, at different and identical
geometry. It caught the need to unpin DMA by the allocation's stored pin
generation rather than the display's later generation. Original-driver
fixtures separately cover actual native BO/TTM rendering and allocation/
hang/bus containment. The front target is named only in the server file;
set/flip/map reclaim/restore/destroy refuse a live borrow. The routed IRQ
worker takes the native lifetime reservation and presenter without a GL
consumer; rearm/readback remain inside that section, and transient contention
retries with the source masked after dropping the DRM reservation. Packed
DOS tuples still select firmware unless bios_modes is true; this provider
implements native KMS, not the firmware VBE handler. Normal-render pre-claim
POST and PM publication remain code work; no board/tester gate applies.

The registry probe's included production source now renames the new
partition entry. The same compilation exposed its existing missing rename
for pci_inventory_complete, which is fixed alongside it; the real kernel
services fixture now compiles both registry instances without duplicate
symbols. No original upstream byte or new source patch changed.

PM follow-up audit: the upstream [PCI power-management documentation](https://docs.kernel.org/power/pci.html)
was rechecked online. Pinned nouveau_drv.c:169-265,270-292 disables display,
unpins framebuffer/cursor BOs, evicts VRAM, idles channels, suspends engines
and objects, saves PCI state and enters D3hot; resume returns to D0,
restores PCI config/enables the function and resets AGP before engines.
The private v3.3 header still has placeholder save/restore/enable/disable/
power-state services. They cannot authorize those original entry points.
The native front's external fbdev lease and temporary map state must also
be reconciled with original unpin/eviction and resume; simply exposing the
callbacks would not establish a console or DMA lifetime proof. The five
sensor names remain the original nouveau_temp.c:267-325 requests and need
real hwmon/I2C driver lifetimes, rather than success-only module requests.

### Native scanout transaction continuation

Research before implementation: checked the upstream
[legacy modeset helpers](https://docs.kernel.org/gpu/drm-kms-helpers.html)
and [PCI lifecycle](https://docs.kernel.org/PCI/pci.html) online. The v3.3
raw nouveau_display.c and nouveau_state.c requests returned cache misses;
the pinned local originals remain the version-specific authority. Compared
drm_crtc_helper.c:234-267,457-480,501-769, nouveau_display.c:40-132,369-530,
nv04_crtc.c:776-866 and nv04_display.c:128-277. The v3.3 disable helper
clears crtc->fb without unpinning it; full mode commits can add another
pin. Flip submission changes crtc->fb before hardware completion. Thus the
native adapter must own its framebuffer/BO references, drain queued work
before releasing them, account for all its pins and explicitly restore the
saved display through the original output routines. A failed restore or
uncertain flip retains backing and quarantines; it must never free the
previous scanout based solely on the new software pointer. Resource Kit
wrkc30_3.htm:230-245 was read again: primary selection and actual display
ownership remain separate.

The upstream [unaligned-access guidance](https://docs.kernel.org/core-api/unaligned-memory-access.html)
and [device-I/O guidance](https://docs.kernel.org/driver-api/device-io.html)
were also checked. Packed ROM loads preserve the original byte offsets
without C alignment assumptions; mapped VRAM clearing uses the existing
volatile `memset_io` service. Register readback follows mode programming
and fence completion, including the original NV04 CRE_HEB[6] start-bit
quirk. A hotplug change serviced during a fence wait refuses/retries before
mode mutation rather than treating the changed snapshot as a GPU fault.

### KMS continuation research

Rechecked the upstream [KMS core](https://docs.kernel.org/gpu/drm-kms.html)
and [legacy helper documentation](https://www.kernel.org/doc/html/latest/gpu/drm-kms-helpers.html)
online before changing the personality. Objects, properties and mode helpers
belong to the matching DRM version; the shared platform may transport copied
records but must never reinterpret a v3.3 object as a v6.1 object. The online
v3.3 raw display requests failed (cache miss). The local original archive
`linux-3.3.tar.xz` was checked against UPSTREAM.json's SHA-256
`355df2085626cdf0083c4bc0fe3017419034b6db5cce6f437ae8234a5e90b40c`.
Its `nv04_display.c:86-115,128-185,188-277`, `nouveau_display.c:263-341`
and DRM Makefile establish the original early VGA unlock, BIOS-before-TTM,
save/restore, object creation, vblank source registration and destruction
order. Resource Kit `wrkc30_3.htm:230-244` describes firmware primary VGA
selection and multiple-display ownership; it does not justify treating a
boot framebuffer as an unowned scratch aperture.

Decision: compile the original v3.3 KMS core/helpers with the v3.3 personality
and keep its symbols private to NVIDIA.CKM, replacing exclusions only when
their real implementation is built. Preserve original source bytes and
record every platform adaptation separately. Console and POST handoff must
retain explicit ownership and failure restoration; compilation alone is
not output, console or PM evidence.


KMS continuation (2026-11-27): the recipe now builds 75 units (67 original
Linux units plus eight adapters), with all twelve original NV04-NV2x
output/display units named in Round 10. Original DRM CRTC/property/framebuffer,
mode, EDID, legacy-helper, encoder-slave, DP-I2C and list-sort units replace
the corresponding local exclusions. All 126 pinned files keep their archive
bytes and notices. The original sources remain private to NVIDIA.CKM.

Online retrieval of the [v3.3 CRTC core](https://raw.githubusercontent.com/torvalds/linux/v3.3/drivers/gpu/drm/drm_crtc.c)
succeeded in this continuation. The raw display/IRQ requests still failed;
read the same-version originals from the SHA-verified local archive.
Compared drm_crtc.c:441-445,504-524,3143-3220 and drm_irq.c:488-527,880-1017
with the private adapter. Decisions and narrow source-specific renames:

- `drm_connector_cleanup=ciuki_nv_linux_connector_cleanup` in drm_crtc.c:
  retire modes through original drm_mode_destroy before the original
  cleanup, and delete EDID blobs. v3.3 drm_mode_remove frees mode records
  without deleting their IDR entries; the focused EDID teardown exposed
  stale pointers and a remaining IDR allocation.
- `drm_mode_page_flip_ioctl=ciuki_nv_linux_mode_page_flip_ioctl` in that
  unit: the event path stays original. Handle no-event flips with the same
  object/flag/callback rules, because the original error path dereferences
  its absent event. The regression forces a no-event callback error.
- The original event destructor casts kfree into an incompatible callback
  type. The event adapter recognizes this destructor and calls the actual
  allocator type, retaining typed callbacks for other destructors. UBSan
  exposed this during the first original flip-completion/read fixture.
- Vblank counters advance only from the original acknowledged CRTC handlers;
  reference acquisition uses the original driver's enable/disable hooks.
  The adapter uses Linux's offdelay=0 semantics (continuous software
  counting after first use until cleanup). Mode-transition references
  are balanced, with failed enable, duplicate pre/post and wrap coverage.
  Timestamps use the owner's monotonic clock; no wall-clock claim is made.
- Connector publication is a bounded private v3.3 registry and hotplug
  generation. nv_mesa_kms_output performs original detection/EDID mode
  probing and copies fields into the unchanged shared linuxdrm_kms_output
  and linuxdrm_kms_mode formats, with count-only and bounded-array queries.
  This is not Linux sysfs, a native mode provider, or console ownership. Event reads are nonblocking, copy-checked, quota-accounted;
  file close cancels pending kernel-channel notifications without dropping
  the actual queued scanout update. Original framebuffer release runs
  before GEM/file storage is freed.
- Added kernel-private realloc ownership/length bookkeeping (including
  failure preserving the old allocation), Linux diagnostic/I2C constants,
  and a non-libgcc 64-bit divider. Actual private IDR allocation failure
  returns -ENOMEM: Linux-style -EAGAIN would retry forever with this
  serialized allocator rather than allocate through idr_pre_get. A failed
  insertion followed by a successful retry and empty-IDR cleanup is tested.
  The nv50_crtc.c:173-189 connector lookup
  is adapted into kms.c for nv04_dfp, without importing NV50 engines.
  NV50/NVD0 flip-next calls still explicitly refuse outside this family.

The focused production-object fixture covers original objects/properties,
EDID through I2C, vblank, original flip completion and event faults/lifetimes.
All ten full-driver models now assert the expected original CRTC count.
Native output selection, KMS scanout/console leases,
pre-TTM whole-BAR POST, PM publication and broader KMS allocation-failure
containment remain necessary before the whole-port acceptance claim.

Final continuation evidence: K2 passes all 72 host groups with zero failures,
including nv2d/shared linuxdrm and fresh production module linkage.
NVIDIA.CKM is 704,868 bytes (122 RO pages, two RW pages), with one provider,
232 IDs and 91 versioned imports; nm finds no external duplicate against
the family or shared DRM. The C loader passes 24 checks and rejects six
metadata mutations. Both original-port/Mesa and WGL compositions pass
ASan+UBSan and independent UBSan, including the KMS fixture with the
mandatory mode_valid callback and pinned 25.2 MHz established timing.
The 69 ROM/aperture scenarios and 16 ledger tests also pass. A direct
archive comparison confirms all 126 vendored files byte for byte. Public
ABI/SDK and sanitizer defaults are unchanged; LSan/H1/i386 and canonical
integration remain lead reruns. Full commands and limits are in the report.

No compatibility cast, generated ROM, new panic path or public ABI change.

The family now imports shared `pci_rom_*` and `pci_bios_aperture_*` services.
ROM assignment is temporary within existing parent windows; bridge MEMORY
commands and ROM decode are restored exactly. Shadow copies require primary
ownership and compatible legacy UC mappings. The whole-BAR borrower refuses
overlapping firmware/live scanout, heap and instance-tail claims and retains
uncertain cleanup. Its production callbacks are installed, but the existing
nv2d scanout/tail lifecycle still precedes nouveau POST and must be replaced
by the v3.3 KMS ownership sequence.

The shared DRI1 route accepts a private IRQ personality with copied names
and K2-scanned context/callbacks. A bounded masked hard half defers original
v3.3 service under the presenter reservation. Clean destroy synchronously
detaches before GEM/file backing goes; busy detach, service/queue failures
retain backing and veto unload. Poll/wait progress remains available while
an ioctl holds the reservation. Round 11 (integration with fx-irqchain,
2026-11-28): the thread wake and the personality's `-EAGAIN` retry are the
route's latch (`docs/design/irq-continuations.md` IC-6), so a full work
ring no longer produces a queue failure. Round 12 (integration with
fx-irqchain round 2, 2026-11-28): the latch has a cancel
(`kwork_latch_cancel`, Linux `cancel_work`), so a detach or `free_irq` that
ends the hold before its turn withdraws that turn, also a re-raised
`-EAGAIN` retry; a turn the worker had begun finds no hold, and a detach
during the retry's 1 ms sleep leaves nothing to raise. No turn of one
lifetime reaches the next (`tests/host/linuxdrm_irq_kernel_test.c`). There are no v6.1/v3.3 mode-object casts,
upstream-byte changes, new panic paths or public ABI/SDK changes.

The lane remains responsible for whole original KMS/output units, EDID,
properties, vblank/page flips, console and PM/sensor/backlight publication.
The former shared-service lanes have closed; their interfaces are no longer
recorded as external blockers. Final sequential host evidence and exact
outside-sandbox reruns are in `build/codex/nvvieux-report.md`, Round 10.

Round 10 final host evidence: both ASan+UBSan and independent UBSan pass
30 family ROM, 26 shared ROM assignment/bridge/shadow and 13 shared aperture
cases, with canonical i686 compilation and eight unique external globals.
The unchanged 103-file upstream hash set and 55-unit v3.3 object pass on ten
chip models, including routed handling, 130 GPU/ROM/IRQ/aperture faults, and
native Mesa PCI/AGP rendering/readback. Unregistered PMC sources are contained
in the deferred entry on every model. Both WGL-to-original-port tiers pass.

The initial K2 suite completed 72 groups with three failures from the new
RETAINS annotation naming an absent scanner table; its other 69 groups,
including nv2d, Mesa-owner and shared linuxdrm/IRQ, passed. After correcting
the table to the existing linuxdrm scanner, all failed gates pass on focused
reruns (42 export tests, 72 module-build tests, fresh generated inputs), and
nine affected/generated kernel units compile with canonical flags. A final
fresh NVIDIA.CKM (55 v3.3 + nine family units, 517,604 bytes, 85 RO pages,
one RW page, 232 IDs, 90 imports) passes nm uniqueness and the real C loader
with six metadata mutations refused / 24 checks / zero failures.

All tests ran sequentially at niceness 19; LSan and H1/i386 are the requested
sandbox exclusions, not implementation blockers. The exact full reruns are
in the report. These models are not physical ROM/bridge/VMM-alias/KMS output
evidence, and no current OS-image hash or hardware result is claimed.
The generated ledger preserves all eight evidence records and the empty
unknown-device array; only two OpenGL basis strings change, and all 16
ledger tests pass. No canonical build, QEMU, public ABI/SDK change or
NOUVEAU61_LINK/source-list change occurred in this round.

Round 3 research (2026-11-26): the pinned Mesa 7.11.2
`nv04_render.c`, `nv10_render.c`, `nv20_render.c`, `nouveau_render_t.c`,
`nouveau_util.h:173` and the three generated `nv*_3d.xml.h` headers define
the actual TL vertices, immediate/array vertex methods, row-major emitted
projection matrices, viewport translation and linear render-target formats.
Cross-checked the [upstream envytools NV10 method database](https://raw.githubusercontent.com/envytools/envytools/master/rnndb/graph/nv10_3d.xml)
and [DMA pusher documentation](https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html)
online. The [Mesa release index](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
and [nouveau source map](https://nouveau.freedesktop.org/Source.html) confirm
the pinned classic-driver source boundary. Decision: extend the existing
model with bounded linear-target, untextured Gouraud triangle rasterization
from these decoded methods, then verify interior and exterior pixels through
the original Mesa/libdrm/DRM path. This is a functional fixture subset, not a
claim of complete GPU emulation or production admission. Leave the advanced
texture/depth/stencil command-coverage cases outside this explicit subset.

The round-3 containment audit also follows the [Linux PCI driver API](https://docs.kernel.org/driver-api/pci/pci.html):
bus-master disable is an ownership operation. A failed PCI command-register
write/read-back cannot authorize release of the owner's DMA reservation.
Preserve a conservative master flag on failed changes; propagate failed
teardown over an earlier nonfatal request error, and retain leases/pages on
the resulting fault. Exercise these paths at the real platform/owner seam.

This record supersedes the hardware/tester prerequisite of
[fx-mesanv](fx-mesanv.md) and the previous complete-module plan. The directive
requires a whole driver and automatic admission; the current source does not
meet that acceptance criterion yet.

## Round 9 research decision: K2 lifetime boundary (2026-11-27)

Read K2 sections 13–14 of `docs/design/kernel-modules.md` and the pinned
Linux v3.3 `nouveau_state.c:810-865,1179-1192`: channel/fence teardown,
engines, TTM/GART, IRQ, PM and BIOS precede freeing the device. Online
requests for the [original source](https://github.com/torvalds/linux/blob/v3.3/drivers/gpu/drm/nouveau/nouveau_state.c)
failed (cache miss); the hash-checked vendored original is the behavioral
reference. The [PCI API documentation](https://www.kernel.org/doc/html/latest/driver-api/pci/pci.html)
requires paired resource ownership and mappings. The read-only Resource Kit
`wrkc28_3.htm:26-30,53` describes dynamic driver loading and management of
device state across applications. The [Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
and [libdrm 2.4.33 archives](https://dri.freedesktop.org/libdrm/)
remain the pinned client pairing.

Decision before implementation: preserve the complete existing v3.3
sub-owner idle proof and durable refusal. Add a kernel-private provider
operation checked after service teardown, before the display class clears
its slots; a failed proof quarantines the binding. A void module exit alone
cannot veto freeing the module. Export the requester-bound AGP binder with
its paired unbind and scan its retained holder through the existing Linux
platform scanner. Package `rom.c` with all v3.3 owner objects in NVIDIA.CKM.
Keep NOUVEAU61_LINK and the NV30+ production-link decision unchanged. The
existing owner-stop path defers a clean session END while the presenter is
held. Therefore the unbind operation runs in worker context outside the
presenter and retires that bounded deferred persistence before its idle
proof. It never starts hardware work. A persistence failure remains sticky
and vetoes unbind; a void module exit uses only the cached idle guard. The
class uses the bound provider for task joining, X teardown and this stop
proof even after 2D publication is withdrawn. An empty accelerator slot
must not bypass a live module's retained private state.

The host module link also exposed a missing private `strncpy` implementation
(the existing kernel libc does not define it). Supply the v3.3 Linux service
inside the port: bounded copy, zero padding, original destination returned.
Keep its name private through the existing localization. Original
`nouveau_i2c.c` requires it. Online attempts to read Linux v3.3 `lib/string.c`
and the Open Group `strncpy` specification failed; the existing declaration
and original callers were inspected. Export the existing read-only
`pci_bar_flags` query required by the ROM borrower.

## Research and source decisions

Round 5 source decision (2026-11-26): retain the original v3.3 channel/fence
initialization and Mesa's disposable context, but make the first GL OPEN
provisional through the existing private DRM admission callback. A copied,
client-bound private result follows the triangle and its context/screen cleanup;
PRESENT remains refused until that result succeeds. Require kernel-observed
push submissions, BO reads and disposal of the temporary channel before accepting
success. This is a functional runtime check, with no pixel-exact comparison.
BEGIN of `display_attempt_session` precedes the first hardware initialization;
END requires both a successful check and clean teardown. Owner-stop cleanup
under the presenter defers END to the desktop notification outside it. Any failed
check/initialization or marker operation suppresses further attempts for the boot.

Sources researched online: [Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/),
[Linux PCI API](https://docs.kernel.org/driver-api/pci/pci.html), and
[NV4 DMA submission](https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html).
The online v3.3 fence source could not be fetched; the pinned local
`nouveau_fence.c:232-267` and Mesa `nouveau_context.c:68-100` were read.
Read-only Windows 98 Resource Kit `wrkc27_2.htm:873-906` describes ASD's durable
before/after record and disabling failed operations; use the existing shared
CiukiOS session policy rather than inventing another persistence format.
`wrkc30_3.htm:426-436` continues to place GART ownership in the OS.

- [Linux v3.3 nouveau source](https://github.com/torvalds/linux/tree/v3.3/drivers/gpu/drm/nouveau),
  [release archive](https://cdn.kernel.org/pub/linux/kernel/v3.x/linux-3.3.tar.xz).
  The pinned local tree was read; individual web source fetches were unavailable.
  `nouveau_bios.c:6375-6503` selects POSTed versus un-POSTed initialization.
  `nouveau_hw.c:481` obtains the real core clock; `nouveau_i2c.c:241-285`
  supplies its bit-banging algorithm. These original units replace the previous
  BIOS/clock/GPIO no-ops. The release/hash remain those of `UPSTREAM.json`.
- [Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
  and [libdrm releases](https://dri.freedesktop.org/libdrm/): preserve the
  existing 7.11.2/2.4.33 combination and its libdrm_nouveau 0.6 API. Both native
  and PE builds use the existing shared core and family recipe.
- [envytools DMA pusher](https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html)
  describes DMA_PUSHER faults, GET/PUT and pre-NV1A control flow;
  [puller](https://envytools.readthedocs.io/en/latest/hw/fifo/puller.html)
  describes normal software-object CACHE_ERROR delivery. Consequently only
  DMA_PUSHER and an inaccessible PMC status trigger the added interrupt fault
  containment; normal NV04 software methods/fences still run upstream handlers.
- Linux v3.3 `nouveau_fence.c:232-267` bounds a synchronous fence wait to three
  seconds. The glue wraps the original function and quarantines on its timeout.
  A nonblocking CPU_PREP refusal is not classified as a hang.
- Windows 98 Resource Kit, read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc12_1.htm:22` and
  `wrkc30_3.htm:426-436`: the OS owns the adapter and AGP/GART setup, while
  applications reach the adapter through the graphics API. No memory limits,
  RAM reservations or AGP ownership rules were changed.

## Implemented

Six Linux v3.3 units were added byte for byte: `nouveau_bios.c`,
`nouveau_hw.c`, `nouveau_calc.c`, `nouveau_gpio.c`, `nv10_gpio.c` and
`nouveau_i2c.c`. Their original notices, paths and hashes are recorded in
`third_party/linux-nouveau-3.3/`. The round-1 recipe compiled 47 units (53 after round 2) and retains
only `nv_mesa_*` exports. New services include the I2C adapter/transfer boundary,
SMBus byte-data translation and the Linux records used by these units.
PROM/PRAMIN use the existing bounded BAR0 accessors.

Bring-up now performs a real fence round trip on the display server's channel
using the original nouveau fence code. Failed PCI bus-master activation is
returned to the owner. Failed BIOS initialization drops any I2C registrations;
failed module load also frees the aperture record normally released by fbcon.

A synchronous fence timeout, inaccessible PMC status or DMA_PUSHER error ends
use of this instance. The glue attempts to disable PCI DMA, disables submission,
logs the fault reason and the DMA-disable result, and refuses later controls,
presents and reload. The owner marks its service faulted/quarantined. Teardown
checks every channel idle before releasing files/objects. If idle is unproved,
the entire instance and backing allocations remain rooted for the boot. A
private allocation prefix retains memory even when upstream unwinds a failed
initialization; page release and register writes are suppressed after loss. No
resource is returned to the allocator. Owner/module unload must continue to
refuse this state. No `panic()` path was added.

The old end-to-end test callback still expected direct wire records after
fx-q3cpu introduced `cm_nouveau_request`. It now uses production `cm_device`
and the family's wire encoder before entering the real kernel port, covering
that transport boundary as well as Mesa/libdrm. The nv61 platform fixture
also supplies PCI-inventory storage after bootmap2 moved the production array
from BSS to boot storage; the previous fixture wrote through its NULL pointer.
This fixture correction changes no NV30+ driver behavior. The native SDK
consumer oracle also excludes the Voodoo PE builder, which mentions the
shared core as a dependency but invokes its own Mesa build with target `pe`;
the permitted native consumers and stack bound remain unchanged.

## Changes to upstream

**None to upstream file contents in this lane.** All 97 pinned files pass their
hash oracle. There are two additional symbol adaptations at the glue boundary:

| Unit | Definition for this unit only | Glue behavior |
| --- | --- | --- |
| `nouveau_fence.c` | `mesa/fence.c` includes the original unit after parsing `nouveau_drv.h`, then renames only the wait definition | The inline wait keeps calling the containment wrapper, including same-unit `nouveau_fence_sync` calls. Calls the original three-second wait and quarantines a timeout. |
| `nouveau_bios.c` | `nouveau_bios_init=ciuki_nv_linux_bios_init` | Calls the original initializer; on error releases I2C registrations if their list was initialized. |

The pre-existing `nouveau_mem.c` allocation interception remains. The client
Mesa changes are still exactly those listed in [fx-mesanv](fx-mesanv.md).

## Evidence and limits

Host checks use synthetic, freely distributable ROM data. For each of NV04,
NV05, NV10, NV11, NV15, NV17, NV18, NV20, NV25 and NV28, the upstream parser
validates the ROM and an init script writes a model scratch register only for
an un-POSTed adapter. POSTed initialization leaves it unchanged. Successful
runs release all allocations and DMA pages. Missing ROM is refused with no
allocation remaining. The existing M2MF/TTM, swap/present and owner-range
checks continue to pass.

Each chip has five fault cases, run as separate boot instances: a hang during
initialization, a fence hang after bring-up, a hang first discovered during
CLOSE, a bus fault and a DMA_PUSHER error.
They verify the reason record, bounded wait, DMA-disable callback, refusal of
later use/reload, and retention of all backing allocations. Reachable retained
resources in these fault cases are intentional quarantine, distinct from the
zero-allocation requirement of a clean unload.

The original 23 Mesa chipset/format runs checked commands, no software
fallback, swaps and BO read-back. Round 3 extends these runs with actual
untextured triangle rasterization and the production-shared private checker
`cm_nouveau_admission_triangle`: two interior colours and a preserved exterior,
with dropped-draw and exterior-corruption mutations refused. Separate Gouraud
and scissor cases test interpolation and clipping. Advanced texture/depth/
stencil frames still check commands only; they are not rasterized. The
checker component does not complete the production admission transaction.
Exact commands/results and sandbox reruns are in
`build/codex/nvvieux-report.md`.

## Remaining acceptance work and K2 boundary

Round 5 completes the provisional/commit and durable session transaction below.
The descriptor is `R3D_UNQUALIFIED`; no separate probe is required. Remaining:

1. Complete platform coverage: PCI ROM fallback, framebuffer mappings for
   destructive un-POSTed memory scripts, DFP/output binding and remaining
   KMS/PM sensor/ACPI/backlight/AGP paths. `excluded.c` and the refusal services explicitly
   retain these gaps. A synthetic scratch-register script does not qualify
   every VBIOS script or an un-POSTed physical adapter.
2. K2 (`docs/design/kernel-modules.md`, `NVIDIA.CKM`) must absorb the 55-unit
   `mesa/build.py` combined object plus `mesa_owner.c`/`mesa_platform.c` in the
   same family module as nv2d. Keep internal Linux symbols local and the
   singleton's serialization/owner-stop rule. The linked recipe still resides
   in `scripts/build_kernel.py` on this branch; no NVIDIA CKM is produced here.
   K2 must veto unload while quarantine retains objects/pages or a client is
   active. The lead integrates the provider operations and manifest.

These are implementation/integration items. A tester or physical board is not
a prerequisite for implementing them. The lane must not be marked complete.

## Round 2 source decisions (2026-11-26)

The pinned Linux v3.3 `nouveau_pm.c`, `nouveau_volt.c`, `nouveau_perf.c`,
`nouveau_temp.c` and `nv04_pm.c` are the next complete units. They initialize
the boot clock/profile and firmware voltage/temperature tables; the original
`nouveau_pm_fini` restores the boot profile. Compile them unchanged rather
than retaining the successful no-op PM initializer. Linux sysfs is not present;
its device-file publication must return an explicit refusal, while the real PM
initialization and teardown still execute. CONFIG_HWMON and CONFIG_ACPI are
not selected by this private v3.3 environment; their OS-facing services need
the shared platform, not fabricated success.

Sources: [Linux v3.3 release](https://cdn.kernel.org/pub/linux/kernel/v3.x/linux-3.3.tar.xz),
[original nouveau directory](https://github.com/torvalds/linux/tree/v3.3/drivers/gpu/drm/nouveau),
[PCI ROM API](https://docs.kernel.org/driver-api/pci/pci.html),
[Mesa 7.11.2 release](https://archive.mesa3d.org/older-versions/7.x/7.11.2/).
The PCI documentation and Mesa index were checked online; raw v3.3 GitHub
fetches failed, so implementation details were read in the pinned local
release source. PCI ROM mapping must restore decoding and retain the original
image-size bound. Framebuffer memory-sizing scripts need an exclusive whole
BAR1 lease: the current heap lease excludes both the scanout and instance
memory and cannot authorize those destructive writes. The Resource Kit's
`wrkc30_3.htm`, “Supporting Accelerated Graphics Port”, likewise places GART
setup/mapping in the OS. No independent GART implementation or memory-limit
change is justified.

### Round 2 implementation and current integration boundary

The five PM units above are vendored byte for byte with their notices/hashes;
all 102 pinned files remain unchanged. There are 53 compiled units (the original
fence unit remains included in `mesa/fence.c`). PM initialization records the
original boot core/memory clocks in `nv_mesa_stats`; the host model verifies
both are discovered. Teardown runs the original PM cleanup. This does not
publish a CiukiOS power-management control interface: sysfs file creation
returns `-ENOSYS`, and requests for unlinked I2C sensor drivers return failure.
CONFIG_HWMON/CONFIG_ACPI are still absent. No alternate clock/fan/voltage
algorithm was introduced.

`mesa/bios_platform.c` implements PCI-ROM fallback through an owner-owned
snapshot, at most 64 KiB (`NV_PROM_SIZE`), and the interpreter's io_mapping
through a full-aperture lease. The private callbacks are declared with lifetime
and ownership requirements in `nv_mesa.h`. The BIOS wrapper now propagates
memory-map failures that the original parser could swallow. It tears down
initialized I2C registrations on failure. The production VBE/nv2d owner leaves
these optional callbacks unset: the host fixture alone supplies them. This
completes the port-side service implementation, not production ROM mapping or
POST on an uninitialized physical board.

Each chipset now runs POSTed and un-POSTed VBIOS initialization, forced PCI-ROM
fallback with PROM/PRAMIN unavailable, original INIT_COMPUTE_MEM with a granted
whole-aperture lease, and refused INIT_COMPUTE_MEM with complete cleanup. No
DMA page exists while the lease is borrowed; all successful borrows are
returned. Clean unload releases all allocations/pages, and unload readiness
returns true. A second live create is rejected without touching the original
instance, its pages or bus-master state.

The failed-create audit found two paths that discarded `nv_mesa_destroy`'s
error (server creation failure and a detected/owner VRAM-size mismatch).
They now propagate teardown loss, so the owner retains backing on `-EIO`.
A sixth fault case per chipset injects a hang during the mismatch's teardown;
it verifies the caller receives `-EIO`, bus mastering is disabled, backing
remains rooted, and both unload and reload refuse. The other five fault
cases still pass. `nv_mesa_unload_ready()` returns `-EBUSY` for any live or
quarantined instance; it is an integration hook, not evidence that a CKM
unload path exists here.

Remaining code is explicitly conditional on the shared interfaces listed in
the Round 2 report: a v3.3 KMS/legacy-DRM bridge to the v6.1 shared layer,
exclusive full-aperture and ROM ownership, shared AGP requester binding,
provider-managed automatic rendered admission with durable attempts, and K2's
NVIDIA family module. The current self-test-probe gate is still present;
no whole-driver or rendered-triangle admission claim is made.

## Round 3: functional checker and cleanup containment (2026-11-26)

The shared native/PE recipe now builds the private
`cm_nouveau_admission_triangle` component. Its contract in
`sdk/mesa/drivers/nouveau/admission.h` requires a fresh nonshared context on
hidden DRI2 buffers. Original Mesa renders two colours, reads their interior
and an unchanged exterior, and must submit hardware commands without SWRAST.
It does not swap, present or publish admission. The shared bootstrap still
must own the generation, persistent attempt, close/drain and software fallback.

All 23 Mesa chipset/format/depth cases exercise the rasterizing subset and
the checker, including dropped-triangle and exterior-corruption mutations.
Independent Gouraud/scissor cases exercise interpolation and clipping. Complex
texture/depth/stencil cases retain command/copy coverage only. The kernel
port stays at 53 units and 102 unchanged pinned Linux files; no new upstream
adaptation was added in this round.

The platform now retains possible bus-master ownership after a failed PCI
command-register update/read-back. Failed DMA disable, unpin or heap release
returns `-EIO` and retains affected owner resources. Failed teardown outranks
an earlier request refusal, including a failed OPEN whose owner cleanup then
loses the device. This is tested through the real platform/owner/DRM dispatcher
with five additional scenarios and safeguard mutations. Retained owner
resources can outlive a clean port unload: K2 must check platform/provider
ownership as well as `nv_mesa_unload_ready()`.

Exact commands, results, remaining service interfaces and outside-sandbox
LSan/H1 reruns are recorded in `build/codex/nvvieux-report.md`, Round 3.
Automatic production admission, full platform/KMS/AGP/PM integration and
`NVIDIA.CKM` remain incomplete; the separate probe gate remains present.


## Round 4: automatic client bootstrap and Mesa sub-owner exit (2026-11-26)

The shared native/PE `cm_device_context` calls the private optional
`cm_driver.bootstrap` once before the first application context on each
opened device. Nouveau supplies a disposable, nonshared context, executes
`cm_nouveau_admission_triangle`, finishes and destroys it, and checks the
DRI screen's accumulated transport status after channel/BO/screen cleanup.
The personality remembers errors that upstream void destructors discard,
continues the remaining cleanup calls, and refuses bootstrap even when the
triangle itself passed; a lost cleanup-reply injection exercises this path.
Only then does the adapter create the application's fresh GL state. Failure
is sticky on that `cm_device`; further context creation/submission is refused,
while CLOSE remains available. WGL's existing failure path closes it and
uses software. Shares on the same successful device do not repeat the check
or modify the application's objects. Capability QUERY devices never bootstrap.

The checker accepts 1..2048 dimensions. Below 16 in either dimension it draws
one covering triangle in two successive colours and reads both; an exterior
sample is impossible on a 1x1 target. Larger targets retain the interior and
unchanged-exterior check. The functional model exercises both paths. These
are original Mesa GL calls, not replacement rendering commands. The older
DRM stand-in now uses the same bounded method rasterizer through BO/handle
lookups so its WGL test also executes this check; complex texture/depth tests
continue to claim command/copy coverage only.

`nv2d_mesa_unload_ready()` rejects an attached consumer, in-flight probe/stop,
loaded/lost owner, possible DMA ownership, retained heap/pages/pin, or a live
Linux port. `nv2d_mesa_fini()` requires that answer before releasing the
sub-owner's reserved MMIO cookie; a refusal changes nothing, and repeated
clean finalization releases it once. The caller must first drain provider
entries and serialize against all entry points. Tests cover clean CLOSE
with a still-attached consumer, final detach/release, and failed PCI disable,
heap release or unpin after a clean Linux-port unload. K2 still must package
the whole family and call this hook alongside the nv2d/nv61 exits.

Research: [Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/),
[libdrm](https://dri.freedesktop.org/libdrm/),
[Linux v3.3 source](https://github.com/torvalds/linux/tree/v3.3/drivers/gpu/drm/nouveau),
[Linux DRM lifetime](https://docs.kernel.org/gpu/drm-internals.html),
[PCI ownership](https://docs.kernel.org/driver-api/pci/pci.html).
The release indices and current DRM/PCI documentation were checked online;
raw v3.3 source requests failed, so the pinned local original remains the
implementation source. Mesa `nouveau_context.c:68-100,268-300` and
`nouveau_screen.c:139-150` define context/screen lifetime; the glue retains
the screen until disposable-context teardown finishes to observe late errors.
The current DRM lifetime documentation supports draining users before releasing
resources; it does not authorize mixing its v6.1 records with v3.3. Read the
supplied Resource Kit `wrkc30_3.htm:426-436`: GART/device memory ownership
stays with the OS. No new AGP mapping or memory-limit policy was introduced.
No upstream bytes changed in this round; no public ABI/SDK header changed.

The new client bootstrap is automatic **after kernel OPEN**. It does not yet
implement the kernel's generation-bound provisional/commit protocol, durable
attempt or boot-wide failure policy; the old separate probe prerequisite is
still present. A per-device sticky client failure is not a boot-wide kernel
quarantine. Full KMS/AGP/ROM/POST ownership and NVIDIA.CKM remain incomplete.
Seventeen host/build/audit commands pass; the supplemental direct i686
CONTROL_REF target builds but execution dies on SIGSYS (-31) in the sandbox.
No i686 runtime, H1 or LeakSanitizer pass is claimed. The exact outside-sandbox
reruns, verification results and remaining integration interfaces are in
Round 4 of `build/codex/nvvieux-report.md`.


## Round 5: provisional kernel admission and durable attempt

Date: 2026-11-26. This section supersedes the earlier rounds' missing
provisional/attempt transaction and separate-probe prerequisite.

The native/PE bootstrap sends `CM_NOUVEAU_ADMISSION` only after destroying
its disposable context and screen, including their late cleanup status. The
existing DRM dispatcher authenticates the process/context/token/generation;
there is no generation-free admission function. Both CONTROL and CONTROL_REF
reach the same port validation. Success requires at least two submissions and
BO reads and exactly the original kernel/display-server channels, after the
temporary GL channel has gone. Replayed or positive-errno results refuse. The
record and envelope are private, uninstalled headers; no public ABI changed.
A late result cannot restore qualification after owner-stop revocation.
The source of the two permanent channels is pinned `nouveau_state.c:738-749`
and `mesa/device.c:server_init`, not an assumed single-channel model.

The existing `drm_qualified` callback admits provisional metadata/OPEN/control;
`qualified` reports only a successful rendered result. PRESENT refuses for a
provisional or failed client. A failed result disables controls but leaves
CLOSE available for cleanup. Attaching plans the heap without allocating it or
touching registers, and has no diagnostic-probe prerequisite. Attach and the
copy diagnostic are serialized; a diagnostic refuses while a service is
attached, so it cannot replace that service's admission callbacks.

The production nv2d adapter supplies its VFS at attempt_begin. OPEN durably
arms `display_attempt_session` with the bounded, background `3d-nvvieux`
request before entering the presenter and initializing hardware. QUERY does
not arm it. A previous attempt or storage failure suppresses initialization.
Successful rendered admission keeps the marker armed until a clean CLOSE.
The presenter refusal before hardware access may cancel a fresh marker and
retry; failure after initialization, an absent/failed rendered result or lost
teardown retains it and disables attempts for the boot. A failed policy also
vetoes sub-owner unload, preventing reload from erasing the boot refusal.

An owner-stop CLOSE defers its marker END. The adapter's desktop_presented
notification, explicitly outside the presenter, completes it; a later OPEN
flushes the same deferred completion first. END failure retains the attempt
and disables the boot. No disk I/O occurs in the CONTROL result callback,
under the presenter, or in an IRQ. Original hang/bus/DMA fault quarantine and
resource retention remain unchanged. No new panic path or memory limit.

Host evidence combines the original ten-chip Mesa/DRM functional fixture,
production WGL-to-port fixture, production platform/owner/dispatcher lifecycle
fixture (with a bounded-VFS stand-in), and the actual shared ASD/attempt tests.
The platform fixture covers automatic admission without a probe, wrong
client/generation, replay/malformed results, failed/missing results, marker
write/previous-attempt refusals, marker cancellation, deferred completion and
completion failure, alongside all inherited concurrency/fault scenarios.
These fixtures do not supply production ROM/KMS/AGP ownership or turn the
remaining port exclusions into a whole driver. Exact verification commands,
results and outside-sandbox reruns are in `build/codex/nvvieux-report.md`.

Primary sources and the decisions made before implementation are recorded
above. Also rechecked the [libdrm release index](https://dri.freedesktop.org/libdrm/)
and [DRM lifecycle documentation](https://docs.kernel.org/gpu/drm-internals.html).
The v3.3 online source remained unavailable; the pinned originals were read.
No vendored source bytes changed; no new upstream unit was added this round.
The kernel recipe remains 53 units / 102 pinned source hashes. Remaining:
production ROM/whole-BAR1 service, v3.3 KMS/output/IRQ/console and PM/AGP bridges,
and K2 NVIDIA.CKM with whole-family lifetime/manifest integration.


## Round 6 source decision: v3.3 AGP lifetime bridge (2026-11-26)

Read the pinned original v3.3 `ttm_agp_backend.c`, `nouveau_mem.c`
AGP initialization/cleanup and `nouveau_bo.c` TT selection/mappings.
The online [v3.3 source](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/gpu/drm/ttm/ttm_agp_backend.c?h=v3.3)
was unavailable; the extracted pinned archive supplies the original bytes.
The [PCI ownership API](https://docs.kernel.org/driver-api/pci/pci.html)
and [NV4 DMA submission](https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html)
retain exclusive requester ownership and backing until DMA has stopped.
Windows 98 Resource Kit `wrkc30_3.htm:426-436` assigns GART ownership to
the OS; reuse `linuxdrm_agp` rather than creating another chipset driver.

Build the original AGP backend through a private wrapper. Correct its
per-bind allocation overwrite and bound-memory destruction leak in listed
glue, without editing upstream
bytes. Missing requester-bound operations or aperture mapping services keep
the original PCI GART fallback. Failures to unbind retain backing and
quarantine; never release the bridge while memory or CPU mappings survive.
Production binding remains an fx-gpuplat integration interface.

`ttm_tt_init` already invokes the backend destructor on page-directory
allocation failure; keep that original path and test it to prevent double free.

### Implemented and checked

The new private bridge is `mesa/agp.c`, with original backend inclusion and
lifetime wrappers in `mesa/agp_ttm.c`. The recipe has 55 units / 103 pinned
source hashes. Upstream bytes remain unchanged; the original backend is not
also compiled separately. Its `ttm_agp_tt_create` definition is renamed inside
the included unit. After original creation the wrapper installs callbacks
that release old unbound records before rebind and finish bound destruction.
The original allocation-failure destructor is preserved. The private AGP head,
bridge and memory records are independent of the shared layer's Linux records.

`nv_mesa_io.agp` uses the existing shared `linuxdrm_agp` operations, with
`agp_map(ctx, bus, bytes)` / `agp_unmap(ctx, mapping, bytes)` for bounded CPU
aperture borrows. The owner must bind the group to this PCI requester; the
port never queries `linuxdrm_active()`. Incomplete callbacks or invalid
aperture information preserve original PCI GART fallback. Original AGP
initialization, NV18 fast-write suppression, TT selection, populate/unpopulate
and aperture-mapping branches now compile. Shared handles are created at
bind time after original type selection; pages and failed binds remain
tracked through cleanup. Cache flushes use the acquired shared owner.

Failed unbind/flush or release with live allocations/mappings disables DMA,
quarantines and retains real backing and bridge ownership. An initial fault
test exposed upstream `ttm_tt_unbind`'s BUG_ON on callback error. The wrapper
now acknowledges only TTM's logical transition after containment, while
keeping the actual bound record/pages and refusing destruction/release.
This prevents a new trap/panic path.

ASan/UBSan and independent UBSan port runs pass: original NV18 AGP setup,
service/refusal/mapping bounds, dummy page, failed bind, unbind/rebind, bound
destruction, every local allocation failure, and unbind/flush/live-release
containment. Counted allocations, shared handles and mappings all return on
clean paths; fault cases retain them. Existing ten-chip tests, 60 GPU fault
cases, Mesa functional bootstrap and WGL-to-real-port integration also pass.
The complete final command table is in `build/codex/nvvieux-report.md`.

These AGP tests exercise the production personality/backend with shared-owner
fixtures, not an AGP-rendered triangle or a physical GATT. Production
requester/aperture binding remains absent from `mesa_platform.c`. ROM/whole-
BAR1 ownership, v3.3 KMS/output/IRQ/console/PM services and K2 NVIDIA.CKM
remain open. LSan and i386 H1 are not claimed; the report lists exact reruns.

## Round 7: requester-bound production AGP integration

Research before implementation (2026-11-26): the original Linux v3.3
[TTM AGP backend](https://github.com/torvalds/linux/blob/v3.3/drivers/gpu/drm/ttm/ttm_agp_backend.c)
and local `nouveau_mem.c:273-391` acquire the bridge before enabling/binding
TT memory; the original algorithms stay unchanged. The online raw v3.3
fetch failed, so the pinned local units supply the source audit.
[PCI ownership documentation](https://docs.kernel.org/driver-api/pci/pci.html)
requires device-specific resource ownership. The current shared AGP adapter
resolves its requester through `linuxdrm_active()`; the independent v3.3
instance never installs that object. Add an explicit registry-bound consumer
to the existing shared adapter, preserving the default v6.1 consumer and
one shared agpgart owner. Never reuse a bridge initialized for another PCI
requester. Preserve failed free/release as sticky errors across void service
callbacks; the nouveau consumer must contain them and retain backing.

The read-only Windows 98 Resource Kit `wrkc30_3.htm:426-436` assigns GART
initialization/mapping to the OS and describes uncached/write-combined
aperture memory. Use the existing freeable `vmm_ioremap` WC/UC service only
inside the acquired aperture, with a matched `vmm_iounmap`; do not add a
second GATT implementation or map the whole aperture.
[Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/) and
[libdrm](https://dri.freedesktop.org/libdrm/) release indexes were checked
online: the client pairing remains unchanged.
[envytools DMA submission](https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html)
confirms that PFIFO fetches bus-addressed pushbuffers; AGP service tests
alone do not establish rendered AGP output.

Implemented the explicit binder as
`linuxdrm_kernel_agp_bind(const struct pci_func *, struct linuxdrm_kernel_agp_binding *)`
in the existing shared `agp_kernel.c`. The stable record owns its callback
context, acquisition flag and sticky error; it cannot be reset while live
or failed. It validates the registered PCI function and never resolves
`linuxdrm_active()` for the bound consumer. Legacy/default operations cannot
release, free or mutate the explicit consumer's acquisition. The shared
agpgart singleton now rejects re-bring-up for another BDF/vendor/device,
without changing the original requester's status or ownership.

`mesa_platform.c` installs the group at begin and lends only mappings inside
the acquired bridge aperture through `vmm_ioremap` WC (UC fallback accepted)
and `vmm_iounmap`. Original nouveau still selects AGP or PCI GART. Clean
end requires no AGP acquisition, mapping or sticky error; otherwise DMA is
disabled and the owner retains its heap/pages and vetoes module unload.
The private `nv_mesa_io.agp_status` propagates errors from void free/release
callbacks. The original included TTM unit remains byte-identical; wrapper
callbacks stop immediately after a contained error, including rebind cleanup.
No public SDK header or `ciuki/abi.h` changed, and no new panic path exists.

Host evidence combines three boundaries: real shared requester binding over
OS-service fixtures; original shared agpgart chipset algorithms on PCI/GATT
models; and original v3.3 nouveau/TTM plus Mesa/libdrm on the GPU model with
coherent MAP_SHARED CPU aliases of GATT-bound pages. The latter passes 23
AGP rendering/format cases across ten chipsets, including functional triangle
read-back, exterior preservation, Gouraud/scissor and failed-draw refusals.
Each chipset then passes a post-render hang and a bus-fault containment case,
retaining bridge/GATT/backing with DMA off and unload refused. CPU aliases
and GPU bus fetches share actual fixture pages; mappings, GATT entries,
handles and allocations drain on successful unload. Complex textured/depth/
stencil coverage remains command/copy coverage, not a complete GPU rasterizer.
This is neither physical AGP evidence nor an execution of the complete
CiukiOS production memory/PCI stack.

The broader AGP suite exposed a stale boolean fixture that expected missing
`agp` to mean off. It now checks the existing three-valued parser's
`SYSTEM_AGP_AUTO` default and explicit `agp=auto`; runtime settings and
family defaults are unchanged. The command table, sandbox exclusions and
remaining shared integration interfaces are in the Round 7 report.

## Round 8 research and implementation decision (2026-11-27)

Before implementation, read Linux v3.3 `drivers/pci/rom.c:16-178` from the
pinned local release archive and nouveau `nouveau_bios.c:161-208`. Online
v3.3 raw/blob requests failed; the [PCI ROM API](https://docs.kernel.org/driver-api/pci/pci.html)
was available and confirms the decode-sharing warning and paired mapping
lifetime. [Original v3.3 ROM source](https://github.com/torvalds/linux/blob/v3.3/drivers/pci/rom.c)
enables bit 0 of the ROM BAR, walks PCIR image lengths, and bounds the result
by the resource window. The original nouveau PCIROM path consumes a bounded
snapshot and then tries its other original sources when unavailable.

Decision: implement a requester-bound, exclusive ROM resource borrower for
nv2d's existing owner. Use the registry's already measured ROM extent, never
size/relocate a live BAR; reject RAM/kernel overlap and missing assignment.
Claim the complete decode aperture, map only the bounded copy window UC,
save/read back/restore the exact ROM BAR, and unmap before the registry idle
proof/release. Keep PCI command/status untouched. A malformed or oversized
image is an ordinary refusal; failed decode restoration or resource cleanup
is a contained fault that retains the claim and prevents module unload.
Presenter serialization excludes concurrent nv2d/MMIO access while ROM decode
may share the device's address decoder. No ROM pointer escapes the callback.
Missing firmware assignment remains an explicit shared PCI allocation gap;
do not infer a boot-shadow owner from its physical address.

The [Mesa 7.11.2 release](https://archive.mesa3d.org/older-versions/7.x/7.11.2/),
[libdrm release archive](https://dri.freedesktop.org/libdrm/) and
[NV4 DMA specification](https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html)
were rechecked online. Keep the original renderer, FIFO/fence path and client
pairing. The read-only Resource Kit `wrkc30_3.htm:234-236` explains firmware
selection of primary VGA; this does not prove that C0000h belongs to any
arbitrarily bound function. No production memory limit changes.

Round 8 implements that assigned-ROM borrower in `nv2d/rom.c` and installs
it in `mesa_platform.c`. `nv2d_mesa_unload_ready` includes its busy/retained
state. Faults from its `-EIO` result disable DMA, invalidate platform MMIO,
quarantine the v3.3 instance with reason `rom_owner`, and make the BIOS wrapper
fail despite any other source. Clean PCIROM refusals preserve the original
source fallbacks. The canonical recipe includes the new private source;
no kernel/image build was run. Extent checks use `bootinfo_get`, with no new
mutable boot-info module import, public ABI record or SDK API.

All 28 final commands in the Round 8 report passed, sequentially at niceness
19 with sandbox-only `ASAN_OPTIONS=detect_leaks=0`. The production borrower
passes 30 cases under ASan/UBSan and independent UBSan, including complete
multi-image copying, preserved pre-enabled decode, malformed/truncated/zero
length chains, requester/removal/extent refusals, recursion, mapping and enable
refusal, plus retained activation/restoration/quiesce/release faults. Each
retained fault refuses a second copy without further config or release work.
The target compile uses canonical freestanding i686 flags. Presenter tests
include two new ROM callback/error cases (24 scenarios total plus ten mutation
checks). Ten original nouveau models each pass the ROM-owner fault case,
with DMA off and allocations/module retained; the full port now has 70 GPU/
ROM fault cases. Prior PCI/AGP rendered-triangle/hang/bus coverage, WGL-to-real-
port, shared DRM/AGP, client, SDK/PE, marker/self-test and ledger checks stay
green. SDK link and both nm audits find no unresolved SDK symbols or duplicate
strong exports; original included fence/TTM globals remain localized.

These are separate host compositions of the actual borrower, real presenter
policy and original nouveau. Physical ROM decode/bridge forwarding, the full
production PCI/memory stack and physical output are not established. The
existing GPU model's advanced texture/depth/stencil paths remain command/copy
coverage. Shared ROM assignment/shadow ownership, whole-BAR1 BIOS ownership,
v3.3 KMS/output/IRQ/console/PM and K2 family packaging remain open. Exact final
commands, results and outside-sandbox LSan/H1/CONTROL_REF reruns are recorded
in `build/codex/nvvieux-report.md`, Round 8; no sandbox approval is requested.


## Round 9: NVIDIA.CKM integration (2026-11-27)

Resolved all four integration content conflicts, preserving the Round 8
assigned-ROM borrower, AGP bridge, provisional admission and failed-session
state, together with K2's optional nv61 operation table and exit cleanup.
NOUVEAU61_LINK remains false; the parallel NV30+ DDX production-link work
is unchanged.

The family recipe now includes `rom.c` alongside its owners and the 55-unit
v3.3 object. No v3.3 owner remains in VMM.ELF. The session leaf
`accel-3d-nvvieux-10de-%04x.cfg` is declared in both provider and manifest
with 3D mask bit 1. Freestanding v3.3 owner references are strong. The PCI
ROM borrower imports the existing `pci_bar_flags` through a marked export;
the original I2C name copy uses the private `ciuki_nv_strncpy` service,
localized by the combined object, rather than an unavailable kernel libc
symbol. No original upstream file changed.

The shared requester AGP binder/unbinder is a versioned RETAINS pair.
Unbind refuses live/failed acquisitions without clearing the record; its
holder is counted by the existing Linux platform scanner through
`linuxdrm_kernel_agp_references`. Clean v3.3 fini unbinds before resetting
its storage. The new kernel-private provider `unbind_ready` runs after
task joining and render3d/X teardown, outside the presenter, before class
slot clear. NV04-NV2x retires a clean deferred marker END there, then
checks its complete private idle proof. Failed persistence, ROM uncertainty,
AGP/maps/pages/pins, attached consumers and retained Linux backing veto the
stop and retain the binding in quarantine. Joining, X teardown and this
operation use the bound provider even if 2D publication was withdrawn.
The defensive void exit uses only the cached guard, and the compatibility
module-release wrapper uses the same complete guarded fini.

The sandbox K2 command (full log `build/codex/nvvieux-round9-kmod.log`):

```bash
env ASAN_OPTIONS=detect_leaks=0 CIUKI_SKIP_H1=1 CIUKI_SKIP_I386=1 nice -n 19 bash scripts/test/host_kmod_tests.sh --skip-h1
```

returned 0: **72 groups, zero failures**, including nv2d, the Mesa owner
concurrency/mutation group, Linux DRM and the final kernel compile gate.
The latter hand-back group executes the final bound-provider regression.
The real host-built NVIDIA.CKM is 515,584 bytes (84 read-only pages, one
writable page), contains 55 v3.3 plus nine family units, one provider and
232 PCI records, and imports 82 versioned exports. The real C loader
accepts it and rejects all six metadata mutations (24 checks). `nm` finds
no duplicate external definitions within the family/combined port or
against the actual shared `linuxdrm.o`; no private weak import remains.
This gate builds only a host module fixture, not an OS image.

H1/i386 adapters, LeakSanitizer and canonical-output-dependent comparisons
remain lead reruns outside the sandbox. The current family is still
partial: shared ROM assignment/primary-shadow proof, an exclusive full-BAR1
BIOS lease, and the original v3.3 KMS/output/console/routed-IRQ/PM services
remain incomplete. The exact interfaces, additional rendering regressions
and rerun commands are in the Round 9 implementation report. No board or
tester is an admission prerequisite. Public SDK/syscall ABI, memory limits
and sanitizer defaults are unchanged by Round 9; no new panic path exists.


Additional Round 9 host evidence: both original nouveau/Mesa and WGL-to-real
v3.3-port compositions pass under ASan/UBSan and independent UBSan. The
private string service agrees with host libc across 121 length/capacity
pairs with guards. The ROM borrower's canonical i686 compile and all 30
scenarios pass in both tiers after removing its redundant hosted
bootinfo_get fixture definition (K2 supplies that inline accessor).
The generated ledger updates only the two NVIDIA OpenGL descriptions;
all eight prior evidence records and unknown-device records are preserved.
All 16 ledger tests pass. Exact commands and final logs are in the Round 9
report. These results do not close the shared-service gaps listed above.

## Round 10: external encoders and KMS allocation unwind (2026-11-27)

Research: rechecked the primary [I2C device-instantiation documentation](https://docs.kernel.org/i2c/instantiating-devices.html),
[Linux KMS documentation](https://docs.kernel.org/gpu/drm-kms.html),
[Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
and [libdrm releases](https://dri.freedesktop.org/libdrm/) online. Requests
for the v3.3 nouveau_display, drm_encoder_slave, CH7006 and SIL164 raw files
returned cache misses; the kernel.googlesource alternatives were inaccessible.
Version-specific decisions use the original local v3.3 archive, with its
recorded SHA-256, and the vendored ranges. Resource Kit `wrkc30_3.htm:230-245`
was read again: BIOS-selected primary VGA and desktop ownership are distinct.
No ROM/POST ownership requirement is relaxed.

The original `drm_i2c_encoder_init` explicitly creates a client, asks the
I2C core to bind the matching driver, and calls that driver's encoder init.
Replace the prior unconditional `i2c_new_device` refusal with a device-scoped
v3.3 registry. It implements address exclusion, ID matching, actual original
probe callbacks, unbound-client lifetime on failed probe, driver removal and
rebind, and client cleanup on adapter deletion. The owner serializes all
callbacks. Different Linux personalities keep their own typed records; no
v3.3 object is cast to a v6.1 object. Built-in encoder module entry points
register both original drivers before nouveau load, and unregister them
after unload or failed load. Sensor autoload requests still explicitly
refuse when no linked driver exists.

The production recipe grows from 75 to **79 units**: three original
CH7006/SIL164 `.c` units and `mesa/i2c.c`. Their private header is also
imported; all **130 vendored files** retain the original release bytes,
hashes and notices. No newly imported file includes another `.c` file.
Eight explicit patches, described in
[the patch inventory](../../third_party/linux-nouveau-3.3/PATCHES.md), apply
with zero fuzz to derived compile copies. They check mode ID allocation,
property creation/enum insertion, gamma allocation, cursor BO/pin/map and
TV/encoder resources, and unwind partial display construction. Failed slave
init clears its client pointers before freeing the client. The existing
per-unit renames remain listed in the recipe. The additional VRAM-finalizer
rename releases both owner reservations and original `vga_ram` before TTM
teardown on failed load; upstream only releases `vga_ram` in normal unload.
No new panic, public ABI change or sanitizer-default change is introduced.

The new production-object fixture covers original CH7006 and single-/dual-link
SIL164 probe, mode validation/programming, resource creation, save/restore,
DPMS, failed probe, driver detach/rebind and clean teardown. It injects all
72 property-allocation failures, encoder resource/mode failures and core
mode/property/framebuffer/plane/CRTC/encoder/blob ID failures. The ten original full GPU models also
inject failure into each allocation between the display constructor's debug
entry/exit traces, proving refused loads or complete recovered CRTC graphs,
allocation/page accounting, DMA-off cleanup and retry/unload. Optional
allocation retries are accepted when the final graph and teardown are valid.
See `build/codex/nvvieux-report.md` for exact final commands/results.

Final checks pass: 72 kmod groups, zero failures (including nv2d and shared
linuxdrm); fresh 732,908-byte NVIDIA.CKM, nm and C-loader checks; full
ASan/UBSan and independent UBSan original-port/Mesa/WGL compositions; all
425 full-model KMS allocation injections (395 refused, 30 recovered), 130
containment faults, 72 property failures, nine ID/EDID refusal cases and 51
CH7006 resource/mode failures. All 130 vendor files and three adapted-source
hashes match the original archive. Ledger regeneration is byte-idempotent
and preserves every evidence/unknown record; all 16 ledger tests pass.
The requested sandbox run disables LSan through the environment and skips
H1/i386 execution; repository defaults remain unchanged. Exact outside
reruns and command logs are in the continuation report.

These changes close the external encoder/I2C implementation gap and the
covered KMS-initialization failure paths. They do not establish native
mode-provider/scanout/console ownership, move POST before the existing
scanout/tail claims, or publish PM/sensors/backlight/ACPI. Those remain
implementation work; whole-port status stays **partial**.


## Round 10: owned native scanout continuation (2026-11-27)

The common production/host recipe is now 80 units (70 original and ten
adapters), with 130 unchanged vendor pins. `mesa/scanout.c` and the private
nv_mesa_kms_set/flip/restore seam own two linear framebuffer/GEM BOs, their
maps and pins. Original connector probing, encoder masks and CRTC helpers
select/commit the mode; original queued nouveau flips complete through
checked original fence operations and scanout-address readback. The NV04
CRE_HEB[6] address-bit-24 quirk follows nv_set_crtc_base. A changed hotplug
snapshot during drain refuses/retries before mode mutation. Native leases
and external client channels/GEM handles exclude each other.

Set failure restores the previous managed graph and explicitly forces its
saved timing. Restore/destroy disables the managed mode and restores the
original saved encoder/CRTC state before releasing any of its BOs. The
original disable helper leaves pins after clearing crtc->fb; full commits
can add pins. Only a proved idle/restoration permits retiring all pins of
these private BOs. An uncertain drain, stuck start register, bus fault or
refused restore stops DMA and retains both current and candidate backing.
No new panic path or public ABI/SDK change was introduced.

A ninth patch checks adjusted-mode allocation in drm_crtc_helper.c. The
existing nouveau_display patch now unpins the new BO on failed flip
submission, preserving the old active scanout pin. A forced private
bios_access.h expresses the original packed little-endian ROM loads without
C alignment assumptions. The analog detector's original unaligned BAR0
readl is supported with full-width bounds and packed volatile access.
Mapped VRAM clearing uses the existing volatile memset_io service. All
execution adaptations are listed in PATCHES.md and UPSTREAM.json; original
vendor bytes remain unchanged. Alignment sanitizer checks remain enabled.

Host evidence, sequential with niceness 19 and the explicitly authorized
sandbox ASAN_OPTIONS=detect_leaks=0:

- All ten legacy-output models; eight explicit synthetic BMP5.01/DCB3.0
  models (NV04/NV05 retain their original pre-DCB path), including head-1
  routing on the five dual-head models; original mode/flip/restore and
  16/32-bit BO replacement, actual programmed scanout addresses and mutual
  client exclusion pass.
- 480 native initial/replacement allocation injections: 320 refusals and
  160 optional recoveries; clean restore/retry and balanced teardown pass.
  Eight flip allocation cases per model cover 40 clean refusals/retries,
  20 retained post-submission quarantines and 20 uninjected successes.
  Forty native fault boots cover hang, bus, stuck scanout and refused
  restoration. Existing 425 KMS initialization allocation injections and
  130 GPU/ROM/IRQ/aperture fault boots remain green.
- Full port/Mesa PCI and coherent AGP rendering/admission, including 20
  rendered-AGP hang/bus boots, passes ASan+UBSan. Both WGL composition tiers
  (ASan+UBSan and independent UBSan) pass; the independent port tier also
  includes all new native cases. The separate direct --mesa command is
  required for the complete Mesa/AGP battery: the WGL runner imports the
  port runner without forwarding its own --mesa argument.
- Canonical i686 compile: 80 units, 15 private nv_mesa exports and permitted
  libc/stack imports only. Fresh NVIDIA.CKM is 743,380 bytes, 127 RO pages,
  four RW pages, one provider, 232 IDs and 91 versioned imports. nm finds no
  duplicate external definition within the family or against freshly built
  shared linuxdrm.o and no private weak import. The real C loader passes
  24 checks and rejects six metadata mutations. The complete required K2
  suite passes 72 groups with zero failures, including nv2d and linuxdrm.
- All 16 ledger tests pass; regeneration is byte-idempotent and preserves
  every evidence and unknown-device record. The original archive digest,
  all 130 vendor files and three adapted-source hashes match. Source and
  new-file whitespace checks pass.

H1/i386 execution and LeakSanitizer remain outside-sandbox lead reruns,
with exact commands in build/codex/nvvieux-report.md. The optional NV61
on/off comparison still needs canonical integration output. No OS image,
image hash, QEMU, hardware or Windows-runtime evidence is claimed.

The lane is still incomplete. The private native transaction does not yet
publish a display_mode_provider or console: fbdev revokes the old mapping
and present bit before provider begin, while nv2d currently validates the
live old framebuffer. An explicit quiesced-owner grant and transfer of the
published BO out of the whole-heap registry claim must preserve all other
backing and restore/reacquire on refusal. Pre-scanout BIOS POST must move
before framebuffer/tail/heap claims; nesting a display change in the current
presenter-held BIOS callback cannot supply that transaction. PM/sysfs/hwmon,
the five original external I2C monitoring drivers, native suspend/resume and
ACPI video/console lifetimes remain. Original nouveau_backlight.c:214-257
only selects native NV40/NV50 backends, so no NV40 backlight register backend
should be invented for NV04-NV2x. These are implementation tasks in this
lane, not closed-lane dependencies or owner approval/tester prerequisites.

## Round 10 continuation: bound configuration and PM services

Research before implementation (date checked: 2026-11-27): the original
Linux v3.3 `drivers/pci/pci.c:549-641,936-997` in the pinned release
requires BAR restoration before command/decode restoration, native PMCSR
transitions with the mandatory D3 delay, and capability-aware save/restore.
The [PCI PM contract](https://www.kernel.org/doc/html/latest/power/pci.html)
and [PCI driver API](https://docs.kernel.org/PCI/pci.html) were checked
online. Configuration writes must reach only the bound display function;
enumerated peer reads are needed by original nForce clock/memory detection.
Reads and subword writes must preserve PCI status W1C bits. Missing PM
capabilities are explicit refusals, never successful no-ops. A failed write
or restore must prevent subsequent device access and retain uncertain DMA
backing. This supplies real services; exposing retained-device PM also
requires a separate scanout, reservation, AGP and exclusive-POST transaction.

The [I2C device lifecycle](https://docs.kernel.org/i2c/instantiating-devices.html)
and [hwmon sysfs contract](https://docs.kernel.org/hwmon/sysfs-interface.html)
were checked online. Monitoring clients must bind the original detector and
driver and leave with their adapter. Attribute callbacks require a live,
serialized owner; a registry of names alone is not sensor publication.
Resource Kit `wrkc30_3.htm:230-240` was read from the supplied read-only
tree: primary VGA ownership is a firmware/platform choice. NV04-NV2x must
reuse platform ACPI/backlight ownership rather than the NV40/NV50 backend.

Implemented the first remaining item: owner-bound conventional config
services in `mesa_pci.h` and the private v3.3 `mesa/pci.c`. Header/control
save/restore verifies BARs before command/decode and never replays status
W1C. PCIe/PCI-X control replay precedes decode; AGP negotiation stays with
the requester-bound shared bridge. Only the normal GPU header and D0/D3hot
transitions used by original nouveau are admitted. Missing PM refuses.
Peer identities are port-owned read-only cache entries, supporting original
nForce config reads without exposing arbitrary writes. Linux's reserved
capability-pointer masking and bounded malformed-list behavior are kept;
an absent/broken capability list is not a new 3D admission gate.

Configuration errors and D3 prohibit scalar/block GPU access, work dispatch
and routed IRQ service. D3 entry additionally requires saved state, disabled
decode/master and a detached routed IRQ. The containment audit found that
returning a constant inaccessible PTIMER value can trap original waits.
The explicit `nouveau_state.c` patch refuses its three waits before timer
access; fence waits also refuse. A definition-only timer rename supplies
monotonic cancellation ticks to remaining original DMA/display loops after
I/O revocation. Healthy devices always use the original PTIMER. Cancellation
ticks are not hardware-time or qualification evidence. The focused fixture
calls all blocked waits with an empty timer engine to prove that no callback
or register access occurs. Original vendor bytes are unchanged; the tenth
source patch and every adapter change are listed in `PATCHES.md`.

The original retained-device nouveau PM transaction and external monitoring/
ACPI/backlight publication remain incomplete. Native console sleep still
uses the previously documented cold stop/recreate path. No retained-device
PM, nForce chipset execution, sensor, hardware or guest evidence is claimed.

Final continuation checks pass: complete ten-chip port/Mesa ASan+UBSan and
independent UBSan tiers, both WGL compositions, all 72 K2 groups with zero
failures (including eight nv2d and all 18 display-driver model tests), shared
DRM, canonical i686 compilation, 5,092 ABI checks, current API reference and
all 16 ledger tests. Fresh NVIDIA.CKM is 772,048 bytes, 132 RO/four RW pages,
one provider, 232 IDs and 98 versioned imports. nm finds no duplicate external
definitions/private weak imports; the real C loader passes 24 checks and
refuses six metadata mutations. All 130 original pins and three adapted-source
hashes match the archive. Ledger generation is byte-idempotent and preserves
every evidence/unknown record. Exact commands, interrupted development runs
and required outside-sandbox LSan/H1/i386 reruns are in the report's bound-PCI
continuation. No owner decision is requested; the lane remains incomplete.


## Round 10 continuation: original external monitoring drivers

Research checked before implementation (date checked with `date -Iseconds`):
[Linux I2C lifecycle](https://docs.kernel.org/i2c/instantiating-devices.html),
[hwmon attribute units/lifetime](https://docs.kernel.org/hwmon/sysfs-interface.html),
and the pinned [Linux v3.3 archive](https://cdn.kernel.org/pub/linux/kernel/v3.x/linux-3.3.tar.xz).
The online version-specific source views were unavailable; the original archive
supplies the matching implementation. `nouveau_temp.c:265-303` requests five
I2C IDs; ADT7473 is implemented by `adt7475.c`, F75375 by `f75375s.c`, LM99
by `lm90.c`. Driver-name-only module alias lookup cannot satisfy these IDs.
Port all five complete original drivers with their hwmon/VID helpers and
original notices; keep ISA/platform auto-enumeration outside the bound GPU's
I2C adapter. Preserve explicit adapter/client teardown and Linux's attribute
group rollback. Use a private device-bound attribute registry for original
show/store callback lifetimes; no Linux sysfs filesystem is claimed. Native
consumers get bounded copies, never original pointers. Reject access after
D3, removal or quarantine. Probe candidates through their original detect
callback before their probe can program a different monitor; record this
ordering adaptation separately. SMBus helpers must preserve negative and
short-transfer errors, BYTE/WORD byte order and address ownership. Original
sensor callbacks that return cached/default data after I2C failures must not
turn that into a successful published read.

Retained PCI PM remains unexposed: `nouveau_pci_suspend` unpins an active
framebuffer once and evicts only evictable VRAM. Both native scanout pins and
pinned channel buffers can survive that call. Exclusive resume POST needs
preservation of those buffers as well as retirement of all CPU aliases,
reserved BAR1 claims and requester AGP mappings. This is independent of the
sandbox's excluded LSan/H1 coverage. No cold teardown is called retained PM.
The Resource Kit `wrkc30_3.htm:230-240` was rechecked at the supplied read-only
path: firmware chooses primary VGA ownership. No platform ownership or
memory limit is inferred from the presence of the new monitoring drivers.


The platform publication follow-up checked the primary
[backlight contract](https://docs.kernel.org/gpu/backlight.html) and
[power supply contract](https://docs.kernel.org/power/power_supply_class.html).
Reuse the kernel's cached `power_source_snapshot` and `backlight_snapshot`
through versioned K2 exports; no second AML evaluator, native NV40 backlight
backend, or host CPU regulator inference is introduced. The owner checks its
bound-function authority before copying these snapshots. Preserve unknown,
provider and error fields. Deliver changes to the original v3.3 PM notifier
synchronously while polling under the same device reservation; it is not an
asynchronous ACPI subscription or an invented firmware event. Compile that
original PM notification block with its ACPI/power-supply service contract;
the rest of the private personality retains its existing owner-mediated
ROM/EDID/firmware routing. Platform attribute copies and notifier references
go away with this exact retained device. This publication does not expose
the unfinished retained-device suspend/resume entry points.


Enabling real publication exposes two upstream PM allocation unwind issues:
`nouveau_sysfs_init` recursively calls `nouveau_pm_fini` on a performance
file failure, destroying the PM subsystem whose initializer then continues;
`nouveau_hwmon_init` leaves earlier attribute groups on later group failure.
The derived-source PM patch restricts both unwinds to their own files/groups.
The private PCI drvdata service must alias `dev.driver_data`, as Linux does,
so original PM attributes that use `dev_get_drvdata` see the same device.
Sensor reads transactionally preserve original kmalloc-owned cache state:
on I2C error, the copied result is refused and the cache restored, preventing
a later cached read from publishing an error byte/default as a measurement.
Original device-core removal also retires individual optional W83781D files
outside its groups. Both effects are exercised by the whole-driver fixtures.


## Retained PM transaction implementation

Date checked before this record. The original v3.3 `nouveau_drv.c:169-380`
and TTM `ttm_bo.c:1165-1250,1648-1718` define the transaction: every original
nouveau BO is a `ttm_bo_type_device` with a node in the per-device VM tree.
Enumerate that tree under the owner reservation, retain references and stage
bounded backup storage before mutating the device. The sum of VRAM backups
excludes the low/high owner reservations and cannot exceed the live heap;
allocation refusal is a preflight refusal, with no memory-limit change.
The original callbacks still unpin/evict/idle/save/reinitialize. At their
quiescent boundary preserve pinned VRAM contents, detach every BO CPU map,
synchronously detach IRQ, save/disable PCI decode/DMA, unbind requester AGP
entries without freeing pages/handles, and retire all BAR1 claims/aliases.
Resume restores PCI, runs the original POST with exclusive whole-BAR1 access,
acquires a fresh heap grant in the retained virtual reservation, rebinds AGP,
restores pinned contents/maps before engine initialization, and rearms IRQ
only after engines are initialized. Check all original fallible operations;
late failure quarantines and retains the exact device/backing. Native
framebuffer/grant retirement precedes suspend; publication after verified
resume obtains a fresh generation and no old GL borrower survives. No cold
device teardown/recreation stands in for retained PM.


The first retained-cycle model fence exposed a model omission: original
`nv04_fifo_init_reset` resets PFIFO through PMC_ENABLE, while the model kept
its old PFIFO_MODE/channel state. Rechecked the primary
[PMC engine-enable/reset specification](https://envytools.readthedocs.io/en/latest/hw/bus/pmc.html)
and [PFIFO context operation](https://envytools.readthedocs.io/en/latest/hw/fifo/intro.html)
before completing that model behavior. Reset must clear channel/mode state,
then the original driver reloads its restored RAMFC. No production resume
shortcut or relaxed fence check is justified by the old model behavior.


Repeated-cycle preflight uses the authoritative per-device VM tree, not
TTM's global diagnostic `bo_count`: v3.3 `ttm_buffer_object_transfer`
constructs an uncounted transfer ghost whose normal list release decrements
the global counter. A numeric equality would incorrectly refuse a healthy
second cycle. All nouveau BOs are `type_device`; temporary transfer ghosts
must have left the delayed-destroy list after the bounded channel drain.
No statistics-based admission gate or unrelated upstream counter patch is
added. The model now also saves/restores RAMFC pusher/ref/engine fields at
its represented hardware channel switches, as the original nv04/nv10 FIFO
context layout requires; PGRAPH object state retains its existing separate
model abstraction. No full hardware reset simulation is claimed.

The final callback review also checked Linux's
[suspend and device IRQ ordering](https://docs.kernel.org/power/suspend-and-interrupts.html).
The private routed callback must refuse the entire PM transition before its
raw interrupt-status read, not merely skip the original handler. A queued
route arriving after engines quiesce or during reattachment must stay busy
until original postinstall completes. The regression invokes the actual
routed callback at detach and resume reattachment; ordinary IRQ and fault
tests retain their existing handler and quarantine checks.

Candidate identity review checked original v3.3 `i2c-core.c:1472-1526`:
the detector's returned type, not the initial candidate alias, selects the
instantiated ID. Rematch that type against the same original driver's ID
table before probe. Otherwise an LM90 found through nouveau's LM99 request
would be refused, or probed as LM99 with its incorrect +16 C correction.
The fixture checks the actual original LM90 path and remote-temperature
units after that alias replacement. An unknown detector ID still refuses.
