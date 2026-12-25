# OpenChrome 0.6.0 compilation adaptations

## Final integration: resident-primary platform interface

No additional generated-source patch or upstream byte change. The native
chrome_port boundary forwards claimed resident-row admission, viewport
adjustment and retrace to the one shared server. Its kernel adapter checks
both source and destination against the visible or independently claimed
resident band, and rejects the intervening DDX BO storage. Original
VIAAdjustFrame / viaIGA1SetFBStartingAddress perform viewport programming.
Fallible home and retrace complete before the resident claim can retire.
Private chrome_info projects the original registered EXA maxY/memorySize
into the resident planner. Its older native 4096-row range would otherwise
select a span rejected by the complete DDX's maxY=2047 registration. The
shared planner fixture uses the actual bounds, a larger aperture and a
competing owner's claim, then copies the final admitted row both ways.
The master binds before PreInit only; activation never overwrites that
live platform. Integration's cursor graph registration is preserved before
EnterVT, independently of hardware cursor dispatch's active-VT check.
The isolated historical PIO fixture refuses the new private DDX service;
the actual complete adapter is exercised by openchrome_kernel_test.c.

## Round 2 destination correction

The requested H6 defect fix changes exactly one operand in the generated
`viaAccelMarkSync_H6`: DSTBASE_M1 receives `markerOffset >> 3`, the sync BO
address, instead of `curMarker >> 3`. The counter still supplies the solid
colour. This follows the pinned release's H2 marker path and H6 Copy's
destination encoding; it is a documented bug correction, not a claim that
a newer upstream revision fixed it. The complete original H6 function and
the pristine release stay retained. Counter zero, seven, sign-boundary and
wrap tests execute the emitted 1x1 BLT into guarded modeled BO storage.
This register test alone does not establish a DRM ring or IRQ transaction.

The complete generated VIA VT callbacks now track a fully saved firmware
snapshot before desired-mode programming. `viaNativeAbortStart` requires
the same owner's stop proof and invokes the complete original
VIACloseScreen, with vtSema reflecting that actual snapshot. It skips only
the absent lower-screen callback for a failure before fbScreenInit. Faults
and private quarantine still retain all resources. The private source
descriptor installs that abort and the qualified shared upstream output
probe; this does not enable kernel admission or DRI1/XvMC. The full UMS
fixture covers active CRTC VT, EXA/ARGB cursor, repeated generations,
twelve early ScreenInit allocation cuts, refused stop, balanced abort and
successful re-entry. No hardware reset or recovery recipe is substituted.

## Operational Round 2

The original `src/via_driver.c` remains pristine. The exact-match generator
now connects its complete packed ShadowFB path to the single server's
1.7.7 Shadow/Damage provider: front-BO pitch/extent, fallible zeroed storage,
checked bank bounds, paired ownership checks and retention until VT restore.
It no longer silently clears ShadowFB when setup fails. Shadow resize and
the driver's absent CRTC rotation shadows still need implementation.

Its complete `VIAEnterVT_internal` body is compiled under the private
`VIAEnterVT_core` name and called by a scoped owned-VT wrapper. Checked
callback failures stop EnterVT/LeaveVT; an owned AWAY restore can reach the
original video/engine functions, and all other AWAY calls still refuse.
`native_vt_entering` is private VIARec storage, cleared on every return.
Failed owned VT calls latch `native_vt_failed`; clearing the server fault
does not authorize hardware access or resource retirement.
No DRI path or register sequence is replaced.

`chrome_port.{c,h}` is a private source boundary to the existing owner:
captured lease generation, the release's DriverRec, BAR0/BAR1/BLT mapping,
the common I2C/DDC services and BAR1 wait supervision. It cannot nominate
itself or manufacture GPU stop/recovery. The canonical builder and admission
guard remain unchanged; full DRI1/XvMC/owner/recovery is outstanding.

Additional upstream candidates were inspected under the Round 2 authority.
Versions, immutable URLs and SHA-256 are in `UPSTREAM.json` under
`operational_round_2.research_candidates` and in the family design document.
0.6.403 removed the empty rotation hooks; 0.2.906 explicitly refuses the
broken early mono cursor; 0.2.904's legacy refresh path does not implement
the later CRTC scanout BO hooks. None is substituted or copied into the
runtime import. A working adapter to the 0.6.0 records has not been established.
The earlier 0.2.903 cursor source was subsequently identified: it contains
the complete original 32-pixel mono path at 0x2d0–0x2e0, predating that
broken path. Its exact pin/hash is recorded too. A BO/per-output-record/VT
adapter and checked lifetime qualification are still missing; it is not
silently treated as the 0.6.0 CRTC cursor implementation.

## Operational dependency audit

`ciuki/config.h` now defines `X_NEED_I2CSTART`, as 0.6.0 `configure.ac:171`
does unconditionally. Without it the release's custom GPIO bus omits its
Start callback and fails the pinned 1.7.7 server's complete-callback check.
No DDX register code changes: `via_i2c.c` and `via_vgahw.c` remain whole
release functions. The new register fixture covers SR26, SR31, custom SR2C
GPIO and the P4M800PRO simple SR2C bus, ACK/NACK, clock-stretch expiry,
frozen clock, checked transport failure, allocation cuts and bus cleanup.
The common server's I7/I8 view adaptations propagate failures rather than
accept a synthetic pin read as success. Production owner admission remains
open; this profile correction does not enable another family's probes.

No upstream file is modified. `upstream/` is the complete release extraction;
`xf86-video-openchrome-0.6.0.tar.bz2` is the exact release archive.
`SHA256SUMS` and `UPSTREAM.json` cover both. `ciuki/generate.py --check`
verifies that inventory and every generated C/header compilation view.

1. `ciuki/config.h`: freestanding native xddx profile, libpciaccess, package
   version 0.6.0. The standard C allocators name the shared X allocation heap,
   as other DDX ports do. The X server DRI extension is currently absent:
   HAVE_DRI and HAVE_UDEV remain undefined. Consequently the Makefile's
   conditional via_dri.c and via_xvmc.c are retained in the
   archive/extraction but not compiled. The common part of via_kms.c is
   compiled as described in item 10. This does **not** implement the
   required Mesa/VIA DRM handback or qualify the whole port.
2. Generated `via_driver.h`: `iga1_crtc_funcs` and `iga2_crtc_funcs` gain
   `extern`. The definitions remain in via_display.c. These declarations
   otherwise produce duplicate definitions under Clang's kernel profile.
3. Generated `via_vt1632.h` and `via_sii164.h`: the same `extern` correction
   for via_vt1632_funcs and via_sii164_funcs, whose definitions remain in
   their respective C files. No initializer or callback changes.
4. Generated `via_memcpy.c`: the i386 benchmark branch additionally requires
   `!CIUKI_NO_FPU`. Kernel and host builds of this port define that macro and
   select upstream's existing generic libc_YUV42X implementation. The Linux
   /proc/cpuinfo benchmark and MMX/SSE copy routines cannot run in the kernel
   profile, which preserves users' FPU state. No new copy algorithm is added.
5. Every C/header view without a listed patch is byte-for-byte the release.
   Views reside together so quoted includes find the three corrected headers.
   The pristine source inventory is never searched through a private server
   shim: all X server vocabulary comes from the shared xddx tree and the
   single xorg-server 1.7.7 import.
6. Build recipe: all 23 non-DRI C units from src/Makefile.am plus the common
   via_kms.c view, one shared xddx server source selection,
   release NDEBUG (no new panic/abort service), implicit function declarations
   are errors. GL constants use the already imported Mesa 7.11.2 header.
   No register sequence, mode table, panel code, DPMS or acceleration hook is
   replaced. `combine()` refuses missing server services and a missing port
   boundary. The normal kernel undefined-symbol allowlist is unchanged.

The shared service implementation and outstanding runtime obligations are
documented in `docs/design/openchrome-ddx-port.md` and the lane report.

The separate fx-viadrm DRI1 master compilation is documented below; it does
not change the non-DRI X server profile described in items 1 and 6.
7. Generated `via_regs.h`: VIASETREG/VIAGETREG retain their 32-bit width,
   offset and value but use shared MMIO_OUT32/MMIO_IN32. This is necessary
   for platform bounds and shared wait supervision; direct dereferences
   would bypass both and the host register model. VGA/CRTC programming
   continues through the original upstream vgaHW callbacks.
8. Generated `via_exa_h2.c` and `via_exa_h6.c`: construct modeMask with an
   unsigned 64-bit one and narrow to CARD32. The release's signed `1 << 32`
   at 32 bpp is undefined (and signed `1 << 31` would be undefined as well).
   The widened expression produces the intended 8-, 16- and 32-bit masks
   without changing a command or register. Host UBSan checks all depths.
9. Generated `via_rop.h`: cast the copy/pattern ROP byte to CARD32 before
   shifting it into bits 31:24. UBSan rejected the release's signed shift
   for GXcopy (0xCC/0xF0). The unsigned expression preserves those exact
   register bits. The model checks literal register values for both ROPs.
10. Generated `via_kms.c`: guard the libdrm include and modesetting functions
    with HAVE_DRI. Keep the release's common window-to-CRTC selection compiled
    without DRI, correcting its reversed `area = largest` to `largest = area`.
    The no-DRI profile explicitly returns FALSE from KMSCrtcInit, because
    this server has no KMS provider. This fixes the release Makefile's UMS
    unresolved references; it does not implement the excluded KMS path.
11. Generated `via_ums.c`: refuse a missing host/memory-controller catalogue
    function before UMA detection uses it. In particular, the KM400/P4M800
    branch otherwise dereferences a NULL bridge. Required functions match the
    original chipset switch. UMA bit decoding, aperture clamp and register
    sequences are unchanged; failed config reads are rejected by the shared
    checked transport before mapping/programming hardware. The source model
    covers twelve chipset cases, the P4M800 exception and mapping rollback.
12. Generated `via_memmgr.c`: reject unknown formats, zero dimensions/size,
    invalid alignment and overflowing pitch/size; check the returned surface
    BO before reading pitch. Keep format byte counts and pitch rounding.
    The native linear allocation converts byte alignment into pixel
    granularity (at least the release's 32 pixels), checks bpp/length, and
    widens the offset multiplication. Its private declaration in generated
    `via_driver.h` carries the added alignment argument. Refuse DRI allocations
    and manager/map requests when compiled without DRI; never return an empty
    successful object or claim an initialized absent DRI provider. Map
    checks NULL, zero size, absent VRAM and aperture bounds; repeat maps reuse
    an existing mapping, unmap is idempotent, and free unmaps before release.
13. Generated `via_ums.c`: in the native non-DRI profile, initialize the shared
    linear manager over the measured free interval so the driver's subsequent
    front/VQ/sync/cursor BOs can be allocated. Reject inconsistent bpp, pitch
    and intervals before arithmetic. The original DRI heap split is intact.
    Remove the duplicate sync BO allocation which overwrote/leaked the first
    handle. Null failed-init BOs and marker metadata; check the fallible clock
    range allocation before access. Generated `via_exa.c` clears VQ/sync BOs
    and marker metadata after release, permitting repeated cleanup/restart.
    EXA initialization checks its record before allocating the command buffer,
    frees the record if command-buffer allocation fails, and tears down the
    command buffer when shared EXA registration refuses the driver.
14. Generated `via_driver.c`: release VIARec if BIOS-record allocation fails;
    replace the unchecked cursor BO/registration block with private
    `ciuki/via_cursor.c` lifetime glue, declared in `ciuki/via_cursor.h`.
    This helper preserves the 64x64 ARGB flags and uses the original IGA
    callbacks. Any BO/map/registration failure unwinds all cursor BOs before
    software fallback. CLE266/KM400 hardware cursor setup explicitly refuses:
    the release supplies ARGB-only loaders for their 256-byte mono allocation;
    supplying their upstream mono path remains required for completion.
    CloseScreen calls the cursor cleanup helper and nulls the released front
    BO. No register programming is added. The helper adds one driver unit to
    the recipe; the 24 upstream UMS/common units are still compiled in full.
15. Generated `via_display.c`: both IGA ARGB uploads require a non-NULL image,
    private record, sufficiently large BO and successful mapping. Copy the
    fixed 64x64 CARD32 image rather than page-rounded BO padding; keep original
    BO clearing, IGA initialization and start-address register writes.
16. Generated `via_fp.c`: check both panel and temporary option allocations;
    free both on absent panel strap and allocation failure, and release the
    option table once its values have been read. The registered output owns
    the panel record through the original destroy callback. No panel mode,
    detection bit, timing or register sequence changes.
17. `ciuki/via_screen.{c,h}` and generated `via_driver.{c,h}`: native UMS
    resize stages the replacement BO, validates the root header, drains the
    original engine, and uses the shared CRTC service to call the release's
    mode callbacks. On failure restore dimensions/pitch/header and old modes.
    Restrict resize to active 2D and recheck the release's chipset-specific
    idle predicate after its void sync returns (MAXLOOP exhaustion alone is
    not an idle proof); a still busy engine latches timeout before publication.
    If any restore/access fails, retain the replacement in the private
    `resize_retained_bo` field and latch a fault; resize/CloseScreen refuse
    further release. This is retention, not an implemented owner recovery
    provider. The original DRI/KMS resize stays behind HAVE_DRI and unadmitted.
18. Generated `via_memmgr.c`: RGB888 pitch is aligned to complete pixels and
    the requested power-of-two byte alignment (a multiple of three times
    that alignment), with overflow checks before rounding. A 16-byte row
    alignment therefore gives a 48-byte pitch multiple. Generated ScreenInit
    derives displayWidth/Bpl from the actual front BO pitch. Other surface
    formats keep their original pitch calculation.
19. Generated `via_driver.c`: refuse native Shadow/Damage screens before any
    allocation; the shared server has no update provider. Reinstall the
    CreateScreenResources wrapper after a failed chained callback, validate
    root/front/shadow pointers, and restore the old root header on a refused
    header update or shadow registration. No synthetic successful shadow
    service, mode, panel, cursor or register sequence is added.
20. Generated `via_xv_overlay.c`: reject invalid FOURCC/dimensions, absent
    native XvMC/DRI and overflowing SW/HQV buffer sizes before allocation.
    Replace the planar floating `* 1.5` with the exact integer Y/Cr/Cb byte
    count for even dimensions. Check SW/HQV maps, unwind both unpublished BOs
    and restore surface metadata on setup failure. Reject an implicit live
    surface replacement; reuse requires matching format and dimensions.
    `ViaYUVFillBlack` counts bytes rather than writing a word for each byte;
    callers fill their complete BO, covering all 1/2/3 HQV buffers. Original
    32-byte pitches, plane offsets, black word, HQV registers and buffer counts
    are preserved. Clear freed BO pointers/plane metadata and VIDEO_SWOV_ON
    for idempotent destruction. If HQV address publication faults, keep both
    BOs and mark the private `xv_surface_quarantined` field; native screen
    resources/resize/close and surface destruction refuse release. Owner
    recovery, Xv dispatch, overlay wait/PIO transport and XvMC remain unadmitted.
21. Generated `via_xv_overlay.c` includes private `ciuki/via_overlay.h` in
    place of the release's direct volatile-pointer waits and register-buffer
    helpers. The original predicates, secondary HQV offset, W1C/retry bits,
    ordered register list and 100-word flush threshold are retained. Shared
    checked 32-bit MMIO replaces direct loads/stores. Private wait glue in
    `via_screen.c` checks every access/fault, bounds attempts and elapsed time
    even across retry writes, and refuses missing transport/clock/delay,
    away VTs and 3D borrows. Exhaustion latches timeout; a synthetic supervisor
    answer cannot authorize success. Unbounded HQV-idle/VBI loops become
    fallible waits, and all callers propagate failure. Register-buffer
    allocation is fallible, cursor indexing is validated and a failed flush
    stops immediately. Live SW/HQV BOs remain quarantined after faults.
22. Generated `via_xv.c` converts each video register struct assignment/read
    to shared 32-bit MMIO using the original struct offset, and saves the
    complete 256-byte register image through checked reads. A private
    `video_regs_valid` flag refuses missing/partial saves. Original restore
    order, including its repeated CSC2 writes and VT3314 V3-only branch,
    stays intact. Flip waits fail closed and PutImage propagates flip/update
    failures; native input bounds/formats and required copy callbacks are
    checked before BO or pixel access. A geometry/format replacement stops
    the old surface first. Reuse compares original allocation dimensions,
    which the release keeps separately from mutable clipped source extents.
    Allocation sets SURFACE_CREATED; ON is set only by the update path.
    A live surface cannot be freed without a successful hide.
23. Generated `via_driver.h` owns the native adaptor pointers per VIARec,
    rather than process-global arrays. The sole upstream adaptor/port count
    is compile-checked. Missing attribute atoms refuse setup. Port records, DevUnions and combined adaptor list
    allocations are fallible with balanced unpublished cleanup. Private
    `ciuki/via_xv_lifetime.h` uninitializes regions and clears freed pointers;
    repeated init/exit does not overwrite or reuse stale records. Exit/stop
    drain command-fire and require the original HQV idle/flip-clear
    predicates before releasing native surfaces, and retain all live
    records after a failed stop. The CPU register buffer is released on
    successful exit. These are native transport/lifetime adaptations; the
    shared Xv server still has no client dispatch, and no DRI/XvMC/DMA or
    production owner-stop provider is manufactured or qualified.
24. Generated `via_exa.c` includes private `ciuki/via_accel.h` for checked
    engine completion and PCI batch transport. Engine sync preserves the
    release's chipset-specific queue-then-busy read order and busy masks;
    a shared 500 ms deadline and one-million-read bound stop polling even
    with a stalled clock or an unlisted wait. Every MMIO result checks the
    shared fault before accepting completion. Marker waits retain the
    unsigned `1 << 24` rollover predicate, validate mapped sync-BO storage,
    reload through a volatile word and bound both time and iterations.
    Completion is not a generation-checked DRM/DMA stop proof. AGP/DRI and
    EXA 3D handoff remain unadmitted. No register sequence is invented.
25. The same private helper validates complete header-1/header-2 PCI batches
    before publishing any write, preserving the release's vertex-data header
    exception and valid register/selector/payload order. Truncated packets,
    out-of-range CPU cursors and unknown headers fail closed. Original
    pre-command wait positions use checked idle without the 3D busy bits.
    A failed write/wait stops immediately and discards the CPU batch while
    retaining its allocation and GPU BOs. This is not a DRM verifier.
26. Generated `via_driver.h` adds private `accel_quarantined`; engine/marker/
    packet/access failures latch it. Generated `via_exa.c` refuses failed
    teardown and repeated/live EXA init; generated `via_ums.c` refuses
    replacing live VQ/sync BOs or reinitializing a quarantined generation.
    `via_screen.c` respects this quarantine in screen/video operations and
    latches it after a failed resize idle postcondition. Clearing the shared
    fault cannot release/reuse the retained resources. No production
    stop/restore recovery provider is supplied or claimed.
27. Generated native `via_driver.c` CloseScreen rechecks the shared fault and
    private quarantine after video exit, acceleration exit and VT restore.
    Failed void callbacks cannot fall through to releasing front/cursor BOs
    and mappings. `viaNativeScreenReady` also refuses foreign VT/3D state
    before screen-resource or CloseScreen access. These local failure guards
    preserve the release's successful teardown order and do not implement
    the missing production owner stop/restore provider.

28. Round 8 `via_exa.c` drains/detaches the shared EXA record after the
    checked engine idle and before releasing command/VQ/sync BO storage.
    Failed pending WaitMarker retains the record and all engine backing and
    latches private quarantine. The native server adds a pending wait to
    exaDriverFini (a no-op upstream); the release's sync-BO-first order is
    unsafe with that addition. No marker/register sequence changes.
    Private `viaNativeHandoffIdle` exposes the same checked full-engine idle
    predicate for future `idle_2d` boundary wiring. It refuses a foreign
    screen/state and does not register supported_3d or admit the port.

29. fx-viadrm Round 2 separately compiles the complete, unchanged release
    `upstream/src/via_dri.c` in
    `src/kernel/drivers/video/unichrome/via_drm/ddx.c`, with HAVE_DRI and the
    shared Xorg 1.7.7 headers. The wrapper binds its libdrm command, IRQ,
    AGP allocation/binding/map calls to the same UNICHROM.CKM master and
    shared kernel platform. It redirects logging/errno and allocators at
    the include boundary. It initializes the original VIARec/DRIInfoRec
    with measured framebuffer bounds and calls the release's kernel,
    IRQ and ring initialization/cleanup functions. The release's 32 MiB
    AGP allocation includes its final 2 MiB ring; its public map excludes
    that ring. The copied DRM service supplies client admission instead
    of invoking X protocol/GLX screen registration. All source functions
    are compiled; the relocatable link retains the master call graph and
    localizes every symbol except `uc_via_master_*`. Host tests audit
    external symbols against the VIA module, full family and Mesa library.
    No release source or register sequence is modified. The shared header
    additions `xf86Priv.h` and the two EXT GLX visual aliases resolve server
    vocabulary once in xddx. This does not activate the separate X video
    DRI/XvMC frontend; libchromeXvMC is conditional on that frontend's use.

30. fx-chromeops Round 2 continuation imports the complete MIT/X11
    `release_0_2_903` `src/via_cursor.c`, revision
    `5063876175292aa25b2fda2b38b494fe28a0ad32`, from
    <https://github.com/X11Libre/xf86-video-openchrome/blob/5063876175292aa25b2fda2b38b494fe28a0ad32/src/via_cursor.c>.
    Pristine source is `supplemental/0.2.903/via_cursor.c`, SHA-256
    `4e6fa757745d4684037806a079814f023683d540ff2f953f0dd4f2ae02395508`.
    `ciuki/mono_view.py` authenticates it and generates the complete
    `via_cursor_mono.c` with private names and records. Replace the old
    untracked top-of-VRAM reservation with one 4 KiB BO; preserve all
    original register sequences and image formats. The 256-byte upload
    and 4 KiB VT snapshot have distinct extents. Check ownership, mappings,
    allocation and every register access. Failed operations retain BO,
    record and saved image under the existing private VT quarantine.
    `via_cursor.c` supplies lifetime glue and typed panel metadata;
    `via_fp.c` derives it only from its actual active LVDS output and mode.
    The position/scaling arithmetic remains the old source's algorithm.
    The complete 0.6.0 VT callbacks save the mono cursor after video save
    and restore it before video restore, matching the same 0.2.903
    revision's `via_driver.c`. No cursor code includes another `.c` file;
    the target all-object link/nm audit checks its exports before collection.
31. Cast the H2/H6 MarkSync fixed-colour ROP to CARD32 before shifting
    by 24, preserving `0xf0000000` without signed-shift undefined
    behaviour. The register-model fixture now invokes the actual marker
    routines at ordinary and wrapping counters. H2 emits markerOffset;
    H6 emits curMarker rounded to eight bytes, outside that marker BO at
    the checked counters.
    This is explicit negative qualification. No local correction or AGP
    completion claim is introduced; complete H6 AGP admission stays open.
    The immutable 0.6.403 candidate
    `9721ba4664902dc3a5f3cc0f142195dbab57b925/src/via_exa_h6.c`
    (<https://github.com/X11Libre/xf86-video-openchrome/blob/9721ba4664902dc3a5f3cc0f142195dbab57b925/src/via_exa_h6.c>),
    SHA-256 `ff7e12cbef43af9d6becbd6eb26b6ee4ef5fc5d58c85755244928bef8dcd203b`,
    retains that destination. The same revision's `src/via_ums.c`
    (<https://github.com/X11Libre/xf86-video-openchrome/blob/9721ba4664902dc3a5f3cc0f142195dbab57b925/src/via_ums.c>),
    SHA-256 `c29c23917d4b4062dc716c32e9870fc66c6b9a2b5e4c4b0afa239d0aff2f6f07`,
    contains initialization but no complete hang/DMA/display/client restore
    transaction. Neither research candidate is imported into runtime code.
32. `via_memmgr.c` retains the complete 0.6.0 allocation/map/free paths.
    Paired private `xddx_services.vram_claim/vram_release` callbacks authorize
    the exact selected VRAM interval before publication/retirement. A refused
    unpublished UMS claim frees its original linear record; a refused live
    release retains the BO and latches the checked fault. This prevents a
    later Xv BO from overlapping the existing 3D heap. Ports without either
    callback retain their prior allocator behavior; a half provider refuses.
    `via_screen.c` supplies only this authorization, with no device sequence.
    The kernel `unichrome/ddx.c` adapter supplies registry/VMM/VGA/PCI/clock
    services under the existing owner's generation and presenter. The normal
    UNICHROM.CKM recipe now imports `chrome_port_*` from the DDX on the one
    kernel server. Drawing/cursor/DPMS dispatch uses original callbacks.
    The native Copy activation probe restores saved pixels after completion;
    depth-24 Solid still refuses as upstream and uses common software fallback.
    This is operational 2D nomination. Full DRI1/XvMC, rotation, hang recovery
    and complete same-owner WGL/DOS qualification are separate open obligations.
    Repeated vgaHW font-window mappings borrow the exact retained live VGA
    lease; they never create a second claim. The actual kernel fixture checks
    alias reuse, required VMM-map failure rollback and upstream VGA fallback.

33. Round 2 checked DRI offscreen continuation compiles the complete generated
    `src/via_dri.c`, including its original `viaDRIFBMemcpy`,
    `viaDRIOffscreenSave`, `viaDRIOffscreenRestore` and
    `VIADRIRingBufferCleanup` bodies. It supersedes item 29's pristine-source
    include at the master wrapper; the release archive/extraction stay intact.
    The private master includes this same generated view and uses its generated
    VIARec, retaining only its existing `uc_via_master_*` boundary. No second
    master or successful DRI1/XvMC screen provider is introduced.

    Correct the restore address to the same 16-byte alignment used by save.
    Track snapshot BO identity, byte extent and offset; refuse changed backing,
    duplicate snapshots, invalid extents and failed maps/allocations. Successful
    DMA save now balances its BO map. A failed transfer retains the snapshot and
    mapped BO and latches private VT quarantine instead of falling through to a
    CPU copy while DMA can still own the memory. Retry preserves both original
    DMA_BLIT/BLIT_SYNC loops and commands, adding a shared 500 ms transaction
    budget and 4096-iteration bound, including frozen clocks. Check before and
    after each command, so a late successful answer cannot hide an overrun.
    Retain ring-active
    metadata when STOP fails; a void return is not a stop proof. Original VT
    callbacks check the fault after DRI stop/save/restore and before unlocking
    or firmware restore; absent SAREA refuses before ctxOwner access.

    `via_dri_lifetime.h` is checked platform lifetime glue, with no register
    algorithm. `openchrome_dri_offscreen_test.c` runs the whole functions on
    the actual existing VIA master/Linux module and independent DMA model:
    16 alignment residues, CPU/DMA, guards, balanced maps, allocation/map/BO
    cuts, both retry bounds, uncertain completion retention and ring stop
    refusal. Fixture-only disposal follows real module drain and never lifts
    production quarantine. Target compilation covers the full HAVE_DRI
    via_dri/via_driver views; nm checks coexistence with the included-source
    master. Complete DRI1/XvMC screen/VT qualification remains open.

34. Round 2 DMA-backing/close continuation keeps those whole 0.6.0 functions.
    DMA offscreen snapshots now use paired native `dma_alloc`/`dma_free`
    callbacks, through the existing VIA platform's actual pinned runs and bus
    resolver. Record DMA/CPU provenance and exact allocation extent. A failed
    map or final release retains a DMA allocation when its provider refuses
    release; clearing a fault never makes the retained image disposable.
    CPU-only snapshots keep the original allocator. Missing DMA backing is a
    checked refusal, never an ordinary-heap success. The kernel checks the
    captured generation, outstanding pins/staging, loss and failed unpin;
    live DDX runs prevent master retirement. Normal master frees cannot retire
    a DDX-owned run.

    Actual HAVE_DRI EnterVT/LeaveVT/CloseScreen now validate the real DRI
    screen/context/SAREA before any mode/video/engine traffic. The single
    shared server still refuses absent DRI1 screen services. CloseScreen's
    checked guards also apply with HAVE_DRI; run its whole DRI LeaveVT before
    freeing the acceleration storage that LeaveVT uses. The missing-provider
    fixture selects complete actual functions from the generated view, with
    no successful replacement screen/lock/SAREA callback. This is negative
    lifetime evidence, not successful complete DRI initialization or handback.

    Compile the complete conditional `via_xvmc.c`, using the pinned server's
    complete `xf86xvpriv.h` and existing XvMC protocol constants. Remove only
    its unused dristruct.h include in the generated view. No native XvMC
    resource/decoder frontend is invented or admitted by this source audit.
    The conditional KMS unit's strdup uses the existing native xstrdup
    allocator; target compilation is not KMS runtime admission.
## fx-chromeops: complete shared XvMC server dependency

No additional VIA register/decoder implementation is substituted. Shared
xorg-server 1.7.7 whole `Xext/xvmc.c`, `xf86xvmc.c` and DIX records now run
on the native resource database and copied extension dispatcher. Pinned
videoproto 2.3.2 supplies complete protocol headers. Shared PATCHES MC1-MC3
document native owner authority, resource/reply transactions and screen
rollback. The VIA DRI1 provider, checked actual XvMC callbacks and secure
libchromeXvMC frontend remain unconnected; no raw client MMIO is admitted.

## fx-chromeops: existing-master native libdrm transport

No additional OpenChrome source transformation. The master wrapper lends
its already-open VIA module file and exact SAREA to the single shared
libdrm core. Its private transport pins that master across descriptors and
views, checks the owner's generation for operations/retirement, and returns
errors for absent core/context/frontend services. Actual module descriptors
validate native command type/size/input direction, preserving the release's
CommandWrite IOWR initializers and WriteRead IOW DMA_BLIT sync result.
The host fixture uses actual libdrm/module/ring/IRQ/DMA functions; it never
substitutes successful DRIScreenInit, context or decoder callbacks.

Additional rotation research pins are recorded in UPSTREAM.json: immutable
`e3b0eb8c41e6aefd7cde2d9fa726e2ead433a2fc/src/via_display.c`
has no CRTC shadow/rotation implementation; `release_0_2_903/src/via_shadow.c`
also disables its 24-bpp rotating function. Neither is imported as a device
implementation or substituted for the required CRTC BO/scanout path.

## fx-chromeops: existing-master DRI1 screen and actual VT (34)

Keep the complete 0.6.0 DRI unit and real lifecycle callbacks. Use the
upstream kernel-swap personality for the native synchronous copied ioctl
owner. The existing master has already executed this unit's actual
kernel/AGP/map/IRQ/ring initialization. A checked transport attachment lends
those exact results to the DDX VIARec; it does not initialize another
module/master, clear its SAREA, restart a live ring or give away its AGP
allocation. Only a sole-module-file generation with an existing borrowed
server context can attach. A borrowed AGP view stays with the original
master through DDX CloseScreen; the original master performs its teardown.

Linux returns absolute VRAM allocation offsets. Preserve those offsets for
a nonzero native heap instead of subtracting FBFreeStart before mapping the
full aperture. Check actual native GLX registration and release its copied
input pointer vector. Check FinishScreenInit/offscreen allocation. Close
frees a retained, completed DMA snapshot before its BO, uninstalls the IRQ
while the descriptor is live, then closes the DRI screen before destroying
its info. Failed screen cleanup retains its info. This supersedes the older
missing-screen-only evidence; it does not claim a secure XvMC frontend or
complete kernel/WGL/DOS integration. Actual DDX DRI1 screen/finish and
EnterVT/LeaveVT/CloseScreen are host-tested against the existing master and
whole module, including original IGA2 save/restore and real DMA snapshots.

For a borrowed master, FinishScreenInit keeps the already installed IRQ
instead of attempting to install it a second time. Correct the release's
inverted libdrm IRQ-uninstall result check, clear the installed flag only
on success, and quarantine a failed stop before freeing the DRI info.
The outer actual CloseScreen also checks that result before invoking its
lower close callback. The host fixture includes an IRQ-enabled positive
profile and a refused-uninstall retention cut; its final forced disposal
uses an independent real module stop and is not a production recovery API.

## fx-chromeops: canonical borrowed DRI master and scanout (35)

Compile the complete DRI1 and XvMC server units in the canonical port.
The kernel lends its one actual master/transport before PreInit. For this
composition the master defers IRQ/ring initialization to the original DDX
FinishScreenInit, after the original VT snapshot. Keep an already installed
borrowed IRQ; install a deferred one through the original function.
The master consults actual ring state during final cleanup.

The first native DRI1 screen front BO borrows the exact active fbdev lease
at offset zero instead of taking pixels from the offscreen DRM heap. Every
other DDX VRAM allocation uses the complete release allocator, then claims
its exact registry extent before publication. A claim refusal releases only
that unpublished allocation. BO records retain the allocation/lease kind;
free checks lease release and actual allocator failure before dropping the
record. No address translation or hardware register sequence is invented.
DRI BO free proves engine idle before returning its allocator storage, then
releases its VRAM lease. A refused allocator free keeps both; a refused
lease release records that the allocator was already freed, so retry cannot
free its handle twice. Such retained records cannot be mapped. Failure
latches the private VT quarantine. The canonical fixture injects both cuts;
its forced disposal after an independent module stop is not recovery.

Live native client files/pins/staging refuse screen retirement before VT,
video, EXA or map teardown, with a retryable busy result. Generation/loss
errors retain backing. The screen's borrowed descriptors retain the master
after last-client close; display teardown closes DDX first, unbinds its
transport, then stops the original master and releases platform mappings.
The complete original uevent init/fini functions are common to UMS and DRI
compilation. The Linux v6.1.100 VIA module has no KMS ioctl provider, so its
runtime composition retains the existing UMS common-selector/missing-KMS
personality in `via_kms_ums.c`. The full KMS unit is separately compiled and
audited, without inventing KMS services.

The combined host fixture keeps the real Mesa module's libdrm personality
separate from the kernel server's personality, as production does. Its
boundary localizes the complete Mesa library and retains ASan's common ELF
registration guard, preventing double registration of one globals section.
No sanitizer check is disabled by the test. The complete XvMC client and
its secure decoder/copied-command boundary remain independent obligations.

## fx-chromeops: actual XvMC resource callbacks (36)

The complete original `via_xvmc.c` remains the device/server implementation.
Use the pinned 1.7.7 callback's `CARD32 **` reply type in all declarations and
definitions instead of calling signed-pointer functions through casts
(UBSan function-type failure). Wire layout and original reply values do not
change. Initialize all counters per generation and commit a port index only
after both context allocations succeed. Bound it by the actual SAREA array.
A refused surface map unwinds the unpublished BO and reply; a refused BO
release retains its private record in the quarantined generation.

Install adaptor wrappers after all per-port allocations complete. Every port
captures the original adaptor functions, so the second port cannot capture
the interceptor and recurse. Roll back earlier port allocations on failure,
propagate the result from viaSetupAdaptors, and clear/free private pointers
on cleanup and unpublished-adaptor rollback. Surface/subpicture destruction
retains its BO/private record if the real allocator refuses release.

`via_eng_regs.h` routes MPEG reads/writes through the same checked MMIO
provider as the other register macros. `via_ums.c` defines MpegMapBase as
MapBase+0xc00, so addresses, widths and order are unchanged. Both original
compose-fire waits use the existing bounded video helper with the same
predicate, and PutImage propagates display-lock refusal. Cleanup checks
resource retirement and MPEG transport, removes its framebuffer-map name
instead of the pre-existing register-map name, and returns the shared XvMC
binding after the actual close wrappers have retired it.

The canonical DDX/master/Mesa fixture explicitly binds the shared XvMC
resource service in the host model, then calls the whole real VIA init and
protocol callbacks. It exercises three generations, multi-port interceptors,
each interceptor allocation cut, surface allocator/map refusal, original
YUV black fill, subpicture compose disable, child retention, foreign-client
refusal and raw client MMIO/framebuffer-map refusal. This is server-resource
evidence. The full `src/xvmc/viaXvMC.c`, `viaLowLevel.c` and
`viaLowLevelPro.c` secure decoder transport is still unconnected. Production
XvMC is not advertised, and no decode, hang recovery or WGL/DOS qualification
is inferred from these callbacks.

## 37. XvMC retirement and full-size canonical Mesa continuation

The original 0.6.0 device destructors and register sequences stay unchanged
in this continuation. Shared pinned X.Org 1.7.7 MC4 runs those callbacks
inside its existing native resource guard before DIX unlinks names. A compose
timeout or BO-release failure retains children, context references and the
closing client identity. Completed child cleanup is not repeated if final
context retirement subsequently fails. The established per-port stop proof
checks private VIA quarantine after generic transport-fault clearing.
Actual VIA fixture cleanup now retries the original callbacks after an
independent module stop, instead of manually freeing their private records.
That fixture-only disposal is not a production recovery path.

The canonical existing-master/Mesa fixture now uses complete 640x480 client
layouts at RGB565/Z16 and XRGB8888/Z24, with the production owner's maximal
remaining-heap texture plan and final guard. Actual Mesa drawing and swap,
live-client DRI/VT/ring/SAREA, busy close and three reverse generations run
at each depth. Source versions and all pristine hashes are unchanged. This
does not supply the secure XvMC decoder frontend, CRTC rotation scanout,
no-mode-change hang recovery or the combined WGL/DOS fixture.

The further `openchrome_wgl_{client,backend,kernel_test}.c` fixture composes
the actual WGL frontend/Mesa library and kernel copied dispatcher,
unichrome_mesa_drm_driver and presenter with the canonical DDX/master. The
native HC baseline encoder/restoration and one-pixel check are the complete
production functions, compiled once through the backend fixture. It checks
fullscreen/window pixels from known private-plane backing, pixel-checked
native Copy, live-client VT, busy close and three generations at 16/32 bpp.
Prequalified-device and authority inputs are modeled; no 3D raster/board
qualification follows. The DOS broker remains outside this composition.
The helper audits client inputs, included backend and main objects with nm
before collection. TinyGL owns the sole renderer.c definition. Restore
assertions after TinyGL's NDEBUG header so fixture setup executes. No
production WGL, DRM or device sequence changes are introduced by this test.

## DOS composition continuation (host evidence only)

The canonical WGL fixture now links production `core/display.c`,
`drivers/fbdev.c`, `vm/biosvm.c`, the existing VESA DDX (xf86-video-vesa
2.3.0 with the shared pinned X.Org VBE helpers), and one production
`core/registry.c`. Reused harness BIOS/registry fakes are redirected at
their function boundaries, not substituted for the included production
services. The display change invokes the real OpenChrome accel_ops stop.
Live WGL clients refuse before firmware; closed-client DOS mode 13h takes
VGA exclusively, conflicts with native restart, returns through actual
firmware readback and publishes a new framebuffer generation. The next
DDX/WGL generation renders again. Both depths run three cycles and retain
the original system reservations. CPU, scheduler and BIOS execution remain
models. No live-context DOS preservation, option-ROM or board qualification
is inferred. Pre-collection nm checks cover broker/VESA, native kernel and
client library compositions; independent harness mocks use private symbols.

No upstream source bytes/version or production device logic changes. The
H6 audit adds refusal fixtures for VX800/855/900, whose IDs are absent from
Linux v6.1.100's actual via PCI table. Neither these negative fixtures nor
the existing corrected H6 marker register model establishes H6 AGP/IRQ.
Secure XvMC client, complete upstream rotation and hang recovery stay open.

## 38. Authenticated XvMC copied storage and complete upstream waits

`ciuki/via_xvmc_copy.h` is native storage glue included after the complete
generated `via_xvmc.c`. It calls that release's unchanged `size_yuv420` /
`size_xx44`, BO map/unmap and resource records. The shared XvMC service
resolves the actual active client's typed child on the supplied screen,
proves owner idle, and excludes resource mutation/reentry while the callback
copies its checked logical interval. Missing backing, unclaimed/retired BOs,
allocator padding and wrong clients/screens/types refuse. A full CPU memory
barrier completes uploads/readback before later device access through the
potentially WC framebuffer alias (Linux device-io WC ordering and GCC
__sync_synchronize contracts; linked in the design). Target compilation
must emit a supported integer barrier, with no external helper or FPU/SIMD.
No device pointer
is returned. Copy buffers belong to the trusted kernel transport; this is
not a new public ABI or an implementation of client mmap.

`ciuki/xvmc_sync_view.py` selects complete 0.6.0 `viaLowLevel.c` functions
`viaMpegGetStatus`, `viaMpegIsBusy`, `syncMpeg` and `syncVideo`, and the active
`syncVideo` from `viaLowLevelPro.c` (its alternative is disabled upstream).
The MPEG functions are checked byte-identical between both libraries. Exact
original constants come from their source and `viaLowLevel.h`. Namespace
the functions/constants, project their used private record fields, route
raw reads through checked MMIO and replace wall-clock sleep polling with
monotonic bounded polling. Keep original status/error masks and normal/Pro
register selection. The 50 ms release deadlines also have a 50,000-iteration
cap and final fault/deadline check, so a stopped clock, late idle or synthetic
loop exit cannot establish safety. Errors retain backing and latch existing
VT quarantine. No device write, packet encoder or reset is replaced.

Source commit/tag, URLs and complete hashes are in UPSTREAM.json and the
design. Original archive/extraction bytes remain unchanged. The target and
canonical host composition inspect external symbols with nm before object
collection; the included storage view introduces one private definition.
Tests cover both desktop depths, actual client/DIX/BO lifetimes, read/write
guard bytes and logical end boundaries, normal/Pro offsets, decoder errors,
busy HQV/MPEG, failed reads/maps, late deadlines, frozen clocks and failure
retention. This closes only the copied-storage prerequisite; complete
decoder frontend, upstream rotation/recovery and positive H6 remain open.

## 39. Whole MPEG encoders and native synchronous frame

`ciuki/xvmc_packets_view.py` selects complete 0.6.0 functions from
`src/xvmc/viaLowLevel.c` and `viaLowLevelPro.c`: `viaMpegSetSurfaceStride`,
`viaMpegSetFB`, `viaMpegBeginPicture`, `viaMpegReset`, `viaMpegWriteSlice`,
and Pro `finish_header_agp` with its original header-5/6 framing macros.
Keep the 8192-word buffer and original batch boundaries, reference-register
differences, quantizer loads and slice padding. Private projected records
carry only fields these complete functions use. All selected definitions
are static and namespaced. Checked emit/flush guards stop a poisoned batch
after a refused copied submission, including a flush inside a large slice.
Pro mode is an unsigned bit pattern; widen quantizer byte shifts before
bit 31. Replace unaligned/full-tail word loads with bounded little-endian
byte reads; preserve exact valid bytes and padding. No register sequence
is redrawn. Scalar arithmetic/field validation precedes buffer mutation.

Native resource validation rejects an encoded macroblock height that would
overlap the original V/U layout, independently of page-rounded allocation
padding. P/B pictures require the corresponding owned references. The whole
generated BeginSurface function replaces only the two unused-reference
framebuffer-zero operands with the validated target planes for I pictures;
its original control flow/register order remains. No client can name an
unowned framebuffer-zero reference through this private binding.

From the same release's `viaXvMC.c`, keep the complete `defaultQMatrices`,
`XvMCBeginSurface`, both `XvMCPutSlice` functions, `XvMCFlushSurface`,
`XvMCSyncSurface` and three plane-offset helpers. `ciuki/via_xvmc_decode.h`
binds these to actual typed target/past/future resources under one native
presenter transaction. Their original CPU/decoder locks borrow this enclosing
native exclusion; native calls own a complete synchronous frame rather than
retaining decoder ownership across requests. The original context-creation
`useAGP` result is stored on the private context. Batches go through actual
shared libdrm/master/module; original wait flags are honored between split
slices. Fences use the existing original EXA sync BO after preceding copied
batches; decoder/HQV completion still uses the original complete waits.
Refusal, stale ownership and bounded retry/deadline failure retain every
DIX/BO/client and private quarantine. Packet CPU storage retires after the
module has consumed its copied batch, independently of GPU BO retirement.

The host oracle checks literal normal/Pro reset, references, matrices,
framing, slice bytes/padding, unaligned exact-end reads, buffer boundaries,
failed submissions, OOM and reentry. The canonical model exercises actual
resource IDs, original frontend functions and module packets. It models
register/status transport, not MPEG decoded pixels or production recovery.
Pre-collection nm and the canonical i686 no-FPU/SIMD audit cover the new
definitions. This is not the complete Xlib frontend, drawable/XVideo
application transport or both full low-level libraries. Those remain open.

UPSTREAM records also identify two research-only candidates: OpenChrome
drm-next-6.9 (legacy command handlers are `drm_invalid_op`) and the separate
VX900 `rxrbln/via-chrome9` kernel/Gallium/UAPI tree. Exact immutable file
hashes are recorded; no code from either is imported into runtime. Its
rotation refusal, init-only 2D reset and reboot retention do not provide the
missing whole-client hang recovery. No H6 positive tier is inferred.

## 40. Native subpicture clear and composition (fx-chromefin Part 2)

`ciuki/xvmc_subpicture_view.py` selects complete `findOverlap`,
`XvMCClearSubpicture` and `XvMCCompositeSubpicture` definitions from the
retained 0.6.0 `src/xvmc/viaXvMC.c`. Preserve its clipping, byte copies,
clear call and synchronization order. Namespace all definitions privately;
retain the original MIT notice. Correct only its negative-coordinate unsigned
comparison, widen clipped short intermediates and initialize clear's dummy
source coordinates before adjustment. These are native bounds/UB corrections.

Both complete `viaBlit` definitions now join the normal/Pro packet views.
Import their original register/mask constants and widen the signed ROP shifts
to CARD32. The original eight-bit clear is emitted through the actual existing
master's copied PCI/AGP transport. No substitute register sequence or CPU fill
is used. The native boundary synchronously drains original packet/fence/wait
operations; failed submissions retain BO/DIX/client state and quarantine.

`ciuki/via_xvmc_subpicture.h` projects temporary private client records onto
the actual typed child's BO under the existing native guard. Shared backing
validation with Copy checks the real claim, domain, allocator state and logical
extent. Original context pitch is used even for a smaller subpicture. Composite
validates the complete staged image extent, pitch, offset and IA44/AI44 format
before hardware access, and maps only the owned BO until return. A full WC
barrier completes CPU writes. Original CPU mutex operations borrow the
enclosing resource/presenter exclusion; original hardware waits remain real.

The host oracle checks normal PCI and Pro AGP packet registers, then exact
pixels for clear and composite in the canonical existing-master fixture.
Negative clips, both short extremes, zero/outside rectangles, exact-end padded
sources, smaller AI44 children, allocator/map/identity/generation failures and
wait/submission retention are covered. The physical register model now routes
actual PCI writes and executed AGP packets through the same independent H2
side effect, with the original 8/16/32-bit mode decoding. No MPEG decoding,
hardware board qualification, complete application frontend, rotation, hang
recovery or positive H6 qualification is claimed by this extension.

## 41. Native palette, blend and status (fx-chromefin Part 3)

Extend the generated whole 0.6.0 client views with `XvMCSetSubpicturePalette`,
`XvMCBlendSubpicture`, `XvMCBlendSubpicture2`, `XvMCSyncSurface`,
`XvMCSyncSubpicture`, `XvMCFlushSubpicture`, both status functions and their
original plane-offset helpers. Preserve original YUV palette packing,
deferred Blend association and Blend2 YV12/NV12 plane copies. Widen palette
bytes before shifting into bit 31. Correct Blend2's height comparison to
compare source with target, rather than source with itself. No clipping,
palette conversion or pixel-blending algorithm is recreated.

Generate both complete `viaVideoSubPictureLocked` functions and the normal
library's complete `pciCommand`. The normal private PCI buffer preserves the
original header-1 words; the Pro buffer preserves counted header-6 data and
the original secondary HQV offsets. Required Pro DMA synchronization reaches
the existing checked owner/ring/decoder/HQV waits, never an empty callback.
The normal video buffer retains its original PCICMD choice even when the
context's decoder uses AGP; private batch metadata carries that distinction.
Keep wait flags on an empty PCI flush so a pending MPEG batch still receives
its original wait. Failed submission/idle poisons the packet object. All
selected definitions remain static/namespaced; pristine release bytes and
hashes stay unchanged. Exact URLs, hashes and functions are in UPSTREAM.json.

Private native calls borrow only authenticated typed children from a common
original context under the shared DIX/presenter exclusion. Validate the real
BO/lease/domain/logical layout before supplying device operands. Palette
input is exactly 48 staged bytes; successful operations retain the original
16 encoded words. Status reads the actual existing SAREA, and publishes output
only after the shared post-operation authority check. Native decode/blend
calls complete synchronously, so there is no outstanding per-call decoder
render list to synthesize. Full rendering/error/quarantine behavior remains
with the existing decoder path.

Blend associations persist as typed DIX names, never temporary client-record
pointers. Original successful child retirement clears references before a name
can be reused; failed BO retirement preserves the association and resource.
Copied batches, original EXA fences and complete MPEG/HQV waits finish before
temporary CPU records retire. Failures retain DIX/BO/client backing and private
VT quarantine, including after clearing the shared fault. This does not
implement PutSurface or expose a complete callable application frontend.

Host fixtures compare literal palette/control/address register words, normal
and Pro framing, all copied YV12/NV12 plane bytes, guard bytes, IA44/AI44,
non-display/display status, deferred associations, resource-name reuse,
wrong/foreign/common-parent refusals, OOM, reentry and submission/idle failure.
The common server and composed module/DDX/Mesa tests retain their pre-collection
nm audits. No MPEG decoding or real-board/reset/rotation/H6 claim follows.

Retirement also generates both complete original `viaVideoSubPictureOffLocked`
functions from those same files. The Pro client uses the secondary HQV bank;
the release DDX destructor only clears the primary bank. Before its original
SAREA/name/BO transaction, drain actual MPEG/HQV and check whether the owned
BO is selected in the hardware's original control/address registers. If it
is, submit the complete original normal/Pro disable, finish its real fence
and waits, and require checked disable readback before BO release. An
unselected child's destruction does not disable another child's overlay.
Read, submit, wait, allocation and readback failure retain DIX/BO/client state
and quarantine before a void callback can be accepted as completed.

The original XVideo display-lock path uses the same whole global disable
before changing SAREA; correct its `> 0` port test to include the first port
and validate the array bound. Original CPU/hardware locks borrow the enclosing
native owner guard. The copied-batch reader admits only these original fixed
registers through checked owner MMIO and excludes packet reentry/destruction.
Register addresses/masks used by the ownership query are generated from the
original constants; no hand-authored disable sequence is introduced. Host
fixtures cover active and foreign BO selection, both banks, global disable,
readback, read/submission failure, name retention and retry after an explicit
fixture-only independent stop. This is native retirement, not a complete
PutSurface/XVideo application frontend or production hang recovery.

The canonical fixture routes both primary and secondary subpicture-register
MMIO reads/writes through the same module register model that executes PCI
and AGP packets. A prior shadow-only read returned stale zero while the
packet model still had the BO enabled; the independent global-disable
readback assertion exposed this model mismatch. Oracles still compare actual
encoded words and selected/disabled state; no completion answer is synthesized.

## 42. Whole native presentation and context attributes (fx-chromefin Part 4)

Keep the complete OpenChrome 0.6.0 definitions `updateXVOverlay`,
`XvMCPutSurface`, `XvMCHideSurface`, `XvMCQueryAttributes`, `XvMCSetAttribute`
and `XvMCGetAttribute` from immutable revision
[`5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaXvMC.c`](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/xvmc/viaXvMC.c).
SHA-256 `f82e5da01084d2781b1464dae89dd6060c6ca2a13b356054e97500b379a8c8c3`.
Generate a namespaced view, preserving the original overlay update/flip,
SAREA, attribute selection and synchronization order. Use the complete normal
and Pro `viaVideoSetSWFLipLocked` and `viaVideoSWFlipLocked` functions from
the same release: `viaLowLevel.c` SHA-256
`c10859c7d25e02aeff42d957e834c57b0b0936c7f35eda3b900bd5790e1ea3d0`;
`viaLowLevelPro.c` SHA-256
`c7b1760014dea1b78667147d630976e5c8c16ac436a7316f9c44940fa493a937`.
Pro also retains whole `initHQVShadow`, `setHQVDeblocking`,
`setHQVStartAddress`, `setHQVDeinterlacing`, `setHQVTripleBuffer` and
`uploadHQVShadow`, and the original shadow/region macros. Original notices
and pristine bytes remain unchanged. Exact URLs/functions are in UPSTREAM.

The original process-global HQV shadow belongs to each native packet encoder;
no pointer survives destruction. Widen signed `19 << 27` and `0x0C << 28`
to CARD32 before shifting, preserving all bits. Normal and Pro retain their
different register banks, plane order, field/progressive handling, triple
buffer/deblock settings, PCI/AGP transport and real MPEG/HQV wait edges.
Neither packet acceptance nor modeled completion proves decoded pixels.

The native adapter resolves the original surface and its associated
subpicture atomically under one DIX parent, validates their actual BO/claim
and extent, and lends the current tracked screen pixmap/clip to the shared
XVideo service. Xlib image/GC/drawable-cache operations become ephemeral
borrowed native records over those checked services. A fresh clip has no
reusable Xlib drawable stamp; request an original overlay update each call.
Every drawable lookup checks authority and the original 500 ms transaction
budget, with an independent 50,000-lookup bound if the clock freezes. No
application pointer or raw hardware map enters this private interface.

Original CPU/hardware locks borrow the enclosing guard. Context attributes,
regions and last-display scalar state are stored in the actual context
private; no temporary image/pixmap/GC pointer is retained. The original
BeginSurface progressive flag is committed with its completed native frame.
Initialize context attributes from the original server reply. Descriptors
come from the actual registered adaptor and matching atoms. Query/get
outputs publish only after the outer generation/client/fault postcheck.
Attribute control commands reuse the original context image dimensions,
since the VIA QueryImageAttributes function rounds a 1x1 image to 2x2.

Check image/GC allocation results in the whole update function. Initialize
native control records to zero so unused fields/padding carry no stack data.
An absent subpicture supplies an invalid slot, rather than a valid resource-zero
operand. In complete `via_xvmc.c` (SHA-256
`87c359287d4a7b419b3dff1d51c6a011bf287712a3baa18eb4f6276a16edcdbf`),
propagate all five original attribute callback errors before later overlay
work. Preserve faults/quarantine/backing after failed submission or XVideo
work; clearing a transport fault cannot re-admit the generation.

Literal normal/Pro packet fixtures cover field/progressive variants, all
plane/control words, OOM, reentry and submit/idle failures. The canonical
K8M800 PCI / PM800 Pro AGP composition at 16/32 desktop bpp exercises actual
XVideo overlay/hide, attributes, owned subpictures, status, OOM, stale/foreign
identity and retained submission failure over repeated generations. It
models HQV idle/completed-flip status (0x9); it does not rasterize the
overlay or decode MPEG. The same pre-collection nm/no-FPU gates remain.
The full application/Xlib/DRI/drawable bridge and remaining low-level services
are still incomplete, as are rotation, hang recovery, positive H6 and
live-context DOS. No application admission or board evidence is claimed.

Preserve the interceptor's original attribute retry reply when another
context currently displays. The shared XVideo dispatch can optionally
return its actual DDX reply alongside the existing native error; existing
callers keep their exact behavior. Only an actual reply 1 to an ATTRIBUTES
command with valid authority reaches the original client's deferred-change
branch. A native validation/sync/transport fault still fails and retains
quarantine. The two-context fixture changes the inactive context's values,
then displays it again through the whole original overlay transaction.

The X.Org XVideo lifecycle requires temporary hiding when a window is clipped,
without retiring its offscreen storage (DESIGN.txt, StopVideo). A native
empty visible clip therefore executes the complete original XvMCHideSurface
transaction after the same typed-resource/bounds checks; it never submits a
new display or retires the decoder BO. Match attribute descriptors at the
first matching atom, as the original setupAttribDesc does. Canonical fixtures
cover empty-clip hide/restore and duplicate-descriptor first-match behavior.

The canonical fixture also destroys the currently displayed child through
the actual DIX FreeResource callback. The complete original surface destroy
performs its SAREA compare/exchange, original Hide transaction and BO release;
the fixture checks the cleared display slot, live-surface count and overlay
stop before presenting the other live context. This preserves the original
destructor rather than adding a second retirement implementation.

The continuation imports complete original `setupAttribDesc` and
`releaseAttribDesc` from the same immutable client source. Original XVideo
attribute queries copy the actual registered adaptor records; atom lookup
uses the native atom table, and original descriptor names own fallible
server allocations for the current guarded request. The whole original
release helper frees them on every exit. Query/name-allocation failures
leave outputs and persistent context state unchanged, without GPU work.
This replaces the earlier local descriptor-selection loop, retaining the
original first-match rule and absent-descriptor defaults. The canonical
fixture covers every query/name/reply allocation cut and balanced backing.

Both packet personalities also use complete original `XvMCLoadQMatrix`
(`viaXvMC.c:1127–1172`) for their private context's four matrices and
loaded flags, replacing the local matrix-copy macros. The original CPU
mutex borrows the packet entry's exclusive encoder access; this copy has
no callbacks, application pointers or hardware effects. Its private invalid
context reply maps to BadValue and is never exposed as an extension error. The
literal packet oracle checks all four individual selectors and unsigned
matrix words, unchanged flags and suppression of redundant uploads for
both libraries. This supplies per-encoder matrix loading, without claiming
a complete application context library or persistent application matrix API.

## 43. Persistent native matrix state (fx-chromefin Part 5)

The original 0.6.0 `src/xvmc/vldXvMC.h:124–155` makes matrix loads persistent
across frames and decoder context switches. The prior temporary native
encoder discarded them at each frame. Move the existing private matrix/stride
projection to `chrome_xvmc_matrices`, shared by the two original encoder
views and each actual `ViaXvMCContextPriv`. No upstream/public record changes.

Use the complete original `viaXvMC.c:99–117 defaultQMatrices` for defaults
and `1127–1172 XvMCLoadQMatrix` for selective updates, already retained and
generated whole at commit `5e158c76eb3a0fb0db207229697139f8da2faaae` (source
SHA-256 `f82e5da01084d2781b1464dae89dd6060c6ca2a13b356054e97500b379a8c8c3`).
Unused original chroma storage is zero-initialized instead of retaining
allocator bytes. Original context initialization marks chroma loaded; actual
chroma loads retain their original one-time packet behavior. Only luma's two
loaded flags are invalidated when restoring a relinquished decoder context,
matching complete original BeginSurface. No quantizer or register algorithm
is reimplemented. Both whole normal/Pro BeginPicture functions are unchanged.
The matrix-only helper's private Display typedef is opaque void: its original
body checks a non-NULL exclusion token and never reads an Xlib record. Native
CPU state therefore supplies that token without a cast to an unrelated,
possibly more strongly aligned packet object.

The private native matrix call copies staged input, resolves the actual owned
typed context and invokes the original helper without device commands. Shared
two-phase native context/surface access keeps the original resources alive
through staging and the final authority/VT/client/fault check, then invokes
an infallible CPU-only metadata commit under the same exclusion. Failed
inline frame loads preserve the prior matrices and target association/flags,
including owner refusal after actual command completion. Temporary encoders
own no command storage when restored and exclude submit/read/idle reentry.
No device address, raw map, new master or application pointer is introduced.

Independent literal normal/Pro fixtures cover all four tables/selectors,
fresh encoder uploads, pending-command/reentry/failed-save refusal and output
sentinels. Canonical actual-ID K8M800/PM800 fixtures exercise deferred/inline
loads, actual module words, context alternation, parent-name deletion with a
retained child, name reuse, VT persistence, OOM, submit/wait failure and final
authority refusal. These are native state/packet/lifetime results, not the
complete application/Xlib/DRI/drawable bridge or MPEG decoded pixels. Rotation,
whole hang recovery, positive H6 and live-context DOS remain incomplete.

## 44. Guarded publication of frontend state (fx-chromefin Part 6)

The original palette, Blend/Blend2, PutSurface/hide and context attribute
functions remain whole definitions from 0.6.0 `src/xvmc/viaXvMC.c`, commit
`5e158c76eb3a0fb0db207229697139f8da2faaae`, SHA-256
`f82e5da01084d2781b1464dae89dd6060c6ca2a13b356054e97500b379a8c8c3`.
No generated body, packet algorithm or original register ordering changes.

The native adapters previously committed their CPU state before shared
typed-resource access performed its final authority check. Apply Part 5's
existing stage/commit contract to palette words, deferred child association,
attributes, saved source/destination regions and last-display scalar state.
Extend the same shared transaction to mixed surface/subpicture children;
its original common-parent/type/identity/retirement guard spans staging,
the final client/VT/owner/fault check and the infallible CPU-only commit.
Only inline metadata and a private record borrowed within that invocation
are staged. Pixmaps, clips, descriptor names and encoder pointers are never
retained. Query/get outputs remain staged until the outer check succeeds.
The single-child read path now also checks active VT/state after its final
authorization callback. Attribute readiness failure returns its checked
error before an uninitialized staged record could be committed.

Generic fixtures reject staging errors, wrong/foreign/mixed-parent children,
late faults/generation/VT loss and mutation/reentry through commit. Actual
canonical K8M800/PM800 fixtures retain CPU metadata after completed original
module/overlay work is refused by the final owner check; a successful retry
publishes it. Hardware/SAREA effects already completed are not rolled back
or disguised as missing device recovery. This closes a native frontend
publication defect, not the complete application transport, rotation,
whole hung-device recovery, positive H6 or live-context DOS obligations.

## 45. Copied native application/file transport (fx-chromefin Part 7)

No additional upstream version is imported. Source/version/function hashes
are in UPSTREAM chromefin_part7_application. The existing complete 0.6.0
decoder, palette, composition, presentation and attributes functions are
called through their typed resource adapters. Complete X.Org 1.7.7 XvMC
protocol handlers and original OpenChrome callbacks supply discovery and
resource lifecycle. Native chrome_application.h adds copied payloads,
logical DRM-file ownership, private ClientRec/name translation, trusted
drawable clips and guarded close. Private DDX creation replies never leave
the kernel. Public ABI records and the libciuki transport are platform glue.

Media-only OPEN borrows the existing display/master lifetime without a Mesa
heap or planes. Its generation-checked fbdev presenter is real; no missing
hardware service returns fabricated success. Ordinary Mesa clients retain
their existing allocation. The last media file returns its original overlay
cache through StopVideo(TRUE) and ViaSwovSurfaceDestroy so a later normal
Mesa reservation does not collide. Native DRI1 destruction has the same
readiness/stop checks as UMS, retains each failed BO and nulls each completed
free before proceeding. No new device register sequence is added.

The whole generated DRI1 drm_bo_alloc also reserves alignment-1 leading
bytes, with overflow checks, before aligning its returned logical interval.
The Linux legacy record has no alignment field; aligning only the offset
can otherwise overlap a neighbor after the application's overlay-cache
fragmentation. Logical size/registry claims exclude the reserved gap;
original allocation/free handles and UMS/DRI2 behavior are preserved.

Host evidence distinguishes the native copied application path from the
still-missing whole original Xlib/DRI libchromeXvMC/libchromeXvMCPro lifecycle
and remaining low-level services. MPEG pixels, rotation, whole hang recovery,
actual-ID H6 and live-context DOS remain required. No full-lane completion
or hardware admission is asserted by this platform work.

## 46. Whole original application connection (fx-chromefin Part 8)

Pin unchanged: OpenChrome 0.6.0, commit
`5e158c76eb3a0fb0db207229697139f8da2faaae`. UPSTREAM
`chromefin_part8_original_client` records every file, URL and SHA-256.
`xvmc_client_view.py` retains the complete original viaXvMC.c, xf86dri.c,
driDrawable.c, viaLowLevel.c/viaLowLevelPro.c and their records/protocol.
Both private libraries compile all original public definitions, including
the release's original unsupported entry points and disabled source sections.
No additional source feature is disabled. Normal/Pro symbols have distinct
prefixes; nm checks the uncollected library and composed stacks.

The original constructors now create native application contexts/surfaces/
subpictures through the existing complete X.Org handlers. Original Xlib DRI
request/reply wrappers run on a private copied byte transport, preserving
actual reply geometry and child metadata. Its platform
endpoint lends the exact live kernel MMIO/framebuffer/SAREA aliases. Since
Part 9 (item 46a) each request reaches the compiled 1.7.7 dri.c function
its server handler calls: the connection opens its own DRM file,
authenticates its magic through `DRIAuthConnection` and receives a new DRM
context from `DRICreateContext`; no user mapping is granted. Original map/fd/
connection stages have paired private references. Original low-level timestamp
and Pro scale BOs use the complete DDX allocator and actual registry leases.
Context process-global caches become private to the authenticated endpoint.
The native typed operations continue using their existing complete original
data functions and guarded CPU publication.

Original surface/subpicture CPU destruction runs inside the existing DIX
pre-unlink guard before BO release, remembering each completed stage. The
context library survives deletion of its public name until the original
last-child reference retires. Failed low-level BO release retains context,
aliases and claims; only the existing actual owner quiescence proof permits
retirement retry. Operational poison is not cleared for reuse.

The original drawable cache now owns its original hash and front/back clip
arrays until original context destruction. Actual locked native snapshots
invalidate its private stamp table; no pointer from a request survives.
Whole libdrm 2.4.110 Hash/Random definitions supply the original hash; names
are private. HashFirst no longer visits bucket zero twice, and HashNext
drains the final bucket before terminating; first-use
allocation refusal propagates without an unstable hash. Cache
allocation/hash-insert failures unwind; failed refresh frees old owned arrays;
index and independent iteration/deadline guards bound retries. Empty clips
remain valid empty arrays, and the original no-update sentinel is never freed.
All three client lock macros borrow the enclosing native guard.

Views zero private records; mark actual acquired/completed resource stages before fallible
replies; retain failed BO stages; free attribute/image/GC state on rollback;
propagate descriptor/reply OOM; initialize normal low-level geometry; use
checked MMIO/monotonic waits with original predicates and deadlines plus an
independent bound; stop packet writes after failed flush; read exact slice
tails without unaligned overread; widen signed shifts. The Pro exit(-1)
becomes retained native failure, with no panic or process termination.
Timestamp initialization completes its WC store with the existing integer
barrier before any later device command.
The shared XVideo dispatch accepts representable signed-short destinations
against the owned screen clip, so the complete original DDX clips partially
offscreen windows. Hardware/register algorithms stay original.

Rotation is closed for this lane by the Part 8 source-finding instruction:
0.6.0's IGA shadow callbacks return NULL/are empty; upstream b2479a deletes
them. Older software refresh and packed ShadowFB resize are distinct from a
complete later CRTC rotation/scanout/resize transaction. No replacement is
written or runtime rotation claimed. Exact versions/files/lines are in the
design and report for the lead's owner discussion. H6, hang recovery and
live-context DOS belong to the separate Part 8 lanes.

### 46a. XF86DRI server requests of the in-kernel client (fx-chromefin Part 9)

The pinned client `src/xvmc/xf86dri.c` (SHA-256
`6803007a94504a6e9b0736adb969e0731a31478a3ec6121451e43cc90ec8b535`) is
compiled whole except lines 47-85: `_xf86dri_info_data`, `xf86dri_info`,
`xf86dri_extension_name`, the `uniDRICheckExtension` macro, the
`close_display` hooks and `XEXT_GENERATE_FIND_DISPLAY`/`CLOSE_DISPLAY`
(removed by `ciuki/xvmc_client_view.py`, cut from line 47 to the `#if 0`
at line 86). The private `find_display` and `uniDRICheckExtension` in
`ciuki/via_xvmc_client_dri.h` replace them: they key on the XvMC
extension entry of the same native server, as no Xlib display exists.

**The X.Org 1.7.7 `hw/xfree86/dri/xf86dri.c` request handlers
(`ProcXF86DRI*`, `ProcXF86DRIDispatch`, `SProcXF86DRI*`) are not
imported.** Source: xorg-server-1.7.7 (`third_party/xorg-server-headers/
xorg-server-1.7.7.tar.bz2`), `hw/xfree86/dri/xf86dri.c` SHA-256
`3b47e2798e8fb3bc71b09bbaefc43766a339531cc469a552cdc1c2054b08f978`.
The client's request bytes stay in a private copy; `CX_wire_reply` (replied
requests) and `CX_wire_unlock` (unreplied requests) in
`ciuki/via_xvmc_client_dri.h` call, for each request, the compiled 1.7.7
`hw/xfree86/dri/dri.c` function that the handler calls (pinned copy
`third_party/xorg-server-headers/src/dri.c`, SHA-256
`056cd4b3afa28638c7887588f58476ec1630b4d567c6559ffab7da514e3b66c7`,
generated as `xddx/gen/dri_native.c.inc`). Byte swapping is not needed:
the client is local to the kernel.

| Request | Upstream handler (xf86dri.c) | Upstream server function (dri.c) | Replacement location | Reason |
| --- | --- | --- | --- | --- |
| QueryVersion | `ProcXF86DRIQueryVersion` :127 | none (constant reply) | `CX_wire_reply` case `X_XF86DRIQueryVersion` | Replies the same `SERVER_XF86DRI_*` 4.1.20040604 (1.7.7 `include/protocol-versions.h:120-122`). |
| QueryDirectRenderingCapable | `ProcXF86DRIQueryDirectRenderingCapable` :153 | `DRIQueryDirectRenderingCapable` :813 | `uniDRIQueryDirectRenderingCapable` (`via_xvmc_client_impl.h`) | Calls the 1.7.7 function; the result is also false while the platform has not lent DRI (`native_dri_borrowed`). The handler's `client->local` test is implicit (in-kernel client). |
| OpenConnection | `ProcXF86DRIOpenConnection` :192 | `DRIOpenConnection` :826 | `uniDRIOpenConnection` | Calls the 1.7.7 function; the bus ID string is copied as the handler writes it. |
| AuthConnection | `ProcXF86DRIAuthConnection` :235 | `DRIAuthConnection` :837 | `uniDRIAuthConnection`; reply in `CX_wire_reply` | Calls the 1.7.7 function (`drmAuthMagic` on the server's master file for the connection's own magic, Linux `drm_auth.c`); a refusal replies `authenticated=0` as the handler does. |
| CloseConnection | `ProcXF86DRICloseConnection` :262 | `DRICloseConnection` :846 | `uniDRICloseConnection` from `CX_wire_unlock` | Calls the 1.7.7 function; no reply, as upstream. |
| GetClientDriverName | `ProcXF86DRIGetClientDriverName` :279 | `DRIGetClientDriverName` :852 | `CX_wire_reply` case `X_XF86DRIGetClientDriverName` | Calls the 1.7.7 function and replies its name and versions. |
| CreateContext | `ProcXF86DRICreateContext` :318 | `DRICreateContext` :1015 | `uniDRICreateContext` | Calls the 1.7.7 function with the handler's NULL visual and a client-range XID (`XAllocID` through `alloc_id`); `DRIExtensionInit` runs first once per generation (`xddx_dri1_extension_init`), as `XFree86DRIExtensionInit` does. The new DRM context comes from the transport's `ADD_CTX` (Linux `drm_context.c`). |
| DestroyContext | `ProcXF86DRIDestroyContext` :350 | `DRIDestroyContext` :1051 | `uniDRIDestroyContext` from `CX_wire_unlock` | Calls the 1.7.7 function. Inside the DIX pre-unlink guard the resource database refuses the free; the request then completes when the guarded request returns (`release_dri`, `application_dri_complete`), with the same `FreeResourceByType` effect. |
| CreateDrawable | `ProcXF86DRICreateDrawable` :370 | `DRICreateDrawable` :1234 | `uniDRICreateDrawable` (`via_xvmc_client_video.h`), `NXD_uniDRICreateDrawable` (`via_xvmc_drawable.c`) | No native X window exists: the drawable is the screen pixmap and the clip of the drawable module. 1.7.7 creates a DRM drawable only for `DRAWABLE_WINDOW`; a pixmap returns TRUE without a handle (:1291). The replacement accepts only the screen pixmap and returns handle 1. |
| DestroyDrawable | `ProcXF86DRIDestroyDrawable` :404 | `DRIDestroyDrawable` :1346 | `uniDRIDestroyDrawable`, `NXD_uniDRIDestroyDrawable` | 1.7.7 refuses a pixmap (`NOT_DONE`, :1353); the replacement releases the pixmap reference. |
| GetDrawableInfo | `ProcXF86DRIGetDrawableInfo` :432 | `DRIGetDrawableInfo` :1388 | `uniDRIGetDrawableInfo`, `NXD_uniDRIGetDrawableInfo` | 1.7.7 refuses a pixmap (`NOT_DONE`, :1551). The replacement replies the pixmap geometry, an owned copy of the current clip (no back clip, as the window path without a private back buffer), table index 0 and the SAREA stamp. The handler's clipping to the screen (:489-509) is an identity here: `application_present` (`chrome_application.h`) admits only non-empty boxes inside the screen pixmap. |
| GetDeviceInfo | `ProcXF86DRIGetDeviceInfo` :540 | `DRIGetDeviceInfo` :1560 | `CX_wire_reply` case `X_XF86DRIGetDeviceInfo` | Calls the 1.7.7 function and replies its framebuffer handle, origin, size, stride and private data. |
| (dispatch, swapped requests) | `ProcXF86DRIDispatch` :591, `SProcXF86DRI*` :637-660 | none | not imported | The client's private request copy selects the request; no byte-swapped client exists. |

Part 10 (r2 finding 4): after a successful lazy `DRIExtensionInit`,
`xddx_dri1_extension_init` removes the original DRIBlockHandler and
DRIWakeupHandler registered by 1.7.7 `dri.c:795`. The native platform's
lock points are `xddx_dri1_resume`/`pause`, not the X select loop; retaining
those registrations would add another unlock/lock pass and a record per
generation. The original constructor and resource-type creation remain
whole. The application fixture asserts that no event handler remains after
context creation, over repeated generations.
fx-vialand: those lock points are now named `xddx_dri1_lent_resume`/
`xddx_dri1_lent_pause` (`chrome_port.c`): the old name was also the kernel's
Savage `xddx_dri1_resume` (`xddx/dri1.c`), and the kernel link bound
UNICHROM.CKM's import to it (xorg-server-headers PATCHES.md, fx-vialand).

## 47. Review r1 corrections of the application connection (fx-chromefin Part 9)

Pin unchanged. Every change below is in a hash-checked view
(`ciuki/xvmc_client_view.py`, `ciuki/xvmc_sync_view.py`,
`ciuki/xvmc_drawable_view.py`, `ciuki/generate.py`) or in the platform glue
headers named; no upstream algorithm or register sequence changes.

- **Low-level close reports retention (r1 finding 1).** Normal
  `closeXvMCLowLevel` records `CX_ll_retain(1)` when
  `viaDMACleanupTimeStamp` fails and `CX_ll_retain(0)` before `free(xl)`;
  Pro records `releaseXvMCLowLevel(xl) != NULL`. `releaseContextResources`
  advances its stage only on an actual release:
  `closeXvMCLowLevel(xl); if (CX_ll_retained()) return BadAccess;
  pViaXvMC->xl = NULL; pViaXvMC->resources = context_mutex;
  if (CX_failed()) return BadAccess;`. A failed first flush no longer frees
  `xl` twice (the earlier stage gave a heap use-after-free in
  `viaDMACleanupTimeStamp` under ASan).
- **Upstream time budgets decide timeouts (r1 finding 3).** The decoder and
  overlay waits (`syncMpeg`, `syncVideo`, `syncVideoPro`) keep their
  original predicates and `VIA_XVMC_DECODERTIMEOUT`/`VIA_SYNCWAITTIMEOUT`
  (50 ms) budgets. The independent bounds are a frozen-clock detector
  (`NXS_STALLED_POLLS`, 50,000 reads without clock progress; the count
  restarts whenever the clock advances) and the server's whole engine bound
  `XDDX_ENGINE_BUDGET_US` (500 ms). The appended post-loop check is gone: an
  idle observed after the budget is success, as upstream. `CX_retry` (the
  original EAGAIN resubmission, `VIA_DMAWAITTIMEOUT` 150 ms upstream) uses
  the same rule with `CX_STALLED_POLLS` 50,000 and the 500 ms call budget.
  The `nanosleep` yield stays removed (no sleeping in the kernel
  presenter); the bounds no longer depend on the poll rate.
- **Pro `updateLowLevelBuf` (r1 finding 5).** The failure stage returns
  `-1` (`if (CX_failed()) return -1;`); the void `cleanupLowLevelBuf`
  FREEMEM site keeps `return;`. The view compile adds
  `-Werror=return-mismatch`.
- **Lifetime edges (r1 finding 9).** (a) `SyncHandle` keeps only the payload
  release; readiness is checked at the next client call. (b) A connection
  left unattached after a refused DIX retirement stays on the application's
  orphan list and is destroyed by `chrome_port_application_close`.
  (c) The client transport's FREEMEM (`via_xvmc_client_impl.h`) decides
  retention by the actual release count (`native_bo_frees`, incremented by
  `drm_bo_free`), not by readiness.
  (d) A `CX_DESTROY` re-entry or failure raises the native fault and clears
  `retiring`. (e) A refused Pro CMDBUFFER dumps at most its first eight
  register pairs (`i < 16`) instead of up to 4096 lines.
- **DRI offscreen software backup (r1 finding 10).** Linux v6.1
  `via_dmablit` returns an error only before it queues a blit. A refused
  submission (`VIA_DRI_BLIT_REFUSED`: an error other than `-EIO` with the
  transfer authority intact) keeps upstream's "slow software backup" CPU
  copy. Only an uncertain completion (sync failure, lost authority, `-EIO`)
  retains the storage and faults `openchrome_dri_offscreen_dma`.
- **Generator hygiene (r1 finding 10).** The two replacements of a string
  with itself in `xvmc_client_view.py` are deleted. The libdrm `HashInsert`
  OOM patch anchors at `return 1; /* Already in table */`, so the comment
  stays on its line.
- **XF86DRI server side (r1 finding 4).** See item 46a.
- **Resumable release (Part 10, r2 finding 2).** In the whole original
  `releaseContextResources`, record the next case label after each completed
  stage from `context_drmContext` through `context_driConnection`. Retain
  `context_drmContext` and return `BadAccess` if `uniDRIDestroyContext`
  leaves `dri_context` set. After `numContexts--` and the SAREA unmap,
  advance to `context_fbMap`; the decrement occurs once. Advance after
  each remaining original unmap. Retain `context_fd` on a failed `drmClose`
  (`fd_refs` still set), and `context_driConnection` while connection
  references remain. No completed low-level, map or count release repeats.
  `uniDRICreateContext` reserves its `chrome_dri_release` through a transport
  hook before calling the actual DRI constructor; failed creation frees the
  reservation. Deferred `release_dri` only links that record, with no
  teardown allocation; immediate destruction frees it. Host-only wrappers
  inject one refusal at each of deferred DRI release and actual transport
  close; the second original `CX_DESTROY` completes with all owned counts
  zero, for normal/Pro clients at both desktop depths.
- **DRI1 drawable lock (r1 finding 10).** Recorded in
  `third_party/xorg-server-headers/PATCHES.md` (DRI-N1 Part 9 note):
  upstream `DRISpinLockTimeout` waits 10 s and then steals the lock; the
  native view waits at most 500 ms (`XDDX_ENGINE_BUDGET_US / 1000`) or 256
  attempts without clock progress, and faults `dri1_drawable_lock_timeout`
  without stealing.
  With a frozen clock the worst-case bound is 256 attempts of up to
  2^20 spins each (at most 268,435,456 spins, roughly 0.3–1 s on an i686;
  an estimate, not hardware timing). No native X window reaches
  `DRIClipNotify`/`DRILockTree` on the unified server.

Rotation: the owner decided on 2026-12-21 that VIA keeps no rotation, as
upstream 0.6.0 and Windows 98. The IGA shadow hooks stay as released and
`rotation_admitted` refuses rotation.

## Part 12 platform retirement admission (review r4)

No upstream compilation view changes. CiukiOS `ddx.c` admits XvMC close
on a quarantined engine only for `fbdev_stop_task()` with `cpu_safe`,
preserving the exact owner and lease checks. `unichrome3d_backend.c`
applies the same stop-scoped rule to Mesa retirement and its read-only
drain/guard checks, retaining framebuffer, generation, I/O, memory and
lost/dirty/locked checks. Drawing admission remains revoked. This follows
Linux v6.1.100 `via_reclaim_buffers_locked`'s idle wait before buffer
release; it changes no upstream teardown stage or GPU recovery algorithm.
UPSTREAM `chromefin_part12_review` records sources and host tests, including
quarantined XvMC/Mesa sessions, refused foreign/unsafe closes, restored
resource baselines and a fixture fence leaving RECOVERING. Production fbdev's
terminal power latch is separately covered by the p1 A/B regression tests.

Review r5 qualifies that record: the WGL fixture's DRI authority lacked the
production quarantine clause and its recovery callback omitted the DDX
stop. On the production path `via_platform.c` still refused the DRI1
authority and transport on a quarantined engine, so the batch-recovery and
quarantine-recovery stops failed at `work_begin` and `dri1_retire`.
Part 13 below closes that.

## Part 13 platform authority on the quarantined stop (review r5)

No upstream compilation view changes. CiukiOS platform glue only:

- `via_platform.c` `ddx_generation` (the DRI1 authority, every master
  transport request, file close, `uc_via_master_ddx_retire` and
  `uc_via_master_transport_unbind`) admits a quarantined engine only for
  `fbdev_stop_task()` with that engine's `cpu_safe` (`stop_idle`), after the
  context, generation and lease checks. `uc_via_kernel_dma_alloc` and
  `uc_via_kernel_dma_free` apply the same rule to the temporary pinned
  snapshot that the original `VIALeaveVT` -> `viaDRIOffscreenSave` takes
  and releases inside `CloseScreen`
  ([via_driver.c 350-380](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_driver.c#L350-L380),
  [via_dri.c 907-937](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_dri.c#L907-L937));
  module loss, pins and staging checks remain.
- `ddx.c` `sync`: for the stop task on a quarantined engine the idle proof
  comes from the existing lease-checked `quiesce` (`uc_engine_quiesce`:
  DRM quiesce and the engine status wait) before `chrome_port_sync`
  enters DRI, because DRI resume itself needs that proof. Other callers
  keep `drm_quiesce`; a failed quiesce leaves `cpu_safe` false.
- `fbdev.c`: `changing_release()` (`changing = power_stopped`) at every
  site that cleared `changing`; `fbdev_change_end` returns after it when
  the terminal latch is set; `change_admit` refuses after its lock when a
  power stop ran while it waited.

Linux v6.1.100 `via_reclaim_buffers_locked` waits for DMA quiescence and
has no fault-state gate on release; the change adds no device algorithm.
UPSTREAM `chromefin_part13_review` lists the production-composition test
(real fbdev recovery and mode change, production `via_platform.c`, VIA
master/transport, 3D/Mesa/XvMC owners and `uc_ddx_stop`), the platform seam
cases and the reverted-gate checks.

Review r6 qualifies that record: `uc_ddx_stop` skipped the resident-heap
release on a quarantined engine, and the end-to-end test did not link
`driver.c`, so its "lifetime baselines" claim did not cover the
"unichrome-resident" claim. Part 14 below closes that.

## Part 14 resident release on the quarantined stop, attach latch, lost device (review r6)

No upstream compilation view changes. CiukiOS glue only:

- `ddx.c` `stop_home`: the owner engine, quarantined, `fbdev_stop_task()`
  and its own `cpu_safe`, the predicate of `uc_ddx_xvmc_close` and
  `via_platform.c` `stop_idle`. It admits `flip(0)`, `wait_vblank` and
  `uc_ddx_resident_rows(0,0)`, the home-only part of `driver.c`
  `resident_release`. `uc_ddx_stop` calls `resident_release` for
  `s->active || stop_home(s)`. A flip into the band, new resident rows and
  every other task stay refused (`-EOPNOTSUPP`).
- `driver.c` `start` is split into `activate` (register claim, DDX start,
  pixel probe, resident heap, ops), unchanged, so that the host test can
  start the production adapter.
- `fbdev.c` `fbdev_native_attach` refuses with `-EBUSY` once the terminal
  `power_stopped` latch is set (pre-existing, Radeon KMS hand-over).
- The lost-device path (lead decision on the Part 13 report): the common
  layer `sdk/mesa/device.c` `cm_device_follow` reopens a lost device on its
  own lease after the kernel retired its client. UniChrome gets
  `cm_driver.rebound` (`sdk/mesa/drivers/unichrome/unichrome.c`): card
  texture buffers become system copies, as upstream's eviction
  (`via_tex.c` `viaMoveTexBuffers`/`viaSwapOutWork`) does, and the next use
  allocates them again from the new client. The kernel's
  `drm/shared_map.c` revokes a retired client's SAREA view to zeroed pages
  (Linux v6.1.100 `ttm_bo_vm_dummy_page`) and frees the record at the
  view's last reference (`drm_vm_shm_close`).

No vendored Mesa, OpenChrome, X server or Linux source line changes. Linux
v6.1.100 `via_reclaim_buffers_locked` has no fault-state gate on release,
and `drm_vm.c`/`ttm_bo_vm.c` keep a mapping valid after the map or the
device goes away. UPSTREAM `chromefin_part14_review` lists the sources and
tests.

## Part 15 lead decisions on the Part 14 report

No upstream compilation view changes and no production code change. The
same-lease reopen of `sdk/mesa/device.c` `cm_device_follow` (Part 14) is
accepted as the common path for every family with `cm_driver.rebound`, and
each such family now has a host test of it on its own model: Savage
(`mesa_q3vid.inc` `q3vid_recovery`), i810 (`mesa_i810_wgl_test.c`
`recovery_case`), SiS 315 (`sis315_wgl_test.c` `run_recovery`) and i740
(`i740_wgl_test.c` scenario `recovery`). The i740 WGL host test links again
(its classic stubs gain `cm_resize`, which opengl32 `module.c`'s classic
table names since fx-radeonops round 2). The SAREA views of retired clients
stay mapped to zeroed pages (8 KiB per map) until unmap or exit, as Linux
v6.1.100 `ttm_bo_vm_dummy_page` and `drm_vm_shm_close` do; recorded in
`docs/design/openchrome-ddx-port.md` and `docs/design/via-drm-complete.md`.
UPSTREAM `chromefin_part15_decisions` lists the tests.

## Part 16 review r7: two hooks, the replay, the refused tuple, queued UNMAPs

No upstream compilation view changes. The lost-device layer outside the DDX
changes (`docs/design/openchrome-ddx-port.md` Part 16):
`cm_driver.reopened` runs only on a new kernel client, `rebound` on a resume
and after `reopened` (UniChrome's eviction, Savage's swap event and i740's
pending stream moved to `reopened`); a replay the kernel refuses after a
reopen leaves the device lost; a tuple whose reopen answered another layout
is refused without requests; the UniChrome loader queues the SAREA UNMAP of
a context destroyed while lost; `via_mem_free` frees only the caller's own
blocks (`third_party/linux-dri1-drm/via/PATCHES.md`). UPSTREAM
`chromefin_part16_review` lists the sources and tests.

## 2026-12-21 — fx-chromerec retained-client VT transaction

The immutable 0.6.0 sources and all whole generated VT/offscreen callbacks
remain unchanged. The native chrome_port VT-ready hook additionally
calls viaNativeXvMCQuiesce for live decoder contexts. That exported native
adapter reuses the already ported complete normal/Pro MPEG and HQV wait
functions from viaLowLevel.c/viaLowLevelPro.c; it adds no device algorithm
or register sequence. Its generator and generated header change together.

The shared native DRI1 server surrounds the original callbacks with a
retained-client transaction on the existing VIA master. Reserve private
SAREA storage before changing admission; reject active client calls and
waiters; keep files, names, contexts and BOs. After the whole original
LeaveVT stops the ring and saves offscreen/video, require completed DMA
cleanup and positive IRQ detach evidence. Parked IRQ/poll/deferred entries
touch no hardware. Restore the private SAREA copy and original IRQ service
before original EnterVT; verify original ring restoration and completed
DMA cleanup before reopening clients. The master's new entry is an explicit
root in its relocatable build. Failed hardware transitions retain snapshots,
closed admission and the screen across generic fault clearing/close.

This is native lifetime glue, not a local hang-reset sequence or completed
firmware-exclusive live-context DOS/generation transaction. Full recovery
and safe quarantine release remain mandatory. UPSTREAM's dated section
records exact versions, source hashes and URLs. Host evidence belongs in
docs/validation/fx-chromerec.md and build/codex/chromerec-report.md.

## 2026-12-21 — fx-chromerec Part 2: retained DOS display lifetime

Native chrome_port/application retained-lifetime rebinding and explicit application list; original whole 0.6.0 VT/offscreen/video callbacks unchanged. Kernel DDX captures exact active owned VRAM spans at the shared post-idle/pre-LeaveVT storage hook; returns VGA/aliases and rebinds the existing platform, master and application authority to a verified same-layout active framebuffer. Common DOS display/fbdev lifecycle selects this transaction. No local register/reset sequence or new upstream source import.

Source/version/immutable URLs are in UPSTREAM.json, section
`fx_chromerec_part2_2026_12_21`. No pristine source bytes change.
No failed restore, later idle answer or retained-session success certifies
recovery of a hung GPU or release of its quarantine. Exact host evidence
and remaining obligations are in `docs/validation/fx-chromerec.md` and
`build/codex/chromerec-report.md`.

Private storage leases are evicted only after original healthy parking and alias withdrawal, then covered by one active CPU/DOS tail lease. Verified return reacquires every exact BO/resident/3D extent with fresh authority before rebinding native handles. Common Win32 fullscreen lease suspension retains its token/holder, blocks transfer/watchdogs, and resumes only after the common framebuffer transaction. No public SDK ABI change.

Keep suspended-generation authentication stable while renderer metadata is pending; publish the completed native session with release/acquire ordering. No original device function changes.

Return sparse BLT MMIO as well as VGA leases, retaining their virtual reservations. Require an ACTIVE returned prefix and use the measured CPU aperture extent when the firmware estimate is larger.

## 2026-12-21 — fx-chromerec Part 3: certified retained recovery

Native wrappers call the complete original via_ums.c 2D/VQ/3D initializers,
via_3d.c state initializer, via_xv.c video reset/restore and normal/Pro XvMC
packet reset and MPEG/HQV waits. The generated view exposes those static
functions without changing their algorithms. Scoped recovery admits the
retained owner past old quarantine flags; every new access or wait failure
still stops the transaction. Existing original offscreen restoration and
DRI lock/unlock restore retained storage and force Mesa's lost-context path.

The native certificate uses original EXA PCI copy with CPU read-back and
original command-DMA MarkSync/WaitMarker with a poisoned sync BO. Saved probe
pixels survive failed attempts. Only successful hardware and DMA proofs
publish storage authority and clear quarantine; failed DOS return retries
retain the same screen, BOs, clients and verified display generation.
Source versions, immutable links and hashes are recorded in UPSTREAM.json
`fx_chromerec_part3_2026_12_21`; no pristine bytes, PCI IDs or UAPI change.

Part 4 provenance correction: the engine step is `umsAccelInit`'s
ScreenInit sequence (`via_ums.c:653–657`), without its BO allocations;
`viaInit3DState` comes from `viaInitExa`. EnterVT contributes
`viaRestoreVideo`, `viaDRIOffscreenRestore` and `DRIUnlock`. Its
`kickVblank` is omitted in live recovery because that transaction never
uninstalls the IRQ. The Part 3 directive incorrectly attributed these
engine initializers to EnterVT; this correction is reported to the lead.

## 2026-12-21 — fx-chromerec Part 4: failed lifetime containment

No pristine or generated original algorithm changes. Native port glue
observes the original bounded 2D idle predicate after a failed certificate,
keeps the original server DRI lock across the entire recovery transaction,
and permits original CloseScreen/resource destruction of a permanently
failed lifetime only after independent idle and client-close proofs.
Quarantine is never cleared by that destruction. Kernel DDX glue makes
post-LeaveVT park steps idempotent and reports partial ownership explicitly;
its ordinary stop also owns the retained failed/away lifetime. All original
engine, video, VT, offscreen and resource callbacks remain whole.
Permanent parked application retirement restores only native lease/alias
authority for the original destructors, with a separate idle-proven private
scope; it never enters VT or resumes clients. Released aliases cannot skip
ordinary stop, and already destroyed BOs are not adopted on its retry.
The native 3D owner adopts the parked heap's new authority before its
ordinary retirement, without remapping or qualification; the VGA/register
leases remain parked while clients still prevent owner destruction.
A native try gate serializes failed application retirement with owner
stop/recovery/VT transitions; it never waits in the reverse presenter/DRM
order. Canonical coverage attempts owner stop inside original application
retirement and requires a non-destructive EBUSY.
Completed stop is idempotent; a retry after transport unbind skips the
detached provider context, including a partial final access retirement.
Source provenance and native adaptation inventory are in UPSTREAM.json
`fx_chromerec_part4_2026_12_21`; evidence is in
`docs/validation/fx-chromerec.md` and the Part 4 implementer report.


## fx-chromerec Part 5 — 2026-12-21 (review r2)

Native stop treats completed EnterVT followed by a failed postcondition as a live ordinary stop, since ENTER_COMMIT reopened clients. The retained snapshot is discarded on successful stop. Earlier lane JSON bytes restored to 431094a7f; Part 4 and Part 5 remain independent appended records. No pristine source or device sequence changed.

Primary source and host evidence: `docs/validation/fx-chromerec.md`.


## fx-chromerec Part 6 — 2026-12-21 (review r3)

Native chrome_port.c/.h expose common return begin/commit/abort and server
recovery-lock admission. The unchanged original EnterVT runs behind a
retained server lock; native postconditions precede provider COMMIT and
client resumption. Transient refusal preserves live GL clients and BOs;
definitive abandon uses original via_dma_cleanup via existing recovery
BEGIN/ABORT, observes current engine idle, then permits lost-client close.
Native ddx.c/ddx_session.inc and driver.c/engine.h keep render admission
closed on refused stop and restore it only after successful return. Plain
DRI lock contention is retryable; failed engine idle still quarantines.
No pristine source or generated device sequence is modified.

Native driver.c sets the common service's retryable drm_paused state before
closing admission on a retained stop. ddx_session.inc restores admission and
clears that pause only after entered postconditions pass. Definitive stop
errors and unichrome3d_owner.c's lost-owner stop clear the temporary pause so
clients receive terminal loss instead. The WGL regression uses the actual
stop_adapter and copied common DRM path with a live file in both windowed
and full-screen returns, then draws with the same application after resume.

Continuation (Claude, 2026-12-22): native ddx.c runs the provider ABORT of
a deferred return once (ddx_session.inc re-arms it whenever a later return
re-opens the transaction). A display that cannot commit its frame retries
the abandon without another return; that retry resumes the ordinary
lifetime stop instead of aborting a finished transaction (-EINVAL, counted
as definitive). Native driver.c stop_adapter no longer gates an away engine
on sync(), which answers -EAGAIN for every away engine after LeaveVT; the
retained-lifetime stop proves idle itself and refuses -EIO without it.
Before this, an away engine whose idle proof failed once after ABORT looped
on -EAGAIN forever. No pristine source or generated device sequence changed.


## fx-chromerec Part 7 — 2026-12-22 (review r4)

Native ddx.c `home` (the fbdev panic scanout reset, `fbdev.c` panic
contract) writes registers only: no DRI lock, no engine wait, no sleep, no
schedule. It is the register sequence of original VIAAdjustFrame
(via_driver.c:287-300) with base 0 for both IGAs created by via_ums.c
(:997 IGA1, :1014 IGA2): viaIGA1SetFBStartingAddress (via_display.c:1339:
CR0D, CR0C, CR48 bits 0-4 except on CLE266 revision AX, CR34 written last to
latch the address) and viaIGA2SetFBStartingAddress (via_display.c:2731:
CR62 keeping bit 0, CR63, CR64, CRA3 bits 0-2). The visible front buffer
starts at offset 0 (checked at uc_ddx_start), so base 0 is the front. A Mesa
client that holds the DRI lock is ignored by the panic path.

Native recover_owned records the server DRI lock depth before
`chrome_port_recover_lock`; when common render recovery admission refuses,
`chrome_port_recover_rollback` releases only the reference the recovery
lock added (as xddx server.c:733 keeps a retained LeaveVT exclusion), so a
retained DOS-return exclusion keeps the SAREA word. chrome_port.c/.h drop
`chrome_port_recover_unlock` (its only caller) for `chrome_port_lock_depth`
and `chrome_port_recover_rollback`.

Native stopped_lifetime treats only -EBUSY, -EAGAIN and -EINTR from the
retained-lifetime teardown as transient (-EAGAIN). Every other error clears
recovering/retiring, sets cpu_safe false and returns -EIO, which the
display counts toward BLOCKED. No pristine source or generated device
sequence changed.

Primary sources and host evidence: `docs/validation/fx-chromerec.md`.

## fx-chromerec Part 8 — 2026-12-22 (review r5)

Supersedes the third paragraph of Part 7 for a non-transient teardown error.
Native stopped_lifetime still treats only -EBUSY, -EAGAIN and -EINTR from
the retained-lifetime storage teardown as transient (-EAGAIN). Every other
error clears recovering/retiring and returns -EIO with the `cpu_safe`
certificate kept, as the dri1_retire branch after it does:
session_teardown_storage re-adopts CPU-side storage and heap metadata only
and touches no engine, and the idle certificate was proven at the top of
stopped_lifetime. fbdev_session_abandon then takes its existing containment
branch (the ops are kept as contained, nothing is destroyed, no heap is
adopted) and the desktop draws on the CPU, unaccelerated. A later stop of
the contained ops runs the teardown again once the registry error clears.
The display no longer counts this error toward BLOCKED. No pristine source
or generated device sequence changed.

Primary sources and host evidence: `docs/validation/fx-chromerec.md`
(Part 8).

## fx-chromerec Part 9 — 2026-12-22 (review r6)

Amends Part 8. A retained DOS return that fails before EnterVT completed
leaves the device parked again, the driver-interface contract written in
`src/kernel/drivers/video/display_session.h` (legacy VGA I/O and the
A0000h-BFFFFh window released with no CPU alias, EnterVT's registers back
at its entry state, storage and client authority retained).

New native glue, `ciuki/chrome_port.c`/`.h`:
`chrome_port_vt_unwind` runs VIALeaveVT's register-only tail through the
upstream callbacks unchanged (upstream/src/via_driver.c:379-395:
`viaSaveVideo` unless `IsSecondary`, every `output->funcs->restore`, every
`crtc->funcs->restore`; the generated view's 0.2.903 mono cursor store
after the video save, only when the refused EnterVT's
`viaMonoCursorRestore` consumed the park's image). It takes no DRI lock and
waits for no engine (the DRI block :362-377 is not run), so it is safe
beside an unproven engine. It runs only after a refused EnterVT of the same
attempt (the xddx server's `enter_vt_called`; the server is still away) and
only when EnterVT completed its saves (`native_vt_saved`). An earlier fault
is set aside during the tail as `chrome_port_cpu_idle` does, not held in
`fault_hold`: the `driver_halt_on_fault` hook would suppress every register
access. `chrome_port_vt_reenter` is EnterVT's register head (saves
:311-322, `xf86SetDesiredModes` :324-325, video restore :328-330, the mono
cursor restore before it) for a recovery-certified retry of an unwound
return: `xddx_recover` publishes the screen without EnterVT. Its DRI block
(:332-339) is not repeated; the recovery re-initialised the engines and the
return transaction owns the DRI lock.

Upstream behaviour followed: X.Org 1.7.7 sets `vtSema` before EnterVT
(`xf86Events.c:546-549`), so a refused EnterVT reaches `AbortDDX`, which
runs LeaveVT and then gives the VGA access back (`xf86Init.c:1227-1261`,
`xf86Bus.c:417-432`); Linux v6.1 `vga_arb_release` returns every legacy
lock its user holds, with no device-idle condition (`drivers/pci/vgaarb.c`).
No pristine source or generated device sequence changed.

Primary sources and host evidence: `docs/validation/fx-chromerec.md`
(Part 9).

## fx-chromerec Part 10 — 2026-12-22 (review r7)

Amends Part 9 and supersedes Part 4's lost stop of the native UniChrome 3D
owner. One lost-stop contract for every family, written in
`src/kernel/drivers/video/render3d.h` beside `render3d_device_lost`: a lost
stop retains the 3D service (no `render3d_close`, no `hardware_retired`, no
drop of the consumer) and takes its heap lease back only
(`render3d_lease_retire`), as the fx-q3exit lead decision requires. Part 4's
close, hardware retirement and drop in `unichrome3d_owner.c` are reverted;
the clients' own files still close through their process exits.

Native glue, `ciuki/chrome_port.c`:
`chrome_port_vt_unwind` is keyed on the durable state (`XDDX_AWAY` and
`native_vt_saved`, EnterVT's snapshot still owed) instead of the server's
per-attempt `enter_vt_called`, which is removed, so a pre-EnterVT refusal
after a faulted unwind tail still restores the registers before the legacy
leases go back. `chrome_port_vt_reenter` also runs after an in-attempt
recovery whose EnterVT did not complete (it stopped while saving or inside
`xf86SetDesiredModes`, upstream/src/via_driver.c:311-325), and ends with
the xddx server's new `xddx_vt_colormap`: the colormap and screen-saver
step `xddx_enter` runs after EnterVT (X.Org 1.7.7 `xf86cmap.c:457-469`
`CMapEnterVT` reinstalls the installed map; `xf86Events.c:548-558`
`xf86VTSwitch` forces the screen saver off). The palette load goes through
the upstream `iga1_crtc_gamma_set` unchanged, which also sets the 8-bit LUT
(upstream/src/via_display.c:3875, SR15 bit 7).

Native unichrome (`ddx.c`, `ddx_session.inc`): a failed teardown of an away
lifetime gives back the legacy VGA leases it re-acquired
(`session_teardown_release`, the legacy half of the unwind), and the next
teardown takes them again first. A return that failed after EnterVT
completed is reported to the common layer as -EALREADY (an entered device,
not a parked-again contract defect); the original error stays in the
session record. A re-entered park sets `session_reopening` itself.

No pristine source or generated device sequence changed. Primary sources
and host evidence: `docs/validation/fx-chromerec.md` (Part 10).

## fx-chromerec Part 11 — 2026-12-22 (review r8)

Amends Part 10's unwind key. Native glue, `ciuki/chrome_port.c`:
`chrome_port_vt_unwind` returns "nothing owed" only when no EnterVT
snapshot is owed (`!native_vt_saved`); a server that is not `XDDX_AWAY`
keeps Part 9's refusal (-16). Part 10 had returned "nothing owed" for a
server EnterVT left ACTIVE, so the legacy leases were released and the
video BIOS could run beside the registers EnterVT programmed.

Native unichrome (`ddx_session.inc` `session_return`): after the in-attempt
recovery, a server that EnterVT left `XDDX_ACTIVE` (`chrome_port_info`) is
entered even when a later `xddx_enter` step failed (DRI1 `ENTER_VERIFY` on
a lost device, a dead ring, pinned pages or staging buffers; the colormap
step). `display_session` reports it as -EALREADY; no register-only unwind
runs. Sources: X.Org 1.7.7 `xf86Events.c:546-549` (vtSema set before
EnterVT) and `xf86Init.c:1238-1251` (`AbortDDX` runs the full LeaveVT for a
screen with vtSema); OpenChrome 0.6.0 `upstream/src/via_driver.c:362-377`
(VIALeaveVT's DRI block: DRILock, viaAccelSync, ring cleanup, which waits
on the engine, unlike its register-only tail at :379-395). A refused
legacy release of a failed away teardown is logged only when its result
changes (`teardown_release_logged`).

No pristine source or generated device sequence changed. Primary sources
and host evidence: `docs/validation/fx-chromerec.md` (Part 11).

## fx-recland — 2026-12-22: fx-chromerec on fx-chromefin Parts 8-17 and fx-vialand

fx-chromerec branched from fx-chromefin at Part 7; its sections above apply
to the integration tree with these merge adaptations (no pristine source byte
changes):

- `generate.py`, `viaDRIOffscreenSave`: the native DMA failure branch keeps
  the original CPU fallback for both a refused submission
  (`VIA_DRI_BLIT_REFUSED`, Part 9 review r1 finding 10) and the retirement of a
  failed server (`retiring_failed`, fx-chromerec); every other DMA failure
  faults `openchrome_dri_offscreen_dma` and retains the storage.
- `generate.py`, `ViaXvMCDestroySurface`: the native client-child destroy
  (Part 8) runs first; the following early return uses fx-chromerec's
  condition (a failed VT transition does not stop the retirement of a failed
  server).
- `chrome_application.h`: a retirement scope (`p->retiring`, fx-chromerec)
  takes no `work_begin`, so the orphan endpoint loop (review r1 finding 9b)
  returns -EBUSY without `work_end` there; `struct chrome_application`
  carries both sides' members (`orphans`, `orphans_pro`, `dri_released`,
  `next_session`). `application_client_ready` (the Part 8 client endpoint's
  readiness) also admits a call inside a retirement scope: there the server is
  recovering, so `live()` refuses, and the endpoint's own retirement takes
  `application_authorize`'s retirement path (port retiring, server
  recovering, lease valid) with its `gpu_quiesce` proof. Outside that scope
  the rule is unchanged.
- `chrome_port.c`: fx-chromerec's failed-server destroy takes the DRI wakeup
  reference through `xddx_dri1_lent_resume` (fx-vialand's name).
- The shared server: `xddx/server.c` `xddx_leave` takes that reference only
  on a lent master (`services->dri1_authorize`); fx-chromerec's DRIUnlock
  holder check is patch L28 of the one DRI1 module
  (`third_party/xorg-server-headers/PATCHES.md`).
